// Edini lastnik zvočnega izhoda (ES8311). Viri morajo imeti "fokus", sicer se njihov zvok ne predvaja.
#pragma once
#include <cstddef>
#include <cstdint>

namespace audio {

enum class Source { NONE, RADIO, SPOTIFY, ALARM };

void init();
void claim(Source s);
void release(Source s);  // samo, če ima fokus ta vir
Source focus();

// 16-bitni PCM. Vrne false, če vir trenutno nima fokusa (klicatelj naj počaka ali zavrže).
bool write(Source s, const void* pcm, size_t bytes, uint32_t sampleRate, int channels);

void setVolume(int percent);          // glavna glasnost
void setOverrideVolume(int percent);  // za budilko; -1 = izklopi
void chime(bool beep, int volume);    // kratek zvok obvestila, prek karkoli že igra
void idle();                          // klicati občasno: po tišini izklopi ojačevalnik

}  // namespace audio
