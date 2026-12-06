// Ura Radio: glavna logika (budilke, opomniki, preklapljanje virov zvoka).
#include <sys/time.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include "audio.h"
#include "board.h"
#include "core/api.h"
#include "core/schedule.h"
#include "display.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_pthread.h"
#include "esp_spiffs.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"
#include "nvs_flash.h"
#include "radio.h"
#include "spotify.h"
#include "weather.h"
#include "ui/app_api.h"
#include "web.h"

namespace {

const char* TAG = "ura";
core::Store store("/data");
core::Scheduler scheduler;  // uporablja samo glavno opravilo

// Ukazi iz zaslona in spleta se izvedejo v glavnem opravilu.
std::mutex queueMx;
std::deque<std::function<void()>> queue;
void post(std::function<void()> f) {
  std::lock_guard<std::mutex> l(queueMx);
  queue.push_back(std::move(f));
}

std::mutex stateMx;  // ščiti spodnje podatke, ki jih berejo druga opravila
app::Alert alert;
int stationId = 0;
std::string stationName;
int volume = 50, battery = -1;
time_t nextAlarm = 0;
std::atomic<bool> restartNeeded{false};

// stanje, ki ga uporablja samo glavno opravilo
struct Ringing {
  bool active = false, radio = false;
  core::Alarm alarm;
  int64_t startedMs = 0;
} ringing;
std::deque<core::Fire> reminders;
core::Fire shownReminder;
bool showingReminder = false;
int64_t reminderShownMs = 0, lastChimeMs = 0;
int64_t volumeDirtyMs = 0, restartAtMs = 0, brightnessDirtyMs = 0;
std::atomic<int64_t> sleepEndMs{0};  // konec časovnika "zaspi" (nowMs), 0 = ni nastavljen
bool sleepFading = false;            // samo glavno opravilo
constexpr int64_t SLEEP_FADE_MS = 20000;

int64_t nowMs() { return esp_timer_get_time() / 1000; }
bool timeValid() { return time(nullptr) > 1750000000; }

bool quietNow() {
  time_t t = time(nullptr);
  struct tm tm_;
  localtime_r(&t, &tm_);
  std::lock_guard<std::recursive_mutex> l(store.mutex);
  return core::inTimeRange(store.data.settings.quietFrom, store.data.settings.quietTo, tm_.tm_hour, tm_.tm_min);
}

bool findStation(int id, core::Station& out) {
  std::lock_guard<std::recursive_mutex> l(store.mutex);
  if (store.data.stations.empty()) return false;
  for (const auto& s : store.data.stations)
    if (s.id == id) {
      out = s;
      return true;
    }
  out = store.data.stations.front();
  return true;
}

void startRadio(int id) {
  core::Station s;
  {
    std::lock_guard<std::mutex> l(stateMx);
    if (id == 0) id = stationId;
  }
  if (!findStation(id, s)) return;
  {
    std::lock_guard<std::mutex> l(stateMx);
    stationId = s.id;
    stationName = s.name;
  }
  spotify::pause();
  audio::claim(audio::Source::RADIO);
  radio::play(s.url);
}

void stopRadio() {
  radio::stop();
  audio::release(audio::Source::RADIO);
}

void stepRadio(int dir) {
  int id = 0;
  {
    std::lock_guard<std::recursive_mutex> l(store.mutex);
    const auto& v = store.data.stations;
    if (v.empty()) return;
    int cur;
    {
      std::lock_guard<std::mutex> s(stateMx);
      cur = stationId;
    }
    size_t i = 0;
    while (i < v.size() && v[i].id != cur) i++;
    if (i == v.size()) i = 0;
    id = v[(i + v.size() + dir) % v.size()].id;
  }
  startRadio(id);
}

void applyVolume(int v, bool toSpotify) {
  v = std::clamp(v, 0, 100);
  {
    std::lock_guard<std::mutex> l(stateMx);
    volume = v;
  }
  audio::setVolume(v);
  if (toSpotify) spotify::setVolume(v);
  volumeDirtyMs = nowMs();
}

void publishAlert(bool isAlarm, const std::string& title, const std::string& text) {
  std::lock_guard<std::mutex> l(stateMx);
  alert = {true, isAlarm, alert.serial + 1, title, text};
}

void clearAlert() {
  std::lock_guard<std::mutex> l(stateMx);
  alert.active = false;
}

void silenceAlarm() {
  if (!ringing.active) return;
  ringing.active = false;
  if (ringing.radio) stopRadio();
  audio::release(audio::Source::ALARM);
  audio::setOverrideVolume(-1);
  clearAlert();
}

void setSleepTimer(int minutes) {
  if (sleepFading) {
    audio::setOverrideVolume(-1);
    sleepFading = false;
  }
  sleepEndMs = minutes > 0 ? nowMs() + minutes * 60000LL : 0;
}

// Zadnjih 20 s glasnost enakomerno pade, nato se radio in Spotify ustavita.
void runSleepTimer() {
  int64_t end = sleepEndMs;
  if (!end) return;
  if (ringing.active) {  // budilka ima prednost
    sleepEndMs = 0;
    sleepFading = false;
    return;
  }
  int64_t left = end - nowMs();
  if (left > SLEEP_FADE_MS) return;
  if (left > 0) {
    int base;
    {
      std::lock_guard<std::mutex> l(stateMx);
      base = volume;
    }
    audio::setOverrideVolume(static_cast<int>(base * left / SLEEP_FADE_MS));
    sleepFading = true;
    return;
  }
  if (radio::state().playing) stopRadio();
  spotify::pause();
  audio::setOverrideVolume(-1);
  sleepFading = false;
  sleepEndMs = 0;
}

void startAlarm(const core::Alarm& a, const std::string& title) {
  silenceAlarm();
  showingReminder = false;
  spotify::pause();
  stopRadio();
  ringing = {true, a.sound == "radio", a, nowMs()};
  audio::setOverrideVolume(a.rampSec > 0 ? std::min(10, a.volume) : a.volume);
  core::Station s;
  if (ringing.radio && findStation(a.station, s)) {
    startRadio(s.id);
  } else {
    ringing.radio = false;
    audio::claim(audio::Source::ALARM);
  }
  publishAlert(true, title, a.time);
  display::wake();
}

void dismiss() {
  if (ringing.active) {
    scheduler.cancelSnooze(ringing.alarm.id);
    silenceAlarm();
  } else if (showingReminder) {
    showingReminder = false;
    clearAlert();
  }
}

void snooze() {
  if (!ringing.active) return dismiss();
  scheduler.snooze(ringing.alarm.id, time(nullptr) + ringing.alarm.snoozeMin * 60);
  silenceAlarm();
}

void pushNtfy(const std::string& url, const std::string& message) {
  esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
  cfg.stack_size = 8 * 1024;
  cfg.thread_name = "ntfy";
  esp_pthread_set_cfg(&cfg);
  std::thread([url, message] {
    esp_http_client_config_t c = {};
    c.url = url.c_str();
    c.method = HTTP_METHOD_POST;
    c.timeout_ms = 8000;
    c.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return;
    esp_http_client_set_header(h, "Content-Type", "text/plain; charset=utf-8");
    esp_http_client_set_post_field(h, message.c_str(), message.size());
    if (esp_http_client_perform(h) != ESP_OK) ESP_LOGW(TAG, "obvestila ni bilo mogoče poslati");
    esp_http_client_cleanup(h);
  }).detach();
}

void chimeFor(const core::Fire& f) {
  int v;
  {
    std::lock_guard<std::recursive_mutex> l(store.mutex);
    v = store.data.settings.notifyVolume;
  }
  if (f.sound != "none" && !quietNow()) audio::chime(f.sound == "beep", v);
  lastChimeMs = nowMs();
}

void showNextReminder() {
  if (ringing.active || showingReminder || reminders.empty()) return;
  shownReminder = reminders.front();
  reminders.pop_front();
  showingReminder = true;
  reminderShownMs = nowMs();
  publishAlert(false, shownReminder.title, shownReminder.text);
  display::wake();
  chimeFor(shownReminder);
}

void runScheduler() {
  if (!timeValid()) return;
  time_t now = time(nullptr);
  std::vector<core::Fire> fires;
  std::vector<core::Alarm> due;
  std::string ntfy;
  {
    std::lock_guard<std::recursive_mutex> l(store.mutex);
    bool changed = false;
    fires = scheduler.tick(store.data, now, changed);
    if (changed) store.saveAlarms();
    ntfy = store.data.settings.ntfyUrl;
    for (const auto& f : fires)
      if (f.type == core::Fire::ALARM)
        for (const auto& a : store.data.alarms)
          if (a.id == f.id) due.push_back(a);
    time_t next = 0;
    auto consider = [&](time_t t) {
      if (t && (!next || t < next)) next = t;
    };
    for (const auto& a : store.data.alarms) consider(core::nextAlarmTime(a, now));
    for (const auto& s : scheduler.snoozed()) consider(s.second);
    std::lock_guard<std::mutex> s(stateMx);
    nextAlarm = next;
  }
  for (const auto& f : fires) {
    if (f.type == core::Fire::REMINDER) {
      if (reminders.size() < 20) reminders.push_back(f);
      if (!ntfy.empty()) pushNtfy(ntfy, f.title + "\n" + f.text);
    }
  }
  for (const auto& a : due) startAlarm(a, a.label.empty() ? "Budilka" : a.label);
}

void runAlerts() {
  int64_t t = nowMs();
  if (ringing.active) {
    const auto& a = ringing.alarm;
    int64_t elapsed = t - ringing.startedMs;
    if (a.rampSec > 0) {
      int start = std::min(10, a.volume);
      int v = start + static_cast<int>((a.volume - start) * std::min<int64_t>(elapsed, a.rampSec * 1000) / (a.rampSec * 1000));
      audio::setOverrideVolume(v);
    }
    // Radio ne igra? Budilka mora zvoniti v vsakem primeru.
    if (ringing.radio && (radio::msSinceAudio() > 12000 || audio::focus() != audio::Source::RADIO)) {
      stopRadio();
      ringing.radio = false;
      audio::claim(audio::Source::ALARM);
    }
    if (!ringing.radio && audio::focus() != audio::Source::ALARM) audio::claim(audio::Source::ALARM);
    if (elapsed > 20 * 60 * 1000) silenceAlarm();
  } else if (showingReminder) {
    bool persistent = shownReminder.persistent;
    if (persistent && t - lastChimeMs > 30000 && t - reminderShownMs < 10 * 60 * 1000) chimeFor(shownReminder);
    if (t - reminderShownMs > (persistent ? 60 : 5) * 60 * 1000) dismiss();
  }
  showNextReminder();
}

void applyBrightness() {
  static int applied = -1;
  int target;
  {
    std::lock_guard<std::recursive_mutex> l(store.mutex);
    const auto& s = store.data.settings;
    target = s.brightness;
    if (timeValid()) {
      time_t now = time(nullptr);
      struct tm tm_;
      localtime_r(&now, &tm_);
      if (core::inTimeRange(s.nightFrom, s.nightTo, tm_.tm_hour, tm_.tm_min)) target = s.nightBrightness;
    }
    if (display::recentlyTouched() || ringing.active || showingReminder) target = s.brightness;
  }
  if (target != applied) {
    board::backlight(target);
    applied = target;
  }
}

void handleKeys() {
  static int bootDown = 0, pwrDown = 0;
  static bool pwrArmed = false;
  bool boot = gpio_get_level(board::KEY_BOOT) == 0, pwr = gpio_get_level(board::KEY_PWR) == 0;
  if (boot) {
    bootDown++;
  } else {
    if (bootDown >= 1) {
      display::wake();
      if (ringing.active) snooze();
      else if (showingReminder) dismiss();
      else if (radio::state().playing) stopRadio();
      else startRadio(0);
    }
    bootDown = 0;
  }
  if (pwr) {
    if (pwrArmed && ++pwrDown == 20) board::powerOff();  // 2 s
  } else {
    if (pwrDown > 0 && pwrDown < 20) {
      display::wake();
      dismiss();
    }
    pwrDown = 0;
    pwrArmed = true;  // šele po prvi spustitvi (ob vklopu je tipka še pritisnjena)
  }
}

void setClock(time_t epoch) {
  struct timeval tv = {epoch, 0};
  settimeofday(&tv, nullptr);
  board::rtcWrite(epoch);
}

class Hooks : public core::ApiHooks {
 public:
  core::json status() override {
    app::Snapshot s = app::snapshot();
    return {{"time", static_cast<long long>(s.now)},
            {"timeText", s.timeValid ? core::formatDateShort(core::localDay(s.now)) + " " + core::formatHm(s.now) : ""},
            {"timeValid", s.timeValid},
            {"wifi", s.wifiOk},
            {"ip", s.ip},
            {"ap", !s.apSsid.empty()},
            {"battery", s.battery},
            {"volume", s.volume},
            {"sleep", s.sleepSec},
            {"brightness", s.brightness},
            {"nightBrightness", s.nightBrightness},
            {"weather",
             {{"configured", s.weather.configured}, {"valid", s.weather.valid}, {"place", s.weather.place},
              {"temp", s.weather.temp}, {"text", s.weather.text}, {"error", s.weather.error}}},
            {"nextAlarm", s.nextAlarm ? core::formatDateShort(core::localDay(s.nextAlarm)) + " " + core::formatHm(s.nextAlarm) : ""},
            {"player",
             {{"radioPlaying", s.player.radioPlaying}, {"stationId", s.player.stationId},
              {"stationName", s.player.stationName}, {"radioTitle", s.player.radioTitle},
              {"radioStatus", s.player.radioStatus}, {"spotifyEnabled", s.player.spotifyEnabled},
              {"spotifyConnected", s.player.spotifyConnected}, {"spotifyPlaying", s.player.spotifyPlaying},
              {"track", s.player.track}, {"artist", s.player.artist}}},
            {"alert",
             {{"active", s.alert.active}, {"isAlarm", s.alert.isAlarm}, {"title", s.alert.title},
              {"text", s.alert.text}}},
            {"restartNeeded", restartNeeded.load()},
            {"version", esp_app_get_description()->version},
            {"freeRam", heap_caps_get_free_size(MALLOC_CAP_INTERNAL)}};
  }

