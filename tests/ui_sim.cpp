// Nariše vse strani zaslona v slike PPM z lažnimi podatki (preizkus postavitve na računalniku).
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../main/ui/app_api.h"
#include "../main/ui/ui.h"
#include "lvgl.h"

static app::Snapshot snap;
namespace app {
Snapshot snapshot() { return snap; }
void radioPlay(int) {}
void radioStop() {}
void radioStep(int) {}
void sleepSet(int) {}
void setBrightness(int, int) {}
void spotifyToggle() {}
void spotifyStep(int) {}
void setVolume(int) {}
void alarmEnable(int, bool) {}
void alertDismiss() {}
void alertSnooze() {}
}  // namespace app

static uint32_t fb[640 * 172], drawBuf[640 * 172];
static uint32_t tick = 0;

static void shot(const char* name) {
  ui::refresh();
  for (int i = 0; i < 20; i++) {
    tick += 50;
    lv_timer_handler();
  }
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(nullptr);
  FILE* f = fopen(name, "wb");
  fprintf(f, "P6 640 172 255\n");
  for (uint32_t p : fb) {
    unsigned char c[3] = {(unsigned char)(p >> 16), (unsigned char)(p >> 8), (unsigned char)p};
    fwrite(c, 1, 3, f);
  }
  fclose(f);
}

int main() {
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();
  lv_init();
  lv_tick_set_cb([]() { return tick; });
  lv_display_t* d = lv_display_create(640, 172);
  lv_display_set_buffers(d, drawBuf, nullptr, sizeof(drawBuf), LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(d, [](lv_display_t* d, const lv_area_t*, uint8_t* px) {
    memcpy(fb, px, sizeof(fb));
    lv_display_flush_ready(d);
  });
  snap.now = core::localEpoch(core::daysFromCivil(2026, 12, 4), 7, 24);
  snap.timeValid = snap.wifiOk = true;
  snap.ip = "192.168.1.42";
  snap.deviceName = "Ura Radio";
  snap.battery = 83;
  snap.alarms = {{1, true, "06:45", 31, "Služba", "radio", 1, 60, 9, 30}, {2, false, "09:00", 96, "", "beep", 0, 60, 9, 30},
                 {3, true, "17:30", 0, "Čaj", "beep", 0, 60, 9, 30}};
  core::Event e;
  e.id = 1; e.title = "Zobozdravnik"; e.date = "2026-12-04"; e.time = "14:30";
  snap.events.push_back(e);
  e.id = 2; e.title = "Rojstni dan – Žiga"; e.date = "2026-12-06"; e.allDay = true;
  snap.events.push_back(e);
  e.id = 3; e.title = "Vadba (četrtkova skupina)"; e.date = "2026-12-10"; e.allDay = false; e.time = "19:00"; e.repeat = "weekly";
  snap.events.push_back(e);
  snap.stations = core::defaultStations();
  snap.nextAlarm = core::localEpoch(core::daysFromCivil(2026, 12, 4), 17, 30);
  snap.sleepSec = 1485;
  snap.weather.configured = snap.weather.valid = true;
  snap.weather.place = "Ljubljana";
  snap.weather.temp = -3;
  snap.weather.text = "Delno oblačno";
  snap.weather.days = {{"danes", "Delno oblačno", 2, -4}, {"jutri", "Rahel sneg", 0, -6}, {"torek", "Pretežno jasno", 5, -2}};
  snap.player.radioPlaying = true;
  snap.player.stationId = 1;
  snap.player.stationName = "SomaFM Groove Salad";
  snap.player.radioTitle = "Izvajalec – Naslov skladbe";
  snap.player.radioStatus = "MP3 44.1 kHz, 128 kb/s";
  snap.player.spotifyConnected = true;
  snap.player.track = "Naslov skladbe";
  snap.player.artist = "Izvajalec";
  ui::create();
  const char* names[] = {"p0.ppm", "p1.ppm", "p2.ppm", "p3.ppm", "p4.ppm", "p5.ppm", "p6.ppm"};
  for (int i = 0; i < 7; i++) {
    ui::showPage(i);
    shot(names[i]);
  }
  ui::showPage(0);
  snap.alert = {true, true, 1, "Služba", "06:45"};
  shot("p7.ppm");
  snap.alert.active = false;
  snap.apSsid = "UraRadio-3F2A";
  snap.apPass = "uraradio123";
  shot("p8.ppm");
  puts("ok");
}
