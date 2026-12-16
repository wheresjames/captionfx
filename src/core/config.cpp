#include <captionfx/config.hpp>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>
#include <variant>

namespace captionfx {
namespace {

// A deliberately small TOML subset: [tables], key = value, where value is a
// string, number, boolean, or a single-line array of strings/numbers.
using Scalar = std::variant<bool, double, std::string>;
struct Value {
  std::variant<bool, double, std::string, std::vector<Scalar>> v;
};

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}

/// Parses a string starting at s[pos]: basic ("...", with escapes) or literal ('...'); advances
/// pos past the closing quote.
bool parse_string(std::string_view s, size_t& pos, std::string& out) {
  if (pos >= s.size() || (s[pos] != '"' && s[pos] != '\'')) return false;
  out.clear();
  if (s[pos++] == '\'') {  // a literal string: no escapes
    const size_t end = s.find('\'', pos);
    if (end == std::string_view::npos) return false;
    out = std::string(s.substr(pos, end - pos));
    pos = end + 1;
    return true;
  }
  while (pos < s.size()) {
    const char c = s[pos++];
    if (c == '"') return true;
    if (c == '\\' && pos < s.size()) {
      const char e = s[pos++];
      switch (e) {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        default: out += e; break;
      }
    } else {
      out += c;
    }
  }
  return false;
}

bool parse_scalar(std::string_view s, size_t& pos, Scalar& out) {
  while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
  if (pos >= s.size()) return false;
  if (s[pos] == '"' || s[pos] == '\'') {
    std::string str;
    if (!parse_string(s, pos, str)) return false;
    out = std::move(str);
    return true;
  }
  if (s.substr(pos, 4) == "true") {
    pos += 4;
    out = true;
    return true;
  }
  if (s.substr(pos, 5) == "false") {
    pos += 5;
    out = false;
    return true;
  }
  size_t end = pos;
  while (end < s.size() && (std::isdigit(static_cast<unsigned char>(s[end])) || s[end] == '-' ||
                            s[end] == '+' || s[end] == '.' || s[end] == 'e' || s[end] == 'E'))
    ++end;
  if (end == pos) return false;
  const std::string num(s.substr(pos, end - pos));
  char* stop = nullptr;
  const double d = std::strtod(num.c_str(), &stop);
  if (stop != num.c_str() + num.size()) return false;
  pos = end;
  out = d;
  return true;
}

/// Where the line's comment starts (a '#' outside strings), or its end.
size_t comment_start(std::string_view s) {
  char quote = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (quote) {
      if (c == '\\' && quote == '"') ++i;
      else if (c == quote) quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '#') {
      return i;
    }
  }
  return s.size();
}

/// Whether the value opens an array it doesn't close on this line.
bool array_left_open(std::string_view value) {
  int depth = 0;
  char quote = 0;
  for (size_t i = 0; i < value.size(); ++i) {
    const char c = value[i];
    if (quote) {
      if (c == '\\' && quote == '"') ++i;
      else if (c == quote) quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '[') {
      ++depth;
    } else if (c == ']') {
      --depth;
    }
  }
  return depth > 0;
}

bool rest_is_comment(std::string_view s, size_t pos) {
  const auto rest = trim(s.substr(std::min(pos, s.size())));
  return rest.empty() || rest.front() == '#';
}

bool parse_value(std::string_view s, Value& out) {
  size_t pos = 0;
  while (pos < s.size() && s[pos] == ' ') ++pos;
  if (pos < s.size() && s[pos] == '[') {
    ++pos;
    std::vector<Scalar> items;
    for (;;) {
      while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
      if (pos < s.size() && s[pos] == ']') {
        ++pos;
        break;
      }
      Scalar item;
      if (!parse_scalar(s, pos, item)) return false;
      items.push_back(std::move(item));
      while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
      if (pos < s.size() && s[pos] == ',') ++pos;
      else if (pos < s.size() && s[pos] == ']') continue;
      else return false;
    }
    out.v = std::move(items);
    return rest_is_comment(s, pos);
  }
  Scalar scalar;
  if (!parse_scalar(s, pos, scalar) || !rest_is_comment(s, pos)) return false;
  std::visit([&out](auto&& x) { out.v = x; }, scalar);
  return true;
}

