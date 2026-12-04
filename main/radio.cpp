#include "radio.h"

#include <strings.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "AACDecoder.h"
#include "audio.h"
#include "core/stream_utils.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_pthread.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mp3dec.h"

namespace radio {
namespace {

const char* TAG = "radio";
constexpr size_t RING_BYTES = 128 * 1024, PREBUFFER = 24 * 1024;

std::mutex mx;
std::string wantedUrl;
std::atomic<uint32_t> generation{0};
State shared;
std::atomic<int64_t> lastAudioUs{0};

// Krožni medpomnilnik med omrežjem in dekoderjem (v PSRAM).
struct Ring {
  std::vector<uint8_t> data = std::vector<uint8_t>(RING_BYTES);
  size_t head = 0, fill = 0;
  bool eof = false;
  std::mutex m;
  std::condition_variable cv;
  std::atomic<bool> cancel{false};

  bool push(const uint8_t* p, size_t n) {
    while (n > 0) {
      std::unique_lock<std::mutex> l(m);
      cv.wait_for(l, std::chrono::milliseconds(100), [&] { return fill < data.size() || cancel; });
      if (cancel) return false;
      size_t tail = (head + fill) % data.size();
      size_t c = std::min({n, data.size() - fill, data.size() - tail});
      if (c == 0) continue;
      memcpy(&data[tail], p, c);
      fill += c;
      p += c;
      n -= c;
      cv.notify_all();
    }
    return true;
  }
  size_t pop(uint8_t* p, size_t max) {
    std::unique_lock<std::mutex> l(m);
    cv.wait_for(l, std::chrono::milliseconds(100), [&] { return fill > 0 || eof || cancel; });
    size_t c = std::min({max, fill, data.size() - head});
    memcpy(p, &data[head], c);
    head = (head + c) % data.size();
    fill -= c;
    cv.notify_all();
    return c;
  }
  size_t size() {
    std::lock_guard<std::mutex> l(m);
    return fill;
  }
  bool finished() {
    std::lock_guard<std::mutex> l(m);
    return eof && fill == 0;
  }
  void finish() {
    std::lock_guard<std::mutex> l(m);
    eof = true;
    cv.notify_all();
  }
};

struct Headers {
  std::string contentType;
  size_t icyInterval = 0;
  int icyBitrate = 0;
};

struct Connection {
  esp_http_client_handle_t client = nullptr;
  Headers headers;
  ~Connection() {
    if (client) {
      esp_http_client_close(client);
      esp_http_client_cleanup(client);
    }
  }
};

void setStatus(uint32_t gen, const std::string& s) {
  std::lock_guard<std::mutex> l(mx);
  if (gen == generation) shared.status = s;
}

esp_err_t onHttpEvent(esp_http_client_event_t* e) {
  if (e->event_id != HTTP_EVENT_ON_HEADER) return ESP_OK;
  auto* h = static_cast<Headers*>(e->user_data);
  if (!strcasecmp(e->header_key, "content-type")) h->contentType = e->header_value;
  else if (!strcasecmp(e->header_key, "icy-metaint")) h->icyInterval = strtoul(e->header_value, nullptr, 10);
  else if (!strcasecmp(e->header_key, "icy-br")) h->icyBitrate = atoi(e->header_value);
  return ESP_OK;
}

// Odpre naslov, sledi preusmeritvam in seznamom predvajanja.
std::unique_ptr<Connection> openStream(std::string url, uint32_t gen, std::string& error) {
  for (int hop = 0; hop < 6 && gen == generation; hop++) {
    auto c = std::make_unique<Connection>();
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.timeout_ms = 6000;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 1024;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.event_handler = onHttpEvent;
    cfg.user_data = &c->headers;
    cfg.user_agent = "UraRadio/1.0";
    c->client = esp_http_client_init(&cfg);
    if (!c->client) {
      error = "neveljaven naslov";
      return nullptr;
    }
    esp_http_client_set_header(c->client, "Icy-MetaData", "1");
    int status = 0;
    for (int redirect = 0; redirect < 5; redirect++) {
      c->headers = {};
      if (esp_http_client_open(c->client, 0) != ESP_OK || esp_http_client_fetch_headers(c->client) < 0) {
        error = "ni povezave s postajo";
        return nullptr;
      }
      status = esp_http_client_get_status_code(c->client);
      if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) break;
      esp_http_client_set_redirection(c->client);
      esp_http_client_close(c->client);
    }
    if (status != 200) {
      error = "strežnik je vrnil " + std::to_string(status);
      return nullptr;
    }
    char current[512] = "";
    esp_http_client_get_url(c->client, current, sizeof(current));
    if (!core::looksLikePlaylist(current, c->headers.contentType)) return c;
    std::string body;
    char buf[512];
    int n;
    while (body.size() < 4096 && (n = esp_http_client_read(c->client, buf, sizeof(buf))) > 0) body.append(buf, n);
    if (core::looksLikeHls(body)) {
      error = "tokovi HLS niso podprti";
      return nullptr;
    }
    url = core::firstUrlFromPlaylist(body);
    if (url.empty()) {
      error = "seznam nima naslova";
      return nullptr;
    }
  }
  error = "preveč preusmeritev";
  return nullptr;
}

// Počaka na fokus in odda zvok; false, če je predvajanje preklicano.
bool output(uint32_t gen, const void* pcm, size_t bytes, uint32_t rate, int channels) {
  while (gen == generation) {
    if (audio::write(audio::Source::RADIO, pcm, bytes, rate, channels)) {
      lastAudioUs = esp_timer_get_time();
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  return false;
}

void decodeLoop(Ring& ring, bool aac, int bitrate, uint32_t gen) {
  std::vector<uint8_t> in(16 * 1024);
  size_t have = 0;
  std::vector<int16_t> pcm(2304);
  HMP3Decoder mp3 = aac ? nullptr : MP3InitDecoder();
  std::unique_ptr<bell::AACDecoder> aacDec = aac ? std::make_unique<bell::AACDecoder>() : nullptr;
  if (!aac && !mp3) return;
  bool announced = false;
  auto announce = [&](uint32_t rate) {
    if (announced) return;
    announced = true;
    char s[64];
    int n = snprintf(s, sizeof(s), "%s %.1f kHz", aac ? "AAC" : "MP3", rate / 1000.0);
    if (bitrate > 0) snprintf(s + n, sizeof(s) - n, ", %d kb/s", bitrate);
    setStatus(gen, s);
  };

  int64_t started = esp_timer_get_time();
  while (gen == generation && ring.size() < PREBUFFER && !ring.finished() &&
         esp_timer_get_time() - started < 5000000)
    vTaskDelay(pdMS_TO_TICKS(20));

  while (gen == generation) {
    if (have < in.size() / 2) have += ring.pop(in.data() + have, in.size() - have);
    if (have < 2048 && !ring.finished()) continue;
    if (have == 0) break;
    size_t used = 0;
    if (!aac) {
      int offset = MP3FindSyncWord(in.data(), static_cast<int>(have));
      if (offset < 0) {
        used = have > 1 ? have - 1 : have;
      } else {
        unsigned char* p = in.data() + offset;
        int left = static_cast<int>(have) - offset;
        int err = MP3Decode(mp3, &p, &left, pcm.data(), 0);
        used = have - left;
        if (err == ERR_MP3_NONE) {
          MP3FrameInfo info;
          MP3GetLastFrameInfo(mp3, &info);
          announce(info.samprate);
          if (!output(gen, pcm.data(), info.outputSamps * 2, info.samprate, info.nChans)) break;
        } else if (err == ERR_MP3_INDATA_UNDERFLOW) {
          used = offset;
          if (ring.finished()) break;
          if (used == 0 && have >= in.size() / 2) used = 1;
          have -= used;
          memmove(in.data(), in.data() + used, have);
          have += ring.pop(in.data() + have, in.size() - have);
          continue;
        } else if (err != ERR_MP3_MAINDATA_UNDERFLOW) {
          used = offset + 1;
        }
      }
    } else {
      int rate = 0;
      size_t frame = core::adtsFrame(in.data(), have, rate);
      if (frame == 0 || frame > in.size() / 2) {
        used = 1;
      } else if (frame > have) {
        if (ring.finished()) break;
        have += ring.pop(in.data() + have, in.size() - have);
        continue;
      } else {
        uint32_t inLen = frame, outLen = 0;
        uint8_t* out = aacDec->decode(in.data(), inLen, outLen);
        used = frame;
        if (out && outLen) {
          // HE-AAC (SBR) vrne dvakrat več vzorcev pri dvojni frekvenci
          uint32_t realRate = outLen / 4 > 1024 ? rate * 2 : rate;
          announce(realRate);
          if (!output(gen, out, outLen, realRate, 2)) break;
        }
      }
    }
    used = std::min(used, have);
    have -= used;
    memmove(in.data(), in.data() + used, have);
  }
  if (mp3) MP3FreeDecoder(mp3);
}

void playOnce(const std::string& url, uint32_t gen, std::string& error) {
  std::shared_ptr<Connection> conn = openStream(url, gen, error);
  if (!conn || gen != generation) return;
  const std::string& type = conn->headers.contentType;
  bool aac = type.find("aac") != std::string::npos;
  if (!aac && type.find("ogg") != std::string::npos) {
    error = "format Ogg ni podprt";
    return;
  }
  auto ring = std::make_shared<Ring>();

  esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
  cfg.stack_size = 8 * 1024;
  cfg.prio = 5;
  cfg.thread_name = "radio_net";
  esp_pthread_set_cfg(&cfg);
  std::thread reader([conn, ring, gen] {
    core::IcyFilter icy;
    icy.reset(conn->headers.icyInterval);
    std::vector<uint8_t> buf(2048);
    int idle = 0;
    while (!ring->cancel && gen == generation) {
      int n = esp_http_client_read(conn->client, reinterpret_cast<char*>(buf.data()), buf.size());
      if (n == -ESP_ERR_HTTP_EAGAIN && ++idle < 2) continue;
      if (n <= 0) break;
      idle = 0;
      bool ok = icy.feed(
          buf.data(), n, [&](const uint8_t* p, size_t len) { return ring->push(p, len); },
          [&](const std::string& t) {
            std::lock_guard<std::mutex> l(mx);
            if (gen == generation) shared.title = t;
          });
      if (!ok) break;
    }
    ring->finish();
  });

  decodeLoop(*ring, aac, conn->headers.icyBitrate, gen);
  ring->cancel = true;
  ring->cv.notify_all();
  reader.join();
  if (gen == generation) error = "tok se je prekinil";
}

void radioTask(void*) {
  int backoff = 1;
  uint32_t seen = 0;
  for (;;) {
    std::string url;
    uint32_t gen;
    {
      std::lock_guard<std::mutex> l(mx);
      url = wantedUrl;
      gen = generation;
    }
    if (url.empty()) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    if (gen != seen) backoff = 1;
    seen = gen;
    setStatus(gen, "povezujem...");
    std::string error;
    int64_t before = lastAudioUs;
    try {
      playOnce(url, gen, error);
    } catch (const std::exception& e) {
      error = "premalo pomnilnika";
      ESP_LOGE(TAG, "%s", e.what());
    }
    if (gen != generation) continue;
    if (lastAudioUs != before) backoff = 1;
    ESP_LOGW(TAG, "%s", error.c_str());
    setStatus(gen, error + " - ponovni poskus");
    for (int i = 0; i < backoff * 20 && gen == generation; i++) vTaskDelay(pdMS_TO_TICKS(50));
    backoff = std::min(backoff * 2, 16);
  }
}

}  // namespace

void init() { xTaskCreatePinnedToCore(radioTask, "radio", 12 * 1024, nullptr, 5, nullptr, 1); }

void play(const std::string& url) {
  std::lock_guard<std::mutex> l(mx);
  wantedUrl = url;
  generation++;
  lastAudioUs = esp_timer_get_time();
  shared = {true, "", "povezujem..."};
}

void stop() {
  std::lock_guard<std::mutex> l(mx);
  wantedUrl.clear();
  generation++;
  shared = {};
}

State state() {
  std::lock_guard<std::mutex> l(mx);
  return shared;
}

int64_t msSinceAudio() { return (esp_timer_get_time() - lastAudioUs) / 1000; }

}  // namespace radio
