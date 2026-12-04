#include "schedule.h"

#include <algorithm>
#include <cstdio>

namespace core {

long daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<long>(doe) - 719468;
}

void civilFromDays(long z, int& y, int& m, int& d) {
  z += 719468;
  const long era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = static_cast<int>(yoe) + static_cast<int>(era) * 400 + (m <= 2);
}

int weekdayMon0(long days) { return static_cast<int>(((days + 3) % 7 + 7) % 7); }

long localDay(time_t t) {
  struct tm tm_;
  localtime_r(&t, &tm_);
  return daysFromCivil(tm_.tm_year + 1900, tm_.tm_mon + 1, tm_.tm_mday);
}

time_t localEpoch(long day, int hour, int minute) {
  int y, m, d;
  civilFromDays(day, y, m, d);
  struct tm tm_ = {};
  tm_.tm_year = y - 1900;
  tm_.tm_mon = m - 1;
  tm_.tm_mday = d;
  tm_.tm_hour = hour;
  tm_.tm_min = minute;
  tm_.tm_isdst = -1;  // mktime sam določi poletni čas
  return mktime(&tm_);
}

bool occursOn(const Event& e, long day) {
  int y, m, d;
  if (!parseDate(e.date, y, m, d)) return false;
  long first = daysFromCivil(y, m, d);
  if (day < first) return false;
  int uy, um, ud;
  if (e.repeat != "none" && parseDate(e.until, uy, um, ud) && day > daysFromCivil(uy, um, ud)) return false;
  if (day == first) return true;
  if (e.repeat == "daily") return true;
  if (e.repeat == "weekly") return (day - first) % 7 == 0;
  int cy, cm, cd;
  civilFromDays(day, cy, cm, cd);
  if (e.repeat == "monthly") return cd == d;  // meseci brez tega dne se preskočijo
  if (e.repeat == "yearly") return cm == m && cd == d;
  return false;
}

static Occurrence makeOccurrence(const Event& e, long day) {
  int h = 0, mi = 0;
  if (!e.allDay) parseTime(e.time, h, mi);
  return {e.id, day, localEpoch(day, h, mi), e.allDay, e.title, e.note};
}

static void sortOccurrences(std::vector<Occurrence>& v) {
  std::stable_sort(v.begin(), v.end(), [](const Occurrence& a, const Occurrence& b) {
    if (a.day != b.day) return a.day < b.day;
    if (a.allDay != b.allDay) return a.allDay;
    return a.start < b.start;
  });
}

std::vector<Occurrence> occurrencesOn(const std::vector<Event>& events, long day) {
  std::vector<Occurrence> out;
  for (const auto& e : events)
    if (occursOn(e, day)) out.push_back(makeOccurrence(e, day));
  sortOccurrences(out);
  return out;
}

std::vector<Occurrence> upcoming(const std::vector<Event>& events, time_t now, size_t limit, int horizonDays) {
  std::vector<Occurrence> out;
  long today = localDay(now);
  for (long day = today; day <= today + horizonDays && out.size() < limit; day++) {
    for (auto& o : occurrencesOn(events, day)) {
      if (!o.allDay && o.start + 15 * 60 < now) continue;
      out.push_back(o);
      if (out.size() >= limit) break;
    }
  }
  return out;
}

time_t nextAlarmTime(const Alarm& a, time_t now) {
  int h, m;
  if (!a.enabled || !parseTime(a.time, h, m)) return 0;
  long today = localDay(now);
  for (long day = today; day <= today + 8; day++) {
    if (a.days && !(a.days & (1 << weekdayMon0(day)))) continue;
    time_t t = localEpoch(day, h, m);
    if (t > now) return t;
  }
  return 0;
}

std::string formatDateShort(long day) {
  static const char* wd[] = {"pon", "tor", "sre", "čet", "pet", "sob", "ned"};
  int y, m, d;
  civilFromDays(day, y, m, d);
  char buf[32];
  snprintf(buf, sizeof(buf), "%s %d. %d.", wd[weekdayMon0(day)], d, m);
  return buf;
}

std::string formatHm(time_t t) {
  struct tm tm_;
  localtime_r(&t, &tm_);
  char buf[16];
  snprintf(buf, sizeof(buf), "%02d:%02d", tm_.tm_hour, tm_.tm_min);
  return buf;
}

std::vector<Fire> Scheduler::tick(Data& data, time_t now, bool& changed) {
  changed = false;
  std::vector<Fire> out;
  // Prvi klic, velik skok ure ali dolg zastoj: ne nadomeščaj več kot zadnje minute.
  if (last_ == 0 || now - last_ > 300 || last_ - now > 3600) last_ = now - 60;
  if (now <= last_) return out;  // majhen popravek ure nazaj ne sproži ničesar dvakrat
  const time_t from = last_;
  last_ = now;
  auto due = [&](time_t t) { return t > from && t <= now; };

  long today = localDay(now);
  for (auto& a : data.alarms) {
    bool fire = false;
    auto s = snoozed_.find(a.id);
    if (s != snoozed_.end() && s->second <= now) {
      fire = true;
      snoozed_.erase(s);
    }
    int h, m;
    if (a.enabled && parseTime(a.time, h, m)) {
      for (long day = localDay(from); day <= today; day++) {
        if (a.days && !(a.days & (1 << weekdayMon0(day)))) continue;
        if (due(localEpoch(day, h, m))) {
          fire = true;
          if (!a.days) {
            a.enabled = false;
            changed = true;
          }
        }
      }
    }
    if (fire) out.push_back({Fire::ALARM, a.id, a.label.empty() ? "Budilka" : a.label, a.time, a.sound, true});
  }

  int ah = 8, am = 0;
  parseTime(data.settings.allDayReminderTime, ah, am);
  for (const auto& e : data.events) {
    if (e.reminders.empty()) continue;
    long maxAhead = e.reminders.back() / (24 * 60) + 2;
    for (long day = today - 1; day <= today + maxAhead; day++) {
      if (!occursOn(e, day)) continue;
      int h = ah, m = am;
      if (!e.allDay) parseTime(e.time, h, m);
      time_t base = localEpoch(day, h, m);
      for (int r : e.reminders) {
        if (!due(base - static_cast<time_t>(r) * 60)) continue;
        std::string when = formatDateShort(day);
        if (!e.allDay) when += " ob " + e.time;
        if (!e.note.empty()) when += " - " + e.note;
        out.push_back({Fire::REMINDER, e.id, e.title, when, e.sound, e.persistent});
      }
    }
  }
  return out;
}

}  // namespace core
