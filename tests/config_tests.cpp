#include <captionfx/config.hpp>

#include <gtest/gtest.h>

#include <random>

#include <filesystem>

using namespace captionfx;

TEST(Config, RoundTripsThroughToml) {
  Config c;
  c.enabled = false;
  c.opacity = 0.5f;
  c.fps = 30;
  c.title_source = TitleSource::Window;
  c.song_title_seconds = 9.5f;
  c.song_title_after_pause = false;
  c.effect.title_transition = TitleTransitionStyle::Fade;
  c.effect.colors = "techno";
  c.effect.fade = "burst";
  c.effect.draw = "scope";
  c.effect.favorite = {{1, 0, 0}, {0, 0, 1}};
  c.effect.show_title = true;
  c.effect.draw_background = false;
  c.effect.text_bar = TextBar::Custom;
  c.effect.text_bar_custom = {1.0f, 0.0f, 0.0f};
  c.audio_device = "alsa_output.\"quoted\".monitor";
  c.sensitivity = 2.5f;
  c.overlay.csd_height = 40;
  c.overlay.decorate_csd = true;
  c.overlay.exclude = {"a", "b c"};
  c.overlay.app_heights = {{"com.microsoft.VSCode", 35}, {"Firefox", 0}};

  std::vector<std::string> warnings;
  const Config back = parse_config(serialize_config(c), &warnings);
  EXPECT_TRUE(warnings.empty()) << warnings.front();
  EXPECT_EQ(back, c);
}

TEST(Config, ShaderOptionsRoundTrip) {
  Config c;
  c.effect.shader = "aurora";
  c.effect.shader_params = {{"aurora.speed", "1.8"}, {"aurora.high", "#ff60c0"}, {"plasma.pulse", "0"}};
  std::vector<std::string> warnings;
  const Config back = parse_config(serialize_config(c), &warnings);
  EXPECT_TRUE(warnings.empty()) << warnings.front();
  EXPECT_EQ(back.effect.shader_params, c.effect.shader_params);
  EXPECT_EQ(back.effect.shader, "aurora");
}

TEST(Config, TextBarMatchesTheTitleBarByDefault) {
  EXPECT_EQ(parse_config("").effect.text_bar, TextBar::Match);
  EXPECT_EQ(parse_config("[effect]\ntext_bar = \"accent\"\n").effect.text_bar, TextBar::Accent);
  const Config c = parse_config("[effect]\ntext_bar = \"custom\"\ntext_bar_color = \"#ff0000\"\n");
  EXPECT_EQ(c.effect.text_bar, TextBar::Custom);
  EXPECT_EQ(c.effect.text_bar_custom, (Rgb{1.0f, 0.0f, 0.0f}));
  std::vector<std::string> warnings;
  EXPECT_EQ(parse_config("[effect]\ntext_bar = \"nope\"\ntext_bar_color = \"x\"\n", &warnings).effect.text_bar,
            TextBar::Match);
  EXPECT_EQ(warnings.size(), 2u);
}

TEST(Config, TitleDefaults) {
  const Config c = parse_config("");
  EXPECT_EQ(c.title_source, TitleSource::SongThenWindow);
  EXPECT_EQ(c.effect.title_transition, TitleTransitionStyle::Smoke);
  EXPECT_EQ(parse_config("[general]\ntitle_source = \"auto\"\n").title_source, TitleSource::Auto);
}

TEST(Config, DefaultsSurviveEmptyInput) { EXPECT_EQ(parse_config(""), Config{}); }

TEST(Config, ReadsAFileStartingWithAByteOrderMark) {
  std::vector<std::string> warnings;
  const Config c = parse_config("\xEF\xBB\xBF[general]\nfps = 50\n", &warnings);
  EXPECT_EQ(c.fps, 50);
  EXPECT_TRUE(warnings.empty());
}

TEST(Config, ReadsLiteralStrings) {
  const Config c = parse_config("[effect]\nshader = 'my\\shader' # comment\n[overlay]\nexclude = ['a', \"b\"]\n");
  EXPECT_EQ(c.effect.shader, "my\\shader");
  EXPECT_EQ(c.overlay.exclude, (std::vector<std::string>{"a", "b"}));
}

