// The live summon cut-ins for native Vulkan: the shaders of
// native/cutin_d3d11.cpp (themselves the GLSL of ui/cutin_fx.cpp) in Vulkan
// GLSL; the comments in cutin_fx.cpp explain the arithmetic. One stage per
// section, chosen with -D; compiled to SPIR-V by
// installer/compile_vk_shaders.py into cutin_spv.inc. Edit here, then run it.
#version 450

layout(push_constant) uniform Params {
  vec4 uRect;          // composite: the region, clip space
  vec4 uWin;           // composite: the stage, GL window coordinates
  ivec2 uOff;          // composite: the region's top-left, framebuffer pixels
  int uKey;
  float uFlipHeight;
  vec2 uSize;          // draw: the target area being drawn
  float uEdge;
} P;

// The target is stored top row first, as on Direct3D; Vulkan's clip y
// points down, so row 0 is clip y -1.
vec4 ToClip(vec2 p) {
  return vec4(p.x / P.uSize.x * 2.0 - 1.0, p.y / P.uSize.y * 2.0 - 1.0, 0.0, 1.0);
}

#if defined(VS_MAIN) || defined(VS_DOT) || defined(VS_SEG)
layout(location = 0) out vec4 vCol;
layout(location = 1) out vec4 vShape;
layout(location = 2) out vec4 vGrad;
layout(location = 3) flat out vec2 vMode;
#endif

#ifdef VS_MAIN
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aCol;
layout(location = 2) in vec4 aShape;
layout(location = 3) in vec4 aGrad;
layout(location = 4) in vec2 aMode;
void main() {
  gl_Position = ToClip(aPos);
  vCol = aCol; vShape = aShape; vGrad = aGrad; vMode = aMode;
}
#endif

#ifdef VS_DOT
layout(location = 0) in vec2 aCorner;
layout(location = 1) in vec4 iGeom;
layout(location = 2) in vec4 iCol;
void main() {
  float r = iGeom.z;
  vec2 rel = aCorner * (max(r, 1.0) + 1.5);
  gl_Position = ToClip(iGeom.xy + rel);
  vCol = iCol;
  vShape = vec4(rel, r, r);
  vGrad = vec4(rel, 0.0, max(iGeom.w, 1e-6));
  vMode = vec2(2.0, iGeom.w > 0.0 ? 2.0 : 0.0);
}
#endif

#ifdef VS_SEG
layout(location = 0) in vec2 aCorner;
layout(location = 1) in vec4 iP;
layout(location = 2) in vec4 iW;
layout(location = 3) in vec4 iCol;
void main() {
  vec2 p0 = iP.xy, p1 = iP.zw, d = p1 - p0;
  float L = length(d);
  vec2 u = L > 1e-6 ? d / L : vec2(1.0, 0.0);
  vec2 n = vec2(-u.y, u.x);
  float hw = iW.x;
  int fl = int(iW.y + 0.5);
  bool rnd = (fl & 4) != 0, fs = (fl & 1) != 0, fe = (fl & 2) != 0;
  bool js = (fl & 8) != 0, je = (fl & 16) != 0;
  float ext = rnd ? hw + 1.0 : 1.0;
  float across = aCorner.y * (hw + 1.0);
  bool st = aCorner.x < 0.0;
  float off = st ? (fs ? -ext : (js ? -across * iW.z : 0.0))
                 : (fe ? ext : (je ? -across * iW.w : 0.0));
  float along = (st ? 0.0 : L) + off;
  vec2 p = (st ? p0 : p1) + (u * off + n * across);
  gl_Position = ToClip(p);
  vCol = iCol;
  vShape = vec4(across, rnd ? -hw : hw, fs ? -along : -1e4, fe ? along - L : -1e4);
  vGrad = vec4(0.0);
  vMode = vec2(1.0, 0.0);
}
#endif

#if defined(FS_MAIN) || defined(FS_DOT) || defined(FS_SEG)
layout(location = 0) in vec4 vCol;
layout(location = 1) in vec4 vShape;
layout(location = 2) in vec4 vGrad;
layout(location = 3) flat in vec2 vMode;
layout(location = 0) out vec4 oColor;
layout(set = 0, binding = 0) uniform sampler2DArray tSpr;
layout(set = 0, binding = 1) uniform sampler2D tGrads;

vec4 gradAt(int row, float t) {
  vec4 T0 = texelFetch(tGrads, ivec2(6, row), 0), T1 = texelFetch(tGrads, ivec2(7, row), 0);
  vec4 c;
  if (t <= T0.x) c = texelFetch(tGrads, ivec2(0, row), 0);
  else if (t >= T1.y) c = texelFetch(tGrads, ivec2(5, row), 0);
  else {
    int k = 0;
    vec2 bounds = T0.xy;
    if (t >= T0.y) { k = 1; bounds = T0.yz; }
    if (t >= T0.z) { k = 2; bounds = T0.zw; }
    if (t >= T0.w) { k = 3; bounds = vec2(T0.w, T1.x); }
    if (t >= T1.x) { k = 4; bounds = T1.xy; }
    float f = (t - bounds.x) / max(bounds.y - bounds.x, 1e-9);
    c = mix(texelFetch(tGrads, ivec2(k, row), 0), texelFetch(tGrads, ivec2(k + 1, row), 0), clamp(f, 0.0, 1.0));
  }
  return vec4(c.rgb * c.a, c.a);
}

