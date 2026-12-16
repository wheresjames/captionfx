#pragma once

/**
 * @file overlay.hpp
 * @brief Platform overlay that tracks the focused window and shows frames over its title bar.
 */

#include <captionfx/config.hpp>
#include <captionfx/geometry.hpp>
#include <captionfx/surface.hpp>
#include <captionfx/title_style.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace captionfx {

/// The window currently being decorated.
struct TargetInfo {
  unsigned long id = 0;  ///< Native window handle.
  Rect strip;            ///< Where the overlay goes, device pixels.
  float scale = 1.0f;
  std::string app_id;
  std::string title;
  bool csd = false;
  /// Set when the title bar is recreated: style of the WM's title text, where the
  /// text goes, and the buttons to leave visible (all strip-relative).
  std::optional<TitleStyle> title_style;
  Rect title_area;
  std::vector<Rect> holes;
  /// The native title bar's background per row (top first), sampled from the WM's own
  /// drawing; empty when it could not be read (no compositor, no separate title window).
  std::vector<Rgb> bar_rows;
  /// The window's rounded top corners where the strip reaches them (device px; 0: square).
  int corner_radius_left = 0;
  int corner_radius_right = 0;
  friend bool operator==(const TargetInfo&, const TargetInfo&) = default;
};

/// Where the desktop shell puts the desktop widget it draws (OverlayBackend::present_widget).
struct ShellWidgetPlace {
  Rect rect;  ///< Logical px on the desktop: its place (floating), or its size and screen (docked).
  WidgetDock dock = WidgetDock::None;
  bool reserve_space = false;  ///< Docked: keep maximized windows out of its strip.
  bool on_top = true;          ///< Above the windows (floating; docked always is).
  bool click_through = false;
  bool hide_fullscreen = true;
  friend bool operator==(const ShellWidgetPlace&, const ShellWidgetPlace&) = default;
};

class OverlayBackend {
 public:
  virtual ~OverlayBackend() = default;

  /// File descriptor to poll for backend events, or -1.
  [[nodiscard]] virtual int event_fd() const = 0;
  /// Drains pending events without blocking.
  virtual void process_events() = 0;

  virtual void set_policy(const OverlayPolicy& policy) = 0;
  /// Re-reads focus and geometry; nullopt when nothing should be decorated.
  virtual std::optional<TargetInfo> update_target() = 0;
  /// Shows surface (sized like target.strip) over the target.
  virtual void present(const Surface& surface, const TargetInfo& target, float opacity) = 0;
  virtual void hide() = 0;

  /// WM_CLASS (or equivalent) of the focused window, even when it isn't decorated.
  [[nodiscard]] virtual std::string focused_app_id() const = 0;
  /// Device-pixel ratio of the desktop.
  [[nodiscard]] virtual float scale() const = 0;
  /// Diagnostics such as a missing compositor.
  [[nodiscard]] virtual std::string status() const = 0;

  // A backend that also shows CaptionFX's menu (the GNOME Shell extension's top-bar
  // menu, where GNOME has no tray) hands the menu's commands over here.
  /// The backend shows a menu, so the app needs no tray icon or startup window.
  [[nodiscard]] virtual bool provides_menu() const { return false; }
  /// Commands chosen in that menu since the last call: "toggle", "settings", "quit".
  virtual std::vector<std::string> take_commands() { return {}; }
  /// Whether the effect is enabled, for the menu's switch.
  virtual void show_enabled(bool) {}

  // A backend whose shell can draw the desktop widget itself (the GNOME Shell extension):
  // then it is not a CaptionFX window, so it can never take keyboard focus from the window being
  // decorated (Wayland compositors give new windows focus whatever they ask for). The shell
  // moves and resizes it, and reports that as the command "widget-placed x y w h".
  /// The shell draws the widget: present_widget() works.
  [[nodiscard]] virtual bool hosts_widget() const { return false; }
  /// Shows a frame of the widget: width x height premultiplied ARGB32 pixels, rows
  /// stride_px pixels apart, with what is needed to place it.
  virtual void present_widget(std::span<const std::uint32_t> /*pixels*/, int /*width*/, int /*height*/,
                              int /*stride_px*/, const ShellWidgetPlace& /*place*/) {}
  virtual void hide_widget() {}
  /// Where the shell put it (logical px), once it has said.
  [[nodiscard]] virtual std::optional<Rect> widget_rect() const { return std::nullopt; }
};

/// Opens the default overlay backend for this session, or null with error set.
std::unique_ptr<OverlayBackend> make_overlay_backend(std::string* error);

}  // namespace captionfx