TEST(Config, ReadsArraysOverSeveralLines) {
  std::vector<std::string> warnings;
  const Config c = parse_config(
      "[overlay]\nexclude = [  # apps left alone\n  \"a\",  # the first\n  \"b#c\",\n  \"[d]\",\n]\n[general]\nfps = 50\n",
      &warnings);
  EXPECT_EQ(c.overlay.exclude, (std::vector<std::string>{"a", "b#c", "[d]"}));
  EXPECT_EQ(c.fps, 50);
  EXPECT_TRUE(warnings.empty());
}

TEST(Config, AnArrayNeverClosedIsAWarningNotTheRestOfTheFile) {
  std::vector<std::string> warnings;
  const Config c = parse_config("[general]\nfps = 50\n[overlay]\nexclude = [\n  \"a\",\n", &warnings);
  EXPECT_EQ(c.fps, 50);
  EXPECT_EQ(c.overlay.exclude, Config{}.overlay.exclude);
  ASSERT_EQ(warnings.size(), 1u);
  EXPECT_NE(warnings[0].find("array not closed"), std::string::npos);
}

TEST(Config, DefaultEffectIsRipplePool) {
  EXPECT_EQ(Config{}.effect.shader, "ripple_pool");
  // A config that used the built-in layers moves to the matching shader.
  const Config migrated = parse_config("[effect]\nshader = \"\"\ndraw = \"scope\"\ncolors = \"techno\"\n");
  EXPECT_EQ(migrated.effect.shader, "scope");
  EXPECT_EQ(migrated.effect.shader_params.at("scope.palette"), "3");
}

TEST(Config, BadLinesAreReportedAndSkipped) {
  std::vector<std::string> warnings;
  const Config c = parse_config(
      "[general]\nfps = 30 # comment\nopacity = \"high\"\nnonsense\nbogus = 1\n[effect]\ndraw = \"fft\"\n",
      &warnings);
  EXPECT_EQ(c.fps, 30);
  EXPECT_EQ(c.opacity, Config{}.opacity);
  EXPECT_EQ(c.effect.draw, "fft");
  EXPECT_EQ(warnings.size(), 3u);
}

TEST(Config, ValuesAreClamped) {
  const Config c = parse_config("[general]\nfps = 100000\nopacity = -3\n");
  EXPECT_EQ(c.fps, 240);
  EXPECT_FLOAT_EQ(c.opacity, 0.05f);
}

TEST(Config, HugeNumbersAreClampedNotOverflowed) {
  std::vector<std::string> warnings;
  const Config c = parse_config("[general]\nfps = 1e30\nopacity = 1e300\n[effect]\nseed = -1e30\n"
                                "[widget]\nx = -1e30\n",
                                &warnings);
  EXPECT_EQ(c.fps, 240);
  EXPECT_FLOAT_EQ(c.opacity, 1.0f);
  EXPECT_EQ(c.effect.seed, 0u);
  EXPECT_EQ(c.widget.x, -1);
  EXPECT_TRUE(warnings.empty());
}

TEST(Config, OptionValuesThatLookLikeNumbersRoundTrip) {
  Config c;
  for (const char* v : {"inf", "nan", "0x10", "-Infinity", "1.5", "-2000", "#33e0a0"})
    c.effect.shader_params[std::string("bars.") + v] = v;
  std::vector<std::string> warnings;
  const Config back = parse_config(serialize_config(c), &warnings);
  EXPECT_TRUE(warnings.empty());
  EXPECT_EQ(back.effect.shader_params, c.effect.shader_params);
}

TEST(Config, SaveAndLoadFile) {
  const auto dir = std::filesystem::temp_directory_path() / "captionfx_config_test";
  std::filesystem::remove_all(dir);
  const auto path = dir / "nested" / "config.toml";
  Config c;
  c.effect.draw = "sparkles";
  std::string error;
  ASSERT_TRUE(save_config(path, c, &error)) << error;
  Config loaded;
  ASSERT_TRUE(load_config(path, loaded));
  EXPECT_EQ(loaded, c);
  std::filesystem::remove_all(dir);
}

