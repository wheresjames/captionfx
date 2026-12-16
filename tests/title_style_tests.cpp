#include <captionfx/engine.hpp>
#include <captionfx/geometry.hpp>
#include <captionfx/text.hpp>
#include <captionfx/title_style.hpp>

#include <gtest/gtest.h>

using namespace captionfx;

namespace {

/// Fixed-advance fake font: every code point is 7 px wide, line height = size.
class FakeText final : public TextRenderer {
 public:
  AlphaMask render(std::string_view utf8, float size, bool) override {
    int cps = 0;
    for (unsigned char c : utf8) cps += (c & 0xC0) != 0x80;
    AlphaMask m;
    m.width = cps * 7;
    m.height = static_cast<int>(size);
    m.data.assign(static_cast<size_t>(m.width) * m.height, 255);
    return m;
  }
  void set_family(std::string_view f) override { family = std::string(f); }
  std::string family;
};

}  // namespace

TEST(TitleStyle, ParsesPangoFonts) {
  auto f = parse_pango_font("Sans Bold 9");
  EXPECT_EQ(f.family, "Sans");
  EXPECT_TRUE(f.bold);
  EXPECT_FLOAT_EQ(f.size_pt, 9.0f);
  f = parse_pango_font("DejaVu Sans Mono Italic 10.5");
  EXPECT_EQ(f.family, "DejaVu Sans Mono");
  EXPECT_FALSE(f.bold);
  EXPECT_FLOAT_EQ(f.size_pt, 10.5f);
  f = parse_pango_font("Cantarell");
  EXPECT_EQ(f.family, "Cantarell");
}

TEST(TitleStyle, ReadsXfconfAndThemerc) {
  const char* xml = R"(<channel name="xfwm4" version="1.0">
    <property name="general" type="empty">
      <property name="title_font" type="string" value="Sans Bold 9"/>
      <property name="title_alignment" type="string" value="left"/>
    </property></channel>)";
  EXPECT_EQ(xfconf_value(xml, "title_font"), "Sans Bold 9");
  EXPECT_EQ(xfconf_value(xml, "title_alignment"), "left");
  EXPECT_FALSE(xfconf_value(xml, "theme"));
  const char* rc = "# comment\nactive_text_color=#fff\ntitle_horizontal_offset = 3\n";
  EXPECT_EQ(themerc_value(rc, "active_text_color"), "#fff");
  EXPECT_EQ(themerc_value(rc, "title_horizontal_offset"), "3");
  ASSERT_TRUE(parse_hex_color("#fff"));
  EXPECT_EQ(*parse_hex_color("#fff"), (Rgb{1, 1, 1}));
}

TEST(TitleStyle, RecreatedStripIsTheWmTitleArea) {
  WindowFacts f;  // xfwm4-like frame: 6 px corners, title child, buttons
  f.client = {20, 749, 1837, 618};
  f.frame = {5, 5, 31, 5};
  f.wm_title = Rect{21, 718, 1835, 31};
  f.buttons = {{1836, 724, 20, 20}, {21, 726, 26, 16}};
  OverlayPolicy p;
  auto r = compute_title_strip(f, p, 1.0f);
  ASSERT_TRUE(r);
  EXPECT_EQ(*r, (Rect{21, 718, 1835, 31}));  // no button margins: holes handle them
  p.recreate_title_bar = false;
  r = compute_title_strip(f, p, 1.0f);
  ASSERT_TRUE(r);
  EXPECT_EQ(r->x, 15 + 32);  // classic overlay: margins as before
}

