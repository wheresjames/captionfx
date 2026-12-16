#include <captionfx/engine.hpp>
#include <captionfx/text.hpp>
#include <captionfx/title_style.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace captionfx;

namespace {

/// Renders `frames` frames of the built-in test signal; returns the final hash.
std::uint64_t render_hash(const EffectSettings& s, int frames, int w = 300, int h = 30) {
  EffectEngine engine;
  EffectSettings layers = s;
  layers.shader.clear();  // these tests exercise the built-in C++ layers directly
  engine.configure(layers);
  Analyzer analyzer(48000);
  const auto signal = synth_test_signal(48000, frames / 60.0f + 0.1f);
  std::uint64_t hash = 0;
  for (int f = 0; f < frames; ++f) {
    analyzer.push(std::span<const float>(signal).subspan(static_cast<size_t>(f) * 800, 800));
    const AudioFrame a = analyzer.latest();
    FrameContext ctx;
    ctx.time = f / 60.0;
    ctx.dt = 1.0f / 60.0f;
    ctx.width = w;
    ctx.height = h;
    ctx.audio = &a;
    hash = engine.render(ctx).hash();
  }
  return hash;
}

float coverage(const Surface& s) {
  float sum = 0;
  for (const auto& p : s.pixels()) sum += p.a;
  return sum / static_cast<float>(s.pixels().size());
}

}  // namespace

TEST(Engine, CatalogFactoriesCoverEveryEntry) {
  for (const auto& e : color_scheme_catalog()) EXPECT_TRUE(make_color_scheme(e.id, {})) << e.id;
  for (const auto& e : fade_mode_catalog()) EXPECT_TRUE(make_fade_mode(e.id)) << e.id;
  for (const auto& e : draw_mode_catalog()) EXPECT_TRUE(make_draw_mode(e.id, 1)) << e.id;
}

TEST(Engine, RenderingIsDeterministic) {
  for (const auto& d : draw_mode_catalog()) {
    EffectSettings s;
    s.draw = std::string(d.id);
    s.fade = "slow";
    EXPECT_EQ(render_hash(s, 90), render_hash(s, 90)) << d.id;
  }
}

TEST(Engine, EveryCombinationDrawsSomething) {
  for (const auto& c : color_scheme_catalog())
    for (const auto& f : fade_mode_catalog())
      for (const auto& d : draw_mode_catalog()) {
        EffectSettings s;
        s.colors = std::string(c.id);
        s.fade = std::string(f.id);
        s.draw = std::string(d.id);
        s.draw_background = false;
        s.shader.clear();
        EffectEngine engine;
        engine.configure(s);
        Analyzer analyzer(48000);
        analyzer.push(synth_test_signal(48000, 1.0f));
        const AudioFrame a = analyzer.latest();
        FrameContext ctx;
        ctx.width = 200;
        ctx.height = 24;
        ctx.audio = &a;
        const Surface* out = nullptr;
        for (int i = 0; i < 10; ++i) {
          ctx.time = i / 60.0;
          out = &engine.render(ctx);
        }
        EXPECT_GT(coverage(*out), 0.001f) << c.id << "/" << f.id << "/" << d.id;
      }
}

TEST(Engine, BackdropFillsStrip) {
  EffectSettings s;
  s.draw = "scope";
  s.shader.clear();
  EffectEngine engine;
  engine.configure(s);
  FrameContext ctx;
  ctx.width = 50;
  ctx.height = 10;
  const Surface& out = engine.render(ctx);
  for (const auto& p : out.pixels()) EXPECT_GE(p.a, kBackdropStrength - 1e-4f);
}

TEST(Engine, ResizesWithStrip) {
  EffectEngine engine;
  FrameContext ctx;
  ctx.width = 120;
  ctx.height = 20;
  EXPECT_EQ(engine.render(ctx).width(), 120);
  ctx.width = 64;
  ctx.height = 48;
  const Surface& out = engine.render(ctx);
  EXPECT_EQ(out.width(), 64);
  EXPECT_EQ(out.height(), 48);
  ctx.width = 0;
  EXPECT_TRUE(engine.render(ctx).empty());
}

TEST(Engine, UnknownIdsFallBack) {
  EffectSettings s;
  s.shader.clear();
  s.colors = "nope";
  s.fade = "nope";
  s.draw = "nope";
  EXPECT_NE(render_hash(s, 30), 0u);
}

