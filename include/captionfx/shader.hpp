#pragma once

/**
 * @file shader.hpp
 * @brief Programmable effects: Shadertoy-style GLSL fragment shaders.
 *
 * A shader effect is a GLSL ES 3.0 file defining
 *
 *     void mainImage(out vec4 fragColor, in vec2 fragCoord);
 *
 * with fragCoord in pixels, origin at the bottom-left (Shadertoy's convention).
 * Inputs:
 *
 *   iResolution  vec3   strip size in pixels (z = 1)
 *   iTime        float  seconds since the effect started
 *   iTimeDelta   float  seconds since the previous frame
 *   iFrame       int    frame counter
 *   iChannel0    sampler2D  audio, 512 x 2: row 0 spectrum (log bands, 0..1),
 *                           row 1 waveform (0.5 = silence); sample at y = 0.25 / 0.75
 *   iChannel1    sampler2D  the previous frame (feedback, for trails and fades)
 *   cfxLevel     float  smoothed loudness 0..1
 *   cfxPeak      float  peak-hold loudness 0..1
 *   cfxBeat      float  1 on a beat, decaying to 0
 *   cfxBeats     int    beats so far
 *   cfxAccent    vec3   desktop accent colour
 *   cfxTitleArea vec4   where the title text goes (x, y, w, h in fragCoord space)
 *   cfxScale     float  device-pixel ratio
 *   cfxTitleMask sampler2D  the title text as coverage (r), same layout as the strip
 *
 * Per-pixel memory: `cfxPrevState(fragCoord)` returns what this pixel stored in
 * the previous frame; assign `cfxState` to store something for the next frame
 * (it defaults to the previous value). Use it for peaks, particles, counters.
 *
 * Shared code: `#include "name.glsl"` pastes a file from an `include/` folder
 * next to the effects (one level deep). Options declared in an included file
 * appear in every effect that includes it.
 *
 * Metadata and options are plain comment lines (labels are optional):
 *
 *   // @name Aurora
 *   // @description Soft curtains of light that sway with the music.
 *   // @param speed 0.0 3.0 1.0 "Speed"       -> uniform float speed;
 *   // @color tint #33e0a0 "Colour"            -> uniform vec3 tint;
 *   // @toggle sparkles 1 "Sparkle on beats"   -> uniform bool sparkles;
 *   // @choice mode "Bars|Dots|Wave" 0 "Style"  -> uniform int mode; (0-based index)
 *   // @titletext                               -> draws the title itself (from cfxTitleMask)
 *   // @textonly [unless <toggle>]              -> no CaptionFX backdrop tint (see shader_text_only)
 *
 * Option values live in config.toml under [shader_params] as "<effect>.<option>".
 * fragColor.a is straight (non-premultiplied) alpha.
 */

