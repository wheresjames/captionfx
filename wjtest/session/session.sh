#!/bin/sh
# CaptionFX's test music on Linux: a wjtest session hook ([prepare.linux] session_hooks), run
# at every login on a VM and once at the start of a container's session. Plays the test
# tracks looping in mpv, in the background: MPRIS publishes each song, and the checks drive
# it through its IPC socket. (The test windows are the checks' own: wjtest's testwindows.)
dir=/usr/local/share/captionfx-session
log=${WJTEST_LOGS:-$HOME/.cache/wjtest}
mkdir -p "$log"

sock=${XDG_RUNTIME_DIR:-/tmp}/wjtest-mpv.sock
rm -f "$sock"
if [ -n "${WJTEST_CONTAINER:-}" ]; then mpv_extra="--ao=pulse --volume=80"; else mpv_extra="--volume=70"; fi
# shellcheck disable=SC2086
mpv --no-video --no-terminal --loop-playlist=inf $mpv_extra --input-ipc-server="$sock" \
  "$dir"/media/track*.wav >"$log/mpv.log" 2>&1 &
for _ in $(seq 50); do [ -S "$sock" ] && break; sleep 0.1; done
exit 0
