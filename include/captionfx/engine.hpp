#pragma once

/**
 * @file engine.hpp
 * @brief Composes a colour scheme, fade mode, and draw mode into title-strip frames.
 */

#include <captionfx/classic.hpp>
#include <captionfx/effects.hpp>
#include <captionfx/shader.hpp>
#include <captionfx/title_transition.hpp>

#include <filesystem>
#include <map>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace captionfx {

/// What fills a recreated title bar behind a text-only effect.
enum class TextBar {
  Match,   ///< The native title bar's own colours (falls back to Accent when not sampled).
  Accent,  ///< A dark, muted shade of the desktop accent.
  Custom,  ///< EffectSettings::text_bar_custom.
};
std::string_view to_string(TextBar mode);
std::optional<TextBar> text_bar_from_string(std::string_view text);

/// Opacity of the scheme-tinted backdrop behind an effect on a plain overlay, while
/// EffectSettings::draw_background is on.
inline constexpr float kBackdropStrength = 0.35f;

struct EffectSettings {
  std::string colors = "psychedelic";
  std::string fade = "slow";
  std::string draw = "bars";
  /// Stops are multiples of 1/255 so they survive a round trip through "#rrggbb".
  std::vector<Rgb> favorite = {{13 / 255.0f, 26 / 255.0f, 128 / 255.0f},
                               {26 / 255.0f, 204 / 255.0f, 230 / 255.0f},
                               {1.0f, 1.0f, 1.0f}};
  bool show_title = false;   ///< Draw the title text over the effect.
  /// Draw background: effects whose backdrop is optional (`@background optional`) draw it;
  /// off, they draw only their foreground over the title bar (or the plain overlay).
  bool draw_background = false;
  /// How the title changes when FrameContext::animate_title asks for it.
  TitleTransitionStyle title_transition = TitleTransitionStyle::Smoke;
  /// Recreated title bar behind text-only effects (`@textonly`); see text_bar_rows.
  TextBar text_bar = TextBar::Match;
  Rgb text_bar_custom{41 / 255.0f, 41 / 255.0f, 43 / 255.0f};  ///< Used with TextBar::Custom.
  /// Use the original Title Toy (2002) algorithms; colors/fade/draw then name
  /// entries of the classic_*_catalog() lists.
  bool classic = false;
  /// Shader effect name (or .glsl path); replaces Colors x Fade x Draw when set.
  /// The built-in layers remain the fallback when OpenGL is unavailable.
  std::string shader = "ripple_pool";
  /// Option values keyed "<effect>.<option>" (strings as in config.toml).
  std::map<std::string, std::string> shader_params;
  std::uint32_t seed = 1;

  friend bool operator==(const EffectSettings&, const EffectSettings&) = default;
};

/// A dark, muted shade of the desktop accent, readable under light title text.
Rgb accent_bar_color(Rgb accent);
/**
 * The colour of a recreated title: the WM's own over the native bar's colours
 * (text-only effects), else near-white when the WM's is dark, since the effect's
 * backdrop and the halo are dark (GNOME and KDE draw dark titles on light bars).
 */
Rgb recreated_title_color(Rgb wm_color, bool on_native_bar);
/**
 * The recreated title bar behind a text-only effect, one colour per row of a strip
 * `height` pixels tall: the sampled native rows (resampled to the height) for Match when
 * there are any, the accent shade for Accent (and Match without a sample), or the custom
 * colour.
 */
std::vector<Rgb> text_bar_rows(const EffectSettings& settings, std::span<const Rgb> sampled, Rgb accent, int height);

/// The Colors/Fade/Draw catalogs that apply to these settings (modern or classic).
struct EffectCatalogs {
  std::span<const EffectInfo> colors;
  std::span<const EffectInfo> fade;
  std::span<const EffectInfo> draw;
};
EffectCatalogs catalogs_for(bool classic);
/// Replaces ids missing from the active catalogs with that style's defaults.
void normalize_effect_ids(EffectSettings& settings);

/**
 * The built-in C++ effect that stands in for a shader effect when OpenGL is
 * unavailable: the matching Draw mode (Bars for effects without a twin) and the
 * shader's Colours / Trail / favourite colours as colors, fade and favorite.
 */
EffectSettings builtin_fallback(const EffectSettings& settings);

/**
 * Moves a configuration that used the built-in layers (shader == "") to the
 * matching shader effect, carrying the colour scheme, fade and favourite colours
 * over as its options. Returns true if anything changed.
 */
bool migrate_builtin_effect(EffectSettings& settings);

class EffectEngine {
 public:
  EffectEngine();
  ~EffectEngine();

  /// Rebuilds the layers whose ids changed; keeps the canvas when possible.
  void configure(const EffectSettings& settings);
  [[nodiscard]] const EffectSettings& settings() const { return settings_; }