TEST(Engine, BuiltinFallbackFollowsTheShaderOptions) {
  EffectSettings s;
  s.shader = "peak_bars";
  s.shader_params = {{"peak_bars.palette", "Techno"}, {"peak_bars.trail", "4"}, {"peak_bars.fav2", "#ff0000"}};
  const EffectSettings f = builtin_fallback(s);
  EXPECT_EQ(f.draw, "peak");
  EXPECT_EQ(f.colors, "techno");
  EXPECT_EQ(f.fade, "fast");
  EXPECT_EQ(f.favorite[1], (Rgb{1, 0, 0}));
  s.shader = "aurora";  // no built-in twin
  EXPECT_EQ(builtin_fallback(s).draw, "bars");
  s.shader = "title_glow";
  EXPECT_EQ(builtin_fallback(s).fade, "off");  // Title Glow never trailed
}

TEST(Engine, MigratesBuiltinConfigsToShaders) {
  EffectSettings s;
  s.shader.clear();
  s.colors = "favorite";
  s.fade = "rightleft";
  s.draw = "fft";
  s.favorite = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  ASSERT_TRUE(migrate_builtin_effect(s));
  EXPECT_EQ(s.shader, "spectrum");
  EXPECT_EQ(s.shader_params["spectrum.palette"], "1");
  EXPECT_EQ(s.shader_params["spectrum.trail"], "1");
  EXPECT_EQ(s.shader_params["spectrum.fav3"], "#0000ff");
  EXPECT_FALSE(migrate_builtin_effect(s));  // already a shader
  // The round trip lands on the same built-in look.
  const EffectSettings f = builtin_fallback(s);
  EXPECT_EQ(f.draw, "fft");
  EXPECT_EQ(f.colors, "favorite");
  EXPECT_EQ(f.fade, "rightleft");
}

TEST(Engine, ExistingOptionValuesWinOverMigration) {
  EffectSettings s;
  s.shader.clear();
  s.draw = "bars";
  s.colors = "techno";
  s.shader_params = {{"bars.palette", "0"}};  // set earlier by the user
  migrate_builtin_effect(s);
  EXPECT_EQ(s.shader_params["bars.palette"], "0");
}

TEST(Engine, AccentBarColour) {
  const Rgb blue = accent_bar_color({0.0f, 0.0f, 1.0f});
  EXPECT_GT(blue.b, blue.r + 0.1f);  // follows the accent's hue
  EXPECT_LT(blue.b, 0.5f);           // but stays dark
  EXPECT_LT(accent_bar_color({1.0f, 1.0f, 1.0f}).r, 0.4f);  // even a white accent gives a dark bar
}

TEST(Engine, TextBarRows) {
  const Rgb accent{0.0f, 0.0f, 1.0f};
  const std::vector<Rgb> sampled = {{1, 0, 0}, {0, 1, 0}};  // a two-row "gradient"
  EffectSettings s;  // Match
  auto rows = text_bar_rows(s, sampled, accent, 4);
  ASSERT_EQ(rows.size(), 4u);
  EXPECT_EQ(rows[0], sampled[0]);
  EXPECT_EQ(rows[3], sampled[1]);
  rows = text_bar_rows(s, {}, accent, 3);  // nothing sampled: the accent shade
  EXPECT_EQ(rows[1], accent_bar_color(accent));
  s.text_bar = TextBar::Accent;
  EXPECT_EQ(text_bar_rows(s, sampled, accent, 2)[0], accent_bar_color(accent));
  s.text_bar = TextBar::Custom;
  s.text_bar_custom = {0.5f, 0.5f, 0.5f};
  EXPECT_EQ(text_bar_rows(s, sampled, accent, 2)[1], s.text_bar_custom);
}

