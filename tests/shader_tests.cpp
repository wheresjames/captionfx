#include <captionfx/engine.hpp>
#include <captionfx/shader.hpp>
#include <captionfx/text.hpp>

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

using namespace captionfx;

namespace {

/// One renderer for the whole suite (context creation is the slow part).
ShaderRenderer* gl() {
  static std::string error;
  static std::unique_ptr<ShaderRenderer> renderer = make_shader_renderer(&error);
  return renderer.get();
}

#define REQUIRE_GL()                                                       \
  if (!gl()) GTEST_SKIP() << "no OpenGL ES 3 context available here"

ShaderInputs inputs(int w = 8, int h = 4) {
  ShaderInputs in;
  in.width = w;
  in.height = h;
  return in;
}

}  // namespace

TEST(Shader, ParsesParams) {
  const auto params = parse_shader_params(
      "// @param speed 0 3 1.5 \"Speed\"\n"
      "//   @param  glow 4.0 0.5 9   Glow amount\n"
      "// @color tint #33e0a0 \"Colour\"\n"
      "// @toggle flash 1\n"
      "// @param 2bad 0 1 0\n"
      "// @param missing 0 1\n"
      "// @param speed 0 1 0 (duplicate)\n"
      "float x; // not a declaration @param y 0 1 0\n");
  ASSERT_EQ(params.size(), 4u);
  EXPECT_EQ(params[0].name, "speed");
  EXPECT_EQ(params[0].label, "Speed");
  EXPECT_FLOAT_EQ(params[0].value, 1.5f);
  EXPECT_EQ(params[1].label, "Glow amount");
  EXPECT_FLOAT_EQ(params[1].min, 0.5f);
  EXPECT_FLOAT_EQ(params[1].value, 4.0f);
  EXPECT_EQ(params[2].type, ShaderParamType::Color);
  EXPECT_EQ(params[2].value_string(), "#33e0a0");
  EXPECT_EQ(params[3].type, ShaderParamType::Toggle);
  EXPECT_EQ(params[3].label, "flash");  // falls back to the name
  EXPECT_EQ(params[3].value_string(), "1");
}

TEST(Shader, ParsesChoices) {
  auto params = parse_shader_params(
      "// @choice mode \"Bars | Dots|Wave\" 1 \"Style\"\n"
      "// @choice bad \"\" 0\n"
      "// @choice big \"A|B\" 9\n");
  ASSERT_EQ(params.size(), 2u);
  EXPECT_EQ(params[0].type, ShaderParamType::Choice);
  EXPECT_EQ(params[0].choices, (std::vector<std::string>{"Bars", "Dots", "Wave"}));
  EXPECT_EQ(params[0].label, "Style");
  EXPECT_EQ(params[0].value_string(), "1");
  EXPECT_TRUE(params[0].set_value("wave"));  // labels work, case-insensitive
  EXPECT_EQ(params[0].value_string(), "2");
  EXPECT_TRUE(params[0].set_value("0"));
  EXPECT_FALSE(params[0].set_value("3"));
  EXPECT_FALSE(params[0].set_value("Lines"));
  EXPECT_EQ(params[1].value_string(), "1");  // default index clamped
}

TEST(Shader, ExpandsIncludes) {
  const auto dir = std::filesystem::temp_directory_path() / "captionfx_include_test";
  std::filesystem::create_directories(dir / "include");
  std::ofstream(dir / "include" / "lib.glsl") << "// @param shared 0 1 0.5\nfloat helper() { return 1.0; }\n";
  std::ofstream(dir / "include" / "nested.glsl") << "#include \"lib.glsl\"\n";
  std::string error;
  const std::string out = expand_shader_includes("// @param own 0 1 0\n#include \"lib.glsl\"\nvoid f() {}\n", dir, &error);
  EXPECT_TRUE(error.empty()) << error;
  EXPECT_NE(out.find("#line 1 1\n// @param shared"), std::string::npos) << out;
  EXPECT_NE(out.find("#line 3 0\nvoid f()"), std::string::npos) << out;  // back to the effect's line 3
  const auto params = parse_shader_params(out);
  ASSERT_EQ(params.size(), 2u);
  EXPECT_EQ(params[1].name, "shared");  // options from the include
  expand_shader_includes("#include \"missing.glsl\"\n#include \"nested.glsl\"\n", dir, &error);
  EXPECT_NE(error.find("cannot find 'missing.glsl'"), std::string::npos) << error;
  EXPECT_NE(error.find("nested"), std::string::npos) << error;
  std::filesystem::remove_all(dir);
}

