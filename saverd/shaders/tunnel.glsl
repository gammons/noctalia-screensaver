// SPDX-License-Identifier: MIT
// Copyright (c) 2026 noctalia-screensaver contributors
// name: tunnel — a slowly twisting ribbed tunnel dissolving into darkness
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

  // gentle sway of the vanishing point
  uv -= 0.04 * vec2(sin(t * 0.09), cos(t * 0.07));

  float r = length(uv);
  float a = atan(uv.y, uv.x);
  float z = 0.5 / max(r, 0.02);               // depth along the tunnel
  float twist = a + 0.25 * z * sin(t * 0.05) + t * 0.04;
  float travel = z - t * 0.22;                  // forward motion

  // longitudinal ribs and transverse rings
  float ribs = 0.5 + 0.5 * cos(twist * 10.0);
  ribs = smoothstep(0.7, 1.0, ribs);
  float rings = 0.5 + 0.5 * cos(travel * 6.2831 * 1.5);
  rings = pow(rings, 10.0);

  // colour flows slowly along the tunnel and around it
  float hue = 0.5 + 0.5 * sin(travel * 0.35 + twist * 0.5);
  vec3 tint = mix(uPalette[0], uPalette[1], hue);
  tint = mix(tint, uPalette[2], smoothstep(0.6, 1.0, 0.5 + 0.5 * sin(travel * 0.17 - t * 0.05)) * 0.8);

  float pulse = 1.0 + 0.25 * uAudio.x + 0.1 * uAudio.w;

  // walls get a faint base so the form reads, ribs and rings carry the light
  float wall = 0.5 + 0.5 * cos(twist * 3.0 + travel * 0.8);
  vec3 col = bg * 0.45;
  col += tint * (0.07 * wall + 0.16 * ribs * (0.4 + 0.6 * wall) + 0.42 * rings * (0.45 + 0.55 * wall));
  col *= pulse;

  // fog: bright near the viewer, dissolving to black at the far end (centre) and at the very edges
  float fog = smoothstep(0.02, 0.45, r);
  col *= fog;
  col *= smoothstep(1.4, 0.5, r);

  fragColor = vec4(dither(col, fragCoord), 1.0);
}
