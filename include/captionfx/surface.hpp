#pragma once

/**
 * @file surface.hpp
 * @brief Float RGBA canvas with the anti-aliased primitives the effects use.
 */

#include <captionfx/color.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace captionfx {

/// 8-bit coverage mask, used for rasterized text.
struct AlphaMask {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> data;

  [[nodiscard]] bool empty() const { return width <= 0 || height <= 0; }
};

/**
 * Premultiplied float RGBA image in device pixels.
 *
 * Float storage keeps slow fades and feedback trails free of 8-bit banding;
 * conversion to the display format happens once per frame in to_argb32().
 */
class Surface {
 public:
  Surface() = default;
  Surface(int width, int height) { resize(width, height); }

  void resize(int width, int height);
  [[nodiscard]] int width() const { return width_; }
  [[nodiscard]] int height() const { return height_; }
  [[nodiscard]] bool empty() const { return width_ <= 0 || height_ <= 0; }

  [[nodiscard]] Rgba& at(int x, int y) { return pixels_[static_cast<size_t>(y) * width_ + x]; }
  [[nodiscard]] const Rgba& at(int x, int y) const {
    return pixels_[static_cast<size_t>(y) * width_ + x];
  }
  [[nodiscard]] std::span<Rgba> pixels() { return pixels_; }
  [[nodiscard]] std::span<const Rgba> pixels() const { return pixels_; }

  void clear(Rgba value = {});
  /// Multiplies every pixel (colour and alpha) by factor.
  void scale(float factor);

  /// Source-over blend of colour c with coverage alpha (0..1) at an integer pixel.
  void blend(int x, int y, Rgb c, float alpha);
  /// Additive blend (glow), alpha accumulates and saturates at 1.
  void add(int x, int y, Rgb c, float alpha);

  /// Anti-aliased axis-aligned rectangle with float edges.
  void fill_rect(float x0, float y0, float x1, float y1, Rgb c, float alpha = 1.0f);
  /// Anti-aliased line with the given thickness (pixels).
  void draw_line(float x0, float y0, float x1, float y1, float thickness, Rgb c,
                 float alpha = 1.0f);
  /// Soft round dot; radius is the half-intensity radius.
  void soft_dot(float cx, float cy, float radius, Rgb c, float alpha = 1.0f, bool additive = true);
  /// Composites a coverage mask with its top-left corner at (x, y).
  void draw_mask(const AlphaMask& mask, int x, int y, Rgb c, float alpha = 1.0f,
                 bool additive = false);

  /// Shifts the image by (dx, dy) pixels with bilinear filtering; uncovered pixels clear.
  void shift(float dx, float dy);
  /// Resamples the image around (cx, cy) by zoom (>1 pushes content outward).
  void zoom(float cx, float cy, float zoom);
  /// Composites src over this surface (same size).
  void composite(const Surface& src, float opacity = 1.0f);
  /// Becomes src composited over a solid premultiplied colour (one pass, no scratch copy).
  void assign_over(const Surface& src, Rgba bg);

  /**
   * Converts to premultiplied 32-bit ARGB (0xAARRGGBB in native order), as used
   * by X11 depth-32 visuals, multiplying alpha by opacity.
   */
  void to_argb32(std::span<std::uint32_t> out, float opacity = 1.0f) const;

  /// Order-sensitive 64-bit FNV-1a hash of the quantized pixels (for tests).
  [[nodiscard]] std::uint64_t hash() const;

 private:
  [[nodiscard]] Rgba sample_bilinear(float x, float y) const;

  int width_ = 0;
  int height_ = 0;
  std::vector<Rgba> pixels_;
  std::vector<Rgba> scratch_;
  unsigned scale_calls_ = 0;
};

/// Separable box blur of a mask (repeated three times approximates a Gaussian).
AlphaMask blur_mask(const AlphaMask& mask, int radius, int padding);

}  // namespace captionfx
