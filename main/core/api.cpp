#include "api.h"

namespace core {

static std::string dump(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }
static ApiResponse ok(const json& j) { return {200, dump(j)}; }
static ApiResponse fail(int code, const std::string& msg) { return {code, dump({{"error", msg}})}; }

ApiResponse handleApi(Store& store, ApiHooks& hooks, const std::string& method, const std::string& path,
                      const std::string& body) {
  if (method == "GET") {
    if (path == "/api/status") return ok(hooks.status());
    if (path == "/api/wifi/scan") return ok(hooks.wifiScan());
    if (path == "/api/data" || path == "/api/export") {
      std::lock_guard<std::recursive_mutex> lock(store.mutex);
      return ok({{"settings", settingsToJson(store.data.settings, false)},
                 {"alarms", alarmsToJson(store.data.alarms)},
                 {"events", eventsToJson(store.data.events)},
                 {"stations", stationsToJson(store.data.stations)}});
    }
    return fail(404, "ni najdeno");
  }

  if (method != "PUT" && method != "POST") return fail(405, "metoda ni podprta");
  json j = json::parse(body, nullptr, false);
  if (j.is_discarded()) return fail(400, "neveljaven JSON");

  if (method == "POST" && path == "/api/command") {
    if (!j.is_object() || !j.contains("cmd") || !j["cmd"].is_string()) return fail(400, "manjka ukaz");
    std::string err;
    try {
      err = hooks.command(j);
    } catch (const std::exception& e) {
      err = e.what();
    }
    return err.empty() ? ok({{"ok", true}}) : fail(400, err);
  }

  if (method != "PUT") return fail(404, "ni najdeno");
  std::string what, err;
  bool saved = false;
  json result;
  {
    std::lock_guard<std::recursive_mutex> lock(store.mutex);
    if (path == "/api/settings") {
      what = "settings";
      err = settingsFromJson(j, store.data.settings);
      if (err.empty()) saved = store.saveSettings(), result = settingsToJson(store.data.settings, false);
    } else if (path == "/api/alarms") {
      what = "alarms";
      err = alarmsFromJson(j, store.data.alarms);
      if (err.empty()) saved = store.saveAlarms(), result = alarmsToJson(store.data.alarms);
    } else if (path == "/api/events") {
      what = "events";
      err = eventsFromJson(j, store.data.events);
      if (err.empty()) saved = store.saveEvents(), result = eventsToJson(store.data.events);
    } else if (path == "/api/stations") {
      what = "stations";
      err = stationsFromJson(j, store.data.stations);
      if (err.empty()) saved = store.saveStations(), result = stationsToJson(store.data.stations);
    } else {
      return fail(404, "ni najdeno");
    }
  }
  if (!err.empty()) return fail(400, err);
  hooks.changed(what);
  if (!saved) return fail(500, "shranjevanje ni uspelo");
  return ok(result);
}

}  // namespace core
