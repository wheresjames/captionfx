// @name Coral
// @description A living reaction-diffusion pattern: beats seed new growth, loudness shifts it from spots to winding coral.
// @param growth  0.2 1.0 1.0 "Growth speed"
// @param relief  0.0 2.0 1.0 "Relief"
// @param seeding 0.0 2.0 1.0 "Seeding with the music"
// @choice look "Coral|Spots|Maze" 0 "Pattern"
#include "palette.glsl"

// Per-pixel memory holds two chemicals (Gray-Scott model): r = U (food), g = V (growth).
// The patterns need RGBA16F state; on RGBA8-only devices they come out coarser.

vec2 stateAt(vec2 c) {
  c = mod(c, iResolution.xy);  // wrap around the edges
  vec2 s = cfxPrevState(c).rg;
  return s;
}

// cfxHash: a sin() hash of the growing time slot turned into regular stripes on float32
// GPUs, which seeded a diagonal lattice of growth and wiped the pattern out after ~20 s.
float hash(vec2 p) { return cfxHash(p); }

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec4 prev = cfxPrevState(fragCoord);
  vec2 uv = prev.rg;
  // Fresh buffer (first frame or after a resize): fill with food and scatter seeds.
  if (prev.b < 0.5) {
    float seed = step(0.985, hash(floor(fragCoord / 3.0)));
    uv = vec2(1.0, seed * 0.6);
  }

  // Feed / kill rates: each pattern has its own region of the Gray-Scott map, and loudness
  // nudges it so the shapes breathe with the music.
  vec2 fk = look == 0 ? vec2(0.0545, 0.062) : look == 1 ? vec2(0.035, 0.065) : vec2(0.029, 0.057);
  fk.x += 0.006 * (cfxLevel - 0.4) * seeding;

  // One explicit step per frame (9-point Laplacian), scaled by the frame time but capped
  // at 1 so the diffusion stays stable.
  vec2 lap = stateAt(fragCoord + vec2(1, 0)) + stateAt(fragCoord - vec2(1, 0)) +
             stateAt(fragCoord + vec2(0, 1)) + stateAt(fragCoord - vec2(0, 1));
  lap = lap * 0.2 +
        (stateAt(fragCoord + vec2(1, 1)) + stateAt(fragCoord - vec2(1, 1)) +
         stateAt(fragCoord + vec2(1, -1)) + stateAt(fragCoord - vec2(1, -1))) * 0.05;
  if (prev.b < 0.5) lap = uv;  // no neighbours yet
  lap -= uv;
  float dt = min(iTimeDelta * 60.0 * growth, 1.0);
  float uvv = uv.x * uv.y * uv.y;
  uv += dt * vec2(1.0 * lap.x - uvv + fk.x * (1.0 - uv.x),
                  0.5 * lap.y + uvv - (fk.x + fk.y) * uv.y);

  // The music seeds new growth: a splash on each beat, sprinkles where the spectrum is loud.
  if (cfxBeat > 0.9) {
    vec2 at = vec2(hash(vec2(float(cfxBeats), 3.1)) * iResolution.x,
                   hash(vec2(7.7, float(cfxBeats))) * iResolution.y);
    float r = iResolution.y * 0.18;
    if (length(fragCoord - at) < r) uv.y = max(uv.y, 0.5);
  }
  float band = texture(iChannel0, vec2(fragCoord.x / iResolution.x, 0.25)).r;
  float slot = floor(iTime * 20.0);
  if (hash(floor(fragCoord / 2.0) + slot * 0.731) < 0.0015 * seeding * band * band) uv.y = 0.5;

  uv = clamp(uv, 0.0, 1.0);
  cfxState = vec4(uv, 1.0, 0.0);

  // Shading: V as a height map, lit from the top-left, coloured by the palette.
  float v = uv.y;
  vec2 grad = vec2(stateAt(fragCoord + vec2(1, 0)).g - stateAt(fragCoord - vec2(1, 0)).g,
                   stateAt(fragCoord + vec2(0, 1)).g - stateAt(fragCoord - vec2(0, 1)).g);
  vec3 n = normalize(vec3(-grad * 4.0 * relief, 1.0));
  float diffuse = clamp(dot(n, normalize(vec3(-0.5, 0.6, 0.7))), 0.0, 1.0);
  float spec = pow(clamp(dot(reflect(normalize(vec3(0.5, -0.6, -0.7)), n), vec3(0, 0, 1)), 0.0, 1.0), 24.0);
  float shape = smoothstep(0.1, 0.3, v);
  vec3 tissue = cfx_palette(0.2 + 0.8 * smoothstep(0.12, 0.42, v));
  // Dark water behind, faintly lit by the palette and the beat.
  vec3 color = cfx_palette(0.1) * (0.04 + 0.06 * cfxBeat) + vec3(0.005, 0.008, 0.015);
  color += tissue * 0.08 * smoothstep(0.03, 0.1, v) * (1.0 - shape);  // faint new growth
  vec3 body = tissue * (0.2 + 0.95 * diffuse) * (0.75 + 0.45 * cfxLevel);
  body += vec3(spec) * 0.7 * relief;
  body *= 0.55 + 0.45 * smoothstep(0.1, 0.35, v);  // darker rims give the coral depth
  vec3 back = color;
  color = mix(color, body, shape);
  fragColor = cfxScene(color, back, shape, vec3(0.0));  // without a background: only the coral
}