TEST(TitleStyle, EngineRecreatesTitleBar) {
  FakeText text;
  EffectEngine engine;
  engine.set_text_renderer(&text);
  TitleStyle style;
  style.font_family = "Sans";
  style.size_px = 12;
  style.color = {1, 1, 1};
  const Rect holes[] = {{0, 0, 20, 30}, {280, 5, 20, 20}};
  FrameContext ctx;
  ctx.width = 300;
  ctx.height = 30;
  ctx.title = "Hello";
  ctx.title_style = &style;
  ctx.title_area = {24, 0, 252, 30};
  ctx.holes = holes;
  ctx.title_halo = false;
  const Surface& out = engine.render(ctx);
  EXPECT_EQ(text.family, "Sans");
  EXPECT_EQ(out.at(5, 5).a, 0.0f);     // button hole
  EXPECT_EQ(out.at(290, 10).a, 0.0f);  // button hole
  EXPECT_EQ(out.at(100, 2).a, 1.0f);   // opaque backdrop hides the native title
  // "Hello" = 35 px, centred in the title area: x = 24 + (252 - 35) / 2 = 132.
  EXPECT_FLOAT_EQ(out.at(132, 15).r, 1.0f);
  EXPECT_FLOAT_EQ(out.at(166, 15).r, 1.0f);
  EXPECT_LT(out.at(131, 15).r, 1.0f);
}

TEST(TitleStyle, LongTitlesAreEllipsized) {
  FakeText text;
  EffectEngine engine;
  engine.set_text_renderer(&text);
  TitleStyle style;
  style.size_px = 10;
  style.align = TitleAlign::Left;
  FrameContext ctx;
  ctx.width = 100;
  ctx.height = 20;
  ctx.title = "A very long window title";
  ctx.title_style = &style;
  ctx.title_area = {0, 0, 50, 20};  // room for 7 glyphs
  ctx.title_halo = false;
  ctx.effect_opacity = 0.0f;  // backdrop only, so text pixels are easy to find
  const Surface& out = engine.render(ctx);
  int last_lit = -1;
  for (int x = 0; x < 100; ++x)
    if (out.at(x, 10).r > 0.9f) last_lit = x;
  EXPECT_EQ(last_lit, 48);  // "A very" + "…" = 7 glyphs = 49 px wide
}

namespace {
/// Renders a 300x30 recreated bar with an icon hole at 0..20 and a button group at 250..300.
Surface render_edges(ButtonEdge edge, int fade_px = 20) {
  static FakeText text;
  EffectEngine engine;
  engine.set_text_renderer(&text);
  static TitleStyle style;
  static const Rect holes[] = {{2, 5, 16, 16}, {250, 5, 20, 20}, {276, 5, 20, 20}};
  FrameContext ctx;
  ctx.width = 300;
  ctx.height = 30;
  ctx.title = "Hi";
  ctx.title_style = &style;
  ctx.title_area = {24, 0, 222, 30};
  ctx.holes = holes;
  ctx.title_halo = false;
  ctx.button_edge = edge;
  ctx.button_fade_px = fade_px;
  return engine.render(ctx);
}
}  // namespace

TEST(ButtonEdge, ParsesAndPrints) {
  for (auto e : {ButtonEdge::Holes, ButtonEdge::Stop, ButtonEdge::FadeUnder, ButtonEdge::FadeBefore})
    EXPECT_EQ(button_edge_from_string(to_string(e)), e);
  EXPECT_EQ(button_edge_from_string("nonsense"), ButtonEdge::FadeBefore);
  EXPECT_EQ(OverlayPolicy{}.button_edge, ButtonEdge::FadeBefore);  // the default
}

TEST(ButtonEdge, HolesKeepEverythingElseOpaque) {
  const Surface s = render_edges(ButtonEdge::Holes);
  EXPECT_EQ(s.at(1, 2).a, 1.0f);    // beside the icon
  EXPECT_EQ(s.at(272, 2).a, 1.0f);  // between buttons
  EXPECT_EQ(s.at(10, 10).a, 0.0f);  // in the icon hole
}

TEST(ButtonEdge, StopEndsShortOfTheGroups) {
  const Surface s = render_edges(ButtonEdge::Stop);
  EXPECT_EQ(s.at(1, 2).a, 0.0f);
  EXPECT_EQ(s.at(20, 2).a, 0.0f);    // inside the gap after the icon
  EXPECT_EQ(s.at(30, 2).a, 1.0f);
  EXPECT_EQ(s.at(240, 2).a, 1.0f);
  EXPECT_EQ(s.at(247, 2).a, 0.0f);   // inside the gap before the buttons
  EXPECT_EQ(s.at(298, 2).a, 0.0f);
}

