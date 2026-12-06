#include "model.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <stdexcept>

namespace core {

bool parseTime(const std::string& s, int& hour, int& minute) {
  if (s.size() != 5 || s[2] != ':') return false;
  for (int i : {0, 1, 3, 4})
    if (s[i] < '0' || s[i] > '9') return false;
  hour = (s[0] - '0') * 10 + (s[1] - '0');
  minute = (s[3] - '0') * 10 + (s[4] - '0');
  return hour < 24 && minute < 60;
}

bool parseDate(const std::string& s, int& year, int& month, int& day) {
  if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
  for (int i : {0, 1, 2, 3, 5, 6, 8, 9})
    if (s[i] < '0' || s[i] > '9') return false;
  year = std::stoi(s.substr(0, 4));
  month = std::stoi(s.substr(5, 2));
  day = std::stoi(s.substr(8, 2));
  if (year < 2000 || year > 2099 || month < 1 || month > 12 || day < 1) return false;
  static const int len[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  return day <= len[month - 1] + (month == 2 && leap ? 1 : 0);
}

bool inTimeRange(const std::string& from, const std::string& to, int hour, int minute) {
  int fh, fm, th, tm_;
  if (!parseTime(from, fh, fm) || !parseTime(to, th, tm_)) return false;
  int f = fh * 60 + fm, t = th * 60 + tm_, n = hour * 60 + minute;
  if (f == t) return false;
  return f < t ? (n >= f && n < t) : (n >= f || n < t);  // čez polnoč
}

namespace {

// Skrajša niz na največ max bajtov, ne da bi razpolovil UTF-8 znak.
std::string clip(const std::string& s, size_t max) {
  if (s.size() <= max) return s;
  size_t n = max;
  while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) n--;
  return s.substr(0, n);
}

std::string str(const json& j, const char* key, const std::string& def, size_t max) {
  auto it = j.find(key);
  if (it == j.end()) return def;
  if (!it->is_string()) throw std::runtime_error(std::string("polje '") + key + "' mora biti niz");
  return clip(it->get<std::string>(), max);
}

int num(const json& j, const char* key, int def, int lo, int hi) {
  auto it = j.find(key);
  if (it == j.end()) return def;
  if (!it->is_number()) throw std::runtime_error(std::string("polje '") + key + "' mora biti število");
  double v = it->get<double>();
  return v < lo ? lo : v > hi ? hi : static_cast<int>(v);
}

double real(const json& j, const char* key, double def, double lo, double hi) {
  auto it = j.find(key);
  if (it == j.end()) return def;
  if (!it->is_number()) throw std::runtime_error(std::string("polje '") + key + "' mora biti število");
  double v = it->get<double>();
  return v < lo ? lo : v > hi ? hi : v;
}

bool flag(const json& j, const char* key, bool def) {
  auto it = j.find(key);
  if (it == j.end()) return def;
  if (!it->is_boolean()) throw std::runtime_error(std::string("polje '") + key + "' mora biti da/ne");
  return it->get<bool>();
}

void checkTime(const std::string& t, const char* what, bool allowEmpty = false) {
  int h, m;
  if (allowEmpty && t.empty()) return;
  if (!parseTime(t, h, m)) throw std::runtime_error(std::string("neveljaven čas: ") + what);
}

bool oneOf(const std::string& v, std::initializer_list<const char*> list) {
  for (auto* s : list)
    if (v == s) return true;
  return false;
}

template <typename T>
void assignIds(std::vector<T>& v) {
  int next = 1;
  for (auto& x : v) next = std::max(next, x.id + 1);
  std::set<int> seen;
  for (auto& x : v) {
    if (x.id <= 0 || seen.count(x.id)) x.id = next++;
    seen.insert(x.id);
  }
}

template <typename T, typename F>
std::string parseList(const json& j, std::vector<T>& out, size_t max, F one) {
  try {
    if (!j.is_array()) return "pričakovan je seznam";
    if (j.size() > max) return "preveč vnosov (največ " + std::to_string(max) + ")";
    std::vector<T> v;
    for (const auto& item : j) {
      if (!item.is_object()) return "vnos mora biti objekt";
      v.push_back(one(item));
    }
    assignIds(v);
    out = std::move(v);
    return "";
  } catch (const std::exception& e) {
    return e.what();
  }
}

}  // namespace

json settingsToJson(const Settings& s, bool withSecrets) {
  json j = {{"deviceName", s.deviceName},
            {"timezone", s.timezone},
            {"wifiSsid", s.wifiSsid},
            {"ntfyUrl", s.ntfyUrl},
            {"brightness", s.brightness},
            {"nightBrightness", s.nightBrightness},
            {"nightFrom", s.nightFrom},
            {"nightTo", s.nightTo},
            {"volume", s.volume},
            {"notifyVolume", s.notifyVolume},
            {"quietFrom", s.quietFrom},
            {"quietTo", s.quietTo},
            {"allDayReminderTime", s.allDayReminderTime},
            {"spotifyEnabled", s.spotifyEnabled},
            {"spotifyBitrate", s.spotifyBitrate},
            {"weatherName", s.weatherName},
            {"weatherLat", s.weatherLat},
            {"weatherLon", s.weatherLon}};
  if (withSecrets) {
    j["wifiPass"] = s.wifiPass;
    j["adminPass"] = s.adminPass;
  } else {
    j["hasWifiPass"] = !s.wifiPass.empty();
    j["hasAdminPass"] = !s.adminPass.empty();
  }
  return j;
}

std::string settingsFromJson(const json& j, Settings& s) {
  try {
    if (!j.is_object()) return "pričakovan je objekt";
    Settings n = s;
    n.deviceName = str(j, "deviceName", n.deviceName, 32);
    if (n.deviceName.empty()) return "ime naprave ne sme biti prazno";
    n.timezone = str(j, "timezone", n.timezone, 63);
    n.wifiSsid = str(j, "wifiSsid", n.wifiSsid, 32);
    n.wifiPass = str(j, "wifiPass", n.wifiPass, 63);
    n.adminPass = str(j, "adminPass", n.adminPass, 63);
    n.ntfyUrl = str(j, "ntfyUrl", n.ntfyUrl, 200);
    n.brightness = num(j, "brightness", n.brightness, 5, 100);
    n.nightBrightness = num(j, "nightBrightness", n.nightBrightness, 0, 100);
    n.nightFrom = str(j, "nightFrom", n.nightFrom, 5);
    n.nightTo = str(j, "nightTo", n.nightTo, 5);
    n.volume = num(j, "volume", n.volume, 0, 100);
    n.notifyVolume = num(j, "notifyVolume", n.notifyVolume, 0, 100);
    n.quietFrom = str(j, "quietFrom", n.quietFrom, 5);
    n.quietTo = str(j, "quietTo", n.quietTo, 5);
    n.allDayReminderTime = str(j, "allDayReminderTime", n.allDayReminderTime, 5);
    n.spotifyEnabled = flag(j, "spotifyEnabled", n.spotifyEnabled);
    n.spotifyBitrate = num(j, "spotifyBitrate", n.spotifyBitrate, 96, 320);
    if (n.spotifyBitrate != 96 && n.spotifyBitrate != 160) n.spotifyBitrate = 320;
    n.weatherName = str(j, "weatherName", n.weatherName, 48);
    n.weatherLat = real(j, "weatherLat", n.weatherLat, -90, 90);
    n.weatherLon = real(j, "weatherLon", n.weatherLon, -180, 180);
    if (!n.weatherName.empty() && n.weatherLat == 0 && n.weatherLon == 0)
      return "kraj za vreme ni določen: v nastavitvah klikni Poišči kraj";
    checkTime(n.nightFrom, "nočni način od", true);
    checkTime(n.nightTo, "nočni način do", true);
    checkTime(n.quietFrom, "tihe ure od", true);
    checkTime(n.quietTo, "tihe ure do", true);
    checkTime(n.allDayReminderTime, "opomnik za celodnevne dogodke");
    s = n;
    return "";
  } catch (const std::exception& e) {
    return e.what();
  }
}

json alarmsToJson(const std::vector<Alarm>& v) {
  json a = json::array();
  for (const auto& x : v)
    a.push_back({{"id", x.id}, {"enabled", x.enabled}, {"time", x.time}, {"days", x.days},
                 {"label", x.label}, {"sound", x.sound}, {"station", x.station},
                 {"volume", x.volume}, {"snoozeMin", x.snoozeMin}, {"rampSec", x.rampSec}});
  return a;
}

std::string alarmsFromJson(const json& j, std::vector<Alarm>& out) {
  return parseList(j, out, MAX_ALARMS, [](const json& i) {
    Alarm a;
    a.id = num(i, "id", 0, 0, 1000000);
    a.enabled = flag(i, "enabled", true);
    a.time = str(i, "time", a.time, 5);
    checkTime(a.time, "budilka");
    a.days = num(i, "days", 0, 0, 127);
    a.label = str(i, "label", "", 60);
    a.sound = str(i, "sound", a.sound, 8);
    if (!oneOf(a.sound, {"beep", "radio"})) a.sound = "beep";
    a.station = num(i, "station", 0, 0, 1000000);
    a.volume = num(i, "volume", a.volume, 5, 100);
    a.snoozeMin = num(i, "snoozeMin", a.snoozeMin, 1, 60);
    a.rampSec = num(i, "rampSec", a.rampSec, 0, 300);
    return a;
  });
}

json eventsToJson(const std::vector<Event>& v) {
  json a = json::array();
  for (const auto& x : v)
    a.push_back({{"id", x.id}, {"title", x.title}, {"note", x.note}, {"date", x.date},
                 {"time", x.time}, {"allDay", x.allDay}, {"repeat", x.repeat},
                 {"until", x.until}, {"reminders", x.reminders}, {"sound", x.sound},
                 {"persistent", x.persistent}});
  return a;
}

std::string eventsFromJson(const json& j, std::vector<Event>& out) {
  return parseList(j, out, MAX_EVENTS, [](const json& i) {
    Event e;
    e.id = num(i, "id", 0, 0, 1000000000);
    e.title = str(i, "title", "", 80);
    if (e.title.empty()) throw std::runtime_error("dogodek potrebuje naslov");
    e.note = str(i, "note", "", 200);
    e.date = str(i, "date", "", 10);
    int y, m, d;
    if (!parseDate(e.date, y, m, d)) throw std::runtime_error("neveljaven datum dogodka: " + e.title);
    e.time = str(i, "time", e.time, 5);
    checkTime(e.time, "dogodek");
    e.allDay = flag(i, "allDay", false);
    e.repeat = str(i, "repeat", e.repeat, 8);
    if (!oneOf(e.repeat, {"none", "daily", "weekly", "monthly", "yearly"})) e.repeat = "none";
    e.until = str(i, "until", "", 10);
    if (!e.until.empty() && !parseDate(e.until, y, m, d)) throw std::runtime_error("neveljaven končni datum");
    auto r = i.find("reminders");
    if (r != i.end()) {
      if (!r->is_array()) throw std::runtime_error("opomniki morajo biti seznam");
      for (const auto& v : *r) {
        if (!v.is_number()) throw std::runtime_error("opomnik mora biti število minut");
        double min = v.get<double>();
        if (min < 0 || min > MAX_REMINDER_MIN) throw std::runtime_error("opomnik je lahko največ 28 dni prej");
        e.reminders.push_back(static_cast<int>(min));
      }
      std::sort(e.reminders.begin(), e.reminders.end());
      e.reminders.erase(std::unique(e.reminders.begin(), e.reminders.end()), e.reminders.end());
      if (e.reminders.size() > MAX_REMINDERS) throw std::runtime_error("največ 5 opomnikov na dogodek");
    }
    e.sound = str(i, "sound", e.sound, 8);
    if (!oneOf(e.sound, {"chime", "beep", "none"})) e.sound = "chime";
    e.persistent = flag(i, "persistent", false);
    return e;
  });
}

json stationsToJson(const std::vector<Station>& v) {
  json a = json::array();
  for (const auto& x : v) a.push_back({{"id", x.id}, {"name", x.name}, {"url", x.url}});
  return a;
}

std::string stationsFromJson(const json& j, std::vector<Station>& out) {
  return parseList(j, out, MAX_STATIONS, [](const json& i) {
    Station s;
    s.id = num(i, "id", 0, 0, 1000000);
    s.name = str(i, "name", "", 48);
    s.url = str(i, "url", "", 300);
    if (s.name.empty()) throw std::runtime_error("postaja potrebuje ime");
    if (s.url.rfind("http://", 0) != 0 && s.url.rfind("https://", 0) != 0)
      throw std::runtime_error("naslov postaje se mora začeti s http:// ali https://");
    return s;
  });
}

std::vector<Station> defaultStations() {
  return {{1, "SomaFM Groove Salad", "http://ice1.somafm.com/groovesalad-128-mp3"},
          {2, "SomaFM Drone Zone", "http://ice1.somafm.com/dronezone-128-mp3"},
          {3, "Radio Paradise", "http://stream.radioparadise.com/mp3-128"}};
}

bool Store::readJson(const std::string& name, json& out) {
  for (const std::string& path : {dir_ + "/" + name, dir_ + "/" + name + ".tmp"}) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) continue;
    std::string s;
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, n);
    fclose(f);
    out = json::parse(s, nullptr, false);
    if (!out.is_discarded()) return true;
  }
  return false;
}

