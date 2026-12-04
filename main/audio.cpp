#include "audio.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

#include "board.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

namespace audio {
namespace {

const char* TAG = "audio";
constexpr uint32_t TONE_RATE = 44100;

esp_codec_dev_handle_t codec;
std::mutex codecMutex;
std::atomic<Source> current{Source::NONE};
std::atomic<bool> overlay{false};
std::atomic<int> masterVolume{50}, overrideVolume{-1}, overlayVolume{60};
std::atomic<int64_t> lastWriteUs{0};
uint32_t openRate = 0;
int appliedVolume = -1;
bool speakerOn = false;
QueueHandle_t chimes;

struct Chime {
  bool beep;
  int volume;
};

// Klicati z zaklenjenim codecMutex.
bool prepare(uint32_t rate, int volume) {
  if (openRate != rate) {
    if (openRate) esp_codec_dev_close(codec);
    openRate = 0;
    esp_codec_dev_sample_info_t fs = {};
    fs.bits_per_sample = 16;
    fs.channel = 2;
    fs.sample_rate = rate;
    if (esp_codec_dev_open(codec, &fs) != ESP_CODEC_DEV_OK) {
      ESP_LOGE(TAG, "ne morem odpreti kodeka pri %u Hz", (unsigned)rate);
      return false;
    }
    openRate = rate;
    appliedVolume = -1;
  }
  if (volume != appliedVolume) {
    esp_codec_dev_set_out_vol(codec, volume);
    appliedVolume = volume;
  }
  if (!speakerOn) {
    board::speakerEnable(true);
    speakerOn = true;
  }
  lastWriteUs = esp_timer_get_time();
  return true;
}

void writeStereo(const int16_t* pcm, size_t frames) {
  esp_codec_dev_write(codec, const_cast<int16_t*>(pcm), frames * 4);
}

// En ton s kratkim vzponom in iztekom; stopFn omogoča prekinitev.
template <typename Stop>
void tone(float hz, int ms, int volume, Stop stop) {
  static int16_t buf[512];  // uporablja samo opravilo "tones"
  const int total = TONE_RATE * ms / 1000;
  const int fade = TONE_RATE / 100;
  for (int pos = 0; pos < total && !stop();) {
    int n = std::min(256, total - pos);
    for (int i = 0; i < n; i++, pos++) {
      float env = std::min(1.0f, std::min(pos, total - pos) / static_cast<float>(fade));
      int16_t v = hz > 0 ? static_cast<int16_t>(sinf(2.0f * static_cast<float>(M_PI) * hz * pos / TONE_RATE) * 14000 * env) : 0;
      buf[2 * i] = buf[2 * i + 1] = v;
    }
    std::lock_guard<std::mutex> lock(codecMutex);
    if (!prepare(TONE_RATE, volume)) return;
    writeStereo(buf, n);
  }
}

void toneTask(void*) {
  for (;;) {
    Chime c;
    if (xQueueReceive(chimes, &c, pdMS_TO_TICKS(50)) == pdTRUE) {
      overlay = true;
      overlayVolume = c.volume;
      auto never = [] { return false; };
      if (c.beep) {
        for (int i = 0; i < 3; i++) {
          tone(1760, 120, c.volume, never);
          tone(0, 90, c.volume, never);
        }
      } else {
        tone(880, 180, c.volume, never);
        tone(1108.7f, 180, c.volume, never);
        tone(1318.5f, 420, c.volume, never);
      }
      tone(0, 80, c.volume, never);
      overlay = false;
    } else if (current == Source::ALARM) {
      int v = overrideVolume >= 0 ? overrideVolume.load() : masterVolume.load();
      auto stop = [] { return current != Source::ALARM; };
      for (int i = 0; i < 4 && !stop(); i++) {
        tone(1568, 110, v, stop);
        tone(0, 80, v, stop);
      }
      tone(0, 500, v, stop);
    }
  }
}

}  // namespace

void init() {
  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan.auto_clear = true;
  chan.dma_desc_num = 8;
  chan.dma_frame_num = 256;
  i2s_chan_handle_t tx;
  ESP_ERROR_CHECK(i2s_new_channel(&chan, &tx, nullptr));
  i2s_std_config_t std = {};
  std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(TONE_RATE);
  std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  std.gpio_cfg.mclk = board::I2S_MCLK;
  std.gpio_cfg.bclk = board::I2S_BCLK;
  std.gpio_cfg.ws = board::I2S_WS;
  std.gpio_cfg.dout = board::I2S_DOUT;
  std.gpio_cfg.din = GPIO_NUM_NC;
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx, &std));
  ESP_ERROR_CHECK(i2s_channel_enable(tx));

  audio_codec_i2s_cfg_t i2sCfg = {};
  i2sCfg.port = I2S_NUM_0;
  i2sCfg.tx_handle = tx;
  const audio_codec_data_if_t* data = audio_codec_new_i2s_data(&i2sCfg);
  audio_codec_i2c_cfg_t i2cCfg = {};
  i2cCfg.port = I2C_NUM_0;
  i2cCfg.addr = ES8311_CODEC_DEFAULT_ADDR;
  i2cCfg.bus_handle = board::i2cBus();
  const audio_codec_ctrl_if_t* ctrl = audio_codec_new_i2c_ctrl(&i2cCfg);
  es8311_codec_cfg_t es = {};
  es.ctrl_if = ctrl;
  es.gpio_if = audio_codec_new_gpio();
  es.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
  es.pa_pin = -1;  // ojačevalnik vklaplja TCA9554
  es.use_mclk = true;
  es.hw_gain.pa_gain = 6;
  const audio_codec_if_t* codecIf = es8311_codec_new(&es);
  esp_codec_dev_cfg_t dev = {};
  dev.dev_type = ESP_CODEC_DEV_TYPE_OUT;
  dev.codec_if = codecIf;
  dev.data_if = data;
  codec = esp_codec_dev_new(&dev);
  ESP_ERROR_CHECK(codec ? ESP_OK : ESP_FAIL);

  chimes = xQueueCreate(4, sizeof(Chime));
  xTaskCreatePinnedToCore(toneTask, "tones", 4096, nullptr, 6, nullptr, 1);
}

