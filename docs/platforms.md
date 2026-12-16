# Platforms

| | Title bar effect | Desktop widget | Tray | Audio | Song titles | Shaders | Text |
|---|---|---|---|---|---|---|---|
| Linux, X11 | X11 overlay | window (dock window with struts when docked) | system tray / StatusNotifierItem | PulseAudio protocol | MPRIS | EGL, OpenGL ES 3 | FreeType |
| KDE Plasma 6, Wayland | KWin script + layer-shell surface | layer-shell surface | StatusNotifierItem | PulseAudio protocol | MPRIS | EGL | FreeType |
| GNOME, Wayland | GNOME Shell extension | drawn by the extension | menu in the top bar | PulseAudio protocol | MPRIS | EGL | FreeType |
| Windows 10/11 | layered window over the DWM frame | window (AppBar when docked) | notification area | WASAPI loopback | system media session | ANGLE (Direct3D 11) | GDI |
| macOS 14.4+ | — | window | menu bar item | Core Audio process tap | MediaRemote, Music, Spotify | CGL, OpenGL 4.1 | Core Text |

The overlay backend is chosen at start. `CAPTIONFX_OVERLAY=x11|kwin|gnome` forces one on
Linux. On a Wayland session whose backend cannot start, CaptionFX falls back to the X11
overlay through Xwayland, which decorates X11 applications only.

## Linux, X11

**Overlay.** An override-redirect, click-through (empty input shape) ARGB window, stacked
directly above the focused window's frame and moved with it (`x11_overlay.cpp`). Frames
are uploaded with MIT-SHM where available, otherwise with `XPutImage`
(`CAPTIONFX_NO_SHM=1` forces the latter). Transparency needs a compositing manager.

**Title bar geometry.**

- **xfwm4 and similar window managers** draw the title area and each button as separate
  child windows of the frame. Their geometry gives the exact title area and buttons.
