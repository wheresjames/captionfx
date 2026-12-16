// @name Synthwave
// @description A neon grid racing towards a striped sunset in time with the song; the mountains are the spectrum.
// @param speed    0.0 3.0 1.0  "Speed"
// @param horizon  0.3 0.8 0.55 "Horizon height"
// @param glow     0.0 2.0 1.0  "Neon glow"
// @color skyTop  #12052e "Sky"
// @color skyLow  #ff4f7b "Sunset"
// @color grid    #ff2ad4 "Grid"
// @toggle sun 1 "Sun"
// @needs tempo speech sections
#include "mood.glsl"

// Per-pixel memory (the same everywhere): r = how far the grid has run; g = the beat
// phase last frame.

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float aspect = iResolution.x / iResolution.y;
  vec4 prev = cfxPrevState(fragCoord);
  float intensity = cfx_mood_intensity();

  // The grid runs to the song: with a steady tempo, one grid line passes per beat (two
  // when it is intense), so the road pulses in time; otherwise at the music's pace. A
  // build accelerates it, and talking slows it to a cruise.
  float lines_per_beat = intensity > 0.6 ? 2.0 : 1.0;
  float rate = cfxTempoConfidence > 0.4 ? cfxTempo / 60.0 * lines_per_beat : mix(0.8, 2.5, intensity);
  rate = rate * speed * (1.0 + 1.5 * cfxBuild) * (1.0 - 0.6 * cfxSpeech);
  float run = mod(prev.r + iTimeDelta * rate, 1000.0);
  cfxState = vec4(run, 0.0, 0.0, 0.0);
  float beat = cfxTempoConfidence > 0.4 ? exp(-cfxBeatPhase * 5.0) : cfxBeat;

  // The sky and the neon turned towards the song's mood; a section change gives a new sunset.
  float section = float(cfxSection);
  vec3 skyTop = mix(skyTop, cfx_mood_palette(intensity * 0.5, 0.1) * 0.4, moodStrength * 0.6);
  vec3 skyLow = mix(skyLow, cfx_mood_palette(intensity, fract(cfxBrightness.y + 0.3 * section)), moodStrength * 0.7);
  vec3 grid = mix(grid, cfx_mood_palette(min(intensity + 0.3, 1.0), fract(0.8 + 0.3 * section)), moodStrength * 0.5);
  grid = mix(grid, vec3(1.0), clamp(cfxDrop + cfxShock * 0.5, 0.0, 1.0));
  // The backdrop (sky, mountain silhouettes, dark ground), what covers it (the sun's
  // disc), and the neon light on top (sun glow, mountain rims, grid). Without a background
  // only the sun and the neon remain: a wireframe over the title bar.
  vec3 back, light = vec3(0.0);
  float cover = 0.0;
  vec3 color;

  if (uv.y > horizon) {
    // Sky gradient towards the horizon.
    float t = (uv.y - horizon) / (1.0 - horizon);
    back = mix(skyLow, skyTop, smoothstep(0.0, 1.0, t));
    color = back;
    // Striped sun centred on the strip.
    if (sun) {
      // Measured in strip heights so the sun stays large in a short title bar.
      vec2 sp = vec2((uv.x - 0.5) * aspect, uv.y - horizon) / 0.9;
      float r = length(sp);
      float band = (1.0 - horizon) / 0.9;  // visible sun height
      float stripes = step(0.45, fract(sp.y / band * 4.0 - iTime * 0.25)) + step(0.5, sp.y / band);
      float disc = smoothstep(1.01, 0.99, r) * min(stripes, 1.0);
      vec3 sunColor = mix(vec3(1.0, 0.86, 0.35), skyLow, clamp(sp.y / band, 0.0, 1.0));
      color = mix(color, sunColor, disc);
      cover = disc;
      light += skyLow * 0.3 * exp(-max(r - 1.0, 0.0) * 2.5) * (0.8 + 0.6 * beat * intensity + 1.5 * cfxDrop);  // glow
    }
    // Mountains from the mirrored spectrum, in silhouette.
    float x = abs(uv.x * 2.0 - 1.0);
    float ridge = horizon + (1.0 - horizon) * 0.55 * texture(iChannel0, vec2(x, 0.25)).r;
    if (uv.y < ridge) {
      back = mix(skyTop * 0.6, grid * 0.25, 0.3);
      color = back;
      cover = 0.0;
      light = grid * glow * smoothstep(2.0 / iResolution.y, 0.0, ridge - uv.y);  // neon rim
    }
  } else {
    // Ground: perspective grid scrolling towards the viewer.
    float depth = 1.0 / max(horizon - uv.y, 1e-3);
    vec2 g = vec2((uv.x - 0.5) * aspect * depth * 0.6, depth * 0.35 + run);
    vec2 w = fwidth(g);
    vec2 lines = abs(fract(g) - 0.5) / w;
    // Each line set fades out where its lines would be closer than ~3 pixels (no moire).
    vec2 visible = clamp(1.0 - (w - 0.3) * 2.5, 0.0, 1.0);
    vec2 each = (1.0 - min(lines, 1.0)) * visible;
    float line = max(each.x, each.y);
    // Fade lines into the distance before they get denser than a pixel.
    float fog = exp(-depth * 0.22) * smoothstep(0.0, 0.25, horizon - uv.y + 0.02);
    back = skyTop * 0.25 + skyLow * 0.25 * exp(-(horizon - uv.y) * 12.0);  // with the horizon haze
    color = back;
    light = grid * line * fog * (0.5 + 0.4 * intensity + 0.4 * cfxLevel + 0.8 * beat * intensity + cfxDrop) * glow;
  }
  // Against a title bar rather than a dark sky, the neon needs more strength to read.
  if (!cfxBackground) light = min(light * 2.2, vec3(1.0));
  fragColor = cfxScene(color, back, cover, light);
}
