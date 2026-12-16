// @name Nebula
// @description Fly through glowing volumetric gas clouds; the bass swells them and beats light them up.
// @param speed   0.0 3.0 1.0 "Flight speed"
// @param density 0.3 2.0 1.0 "Cloud density"
// @param stars   0.0 1.0 0.6 "Stars"
// @color gas1 #ff3c8c "Gas colour 1"
// @color gas2 #3a6bff "Gas colour 2"
// @color core #ffd27a "Hot core"

float hash3(vec3 p) {
  p = fract(p * 0.3183099 + 0.1);
  p *= 17.0;
  return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float noise(vec3 x) {
  vec3 i = floor(x), f = fract(x);
  f = f * f * (3.0 - 2.0 * f);
  return mix(mix(mix(hash3(i), hash3(i + vec3(1, 0, 0)), f.x),
                 mix(hash3(i + vec3(0, 1, 0)), hash3(i + vec3(1, 1, 0)), f.x), f.y),
             mix(mix(hash3(i + vec3(0, 0, 1)), hash3(i + vec3(1, 0, 1)), f.x),
                 mix(hash3(i + vec3(0, 1, 1)), hash3(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}

float fbm(vec3 p, int octaves) {
  float v = 0.0, a = 0.5;
  for (int i = 0; i < 4; ++i) {
    if (i >= octaves) break;
    v += a * noise(p);
    p = p * 2.03 + vec3(1.7, 9.2, 3.1);
    a *= 0.5;
  }
  return v;
}

// Gas density at p; x in the strip also picks which part of the spectrum feeds it.
float gas(vec3 p, float band, int octaves) {
  // Large slow noise carves voids of open space between the clouds.
  float voids = noise(p * vec3(0.18, 0.5, 0.12) + 11.0);
  float d = fbm(p * 0.9, octaves) - 0.58 + 0.45 * (voids - 0.5) + 0.12 * band + 0.06 * cfxBeat;
  return clamp(d * 3.0 * density, 0.0, 1.0);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = (fragCoord - 0.5 * iResolution.xy) / iResolution.y;  // strip heights, centred
  // Spectrum under this column, blurred so the band edges don't show as seams.
  float band = 0.0;
  for (int k = -3; k <= 3; ++k)
    band += texture(iChannel0, vec2(fragCoord.x / iResolution.x + float(k) * 0.006, 0.25)).r;
  band /= 7.0;
  float bass = texture(iChannel0, vec2(0.05, 0.25)).r;

  // Camera moving forward (+z); a gentle roll keeps the clouds turning.
  float t = iTime * speed * 0.6;
  // Nearly orthographic: the strip is a wide window, so clouds keep their shape in both axes.
  vec3 ro = vec3(uv.x * 0.9, uv.y * 0.9 + sin(t * 0.3) * 0.3, t);
  vec3 rd = normalize(vec3(uv.x * 0.004, uv.y * 0.25, 1.0));

  // Front-to-back volume integration with a little jitter against banding.
  vec3 acc = vec3(0.0);
  float trans = 1.0;
  float stepLen = 0.3;
  float s = stepLen * cfxHash(fragCoord);  // jitter; cfxHash is the same on every GPU, sin() is not
  for (int i = 0; i < 20; ++i) {
    vec3 p = ro + rd * s;
    float d = gas(p, band, 4);
    if (d > 0.001) {
      // Cheap self-shadowing: density a little towards the light makes the far side darker.
      float lit = clamp(1.0 - gas(p + vec3(0.25, 0.35, -0.2), band, 2) * 1.2, 0.15, 1.0);
      float hue = noise(p * 0.35 + 3.0);
      vec3 col = mix(gas1, gas2, smoothstep(0.3, 0.7, hue));
      // Dense cores glow hot, more so on beats and with the bass.
      col *= lit * (0.4 + 0.7 * band + 0.5 * cfxLevel);
      col += core * smoothstep(0.5, 0.95, d) * lit * (0.3 + 0.8 * bass + 0.9 * cfxBeat);
      float a = min(d * stepLen * 1.6, 1.0);
      acc += trans * a * col;
      trans *= 1.0 - a;
      if (trans < 0.03) break;
    }
    s += stepLen;
  }

  // Stars behind the gas, twinkling, in three depth layers that parallax with the flight.
  vec3 sky = vec3(0.005, 0.004, 0.015);
  for (int l = 0; l < 3; ++l) {
    float fl = float(l);
    vec2 sp = fragCoord / (iResolution.y * (0.25 + 0.2 * fl)) + vec2(iTime * speed * (0.15 + 0.25 * fl), fl * 7.0);
    vec2 cell = floor(sp);
    float h = cfxHash(vec3(cell, fl));
    vec2 at = vec2(fract(h * 13.7), fract(h * 71.3)) * 0.8 + 0.1;
    float dist = length(fract(sp) - at) * iResolution.y * (0.25 + 0.2 * fl);
    float twinkle = 0.6 + 0.4 * sin(iTime * (2.0 + 5.0 * h) + h * 40.0);
    sky += vec3(0.8, 0.9, 1.0) * step(0.8, h) * exp(-dist * dist * 0.6) * twinkle * stars * (0.5 + 0.5 * fl);
  }

  if (!cfxBackground) {  // only the gas (the voids see through), and the stars between
    float a = 1.0 - trans;
    vec3 gas_ = a > 1e-3 ? pow(1.0 - exp(-1.6 * acc / a), vec3(0.9)) : vec3(0.0);
    fragColor = cfxScene(gas_ * a, vec3(0.0), a, (1.0 - exp(-1.6 * sky)) * trans);
    return;
  }
  vec3 color = acc + sky * trans;
  color = 1.0 - exp(-1.6 * color);  // tone map
  color = pow(color, vec3(0.9));
  fragColor = vec4(color, 1.0);
}
