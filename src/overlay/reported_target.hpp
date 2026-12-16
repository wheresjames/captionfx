#pragma once

// The strip and recreated title bar for a window a compositor plugin reported (Wayland:
// the KWin script, the GNOME Shell extension). Shared by those backends.

#include <captionfx/geometry.hpp>
#include <captionfx/overlay.hpp>
#include <captionfx/title_style.hpp>
#include <captionfx/window_report.hpp>

#include <algorithm>
#include <cmath>
#include <optional>

namespace captionfx {

inline std::optional<TargetInfo> reported_target(const ReportedWindow& w, const OverlayPolicy& policy,
                                                 const FrameDecor& decor) {
  if (!w.normal) return std::nullopt;
  WindowFacts facts = report_window_facts(w);
  if (facts.frame.top > 0) {
    const Rect title{facts.client.x - facts.frame.left, facts.client.y - facts.frame.top,
                     facts.client.w + facts.frame.left + facts.frame.right, facts.frame.top};
    facts.wm_title = title;
    facts.buttons = frame_button_rects(title, decor);
  }
  const auto strip = compute_title_strip(facts, policy, w.scale);
  if (!strip) return std::nullopt;
  TargetInfo t;
  t.id = report_window_id(w.id);
  t.strip = *strip;
  t.scale = w.scale;
  t.app_id = w.app;
  t.title = w.caption;
  t.csd = facts.frame.top == 0;
  if (policy.recreate_title_bar && facts.wm_title && *strip == *facts.wm_title) {
    // No pixels to sample on Wayland: the bar's colour comes from the desktop's settings,
    // so text-only effects sit on the same colour as the real title bar.
    t.title_style = decor.style;
    if (decor.bar_color) t.bar_rows.assign(static_cast<size_t>(std::max(0, strip->h)), *decor.bar_color);
    t.title_area = title_holes_and_area(*strip, facts.buttons, static_cast<int>(4 * w.scale), t.holes);
    t.corner_radius_left = t.corner_radius_right =
        title_corner_radius(policy, decor.corner_radius, w.scale, facts.maximized);
  }
  return t;
}

/// A strip (device pixels, global) in logical pixels relative to origin (logical).
inline Rect logical_rect(const Rect& strip, float scale, int origin_x, int origin_y) {
  const float s = scale > 0.0f ? scale : 1.0f;
  return {static_cast<int>(std::lround(strip.x / s)) - origin_x, static_cast<int>(std::lround(strip.y / s)) - origin_y,
          std::max(1, static_cast<int>(std::lround(strip.w / s))), std::max(1, static_cast<int>(std::lround(strip.h / s)))};
}

}  // namespace captionfx
