// @name Chrome Bars
// @description Raymarched chrome equalizer bars on a mirror floor, reflecting a studio sky.
// @param bars    16.0 128.0 48.0 "Number of bars"
// @param height  0.3 1.5 0.9 "Height"
// @param tilt    0.1 0.8 0.35 "Camera tilt"
// @param mirror  0.0 1.0 0.6 "Floor reflection"
// @param tint    0.0 1.0 0.45 "Colour tint"
#include "palette.glsl"

// World: x along the strip in strip heights, y up (floor at 0), z away from the viewer.
float cellWidth() { return iResolution.x / iResolution.y / bars; }

float barHeight(float cell) {
  float x = (cell + 0.5) / bars;
  float s = texture(iChannel0, vec2(clamp(x, 0.0, 1.0), 0.25)).r;
  return 0.04 + height * s * (0.85 + 0.25 * cfxBeat);
}

float sdRoundBox(vec3 p, vec3 b, float r) {
  vec3 q = abs(p) - b + r;
  return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0) - r;
}

// Distance to the bar in this ray's cell (rays travel in y/z only, so they never change cell).
float bar(vec3 p, float cell, float h) {
  float w = cellWidth();
  vec3 q = vec3(p.x - (cell + 0.5) * w, p.y - h * 0.5, p.z);
  float half_w = w * 0.36;
  // Rounded almost into a cylinder so reflections sweep across each bar.
  return sdRoundBox(q, vec3(half_w, h * 0.5, half_w), min(half_w * 0.95, h * 0.5));
}

// Studio environment: dark walls, an overhead softbox, two tall strip lights at the
// sides, the palette glowing along the horizon and a dim floor below.
vec3 sky(vec3 rd, float x) {
  vec3 c = mix(vec3(0.03, 0.03, 0.05), vec3(0.16, 0.17, 0.22), clamp(rd.y * 0.5 + 0.5, 0.0, 1.0));
  vec3 glow = cfx_palette(fract(x * 0.02 + iTime * 0.03));
  c += glow * (0.9 + 0.8 * cfxLevel) * exp(-abs(rd.y) * 6.0);
  float soft = smoothstep(0.45, 0.6, rd.y);
  c += vec3(1.2) * soft * (0.75 + 0.25 * sin(x * 0.5 + iTime * 0.4));
  float strips = exp(-pow((abs(rd.x) - 0.55) * 7.0, 2.0)) * smoothstep(-0.75, -0.1, rd.y);
  c += vec3(1.6, 1.6, 1.7) * strips * (0.8 + 0.8 * cfxBeat);
  // Fill light behind the camera, banded so the cylinders get a chrome sheen.
  float behind = smoothstep(-0.1, -0.7, rd.z) * smoothstep(-0.8, 0.0, rd.y);
  float bands = 0.35 + 0.65 * pow(0.5 + 0.5 * cos(rd.x * 7.0), 3.0);
  c += mix(vec3(0.85, 0.88, 0.95), glow, 0.35) * behind * bands * (0.6 + 0.4 * cfxLevel);
  if (rd.y < -0.8) c = mix(c, glow * 0.35 * exp(rd.y * 3.0) + 0.04, smoothstep(0.0, -0.3, rd.y));
  return c;
}

// March one ray; returns distance or -1.
float march(vec3 ro, vec3 rd, float cell, float h) {
  float t = 0.0;
  for (int i = 0; i < 48; ++i) {
    float d = bar(ro + rd * t, cell, h);
    if (d < 0.0015) return t;
    t += d;
    if (t > 6.0) break;
  }
  return -1.0;
}

vec3 normalAt(vec3 p, float cell, float h) {
  vec2 e = vec2(0.0015, 0.0);
  return normalize(vec3(bar(p + e.xyy, cell, h) - bar(p - e.xyy, cell, h),
                        bar(p + e.yxy, cell, h) - bar(p - e.yxy, cell, h),
                        bar(p + e.yyx, cell, h) - bar(p - e.yyx, cell, h)));
}