#ifndef _WIN32  // symlinks there need developer mode or administrator rights
TEST(Config, SavingASymlinkedFileWritesWhereItPoints) {
  const auto dir = std::filesystem::temp_directory_path() / "captionfx_config_symlink_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir / "dotfiles");
  const auto real = dir / "dotfiles" / "config.toml";
  const auto link = dir / "config.toml";
  std::string error;
  ASSERT_TRUE(save_config(real, Config{}, &error)) << error;
  std::filesystem::create_symlink(std::filesystem::path("dotfiles") / "config.toml", link);
  Config c;
  c.fps = 42;
  ASSERT_TRUE(save_config(link, c, &error)) << error;
  EXPECT_TRUE(std::filesystem::is_symlink(link));
  Config loaded;
  ASSERT_TRUE(load_config(real, loaded));
  EXPECT_EQ(loaded.fps, 42);
  std::filesystem::remove_all(dir);
}
#endif

TEST(Config, MissingFileGivesDefaults) {
  Config c;
  c.fps = 1;
  EXPECT_TRUE(load_config("/nonexistent/captionfx/config.toml", c));
  EXPECT_EQ(c, Config{});
}

TEST(Color, HexRoundTrip) {
  const auto c = parse_hex_color("#3366CC");
  ASSERT_TRUE(c);
  EXPECT_EQ(to_hex_color(*c), "#3366cc");
  EXPECT_FALSE(parse_hex_color("#12345"));
  EXPECT_FALSE(parse_hex_color("zzzzzz"));
}

TEST(Config, CornerRadius) {
  EXPECT_EQ(Config{}.overlay.corner_radius, -1);  // the window manager's own
  const Config c = parse_config("[overlay]\ncorner_radius = 6\n");
  EXPECT_EQ(c.overlay.corner_radius, 6);
  EXPECT_EQ(parse_config(serialize_config(c)).overlay.corner_radius, 6);
}

TEST(Config, DisplayDefaults) {
  const Config c;
  EXPECT_TRUE(c.enabled);
  EXPECT_TRUE(c.titlebar_enabled);
  EXPECT_FALSE(c.widget.enabled);
  EXPECT_EQ(c.widget.dock, WidgetDock::None);
  EXPECT_EQ(c.widget.background, WidgetBackground::Panel);
  EXPECT_FALSE(c.tray.animate);
  EXPECT_EQ(c.tray.fps, 10);
}

TEST(Config, DisplaysRoundTrip) {
  Config c;
  c.titlebar_enabled = false;
  c.widget.enabled = true;
  c.widget.dock = WidgetDock::Bottom;
  c.widget.reserve_space = false;
  c.widget.screen = "DP-1";
  c.widget.x = 100;
  c.widget.y = 200;
  c.widget.width = 500;
  c.widget.height = 40;
  c.widget.always_on_top = false;
  c.widget.click_through = true;
  c.widget.show_song = false;
  c.widget.background = WidgetBackground::Transparent;
  c.widget.opacity = 0.5f;
  c.widget.hide_fullscreen = false;
  c.tray.animate = true;
  c.tray.fps = 15;
  c.tray.width = 150;
  EXPECT_EQ(parse_config(serialize_config(c)), c);
}

TEST(Config, DisplayValuesAreCheckedAndClamped) {
  std::vector<std::string> warnings;
  const Config c = parse_config("[widget]\ndock = \"left\"\nheight = 2\nbackground = \"glass\"\n[tray]\nfps = 500\n",
                                &warnings);
  EXPECT_EQ(c.widget.dock, WidgetDock::None);
  EXPECT_EQ(c.widget.height, 16);
  EXPECT_EQ(c.widget.background, WidgetBackground::Panel);
  EXPECT_EQ(c.tray.fps, 30);
  EXPECT_EQ(warnings.size(), 2u);  // the dock and the background; numbers are clamped quietly
}

TEST(Config, OldFilesKeepTheirMeaning) {
  // Before [titlebar], [general] enabled switched the title bar: it is now the master switch,
  // and with the title bar the only display on by default, the effect is the same.
  const Config c = parse_config("[general]\nenabled = false\n");
  EXPECT_FALSE(c.enabled);
  EXPECT_TRUE(c.titlebar_enabled);
  EXPECT_FALSE(c.widget.enabled);
}

