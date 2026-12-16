#pragma once

/**
 * @file title_transition.hpp
 * @brief Animated change of the title text: the old title goes up in a puff of smoke
 *        (or fades) while the new one fades in, like the original Title Toy did.
 *
 * The transition works on alpha masks, so every way of drawing the title can use it:
 * the C++ title paths draw old_mask() and the new text at new_alpha(), and shader
 * effects that draw the title themselves get both combined into cfxTitleMask
 * (compose()), so the old text dissolves in the shader's own style. The smoke is
 * drawn on top of everything (draw_smoke()).
 */

#include <captionfx/color.hpp>
#include <captionfx/surface.hpp>

#include <cstdint>
#include <string_view>
#include <vector>

namespace captionfx {

enum class TitleTransitionStyle {
  Smoke,  ///< Old text erodes into rising smoke; new text fades in.
  Fade,   ///< Cross-fade.
  None,   ///< Switch instantly.
};
std::string_view to_string(TitleTransitionStyle style);
TitleTransitionStyle title_transition_from_string(std::string_view text);

/// A title mask where it was drawn (strip coordinates, top-left origin).
struct PlacedTitle {
  AlphaMask mask;
  int x = 0;
  int y = 0;
  Rgb color{1.0f, 1.0f, 1.0f};
};

class TitleTransition {
 public:
  /// Starts a transition away from old (which may be empty: then the new title just fades in).
  /// Called while one is running, the smoke already in the air carries on.
  void start(PlacedTitle old, TitleTransitionStyle style, float scale, std::uint32_t seed = 1);
  /// Ends any transition at once.
  void stop();
  void update(float dt);

  [[nodiscard]] bool active() const { return active_; }
  /// Opacity of the new title (1 when no transition runs).
  [[nodiscard]] float new_alpha() const;
  /// The old title as it currently looks (eroded or faded); empty when gone.
  [[nodiscard]] const AlphaMask& old_mask() const { return old_now_; }
  [[nodiscard]] const PlacedTitle& old() const { return old_; }
  /// old_mask() and the new title (scaled by new_alpha()) combined into one strip-sized
  /// mask, for effects that draw the title from a mask.
  void compose(const AlphaMask* new_mask, int new_x, int new_y, int width, int height, AlphaMask& out) const;
  /// Rising smoke from the dissolved letters (Smoke style only).
  void draw_smoke(Surface& out) const;

  /// Seconds the whole transition takes.
  static constexpr float kDuration = 1.6f;

 private:
  struct Particle {
    float x, y;    ///< Birth position (strip px).
    float vx, vy;  ///< Drift, px/s (vy < 0 rises).
    float born;    ///< Seconds after the start at which its pixel dissolves.
    float life;    ///< Seconds it lives after that.
    float size;    ///< Final radius, px.
  };
  void rebuild_old();

  bool active_ = false;
  TitleTransitionStyle style_ = TitleTransitionStyle::Smoke;
  float t_ = 0.0f;
  float scale_ = 1.0f;
  PlacedTitle old_;
  std::vector<float> dissolve_at_;  ///< Per old-mask pixel: when it erodes (seconds).
  AlphaMask old_now_;
  std::vector<Particle> particles_;
};

}  // namespace captionfx