TEST(Shader, TitleTextDirective) {
  EXPECT_TRUE(shader_draws_title("// @titletext\nvoid mainImage(out vec4 c, in vec2 p) {}"));
  EXPECT_FALSE(shader_draws_title("// draws @titletext? no: not a directive line"));
}

TEST(Shader, TextOnlyDirective) {
  EXPECT_FALSE(shader_text_only("// @titletext\n").declared);
  const auto always = shader_text_only("// @textonly\n");
  EXPECT_TRUE(always.declared);
  EXPECT_TRUE(always.unless.empty());
  EXPECT_TRUE(text_only_active(always, {}, {}));

  const std::string src = "// @toggle background 0\n// @textonly unless background\n";
  const auto rule = shader_text_only(src);
  EXPECT_EQ(rule.unless, "background");
  const auto params = parse_shader_params(src);
  EXPECT_TRUE(text_only_active(rule, params, {}));                      // default off: text only
  EXPECT_FALSE(text_only_active(rule, params, {{"background", "1"}}));  // own background on
  EXPECT_FALSE(text_only_active({}, params, {}));                        // not declared
}

TEST(Shader, ParamValuesRoundTrip) {
  auto params = parse_shader_params("// @param a 0 2 1\n// @color c #000000\n// @toggle t 0\n");
  EXPECT_TRUE(params[0].set_value("5"));
  EXPECT_FLOAT_EQ(params[0].value, 2.0f);  // clamped
  EXPECT_FALSE(params[0].set_value("fast"));
  EXPECT_TRUE(params[1].set_value("#ff8000"));
  EXPECT_EQ(params[1].value_string(), "#ff8000");
  EXPECT_FALSE(params[1].set_value("orange"));
  EXPECT_TRUE(params[2].set_value("true"));
  EXPECT_EQ(params[2].value_string(), "1");
}

TEST(Shader, ReadsInfoAndListsLibrary) {
  const auto infos = list_shader_infos();
  ASSERT_GE(infos.size(), 22u);
  for (const auto& info : infos) {
    EXPECT_NE(info.title, info.id) << info.id << " lacks @name";
    EXPECT_FALSE(info.description.empty()) << info.id << " lacks @description";
    EXPECT_GE(info.params.size(), 2u) << info.id << " should offer options";
  }
  EXPECT_FALSE(new_shader_template("Mine").empty());
  EXPECT_EQ(parse_shader_params(new_shader_template("Mine")).size(), 3u);
}

TEST(Shader, ParsesCompilerLogs) {
  const auto mesa = parse_shader_errors("0:4(2): error: syntax error, unexpected IDENTIFIER\n");
  ASSERT_EQ(mesa.count(4), 1u);
  EXPECT_NE(mesa.at(4).find("syntax error"), std::string::npos);
  const auto nvidia = parse_shader_errors("0(12) : error C0000: syntax error\n0(12) : error C1008: undefined\n");
  ASSERT_EQ(nvidia.count(12), 1u);
  EXPECT_NE(nvidia.at(12).find("C1008"), std::string::npos);  // both messages kept
  const auto angle = parse_shader_errors("ERROR: 0:7: 'oops' : undeclared identifier\nERROR: 1 compilation errors.\n");
  EXPECT_EQ(angle.size(), 1u);
  EXPECT_EQ(angle.count(7), 1u);
  EXPECT_TRUE(parse_shader_errors("link failed: something\n").empty());
  // Errors inside an included file (source string 1) do not mark lines in the effect.
  EXPECT_TRUE(parse_shader_errors("1:3(1): error: in the include\n").empty());
}

TEST(Shader, PacksAudio) {
  AudioFrame a;
  for (int b = 0; b < AudioFrame::kBands; ++b) a.spectrum[b] = static_cast<float>(b) / (AudioFrame::kBands - 1);
  a.waveform[7] = -0.5f;
  a.level = 0.3f;
  a.beat_count = 9;
  ShaderInputs in;
  fill_shader_audio(a, in);
  EXPECT_FLOAT_EQ(in.spectrum[0], 0.0f);
  EXPECT_NEAR(in.spectrum[511], 1.0f, 1e-5f);
  EXPECT_NEAR(in.spectrum[256], 256.0f / 511.0f, 1e-3f);  // linear ramp survives stretching
  EXPECT_FLOAT_EQ(in.waveform[7], -0.5f);
  EXPECT_FLOAT_EQ(in.level, 0.3f);
  EXPECT_EQ(in.beats, 9);
}

