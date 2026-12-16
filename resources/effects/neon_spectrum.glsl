// @name Neon Spectrum
// @description A glowing spectrum line, bass in the middle, with trails drifting outward.
// @param glow     0.5 4.0 1.6  "Glow"
// @param drift    0.0 2.0 0.6  "Trail drift"
// @param hue      0.0 1.0 0.55 "Colour"
// @param trails   0.0 0.98 0.9 "Trails"
// @toggle rainbow 1 "Rainbow"
// @toggle flash   1 "Flash on beats"
//
// A nod to Title Toy's "Up / Down" fade, which also streamed outward from the middle.

vec3 hsv(float h, float s, float v) {
  vec3 k = clamp(abs(mod(h * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
  return v * mix(vec3(1.0), k, s);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float px = 1.0 / iResolution.y;

  // Mirror the spectrum so bass sits in the middle of the title bar.
  float x = abs(uv.x * 2.0 - 1.0);
  float level = texture(iChannel0, vec2(x, 0.25)).r;
  float height = 0.12 + 0.8 * level;

  // Distance to the line (in strip heights) drives a sharp core and a soft glow.
  float d = abs(uv.y - height);
  float core = smoothstep(2.5 * px * cfxScale, 0.0, d);
  float halo = exp(-d * 18.0 / glow);
  vec3 c = hsv(hue + (rainbow ? 0.25 * x + 0.08 * iTime : 0.0) + 0.15 * cfxBeat, 0.85, 1.0);
  vec3 color = c * (core + 0.55 * halo) * (0.6 + 0.8 * cfxLevel);

  // Under the line, a faint fill so quiet passages still read.
  color += c * 0.12 * step(uv.y, height) * (0.5 + level);

  // Trails drift outward horizontally from the centre and fade.
  float dir = sign(uv.x - 0.5);
  vec2 from = fragCoord - vec2(dir * drift * cfxScale, 0.0);
  vec3 previous = cfxLightOf(texture(iChannel1, from / iResolution.xy));
  color = max(color, previous * trails);

  // A beat throws a brief white flash along the line.
  if (flash) color += vec3(1.0) * cfxBeat * core * 0.6;

  fragColor = cfxLight(color, vec3(0.0));
}
