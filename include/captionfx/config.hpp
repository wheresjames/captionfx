#pragma once

/**
 * @file config.hpp
 * @brief User settings and their TOML file representation.
 */

#include <captionfx/engine.hpp>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace captionfx {

enum class TitleSource {
  None,        ///< Never draw text.
  Window,      ///< Active window title.
  NowPlaying,  ///< MPRIS track only.
  Auto,        ///< Now playing when available, otherwise the window title.
  SongThenWindow,  ///< Each new song for a few seconds (song_title_seconds), then the window title.
};

std::string_view to_string(TitleSource source);
TitleSource title_source_from_string(std::string_view text);

/// Per-window placement rules shared by every overlay backend.
struct OverlayPolicy {
  /// Also decorate windows without a window-manager title bar (Chrome, Electron, GTK
  /// header bars). Off by default: such apps fill that strip with tabs, menus or
  /// buttons. Apps listed in app_heights are decorated either way.
  bool decorate_csd = false;
  int csd_height = 36;          ///< Logical px used when the app draws its own title bar.
  /// Fill the whole WM title area and redraw the title in the WM's font, leaving
  /// the real buttons visible through holes.
  bool recreate_title_bar = true;
  /// Soft dark halo behind the redrawn title so it stays readable over bright effects.
  bool title_halo = true;
  /// How the effect meets the icon and buttons (with the plain overlay, the fade
  /// modes soften the strip's ends instead).
  ButtonEdge button_edge = ButtonEdge::FadeBefore;
  int button_fade = 24;  ///< Logical px of the fade (fade_before span, fade_under lead-in, plain-overlay ends).
  bool avoid_buttons = true;    ///< Leave the button areas uncovered.
  int button_margin_left = 32;  ///< Logical px left uncovered at the left end.
  int button_margin_right = 120;
  bool hide_fullscreen = true;
  /// Rounded top corners of a recreated title bar, logical px; -1: the window manager's
  /// own (GNOME and KDE round them, xfwm4's default theme does not).
  int corner_radius = -1;
  std::vector<std::string> exclude = {"xfce4-panel", "xfdesktop", "xfce4-notifyd", "plank"};
  std::map<std::string, int> app_heights;  ///< WM_CLASS -> title height override (0 = hide).

  friend bool operator==(const OverlayPolicy&, const OverlayPolicy&) = default;
};

/// Where the desktop widget sits.
enum class WidgetDock {
  None,    ///< Floating, wherever it was put.
  Top,     ///< Full width at the top of its screen's work area.
  Bottom,  ///< Full width at the bottom.
};
std::string_view to_string(WidgetDock dock);
std::optional<WidgetDock> widget_dock_from_string(std::string_view text);

/// What the desktop widget draws behind the effect.
enum class WidgetBackground {
  Transparent,  ///< Nothing: the effect over the desktop (needs a compositor).
  Panel,        ///< A dark rounded panel.
};
std::string_view to_string(WidgetBackground background);
std::optional<WidgetBackground> widget_background_from_string(std::string_view text);

/// [widget]: a small window showing the effect, floating or docked at a screen edge.
struct WidgetSettings {
  bool enabled = false;
  WidgetDock dock = WidgetDock::None;
  /// Docked: keep other windows out of its strip (X11 struts; Windows app bars).
  bool reserve_space = true;
  std::string screen;  ///< The screen's name (QScreen::name()); empty: the primary screen.
  int x = -1;          ///< Floating position, logical px on the virtual desktop; -1: not placed yet.
  int y = -1;
  int width = 360;     ///< Logical px (docked: the screen's width instead).
  int height = 48;
  bool always_on_top = true;
  bool click_through = false;  ///< Clicks go to the windows underneath (move it from the settings).
  bool show_song = true;       ///< The song playing, over the effect.
  WidgetBackground background = WidgetBackground::Panel;
  float opacity = 1.0f;
  bool hide_fullscreen = true;  ///< Hidden while a fullscreen window is active on its screen.

  friend bool operator==(const WidgetSettings&, const WidgetSettings&) = default;
};

/// [tray]: the effect drawn in CaptionFX's tray icon (the menu bar item on macOS).
struct TraySettings {
  bool animate = false;
  int fps = 10;      ///< Tray icons are slow to update (each frame goes to the panel over D-Bus).
  int width = 120;   ///< macOS menu bar item width, pt (unused elsewhere).

  friend bool operator==(const TraySettings&, const TraySettings&) = default;
};

struct Config {
  // [general]
  /// The master switch for every display; [titlebar] enabled switches the title bar alone.
  bool enabled = true;
  float opacity = 0.85f;
  int fps = 60;
  TitleSource title_source = TitleSource::SongThenWindow;
  float song_title_seconds = 6.0f;  ///< How long SongThenWindow shows a new song.
  bool song_title_after_pause = true;  ///< SongThenWindow also shows the song when it resumes.
  bool start_at_login = false;
  bool hide_when_silent = false;
  // [effect]
  EffectSettings effect;
  // [audio]
  bool audio_enabled = true;
  std::string audio_device;  ///< Empty: monitor of the default output.
  float sensitivity = 1.0f;
  // [overlay] and [apps]
  OverlayPolicy overlay;
  // [titlebar], [widget], [tray]: where the effect is shown.
  bool titlebar_enabled = true;  ///< Not offered on macOS (no title bars to draw on).
  WidgetSettings widget;
  TraySettings tray;

  friend bool operator==(const Config&, const Config&) = default;
};

/// $XDG_CONFIG_HOME/captionfx/config.toml (or ~/.config/...).
std::filesystem::path default_config_path();

/// Parses TOML text. Unknown keys and malformed lines are reported in warnings and skipped.
Config parse_config(std::string_view text, std::vector<std::string>* warnings = nullptr);
std::string serialize_config(const Config& config);

/// Missing files yield defaults; returns false only when an existing file cannot be read.
bool load_config(const std::filesystem::path& path, Config& out,
                 std::vector<std::string>* warnings = nullptr);
/// Writes atomically (temp file + rename), creating parent directories.
bool save_config(const std::filesystem::path& path, const Config& config,
                 std::string* error = nullptr);

}  // namespace captionfx