TEST(Shader, FindsBundledEffects) {
  const auto names = list_shaders();
  for (const char* expected : {"aurora", "neon_spectrum", "plasma", "flames", "starfield", "led_meter", "ribbon",
                               "bars", "peak_bars", "spectrum", "scope", "squares", "sparkles",
                               "flashing_squares", "flashing_gradient", "title_glow", "liquid_light",
                               "ripple_pool", "synthwave", "lightning", "ocean", "ink", "chrome_bars",
                               "nebula", "coral", "stained_glass", "hologram", "neon_sign",
                               "chrome_text", "bouncing_letters"})
    EXPECT_NE(std::find(names.begin(), names.end(), expected), names.end()) << expected;
  EXPECT_FALSE(find_shader("aurora").empty());
  EXPECT_TRUE(find_shader("does_not_exist").empty());
}

TEST(ShaderGL, SolidColor) {
  REQUIRE_GL();
  std::string error;
  ASSERT_TRUE(gl()->load("void mainImage(out vec4 c, in vec2 p) { c = vec4(1.0, 0.0, 0.0, 1.0); }", &error))
      << error;
  Surface out;
  ASSERT_TRUE(gl()->render(inputs(), out, &error)) << error;
  ASSERT_EQ(out.width(), 8);
  EXPECT_NEAR(out.at(3, 2).r, 1.0f, 1e-3f);
  EXPECT_NEAR(out.at(3, 2).g, 0.0f, 1e-3f);
  EXPECT_NEAR(out.at(3, 2).a, 1.0f, 1e-3f);
}

TEST(ShaderGL, OriginIsBottomLeftAndAlphaPremultiplied) {
  REQUIRE_GL();
  std::string error;
  ASSERT_TRUE(gl()->load(
      "void mainImage(out vec4 c, in vec2 p) { c = p.y < 1.0 ? vec4(1.0, 1.0, 1.0, 0.5) : vec4(0.0); }", &error))
      << error;
  Surface out;
  ASSERT_TRUE(gl()->render(inputs(4, 4), out, &error)) << error;
  EXPECT_NEAR(out.at(0, 3).a, 0.5f, 0.01f);   // fragCoord row 0 = bottom of the strip
  EXPECT_NEAR(out.at(0, 3).r, 0.5f, 0.01f);   // white at 50% alpha, premultiplied
  EXPECT_NEAR(out.at(0, 0).a, 0.0f, 0.01f);
}

TEST(ShaderGL, CompileErrorsPointAtTheEffectLine) {
  REQUIRE_GL();
  std::string error;
  EXPECT_FALSE(gl()->load("void mainImage(out vec4 c, in vec2 p) {\n  c = vec4(oops);\n}\n", &error));
  EXPECT_NE(error.find("oops"), std::string::npos) << error;
  EXPECT_NE(error.find("2"), std::string::npos) << error;  // line 2 of the effect file
}

TEST(ShaderGL, FeedbackAccumulates) {
  REQUIRE_GL();
  std::string error;
  ASSERT_TRUE(gl()->load(
      "void mainImage(out vec4 c, in vec2 p) { c = texture(iChannel1, p / iResolution.xy) + vec4(0.25); }",
      &error))
      << error;
  Surface out;
  for (int i = 0; i < 3; ++i) ASSERT_TRUE(gl()->render(inputs(), out, &error)) << error;
  EXPECT_NEAR(out.at(1, 1).a, 0.75f, 0.01f);
}