  std::string command(const core::json& j) override {
    std::string cmd = j.at("cmd");
    auto number = [&](const char* key) { return j.contains(key) ? j.at(key).get<long long>() : 0LL; };
    if (cmd == "radio.play") app::radioPlay(number("id"));
    else if (cmd == "radio.stop") app::radioStop();
    else if (cmd == "sleep.set") {
      long long m = number("minutes");
      if (m < 0 || m > 480) return "neveljaven čas";
      app::sleepSet(static_cast<int>(m));
    } else if (cmd == "spotify.toggle") app::spotifyToggle();
    else if (cmd == "spotify.next") app::spotifyStep(1);
    else if (cmd == "spotify.prev") app::spotifyStep(-1);
    else if (cmd == "spotify.logout") post([] { spotify::logout(); restartNeeded = true; });
    else if (cmd == "volume") app::setVolume(number("value"));
    else if (cmd == "brightness") {
      long long d = j.contains("day") ? number("day") : -1, n = j.contains("night") ? number("night") : -1;
      if ((d != -1 && (d < 5 || d > 100)) || (n != -1 && (n < 0 || n > 100))) return "neveljavna svetlost";
      app::setBrightness(static_cast<int>(d), static_cast<int>(n));
    }
    else if (cmd == "alert.dismiss") app::alertDismiss();
    else if (cmd == "alert.snooze") app::alertSnooze();
    else if (cmd == "alarm.test") {
      int id = number("id");
      post([id] {
        core::Alarm found;
        bool ok = false;
        {
          std::lock_guard<std::recursive_mutex> l(store.mutex);
          for (const auto& a : store.data.alarms)
            if (a.id == id) found = a, ok = true;
        }
        if (ok) startAlarm(found, "Preizkus budilke");
      });
    } else if (cmd == "notify.test") {
      post([] { reminders.push_back({core::Fire::REMINDER, 0, "Preizkus obvestila", "Tako je videti opomnik.", "chime", false}); });
    } else if (cmd == "time.set") {
      long long epoch = number("epoch");
      if (epoch < 1750000000) return "neveljaven čas";
      post([epoch] { setClock(epoch); });
    } else if (cmd == "restart") {
      post([] { restartAtMs = nowMs() + 1000; });
    } else {
      return "neznan ukaz";
    }
    return "";
  }

