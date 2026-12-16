#include <captionfx/geometry.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace captionfx {
namespace {
bool iequals(std::string_view a, std::string_view b) {
  return a.size() == b.size() &&
         std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
           return std::tolower(static_cast<unsigned char>(x)) ==
                  std::tolower(static_cast<unsigned char>(y));
         });
}
int px(int logical, float scale) { return static_cast<int>(std::lround(logical * scale)); }
}  // namespace

bool is_excluded(const OverlayPolicy& policy, std::string_view app_id) {
  return std::any_of(policy.exclude.begin(), policy.exclude.end(),
                     [&](const std::string& e) { return iequals(e, app_id); });
}

float rounded_corner_coverage(int x, int y, float r) {
  if (r <= 0.0f || x >= r || y >= r) return 1.0f;
  const float dx = r - (static_cast<float>(x) + 0.5f);
  const float dy = r - (static_cast<float>(y) + 0.5f);
  if (dx <= 0.0f || dy <= 0.0f) return 1.0f;
  return std::clamp(r - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
}

int title_corner_radius(const OverlayPolicy& policy, float wm_radius, float scale, bool maximized) {
  if (maximized) return 0;
  const float logical = policy.corner_radius >= 0 ? static_cast<float>(policy.corner_radius) : wm_radius;
  return std::max(0, static_cast<int>(std::lround(logical * scale)));
}

Rect title_holes_and_area(const Rect& strip, std::span<const Rect> buttons, int pad, std::vector<Rect>& holes) {
  holes.clear();
  int start = 0, end = strip.w;
  for (const Rect& b : buttons) {
    const Rect hole{b.x - strip.x, b.y - strip.y, b.w, b.h};
    if (hole.right() <= 0 || hole.x >= strip.w) continue;
    holes.push_back(hole);
    if (hole.x + hole.w / 2 < strip.w / 2) start = std::max(start, hole.right() + pad);
    else end = std::min(end, hole.x - pad);
  }
  return {start, 0, std::max(0, end - start), strip.h};
}

std::optional<Rect> compute_title_strip(const WindowFacts& f, const OverlayPolicy& policy,
                                        float scale) {
  if (f.hidden || f.client.w <= 0 || f.client.h <= 0) return std::nullopt;
  if (f.fullscreen && policy.hide_fullscreen) return std::nullopt;
  if (is_excluded(policy, f.app_id)) return std::nullopt;

  std::optional<int> override_height;
  for (const auto& [app, height] : policy.app_heights)
    if (iequals(app, f.app_id)) override_height = height;
  if (override_height && *override_height <= 0) return std::nullopt;

  Rect r;
  if (f.frame.top > 0 && !override_height && policy.recreate_title_bar && f.wm_title &&
      !f.wm_title->empty()) {
    // Recreated title bar: cover the WM's title area; buttons become holes later.
    const Rect& t = *f.wm_title;
    if (t.w < 16 || t.h < 4) return std::nullopt;
    return t;
  }
  if (f.frame.top > 0 && !override_height) {
    // Server-side decoration: the title bar is the top frame extent.
    r = {f.client.x - f.frame.left, f.client.y - f.frame.top,
         f.client.w + f.frame.left + f.frame.right, f.frame.top};
  } else {
    // No window-manager title bar: the app draws its own top strip (tabs, menus,
    // header bars), so only decorate it when asked to, globally or for this app.
    if (!override_height && !policy.decorate_csd) return std::nullopt;
    // Client-side decoration: the top rows of the visible client area.
    const Rect visible{f.client.x + f.csd_shadow.left, f.client.y + f.csd_shadow.top,
                       f.client.w - f.csd_shadow.left - f.csd_shadow.right,
                       f.client.h - f.csd_shadow.top - f.csd_shadow.bottom};
    const int height = px(override_height.value_or(policy.csd_height), scale);
    r = {visible.x, visible.y, visible.w, std::min(height, visible.h)};
  }
  if (policy.avoid_buttons) {
    const int left = px(policy.button_margin_left, scale);
    const int right = px(policy.button_margin_right, scale);
    r.x += left;
    r.w -= left + right;
  }
  if (r.w < 16 || r.h < 4) return std::nullopt;
  return r;
}

Rect widget_rect(const WidgetSettings& widget, const Rect& work_area) {
  const Rect& a = work_area;
  const int h = std::clamp(widget.height, 1, std::max(1, a.h));
  if (widget.dock == WidgetDock::Top) return {a.x, a.y, a.w, h};
  if (widget.dock == WidgetDock::Bottom) return {a.x, a.bottom() - h, a.w, h};
  const int w = std::clamp(widget.width, 1, std::max(1, a.w));
  if (widget.x < 0 || widget.y < 0) return {a.x + (a.w - w) / 2, a.y + a.h / 10, w, h};
  // An empty work area (a screen going away) leaves no room: its corner, never a clamp whose
  // upper bound is below the lower one (undefined behaviour).
  return {std::clamp(widget.x, a.x, std::max(a.x, a.right() - w)), std::clamp(widget.y, a.y, std::max(a.y, a.bottom() - h)),
          w, h};
}

StrutPartial widget_strut(WidgetDock dock, const Rect& rect, int root_height) {
  StrutPartial s{};
  if (rect.empty()) return s;
  if (dock == WidgetDock::Top) {
    s[2] = rect.bottom();
    s[8] = rect.x;
    s[9] = rect.right() - 1;
  } else if (dock == WidgetDock::Bottom) {
    s[3] = std::max(0, root_height - rect.y);
    s[10] = rect.x;
    s[11] = rect.right() - 1;
  }
  return s;
}

Rect work_area_from_struts(const Rect& screen, int root_width, int root_height, std::span<const StrutPartial> struts) {
  int left = screen.x, top = screen.y, right = screen.right(), bottom = screen.bottom();
  // Does [start, end] (inclusive) overlap [lo, hi)?
  auto spans = [](long start, long end, int lo, int hi) { return start < hi && end >= lo; };
  for (const StrutPartial& s : struts) {
    if (s[0] > 0 && spans(s[4], s[5], screen.y, screen.bottom()) && s[0] > left && s[0] < right) left = static_cast<int>(s[0]);
    if (s[1] > 0 && spans(s[6], s[7], screen.y, screen.bottom())) {
      const long edge = root_width - s[1];
      if (edge < right && edge > left) right = static_cast<int>(edge);
    }
    if (s[2] > 0 && spans(s[8], s[9], screen.x, screen.right()) && s[2] > top && s[2] < bottom) top = static_cast<int>(s[2]);
    if (s[3] > 0 && spans(s[10], s[11], screen.x, screen.right())) {
      const long edge = root_height - s[3];
      if (edge < bottom && edge > top) bottom = static_cast<int>(edge);
    }
  }
  return {left, top, right - left, bottom - top};
}

}  // namespace captionfx