TEST(ShaderGL, ReadsAudioTextureAndParams) {
  REQUIRE_GL();
  std::string error;
  ASSERT_TRUE(gl()->load(
      "// @param gain 0 2 0.5\n"
      "// @color tint #ff0000\n"
      "// @toggle on 1\n"
      "void mainImage(out vec4 c, in vec2 p) {\n"
      "  c = vec4(texture(iChannel0, vec2(0.5, 0.25)).r, texture(iChannel0, vec2(0.5, 0.75)).r, gain, on ? tint.r : 0.0);\n"
      "}\n",
      &error))
      << error;
  ShaderInputs in = inputs();
  for (float& v : in.spectrum) v = 0.8f;
  Surface out;
  ASSERT_TRUE(gl()->render(in, out, &error)) << error;
  EXPECT_NEAR(out.at(0, 0).r, 0.8f, 0.01f);  // spectrum row
  EXPECT_NEAR(out.at(0, 0).g, 0.5f, 0.01f);  // silent waveform sits at 0.5
  EXPECT_NEAR(out.at(0, 0).b, 0.5f, 0.01f);  // param default
  EXPECT_NEAR(out.at(0, 0).a, 1.0f, 0.01f);  // toggle on, colour default red
  EXPECT_EQ(gl()->params().size(), 3u);
  in.params = {{"gain", "1.75"}, {"tint", "#808080"}};
  ASSERT_TRUE(gl()->render(in, out, &error)) << error;
  EXPECT_NEAR(out.at(0, 0).a, 128.0f / 255.0f, 0.01f);  // colour override reaches the shader
  in.params = {{"on", "0"}};
  ASSERT_TRUE(gl()->render(in, out, &error)) << error;
  EXPECT_NEAR(out.at(0, 0).a, 0.0f, 0.01f);  // toggle override
}

TEST(ShaderGL, BundledEffectsCompileAndRender) {
  REQUIRE_GL();
  for (const auto& info : list_shader_infos()) {
    std::string error;
    const std::string source = load_shader_source(info.path, &error);
    EXPECT_TRUE(error.empty()) << info.id << ": " << error;
    ASSERT_TRUE(gl()->load(source, &error)) << info.id << ": " << error;
    EXPECT_EQ(gl()->params().size(), info.params.size()) << info.id;  // every option is a uniform
    Surface out;
    ShaderInputs in = inputs(64, 16);
    for (float& v : in.spectrum) v = 0.7f;
    EXPECT_TRUE(gl()->render(in, out, &error)) << info.id << ": " << error;
  }
}

TEST(ShaderGL, ChoiceUniformsAreInts) {
  REQUIRE_GL();
  std::string error;
  ASSERT_TRUE(gl()->load("// @choice mode \"A|B|C\" 2\n"
                         "void mainImage(out vec4 c, in vec2 p) { c = vec4(float(mode) / 4.0, 0.0, 0.0, 1.0); }",
                         &error))
      << error;
  Surface out;
  ShaderInputs in = inputs();
  ASSERT_TRUE(gl()->render(in, out, &error)) << error;
  EXPECT_NEAR(out.at(0, 0).r, 0.5f, 0.01f);
  in.params = {{"mode", "B"}};
  ASSERT_TRUE(gl()->render(in, out, &error)) << error;
  EXPECT_NEAR(out.at(0, 0).r, 0.25f, 0.01f);
}

TEST(ShaderGL, PerPixelMemoryPersists) {
  REQUIRE_GL();
  std::string error;
  ASSERT_TRUE(gl()->load("void mainImage(out vec4 c, in vec2 p) {\n"
                         "  cfxState = cfxPrevState(p) + vec4(0.125);\n"
                         "  c = vec4(cfxState.r, 0.0, 0.0, 1.0);\n"
                         "}",
                         &error))
      << error;
  Surface out;
  for (int i = 0; i < 4; ++i) ASSERT_TRUE(gl()->render(inputs(), out, &error)) << error;
  EXPECT_NEAR(out.at(2, 2).r, 0.5f, 0.01f);  // remembered across frames, not shown otherwise
}

TEST(ShaderGL, TitleMaskIsPlacedInStripCoordinates) {
  REQUIRE_GL();
  std::string error;
  ASSERT_TRUE(gl()->load("void mainImage(out vec4 c, in vec2 p) {\n"
                         "  c = vec4(texelFetch(cfxTitleMask, ivec2(p), 0).r, 0.0, 0.0, 1.0);\n"
                         "}",
                         &error))
      << error;
  AlphaMask m;
  m.width = 2;
  m.height = 1;
  m.data = {255, 255};
  ShaderInputs in = inputs(8, 4);
  in.title_mask = &m;
  in.title_x = 3;
  in.title_y = 1;  // second row from the top
  in.title_generation = 42;
  Surface out;
  ASSERT_TRUE(gl()->render(in, out, &error)) << error;
  EXPECT_NEAR(out.at(3, 1).r, 1.0f, 0.01f);
  EXPECT_NEAR(out.at(4, 1).r, 1.0f, 0.01f);
  EXPECT_NEAR(out.at(5, 1).r, 0.0f, 0.01f);
  EXPECT_NEAR(out.at(3, 2).r, 0.0f, 0.01f);
}