void claim(Source s) { current = s; }
void release(Source s) { current.compare_exchange_strong(s, Source::NONE); }
Source focus() { return current; }

bool write(Source s, const void* pcm, size_t bytes, uint32_t rate, int channels) {
  if (current != s || overlay) return false;
  const int16_t* in = static_cast<const int16_t*>(pcm);
  size_t frames = bytes / 2 / channels;
  while (frames > 0) {
    size_t n = std::min<size_t>(frames, 256);
    {
      std::lock_guard<std::mutex> lock(codecMutex);
      if (current != s) return true;  // fokus izgubljen sredi bloka: ostanek zavržemo
      int v = overrideVolume >= 0 ? overrideVolume.load() : masterVolume.load();
      if (!prepare(rate, v)) return true;
      if (channels == 2) {
        writeStereo(in, n);
      } else {
        int16_t stereo[512];
        for (size_t i = 0; i < n; i++) stereo[2 * i] = stereo[2 * i + 1] = in[i];
        writeStereo(stereo, n);
      }
    }
    in += n * channels;
    frames -= n;
  }
  return true;
}

void setVolume(int p) { masterVolume = std::clamp(p, 0, 100); }
void setOverrideVolume(int p) { overrideVolume = p < 0 ? -1 : std::min(p, 100); }

void chime(bool beep, int volume) {
  Chime c{beep, std::clamp(volume, 0, 100)};
  xQueueSend(chimes, &c, 0);
}

void idle() {
  std::lock_guard<std::mutex> lock(codecMutex);
  if (speakerOn && esp_timer_get_time() - lastWriteUs > 4000000) {
    board::speakerEnable(false);
    speakerOn = false;
  }
}

}  // namespace audio
