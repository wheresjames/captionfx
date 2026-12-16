# CaptionFX test setup

CaptionFX is checked on real desktops with [wjtest](https://github.com/wheresjames/wjtest):
in containers, in VMs, and on physical machines. This folder holds the checks and what each
machine needs; `../wjtest.toml` says which machines and how to build there. The unit tests
and the build matrix (`scripts/check-builds.sh`) run without it.

## Files

```
checks/run.py              the checks C1-C19 (stdlib-only Python; wjtest adds its drivers)
checks/compare_renders.py  native EGL vs ANGLE comparison for `wjtest task renders`
fixtures/config.toml       the CaptionFX config the checks use
prepare/linux.sh           CaptionFX's layer on a Linux machine (with [prepare.linux] in ../wjtest.toml)
session/                   the test music: make_tracks.py makes it, install.sh puts it in the layer,
                           session.sh (a wjtest session hook) plays it in mpv
windows/session.ps1        the music on Windows (a session hook), windows/prepare.ps1 makes it
                           (the build tools: the cfx-windows environment in ../wjtest.toml)
windows/wjtest-build.ps1   C8's install, and the tests task, in the Windows guest
macos/prepare.sh           CaptionFX's layer on macOS: the test music, its player, System Audio
                           Recording granted (the build tools: the cfx-macos environment)
macos/player.py            the music on macOS (afplay; control on 127.0.0.1:47811, as on Windows)
tasks/renders.sh           `wjtest task renders <guest>`
../scripts/check-builds.sh `wjtest task builds <linux VM>`: every CMake preset built and tested
```


## Tests

Needs wjtest 1.2.0 or newer (it starts CaptionFX on every platform, its process helpers work on
macOS). `wjtest task --lease` with a target's name (below) needs the release after 1.2.0.

```sh
wjtest test --all                             # every target: the containers, then the VMs (below)
wjtest test                                   # pick which from the list (wjtest targets shows it)
wjtest task --lease tests windows11           # a task on a fresh lease of a target (deploy = false: it builds its own)
```


## Containers

| Target | Base | Window manager |
|---|---|---|
| `debian-13-xfce` | Debian 13 | xfwm4 with compositing |
| `debian-13-kde-wayland` | Debian 13 | `kwin_wayland` (Plasma 6.3), nested in Xvfb, with Xwayland |
| `debian-13-gnome-wayland` | Debian 13 | GNOME Shell 48, headless on a virtual monitor, with Xwayland |


## VMs: real desktops to watch and check

| Target | Desktop | Session |
|---|---|---|
| `ubuntu-24.04+gnome+x11` | Ubuntu 24.04 LTS, GNOME 46 | X11 |
| `fedora-45+kde+wayland` | Fedora 45, KDE Plasma | Wayland |
| `debian-13+xfce` | Debian 13, XFCE | X11 |
| `windows11` | Windows 11 | one |
| `macos27` | macOS 27 (on the node that hosts macOS VMs) | its own |


## The checks

| # | Check |
|---|---|
| C1 | Decorates the focused window, over its title bar, recreating it when configured |
| C2 | Draws, changes over time, calmer while the music is paused |
| C3 | Buttons look as without CaptionFX; dragging the title bar through the effect moves the window |
| C4 | Follows focus within 250 ms |
| C5 | App-drawn title bars (a GTK header bar window): left alone by default, decorated with `decorate_csd` on or an `[apps]` height, left alone with `[apps]` 0; skipped on Windows and macOS |
| C6 | Hidden over a fullscreen window, back afterwards |
| C7 | A new song shows for the configured time, then the window title |
| C8 | Installing again replaces the running copy with the same options |
| C9 | CPU per frame within budget, memory stable, no errors logged |
| C10 | `captionfx --quit` ends it within 1 s, settings intact |
| C11 | CaptionFX (or anything it starts) makes no connections or lookups all through the run: traced by process in VMs and containers, its sockets sampled everywhere; the report's Network section shows the VM's traffic and which process made it |
| C12 | The desktop widget shows when switched on, with the title bar still decorated; draws, changes, calmer while paused, shows the song; CPU per frame of both together within C9's budget; hidden while a fullscreen window is active (X11, Windows); the pause step is skipped without a sound device (macOS VMs) |
| C13 | Docked at the top, then the bottom: across the screen at that edge; where the strip is reserved (X11 strut, Windows AppBar, the Wayland layer-shell's exclusive zone, GNOME Shell's struts; macOS can't), a maximized window stays clear of it |
| C14 | The tray icon animates at its frame rate (10 fps) when switched on, plain again when off (skipped where there is no tray) |
| C15 | The Displays tab's pages (Title bar, Desktop widget, Tray icon) open with `--settings=displays/<page>`, fit the window without scroll bars, and grey their options out while that display is off |
| C16 | With "hide while silent", the widget goes when the music pauses and comes back when it plays, twice, without taking keyboard focus from the decorated window |
| C17 | Recovers from restarts: audio capture resumes after the audio server restarts (Linux); on GNOME, the title bar is decorated again after the Shell extension is disabled and enabled, and with the extension's widget ignored (`CAPTIONFX_SHELL_WIDGET=0`, as with an older extension) the widget falls back to a window of its own |
| C18 | The floating widget dragged by the mouse: it moves, and resizes from its corner, and the new place and size are saved (its right-click menu is not checked) |
| C19 | A floating widget is hidden over a fullscreen window and drawn again when the window leaves fullscreen |

## macOS

`wjtest test macos27`. macOS has no title bar effect, so C1-C7 are skipped there (C7: song
titles come from MediaRemote, which the test player, afplay, doesn't report to); C9
measures the desktop widget.
A macOS VM has no sound device unless its machine has `sound = true` (wjtest's macOS machine
settings): without one the music is silent, and the checks note it and leave out what needs it.
The unit tests, on the Mac (GoogleTest is fetched, there being no package for it):

```sh
wjtest run --on cfx-macos@<mac-node>/macos-27 -- 'cmake -S . -B $HOME/t -G Ninja -DCMAKE_BUILD_TYPE=Release &&
  cmake --build $HOME/t --target captionfx_tests && $HOME/t/captionfx_tests --gtest_brief=1'
```

## Physical machines

`[targets] physical` lists machines checked as they are, without fresh leases, such as the
Raspberry Pi 4 (Raspberry Pi OS, arm64, X11). Such a machine needs, once: the test music and
player (`prepare/linux.sh` and `session/`), CaptionFX's build dependencies, and the machine
shared from the wjtest node it is attached to (`wjtest physical share`). The node name in
`wjtest.toml` is local to each setup.
