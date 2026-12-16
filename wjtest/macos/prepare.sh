#!/bin/sh
# CaptionFX's layer on macOS ([prepare.macos]; run as root, System Integrity Protection off
# as in every wjtest macOS machine): the test music and its player, and the permission to
# record system audio granted ahead, so no prompt waits for a click mid-run.
set -eu
PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin
user="${WJTEST_USER:-tester}"
home="${WJTEST_HOME_DIR:-/Users/$user}"
here="$(cd "$(dirname "$0")" && pwd)"     # wjtest/macos; [prepare.macos] files keep their paths
root="$(cd "$here/../.." && pwd)"

# ---- the test music and its player (started by [deploy.macos]) ----------------------------
dir="$home/captionfx-session"
mkdir -p "$dir/media"
cp "$here/player.py" "$dir/player.py"
python3.12 "$root/wjtest/session/make_tracks.py" "$dir/media"
chown -R "$user":staff "$dir"

# ---- System Audio Recording for the installed CaptionFX -------------------------------------
# A program outside an app bundle is known to TCC by its real path. A test machine's
# setting; never a real Mac's.
cfx="$home/.local/bin/captionfx"
now=$(date +%s)
grant() {
  db="$1"
  [ -f "$db" ] || return 0
  sqlite3 "$db" "INSERT OR REPLACE INTO access (service, client, client_type, auth_value, auth_reason,
    auth_version, indirect_object_identifier, flags, last_modified)
    VALUES ('kTCCServiceAudioCapture', '$cfx', 1, 2, 4, 1, 'UNUSED', 0, $now);" && echo "granted in $db"
}
grant "/Library/Application Support/com.apple.TCC/TCC.db"
grant "$home/Library/Application Support/com.apple.TCC/TCC.db"
killall tccd 2>/dev/null || true
echo "captionfx: macOS layer ready"
