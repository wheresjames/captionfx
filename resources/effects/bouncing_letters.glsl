// @name Bouncing Letters
// @description The title dances: each part of the text springs up with the spectrum under it and hops on beats.
// @param amount  0.0 1.5 0.5 "Bounce height"
// @param spring  0.3 2.0 1.0 "Springiness"
// @param hop     0.0 2.0 1.0 "Hop on beats"
// @param shadow  0.0 1.0 0.5 "Shadow"
// @toggle colour 1 "Colour the letters"
// @titletext
// @textonly
#include "palette.glsl"

float mask(vec2 p) { return texture(cfxTitleMask, p / iResolution.xy).r; }

// Spectrum under a point of the title: the title's width spans the musically busy range,
// blurred so neighbouring columns move together and letters bend instead of tearing.
float bandAt(float x) {
  float u = clamp((x - cfxTitleArea.x) / max(cfxTitleArea.z, 1.0), 0.0, 1.0);
  float s = 0.0;
  for (int k = -3; k <= 3; ++k) s += texture(iChannel0, vec2(0.03 + 0.7 * u + float(k) * 0.012, 0.25)).r;
  return s / 7.0;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  // Per-pixel memory: every pixel of a column runs the same spring, so each holds a copy of
  // its column's state: r = lift (0..1 of the room above the text), g = velocity (encoded as v * 0.05 + 0.5 so
  // it also fits an 8-bit buffer).
  vec4 prev = cfxPrevState(fragCoord);
  float pos = prev.r;
  float vel = (prev.g - 0.5) / 0.05;
  if (prev.b < 0.5) { pos = 0.0; vel = 0.0; }  // fresh buffer

  float band = bandAt(fragCoord.x);
  // Letters rise where their band stands out from the overall loudness, so the title
  // keeps dancing instead of just floating up in loud passages.
  float target = clamp(band - 0.55 * cfxLevel, 0.0, 1.0) * 1.6 * amount;
  float dt = min(iTimeDelta, 1.0 / 30.0);
  float k = 160.0 * spring, damping = 7.0 * sqrt(spring);
  vel += ((target - pos) * k - vel * damping) * dt;
  // Hop: an upward kick on the first frame of each beat, stronger where it is loud.
  if (cfxBeat > 0.93) vel += hop * (4.0 + 5.0 * band);
  pos += vel * dt;
  // Land on the baseline with a small bounce.
  if (pos < 0.0) { pos = 0.0; vel = -vel * 0.35; }
  // Don't leave the strip (1 = the text touches the top).
  if (pos > 1.0) { pos = 1.0; vel = min(vel, 0.0); }
  vel = clamp(vel, -9.9, 9.9);
  cfxState = vec4(pos, vel * 0.05 + 0.5, 1.0, 0.0);

  // Draw the text lifted by pos, stretched a little while rising and squashed when landing.
  // The title area is the line the text is centred in; ~30% of it is free above the glyphs.
  float base = cfxTitleArea.y;
  float lift = pos * 0.3 * cfxTitleArea.w;
  float stretch = clamp(1.0 + 0.012 * vel, 0.85, 1.15);
  vec2 q = vec2(fragCoord.x, base + (fragCoord.y - base - lift) / stretch);
  float m = mask(q);

  vec3 ink = vec3(1.0);
  if (colour) {
    float u = (fragCoord.x - cfxTitleArea.x) / max(cfxTitleArea.z, 1.0);
    ink = mix(cfx_palette(fract(u * 0.8 + iTime * 0.05)), vec3(1.0), 0.25);
  }
  ink *= 0.85 + 0.35 * pos + 0.2 * cfxBeat;  // brighter up high
  vec4 text = vec4(min(ink, 1.0), m);

  // Shadow: a soft ghost of the letters at home, a pixel down and right, that fades and
  // spreads as they rise.
  vec2 home = fragCoord + vec2(-1.0, 1.0) * cfxScale;
  float spread = (1.0 + pos * 1.5) * cfxScale;
  float sm = mask(home) * 0.4;
  for (int i = 0; i < 6; ++i) {
    float a = float(i) * 1.0472;
    sm += mask(home + vec2(cos(a), sin(a)) * spread) * 0.1;
  }
  float sa = sm * shadow * 0.7 * clamp(1.0 - pos * 0.7, 0.2, 1.0) * (1.0 - m);
  fragColor = cfx_over(text, vec4(0.0, 0.0, 0.0, sa));
}
