// Logika koledarja, budilk in opomnikov. Uporablja lokalni čas (spremenljivka TZ).
#pragma once
#include <ctime>
#include <map>
#include <string>
#include <vector>

#include "model.h"

namespace core {

// Dnevi od 1.1.1970 (proleptični gregorijanski koledar)
long daysFromCivil(int y, int m, int d);
void civilFromDays(long z, int& y, int& m, int& d);
int weekdayMon0(long days);  // 0 = ponedeljek
long localDay(time_t t);
time_t localEpoch(long day, int hour, int minute);

bool occursOn(const Event& e, long day);

struct Occurrence {
  int eventId;
  long day;
  time_t start;  // za celodnevne: začetek dneva
  bool allDay;
  std::string title, note;
};
std::vector<Occurrence> occurrencesOn(const std::vector<Event>& events, long day);
// Naslednjih največ `limit` dogodkov, ki se še niso končali (v roku `horizonDays`).
std::vector<Occurrence> upcoming(const std::vector<Event>& events, time_t now, size_t limit,
                                 int horizonDays = 400);

// 0, če ni aktivne budilke
time_t nextAlarmTime(const Alarm& a, time_t now);

struct Fire {
  enum Type { ALARM, REMINDER } type;
  int id;             // id budilke ali dogodka
  std::string title;  // naslov za zaslon
  std::string text;
  std::string sound;
  bool persistent = false;
};

class Scheduler {
 public:
  // Vrne vse, kar je zapadlo od zadnjega klica. Enkratne budilke izklopi (changed = true).
  std::vector<Fire> tick(Data& data, time_t now, bool& changed);
  void snooze(int alarmId, time_t until) { snoozed_[alarmId] = until; }
  void cancelSnooze(int alarmId) { snoozed_.erase(alarmId); }
  const std::map<int, time_t>& snoozed() const { return snoozed_; }

 private:
  time_t last_ = 0;
  std::map<int, time_t> snoozed_;
};

std::string formatDateShort(long day);  // "pet 4. 12."
std::string formatHm(time_t t);

}  // namespace core
