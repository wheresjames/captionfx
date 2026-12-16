#!/bin/sh
# Writes CaptionFX's Homebrew formula for a release into the tap: the version from
# PROJECT.txt (or the first argument), the SHA-256 of GitHub's source archive of its tag.
#
#   packaging/homebrew/update-formula.sh [VERSION] [TAP]     TAP: default ../homebrew-tap
#
# The tag (v<VERSION>) must be pushed first: GitHub makes the archive from it. Then commit and
# push the tap; `brew install wheresjames/tap/captionfx` installs it.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../.." && pwd)
version=${1:-$(sed -n 's/^version[[:space:]]*//p' "$src/PROJECT.txt")}
tap=${2:-${CAPTIONFX_TAP:-$src/../homebrew-tap}}
repo=${CAPTIONFX_REPO:-wheresjames/captionfx}
url="https://github.com/$repo/archive/refs/tags/v$version.tar.gz"

[ -d "$tap" ] || { echo "error: no tap at $tap (give its folder as the second argument)" >&2; exit 1; }
tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT
curl -fsSL "$url" -o "$tmp" || { echo "error: couldn't download $url (is v$version pushed?)" >&2; exit 1; }
if command -v sha256sum >/dev/null; then sha=$(sha256sum "$tmp" | cut -d' ' -f1); else sha=$(shasum -a 256 "$tmp" | cut -d' ' -f1); fi
mkdir -p "$tap/Formula"
sed -e "s/@VERSION@/$version/g" -e "s/@SHA256@/$sha/g" -e '1,2d' "$here/captionfx.rb.in" > "$tap/Formula/captionfx.rb"
echo "$tap/Formula/captionfx.rb: $version, sha256 $sha"
