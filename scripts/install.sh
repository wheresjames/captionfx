#!/bin/sh
# Install CaptionFX for this user on Linux or macOS: build it from source and install it into
# ~/.local. Running it again upgrades (a running CaptionFX is restarted on the new version).
#
#   curl -fsSL https://raw.githubusercontent.com/wheresjames/captionfx/master/scripts/install.sh | sh
#   curl -fsSL …/install.sh | sh -s -- --ref v3.0.0          # a tag or a branch
#   curl -fsSL …/install.sh | sh -s -- --uninstall
#   scripts/install.sh                                        # from this checkout
#
# Options (or the environment variable after each):
#   --ref REF       what to install: a tag or a branch (CAPTIONFX_REF). Default: the latest
#                   release, or master when there is none
#   --source SRC    a source folder or a source archive's URL instead (CAPTIONFX_SOURCE). Run
#                   from a checkout, the checkout is the default
#   --prefix DIR    where to install (CAPTIONFX_PREFIX, default ~/.local)
#   --yes           install missing packages without asking (CAPTIONFX_YES=1)
#   --no-deps       don't check or install packages (CAPTIONFX_NO_DEPS=1)
#   --uninstall     remove what an earlier run installed; settings stay
#
# What it does:
#   1. checks the system: Linux (apt, dnf, pacman or zypper) or macOS 14.4+ with Homebrew;
#   2. installs the build dependencies that are missing, after asking (sudo on Linux,
#      Homebrew on macOS);
#   3. downloads the source into ~/.cache/captionfx/src (unless --source or a checkout);
#   4. builds and installs it: cmake -P scripts/captionfx.cmake install.
set -eu

REPO=${CAPTIONFX_REPO:-wheresjames/captionfx}
REF=${CAPTIONFX_REF:-}
SOURCE=${CAPTIONFX_SOURCE:-}
PREFIX=${CAPTIONFX_PREFIX:-$HOME/.local}
YES=${CAPTIONFX_YES:-0}
DEPS=1
[ "${CAPTIONFX_NO_DEPS:-0}" = 1 ] && DEPS=0
ACTION=install
CACHE=${XDG_CACHE_HOME:-$HOME/.cache}/captionfx

while [ $# -gt 0 ]; do
  case $1 in
    --ref) REF=$2; shift ;;
    --ref=*) REF=${1#*=} ;;
    --source) SOURCE=$2; shift ;;
    --source=*) SOURCE=${1#*=} ;;
    --prefix) PREFIX=$2; shift ;;
    --prefix=*) PREFIX=${1#*=} ;;
    --yes|-y) YES=1 ;;
    --no-deps) DEPS=0 ;;
    --uninstall) ACTION=uninstall ;;
    -h|--help)
      if [ -f "$0" ]; then sed -n '2,/^set -eu/p' "$0" | sed '$d; s/^# \{0,1\}//'
      else echo "Options: --ref REF, --source SRC, --prefix DIR, --yes, --no-deps, --uninstall (docs/building.md)"; fi
      exit 0 ;;
    *) printf 'error: unknown option %s (--help lists them)\n' "$1" >&2; exit 2 ;;
  esac
  shift
done

if [ -t 1 ]; then B=$(printf '\033[1m'); G=$(printf '\033[32m'); R=$(printf '\033[31m'); N=$(printf '\033[0m'); else B= G= R= N=; fi
step() { printf '\n%s==> %s%s\n' "$B" "$*" "$N"; }
say()  { printf '%s\n' "$*"; }
die()  { printf '%serror:%s %s\n' "$R" "$N" "$*" >&2; exit 1; }
have() { command -v "$1" >/dev/null 2>&1; }
# A yes/no question on the terminal (the script itself may be coming through a pipe).
ask() {
  [ "$YES" = 1 ] && return 0
  [ -r /dev/tty ] && [ -w /dev/tty ] || return 2
  printf '%s [Y/n] ' "$1" > /dev/tty
  read -r answer < /dev/tty || return 2
  case $answer in [nN]*) return 1 ;; *) return 0 ;; esac
}

# ---- 1. The system ------------------------------------------------------------------------------
step 'Checking this computer'
[ "$(id -u)" != 0 ] || die "run this as the user who will use CaptionFX, not as root (it asks for sudo when it needs it)"
OS=$(uname -s)
case $OS in
  Linux)
    . /etc/os-release 2>/dev/null || true
    say "${PRETTY_NAME:-Linux}, $(uname -m)" ;;
  Darwin)
    ver=$(sw_vers -productVersion)
    say "macOS $ver, $(uname -m)"
    major=${ver%%.*}; rest=${ver#*.}; minor=${rest%%.*}; [ "$rest" = "$ver" ] && minor=0
    { [ "$major" -gt 14 ] || { [ "$major" -eq 14 ] && [ "$minor" -ge 4 ]; }; } ||
      die "CaptionFX needs macOS 14.4 or newer (its system audio capture); this is $ver" ;;
  *) die "this script is for Linux and macOS; on Windows use scripts/install.ps1" ;;
