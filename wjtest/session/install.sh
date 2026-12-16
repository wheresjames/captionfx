#!/bin/sh
# Makes CaptionFX's test music, for the session hook (session.sh) to play. Run as root from
# the copy of the files wjtest's [prepare] stages: by prepare/linux.sh (VMs), and as
# [prepare.container]'s script itself (container images); mpv and its MPRIS plugin are in
# wjtest.toml's [prepare.linux.packages].
set -eu
here=$(cd "$(dirname "$0")" && pwd)
dir=/usr/local/share/captionfx-session

for tool in mpv python3; do
  command -v $tool >/dev/null || { echo "captionfx session: $tool is not installed" >&2; exit 1; }
done
install -d "$dir/media"
python3 "$here/make_tracks.py" "$dir/media"
chmod 0644 "$dir"/media/*.wav
