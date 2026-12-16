// Port of Title Toy 1.0 for Winamp (2002), recovered from vis_titletoy.dll.
//
// Function addresses in comments refer to the original DLL (image base
// 0x10000000) so each routine can be checked against the disassembly.
// Arithmetic deliberately mirrors the x86 code: integer division truncates,
// float-to-int conversions truncate (MSVC _ftol), and pixel addressing goes
// through one linear byte offset with the original "offset < size - 3" guard,
// so effects that run past a row end bleed into the next row as they did.

#include <captionfx/classic.hpp>

#include <algorithm>
#include <cmath>

namespace captionfx {
namespace {

using ColorRef = std::uint32_t;

constexpr EffectInfo kColors[] = {
    {"system", "System Color"},
    {"favorite", "My Favorite"},
    {"psychedelic", "Psychedelic"},
    {"techno", "Techno"},
};
constexpr EffectInfo kFades[] = {
    {"updown", "Up / Down"}, {"rightleft", "Right / Left"}, {"slow", "Slow"},
    {"fast", "Fast"},        {"off", "Off"},
};
// Index order matches the plugin's fx_draw values.
constexpr EffectInfo kDraws[] = {
    {"scope", "Scope"},
    {"fft", "FFT"},
    {"sparkles", "Sparkles"},
    {"flash_squares", "Simple Flashing Squares"},
    {"flash_gradient", "Simple Flashing Gradient"},
    {"squares", "Squares"},
    {"peak", "Peak"},
    {"bars", "Bars"},
};
enum Draw { kScope, kFft, kSparkles, kFlashSquares, kFlashGradient, kSquares, kPeak, kBars };
enum Fade { kUpDown, kRightLeft, kSlow, kFast, kOff };
enum Colors { kSystem, kFavorite, kPsychedelic, kTechno };

int index_of(std::span<const EffectInfo> catalog, std::string_view id, int fallback) {
  for (size_t i = 0; i < catalog.size(); ++i)
    if (catalog[i].id == id) return static_cast<int>(i);
  return fallback;
}

constexpr int r_of(ColorRef c) { return static_cast<int>(c & 0xff); }
constexpr int g_of(ColorRef c) { return static_cast<int>((c >> 8) & 0xff); }
constexpr int b_of(ColorRef c) { return static_cast<int>((c >> 16) & 0xff); }
constexpr ColorRef rgb(int r, int g, int b) {
  return static_cast<ColorRef>((r & 0xff) | ((g & 0xff) << 8) | ((b & 0xff) << 16));
}

/// fcn.100012a0: scales each component by (256 + k) / 256, treating 0 as 1.
ColorRef brighten(ColorRef c, int k) {
  auto f = [k](int v) {
    const int base = v > 0 ? v : 1;
    return std::clamp(v + ((base * k) >> 8), 0, 255);
  };
  return rgb(f(r_of(c)), f(g_of(c)), f(b_of(c)));
}

/// MSVC _ftol: truncation toward zero.
int ftol(double v) { return static_cast<int>(v); }

}  // namespace

std::span<const EffectInfo> classic_color_catalog() { return kColors; }
std::span<const EffectInfo> classic_fade_catalog() { return kFades; }
std::span<const EffectInfo> classic_draw_catalog() { return kDraws; }

void ClassicEffect::configure(std::string_view colors, std::string_view fade, std::string_view draw) {
  // Registry defaults from fcn.10004dc0 / .data: fx_color = 1, fx_fade = 0, fx_draw = 0.
  color_ = index_of(kColors, colors, kFavorite);
  fade_ = index_of(kFades, fade, kUpDown);
  draw_ = index_of(kDraws, draw, kScope);
}

void ClassicEffect::set_caption_color(Rgb c) {
  caption_ = rgb(static_cast<int>(std::lround(clamp01(c.r) * 255)),
                 static_cast<int>(std::lround(clamp01(c.g) * 255)),
                 static_cast<int>(std::lround(clamp01(c.b) * 255)));
}

// fcn.10001350: copy Winamp's buffers with automatic gain, per channel.
void ClassicEffect::ingest(const AudioFrame& audio) {
  channels_ = 2;
  for (int c = 0; c < channels_; ++c) {
    int max = 0;
    int min = 0;
    for (int i = 0; i < kClassicSamples; ++i) {
      const int s = audio.classic_wave[c][i];
      if (s > max) max += (s - max) / 2;
      else if (s < min) min -= (min - s) / 2;
      wave_[c][i] = std::clamp(ftol(s * gain_[c]), -127, 127);
      spec_[c][i] = std::clamp(ftol(audio.classic_spectrum[c][i] * gain_[c]), -127, 127);
    }
    range_[c] = max - min;
    if (range_[c] == 0) range_[c] = 1;
    const double target = 200.0 / range_[c];
    if (target > gain_[c]) gain_[c] = gain_[c] - (target - gain_[c]) * -0.00048828125;
    else if (target < gain_[c]) gain_[c] = gain_[c] - (gain_[c] - target) * 0.0625;
    if (gain_[c] < 1.0) gain_[c] = 1.0;
  }
}

// fcn.10001900: one base colour, brightened per channel by its level.
void ClassicEffect::compute_colors(ColorRef out[2]) const {
  const int a = ftol(range_[0] * gain_[0]);
  const int b = ftol(range_[1] * gain_[1]);
  ColorRef c = caption_;
  switch (color_) {
    case kSystem: break;
    case kFavorite:
      if (a > 250 && b > 250) c = rgb(a, b, b);
      else c = rgb(a, 255 - b, 255 - b);
      break;
    case kPsychedelic: {
      int s1 = 0, s2 = 0, s3 = 0;
      for (int i = 0; i < 10; ++i) {
        s1 += wave_[0][100 + i];
        s2 += wave_[0][200 + i];
        s3 += wave_[0][300 + i];
      }
      c = rgb(s1 / 10, s2 / 10, s3 / 10);
      break;
    }
    default: c = rgb(a, b, b); break;  // Techno
  }
  out[0] = brighten(c, a - 128);
  out[1] = brighten(c, b - 128);
}

void ClassicEffect::ensure_dib(int width, int height) {
  if (width == w_ && height == h_ && !dib_.empty()) return;
  w_ = width;
  h_ = height;
  stride_ = (w_ * 3 + 3) & ~3;  // fcn.10003540: rows padded to 4 bytes
  dib_.assign(static_cast<size_t>(stride_) * h_, 0);
  direct_.assign(static_cast<size_t>(w_) * h_, 0);
}

void ClassicEffect::step(const AudioFrame& audio, int width, int height) {
  if (width <= 0 || height <= 0) return;
  ensure_dib(width, height);
  ingest(audio);
  ColorRef colors[2];
  compute_colors(colors);

  // fcn.10001550: two modes paint the caption directly with GDI.
  direct_mode_ = draw_ == kFlashGradient || draw_ == kSquares;
  if (draw_ == kFlashGradient) return draw_flashing_gradient(colors);
  if (draw_ == kSquares) return draw_squares(colors);

  // fcn.100010f0: fade, then draw (Simple Flashing Squares repaints without fading).
  if (draw_ != kFlashSquares) {
    switch (fade_) {  // fcn.10001220
      case kUpDown: fade_up_down(); break;
      case kRightLeft: fade_right_left(); break;
      case kSlow: fade_subtract(10); break;
      case kFast: fade_subtract(40); break;
      default: fade_clear(); break;
    }
  }
  switch (draw_) {
    case kScope: draw_scope(colors, false); break;
    case kFft: draw_scope(colors, true); break;
    case kSparkles: draw_sparkles(colors); break;
    case kFlashSquares: draw_flashing_squares(colors); break;
    case kPeak: draw_peak(colors); break;
    default: draw_bars(colors); break;
  }
}

// ---------------------------------------------------------------------------
// Fades

namespace {

struct Pixel {
  int c[3];
};

class Dib {
 public:
  Dib(std::vector<std::uint8_t>& bytes) : b_(bytes), limit_(static_cast<std::int64_t>(bytes.size()) - 3) {}
  bool in(std::int64_t o) const { return o >= 0 && o < limit_; }
  /// Reads o, or returns the previously read value for the same cache when out of range.
  Pixel read(std::int64_t o, Pixel& cache) const {
    if (in(o)) cache = {{b_[o], b_[o + 1], b_[o + 2]}};
    return cache;
  }
  void write(std::int64_t o, const Pixel& p) {
    if (!in(o)) return;
    for (int i = 0; i < 3; ++i) b_[o + i] = static_cast<std::uint8_t>(p.c[i]);
  }

