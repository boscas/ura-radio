#pragma once
#include <string>

#include "core/model.h"

namespace net {

struct State {
  bool connected = false;
  std::string ip, apSsid, apPass;  // apSsid ni prazen, dokler je vklopljena dostopna točka
};

void start(const core::Settings& settings);
State state();
core::json scan();
bool timeSynced();  // true enkrat po vsaki uskladitvi s strežnikom NTP

}  // namespace net