void main() {
  float cov = 1.0;
  // The any-ellipse edge distance needs screen derivatives: taken here, in
  // uniform control flow, and used only by that shape.
  float eAny = dot(vShape.xy, vShape.xy) - 1.0;
  vec2 gAny = vec2(dFdx(eAny), dFdy(eAny));
#if defined(FS_DOT)
  const int sh = 2;
#elif defined(FS_SEG)
  const int sh = 1;
#else
  int sh = int(vMode.x + 0.5);
#endif
  if (sh == 1) {
    float d = vShape.x, hw = abs(vShape.y);
    float beyond = max(vShape.z, vShape.w);
    bool cap = vShape.y < 0.0 && beyond > 0.0;      // round cap: a disc about the end point
    float off = cap ? length(vec2(d, beyond)) : abs(d);
    float ends = vShape.y < 0.0 ? 1.0 : clamp(0.5 - vShape.z, 0.0, 1.0) * clamp(0.5 - vShape.w, 0.0, 1.0);
    cov = cap ? clamp(hw + 0.5 - off, 0.0, 1.0) : clamp(min(d + hw, 0.5) - max(d - hw, -0.5), 0.0, 1.0);
    // A line several pixels wide (a big screen) is a beam of light, round across:
    // brightest along its middle and gone at its sides, never a flat ribbon.
    float q = off / (hw + 0.5);
    q = max(0.0, 1.0 - q * q);
    cov = mix(cov, 1.35 * q * sqrt(q), smoothstep(0.9, 2.6, hw)) * ends;
  } else if (sh == 4) {
    cov = clamp(0.5 - eAny / max(length(gAny), 1e-6), 0.0, 1.0);
  } else if (sh == 2) {
    vec2 p = vShape.xy, r = vShape.zw;
    float m = min(r.x, r.y), f = 1.0;
    if (m < 1.0) { f = r.x * r.y / ((r.x / m) * (r.y / m)); r /= m; }
    vec2 q = p / r;
    float e = dot(q, q) - 1.0;
    vec2 g = 2.0 * p / (r * r);
    float dist = e / max(length(g), 1e-6);
    cov = clamp(0.5 - dist, 0.0, 1.0) * f;
  } else if (sh == 3) {
    cov = smoothstep(0.0, vShape.y, vShape.x) * smoothstep(1.0, 1.0 - vShape.y, vShape.x);
  }
  if (cov <= 0.0) discard;
#if defined(FS_SEG)
  oColor = vCol * cov;
#elif defined(FS_DOT)
  vec4 c = vCol;
  if (vMode.y > 0.0)
    c *= 1.0 - clamp(length(vGrad.xy) / max(vGrad.w, 1e-6), 0.0, 1.0);
  oColor = c * cov;
#else
  int pm = int(vMode.y + 0.5);
  int kind = pm - (pm / 8) * 8;
  int row = pm / 8 - 1;
  vec4 c = vCol;
  if (kind == 1 || kind == 2) {
    float t;
    if (kind == 1) t = vGrad.x;
    else t = (length(vGrad.xy) - vGrad.z) / max(vGrad.w - vGrad.z, 1e-6);
    t = clamp(t, 0.0, 1.0);
    c *= (1.0 - t);
  } else if (kind == 5 || kind == 6) {
    float t;
    if (kind == 5) t = vGrad.x;
    else t = (length(vGrad.xy) - vGrad.z) / max(vGrad.w - vGrad.z, 1e-6);
    vec4 gradient = gradAt(row, t);
    if (gradient.a == 0.0) discard;
    c *= gradient;
  } else if (kind == 3) {
    // The sprite array has one level, so level 0 is what any sampling reads.
    c *= textureLod(tSpr, vec3(vGrad.xy, vGrad.z), 0.0);
    c = ceil(c * 255.0 - 0.001) / 255.0;
  } else if (kind == 7) {
    vec4 T = floor(textureLod(tSpr, vec3(vGrad.xy, vGrad.z), 0.0) * 255.0 + 0.05);
    c = floor(T * (floor(vCol.a * 255.0 + 0.5) + 1.0) / 256.0) / 255.0;
  }
  oColor = c * cov;
#endif
}
#endif

#ifdef VS_COMP
void main() {
  int id = gl_VertexIndex;
  vec2 k = vec2((id == 1 || id == 2 || id == 4) ? 1.0 : 0.0,
                (id == 2 || id == 4 || id == 5) ? 1.0 : 0.0);
  gl_Position = vec4(mix(P.uRect.xy, P.uRect.zw, k), 0.0, 1.0);
}
#endif

#ifdef FS_COMP
layout(set = 0, binding = 0) uniform sampler2D tTarget;
layout(location = 0) out vec4 oColor;
float h(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
void main() {
  // The dither and the border fade are keyed to bottom-up window
  // coordinates, as OpenGL's are; the target itself is stored top row first.
  vec2 fc = gl_FragCoord.xy;
  fc.y = P.uFlipHeight - fc.y;
  vec4 c = texelFetch(tTarget, ivec2(gl_FragCoord.xy) - P.uOff, 0);
  if (P.uKey == 1) c.a = max(c.r, max(c.g, c.b));
  float d = min(min(fc.x - P.uWin.x, P.uWin.x + P.uWin.z - fc.x), min(fc.y - P.uWin.y, P.uWin.y + P.uWin.w - fc.y));
  c *= smoothstep(0.0, P.uEdge, d);
  if (c.a <= 0.0) discard;
  float n = h(fc) + h(fc + vec2(17.31, 5.77)) - 1.0;
  c.rgb = max(c.rgb + n / 255.0, 0.0);
  oColor = c;
}
#endif
