# Building

CaptionFX is C++20, built with CMake (3.24 or newer) and Ninja.

## Linux

Debian and Ubuntu packages:

```sh
sudo apt install build-essential cmake ninja-build pkg-config qt6-base-dev \
  libx11-dev libxext-dev libpulse-dev libsystemd-dev \
  libfreetype-dev libharfbuzz-dev libfontconfig-dev libegl-dev libgles-dev \
  libwayland-dev wayland-protocols liblayershellqtinterface-dev libgtest-dev
```

Fedora: `qt6-qtbase-devel libX11-devel libXext-devel pulseaudio-libs-devel systemd-devel
freetype-devel harfbuzz-devel fontconfig-devel mesa-libEGL-devel mesa-libGLES-devel
wayland-devel wayland-protocols-devel layer-shell-qt-devel gtest-devel`.

Optional parts turn themselves off, with a configure message, when their dependencies are
missing: the KDE and GNOME Wayland backends (`libwayland-dev wayland-protocols
libsystemd-dev`), and the desktop widget as a layer surface (LayerShellQt 6 and
`libwayland-dev`).

```sh
cmake --preset release
cmake --build --preset release
./build-release/captionfx
```

## Windows

Visual Studio 2022 Build Tools (the C++ workload), CMake, Ninja, Qt 6 for MSVC 2022 64-bit,
and [vcpkg](https://vcpkg.io), which builds GoogleTest and ANGLE from `vcpkg.json` on the
first configure. From an *x64 Native Tools* prompt:

```bat
set VCPKG_ROOT=C:\vcpkg
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake ^
  -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
cmake --build build
```

Only 64-bit builds are supported.

## macOS

Xcode's Command Line Tools, CMake, Ninja and Qt 6. GoogleTest is fetched when it is not
installed. The minimum deployment target is macOS 14.4.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=$HOME/Qt/6.12.0/macos
cmake --build build
```

## Presets

| Preset | Build directory | Contents |
|---|---|---|
| `dev` | `build` | Debug, tests, warnings as errors |
| `release` | `build-release` | RelWithDebInfo, no tests |
| `sanitize` | `build-sanitize` | `dev` with AddressSanitizer and UndefinedBehaviorSanitizer |
| `headless` | `build-headless` | `dev` without Qt: the headless program only |

```sh
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
```

## Options

| Option | Default | Meaning |
|---|---|---|
| `CAPTIONFX_WITH_QT` | `ON` | The Qt frontend: tray, settings, widget, editor. Off: headless only. |
| `CAPTIONFX_BUILD_TESTING` | top-level project | The unit tests |
| `CAPTIONFX_BUILD_TOOLS` | `ON` | `captionfx-render` |
| `CAPTIONFX_BUILD_DOCS` | `OFF` | Doxygen API documentation |
| `CAPTIONFX_SHADERS` | `ON` | GLSL effects (EGL and OpenGL ES 3; CGL on macOS) |
| `CAPTIONFX_SHADERS_ANGLE` | Windows | Shaders through ANGLE instead of the system's EGL |
| `CAPTIONFX_WIDGET_LAYERSHELL` | Linux | The desktop widget as a wlr-layer-shell surface |
| `CAPTIONFX_BACKEND_X11`, `_KWIN`, `_GNOME` | Linux | Title bar overlays |
| `CAPTIONFX_AUDIO_PULSE`, `CAPTIONFX_MEDIA_MPRIS`, `CAPTIONFX_TEXT_FREETYPE` | Linux | Audio, song titles, text |
| `CAPTIONFX_BACKEND_WIN32`, `CAPTIONFX_AUDIO_WASAPI`, `CAPTIONFX_MEDIA_WINRT`, `CAPTIONFX_TEXT_GDI` | Windows | Overlay, audio, song titles, text |
| `CAPTIONFX_AUDIO_COREAUDIO`, `CAPTIONFX_MEDIA_MAC`, `CAPTIONFX_MEDIAREMOTE`, `CAPTIONFX_TEXT_CORETEXT` | macOS | Audio, song titles, MediaRemote, text |
| `CAPTIONFX_ENABLE_SANITIZERS` | `OFF` | ASan and UBSan |
| `CAPTIONFX_ENABLE_THREAD_SANITIZER` | `OFF` | TSan (not with ASan) |
| `CAPTIONFX_ENABLE_HARDENING` | `ON` | Compiler and linker hardening |
| `CAPTIONFX_WARNINGS_AS_ERRORS` | `OFF` | `-Werror` / `/WX` |

## Installing

`scripts/captionfx.cmake` builds (Release) and installs on every platform, in CMake's script
mode:

```sh
cmake -P scripts/captionfx.cmake install      # build and install
cmake -P scripts/captionfx.cmake uninstall    # remove (works without the build tree)
cmake -P scripts/captionfx.cmake reinstall    # uninstall, then install
cmake -P scripts/captionfx.cmake build        # build only
sudo cmake -DPREFIX=/usr/local -P scripts/captionfx.cmake install   # system-wide
```

| Option (before `-P`) | Default |
|---|---|
| `-DPREFIX=<dir>` | `~/.local` (Linux, macOS), `%LOCALAPPDATA%\Programs\CaptionFX` (Windows) |
| `-DBUILD_DIR=<dir>` | `<source>/build-install` |
| `-DJOBS=<n>` | all cores |
| `-DRESTART=OFF` | do not restart a running CaptionFX |

If CaptionFX is running from the install location, `install` restarts it so the new
version takes over: each running copy is asked to quit (saving its settings) and started
again with the same options, in the same desktop session, also when installing over SSH.
It is not started if it was not running. A `sudo` install restarts nothing and prints a
note. On Windows the running copies quit before the files are replaced.

`uninstall` keeps the settings and removes a login entry that starts the removed program:
the autostart file on Linux, the LaunchAgent on macOS.

Installed files: the programs in `bin/`, the effects in `share/captionfx/effects/`, the GNOME
Shell extension in `share/gnome-shell/extensions/`, the desktop file and icon (Linux), the
MediaRemote adapter in `lib/captionfx/` (macOS), and the Qt, ANGLE and MSVC runtime DLLs
next to the program (Windows).

## One-line installs

`scripts/install.sh` (Linux, macOS) and `scripts/install.ps1` (Windows) are what the README's
one-line installs run.

- **`install.sh`** builds from source: it installs the missing build dependencies (after
  asking; `sudo` with apt, dnf, pacman or zypper, Homebrew on macOS), downloads the latest
  release's source into `~/.cache/captionfx/src` (`--ref` for another tag or branch), and
  runs `scripts/captionfx.cmake install`. Run from a checkout, it builds that checkout.
  `--uninstall` removes what it installed, from the list of files the install keeps in
  `share/captionfx/`, so also after `~/.cache` is cleared. `--help` lists the options.
- **`install.ps1`** downloads the latest release's setup program, checks it against the
  release's `.sha256`, and runs it silently. `CAPTIONFX_VERSION`, `CAPTIONFX_AUTOSTART` and
  `CAPTIONFX_NO_START` change what it does.

## Packages

| Package | Made by |
|---|---|
| Windows setup program | `packaging/windows/build-installer.ps1` |
| Homebrew formula | `packaging/homebrew/update-formula.sh` |
| Debian package | `cpack -G DEB` in a Linux build tree |

**The Windows setup program** (`captionfx-<version>-windows-x64-setup.exe`, NSIS) installs
for the current user without an administrator into `%LOCALAPPDATA%\Programs\CaptionFX`, adds
a Start menu entry and an entry in Settings → Apps, and can start CaptionFX at login (the
same registry entry as the setting in CaptionFX). An upgrade asks a running CaptionFX to quit
first and starts it again afterwards. The uninstaller keeps the settings unless asked.
Silent: `setup.exe /S [/AUTOSTART=1|0] [/START=1|0] [/D=<folder>]`, `uninstall.exe /S`.

`build-installer.ps1` needs the Windows build's tools (above) and NSIS 3. It makes a Release
build, installs it into a staging folder, checks that the staged program starts, and runs
`makensis` on `packaging/windows/captionfx.nsi`; the result and its `.sha256` go to `dist\`.
With wjtest, `wjtest run windows-installer` builds it on a fresh Windows VM.

**The Homebrew formula** builds the release's source with Homebrew's Qt
(`packaging/homebrew/captionfx.rb.in`); `update-formula.sh` writes it into the tap with the
tag archive's SHA-256.

On macOS the program is installed as a plain executable that uses Qt's frameworks from
where Qt is installed.

## The build matrix

`scripts/check-builds.sh [build-root]` builds every preset (`dev`, `headless`, `sanitize`,
`release`) in its own tree and runs the tests where there are any, about two minutes on a
desktop machine.
