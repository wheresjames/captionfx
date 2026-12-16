// @name Mood Weather
// @description The title bar becomes a sky that turns with the song: clear and calm, stormy and wild, lightning on the hardest hits.
// @param clouds 0.0 1.5 1.0 "Clouds"
// @param rain   0.0 1.5 1.0 "Rain"
// @toggle lightning 1 "Lightning"
// @toggle stars 1 "Stars on calm, dark music"
// @needs tempo speech sections
#include "mood.glsl"

// Per-pixel memory (the same everywhere): r = how far the wind has blown the clouds.

float hash1(float n) { return cfxHash(n); }
float hash2(vec2 p) { return cfxHash(p); }

float noise1(float x) {
  float i = floor(x);
  float f = x - i;
  return mix(hash1(i), hash1(i + 1.0), f * f * (3.0 - 2.0 * f));
}

float noise2(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash2(i), hash2(i + vec2(1, 0)), f.x), mix(hash2(i + vec2(0, 1)), hash2(i + vec2(1, 1)), f.x), f.y);
}

float fbm(vec2 p) {
  float v = 0.0, a = 0.5;
  for (int i = 0; i < 4; i++) {
    v += a * noise2(p);
    p = p * 2.03 + vec2(17.0, 9.0);
    a *= 0.5;
  }
  return v;
}

