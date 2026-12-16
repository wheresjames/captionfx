// @name Bars
// @description Spectrum bars coloured by height and by the song's mood (calm and cool, or intense and hot; Mood strength 0 gives the classic look). The classic built-in effect.
// @param width 0.5 2.5 1.0 "Bar width"
// @param gap   0.0 0.6 0.2 "Gap"
// @param gain  0.5 2.0 1.0 "Sensitivity"
#include "palette.glsl"
#include "trails.glsl"
#include "mood.glsl"

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = fragCoord / iResolution.xy;
  // About one bar per 0.45 strip heights, like the original; 4..64 bars.
  float count = clamp(floor(iResolution.x / max(6.0, iResolution.y * 0.45 * width)), 4.0, 64.0);
  float bar = floor(uv.x * count);
  float within = fract(uv.x * count);
  // Calm music lets the bars settle a little lower, intense music lifts them.
  float level = clamp(texture(iChannel0, vec2((bar + 0.5) / count, 0.25)).r * gain *
                      mix(1.0, mix(0.8, 1.15, cfxEnergy.y), moodStrength), 0.0, 1.0);
  float inside = step(gap * 0.5, within) * step(within, 1.0 - gap * 0.5) * step(uv.y, level);
  // The palette's colour by height, turned towards the song's mood (shaded by height).
  vec3 own = cfx_palette(uv.y);
  vec3 color = mix(own, cfx_mood_color() * (0.55 + 0.6 * uv.y), moodStrength);
  vec4 drawn = vec4(color, inside);
  fragColor = cfx_over(drawn, cfx_trail(fragCoord));
}