std::string quote(std::string_view s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (c == '\n') {
      out += "\\n";
      continue;
    }
    out += c;
  }
  return out + "\"";
}

/// Text parse_scalar reads back as the same number: only digits, signs, '.' and exponents
/// (strtod alone also takes "inf", "nan" and hex, which a bare value cannot hold).
bool plain_number(const std::string& text) {
  if (text.empty()) return false;
  for (const char c : text)
    if (!std::isdigit(static_cast<unsigned char>(c)) && c != '-' && c != '+' && c != '.' && c != 'e' && c != 'E')
      return false;
  char* end = nullptr;
  const double d = std::strtod(text.c_str(), &end);
  return end == text.c_str() + text.size() && std::isfinite(d);
}

std::string number(double d) {
  std::ostringstream os;
  os << d;
  return os.str();
}

class Reader {
 public:
  Reader(const std::string& key, const Value& value, std::vector<std::string>* warnings)
      : key_(key), value_(value), warnings_(warnings) {}

  void get(bool& out) const {
    if (auto* b = std::get_if<bool>(&value_.v)) out = *b;
    else warn("expected boolean");
  }
  void get(float& out, float lo, float hi) const {
    if (auto* d = std::get_if<double>(&value_.v); d && std::isfinite(*d))
      out = static_cast<float>(std::clamp(*d, static_cast<double>(lo), static_cast<double>(hi)));
    else warn("expected number");
  }
  // Clamped as doubles first: converting an out-of-range double to an integer is undefined.
  void get(int& out, int lo, int hi) const {
    if (auto* d = std::get_if<double>(&value_.v); d && std::isfinite(*d))
      out = static_cast<int>(std::clamp(*d, static_cast<double>(lo), static_cast<double>(hi)));
    else warn("expected number");
  }
  void get(std::uint32_t& out) const {
    if (auto* d = std::get_if<double>(&value_.v); d && std::isfinite(*d))
      out = static_cast<std::uint32_t>(std::clamp(*d, 0.0, 4294967295.0));
    else warn("expected number");
  }
  /// A string, number or boolean as text (option values may be any of them).
  void get_text(std::string& out) const {
    if (auto* s = std::get_if<std::string>(&value_.v)) out = *s;
    else if (auto* d = std::get_if<double>(&value_.v)) out = number(*d);
    else if (auto* b = std::get_if<bool>(&value_.v)) out = *b ? "1" : "0";
    else warn("expected a value");
  }
  void get(std::string& out) const {
    if (auto* s = std::get_if<std::string>(&value_.v)) out = *s;
    else warn("expected string");
  }
  void get(std::vector<std::string>& out) const {
    auto* items = std::get_if<std::vector<Scalar>>(&value_.v);
    if (!items) return warn("expected array of strings");
    out.clear();
    for (const auto& item : *items)
      if (auto* s = std::get_if<std::string>(&item)) out.push_back(*s);
  }
  void get(std::vector<Rgb>& out) const {
    std::vector<std::string> strings;
    get(strings);
    std::vector<Rgb> colors;
    for (const auto& s : strings) {
      if (auto c = parse_hex_color(s)) colors.push_back(*c);
      else warn("bad colour '" + s + "'");
    }
    if (!colors.empty()) out = std::move(colors);
  }
  void warn(const std::string& what) const {
    if (warnings_) warnings_->push_back(key_ + ": " + what);
  }

 private:
  const std::string& key_;
  const Value& value_;
  std::vector<std::string>* warnings_;
};

}  // namespace

std::string_view to_string(TitleSource source) {
  switch (source) {
    case TitleSource::None: return "none";
    case TitleSource::Window: return "window";
    case TitleSource::NowPlaying: return "now_playing";
    case TitleSource::SongThenWindow: return "song_then_window";
    case TitleSource::Auto: break;
  }
  return "auto";
}

TitleSource title_source_from_string(std::string_view text) {
  if (text == "none") return TitleSource::None;
  if (text == "window") return TitleSource::Window;
  if (text == "now_playing") return TitleSource::NowPlaying;
  if (text == "song_then_window") return TitleSource::SongThenWindow;
  return TitleSource::Auto;
}

std::string_view to_string(WidgetDock dock) {
  switch (dock) {
    case WidgetDock::Top: return "top";
    case WidgetDock::Bottom: return "bottom";
    case WidgetDock::None: break;
  }
  return "none";
}

