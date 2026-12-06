// Zaslon 640 x 172 (ležeče). Strani menjamo s potegom levo/desno.
#include "ui.h"

#include <cstdio>
#include <string>

#include "app_api.h"
#include "fonts/fonts.h"
#include "lvgl.h"

namespace ui {
namespace {

constexpr int W = 640, H = 172;
const lv_color_t BG = lv_color_hex(0x0B0E14), PANEL = lv_color_hex(0x171C26), FG = lv_color_hex(0xEEF1F6),
                 MUTED = lv_color_hex(0x8A93A6), ACCENT = lv_color_hex(0xF2A93B),
                 GREEN = lv_color_hex(0x1DB954), RED = lv_color_hex(0xE5484D);

const char* MONTHS[] = {"januar", "februar", "marec", "april", "maj", "junij",
                        "julij", "avgust", "september", "oktober", "november", "december"};
const char* WEEKDAYS[] = {"ponedeljek", "torek", "sreda", "četrtek", "petek", "sobota", "nedelja"};

lv_obj_t* tv;
lv_obj_t* pages[7];
// ura
lv_obj_t *lTime, *lWeekday, *lDate, *lNextAlarm, *lNextEvent, *lStatus, *lPlaying;
// zaslon
lv_obj_t *brDay, *brNight, *lBrDay, *lBrNight;
// vreme
lv_obj_t *lWxTemp, *lWxUnit, *lWxText, *lWxPlace, *lClockTemp;
lv_obj_t *wxCard[3], *wxDay[3], *wxDesc[3], *wxHi[3], *wxLo[3];
// koledar
lv_obj_t *lMonth, *calGrid, *calCells[42], *calList;
long calShownDay = -1;
std::string calSig, radioSig, alarmSig;
int monthOffset = 0;
// radio
lv_obj_t *rList, *lStation, *lTitle, *lRStatus, *bRPlayLbl, *rVol, *bRSleepLbl, *bSpSleepLbl;
// spotify
lv_obj_t *lTrack, *lArtist, *lSpState, *bSpPlayLbl, *spVol;
// budilke
lv_obj_t* aList;
// opozorilo in nastavitev Wi-Fi
lv_obj_t *alertBox, *alertTitle, *alertText, *alertSnoozeBtn, *apBox, *apText;

lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const char* text = "") {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_label_set_text(l, text);
  return l;
}

void oneLine(lv_obj_t* l, int width) {
  lv_obj_set_size(l, width, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)));
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
}

lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, lv_color_t color) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, color, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, 10, 0);
  return o;
}

lv_obj_t* column(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* o = box(parent, x, y, w, h, BG);
  lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(o, 4, 0);
  lv_obj_set_scroll_dir(o, LV_DIR_VER);
  return o;
}

