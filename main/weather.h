// Vreme prek Open-Meteo: napoved se prebere vsakih 30 minut, ko je ura povezana v omrežje.
#pragma once
#include <string>

#include "core/weather_utils.h"

namespace weather {

struct State {
  bool configured = false;  // kraj je nastavljen
  std::string place, error;
  core::Forecast forecast;
  int ageMin = -1;  // minut od zadnjega uspešnega branja, -1 = še nikoli
};

void init();  // zažene opravilo
void configure(const std::string& place, double lat, double lon);  // prazno ime = vreme izklopljeno
State state();

}  // namespace weather
