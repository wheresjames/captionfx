// @name LED Meter
// @description A hi-fi style LED spectrum meter with falling peak dots.
// @param bands   8.0 96.0 32.0 "Number of bars"
// @param segments 3.0 12.0 6.0 "LED segments"
// @color low  #20e060 "Low colour"
// @color high #ff3030 "High colour"
// @toggle peaks 1 "Peak dots"

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float n = floor(bands);
  float bar = floor(uv.x * n);
  float within = fract(uv.x * n);
  float level = texture(iChannel0, vec2((bar + 0.5) / n, 0.25)).r;

  float seg = floor(uv.y * segments);
  float segFrac = fract(uv.y * segments);
  float lit = step((seg + 0.5) / segments, level);
  float gapX = step(0.15, within) * step(within, 0.85);
  float gapY = step(0.12, segFrac) * step(segFrac, 0.88);
  vec3 ledColor = mix(low, high, seg / max(segments - 1.0, 1.0));
  vec3 color = ledColor * gapX * gapY * mix(0.08, 1.0, lit);  // unlit LEDs glow faintly

  // Peak dot: each pixel of a bar remembers the bar's peak in its per-pixel memory.
  if (peaks) {
    float peak = max(level, cfxPrevState(fragCoord).r - iTimeDelta * 0.35);
    cfxState = vec4(peak, 0.0, 0.0, 0.0);
    // A thin line in the LED colour of that height.
    float dist = abs(fragCoord.y - peak * iResolution.y);
    vec3 peakColor = mix(low, high, clamp(peak, 0.0, 1.0)) * 1.3;
    color = max(color, peakColor * gapX * step(dist, 0.75 * cfxScale) * step(0.04, peak));
  }
  fragColor = cfxLight(color, vec3(0.0));  // without a background: the LEDs alone
}