namespace {
/// Random text: quotes, backslashes, '#', '=', brackets, tabs, newlines, UTF-8, spaces at either end.
std::string random_text(std::mt19937& rng, bool allow_empty) {
  static const std::vector<std::string> pieces = {"a", "Z", "0", " ", "\"", "\\", "#", "=", "[", "]", ",", "\t", "\n",
                                                  "\xc3\xa9", "\xe2\x80\x93", "\xf0\x9f\x8e\xb5", ".", "-", "e", "inf"};
  std::string s;
  const int n = std::uniform_int_distribution<int>(allow_empty ? 0 : 1, 12)(rng);
  for (int i = 0; i < n; ++i) s += pieces[std::uniform_int_distribution<size_t>(0, pieces.size() - 1)(rng)];
  return s;
}
}  // namespace

TEST(Config, RandomConfigsRoundTrip) {
  // Whatever the settings hold, saving and loading gives them back. Numbers are the kind the
  // settings window makes (a few decimals: the file keeps six significant digits).
  std::mt19937 rng(12345);
  auto pick = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng); };
  auto coin = [&] { return pick(0, 1) == 1; };
  for (int round = 0; round < 300; ++round) {
    Config c;
    c.enabled = coin();
    c.opacity = static_cast<float>(pick(5, 100)) / 100.0f;
    c.fps = pick(5, 240);
    c.title_source = static_cast<TitleSource>(pick(0, 4));
    c.song_title_seconds = static_cast<float>(pick(10, 600)) / 10.0f;
    c.song_title_after_pause = coin();
    c.hide_when_silent = coin();
    c.effect.shader = random_text(rng, false);
    c.effect.show_title = coin();
    c.effect.draw_background = coin();
    c.effect.title_transition = static_cast<TitleTransitionStyle>(pick(0, 2));
    c.effect.text_bar = static_cast<TextBar>(pick(0, 2));
    c.effect.text_bar_custom = {pick(0, 255) / 255.0f, pick(0, 255) / 255.0f, pick(0, 255) / 255.0f};
    c.effect.seed = static_cast<std::uint32_t>(pick(0, 1 << 30));
    c.effect.shader_params.clear();
    for (int i = pick(0, 5); i > 0; --i) c.effect.shader_params[random_text(rng, false)] = random_text(rng, true);
    c.audio_enabled = coin();
    c.audio_device = random_text(rng, true);
    c.sensitivity = static_cast<float>(pick(5, 2000)) / 100.0f;
    c.overlay.recreate_title_bar = coin();
    c.overlay.button_edge = static_cast<ButtonEdge>(pick(0, 3));
    c.overlay.button_fade = pick(0, 400);
    c.overlay.corner_radius = pick(-1, 64);
    c.overlay.exclude.clear();
    for (int i = pick(0, 4); i > 0; --i) c.overlay.exclude.push_back(random_text(rng, true));
    c.overlay.app_heights.clear();
    for (int i = pick(0, 4); i > 0; --i) c.overlay.app_heights[random_text(rng, false)] = pick(0, 400);
    c.titlebar_enabled = coin();
    c.widget.enabled = coin();
    c.widget.dock = static_cast<WidgetDock>(pick(0, 2));
    c.widget.screen = random_text(rng, true);
    c.widget.x = pick(-1, 5000);
    c.widget.y = pick(-1, 5000);
    c.widget.width = pick(48, 4000);
    c.widget.height = pick(16, 400);
    c.widget.background = static_cast<WidgetBackground>(pick(0, 1));
    c.widget.opacity = static_cast<float>(pick(10, 100)) / 100.0f;
    c.tray.animate = coin();
    c.tray.fps = pick(1, 30);
    c.tray.width = pick(22, 400);

    std::vector<std::string> warnings;
    const std::string text = serialize_config(c);
    const Config back = parse_config(text, &warnings);
    ASSERT_TRUE(warnings.empty()) << "round " << round << ": " << warnings.front() << "\n" << text;
    ASSERT_EQ(back, c) << "round " << round << "\n" << text;
  }
}
