// Testi logike na računalniku: ./tests/run.sh
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "../main/core/api.h"
#include "../main/core/schedule.h"
#include "../main/core/stream_utils.h"

using namespace core;

static time_t at(int y, int m, int d, int h, int mi) { return localEpoch(daysFromCivil(y, m, d), h, mi); }

// Teče po minutah in prešteje sprožitve.
static std::vector<Fire> run(Scheduler& s, Data& data, time_t from, time_t to) {
  std::vector<Fire> all;
  for (time_t t = from; t <= to; t += 30) {
    bool ch;
    for (auto& f : s.tick(data, t, ch)) all.push_back(f);
  }
  return all;
}

struct Hooks : ApiHooks {
  int changes = 0;
  json status() override { return {{"ok", true}}; }
  std::string command(const json& j) override { return j["cmd"] == "x" ? "neznan ukaz" : ""; }
  json wifiScan() override { return json::array(); }
  void changed(const std::string&) override { changes++; }
};

int main() {
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();

  // koledar
  assert(weekdayMon0(daysFromCivil(2026, 12, 4)) == 4);  // petek
  for (long d = 19000; d < 23000; d++) {
    int y, m, dd;
    civilFromDays(d, y, m, dd);
    assert(daysFromCivil(y, m, dd) == d);
  }
  Event e;
  e.date = "2026-01-31";
  e.repeat = "monthly";
  assert(!occursOn(e, daysFromCivil(2026, 2, 28)) && occursOn(e, daysFromCivil(2026, 3, 31)));
  e.date = "2028-02-29";
  e.repeat = "yearly";
  assert(!occursOn(e, daysFromCivil(2029, 2, 28)) && occursOn(e, daysFromCivil(2032, 2, 29)));
  e.date = "2026-12-03";
  e.repeat = "weekly";
  e.until = "2026-12-17";
  assert(occursOn(e, daysFromCivil(2026, 12, 17)) && !occursOn(e, daysFromCivil(2026, 12, 24)) &&
         !occursOn(e, daysFromCivil(2026, 11, 26)));

  // budilka ob delavnikih: v enem tednu 5 sprožitev
  {
    Data d;
    d.alarms = {{1, true, "06:45", 31, "", "beep", 0, 60, 9, 30}};
    Scheduler s;
    assert(run(s, d, at(2026, 12, 7, 0, 0), at(2026, 12, 13, 23, 59)).size() == 5);
  }
  // premik ure: ob neobstoječi in podvojeni uri budilka zazvoni natanko enkrat
  for (auto day : {daysFromCivil(2026, 3, 29), daysFromCivil(2026, 10, 25)}) {
    Data d;
    d.alarms = {{1, true, "02:30", 127, "", "beep", 0, 60, 9, 30}};
    Scheduler s;
    assert(run(s, d, localEpoch(day, 0, 10), localEpoch(day, 6, 0)).size() == 1);
  }
  // enkratna budilka se izklopi, dremež jo sproži znova
  {
    Data d;
    d.alarms = {{1, true, "07:00", 0, "", "beep", 0, 60, 9, 30}};
    Scheduler s;
    auto f = run(s, d, at(2026, 12, 4, 6, 58), at(2026, 12, 4, 7, 1));
    assert(f.size() == 1 && !d.alarms[0].enabled);
    s.snooze(1, at(2026, 12, 4, 7, 10));
    assert(run(s, d, at(2026, 12, 4, 7, 2), at(2026, 12, 4, 7, 12)).size() == 1);
    // ura skoči malo nazaj: nič dvojnega
    assert(run(s, d, at(2026, 12, 4, 7, 5), at(2026, 12, 4, 7, 20)).empty());
  }
  // opomniki: teden prej, dan prej, ob začetku; celodnevni dogodek ob 08:00
  {
    Data d;
    Event ev;
    ev.id = 1;
    ev.title = "Test";
    ev.date = "2026-12-20";
    ev.time = "00:00";
    ev.reminders = {0, 1440, 10080};
    d.events = {ev};
    Scheduler s;
    assert(run(s, d, at(2026, 12, 12, 23, 0), at(2026, 12, 20, 1, 0)).size() == 3);
    ev.allDay = true;
    ev.reminders = {0};
    d.events = {ev};
    Scheduler s2;
    assert(run(s2, d, at(2026, 12, 20, 7, 50), at(2026, 12, 20, 7, 59)).empty());
    assert(run(s2, d, at(2026, 12, 20, 8, 0), at(2026, 12, 20, 8, 1)).size() == 1);
  }
  assert(inTimeRange("22:00", "07:00", 23, 0) && inTimeRange("22:00", "07:00", 6, 59) &&
         !inTimeRange("22:00", "07:00", 7, 0) && !inTimeRange("", "", 1, 0));

  // radio
  assert(firstUrlFromPlaylist("#EXTM3U\r\n#EXTINF:-1,x\r\nhttp://a/b\r\n") == "http://a/b");
  assert(firstUrlFromPlaylist("[playlist]\nFile1=https://x/y\n") == "https://x/y");
  {
    std::string meta = "StreamTitle='A - B';";
    meta.resize(32, 0);
    std::string stream = std::string("aaaa") + char(2) + meta + "bbbb" + char(0) + "cc";
    for (size_t step : {1u, 3u, 7u, 100u}) {
      IcyFilter f;
      f.reset(4);
      std::string audio, title;
      for (size_t i = 0; i < stream.size(); i += step)
        f.feed(reinterpret_cast<const uint8_t*>(stream.data()) + i, std::min(step, stream.size() - i),
               [&](const uint8_t* p, size_t n) { return audio.append(reinterpret_cast<const char*>(p), n), true; },
               [&](const std::string& t) { title = t; });
      assert(audio == "aaaabbbbcc" && title == "A - B");
    }
  }
  assert(toUtf8("\xE8") == "\xC3\xA8" && toUtf8("č") == "č");

  // API in shramba
  std::filesystem::create_directories("/tmp/ura_test");
  std::filesystem::remove_all("/tmp/ura_test");
  std::filesystem::create_directories("/tmp/ura_test");
  {
    Store st("/tmp/ura_test");
    st.load();
    Hooks h;
    assert(!st.data.stations.empty());
    auto r = handleApi(st, h, "PUT", "/api/events", R"([{"title":"Zobar","date":"2026-12-04","reminders":[60,15,15]}])");
    assert(r.status == 200 && st.data.events[0].id == 1 && st.data.events[0].reminders.size() == 2);
    assert(handleApi(st, h, "PUT", "/api/events", R"([{"title":"x","date":"2026-02-30"}])").status == 400);
    assert(st.data.events.size() == 1);  // ob napaki ostane staro
    assert(handleApi(st, h, "PUT", "/api/alarms", R"([{"time":"25:00"}])").status == 400);
    assert(handleApi(st, h, "PUT", "/api/alarms", R"([{"time":7}])").status == 400);
    assert(handleApi(st, h, "PUT", "/api/stations", R"([{"name":"a","url":"ftp://x"}])").status == 400);
    assert(handleApi(st, h, "PUT", "/api/settings", R"({"wifiPass":"skrivnost","brightness":500})").status == 200);
    assert(st.data.settings.brightness == 100);
    auto d = handleApi(st, h, "GET", "/api/data", "");
    assert(d.body.find("skrivnost") == std::string::npos);
    assert(handleApi(st, h, "POST", "/api/command", "{").status == 400);
    assert(handleApi(st, h, "POST", "/api/command", R"({"cmd":"x"})").status == 400);
    assert(h.changes == 2);
    Store again("/tmp/ura_test");
    again.load();
    assert(again.data.events.size() == 1 && again.data.settings.wifiPass == "skrivnost");
  }
  puts("vsi testi uspesni");
}
