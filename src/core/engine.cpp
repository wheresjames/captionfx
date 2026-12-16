#include <captionfx/engine.hpp>
#include <captionfx/geometry.hpp>
#include <captionfx/text.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace captionfx {

EffectCatalogs catalogs_for(bool classic) {
  if (classic) return {classic_color_catalog(), classic_fade_catalog(), classic_draw_catalog()};
  return {color_scheme_catalog(), fade_mode_catalog(), draw_mode_catalog()};
}

void normalize_effect_ids(EffectSettings& s) {
  const EffectCatalogs cat = catalogs_for(s.classic);
  auto fix = [](std::string& id, std::span<const EffectInfo> catalog, std::string_view fallback) {
    for (const auto& e : catalog)
      if (e.id == id) return;
    id = std::string(fallback);
  };
  // Classic defaults are Title Toy's registry defaults; modern ones match EffectSettings.
  fix(s.colors, cat.colors, s.classic ? "favorite" : "psychedelic");
  fix(s.fade, cat.fade, s.classic ? "updown" : "slow");
  fix(s.draw, cat.draw, s.classic ? "scope" : "bars");
}

namespace {

// Built-in Draw mode <-> library shader, and the shared option indices.
constexpr std::pair<std::string_view, std::string_view> kDrawToShader[] = {
    {"bars", "bars"},           {"peak", "peak_bars"},           {"fft", "spectrum"},
    {"scope", "scope"},         {"squares", "squares"},          {"sparkles", "sparkles"},
    {"flash_squares", "flashing_squares"}, {"flash_gradient", "flashing_gradient"},
    {"title_glow", "title_glow"},
};
constexpr std::string_view kPalettes[] = {"system", "favorite", "psychedelic", "techno"};
constexpr std::string_view kTrails[] = {"updown", "rightleft", "burst", "slow", "fast", "off"};

/// Index stored for a choice option (a number or one of the labels) or -1.
int choice_index(const std::map<std::string, std::string>& params, const std::string& key,
                 std::span<const std::string_view> ids, std::span<const std::string_view> labels) {
  auto it = params.find(key);
  if (it == params.end()) return -1;
  for (size_t i = 0; i < labels.size(); ++i) {
    std::string a(labels[i]), b = it->second;
    for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (char& c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (a == b) return static_cast<int>(i);
  }
  char* end = nullptr;
  const long v = std::strtol(it->second.c_str(), &end, 10);
  if (end == it->second.c_str() || *end || v < 0 || v >= static_cast<long>(ids.size())) return -1;
  return static_cast<int>(v);
}

constexpr std::string_view kPaletteLabels[] = {"System Color", "My Favorite", "Psychedelic", "Techno"};
constexpr std::string_view kTrailLabels[] = {"Up / Down", "Right / Left", "Burst", "Slow", "Fast", "Off"};

}  // namespace

EffectSettings builtin_fallback(const EffectSettings& s) {
  EffectSettings out = s;
  out.draw = "bars";
  std::string id = s.shader;
  if (const auto slash = id.find_last_of('/'); slash != std::string::npos) id = id.substr(slash + 1);
  if (id.size() > 5 && id.ends_with(".glsl")) id.resize(id.size() - 5);
  for (const auto& [draw, shader] : kDrawToShader)
    if (shader == id) out.draw = std::string(draw);
  const std::string prefix = id + ".";
  if (int p = choice_index(s.shader_params, prefix + "palette", kPalettes, kPaletteLabels); p >= 0)
    out.colors = std::string(kPalettes[p]);
  else
    out.colors = "psychedelic";  // the include's default (Song mood) has no built-in layer
  if (int t = choice_index(s.shader_params, prefix + "trail", kTrails, kTrailLabels); t >= 0)
    out.fade = std::string(kTrails[t]);
  else
    out.fade = out.draw == "title_glow" ? "off" : "slow";
  for (int i = 0; i < 3; ++i) {
    auto it = s.shader_params.find(prefix + "fav" + std::to_string(i + 1));
    if (it == s.shader_params.end()) continue;
    if (auto c = parse_hex_color(it->second); c && static_cast<size_t>(i) < out.favorite.size()) out.favorite[i] = *c;
  }
  out.classic = false;
  out.shader.clear();
  return out;
}

bool migrate_builtin_effect(EffectSettings& s) {
  if (!s.shader.empty()) return false;
  std::string shader = "bars";
  for (const auto& [draw, sh] : kDrawToShader)
    if (draw == s.draw) shader = std::string(sh);
  s.shader = shader;
  const std::string prefix = shader + ".";
  auto put = [&](const std::string& key, const std::string& value) { s.shader_params.try_emplace(prefix + key, value); };
  for (size_t i = 0; i < std::size(kPalettes); ++i)
    if (kPalettes[i] == s.colors) put("palette", std::to_string(i));
  if (shader != "title_glow")  // Title Glow has no trail
    for (size_t i = 0; i < std::size(kTrails); ++i)
      if (kTrails[i] == s.fade) put("trail", std::to_string(i));
  for (size_t i = 0; i < s.favorite.size() && i < 3; ++i) put("fav" + std::to_string(i + 1), to_hex_color(s.favorite[i]));
  return true;
}

std::string_view to_string(TextBar mode) {
  switch (mode) {
    case TextBar::Match: return "match";
    case TextBar::Accent: return "accent";
    case TextBar::Custom: return "custom";
  }
  return "match";
}

std::optional<TextBar> text_bar_from_string(std::string_view text) {
  for (TextBar m : {TextBar::Match, TextBar::Accent, TextBar::Custom})
    if (text == to_string(m)) return m;
  return std::nullopt;
}

namespace {
float luma(Rgb c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }
Rgb mean_color(std::span<const Rgb> rows) {
  Rgb sum{};
  for (const Rgb& c : rows) sum = {sum.r + c.r, sum.g + c.g, sum.b + c.b};
  const float n = rows.empty() ? 1.0f : static_cast<float>(rows.size());
  return {sum.r / n, sum.g / n, sum.b / n};
}
}  // namespace

Rgb recreated_title_color(Rgb wm_color, bool on_native_bar) {
  if (on_native_bar) return wm_color;
  const float luma = 0.2126f * wm_color.r + 0.7152f * wm_color.g + 0.0722f * wm_color.b;
  return luma < 0.5f ? Rgb{0.96f, 0.96f, 0.96f} : wm_color;
}

Rgb accent_bar_color(Rgb accent) {
  // A dark grey with a quarter of the accent mixed in: clearly the accent's hue, dark
  // enough for light title text whatever the accent's brightness.
  const Rgb grey{0.13f, 0.13f, 0.14f};
  const Rgb c = mix(grey, accent, 0.25f);
  return {std::clamp(c.r, 0.0f, 1.0f), std::clamp(c.g, 0.0f, 1.0f), std::clamp(c.b, 0.0f, 1.0f)};
}

std::vector<Rgb> text_bar_rows(const EffectSettings& settings, std::span<const Rgb> sampled, Rgb accent, int height) {
  const auto n = static_cast<size_t>(std::max(height, 0));
  if (settings.text_bar == TextBar::Custom) return std::vector<Rgb>(n, settings.text_bar_custom);
  if (settings.text_bar == TextBar::Accent || sampled.empty()) return std::vector<Rgb>(n, accent_bar_color(accent));
  // Match: nearest sampled row (the sample is usually exactly the strip's height).
  std::vector<Rgb> rows(n);
  for (size_t y = 0; y < n; ++y)
    rows[y] = sampled[std::min(sampled.size() - 1, y * sampled.size() / n)];
  return rows;
}

EffectEngine::EffectEngine() { configure(settings_); }
EffectEngine::~EffectEngine() = default;

void EffectEngine::configure(const EffectSettings& settings) {
  const bool first = !colors_;
  // With a shader configured, the built-in layers are its stand-in (and give the backdrop tint).
  const EffectSettings layers = settings.shader.empty() || settings.classic ? settings : builtin_fallback(settings);
  if (first || layers.colors != layers_.colors || layers.favorite != layers_.favorite)
    colors_ = make_color_scheme(layers.colors, layers.favorite);
  if (first || layers.fade != layers_.fade) fade_ = make_fade_mode(layers.fade);
  if (first || layers.draw != layers_.draw || layers.seed != layers_.seed) {
    draw_ = make_draw_mode(layers.draw, layers.seed);
    canvas_.clear();
  }
  layers_ = layers;
  if (first || settings.classic != settings_.classic || settings.colors != settings_.colors ||
      settings.fade != settings_.fade || settings.draw != settings_.draw)
    classic_.configure(settings.colors, settings.fade, settings.draw);
  settings_ = settings;
}

const Surface& EffectEngine::render(FrameContext ctx) {
  if (ctx.width <= 0 || ctx.height <= 0) {
    output_.resize(0, 0);
    return output_;
  }
  if (canvas_.width() != ctx.width || canvas_.height() != ctx.height) canvas_.resize(ctx.width, ctx.height);
  // Separately: an empty frame in between resizes only the output.
  if (output_.width() != ctx.width || output_.height() != ctx.height) output_.resize(ctx.width, ctx.height);
  if (!ctx.text) ctx.text = text_;
  ctx.dt = std::clamp(ctx.dt, 0.0f, 0.1f);
  if (ctx.audio) {
    // Frames may be rendered slower than the analyser publishes; never miss an onset.
    ctx.beat = ctx.audio->beat_count != last_beat_count_;
    last_beat_count_ = ctx.audio->beat_count;
  }

  const bool recreate = ctx.title_style != nullptr;
  if (recreate) layout_recreated_title(ctx);

  // Title changes: animate from what was last drawn, or switch at once.
  transition_.update(ctx.dt);
  if (ctx.title != shown_title_) {
    if (ctx.animate_title && !settings_.classic) {
      PlacedTitle from = drawn_title_;
      if (transition_.active()) {
        // Changed again mid-transition (skipping tracks): start from what is on screen
        // now, the half-faded title plus whatever of the one before has not dissolved
        // yet, rather than the new title at full strength.
        from.mask = {};
        transition_.compose(drawn_title_.mask.empty() ? nullptr : &drawn_title_.mask, drawn_title_.x,
                            drawn_title_.y, ctx.width, ctx.height, from.mask);
        from.x = from.y = 0;
        if (drawn_title_.mask.empty()) from.color = transition_.old().color;
      }
      transition_.start(std::move(from), settings_.title_transition, ctx.scale, transition_seed_++);
    } else {
      transition_.stop();
    }
    shown_title_ = std::string(ctx.title);
    drawn_title_ = {};
    drawn_key_.clear();
  }

  beat_pulse_ = ctx.beat ? 1.0f : beat_pulse_ * std::pow(0.5f, ctx.dt / 0.15f);
  // A shock flashes as the hit rises through the top of the range, then fades fast: in
  // Title Toy the white only showed while the excitement passed that narrow band (above
  // it the colour wrapped around), so the lightning is on the leading edge of a big hit.
  const bool shock = ctx.audio && ctx.audio->shock_count != last_shock_count_;
  if (ctx.audio) last_shock_count_ = ctx.audio->shock_count;
  shock_pulse_ = shock ? 1.0f : shock_pulse_ * std::pow(0.5f, ctx.dt / 0.04f);
  // A drop: a big flash that fades over about half a second.
  const bool drop = ctx.audio && ctx.audio->mood.drop_count != last_drop_count_;
  if (ctx.audio) last_drop_count_ = ctx.audio->mood.drop_count;
  drop_pulse_ = drop ? 1.0f : drop_pulse_ * std::pow(0.5f, ctx.dt / 0.2f);
  const bool shader = !settings_.classic && !settings_.shader.empty() && render_shader(ctx);
  if (settings_.shader.empty()) shader_status_.clear();
  using_fallback_ = !settings_.classic && !settings_.shader.empty() && !shader;

  title_on_native_bar_ = false;
  bar_backdrop_ = Rgb{};  // the classic effects draw an opaque, dark caption
  if (settings_.classic) {
    render_classic(ctx);  // opaque, like the original caption
  } else {
    colors_->update(ctx);
    if (!shader) {
      fade_->apply(canvas_, ctx);
      draw_->draw(canvas_, ctx, *colors_);
    }
    // Backdrop tinted by the darkest end of the colour scheme. A recreated title
    // bar needs it opaque so the native title underneath never shows through.
    // Text-only shaders get no palette tint: the native bar's colours (or the accent /
    // user's colour) when recreating, nothing otherwise.
    const bool text_only = shader && text_only_;
    title_on_native_bar_ = recreate && text_only;
    const Rgb ground = colors_->color(0.0f) * 0.35f;
    bar_backdrop_ = text_only ? mean_color(text_bar_rows(settings_, ctx.bar_rows, ctx.accent, ctx.height)) : ground;
    if (recreate) {
      if (text_only) {
        // The native bar's own colours (or the accent / custom colour), row by row.
        const auto rows = text_bar_rows(settings_, ctx.bar_rows, ctx.accent, ctx.height);
        for (int y = 0; y < output_.height(); ++y)
          for (int x = 0; x < output_.width(); ++x) output_.at(x, y) = {rows[y].r, rows[y].g, rows[y].b, 1.0f};
      } else {
        output_.clear({ground.r, ground.g, ground.b, 1.0f});
      }
      output_.composite(canvas_, clamp01(ctx.effect_opacity));
    } else {
      const float bg = text_only ? 0.0f : kBackdropStrength;
      output_.assign_over(canvas_, {ground.r * bg, ground.g * bg, ground.b * bg, bg});
    }
  }

  shape_edges(ctx);  // before the title, so the text itself never fades
  const bool shader_title = shader && shader_draws_title_;  // the effect drew the title itself
  if (recreate) {
    if (!shader_title) draw_recreated_title(ctx);
  } else if (settings_.show_title && !shader_title &&
             (settings_.classic || shader || layers_.draw != "title_glow")) {
    draw_title(ctx);
  }
  transition_.draw_smoke(output_);
  if (recreate) punch_holes(ctx.holes);
  round_corners(ctx.corner_radius_left, ctx.corner_radius_right);
  return output_;
}

void EffectEngine::render_classic(const FrameContext& ctx) {
  // Title Toy drew at the caption's real pixel size; render at logical pixels and
  // scale up with nearest neighbour so HiDPI keeps the original chunky look.
  const float scale = std::max(1.0f, ctx.scale);
  const int w = std::max(1, static_cast<int>(ctx.width / scale + 0.5f));
  const int h = std::max(1, static_cast<int>(ctx.height / scale + 0.5f));
  static const AudioFrame kSilence{};
  const AudioFrame& audio = ctx.audio ? *ctx.audio : kSilence;
  classic_.set_caption_color(ctx.accent);
  // Winamp called the plugin every 25 ms; keep that cadence whatever CaptionFX's frame rate.
  classic_clock_ += ctx.dt;
  int steps = static_cast<int>(classic_clock_ * kClassicFps);
  classic_clock_ -= static_cast<double>(steps) / kClassicFps;
  if (classic_.width() != w || classic_.height() != h) steps = std::max(steps, 1);
  for (int i = 0; i < std::min(steps, 4); ++i) classic_.step(audio, w, h);
  classic_.to_surface(output_, ctx.width, ctx.height);
}

namespace {

/// Byte offsets of UTF-8 code point starts in text.
std::vector<size_t> codepoint_starts(std::string_view text) {
  std::vector<size_t> starts;
  for (size_t i = 0; i < text.size(); ++i)
    if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) starts.push_back(i);
  return starts;
}

}  // namespace

