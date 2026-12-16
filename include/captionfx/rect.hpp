#pragma once

/**
 * @file rect.hpp
 * @brief Integer rectangle shared by geometry, overlay, and rendering code.
 */

namespace captionfx {

struct Rect {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;

  [[nodiscard]] bool empty() const { return w <= 0 || h <= 0; }
  [[nodiscard]] int right() const { return x + w; }
  [[nodiscard]] int bottom() const { return y + h; }
  friend bool operator==(const Rect&, const Rect&) = default;
};

}  // namespace captionfx