esac

# ---- Uninstalling -------------------------------------------------------------------------------
if [ "$ACTION" = uninstall ]; then
  step 'Uninstalling CaptionFX'
  # What install used: this checkout (run from one), else the downloaded source.
  usrc=$CACHE/src ubuild=$CACHE/build
  case $0 in */install.sh)
    d=$(cd "$(dirname "$0")/.." 2>/dev/null && pwd || true)
    [ -n "$d" ] && [ -f "$d/build-install/install_manifest.txt" ] && usrc=$d ubuild=$d/build-install ;;
  esac
  # The install keeps its list of files in the prefix too, so an uninstall works after the
  # download in ~/.cache (or cmake) is gone.
  kept=$PREFIX/share/captionfx/install_manifest.txt
  [ -f "$kept" ] || [ -e "$PREFIX/bin/captionfx" ] || die "no install by this script was found in $PREFIX"
  [ -f "$kept" ] || [ -f "$ubuild/install_manifest.txt" ] || die "no list of what was installed in $PREFIX was found"
  [ -x "$PREFIX/bin/captionfx" ] && "$PREFIX/bin/captionfx" --quit >/dev/null 2>&1 || true
  if have cmake && [ -f "$usrc/scripts/captionfx.cmake" ]; then
    cmake -DPREFIX="$PREFIX" -DBUILD_DIR="$ubuild" -P "$usrc/scripts/captionfx.cmake" uninstall
  else
    # What scripts/captionfx.cmake uninstall does: the files installed, the kept list, and a
    # login entry that starts the removed program.
    while IFS= read -r f || [ -n "$f" ]; do  # its last line has no newline
      if [ -n "$f" ] && { [ -e "$f" ] || [ -L "$f" ]; }; then rm -f "$f"; say "  removed $f"; fi
    done < "$kept"
    rm -rf "$PREFIX/share/captionfx"
    if [ "$OS" = Darwin ]; then
      entry=$HOME/Library/LaunchAgents/com.wheresjames.captionfx.plist
    else
      entry=${XDG_CONFIG_HOME:-$HOME/.config}/autostart/captionfx.desktop
    fi
    if [ -f "$entry" ] && grep -qF "$PREFIX/bin/captionfx" "$entry"; then
      if [ "$OS" = Darwin ]; then  # loaded since login: unloaded too (it may not be)
        launchctl bootout "gui/$(id -u)/com.wheresjames.captionfx" >/dev/null 2>&1 || true
      fi
      rm -f "$entry"
      say "  removed $entry"
    fi
    if have update-desktop-database && [ -d "$PREFIX/share/applications" ]; then
      update-desktop-database "$PREFIX/share/applications" >/dev/null 2>&1 || true
    fi
  fi
  [ "$usrc" = "$CACHE/src" ] && rm -rf "$CACHE"
  printf '\n%s✓ CaptionFX is uninstalled.%s Its settings stay (%s).\n' "$G" "$N" \
    "$([ "$OS" = Darwin ] && echo "~/Library/Application Support/CaptionFX" || echo "~/.config/captionfx")"
  exit 0
fi

# ---- 2. Build dependencies ----------------------------------------------------------------------
# Per package manager: what the build needs, then what it uses when there (shader effects need
# EGL/GLES, Wayland sessions need Qt's Wayland plugin and LayerShellQt). Optional packages a
# distribution doesn't have are left out.
PM=
need= opt=
if [ "$OS" = Linux ]; then
  if have apt-get; then
    PM=apt
    need="build-essential cmake pkg-config qt6-base-dev libx11-dev libxext-dev libpulse-dev libsystemd-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev"
    opt="ninja-build libegl-dev libgles-dev libwayland-dev wayland-protocols liblayershellqtinterface-dev layer-shell-qt qt6-wayland"
  elif have dnf; then
    PM=dnf
    need="gcc-c++ make cmake pkgconf-pkg-config qt6-qtbase-devel libX11-devel libXext-devel pulseaudio-libs-devel systemd-devel freetype-devel harfbuzz-devel fontconfig-devel"
    opt="ninja-build mesa-libEGL-devel libglvnd-devel wayland-devel wayland-protocols-devel layer-shell-qt-devel qt6-qtwayland"
  elif have pacman; then
    PM=pacman
    need="base-devel cmake pkgconf qt6-base libx11 libxext libpulse systemd-libs freetype2 harfbuzz fontconfig"
    opt="ninja mesa wayland wayland-protocols layer-shell-qt qt6-wayland"
  elif have zypper; then
    PM=zypper
    need="gcc-c++ make cmake pkg-config qt6-base-devel libX11-devel libXext-devel libpulse-devel systemd-devel freetype2-devel harfbuzz-devel fontconfig-devel"
    opt="ninja Mesa-libEGL-devel Mesa-libGLESv3-devel wayland-devel wayland-protocols-devel layer-shell-qt6-devel qt6-wayland"
  fi
