// Internetni radio: MP3 in AAC (ADTS) po HTTP/HTTPS, seznami .m3u/.pls, naslovi ICY.
#pragma once
#include <cstdint>
#include <string>

namespace radio {

struct State {
  bool playing = false;  // zahtevano predvajanje
  std::string title, status;
};

void init();
void play(const std::string& url);
void stop();
State state();
int64_t msSinceAudio();  // od zadnjega dekodiranega zvoka (ali od ukaza play)

}  // namespace radio
