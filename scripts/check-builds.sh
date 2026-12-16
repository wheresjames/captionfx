#!/bin/sh
# Builds CaptionFX in every configuration of CMakePresets.json and runs the tests where there
# are any: a change that breaks one CaptionFX isn't usually built with (no Qt, the sanitizers)
# shows here. Each in its own tree under $1 (default: build-check/ in the source tree).
#
#   scripts/check-builds.sh [build-root]        # or: wjtest task builds <linux machine>
set -eu
SRC=$(cd "$(dirname "$0")/.." && pwd)
ROOT=${1:-$SRC/build-check}
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}
failed=""
mkdir -p "$ROOT"
cd "$SRC"  # the presets are read from the current directory
log() { printf '==> %s\n' "$*" >&2; }

# preset, then whether it has tests (release builds without them)
for entry in dev:tests headless:tests sanitize:tests release:none; do
  preset=${entry%%:*}
  dir=$ROOT/$preset
  log "$preset: configure, build$( [ "${entry#*:}" = tests ] && echo ', test' ) ($dir)"
  if ! cmake --preset "$preset" -B "$dir" >"$ROOT/$preset.log" 2>&1 ||
     ! cmake --build "$dir" -j "$JOBS" >>"$ROOT/$preset.log" 2>&1; then
    log "$preset: BUILD FAILED (log: $ROOT/$preset.log)"
    tail -20 "$ROOT/$preset.log" >&2
    failed="$failed $preset"
    continue
  fi
  if [ "${entry#*:}" = tests ] &&
     ! ctest --test-dir "$dir" -j "$JOBS" --output-on-failure >>"$ROOT/$preset.log" 2>&1; then
    log "$preset: TESTS FAILED (log: $ROOT/$preset.log)"
    grep -E "tests passed|Failed|\*\*\*" "$ROOT/$preset.log" | tail -20 >&2
    failed="$failed $preset"
    continue
  fi
  log "$preset: ok"
done

if [ -n "$failed" ]; then
  log "failed:$failed"
  exit 1
fi
log "every preset builds and passes its tests"
