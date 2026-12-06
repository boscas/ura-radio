// Podatkovni model: nastavitve, budilke, dogodki, postaje. Brez odvisnosti od ESP-IDF.
#pragma once
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace core {

using json = nlohmann::json;

struct Settings {
  std::string deviceName = "Ura Radio";
  std::string timezone = "CET-1CEST,M3.5.0,M10.5.0/3";  // Ljubljana
  std::string wifiSsid, wifiPass, adminPass, ntfyUrl;
  int brightness = 80;        // %
  int nightBrightness = 15;   // %
  std::string nightFrom = "22:00", nightTo = "07:00";
  int volume = 50;
  int notifyVolume = 60;
  std::string quietFrom = "", quietTo = "";  // prazno = brez tihih ur
  std::string allDayReminderTime = "08:00";
  bool spotifyEnabled = true;
  int spotifyBitrate = 160;
  std::string weatherName;  // prazno = vreme izklopljeno
  double weatherLat = 0, weatherLon = 0;
};

struct Alarm {
  int id = 0;
  bool enabled = true;
  std::string time = "07:00";
  int days = 0;  // bit 0 = ponedeljek ... bit 6 = nedelja; 0 = enkratna
  std::string label;
  std::string sound = "beep";  // "beep" | "radio"
  int station = 0;             // id postaje
  int volume = 60;
  int snoozeMin = 9;
  int rampSec = 30;
};

struct Event {
  int id = 0;
  std::string title, note;
  std::string date;             // YYYY-MM-DD
  std::string time = "09:00";   // HH:MM
  bool allDay = false;
  std::string repeat = "none";  // none|daily|weekly|monthly|yearly
  std::string until;            // YYYY-MM-DD ali prazno
  std::vector<int> reminders;   // minut pred začetkom
  std::string sound = "chime";  // chime|beep|none
  bool persistent = false;      // zvok se ponavlja do potrditve
};

struct Station {
  int id = 0;
  std::string name, url;
};

struct Data {
  Settings settings;
  std::vector<Alarm> alarms;
  std::vector<Event> events;
  std::vector<Station> stations;
};

constexpr size_t MAX_ALARMS = 20;
constexpr size_t MAX_EVENTS = 300;
constexpr size_t MAX_STATIONS = 40;
constexpr size_t MAX_REMINDERS = 5;
constexpr int MAX_REMINDER_MIN = 28 * 24 * 60;

json settingsToJson(const Settings& s, bool withSecrets);
// Posodobi samo polja, ki so v j. Vrne prazen niz ali opis napake (takrat s ostane nespremenjen).
std::string settingsFromJson(const json& j, Settings& s);
json alarmsToJson(const std::vector<Alarm>& v);
json eventsToJson(const std::vector<Event>& v);
json stationsToJson(const std::vector<Station>& v);
// Zamenjajo celoten seznam. Novim vnosom (id 0 ali podvojen) dodelijo id.
std::string alarmsFromJson(const json& j, std::vector<Alarm>& out);
std::string eventsFromJson(const json& j, std::vector<Event>& out);
std::string stationsFromJson(const json& j, std::vector<Station>& out);

std::vector<Station> defaultStations();

bool parseTime(const std::string& s, int& hour, int& minute);
bool parseDate(const std::string& s, int& year, int& month, int& day);
bool inTimeRange(const std::string& from, const std::string& to, int hour, int minute);

// Shramba z datotekami <dir>/settings.json, alarms.json, events.json, stations.json
class Store {
 public:
  explicit Store(std::string dir) : dir_(std::move(dir)) {}
  void load();
  bool saveSettings();
  bool saveAlarms();
  bool saveEvents();
  bool saveStations();
  Data data;
  unsigned version = 1;  // poveča se ob vsaki spremembi (za osveževanje zaslona)
  std::recursive_mutex mutex;

 private:
  bool writeFile(const std::string& name, const std::string& content);
  bool readJson(const std::string& name, json& out);
  std::string dir_;
};

}  // namespace core