void EffectEngine::layout_recreated_title(FrameContext& ctx) {
  const TitleStyle& style = *ctx.title_style;
  if (!ctx.text || ctx.title.empty() || ctx.title_area.empty()) {
    wm_title_mask_ = {};
    return;
  }
  const float size = std::max(4.0f, std::round(style.size_px));
  std::string key = std::string(ctx.title);
  key += '\x1f' + style.font_family + '\x1f' + std::to_string(size) + '\x1f' +
         std::to_string(style.bold) + '\x1f' + std::to_string(ctx.title_area.w) + '\x1f' +
         std::to_string(ctx.title_halo);
  if (key != wm_title_key_) {
    wm_title_key_ = key;
    ctx.text->set_family(style.font_family);
    wm_title_mask_ = ctx.text->render(ctx.title, size, style.bold);
    if (wm_title_mask_.width > ctx.title_area.w) {
      // Ellipsize at the end, as the window manager does.
      const auto starts = codepoint_starts(ctx.title);
      size_t lo = 0, hi = starts.size();
      AlphaMask best = ctx.text->render("\u2026", size, style.bold);
      while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        // Keep the first `mid` code points.
        std::string candidate(ctx.title.substr(0, mid < starts.size() ? starts[mid] : ctx.title.size()));
        while (!candidate.empty() && candidate.back() == ' ') candidate.pop_back();
        AlphaMask m = ctx.text->render(candidate + "\u2026", size, style.bold);
        if (m.width <= ctx.title_area.w) {
          best = std::move(m);
          lo = mid;
        } else {
          hi = mid - 1;
        }
      }
      wm_title_mask_ = std::move(best);
    }
    wm_halo_pad_ = std::max(2, static_cast<int>(size / 3));
    wm_halo_blur_ = std::max(1, static_cast<int>(size / 6));
    wm_title_halo_ = ctx.title_halo ? blur_mask(wm_title_mask_, wm_halo_blur_, wm_halo_pad_)
                                    : AlphaMask{};
  }
  const Rect& a = ctx.title_area;
  const int w = wm_title_mask_.width;
  switch (style.align) {
    case TitleAlign::Left: wm_title_x_ = a.x + style.h_offset; break;
    case TitleAlign::Right: wm_title_x_ = a.right() - w - style.h_offset; break;
    case TitleAlign::Center: wm_title_x_ = a.x + (a.w - w) / 2 + style.h_offset; break;
  }
  wm_title_y_ = (ctx.height - wm_title_mask_.height) / 2 + style.v_offset;
  ctx.title_mask = wm_title_mask_.empty() ? nullptr : &wm_title_mask_;
  ctx.title_x = wm_title_x_;
  ctx.title_y = wm_title_y_;
}