vec3 shadeBar(vec3 p, vec3 rd, float cell, float h) {
  vec3 n = normalAt(p, cell, h);
  vec3 r = reflect(rd, n);
  float fres = 0.35 + 0.65 * pow(1.0 - max(dot(-rd, n), 0.0), 3.0);
  vec3 body = cfx_palette(clamp(p.y / max(height, 0.01), 0.0, 1.0) * 0.8 + 0.2);
  vec3 env = sky(r, p.x);
  vec3 metal = mix(env, env * body * 2.2, tint);
  vec3 key = normalize(vec3(-0.3, 0.8, -0.5));
  float spec = pow(max(dot(r, key), 0.0), 60.0) * (1.0 + 2.0 * cfxBeat);
  return metal * fres + spec + body * 0.06;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 p = fragCoord / iResolution.y;  // strip heights
  // Oblique orthographic camera: looking slightly down at the row of bars.
  vec3 rd = normalize(vec3(0.0, -tilt, 1.0));
  vec3 up = normalize(cross(rd, vec3(1.0, 0.0, 0.0)));
  if (up.y < 0.0) up = -up;
  // The screen's centre-line aims at the floor under the bars; the strip spans ~1.25 units.
  float floorLine = 0.12;
  vec3 ro = vec3(p.x, 0.0, 0.0) - rd * 3.0 + up * (p.y - floorLine) * 1.25;

  float w = cellWidth();
  float cell = floor(p.x / w);
  float h = barHeight(cell);

  vec3 color;
  bool bar = false;
  vec3 reflected = vec3(0.0);  // the bars' reflection in the floor (all that's left of it without a background)
  float t = march(ro, rd, cell, h);
  float tFloor = -ro.y / rd.y;           // floor plane y = 0
  float tWall = (0.9 - ro.z) / rd.z;     // back wall z = 0.9
  if (t > 0.0 && t < min(tFloor, tWall)) {
    color = shadeBar(ro + rd * t, rd, cell, h);
    bar = true;
  } else if (tWall < tFloor) {
    // Back wall, washed with the palette and backlit by the spectrum behind each bar.
    vec3 wp = ro + rd * tWall;
    float x = p.x / (iResolution.x / iResolution.y);
    float s = texture(iChannel0, vec2(x, 0.25)).r;
    vec3 glow = cfx_palette(fract(wp.x * 0.02 + iTime * 0.03));
    float wash = exp(-wp.y * (3.2 - 1.6 * s)) * (0.25 + 0.6 * s + 0.3 * cfxBeat);
    color = vec3(0.02, 0.02, 0.03) + glow * wash * (0.6 + 0.6 * cfxLevel);
    color *= 0.8 + 0.2 * smoothstep(0.0, 0.08, abs(fract(wp.y * 6.0) - 0.5));  // panel seams
  } else {
    // Polished floor: reflect the ray and look for the bar again.
    vec3 fp = ro + rd * tFloor;
    vec3 rr = reflect(rd, vec3(0.0, 1.0, 0.0));
    float tr = march(fp + rr * 0.002, rr, cell, h);
    vec3 refl = tr > 0.0 ? shadeBar(fp + rr * tr, rr, cell, h)
                         : cfx_palette(fract(fp.x * 0.02 + iTime * 0.03)) * 0.25;
    float fres = 0.3 + 0.7 * pow(1.0 - rr.y, 4.0);
    vec3 base = vec3(0.015, 0.015, 0.02);
    vec2 tile = abs(fract(fp.xz * vec2(1.0 / w, 3.0)) - 0.5);
    float grout = smoothstep(0.47, 0.5, max(tile.x, tile.y)) * 0.03;
    color = base + refl * mirror * fres * exp(-max(fp.z, 0.0) * 1.5) + grout;
    if (tr > 0.0) reflected = refl * mirror * fres * exp(-max(fp.z, 0.0) * 1.5);
  }
  color = 1.0 - exp(-1.3 * color);  // tone map
  if (!cfxBackground) {  // only the bars and their reflection, over the title bar
    fragColor = bar ? vec4(color, 1.0) : cfxLight(1.0 - exp(-1.3 * reflected), vec3(0.0));
    return;
  }
  fragColor = vec4(color, 1.0);
}