bool Store::writeFile(const std::string& name, const std::string& content) {
  version++;
  std::string path = dir_ + "/" + name, tmp = path + ".tmp";
  FILE* f = fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = fwrite(content.data(), 1, content.size(), f) == content.size();
  ok = (fclose(f) == 0) && ok;
  if (!ok) return false;
  remove(path.c_str());  // SPIFFS ne zna preimenovati čez obstoječo datoteko
  return rename(tmp.c_str(), path.c_str()) == 0;
}

void Store::load() {
  std::lock_guard<std::recursive_mutex> lock(mutex);
  json j;
  if (readJson("settings.json", j)) settingsFromJson(j, data.settings);
  if (readJson("alarms.json", j)) alarmsFromJson(j, data.alarms);
  if (readJson("events.json", j)) eventsFromJson(j, data.events);
  if (!readJson("stations.json", j) || !stationsFromJson(j, data.stations).empty())
    data.stations = defaultStations();
}

static std::string dump(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }

bool Store::saveSettings() { return writeFile("settings.json", dump(settingsToJson(data.settings, true))); }
bool Store::saveAlarms() { return writeFile("alarms.json", dump(alarmsToJson(data.alarms))); }
bool Store::saveEvents() { return writeFile("events.json", dump(eventsToJson(data.events))); }
bool Store::saveStations() { return writeFile("stations.json", dump(stationsToJson(data.stations))); }

}  // namespace core
