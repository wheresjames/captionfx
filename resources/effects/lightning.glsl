// @name Lightning
// @description Crackling electric arcs that follow the song: a faint glimmer when calm, a storm of arcs when it is intense, full bolts on the hardest hits.
// @param arcs      1.0 4.0 3.0 "Most arcs"
// @param jitter    0.2 3.0 1.0 "Crackle speed"
// @param thickness 0.5 3.0 1.0 "Bolt thickness"
// @param afterglow 0.0 0.95 0.7 "Afterglow"
// @color core #f2f6ff "Core"
// @color halo #4a7dff "Glow"
// @needs tempo speech sections
#include "mood.glsl"

// Per-pixel memory (the same everywhere): r = beats counted from the beat phase,
// g = the beat phase last frame.

float hash(float n) { return cfxHash(n); }
float noise(float x) {
  float i = floor(x), f = fract(x);
  return mix(hash(i), hash(i + 1.0), f * f * (3.0 - 2.0 * f)) * 2.0 - 1.0;
}
// Jagged 1D fractal noise: big kinks plus fine crackle.
float bolt(float x, float seed) {
  float v = 0.0, a = 0.5, f = 1.0;
  for (int i = 0; i < 5; ++i) {
    v += a * noise(x * f + seed * 17.0);
    f *= 2.2;
    a *= 0.5;
  }
  return v;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float x = fragCoord.x / iResolution.y;  // strip-height units
  float px = 1.0 / iResolution.y;
  float w = thickness * cfxScale;
  vec4 prev = cfxPrevState(fragCoord);

  float intensity = cfx_mood_intensity();
  float build = cfxBuild;

  // The arcs re-route on the music's own grid: on every beat (and more often as it gets
  // intense, or as a build charges up) when the tempo is steady, otherwise at its pace.
  float count = prev.r;
  if (cfxBeatPhase < prev.g - 0.5) count = mod(count + 1.0, 4096.0);
  cfxState = vec4(count, cfxBeatPhase, 0.0, 0.0);
  float per_beat = floor(mix(1.0, 4.0, max(intensity, build)) * jitter + 0.5);
  float tick = cfxTempoConfidence > 0.4
                   ? count * 8.0 + floor(cfxBeatPhase * max(per_beat, 1.0))
                   : floor(iTime * jitter * mix(2.0, 14.0, intensity));

  // How charged the air is: the song's intensity, a build charging it up, a hit.
  float charge = clamp(0.12 + 0.75 * intensity + 0.5 * build + 0.6 * cfxBeat * intensity, 0.0, 1.6);
  charge *= 1.0 - 0.6 * cfxSpeech;
  vec3 glowColor = cfx_mood_tint(halo);
  vec3 coreColor = mix(core, vec3(1.0), clamp(cfxDrop + cfxShock, 0.0, 1.0));

  // Calm music: one faint arc; intense music: up to "Most arcs".
  float lit_arcs = 1.0 + (arcs - 1.0) * clamp(intensity * 1.2 + build, 0.0, 1.0);
  vec3 color = vec3(0.0);
  for (int i = 0; i < 4; ++i) {
    float fi = float(i);
    float presence = clamp(lit_arcs - fi, 0.0, 1.0);
    if (presence <= 0.0) break;
    float seed = fi * 3.7 + tick * 0.13;
    float amp = 0.12 + 0.3 * charge;
    float y = 0.5 + amp * bolt(x * 0.9, seed);
    // A forked branch that peels off and fades along the arc.
    float branch = y + 0.3 * amp * bolt(x * 2.3, seed + 5.0) * smoothstep(0.2, 0.9, fract(x * 0.15 + hash(seed)));
    float d = abs(uv.y - y) / px;
    float db = abs(uv.y - branch) / px;
    float e = charge * presence;
    color += coreColor * smoothstep(w, 0.0, d) * e;
    color += glowColor * (exp(-d / (5.0 * w)) * 0.6 + exp(-db / (3.0 * w)) * 0.35) * e;
  }

  // A full bolt, top to bottom, on a shock or a drop.
  float strike = max(cfxShock, cfxDrop);
  if (strike > 0.02) {
    float seed = float(cfxShocks + 7 * cfxDrops);
    float aspect = iResolution.x / iResolution.y;
    float xb = aspect * (0.1 + 0.8 * hash(seed + 1.0)) + 0.25 * bolt(uv.y * 2.0, seed);
    float d = abs(x - xb) / px;
    color += coreColor * smoothstep(w * 1.5, 0.0, d) * strike * 1.5;
    color += glowColor * exp(-d / (8.0 * w)) * strike;
  }
  color += glowColor * 0.35 * max(cfxBeat * intensity, strike);  // the bar flashes on a strike

  // Afterglow: the previous frame lingers in the glow colour.
  vec3 previous = cfxLightOf(texture(iChannel1, uv));
  color = max(color, previous * afterglow * vec3(0.8, 0.85, 1.0));
  fragColor = cfxLight(color, vec3(0.0));
}
