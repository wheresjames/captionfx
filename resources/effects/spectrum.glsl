// @name Spectrum
// @description The whole spectrum as a filled curve with a bright edge.
// @param fill      0.0 1.0 0.55 "Fill strength"
// @param thickness 0.5 4.0 1.2  "Edge thickness"
// @toggle mirror 0 "Mirror (bass in the middle)"
#include "palette.glsl"
#include "trails.glsl"

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float x = mirror ? abs(uv.x * 2.0 - 1.0) : uv.x;
  float v = texture(iChannel0, vec2(x, 0.25)).r;
  float top = v * iResolution.y;
  vec4 drawn = vec4(cfx_palette(v * 0.8), fill * step(fragCoord.y, top));
  float edge = step(top - thickness * cfxScale, fragCoord.y) * step(fragCoord.y, top);
  drawn = cfx_over(vec4(cfx_palette(v + 0.3), edge), drawn);
  fragColor = cfx_over(drawn, cfx_trail(fragCoord));
}
