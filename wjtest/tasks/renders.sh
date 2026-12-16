#!/bin/sh
# wjtest task renders <guest>: every shader effect through captionfx-render here (native EGL)
# and in the Windows guest (ANGLE on Direct3D 11), same test signal and frame clock;
# compare_renders.py compares the sheets.
#
# From wjtest: WJTEST_GUEST, WJTEST_OUT (this run's results), WJTEST_SRC (the repository),
# WJTEST (how to call wjtest). WJTEST_RENDER picks the Linux captionfx-render.
set -eu
G=$WJTEST_GUEST
OUT=$WJTEST_OUT
SRC=$WJTEST_SRC
ARGS='--frames 6 --every 0.25 --fps 30 --size 600x32'
log()  { printf '==> %s\n' "$*" >&2; }
warn() { printf 'warning: %s\n' "$*" >&2; }
die()  { printf 'error: %s\n' "$*" >&2; exit 1; }

render=${WJTEST_RENDER:-}
if [ -z "$render" ]; then
  for c in "$SRC"/build/captionfx-render "$SRC"/build-release/captionfx-render "$SRC"/build-install/captionfx-render; do
    [ -x "$c" ] && { render=$c; break; }
  done
fi
[ -n "$render" ] && [ -x "$render" ] ||
  die "no Linux captionfx-render (build one, e.g. cmake --preset dev && cmake --build build, or set WJTEST_RENDER)"
$WJTEST ssh "$G" -- 'Test-Path "$env:LOCALAPPDATA\Programs\CaptionFX\bin\captionfx-render.exe"' | grep -q True ||
  die "captionfx-render is not installed in $G (wjtest deploy $G)"

effects=$(for f in "$SRC"/resources/effects/*.glsl; do basename "$f" .glsl; done)
mkdir -p "$OUT/native" "$OUT/angle"
log "rendering $(echo "$effects" | wc -l) effects here ($render)"
for e in $effects; do
  # shellcheck disable=SC2086
  "$render" --shader "$e" $ARGS "$OUT/native/$e.png" >/dev/null 2>"$OUT/native/$e.log" ||
    warn "$e: the native render failed (see $OUT/native/$e.log)"
done
log "rendering them in $G (ANGLE)"
$WJTEST ssh "$G" -- "\$ErrorActionPreference = 'Continue'; \$r = \"\$env:USERPROFILE\\.cache\\wjtest\\renders\"; Remove-Item -Recurse -Force \$r -EA SilentlyContinue; New-Item -ItemType Directory -Force \$r | Out-Null;
  foreach (\$e in '$(echo $effects | tr ' ' ',')'.Split(',')) {
    & \"\$env:LOCALAPPDATA\\Programs\\CaptionFX\\bin\\captionfx-render.exe\" --shader \$e $ARGS \"\$r\\\$e.png\" *> \"\$r\\\$e.log\"
    if (\$LASTEXITCODE) { Write-Host \"\${e}: render failed\" }
  }; exit 0" || warn "rendering in $G failed"
$WJTEST cp "$G:.cache/wjtest/renders/*" "$OUT/angle/" || die "could not copy the renders back"
python3 "$SRC/wjtest/checks/compare_renders.py" "$OUT/native" "$OUT/angle" "$OUT/report.md" \
  --reference-name "native EGL ($(uname -s))" --other-name "ANGLE (Direct3D 11, $G)"
echo "$OUT/report.md"