  core::json wifiScan() override { return net::scan(); }

  void changed(const std::string& what) override {
    if (what == "alarms") {
      post([] {  // izklopljena ali izbrisana budilka naj ne zvoni več po dremežu
        std::lock_guard<std::recursive_mutex> l(store.mutex);
        auto pending = scheduler.snoozed();
        for (const auto& p : pending) {
          bool keep = false;
          for (const auto& a : store.data.alarms) keep = keep || (a.id == p.first && a.enabled);
          if (!keep) scheduler.cancelSnooze(p.first);
        }
      });
    }
    if (what != "settings") return;
    post([] {
      core::Settings s;
      {
        std::lock_guard<std::recursive_mutex> l(store.mutex);
        s = store.data.settings;
      }
      setenv("TZ", s.timezone.c_str(), 1);
      tzset();
      weather::configure(s.weatherName, s.weatherLat, s.weatherLon);
      applyVolume(s.volume, true);
      volumeDirtyMs = 0;
    });
  }
} hooks;

core::Settings bootSettings;

void checkRestartNeeded() {
  std::lock_guard<std::recursive_mutex> l(store.mutex);
  const auto& s = store.data.settings;
  if (s.wifiSsid != bootSettings.wifiSsid || s.wifiPass != bootSettings.wifiPass ||
      s.deviceName != bootSettings.deviceName || s.spotifyEnabled != bootSettings.spotifyEnabled ||
      s.spotifyBitrate != bootSettings.spotifyBitrate)
    restartNeeded = true;
}

}  // namespace

