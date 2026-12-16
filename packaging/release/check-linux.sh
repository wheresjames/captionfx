#!/bin/sh
# scripts/install.sh on a fresh Linux machine (a GitHub Actions runner, a container, a VM): it
# installs the build dependencies (sudo), builds this checkout into ~/.local, and uninstalls
# again. Run as a user with sudo, from the checkout:
#
#   sh packaging/release/check-linux.sh
set -eu
src=$(cd "$(dirname "$0")/../.." && pwd)
version=$(sed -n 's/^version[[:space:]]\{1,\}\([^[:space:]]*\).*/\1/p' "$src/PROJECT.txt" | head -n 1)
bin=$HOME/.local/bin/captionfx
share=$HOME/.local/share
ok() { printf '  + %s\n' "$*"; }
step() { printf '\n== %s\n' "$*"; }
fail() { printf 'check-linux: %s\n' "$*" >&2; exit 1; }

step "install.sh --yes (this checkout)"
sh "$src/scripts/install.sh" --yes
got=$("$bin" --version)
[ "$got" = "captionfx $version" ] || fail "the installed captionfx says '$got', not 'captionfx $version'"
ok "$got"
"$HOME/.local/bin/captionfx-render" --list | grep -qw scope || fail "captionfx-render --list has no scope effect"
ok "captionfx-render --list"
for f in applications/captionfx.desktop icons/hicolor/scalable/apps/captionfx.svg \
         gnome-shell/extensions/captionfx@wheresjames.com/extension.js captionfx/install_manifest.txt; do
  [ -f "$share/$f" ] || fail "no $share/$f"
done
ok "the desktop entry, the icon, the GNOME Shell extension and the list of installed files"

step "install.sh --uninstall"
sh "$src/scripts/install.sh" --uninstall
[ ! -e "$bin" ] || fail "$bin is still there"
[ ! -e "$share/applications/captionfx.desktop" ] || fail "the desktop entry is still there"
[ ! -e "$share/captionfx" ] || fail "$share/captionfx is still there"
ok "uninstalled"
printf '\ncheck-linux: install.sh installs, runs and uninstalls\n'
