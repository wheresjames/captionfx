// @name Title Glow
// @description The window title glows with the music.
// @param radius   1.0 12.0 5.0 "Glow size"
// @param strength 0.0 2.0 1.6 "Glow strength"
// @toggle text 1 "Draw the text"
// @titletext
// @textonly
#include "palette.glsl"

float mask(vec2 p) { return texture(cfxTitleMask, p / iResolution.xy).r; }

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  float intensity = clamp(0.2 + 0.7 * cfxLevel + 0.4 * cfxBeat, 0.0, 1.0);
  // Soft glow: average the mask over two rings around this pixel.
  float glow = 0.0;
  float r = radius * cfxScale;
  for (int i = 0; i < 12; ++i) {
    float a = float(i) * 0.5235988;
    vec2 d = vec2(cos(a), sin(a));
    glow += mask(fragCoord + d * r) + mask(fragCoord + d * r * 0.5);
  }
  glow /= 24.0;
  vec4 drawn = vec4(cfx_palette(0.4 + 0.6 * cfxLevel), clamp(glow * strength * intensity * 2.0, 0.0, 1.0));
  if (text) {
    float m = mask(fragCoord);
    drawn = cfx_over(vec4(mix(vec3(1.0), cfx_palette(1.0), 0.25), m), drawn);
  }
  fragColor = drawn;  // redrawn each frame so the text never smears
}