std::optional<WidgetDock> widget_dock_from_string(std::string_view text) {
  if (text == "none") return WidgetDock::None;
  if (text == "top") return WidgetDock::Top;
  if (text == "bottom") return WidgetDock::Bottom;
  return std::nullopt;
}

std::string_view to_string(WidgetBackground background) {
  return background == WidgetBackground::Transparent ? "transparent" : "panel";
}

std::optional<WidgetBackground> widget_background_from_string(std::string_view text) {
  if (text == "transparent") return WidgetBackground::Transparent;
  if (text == "panel") return WidgetBackground::Panel;
  return std::nullopt;
}

std::filesystem::path default_config_path() {
  std::filesystem::path base;
#ifdef _WIN32
  // %APPDATA% (the roaming profile), where Windows programs keep their settings.
  if (const wchar_t* appdata = _wgetenv(L"APPDATA"); appdata && *appdata) return std::filesystem::path(appdata) / "captionfx" / "config.toml";
#endif
#ifdef __APPLE__
  // ~/Library/Application Support, where Mac programs keep their settings.
  if (const char* home = std::getenv("HOME"); home && *home)
    return std::filesystem::path(home) / "Library" / "Application Support" / "CaptionFX" / "config.toml";
#endif
  if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) base = xdg;
  else if (const char* home = std::getenv("HOME"); home && *home) base = std::filesystem::path(home) / ".config";
  else base = ".";
  return base / "captionfx" / "config.toml";
}

