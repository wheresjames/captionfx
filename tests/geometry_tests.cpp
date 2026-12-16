#include <captionfx/geometry.hpp>

#include <gtest/gtest.h>

using namespace captionfx;

namespace {
OverlayPolicy no_margins() {
  OverlayPolicy p;
  p.avoid_buttons = false;
  p.decorate_csd = true;
  return p;
}
}  // namespace

TEST(Geometry, ServerSideTitleBarUsesFrameExtents) {
  WindowFacts f;
  f.client = {100, 130, 800, 600};
  f.frame = {4, 4, 30, 4};
  const auto r = compute_title_strip(f, no_margins(), 1.0f);
  ASSERT_TRUE(r);
  EXPECT_EQ(*r, (Rect{96, 100, 808, 30}));
}

TEST(Geometry, ClientSideDecorationUsesTopRows) {
  WindowFacts f;
  f.client = {1053, 132, 1385, 1077};  // e.g. VS Code: no frame extents
  OverlayPolicy p = no_margins();
  p.csd_height = 35;
  const auto r = compute_title_strip(f, p, 1.0f);
  ASSERT_TRUE(r);
  EXPECT_EQ(*r, (Rect{1053, 132, 1385, 35}));
}

TEST(Geometry, GtkShadowIsExcluded) {
  WindowFacts f;
  f.client = {0, 0, 840, 640};
  f.csd_shadow = {20, 20, 15, 25};
  const auto r = compute_title_strip(f, no_margins(), 2.0f);
  ASSERT_TRUE(r);
  EXPECT_EQ(*r, (Rect{20, 15, 800, 72}));  // csd_height 36 at scale 2
}

TEST(Geometry, ButtonMarginsShrinkStrip) {
  WindowFacts f;
  f.client = {0, 30, 1000, 500};
  f.frame = {0, 0, 30, 0};
  OverlayPolicy p;
  p.button_margin_left = 10;
  p.button_margin_right = 90;
  const auto r = compute_title_strip(f, p, 1.0f);
  ASSERT_TRUE(r);
  EXPECT_EQ(*r, (Rect{10, 0, 900, 30}));
}

TEST(Geometry, HiddenFullscreenAndExcludedWindowsGetNothing) {
  WindowFacts f;
  f.client = {0, 0, 500, 500};
  f.app_id = "Xfdesktop";
  EXPECT_FALSE(compute_title_strip(f, no_margins(), 1.0f));  // excluded, case-insensitive
  f.app_id = "Mousepad";
  EXPECT_TRUE(compute_title_strip(f, no_margins(), 1.0f));
  f.fullscreen = true;
  EXPECT_FALSE(compute_title_strip(f, no_margins(), 1.0f));
  f.fullscreen = false;
  f.hidden = true;
  EXPECT_FALSE(compute_title_strip(f, no_margins(), 1.0f));
}

TEST(Geometry, PerAppOverrides) {
  WindowFacts f;
  f.client = {0, 30, 1000, 500};
  f.frame = {0, 0, 30, 0};
  f.app_id = "firefox";
  OverlayPolicy p = no_margins();
  p.app_heights["Firefox"] = 44;
  auto r = compute_title_strip(f, p, 1.0f);
  ASSERT_TRUE(r);
  EXPECT_EQ(r->h, 44);
  EXPECT_EQ(r->y, 30);  // override measures from the client top
  p.app_heights["Firefox"] = 0;
  EXPECT_FALSE(compute_title_strip(f, p, 1.0f));
}

TEST(Geometry, AppDrawnTitleBarsAreSkippedByDefault) {
  // Chromium: no WM frame, GTK shadow extents, tabs in the top strip.
  WindowFacts f;
  f.client = {0, 0, 1200, 800};
  f.csd_shadow = {4, 4, 0, 4};
  f.app_id = "Chromium";
  OverlayPolicy p;  // defaults: decorate_csd off
  EXPECT_FALSE(compute_title_strip(f, p, 1.0f));
  p.app_heights["chromium"] = 40;  // explicit opt-in still works
  const auto r = compute_title_strip(f, p, 1.0f);
  ASSERT_TRUE(r);
  EXPECT_EQ(r->h, 40);
  // Windows with a WM title bar are unaffected.
  WindowFacts ssd;
  ssd.client = {0, 30, 1000, 500};
  ssd.frame = {0, 0, 30, 0};
  EXPECT_TRUE(compute_title_strip(ssd, OverlayPolicy{}, 1.0f));
}

TEST(Geometry, TinyWindowsGetNothing) {
  WindowFacts f;
  f.client = {0, 0, 100, 100};
  OverlayPolicy p;
  p.button_margin_left = 50;
  p.button_margin_right = 50;
  EXPECT_FALSE(compute_title_strip(f, p, 1.0f));
}

TEST(Geometry, RoundedCornerCoverage) {
  EXPECT_FLOAT_EQ(rounded_corner_coverage(0, 0, 0.0f), 1.0f);  // square
  EXPECT_FLOAT_EQ(rounded_corner_coverage(0, 0, 16.0f), 0.0f);  // the corner pixel is outside
  EXPECT_FLOAT_EQ(rounded_corner_coverage(15, 15, 16.0f), 1.0f);  // inside the arc
  EXPECT_FLOAT_EQ(rounded_corner_coverage(16, 0, 16.0f), 1.0f);   // past the corner square
  const float edge = rounded_corner_coverage(5, 0, 8.0f);         // on the arc: partly covered
  EXPECT_GT(edge, 0.0f);
  EXPECT_LT(edge, 1.0f);
  // Symmetric about the diagonal.
  EXPECT_FLOAT_EQ(rounded_corner_coverage(2, 5, 8.0f), rounded_corner_coverage(5, 2, 8.0f));
}