fi

installed() {
  case $PM in
    apt) dpkg-query -W -f='${Status}' "$1" 2>/dev/null | grep -q 'install ok installed' ;;
    dnf|zypper) rpm -q --whatprovides "$1" >/dev/null 2>&1 ;;
    pacman) pacman -Qq "$1" >/dev/null 2>&1 || pacman -Qqg "$1" >/dev/null 2>&1 ;;
    brew) brew list --formula "$1" >/dev/null 2>&1 ;;
  esac
}
available() {
  case $PM in
    apt) apt-cache show "$1" >/dev/null 2>&1 ;;
    dnf) dnf -q info "$1" >/dev/null 2>&1 ;;
    zypper) zypper -q info "$1" 2>/dev/null | grep -q '^Name' ;;
    pacman) pacman -Si "$1" >/dev/null 2>&1 || pacman -Sg "$1" >/dev/null 2>&1 ;;
    brew) true ;;
  esac
}

if [ "$OS" = Darwin ]; then
  xcode-select -p >/dev/null 2>&1 || die "Apple's Command Line Tools are missing: run xcode-select --install, then this again"
  have brew || for b in /opt/homebrew/bin/brew /usr/local/bin/brew; do [ -x "$b" ] && eval "$("$b" shellenv)" && break; done
  have brew || die "CaptionFX's build uses Homebrew's Qt, CMake and Ninja: install Homebrew (https://brew.sh), then run this again"
  PM=brew
  need="qtbase cmake ninja"
fi

if [ "$DEPS" = 1 ]; then
  step 'Checking the build dependencies'
  [ -n "$PM" ] || die "no known package manager (apt, dnf, pacman, zypper): install a C++20 compiler, CMake 3.24+, Qt 6.4+ and the libraries in docs/building.md, then run this again with --no-deps"
  missing=
  for p in $need; do installed "$p" || missing="$missing $p"; done
  optmissing=
  for p in $opt; do installed "$p" || optmissing="$optmissing $p"; done
  if [ -z "$missing$optmissing" ]; then
    say "all there"
  else
    say "to install:$missing$optmissing"
    SUDO=
    if [ "$PM" != brew ]; then
      if have sudo; then SUDO=sudo; elif have doas; then SUDO=doas
      else die "packages are missing and there is no sudo or doas: as root, run: $PM install$missing$optmissing"; fi
    fi
    # No terminal for sudo's password: only a sudo that needs none.
    if [ "$SUDO" = sudo ] && ! { [ -r /dev/tty ] && [ -w /dev/tty ]; } && ! sudo -n true 2>/dev/null; then
      die "packages are missing and sudo needs a password but there is no terminal: run $PM install$missing$optmissing first"
    fi
    case $PM in brew) how="brew install" ;; *) how="$SUDO $PM install" ;; esac
    rc=0; ask "Install them ($how)?" || rc=$?
    if [ $rc = 2 ]; then
      die "packages are missing and there is no terminal to ask on: run again with --yes, or install them first"
    elif [ $rc = 1 ]; then
      [ -z "$missing" ] || die "the build needs:$missing"
      say "going on without them: some features may be missing"
      optmissing=
    fi
    case $PM in
      apt) [ -n "$missing$optmissing" ] && $SUDO apt-get update -qq ;;
      zypper) [ -n "$missing$optmissing" ] && $SUDO zypper -q refresh ;;
    esac
    for p in $optmissing; do
      if available "$p"; then missing="$missing $p"; else say "not in this distribution's packages: $p (optional)"; fi
    done
    if [ -n "$missing" ]; then
      # shellcheck disable=SC2086
      case $PM in
        apt) $SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y $missing ;;
        dnf) $SUDO dnf install -y $missing ;;
        pacman) $SUDO pacman -S --needed --noconfirm $missing ;;
        zypper) $SUDO zypper -q install -y $missing ;;
        brew) brew install $missing ;;
      esac || die "installing the packages failed (above)"
    fi
  fi
