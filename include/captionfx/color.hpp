#pragma once

/**
 * @file color.hpp
 * @brief Linear float colours used throughout the renderer.
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace captionfx {

/// Straight (non-premultiplied) RGB colour with components in [0, 1].
struct Rgb {
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;

  friend Rgb operator*(Rgb c, float s) { return {c.r * s, c.g * s, c.b * s}; }
  friend Rgb operator+(Rgb a, Rgb b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
  friend bool operator==(const Rgb&, const Rgb&) = default;
};

/// Premultiplied RGBA pixel stored by Surface.
struct Rgba {
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
  float a = 0.0f;
};

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

inline Rgb mix(Rgb a, Rgb b, float t) {
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

/// HSV to RGB; h wraps at 1.0, s and v are clamped.
inline Rgb hsv(float h, float s, float v) {
  h = h - std::floor(h);
  s = clamp01(s);
  v = clamp01(v);
  const float h6 = h * 6.0f;
  const int i = static_cast<int>(h6) % 6;
  const float f = h6 - std::floor(h6);
  const float p = v * (1.0f - s);
  const float q = v * (1.0f - s * f);
  const float t = v * (1.0f - s * (1.0f - f));
  switch (i) {
    case 0: return {v, t, p};
    case 1: return {q, v, p};
    case 2: return {p, v, t};
    case 3: return {p, q, v};
    case 4: return {t, p, v};
    default: return {v, p, q};
  }
}

/// Parses "#rrggbb", "rrggbb", "#rgb" or "rgb".
inline std::optional<Rgb> parse_hex_color(std::string_view text) {
  if (!text.empty() && text.front() == '#') text.remove_prefix(1);
  if (text.size() == 3) {
    const std::string expanded{text[0], text[0], text[1], text[1], text[2], text[2]};
    return parse_hex_color(expanded);
  }
  if (text.size() != 6) return std::nullopt;
  unsigned value = 0;
  for (char c : text) {
    value <<= 4;
    if (c >= '0' && c <= '9') value |= static_cast<unsigned>(c - '0');
    else if (c >= 'a' && c <= 'f') value |= static_cast<unsigned>(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') value |= static_cast<unsigned>(c - 'A' + 10);
    else return std::nullopt;
  }
  return Rgb{((value >> 16) & 0xff) / 255.0f, ((value >> 8) & 0xff) / 255.0f,
             (value & 0xff) / 255.0f};
}

inline std::string to_hex_color(Rgb c) {
  static constexpr char digits[] = "0123456789abcdef";
  std::string out = "#";
  for (float v : {c.r, c.g, c.b}) {
    const int byte = static_cast<int>(std::lround(clamp01(v) * 255.0f));
    out += digits[byte >> 4];
    out += digits[byte & 15];
  }
  return out;
}

}  // namespace captionfx