TEST(ButtonEdge, FadeUnderRampsAcrossTheGroups) {
  const Surface s = render_edges(ButtonEdge::FadeUnder);
  EXPECT_EQ(s.at(0, 2).a, 0.0f);              // outer half of the icon group: gone
  EXPECT_LT(s.at(240, 2).a, 1.0f);            // already fading before the buttons
  EXPECT_GT(s.at(240, 2).a, s.at(260, 2).a);  // and keeps fading under them
  EXPECT_GT(s.at(260, 2).a, 0.0f);            // still faintly visible near the inner edge
  EXPECT_EQ(s.at(290, 2).a, 0.0f);            // outer half of the button group: gone
  EXPECT_EQ(s.at(150, 2).a, 1.0f);            // middle untouched
  EXPECT_EQ(s.at(255, 10).a, 0.0f);           // buttons are still holes
}

TEST(ButtonEdge, FadeBeforeFinishesAtTheGroups) {
  const Surface s = render_edges(ButtonEdge::FadeBefore, 20);
  EXPECT_EQ(s.at(10, 2).a, 0.0f);              // nothing over the icon area
  EXPECT_LT(s.at(30, 2).a, s.at(40, 2).a);     // ramping in after the icon
  EXPECT_EQ(s.at(100, 2).a, 1.0f);
  EXPECT_LT(s.at(240, 2).a, s.at(225, 2).a);   // ramping out before the buttons
  EXPECT_EQ(s.at(262, 2).a, 0.0f);             // nothing between the buttons
}

TEST(ButtonEdge, TitleIsNeverFaded) {
  // Long title running into the fade zone keeps full-strength text pixels.
  FakeText text;
  EffectEngine engine;
  engine.set_text_renderer(&text);
  TitleStyle style;
  style.align = TitleAlign::Left;
  FrameContext ctx;
  ctx.width = 120;
  ctx.height = 20;
  ctx.title = "Hello";
  ctx.title_style = &style;
  ctx.title_area = {0, 0, 120, 20};
  ctx.title_halo = false;
  ctx.button_edge = ButtonEdge::FadeBefore;
  ctx.button_fade_px = 60;  // plain ends: x < 60 fades, but the text sits at x 0..34
  const Surface& s = engine.render(ctx);
  EXPECT_FLOAT_EQ(s.at(10, 10).a, 1.0f);
}

TEST(ButtonEdge, PlainOverlayFadesStripEnds) {
  EffectEngine engine;
  EffectSettings settings;
  engine.configure(settings);
  FrameContext ctx;
  ctx.width = 200;
  ctx.height = 10;
  ctx.button_edge = ButtonEdge::FadeUnder;
  ctx.button_fade_px = 40;
  const Surface& s = engine.render(ctx);
  EXPECT_LT(s.at(0, 5).a, 0.05f);
  EXPECT_LT(s.at(199, 5).a, 0.05f);
  EXPECT_GE(s.at(100, 5).a, kBackdropStrength - 1e-5f);
}

TEST(TitleStyle, BarRowsIgnoreTheTitleText) {
  // 10x2 capture: a grey row and a blue row, each crossed by 4 white "text" pixels.
  const Rgb grey{0.2f, 0.2f, 0.2f}, blue{0.1f, 0.2f, 0.6f}, white{1, 1, 1};
  std::vector<Rgb> px;
  for (int y = 0; y < 2; ++y)
    for (int x = 0; x < 10; ++x) px.push_back(x >= 3 && x < 7 ? white : (y == 0 ? grey : blue));
  const auto rows = title_bar_rows(px, 10, 2);
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0], grey);
  EXPECT_EQ(rows[1], blue);
  EXPECT_TRUE(title_bar_rows(px, 10, 3).empty());  // too few pixels
  EXPECT_TRUE(title_bar_rows({}, 0, 0).empty());
}

// ---- single-surface title bars (Mutter, KWin) ------------------------------------------

TEST(FrameDecor, GtkButtonLayout) {
  const ButtonLayout l = parse_gtk_button_layout("'appmenu:minimize,maximize,close'");
  EXPECT_EQ(l.left, std::vector<std::string>{"appmenu"});
  EXPECT_EQ(l.right, (std::vector<std::string>{"minimize", "maximize", "close"}));
  const ButtonLayout left = parse_gtk_button_layout("close,minimize:");
  EXPECT_EQ(left.left, (std::vector<std::string>{"close", "minimize"}));
  EXPECT_TRUE(left.right.empty());
  EXPECT_TRUE(parse_gtk_button_layout(":").left.empty());
}

