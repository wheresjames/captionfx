# Platform notes

Behaviour of desktops, toolkits and drivers that CaptionFX's implementation depends on.
Each note names where it is handled.

## Wayland in general

- **New windows get keyboard focus whatever they ask for.** The compositor decides;
  `Qt::WindowDoesNotAcceptFocus` is not enough. A desktop widget shown as an ordinary window
  can take focus from the window being decorated, and the title bar effect then stops,
  since CaptionFX's own windows are never decorated. Hence the widget is a layer surface
  without keyboard interactivity on KDE, a shell actor on GNOME, and elsewhere stays
  mapped (invisible, click-through) instead of being hidden and shown again
  (`desktop_widget.cpp`).
- **Clients cannot see other windows or place their own.** The title bar overlays need a
  compositor-side helper: a KWin script, or a GNOME Shell extension.

## KDE Plasma (KWin)

- **LayerShellQt sets the layer shell up only for a window's first showing.** A layer
  surface that is hidden and shown again, or whose native window is recreated, comes back
  as an ordinary toplevel: it takes focus and reserves nothing. The widget is therefore
  never hidden while enabled (it is parked: transparent, click-through, exclusive zone 0),
  and docking, click-through and stacking are changed in place (`DesktopWidget::park`,
  `place_layer`).
- **LayerShellQt 6.3 (Debian 13) lacks `Window::setScreen` and `setActivateOnShow`.**
  The surface's screen is set through `QWindow::setScreen`, which every version honours,
  and activation is already ruled out by `KeyboardInteractivityNone`.
- **Layer surfaces are not moved by the compositor.** Pointer events arrive relative to
  where the surface was last placed, so moving it during a drag overshoots; it is moved when
  the button is released, and resized live (its top-left corner stays put).
- **Breeze's window corner radius** measures 5 px on Plasma 5.27 and 6.8. On Plasma 6.3 the
  corner is about 7 px with an anti-aliased outline around it, so 10 px is used there
  (`breeze_corner_radius`).

## GNOME Shell

- **Extensions are loaded at login.** A newly installed or updated extension takes effect
  in the next session; until then an older version may be running. The protocol's `caps`
  line lets the app tell what the running extension supports.
- **`Gio.UnixConnection.receive_fd` blocks the shell's main thread.** The extension calls it
  only once the socket is readable, and drops a client that sends nothing within five
  seconds.
- **The layout manager hides chrome over fullscreen windows by setting `visible`.** Showing
  the actor again on every frame overrides that, so the widget's frames go to an inner
  actor and only the outer one is tracked.
- **A strut counts only where its actor touches the monitor's edge.** The widget docked at
  the top sits below the top bar, so an invisible actor reaching from the screen edge to the
  widget's bottom reserves the strip.
- **Clutter delivers a press to the actor it last recorded under the pointer; it does not
  pick again.** A press without prior motion over the widget (a pointer that jumps there, a
  touch, a tablet) would miss it, so the extension claims presses on the stage's
  `captured-event` when a fresh pick finds the widget.
- **`St.ImageContent.set_bytes` takes the Cogl context first from Mutter 47.**
- **`GLib.unix_fd_add_full` is `GLibUnix.fd_add_full` from GLib 2.80.** The extension imports
  `GLibUnix` dynamically (a static import of a missing module would stop it loading on older
  GNOME) and uses the old name where it is absent.
- **Mutter's title bars** (active window) measure `#dddad6` on GNOME 46 and white on 48 and
  51; dark ones use libadwaita's header bar colour. The window corner radius is 12 px on
  GNOME 46 (8 px leaves the frame's anti-aliased outline under the strip) and 16 px on 48
  and 51 (`adwaita_titlebar_color`, `mutter_corner_radius`).

## X11

- **Xlib's default error handler exits the process.** A window can disappear between two
  requests (the active window closing), which raises `BadWindow`; every Xlib call on
  Qt's display installs a handler for its own duration (`widget_x11.cpp`), and the
  overlay ignores such errors on its own connection.
- **A window manager restart or redecoration reparents windows into new frames.** The
  frame is looked up again when the active window is reparented or its frame unmapped
  (`x11_overlay.cpp`).
- **With a compositor, `XGetImage` of a frame returns the frame's own pixels**, never the
  overlay above it, even when the window is partly covered. Without one it returns the
  screen. xfwm4 lays a thin resize edge over the top of its title window, so the title bar
  is sampled from the frame window, not the title window.
- **Mesa enumerates GPUs it cannot drive** (NVIDIA on the proprietary driver); initializing
  them prints warnings, so they are skipped. `eglTerminate` on a shared display destroys
  every context on it, so CaptionFX never calls it (`gl_shader_renderer.cpp`).

## Windows

- **`QWindow::startSystemMove` posts `SC_DRAGMOVE`, and Windows measures the move from where
  the pointer is when the post is handled**, so a dragged window lags behind the pointer.
  The floating widget answers `WM_NCHITTEST` with `HTCAPTION` (and resize grips) instead,
  so Windows starts the move from the button press.
- **A file another program has open without delete sharing cannot be replaced.** Saving
  the configuration (a temporary file renamed over the original) retries for up to a
  second (`save_config`).
- **WASAPI loopback delivers nothing while nothing plays.** Silence is fed to the analyser
  so its values settle as they do with a monitor source (`wasapi_source.cpp`).
- **Window handles are reused** for later windows of other programs, so per-window caches
  also check the process (`win32_overlay.cpp`).

## macOS

- **MediaRemote answers only Apple's processes from macOS 15.4.** `mediaremote-adapter`
  runs inside `/usr/bin/perl`, an Apple binary, and streams updates as JSON lines.
- **Desktop GLSL has built-in `noise1` to `noise4`** (deprecated, returning vectors), which
  clash with effects' own functions of those names; they are renamed when compiling for
  OpenGL 4.1.
- **The Core Audio tap delivers silence until *System Audio Recording* is granted**, with
  nothing to tell silence and a missing permission apart.

## Audio and media

- **One NaN or infinite sample would stay in every smoothed value for good.** Samples are
  made finite and clamped to ±16 before analysis (`Analyzer::add_sample`).
- **A PulseAudio server may not be up yet at login, and may restart.** The context connects
  with `PA_CONTEXT_NOFAIL`, reconnects two seconds after a failure, and a failed stream is
  retried (`pulse_source.cpp`).
- **Firefox keeps reporting a video as Playing after it has ended.** A track whose position
  has stopped at its end, or has not moved for a while, is not taken as playing
  (`PlaybackProgress`).

## Rendering

- **A `fract(sin(x) * 43758.5)` hash turns into stripes for large inputs** in float32, and
  time-driven inputs grow for as long as CaptionFX runs. `cfxHash` is PCG on the float's
  bits.
- **Tray icons are slow to update:** each frame goes to the panel over D-Bus
  (StatusNotifierItem), so the tray animates at 10 fps by default.

## Processes

- **A process whose parent never collects its exit status stays a zombie**, and `kill -0`
  still succeeds for it. The install script treats a zombie as stopped (`process_gone`).
