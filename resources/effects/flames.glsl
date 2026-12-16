// @name Flames
// @description Flames that burn with the song: a low candle glow when calm, a roaring blaze when intense, flaring up on a drop.
// @param height 0.2 2.0 1.0 "Flame height"
// @param speed  0.2 3.0 1.0 "Flicker speed"
// @color hot  #ffe066 "Tip colour"
// @color cool #e0301a "Base colour"
// @needs speech sections
#include "mood.glsl"

// Per-pixel memory (the same everywhere): r = how far the flames have risen, so the
// flicker speeds up and slows down without jumping.

float hash(vec2 p) { return cfxHash(p); }

float noise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}

float fbm(vec2 p) {
  float v = 0.0, a = 0.5;
  for (int i = 0; i < 4; ++i) {
    v += a * noise(p);
    p = p * 2.03 + vec2(1.7, 9.2);
    a *= 0.5;
  }
  return v;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float x = fragCoord.x / iResolution.y;  // strip-height units
  vec4 prev = cfxPrevState(fragCoord);

  float intensity = cfx_mood_intensity();
  float build = cfxBuild;
  float flare = max(cfxDrop, cfxShock * 0.6);

  // Calm: a slow, lazy flicker; intense: a fast roar.
  float rate = speed * mix(0.5, 1.8, intensity) * (1.0 + build) * (1.0 - 0.5 * cfxSpeech);
  float t = mod(prev.r + iTimeDelta * rate, 1000.0);
  cfxState = vec4(t, 0.0, 0.0, 0.0);

  // Taller where that part of the spectrum is loud, and with the song's intensity; a
  // build stokes the fire and a drop makes it flare up to the top.
  float band = texture(iChannel0, vec2(fract(uv.x * 0.8), 0.25)).r;
  float reach = height * (mix(0.2, 0.5, intensity) + mix(0.4, 0.9, intensity) * band + 0.3 * cfxBeat * intensity +
                          0.35 * build + 0.8 * flare);
  // Rough music makes the flames more ragged.
  float ragged = mix(0.25, 0.5, cfxRoughness.y);
  float n = fbm(vec2(x * 2.0, uv.y * 3.0 - t * 2.5));
  float flame = smoothstep(reach, 0.0, uv.y + ragged * (n - 0.5) * 1.4);
  // Calm music smoulders (deep red, never white); intense music burns yellow-white.
  float heat = clamp(flame * (0.5 + 0.7 * n) * mix(0.55, 1.0, max(intensity, flare)), 0.0, 1.0);

  // Colours: calm music burns cooler (towards the mood's calm colour, a gas-blue edge),
  // intense music hotter; a drop burns white.
  vec3 base = mix(cool, cfx_mood_palette(intensity, cfxBrightness.y), moodStrength * 0.6);
  vec3 tip = mix(hot, mix(hot, vec3(1.0), 0.3), intensity);
  base = mix(base, vec3(0.15, 0.35, 1.0), (1.0 - intensity) * 0.35 * moodStrength);
  vec3 color = mix(base, tip, pow(heat, 1.6)) * smoothstep(0.0, 0.6, heat);
  color += vec3(1.0, 0.9, 0.7) * pow(heat, 6.0) * (0.35 + 0.6 * flare);  // white-hot cores
  // Embers drifting up as the fire builds: small sparks, swaying as they rise.
  float size = 4.0 * cfxScale;
  vec2 q = vec2(fragCoord.x, fragCoord.y - t * 18.0 * cfxScale) / size;
  q.x += 0.5 * sin(q.y * 0.7 + floor(q.x) * 2.1);
  vec2 cell = floor(q);
  float spark = step(0.97 - 0.06 * (build + 0.5 * intensity), hash(cell));
  vec2 at = vec2(hash(cell + 1.3), hash(cell + 4.1)) * 0.6 + 0.2;
  float dot_ = smoothstep(0.22, 0.05, length(fract(q) - at));
  color += mix(tip, vec3(1.0, 0.6, 0.2), 0.5) * spark * dot_ * (0.3 + build + 0.5 * intensity) * smoothstep(1.0, 0.3, uv.y);

  fragColor = cfxLight(color, vec3(0.0));
}