TEST(FrameDecor, KwinButtonLayout) {
  const ButtonLayout l = parse_kwin_button_layout("MS", "HIA_X?");
  EXPECT_EQ(l.left, (std::vector<std::string>{"menu", "all-desktops"}));
  EXPECT_EQ(l.right, (std::vector<std::string>{"help", "minimize", "maximize", "spacer", "close"}));
}

TEST(FrameDecor, IniValue) {
  const std::string ini =
      "[General]\nfont=Noto Sans,10,-1,5,50,0,0,0,0,0\n\n[WM]\nactiveFont=Hack,11,-1,5,75,0,0,0,0,0\n"
      "activeForeground=252,252,252\n[Tiling][abc]\npadding=4\n[org.kde.kdecoration2]\nButtonsOnLeft[$e]=M\n";
  EXPECT_EQ(ini_value(ini, "WM", "activeFont"), "Hack,11,-1,5,75,0,0,0,0,0");
  EXPECT_EQ(ini_value(ini, "General", "font"), "Noto Sans,10,-1,5,50,0,0,0,0,0");
  EXPECT_EQ(ini_value(ini, "Tiling][abc", "padding"), "4");
  EXPECT_EQ(ini_value(ini, "org.kde.kdecoration2", "ButtonsOnLeft"), "M");
  EXPECT_FALSE(ini_value(ini, "WM", "font"));
  EXPECT_FALSE(ini_value(ini, "Missing", "font"));
}

TEST(FrameDecor, QtFont) {
  const FontDescription qt5 = parse_qt_font("Noto Sans,10,-1,5,50,0,0,0,0,0");
  EXPECT_EQ(qt5.family, "Noto Sans");
  EXPECT_FLOAT_EQ(qt5.size_pt, 10.0f);
  EXPECT_FALSE(qt5.bold);
  EXPECT_TRUE(parse_qt_font("Noto Sans,10,-1,5,75,0,0,0,0,0").bold);
  EXPECT_TRUE(parse_qt_font("Inter,11,-1,5,700,0,0,0,0,0,0,0,0,0,0,1").bold);   // Qt 6
  EXPECT_FALSE(parse_qt_font("Inter,11,-1,5,400,0,0,0,0,0,0,0,0,0,0,1").bold);
  EXPECT_FLOAT_EQ(parse_qt_font("Hack,-1,16,5,50,0,0,0,0,0").size_pt, 12.0f);  // 16 px at 96 dpi
}

namespace {
// An XSETTINGS blob as a settings manager writes it (little endian).
std::vector<unsigned char> xsettings_blob() {
  std::vector<unsigned char> b = {0, 0, 0, 0, 7, 0, 0, 0, 3, 0, 0, 0};
  auto u16 = [&](unsigned v) { b.push_back(v & 0xff); b.push_back((v >> 8) & 0xff); };
  auto u32 = [&](unsigned v) { for (int i = 0; i < 4; ++i) b.push_back((v >> (8 * i)) & 0xff); };
  auto name = [&](unsigned char type, const std::string& n) {
    b.push_back(type); b.push_back(0); u16(static_cast<unsigned>(n.size()));
    b.insert(b.end(), n.begin(), n.end());
    while (b.size() % 4) b.push_back(0);
    u32(0);  // serial
  };
  name(0, "Gtk/CursorThemeSize"); u32(24);
  name(2, "Gtk/Color"); u32(0); u32(0);
  name(1, "Gtk/DecorationLayout");
  const std::string v = "close,minimize:";
  u32(static_cast<unsigned>(v.size()));
  b.insert(b.end(), v.begin(), v.end());
  while (b.size() % 4) b.push_back(0);
  return b;
}
}  // namespace

