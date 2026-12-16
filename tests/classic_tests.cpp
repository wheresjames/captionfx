#include <captionfx/classic.hpp>
#include <captionfx/config.hpp>
#include <captionfx/engine.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

using namespace captionfx;

namespace {

AudioFrame classic_audio(float seconds = 1.0f) {
  Analyzer analyzer(48000);
  analyzer.set_classic(true);
  analyzer.push(synth_test_signal(48000, seconds));
  return analyzer.latest();
}

/// A loud, stereo frame: Squares only draws once the levels are high enough, as in 2002.
AudioFrame loud_audio() {
  AudioFrame a{};
  for (int c = 0; c < 2; ++c)
    for (int i = 0; i < kClassicSamples; ++i) {
      a.classic_wave[c][i] = static_cast<std::int8_t>(100.0 * std::sin(i * 0.125 + c));
      a.classic_spectrum[c][i] = static_cast<std::uint8_t>(std::max(0, 220 - i / 2));
    }
  return a;
}

/// Distinct colours in a surface: a cheap "did it draw something" measure.
size_t distinct_colors(const Surface& s) {
  std::set<std::uint32_t> seen;
  std::vector<std::uint32_t> px(s.pixels().size());
  s.to_argb32(px);
  seen.insert(px.begin(), px.end());
  return seen.size();
}

}  // namespace

TEST(Classic, CatalogsMatchTitleToy) {
  // Names and order as stored in vis_titletoy.dll's .data tables.
  const char* colors[] = {"System Color", "My Favorite", "Psychedelic", "Techno"};
  const char* fades[] = {"Up / Down", "Right / Left", "Slow", "Fast", "Off"};
  const char* draws[] = {"Scope", "FFT", "Sparkles", "Simple Flashing Squares",
                         "Simple Flashing Gradient", "Squares", "Peak", "Bars"};
  ASSERT_EQ(classic_color_catalog().size(), std::size(colors));
  ASSERT_EQ(classic_fade_catalog().size(), std::size(fades));
  ASSERT_EQ(classic_draw_catalog().size(), std::size(draws));
  for (size_t i = 0; i < std::size(colors); ++i) EXPECT_EQ(classic_color_catalog()[i].name, colors[i]);
  for (size_t i = 0; i < std::size(fades); ++i) EXPECT_EQ(classic_fade_catalog()[i].name, fades[i]);
  for (size_t i = 0; i < std::size(draws); ++i) EXPECT_EQ(classic_draw_catalog()[i].name, draws[i]);
}

TEST(Classic, EveryCombinationDrawsOpaquePixels) {
  const AudioFrame audio = loud_audio();
  for (const auto& c : classic_color_catalog())
    for (const auto& f : classic_fade_catalog())
      for (const auto& d : classic_draw_catalog()) {
        ClassicEffect fx;
        fx.configure(c.id, f.id, d.id);
        for (int i = 0; i < 6; ++i) fx.step(audio, 160, 20);
        Surface out;
        fx.to_surface(out, 160, 20);
        EXPECT_GT(distinct_colors(out), 1u) << c.id << "/" << f.id << "/" << d.id;
        for (const auto& p : out.pixels()) ASSERT_EQ(p.a, 1.0f);  // the caption was opaque
      }
}

TEST(Classic, IsDeterministic) {
  const AudioFrame audio = classic_audio();
  for (const auto& d : classic_draw_catalog()) {
    std::uint64_t hashes[2];
    for (auto& h : hashes) {
      ClassicEffect fx;
      fx.configure("psychedelic", "rightleft", d.id);
      for (int i = 0; i < 20; ++i) fx.step(audio, 97, 19);  // odd width exercises row padding
      Surface out;
      fx.to_surface(out, 97, 19);
      h = out.hash();
    }
    EXPECT_EQ(hashes[0], hashes[1]) << d.id;
  }
}

