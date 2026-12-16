// @name Hologram
// @description The title as a flickering hologram: scanlines, RGB split and glitches on the beat.
// @param glitch   0.0 2.0 1.0 "Glitch amount"
// @param split    0.0 4.0 1.5 "RGB split"
// @param scan     0.0 1.0 0.6 "Scanlines"
// @param backdrop 0.0 1.0 0.5 "Backdrop strength"
// @color holo #3ff5ff "Hologram colour"
// @titletext

float hash(vec2 p) { return cfxHash(p); }

float mask(vec2 p) { return texture(cfxTitleMask, p / iResolution.xy).r; }

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 res = iResolution.xy;
  float px = cfxScale;

  // Glitch: on a beat, horizontal slices of the image jump sideways for a moment.
  float slotT = floor(iTime * 24.0);
  float slice = floor(fragCoord.y / (3.0 * px));
  float kick = cfxBeat * cfxBeat * glitch;
  float jump = 0.0;
  if (hash(vec2(slice, slotT)) < 0.35 * kick) jump = (hash(vec2(slotT, slice)) - 0.5) * 40.0 * px * kick;
  // A rare random glitch even between beats keeps it alive in quiet passages.
  if (hash(vec2(floor(iTime * 3.0), 9.1)) < 0.08 * glitch && hash(vec2(slice, slotT + 0.5)) < 0.3)
    jump += (hash(vec2(slice + 3.0, slotT)) - 0.5) * 16.0 * px;
  vec2 p = fragCoord + vec2(jump, 0.0);

  // Slow wobble, as if the projection were slightly unstable.
  p.x += sin(fragCoord.y * 0.7 / px + iTime * 9.0) * 0.4 * px * (0.3 + cfxLevel);

  // Chromatic split: red and blue sample the text from either side.
  float off = split * px * (0.6 + 1.2 * cfxBeat + 0.5 * cfxLevel);
  float r = mask(p + vec2(off, 0.0));
  float g = mask(p);
  float b = mask(p - vec2(off, 0.0));

  // Glow around the text (a ring of samples), so the letters seem to emit light.
  float glow = 0.0;
  for (int i = 0; i < 10; ++i) {
    float a = float(i) * 0.6283;
    glow += mask(p + vec2(cos(a), sin(a) * 0.6) * 3.0 * px) + mask(p + vec2(cos(a), sin(a) * 0.6) * 6.0 * px) * 0.6;
  }
  glow /= 16.0;

  vec3 tint = holo;
  vec3 text = vec3(r, g, b) * mix(tint, vec3(1.0), 0.45);
  text += tint * glow * (1.2 + 1.2 * cfxLevel + 0.8 * cfxBeat);

  // Scanlines and flicker act on the hologram's light.
  float line = 0.5 + 0.5 * sin((fragCoord.y / px + iTime * 30.0) * 3.14159 * 0.5);
  float flicker = 0.92 + 0.08 * hash(vec2(slotT, 1.0));
  text *= (1.0 - scan * 0.45 * line) * flicker * (1.0 + 0.4 * cfxBeat);
  // A noise band rolling through, like a bad signal.
  float roll = fract(iTime * 0.23);
  float rollBand = smoothstep(0.04, 0.0, abs(fract(fragCoord.x / res.x * 0.5 - roll) - 0.5));
  float noise = rollBand * hash(fragCoord + slotT) * 0.25 * glitch;

  if (!cfxBackground) {
    // Text only: the light itself, over CaptionFX's own backdrop. Coverage follows the
    // brightest channel so the glow fades out smoothly.
    float coverage = max(max(r, max(g, b)), clamp(glow * 2.5, 0.0, 1.0) * 0.9);
    vec3 light = text + tint * noise * coverage;
    float alpha = clamp(max(light.r, max(light.g, light.b)), 0.0, 1.0);
    fragColor = vec4(alpha > 0.0 ? min(light / alpha, 1.0) : vec3(0.0), alpha);
    return;
  }

  // Backdrop: a faint grid and a band of light moving down the strip.
  vec2 cell = fract(fragCoord / (8.0 * px)) - 0.5;
  float grid = smoothstep(0.46, 0.5, max(abs(cell.x), abs(cell.y)));
  float sweep = exp(-pow(fract(fragCoord.y / res.y - iTime * 0.6) - 0.5, 2.0) * 60.0);
  float band = texture(iChannel0, vec2(fragCoord.x / res.x, 0.25)).r;
  vec3 back = tint * (grid * 0.2 * backdrop * (0.4 + band) + 0.03 * backdrop + sweep * 0.05);
  back *= (1.0 - scan * 0.45 * line) * flicker;

  vec3 color = back + text + tint * noise;
  float alpha = max(max(r, max(g, b)), clamp(glow * 2.5, 0.0, 1.0) * 0.9);
  alpha = max(alpha, backdrop * (0.55 + 0.25 * cfxBeat));
  fragColor = vec4(color, clamp(alpha, 0.0, 1.0));
}