TEST(FrameDecor, XsettingsString) {
  const auto blob = xsettings_blob();
  EXPECT_EQ(xsettings_string(blob, "Gtk/DecorationLayout"), "close,minimize:");
  EXPECT_FALSE(xsettings_string(blob, "Gtk/CursorThemeSize"));  // an integer
  EXPECT_FALSE(xsettings_string(blob, "Gtk/FontName"));
  EXPECT_FALSE(xsettings_string(std::span(blob).first(30), "Gtk/DecorationLayout"));  // truncated
}

TEST(FrameDecor, MutterDefaults) {
  const FrameDecor d = mutter_frame_decor("", "", 1.0f);
  EXPECT_TRUE(d.layout.left.empty());  // "menu" draws nothing on GTK 4 frames
  EXPECT_EQ(d.layout.right, (std::vector<std::string>{"minimize", "maximize", "close"}));
  EXPECT_EQ(d.style.font_family, "Sans");
  EXPECT_TRUE(d.style.bold);
  EXPECT_NEAR(d.style.size_px, 13.33f, 0.01f);
  const FrameDecor u = mutter_frame_decor(":minimize,maximize,close", "Ubuntu Sans 11", 2.0f);
  EXPECT_EQ(u.style.font_family, "Ubuntu Sans");
  EXPECT_NEAR(u.style.size_px, 29.33f, 0.01f);
}

TEST(FrameDecor, KwinDefaultsAndSettings) {
  const FrameDecor d = kwin_frame_decor("", "", "", 1.0f, 1);
  EXPECT_EQ(d.layout.left, std::vector<std::string>{"menu"});  // no "on all desktops" with one desktop
  EXPECT_EQ(d.layout.right, (std::vector<std::string>{"minimize", "maximize", "close"}));
  EXPECT_EQ(d.style.font_family, "Noto Sans");
  EXPECT_FALSE(d.style.bold);
  EXPECT_EQ(d.style.align, TitleAlign::Center);
  // Breeze Light's header colours when nothing says otherwise.
  ASSERT_TRUE(d.bar_color);
  EXPECT_NEAR(d.bar_color->r, 222 / 255.0f, 1e-6f);
  EXPECT_NEAR(d.style.color.r, 35 / 255.0f, 1e-6f);
  EXPECT_FALSE(d.text_color_from_bar);
  const FrameDecor s = kwin_frame_decor("[org.kde.kdecoration2]\nButtonsOnLeft=XIA\nButtonsOnRight=\n",
                                        "[WM]\nactiveFont=Hack,12,-1,5,75,0,0,0,0,0\nactiveForeground=252,252,252\n",
                                        "[Windeco]\nTitleAlignment=AlignLeft\n", 1.0f, 4);
  EXPECT_EQ(s.layout.left, (std::vector<std::string>{"close", "minimize", "maximize"}));
  EXPECT_TRUE(s.layout.right.empty());
  EXPECT_EQ(s.style.font_family, "Hack");
  EXPECT_TRUE(s.style.bold);
  EXPECT_EQ(s.style.align, TitleAlign::Left);
  EXPECT_FALSE(s.text_color_from_bar);
  EXPECT_NEAR(s.style.color.r, 252 / 255.0f, 1e-6f);
}

TEST(FrameDecor, ButtonRects) {
  FrameDecor d;
  d.layout = {{"menu"}, {"minimize", "spacer", "close"}};
  d.button_pitch = 1.0f;
  d.edge_margin = 0.25f;
  const Rect title{100, 50, 400, 40};
  const auto r = frame_button_rects(title, d);
  ASSERT_EQ(r.size(), 3u);
  EXPECT_EQ(r[0], (Rect{110, 50, 40, 40}));  // left: margin 10
  EXPECT_EQ(r[1], (Rect{450, 50, 40, 40}));  // right, outermost first: 500 - 10 - 40
  EXPECT_EQ(r[2], (Rect{398, 50, 40, 40}));  // after a spacer of 12
  EXPECT_TRUE(frame_button_rects({0, 0, 100, 0}, d).empty());
}

TEST(FrameDecor, ContrastText) {
  const std::vector<Rgb> light(10, Rgb{0.92f, 0.92f, 0.92f});
  const std::vector<Rgb> dark(10, Rgb{0.15f, 0.15f, 0.16f});
  EXPECT_LT(contrast_text_color(light).r, 0.5f);
  EXPECT_GT(contrast_text_color(dark).r, 0.5f);
  EXPECT_GT(contrast_text_color({}).r, 0.5f);
}