void EffectEngine::draw_recreated_title(const FrameContext& ctx) {
  if (!ctx.title_style) return;
  const TitleStyle& style = *ctx.title_style;
  // What the title sits on: the bar's backdrop, faded into the native bar's own colour where
  // the title reaches the fade before the icon or buttons (Windows draws titles left-aligned
  // right next to the icon). The text and its halo follow that brightness: light text with
  // a dark halo on a dark bar, dark text with a halo of the bar's own light colour on a
  // light one, so the halo lifts the text off the effect without smudging it.
  Rgb under = bar_backdrop_;
  if (!edge_keep_.empty() && !ctx.bar_rows.empty() && !wm_title_mask_.empty()) {
    const int x0 = std::clamp(wm_title_x_, 0, static_cast<int>(edge_keep_.size()));
    const int x1 = std::clamp(wm_title_x_ + wm_title_mask_.width, x0, static_cast<int>(edge_keep_.size()));
    float keep = 1.0f;
    if (x1 > x0) {
      keep = 0.0f;
      for (int x = x0; x < x1; ++x) keep += edge_keep_[static_cast<size_t>(x)];
      keep /= static_cast<float>(x1 - x0);
    }
    under = mix(mean_color(ctx.bar_rows), bar_backdrop_, keep);
  }
  const bool light_under = luma(under) > 0.5f;
  Rgb color = recreated_title_color(style.color, title_on_native_bar_);
  if (light_under && luma(color) > 0.5f) color = luma(style.color) <= 0.5f ? style.color : Rgb{0.1f, 0.1f, 0.1f};
  const Rgb halo = light_under ? under : Rgb{0, 0, 0};
  const int d = std::max(1, static_cast<int>(ctx.scale + 0.5f));
  draw_old_title(wm_title_halo_.empty() ? 0 : wm_halo_blur_, wm_halo_pad_, 0, 0.6f, style.shadow ? d : 0, halo);
  if (wm_title_mask_.empty()) return;
  note_drawn_title(wm_title_mask_, wm_title_x_, wm_title_y_, color);
  const float a = transition_.new_alpha();
  if (!wm_title_halo_.empty())
    output_.draw_mask(wm_title_halo_, wm_title_x_ - wm_halo_pad_, wm_title_y_ - wm_halo_pad_, halo, 0.6f * a);
  if (style.shadow) output_.draw_mask(wm_title_mask_, wm_title_x_ + d, wm_title_y_ + d, Rgb{0, 0, 0}, 0.8f * a);
  output_.draw_mask(wm_title_mask_, wm_title_x_, wm_title_y_, color, a);
}

