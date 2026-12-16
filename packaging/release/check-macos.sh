#!/bin/sh
# scripts/install.sh and the Homebrew formula on a fresh Mac with Homebrew (a GitHub Actions
# runner, a VM): install.sh builds this checkout into ~/.local and uninstalls it again; then
# the formula (packaging/homebrew/captionfx.rb.in), pointed at an archive of this checkout's
# HEAD (or of the folder, without .git), is installed from source through a local tap,
# tested, audited and uninstalled.
#
#   sh packaging/release/check-macos.sh
set -eu
src=$(cd "$(dirname "$0")/../.." && pwd)
version=$(sed -n 's/^version[[:space:]]\{1,\}\([^[:space:]]*\).*/\1/p' "$src/PROJECT.txt" | head -n 1)
bin=$HOME/.local/bin/captionfx
ok() { printf '  + %s\n' "$*"; }
step() { printf '\n== %s\n' "$*"; }
fail() { printf 'check-macos: %s\n' "$*" >&2; exit 1; }
export HOMEBREW_NO_ANALYTICS=1 HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_ENV_HINTS=1 HOMEBREW_NO_INSTALL_CLEANUP=1
command -v brew >/dev/null || fail "Homebrew is needed (https://brew.sh)"

step "install.sh --yes (this checkout)"
sh "$src/scripts/install.sh" --yes
got=$("$bin" --version)
[ "$got" = "captionfx $version" ] || fail "the installed captionfx says '$got', not 'captionfx $version'"
ok "$got"
"$HOME/.local/bin/captionfx-render" --list | grep -qw scope || fail "captionfx-render --list has no scope effect"
ok "captionfx-render --list"

step "install.sh --uninstall"
sh "$src/scripts/install.sh" --uninstall
[ ! -e "$bin" ] || fail "$bin is still there"
ok "uninstalled"

step "the Homebrew formula, from an archive of this checkout"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
archive=$work/captionfx-$version.tar.gz
if git -C "$src" rev-parse --git-dir >/dev/null 2>&1; then
  git -C "$src" archive --format=tar.gz --prefix="captionfx-$version/" -o "$archive" HEAD
else  # a copy without .git (wjtest run): the folder itself, as git would archive it
  tar -czf "$archive" -C "$(dirname "$src")" -s ",^$(basename "$src"),captionfx-$version," \
      --exclude '*/build*' --exclude '*/dist' --exclude '*/.*' "$(basename "$src")"
fi
sha=$(shasum -a 256 "$archive" | cut -d' ' -f1)
tap=$(brew --repository)/Library/Taps/wheresjames/homebrew-tap
[ -e "$tap" ] && fail "a wheresjames/tap is already tapped here ($tap): untap it first"
brew tap-new --no-git wheresjames/tap >/dev/null
trap 'rm -rf "$work"; brew untap wheresjames/tap >/dev/null 2>&1 || true' EXIT
# The template as update-formula.sh fills it in, with this archive for the tag's.
sed -e "s/@VERSION@/$version/g" -e "s/@SHA256@/$sha/g" -e '1,2d' \
    -e "s|^  url \".*\"|  url \"file://$archive\"|" "$src/packaging/homebrew/captionfx.rb.in" > "$tap/Formula/captionfx.rb"
ok "Formula/captionfx.rb $version, sha256 $sha"

step "brew install --build-from-source"
brew install --build-from-source wheresjames/tap/captionfx
step "brew test, audit, style"
brew test wheresjames/tap/captionfx
brew audit --strict wheresjames/tap/captionfx
brew style wheresjames/tap/captionfx
ok "test, audit and style pass"
got=$("$(brew --prefix)/bin/captionfx" --version)
[ "$got" = "captionfx $version" ] || fail "Homebrew's captionfx says '$got', not 'captionfx $version'"
ok "$got"
brew uninstall wheresjames/tap/captionfx
ok "brew uninstall"
printf '\ncheck-macos: install.sh and the Homebrew formula install, run and uninstall\n'
