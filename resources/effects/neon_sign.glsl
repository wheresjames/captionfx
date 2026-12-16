// @name Neon Sign
// @description The title as a buzzing neon sign on a brick wall; letters flicker and the glow pulses with the beat.
// @param glow    0.0 2.0 1.0 "Glow"
// @param flicker 0.0 1.0 0.4 "Flicker"
// @param wall    0.0 1.0 0.7 "Wall brightness"
// @toggle cycle 1 "Change colour on beats"
// @color tube #ff2e88 "Tube colour"
// @titletext
#include "palette.glsl"

float hash(vec2 p) { return cfxHash(p); }

float mask(vec2 p) { return texture(cfxTitleMask, p / iResolution.xy).r; }

// Wide, soft glow: the mask averaged over three rings (a cheap blur of the letters).
float halo(vec2 p, float r) {
  float sum = 0.0;
  for (int i = 0; i < 12; ++i) {
    float a = float(i) * 0.5236 + 0.26;
    vec2 d = vec2(cos(a), sin(a));
    sum += mask(p + d * r * 0.35) + mask(p + d * r * 0.7) * 0.7 + mask(p + d * r) * 0.45;
  }
  return sum / (12.0 * 2.15);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 res = iResolution.xy;
  float px = cfxScale;

  // Tube colour: fixed, or stepping through the palette on beats.
  vec3 neon = tube;
  if (cycle) neon = mix(tube, cfx_palette(fract(float(cfxBeats) * 0.137)), 0.85);

  // Flicker per letter-sized segment of the sign: mostly steady, sometimes stuttering.
  float seg = floor((fragCoord.x - cfxTitleArea.x) / (res.y * 0.45));
  float stutterSlot = floor(iTime * 14.0);
  float bad = step(1.0 - 0.12 * flicker, hash(vec2(seg, floor(iTime * 0.7))));  // this letter is acting up
  float on = 1.0 - bad * step(0.45, hash(vec2(seg * 3.1, stutterSlot)));
  float hum = 0.94 + 0.06 * sin(iTime * 120.0 * 3.14159);  // mains hum
  float drive = hum * (0.75 + 0.35 * cfxLevel + 0.45 * cfxBeat);
  float power = on * drive;  // this letter's tube; the wide glow uses drive (no hard seams)

  float m = mask(fragCoord);
  float h = halo(fragCoord, 9.0 * px * (0.8 + 0.4 * glow));
  float near = halo(fragCoord, 3.5 * px);

  // Tube: a white-hot core inside a saturated sleeve.
  vec3 core = mix(neon, vec3(1.0), 0.75);
  vec3 tubeColor = mix(neon * 1.2, core, smoothstep(0.55, 1.0, m)) * m;
  // Unlit glass is still faintly visible when a letter is off.
  tubeColor = mix(neon * 0.12 * m, tubeColor, on);

  // Brick wall, lit mostly by the sign itself.
  vec2 b = fragCoord / (vec2(18.0, 7.0) * px);
  b.x += 0.5 * mod(floor(b.y), 2.0);  // running bond
  vec2 bf = fract(b);
  vec2 bi = floor(b);
  float mortar = smoothstep(0.0, 0.08, bf.y) * smoothstep(1.0, 0.92, bf.y) *
                 smoothstep(0.0, 0.04, bf.x) * smoothstep(1.0, 0.96, bf.x);
  float brickTone = 0.75 + 0.5 * hash(bi);
  float grain = 0.85 + 0.3 * hash(floor(fragCoord / (2.0 * px)));
  vec3 brick = mix(vec3(0.16, 0.16, 0.17), vec3(0.42, 0.2, 0.15) * brickTone * grain, mortar);
  // Light falls off from the letters; the spectrum adds a faint wash along the bottom.
  float band = texture(iChannel0, vec2(fragCoord.x / res.x, 0.25)).r;
  // Spill: the whole sign lights the wall around it, fading with distance from the text.
  vec2 centre = cfxTitleArea.xy + cfxTitleArea.zw * 0.5;
  vec2 outside = max(abs(fragCoord - centre) - cfxTitleArea.zw * 0.5, 0.0);
  float spill = exp(-length(outside) / (res.y * 2.5)) * step(1.0, cfxTitleArea.z);
  float lightOnWall = (h * 2.2 + spill * 0.35) * glow * drive + 0.05 * band * (1.0 - fragCoord.y / res.y);
  vec3 wallColor = brick * (vec3(0.22) + neon * lightOnWall) * wall;

  // Glow in the air around the tubes (additive bloom).
  vec3 bloom = neon * (h * 0.9 * drive + near * 0.8 * power) * glow;

  vec3 sign = bloom + tubeColor * mix(0.15, 1.0, power);
  if (!cfxBackground) {
    // Text only: the tube and its glow as light over CaptionFX's own backdrop.
    vec3 light = 1.0 - exp(-1.4 * sign);
    float alpha = clamp(max(light.r, max(light.g, light.b)) * 1.3, 0.0, 1.0);
    fragColor = vec4(alpha > 0.0 ? min(light / alpha, 1.0) : vec3(0.0), alpha);
    return;
  }
  vec3 color = 1.0 - exp(-1.4 * (wallColor + sign));
  float alpha = max(wall, clamp(m + (h + near) * glow * 1.5, 0.0, 1.0));
  fragColor = vec4(color, alpha);
}
