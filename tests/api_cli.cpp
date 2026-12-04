// Ena zahteva API z ukazne vrstice (za tests/dev_server.py). Stanje naprave je izmišljeno.
#include <cstdio>
#include <iostream>
#include <iterator>

#include "../main/core/api.h"

struct Hooks : core::ApiHooks {
  core::json status() override {
    return {{"timeValid", true}, {"timeText", "pet 4. 12. 12:00"}, {"wifi", true}, {"ip", "192.168.1.42"},
            {"ap", false}, {"battery", 83}, {"volume", 50}, {"nextAlarm", ""}, {"restartNeeded", false},
            {"player", {{"radioPlaying", false}, {"stationName", "SomaFM Groove Salad"}, {"radioTitle", ""},
                        {"radioStatus", ""}, {"spotifyEnabled", true}, {"spotifyConnected", false}, {"track", ""},
                        {"artist", ""}}},
            {"alert", {{"active", false}, {"isAlarm", false}, {"title", ""}, {"text", ""}}}};
  }
  std::string command(const core::json&) override { return ""; }
  core::json wifiScan() override { return core::json::array({{{"ssid", "Domace"}, {"rssi", -50}}}); }
  void changed(const std::string&) override {}
};

int main(int argc, char** argv) {
  if (argc < 4) return 2;
  core::Store store(argv[1]);
  store.load();
  Hooks hooks;
  std::string body((std::istreambuf_iterator<char>(std::cin)), {});
  auto r = core::handleApi(store, hooks, argv[2], argv[3], body);
  printf("%d\n%s", r.status, r.body.c_str());
}