void EffectEngine::note_drawn_title(const AlphaMask& mask, int x, int y, Rgb color) {
  // Copy only when it changes (layout, colour), not every frame.
  const std::string key = std::to_string(x) + ',' + std::to_string(y) + ',' + std::to_string(mask.width) + 'x' +
                          std::to_string(mask.height) + ',' + to_hex_color(color);
  if (key == drawn_key_) return;
  drawn_key_ = key;
  drawn_title_ = {mask, x, y, color};
}

void EffectEngine::draw_old_title(int blur, int pad, int dy, float blur_alpha, int hard_shadow, Rgb halo) {
  const AlphaMask& old = transition_.old_mask();
  if (old.empty()) return;
  const PlacedTitle& at = transition_.old();
  // The blur follows the dissolving letters (re-blurred each frame while it runs).
  if (blur > 0) output_.draw_mask(blur_mask(old, blur, pad), at.x - pad, at.y - pad + dy, halo, blur_alpha);
  if (hard_shadow > 0) output_.draw_mask(old, at.x + hard_shadow, at.y + hard_shadow, Rgb{0, 0, 0}, 0.8f);
  output_.draw_mask(old, at.x, at.y, at.color);
}

bool EffectEngine::render_shader(const FrameContext& ctx) {
  if (!shader_) {
    shader_status_ = "shaders unavailable (no OpenGL ES 3 context)";
    return false;
  }
  // (Re)load when the setting changes, or when the file is saved (checked twice a second).
  shader_check_ += ctx.dt;
  bool reload = settings_.shader != shader_loaded_;
  // A render failure (e.g. a lost GL context) is retried every two seconds; a shader
  // that does not compile waits for the file to change instead.
  // (While retrying, the file check below must not reset the clock, or 2 s never comes.)
  if (!reload && render_failed_ && shader_check_ >= 2.0) reload = true;
  if (!reload && !render_failed_ && shader_check_ >= 0.5) {
    shader_check_ = 0.0;
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(shader_path_, ec);
    reload = !ec && mtime != shader_mtime_;
  }
  if (reload) {
    shader_loaded_ = settings_.shader;
    shader_check_ = 0.0;
    shader_ok_ = false;
    render_failed_ = false;
    shader_path_ = find_shader(settings_.shader);
    if (shader_path_.empty()) {
      shader_status_ = "shader '" + settings_.shader + "' not found";
      return false;
    }
    std::error_code ec;
    shader_mtime_ = std::filesystem::last_write_time(shader_path_, ec);
    std::string include_error;
    const std::string source = load_shader_source(shader_path_, &include_error);
    std::string error;
    shader_ok_ = shader_->load(source, &error);
    shader_draws_title_ = shader_draws_title(source);
    shader_text_only_ = shader_text_only(source);
    analysis_needs_ = parse_analysis_needs(source);
    if (!include_error.empty()) error = include_error + error;
    shader_status_ = shader_ok_ ? "running " + shader_path_.string() : shader_path_.filename().string() + ": " + error;
    shader_time_ = 0.0;
    shader_frame_ = 0;
  }
  if (!shader_ok_) return false;

  ShaderInputs in;
  in.width = ctx.width;
  in.height = ctx.height;
  shader_time_ += ctx.dt;
  in.time = static_cast<float>(shader_time_);
  in.dt = ctx.dt;
  in.frame = shader_frame_++;
  static const AudioFrame kSilence{};
  fill_shader_audio(ctx.audio ? *ctx.audio : kSilence, in);
  in.beat = beat_pulse_;
  in.shock = shock_pulse_;
  in.drop = drop_pulse_;
  in.accent = ctx.accent;
  in.title_area = ctx.title_area.empty() ? Rect{0, 0, ctx.width, ctx.height} : ctx.title_area;
  in.scale = ctx.scale;
  // Title text for cfxTitleMask: the recreated title's own layout when there is one,
  // otherwise the title centred at half the strip height (rendered once per change).
  const AlphaMask* mask = ctx.title_mask;
  int mx = ctx.title_x, my = ctx.title_y;
  if (!mask && ctx.text && !ctx.title.empty()) {
    const int size = std::max(6, static_cast<int>(ctx.height * 0.5f));
    if (ctx.title != shader_title_text_ || size != shader_title_size_) {
      shader_title_text_ = std::string(ctx.title);
      shader_title_size_ = size;
      shader_title_mask_ = ctx.text->render(shader_title_text_, static_cast<float>(size), true);
    }
    mask = &shader_title_mask_;
    mx = (ctx.width - shader_title_mask_.width) / 2;
    my = (ctx.height - shader_title_mask_.height) / 2;
  }
  // During a title transition the shader gets the old title dissolving and the new one
  // fading in, combined into one strip-sized mask (re-uploaded every frame meanwhile).
  if (mask && shader_draws_title_) note_drawn_title(*mask, mx, my, ctx.title_style ? ctx.title_style->color : Rgb{1, 1, 1});
  std::string transition_tag;
  if (transition_.active() && shader_draws_title_) {
    transition_.compose(mask, mx, my, ctx.width, ctx.height, transition_mask_);
    mask = &transition_mask_;
    mx = my = 0;
    transition_tag = "\x1ftransition" + std::to_string(++transition_frame_);
  }
  const std::string title_key = transition_tag + (mask ? std::string(ctx.title) : std::string()) + '\x1f' + std::to_string(mx) + ',' +
                                std::to_string(my) + ',' + std::to_string(mask ? mask->width : 0) + ',' +
                                std::to_string(ctx.width) + 'x' + std::to_string(ctx.height);
  if (title_key != shader_title_key_) {
    shader_title_key_ = title_key;
    ++shader_title_generation_;
  }
  in.title_mask = mask;
  in.title_x = mx;
  in.title_y = my;
  in.title_generation = shader_title_generation_;
  // Only this effect's options: keys are "<effect>.<option>".
  const std::string prefix = shader_path_.stem().string() + ".";
  for (const auto& [key, value] : settings_.shader_params)
    if (key.rfind(prefix, 0) == 0) in.params[key.substr(prefix.size())] = value;
  in.background = settings_.draw_background;
  // Draw background off: no backdrop of CaptionFX's own under any effect. Opaque effects
  // cover it anyway; effects with an optional backdrop leave it out (cfxBackground).
  text_only_ = !settings_.draw_background || text_only_active(shader_text_only_, shader_->params(), in.params);
  std::string error;
  if (!shader_->render(in, canvas_, &error)) {
    shader_ok_ = false;
    render_failed_ = true;
    shader_status_ = "render failed (retrying): " + error;
    return false;
  }
  return true;
}

