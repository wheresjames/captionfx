// @name Flashing Squares
// @description Squares that flash on at random, faster with louder music.
// @param rows   1.0 4.0 2.0 "Rows"
// @param rate   0.0 2.0 1.0 "Flash rate"
// @param fade   0.5 6.0 2.5 "Fade speed"
#include "palette.glsl"
#include "trails.glsl"

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  float n = floor(rows);
  float size = iResolution.y / n;
  vec2 id = floor(fragCoord / size);
  vec2 f = fract(fragCoord / size);
  float cols = max(1.0, floor(iResolution.x / size));
  float inside = step(1.0 / size, f.x) * step(f.x, 1.0 - 1.0 / size) * step(1.0 / size, f.y) * step(f.y, 1.0 - 1.0 / size);

  // Each square gets a chance to light in every short time slot; it then fades out.
  float slot = 0.12;
  float spawnsPerSecond = rate * (2.0 + 60.0 * cfxLevel * cfxLevel);
  float chance = spawnsPerSecond * slot / (cols * n);
  float brightness = 0.0;
  float colourSeed = 0.0;
  for (int back = 0; back < 8; ++back) {  // look back over recent slots
    float k = floor(iTime / slot) - float(back);
    vec2 seed = id + vec2(k * 3.7, k * 1.3);
    if (cfx_hash(seed) < chance) {
      float age = iTime - k * slot;
      float life = 1.0 - age * fade;
      if (life > brightness) { brightness = life; colourSeed = cfx_hash(seed + 2.0); }
    }
  }
  // Beats light extra squares.
  if (cfx_hash(id + vec2(float(cfxBeats) * 5.1)) < 6.0 / (cols * n) && cfxBeat > brightness) {
    brightness = cfxBeat;
    colourSeed = cfx_hash(id + float(cfxBeats));
  }
  vec4 drawn = vec4(cfx_palette(colourSeed), clamp(brightness, 0.0, 1.0) * inside);
  fragColor = cfx_over(drawn, cfx_trail(fragCoord));
}
