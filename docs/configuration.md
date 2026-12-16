# Configuration

Settings live in one TOML file, written by the settings window and safe to edit by hand.
CaptionFX watches it and applies changes when the file is saved.

| Platform | File |
|---|---|
| Linux | `$XDG_CONFIG_HOME/captionfx/config.toml` (default `~/.config/captionfx/config.toml`) |
| Windows | `%APPDATA%\captionfx\config.toml` |
| macOS | `~/Library/Application Support/CaptionFX/config.toml` |

`captionfx --config PATH` uses another file; each configuration file has its own running
instance. A missing file means defaults. Unknown keys and malformed lines are reported on
standard error and skipped. Numbers outside a key's range are clamped.

The format is a subset of TOML: `[tables]`, `key = value` with strings (basic `"..."` and
literal `'...'`), numbers, booleans, and arrays of strings (on one line or several), with
`#` comments. A UTF-8 byte order mark is ignored. The settings window writes the whole file
anew, without comments added by hand; a symlinked file is written where it points.

## [general]

| Key | Default | Values | Meaning |
|---|---|---|---|
| `enabled` | `true` | bool | Master switch for every display. |
| `opacity` | `0.85` | 0.05–1 | Effect strength. On a recreated title bar it is the effect's opacity over the opaque backdrop; on a plain overlay, the overlay's opacity. |
| `fps` | `60` | 5–240 | Frame rate of the title bar and the widget. |
| `title_source` | `"song_then_window"` | `song_then_window`, `auto`, `now_playing`, `window`, `none` | The text drawn on the strip: each new song for `song_title_seconds` then the window title; the song while one plays, else the window title; the song only; the window title only; nothing. |
| `song_title_seconds` | `6` | 1–60 | How long `song_then_window` shows a new song. |
| `song_title_after_pause` | `true` | bool | `song_then_window` also shows the song again when it resumes after a pause. |
| `start_at_login` | `false` | bool | Start CaptionFX at login. The autostart entry itself is the record (desktop file, Run key, or LaunchAgent). |
| `hide_when_silent` | `false` | bool | Hide every display while nothing is playing. |

## [effect]

| Key | Default | Values | Meaning |
|---|---|---|---|
| `shader` | `"ripple_pool"` | effect id or `.glsl` path | The effect. See [effects.md](effects.md). |
| `classic` | `false` | bool | Draw the original Title Toy (2002) effects instead of `shader`. |
| `colors`, `fade`, `draw` | `"psychedelic"`, `"slow"`, `"bars"` | layer ids (`captionfx-render --list`) | The classic effect's layers while `classic` is on. |
| `favorite` | `["#0d1a80", "#1acce6", "#ffffff"]` | colours | The *My Favorite* colour scheme's stops. |
| `show_title` | `false` | bool | Draw the title text over the effect on a plain overlay. A recreated title bar always shows the title. |
| `draw_background` | `false` | bool | Effects with an optional backdrop draw it; off, only their foreground over the title bar. |
| `title_transition` | `"smoke"` | `smoke`, `fade`, `none` | How the title changes when the song changes. |
| `text_bar` | `"match"` | `match`, `accent`, `custom` | The bar behind effects that only style the title: the native title bar's colours, a dark shade of the accent colour, or `text_bar_color`. |
| `text_bar_color` | `"#29292b"` | colour | Used with `text_bar = "custom"`. |
| `seed` | `1` | 0–2³²−1 | Seed for effects that use randomness. |

## [audio]

| Key | Default | Values | Meaning |
|---|---|---|---|
| `enabled` | `true` | bool | Capture audio. Off, effects run on silence. |
| `device` | `""` | text | Empty: the monitor of the default output, following changes of the default. Linux: a PulseAudio/PipeWire source name. Windows: an output device's name or endpoint id. Ignored on macOS. |
| `sensitivity` | `1.0` | 0.05–20 | Input gain before analysis. |

## [overlay]