void EffectEngine::shape_edges(const FrameContext& ctx) {
  const int w = output_.width();
  edge_keep_.clear();
  if (w <= 0 || ctx.button_edge == ButtonEdge::Holes) return;
  // Inner edges of the left (icon) and right (buttons) groups. Without known
  // buttons (plain overlay) the strip ends play that role.
  int left = 0, right = w;
  for (const Rect& h : ctx.holes) {
    if (h.x + h.w / 2 < w / 2) left = std::max(left, h.right());
    else right = std::min(right, h.x);
  }
  const bool groups = !ctx.holes.empty();
  if (!groups && ctx.button_edge == ButtonEdge::Stop) return;  // nothing to stop short of
  const int gap = std::max(2, static_cast<int>(4 * ctx.scale + 0.5f));
  const float fade = static_cast<float>(std::max(1, ctx.button_fade_px));
  auto smooth = [](float t) {
    t = clamp01(t);
    return t * t * (3.0f - 2.0f * t);
  };
  std::vector<float> m(static_cast<size_t>(w), 1.0f);
  for (int x = 0; x < w; ++x) {
    const float px = x + 0.5f;
    float a = 1.0f, b = 1.0f;  // left and right factors
    switch (ctx.button_edge) {
      case ButtonEdge::Stop:
        a = (left > 0 && px < left + gap) ? 0.0f : 1.0f;
        b = (right < w && px > right - gap) ? 0.0f : 1.0f;
        break;
      case ButtonEdge::FadeBefore:
        if (groups) {
          if (left > 0) a = smooth((px - left - gap) / fade);
          if (right < w) b = smooth((right - gap - px) / fade);
        } else {
          a = smooth(px / fade);
          b = smooth((w - px) / fade);
        }
        break;
      case ButtonEdge::FadeUnder:
        if (groups) {
          // Starts fading `fade` before the group and is gone halfway across it, so the
          // effect dissolves under the buttons and their cut-outs never show as boxes.
          if (left > 0) {
            const float end = left * 0.5f;  // fully transparent from here outward
            a = smooth((px - end) / std::max(1.0f, left + fade - end));
          }
          if (right < w) {
            const float end = right + (w - right) * 0.5f;
            b = smooth((end - px) / std::max(1.0f, end - (right - fade)));
          }
        } else {
          a = smooth(px / fade);
          b = smooth((w - px) / fade);
        }
        break;
      case ButtonEdge::Holes: break;
    }
    m[static_cast<size_t>(x)] = a * b;
  }
  if (ctx.title_style && !ctx.bar_rows.empty()) edge_keep_ = m;  // where the title meets the native bar
  // A recreated title bar whose colour is known fades into that colour and stays opaque,
  // so the native title underneath never shows through the fade (Windows draws it
  // left-aligned, right next to the icon). Elsewhere the fade is to transparent.
  const bool to_bar = ctx.title_style != nullptr && !ctx.bar_rows.empty();
  for (int y = 0; y < output_.height(); ++y) {
    const Rgb bar = to_bar ? ctx.bar_rows[std::min(ctx.bar_rows.size() - 1,
                                                   static_cast<size_t>(y) * ctx.bar_rows.size() /
                                                       static_cast<size_t>(std::max(1, output_.height())))]
                           : Rgb{};
    for (int x = 0; x < w; ++x) {
      const float k = m[static_cast<size_t>(x)];
      if (k >= 1.0f) continue;
      Rgba& p = output_.at(x, y);
      if (to_bar) {
        const float u = (1.0f - k) * p.a;  // the bar's share, under what the fade keeps
        p = {p.r * k + bar.r * u, p.g * k + bar.g * u, p.b * k + bar.b * u, p.a};
      } else {
        p = {p.r * k, p.g * k, p.b * k, p.a * k};
      }
    }
  }
}