Config parse_config(std::string_view text, std::vector<std::string>* warnings) {
  Config c;
  std::string table;
  size_t line_no = 0;
  if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);  // a UTF-8 byte order mark (Windows editors)
  const auto next_line = [&text, &line_no] {
    const size_t nl = text.find('\n');
    std::string_view line = trim(text.substr(0, nl));
    text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
    ++line_no;
    return line;
  };
  std::string joined;  // an array written over several lines, as one
  while (!text.empty()) {
    std::string_view line = next_line();
    if (line.empty() || line.front() == '#') continue;
    if (line.front() == '[') {
      const size_t close = line.find(']');
      if (close == std::string_view::npos) {
        if (warnings) warnings->push_back("line " + std::to_string(line_no) + ": bad table header");
        continue;
      }
      table = std::string(trim(line.substr(1, close - 1)));
      continue;
    }
    std::string key;
    size_t pos = 0;
    if (line.front() == '"') {
      if (!parse_string(line, pos, key)) pos = std::string_view::npos;
    } else {
      pos = line.find('=');
      if (pos != std::string_view::npos) key = std::string(trim(line.substr(0, pos)));
    }
    if (pos != std::string_view::npos) pos = line.find('=', pos);
    if (pos != std::string_view::npos && array_left_open(line.substr(pos + 1, comment_start(line.substr(pos + 1))))) {
      const size_t first = line_no;
      joined = std::string(line.substr(0, pos + 1 + comment_start(line.substr(pos + 1))));
      while (!text.empty() && array_left_open(std::string_view(joined).substr(pos + 1))) {
        const std::string_view more = next_line();
        joined += ' ';
        joined += more.substr(0, comment_start(more));
      }
      line = joined;
      if (array_left_open(line.substr(pos + 1))) {
        if (warnings) warnings->push_back("line " + std::to_string(first) + ": array not closed");
        continue;
      }
    }
    Value value;
    if (pos == std::string_view::npos || key.empty() || !parse_value(line.substr(pos + 1), value)) {
      if (warnings) warnings->push_back("line " + std::to_string(line_no) + ": cannot parse");
      continue;
    }
    const std::string full = table.empty() ? key : table + "." + key;
    const Reader r(full, value, warnings);
    if (table == "shader_params") {
      std::string v;
      r.get_text(v);
      c.effect.shader_params[key] = v;
    } else if (table == "apps") {
      int h = 0;
      r.get(h, 0, 400);
      c.overlay.app_heights[key] = h;
    } else if (full == "general.enabled") r.get(c.enabled);
    else if (full == "general.opacity") r.get(c.opacity, 0.05f, 1.0f);
    else if (full == "general.fps") r.get(c.fps, 5, 240);
    else if (full == "general.title_source") {
      std::string s;
      r.get(s);
      c.title_source = title_source_from_string(s);
    } else if (full == "general.song_title_seconds") r.get(c.song_title_seconds, 1.0f, 60.0f);
    else if (full == "general.song_title_after_pause") r.get(c.song_title_after_pause);
    else if (full == "general.start_at_login") r.get(c.start_at_login);
    else if (full == "general.hide_when_silent") r.get(c.hide_when_silent);
    else if (full == "effect.colors") r.get(c.effect.colors);
    else if (full == "effect.fade") r.get(c.effect.fade);
    else if (full == "effect.draw") r.get(c.effect.draw);
    else if (full == "effect.favorite") r.get(c.effect.favorite);
    else if (full == "effect.background") {  // accepted and ignored: superseded by draw_background
      float ignored = 0.0f;
      r.get(ignored, 0.0f, 1.0f);
    }
    else if (full == "effect.show_title") r.get(c.effect.show_title);
    else if (full == "effect.draw_background") r.get(c.effect.draw_background);
    else if (full == "effect.title_transition") {
      std::string v;
      r.get(v);
      if (v != "smoke" && v != "fade" && v != "none") r.warn("expected smoke, fade or none");
      else c.effect.title_transition = title_transition_from_string(v);
    } else if (full == "effect.text_bar") {
      std::string v;
      r.get(v);
      if (auto mode = text_bar_from_string(v)) c.effect.text_bar = *mode;
      else r.warn("expected match, accent or custom");
    } else if (full == "effect.text_bar_color") {
      std::string v;
      r.get(v);
      if (auto color = parse_hex_color(v)) c.effect.text_bar_custom = *color;
      else r.warn("bad colour '" + v + "'");
    }
    else if (full == "effect.classic") r.get(c.effect.classic);
    else if (full == "effect.shader") r.get(c.effect.shader);
    else if (full == "effect.seed") r.get(c.effect.seed);
    else if (full == "audio.enabled") r.get(c.audio_enabled);
    else if (full == "audio.device") r.get(c.audio_device);
    else if (full == "audio.sensitivity") r.get(c.sensitivity, 0.05f, 20.0f);
    else if (full == "overlay.decorate_csd") r.get(c.overlay.decorate_csd);
    else if (full == "overlay.recreate_title_bar") r.get(c.overlay.recreate_title_bar);
    else if (full == "overlay.title_halo") r.get(c.overlay.title_halo);
    else if (full == "overlay.button_edge") {
      std::string v;
      r.get(v);
      c.overlay.button_edge = button_edge_from_string(v);
    } else if (full == "overlay.button_fade") r.get(c.overlay.button_fade, 0, 400);
    else if (full == "overlay.csd_height") r.get(c.overlay.csd_height, 8, 200);
    else if (full == "overlay.avoid_buttons") r.get(c.overlay.avoid_buttons);
    else if (full == "overlay.button_margin_left") r.get(c.overlay.button_margin_left, 0, 1000);
    else if (full == "overlay.button_margin_right") r.get(c.overlay.button_margin_right, 0, 1000);
    else if (full == "overlay.hide_fullscreen") r.get(c.overlay.hide_fullscreen);
    else if (full == "overlay.corner_radius") r.get(c.overlay.corner_radius, -1, 64);
    else if (full == "overlay.exclude") r.get(c.overlay.exclude);
    else if (full == "titlebar.enabled") r.get(c.titlebar_enabled);
    else if (full == "widget.enabled") r.get(c.widget.enabled);
    else if (full == "widget.dock") {
      std::string v;
      r.get(v);
      if (auto dock = widget_dock_from_string(v)) c.widget.dock = *dock;
      else r.warn("expected none, top or bottom");
    } else if (full == "widget.reserve_space") r.get(c.widget.reserve_space);
    else if (full == "widget.screen") r.get(c.widget.screen);
    else if (full == "widget.x") r.get(c.widget.x, -1, 100000);
    else if (full == "widget.y") r.get(c.widget.y, -1, 100000);
    else if (full == "widget.width") r.get(c.widget.width, 48, 10000);
    else if (full == "widget.height") r.get(c.widget.height, 16, 400);
    else if (full == "widget.always_on_top") r.get(c.widget.always_on_top);
    else if (full == "widget.click_through") r.get(c.widget.click_through);
    else if (full == "widget.show_song") r.get(c.widget.show_song);
    else if (full == "widget.background") {
      std::string v;
      r.get(v);
      if (auto bg = widget_background_from_string(v)) c.widget.background = *bg;
      else r.warn("expected transparent or panel");
    } else if (full == "widget.opacity") r.get(c.widget.opacity, 0.1f, 1.0f);
    else if (full == "widget.hide_fullscreen") r.get(c.widget.hide_fullscreen);
    else if (full == "tray.animate") r.get(c.tray.animate);
    else if (full == "tray.fps") r.get(c.tray.fps, 1, 30);
    else if (full == "tray.width") r.get(c.tray.width, 22, 400);
    else r.warn("unknown key");
  }
  normalize_effect_ids(c.effect);
  migrate_builtin_effect(c.effect);  // the built-in layers are a fallback, not a choice of their own
  return c;
}

