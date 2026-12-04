// Pomožne funkcije za internetni radio: seznami predvajanja, ICY metapodatki, ADTS.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace core {

// Prvi http(s) naslov iz vsebine .m3u ali .pls; prazno, če ga ni.
std::string firstUrlFromPlaylist(const std::string& body);
bool looksLikePlaylist(const std::string& url, const std::string& contentType);
bool looksLikeHls(const std::string& body);

// Iz toka z ICY metapodatki loči zvok od naslovov skladb.
class IcyFilter {
 public:
  using AudioCb = std::function<bool(const uint8_t*, size_t)>;  // false = prekini
  using TitleCb = std::function<void(const std::string&)>;
  void reset(size_t metaInterval);  // 0 = tok brez metapodatkov
  bool feed(const uint8_t* data, size_t len, const AudioCb& audio, const TitleCb& title);

 private:
  size_t interval_ = 0, audioLeft_ = 0, metaLeft_ = 0;
  bool expectLen_ = false;
  std::string meta_;
};

// StreamTitle='...'; ; pretvori Latin-1 v UTF-8, če niz ni veljaven UTF-8
std::string parseStreamTitle(const std::string& meta);
std::string toUtf8(const std::string& s);

// Glava ADTS na začetku bufferja: vrne dolžino okvirja ali 0.
size_t adtsFrame(const uint8_t* p, size_t len, int& sampleRate);

}  // namespace core
