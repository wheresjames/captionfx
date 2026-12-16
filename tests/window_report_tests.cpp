// The KWin script's report (KDE Plasma on Wayland).

#include <captionfx/window_report.hpp>

#include <gtest/gtest.h>

using namespace captionfx;

namespace {
const char* kReport =
    "id\t{6a2c1f00-0000-4000-8000-000000000001}\n"
    "caption\tTB xterm\n"
    "app\txterm\n"
    "frame\t120,140,900,452.5\n"
    "client\t120,174,900,418\n"
    "fullscreen\t0\n"
    "minimized\tfalse\n"
    "normal\t1\n"
    "decorated\t1\n"
    "output\tX11-1\n"
    "output_geometry\t0,0,1920,1080\n"
    "scale\t1\n"
    "desktops\t2\n"
    "future_key\twhatever\n";
}  // namespace

TEST(WindowReport, Parses) {
  const auto w = parse_window_report(kReport);
  ASSERT_TRUE(w);
  EXPECT_EQ(w->id, "{6a2c1f00-0000-4000-8000-000000000001}");
  EXPECT_EQ(w->caption, "TB xterm");
  EXPECT_EQ(w->app, "xterm");
  EXPECT_EQ(w->frame, (Rect{120, 140, 900, 453}));  // fractional sizes round
  EXPECT_EQ(w->client, (Rect{120, 174, 900, 418}));
  EXPECT_FALSE(w->fullscreen);
  EXPECT_FALSE(w->minimized);
  EXPECT_TRUE(w->normal);
  EXPECT_TRUE(w->decorated);
  EXPECT_EQ(w->output, "X11-1");
  EXPECT_EQ(w->output_geometry, (Rect{0, 0, 1920, 1080}));
  EXPECT_FLOAT_EQ(w->scale, 1.0f);
  EXPECT_EQ(w->desktops, 2);
}

TEST(WindowReport, EmptyMeansNoWindow) {
  EXPECT_FALSE(parse_window_report(""));
  EXPECT_FALSE(parse_window_report("caption\tno id\n"));
}

TEST(WindowReport, Unescapes) {
  const auto w = parse_window_report("id\tx\ncaption\ta\\tb\\nc\\\\d\n");
  ASSERT_TRUE(w);
  EXPECT_EQ(w->caption, "a\tb\nc\\d");
}

TEST(WindowReport, IdIsStableAndJsonSafe) {
  const auto a = report_window_id("{6a2c1f00-0000-4000-8000-000000000001}");
  EXPECT_EQ(a, report_window_id("{6a2c1f00-0000-4000-8000-000000000001}"));
  EXPECT_NE(a, report_window_id("{6a2c1f00-0000-4000-8000-000000000002}"));
  EXPECT_LT(a, std::uint64_t{1} << 53);
  EXPECT_EQ(report_window_id(""), 14695981039346656037ull & ((std::uint64_t{1} << 53) - 1));
}

TEST(WindowReport, FactsInDevicePixels) {
  auto w = *parse_window_report(kReport);
  WindowFacts f = report_window_facts(w);
  EXPECT_EQ(f.client, (Rect{120, 174, 900, 418}));
  EXPECT_EQ(f.frame.top, 34);
  EXPECT_EQ(f.frame.left, 0);
  EXPECT_EQ(f.frame.bottom, 1);
  EXPECT_EQ(f.app_id, "xterm");

  w.scale = 1.5f;
  f = report_window_facts(w);
  EXPECT_EQ(f.client, (Rect{180, 261, 1350, 627}));
  EXPECT_EQ(f.frame.top, 51);

  w.decorated = false;  // app-drawn title bar: no frame extents
  EXPECT_EQ(report_window_facts(w).frame.top, 0);
  w.minimized = true;
  EXPECT_TRUE(report_window_facts(w).hidden);
}

TEST(Geometry, TitleHolesAndArea) {
  const Rect strip{100, 50, 400, 30};
  std::vector<Rect> holes;
  const Rect area = title_holes_and_area(strip, std::vector<Rect>{{104, 50, 26, 30}, {440, 50, 26, 30}, {470, 50, 26, 30}},
                                         4, holes);
  ASSERT_EQ(holes.size(), 3u);
  EXPECT_EQ(holes[0], (Rect{4, 0, 26, 30}));
  EXPECT_EQ(area, (Rect{34, 0, 302, 30}));  // after the left hole + 4, before the right group - 4
  EXPECT_EQ(title_holes_and_area(strip, {}, 4, holes), (Rect{0, 0, 400, 30}));
  EXPECT_TRUE(holes.empty());
}

TEST(WindowReport, GnomeTitleBarSettings) {
  const auto w = parse_window_report(
      "id\t3821102605\nbutton_layout\tappmenu:minimize,close\ntitlebar_font\tAdwaita Sans Bold 11\n"
      "color_scheme\tprefer-dark\n");
  ASSERT_TRUE(w);
  EXPECT_EQ(w->button_layout, "appmenu:minimize,close");
  EXPECT_EQ(w->titlebar_font, "Adwaita Sans Bold 11");
  EXPECT_EQ(w->color_scheme, "prefer-dark");
}

TEST(WindowReport, MaximizedAndShellVersion) {
  auto w = *parse_window_report("id\t1\nframe\t0,0,800,600\noutput_geometry\t0,0,1920,1080\nshell_version\t51\n");
  EXPECT_EQ(w.shell_version, 51);
  EXPECT_FALSE(report_window_maximized(w));
  EXPECT_FALSE(report_window_facts(w).maximized);
  w.maximized = true;  // reported (GNOME)
  EXPECT_TRUE(report_window_facts(w).maximized);
  w.maximized = false;
  w.frame = {0, 0, 1920, 1050};  // as wide as the output (KWin cannot tell)
  EXPECT_TRUE(report_window_maximized(w));
}
