#include "stream_utils.h"

#include <algorithm>
#include <cctype>

namespace core {

static std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}

std::string firstUrlFromPlaylist(const std::string& body) {
  size_t pos = 0;
  while (pos < body.size()) {
    size_t end = body.find('\n', pos);
    if (end == std::string::npos) end = body.size();
    std::string line = body.substr(pos, end - pos);
    pos = end + 1;
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.erase(0, 1);
    if (line.empty() || line[0] == '#') continue;
    std::string l = lower(line);
    if (l.rfind("file", 0) == 0) {  // .pls: File1=http://...
      size_t eq = line.find('=');
      if (eq == std::string::npos) continue;
      line = line.substr(eq + 1);
      l = lower(line);
    }
    if (l.rfind("http://", 0) == 0 || l.rfind("https://", 0) == 0) return line;
  }
  return "";
}

bool looksLikePlaylist(const std::string& url, const std::string& contentType) {
  std::string t = lower(contentType), u = lower(url.substr(0, url.find('?')));
  if (t.find("mpegurl") != std::string::npos || t.find("scpls") != std::string::npos) return true;
  for (const char* ext : {".m3u", ".m3u8", ".pls"}) {
    std::string e = ext;
    if (u.size() >= e.size() && u.compare(u.size() - e.size(), e.size(), e) == 0)
      return t.find("audio/mpeg") != 0 && t.find("audio/aac") != 0;
  }
  return false;
}

bool looksLikeHls(const std::string& body) { return body.find("#EXT-X-") != std::string::npos; }

void IcyFilter::reset(size_t metaInterval) {
  interval_ = audioLeft_ = metaInterval;
  metaLeft_ = 0;
  expectLen_ = false;
  meta_.clear();
}

bool IcyFilter::feed(const uint8_t* data, size_t len, const AudioCb& audio, const TitleCb& title) {
  if (interval_ == 0) return audio(data, len);
  while (len > 0) {
    if (audioLeft_ > 0) {
      size_t n = std::min(len, audioLeft_);
      if (!audio(data, n)) return false;
      data += n;
      len -= n;
      audioLeft_ -= n;
      if (audioLeft_ == 0) expectLen_ = true;
    } else if (expectLen_) {
      metaLeft_ = static_cast<size_t>(*data) * 16;
      data++;
      len--;
      expectLen_ = false;
      meta_.clear();
      if (metaLeft_ == 0) audioLeft_ = interval_;
    } else {
      size_t n = std::min(len, metaLeft_);
      meta_.append(reinterpret_cast<const char*>(data), n);
      data += n;
      len -= n;
      metaLeft_ -= n;
      if (metaLeft_ == 0) {
        std::string t = parseStreamTitle(meta_);
        if (!t.empty()) title(t);
        audioLeft_ = interval_;
      }
    }
  }
  return true;
}

std::string toUtf8(const std::string& s) {
  size_t i = 0;
  bool valid = true;
  while (i < s.size() && valid) {
    unsigned char c = s[i];
    int extra = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 && c >= 0xC2 ? 1 : (c & 0xF0) == 0xE0 ? 2
                : (c & 0xF8) == 0xF0 && c <= 0xF4 ? 3 : -1;
    if (extra < 0 || i + extra >= s.size()) valid = false;
    for (int k = 1; valid && k <= extra; k++)
      if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) valid = false;
    i += 1 + (extra > 0 ? extra : 0);
  }
  if (valid) return s;
  std::string out;
  for (unsigned char c : s) {
    if (c < 0x80) {
      out += static_cast<char>(c);
    } else {
      out += static_cast<char>(0xC0 | (c >> 6));
      out += static_cast<char>(0x80 | (c & 0x3F));
    }
  }
  return out;
}

std::string parseStreamTitle(const std::string& meta) {
  const std::string key = "StreamTitle='";
  size_t a = meta.find(key);
  if (a == std::string::npos) return "";
  a += key.size();
  size_t b = meta.find("';", a);
  if (b == std::string::npos) return "";
  return toUtf8(meta.substr(a, b - a));
}

size_t adtsFrame(const uint8_t* p, size_t len, int& sampleRate) {
  static const int rates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
  if (len < 7 || p[0] != 0xFF || (p[1] & 0xF6) != 0xF0) return 0;
  int idx = (p[2] >> 2) & 0x0F;
  if (idx > 12) return 0;
  size_t n = (static_cast<size_t>(p[3] & 0x03) << 11) | (static_cast<size_t>(p[4]) << 3) | (p[5] >> 5);
  if (n < 7) return 0;
  sampleRate = rates[idx];
  return n;
}

}  // namespace core
