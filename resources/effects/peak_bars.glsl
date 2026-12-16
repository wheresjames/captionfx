// @name Peak Bars
// @description Spectrum bars with peak caps that fall back slowly.
// @param width 0.5 2.5 1.0 "Bar width"
// @param gap   0.0 0.6 0.2 "Gap"
// @param fall  0.1 2.0 0.6 "Cap fall speed"
// @color cap #ffffff "Cap colour"
#include "palette.glsl"
#include "trails.glsl"

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float count = clamp(floor(iResolution.x / max(6.0, iResolution.y * 0.45 * width)), 4.0, 64.0);
  float bar = floor(uv.x * count);
  float within = fract(uv.x * count);
  float level = texture(iChannel0, vec2((bar + 0.5) / count, 0.25)).r;
  float column = step(gap * 0.5, within) * step(within, 1.0 - gap * 0.5);

  // Every pixel of a bar remembers the same cap height in its per-pixel memory.
  float held = max(level, cfxPrevState(fragCoord).r - fall * iTimeDelta);
  cfxState = vec4(held, 0.0, 0.0, 0.0);

  vec4 drawn = vec4(cfx_palette(uv.y), column * step(uv.y, level));
  float capTop = held * iResolution.y;
  float capBand = step(fragCoord.y, capTop) * step(capTop - 1.5 * cfxScale, fragCoord.y) * step(0.02, held);
  drawn = cfx_over(vec4(cap, column * capBand * 0.9), drawn);
  fragColor = cfx_over(drawn, cfx_trail(fragCoord));
}
