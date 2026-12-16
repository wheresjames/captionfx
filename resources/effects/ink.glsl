// @name Ink
// @description Swirling ink in water that churns with the music.
// @param scale    0.3 3.0 1.6  "Pattern size"
// @param flow     0.0 2.0 0.6  "Flow speed"
// @param swirl    0.0 2.0 1.0  "Swirl"
// @param contrast 0.5 2.5 1.3  "Contrast"
#include "palette.glsl"

float noise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(mix(cfx_hash(i), cfx_hash(i + vec2(1, 0)), u.x),
             mix(cfx_hash(i + vec2(0, 1)), cfx_hash(i + vec2(1, 1)), u.x), u.y);
}

float fbm(vec2 p) {
  float v = 0.0, a = 0.5;
  mat2 turn = mat2(0.8, 0.6, -0.6, 0.8);
  for (int i = 0; i < 5; ++i) {
    v += a * noise(p);
    p = turn * p * 2.0 + 3.1;
    a *= 0.5;
  }
  return v;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 p = fragCoord / iResolution.y / scale;
  float t = iTime * flow;
  // Domain warping: the noise is sampled through two layers of itself, which turns
  // plain clouds into folded, curling ink. Loudness and beats stir it harder.
  float stir = swirl * (0.8 + 1.6 * cfxLevel + 1.2 * cfxBeat);
  vec2 q = vec2(fbm(p + vec2(0.0, t * 0.3)), fbm(p + vec2(5.2, 1.3) - t * 0.2));
  vec2 r = vec2(fbm(p + stir * q + vec2(1.7, 9.2) + t * 0.15), fbm(p + stir * q + vec2(8.3, 2.8) - t * 0.12));
  float f = fbm(p + stir * r);

  // Mostly dark water; the ink shows where the folded field is dense.
  float v = pow(smoothstep(0.42, 0.9, f), contrast);
  vec3 ink = cfx_palette(clamp(length(q) * 1.1 - 0.15, 0.0, 1.0));
  vec3 color = mix(vec3(0.015, 0.015, 0.03), ink * (0.75 + 0.5 * cfxLevel), v);
  color += cfx_palette(1.0) * pow(v, 5.0) * (0.25 + 0.75 * cfxBeat);  // bright folds flare on beats
  fragColor = vec4(color, 1.0);
}