namespace {

/// Deterministic stand-in for FreeType: 7 px per character, vertical strokes.
class BlockText final : public TextRenderer {
 public:
  AlphaMask render(std::string_view utf8, float pixel_size, bool) override {
    AlphaMask m;
    m.width = static_cast<int>(utf8.size()) * 7;
    m.height = std::max(4, static_cast<int>(pixel_size));
    m.data.resize(static_cast<size_t>(m.width) * m.height);
    for (int y = 0; y < m.height; ++y)
      for (int x = 0; x < m.width; ++x) m.data[static_cast<size_t>(y) * m.width + x] = x % 7 < 5 ? 255 : 0;
    return m;
  }
};

/// Max per-channel difference between two surfaces of the same size.
float max_diff(const Surface& a, const Surface& b) {
  float d = 0.0f;
  for (int y = 0; y < a.height(); ++y)
    for (int x = 0; x < a.width(); ++x) {
      const Rgba p = a.at(x, y), q = b.at(x, y);
      d = std::max({d, std::abs(p.r - q.r), std::abs(p.g - q.g), std::abs(p.b - q.b), std::abs(p.a - q.a)});
    }
  return d;
}

/// Renders `frames` frames whose title is titles(frame), animated; returns the last frame.
Surface title_run(const std::function<std::string(int)>& titles, int frames, bool animate, bool recreate) {
  EffectSettings s;
  s.shader.clear();
  s.show_title = true;
  EffectEngine engine;
  engine.configure(s);
  BlockText text;
  engine.set_text_renderer(&text);
  const TitleStyle style = default_title_style(30);
  Surface last;
  for (int f = 0; f < frames; ++f) {
    const std::string title = titles(f);
    FrameContext ctx;
    ctx.time = f / 60.0;
    ctx.dt = 1.0f / 60.0f;
    ctx.width = 400;
    ctx.height = 30;
    ctx.title = title;
    ctx.animate_title = animate;
    if (recreate) {
      ctx.title_style = &style;
      ctx.title_area = {0, 0, 400, 30};
    }
    last = engine.render(ctx);
  }
  return last;
}

constexpr float kStep = 1.0f / 255.0f;  // masks are 8-bit: allow one step of rounding

}  // namespace

TEST(Engine, TitleTransitionStartsSeamlesslyAndSettles) {
  for (bool recreate : {false, true}) {
    SCOPED_TRACE(recreate ? "recreated title bar" : "plain title");
    const int at = 120;  // the first title has faded in by then
    auto stay = [](int) { return std::string("Song One"); };
    auto change = [&](int f) { return std::string(f < at ? "Song One" : "My Window"); };
    // First frame of the transition: the old title exactly as it was (same shadow / halo),
    // the new one not visible yet, no smoke yet.
    EXPECT_LE(max_diff(title_run(change, at + 1, true, recreate), title_run(stay, at + 1, true, recreate)), kStep);
    EXPECT_GT(max_diff(title_run(change, at + 1, true, recreate), title_run(change, at + 1, false, recreate)), 0.1f);
    // Mid-way it is neither; afterwards it has settled on the new title.
    const Surface mid = title_run(change, at + 20, true, recreate);
    EXPECT_GT(max_diff(mid, title_run(stay, at + 20, true, recreate)), 0.1f);
    EXPECT_GT(max_diff(mid, title_run(change, at + 20, false, recreate)), 0.1f);
    EXPECT_LE(max_diff(title_run(change, at + 120, true, recreate), title_run(change, at + 120, false, recreate)), kStep);
  }
}

TEST(Engine, TitleChangeMidTransitionKeepsWhatIsOnScreen) {
  // A -> B at frame 120, then B -> C at frame 170 while B is still fading in. The frame of
  // the second change must look like B's transition carrying on: B half faded in, the
  // smoke from A still rising (not B at full strength, not the smoke vanishing).
  auto b_only = [](int f) { return std::string(f < 120 ? "Song A" : "Song B"); };
  auto b_then_c = [](int f) { return std::string(f < 120 ? "Song A" : f < 170 ? "Song B" : "Song C"); };
  EXPECT_LE(max_diff(title_run(b_then_c, 171, true, false), title_run(b_only, 171, true, false)), kStep);
}

TEST(Engine, RecreatedTitleColour) {
  const Rgb dark{0.1f, 0.1f, 0.1f}, light{0.9f, 0.95f, 1.0f};
  EXPECT_EQ(recreated_title_color(dark, true), dark);    // over the native bar: the WM's colour
  EXPECT_EQ(recreated_title_color(light, true), light);
  EXPECT_GT(recreated_title_color(dark, false).r, 0.9f);  // over the dark backdrop: light
  EXPECT_EQ(recreated_title_color(light, false), light);
}

