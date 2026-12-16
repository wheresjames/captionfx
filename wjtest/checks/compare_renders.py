#!/usr/bin/env python3
"""Compares two sets of captionfx-render contact sheets, effect by effect: the reference
renderer (native EGL on Linux) against another (ANGLE on Direct3D on Windows), as
as `wjtest task renders` asks. Same effects, same test signal, same frame clock, so the
sheets differ only by the GPU's arithmetic: a mean difference of a few levels is rounding,
far more is a renderer that draws something else.

  compare_renders.py <reference dir> <other dir> <report.md> [--limit LEVELS]

Writes a Markdown report with the numbers and both sheets per effect; exits 1 when an
effect is missing on either side or differs by more than the limit (mean absolute
difference over all channels, in 8-bit levels)."""

from __future__ import annotations

import argparse
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from image import Image  # noqa: E402


def mean_abs_diff(a: Image, b: Image) -> float:
    n = min(len(a.data), len(b.data))
    if not n:
        return 255.0
    return sum(abs(x - y) for x, y in zip(a.data[:n], b.data[:n])) / n


def changed_share(a: Image, b: Image, levels: int = 24) -> float:
    """Share of pixels whose largest channel difference exceeds levels."""
    n = min(a.width * a.height, b.width * b.height)
    if not n:
        return 1.0
    count = 0
    for i in range(n):
        p, q = a.data[i * 3:i * 3 + 3], b.data[i * 3:i * 3 + 3]
        if max(abs(x - y) for x, y in zip(p, q)) > levels:
            count += 1
    return count / n


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("reference")
    p.add_argument("other")
    p.add_argument("report")
    p.add_argument("--limit", type=float, default=3.0)
    p.add_argument("--reference-name", default="native EGL")
    p.add_argument("--other-name", default="ANGLE")
    args = p.parse_args()

    out = os.path.dirname(os.path.abspath(args.report))
    os.makedirs(os.path.join(out, "sheets"), exist_ok=True)
    names = sorted({f for d in (args.reference, args.other) for f in os.listdir(d) if f.endswith(".png")})
    rows, failed = [], []
    for name in names:
        effect = name[:-4]
        ra, rb = os.path.join(args.reference, name), os.path.join(args.other, name)
        if not (os.path.exists(ra) and os.path.exists(rb)):
            rows.append((effect, None, None, "missing on " + (args.other_name if os.path.exists(ra) else args.reference_name)))
            failed.append(effect)
            continue
        a, b = Image.from_png(open(ra, "rb").read()), Image.from_png(open(rb, "rb").read())
        if (a.width, a.height) != (b.width, b.height):
            rows.append((effect, None, None, f"sizes differ: {a.width}x{a.height} vs {b.width}x{b.height}"))
            failed.append(effect)
            continue
        mad, share = mean_abs_diff(a, b), changed_share(a, b)
        ok = mad <= args.limit
        if not ok:
            failed.append(effect)
        rows.append((effect, mad, share, "✅" if ok else "❌"))
        for side, src in (("ref", ra), ("other", rb)):
            shutil.copyfile(src, os.path.join(out, "sheets", f"{effect}-{side}.png"))

    lines = [f"# Renderers: {args.reference_name} vs {args.other_name}", "",
             f"{len(names)} effects; limit: mean difference ≤ {args.limit:g} levels (of 255). "
             f"**{len(names) - len(failed)} within, {len(failed)} not.**", "",
             "| Effect | Mean difference | Pixels off by > 24 levels | |", "|---|---|---|---|"]
    for effect, mad, share, verdict in rows:
        if mad is None:
            lines.append(f"| {effect} | | | ❌ {verdict} |")
        else:
            lines.append(f"| {effect} | {mad:.2f} | {share:.1%} | {verdict} |")
    for effect, mad, _, _ in rows:
        if mad is None:
            continue
        lines += ["", f"## {effect} ({mad:.2f})", "",
                  f"{args.reference_name}: ![{effect}](sheets/{effect}-ref.png)", "",
                  f"{args.other_name}: ![{effect}](sheets/{effect}-other.png)"]
    with open(args.report, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print(f"{len(names) - len(failed)}/{len(names)} effects within {args.limit:g} levels; report: {args.report}")
    if failed:
        print("differ or missing: " + ", ".join(failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