std::string serialize_config(const Config& c) {
  std::ostringstream os;
  auto b = [](bool v) { return v ? "true" : "false"; };
  os << "# CaptionFX settings. Edited by the settings window; safe to edit by hand.\n\n"
     << "[general]\n"
     << "enabled = " << b(c.enabled) << "  # every display: title bar, desktop widget, tray\n"
     << "opacity = " << number(c.opacity) << "\n"
     << "fps = " << c.fps << "\n"
     << "title_source = " << quote(to_string(c.title_source)) << "  # song_then_window | auto | now_playing | window | none\n"
     << "song_title_seconds = " << number(c.song_title_seconds) << "  # how long song_then_window shows a new song\n"
     << "song_title_after_pause = " << b(c.song_title_after_pause) << "  # show it again when the song resumes\n"
     << "start_at_login = " << b(c.start_at_login) << "\n"
     << "hide_when_silent = " << b(c.hide_when_silent) << "\n\n"
     << "[effect]\n"
     << "colors = " << quote(c.effect.colors) << "\n"
     << "fade = " << quote(c.effect.fade) << "\n"
     << "draw = " << quote(c.effect.draw) << "\n"
     << "favorite = [";
  for (size_t i = 0; i < c.effect.favorite.size(); ++i)
    os << (i ? ", " : "") << quote(to_hex_color(c.effect.favorite[i]));
  os << "]\n"
     << "show_title = " << b(c.effect.show_title) << "\n"
     << "draw_background = " << b(c.effect.draw_background) << "\n"
     << "title_transition = " << quote(to_string(c.effect.title_transition))
     << "  # when the song changes: smoke | fade | none\n"
     << "text_bar = " << quote(to_string(c.effect.text_bar))
     << "  # bar behind text-only effects: match (the real title bar) | accent | custom\n"
     << "text_bar_color = " << quote(to_hex_color(c.effect.text_bar_custom)) << "  # used with text_bar = \"custom\"\n"
     << "classic = " << b(c.effect.classic) << "  # original Title Toy (2002) effects\n"
     << "shader = " << quote(c.effect.shader) << "  # GLSL effect name; empty = Colors x Fade x Draw\n"
     << "seed = " << c.effect.seed << "\n\n"
     << "[audio]\n"
     << "enabled = " << b(c.audio_enabled) << "\n"
     << "device = " << quote(c.audio_device) << "  # empty: monitor of the default output\n"
     << "sensitivity = " << number(c.sensitivity) << "\n\n"
     << "[overlay]\n"
     << "decorate_csd = " << b(c.overlay.decorate_csd)
     << "  # also cover apps that draw their own title bar (Chrome tabs, VS Code, ...)\n"
     << "csd_height = " << c.overlay.csd_height << "\n"
     << "recreate_title_bar = " << b(c.overlay.recreate_title_bar)
     << "  # fill the title bar, redraw the title in the WM's font, keep real buttons\n"
     << "title_halo = " << b(c.overlay.title_halo) << "\n"
     << "button_edge = " << quote(to_string(c.overlay.button_edge))
     << "  # holes | stop | fade_under | fade_before\n"
     << "button_fade = " << c.overlay.button_fade << "\n"
     << "avoid_buttons = " << b(c.overlay.avoid_buttons) << "\n"
     << "button_margin_left = " << c.overlay.button_margin_left << "\n"
     << "button_margin_right = " << c.overlay.button_margin_right << "\n"
     << "hide_fullscreen = " << b(c.overlay.hide_fullscreen) << "\n"
     << "corner_radius = " << c.overlay.corner_radius << "  # rounded top corners, px; -1: the window manager's own\n"
     << "exclude = [";
  for (size_t i = 0; i < c.overlay.exclude.size(); ++i)
    os << (i ? ", " : "") << quote(c.overlay.exclude[i]);
  os << "]\n\n"
     << "[titlebar]\n"
     << "enabled = " << b(c.titlebar_enabled) << "  # the effect on the active window's title bar\n\n"
     << "[widget]\n"
     << "enabled = " << b(c.widget.enabled) << "  # a small window showing the effect\n"
     << "dock = " << quote(to_string(c.widget.dock)) << "  # none (floating) | top | bottom\n"
     << "reserve_space = " << b(c.widget.reserve_space) << "  # docked: keep other windows out of its strip\n"
     << "screen = " << quote(c.widget.screen) << "  # empty: the primary screen\n"
     << "x = " << c.widget.x << "  # floating position, px; -1: not placed yet\n"
     << "y = " << c.widget.y << "\n"
     << "width = " << c.widget.width << "\n"
     << "height = " << c.widget.height << "\n"
     << "always_on_top = " << b(c.widget.always_on_top) << "\n"
     << "click_through = " << b(c.widget.click_through) << "\n"
     << "show_song = " << b(c.widget.show_song) << "\n"
     << "background = " << quote(to_string(c.widget.background)) << "  # panel | transparent\n"
     << "opacity = " << number(c.widget.opacity) << "\n"
     << "hide_fullscreen = " << b(c.widget.hide_fullscreen) << "\n\n"
     << "[tray]\n"
     << "animate = " << b(c.tray.animate) << "  # draw the effect in the tray icon\n"
     << "fps = " << c.tray.fps << "\n"
     << "width = " << c.tray.width << "  # macOS menu bar item, pt\n\n"
     << "# Values for the shader's `// @param` uniforms.\n"
     << "[shader_params]\n";
  for (const auto& [name, value] : c.effect.shader_params) {
    // Numbers stay bare; anything else (colours) is quoted.
    os << quote(name) << " = " << (plain_number(value) ? value : quote(value)) << "\n";
  }
  os << "\n"
     << "# Title-bar height per WM_CLASS (logical px); 0 hides the effect for that app.\n"
     << "# Listing an app that draws its own title bar opts it in even with decorate_csd off.\n"
     << "[apps]\n";
  for (const auto& [app, height] : c.overlay.app_heights) os << quote(app) << " = " << height << "\n";
  return os.str();
}

