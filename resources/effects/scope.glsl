// @name Scope
// @description The waveform as an anti-aliased oscilloscope trace.
// @param thickness 0.5 4.0 1.6 "Line thickness"
// @param height    0.2 1.0 0.84 "Height"
// @choice colouring "Along the line|By height|Single colour" 0 "Colour by"
#include "palette.glsl"
#include "trails.glsl"

float waveAt(float x) { return texture(iChannel0, vec2(x, 0.75)).r - 0.5; }

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float px = 1.0 / iResolution.x;
  float y = 0.5 + waveAt(uv.x) * height;
  // Distance to the line, corrected for its slope so steep parts keep their width.
  float slope = (waveAt(uv.x + px) - waveAt(uv.x - px)) * height * iResolution.y / 2.0;
  float d = abs(fragCoord.y - y * iResolution.y) / sqrt(1.0 + slope * slope);
  float cover = clamp(thickness * cfxScale * 0.5 + 0.5 - d, 0.0, 1.0);
  float t = colouring == 0 ? uv.x : colouring == 1 ? uv.y : 0.8;
  fragColor = cfx_over(vec4(cfx_palette(t), cover), cfx_trail(fragCoord));
}