// A gust right after each beat (on the predicted beat when the tempo is steady).
float gust() {
  return cfxTempoConfidence > 0.4 ? exp(-cfxBeatPhase * 5.0) : cfxBeat;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  float H = iResolution.y;
  float aspect = iResolution.x / H;
  vec2 p = fragCoord / H;  // x 0..aspect, y 0..1 (bottom to top)
  vec4 prev = cfxPrevState(fragCoord);

  float now = cfxEnergy.x;
  float talk = cfxSpeech;
  float intensity = cfx_mood_intensity();
  float rough = smoothstep(0.08, 0.4, cfxRoughness.y);
  // Intense and rough music brings a storm (gathering during a build); intense but smooth
  // music a dramatic sunset instead. Talking calms the sky.
  float storm = clamp(intensity * rough * 1.3 + cfxBuild * 0.6, 0.0, 1.0) * (1.0 - 0.7 * talk);
  float drama = intensity * (1.0 - rough) * (1.0 - storm);
  // Night: dark, warm-sounding calm music; day: bright music.
  float night = (1.0 - smoothstep(0.2, 0.5, cfxBrightness.y)) * (1.0 - 0.6 * storm) * (1.0 - drama);

  // The wind, integrated so it never jumps when its speed changes.
  float wind = (0.04 + 0.35 * now) * cfx_mood_speed() * (1.0 - 0.6 * talk) + 0.4 * gust() * storm;
  float blown = mod(prev.r + wind * iTimeDelta, 1000.0);
  cfxState = vec4(blown, 0.0, 0.0, 0.0);

  // ---- sky ----
  vec3 dayTop = vec3(0.22, 0.48, 0.85), dayLow = vec3(0.72, 0.84, 0.95);
  vec3 nightTop = vec3(0.01, 0.02, 0.08), nightLow = vec3(0.07, 0.09, 0.20);
  vec3 stormTop = vec3(0.10, 0.10, 0.14), stormLow = vec3(0.28, 0.28, 0.33);
  vec3 sunsetTop = vec3(0.30, 0.12, 0.35), sunsetLow = vec3(1.0, 0.48, 0.18);
  vec3 top = mix(mix(mix(dayTop, nightTop, night), sunsetTop, drama), stormTop, storm);
  vec3 low = mix(mix(mix(dayLow, nightLow, night), sunsetLow, drama), stormLow, storm);
  vec3 sky = mix(low, top, smoothstep(0.0, 1.0, p.y));
  // The song's mood colours the sky, more at the horizon.
  vec3 mood = cfx_mood_color();
  sky = mix(sky, sky * 0.45 + mood * 0.65, moodStrength * mix(0.35, 0.6, 1.0 - p.y));

  // Stars on calm, dark music, twinkling.
  if (stars) {
    vec2 cell = floor(fragCoord / (2.0 * cfxScale));
    float star = step(0.993, hash2(cell)) * night * (1.0 - storm) * (1.0 - smoothstep(0.3, 0.6, now));
    sky += vec3(0.9, 0.92, 1.0) * star * (0.5 + 0.5 * sin(iTime * 3.0 + hash2(cell + 7.0) * 40.0)) * p.y;
  }

  // The sun (or the moon at night), moving on with each new section of the song.
  vec2 sun = vec2(aspect * (0.12 + 0.76 * fract(0.37 * float(cfxSection) + 0.21)), 0.62);
  float sd = length((p - sun) * vec2(1.0, 1.0));
  vec3 sunColor = mix(mix(vec3(1.0, 0.86, 0.55), mood, moodStrength * 0.4), vec3(0.86, 0.9, 1.0), night);
  float sunVisible = 1.0 - 0.85 * storm;
  sky += sunColor * exp(-sd * 3.5) * 0.35 * sunVisible * (1.0 - night * 0.5);
  // Without a background the sky is left out: what stays is the sun, the clouds, the rain
  // and the lightning, over the title bar (`back` is the sky, `hidden` how much of it is covered).
  vec3 back = sky;
  float sunDisc = smoothstep(0.30, 0.27, sd) * sunVisible;
  sky = mix(sky, sunColor, sunDisc);
  float hidden = sunDisc;

  // ---- clouds ----
  vec2 q = vec2(p.x * 0.55 + blown, p.y * 1.4);
  float c = fbm(q * 1.7 + vec2(0.0, iTime * 0.01));
  float cover = clamp((mix(0.28, 0.92, storm) + 0.12 * drama) * clouds + 0.12 * cfxBuild, 0.0, 0.97);
  float cloud = smoothstep(1.0 - cover, 1.0 - cover + 0.22, c) * smoothstep(0.0, 0.25, p.y + 0.15);
  // Lit from above (and by the sun), dark underneath in a storm.
  float shade = smoothstep(0.0, 1.0, fbm(q * 1.7 + vec2(0.0, 0.25)) - c + 0.6);
  // Storm clouds are dark all through, so the rain and lightning show against them.
  vec3 lit = mix(mix(vec3(0.95), sunColor, 0.25 * (1.0 - night)), vec3(0.42, 0.43, 0.48), storm);
  vec3 dark = mix(vec3(0.55, 0.57, 0.62), vec3(0.08, 0.08, 0.11), storm);
  vec3 cloudColor = mix(dark, lit, shade) * mix(1.0, 0.35, night * (1.0 - storm * 0.5));
  sky = mix(sky, cloudColor, cloud * 0.92);
  hidden = mix(hidden, 1.0, cloud * 0.92);

  // ---- rain ----
  float rainAmount = rain * smoothstep(0.25, 0.6, storm) * mix(0.4, 1.0, cfxPulse.y);
  if (rainAmount > 0.01) {
    float slant = -0.25 - 0.9 * wind;
    vec2 px = fragCoord / cfxScale;
    for (int layer = 0; layer < 2; layer++) {
      float spacing = layer == 0 ? 3.0 : 5.0;
      float along = px.x + px.y * slant;
      float column = floor(along / spacing);
      float r = hash1(column * 1.7 + float(layer) * 31.0);
      if (r < rainAmount * 0.6) {
        float speed = (layer == 0 ? 2.2 : 1.5) + r;
        float phase = fract(px.y / (H / cfxScale * 0.8) + iTime * speed + r * 7.0);
        float streak = smoothstep(0.0, 0.06, phase) * smoothstep(0.32, 0.08, phase);
        float d = abs(fract(along / spacing) - 0.5) * spacing;
        float a = streak * smoothstep(0.9, 0.2, d) * (layer == 0 ? 0.55 : 0.35);
        sky = mix(sky, vec3(0.75, 0.8, 0.9), a);
        hidden = mix(hidden, 1.0, a);
      }
    }
  }

  // ---- lightning: on a shock, or when a drop breaks the storm ----
  float flash = lightning ? max(cfxShock, cfxDrop) : 0.0;
  vec3 bolt_light = vec3(0.0);
  if (flash > 0.02) {
    float seed = float(cfxShocks + 7 * cfxDrops);
    float x0 = aspect * (0.1 + 0.8 * hash1(seed));
    float y = p.y;
    float xb = x0 + 0.35 * (noise1(y * 5.0 + seed * 3.1) - 0.5) + 0.08 * (noise1(y * 23.0 + seed) - 0.5);
    float dist = abs(p.x - xb) * H / cfxScale;
    float bolt = flash * (exp(-pow(dist / 1.1, 2.0)) + 0.35 * exp(-dist / 6.0));
    bolt_light = vec3(0.85, 0.9, 1.0) * bolt;
    vec3 lit = vec3(0.5, 0.55, 0.7) * flash * 0.3 * (0.4 + storm);  // the whole sky lights up
    sky += lit;
    back += lit;
  }

  // ---- mist while someone talks ----
  if (cfxBackground) sky = mix(sky, mix(vec3(0.75, 0.78, 0.82), mood, 0.2), talk * 0.35 * (1.0 - p.y * 0.6));

  fragColor = cfxScene(sky, back, hidden, bolt_light);
}
