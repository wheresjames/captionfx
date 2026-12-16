#pragma once

/**
 * @file effects.hpp
 * @brief The three effect layers carried over from Title Toy: Colors x Fade x Draw.
 */

#include <captionfx/analyzer.hpp>
#include <captionfx/color.hpp>
#include <captionfx/rect.hpp>
#include <captionfx/title_style.hpp>
#include <captionfx/surface.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace captionfx {

class TextRenderer;

/// Everything an effect may read while rendering one frame.
struct FrameContext {
  double time = 0.0;          ///< Seconds since the engine started.
  float dt = 1.0f / 60.0f;    ///< Seconds since the previous frame (clamped).
  int width = 0;              ///< Strip size in device pixels.
  int height = 0;
  float scale = 1.0f;         ///< Device-pixel ratio (1.0 at 96 DPI).
  const AudioFrame* audio = nullptr;
  std::string_view title;     ///< Window title or now-playing text.
  Rgb accent{0.21f, 0.52f, 0.89f};  ///< Desktop accent colour for "System Color".
  TextRenderer* text = nullptr;     ///< May be null when no text backend is built.
  bool beat = false;          ///< An onset happened since the previous frame.
  /// A change of `title` this frame should be animated (EffectSettings::title_transition)
  /// rather than switched instantly.
  bool animate_title = false;

  // Recreated title bar (all null/empty for a plain overlay).
  const TitleStyle* title_style = nullptr;  ///< WM title look; non-null enables recreation.
  Rect title_area;                          ///< Where the title text is laid out.
  std::span<const Rect> holes;              ///< Left transparent so real buttons show.
  float effect_opacity = 1.0f;              ///< Effect strength over the opaque backdrop.
  ButtonEdge button_edge = ButtonEdge::Holes;  ///< Treatment next to icon and buttons.
  int button_fade_px = 0;                   ///< Fade width in device px (FadeBefore, plain ends).
  bool title_halo = true;
  /// The native title bar's background per row (top first), sampled by the backend;
  /// empty when unknown. Used behind text-only effects (EffectSettings::text_bar).
  std::span<const Rgb> bar_rows;
  /// Radius (device px) of the window's rounded top corners at the strip's left and right
  /// ends; 0 where the corner is square or the strip does not reach it.
  int corner_radius_left = 0;
  int corner_radius_right = 0;
  /// Filled by the engine before drawing: the laid-out title, for Title Glow.
  const AlphaMask* title_mask = nullptr;
  int title_x = 0;
  int title_y = 0;
};

/// "Colors": maps a 0..1 parameter (position or intensity) to a colour.
class ColorScheme {
 public:
  virtual ~ColorScheme() = default;
  virtual void update(const FrameContext&) {}
  [[nodiscard]] virtual Rgb color(float t) const = 0;
};

/// "Fade": how the persistent canvas decays and moves between frames.
class FadeMode {
 public:
  virtual ~FadeMode() = default;
  virtual void apply(Surface& canvas, const FrameContext& ctx) = 0;
};

/// "Draw": what is drawn into the canvas each frame.
class DrawMode {
 public:
  virtual ~DrawMode() = default;
  virtual void draw(Surface& canvas, const FrameContext& ctx, const ColorScheme& colors) = 0;
};

/// Catalog entry: stable id (config value) and display name.
struct EffectInfo {
  std::string_view id;
  std::string_view name;
};

std::span<const EffectInfo> color_scheme_catalog();
std::span<const EffectInfo> fade_mode_catalog();
std::span<const EffectInfo> draw_mode_catalog();

/// Factories fall back to a default layer when the id is unknown.
std::unique_ptr<ColorScheme> make_color_scheme(std::string_view id, std::span<const Rgb> favorite);
std::unique_ptr<FadeMode> make_fade_mode(std::string_view id);
std::unique_ptr<DrawMode> make_draw_mode(std::string_view id, std::uint32_t seed);

}  // namespace captionfx
