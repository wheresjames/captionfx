#include <captionfx/status.hpp>

#include <cmath>
#include <cstdio>
#include <sstream>

namespace captionfx {

std::string json_escape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 2);
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20 || c == 0x7f) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out += ch;  // UTF-8 passes through unchanged
        }
    }
  }
  return out;
}

namespace {

std::string str(std::string_view s) { return "\"" + json_escape(s) + "\""; }
const char* boolean(bool b) { return b ? "true" : "false"; }

std::string number(float v) {
  if (!std::isfinite(v)) return "0";
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(v));
  return buf;
}

std::string rect(const Rect& r) {
  std::ostringstream o;
  o << "{\"x\": " << r.x << ", \"y\": " << r.y << ", \"w\": " << r.w << ", \"h\": " << r.h << "}";
  return o.str();
}

}  // namespace

std::string status_json(const Status& s) {
  std::ostringstream o;
  o << "{\n";
  o << "  \"version\": " << str(s.version) << ",\n";
  o << "  \"pid\": " << s.pid << ",\n";
  o << "  \"config\": " << str(s.config_path) << ",\n";
  o << "  \"enabled\": " << boolean(s.enabled) << ",\n";
  o << "  \"visible\": " << boolean(s.visible) << ",\n";
  o << "  \"focused_app\": " << str(s.focused_app) << ",\n";
  if (s.target) {
    const StatusTarget& t = *s.target;
    o << "  \"target\": {\n";
    o << "    \"id\": " << t.id << ",\n";
    o << "    \"app\": " << str(t.app) << ",\n";
    o << "    \"title\": " << str(t.title) << ",\n";
    o << "    \"strip\": " << rect(t.strip) << ",\n";
    o << "    \"scale\": " << number(t.scale) << ",\n";
    o << "    \"csd\": " << boolean(t.csd) << ",\n";
    o << "    \"recreated\": " << boolean(t.recreated) << ",\n";
    o << "    \"title_area\": " << rect(t.title_area) << ",\n";
    o << "    \"corner_radius\": " << t.corner_radius << ",\n";
    o << "    \"holes\": [";
    for (size_t i = 0; i < t.holes.size(); ++i) o << (i ? ", " : "") << rect(t.holes[i]);
    o << "]\n";
    o << "  },\n";
  } else {
    o << "  \"target\": null,\n";
  }
  o << "  \"effect\": " << str(s.effect) << ",\n";
  o << "  \"fallback\": " << boolean(s.fallback) << ",\n";
  o << "  \"effect_status\": " << str(s.effect_status) << ",\n";
  o << "  \"fps\": " << number(s.fps) << ",\n";
  o << "  \"render_ms\": " << number(s.render_ms) << ",\n";
  o << "  \"text\": " << str(s.text) << ",\n";
  o << "  \"text_is_song\": " << boolean(s.text_is_song) << ",\n";
  o << "  \"now_playing\": " << str(s.now_playing) << ",\n";
  o << "  \"audio\": " << str(s.audio) << ",\n";
  o << "  \"overlay\": " << str(s.overlay) << ",\n";
  o << "  \"displays\": [";
  for (size_t i = 0; i < s.displays.size(); ++i) {
    const StatusDisplay& d = s.displays[i];
    o << (i ? ",\n" : "\n") << "    {\"name\": " << str(d.name) << ", \"enabled\": " << boolean(d.enabled)
      << ", \"visible\": " << boolean(d.visible) << ", \"rect\": " << rect(d.rect) << ", \"fps\": " << number(d.fps)
      << ", \"render_ms\": " << number(d.render_ms) << ", \"docked\": " << boolean(d.docked)
      << ", \"reserved\": " << boolean(d.reserved) << ", \"positioned\": " << boolean(d.positioned)
      << ", \"text\": " << str(d.text)
      << ", \"reason\": " << str(d.reason) << "}";
  }
  o << (s.displays.empty() ? "],\n" : "\n  ],\n");
  if (const auto& w = s.settings_window) {
    o << "  \"settings_window\": {\"page\": " << str(w->page) << ", \"rect\": " << rect(w->rect)
      << ", \"fits\": " << boolean(w->fits) << ", \"options_enabled\": " << boolean(w->options_enabled) << "},\n";
  } else {
    o << "  \"settings_window\": null,\n";
  }
  const auto& m = s.mood;
  o << "  \"analysis\": " << str(s.analysis) << ",\n";
  o << "  \"mood\": {\"excite\": " << number(m.excite) << ", \"energy\": " << number(m.energy)
    << ", \"brightness\": " << number(m.brightness) << ", \"roughness\": " << number(m.roughness)
    << ", \"punch\": " << number(m.punch) << ", \"pulse\": " << number(m.pulse) << ", \"tempo\": " << number(m.tempo)
    << ", \"tempo_confidence\": " << number(m.tempo_confidence) << ", \"speech\": " << number(m.speech)
    << ", \"build\": " << number(m.build) << ", \"sections\": " << m.sections << ", \"drops\": " << m.drops << "}\n";
  o << "}\n";
  return o.str();
}

}  // namespace captionfx
