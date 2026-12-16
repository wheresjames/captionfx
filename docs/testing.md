# Testing

## Unit tests

GoogleTest suites in `tests/`, built with `CAPTIONFX_BUILD_TESTING` (the `dev` and
`sanitize` presets):

```sh
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
```

| Suite | Covers |
|---|---|
| `analyzer_tests` | FFT, bands, beats, silence, excitement, robustness to invalid samples, the triple buffer, WAV reading |
| `mood_tests` | Mood, tempo, speech, sections, build-ups and drops against the standard test signals |
| `engine_tests` | Every layer combination, determinism, backdrops, recreated title bars, transitions, corners, shader fallback and retry |
| `classic_tests` | The Title Toy reproduction |
| `shader_tests` | Option parsing, includes, error parsing, rendering through EGL (skipped without a GL device) |
| `config_tests` | TOML round trips (including randomized ones), clamping, warnings, files |
| `geometry_tests` | Title strips, CSD handling, widget placement, struts and work areas |
| `title_style_tests` | Window manager settings parsers, button layouts, bar colours, edge fades |
| `title_tests`, `surface_tests`, `status_tests`, `window_report_tests`, `protocol_tests` | Title transitions, the canvas, `--status` JSON, KWin/GNOME window reports, the GNOME extension's messages and instance commands |

ctest also renders each built-in draw mode, modern and classic, with `captionfx-render`.

The `sanitize` preset runs everything under AddressSanitizer and UndefinedBehaviorSanitizer;
`tests/lsan.supp` lists leaks in Fontconfig and the GL driver that outlive the process by
design.

## Build matrix

```sh
scripts/check-builds.sh
```

Builds and tests every preset (`dev`, `headless`, `sanitize`, `release`), so a change that
breaks a configuration that is not built every day shows up.

## GitHub Actions

`.github/workflows/release.yml` runs the build matrix on Linux, the unit tests on Windows,
and checks the installers on Linux and Windows. It doesn't run on an ordinary push: Run
workflow runs it by hand (tests and checks, no Release), and pushing a tag `v<version>`
runs it all and makes a draft Release.

macOS runs only when Run workflow's **macOS** box is ticked: one job with the unit tests,
`install.sh` and the Homebrew formula (`packaging/release/check-macos.sh`). GitHub's macOS
runners are often not there at all, and a job that gets none is cancelled and fails the
run, so a tag doesn't ask for one. Before tagging, check macOS on a Mac VM instead:
`wjtest test macos27`, or `wjtest task tests-macos macos27` for the unit tests alone.

## Desktop checks

The behaviour on real desktops (placement over title bars, focus, fullscreen, the widget,
the tray, installing, quitting, staying off the network) is checked with
[wjtest](https://github.com/wheresjames/wjtest) in containers, virtual machines and on
physical machines. `wjtest.toml` describes the machines and how CaptionFX is built and
installed on each; `wjtest/` holds the checks (`wjtest/checks/run.py`), the test music and
per-platform preparation. See [wjtest/README.md](../wjtest/README.md) for the machines and
the list of checks.

```sh
wjtest test --containers    # GNOME, KDE and XFCE in containers, about two minutes each
wjtest test --all           # and the virtual and physical machines
wjtest test --repeat 3      # each check three times: flaky ones show as passed k of N
```

The checks drive CaptionFX from outside only: window system tools, screenshots, the
configuration file, `captionfx --status` and `captionfx --quit`.