#include <captionfx/analyzer.hpp>
#include <captionfx/color.hpp>
#include <captionfx/rect.hpp>
#include <captionfx/mood.hpp>
#include <captionfx/surface.hpp>

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace captionfx {

enum class ShaderParamType { Float, Color, Toggle, Choice };

/// An option a shader declares (`@param`, `@color`, `@toggle`).
struct ShaderParam {
  std::string name;
  std::string label;  ///< Shown in the UI; defaults to the name.
  ShaderParamType type = ShaderParamType::Float;
  float min = 0.0f;
  float max = 1.0f;
  float value = 0.0f;  ///< Float value, 0/1 for a toggle, index for a choice.
  Rgb color;           ///< Colour value.
  std::vector<std::string> choices;  ///< Choice labels.

  /// Value as stored in config.toml ("0.75", "#33e0a0", "1").
  [[nodiscard]] std::string value_string() const;
  /// Applies a stored value (clamped); returns false if it does not parse.
  bool set_value(std::string_view text);
};

/// Parses the option lines of a shader (malformed lines are ignored).
std::vector<ShaderParam> parse_shader_params(const std::string& source);

/**
 * Expands `#include "name.glsl"` lines (searched in `include/` next to the effect,
 * then in every effects directory's `include/`). `#line` directives keep compiler
 * errors in the effect file at its own line numbers (source string 0); included
 * files are source strings 1, 2, ... Unknown or nested includes are reported in
 * error and leave the line as a comment.
 */
std::string expand_shader_includes(const std::string& source, const std::filesystem::path& effect_dir,
                                   std::string* error = nullptr);
/// True when the effect declares `// @titletext`: it draws the title itself
/// (from cfxTitleMask), so CaptionFX does not draw a second copy.
bool shader_draws_title(const std::string& source);

/// `// @textonly` or `// @textonly unless <toggle>`: the effect draws only the title (always,
/// or while that toggle is off), so CaptionFX leaves out its palette-tinted backdrop.
struct TextOnlyRule {
  bool declared = false;
  std::string unless;  ///< Toggle that turns the effect's own background on; empty = always.
};
TextOnlyRule shader_text_only(const std::string& source);
/// Whether the rule holds for these options (declared defaults, then "<option>" overrides).
bool text_only_active(const TextOnlyRule& rule, const std::vector<ShaderParam>& params,
                      const std::map<std::string, std::string>& overrides);

/// Reads an effect file and expands its includes.
std::string load_shader_source(const std::filesystem::path& path, std::string* error = nullptr);

/// Everything the UI needs to know about an effect file.
struct ShaderInfo {
  std::string id;           ///< File stem, used in config ("aurora").
  std::string title;        ///< `@name`, or the id.
  std::string description;  ///< `@description`, may be empty.
  std::filesystem::path path;
  bool user = false;        ///< In the user's own effects folder (editable in place).
  std::vector<ShaderParam> params;
};
ShaderInfo read_shader_info(const std::filesystem::path& path);
/// All effects found in the search directories (user copies shadow bundled ones).
std::vector<ShaderInfo> list_shader_infos();
/// The user's own effects folder (first search directory).
std::filesystem::path user_shader_dir();
/// Template for a new effect.
std::string new_shader_template(const std::string& title);

/// Per-frame inputs (see the file comment for the GLSL names).
struct ShaderInputs {
  int width = 0;
  int height = 0;
  float time = 0.0f;
  float dt = 0.0f;
  int frame = 0;
  float level = 0.0f;
  float peak = 0.0f;
  float beat = 0.0f;
  int beats = 0;
  float excite = 0.0f;  ///< AudioFrame::excite: loudness against the song's recent level.
  MoodFrame mood;       ///< AudioFrame::mood (the parts the effect asked for with @needs).
  float drop = 0.0f;    ///< 1 on a drop, fading (from mood.drop_count).
  float shock = 0.0f;   ///< 1 as a hit overshoots (AudioFrame::shock_count), fading fast.
  int shocks = 0;
  Rgb accent;
  Rect title_area;  ///< Top-left origin (converted to GL's bottom-left by the renderer).
  float scale = 1.0f;
  /// cfxBackground: the global Draw background setting (EffectSettings::draw_background).
  bool background = true;
  float spectrum[512] = {};  ///< 0..1
  float waveform[512] = {};  ///< -1..1
  /// Option overrides by option name (values as in config.toml).
  std::map<std::string, std::string> params;
  /// Title text coverage for cfxTitleMask, placed at (title_x, title_y) top-left based.
  const AlphaMask* title_mask = nullptr;
  int title_x = 0;
  int title_y = 0;
  std::uint64_t title_generation = 0;  ///< Changes whenever the mask or its position does.
};

/**
 * Line numbers (1-based, in the effect file) and messages from a GLSL compile log;
 * messages about included files (source strings other than 0) are skipped.
 * Understands Mesa ("0:12(5): error: ..."), NVIDIA ("0(12) : error ...") and
 * ANGLE ("ERROR: 0:12: ...") formats; several messages for one line are joined.
 */
std::map<int, std::string> parse_shader_errors(const std::string& log);

/// Fills the audio part of ShaderInputs from an analysed frame.
void fill_shader_audio(const AudioFrame& audio, ShaderInputs& in);

class ShaderRenderer {
 public:
  virtual ~ShaderRenderer() = default;
  /// Compiles a shader effect; on failure returns false with the GLSL log in error.
  virtual bool load(const std::string& source, std::string* error) = 0;
  /// Options of the currently loaded shader (with their declared defaults).
  [[nodiscard]] virtual const std::vector<ShaderParam>& params() const = 0;
  /// Renders one frame into out (resized to inputs.width x inputs.height).
  virtual bool render(const ShaderInputs& inputs, Surface& out, std::string* error) = 0;
  /// GL vendor/renderer string for diagnostics.
  [[nodiscard]] virtual std::string description() const = 0;
};

/**
 * Creates an offscreen GL ES 3 renderer, preferring Mesa's surfaceless platform
 * (integrated GPU or software) over waking a discrete GPU. Null with error set
 * when no context can be created or shaders are not compiled in.
 */
std::unique_ptr<ShaderRenderer> make_shader_renderer(std::string* error);

/// Directories searched for <name>.glsl, highest priority first.
std::vector<std::filesystem::path> shader_search_dirs();
/// Resolves a shader name (or a path to a .glsl file); empty when not found.
std::filesystem::path find_shader(const std::string& name_or_path);
/// Names of all shader effects found in the search directories.
std::vector<std::string> list_shaders();

}  // namespace captionfx
