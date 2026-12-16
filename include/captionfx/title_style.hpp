#pragma once

/**
 * @file title_style.hpp
 * @brief How the window manager draws title text, so CaptionFX can redraw it to match.
 */

#include <captionfx/color.hpp>
#include <captionfx/rect.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace captionfx {

enum class TitleAlign { Left, Center, Right };

/// How the effect meets the window icon and the title-bar buttons.
enum class ButtonEdge {
  Holes,       ///< Run up to them with exact cut-outs.
  Stop,        ///< End a few pixels before each button group.
  FadeUnder,   ///< Fade to transparent across the button groups (buttons stay crisp).
  FadeBefore,  ///< Fade to transparent over a fixed width before each group.
};
std::string_view to_string(ButtonEdge edge);
ButtonEdge button_edge_from_string(std::string_view text);

struct TitleStyle {
  std::string font_family = "Sans";
  bool bold = true;
  float size_px = 12.0f;     ///< Device pixels (Pango points converted at the desktop DPI).
  TitleAlign align = TitleAlign::Center;
  Rgb color{1.0f, 1.0f, 1.0f};
  bool shadow = false;       ///< WM draws a drop shadow under the title.
  int h_offset = 0;          ///< Device px added to the aligned position.
  int v_offset = 0;          ///< Device px added to the vertically centred position.

  friend bool operator==(const TitleStyle&, const TitleStyle&) = default;
};

/// Parses a Pango font description such as "Sans Bold 9" (size in points).
struct FontDescription {
  std::string family = "Sans";
  bool bold = false;
  float size_pt = 10.0f;
};
FontDescription parse_pango_font(std::string_view text);

/// Value of `key` in an xfconf channel XML file (<property name="key" ... value="..."/>).
std::optional<std::string> xfconf_value(std::string_view xml, std::string_view key);
/// Value of `key` in an xfwm4 themerc ("key=value" lines).
std::optional<std::string> themerc_value(std::string_view themerc, std::string_view key);

/**
 * Reads the xfwm4 title style from ~/.config/xfce4/xfconf/.../xfwm4.xml and the
 * active theme's themerc, applying xfwm4's defaults for anything missing.
 * scale is the desktop device-pixel ratio (Xft.dpi / 96).
 */
TitleStyle load_xfwm4_title_style(float scale);

/**
 * The title bar's background, one colour per row (top first), from a capture of the
 * WM's title area (row-major, width x height). Each row takes its median pixel by
 * brightness, so the title text and small details (a minority of each row) drop out
 * and gradients or bevels survive. Empty when the capture is empty or malformed.
 */
std::vector<Rgb> title_bar_rows(std::span<const Rgb> pixels, int width, int height);

/// A neutral style for window managers CaptionFX knows nothing about.
TitleStyle default_title_style(int title_height_px);

// ---- Window managers that draw the whole title bar as one surface ---------------------
//
// xfwm4 gives the title area and each button a child window, so their geometry can be
// read from the server. Mutter (GNOME) and KWin (KDE) draw the frame as one surface:
// there the title area comes from _NET_FRAME_EXTENTS and the buttons from the WM's
// button layout, sized from the title bar's height.

/// The buttons on each side of the title, in the order the WM draws them (left to
/// right), named as in GTK ("close", "minimize", "maximize", "icon", "menu",
/// "spacer", ...).
struct ButtonLayout {
  std::vector<std::string> left;
  std::vector<std::string> right;
  friend bool operator==(const ButtonLayout&, const ButtonLayout&) = default;
};

/// GTK's gtk-decoration-layout or GNOME's button-layout, e.g. "menu:minimize,maximize,close"
/// (surrounding quotes, as gsettings prints them, are ignored).
ButtonLayout parse_gtk_button_layout(std::string_view text);

/**
 * KWin's ButtonsOnLeft / ButtonsOnRight letters: M menu, S on all desktops, H help,
 * I minimize, A maximize, X close, F keep above, B keep below, L shade, N application
 * menu, _ spacer. Unknown letters are dropped.
 */
ButtonLayout parse_kwin_button_layout(std::string_view left, std::string_view right);

/// Value of key in [group] of an INI-style file as KDE writes them (nested groups are
/// written "[A][B]" and named that way here). Later entries win.
std::optional<std::string> ini_value(std::string_view ini, std::string_view group, std::string_view key);

