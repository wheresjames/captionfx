# Architecture

CaptionFX captures the audio the computer is playing, analyses it, and draws an effect in
up to three places:

- **the title bar** of the focused window, in an overlay placed exactly over it;
- **the desktop widget**, a small window that floats or docks along a screen edge;
- **the tray icon** (the menu bar item on macOS).

## Components

```
                 audio backend            now-playing backend
  (PulseAudio / WASAPI / Core Audio tap)  (MPRIS / Windows media session / MediaRemote)
                      │ samples (audio thread)          │ current track (poll thread)
                      ▼                                 ▼
                  Analyzer ──── AudioFrame ───►  Controller  ◄──── Config (config.toml)
                (+ MoodAnalyzer)  (triple buffer)    │  tick (UI thread, fps)
                                                     │
              ┌──────────────────────────────────────┼─────────────────────────┐
              ▼                                      ▼                         ▼
        EffectEngine                           EffectEngine              EffectEngine
        (title bar)                            (widget)                  (tray)
              │ Surface                              │                         │
              ▼                                      ▼                         ▼
       OverlayBackend                          DesktopWidget              TrayDisplay
  (X11 / KWin / GNOME / Win32)        (window, layer surface, or shell)   (QSystemTrayIcon)
```

| Library | Directory | Contents |
|---|---|---|
| `captionfx_core` | `src/core`, `include/captionfx` | Analysis, effects, the engine, configuration, geometry, title styles, status, protocols. No platform or toolkit code. |
| `captionfx_shader` | `src/shader` | The OpenGL ES 3 effect renderer (EGL; ANGLE on Windows; CGL on macOS), or a stub. |
| `captionfx_text` | `src/text` | Text rasterization: FreeType + HarfBuzz + Fontconfig, GDI, or Core Text. |
| `captionfx_audio` | `src/audio` | System audio capture: PulseAudio protocol, WASAPI loopback, or a Core Audio process tap. |
| `captionfx_media` | `src/media` | "Now playing" titles: MPRIS, the Windows media session, or MediaRemote/AppleScript. |
| `captionfx_overlay` | `src/overlay` | Title bar overlays: X11, KWin (Wayland), GNOME Shell (Wayland), Win32. |
| `captionfx` | `src/app` | The program: the controller, the Qt frontend (tray, settings, widget, shader editor), or the headless loop. |
| `captionfx-render` | `src/tools` | Offline renderer: effects to PNG contact sheets, analysis traces. |

The core has no dependency on Qt; the Qt frontend and the headless daemon share the
`Controller`.

## Data flow

1. **Capture.** The audio backend calls `Analyzer::push_interleaved` on its own thread with
   float samples. The analyzer keeps a 2048-sample ring and analyses every 512 samples
   (a *hop*, about 10 ms at 48 kHz): FFT spectrum in 64 log-spaced bands, level and peak,
   waveform, spectral-flux onsets (beats), the Title Toy excitement value, and, when an
   effect asks for it, the mood analysis (`MoodAnalyzer`: energy, brightness, roughness,
   punch, pulse, tempo, speech, sections, build-ups and drops). Each hop publishes an
   `AudioFrame` through a lock-free triple buffer.
2. **Tick.** The UI thread runs `Controller::tick()` at the configured frame rate. It
   reads the latest `AudioFrame`, asks the overlay backend which window to decorate
   (`update_target`), chooses the title text (`TitlePicker`: window title, song, or
   each new song for a few seconds), and renders a frame for each visible display.
3. **Render.** `EffectEngine::render` produces a premultiplied float `Surface` the size of
   the strip, in device pixels. The effect is either a GLSL shader (the usual case), the
   built-in C++ layers (`Colors × Fade × Draw`, the fallback when OpenGL is unavailable),
   or the classic Title Toy reproduction. The engine then adds the recreated title bar
   (backdrop, title text in the window manager's style, holes for the buttons, rounded
   corners), title transitions, and edge fades.
