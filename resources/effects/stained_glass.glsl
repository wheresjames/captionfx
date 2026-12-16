// @name Stained Glass
// @description Leaded glass panes lit from behind by the music; a beam of light sweeps across on beats.
// @param cells   0.5 3.0 1.6 "Pane size"
// @param drift   0.0 1.0 0.3 "Drift"
// @param lead    0.5 3.0 1.0 "Lead width"
// @param hammered 0.0 1.0 0.6 "Glass texture"
#include "palette.glsl"

vec2 hash2(vec2 p) { return cfxHash2(p); }

float vnoise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash2(i).x, hash2(i + vec2(1, 0)).x, u.x), mix(hash2(i + vec2(0, 1)).x, hash2(i + vec2(1, 1)).x, u.x), u.y);
}

// Voronoi: distance to the nearest border (exact, two-pass) and the nearest cell's id.
vec3 voronoi(vec2 x, out vec2 cellId) {
  vec2 n = floor(x), f = fract(x);
  vec2 mg, mr;
  float md = 8.0;
  for (int j = -1; j <= 1; ++j)
    for (int i = -1; i <= 1; ++i) {
      vec2 g = vec2(i, j);
      vec2 o = hash2(n + g);
      o = 0.5 + 0.38 * sin(iTime * drift + 6.2831 * o);
      vec2 r = g + o - f;
      float d = dot(r, r);
      if (d < md) { md = d; mr = r; mg = g; }
    }
  float border = 8.0;
  for (int j = -2; j <= 2; ++j)
    for (int i = -2; i <= 2; ++i) {
      vec2 g = mg + vec2(i, j);
      vec2 o = hash2(n + g);
      o = 0.5 + 0.38 * sin(iTime * drift + 6.2831 * o);
      vec2 r = g + o - f;
      if (dot(mr - r, mr - r) > 1e-5) border = min(border, dot(0.5 * (mr + r), normalize(r - mr)));
    }
  cellId = n + mg;
  return vec3(border, mr);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  float scale = 1.0 / (cells * 0.75);
  vec2 p = fragCoord / iResolution.y * scale * 1.6;  // ~2 panes over the strip height
  vec2 id;
  vec3 v = voronoi(p, id);
  float border = v.x;
  float aspect = iResolution.x / iResolution.y;

  // Each pane takes its colour from the palette and its light from the spectrum under it.
  vec2 centre = (p + v.yz) / (scale * 1.6);  // pane centre in strip heights
  float x = clamp(centre.x / aspect, 0.0, 1.0);
  float band = texture(iChannel0, vec2(x, 0.25)).r;
  float h = hash2(id + 17.0).x;
  vec3 glass = cfx_palette(fract(h + 0.07 * float(cfxBeats % 3)));
  glass = mix(glass, glass * glass * 1.4, 0.4);  // deeper, richer glass

  // Light from behind: a soft spot per pane plus a beam that sweeps across on beats.
  float spot = exp(-dot(v.yz, v.yz) * 1.5);
  float sweepX = fract(float(cfxBeats) * 0.382 + 0.1) * aspect;
  float beam = exp(-pow((fragCoord.x / iResolution.y - sweepX - (fragCoord.y / iResolution.y) * 0.6) * 1.2, 2.0)) * cfxBeat;
  float light = 0.12 + 0.95 * band * (0.6 + 0.4 * spot) + 0.25 * cfxLevel + 1.2 * beam;

  // Hammered-glass texture: small bumps that bend the light and catch glints.
  vec2 q = fragCoord / iResolution.y * 9.0;
  float bump = vnoise(q + id * 7.0) * 0.6 + vnoise(q * 2.3) * 0.4;
  light *= 1.0 - hammered * 0.35 + hammered * 0.5 * bump;

  vec3 color = glass * light;
  color += vec3(1.0, 0.95, 0.85) * pow(bump, 6.0) * hammered * light * 0.8;  // glints

  // Lead came: dark, rounded, with a thin highlight along its crest.
  float px = scale * 1.6 / iResolution.y;  // one pixel in voronoi units
  float w = 0.9 * px * lead * cfxScale + 0.025 * lead;
  float leadMask = 1.0 - smoothstep(w, w + px * 1.5, border);
  float crest = exp(-pow(border / max(w, 1e-4) * 2.0 - 0.6, 2.0) * 3.0);
  vec3 leadColor = vec3(0.04, 0.04, 0.05) + vec3(0.25, 0.24, 0.22) * crest * (0.4 + 0.6 * light);
  color = mix(color, leadColor, leadMask);
  // Glass darkens slightly next to the lead, like light lost at the edges.
  color *= 0.75 + 0.25 * smoothstep(w, w + 0.12, border) + 0.25 * leadMask;

  color = 1.0 - exp(-1.5 * color);
  fragColor = vec4(color, 1.0);
}
