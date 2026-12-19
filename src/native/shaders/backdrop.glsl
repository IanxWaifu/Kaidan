// The live menu/duel backdrop for native Vulkan: the shaders of
// native/backdrop_d3d11.cpp (themselves the GLSL of ui/menu_bg.cpp) in Vulkan
// GLSL. One stage per section, chosen with -D; compiled to SPIR-V by
// installer/compile_vk_shaders.py into backdrop_spv.inc. Edit here, then run it.
#version 450

layout(push_constant) uniform Params {
  vec4 uRect;      // target rectangle, display units
  vec4 uDisplay;   // display w, h, unused, framebuffer height
  float uGp; float uMargin; float uScale; float uCrackBias;
  float uEmberBias;
} P;

// Design space (3840x2160) to clip space. Vulkan's clip y points down, as the
// display's rows do, so unlike OpenGL and Direct3D nothing is negated.
vec4 ToClip(vec2 d) {
  vec2 px = P.uRect.xy + d / vec2(3840.0, 2160.0) * (P.uRect.zw - P.uRect.xy);
  vec2 n = px / P.uDisplay.xy * 2.0 - 1.0;
  return vec4(n.x, n.y, 0.0, 1.0);
}

#ifdef VS_BG
layout(location = 0) in vec2 aD;
layout(location = 0) out vec2 vD;
void main() { vD = aD; gl_Position = ToClip(aD); }
#endif

#ifdef FS_BG
layout(location = 0) in vec2 vD;
layout(location = 0) out vec4 oColor;
layout(set = 0, binding = 0) uniform sampler2D tNoise;
vec3 g1(float t) {
  vec3 c0 = vec3(21.0, 13.0, 14.0) / 255.0, c1 = vec3(17.0, 11.0, 12.0) / 255.0;
  vec3 c2 = vec3(12.0, 7.0, 8.0) / 255.0;
  t = max(t, 0.0);
  if (t < 0.40) return mix(c0, c1, t / 0.40);
  return mix(c1, c2, (t - 0.40) / 0.32);
}
vec4 g2(float t) {
  vec4 s0 = vec4(100.0, 14.0, 20.0, 0.0), s1 = vec4(70.0, 9.0, 14.0, 0.14);
  s0.rgb /= 255.0; s1.rgb /= 255.0;
  return mix(s0, s1, max(t, 0.0) / 0.85);
}
void main() {
  vec2 p = vD / 1000.0;
  vec2 c0 = vec2(1.920, 2.160 * 0.46); float r0 = 2.160 * 0.14;
  vec2 c1 = vec2(1.920, 1.080);        float r1 = 3.840 * 0.95;
  vec2 cd = c1 - c0; float dr = r1 - r0; vec2 pd = p - c0;
  float A = dot(cd, cd) - dr * dr;
  float B = dot(pd, cd) + r0 * dr;
  float C = dot(pd, pd) - r0 * r0;
  float s = sqrt(max(B * B - A * C, 0.0));
  float w = (B - s) / A;
  vec3 c = g1(w);
  float d2 = length(p - vec2(1.920, 1.080));
  vec4 s2 = g2((d2 - 2.160 * 0.38) / (3.840 * 0.70 - 2.160 * 0.38));
  c = c * (1.0 - s2.a) + s2.rgb * s2.a;
  float n = texture(tNoise, vD / 128.0).r;
  vec3 ov = 2.0 * c * n;
  float ga = 9.0 / 255.0;
  c = c * (1.0 - ga) + ov * ga;
  // The dither is keyed to bottom-up pixel coordinates, as OpenGL's are.
  vec2 fc = gl_FragCoord.xy;
  fc.y = P.uDisplay.w - fc.y;
  float dz = fract(52.9829189 * fract(dot(fc, vec2(0.06711056, 0.00583715))));
  c += (dz - 0.5) / 255.0;
  oColor = vec4(c, 1.0);
}
#endif