bool load_config(const std::filesystem::path& path, Config& out, std::vector<std::string>* warnings) {
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) {
    out = Config{};
    return true;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  out = parse_config(ss.str(), warnings);
  return true;
}

bool save_config(const std::filesystem::path& link, const Config& config, std::string* error) {
  std::error_code ec;
  // A symlinked file (dotfiles kept elsewhere) is written where it points, so the link stays.
  std::filesystem::path path = link;
  if (std::filesystem::is_symlink(link, ec)) {
    const auto target = std::filesystem::weakly_canonical(link, ec);
    if (!ec) path = target;
  }
  std::filesystem::create_directories(path.parent_path(), ec);
  const auto tmp = path.string() + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      if (error) *error = "cannot write " + tmp;
      return false;
    }
    out << serialize_config(config);
    if (!out) {
      if (error) *error = "write failed for " + tmp;
      return false;
    }
  }
  // Windows refuses to replace a file another program has open (an editor, a sync client, a
  // script reading it, CaptionFX's own watcher a moment ago) without letting it be replaced:
  // that lasts a moment, so try again for up to a second before the setting is lost.
  for (int attempt = 0;; ++attempt) {
    ec.clear();
    std::filesystem::rename(tmp, path, ec);
    if (!ec) return true;
    if (attempt >= 50) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  const std::string why = ec.message();
  std::filesystem::remove(tmp, ec);  // not left beside it
  if (error) *error = "cannot replace " + path.string() + ": " + why;
  return false;
}

}  // namespace captionfx
