// Prirejeno po projektu spotifyesp (github.com/sharkzor/spotifyesp, GPLv3), ki temelji na cspot.
#include "spotify.h"

#include <atomic>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include <CSpotContext.h>
#include <LoginBlob.h>
#include <SpircHandler.h>
#include <TrackPlayer.h>

#include "BellHTTPServer.h"
#include "BellLogger.h"
#include "BellTask.h"
#include "BellUtils.h"
#include "CentralAudioBuffer.h"
#include "MDNSService.h"
#include "audio.h"
#include "civetweb.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "nvs.h"

namespace spotify {
namespace {

const char* TAG = "spotify";

std::mutex mx;
State shared;
std::shared_ptr<cspot::SpircHandler> spirc;
Callbacks callbacks;
std::string name;
int bitrate = 160;
std::atomic<int> wantedVolume{-1};

struct Login {
  std::string user;
  std::vector<uint8_t> data;
};
Login stored, pendingSave;
std::atomic<bool> savePending{false}, erasePending{false}, running{false};

// Prijava drugega računa preživi ponovni zagon v pomnilniku RTC.
struct Handover {
  uint32_t magic;
  int authType;
  uint16_t len;
  char user[96];
  uint8_t data[1024];
};
constexpr uint32_t HANDOVER_MAGIC = 0x55524131;
RTC_NOINIT_ATTR Handover handover;

void loadLogin() {
  nvs_handle_t h;
  if (nvs_open("spotify", NVS_READONLY, &h) != ESP_OK) return;
  char user[96];
  size_t ulen = sizeof(user), dlen = 0;
  if (nvs_get_str(h, "user", user, &ulen) == ESP_OK && nvs_get_blob(h, "data", nullptr, &dlen) == ESP_OK && dlen) {
    stored.data.resize(dlen);
    if (nvs_get_blob(h, "data", stored.data.data(), &dlen) == ESP_OK) stored.user = user;
  }
  nvs_close(h);
}

void restartSoon() {
  static esp_timer_handle_t timer;
  if (timer) return;
  esp_timer_create_args_t args = {};
  args.callback = [](void*) { esp_restart(); };
  args.name = "spotify_restart";
  if (esp_timer_create(&args, &timer) == ESP_OK) esp_timer_start_once(timer, 1500 * 1000);
}

class Player : public bell::Task {
 public:
  explicit Player(std::shared_ptr<cspot::SpircHandler> h) : bell::Task("sp_player", 8 * 1024, 5, 0), handler(h) {
    buffer = std::make_shared<bell::CentralAudioBuffer>(128);
    handler->getTrackPlayer()->setDataCallback([this](uint8_t* data, size_t bytes, std::string_view id) {
      return buffer->writePCM(data, bytes, std::hash<std::string_view>()(id));
    });
    handler->setEventHandler([this](std::unique_ptr<cspot::SpircHandler::Event> e) { onEvent(*e); });
    startTask();
  }

 private:
  std::shared_ptr<cspot::SpircHandler> handler;
  std::shared_ptr<bell::CentralAudioBuffer> buffer;
  std::atomic<bool> paused{true}, playlistEnd{false};
  std::atomic<uint32_t> flushes{0};

  void flush() {
    flushes++;
    buffer->clearBuffer();
  }

  void onEvent(cspot::SpircHandler::Event& e) {
    using T = cspot::SpircHandler::EventType;
    switch (e.eventType) {
      case T::PLAY_PAUSE: {
        bool p = std::get<bool>(e.data);
        paused = p;
        {
          std::lock_guard<std::mutex> l(mx);
          shared.playing = !p;
        }
        if (!p && callbacks.playbackStarted) callbacks.playbackStarted();
        break;
      }
      case T::PLAYBACK_START:
        paused = true;
        playlistEnd = false;
        flush();
        break;
      case T::FLUSH:
      case T::SEEK:
        flush();
        break;
      case T::DISC: {
        paused = true;
        flush();
        std::lock_guard<std::mutex> l(mx);
        shared.playing = false;
        break;
      }
      case T::DEPLETED:
        playlistEnd = true;
        break;
      case T::VOLUME:
        if (callbacks.volume) callbacks.volume((std::get<int>(e.data) * 100 + 32767) / 65535);
        break;
      case T::TRACK_INFO: {
        auto info = std::get<cspot::TrackInfo>(e.data);
        std::lock_guard<std::mutex> l(mx);
        shared.track = info.name;
        shared.artist = info.artist;
        break;
      }
      default:
        break;
    }
  }

