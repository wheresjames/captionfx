#pragma once

/**
 * @file classic.hpp
 * @brief The original Title Toy (2002) effects, reproduced from vis_titletoy.dll.
 *
 * Title Toy rendered into a 24-bit bottom-up DIB the size of the caption bar,
 * driven by Winamp's 576-sample waveform and spectrum at 40 frames per second
 * (the module's delayMs was 25). Every algorithm below is a port of the
 * disassembled plugin, including its integer arithmetic, truncation, and the
 * linear-buffer addressing that lets a few effects bleed across row ends.
 * See docs/classic-effects.md for how the port was made and what it reproduces.
 */

#include <captionfx/analyzer.hpp>
#include <captionfx/effects.hpp>
#include <captionfx/surface.hpp>

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace captionfx {

/// Winamp's per-channel sample count (winampVisModule waveformData/spectrumData).
inline constexpr int kClassicSamples = 576;
/// Frames per second Winamp drove Title Toy at.
inline constexpr int kClassicFps = 40;

std::span<const EffectInfo> classic_color_catalog();
std::span<const EffectInfo> classic_fade_catalog();
std::span<const EffectInfo> classic_draw_catalog();

class ClassicEffect {
 public:
  /// Unknown ids fall back to Title Toy's registry defaults (My Favorite, Up / Down, Scope).
  void configure(std::string_view colors, std::string_view fade, std::string_view draw);
  /// GetSysColor(COLOR_ACTIVECAPTION) stand-in for "System Color".
  void set_caption_color(Rgb color);

  /// Runs one Winamp frame: ingest audio, then paint a width x height caption.
  void step(const AudioFrame& audio, int width, int height);
  /// Nearest-neighbour scales the current picture (opaque) into out.
  void to_surface(Surface& out, int width, int height) const;

  [[nodiscard]] int width() const { return w_; }
  [[nodiscard]] int height() const { return h_; }

 private:
  using ColorRef = std::uint32_t;  // 0x00BBGGRR, as in Win32

  void ingest(const AudioFrame& audio);
  void compute_colors(ColorRef out[2]) const;
  void ensure_dib(int width, int height);

  // Fades (operate on the DIB).
  void fade_up_down();
  void fade_right_left();
  void fade_subtract(int amount);
  void fade_clear();
  // Draws into the DIB.
  void draw_scope(const ColorRef colors[2], bool spectrum);
  void draw_sparkles(const ColorRef colors[2]);
  void draw_flashing_squares(const ColorRef colors[2]);
  void draw_peak(const ColorRef colors[2]);
  void draw_bars(const ColorRef colors[2]);
  // Drawn straight onto the caption (top-down, no DIB, no fade).
  void draw_flashing_gradient(const ColorRef colors[2]);
  void draw_squares(const ColorRef colors[2]);

  void put(std::int64_t offset, ColorRef c);
  void line_to(int x, int y, ColorRef c);
  void fill_direct(int left, int top, int right, int bottom, ColorRef c);

  int color_ = 1;
  int fade_ = 0;
  int draw_ = 0;
  ColorRef caption_ = 0x00d1a660;

  int channels_ = 0;
  double gain_[2] = {1.0, 1.0};
  int range_[2] = {1, 1};
  int wave_[2][kClassicSamples] = {};
  int spec_[2][kClassicSamples] = {};

  int w_ = 0;
  int h_ = 0;
  int stride_ = 0;
  std::vector<std::uint8_t> dib_;        // bottom-up B,G,R rows padded to 4 bytes
  std::vector<ColorRef> direct_;         // top-down caption for the direct modes
  bool direct_mode_ = false;
  int pen_x_ = 0;
  int pen_y_ = 0;
};

}  // namespace captionfx
