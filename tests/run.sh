#!/bin/sh
# Testi logike in API na računalniku (potrebuje g++).
set -e
cd "$(dirname "$0")/.."
mkdir -p tests/out
INC=cspot/cspot/bell/external/nlohmann_json/include
CORE="main/core/model.cpp main/core/schedule.cpp main/core/api.cpp main/core/stream_utils.cpp main/core/weather_utils.cpp"
FLAGS="-std=gnu++20 -g -Wall -Wextra -Wno-missing-field-initializers -I$INC"
g++ $FLAGS -fsanitize=address,undefined tests/test_core.cpp $CORE -o tests/out/test_core
tests/out/test_core
g++ $FLAGS tests/api_cli.cpp $CORE -o tests/out/api_cli