| Key | Default | Values | Meaning |
|---|---|---|---|
| `recreate_title_bar` | `true` | bool | Fill the whole title area and redraw the title in the window manager's style, the buttons showing through. Off: a plain translucent strip between the button margins. |
| `title_halo` | `true` | bool | A soft halo behind the redrawn title. |
| `button_edge` | `"fade_before"` | `fade_before`, `fade_under`, `stop`, `holes` | How the effect meets the icon and the buttons: fade out before them, fade out under them, stop before them, or run up to them with cut-outs. On a plain overlay the fade modes soften the strip's ends. |
| `button_fade` | `24` | 0–400 | Width of that fade, logical px. |
| `avoid_buttons` | `true` | bool | Plain overlay: leave the button margins uncovered. |
| `button_margin_left`, `button_margin_right` | `32`, `120` | 0–1000 | Those margins, logical px. |
| `decorate_csd` | `false` | bool | Also decorate applications that draw their own title bar (browsers, Electron, GTK header bars). |
| `csd_height` | `36` | 8–200 | Height decorated on such applications, logical px. |
| `hide_fullscreen` | `true` | bool | No title bar effect over a fullscreen window. |
| `corner_radius` | `-1` | −1–64 | Rounded top corners of a recreated title bar, logical px; −1 follows the window manager. |
| `exclude` | `["xfce4-panel", "xfdesktop", "xfce4-notifyd", "plank"]` | application ids | Never decorated (WM_CLASS on X11, resource class on KDE, WM class on GNOME, executable name on Windows; case-insensitive). |

## [titlebar]

| Key | Default | Meaning |
|---|---|---|
| `enabled` | `true` | Show the effect on the title bar (not offered on macOS). |

## [widget]

| Key | Default | Values | Meaning |
|---|---|---|---|
| `enabled` | `false` | bool | Show the desktop widget. |
| `dock` | `"none"` | `none`, `top`, `bottom` | Floating, or full width at the top or bottom of its screen. |
| `reserve_space` | `true` | bool | Docked: keep maximized windows out of its strip. |
| `screen` | `""` | screen name | Its screen; empty for the primary screen. |
| `x`, `y` | `-1`, `-1` | −1–100000 | Floating position, logical px on the virtual desktop; −1 centres it near the top. |
| `width`, `height` | `360`, `48` | 48–10000, 16–400 | Size, logical px (docked: the screen's width). |
| `always_on_top` | `true` | bool | Above other windows (docked widgets always are). |
| `click_through` | `false` | bool | Clicks go to the windows underneath; it can then only be placed from the settings. |
| `show_song` | `true` | bool | Draw the song playing over the effect. |
| `background` | `"panel"` | `panel`, `transparent` | A dark rounded panel behind the effect, or nothing (needs a compositor). |
| `opacity` | `1.0` | 0.1–1 | The widget's opacity. |
| `hide_fullscreen` | `true` | bool | Hidden while a fullscreen window is active on its screen. |

## [tray]

| Key | Default | Values | Meaning |
|---|---|---|---|
| `animate` | `false` | bool | Draw the effect in the tray icon (menu bar item on macOS). |
| `fps` | `10` | 1–30 | Its frame rate. Each frame is sent to the panel, so a low rate is enough. |
| `width` | `120` | 22–400 | macOS menu bar item width, pt. |

## [shader_params]

Option values of shader effects, one per line, keyed `"<effect>.<option>"`:

```toml
[shader_params]
"ripple_pool.rain" = 1.2
"ripple_pool.pool" = "2"
"neon_sign.tube" = "#ff40a0"
```

Numbers are written bare and everything else quoted. Each effect's options are declared
in its source (see [effects.md](effects.md)).

## [apps]

Title bar height per application (logical px). `0` turns the effect off for that
application. Listing an application that draws its own title bar opts it in even while
`decorate_csd` is off.

```toml
[apps]
"firefox" = 0
"code" = 38
```

## Environment variables

| Variable | Effect |
|---|---|
| `CAPTIONFX_OVERLAY` | `x11`, `kwin` or `gnome`: force a Linux overlay backend (no fallback to X11). |
| `CAPTIONFX_GL=any` | Use the first EGL device found instead of preferring Mesa on the integrated GPU. |
| `CAPTIONFX_NO_SHM=1` | X11: upload frames with `XPutImage` instead of MIT-SHM. |
| `CAPTIONFX_WIDGET_LAYERSHELL=0` | Wayland: make the desktop widget an ordinary window, not a layer surface. |
| `CAPTIONFX_SHELL_WIDGET=0` | GNOME: ignore the extension's widget support (the widget becomes an ordinary window). |

Effect drafts (unsaved editor changes kept when CaptionFX quits from `--quit` or SIGTERM)
are stored in `drafts/` next to the configuration file.
