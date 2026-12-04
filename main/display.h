#pragma once

namespace display {
void init();    // LCD, dotik, LVGL in opravilo za izrisovanje; ustvari uporabniški vmesnik
void wake();    // začasno polna svetlost (po dotiku ali opozorilu)
bool recentlyTouched();
}  // namespace display
