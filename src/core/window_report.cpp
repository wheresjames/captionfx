#include <captionfx/window_report.hpp>

#include <cmath>
#include <cstdlib>

namespace captionfx {
namespace {

std::string unescape(std::string_view v) {
  std::string out;
  out.reserve(v.size());
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i] == '\\' && i + 1 < v.size()) {
      const char c = v[++i];
      out += c == 'n' ? '\n' : c == 't' ? '\t' : c;
    } else {
      out += v[i];
    }
  }
  return out;
}

/// "x,y,w,h" (numbers may be fractional: KWin's geometry is QRectF).
std::optional<Rect> parse_rect(std::string_view v) {
  double n[4];
  const std::string s(v);
  const char* p = s.c_str();
  for (int i = 0; i < 4; ++i) {
    char* end = nullptr;
    n[i] = std::strtod(p, &end);
    if (end == p) return std::nullopt;
    p = end;
    if (i < 3) {
      if (*p != ',') return std::nullopt;
      ++p;
    }
  }
  return Rect{static_cast<int>(std::lround(n[0])), static_cast<int>(std::lround(n[1])),
              static_cast<int>(std::lround(n[2])), static_cast<int>(std::lround(n[3]))};
}

bool flag(std::string_view v) { return v == "1" || v == "true"; }

int device(int logical, float scale) { return static_cast<int>(std::lround(logical * scale)); }

}  // namespace

std::optional<ReportedWindow> parse_window_report(std::string_view text) {
  ReportedWindow w;
  while (!text.empty()) {
    const size_t nl = text.find('\n');
    const std::string_view line = text.substr(0, nl);
    text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
    const size_t tab = line.find('\t');
    if (tab == std::string_view::npos) continue;
    const std::string_view key = line.substr(0, tab);
    const std::string_view value = line.substr(tab + 1);
    if (key == "id") w.id = unescape(value);
    else if (key == "caption") w.caption = unescape(value);
    else if (key == "app") w.app = unescape(value);
    else if (key == "frame") w.frame = parse_rect(value).value_or(Rect{});
    else if (key == "client") w.client = parse_rect(value).value_or(Rect{});
    else if (key == "fullscreen") w.fullscreen = flag(value);
    else if (key == "minimized") w.minimized = flag(value);
    else if (key == "normal") w.normal = flag(value);
    else if (key == "decorated") w.decorated = flag(value);
    else if (key == "output") w.output = unescape(value);
    else if (key == "output_geometry") w.output_geometry = parse_rect(value).value_or(Rect{});
    else if (key == "scale") {
      const float s = std::strtof(std::string(value).c_str(), nullptr);
      if (s > 0.0f) w.scale = s;
    } else if (key == "desktops") {
      w.desktops = std::max(1, std::atoi(std::string(value).c_str()));
    } else if (key == "button_layout") {
      w.button_layout = unescape(value);
    } else if (key == "titlebar_font") {
      w.titlebar_font = unescape(value);
    } else if (key == "color_scheme") {
      w.color_scheme = unescape(value);
    } else if (key == "shell_version") {
      w.shell_version = std::max(0, std::atoi(std::string(value).c_str()));
    } else if (key == "maximized") {
      w.maximized = flag(value);
    }
  }
  if (w.id.empty()) return std::nullopt;
  return w;
}

std::uint64_t report_window_id(std::string_view internal_id) {
  std::uint64_t h = 14695981039346656037ull;
  for (const char c : internal_id) {
    h ^= static_cast<unsigned char>(c);
    h *= 1099511628211ull;
  }
  return h & ((std::uint64_t{1} << 53) - 1);
}

WindowFacts report_window_facts(const ReportedWindow& w) {
  const float s = w.scale;
  WindowFacts f;
  f.client = {device(w.client.x, s), device(w.client.y, s), device(w.client.w, s), device(w.client.h, s)};
  if (w.decorated) {
    // KWin's frame geometry is the visible frame (shadows are outside it).
    f.frame.left = std::max(0, device(w.client.x - w.frame.x, s));
    f.frame.top = std::max(0, device(w.client.y - w.frame.y, s));
    f.frame.right = std::max(0, device(w.frame.right() - w.client.right(), s));
    f.frame.bottom = std::max(0, device(w.frame.bottom() - w.client.bottom(), s));
  }
  f.app_id = w.app;
  f.fullscreen = w.fullscreen;
  f.hidden = w.minimized;
  f.maximized = report_window_maximized(w);
  return f;
}

bool report_window_maximized(const ReportedWindow& w) {
  return w.maximized || (w.output_geometry.w > 0 && w.frame.w >= w.output_geometry.w);
}

}  // namespace captionfx
