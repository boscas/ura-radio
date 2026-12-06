// Vreme (Open-Meteo): naslov poizvedbe, razčlenitev odgovora in slovenski opisi (brez odvisnosti od ESP-IDF).
#pragma once
#include <string>
#include <vector>

#include "model.h"

namespace core {

struct WeatherDay {
  std::string date;  // YYYY-MM-DD
  int tmax = 0, tmin = 0, code = 0;  // °C (zaokroženo), koda WMO
};

struct Forecast {
  bool valid = false;
  int temp = 0, code = 0;  // trenutno
  std::vector<WeatherDay> days;  // prvi je danes
};

std::string weatherUrl(double lat, double lon);
std::string weatherText(int code);                    // koda WMO -> kratek slovenski opis
std::string weekdayName(const std::string& isoDate);  // "2026-12-06" -> "nedelja", "" če datum ni veljaven
std::string parseForecast(const json& j, Forecast& out);  // "" = uspeh

}  // namespace core
