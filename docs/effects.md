# Effects

Effects are GLSL fragment shaders, in the style of Shadertoy, with audio inputs. They are
chosen in Settings → Effect or the tray menu, and edited in the effect editor
(Settings → Effect → *Edit code…*, or `captionfx --edit-effect ID`).

## Bundled effects

| Id | Name | Description |
|---|---|---|
| `aurora` | Aurora | Curtains of light that follow the song's mood: slow and cool when calm, fast and fiery when intense. |
| `bars` | Bars | Spectrum bars coloured by height and by the song's mood. |
| `bouncing_letters` | Bouncing Letters | The title dances: each part of the text springs up with the spectrum under it and hops on beats. |
| `chrome_bars` | Chrome Bars | Raymarched chrome equalizer bars on a mirror floor, reflecting a studio sky. |
| `chrome_text` | Chrome Text | The title as bevelled chrome, with a glint sweeping across on beats. |
| `coral` | Coral | A living reaction-diffusion pattern: beats seed new growth, loudness shifts it from spots to winding coral. |
| `festival_lights` | Festival Lights | A string of glass bulbs that swing in time with the music and glow in the song's mood colours. |
| `flames` | Flames | Flames that burn with the song, flaring up on a drop. |
| `flashing_gradient` | Flashing Gradient | A colour gradient across the bar that pulses with loudness and beats. |
| `flashing_squares` | Flashing Squares | Squares that flash on at random, faster with louder music. |
| `hologram` | Hologram | The title as a flickering hologram: scanlines, RGB split and glitches on the beat. |
| `ink` | Ink | Swirling ink in water that churns with the music. |
| `led_meter` | LED Meter | A hi-fi style LED spectrum meter with falling peak dots. |
| `lightning` | Lightning | Crackling electric arcs: a faint glimmer when calm, a storm when intense, full bolts on the hardest hits. |
| `liquid_light` | Liquid Light | Glossy blobs of light that drift, merge and swell with the music. |
| `meadow` | Meadow | Grass and flowers that sway in the song's wind; the seasons turn with its sections. |
| `nebula` | Nebula | A flight through glowing gas clouds; the bass swells them and beats light them up. |
| `neon_sign` | Neon Sign | The title as a buzzing neon sign on a brick wall. |
| `neon_spectrum` | Neon Spectrum | A glowing spectrum line, bass in the middle, with trails drifting outward. |
| `ocean` | Ocean | Rolling waves under a sky that follows the song. |
| `peak_bars` | Peak Bars | Spectrum bars with peak caps that fall back slowly. |
| `plasma` | Plasma | Demo-scene plasma that swirls faster and brighter with the beat. |
| `ribbon` | Ribbon | The live waveform as a glowing ribbon with soft echoes. |
| `ripple_pool` | Ripple Pool | Water that ripples with the music and takes on the song's mood (the default). |
| `scope` | Scope | The waveform as an anti-aliased oscilloscope trace. |
| `sparkles` | Sparkles | Glittering sparks with louder music, and a burst on every beat. |
| `spectrum` | Spectrum | The whole spectrum as a filled curve with a bright edge. |
| `squares` | Squares | An LED-style grid of squares lit by the spectrum. |
| `stained_glass` | Stained Glass | Leaded glass panes lit from behind; a beam of light sweeps across on beats. |
| `starfield` | Starfield | Stars drifting past, at warp speed when the music is intense, with a jump on the drop. |
| `synthwave` | Synthwave | A neon grid racing towards a striped sunset; the mountains are the spectrum. |
| `title_glow` | Title Glow | The window title glows with the music. |
| `title_toy` | Title Toy Scope (remake) | Title Toy's *My Favorite / Up-Down / Scope* rebuilt as a shader. |
| `weather` | Mood Weather | A sky that turns with the song: clear and calm, stormy and wild. |

The exact Title Toy (2002) effects are also available (*Title Toy (2002) originals*); see
[classic-effects.md](classic-effects.md).

## Where effects are found

`<name>.glsl` is searched in these folders, first match wins, so a user copy overrides a
bundled effect of the same name:

| Platform | Folders |
|---|---|
| Linux | `$XDG_CONFIG_HOME/captionfx/effects` (the user folder), `$XDG_DATA_HOME/captionfx/effects`, `<prefix>/share/captionfx/effects`, each `$XDG_DATA_DIRS/captionfx/effects` |
| Windows | `%APPDATA%\captionfx\effects` (the user folder), `%LOCALAPPDATA%\captionfx\effects`, `<prefix>\share\captionfx\effects` |
| macOS | `~/Library/Application Support/CaptionFX/effects` (the user folder), `<prefix>/share/captionfx/effects`, the app bundle's `Resources/effects` |

A program run from its build tree also finds the source tree's `resources/effects`. The
effect editor saves into the user folder; bundled effects are read-only there and *Save*
makes a copy.

A saved effect file is reloaded within half a second, so an external editor works too.

## Writing an effect

An effect defines one function:

```glsl
// @name My Effect
// @description What this effect does, in one line.
// @param speed 0.0 3.0 1.0 "Speed"
// @color tint #40c0ff "Colour"

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float band = texture(iChannel0, vec2(uv.x, 0.25)).r;    // spectrum at this x
  vec3 color = tint * (0.2 + band) * (0.5 + 0.5 * sin(uv.x * 20.0 - iTime * 3.0 * speed));
  vec3 previous = texture(iChannel1, uv).rgb * 0.8;       // trails
  fragColor = vec4(max(color, previous), 1.0);
}
```

`fragCoord` is in device pixels from the bottom-left of the strip. `fragColor.a` is
straight (not premultiplied) alpha. The source is GLSL ES 3.00; on macOS it is compiled as
GLSL 4.10.