namespace app {

Snapshot snapshot() {
  Snapshot s;
  s.now = time(nullptr);
  s.timeValid = ::timeValid();
  net::State n = net::state();
  s.wifiOk = n.connected;
  s.ip = n.ip;
  s.apSsid = n.apSsid;
  s.apPass = n.apPass;
  radio::State r = radio::state();
  spotify::State sp = spotify::state();
  weather::State wx = weather::state();
  {
    std::lock_guard<std::recursive_mutex> l(store.mutex);
    s.alarms = store.data.alarms;
    s.events = store.data.events;
    s.dataVersion = store.version;
    s.stations = store.data.stations;
    s.deviceName = store.data.settings.deviceName;
    s.brightness = store.data.settings.brightness;
    s.nightBrightness = store.data.settings.nightBrightness;
    s.player.spotifyEnabled = store.data.settings.spotifyEnabled;
  }
  std::lock_guard<std::mutex> l(stateMx);
  s.volume = volume;
  s.battery = ::battery;
  s.alert = alert;
  s.nextAlarm = ::nextAlarm;
  {
    int64_t end = sleepEndMs;
    s.sleepSec = end ? static_cast<int>(std::max<int64_t>(0, (end - nowMs() + 999) / 1000)) : 0;
  }
  s.player.radioPlaying = r.playing;
  s.player.radioTitle = r.title;
  s.player.radioStatus = r.status;
  s.player.stationId = stationId;
  s.player.stationName = stationName;
  s.player.spotifyConnected = sp.connected;
  s.player.spotifyPlaying = sp.playing;
  s.player.track = sp.track;
  s.player.artist = sp.artist;
  s.weather.configured = wx.configured;
  s.weather.place = wx.place;
  s.weather.error = wx.error;
  s.weather.valid = wx.configured && wx.forecast.valid && wx.ageMin >= 0 && wx.ageMin < 180;  // starejše od 3 ur ne kažemo
  if (s.weather.valid) {
    s.weather.temp = wx.forecast.temp;
    s.weather.text = core::weatherText(wx.forecast.code);
    for (size_t i = 0; i < wx.forecast.days.size() && i < 3; i++) {
      const auto& d = wx.forecast.days[i];
      std::string label = i == 0 ? "danes" : i == 1 ? "jutri" : core::weekdayName(d.date);
      s.weather.days.push_back({label, core::weatherText(d.code), d.tmax, d.tmin});
    }
  }
  return s;
}

void radioPlay(int id) {
  post([id] {
    silenceAlarm();
    startRadio(id);
  });
}
void radioStop() {
  post([] {
    if (ringing.active) dismiss();
    else stopRadio();
  });
}
void radioStep(int dir) { post([dir] { stepRadio(dir); }); }
void setBrightness(int day, int night) {
  post([day, night] {
    std::lock_guard<std::recursive_mutex> l(store.mutex);
    if (day >= 0) store.data.settings.brightness = std::clamp(day, 5, 100);
    if (night >= 0) store.data.settings.nightBrightness = std::clamp(night, 0, 100);
    brightnessDirtyMs = nowMs();  // na flash zapišemo šele, ko se drsnik umiri
  });
}
void sleepSet(int minutes) { post([minutes] { setSleepTimer(std::clamp(minutes, 0, 480)); }); }
void spotifyToggle() { post([] { spotify::toggle(); }); }
void spotifyStep(int dir) { post([dir] { dir > 0 ? spotify::next() : spotify::previous(); }); }
void setVolume(int v) { post([v] { applyVolume(v, true); }); }
void alarmEnable(int id, bool on) {
  post([id, on] {
    std::lock_guard<std::recursive_mutex> l(store.mutex);
    for (auto& a : store.data.alarms)
      if (a.id == id) a.enabled = on;
    if (!on) scheduler.cancelSnooze(id);
    store.saveAlarms();
  });
}
void alertDismiss() { post([] { dismiss(); }); }
void alertSnooze() { post([] { snooze(); }); }

}  // namespace app