#ifdef VS_CRACK
layout(location = 0) in vec2 aCenter;
layout(location = 1) in vec2 aOff;
layout(location = 2) in ivec4 aLocalI;
layout(location = 3) in vec3 aAnim;
layout(location = 0) out vec2 vLocal;
layout(location = 1) out float vHw;
layout(location = 2) out vec3 vCol;
void main() {
  vec4 aLocal = vec4(aLocalI);
  int L = gl_InstanceIndex;
  float hw = L == 0 ? 6.0 : (L == 1 ? 2.4 : 1.0);
  vec3 col = L == 0 ? vec3(226.0, 12.0, 10.0) : (L == 1 ? vec3(226.0, 46.0, 36.0) : vec3(255.0, 104.0, 83.0));
  float k = L == 0 ? 0.09 : (L == 1 ? 0.24 : 0.5);
  float w = hw + P.uMargin;
  vec2 d = aCenter + aOff * w;
  vLocal = aLocal.xy * w;
  vHw = hw;
  const float TAU = 6.283185307179586;
  float pulse = 0.60 + 0.40 * sin(TAU * aLocal.z * P.uGp + aAnim.x);
  float flick = 0.85 + 0.15 * sin(TAU * aLocal.w * P.uGp + aAnim.y);
  float a = aAnim.z * pulse * flick;
  float al = floor(a * k * 1000.0 + 0.5) / 1000.0;
  float a8 = floor(al * 255.0 + 0.5);
  vCol = floor(col * a8 / 255.0 + 0.5);
  gl_Position = a8 == 0.0 ? vec4(2.0, 2.0, 2.0, 1.0) : ToClip(d);
}
#endif

#ifdef FS_CRACK
layout(location = 0) in vec2 vLocal;
layout(location = 1) in float vHw;
layout(location = 2) in vec3 vCol;
layout(location = 0) out vec4 oColor;
void main() {
  float d4 = length(vLocal);
  float fp = 1.0 / P.uScale;
  float reach = (5.0 / 12.0) * fp + 0.501;
  if (d4 > vHw + reach) discard;
  if (d4 + reach < vHw) { oColor = vec4(floor(vCol + 0.5) / 255.0 + P.uCrackBias, 1.0); return; }
  vec3 acc = vec3(0.0);
  for (int k = 0; k < 6; ++k) {
    float dd = abs(d4 + ((float(k) + 0.5) / 6.0 - 0.5) * fp);
    float cov = clamp(min(dd + 0.5, vHw) - max(dd - 0.5, -vHw), 0.0, 1.0);
    float c8 = floor(cov * 255.0 + 0.5);
    acc += floor(vCol * c8 / 255.0 + 0.5);
  }
  acc /= 6.0;
  if (max(acc.r, max(acc.g, acc.b)) <= 0.0) discard;
  oColor = vec4(acc / 255.0 + P.uCrackBias, 1.0);
}
#endif

#ifdef VS_EMBER
layout(location = 0) in vec2 corner;
layout(location = 1) in vec4 p0;
layout(location = 2) in vec4 p1;
layout(location = 3) in vec4 p2;
layout(location = 4) in vec4 p3;
layout(location = 0) out vec2 vUv;
layout(location = 1) out float vA;
void main() {
  const float TAU = 6.283185307179586;
  float x = p0.z * P.uGp + p0.w;
  float u = x - floor(x);
  float fi = p2.w, fs = p3.x;
  float a = u < fi ? u / fi : (u > fs ? max(0.0, (1.0 - u) / (1.0 - fs)) : 1.0);
  a *= p3.z;
  vA = a;
  vUv = corner + 0.5;
  float px = p0.x + sin(TAU * p1.z * P.uGp + p1.w) * p1.y + sin(TAU * p2.y * P.uGp + p2.z) * p2.x;
  float py = p0.y - u * p1.x;
  float d = p3.y * (1.0 - 0.3 * u) * 12.0;
  gl_Position = a <= 0.003 ? vec4(2.0, 2.0, 2.0, 1.0) : ToClip(vec2(px, py) + corner * d);
}
#endif

#ifdef FS_EMBER
layout(location = 0) in vec2 vUv;
layout(location = 1) in float vA;
layout(location = 0) out vec4 oColor;
layout(set = 0, binding = 0) uniform sampler2D tSprite;
void main() {
  vec4 c = texture(tSprite, vUv) * vA;
  if (c.a <= 0.0) discard;
  oColor = vec4(c.rgb + P.uEmberBias, c.a);
}
#endif

#ifdef VS_CAL
void main() {
  int id = gl_VertexIndex;
  gl_Position = vec4(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
#endif

#ifdef FS_CAL
layout(location = 0) out vec4 oColor;
void main() { oColor = vec4(P.uGp); }
#endif
