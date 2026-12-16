#pragma once

/**
 * @file status.hpp
 * @brief The running instance's state as reported by `captionfx --status`.
 *
 * A plain snapshot, filled in by the controller and printed as JSON. Useful in bug
 * reports, and what the automated checks read on every platform.
 */

#include <captionfx/rect.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace captionfx {

struct StatusTarget {
  unsigned long id = 0;  ///< Native window handle.
  std::string app;
  std::string title;
  Rect strip;            ///< Where the overlay is drawn, device pixels.
  float scale = 1.0f;
  bool csd = false;      ///< The app draws its own title bar.
  bool recreated = false;  ///< The title bar is recreated (title text and button holes).
  Rect title_area;         ///< Strip-relative; empty unless recreated.
  std::vector<Rect> holes;  ///< Strip-relative areas left clear (window buttons).
  int corner_radius = 0;    ///< Rounded top corners cut out of the strip (device px; 0: square).
};

/// One place the effect is shown: the title bar, the desktop widget, the tray icon.
struct StatusDisplay {
  std::string name;      ///< "titlebar", "widget", "tray".
  bool enabled = false;  ///< Switched on in the settings (and by the master switch).
  bool visible = false;  ///< Showing the effect right now.
  Rect rect;             ///< Where, device px (the tray: its icon's size only).
  float fps = 0.0f;      ///< Frames drawn during the last second.
  float render_ms = 0.0f;
  bool docked = false;   ///< The widget: docked at a screen edge.
  bool reserved = false; ///< The widget: other windows are kept out of its strip.
  bool positioned = true; ///< rect is where it really is (Wayland compositors place windows themselves).
  std::string text;      ///< Text drawn over the effect ("" when none).
  std::string reason;    ///< Why it is off or can't run ("" when it is fine).
};

/// The settings window, while it is open (for tests: which page shows, and whether it fits).
struct StatusSettingsWindow {
  std::string page;             ///< "displays/widget": tab, and sub-tab if it has them.
  Rect rect;                    ///< Where, device px.
  bool fits = true;             ///< The page shows whole: no scroll bars.
  bool options_enabled = true;  ///< A display's page: its options can be changed (it is on).
};

struct Status {
  std::string version;
  long pid = 0;
  std::string config_path;
  bool enabled = true;
  bool visible = false;      ///< The overlay is shown right now.
  std::string focused_app;   ///< Of the focused window, decorated or not.
  std::optional<StatusTarget> target;  ///< The decorated window, if any.
  std::string effect;        ///< Shader effect id, or "classic".
  bool fallback = false;     ///< The built-in stand-in is drawn instead of the shader.
  std::string effect_status;
  float fps = 0.0f;
  float render_ms = 0.0f;
  std::string text;          ///< Title text shown on the strip ("" when none).
  bool text_is_song = false;
  std::string now_playing;
  std::string audio;
  std::string overlay;
  std::string analysis;  ///< Which mood parts are analysed ("mood tempo", "none").
  std::vector<StatusDisplay> displays;
  std::optional<StatusSettingsWindow> settings_window;  ///< Only while it is open.
  struct Mood {
    float energy = 0, brightness = 0, roughness = 0, punch = 0, pulse = 0;  ///< Slow values.
    float tempo = 0, tempo_confidence = 0, speech = 0, build = 0;
    int sections = 0, drops = 0;
    float excite = 0;
  } mood;
};

/// Pretty-printed JSON object (UTF-8, ends with a newline).
std::string status_json(const Status& status);

/// Escapes s as the contents of a JSON string (without the quotes).
std::string json_escape(std::string_view s);

}  // namespace captionfx
