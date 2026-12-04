// REST API spletnega vmesnika, neodvisen od strežnika (isti kodi služita ESP in testom).
#pragma once
#include <string>

#include "model.h"

namespace core {

struct ApiHooks {
  virtual ~ApiHooks() = default;
  virtual json status() = 0;
  virtual std::string command(const json& cmd) = 0;  // "" = uspeh
  virtual json wifiScan() = 0;
  virtual void changed(const std::string& what) = 0;  // settings|alarms|events|stations
};

struct ApiResponse {
  int status;
  std::string body;
};

ApiResponse handleApi(Store& store, ApiHooks& hooks, const std::string& method, const std::string& path,
                      const std::string& body);

}  // namespace core