 private:
  std::vector<std::uint8_t>& b_;
  std::int64_t limit_;
};

/// Average with a neighbour, then decay every channel above 10 by 5%.
Pixel smear(const Pixel& p, const Pixel& q) {
  Pixel out;
  for (int i = 0; i < 3; ++i) {
    int v = (p.c[i] + q.c[i]) >> 1;
    if (v > 10) v = ftol(v * 0.95);
    out.c[i] = v;
  }
  return out;
}

}  // namespace

// fcn.10001a60: rows stream away from the middle (whole height upward for FFT and Bars).
void ClassicEffect::fade_up_down() {
  Dib dib(dib_);
  Pixel a{}, b{}, c{}, d{};
  const bool whole = draw_ == kFft || draw_ == kBars;
  for (int x = 0; x < w_; ++x) {
    const std::int64_t xo = static_cast<std::int64_t>(x) * 3;
    const int half = whole ? h_ : h_ / 2;
    if (!whole) {
      for (int y = 0; y < half; ++y) {
        const std::int64_t o = static_cast<std::int64_t>(y) * stride_ + xo;
        dib.write(o, smear(dib.read(o, a), dib.read(o + stride_, b)));
      }
    }
    for (int y = h_; y >= h_ - half; --y) {
      const std::int64_t o = static_cast<std::int64_t>(y) * stride_ + xo;
      dib.write(o, smear(dib.read(o, c), dib.read(o - stride_, d)));
    }
  }
}

// fcn.10001e30: columns stream away from the middle.
void ClassicEffect::fade_right_left() {
  Dib dib(dib_);
  Pixel a{}, b{}, c{}, d{};
  for (int y = 0; y < h_; ++y) {
    const std::int64_t row = static_cast<std::int64_t>(y) * stride_;
    for (int x = 0; x <= w_ / 2; ++x) {
      const std::int64_t o = row + static_cast<std::int64_t>(x) * 3;
      dib.write(o, smear(dib.read(o, a), dib.read(o + 3, b)));
    }
    for (int x = w_; x > w_ / 2; --x) {
      const std::int64_t o = row + static_cast<std::int64_t>(x) * 3;
      dib.write(o, smear(dib.read(o, c), dib.read(o - 3, d)));
    }
  }
}

// fcn.100021d0: subtract a constant from every channel (Slow = 10, Fast = 40).
void ClassicEffect::fade_subtract(int amount) {
  amount = std::min(amount, 255);
  if (amount == 0) return;
  Dib dib(dib_);
  Pixel cache{};
  for (int y = 0; y < h_; ++y)
    for (int x = 0; x < w_; ++x) {
      const std::int64_t o = static_cast<std::int64_t>(y) * stride_ + static_cast<std::int64_t>(x) * 3;
      Pixel p = dib.read(o, cache);
      for (int& v : p.c) v = v > amount ? v - amount : 0;
      dib.write(o, p);
    }
}

// fcn.10002360 with colour 0.
void ClassicEffect::fade_clear() {
  for (int y = 0; y < h_; ++y)
    std::fill_n(dib_.begin() + static_cast<std::ptrdiff_t>(y) * stride_, w_ * 3, 0);
}

// ---------------------------------------------------------------------------
// Draws into the DIB (row 0 is the bottom of the caption)

void ClassicEffect::put(std::int64_t o, ColorRef c) {
  if (o < 0 || o >= static_cast<std::int64_t>(dib_.size()) - 3) return;
  dib_[o] = static_cast<std::uint8_t>(b_of(c));
  dib_[o + 1] = static_cast<std::uint8_t>(g_of(c));
  dib_[o + 2] = static_cast<std::uint8_t>(r_of(c));
}

void ClassicEffect::line_to(int x1, int y1, ColorRef c) {
  int x0 = pen_x_, y0 = pen_y_;
  const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    if (x0 >= 0 && x0 < w_ && y0 >= 0 && y0 < h_)
      put(static_cast<std::int64_t>(y0) * stride_ + static_cast<std::int64_t>(x0) * 3, c);
    if (x0 == x1 && y0 == y1) break;
    const int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
  pen_x_ = x1;
  pen_y_ = y1;
}

// fcn.10001710 (Scope) and fcn.10001810 (FFT): one trace per channel over samples 0..499.
void ClassicEffect::draw_scope(const ColorRef colors[2], bool spectrum) {
  for (int ch = 0; ch < channels_; ++ch) {
    pen_x_ = 0;
    pen_y_ = static_cast<int>(static_cast<unsigned>(h_) >> 1);
    for (int x = 0; x < w_; ++x) {
      const int idx = static_cast<int>(static_cast<unsigned>(x) * 500u / static_cast<unsigned>(w_));
      const unsigned v = spectrum ? static_cast<unsigned>(spec_[ch][idx])
                                  : static_cast<unsigned>(wave_[ch][idx] + 128);
      line_to(x, static_cast<int>((v * static_cast<unsigned>(h_)) >> 8), colors[ch]);
    }
  }
}

// fcn.10002910: single-pixel sparks spread by the waveform.
void ClassicEffect::draw_sparkles(const ColorRef colors[2]) {
  constexpr double kTwoPi = 6.283185308;  // the plugin's own constant
  for (int ch = 0; ch < channels_; ++ch) {
    const double angle = kTwoPi * ch;
    const int ry = ftol(std::cos(angle / h_) * h_);
    for (int i = 0; i < w_; ++i) {
      const int v = wave_[ch][static_cast<unsigned>(i) * 500u / static_cast<unsigned>(w_)];
      const int y = (ry * v) / 255 + (h_ >> 1);
      const int rx = ftol(std::cos(kTwoPi * i / w_) * w_);
      const int x = (rx * v) / 255 + (w_ >> 1);
      put(static_cast<std::int64_t>(y) * stride_ + static_cast<std::int64_t>(x) * 3, colors[ch]);
    }
  }
}

// fcn.10002410: 8x8 diagonal tiles brightened by the left level, repainted every frame.
void ClassicEffect::draw_flashing_squares(const ColorRef colors[2]) {
  for (int y = 0; y < h_; ++y)
    for (int x = 0; x < w_; ++x) {
      const int t = (((x & 7) + (y & 7)) * 255) / 16 + range_[0];
      put(static_cast<std::int64_t>(y) * stride_ + static_cast<std::int64_t>(x) * 3,
          brighten(colors[0], (t * 255) / 1024));
    }
}

// fcn.10002ae0: a centred block sized by the left (width) and right (height) levels.
void ClassicEffect::draw_peak(const ColorRef colors[2]) {
  int sx = static_cast<int>(static_cast<unsigned>(range_[0] * w_) / 255u);
  int sy = static_cast<int>(static_cast<unsigned>(range_[1] * h_) / 255u);
  if (sx && !sy) sy = 1;
  else if (!sx && sy) sx = 1;
  for (int r = (h_ >> 1) - (sy >> 1); r < (h_ >> 1) + (sy >> 1); ++r)
    for (int c = (w_ >> 1) - (sx >> 1); c < (w_ >> 1) + (sx >> 1); ++c)
      put(static_cast<std::int64_t>(r) * stride_ + static_cast<std::int64_t>(c) * 3, colors[0]);
}

// fcn.10002c00: spectrum bins 0..W/10 as 10-pixel columns rising from the bottom.
void ClassicEffect::draw_bars(const ColorRef colors[2]) {
  for (int y = 0; y < h_; ++y)
    for (int x = 0; x < w_; ++x) {
      const int idx = x / 10;
      if (idx >= kClassicSamples) continue;
      const int s = static_cast<int>(static_cast<unsigned>(spec_[0][idx] * h_) / 255u);
      if (s > y) put(static_cast<std::int64_t>(y) * stride_ + static_cast<std::int64_t>(x) * 3, colors[0]);
    }
}

// ---------------------------------------------------------------------------
// Drawn on the caption directly (top-down)

void ClassicEffect::fill_direct(int left, int top, int right, int bottom, ColorRef c) {
  left = std::max(left, 0);
  top = std::max(top, 0);
  right = std::min(right, w_);
  bottom = std::min(bottom, h_);
  for (int y = top; y < bottom; ++y)
    std::fill_n(direct_.begin() + static_cast<std::ptrdiff_t>(y) * w_ + left, std::max(0, right - left), c);
}

// fcn.10002760 + fcn.10002520: banded vertical gradient, bright to dark.
void ClassicEffect::draw_flashing_gradient(const ColorRef colors[2]) {
  const ColorRef top = brighten(colors[0], 50);
  const ColorRef bottom = brighten(colors[0], -50);
  const int dr = std::abs(r_of(top) - r_of(bottom));
  const int dg = std::abs(g_of(top) - g_of(bottom));
  const int db = std::abs(b_of(top) - b_of(bottom));
  const int steps = std::max({dr, dg, db});
  if (steps == 0) return fill_direct(0, 0, w_, h_, top);
  unsigned acc = 0;
  int row = 0;
  for (int k = steps; k > 0; --k) {
    const int band_top = row;
    acc += static_cast<unsigned>(h_);
    while (acc >= static_cast<unsigned>(steps)) {
      acc -= static_cast<unsigned>(steps);
      ++row;
    }
    if (row == band_top) continue;
    auto mixc = [&](int t, int b) {
      return static_cast<int>(static_cast<unsigned>((steps - k) * b) / static_cast<unsigned>(steps) +
                              static_cast<unsigned>(k * t) / static_cast<unsigned>(steps));
    };
    fill_direct(0, band_top, w_, row,
                rgb(mixc(r_of(top), r_of(bottom)), mixc(g_of(top), g_of(bottom)),
                    mixc(b_of(top), b_of(bottom))));
  }
}

// fcn.100027b0: black caption with a grid of blocks sized by the two channel levels.
void ClassicEffect::draw_squares(const ColorRef colors[2]) {
  fill_direct(0, 0, w_, h_, 0);
  const int cell = h_ / 3;
  if (cell <= 0) return;  // the original loops forever here
  for (int y = cell >> 1; y < h_; y += cell)
    for (int x = cell >> 1; x < w_; x += cell) {
      int s0 = cell * range_[0] / 300;
      int s1 = cell * range_[1] / 300;
      if (s0 == 0 && s1 != 0) s0 = 1;
      else if (s0 != 0 && s1 == 0) s1 = 1;
      // Right/bottom use the full size, left/top the half: as in the original.
      fill_direct(x - (s0 >> 1), y - (s1 >> 1), x + s0, y + s1, colors[0]);
    }
}

// ---------------------------------------------------------------------------

void ClassicEffect::to_surface(Surface& out, int width, int height) const {
  if (out.width() != width || out.height() != height) out.resize(width, height);
  if (w_ <= 0 || h_ <= 0 || width <= 0 || height <= 0) return out.clear();
  for (int y = 0; y < height; ++y) {
    const int sy = std::min(h_ - 1, y * h_ / height);  // nearest neighbour, top-down
    for (int x = 0; x < width; ++x) {
      const int sx = std::min(w_ - 1, x * w_ / width);
      int r, g, b;
      if (direct_mode_) {
        const ColorRef c = direct_[static_cast<size_t>(sy) * w_ + sx];
        r = r_of(c);
        g = g_of(c);
        b = b_of(c);
      } else {
        const std::uint8_t* p = &dib_[static_cast<size_t>(h_ - 1 - sy) * stride_ + static_cast<size_t>(sx) * 3];
        b = p[0];
        g = p[1];
        r = p[2];
      }
      out.at(x, y) = {r / 255.0f, g / 255.0f, b / 255.0f, 1.0f};
    }
  }
}

}  // namespace captionfx
