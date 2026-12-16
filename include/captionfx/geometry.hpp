#pragma once

/**
 * @file geometry.hpp
 * @brief Pure title-strip placement logic, shared by backends and tests.
 */

#include <captionfx/config.hpp>
#include <captionfx/rect.hpp>

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace captionfx {

struct Extents {
  int left = 0;
  int right = 0;
  int top = 0;
  int bottom = 0;
};

/// What a backend knows about the focused window (device pixels, screen coordinates).
struct WindowFacts {
  Rect client;          ///< Client area as the toolkit sees it.
  Extents frame;        ///< Server-side decoration around the client (_NET_FRAME_EXTENTS).
  Extents csd_shadow;   ///< Invisible CSD margins inside the client (_GTK_FRAME_EXTENTS).
  std::string app_id;   ///< WM_CLASS class (or instance) name.
  bool fullscreen = false;
  bool hidden = false;
  bool maximized = false;  ///< Maximized windows have square corners.
  /// The WM's own title area inside the frame (excludes corners), when it is known.
  std::optional<Rect> wm_title;
  /// Title-bar buttons, including the window-menu icon, in screen coordinates.
  std::vector<Rect> buttons;
};

/**
 * Title strip for a window: the server-side title bar when there is one,
 * otherwise the top csd_height of the visible client area. When the title bar is
 * recreated and the WM's title area is known, the strip is exactly that area and
 * buttons become holes instead; otherwise button margins are removed when
 * avoid_buttons is set. Returns nullopt when nothing should show.
 */
std::optional<Rect> compute_title_strip(const WindowFacts& facts, const OverlayPolicy& policy,
                                        float scale);

/**
 * For a recreated title bar: the buttons (screen coordinates) as holes relative to the
 * strip, and the area between the button groups where the title goes (returned, also
 * strip-relative). pad is the gap kept next to each button group, in device pixels.
 */
Rect title_holes_and_area(const Rect& strip, std::span<const Rect> buttons, int pad, std::vector<Rect>& holes);

/**
 * Coverage (0..1) of the pixel at (x, y), counted from a rounded corner's outer edges, by a
 * corner of radius r (device px): 1 outside the r x r corner square, anti-aliased on the arc.
 */
float rounded_corner_coverage(int x, int y, float r);

/**
 * The corner radius (device px) to round a recreated title bar with: the user's setting
 * (OverlayPolicy::corner_radius, logical px) when set, else the WM's (wm_radius, logical
 * px); 0 for maximized windows, which have square corners.
 */
int title_corner_radius(const OverlayPolicy& policy, float wm_radius, float scale, bool maximized);

/// True when app_id matches an exclude entry (case-insensitive).
bool is_excluded(const OverlayPolicy& policy, std::string_view app_id);

// --- The desktop widget ----------------------------------------------------

/// Where the desktop widget goes on a screen whose work area (the screen less panels and
/// docks other than the widget) is `work_area`: docked, the full width at its top or
/// bottom; floating, at its saved position (or centred near the top when it has none),
/// moved and shrunk as needed to stay within the work area. Same units as work_area.
Rect widget_rect(const WidgetSettings& widget, const Rect& work_area);

/// _NET_WM_STRUT_PARTIAL (EWMH: left, right, top, bottom, left_start_y, left_end_y,
/// right_start_y, right_end_y, top_start_x, top_end_x, bottom_start_x, bottom_end_x).
using StrutPartial = std::array<long, 12>;

/// The strut reserving a docked widget's strip at `rect` (root coordinates, device px) on
/// a root window root_height high; all zero when floating.
StrutPartial widget_strut(WidgetDock dock, const Rect& rect, int root_height);

/// A screen's work area given the struts of the other windows (panels, docks) on a root
/// window root_width x root_height: each strut that covers part of the screen's edge
/// trims it. Device px.
Rect work_area_from_struts(const Rect& screen, int root_width, int root_height, std::span<const StrutPartial> struts);

}  // namespace captionfx