fi
have cmake || die "cmake is missing"
cv=$(cmake --version | sed -n 's/^cmake version \([0-9]*\)\.\([0-9]*\).*/\1 \2/p')
set -- $cv
{ [ "$1" -gt 3 ] || { [ "$1" -eq 3 ] && [ "$2" -ge 24 ]; }; } ||
  die "CaptionFX needs CMake 3.24 or newer; this one is $1.$2"
[ "$OS" = Darwin ] && export CMAKE_PREFIX_PATH="$(brew --prefix)${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"

# ---- 3. The source ------------------------------------------------------------------------------
BUILD_DIR=
# Run as a file from a checkout (not through a pipe, where $0 is the shell): that checkout.
here=
case $0 in */install.sh) here=$(cd "$(dirname "$0")/.." 2>/dev/null && pwd || true) ;; esac
if [ -z "$SOURCE" ] && [ -z "$REF" ] && [ -f "$here/PROJECT.txt" ] && grep -q '^name *captionfx' "$here/PROJECT.txt" 2>/dev/null; then
  SOURCE=$here
fi
if [ -n "$SOURCE" ] && [ -d "$SOURCE" ]; then
  SRC=$(cd "$SOURCE" && pwd)
  [ -f "$SRC/scripts/captionfx.cmake" ] || die "$SRC isn't a CaptionFX source folder"
  step "Using the source in $SRC"
else
  have curl || die "curl is missing"
  if [ -z "$SOURCE" ]; then
    if [ -z "$REF" ]; then
      # The latest release's tag: GitHub redirects …/releases/latest to …/releases/tag/<tag>.
      latest=$(curl -fsSLI -o /dev/null -w '%{url_effective}' "https://github.com/$REPO/releases/latest" 2>/dev/null || true)
      case $latest in */releases/tag/*) REF=${latest##*/} ;; *) REF=master ;; esac
    fi
    SOURCE="https://github.com/$REPO/archive/$REF.tar.gz"
  fi
  step "Downloading $SOURCE"
  mkdir -p "$CACHE"
  rm -rf "$CACHE/src.new" && mkdir -p "$CACHE/src.new"
  curl -fsSL "$SOURCE" | tar -xz -C "$CACHE/src.new" --strip-components=1 ||
    die "couldn't download or unpack $SOURCE"
  [ -f "$CACHE/src.new/scripts/captionfx.cmake" ] || die "$SOURCE isn't CaptionFX's source"
  rm -rf "$CACHE/src" && mv "$CACHE/src.new" "$CACHE/src"
  SRC=$CACHE/src
  BUILD_DIR=$CACHE/build
fi

# ---- 4. Build and install -----------------------------------------------------------------------
step "Building and installing into $PREFIX (a few minutes)"
was_running=0
pgrep -x captionfx >/dev/null 2>&1 && was_running=1
set -- -DPREFIX="$PREFIX"
[ -n "$BUILD_DIR" ] && set -- "$@" -DBUILD_DIR="$BUILD_DIR"
cmake "$@" -P "$SRC/scripts/captionfx.cmake" install || die "the build failed (above)"

exe=$PREFIX/bin/captionfx
version=$("$exe" --version 2>/dev/null || echo captionfx)
printf '\n%s✓ %s is installed%s (%s)\n' "$G" "$version" "$N" "$exe"

printf '\n%sGood to know%s\n' "$B" "$N"
case ":$PATH:" in
  *":$PREFIX/bin:"*) ;;
  *) say "- $PREFIX/bin isn't on PATH: add it in your shell's profile, or start $exe" ;;
esac
if [ "$OS" = Linux ] && [ "${XDG_SESSION_TYPE:-}" = wayland ] && printf '%s' "${XDG_CURRENT_DESKTOP:-}" | grep -qi gnome; then
  say "- GNOME on Wayland: log out and in once after the first install, so GNOME Shell loads"
  say "  CaptionFX's extension. Until then the widget and the top bar menu work; the title bar doesn't."
fi
[ "$OS" = Darwin ] && say "- The first start asks for permission to record system audio: CaptionFX analyses what plays."
say "- Its menu is in the tray (the top bar on GNOME, the menu bar on macOS); Settings → General"
say "  starts it at login."
say "- To uninstall: the same command with --uninstall (curl … | sh -s -- --uninstall)"

if [ "$was_running" = 0 ] && ! pgrep -x captionfx >/dev/null 2>&1; then
  if [ "$OS" = Darwin ] || [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
    if ask "Start CaptionFX now?" ; then
      nohup "$exe" >/dev/null 2>&1 &
      say "started"
    fi
  fi
fi
