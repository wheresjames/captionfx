# Classic effects

CaptionFX descends from **Title Toy** (2002), a Winamp visualization plugin
(`vis_titletoy.dll`) that drew into the active window's caption, and **CaptionFX 2.0**
(2003). The *Title Toy (2002) originals* entry reproduces the plugin's effects exactly
(`src/core/classic.cpp`); the modern shader effects are their successors.

## Choosing them

Settings → Effect → *Title Toy (2002) originals*, or the tray menu. While selected, the
original three menus appear:

| Colors | Fade | Draw |
|---|---|---|
| System Color, **My Favorite**, Psychedelic, Techno | **Up / Down**, Right / Left, Slow, Fast, Off | **Scope**, FFT, Sparkles, Simple Flashing Squares, Simple Flashing Gradient, Squares, Peak, Bars |

The defaults (bold) are the plugin's registry defaults. In `config.toml` they are
`[effect] classic = true` with `colors`, `fade` and `draw` ids (`captionfx-render --list`).

## How they are reproduced

The plugin was disassembled and each routine ported, keeping its arithmetic:

- **Frames.** Winamp called the plugin every 25 ms. CaptionFX steps the effect at 40 frames
  per second whatever its own frame rate.
- **Audio.** Winamp handed plugins the newest 576 samples per channel as signed 8-bit, and a
  576-bin linear spectrum as unsigned 8-bit. CaptionFX's analyser fills the same buffers
  (`AudioFrame::classic_wave`, `classic_spectrum`) from a 1024-point FFT per channel. Winamp's
  spectrum scaling is undocumented; a square-root magnitude curve reproduces its look.
- **Automatic gain.** Each channel's peak-to-peak range is tracked and its gain pulled
  towards making it 200 (of 255): down by 1/16 per frame when exceeded, up by 1/2048 per
  frame when quieter.
- **Colours.** One base colour per frame, brightened per channel by that channel's
  level. *My Favorite* is red rising with the left level against cyan, turning white
  when both channels overshoot. That white flash is the *shock* that the modern effects get
  as `cfxShock`.
- **Pixels.** The effects draw into a 24-bit bottom-up DIB the size of the caption, rows
  padded to four bytes, addressed through one linear byte offset with the original
  `offset < size - 3` guard, so effects that run past a row end bleed into the next row as
  they did. Integer division truncates and float-to-int conversions truncate (MSVC
  `_ftol`). *Simple Flashing Gradient* and *Squares* painted the caption directly with GDI
  and are drawn top-down without the DIB or a fade.
- **Scale.** Title Toy drew at the caption's pixel size. On a HiDPI screen the effect is
  computed at logical pixels and scaled up with nearest-neighbour sampling, which keeps its
  chunky look.

Comments in `classic.cpp` name each routine's address in the original DLL (image base
`0x10000000`), so every function can be checked against the disassembly.

## Title Toy's excitement in the modern effects

The plugin's automatic gain and colour logic are kept for every effect: `AudioFrame::excite`
(the shader input `cfxExcite`) is the waveform's peak-to-peak range under that gain, with its
per-frame rates turned into times (0.27 s down, 34 s up) so they do not depend on the
analysis rate. `cfxMood(cfxExcite)` gives Title Toy's colours for it, and the `title_toy`
shader effect rebuilds *My Favorite / Up-Down / Scope* on top of these values.
