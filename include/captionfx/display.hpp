#pragma once

/**
 * @file display.hpp
 * @brief A place the effect is shown besides the title bar: the desktop widget, the tray icon.
 *
 * The controller analyses the audio once per tick and renders a frame for each display
 * that asks for one, with an effect engine of the display's own (engines keep state tied
 * to their output's size and text). Displays are toolkit-specific (the Qt frontend's), so
 * they are handed to the controller rather than created by it.
 */

#include <captionfx/status.hpp>
#include <captionfx/surface.hpp>

#include <optional>
#include <string>

namespace captionfx {

/// What a display wants drawn this tick.
struct DisplayRequest {
  int width = 0;   ///< Device px.
  int height = 0;
  float scale = 1.0f;
  bool song = false;  ///< Draw the song playing (if any) over the effect.
};

class Display {
 public:
  virtual ~Display() = default;

  /// "widget", "tray": the name in `captionfx --status`.
  [[nodiscard]] virtual std::string name() const = 0;
  /// The frame to draw now, or nullopt to stay hidden (switched off, nowhere to show it,
  /// a fullscreen window in the way). Called each tick unless CaptionFX is switched off.
  virtual std::optional<DisplayRequest> request() = 0;
  /// Shows a frame of the requested size at `opacity`.
  virtual void present(const Surface& frame, float opacity) = 0;
  virtual void hide() = 0;
  /// Frames per second at most (0: every tick).
  [[nodiscard]] virtual int max_fps() const { return 0; }
  /// Fills in what only the display knows: enabled, rect, docked, reserved, reason.
  virtual void describe(StatusDisplay& out) const = 0;
};

}  // namespace captionfx
