// @name Sparkles
// @description Glittering sparks with louder music, and a burst on every beat.
// @param density 0.0 2.0 1.0 "Sparkle amount"
// @param burst   0.0 40.0 25.0 "Burst size"
// @param size    0.5 3.0 1.2 "Sparkle size"
#include "palette.glsl"
#include "trails.glsl"

float dot2(vec2 p, vec2 c, float r) { vec2 d = p - c; return exp(-0.693 * dot(d, d) / (r * r)); }

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 res = iResolution.xy;
  float r = max(0.8, size * cfxScale);
  vec4 drawn = vec4(0.0);

  // Ambient sparkles: each cell may hold one spark per time slot, likelier when loud.
  float cell = res.y * 0.5;
  for (int phase = 0; phase < 2; ++phase) {
    float slot = 0.7;
    float t = iTime / slot + float(phase) * 0.5;
    float k = floor(t);
    float life = 1.0 - fract(t);
    vec2 id = floor(fragCoord / cell);
    vec2 seed = id + vec2(k * 7.3, float(phase) * 13.1);
    float chance = density * (0.08 + 1.5 * cfxLevel * cfxLevel);
    if (cfx_hash(seed) < chance) {
      vec2 c = (id + vec2(cfx_hash(seed + 1.7), cfx_hash(seed + 4.2))) * cell;
      float twinkle = 0.6 + 0.4 * sin(iTime * 25.0 + cfx_hash(seed) * 40.0);
      float a = dot2(fragCoord, c, r) * life * twinkle;
      drawn = cfx_over(vec4(cfx_palette(cfx_hash(seed + 9.1)), a), drawn);
    }
  }

  // Beat burst: sparks fly from a random point; age comes from the decaying beat pulse.
  float age = -0.15 * log2(max(cfxBeat, 1e-4));
  if (age < 0.7) {
    float b = float(cfxBeats);
    vec2 origin = vec2(mix(0.1, 0.9, cfx_hash(vec2(b, 3.0))) * res.x, res.y * 0.5);
    int n = int(burst);
    for (int i = 0; i < 40; ++i) {
      if (i >= n) break;
      float fi = float(i);
      float angle = cfx_hash(vec2(b, fi)) * 6.2831853;
      float speed = mix(0.5, 2.5, cfx_hash(vec2(fi, b))) * res.y;
      vec2 c = origin + vec2(cos(angle) * 2.0, sin(angle)) * speed * age;
      float a = dot2(fragCoord, c, r) * (1.0 - age / 0.7);
      drawn = cfx_over(vec4(cfx_palette(cfx_hash(vec2(fi, b + 5.0))), a), drawn);
    }
  }
  fragColor = cfx_over(drawn, cfx_trail(fragCoord));
}
