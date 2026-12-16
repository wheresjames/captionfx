#include <captionfx/title_style.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace captionfx {
namespace {

std::string read_file(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return {};
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string_view trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

std::string lower(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}

}  // namespace

FontDescription parse_pango_font(std::string_view text) {
  FontDescription d;
  std::vector<std::string> words;
  std::istringstream in{std::string(text)};
  for (std::string w; in >> w;) words.push_back(w);
  if (!words.empty()) {
    char* end = nullptr;
    const float size = std::strtof(words.back().c_str(), &end);
    if (end && *end == '\0' && size > 0.0f) {
      d.size_pt = size;
      words.pop_back();
    }
  }
  // Style words Pango accepts after the family; everything else belongs to the family.
  static const char* kStyles[] = {"bold", "semi-bold", "semibold", "demi-bold", "extra-bold",
                                  "ultra-bold", "heavy", "black", "medium", "light", "thin",
                                  "regular", "normal", "book", "italic", "oblique",
                                  "condensed", "semi-condensed", "expanded", "small-caps"};
  while (!words.empty()) {
    const std::string w = lower(words.back());
    bool style = false;
    for (const char* s : kStyles) style = style || w == s;
    if (!style) break;
    if (w.find("bold") != std::string::npos || w == "heavy" || w == "black") d.bold = true;
    words.pop_back();
  }
  if (!words.empty()) {
    d.family.clear();
    for (size_t i = 0; i < words.size(); ++i) d.family += (i ? " " : "") + words[i];
    if (!d.family.empty() && d.family.back() == ',') d.family.pop_back();
  }
  return d;
}

std::optional<std::string> xfconf_value(std::string_view xml, std::string_view key) {
  const std::string needle = "name=\"" + std::string(key) + "\"";
  const size_t at = xml.find(needle);
  if (at == std::string_view::npos) return std::nullopt;
  const size_t end = xml.find('>', at);
  const size_t v = xml.find("value=\"", at);
  if (v == std::string_view::npos || v > end) return std::nullopt;
  const size_t close = xml.find('"', v + 7);
  if (close == std::string_view::npos) return std::nullopt;
  return std::string(xml.substr(v + 7, close - v - 7));
}

std::optional<std::string> themerc_value(std::string_view themerc, std::string_view key) {
  std::optional<std::string> found;
  while (!themerc.empty()) {
    const size_t nl = themerc.find('\n');
    const std::string_view line = trim(themerc.substr(0, nl));
    themerc = nl == std::string_view::npos ? std::string_view{} : themerc.substr(nl + 1);
    if (line.empty() || line.front() == '#') continue;
    const size_t eq = line.find('=');
    if (eq == std::string_view::npos || trim(line.substr(0, eq)) != key) continue;
    found = std::string(trim(line.substr(eq + 1)));  // later lines win, as in xfwm4
  }
  return found;
}

TitleStyle load_xfwm4_title_style(float scale) {
  const std::filesystem::path home = env("HOME");
  std::filesystem::path config = env("XDG_CONFIG_HOME");
  if (config.empty()) config = home / ".config";
  const std::string xml = read_file(config / "xfce4/xfconf/xfce-perchannel-xml/xfwm4.xml");

  auto setting = [&](std::string_view key, std::string fallback) {
    return xfconf_value(xml, key).value_or(std::move(fallback));
  };
  // Defaults are xfwm4's own (settings.c / defaults file).
  const std::string theme = setting("theme", "Default");
  std::string themerc;
  std::vector<std::filesystem::path> dirs = {home / ".themes", home / ".local/share/themes"};
  std::string data_dirs = env("XDG_DATA_DIRS");
  if (data_dirs.empty()) data_dirs = "/usr/local/share:/usr/share";
  for (size_t pos = 0; pos <= data_dirs.size();) {
    const size_t colon = data_dirs.find(':', pos);
    dirs.push_back(std::filesystem::path(data_dirs.substr(pos, colon - pos)) / "themes");
    if (colon == std::string::npos) break;
    pos = colon + 1;
  }
  for (const auto& d : dirs) {
    themerc = read_file(d / theme / "xfwm4/themerc");
    if (!themerc.empty()) break;
  }
  auto theme_value = [&](std::string_view key) { return themerc_value(themerc, key); };
  auto as_int = [](const std::optional<std::string>& v, int fallback) {
    return v ? std::atoi(v->c_str()) : fallback;
  };

  TitleStyle s;
  const FontDescription font = parse_pango_font(setting("title_font", "Sans Bold 9"));
  s.font_family = font.family;
  s.bold = font.bold;
  s.size_px = font.size_pt * 96.0f * scale / 72.0f;
  const std::string align = setting("title_alignment", "center");
  s.align = align == "left" ? TitleAlign::Left : align == "right" ? TitleAlign::Right : TitleAlign::Center;
  if (auto c = theme_value("active_text_color"); c && parse_hex_color(*c)) s.color = *parse_hex_color(*c);
  // The xfconf setting overrides the theme's when present.
  std::string shadow = theme_value("title_shadow_active").value_or("false");
  if (auto v = xfconf_value(xml, "title_shadow_active")) shadow = *v;
  s.shadow = shadow == "true" || shadow == "under";
  const int h_offset = as_int(xfconf_value(xml, "title_horizontal_offset"), 0) +
                       as_int(theme_value("title_horizontal_offset"), 0);
  s.h_offset = static_cast<int>(h_offset * scale);
  s.v_offset = static_cast<int>(as_int(theme_value("title_vertical_offset_active"), 0) * scale);
  return s;
}

std::string_view to_string(ButtonEdge edge) {
  switch (edge) {
    case ButtonEdge::Holes: return "holes";
    case ButtonEdge::Stop: return "stop";
    case ButtonEdge::FadeUnder: return "fade_under";
    case ButtonEdge::FadeBefore: break;
  }
  return "fade_before";
}

ButtonEdge button_edge_from_string(std::string_view text) {
  if (text == "holes") return ButtonEdge::Holes;
  if (text == "stop") return ButtonEdge::Stop;
  if (text == "fade_under") return ButtonEdge::FadeUnder;
  return ButtonEdge::FadeBefore;
}

TitleStyle default_title_style(int title_height_px) {
  TitleStyle s;
  s.size_px = std::max(8.0f, title_height_px * 0.42f);
  s.shadow = true;
  return s;
}

// ---- single-surface title bars (Mutter, KWin) -----------------------------------------

namespace {

std::vector<std::string> split(std::string_view s, char sep) {
  std::vector<std::string> out;
  for (size_t pos = 0; pos <= s.size();) {
    const size_t at = s.find(sep, pos);
    out.emplace_back(trim(s.substr(pos, at == std::string_view::npos ? std::string_view::npos : at - pos)));
    if (at == std::string_view::npos) break;
    pos = at + 1;
  }
  return out;
}

std::filesystem::path config_dir() {
  std::filesystem::path config = env("XDG_CONFIG_HOME");
  if (config.empty()) config = std::filesystem::path(env("HOME")) / ".config";
  return config;
}

float pt_to_px(float pt, float scale) { return pt * 96.0f * scale / 72.0f; }

}  // namespace

ButtonLayout parse_gtk_button_layout(std::string_view text) {
  text = trim(text);
  if (text.size() >= 2 && (text.front() == '\'' || text.front() == '"') && text.back() == text.front())
    text = text.substr(1, text.size() - 2);
  ButtonLayout layout;
  const size_t colon = text.find(':');
  auto names = [](std::string_view part) {
    std::vector<std::string> out;
    for (auto& n : split(part, ','))
      if (!n.empty()) out.push_back(lower(n));
    return out;
  };
  layout.left = names(text.substr(0, colon));
  if (colon != std::string_view::npos) layout.right = names(text.substr(colon + 1));
  return layout;
}

ButtonLayout parse_kwin_button_layout(std::string_view left, std::string_view right) {
  auto names = [](std::string_view letters) {
    std::vector<std::string> out;
    for (const char c : letters) {
      switch (c) {
        case 'M': out.emplace_back("menu"); break;
        case 'S': out.emplace_back("all-desktops"); break;
        case 'H': out.emplace_back("help"); break;
        case 'I': out.emplace_back("minimize"); break;
        case 'A': out.emplace_back("maximize"); break;
        case 'X': out.emplace_back("close"); break;
        case 'F': out.emplace_back("above"); break;
        case 'B': out.emplace_back("below"); break;
        case 'L': out.emplace_back("shade"); break;
        case 'N': out.emplace_back("appmenu"); break;
        case '_': out.emplace_back("spacer"); break;
        default: break;
      }
    }
    return out;
  };
  return {names(trim(left)), names(trim(right))};
}

std::optional<std::string> ini_value(std::string_view ini, std::string_view group, std::string_view key) {
  std::optional<std::string> found;
  std::string_view current;
  bool in_group = group.empty();
  while (!ini.empty()) {
    const size_t nl = ini.find('\n');
    const std::string_view line = trim(ini.substr(0, nl));
    ini = nl == std::string_view::npos ? std::string_view{} : ini.substr(nl + 1);
    if (line.empty() || line.front() == '#' || line.front() == ';') continue;
    if (line.front() == '[' && line.back() == ']') {
      current = line.substr(1, line.size() - 2);
      in_group = current == group;
      continue;
    }
    if (!in_group) continue;
    const size_t eq = line.find('=');
    if (eq == std::string_view::npos) continue;
    std::string_view k = trim(line.substr(0, eq));
    if (const size_t flag = k.find("[$"); flag != std::string_view::npos) k = trim(k.substr(0, flag));  // key[$e]
    if (k == key) found = std::string(trim(line.substr(eq + 1)));
  }
  return found;
}

FontDescription parse_qt_font(std::string_view text) {
  FontDescription d;
  const auto f = split(text, ',');
  if (!f.empty() && !f[0].empty()) d.family = f[0];
  const float pt = f.size() > 1 ? std::strtof(f[1].c_str(), nullptr) : -1.0f;
  const float px = f.size() > 2 ? std::strtof(f[2].c_str(), nullptr) : -1.0f;
  if (pt > 0.0f) d.size_pt = pt;
  else if (px > 0.0f) d.size_pt = px * 72.0f / 96.0f;
  if (f.size() > 4) {
    const int weight = std::atoi(f[4].c_str());
    d.bold = weight <= 99 ? weight >= 63 : weight >= 600;  // Qt 5 scale (0..99) or Qt 6 (100..900)
  }
  return d;
}

std::optional<std::string> xsettings_string(std::span<const unsigned char> data, std::string_view name) {
  if (data.size() < 12) return std::nullopt;
  const bool msb = data[0] == 1;
  auto u16 = [&](size_t at) -> uint32_t {
    return msb ? (uint32_t{data[at]} << 8) | data[at + 1] : (uint32_t{data[at + 1]} << 8) | data[at];
  };
  auto u32 = [&](size_t at) -> uint32_t {
    return msb ? (uint32_t{data[at]} << 24) | (uint32_t{data[at + 1]} << 16) | (uint32_t{data[at + 2]} << 8) | data[at + 3]
               : (uint32_t{data[at + 3]} << 24) | (uint32_t{data[at + 2]} << 16) | (uint32_t{data[at + 1]} << 8) | data[at];
  };
  auto pad4 = [](size_t n) { return (n + 3) & ~size_t{3}; };
  const uint32_t count = u32(8);
  size_t at = 12;
  for (uint32_t i = 0; i < count; ++i) {
    if (at + 4 > data.size()) return std::nullopt;
    const unsigned type = data[at];
    const size_t name_len = u16(at + 2);
    at += 4;
    if (at + pad4(name_len) + 4 > data.size()) return std::nullopt;
    const std::string_view setting(reinterpret_cast<const char*>(data.data() + at), name_len);
    at += pad4(name_len) + 4;  // name, last-change serial
    switch (type) {
      case 0: at += 4; break;  // integer
      case 1: {                // string
        if (at + 4 > data.size()) return std::nullopt;
        const size_t len = u32(at);
        at += 4;
        if (at + len > data.size()) return std::nullopt;
        if (setting == name) return std::string(reinterpret_cast<const char*>(data.data() + at), len);
        at += pad4(len);
        break;
      }
      case 2: at += 8; break;  // colour
      default: return std::nullopt;
    }
  }
  return std::nullopt;
}

FrameDecor mutter_frame_decor(std::string_view decoration_layout, std::string_view font_name, float scale) {
  FrameDecor d;
  // GTK's defaults when no settings manager publishes these (as in a bare X session).
  ButtonLayout layout = parse_gtk_button_layout(decoration_layout.empty() ? "menu:minimize,maximize,close"
                                                                          : decoration_layout);
  // GTK 4 frames show no window menu button for "menu"/"appmenu" (the frames don't
  // own the client's menu); "icon" shows the window icon.
  auto drawn = [](std::vector<std::string> names) {
    std::erase_if(names, [](const std::string& n) { return n == "menu" || n == "appmenu"; });
    return names;
  };
  d.layout = {drawn(layout.left), drawn(layout.right)};
  const FontDescription font = parse_pango_font(font_name.empty() ? "Sans 10" : font_name);
  d.style.font_family = font.family;
  d.style.bold = true;  // header bar titles are bold whatever the font's weight
  d.style.size_px = pt_to_px(font.size_pt, scale);
  d.style.align = TitleAlign::Center;
  d.style.shadow = false;
  d.style.color = {0.18f, 0.19f, 0.20f};  // Adwaita's (light) until the bar is sampled
  d.button_pitch = 0.86f;
  d.edge_margin = 0.12f;
  return d;
}

std::optional<Rgb> kde_color(std::string_view ini, std::string_view group, std::string_view key) {
  const auto v = ini_value(ini, group, key);
  if (!v) return std::nullopt;
  const auto rgb = split(*v, ',');
  if (rgb.size() < 3) return std::nullopt;
  float c[3];
  for (int i = 0; i < 3; ++i) {
    char* end = nullptr;
    const long n = std::strtol(rgb[static_cast<size_t>(i)].c_str(), &end, 10);
    if (end == rgb[static_cast<size_t>(i)].c_str() || n < 0 || n > 255) return std::nullopt;
    c[i] = static_cast<float>(n) / 255.0f;
  }
  return Rgb{c[0], c[1], c[2]};
}

Rgb adwaita_titlebar_color(std::string_view color_scheme, int shell_major) {
  // Measured on Mutter's frames (active window): GNOME 46 #dddad6, GNOME 48 and 51 white.
  // The dark one is libadwaita's header bar colour (see docs/platform-notes.md).
  if (color_scheme == "prefer-dark") return {48 / 255.0f, 48 / 255.0f, 48 / 255.0f};
  if (shell_major > 0 && shell_major <= 46) return {221 / 255.0f, 218 / 255.0f, 214 / 255.0f};
  return {1.0f, 1.0f, 1.0f};
}

float mutter_corner_radius(int shell_major) {
  // Measured: GNOME 46 12 px (Adwaita's window radius there; 8 left the frame's anti-aliased
  // outline under the strip), GNOME 48 and 51 16 px (see docs/platform-notes.md).
  return shell_major > 0 && shell_major <= 46 ? 12.0f : 16.0f;
}

float breeze_corner_radius(int plasma_version) {
  // Measured: Plasma 5.27 and 6.8 5 px. On 6.3 Breeze's corner is about 7 px with an
  // anti-aliased outline around it: 10 keeps the strip off both (see docs/platform-notes.md).
  return plasma_version == 603 ? 10.0f : 5.0f;
}

int parse_major_minor(std::string_view line) {
  for (size_t i = 0; i < line.size(); ++i) {
    if (!std::isdigit(static_cast<unsigned char>(line[i]))) continue;
    int major = 0, minor = 0;
    for (; i < line.size() && std::isdigit(static_cast<unsigned char>(line[i])); ++i) major = major * 10 + (line[i] - '0');
    if (i + 1 < line.size() && line[i] == '.' && std::isdigit(static_cast<unsigned char>(line[i + 1])))
      for (++i; i < line.size() && std::isdigit(static_cast<unsigned char>(line[i])); ++i) minor = minor * 10 + (line[i] - '0');
    return major * 100 + minor;
  }
  return 0;
}

FrameDecor kwin_frame_decor(std::string_view kwinrc, std::string_view kdeglobals, std::string_view breezerc,
                            float scale, int desktops, std::string_view color_scheme, int plasma_version) {
  FrameDecor d;
  // Plasma's defaults (kwin's kdecoration settings).
  const std::string left = ini_value(kwinrc, "org.kde.kdecoration2", "ButtonsOnLeft").value_or("MS");
  const std::string right = ini_value(kwinrc, "org.kde.kdecoration2", "ButtonsOnRight").value_or("HIAX");
  const ButtonLayout layout = parse_kwin_button_layout(left, right);
  // Context help shows only for windows that offer it, the application menu only with a
  // global menu, "on all desktops" only with more than one desktop.
  auto drawn = [desktops](std::vector<std::string> names) {
    std::erase_if(names, [desktops](const std::string& n) {
      return n == "help" || n == "appmenu" || (n == "all-desktops" && desktops <= 1);
    });
    return names;
  };
  d.layout = {drawn(layout.left), drawn(layout.right)};
  std::string font = ini_value(kdeglobals, "WM", "activeFont").value_or("");
  if (font.empty()) font = ini_value(kdeglobals, "General", "font").value_or("Noto Sans,10,-1,5,50,0,0,0,0,0");
  const FontDescription f = parse_qt_font(font);
  d.style.font_family = f.family;
  d.style.bold = f.bold;
  d.style.size_px = pt_to_px(f.size_pt, scale);
  d.style.shadow = false;
  const std::string align = ini_value(breezerc, "Windeco", "TitleAlignment").value_or("AlignCenterFullWidth");
  d.style.align = align == "AlignLeft" ? TitleAlign::Left : align == "AlignRight" ? TitleAlign::Right : TitleAlign::Center;
  // KWin's decoration palette: header colours when the scheme has them, else [WM].
  auto titlebar = [](std::string_view ini, bool foreground) -> std::optional<Rgb> {
    if (auto c = kde_color(ini, "Colors:Header", foreground ? "ForegroundNormal" : "BackgroundNormal")) return c;
    return kde_color(ini, "WM", foreground ? "activeForeground" : "activeBackground");
  };
  auto resolve = [&](bool foreground, Rgb breeze_light) {
    if (auto c = titlebar(kdeglobals, foreground)) return *c;
    if (auto c = titlebar(color_scheme, foreground)) return *c;
    return breeze_light;
  };
  d.style.color = resolve(true, {35 / 255.0f, 38 / 255.0f, 41 / 255.0f});
  d.bar_color = resolve(false, {222 / 255.0f, 224 / 255.0f, 226 / 255.0f});
  d.text_color_from_bar = false;
  d.button_pitch = 0.86f;
  d.edge_margin = 0.1f;
  d.corner_radius = breeze_corner_radius(plasma_version);
  return d;
}

namespace {

/// Plasma's version (kwin's, which matches it), major * 100 + minor; 0 when unknown. Asked once.
int plasma_version() {
  static const int version = [] {
#ifndef _WIN32
    for (const char* cmd : {"kwin_wayland --version 2>/dev/null", "kwin_x11 --version 2>/dev/null",
                            "plasmashell --version 2>/dev/null"}) {
      if (FILE* p = ::popen(cmd, "r")) {
        char line[128] = {};
        const bool got = std::fgets(line, sizeof line, p) != nullptr;
        ::pclose(p);
        if (const int v = got ? parse_major_minor(line) : 0; v > 0) return v;  // "kwin 6.3.6"
      }
    }
#endif
    return 0;
  }();
  return version;
}

}  // namespace

FrameDecor load_kwin_frame_decor(float scale, int desktops) {
  const auto dir = config_dir();
  const std::string kdeglobals = read_file(dir / "kdeglobals");
  // The scheme file, for colours kdeglobals lacks (Plasma copies them there when a scheme
  // is applied, but a fresh account may have only the scheme's name, or nothing).
  const std::string name = ini_value(kdeglobals, "General", "ColorScheme").value_or("BreezeLight");
  std::string scheme;
  std::filesystem::path data_home = env("XDG_DATA_HOME");
  if (data_home.empty()) data_home = std::filesystem::path(env("HOME")) / ".local/share";
  std::string data_dirs = env("XDG_DATA_DIRS");
  if (data_dirs.empty()) data_dirs = "/usr/local/share:/usr/share";
  std::vector<std::filesystem::path> dirs = {data_home};
  for (const auto& d : split(data_dirs, ':'))
    if (!d.empty()) dirs.emplace_back(d);
  for (const auto& d : dirs) {
    scheme = read_file(d / "color-schemes" / (name + ".colors"));
    if (!scheme.empty()) break;
  }
  return kwin_frame_decor(read_file(dir / "kwinrc"), kdeglobals, read_file(dir / "breezerc"), scale, desktops, scheme,
                          plasma_version());
}

std::vector<Rect> frame_button_rects(const Rect& title, const FrameDecor& decor) {
  std::vector<Rect> out;
  if (title.h <= 0) return out;
  const int pitch = std::max(1, static_cast<int>(std::lround(title.h * decor.button_pitch)));
  const int margin = static_cast<int>(std::lround(title.h * decor.edge_margin));
  const int spacer = static_cast<int>(std::lround(title.h * 0.3f));
  int x = title.x + margin;
  for (const auto& name : decor.layout.left) {
    if (name == "spacer") { x += spacer; continue; }
    out.push_back({x, title.y, pitch, title.h});
    x += pitch;
  }
  x = title.right() - margin;
  for (auto it = decor.layout.right.rbegin(); it != decor.layout.right.rend(); ++it) {
    if (*it == "spacer") { x -= spacer; continue; }
    x -= pitch;
    out.push_back({x, title.y, pitch, title.h});
  }
  return out;
}

Rgb contrast_text_color(std::span<const Rgb> bar_rows) {
  if (bar_rows.empty()) return {1.0f, 1.0f, 1.0f};
  float sum = 0.0f;
  for (const Rgb& c : bar_rows) sum += 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
  return sum / static_cast<float>(bar_rows.size()) > 0.5f ? Rgb{0.18f, 0.19f, 0.20f} : Rgb{0.96f, 0.96f, 0.96f};
}

std::vector<Rgb> title_bar_rows(std::span<const Rgb> pixels, int width, int height) {
  if (width <= 0 || height <= 0 || pixels.size() < static_cast<size_t>(width) * height) return {};
  auto brightness = [](const Rgb& c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; };
  std::vector<Rgb> rows(static_cast<size_t>(height));
  std::vector<Rgb> row(static_cast<size_t>(width));
  for (int y = 0; y < height; ++y) {
    const auto start = pixels.begin() + static_cast<std::ptrdiff_t>(y) * width;
    std::copy(start, start + width, row.begin());
    auto mid = row.begin() + width / 2;
    std::nth_element(row.begin(), mid, row.end(),
                     [&](const Rgb& a, const Rgb& b) { return brightness(a) < brightness(b); });
    rows[static_cast<size_t>(y)] = *mid;
  }
  return rows;
}

}  // namespace captionfx
