// @name Festival Lights
// @description A string of glass bulbs that swing in time with the music and glow in the song's mood colours.
// @param spacing 0.8 2.0 1.25 "Bulb spacing"
// @param swing   0.0 2.0 1.0 "Swing"
// @param glow    0.0 2.0 1.0 "Glow"
// @needs tempo speech sections
#include "mood.glsl"

// Per-pixel memory (the same everywhere): r = the swing's own clock while there is no
// steady tempo, g = the beat phase last frame, b = the current beat of two.

const float PI = 3.14159265;

float hash1(float n) { return cfxHash(n); }

float band(float u) { return texture(iChannel0, vec2(clamp(u, 0.0, 1.0), 0.25)).r; }

// Distance from p to the segment a-b.
float segment(vec2 p, vec2 a, vec2 b) {
  vec2 pa = p - a, ba = b - a;
  return length(pa - ba * clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0));
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  float H = iResolution.y, W = iResolution.x;
  vec2 p = fragCoord;
  vec4 prev = cfxPrevState(fragCoord);
  float aa = 1.0;  // anti-aliasing width, px

  float intensity = cfx_mood_intensity();
  float talk = cfxSpeech;
  vec3 mood = cfx_mood_color();

  // The swing: one full swing every two beats, on the beat when the tempo is steady,
  // otherwise on its own clock at the music's pace.
  float parity = prev.b;
  if (cfxBeatPhase < prev.g - 0.5) parity = 1.0 - parity;  // a new beat
  float clock = mod(prev.r + iTimeDelta * mix(0.6, 1.8, intensity), 2.0);
  float swingPhase = cfxTempoConfidence > 0.4 ? parity + cfxBeatPhase : clock;
  cfxState = vec4(clock, cfxBeatPhase, parity, 0.0);
  float amplitude = swing * (mix(0.06, 0.42, intensity) * mix(0.8, 1.3, cfxPunch.y) * (1.0 - 0.6 * talk) +
                             0.5 * cfxDrop);

  // ---- the night behind: the song's mood, deep and dark ----
  vec3 back = mix(vec3(0.02, 0.02, 0.05), mood * 0.22, 0.6 + 0.4 * (fragCoord.y / H));
  vec3 color = back;
  float cover = 0.0;        // how much of the backdrop the wire, cords and bulbs hide
  vec3 light = vec3(0.0);  // additive glow

  // ---- the wire: sagging between posts every four bulbs ----
  float step_ = H * spacing;
  float span = step_ * 4.0;
  float u = fract(fragCoord.x / span) * 2.0 - 1.0;
  float wireY = H * 0.93 - H * 0.16 * (1.0 - u * u);
  float wire = smoothstep(1.2, 0.2, abs(fragCoord.y - wireY));
  color = mix(color, vec3(0.05, 0.05, 0.06), wire);
  cover = wire;

  // ---- the bulbs near this pixel ----
  float count = floor(W / step_);
  float nearest = floor(fragCoord.x / step_);
  float radius = H * 0.17;
  float cord = H * 0.16;
  float build = cfxBuild;
  // A light chasing along the string, faster as the tension builds.
  float chase = fract(iTime * mix(0.3, 2.5, build));
  for (int k = -1; k <= 1; k++) {
    float i = nearest + float(k);
    if (i < 0.0 || i >= count) continue;
    float ax = (i + 0.5) * step_;
    float au = fract(ax / span) * 2.0 - 1.0;
    vec2 anchor = vec2(ax, H * 0.93 - H * 0.16 * (1.0 - au * au));
    // Each bulb a little behind its neighbour: a wave runs along the string.
    float angle = amplitude * sin(PI * swingPhase - i * 0.45);
    vec2 dir = vec2(sin(angle), -cos(angle));
    vec2 cap = anchor + dir * cord;
    vec2 centre = cap + dir * radius * 1.1;

    // How bright: its part of the spectrum; rough music flickers; the chase; a drop flashes.
    float u_i = (i + 0.5) / count;
    float level = smoothstep(0.08, 0.7, band(u_i));
    float flicker = 1.0 - cfxRoughness.x * 0.6 * hash1(floor(iTime * 18.0) + i * 7.0);
    float chased = build * 1.5 * exp(-pow((fract(u_i - chase + 1.0) - 0.0) * 12.0, 2.0));
    float lit = clamp((0.2 + 0.8 * level) * flicker * (1.0 - 0.45 * talk) + chased + cfxDrop, 0.0, 1.6);

    // Its colour: the mood palette across the string, shifting with each new section.
    float hue = fract(i * 0.618 + 0.23 * float(cfxSection));
    vec3 tint = cfx_mood_palette(mix(intensity, hue, 0.55), fract(hue + 0.4));
    tint = mix(tint, vec3(1.0), clamp(cfxDrop + cfxShock * 0.6, 0.0, 1.0));
    tint = normalize(tint + 0.05) * 1.3;

    // The cord and the cap.
    float dc = segment(fragCoord, anchor, cap);
    float cordCover = smoothstep(aa, 0.0, dc - 0.35);
    color = mix(color, vec3(0.06), cordCover);
    float dcap = segment(fragCoord, cap, cap + dir * radius * 0.35);
    float capCover = smoothstep(aa, 0.0, dcap - radius * 0.32);
    color = mix(color, vec3(0.25, 0.24, 0.22), capCover);
    cover = mix(mix(cover, 1.0, cordCover), 1.0, capCover);

    // The glass: a teardrop (an ellipse along the cord), lit from inside.
    vec2 local = fragCoord - centre;
    vec2 rotated = vec2(dot(local, vec2(-dir.y, dir.x)), dot(local, -dir));
    float d = length(rotated / vec2(radius, radius * 1.25));
    float inside = smoothstep(1.0, 1.0 - aa / radius, d);
    vec3 glass = tint * (0.15 + 1.1 * lit) * (1.15 - 0.35 * d);
    // A highlight on the glass.
    float spec = exp(-pow(length(rotated / radius - vec2(-0.35, 0.35)) * 3.2, 2.0));
    glass += vec3(1.0) * spec * (0.25 + 0.5 * lit);
    color = mix(color, glass, inside);
    cover = mix(cover, 1.0, inside);

    // The glow around it.
    float dist = length(local) / radius;
    light += tint * lit * glow * (0.55 * exp(-dist * dist * 0.45) + 0.12 * exp(-dist * 0.5));
  }
  fragColor = cfxScene(color, back, cover, light * (0.5 + 0.5 * intensity));
}
