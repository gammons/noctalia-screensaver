// SPDX-License-Identifier: MIT
// Copyright (c) 2026 noctalia-screensaver contributors
// name: plasma — slow domain-warped colour clouds drifting over a dark surface
// Contract: defines mainImage(); prelude provides iTime, iResolution, iFrame,
// uAudio (bass, mid, treble, level) and uPalette[4] (primary, secondary, tertiary, surface).

float hash21(vec2 p) {
  p = fract(p * vec2(0.1031, 0.1030));
  p += dot(p, p.yx + 33.33);
  return fract((p.x + p.y) * p.x);
}

vec3 dither(vec3 c, vec2 fc) {
  float n = hash21(fc + fract(iTime) * 71.0) - 0.5;
  return c + n * (1.0 / 255.0) * smoothstep(0.0, 0.02, dot(c, vec3(0.333)));
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
  vec2 uv = (fragCoord - 0.5 * iResolution.xy) / iResolution.y;
  float t = iTime;
  vec3 bg = uPalette[3];

  // layered warp: each pass bends the plane a little further
  vec2 p = uv * 2.4;
  for (int i = 0; i < 4; i++) {
    float fi = float(i);
    p += 0.42 * vec2(sin(p.y * 1.25 + t * (0.11 + 0.03 * fi) + fi * 1.7),
                     cos(p.x * 1.05 - t * (0.09 + 0.02 * fi) + fi * 2.3));
  }

  float a = sin(p.x * 1.1 + t * 0.07);
  float b = sin(p.y * 1.3 - t * 0.05);
  float c = sin((p.x + p.y) * 0.9 + t * 0.04);
  float v = (a + b + c) / 3.0 * 0.5 + 0.5; // 0..1

  // a second, slower field decides how much colour shows at all
  float cover = 0.5 + 0.5 * sin(p.x * 0.6 - p.y * 0.5 + t * 0.03);
  cover = smoothstep(0.1, 0.9, cover);

  float glow = 1.0 + 0.35 * uAudio.x + 0.15 * uAudio.w;

  vec3 col = bg * 0.55;
  col = mix(col, uPalette[0] * 0.50, smoothstep(0.40, 0.72, v) * (0.30 + 0.70 * cover));
  col = mix(col, uPalette[1] * 0.55, smoothstep(0.62, 0.90, v) * cover);
  col = mix(col, uPalette[2] * 0.70, smoothstep(0.84, 1.0, v) * cover * 0.8);

  // thin soft contour line riding along the field keeps it from feeling flat
  float line = exp(-pow((fract(v * 4.0 + t * 0.02) - 0.5) * 7.0, 2.0));
  col += uPalette[2] * 0.06 * line * cover;

  float vig = smoothstep(1.25, 0.2, length(uv * vec2(0.85, 1.0)));
  col *= (0.55 + 0.45 * vig) * glow * 0.85;

  fragColor = vec4(dither(col, fragCoord), 1.0);
}
