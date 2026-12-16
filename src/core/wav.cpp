#include <captionfx/wav.hpp>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>

namespace captionfx {
namespace {
std::uint32_t le32(const unsigned char* p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
std::uint16_t le16(const unsigned char* p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }
bool fail(std::string* error, const char* what) {
  if (error) *error = what;
  return false;
}
}  // namespace

bool read_wav(const std::filesystem::path& path, WavData& out, std::string* error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return fail(error, "cannot open file");
  const std::vector<unsigned char> d((std::istreambuf_iterator<char>(in)), {});
  if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4))
    return fail(error, "not a RIFF/WAVE file");
  int format = 0, channels = 0, bits = 0;
  size_t pos = 12;
  while (pos + 8 <= d.size()) {
    const std::uint32_t size = le32(&d[pos + 4]);
    const size_t body = pos + 8;
    if (body + size > d.size() && std::memcmp(&d[pos], "data", 4)) return fail(error, "truncated chunk");
    if (!std::memcmp(&d[pos], "fmt ", 4) && size >= 16) {
      format = le16(&d[body]);
      channels = le16(&d[body + 2]);
      out.sample_rate = static_cast<int>(le32(&d[body + 4]));
      bits = le16(&d[body + 14]);
      if (format == 0xFFFE && size >= 26) format = le16(&d[body + 24]);  // WAVE_FORMAT_EXTENSIBLE
    } else if (!std::memcmp(&d[pos], "data", 4)) {
      if (!channels || !bits) return fail(error, "data chunk before fmt chunk");
      // Whole bytes per sample, as the formats below are (a malformed header with fewer than
      // 8 bits would otherwise divide by zero).
      if (bits % 8 != 0 || bits > 32) return fail(error, "unsupported sample format");
      const size_t avail = std::min<size_t>(size, d.size() - body);
      const int bytes = bits / 8;
      const size_t frames = avail / (static_cast<size_t>(bytes) * channels);
      out.mono.assign(frames, 0.0f);
      for (size_t f = 0; f < frames; ++f) {
        float sum = 0.0f;
        for (int ch = 0; ch < channels; ++ch) {
          const unsigned char* p = &d[body + (f * channels + ch) * bytes];
          float v = 0.0f;
          if (format == 3 && bits == 32) std::memcpy(&v, p, 4);
          else if (format == 1 && bits == 8) v = (p[0] - 128) / 128.0f;
          else if (format == 1 && bits == 16) v = static_cast<std::int16_t>(le16(p)) / 32768.0f;
          else if (format == 1 && bits == 24)
            v = static_cast<float>(static_cast<std::int32_t>((p[0] << 8) | (p[1] << 16) | (p[2] << 24)) >> 8) / 8388608.0f;
          else if (format == 1 && bits == 32) v = static_cast<std::int32_t>(le32(p)) / 2147483648.0f;
          else return fail(error, "unsupported sample format");
          sum += v;
        }
        out.mono[f] = sum / channels;
      }
      return true;
    }
    pos = body + size + (size & 1);
  }
  return fail(error, "no data chunk");
}

}  // namespace captionfx