4. **Present.** The overlay backend converts the surface to 32-bit ARGB and shows it:
   an X11 ARGB window (MIT-SHM), a wlr-layer-shell surface on KDE, a shared-memory frame
   handed to the GNOME Shell extension, or a layered window on Windows.

## Threads

| Thread | Work |
|---|---|
| UI (Qt main thread, or the headless loop) | Ticks, rendering, overlays, displays, settings, file watching |
| Audio | Capture callback and all analysis (`Analyzer`, `MoodAnalyzer`) |
| Now playing | Polls the media backend about once a second; `current()` reads a cached result |

The only shared state between the audio and UI threads is the triple buffer and a few
atomics (sensitivity, which analyses to run).

## The title strip

`compute_title_strip` (`geometry.cpp`) decides where the overlay goes from facts the
backend gathers about the focused window: client and frame rectangles, CSD shadow
margins, fullscreen/maximized state, and, where known, the window manager's own title
area and button rectangles.

- **Recreated title bar** (default): when the title area is known, the strip covers it
  exactly. The engine draws an opaque backdrop, the effect, and the window title in the
  window manager's font and alignment; the buttons stay visible through holes. The
  effect fades out before the icon and button groups (`button_edge`).
- **Plain overlay**: otherwise the strip is the top frame extent minus button margins,
  drawn translucently over the native title bar.
- **App-drawn title bars** (client-side decorations) are left alone unless
  `decorate_csd` is on or the application is listed under `[apps]`.

Title styles (font, alignment, colours, button layout, corner radius) come from the
window manager's configuration: xfwm4's xfconf and theme files, GNOME's
`org.gnome.desktop.wm.preferences` and XSETTINGS, KWin's `kwinrc`, `kdeglobals` and
`breezerc`, and Windows' non-client metrics. The native title bar's colours are sampled
from its pixels where the platform allows (X11 with a compositor, Windows).

## Effects

| Kind | Where | Notes |
|---|---|---|
| Shader effects | `resources/effects/*.glsl`, user folder | GLSL ES 3.0 in the style of Shadertoy, with options, per-pixel memory and the audio as uniforms and textures. See [effects.md](effects.md). |
| Built-in layers | `src/core/effects.cpp` | Colours × Fade × Draw in C++; stand in for a shader effect when no OpenGL ES 3 context can be created. |
| Classic | `src/core/classic.cpp` | The original Title Toy (2002) effects, reproduced from the plugin's code. See [classic-effects.md](classic-effects.md). |

Each display has its own `EffectEngine` and, for shaders, its own GL context, since
engines keep state (feedback buffers, title caches) tied to their output size.

## Instances and IPC

One instance runs per user and configuration file. A second `captionfx` connects to the
first through a local socket (`QLocalServer`; a named pipe on Windows) and sends one
command per line: `show-settings [page]`, `status`, or `quit`. `captionfx --status`
prints the running instance's state as JSON (see [command-line.md](command-line.md)).

The configuration file is watched; changes made by hand are applied at once. The settings
window writes changes back after a short delay, atomically (a temporary file renamed over
the original).

## Source layout

```
include/captionfx/   public headers of the core library
src/core/            analysis, effects, engine, configuration, geometry, title styles
src/shader/          GLSL renderer
src/text/            text backends
src/audio/           capture backends
src/media/           now-playing backends
src/overlay/         title bar overlays (and the KWin script, layer-shell protocol)
src/app/             controller, Qt frontend, headless loop, desktop widget, tray
src/tools/           captionfx-render
resources/effects/   bundled shader effects and their shared includes
resources/gnome-shell/  the GNOME Shell extension
resources/macos/     Info.plist template, MediaRemote helper script
third_party/         mediaremote-adapter (macOS)
tests/               unit tests (GoogleTest)
scripts/             install script, build matrix
wjtest/              desktop checks (see testing.md)
```