/// A font as QFont::toString() writes it: "Noto Sans,10,-1,5,50,0,0,0,0,0" (Qt 5 weights
/// 0..99) or "...,400,0,..." (Qt 6 weights 100..900). Pixel sizes are converted at 96 dpi.
FontDescription parse_qt_font(std::string_view text);

/// A string setting from the XSETTINGS manager's _XSETTINGS_SETTINGS property bytes,
/// e.g. "Gtk/DecorationLayout". nullopt when absent, not a string, or malformed.
std::optional<std::string> xsettings_string(std::span<const unsigned char> data, std::string_view name);

/// What a single-surface title bar shows and how its buttons are spaced.
struct FrameDecor {
  TitleStyle style;
  ButtonLayout layout;
  float button_pitch = 0.86f;  ///< One button plus spacing, as a fraction of the bar height.
  float edge_margin = 0.12f;   ///< Gap between the outermost button and the bar's end, ditto.
  /// The WM's text colour is unknown: pick dark or light text against the sampled bar.
  bool text_color_from_bar = true;
  /// The active title bar's background when the WM's settings say (KWin's colour scheme).
  /// Wayland gives no pixels to sample, so this is what text-only effects sit on there.
  std::optional<Rgb> bar_color;
  /// The rounded top corners' radius (logical px; 0: square).
  float corner_radius = 0.0f;
  friend bool operator==(const FrameDecor&, const FrameDecor&) = default;
};

/**
 * Mutter's X11 frames (drawn by GTK 4 in mutter-x11-frames). decoration_layout and
 * font_name are the XSETTINGS Gtk/DecorationLayout and Gtk/FontName, empty when there
 * is no settings manager (GTK's defaults then apply, as they do for the frames).
 */
FrameDecor mutter_frame_decor(std::string_view decoration_layout, std::string_view font_name, float scale);

/// The active title bar colour of Mutter's frames (Adwaita) for GNOME's color-scheme
/// setting ("prefer-dark" is dark; "default" and "prefer-light" are light) and GNOME's
/// major version (0: unknown, taken as current).
Rgb adwaita_titlebar_color(std::string_view color_scheme, int shell_major = 0);

/// The corner radius (logical px) of Mutter's title bars for GNOME's major version
/// (0: unknown, taken as current).
float mutter_corner_radius(int shell_major);

/// The corner radius (logical px) to round Breeze title bars by, for Plasma's version as
/// major * 100 + minor (0: unknown, taken as current).
float breeze_corner_radius(int plasma_version);

/// A "name 6.3.6"-style version line as major * 100 + minor; 0 when it has no version.
int parse_major_minor(std::string_view line);

/**
 * KWin with the Breeze decoration, from the contents of kwinrc, kdeglobals and breezerc
 * (empty when missing: Plasma's defaults apply). desktops is the number of virtual
 * desktops (Breeze hides "on all desktops" when there is only one). color_scheme is the
 * scheme file kdeglobals names ([General] ColorScheme), for colours kdeglobals lacks.
 *
 * Title bar colours follow KWin's decoration palette: the scheme's header colours
 * ([Colors:Header] BackgroundNormal / ForegroundNormal) when it has them, else
 * [WM] activeBackground / activeForeground; Breeze Light's when neither file says.
 */
FrameDecor kwin_frame_decor(std::string_view kwinrc, std::string_view kdeglobals, std::string_view breezerc,
                            float scale, int desktops, std::string_view color_scheme = {},
                            int plasma_version = 0);
/// kwin_frame_decor with the files read from $XDG_CONFIG_HOME (or ~/.config), and the colour
/// scheme from ~/.local/share/color-schemes or $XDG_DATA_DIRS/color-schemes; Plasma's version
/// from kwin's (asked once).
FrameDecor load_kwin_frame_decor(float scale, int desktops);

/// A KDE colour ("r,g,b" or "r,g,b,a", 0..255) from [group] key; nullopt when absent or malformed.
std::optional<Rgb> kde_color(std::string_view ini, std::string_view group, std::string_view key);

/// The visible buttons of a single-surface title bar (screen coordinates): one cell of
/// button_pitch * height per button, packed from each end after edge_margin.
std::vector<Rect> frame_button_rects(const Rect& title, const FrameDecor& decor);

/// Title text colour that reads on this bar: dark on light bars, near-white on dark ones.
Rgb contrast_text_color(std::span<const Rgb> bar_rows);

}  // namespace captionfx
