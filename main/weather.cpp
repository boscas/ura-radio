#include "weather.h"

#include <mutex>
#include <string>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"

namespace weather {
namespace {

const char* TAG = "weather";
constexpr int64_t REFRESH_MS = 30 * 60 * 1000, RETRY_MS = 2 * 60 * 1000;

std::mutex mx;
std::string place;
double lat = 0, lon = 0;
bool configuredFlag = false, dirty = false;
uint32_t generation = 0;  // menjava kraja razveljavi odgovor, ki je že na poti
core::Forecast forecast;
std::string error;
int64_t lastOkMs = 0, lastTryMs = 0;

int64_t nowMs() { return esp_timer_get_time() / 1000; }

bool fetch(const std::string& url, std::string& body, std::string& err) {
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.timeout_ms = 8000;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.user_agent = "UraRadio/1.0";
  esp_http_client_handle_t h = esp_http_client_init(&cfg);
  if (!h) {
    err = "neveljaven naslov";
    return false;
  }
  bool ok = false;
  if (esp_http_client_open(h, 0) != ESP_OK) {
    err = "ni povezave";
  } else {
    esp_http_client_fetch_headers(h);
    int status = esp_http_client_get_status_code(h);
    if (status != 200) {
      err = "strežnik je vrnil " + std::to_string(status);
    } else {
      char buf[512];
      int n;
      while (body.size() < 16 * 1024 && (n = esp_http_client_read(h, buf, sizeof(buf))) > 0) body.append(buf, n);
      ok = !body.empty();
      if (!ok) err = "prazen odgovor";
    }
  }
  esp_http_client_close(h);
  esp_http_client_cleanup(h);
  return ok;
}

void weatherTask(void*) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(1000));
    std::string url;
    uint32_t gen = 0;
    {
      std::lock_guard<std::mutex> l(mx);
      if (!configuredFlag) continue;
      int64_t now = nowMs();
      int64_t wait = lastOkMs == lastTryMs ? REFRESH_MS : RETRY_MS;  // po uspehu 30 min, po neuspehu 2 min
      bool due = dirty || lastTryMs == 0 || now - lastTryMs >= wait;
      if (!due || !net::state().connected) continue;
      dirty = false;
      lastTryMs = now;
      gen = generation;
      url = core::weatherUrl(lat, lon);
    }
    std::string body, err;
    core::Forecast f;
    bool ok = fetch(url, body, err);
    if (ok) {
      core::json j = core::json::parse(body, nullptr, false);
      if (j.is_discarded()) {
        ok = false;
        err = "neveljaven odgovor";
      } else {
        err = core::parseForecast(j, f);
        ok = err.empty();
      }
    }
    std::lock_guard<std::mutex> l(mx);
    if (gen != generation) continue;  // kraj je bil medtem spremenjen
    if (ok) {
      forecast = f;
      error.clear();
      lastOkMs = lastTryMs;
      ESP_LOGI(TAG, "%d °C, koda %d", f.temp, f.code);
    } else {
      error = err;  // stari podatki ostanejo, dokler niso starejši od treh ur
      ESP_LOGW(TAG, "%s", err.c_str());
    }
  }
}

}  // namespace

void init() { xTaskCreatePinnedToCore(weatherTask, "weather", 10 * 1024, nullptr, 3, nullptr, 0); }

void configure(const std::string& name, double la, double lo) {
  std::lock_guard<std::mutex> l(mx);
  if (name == place && la == lat && lo == lon) return;
  place = name;
  lat = la;
  lon = lo;
  configuredFlag = !name.empty();
  generation++;
  dirty = true;
  forecast = {};
  error.clear();
  lastOkMs = lastTryMs = 0;
}

State state() {
  std::lock_guard<std::mutex> l(mx);
  State s;
  s.configured = configuredFlag;
  s.place = place;
  s.error = error;
  s.forecast = forecast;
  if (lastOkMs) s.ageMin = static_cast<int>((nowMs() - lastOkMs) / 60000);
  return s;
}

}  // namespace weather
