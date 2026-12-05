// SPDX-License-Identifier: MIT
// Copyright (c) 2026 noctalia-screensaver contributors
// name: voronoi-glass — drifting stained-glass cells with softly lit edges
// Contract: defines mainImage(); prelude provides iTime, iResolution, iFrame,
// uAudio (bass, mid, treble, level) and uPalette[4] (primary, secondary, tertiary, surface).

vec2 hash22(vec2 p) {
  vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
  q += dot(q, q.yzx + 33.33);
  return fract((q.xx + q.yz) * q.zy);
}

float hash21(vec2 p) {
  p = fract(p * vec2(0.1031, 0.1030));
  p += dot(p, p.yx + 33.33);
  return fract((p.x + p.y) * p.x);
}

vec3 dither(vec3 c, vec2 fc) {
  float n = hash21(fc + fract(iTime) * 71.0) - 0.5;
  return c + n * (1.0 / 255.0) * smoothstep(0.0, 0.02, dot(c, vec3(0.333)));
}

vec2 cellPoint(vec2 id, float t) {
  vec2 h = hash22(id);
  return 0.5 + 0.38 * sin(t * (0.10 + 0.12 * h) + 6.2831 * h.yx);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = (fragCoord - 0.5 * iResolution.xy) / iResolution.y;
  float t = iTime;
  vec3 bg = uPalette[3];

  // slow global drift and gentle breathing zoom
  vec2 p = uv * (4.2 + 0.25 * sin(t * 0.05)) + vec2(t * 0.025, t * 0.015);
  vec2 ip = floor(p), fp = fract(p);

  // pass 1: nearest feature point
  float d1 = 8.0;
  vec2 bestOff = vec2(0), bestId = vec2(0), bestPt = vec2(0);
  for (int j = -1; j <= 1; j++)
    for (int i = -1; i <= 1; i++) {
      vec2 o = vec2(float(i), float(j));
      vec2 pt = o + cellPoint(ip + o, t);
      float d = dot(pt - fp, pt - fp);
      if (d < d1) { d1 = d; bestOff = pt - fp; bestId = ip + o; bestPt = pt; }
    }

  // pass 2: exact distance to the nearest cell border
  float edge = 8.0;
  for (int j = -2; j <= 2; j++)
    for (int i = -2; i <= 2; i++) {
      vec2 o = vec2(float(i), float(j));
      vec2 pt = o + cellPoint(ip + o, t);
      vec2 r = pt - fp;
      if (dot(r - bestOff, r - bestOff) > 1e-5)
        edge = min(edge, dot(0.5 * (bestOff + r), normalize(r - bestOff)));
    }

  float h = hash21(bestId);
  vec3 tint = h < 0.4 ? uPalette[0] : (h < 0.75 ? uPalette[1] : uPalette[2]);
  // some panes stay dark, so the glass is never evenly lit
  float lit = smoothstep(0.15, 0.85, hash21(bestId + 7.7) + 0.2 * sin(t * 0.07 + h * 30.0));

  float centre = exp(-sqrt(d1) * 2.2);
  float pulse = 1.0 + 0.3 * uAudio.x + 0.1 * uAudio.w;

  vec3 col = bg * 0.5;
  col += tint * (0.05 + 0.20 * lit * (0.35 + 0.65 * centre)) * pulse;
  float line = exp(-edge * 28.0);
  col += mix(tint, uPalette[2], 0.5) * line * 0.28 * (0.5 + 0.5 * lit + 0.3 * uAudio.z);

  float vig = smoothstep(1.35, 0.3, length(uv));
  col *= 0.45 + 0.55 * vig;

  fragColor = vec4(dither(col, fragCoord), 1.0);
}
