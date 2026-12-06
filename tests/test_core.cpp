// Testi logike na računalniku: ./tests/run.sh
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "../main/core/api.h"
#include "../main/core/schedule.h"
#include "../main/core/stream_utils.h"
#include "../main/core/weather_utils.h"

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
  {  // vreme: opisi, datumi, razčlenitev odgovora Open-Meteo, nastavitve kraja
    assert(weatherText(0) == "Jasno" && weatherText(3) == "Oblačno" && weatherText(63) == "Dež" && weatherText(95) == "Nevihta");
    assert(weatherText(1234) == "Neznano");
    assert(weekdayName("2026-12-06") == "nedelja" && weekdayName("2026-12-07") == "ponedeljek");
    assert(weekdayName("") == "" && weekdayName("neveljavno") == "" && weekdayName("2026-13-01") == "");
    std::string url = weatherUrl(46.0569, 14.5058);
    assert(url.rfind("https://api.open-meteo.com/v1/forecast?latitude=46.0569&longitude=14.5058", 0) == 0);
    assert(url.find("forecast_days=3") != std::string::npos && url.find("timezone=auto") != std::string::npos);
    json w = json::parse(R"({"latitude":46.05,"longitude":14.5,"current":{"time":"2026-12-06T12:00","temperature_2m":4.6,"weather_code":3},
      "daily":{"time":["2026-12-06","2026-12-07","2026-12-08"],"weather_code":[3,61,71],
      "temperature_2m_max":[6.2,7.9,1.5],"temperature_2m_min":[-0.4,2.1,-3.8]}})");
    Forecast f;
    assert(parseForecast(w, f).empty() && f.valid && f.temp == 5 && f.code == 3 && f.days.size() == 3);
    assert(f.days[0].tmax == 6 && f.days[0].tmin == 0 && f.days[1].code == 61 && f.days[2].tmax == 2 && f.days[2].tmin == -4);
    assert(f.days[2].date == "2026-12-08");
    json noDaily = {{"current", {{"temperature_2m", -12.4}, {"weather_code", 71}}}};
    Forecast g;
    assert(parseForecast(noDaily, g).empty() && g.temp == -12 && g.days.empty());
    Forecast keep = f;
    assert(!parseForecast(json::object(), keep).empty() && keep.temp == 5);  // ob napaki se stari podatki ne pokvarijo
    assert(!parseForecast(json{{"current", {{"temperature_2m", "x"}}}}, keep).empty());
    json shortDaily = w;
    shortDaily["daily"]["weather_code"] = json::array({3});
    Forecast h;
    assert(parseForecast(shortDaily, h).empty() && h.days.size() == 1);
    Settings s;
    assert(settingsFromJson(json{{"weatherName", "Ljubljana"}, {"weatherLat", 46.05}, {"weatherLon", 14.5}}, s).empty());
    assert(s.weatherName == "Ljubljana" && s.weatherLat == 46.05 && s.weatherLon == 14.5);
    assert(settingsToJson(s, false)["weatherLat"] == 46.05);
    Settings t = s;
    assert(!settingsFromJson(json{{"weatherName", "Nekje"}, {"weatherLat", 0}, {"weatherLon", 0}}, t).empty() && t.weatherName == "Ljubljana");
    assert(settingsFromJson(json{{"weatherName", ""}, {"weatherLat", 0}, {"weatherLon", 0}}, t).empty() && t.weatherName.empty());
    assert(settingsFromJson(json{{"weatherLat", 123.0}}, s).empty() && s.weatherLat == 90);
    assert(!settingsFromJson(json{{"weatherLat", "x"}}, s).empty());
  }
  puts("vsi testi uspesni");
}
