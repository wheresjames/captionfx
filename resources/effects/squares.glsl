// @name Squares
// @description An LED-style grid of squares lit by the spectrum.
// @param rows    2.0 8.0 4.0 "Rows"
// @param padding 0.0 0.4 0.15 "Spacing"
// @toggle round 0 "Round dots"
#include "palette.glsl"
#include "trails.glsl"

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  float n = floor(clamp(min(rows, iResolution.y / (5.0 * cfxScale)), 2.0, 8.0));
  float cell = iResolution.y / n;
  vec2 grid = fragCoord / cell;
  vec2 id = floor(grid);
  vec2 f = fract(grid);
  float cols = floor(iResolution.x / cell);
  float v = texture(iChannel0, vec2((id.x + 0.5) / max(cols, 1.0), 0.25)).r;
  float lit = step(id.y + 0.5, floor(v * n + 0.5));
  float shape = round ? step(length(f - 0.5), 0.5 - padding)
                      : step(padding, f.x) * step(f.x, 1.0 - padding) * step(padding, f.y) * step(f.y, 1.0 - padding);
  vec4 drawn = vec4(cfx_palette((id.y + 1.0) / n), lit * shape);
  fragColor = cfx_over(drawn, cfx_trail(fragCoord));
}