void EffectEngine::punch_holes(std::span<const Rect> holes) {
  for (const Rect& r : holes) {
    const int x0 = std::max(0, r.x), y0 = std::max(0, r.y);
    const int x1 = std::min(output_.width(), r.right()), y1 = std::min(output_.height(), r.bottom());
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x) output_.at(x, y) = Rgba{};
  }
}

void EffectEngine::round_corners(int radius_left, int radius_right) {
  const int w = output_.width(), h = output_.height();
  auto cut = [&](int r, bool right) {
    if (r <= 0) return;
    for (int y = 0; y < std::min(r, h); ++y)
      for (int x = 0; x < std::min(r, w); ++x) {
        const float c = rounded_corner_coverage(x, y, static_cast<float>(r));
        if (c >= 1.0f) continue;
        Rgba& p = output_.at(right ? w - 1 - x : x, y);  // premultiplied: scale everything
        p.r *= c;
        p.g *= c;
        p.b *= c;
        p.a *= c;
      }
  };
  cut(radius_left, false);
  cut(radius_right, true);
}

void EffectEngine::draw_title(const FrameContext& ctx) {
  if (!ctx.text || ctx.title.empty()) return;
  const int size = std::max(6, static_cast<int>(ctx.height * 0.45f));
  if (ctx.title != title_cache_text_ || size != title_cache_size_) {
    title_cache_text_ = std::string(ctx.title);
    title_cache_size_ = size;
    title_mask_ = ctx.text->render(title_cache_text_, static_cast<float>(size), true);
    title_shadow_ = blur_mask(title_mask_, std::max(1, size / 8), 4);
  }
  draw_old_title(std::max(1, size / 8), 4, 1, 0.9f, 0);  // as title_shadow_ below
  if (title_mask_.empty()) return;
  const int x = std::max(0, (ctx.width - title_mask_.width) / 2);
  const int y = (ctx.height - title_mask_.height) / 2;
  note_drawn_title(title_mask_, x, y, Rgb{1, 1, 1});
  const float a = transition_.new_alpha();
  output_.draw_mask(title_shadow_, x - 4, y - 4 + 1, Rgb{0, 0, 0}, 0.9f * a);
  output_.draw_mask(title_mask_, x, y, Rgb{1, 1, 1}, a);
}

}  // namespace captionfx
