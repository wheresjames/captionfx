// @name Meadow
// @description Grass and flowers that sway in the song's wind; the seasons turn with its sections.
// @param density 0.5 2.0 1.0 "Grass"
// @param flowers 0.0 2.0 1.0 "Flowers"
// @param fireflies 0.0 2.0 1.0 "Fireflies"
// @toggle seasons 1 "Seasons change with the song's sections"
// @needs tempo speech sections
#include "mood.glsl"

// Per-pixel memory (the same everywhere): r = how far the wind has blown (so gusts and
// speed changes never make the grass jump).

const float PI = 3.14159265;

float hash1(float n) { return cfxHash(n); }

float band(float u) { return texture(iChannel0, vec2(clamp(u, 0.0, 1.0), 0.25)).r; }

// The grass colour of a season: spring, summer, autumn, winter.
vec3 season(int s) {
  if (s == 1) return vec3(0.46, 0.58, 0.14);
  if (s == 2) return vec3(0.72, 0.40, 0.10);
  if (s == 3) return vec3(0.62, 0.70, 0.70);
  return vec3(0.22, 0.58, 0.20);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  float H = iResolution.y, W = iResolution.x;
  float s = cfxScale;
  vec4 prev = cfxPrevState(fragCoord);
  float intensity = cfx_mood_intensity();
  float talk = cfxSpeech;
  vec3 mood = cfx_mood_color();

  // A gust right after each beat (on the predicted beat with a steady tempo).
  float gust = cfxTempoConfidence > 0.4 ? exp(-cfxBeatPhase * 4.0) : cfxBeat;
  float windSpeed = mix(0.25, 2.2, intensity) * (1.0 - 0.6 * talk);
  float blown = mod(prev.r + windSpeed * iTimeDelta, 6283.0);
  cfxState = vec4(blown, 0.0, 0.0, 0.0);
  float strength = mix(0.12, 0.75, intensity) * (1.0 - 0.6 * talk) + 0.35 * gust * intensity + 0.6 * cfxDrop;

  // ---- sky: day or night with the brightness, glowing at the horizon with intensity ----
  float y = fragCoord.y / H;
  float night = 1.0 - smoothstep(0.2, 0.5, cfxBrightness.y);
  vec3 top = mix(vec3(0.35, 0.58, 0.88), vec3(0.03, 0.04, 0.12), night);
  vec3 horizon = mix(vec3(0.85, 0.88, 0.80), vec3(0.12, 0.10, 0.22), night);
  horizon = mix(horizon, mix(vec3(1.0, 0.55, 0.25), mood, 0.5), intensity * 0.7);
  vec3 color = mix(horizon, top, smoothstep(0.2, 1.0, y));
  color = mix(color, color * 0.5 + mood * 0.5, moodStrength * 0.35);

  // Without a background the sky is left out: grass, flowers and fireflies over the title bar.
  vec3 back = color;
  float cover = 0.0;

  int seasonNow = seasons ? cfxSection % 4 : 0;
  vec3 grass = season(seasonNow);

  // ---- grass blades near this pixel ----
  float spacing = 2.6 * s / density;
  float nearest = floor(fragCoord.x / spacing);
  for (int k = -6; k <= 6; k++) {
    float i = nearest + float(k);
    float h1 = hash1(i), h2 = hash1(i + 17.3), h3 = hash1(i + 41.9);
    float bx = (i + h1) * spacing;
    float u = bx / W;
    // As tall as its part of the spectrum (bass on the left), with some variety.
    float height = H * (0.22 + 0.55 * pow(band(u), 0.8)) * (0.65 + 0.35 * h2);
    float t = fragCoord.y / height;
    if (t > 1.05) continue;
    // Bent by the wind: a travelling wave of gusts across the meadow, curving more towards the tip.
    float wave = 0.5 + 0.5 * sin(blown * 2.0 - bx / (40.0 * s) + h3 * 1.5);
    float bend = strength * wave * height * (0.5 + 0.4 * h3);
    float cx = bx + bend * t * t;
    float width = mix(1.5, 0.15, t) * s;
    float d = abs(fragCoord.x - cx);
    float blade = smoothstep(width + 0.7, width - 0.3, d) * step(t, 1.0);
    // Darker at the root, lighter at the tip; rough music makes the tips shimmer.
    float shimmer = 1.0 + cfxRoughness.x * 0.5 * (hash1(i + floor(iTime * 12.0)) - 0.5) * t;
    vec3 bladeColor = grass * mix(0.35, 1.15, t) * (0.85 + 0.3 * h2) * shimmer;
    color = mix(color, bladeColor, blade);
    cover = mix(cover, 1.0, blade);

    // A flower on some blades: blooms wider when the song is intense, bursts on a drop.
    if (h2 > 1.0 - 0.1 * flowers) {
      vec2 tip = vec2(bx + bend, height);
      vec2 q = fragCoord - tip;
      float r = H * (0.09 + 0.08 * intensity) * (1.0 + 0.8 * cfxDrop);
      float a = atan(q.y, q.x) + h1 * 6.28 + blown * 0.3;
      float petals = r * (0.7 + 0.3 * cos(5.0 * a));
      float dist = length(q);
      float flower = smoothstep(petals + 0.8, petals - 0.4, dist);
      vec3 petal = cfx_mood_palette(mix(intensity, h3, 0.5), fract(h1 + 0.3 * float(seasonNow)));
      petal = mix(petal, vec3(1.0), cfxDrop * 0.6);
      vec3 centre = vec3(1.0, 0.82, 0.25);
      color = mix(color, mix(petal * 1.15, centre, smoothstep(r * 0.35, r * 0.2, dist)), flower);
      cover = mix(cover, 1.0, flower);
    }
  }

  // ---- fireflies: during a build, and on calm, dark music ----
  float flyAmount = fireflies * clamp(cfxBuild * 1.3 + (1.0 - intensity) * night * 0.8, 0.0, 1.0);
  vec3 flyLight = vec3(0.0);
  if (flyAmount > 0.02) {
    for (int j = 0; j < 14; j++) {
      float fj = float(j);
      if (hash1(fj * 3.1) > flyAmount) continue;
      float speed = 0.02 + 0.03 * hash1(fj + 5.0);
      vec2 at = vec2(fract(hash1(fj) + iTime * speed * (hash1(fj + 2.0) - 0.4)) * W,
                     H * (0.25 + 0.7 * fract(hash1(fj + 9.0) + iTime * 0.04 * (1.0 + cfxBuild))) +
                         sin(iTime * 2.0 + fj) * 2.0 * s);
      float blink = 0.5 + 0.5 * sin(iTime * (2.0 + hash1(fj + 4.0) * 3.0) + fj * 1.7);
      float dist = length(fragCoord - at) / s;
      flyLight += vec3(0.85, 1.0, 0.45) * blink * (exp(-dist * dist * 0.6) + 0.25 * exp(-dist * 0.35));
    }
  }
  vec3 light = flyLight * flyAmount;

  // ---- pollen bursting up on a drop ----
  if (cfxDrop > 0.02) {
    vec2 cell = floor(fragCoord / (3.0 * s));
    float seed = hash1(cell.x * 13.0 + cell.y * 7.0 + float(cfxDrops) * 3.0);
    light += vec3(1.0, 0.95, 0.7) * step(0.93, seed) * cfxDrop;
  }

  fragColor = cfxScene(color, back, cover, light);
}