TEST(Engine, DarkWmTitleStaysReadableOverTheEffect) {
  // GNOME/KDE style: dark title text. Over an effect's (dark) recreated bar it is drawn light.
  EffectSettings s;
  s.shader.clear();
  EffectEngine engine;
  engine.configure(s);
  BlockText text;
  engine.set_text_renderer(&text);
  TitleStyle style = default_title_style(30);
  style.color = {0.1f, 0.1f, 0.1f};
  style.shadow = false;
  FrameContext ctx;
  ctx.dt = 1.0f / 60.0f;
  ctx.width = 400;
  ctx.height = 30;
  ctx.title = "Title";
  ctx.title_style = &style;
  ctx.title_area = {0, 0, 400, 30};
  ctx.title_halo = false;
  float brightest = 0.0f;
  for (int f = 0; f < 60; ++f) {  // past the fade-in
    ctx.time = f / 60.0;
    const Surface& out = engine.render(ctx);
    if (f == 59)
      for (const auto& p : out.pixels()) brightest = std::max(brightest, std::min({p.r, p.g, p.b}));
  }
  EXPECT_GT(brightest, 0.85f);
}

TEST(Engine, RoundsTheTopCorners) {
  EffectSettings s;
  s.shader.clear();
  EffectEngine engine;
  engine.configure(s);
  const TitleStyle style = default_title_style(30);
  FrameContext ctx;
  ctx.dt = 1.0f / 60.0f;
  ctx.width = 200;
  ctx.height = 30;
  ctx.title_style = &style;  // recreated: an opaque bar
  ctx.title_area = {0, 0, 200, 30};
  ctx.corner_radius_left = 12;
  ctx.corner_radius_right = 6;
  const Surface& out = engine.render(ctx);
  EXPECT_FLOAT_EQ(out.at(0, 0).a, 0.0f);      // outside the left arc
  EXPECT_FLOAT_EQ(out.at(199, 0).a, 0.0f);    // outside the right arc
  EXPECT_GT(out.at(12, 12).a, 0.99f);         // inside
  EXPECT_GT(out.at(100, 0).a, 0.99f);         // the middle of the top edge
  EXPECT_GT(out.at(199, 6).a, 0.99f);         // below the smaller right corner
  EXPECT_LT(out.at(0, 6).a, 0.5f);            // still within the larger left one
}

namespace {
/// A renderer whose next render can be made to fail (as with a lost GL context).
class FlakyRenderer final : public ShaderRenderer {
 public:
  int loads = 0;
  bool fail_next = false;
  bool load(const std::string&, std::string*) override {
    ++loads;
    return true;
  }
  [[nodiscard]] const std::vector<ShaderParam>& params() const override { return params_; }
  bool render(const ShaderInputs& in, Surface& out, std::string* error) override {
    if (fail_next) {
      fail_next = false;
      if (error) *error = "lost";
      return false;
    }
    out.resize(in.width, in.height);
    return true;
  }
  [[nodiscard]] std::string description() const override { return "fake"; }

 private:
  std::vector<ShaderParam> params_;
};
}  // namespace

TEST(Engine, ShaderIsRetriedAfterARenderFailure) {
  FlakyRenderer renderer;
  EffectEngine engine;
  engine.set_shader_renderer(&renderer);
  EffectSettings s;
  s.shader = "bars";
  engine.configure(s);
  FrameContext ctx;
  ctx.width = 200;
  ctx.height = 30;
  ctx.dt = 1.0f / 60.0f;
  engine.render(ctx);
  ASSERT_EQ(renderer.loads, 1);
  ASSERT_FALSE(engine.using_fallback());
  renderer.fail_next = true;
  engine.render(ctx);
  EXPECT_TRUE(engine.using_fallback());
  for (int i = 0; i < 60 * 3; ++i) engine.render(ctx);  // retried every two seconds
  EXPECT_EQ(renderer.loads, 2);
  EXPECT_FALSE(engine.using_fallback());
}

TEST(Engine, EmptyFrameDoesNotStickToTheOutput) {
  EffectEngine engine;
  EffectSettings s;
  s.shader.clear();
  engine.configure(s);
  const TitleStyle style;
  FrameContext ctx;
  ctx.width = 200;
  ctx.height = 30;
  ctx.dt = 1.0f / 60.0f;
  ctx.title_style = &style;  // the recreated title bar path
  engine.render(ctx);
  FrameContext empty = ctx;
  empty.width = 0;
  EXPECT_TRUE(engine.render(empty).empty());
  const Surface& again = engine.render(ctx);
  EXPECT_EQ(again.width(), 200);
  EXPECT_EQ(again.height(), 30);
}