  void runTask() override {
    size_t lastHash = 0;
    for (;;) {
      if (paused) {
        BELL_SLEEP_MS(20);
        continue;
      }
      auto* chunk = buffer->readChunk();
      if (!chunk || chunk->pcmSize == 0) {
        if (playlistEnd.exchange(false)) handler->notifyAudioEnded();
        BELL_SLEEP_MS(10);
        continue;
      }
      if (lastHash != chunk->trackHash) {
        lastHash = chunk->trackHash;
        handler->notifyAudioReachedPlayback();
      }
      uint32_t epoch = flushes;
      // Brez fokusa (npr. med obvestilom) počakamo, da blok ne propade.
      while (!audio::write(audio::Source::SPOTIFY, chunk->pcmData, chunk->pcmSize, 44100, 2) && !paused &&
             flushes == epoch)
        BELL_SLEEP_MS(20);
    }
  }
};

void serveZeroconf(std::shared_ptr<cspot::LoginBlob> blob, std::shared_ptr<std::atomic<bool>> gotBlob) {
  auto server = std::make_shared<bell::BellHTTPServer>(8080);
  static std::shared_ptr<bell::BellHTTPServer> keep;
  keep = server;
  auto* raw = server.get();
  server->registerGet("/spotify_info", [raw, blob](struct mg_connection*) {
    return raw->makeJsonResponse(blob->buildZeroconfInfo());
  });
  server->registerPost("/spotify_info", [raw, blob, gotBlob](struct mg_connection* conn) {
    std::string reply = R"({"status":101,"spotifyError":0,"statusString":"ERROR-OK"})";
    auto info = mg_get_request_info(conn);
    if (info->content_length <= 0 || info->content_length > 8192) return raw->makeJsonResponse(reply);
    std::string body(info->content_length, 0);
    size_t got = 0;
    while (got < body.size()) {
      int n = mg_read(conn, body.data() + got, body.size() - got);
      if (n <= 0) break;
      got += n;
    }
    body.resize(got);
    mg_header hd[16];
    int num = mg_split_form_urlencoded(body.data(), hd, 16);
    std::map<std::string, std::string> query;
    for (int i = 0; i < num; i++) query[hd[i].name] = hd[i].value;
    try {
      auto prevUser = blob->username;
      auto prevData = blob->authData;
      int prevType = blob->authType;
      blob->loadZeroconfQuery(query);
      if (running) {
        if (blob->username != prevUser && blob->username.size() < sizeof(handover.user) &&
            blob->authData.size() <= sizeof(handover.data)) {
          handover.magic = HANDOVER_MAGIC;
          handover.authType = blob->authType;
          handover.len = blob->authData.size();
          memcpy(handover.user, blob->username.c_str(), blob->username.size() + 1);
          memcpy(handover.data, blob->authData.data(), blob->authData.size());
          restartSoon();
        } else {
          blob->username = prevUser;
          blob->authData = prevData;
          blob->authType = prevType;
        }
      }
      *gotBlob = true;
    } catch (const std::exception& e) {
      ESP_LOGE(TAG, "prijava ni uspela: %s", e.what());
      reply = R"({"status":303,"spotifyError":0,"statusString":"ERROR-INVALID-ARGUMENTS"})";
    }
    return raw->makeJsonResponse(reply);
  });
  bell::MDNSService::registerService(blob->getDeviceName(), "_spotify-connect", "_tcp", "", 8080,
                                     {{"VERSION", "1.0"}, {"CPath", "/spotify_info"}, {"Stack", "SP"}});
}

void spotifyTask(void*) {
  auto blob = std::make_shared<cspot::LoginBlob>(name);
  auto gotBlob = std::make_shared<std::atomic<bool>>(false);
  bool usingStored = false;
  if (handover.magic == HANDOVER_MAGIC && handover.len <= sizeof(handover.data)) {
    handover.user[sizeof(handover.user) - 1] = 0;
    blob->username = handover.user;
    blob->authType = handover.authType;
    blob->authData.assign(handover.data, handover.data + handover.len);
    *gotBlob = true;
  } else if (!stored.user.empty()) {
    blob->username = stored.user;
    blob->authData = stored.data;
    blob->authType = AuthenticationType_AUTHENTICATION_STORED_SPOTIFY_CREDENTIALS;
    *gotBlob = true;
    usingStored = true;
  }
  handover.magic = 0;
  serveZeroconf(blob, gotBlob);
  while (!*gotBlob) BELL_SLEEP_MS(500);

  // Brez interneta se ura ne sme ponovno zaganjati: poskušamo z vse daljšim premorom.
  std::shared_ptr<cspot::Context> ctx;
  std::vector<uint8_t> credentials;
  for (int wait = 2;; wait = wait < 60 ? wait * 2 : 60) {
    try {
      ctx = cspot::Context::createFromBlob(blob);
      ctx->config.audioFormat = bitrate == 96    ? AudioFormat_OGG_VORBIS_96
                                : bitrate == 320 ? AudioFormat_OGG_VORBIS_320
                                                 : AudioFormat_OGG_VORBIS_160;
      ctx->session->connectWithRandomAp();
      credentials = ctx->session->authenticate(blob);
      break;
    } catch (const std::exception& e) {
      ESP_LOGE(TAG, "povezava ni uspela: %s", e.what());
      BELL_SLEEP_MS(wait * 1000);
    }
  }
  if (credentials.empty()) {
    ESP_LOGE(TAG, "Spotify je zavrnil prijavo");
    if (usingStored) {
      erasePending = true;
      BELL_SLEEP_MS(2000);
      esp_restart();
    }
    vTaskDelete(nullptr);
  }
  ctx->config.authData = credentials;
  if (!usingStored || credentials != stored.data) {
    pendingSave = {blob->username, credentials};
    savePending = true;
  }
  try {
    auto handler = std::make_shared<cspot::SpircHandler>(ctx);
    static std::shared_ptr<Player> player;
    player = std::make_shared<Player>(handler);
    running = true;
    ctx->session->startTask();
    {
      std::lock_guard<std::mutex> l(mx);
      spirc = handler;
      shared.connected = true;
    }
    for (;;) {
      ctx->session->handlePacket();
      int v = wantedVolume.exchange(-1);
      if (v >= 0) handler->setRemoteVolume(v * 65535 / 100);
    }
  } catch (const std::exception& e) {
    ESP_LOGE(TAG, "seja se je končala: %s", e.what());
    BELL_SLEEP_MS(5000);
    esp_restart();
  }
}

std::shared_ptr<cspot::SpircHandler> current() {
  std::lock_guard<std::mutex> l(mx);
  return spirc;
}

}  // namespace

void start(const std::string& deviceName, int kbps, Callbacks cb) {
  static bool started;
  if (started) return;
  started = true;
  name = deviceName;
  bitrate = kbps;
  callbacks = std::move(cb);
  loadLogin();
  bell::setDefaultLogger();
  BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(spotifyTask, "cspot", 32 * 1024, nullptr, 5, nullptr, 1,
                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (ok != pdPASS) ESP_LOGE(TAG, "ni pomnilnika za opravilo");
}

State state() {
  std::lock_guard<std::mutex> l(mx);
  return shared;
}

void pause() {
  if (auto h = current(); h && state().playing) h->setPause(true);
}
void toggle() {
  if (auto h = current()) h->setPause(state().playing);
}
void next() {
  if (auto h = current()) h->nextSong();
}
void previous() {
  if (auto h = current()) h->previousSong();
}
void setVolume(int percent) {
  if (current()) wantedVolume = percent;  // pošlje opravilo seje
}

void persist() {
  bool erase = erasePending.exchange(false), save = savePending.exchange(false);
  if (!erase && !save) return;
  nvs_handle_t h;
  if (nvs_open("spotify", NVS_READWRITE, &h) != ESP_OK) return;
  if (save) {
    nvs_set_str(h, "user", pendingSave.user.c_str());
    nvs_set_blob(h, "data", pendingSave.data.data(), pendingSave.data.size());
  }
  if (erase) nvs_erase_all(h);
  nvs_commit(h);
  nvs_close(h);
}

void logout() { erasePending = true; }

}  // namespace spotify