- **Mutter and KWin** draw the whole frame as one surface. The title area is the top
  frame extent, and the buttons are placed from the button layout setting
  (`Gtk/DecorationLayout` over XSETTINGS, or KWin's `ButtonsOnLeft`/`ButtonsOnRight`).

**Title bar colour.** With a compositor, the title area is read back from the frame
window (`XGetImage`) a moment after focus or geometry changes, then every few seconds; the
per-row median gives the bar's colours.

**Widget.** A Qt window. Docked, it is a dock window (`_NET_WM_WINDOW_TYPE_DOCK`) with
`_NET_WM_STRUT_PARTIAL` reserving its strip. Floating, it is a frameless tool window on
all desktops; the window manager moves and resizes it.

## KDE Plasma on Wayland

Clients cannot see other windows on Wayland. At start CaptionFX writes a small KWin
script to the runtime directory and loads it through `org.kde.kwin.Scripting`. The script
reports the active window (geometry, caption, application, state, output and scale) to
CaptionFX's D-Bus object whenever it changes; the script is unloaded at exit.

**Overlay.** A `wlr-layer-shell` surface on the window's output, in the top layer, with an
empty input region, placed by margins over the title bar. When only the window's position
changes, the surface is moved immediately with the frame it already shows.

**Widget.** A layer-shell surface (LayerShellQt) with no keyboard interactivity, so it
never takes focus. It can be placed at its saved position, and docked with an exclusive
zone. It is never hidden while enabled (see [platform-notes.md](platform-notes.md)).
Without LayerShellQt at build time, or with `CAPTIONFX_WIDGET_LAYERSHELL=0`, the widget is
an ordinary window placed by the compositor.

If the Wayland or D-Bus connection is lost, CaptionFX releases everything and reconnects
every two seconds.

## GNOME on Wayland

CaptionFX installs a GNOME Shell extension (`resources/gnome-shell/`). GNOME loads
extensions at login, so the first install needs a new session. If the extension is
installed but not enabled, CaptionFX enables it through `org.gnome.Shell.Extensions`.

**Protocol.** CaptionFX connects to `$XDG_RUNTIME_DIR/captionfx-shell.sock` (the user's
cache directory when `XDG_RUNTIME_DIR` is unset). The first three messages pass one
memory file each (`SCM_RIGHTS`); these are the frame slots. Then both sides exchange text
lines:

| CaptionFX → shell | Shell → CaptionFX |
|---|---|
| `hello <version>` | `caps <words>` (what the extension supports, e.g. `widget`) |
| `frame <slot> <w> <h> <stride> <window-id> <dx> <dy> <lw> <lh>` | `report` … `end` (the focused window, `window_report.hpp` format) |
| `hide` | `done <slot>` |
| `enabled 0\|1` | `command toggle\|settings\|quit\|widget-off\|widget-placed x y w h` |
| `widget <slot> <w> <h> <stride> <x> <y> <lw> <lh> <dock> <reserve> <ontop> <clickthrough> <hidefullscreen>` | `widget-done <slot>`, `widget-rect <x> <y> <w> <h>` |
| `widget-hide` | |

The title bar frame of a slot is at offset 0 of its file; the desktop widget's frame
follows it at a fixed offset. The parser for the shell's messages is
`ShellMessages` (`protocol.hpp`).

**Overlay.** The extension shows the frames in an actor stacked directly above the focused
window, positioned relative to the window's frame, so the shell moves it with the window.

**Widget.** The extension draws it as a shell actor: floating at its saved position, or
docked below the top bar with its strip reserved through the shell's struts. It is hidden
over fullscreen windows, and the shell handles dragging, resizing and its right-click menu. An
extension that does not announce `caps widget` (one from an older CaptionFX, still loaded
until the next login) leaves the widget to CaptionFX as an ordinary window.

**Menu.** GNOME has no tray; the extension adds CaptionFX's menu to the top bar.

## Windows

**Overlay.** A layered, transparent, non-activating tool window placed over the DWM-drawn
caption and stacked directly above the target (`win32_overlay.cpp`). A `WinEvent` hook on
location changes moves it with the window between frames. The caption buttons come from
`DWMWA_CAPTION_BUTTON_BOUNDS`; the title font and size from the non-client metrics. The
caption's colour is sampled with `PrintWindow`. The process is per-monitor DPI aware (v2).

**Audio.** WASAPI loopback of the default render device (or a named one), following
changes of the default device. While nothing plays, WASAPI delivers no packets, so
silence is fed to the analyser to let it settle.

**Song titles.** The system media session (`GlobalSystemMediaTransportControls`), polled
twice a second.

**Widget.** A tool window. Docked, it is an AppBar (`SHAppBarMessage`), so the shell keeps
maximized windows clear of it. Floating, it answers `WM_NCHITTEST` as a caption with
resize grips, so Windows moves and resizes it.

**Settings and autostart.** `%APPDATA%\captionfx\config.toml`; start at login is a value
in `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.

## macOS

macOS windows have no title bar to fill, so there is no title bar effect. The effect is
shown in the desktop widget and the menu bar item, and CaptionFX runs as an accessory
(no Dock icon).

**Audio.** A private, unmuted, global Core Audio process tap through an aggregate device
(macOS 14.2+). The first start asks for *System Audio Recording* permission; until it is
granted the tap delivers silence.

**Song titles.** MediaRemote through `mediaremote-adapter` (`third_party/`): MediaRemote
answers only Apple's processes since macOS 15.4, so `/usr/bin/perl` loads the adapter's
framework and streams updates as JSON lines. Music and Spotify are also asked directly
through AppleScript, which needs *Automation* permission on first use.

**Shaders.** CGL with an OpenGL 4.1 core context; the GLSL ES sources are adapted by
replacing the version line. Without a GPU, Apple's software renderer is used.

**Settings and autostart.** `~/Library/Application Support/CaptionFX/config.toml`; start at
login is a LaunchAgent, `~/Library/LaunchAgents/com.wheresjames.captionfx.plist`.

## Headless mode

`captionfx --headless` runs the title bar effect without Qt: no tray, settings window,
widget or tray display, configured by `config.toml` (reloaded when it changes) and stopped
with SIGINT or SIGTERM. A build with `CAPTIONFX_WITH_QT=OFF` has only this mode.
