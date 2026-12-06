// Vmesnik med zaslonom (LVGL) in aplikacijo. Simulator na računalniku ga nadomesti z lažnimi podatki.
#pragma once
#include <ctime>
#include <string>
#include <vector>

#include "../core/schedule.h"

namespace app {

struct PlayerState {
  bool radioPlaying = false;
  int stationId = 0;
  std::string stationName, radioTitle, radioStatus;
  bool spotifyEnabled = true, spotifyConnected = false, spotifyPlaying = false;
  std::string track, artist;
};

struct Alert {
  bool active = false;
  bool isAlarm = false;
  int serial = 0;  // se poveča ob vsakem novem opozorilu
  std::string title, text;
};

struct WeatherState {
  struct Day {
    std::string label, text;  // "danes", "Delno oblačno"
    int tmax = 0, tmin = 0;
  };
  bool configured = false, valid = false;
  std::string place, error, text;
  int temp = 0;
  std::vector<Day> days;
};

struct Snapshot {
  time_t now = 0;
  bool timeValid = false;
  bool wifiOk = false;
  std::string ip, apSsid, apPass;  // apSsid ni prazen v načinu za nastavitev
  std::string deviceName;
  int volume = 50;
  int battery = -1;  // %, -1 = ni baterije
  int brightness = 80, nightBrightness = 15;  // %
  int sleepSec = 0;  // preostanek časovnika "zaspi", 0 = ni nastavljen
  PlayerState player;
  WeatherState weather;
  Alert alert;
  std::vector<core::Alarm> alarms;
  std::vector<core::Event> events;
  std::vector<core::Station> stations;
  time_t nextAlarm = 0;
  unsigned dataVersion = 0;
};

Snapshot snapshot();

void radioPlay(int stationId);  // 0 = zadnja
void radioStop();
void radioStep(int dir);
void setBrightness(int day, int night);  // -1 = ne spremeni
void sleepSet(int minutes);  // 0 = prekliči
void spotifyToggle();
void spotifyStep(int dir);
void setVolume(int v);
void alarmEnable(int id, bool on);
void alertDismiss();
void alertSnooze();

}  // namespace app