extern "C" void app_main(void) {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);

  esp_vfs_spiffs_conf_t fs = {};
  fs.base_path = "/data";
  fs.partition_label = "storage";
  fs.max_files = 4;
  fs.format_if_mount_failed = true;
  ESP_ERROR_CHECK(esp_vfs_spiffs_register(&fs));
  store.load();
  bootSettings = store.data.settings;
  setenv("TZ", bootSettings.timezone.c_str(), 1);
  tzset();

  board::init();
  time_t rtc;
  if (board::rtcRead(rtc)) {
    struct timeval tv = {rtc, 0};
    settimeofday(&tv, nullptr);
  }
  volume = bootSettings.volume;
  if (!store.data.stations.empty()) {
    stationId = store.data.stations.front().id;
    stationName = store.data.stations.front().name;
  }
  audio::init();
  audio::setVolume(volume);
  radio::init();
  weather::init();
  weather::configure(bootSettings.weatherName, bootSettings.weatherLat, bootSettings.weatherLon);
  net::start(bootSettings);
  display::init();
  web::start(store, hooks);
  esp_ota_mark_app_valid_cancel_rollback();

  int tick = 0;
  for (;;) {
    for (;;) {
      std::function<void()> f;
      {
        std::lock_guard<std::mutex> l(queueMx);
        if (queue.empty()) break;
        f = std::move(queue.front());
        queue.pop_front();
      }
      f();
    }
    handleKeys();
    runAlerts();
    runSleepTimer();
    applyBrightness();
    if (tick % 10 == 0) {  // vsako sekundo
      runScheduler();
      checkRestartNeeded();
      audio::idle();
      spotify::persist();
      if (net::timeSynced()) board::rtcWrite(time(nullptr));
      if (bootSettings.spotifyEnabled && net::state().connected) {
        spotify::start(bootSettings.deviceName, bootSettings.spotifyBitrate,
                       {[] {
                          post([] {
                            if (ringing.active) {
                              spotify::pause();
                              return;
                            }
                            if (radio::state().playing) stopRadio();
                            audio::claim(audio::Source::SPOTIFY);
                          });
                        },
                        [](int v) { post([v] { applyVolume(v, false); }); }});
      }
    }
    if (tick % 100 == 0) {
      int b = board::batteryPercent();
      std::lock_guard<std::mutex> l(stateMx);
      battery = b;
    }
    if (volumeDirtyMs && nowMs() - volumeDirtyMs > 5000) {
      volumeDirtyMs = 0;
      std::lock_guard<std::recursive_mutex> l(store.mutex);
      if (store.data.settings.volume != volume) {
        store.data.settings.volume = volume;
        store.saveSettings();
      }
    }
    if (brightnessDirtyMs && nowMs() - brightnessDirtyMs > 3000) {
      brightnessDirtyMs = 0;
      std::lock_guard<std::recursive_mutex> l(store.mutex);
      store.saveSettings();
    }
    if (restartAtMs && nowMs() > restartAtMs) esp_restart();
    tick++;
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}
