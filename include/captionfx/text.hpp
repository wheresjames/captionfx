#pragma once

/**
 * @file text.hpp
 * @brief Platform-neutral text rasterization interface.
 */

#include <captionfx/surface.hpp>

#include <memory>
#include <string_view>

namespace captionfx {

class TextRenderer {
 public:
  virtual ~TextRenderer() = default;
  /**
   * Rasterizes one line of UTF-8 text. The mask height is the font's line height
   * at pixel_size, so masks of the same size share a baseline.
   */
  virtual AlphaMask render(std::string_view utf8, float pixel_size, bool bold) = 0;
  /// Switches the font family (Fontconfig pattern); no-op when unchanged or unsupported.
  virtual void set_family(std::string_view /*family*/) {}
};

/// Default text renderer for this build, or null when none is compiled in.
std::unique_ptr<TextRenderer> make_text_renderer(std::string_view family = "Sans");

}  // namespace captionfx
