// @name Liquid Light
// @description Glossy blobs of light that drift, merge and swell with the music.
// @param blobs  4.0 16.0 9.0 "Number of blobs"
// @param size   0.5 2.0 1.0 "Blob size"
// @param speed  0.0 2.0 0.6 "Drift speed"
// @param gloss  0.0 1.0 0.8 "Shine"
// @color tint1 #ff3d9a "Colour 1"
// @color tint2 #3dc8ff "Colour 2"

// Strip-height units: y in 0..1, x in 0..aspect.
float field(vec2 p, float aspect) {
  float f = 0.0;
  int n = int(blobs);
  for (int i = 0; i < 16; ++i) {
    if (i >= n) break;
    float fi = float(i);
    float home = (fi + 0.5) / float(n);
    // Each blob listens to the part of the spectrum under its home position.
    float band = texture(iChannel0, vec2(home, 0.25)).r;
    // Wide horizontal drift so neighbours meet and melt together.
    float wander = aspect / float(n) * 0.9;
    vec2 c = vec2(home * aspect + wander * sin(iTime * speed * (0.5 + 0.11 * fi) + fi * 2.1),
                  0.5 + 0.18 * sin(iTime * speed * (0.8 + 0.09 * fi) + fi * 1.3));
    float r = size * (0.2 + 0.28 * band + 0.1 * cfxBeat);
    vec2 d = p - c;
    f += r * r / (dot(d, d) + 1e-4);
  }
  return f;
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  float aspect = iResolution.x / iResolution.y;
  vec2 p = fragCoord / iResolution.y;
  float e = 1.0 / iResolution.y;
  float f = field(p, aspect);

  // Soft edge around the iso-surface f = 1.
  float edge = smoothstep(0.85, 1.15, f);
  if (edge <= 0.0) {
    // Faint halo outside the blobs.
    vec3 tint = mix(tint1, tint2, fragCoord.x / iResolution.x);
    vec3 backdrop = tint * (0.06 + 0.04 * cfxLevel);
    fragColor = cfxLight(tint * smoothstep(0.25, 1.0, f) * 0.35, backdrop);  // the halo around the blobs
    return;
  }
  // Treat the field as a height map: its gradient gives a surface normal.
  vec2 g = vec2(field(p + vec2(e, 0.0), aspect) - f, field(p + vec2(0.0, e), aspect) - f) / e;
  vec3 n = normalize(vec3(-g * 0.04, 1.0));
  vec3 light = normalize(vec3(-0.4, 0.6, 0.7));
  float diffuse = max(dot(n, light), 0.0);
  float spec = pow(max(dot(reflect(-light, n), vec3(0.0, 0.0, 1.0)), 0.0), 24.0) * gloss;
  float rim = pow(1.0 - n.z, 2.0);

  vec3 base = mix(tint1, tint2, clamp(fragCoord.x / iResolution.x + 0.15 * sin(iTime * 0.3), 0.0, 1.0));
  vec3 color = base * (0.35 + 0.75 * diffuse) + rim * base * 0.8 + vec3(spec);
  color *= 0.75 + 0.45 * cfxLevel;
  fragColor = cfxScene(color * edge, vec3(0.0), edge, vec3(0.0));
}