TEST(ShaderGL, EngineFallsBackWhenTheShaderIsMissing) {
  REQUIRE_GL();
  EffectEngine engine;
  engine.set_shader_renderer(gl());
  EffectSettings s;
  s.shader = "does_not_exist";
  engine.configure(s);
  FrameContext ctx;
  ctx.width = 40;
  ctx.height = 10;
  const Surface& out = engine.render(ctx);
  EXPECT_EQ(out.width(), 40);  // built-in effect still renders
  EXPECT_NE(engine.shader_status().find("not found"), std::string::npos) << engine.shader_status();
  s.shader = "neon_spectrum";
  engine.configure(s);
  engine.render(ctx);
  EXPECT_EQ(engine.shader_status().rfind("running", 0), 0u) << engine.shader_status();
}

TEST(ShaderGL, SeveralRenderersCoexist) {
  // The overlay, the settings preview and the editor each own a renderer; creating
  // or destroying one must never break another's context.
  REQUIRE_GL();
  std::string error;
  auto first = make_shader_renderer(&error);
  ASSERT_TRUE(first) << error;
  ASSERT_TRUE(first->load("void mainImage(out vec4 c, in vec2 p) { c = vec4(0.0, 1.0, 0.0, 1.0); }", &error)) << error;
  {
    auto second = make_shader_renderer(&error);  // e.g. Settings opening its preview
    ASSERT_TRUE(second) << error;
    ASSERT_TRUE(second->load("void mainImage(out vec4 c, in vec2 p) { c = vec4(1.0); }", &error)) << error;
    Surface s;
    ASSERT_TRUE(second->render(inputs(), s, &error)) << error;
    Surface f;
    ASSERT_TRUE(first->render(inputs(), f, &error)) << "after creating another: " << error;
    EXPECT_NEAR(f.at(0, 0).g, 1.0f, 0.01f);
  }  // Settings closing its preview
  Surface f;
  ASSERT_TRUE(first->render(inputs(), f, &error)) << "after destroying another: " << error;
  ASSERT_TRUE(first->load("void mainImage(out vec4 c, in vec2 p) { c = vec4(0.0, 0.0, 1.0, 1.0); }", &error))
      << "reloading after destroying another: " << error;
  ASSERT_TRUE(first->render(inputs(), f, &error)) << error;
  EXPECT_NEAR(f.at(0, 0).b, 1.0f, 0.01f);
}

namespace {
/// Deterministic stand-in for FreeType: solid blocks, 7 px per character.
class BlockText final : public TextRenderer {
 public:
  AlphaMask render(std::string_view utf8, float pixel_size, bool) override {
    AlphaMask m;
    m.width = static_cast<int>(utf8.size()) * 7;
    m.height = std::max(4, static_cast<int>(pixel_size));
    m.data.assign(static_cast<size_t>(m.width) * m.height, 255);
    return m;
  }
};

/// Brightest red channel of a recreated title bar rendered with this shader source.
float brightest_with_shader(const std::string& source) {
  const auto file = std::filesystem::temp_directory_path() / "captionfx_titletext_test.glsl";
  std::ofstream(file) << source;
  EffectSettings s;
  s.shader = file.string();
  EffectEngine engine;
  engine.configure(s);
  engine.set_shader_renderer(gl());
  BlockText text;
  engine.set_text_renderer(&text);
  const TitleStyle style = default_title_style(24);  // white title text
  FrameContext ctx;
  ctx.width = 200;
  ctx.height = 24;
  ctx.title = "Title";
  ctx.title_style = &style;
  ctx.title_area = {0, 0, 200, 24};
  const Surface& out = engine.render(ctx);
  float brightest = 0.0f;
  for (const Rgba& p : out.pixels()) brightest = std::max(brightest, p.r);
  std::filesystem::remove(file);
  return brightest;
}
}  // namespace

TEST(ShaderGL, RecreatedBarDrawsTheTitleOnceForTitleTextEffects) {
  REQUIRE_GL();
  const std::string transparent = "void mainImage(out vec4 c, in vec2 p) { c = vec4(0.0); }\n";
  // Without @titletext CaptionFX draws the (white) WM-style title...
  EXPECT_GT(brightest_with_shader(transparent), 0.9f);
  // ...with it, the effect draws the title itself, so CaptionFX must not add a second one.
  EXPECT_LT(brightest_with_shader("// @titletext\n" + transparent), 0.5f);
}