TEST(Geometry, TitleCornerRadius) {
  OverlayPolicy p;
  EXPECT_EQ(title_corner_radius(p, 16.0f, 1.0f, false), 16);   // the WM's
  EXPECT_EQ(title_corner_radius(p, 16.0f, 1.5f, false), 24);   // device px
  EXPECT_EQ(title_corner_radius(p, 16.0f, 1.0f, true), 0);     // maximized: square
  p.corner_radius = 4;
  EXPECT_EQ(title_corner_radius(p, 16.0f, 2.0f, false), 8);    // the user's setting wins
  p.corner_radius = 0;
  EXPECT_EQ(title_corner_radius(p, 16.0f, 1.0f, false), 0);
}

TEST(WidgetGeometry, DockedSpansTheWorkArea) {
  WidgetSettings w;
  w.height = 40;
  const Rect area{0, 30, 1920, 1050};  // below a 30 px top panel
  w.dock = WidgetDock::Top;
  EXPECT_EQ(widget_rect(w, area), (Rect{0, 30, 1920, 40}));
  w.dock = WidgetDock::Bottom;
  EXPECT_EQ(widget_rect(w, area), (Rect{0, 1040, 1920, 40}));
}

TEST(WidgetGeometry, FloatingIsKeptOnTheScreen) {
  WidgetSettings w;
  w.width = 300;
  w.height = 50;
  const Rect area{1920, 0, 1280, 1024};  // a second screen
  // Not placed yet: centred near the top.
  EXPECT_EQ(widget_rect(w, area), (Rect{1920 + 490, 102, 300, 50}));
  w.x = 2000;
  w.y = 500;
  EXPECT_EQ(widget_rect(w, area), (Rect{2000, 500, 300, 50}));
  w.x = 3100;  // past the right edge
  w.y = 5000;
  EXPECT_EQ(widget_rect(w, area), (Rect{1920 + 1280 - 300, 1024 - 50, 300, 50}));
  w.width = 5000;  // wider than the screen
  EXPECT_EQ(widget_rect(w, area).w, 1280);
  EXPECT_EQ(widget_rect(w, area).x, 1920);
}

TEST(WidgetGeometry, Struts) {
  EXPECT_EQ(widget_strut(WidgetDock::None, {0, 0, 100, 40}, 1080), StrutPartial{});
  const StrutPartial top = widget_strut(WidgetDock::Top, {0, 30, 1920, 40}, 1080);
  EXPECT_EQ(top[2], 70);
  EXPECT_EQ(top[8], 0);
  EXPECT_EQ(top[9], 1919);
  const StrutPartial bottom = widget_strut(WidgetDock::Bottom, {1920, 1040, 1280, 40}, 1080);
  EXPECT_EQ(bottom[3], 40);
  EXPECT_EQ(bottom[10], 1920);
  EXPECT_EQ(bottom[11], 3199);
}

TEST(WidgetGeometry, WorkAreaFromOtherStruts) {
  // Two screens side by side on a 3200 x 1080 root; a 30 px panel at the top of the left one.
  StrutPartial panel{};
  panel[2] = 30;
  panel[8] = 0;
  panel[9] = 1919;
  const std::vector<StrutPartial> struts{panel};
  EXPECT_EQ(work_area_from_struts({0, 0, 1920, 1080}, 3200, 1080, struts), (Rect{0, 30, 1920, 1050}));
  EXPECT_EQ(work_area_from_struts({1920, 0, 1280, 1080}, 3200, 1080, struts), (Rect{1920, 0, 1280, 1080}));
  // A bottom dock 48 px high across everything.
  StrutPartial dock{};
  dock[3] = 48;
  dock[10] = 0;
  dock[11] = 3199;
  const std::vector<StrutPartial> both{panel, dock};
  EXPECT_EQ(work_area_from_struts({0, 0, 1920, 1080}, 3200, 1080, both), (Rect{0, 30, 1920, 1002}));
  // The widget's own strut, fed back, gives the same answer as the panel alone: callers
  // leave their own window out, this checks the arithmetic only.
  EXPECT_EQ(work_area_from_struts({0, 0, 1920, 1080}, 3200, 1080, {}), (Rect{0, 0, 1920, 1080}));
}

TEST(Widget, EmptyWorkAreaStaysInItsCorner) {
  // A screen going away can leave an empty work area: the widget goes to its corner.
  WidgetSettings w;
  w.x = 500;
  w.y = 300;
  w.width = 360;
  w.height = 48;
  for (const Rect area : {Rect{100, 50, 0, 0}, Rect{100, 50, 0, 800}, Rect{100, 50, 1200, 0}, Rect{100, 50, -5, -5}}) {
    const Rect r = widget_rect(w, area);
    EXPECT_EQ(r.x, std::max(area.x, std::min(500, area.right() - r.w))) << area.w << "x" << area.h;
    EXPECT_GE(r.w, 1);
    EXPECT_GE(r.h, 1);
  }
}
