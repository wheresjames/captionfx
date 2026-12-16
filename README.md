# CaptionFX

Audio-reactive effects in the title bar of the active window.

CaptionFX listens to whatever the computer is playing and turns the focused window's title
bar into a small visualizer: ripples, auroras, flames, spectrum bars and more, all moving
with the music, with the song's title written over them in the window manager's own style.
The window's buttons stay where they are and keep working.

![Effects in a title bar](docs/images/effects.png)

It is the successor to **Title Toy** (2002), a Winamp plugin that did the same in the
caption bar, and **CaptionFX 2.0** (2003). The original Title Toy effects are included,
reproduced exactly from the plugin:

![The original Title Toy scope](docs/images/classic.png)

## Features

- **Over 30 effects**, written as GLSL shaders, with options, and editable in a built-in
  editor with a live preview. A new effect is a single `.glsl` file.
- **Follows the music**: spectrum, beats, loudness, and the song's mood, tempo,
  build-ups and drops.
- **Song titles** from the media player: each new song is shown for a few seconds, then the
  window title returns.
- **Three places to show it**: the title bar, a desktop widget (floating, or docked along a
  screen edge), and the tray icon.
- **Native look**: the title bar is redrawn in the window manager's font, alignment and
  colours, with rounded corners where the window has them.
- **Stays local**: audio is analysed in memory and never recorded, stored or sent anywhere;
  CaptionFX makes no network connections.

## Platforms

| | Title bar | Widget | Tray |
|---|---|---|---|
| Linux, X11 (XFCE, GNOME, KDE, other EWMH window managers) | ✓ | ✓ | ✓ |
| KDE Plasma 6 on Wayland | ✓ | ✓ | ✓ |
| GNOME on Wayland | ✓ (Shell extension) | ✓ | top bar menu |
| Windows 10 and 11 | ✓ | ✓ | ✓ |
| macOS 14.4 and later | — | ✓ | menu bar |

macOS windows have no title bar to fill; there the effect runs in the widget and the menu
bar. See [docs/platforms.md](docs/platforms.md) for what each platform needs.

## Install

On Linux or macOS:

```sh
curl -fsSL https://raw.githubusercontent.com/wheresjames/captionfx/master/scripts/install.sh | sh
```

On macOS, with [Homebrew](https://brew.sh):

```sh
brew install wheresjames/tap/captionfx
```

On Windows, in PowerShell:

```powershell
irm https://raw.githubusercontent.com/wheresjames/captionfx/master/scripts/install.ps1 | iex
```

or download the setup program from the [latest release](https://github.com/wheresjames/captionfx/releases/latest).

Everything installs for the current user, without administrator rights. On Linux and
macOS the script builds CaptionFX from source: it installs the build dependencies it needs
(asking first) and puts CaptionFX in `~/.local`. On Windows it runs the release's setup
program, which installs into `%LOCALAPPDATA%\Programs\CaptionFX`. Running the command again
upgrades.

- A compositing window manager is needed for transparency (on XFCE: *Window Manager Tweaks
  → Compositor*).
- On **GNOME**, log out and in once after the first install so GNOME Shell loads CaptionFX's
  extension.
- On **macOS**, the first start asks for permission to record system audio.

To uninstall: `curl -fsSL …/install.sh | sh -s -- --uninstall` (Linux, macOS),
`brew uninstall captionfx`, or Settings → Apps → CaptionFX (Windows).

### Building from source

With the dependencies from [docs/building.md](docs/building.md), in a checkout:

```sh
cmake -P scripts/captionfx.cmake install
```

## Using it

CaptionFX starts in the tray (the top bar on GNOME, the menu bar on macOS). Its menu
switches effects and opens **Settings**, where the effect, its options, the displays,
title text, audio and per-application rules are set.

![Settings](docs/images/settings.png)

From the command line:

```sh
captionfx --settings            # open the settings window
captionfx --status              # the running instance's state, as JSON
captionfx --quit                # stop the running instance
captionfx --edit-effect aurora  # open the effect editor
```

Settings are stored in `config.toml` (`~/.config/captionfx/` on Linux), which can also be
edited by hand; changes apply as soon as it is saved.

## Documentation

| | |
|---|---|
| [Configuration](docs/configuration.md) | Every setting in `config.toml` |
| [Effects](docs/effects.md) | The bundled effects, and writing new ones |
| [Command line](docs/command-line.md) | `captionfx` and `captionfx-render` |
| [Platforms](docs/platforms.md) | How it works on each desktop |
| [Building](docs/building.md) | Dependencies, build options, installing, packaging |
| [Architecture](docs/architecture.md) | How the code is organized |
| [Testing](docs/testing.md) | Unit tests and desktop checks |

## License

MIT, see [LICENSE](LICENSE).
