// @name Flashing Gradient
// @description A colour gradient across the bar that pulses with loudness and beats.
// @param base  0.0 0.6 0.15 "Base brightness"
// @param pulse 0.0 1.0 0.5 "Beat flash"
// @param drift 0.0 1.0 0.0 "Gradient drift"
#include "palette.glsl"
#include "trails.glsl"

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  float intensity = clamp(base + 0.6 * cfxLevel + pulse * cfxBeat, 0.0, 1.0);
  float t = fract(uv.x + drift * iTime * 0.1);
  fragColor = cfx_over(vec4(cfx_palette(t), intensity), cfx_trail(fragCoord));
}