### Inputs

| Name | Type | Contents |
|---|---|---|
| `iResolution` | `vec3` | Strip size in pixels (z = 1) |
| `iTime`, `iTimeDelta`, `iFrame` | `float`, `float`, `int` | Seconds since the effect started, seconds since the previous frame, frame number |
| `iChannel0` | `sampler2D` | Audio, 512 × 2: `y = 0.25` the spectrum (log bands, 0..1, bass on the left), `y = 0.75` the waveform (0.5 = silence) |
| `iChannel1` | `sampler2D` | The previous frame, for trails and fades |
| `cfxLevel`, `cfxPeak` | `float` | Smoothed loudness 0..1, and its peak hold |
| `cfxBeat`, `cfxBeats` | `float`, `int` | 1 on a beat decaying to 0; beats so far |
| `cfxExcite` | `float` | Title Toy's excitement 0..1: loudness against the song's recent level |
| `cfxShock`, `cfxShocks` | `float`, `int` | 1 as a hard hit overshoots, fading fast; count |
| `cfxAccent` | `vec3` | Desktop accent colour |
| `cfxTitleArea` | `vec4` | Where the title text is laid out (x, y, w, h in `fragCoord` space) |
| `cfxTitleMask` | `sampler2D` | The title text as coverage (`.r`), same layout as the strip |
| `cfxScale` | `float` | Device-pixel ratio |
| `cfxBackground` | `bool` | The *Draw background* setting: when false, draw only the foreground, with alpha |

Mood inputs, computed only when the effect asks for them with `// @needs` (each `vec2` is
`(fast, slow)`, 0..1):

| Needs | Inputs |
|---|---|
| `mood` | `cfxEnergy` (calm..intense), `cfxBrightness` (warm..bright), `cfxRoughness` (tonal..noisy), `cfxPunch` (squashed..punchy), `cfxPulse` (sparse..driving) |
| `tempo` | `cfxTempo` (BPM, 0 while unknown), `cfxTempoConfidence`, `cfxBeatPhase` (0 on a beat, rising to 1) |
| `speech` | `cfxSpeech`: someone talking, 0..1 |
| `sections` | `cfxBuild` (build-up 0..1), `cfxDrop` (1 on a drop, fading), `cfxDrops`, `cfxSection` (section changes; implies `mood`) |

```glsl
// @needs mood tempo
```

### Helpers

| Function | Purpose |
|---|---|
| `cfxPrevState(fragCoord)`, `cfxState` | Per-pixel memory: what this pixel stored last frame; assign `cfxState` to store a `vec4` for the next frame (it keeps the previous value otherwise) |
| `cfxHash(x)`, `cfxHash2(p)` | Random 0..1 from a `float`, `vec2` or `vec3`; stays random for the large inputs time produces |
| `cfxMood(e)` | Title Toy's colours for an excitement value: cool when calm, red when hot, white on a shock |
| `cfxIntensity()` | Overall calm (0) .. intense (1); needs `// @needs mood speech` |
| `cfxLight(light, background)` | Additive light over a background; only the light, as alpha, when *Draw background* is off |
| `cfxScene(color, back, coverage, light)` | A scene painted over `back`; without a background, only what covers it and the glow |
| `cfxLightOf(written)` | The light in a pixel `cfxLight` wrote, read back from `iChannel1` |

### Options

Comment lines declare options, shown as controls in Settings and stored in
`[shader_params]` as `"<effect>.<option>"`:

```glsl
// @param speed 0.0 3.0 1.0 "Speed"            // slider:   uniform float speed;
// @color tint #40c0ff "Colour"                  // colour:   uniform vec3 tint;
// @toggle flash 1 "Flash on beats"              // checkbox: uniform bool flash;
// @choice style "Bars|Dots|Wave" 0 "Style"      // list:     uniform int style;  (0-based)
```

The label is optional. Other directives:

| Directive | Meaning |
|---|---|
| `// @name`, `// @description` | Shown in the effect list |
| `// @needs mood tempo speech sections` | The analysis the effect uses |
| `// @titletext` | The effect draws the title itself (from `cfxTitleMask`); CaptionFX does not draw a second copy |
| `// @textonly [unless <toggle>]` | The effect only styles the title (always, or while the toggle is off): no tinted backdrop is drawn behind it |

### Includes

`#include "name.glsl"` inserts a file from an `include/` folder next to the effect or in any
effects folder, one level deep. Options declared in an included file appear in every
effect that includes it. Compile errors keep the effect file's own line numbers.

| Include | Provides |
|---|---|
| `palette.glsl` | The shared *Colours* options (system, my favorite, psychedelic, techno, song mood) and `cfx_palette(t)`, `cfx_hsv`, `cfx_hash` |
| `trails.glsl` | The shared *Trail* options and `cfx_trail(fragCoord)` |
| `mood.glsl` | The mood plus the *Mood colours* and *Mood strength* options: `cfx_mood_intensity()`, `cfx_mood_color()`, `cfx_mood_tint(own)`, `cfx_mood_speed()`, `cfx_mood_calm()` |

### Errors

A shader that fails to compile shows its errors in the editor, at their lines, and the
title bar keeps the built-in stand-in until the file compiles. A render failure, such as a
lost GL context, is retried every two seconds.

## Without OpenGL

When no OpenGL ES 3 context can be created, a built-in C++ effect stands in: the matching
draw mode (`bars`, `peak_bars`, `spectrum`, `scope`, `squares`, `sparkles`,
`flashing_squares`, `flashing_gradient`, `title_glow`; `bars` for the others), with the
effect's *Colours* and *Trail* options carried over. `captionfx --status` reports
`"fallback": true`.
