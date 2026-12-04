#pragma once

namespace ui {
void create();              // klicati z zaklenjenim LVGL
void refresh();             // periodično osveževanje (kliče ga LVGL timer)
void showPage(int index);   // 0 ura, 1 koledar, 2 radio, 3 spotify, 4 budilke
}  // namespace ui