lv_obj_t* button(lv_obj_t* parent, int x, int y, int w, int h, const char* text, lv_event_cb_t cb,
                 void* user = nullptr, lv_obj_t** outLabel = nullptr) {
  lv_obj_t* b = lv_button_create(parent);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_color(b, PANEL, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_radius(b, 10, 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
  lv_obj_t* l = label(b, &font_sl_20, FG, text);
  lv_obj_center(l);
  if (outLabel) *outLabel = l;
  return b;
}

lv_obj_t* volumeSlider(lv_obj_t* parent, int x, int y, int w) {
  lv_obj_t* l = label(parent, &font_sl_16, MUTED, LV_SYMBOL_VOLUME_MAX);
  lv_obj_set_pos(l, x, y - 5);
  lv_obj_t* s = lv_slider_create(parent);
  lv_obj_set_pos(s, x + 34, y);
  lv_obj_set_size(s, w - 44, 8);
  lv_slider_set_range(s, 0, 100);
  lv_obj_set_style_bg_color(s, ACCENT, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s, ACCENT, LV_PART_KNOB);
  lv_obj_set_ext_click_area(s, 14);
  lv_obj_remove_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_event_cb(
      s, [](lv_event_t* e) { app::setVolume(lv_slider_get_value((lv_obj_t*)lv_event_get_target(e))); },
      LV_EVENT_RELEASED, nullptr);
  return s;
}

void setText(lv_obj_t* l, const std::string& s) {
  if (s != lv_label_get_text(l)) lv_label_set_text(l, s.c_str());
}

// Gumb "Zaspi": vsak dotik izbere naslednji čas (15, 30, 45, 60, 90 min), po zadnjem se časovnik izklopi.
void onSleepTap(lv_event_t*) {
  static const int PRESETS[] = {15, 30, 45, 60, 90};
  int left = (app::snapshot().sleepSec + 59) / 60;
  int next = 0;
  for (int m : PRESETS)
    if (m > left) {
      next = m;
      break;
    }
  app::sleepSet(next);
}

std::string sleepText(int sec) {
  if (sec <= 0) return "Zaspi";
  char buf[16];
  if (sec >= 3600) snprintf(buf, sizeof(buf), "%dh%02d", sec / 3600, sec / 60 % 60);
  else snprintf(buf, sizeof(buf), "%d:%02d", sec / 60, sec % 60);
  return buf;
}

void buildClock(lv_obj_t* p) {
  lTime = label(p, &font_sl_96, FG, "--:--");
  lv_obj_set_pos(lTime, 14, 18);
  lPlaying = label(p, &font_sl_16, ACCENT);
  lv_obj_set_pos(lPlaying, 18, 136);
  oneLine(lPlaying, 300);
  lWeekday = label(p, &font_sl_28, ACCENT);
  lv_obj_set_pos(lWeekday, 352, 12);
  lDate = label(p, &font_sl_20, FG);
  lv_obj_set_pos(lDate, 352, 48);
  lNextAlarm = label(p, &font_sl_16, MUTED);
  lv_obj_set_pos(lNextAlarm, 352, 84);
  oneLine(lNextAlarm, 280);
  lNextEvent = label(p, &font_sl_16, MUTED);
  lv_obj_set_pos(lNextEvent, 352, 108);
  oneLine(lNextEvent, 280);
  lStatus = label(p, &font_sl_16, MUTED);
  lv_obj_set_pos(lStatus, 352, 140);
  oneLine(lStatus, 280);
  lClockTemp = label(p, &font_sl_28, ACCENT);
  lv_obj_align(lClockTemp, LV_ALIGN_TOP_RIGHT, -14, 12);
}

lv_obj_t* brightSlider(lv_obj_t* parent, int x, int y, int w, int lo, bool night) {
  lv_obj_t* s = lv_slider_create(parent);
  lv_obj_set_pos(s, x, y);
  lv_obj_set_size(s, w, 8);
  lv_slider_set_range(s, lo, 100);
  lv_obj_set_style_bg_color(s, ACCENT, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s, ACCENT, LV_PART_KNOB);
  lv_obj_set_ext_click_area(s, 14);
  lv_obj_remove_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_event_cb(
      s,
      [](lv_event_t* e) {
        int v = lv_slider_get_value((lv_obj_t*)lv_event_get_target(e));
        bool isNight = lv_event_get_user_data(e) != nullptr;
        app::setBrightness(isNight ? -1 : v, isNight ? v : -1);
        setText(isNight ? lBrNight : lBrDay, std::to_string(v) + " %");
      },
      LV_EVENT_VALUE_CHANGED, night ? (void*)1 : nullptr);
  return s;
}

void buildScreen(lv_obj_t* p) {
  lv_obj_t* l1 = label(p, &font_sl_20, FG, "Svetlost");
  lv_obj_set_pos(l1, 24, 18);
  brDay = brightSlider(p, 230, 28, 300, 5, false);
  lBrDay = label(p, &font_sl_20, ACCENT, "");
  lv_obj_set_pos(lBrDay, 552, 18);
  lv_obj_t* l2 = label(p, &font_sl_20, FG, "Nočna svetlost");
  lv_obj_set_pos(l2, 24, 68);
  brNight = brightSlider(p, 230, 78, 300, 0, true);
  lBrNight = label(p, &font_sl_20, ACCENT, "");
  lv_obj_set_pos(lBrNight, 552, 68);
  lv_obj_t* note = label(p, &font_sl_16, MUTED, "Ponoči se zaslon zatemni po urniku (nastavitve v brskalniku). Dotik ga takoj osvetli.");
  lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(note, 592);
  lv_obj_set_pos(note, 24, 118);
}

void buildWeather(lv_obj_t* p) {
  lWxTemp = label(p, &font_sl_96, FG, "--");
  lv_obj_set_pos(lWxTemp, 14, 6);
  lWxUnit = label(p, &font_sl_28, ACCENT, "°C");
  lv_obj_set_pos(lWxUnit, 120, 18);
  lWxText = label(p, &font_sl_20, FG);
  lv_obj_set_pos(lWxText, 14, 114);
  oneLine(lWxText, 220);
  lWxPlace = label(p, &font_sl_16, MUTED);
  lv_obj_set_pos(lWxPlace, 14, 142);
  oneLine(lWxPlace, 220);
  for (int i = 0; i < 3; i++) {
    int x = 242 + i * 132;
    wxCard[i] = box(p, x, 10, 126, 152, PANEL);
    wxDay[i] = label(wxCard[i], &font_sl_16, ACCENT);
    lv_obj_set_pos(wxDay[i], 10, 8);
    oneLine(wxDay[i], 106);
    wxDesc[i] = label(wxCard[i], &font_sl_16, FG);
    lv_obj_set_pos(wxDesc[i], 10, 32);
    oneLine(wxDesc[i], 106);
    wxHi[i] = label(wxCard[i], &font_sl_28, FG);
    lv_obj_set_pos(wxHi[i], 10, 66);
    wxLo[i] = label(wxCard[i], &font_sl_20, MUTED);
    lv_obj_set_pos(wxLo[i], 10, 108);
  }
}

void buildCalendar(lv_obj_t* p) {
  lMonth = label(p, &font_sl_16, ACCENT);
  lv_obj_set_pos(lMonth, 54, 6);
  lv_obj_set_width(lMonth, 170);
  lv_obj_set_style_text_align(lMonth, LV_TEXT_ALIGN_CENTER, 0);
  button(p, 8, 2, 44, 26, LV_SYMBOL_LEFT, [](lv_event_t*) { monthOffset--; calShownDay = -1; refresh(); });
  button(p, 226, 2, 44, 26, LV_SYMBOL_RIGHT, [](lv_event_t*) { monthOffset++; calShownDay = -1; refresh(); });
  calGrid = box(p, 8, 30, 264, 140, BG);
  static const char* hd[] = {"po", "to", "sr", "če", "pe", "so", "ne"};
  for (int i = 0; i < 7; i++) {
    lv_obj_t* l = label(calGrid, &font_sl_16, MUTED, hd[i]);
    lv_obj_set_pos(l, i * 37, 0);
    lv_obj_set_width(l, 34);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  }
  for (int i = 0; i < 42; i++) {
    lv_obj_t* l = label(calGrid, &font_sl_16, FG);
    lv_obj_set_pos(l, (i % 7) * 37, 20 + (i / 7) * 20);
    lv_obj_set_size(l, 34, 19);
    lv_obj_set_style_radius(l, 5, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    calCells[i] = l;
  }
  calList = column(p, 286, 8, 346, 158);
}

void refreshCalendar(const app::Snapshot& s) {
  long today = core::localDay(s.now);
  std::string sig = std::to_string(s.dataVersion) + "/" + std::to_string(s.now / 600);
  if (today == calShownDay && sig == calSig) return;
  calShownDay = today;
  calSig = sig;
  int y, m, d;
  core::civilFromDays(today, y, m, d);
  int idx = y * 12 + (m - 1) + monthOffset;
  int vy = idx / 12, vm = idx % 12 + 1;
  long first = core::daysFromCivil(vy, vm, 1);
  long nextFirst = core::daysFromCivil(vm == 12 ? vy + 1 : vy, vm == 12 ? 1 : vm + 1, 1);
  setText(lMonth, std::string(MONTHS[vm - 1]) + " " + std::to_string(vy));
  long start = first - core::weekdayMon0(first);
  for (int i = 0; i < 42; i++) {
    long day = start + i;
    bool inMonth = day >= first && day < nextFirst;
    int cy, cm, cd;
    core::civilFromDays(day, cy, cm, cd);
    setText(calCells[i], inMonth ? std::to_string(cd) : "");
    bool has = inMonth && !core::occurrencesOn(s.events, day).empty();
    bool isToday = inMonth && day == today;
    lv_obj_set_style_bg_opa(calCells[i], isToday || has ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(calCells[i], isToday ? ACCENT : PANEL, 0);
    lv_obj_set_style_text_color(calCells[i], isToday ? BG : has ? ACCENT : FG, 0);
  }
  lv_obj_clean(calList);
  auto list = core::upcoming(s.events, s.now, 12);
  if (list.empty()) label(calList, &font_sl_16, MUTED, "Ni prihajajočih dogodkov.\nDodaj jih v brskalniku.");
  for (const auto& o : list) {
    lv_obj_t* row = box(calList, 0, 0, 340, 46, PANEL);
    std::string when = o.day == today ? "danes" : o.day == today + 1 ? "jutri" : core::formatDateShort(o.day);
    if (!o.allDay) when += "  " + core::formatHm(o.start);
    lv_obj_t* a = label(row, &font_sl_16, ACCENT, when.c_str());
    lv_obj_set_pos(a, 10, 3);
    lv_obj_t* b = label(row, &font_sl_16, FG, o.title.c_str());
    lv_obj_set_pos(b, 10, 23);
    oneLine(b, 320);
  }
}

void buildRadio(lv_obj_t* p) {
  rList = column(p, 8, 8, 232, 158);
  lStation = label(p, &font_sl_20, FG);
  lv_obj_set_pos(lStation, 256, 12);
  oneLine(lStation, 372);
  lTitle = label(p, &font_sl_16, ACCENT);
  lv_obj_set_pos(lTitle, 256, 42);
  oneLine(lTitle, 372);
  lRStatus = label(p, &font_sl_16, MUTED);
  lv_obj_set_pos(lRStatus, 256, 64);
  oneLine(lRStatus, 372);
  button(p, 256, 90, 80, 44, LV_SYMBOL_PREV, [](lv_event_t*) { app::radioStep(-1); });
  button(p, 344, 90, 80, 44, LV_SYMBOL_PLAY, [](lv_event_t*) {
    if (app::snapshot().player.radioPlaying) app::radioStop();
    else app::radioPlay(0);
  }, nullptr, &bRPlayLbl);
  button(p, 432, 90, 80, 44, LV_SYMBOL_NEXT, [](lv_event_t*) { app::radioStep(1); });
  button(p, 520, 90, 108, 44, "Zaspi", onSleepTap, nullptr, &bRSleepLbl);
  rVol = volumeSlider(p, 258, 152, 370);
}

void refreshRadio(const app::Snapshot& s) {
  const auto& pl = s.player;
  std::string sig = core::stationsToJson(s.stations).dump(-1, ' ', false, core::json::error_handler_t::replace) +
                    std::to_string(pl.stationId) + (pl.radioPlaying ? "p" : "s");
  if (sig != radioSig) {
    radioSig = sig;
    lv_obj_clean(rList);
    for (const auto& st : s.stations) {
      lv_obj_t* b = button(rList, 0, 0, 226, 36, "",
                           [](lv_event_t* e) { app::radioPlay((int)(intptr_t)lv_event_get_user_data(e)); },
                           (void*)(intptr_t)st.id);
      lv_obj_t* l = lv_obj_get_child(b, 0);
      lv_obj_set_style_text_font(l, &font_sl_16, 0);
      lv_label_set_text(l, st.name.c_str());
      oneLine(l, 200);
      lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
      if (pl.radioPlaying && st.id == pl.stationId) lv_obj_set_style_text_color(l, ACCENT, 0);
    }
  }
  setText(lStation, pl.stationName.empty() ? "Internetni radio" : pl.stationName);
  setText(lTitle, pl.radioTitle);
  setText(lRStatus, pl.radioStatus.empty() ? "ustavljeno" : pl.radioStatus);
  setText(bRPlayLbl, pl.radioPlaying ? LV_SYMBOL_STOP : LV_SYMBOL_PLAY);
  setText(bRSleepLbl, sleepText(s.sleepSec));
}

void buildSpotify(lv_obj_t* p) {
  lv_obj_t* h = label(p, &font_sl_16, GREEN, "SPOTIFY CONNECT");
  lv_obj_set_pos(h, 16, 10);
  lTrack = label(p, &font_sl_28, FG);
  lv_obj_set_pos(lTrack, 16, 36);
  oneLine(lTrack, 608);
  lArtist = label(p, &font_sl_20, MUTED);
  lv_obj_set_pos(lArtist, 16, 74);
  oneLine(lArtist, 608);
  button(p, 16, 112, 74, 48, LV_SYMBOL_PREV, [](lv_event_t*) { app::spotifyStep(-1); });
  button(p, 98, 112, 74, 48, LV_SYMBOL_PLAY, [](lv_event_t*) { app::spotifyToggle(); }, nullptr, &bSpPlayLbl);
  button(p, 180, 112, 74, 48, LV_SYMBOL_NEXT, [](lv_event_t*) { app::spotifyStep(1); });
  button(p, 262, 112, 106, 48, "Zaspi", onSleepTap, nullptr, &bSpSleepLbl);
  spVol = volumeSlider(p, 376, 132, 250);
  lSpState = label(p, &font_sl_16, MUTED);
  lv_obj_align(lSpState, LV_ALIGN_TOP_RIGHT, -16, 10);
}

void refreshSpotify(const app::Snapshot& s) {
  const auto& pl = s.player;
  if (!pl.spotifyEnabled) {
    setText(lTrack, "Spotify je izklopljen");
    setText(lArtist, "Vklopiš ga v nastavitvah v brskalniku.");
    setText(lSpState, "");
  } else if (!pl.spotifyConnected) {
    setText(lTrack, "Čakam na povezavo");
    setText(lArtist, "V aplikaciji Spotify izberi napravo \"" + s.deviceName + "\".");
    setText(lSpState, "ni povezan");
  } else {
    setText(lTrack, pl.track.empty() ? "Povezan" : pl.track);
    setText(lArtist, pl.artist);
    setText(lSpState, pl.spotifyPlaying ? "predvaja" : "pavza");
  }
  setText(bSpPlayLbl, pl.spotifyPlaying ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
  setText(bSpSleepLbl, sleepText(s.sleepSec));
}

void refreshAlarms(const app::Snapshot& s) {
  std::string sig = core::alarmsToJson(s.alarms).dump(-1, ' ', false, core::json::error_handler_t::replace);
  if (sig == alarmSig) return;
  alarmSig = sig;
  lv_obj_clean(aList);
  if (s.alarms.empty()) label(aList, &font_sl_16, MUTED, "Ni budilk. Dodaj jih v brskalniku.");
  for (const auto& a : s.alarms) {
    lv_obj_t* row = box(aList, 0, 0, 616, 48, PANEL);
    lv_obj_t* t = label(row, &font_sl_28, a.enabled ? FG : MUTED, a.time.c_str());
    lv_obj_set_pos(t, 12, 6);
    std::string days;
    static const char* d[] = {"po", "to", "sr", "če", "pe", "so", "ne"};
    if (a.days == 0) days = "enkrat";
    else if (a.days == 127) days = "vsak dan";
    else if (a.days == 31) days = "delavniki";
    else if (a.days == 96) days = "vikend";
    else
      for (int i = 0; i < 7; i++)
        if (a.days & (1 << i)) days += std::string(days.empty() ? "" : " ") + d[i];
    lv_obj_t* l = label(row, &font_sl_16, MUTED, (a.label.empty() ? days : a.label + "  |  " + days).c_str());
    lv_obj_set_pos(l, 120, 15);
    oneLine(l, 400);
    lv_obj_t* sw = lv_switch_create(row);
    lv_obj_set_pos(sw, 540, 10);
    lv_obj_set_size(sw, 60, 28);
    lv_obj_set_style_bg_color(sw, ACCENT, (int)LV_PART_INDICATOR | (int)LV_STATE_CHECKED);
    if (a.enabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(
        sw,
        [](lv_event_t* e) {
          lv_obj_t* o = (lv_obj_t*)lv_event_get_target(e);
          app::alarmEnable((int)(intptr_t)lv_event_get_user_data(e), lv_obj_has_state(o, LV_STATE_CHECKED));
        },
        LV_EVENT_VALUE_CHANGED, (void*)(intptr_t)a.id);
  }
}

void buildOverlays(lv_obj_t* scr) {
  alertBox = box(scr, 0, 0, W, H, BG);
  lv_obj_set_style_radius(alertBox, 0, 0);
  alertTitle = label(alertBox, &font_sl_28, ACCENT);
  lv_obj_set_pos(alertTitle, 20, 16);
  oneLine(alertTitle, 600);
  alertText = label(alertBox, &font_sl_20, FG);
  lv_obj_set_pos(alertText, 20, 58);
  oneLine(alertText, 600);
  alertSnoozeBtn = button(alertBox, 20, 100, 290, 60, "Dremež", [](lv_event_t*) { app::alertSnooze(); });
  lv_obj_t* stop = button(alertBox, 330, 100, 290, 60, "V redu", [](lv_event_t*) { app::alertDismiss(); });
  lv_obj_set_style_bg_color(stop, RED, 0);
  lv_obj_add_flag(alertBox, LV_OBJ_FLAG_HIDDEN);

  apBox = box(scr, 0, 0, W, H, BG);
  lv_obj_t* t = label(apBox, &font_sl_28, ACCENT, "Nastavitev Wi-Fi");
  lv_obj_set_pos(t, 20, 14);
  apText = label(apBox, &font_sl_20, FG);
  lv_obj_set_pos(apText, 20, 58);
  button(apBox, 540, 12, 84, 36, "Skrij", [](lv_event_t*) { lv_obj_add_flag(apBox, LV_OBJ_FLAG_USER_1); });
  lv_obj_add_flag(apBox, LV_OBJ_FLAG_HIDDEN);
}

void setHidden(lv_obj_t* o, bool hidden) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == hidden) return;  // brez nepotrebnega izrisa
  if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}

}  // namespace

void refreshScreen(const app::Snapshot& s) {
  if (!lv_obj_has_state(brDay, LV_STATE_PRESSED)) lv_slider_set_value(brDay, s.brightness, LV_ANIM_OFF);
  if (!lv_obj_has_state(brNight, LV_STATE_PRESSED)) lv_slider_set_value(brNight, s.nightBrightness, LV_ANIM_OFF);
  setText(lBrDay, std::to_string(s.brightness) + " %");
  setText(lBrNight, std::to_string(s.nightBrightness) + " %");
}

void refreshWeather(const app::Snapshot& s) {
  const auto& w = s.weather;
  setText(lClockTemp, w.valid ? std::to_string(w.temp) + " °C" : "");
  if (!w.valid) {
    setText(lWxTemp, "--");
    setText(lWxText, !w.configured ? "Vreme ni nastavljeno" : "Ni podatkov");
    setText(lWxPlace, !w.configured ? "Kraj vpiši v brskalniku." : w.error.empty() ? w.place : w.error);
    for (int i = 0; i < 3; i++) setHidden(wxCard[i], true);
  } else {
    setText(lWxTemp, std::to_string(w.temp));
    lv_obj_update_layout(lWxTemp);
    lv_obj_align_to(lWxUnit, lWxTemp, LV_ALIGN_OUT_RIGHT_TOP, 4, 12);
    setText(lWxText, w.text);
    setText(lWxPlace, w.place);
    for (int i = 0; i < 3; i++) {
      bool has = i < (int)w.days.size();
      setHidden(wxCard[i], !has);
      if (!has) continue;
      setText(wxDay[i], w.days[i].label);
      setText(wxDesc[i], w.days[i].text);
      setText(wxHi[i], std::to_string(w.days[i].tmax) + " °C");
      setText(wxLo[i], "min " + std::to_string(w.days[i].tmin) + " °C");
    }
  }
}

void refresh() {
  app::Snapshot s = app::snapshot();
  struct tm tm_;
  localtime_r(&s.now, &tm_);
  char buf[64];
  if (s.timeValid) {
    snprintf(buf, sizeof(buf), "%02d:%02d", tm_.tm_hour, tm_.tm_min);
    setText(lTime, buf);
    setText(lWeekday, WEEKDAYS[(tm_.tm_wday + 6) % 7]);
    snprintf(buf, sizeof(buf), "%d. %s %d", tm_.tm_mday, MONTHS[tm_.tm_mon], tm_.tm_year + 1900);
    setText(lDate, buf);
  } else {
    setText(lTime, "--:--");
    setText(lWeekday, "ura ni nastavljena");
    setText(lDate, "čakam na internet");
  }
  if (s.nextAlarm) {
    setText(lNextAlarm, std::string(LV_SYMBOL_BELL "  ") + core::formatDateShort(core::localDay(s.nextAlarm)) +
                            " ob " + core::formatHm(s.nextAlarm));
  } else {
    setText(lNextAlarm, LV_SYMBOL_BELL "  ni vklopljene budilke");
  }
  static std::vector<core::Occurrence> up;
  static std::string upSig;
  std::string nowSig = std::to_string(s.dataVersion) + "/" + std::to_string(s.now / 60) + (s.timeValid ? "v" : "");
  if (nowSig != upSig) {
    upSig = nowSig;
    up = s.timeValid ? core::upcoming(s.events, s.now, 1) : std::vector<core::Occurrence>{};
  }
  if (!up.empty()) {
    long today = core::localDay(s.now);
    std::string when = up[0].day == today ? "danes" : up[0].day == today + 1 ? "jutri"
                                                                            : core::formatDateShort(up[0].day);
    if (!up[0].allDay) when += " " + core::formatHm(up[0].start);
    setText(lNextEvent, std::string(LV_SYMBOL_LIST "  ") + when + ": " + up[0].title);
  } else {
    setText(lNextEvent, LV_SYMBOL_LIST "  ni dogodkov");
  }
  std::string st = s.wifiOk ? std::string(LV_SYMBOL_WIFI "  ") + s.ip : std::string(LV_SYMBOL_WARNING "  brez povezave");
  if (s.battery >= 0) st += "   " LV_SYMBOL_BATTERY_FULL " " + std::to_string(s.battery) + " %";
  setText(lStatus, st);
  const auto& pl = s.player;
  if (pl.radioPlaying)
    setText(lPlaying, std::string(LV_SYMBOL_AUDIO "  ") + (pl.radioTitle.empty() ? pl.stationName : pl.radioTitle));
  else if (pl.spotifyPlaying)
    setText(lPlaying, std::string(LV_SYMBOL_AUDIO "  ") + pl.artist + " - " + pl.track);
  else
    setText(lPlaying, "");

  if (s.timeValid) refreshCalendar(s);
  refreshScreen(s);
  refreshWeather(s);
  refreshRadio(s);
  refreshSpotify(s);
  refreshAlarms(s);
  for (lv_obj_t* v : {rVol, spVol})
    if (!lv_obj_has_state(v, LV_STATE_PRESSED)) lv_slider_set_value(v, s.volume, LV_ANIM_OFF);

  static int shownSerial = 0;
  if (s.alert.active) {
    setText(alertTitle, std::string(s.alert.isAlarm ? LV_SYMBOL_BELL "  " : LV_SYMBOL_LIST "  ") + s.alert.title);
    setText(alertText, s.alert.text);
    setHidden(alertSnoozeBtn, !s.alert.isAlarm);
    if (s.alert.serial != shownSerial) {
      shownSerial = s.alert.serial;
      lv_obj_move_foreground(alertBox);
    }
  }
  setHidden(alertBox, !s.alert.active);

  bool showAp = !s.apSsid.empty() && !lv_obj_has_flag(apBox, LV_OBJ_FLAG_USER_1);
  if (showAp)
    setText(apText, "1. Poveži se na omrežje:  " + s.apSsid + "\n2. Geslo:  " + s.apPass +
                        "\n3. V brskalniku odpri:  http://192.168.4.1");
  setHidden(apBox, !showAp);
}

void showPage(int index) {
  if (index >= 0 && index < 7) lv_tileview_set_tile_by_index(tv, index, 0, LV_ANIM_OFF);
}

void create() {
  lv_obj_t* scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, BG, 0);
  tv = lv_tileview_create(scr);
  lv_obj_set_size(tv, W, H);
  lv_obj_set_style_bg_color(tv, BG, 0);
  lv_obj_set_scrollbar_mode(tv, LV_SCROLLBAR_MODE_OFF);
  for (int i = 0; i < 7; i++) {
    pages[i] = lv_tileview_add_tile(tv, i, 0, LV_DIR_HOR);
    lv_obj_remove_flag(pages[i], LV_OBJ_FLAG_SCROLL_ELASTIC);
  }
  buildClock(pages[0]);
  buildWeather(pages[1]);
  buildCalendar(pages[2]);
  buildRadio(pages[3]);
  buildSpotify(pages[4]);
  aList = column(pages[5], 12, 8, 616, 158);
  buildScreen(pages[6]);
  buildOverlays(scr);
  lv_timer_create([](lv_timer_t*) { refresh(); }, 500, nullptr);
  refresh();
}

}  // namespace ui