TEST(FrameDecor, KwinTitleBarColours) {
  // The header colours win over [WM] (as in KWin's decoration palette).
  const std::string plasma6 =
      "[Colors:Header]\nBackgroundNormal=222,224,226\nForegroundNormal=35,38,41\n"
      "[Colors:Header][Inactive]\nBackgroundNormal=239,240,241\n"
      "[WM]\nactiveBackground=227,229,231\nactiveForeground=10,10,10\n";
  FrameDecor d = kwin_frame_decor("", plasma6, "", 1.0f, 1);
  EXPECT_NEAR(d.bar_color->g, 224 / 255.0f, 1e-6f);
  EXPECT_NEAR(d.style.color.r, 35 / 255.0f, 1e-6f);
  // A scheme without header colours: [WM].
  d = kwin_frame_decor("", "[WM]\nactiveBackground=49,54,59\nactiveForeground=252,252,252\n", "", 1.0f, 1);
  EXPECT_NEAR(d.bar_color->r, 49 / 255.0f, 1e-6f);
  EXPECT_NEAR(d.style.color.r, 252 / 255.0f, 1e-6f);
  // kdeglobals without colours: the scheme file it names.
  d = kwin_frame_decor("", "[General]\nColorScheme=BreezeDark\n", "", 1.0f, 1,
                       "[Colors:Header]\nBackgroundNormal=41,44,48\nForegroundNormal=252,252,252\n");
  EXPECT_NEAR(d.bar_color->b, 48 / 255.0f, 1e-6f);
  EXPECT_NEAR(d.style.color.g, 252 / 255.0f, 1e-6f);
  // Malformed values are skipped.
  EXPECT_FALSE(kde_color("[WM]\nactiveBackground=1,2\n", "WM", "activeBackground"));
  EXPECT_FALSE(kde_color("[WM]\nactiveBackground=300,0,0\n", "WM", "activeBackground"));
  EXPECT_TRUE(kde_color("[WM]\nactiveBackground=1,2,3,255\n", "WM", "activeBackground"));
}

TEST(FrameDecor, AdwaitaTitleBarColourAndCorners) {
  // As measured: white from GNOME 48, #dddad6 on 46.
  EXPECT_FLOAT_EQ(adwaita_titlebar_color("default").r, 1.0f);
  EXPECT_FLOAT_EQ(adwaita_titlebar_color("prefer-light", 51).g, 1.0f);
  EXPECT_NEAR(adwaita_titlebar_color("default", 46).r, 221 / 255.0f, 1e-6f);
  EXPECT_NEAR(adwaita_titlebar_color("prefer-dark", 51).b, 48 / 255.0f, 1e-6f);
  EXPECT_FLOAT_EQ(mutter_corner_radius(46), 12.0f);
  EXPECT_FLOAT_EQ(mutter_corner_radius(51), 16.0f);
  EXPECT_FLOAT_EQ(mutter_corner_radius(0), 16.0f);
  EXPECT_FLOAT_EQ(kwin_frame_decor("", "", "", 1.0f, 1).corner_radius, 5.0f);
  EXPECT_FLOAT_EQ(kwin_frame_decor("", "", "", 1.0f, 1, {}, 603).corner_radius, 10.0f);
  EXPECT_FLOAT_EQ(kwin_frame_decor("", "", "", 1.0f, 1, {}, 608).corner_radius, 5.0f);
  EXPECT_FLOAT_EQ(breeze_corner_radius(527), 5.0f);
}

TEST(TitleStyle, ParsesMajorMinorVersions) {
  EXPECT_EQ(parse_major_minor("kwin 6.3.6\n"), 603);
  EXPECT_EQ(parse_major_minor("plasmashell 5.27.11"), 527);
  EXPECT_EQ(parse_major_minor("kwin 6"), 600);
  EXPECT_EQ(parse_major_minor("kwin"), 0);
  EXPECT_EQ(parse_major_minor(""), 0);
}
