// @name Title Toy Scope (remake)
// @description Title Toy's My Favorite / Up-Down / Scope rebuilt as a shader from CaptionFX's excitement values: a scope line coloured cool green when calm, red when the song swells and white on the hardest hits, streaming away from the middle as it fades.
// @param smear 0.80 0.99 0.95 "Trail length"
// @param thickness 0.5 3.0 1.0 "Line width"

// The scope's height at column x (0..1 in the strip), as Title Toy drew it: the waveform
// under its automatic gain, so the line swings as wide as the music is excited.
float scope(float x) {
  float w = texture(iChannel0, vec2(clamp(x, 0.0, 1.0), 0.75)).r - 0.5;  // -0.5..0.5
  return 0.5 + w / 0.45 * 0.5 * clamp(cfxExcite, 0.0, 1.0);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  // Up/Down: the previous frame's rows stream away from the middle, each pixel the average
  // of itself and its neighbour towards the middle, then 5% darker above a small floor.
  float mid = iResolution.y * 0.5;
  vec2 here = fragCoord / iResolution.xy;
  vec2 inward = vec2(fragCoord.x, fragCoord.y + (fragCoord.y > mid ? -1.0 : 1.0)) / iResolution.xy;
  // In whole 8-bit steps, rounded down, as Title Toy's integer maths did: dim channels lose
  // proportionally more each frame, so trails fade towards their strongest colour.
  vec3 a = floor(texture(iChannel1, here).rgb * 255.0 + 0.5);
  vec3 b = floor(texture(iChannel1, inward).rgb * 255.0 + 0.5);
  vec3 trail = floor((a + b) * 0.5);
  trail = mix(trail, floor(trail * smear), step(10.5, trail)) / 255.0;

  // Scope: a connected line through this column's sample and the one before it
  // (Title Toy's line_to), one pixel wide.
  float px = 1.0 / iResolution.x;
  float y0 = scope(here.x) * iResolution.y;
  float y1 = scope(here.x - px) * iResolution.y;
  float lo = min(y0, y1) - 0.5 * thickness * cfxScale;
  float hi = max(y0, y1) + 0.5 * thickness * cfxScale;
  float on = step(lo, fragCoord.y) * step(fragCoord.y, hi);

  // My Favorite: cool green when calm, red as the song swells, white on a shock.
  vec3 color = mix(trail, cfxMood(cfxExcite), on);
  fragColor = vec4(color, 1.0);
}
