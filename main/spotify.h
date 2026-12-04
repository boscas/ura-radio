// Spotify Connect (cspot). Zahteva Spotify Premium.
#pragma once
#include <functional>
#include <string>

namespace spotify {

struct State {
  bool connected = false, playing = false;
  std::string track, artist;
};

struct Callbacks {
  std::function<void()> playbackStarted;  // Spotify je začel predvajati
  std::function<void(int)> volume;        // 0..100 iz aplikacije Spotify
};

void start(const std::string& deviceName, int bitrate, Callbacks cb);  // po vzpostavitvi omrežja
State state();
void pause();
void toggle();
void next();
void previous();
void setVolume(int percent);
void persist();  // shrani prijavo v NVS; klicati iz opravila z internim skladom
void logout();   // pozabi prijavo (učinkuje po ponovnem zagonu)

}  // namespace spotify
