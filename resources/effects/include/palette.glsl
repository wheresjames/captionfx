// Shared colours and helpers for the CaptionFX effects (Colors in the classic layer model).
// An effect that includes this file gets these options automatically:
//
// @choice palette "System Color|My Favorite|Psychedelic|Techno|Song mood" 4 "Colours"
// @needs mood speech
// @color  fav1 #0d1a80 "Favourite colour 1"
// @color  fav2 #1acce6 "Favourite colour 2"
// @color  fav3 #ffffff "Favourite colour 3"

float cfx_hash(vec2 p) { return cfxHash(p); }

vec3 cfx_hsv(float h, float s, float v) {
  vec3 k = clamp(abs(mod(h * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
  return v * mix(vec3(1.0), k, clamp(s, 0.0, 1.0));
}

/// Colour for t in 0..1 (intensity or position) from the chosen scheme.
vec3 cfx_palette(float t) {
  t = clamp(t, 0.0, 1.0);
  if (palette == 0) {  // System Color: around the desktop accent
    vec3 dark = cfxAccent * 0.3, light = mix(cfxAccent, vec3(1.0), 0.6);
    return t < 0.6 ? mix(dark, cfxAccent, t / 0.6) : mix(cfxAccent, light, (t - 0.6) / 0.4);
  }
  if (palette == 1)  // My Favorite: three stops
    return t < 0.5 ? mix(fav1, fav2, t * 2.0) : mix(fav2, fav3, t * 2.0 - 1.0);
  if (palette == 4) {  // Song mood: cool sea colours when calm, embers to gold when intense
    float e = cfxIntensity();
    float lift = 0.15 * cfxBrightness.y;  // bright-sounding music a little lighter
    vec3 calm = t < 0.5 ? mix(vec3(0.02, 0.12, 0.20), vec3(0.10, 0.65, 0.62), t * 2.0)
                        : mix(vec3(0.10, 0.65, 0.62), vec3(0.75, 1.00, 0.92), t * 2.0 - 1.0);
    vec3 hot = t < 0.5 ? mix(vec3(0.30, 0.00, 0.06), vec3(1.00, 0.22, 0.05), t * 2.0)
                       : mix(vec3(1.00, 0.22, 0.05), vec3(1.00, 0.92, 0.55), t * 2.0 - 1.0);
    vec3 c = mix(calm, hot, smoothstep(0.15, 0.85, e)) + lift * t;
    return mix(c, vec3(1.0), clamp(cfxShock, 0.0, 1.0) * 0.7);
  }
  if (palette == 2) {  // Psychedelic: hue drifts with time and loudness, jumps on beats
    float hue = iTime * (0.05 + 0.25 * cfxLevel) + float(cfxBeats) * 0.08;
    return cfx_hsv(hue + t * 0.75, 0.9, 0.55 + 0.45 * clamp(t + 0.3, 0.0, 1.0));
  }
  // Techno: neon colours that step on every beat, with a white flash.
  vec3 neon[5] = vec3[5](vec3(1.0, 0.0, 0.8), vec3(0.0, 1.0, 1.0), vec3(0.4, 1.0, 0.0),
                         vec3(1.0, 0.9, 0.0), vec3(0.3, 0.2, 1.0));
  int i = cfxBeats % 5;
  vec3 a = neon[i], b = neon[(i + 1) % 5];
  vec3 c = t < 0.75 ? a : mix(a, b, (t - 0.75) / 0.25);
  return mix(c, vec3(1.0), cfxBeat * 0.35);
}

/// Straight-alpha "over": top drawn on bottom.
vec4 cfx_over(vec4 top, vec4 bottom) {
  float a = top.a + bottom.a * (1.0 - top.a);
  if (a <= 0.0) return vec4(0.0);
  return vec4((top.rgb * top.a + bottom.rgb * bottom.a * (1.0 - top.a)) / a, a);
}