TEST(Classic, SlowFadeSubtractsTenPerFrame) {
  // Peak paints a solid centred block; with silence afterwards Slow removes 10 per channel per frame.
  AudioFrame loud{};
  for (auto& ch : loud.classic_wave)
    for (int i = 0; i < kClassicSamples; ++i) ch[i] = static_cast<std::int8_t>(i % 2 ? 100 : -100);
  ClassicEffect fx;
  fx.configure("system", "slow", "peak");
  fx.set_caption_color({1.0f, 1.0f, 1.0f});
  fx.step(loud, 40, 20);
  Surface before, after;
  fx.to_surface(before, 40, 20);
  fx.configure("system", "slow", "bars");  // bars draw nothing with an empty spectrum
  fx.step(AudioFrame{}, 40, 20);
  fx.to_surface(after, 40, 20);
  const Rgba b = before.at(20, 10), a = after.at(20, 10);
  EXPECT_NEAR((b.r - a.r) * 255.0f, 10.0f, 0.01f);
  EXPECT_NEAR((b.g - a.g) * 255.0f, 10.0f, 0.01f);
}

TEST(Classic, EngineScalesWithNearestNeighbour) {
  EffectSettings s;
  s.classic = true;
  s.draw = "flash_squares";
  EffectEngine engine;
  engine.configure(s);
  const AudioFrame audio = classic_audio();
  FrameContext ctx;
  ctx.width = 200;
  ctx.height = 40;
  ctx.scale = 2.0f;  // classic renders 100x20 internally
  ctx.dt = 0.05f;
  ctx.audio = &audio;
  const Surface& out = engine.render(ctx);
  ASSERT_EQ(out.width(), 200);
  for (int y = 0; y < 40; y += 2)
    for (int x = 0; x < 200; x += 2) {
      EXPECT_EQ(out.at(x, y).r, out.at(x + 1, y + 1).r);  // 2x2 blocks
    }
}

TEST(Classic, AnalyzerFillsWinampBuffers) {
  Analyzer a(48000);
  a.set_classic(true);
  std::vector<float> stereo;
  for (int i = 0; i < 48000; ++i) {
    const float t = static_cast<float>(i) / 48000.0f;
    stereo.push_back(0.5f * std::sin(2.0f * std::numbers::pi_v<float> * 1000.0f * t));  // left: tone
    stereo.push_back(0.0f);                                                            // right: silent
  }
  a.push_interleaved(stereo, 2);
  const AudioFrame f = a.latest();
  const auto [lo, hi] = std::minmax_element(std::begin(f.classic_wave[0]), std::end(f.classic_wave[0]));
  EXPECT_NEAR(*hi, 64, 2);
  EXPECT_NEAR(*lo, -64, 2);
  EXPECT_EQ(*std::max_element(std::begin(f.classic_wave[1]), std::end(f.classic_wave[1])), 0);
  // 1 kHz at 48 kHz in a 1024-point FFT is bin 21.3; 576 entries span 512 bins.
  const int peak = static_cast<int>(std::max_element(std::begin(f.classic_spectrum[0]), std::end(f.classic_spectrum[0])) -
                                    std::begin(f.classic_spectrum[0]));
  EXPECT_NEAR(peak, 24, 2);
}

TEST(Classic, IdsAreNormalizedPerCatalog) {
  EffectSettings s;
  s.classic = true;
  s.colors = "techno";
  s.fade = "burst";       // modern only
  s.draw = "title_glow";  // modern only
  normalize_effect_ids(s);
  EXPECT_EQ(s.colors, "techno");
  EXPECT_EQ(s.fade, "updown");
  EXPECT_EQ(s.draw, "scope");
  s.classic = false;
  s.fade = "off";
  normalize_effect_ids(s);
  EXPECT_EQ(s.fade, "off");  // shared ids survive
}

TEST(Classic, ConfigRoundTrip) {
  Config c;
  c.effect.classic = true;
  c.effect.colors = "psychedelic";
  c.effect.fade = "fast";
  c.effect.draw = "sparkles";
  EXPECT_EQ(parse_config(serialize_config(c)), c);
}
