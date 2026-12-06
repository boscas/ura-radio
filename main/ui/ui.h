#pragma once

namespace ui {
void create();              // klicati z zaklenjenim LVGL
void refresh();             // periodično osveževanje (kliče ga LVGL timer)
void showPage(int index);   // 0 ura, 1 vreme, 2 koledar, 3 radio, 4 spotify, 5 budilke, 6 zaslon
}  // namespace ui
