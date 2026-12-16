#pragma once

/**
 * @file window_report.hpp
 * @brief The active window as a compositor plugin reports it (Wayland).
 *
 * On Wayland a client cannot see other windows, so a plugin inside the compositor sends
 * the active window whenever it changes: CaptionFX's KWin script over D-Bus (KDE Plasma),
 * its GNOME Shell extension over a Unix socket (GNOME). Both use this format.
 * The report is plain text, one `key<TAB>value` per line, with `\\`, newline and tab
 * escaped in values as `\\\\`, `\\n` and `\\t`. An empty report means no active window.
 */

#include <captionfx/geometry.hpp>
#include <captionfx/rect.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace captionfx {

struct ReportedWindow {
  std::string id;       ///< The compositor's window id (KWin's internalId, Mutter's window id).
  std::string caption;
  std::string app;      ///< resourceClass.
  Rect frame;           ///< Frame geometry, logical pixels, global coordinates.
  Rect client;          ///< Client geometry (inside the decoration).
  bool fullscreen = false;
  bool minimized = false;
  bool normal = true;   ///< A normal window or dialog (not a panel, desktop, popup...).
  bool decorated = true;  ///< KWin draws a frame (no app-drawn title bar).
  std::string output;   ///< The output it is on.
  Rect output_geometry;  ///< That output, logical pixels, global coordinates.
  float scale = 1.0f;   ///< That output's device-pixel ratio.
  int desktops = 1;     ///< Number of virtual desktops.
  // GNOME: how Mutter draws title bars (its GTK 4 frames follow these settings).
  std::string button_layout;  ///< org.gnome.desktop.wm.preferences button-layout.
  std::string titlebar_font;  ///< The title bar's font (Pango description).
  std::string color_scheme;   ///< org.gnome.desktop.interface color-scheme ("prefer-dark", ...).
  int shell_version = 0;      ///< GNOME Shell's major version (0: not GNOME or unknown).
  bool maximized = false;
  friend bool operator==(const ReportedWindow&, const ReportedWindow&) = default;
};

/// Parses a report; nullopt for an empty one (no active window) or one without an id.
/// Unknown keys are ignored, so the script can grow.
std::optional<ReportedWindow> parse_window_report(std::string_view text);

/// A numeric window id for --status and the overlay's TargetInfo: FNV-1a (64 bit) of
/// the compositor's id string, kept to 53 bits so it survives JSON number parsing.
std::uint64_t report_window_id(std::string_view internal_id);

/// The window as the title-strip logic sees it: device pixels (logical * scale), with the
/// frame extents taken from the difference between frame and client geometry.
WindowFacts report_window_facts(const ReportedWindow& w);

/// Maximized, or as wide as its output (KWin's script cannot tell maximized apart).
bool report_window_maximized(const ReportedWindow& w);

}  // namespace captionfx