  void set_text_renderer(TextRenderer* text) { text_ = text; }
  /// GL renderer for shader effects; without one, shader settings fall back.
  void set_shader_renderer(ShaderRenderer* shader) {
    shader_ = shader;
    shader_loaded_.clear();
  }
  /// "" when no shader is active, otherwise its state or compile error.
  [[nodiscard]] const std::string& shader_status() const { return shader_status_; }
  /// What the running shader asked to have analysed (`@needs`, AnalysisNeeds bits).
  [[nodiscard]] unsigned analysis_needs() const { return shader_ok_ ? analysis_needs_ : 0u; }
  /// True while a configured shader cannot run and the built-in stand-in is drawn.
  [[nodiscard]] bool using_fallback() const { return using_fallback_; }

  /**
   * Renders one frame. ctx.width/height define the strip; ctx.text is filled in
   * from set_text_renderer() when left null. The returned surface stays valid
   * until the next call.
   */
  const Surface& render(FrameContext ctx);

 private:
  void draw_title(const FrameContext& ctx);
  void render_classic(const FrameContext& ctx);
  /// Lays out the title in the WM's style (cached) and publishes it through ctx.
  void layout_recreated_title(FrameContext& ctx);
  void draw_recreated_title(const FrameContext& ctx);
  void punch_holes(std::span<const Rect> holes);
  /// Cuts the window's rounded top corners out of the frame (anti-aliased).
  void round_corners(int radius_left, int radius_right);
  /// Fades or trims the effect next to the icon and button groups (or the strip ends).
  void shape_edges(const FrameContext& ctx);
  /// Renders the configured shader into canvas_; false (with status) to fall back.
  bool render_shader(const FrameContext& ctx);
  /// Remembers the title as drawn this frame, so a later change can transition from it.
  void note_drawn_title(const AlphaMask& mask, int x, int y, Rgb color);
  /// Draws the transition's dissolving old title (C++ title paths) with the same
  /// decoration the title had: a blurred shadow or halo (blur radius, padding, vertical
  /// offset, opacity; none when blur is 0) and a hard drop shadow offset (none when 0).
  void draw_old_title(int blur, int pad, int dy, float blur_alpha, int hard_shadow, Rgb halo = {});

  EffectSettings settings_;
  EffectSettings layers_;  ///< What the built-in layers were built from (see builtin_fallback).
  std::unique_ptr<ColorScheme> colors_;
  std::unique_ptr<FadeMode> fade_;
  std::unique_ptr<DrawMode> draw_;
  TextRenderer* text_ = nullptr;
  Surface canvas_;
  Surface output_;
  std::uint64_t last_beat_count_ = 0;
  ClassicEffect classic_;
  double classic_clock_ = 0.0;

  // Shader effect state.
  ShaderRenderer* shader_ = nullptr;
  std::string shader_loaded_;  ///< Name the current program was built from.
  std::filesystem::path shader_path_;
  std::filesystem::file_time_type shader_mtime_{};
  double shader_check_ = 0.0;
  bool shader_ok_ = false;
  bool render_failed_ = false;
  std::string shader_status_;
  double shader_time_ = 0.0;
  int shader_frame_ = 0;
  float beat_pulse_ = 0.0f;
  float shock_pulse_ = 0.0f;
  std::uint64_t last_shock_count_ = 0;
  float drop_pulse_ = 0.0f;
  std::uint64_t last_drop_count_ = 0;
  unsigned analysis_needs_ = 0;
  bool shader_draws_title_ = false;
  TextOnlyRule shader_text_only_;
  bool text_only_ = false;  ///< This frame's shader drew only the title: no tinted backdrop.
  bool title_on_native_bar_ = false;  ///< This frame's recreated bar shows the native colours.
  /// This frame's recreated bar before the effect: its backdrop (or the native colours), and
  /// how much of each column shape_edges kept of it (the rest fades into the native bar).
  Rgb bar_backdrop_;
  std::vector<float> edge_keep_;
  bool using_fallback_ = false;
  std::string shader_title_text_;
  int shader_title_size_ = 0;
  AlphaMask shader_title_mask_;
  std::string shader_title_key_;
  std::uint64_t shader_title_generation_ = 0;

  // Title text cache.
  std::string title_cache_text_;
  int title_cache_size_ = 0;
  AlphaMask title_mask_;
  AlphaMask title_shadow_;

  // Title transitions (see title_transition.hpp).
  TitleTransition transition_;
  std::string shown_title_;   ///< The title the current frame shows.
  PlacedTitle drawn_title_;   ///< Its mask as last drawn (the old title of the next change).
  std::string drawn_key_;
  AlphaMask transition_mask_;  ///< Old + new title combined for shaders that draw the title.
  std::uint32_t transition_seed_ = 1;
  std::uint64_t transition_frame_ = 0;

  // Recreated-title cache.
  std::string wm_title_key_;
  AlphaMask wm_title_mask_;
  AlphaMask wm_title_halo_;
  int wm_title_x_ = 0;
  int wm_title_y_ = 0;
  int wm_halo_pad_ = 0;
  int wm_halo_blur_ = 0;
};

}  // namespace captionfx
