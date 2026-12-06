#include "weather_utils.h"

#include <cmath>
#include <cstdio>

#include "schedule.h"

namespace core {

std::string weatherUrl(double lat, double lon) {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,weather_code&daily=weather_code,temperature_2m_max,temperature_2m_min"
           "&timezone=auto&forecast_days=3",
           lat, lon);
  return buf;
}

std::string weatherText(int code) {
  switch (code) {
    case 0: return "Jasno";
    case 1: return "Skoraj jasno";
    case 2: return "Delno oblačno";
    case 3: return "Oblačno";
    case 45: case 48: return "Megla";
    case 51: case 53: case 55: return "Rosenje";
    case 56: case 57: return "Ledeno rosenje";
    case 61: return "Rahel dež";
    case 63: return "Dež";
    case 65: return "Močan dež";
    case 66: case 67: return "Ledeni dež";
    case 71: return "Rahel sneg";
    case 73: return "Sneg";
    case 75: return "Močan sneg";
    case 77: return "Snežna zrna";
    case 80: case 81: return "Plohe";
    case 82: return "Močne plohe";
    case 85: case 86: return "Snežne plohe";
    case 95: return "Nevihta";
    case 96: case 99: return "Nevihta s točo";
    default: return "Neznano";
  }
}

std::string weekdayName(const std::string& isoDate) {
  static const char* NAMES[] = {"ponedeljek", "torek", "sreda", "četrtek", "petek", "sobota", "nedelja"};
  int y, m, d;
  char tail;
  if (sscanf(isoDate.c_str(), "%d-%d-%d%c", &y, &m, &d, &tail) != 3 || m < 1 || m > 12 || d < 1 || d > 31) return "";
  return NAMES[weekdayMon0(daysFromCivil(y, m, d))];
}

static bool number(const json& j, const char* key, double& out) {
  auto it = j.find(key);
  if (it == j.end() || !it->is_number()) return false;
  out = it->get<double>();
  return true;
}

std::string parseForecast(const json& j, Forecast& out) {
  Forecast f;
  if (!j.is_object() || !j.contains("current") || !j["current"].is_object()) return "odgovor nima trenutnega vremena";
  double t, c;
  if (!number(j["current"], "temperature_2m", t) || !number(j["current"], "weather_code", c))
    return "odgovor nima temperature";
  f.temp = static_cast<int>(std::lround(t));
  f.code = static_cast<int>(c);
  if (j.contains("daily") && j["daily"].is_object()) {
    const json& d = j["daily"];
    if (d.contains("time") && d["time"].is_array() && d.contains("temperature_2m_max") && d.contains("temperature_2m_min") &&
        d.contains("weather_code") && d["temperature_2m_max"].is_array() && d["temperature_2m_min"].is_array() &&
        d["weather_code"].is_array()) {
      size_t n = std::min({d["time"].size(), d["temperature_2m_max"].size(), d["temperature_2m_min"].size(),
                           d["weather_code"].size(), static_cast<size_t>(7)});
      for (size_t i = 0; i < n; i++) {
        if (!d["time"][i].is_string() || !d["temperature_2m_max"][i].is_number() ||
            !d["temperature_2m_min"][i].is_number() || !d["weather_code"][i].is_number())
          break;  // na dan brez podatka se ustavimo
        WeatherDay day;
        day.date = d["time"][i].get<std::string>();
        day.tmax = static_cast<int>(std::lround(d["temperature_2m_max"][i].get<double>()));
        day.tmin = static_cast<int>(std::lround(d["temperature_2m_min"][i].get<double>()));
        day.code = d["weather_code"][i].get<int>();
        f.days.push_back(day);
      }
    }
  }
  f.valid = true;
  out = f;
  return "";
}

}  // namespace core
