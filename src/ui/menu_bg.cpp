// ui/menu_bg.cpp  —  see menu_bg.hpp.
//
// A faithful port of the design page menu_bg_2x.html. Every constant,
// colour and formula below is that file's; where the browser's canvas does
// something implicitly (rounding a colour to 8 bits, the order arguments are
// evaluated in, how a radial gradient is solved) it is spelled out here so the
// result matches what the canvas draws, not merely resembles it.
//
// The design picks its layout with Math.random(), so each page load differed.
// Here the generator is seeded (mulberry32), and the layout is generated with
// the design's own calls in the design's own order: the same seed in the
// seeded reference copy of the page draws the same cracks and embers.

#include "ui/menu_bg.hpp"
#include "ui/settings_overlay.hpp"

#include "imgui.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include "graphics.hpp"
#ifdef _WIN32
#include "../native/backdrop_d3d11.hpp"
#include "../native/backdrop_vulkan.hpp"
#include "native_gpu.hpp"
#endif

#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <string>
#include <vector>

namespace kaidan { namespace engine { void DebugLog(const char* fmt, ...); } }

namespace kaidan::menu_bg {

namespace {

// ── OpenGL entry points past 1.1 (Windows' gl.h stops there) ─────────────────
#ifndef APIENTRY
#define APIENTRY
#endif
typedef char      KGLchar;
typedef ptrdiff_t KGLsizeiptr;
enum : GLenum {
    KGL_FRAGMENT_SHADER = 0x8B30, KGL_VERTEX_SHADER = 0x8B31,
    KGL_COMPILE_STATUS  = 0x8B81, KGL_LINK_STATUS   = 0x8B82,
    KGL_ELEMENT_ARRAY_BUFFER = 0x8893,
    KGL_ARRAY_BUFFER    = 0x8892, KGL_STATIC_DRAW   = 0x88E4,
    KGL_TEXTURE0        = 0x84C0, KGL_R8            = 0x8229, KGL_RED = 0x1903,
    KGL_FUNC_ADD        = 0x8006, KGL_CLAMP_TO_EDGE = 0x812F,
    KGL_FRAMEBUFFER     = 0x8D40, KGL_COLOR_ATTACHMENT0 = 0x8CE0,
    KGL_FRAMEBUFFER_COMPLETE = 0x8CD5, KGL_FRAMEBUFFER_BINDING = 0x8CA6,
};
typedef GLuint (APIENTRY* PFN_CreateShader)(GLenum);
typedef void   (APIENTRY* PFN_ShaderSource)(GLuint, GLsizei, const KGLchar* const*, const GLint*);
typedef void   (APIENTRY* PFN_CompileShader)(GLuint);
typedef void   (APIENTRY* PFN_GetShaderiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY* PFN_GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, KGLchar*);
typedef void   (APIENTRY* PFN_DeleteShader)(GLuint);
typedef GLuint (APIENTRY* PFN_CreateProgram)(void);
typedef void   (APIENTRY* PFN_AttachShader)(GLuint, GLuint);
typedef void   (APIENTRY* PFN_LinkProgram)(GLuint);
typedef void   (APIENTRY* PFN_GetProgramiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY* PFN_GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, KGLchar*);
typedef void   (APIENTRY* PFN_DeleteProgram)(GLuint);
typedef void   (APIENTRY* PFN_UseProgram)(GLuint);
typedef GLint  (APIENTRY* PFN_GetUniformLocation)(GLuint, const KGLchar*);
typedef void   (APIENTRY* PFN_Uniform1i)(GLint, GLint);
typedef void   (APIENTRY* PFN_Uniform1f)(GLint, GLfloat);
typedef void   (APIENTRY* PFN_Uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void   (APIENTRY* PFN_GenVertexArrays)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_BindVertexArray)(GLuint);
typedef void   (APIENTRY* PFN_DeleteVertexArrays)(GLsizei, const GLuint*);
typedef void   (APIENTRY* PFN_GenBuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_BindBuffer)(GLenum, GLuint);
typedef void   (APIENTRY* PFN_BufferData)(GLenum, KGLsizeiptr, const void*, GLenum);
typedef void   (APIENTRY* PFN_DeleteBuffers)(GLsizei, const GLuint*);
typedef void   (APIENTRY* PFN_VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
typedef void   (APIENTRY* PFN_VertexAttribIPointer)(GLuint, GLint, GLenum, GLsizei, const void*);
typedef void   (APIENTRY* PFN_EnableVertexAttribArray)(GLuint);
typedef void   (APIENTRY* PFN_ActiveTexture)(GLenum);
typedef void   (APIENTRY* PFN_BindSampler)(GLuint, GLuint);
typedef void   (APIENTRY* PFN_BlendEquation)(GLenum);
typedef void   (APIENTRY* PFN_GenFramebuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_BindFramebuffer)(GLenum, GLuint);
typedef void   (APIENTRY* PFN_FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (APIENTRY* PFN_CheckFramebufferStatus)(GLenum);
typedef void   (APIENTRY* PFN_DeleteFramebuffers)(GLsizei, const GLuint*);

PFN_CreateShader            p_CreateShader;
PFN_ShaderSource            p_ShaderSource;
PFN_CompileShader           p_CompileShader;
PFN_GetShaderiv             p_GetShaderiv;
PFN_GetShaderInfoLog        p_GetShaderInfoLog;
PFN_DeleteShader            p_DeleteShader;
PFN_CreateProgram           p_CreateProgram;
PFN_AttachShader            p_AttachShader;
PFN_LinkProgram             p_LinkProgram;
PFN_GetProgramiv            p_GetProgramiv;
PFN_GetProgramInfoLog       p_GetProgramInfoLog;
PFN_DeleteProgram           p_DeleteProgram;
PFN_UseProgram              p_UseProgram;
PFN_GetUniformLocation      p_GetUniformLocation;
PFN_Uniform1i               p_Uniform1i;
PFN_Uniform1f               p_Uniform1f;
PFN_Uniform4f               p_Uniform4f;
PFN_GenVertexArrays         p_GenVertexArrays;
PFN_BindVertexArray         p_BindVertexArray;
PFN_DeleteVertexArrays      p_DeleteVertexArrays;
PFN_GenBuffers              p_GenBuffers;
PFN_BindBuffer              p_BindBuffer;
PFN_BufferData              p_BufferData;
PFN_DeleteBuffers           p_DeleteBuffers;
PFN_VertexAttribPointer     p_VertexAttribPointer;
PFN_VertexAttribIPointer    p_VertexAttribIPointer;
PFN_EnableVertexAttribArray p_EnableVertexAttribArray;
PFN_ActiveTexture           p_ActiveTexture;
PFN_BindSampler             p_BindSampler;
PFN_BlendEquation           p_BlendEquation;
PFN_GenFramebuffers         p_GenFramebuffers;
PFN_BindFramebuffer         p_BindFramebuffer;
PFN_FramebufferTexture2D    p_FramebufferTexture2D;
PFN_CheckFramebufferStatus  p_CheckFramebufferStatus;
PFN_DeleteFramebuffers      p_DeleteFramebuffers;

using DrawLayers = void (APIENTRY*)(GLenum, GLsizei, GLenum, const void*, GLsizei);
using DrawSprites = void (APIENTRY*)(GLenum, GLint, GLsizei, GLsizei);
using AttribDivisor = void (APIENTRY*)(GLuint, GLuint);
DrawLayers p_DrawElementsInstanced = nullptr;
DrawSprites p_DrawArraysInstanced = nullptr;
AttribDivisor p_VertexAttribDivisor = nullptr;

bool LoadGl() {
    bool ok = true;
    auto get = [&](const char* n) { void* f = gfx::GetProcAddress(n); if (!f) ok = false; return f; };
    p_CreateShader            = (PFN_CreateShader)           get("glCreateShader");
    p_ShaderSource            = (PFN_ShaderSource)           get("glShaderSource");
    p_CompileShader           = (PFN_CompileShader)          get("glCompileShader");
    p_GetShaderiv             = (PFN_GetShaderiv)            get("glGetShaderiv");
    p_GetShaderInfoLog        = (PFN_GetShaderInfoLog)       get("glGetShaderInfoLog");
    p_DeleteShader            = (PFN_DeleteShader)           get("glDeleteShader");
    p_CreateProgram           = (PFN_CreateProgram)          get("glCreateProgram");
    p_AttachShader            = (PFN_AttachShader)           get("glAttachShader");
    p_LinkProgram             = (PFN_LinkProgram)            get("glLinkProgram");
    p_GetProgramiv            = (PFN_GetProgramiv)           get("glGetProgramiv");
    p_GetProgramInfoLog       = (PFN_GetProgramInfoLog)      get("glGetProgramInfoLog");
    p_DeleteProgram           = (PFN_DeleteProgram)          get("glDeleteProgram");
    p_UseProgram              = (PFN_UseProgram)             get("glUseProgram");
    p_GetUniformLocation      = (PFN_GetUniformLocation)     get("glGetUniformLocation");
    p_Uniform1i               = (PFN_Uniform1i)              get("glUniform1i");
    p_Uniform1f               = (PFN_Uniform1f)              get("glUniform1f");
    p_Uniform4f               = (PFN_Uniform4f)              get("glUniform4f");
    p_GenVertexArrays         = (PFN_GenVertexArrays)        get("glGenVertexArrays");
    p_BindVertexArray         = (PFN_BindVertexArray)        get("glBindVertexArray");
    p_DeleteVertexArrays      = (PFN_DeleteVertexArrays)     get("glDeleteVertexArrays");
    p_GenBuffers              = (PFN_GenBuffers)             get("glGenBuffers");
    p_BindBuffer              = (PFN_BindBuffer)             get("glBindBuffer");
    p_BufferData              = (PFN_BufferData)             get("glBufferData");
    p_DeleteBuffers           = (PFN_DeleteBuffers)          get("glDeleteBuffers");
    p_VertexAttribPointer     = (PFN_VertexAttribPointer)    get("glVertexAttribPointer");
    p_VertexAttribIPointer    = (PFN_VertexAttribIPointer)   get("glVertexAttribIPointer");
    p_EnableVertexAttribArray = (PFN_EnableVertexAttribArray)get("glEnableVertexAttribArray");
    p_DrawElementsInstanced   = reinterpret_cast<DrawLayers>(get("glDrawElementsInstanced"));
    p_DrawArraysInstanced     = reinterpret_cast<DrawSprites>(get("glDrawArraysInstanced"));
    p_VertexAttribDivisor     = reinterpret_cast<AttribDivisor>(get("glVertexAttribDivisor"));
    p_ActiveTexture           = (PFN_ActiveTexture)          get("glActiveTexture");
    p_BindSampler             = (PFN_BindSampler)            gfx::GetProcAddress("glBindSampler");   // optional
    p_BlendEquation           = (PFN_BlendEquation)          get("glBlendEquation");
    p_GenFramebuffers         = (PFN_GenFramebuffers)        get("glGenFramebuffers");
    p_BindFramebuffer         = (PFN_BindFramebuffer)        get("glBindFramebuffer");
    p_FramebufferTexture2D    = (PFN_FramebufferTexture2D)   get("glFramebufferTexture2D");
    p_CheckFramebufferStatus  = (PFN_CheckFramebufferStatus) get("glCheckFramebufferStatus");
    p_DeleteFramebuffers      = (PFN_DeleteFramebuffers)     get("glDeleteFramebuffers");
    return ok;
}

// ── The design's constants (menu_bg_2x.html) ─────────────────────────────────
constexpr double kW = 3840.0, kH = 2160.0;
constexpr double kLoopSec = 16.0;
constexpr int    kAR = 0xe2, kAG = 0x3a, kAB = 0x30;   // ACCENT '#e23a30'
// The layout. Any seed gives a layout in the design's style; this one is the
// game's. (KAIDAN_DEV_BG_SEED previews others.)
constexpr uint32_t kSeed = 1;

// mulberry32, bit for bit the generator the seeded reference page uses in
// place of Math.random(). JS's Math.imul and >>> are 32-bit unsigned
// arithmetic, which uint32_t is.
struct Rng {
    uint32_t s;
    double next() {
        s += 0x6D2B79F5u;
        uint32_t t = s;
        t = (t ^ (t >> 15)) * (t | 1u);
        t ^= t + (t ^ (t >> 7)) * (t | 61u);
        return (double)(t ^ (t >> 14)) / 4294967296.0;
    }
    double rnd(double a, double b) { return a + next() * (b - a); }
    int    irnd(int a, int b)      { return a + (int)(next() * (double)(b - a + 1)); }
};

struct Crack {
    std::vector<std::array<double, 2>> pts;
    int n = 1, m = 2;
    double phase = 0, flick = 0, base = 0;
};
struct Ember {
    double x, y; int cycles; double offset, rise, ampA; int skA; double phA, ampB;
    int skB; double phB, fi, fs, size, bright;
};

struct Layout {
    uint8_t noise[128 * 128];
    std::vector<Crack> cracks;
    std::vector<Ember> embers;
};

// The design's generation, call for call. JavaScript evaluates arguments and
// object-literal fields left to right and C++ does not promise any order, so
// every value is taken into a local first, in the page's order.
void Generate(uint32_t seed, Layout& L) {
    Rng R{seed};
    // bg: the 128x128 noise tile. Uint8ClampedArray rounds to nearest, ties
    // to even, which is what nearbyint does in the default rounding mode.
    for (int i = 0; i < 128 * 128; ++i) {
        const double v = 128.0 + (R.next() * 2.0 - 1.0) * 80.0;
        double r = std::nearbyint(v);
        if (r < 0) r = 0;
        if (r > 255) r = 255;
        L.noise[i] = (uint8_t)r;
    }
    // cracks
    std::vector<std::array<double, 2>> emitters;
    struct Builder {
        Rng& R; Layout& L; std::vector<std::array<double, 2>>& emitters;
        void build(double x0, double y0, double ang, double len, int depth) {
            Crack c;
            c.pts.push_back({x0, y0});
            double x = x0, y = y0, a = ang;
            const int steps = 7 + depth * 3;
            const double seg = len / steps;
            for (int i = 0; i < steps; ++i) {
                a += R.rnd(-0.55, 0.55);
                x += std::cos(a) * seg;
                y += std::sin(a) * seg;
                c.pts.push_back({x, y});
                if (depth > 0 && R.next() < 0.30) {
                    const double na = a + R.rnd(-1.4, 1.4);
                    build(x, y, na, len * 0.46, depth - 1);
                }
            }
            c.n     = R.irnd(1, 3);
            c.m     = R.irnd(2, 4);
            c.phase = R.next() * 6.28;
            c.flick = R.next() * 6.28;
            c.base  = R.rnd(0.18, 0.37);
            for (size_t i = 1; i < c.pts.size(); i += 2) emitters.push_back(c.pts[i]);
            L.cracks.push_back(std::move(c));
        }
    } B{R, L, emitters};
    const double target = std::max(12.0, std::round(kW * kH / (82000.0 * 4.0)));
    const int cols = (int)std::max(2.0, std::round(std::sqrt(target * (kW / kH))));
    const int rows = (int)std::max(2.0, std::round(target / cols));
    const double cw = kW / cols, ch = kH / rows;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            const double sx  = (c + 0.5) * cw + R.rnd(-cw * 0.42, cw * 0.42);
            const double sy  = (r + 0.5) * ch + R.rnd(-ch * 0.42, ch * 0.42);
            const double ang = R.rnd(0, 6.28);
            const double len = R.rnd(160, 330);
            B.build(sx, sy, ang, len, 2);
        }
    // embers
    for (int i = 0; i < 260; ++i) {
        const auto& em = emitters[(size_t)(R.next() * (double)emitters.size())];
        Ember e;
        e.cycles = R.next() < 0.7 ? 1 : 2;
        e.x      = em[0] + R.rnd(-6, 6);
        e.y      = em[1] + R.rnd(-4, 8);
        e.offset = R.next();
        e.rise   = R.rnd(240, 520);
        e.ampA   = R.rnd(10, 32);
        e.skA    = e.cycles * (R.next() < 0.5 ? 1 : 2);
        e.phA    = R.rnd(0, 6.28);
        e.ampB   = R.rnd(4, 14);
        e.skB    = e.cycles;
        e.phB    = R.rnd(0, 6.28);
        e.fi     = R.rnd(0.10, 0.22);
        e.fs     = R.rnd(0.55, 0.80);
        e.size   = R.rnd(1.6, 3.8);
        e.bright = R.rnd(0.45, 0.95);
        L.embers.push_back(e);
    }
}

// ── Shaders ──────────────────────────────────────────────────────────────────
// Positions are in the design's 3840x2160 space and mapped onto the target
// rectangle the way the page's CSS stretches its canvas over the window.
const char* kVsBg = R"(#version 330 core
layout(location=0) in vec2 aD;
uniform vec4 uRect; uniform vec4 uDisplay;
out vec2 vD;
void main(){
  vD = aD;
  vec2 px = uRect.xy + aD / vec2(3840.0, 2160.0) * (uRect.zw - uRect.xy);
  vec2 n = px / uDisplay.xy * 2.0 - 1.0;
  gl_Position = vec4(n.x, uDisplay.z * n.y, 0.0, 1.0);
})";

// The backdrop canvas, per pixel: gradient 1 (a two-circle radial gradient,
// solved as the canvas spec defines it); gradient 2 drawn over it
// (source-over); the noise tile laid over that with globalCompositeOperation
// 'overlay' at globalAlpha 0.035 (9/255 once the canvas stores it). No stage
// rounds; the result is dithered once on the way out (see the shader).
const char* kFsBg = R"(#version 330 core
in vec2 vD;
uniform sampler2D uNoise;
uniform vec4 uDisplay;
out vec4 o;
// The backdrop quad never samples outside the 3840 x 2160 design.
// Its farthest corner lies inside circle 1 at t=0.72 and inside
// circle 2 at t=0.85. Neither outer gradient segment can contribute.
vec3 g1(float t){
  vec3 c0 = vec3(21.0,13.0,14.0)/255.0, c1 = vec3(17.0,11.0,12.0)/255.0;
  vec3 c2 = vec3(12.0, 7.0, 8.0)/255.0;
  t = max(t, 0.0);
  if (t < 0.40) return mix(c0, c1, t / 0.40);
  return mix(c1, c2, (t - 0.40) / 0.32);
}
vec4 g2(float t){
  vec4 s0 = vec4(100.0,14.0,20.0,0.0), s1 = vec4(70.0,9.0,14.0,0.14);
  s0.rgb /= 255.0; s1.rgb /= 255.0;
  return mix(s0, s1, max(t, 0.0) / 0.85);
}
void main(){
  // Work in units of 1000 design px: the gradient's quadratic stays well
  // inside float precision.
  vec2 p = vD / 1000.0;
  vec2 c0 = vec2(1.920, 2.160 * 0.46); float r0 = 2.160 * 0.14;
  vec2 c1 = vec2(1.920, 1.080);        float r1 = 3.840 * 0.95;
  vec2 cd = c1 - c0; float dr = r1 - r0; vec2 pd = p - c0;
  float A = dot(cd, cd) - dr * dr;
  float B = dot(pd, cd) + r0 * dr;
  float C = dot(pd, pd) - r0 * r0;
  float s = sqrt(max(B * B - A * C, 0.0));
  float w = (B - s) / A;                       // the larger root (A < 0)
  // dr > length(cd), hence the expanding circle reaches every point
  // on the larger root with nonnegative radius.
  vec3 c = g1(w);
  float d2 = length(p - vec2(1.920, 1.080));
  vec4 s2 = g2((d2 - 2.160 * 0.38) / (3.840 * 0.70 - 2.160 * 0.38));
  c = c * (1.0 - s2.a) + s2.rgb * s2.a;
  float n = texture(uNoise, vD / 128.0).r;
  // Both palettes are below 0.5 in every channel, so overlay always
  // takes its multiply branch, including at the gradient boundaries.
  vec3 ov = 2.0 * c * n;
  float ga = 9.0 / 255.0;
  c = c * (1.0 - ga) + ov * ga;
  // The browser DITHERS its gradients (its 4K pixels alternate 20,21,20,21
  // across a flat stretch), so the page's backdrop has no visible steps. A
  // hard round to 8 bits here drew rings where the gradient crosses a level.
  // So the gradients stay unrounded and the result is dithered once, by half
  // a level, as it goes into the 8-bit screen: the same smooth average.
  vec2 fc = gl_FragCoord.xy;
  if (uDisplay.z > 0.0) fc.y = uDisplay.w - fc.y;
  float dz = fract(52.9829189 * fract(dot(fc, vec2(0.06711056, 0.00583715))));
  c += (dz - 0.5) / 255.0;
  o = vec4(c, 1.0);
})";

// The cracks. Each vertex sits on the crack's centre line and is pushed out
// by (half width + one screen pixel of antialiasing) along a mitre or cap
// direction; aLocal carries the matching offset from the centre line, so the
// fragment knows its distance from it. Joins are mitred (non-overlapping) and
// the ends are round caps, so like a canvas stroke each path covers a pixel
// once. The alpha is the page's: base * pulse * flick * layer factor, printed
// with toFixed(3), stored by the canvas in 8 bits.
const char* kVsCrack = R"(#version 330 core
layout(location=0) in vec2 aCenter;
layout(location=1) in vec2 aOff;
// Local xy, n, m: signed bytes read as INTEGERS. As unnormalized floats they
// were a vertex format Direct3D 11 does not have, which ANGLE had to convert;
// integer bytes are native everywhere and float() of them is exact.
layout(location=2) in ivec4 aLocalI;
layout(location=4) in vec3 aAnim;     // phase, flick, base
uniform vec4 uRect; uniform vec4 uDisplay; uniform float uGp; uniform float uMargin;
out vec2 vLocal; out float vHw; out vec3 vCol;
void main(){
  vec4 aLocal = vec4(aLocalI);
  int L = gl_InstanceID;
  float hw = L == 0 ? 6.0 : (L == 1 ? 2.4 : 1.0);
  vec3 col = L == 0 ? vec3(226.0, 12.0, 10.0) : (L == 1 ? vec3(226.0, 46.0, 36.0) : vec3(255.0, 104.0, 83.0));
  float k  = L == 0 ? 0.09 : (L == 1 ? 0.24 : 0.5);
  float w = hw + uMargin;
  vec2 d = aCenter + aOff * w;
  vLocal = aLocal.xy * w;
  vHw = hw;
  const float TAU = 6.283185307179586;
  float pulse = 0.60 + 0.40 * sin(TAU * aLocal.z * uGp + aAnim.x);
  float flick = 0.85 + 0.15 * sin(TAU * aLocal.w * uGp + aAnim.y);
  float a = aAnim.z * pulse * flick;
  float al = floor(a * k * 1000.0 + 0.5) / 1000.0;
  float a8 = floor(al * 255.0 + 0.5);
  // Every vertex of this stroke layer has the same quantized alpha.
  // A zero layer would discard every fragment, so clip it before rasterization.
  if (a8 == 0.0) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
  // The canvas premultiplies the stroke colour into whole 8-bit levels before
  // anything else (so a faint enough channel is 0, and others round up or
  // down): this is that colour, in levels.
  vCol = floor(col * a8 / 255.0 + 0.5);
  vec2 px = uRect.xy + d / vec2(3840.0, 2160.0) * (uRect.zw - uRect.xy);
  vec2 n = px / uDisplay.xy * 2.0 - 1.0;
  gl_Position = vec4(n.x, uDisplay.z * n.y, 0.0, 1.0);
})";

// Coverage of a one-pixel box by the stroke, from the distance to the centre
// line: the exact 1-D overlap, which is what lets a stroke thinner than a
// pixel come out at the right brightness instead of too bright or broken up.
const char* kFsCrack = R"(#version 330 core
in vec2 vLocal; in float vHw; in vec3 vCol;
uniform float uScale; uniform float uBias;
out vec4 o;
void main(){
  // The page draws this stroke on a 4K canvas, one whole level at a time per
  // 4K pixel, and the browser then shrinks that canvas to the window. So:
  // across this screen pixel's footprint (1/uScale 4K pixels wide), take the
  // 4K pixels the stroke covers, give each its coverage in 8 bits and its
  // colour in whole levels, and average them, as the shrink does.
  float d4 = length(vLocal);              // distance from the centre line, 4K px
  float fp = 1.0 / uScale;                // footprint width, 4K px
  // All six taps lie within +/- 5/12 of the footprint. On the
  // fully covered interior each tap contributes the same integer RGB.
  float reach = (5.0 / 12.0) * fp + 0.501;
  if (d4 > vHw + reach) discard;
  if (d4 + reach < vHw) {
    o = vec4(floor(vCol.rgb + 0.5) / 255.0 + uBias, 1.0);
    return;
  }
  vec3 acc = vec3(0.0);
  for (int k = 0; k < 6; ++k) {
    float dd = abs(d4 + ((float(k) + 0.5) / 6.0 - 0.5) * fp);
    float cov = clamp(min(dd + 0.5, vHw) - max(dd - 0.5, -vHw), 0.0, 1.0);
    float c8 = floor(cov * 255.0 + 0.5);
    acc += floor(vCol.rgb * c8 / 255.0 + 0.5);
  }
  acc /= 6.0;
  if (max(acc.r, max(acc.g, acc.b)) <= 0.0) discard;
  o = vec4(acc / 255.0 + uBias, 1.0);
})";

// The embers: the page's per-ember motion, evaluated per vertex.
const char* kVsEmber = R"(#version 330 core
layout(location=0) in vec2 aCorner;
layout(location=1) in vec4 aP0;   // x, y, cycles, offset
layout(location=2) in vec4 aP1;   // rise, ampA, skA, phA
layout(location=3) in vec4 aP2;   // ampB, skB, phB, fi
layout(location=4) in vec4 aP3;   // fs, size, bright, -
uniform vec4 uRect; uniform vec4 uDisplay; uniform float uGp;
out vec2 vUv; out float vA;
void main(){
  const float TAU = 6.283185307179586;
  float u = mod(aP0.z * uGp + aP0.w, 1.0);
  float fi = aP2.w, fs = aP3.x;
  float a = u < fi ? u / fi : (u > fs ? max(0.0, (1.0 - u) / (1.0 - fs)) : 1.0);
  a *= aP3.z;
  vA = a;
  vUv = aCorner + 0.5;
  if (a <= 0.003) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
  float px = aP0.x + sin(TAU * aP1.z * uGp + aP1.w) * aP1.y + sin(TAU * aP2.y * uGp + aP2.z) * aP2.x;
  float py = aP0.y - u * aP1.x;
  float d = aP3.y * (1.0 - 0.3 * u) * 12.0;
  vec2 dpos = vec2(px, py) + aCorner * d;
  vec2 s = uRect.xy + dpos / vec2(3840.0, 2160.0) * (uRect.zw - uRect.xy);
  vec2 n = s / uDisplay.xy * 2.0 - 1.0;
  gl_Position = vec4(n.x, uDisplay.z * n.y, 0.0, 1.0);
})";

// The sprite is stored premultiplied, as the canvas keeps it, and drawn with
// 'lighter' (add) at globalAlpha a.
const char* kFsEmber = R"(#version 330 core
in vec2 vUv; in float vA;
uniform sampler2D uSprite; uniform float uBias;
out vec4 o;
void main(){
  vec4 c = texture(uSprite, vUv) * vA;
  if (c.a <= 0.0) discard;
  o = vec4(c.rgb + uBias, c.a);
})";

// ── GPU state ────────────────────────────────────────────────────────────────
struct Gpu {
    bool tried = false, ok = false;
    GLuint progBg = 0, progCrack = 0, progEmber = 0;
    GLuint vaoBg = 0, vboBg = 0, vaoCrack = 0, vboCrack = 0, vaoEmber = 0, vboEmber = 0;
    GLuint crackIndices = 0;
    GLuint texNoise = 0, texSprite = 0;
    GLsizei nCrackIndices = 0, nEmbers = 0;
    GLenum crackIndexType = GL_UNSIGNED_INT;
    GLint bgRect = -1, bgDisplay = -1, bgNoise = -1;
    GLint crRect = -1, crDisplay = -1, crGp = -1, crMargin = -1, crScale = -1, crBias = -1;
    GLint emRect = -1, emDisplay = -1, emGp = -1, emSprite = -1, emBias = -1;
} g;

// What the callback draws this frame (Draw fills it; one background a frame).
struct Frame { float x0, y0, x1, y1, dispW, dispH, gp; } g_frame;

GLuint Compile(GLenum type, const char* src, const char* what) {
    GLuint s = p_CreateShader(type);
    gfx::ShaderSource(p_ShaderSource, s, src);
    p_CompileShader(s);
    GLint ok = 0;
    p_GetShaderiv(s, KGL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0}; GLsizei n = 0;
        p_GetShaderInfoLog(s, (GLsizei)sizeof(log) - 1, &n, log);
        engine::DebugLog("[menubg] %s shader failed: %s\n", what, log);
        p_DeleteShader(s);
        return 0;
    }
    return s;
}

GLuint Link(const char* vs, const char* fs, const char* what) {
    GLuint v = Compile(KGL_VERTEX_SHADER, vs, what), f = Compile(KGL_FRAGMENT_SHADER, fs, what);
    if (!v || !f) { if (v) p_DeleteShader(v); if (f) p_DeleteShader(f); return 0; }
    GLuint p = p_CreateProgram();
    p_AttachShader(p, v); p_AttachShader(p, f);
    p_LinkProgram(p);
    p_DeleteShader(v); p_DeleteShader(f);
    GLint ok = 0;
    p_GetProgramiv(p, KGL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0}; GLsizei n = 0;
        p_GetProgramInfoLog(p, (GLsizei)sizeof(log) - 1, &n, log);
        engine::DebugLog("[menubg] %s program failed: %s\n", what, log);
        p_DeleteProgram(p);
        return 0;
    }
    return p;
}

// Each crack is one mitred strip with a round-cap quad at each end.
// Local coordinates are 0 or +/-1. Cycle counts are 1..4. GL_BYTE
// without normalization recovers the original float values exactly.
struct CrackVert {
    float cx, cy, ox, oy;
    int8_t lx, ly, n, m;
    float phase, flick, base;
};
static_assert(sizeof(CrackVert) == 32);

void BuildCrackMesh(const Layout& L, std::vector<CrackVert>& out, std::vector<GLuint>& indices) {
    // Adjacent segments share both corners of their join. Preserve the
    // original triangle order and winding for additive blending.
    auto quad = [&](GLuint i) {
        indices.insert(indices.end(), {i, i+1, i+2, i+1, i+3, i+2});
    };
    for (const Crack& c : L.cracks) {
        const size_t N = c.pts.size();
        if (N < 2) continue;
        std::vector<double> dx(N - 1), dy(N - 1);
        for (size_t i = 0; i + 1 < N; ++i) {
            double ux = c.pts[i + 1][0] - c.pts[i][0], uy = c.pts[i + 1][1] - c.pts[i][1];
            const double len = std::sqrt(ux * ux + uy * uy);
            if (len > 0) { ux /= len; uy /= len; }
            dx[i] = ux; dy[i] = uy;
        }
        // Mitre offset (unit normal scaled so the strip keeps its width).
        std::vector<double> mx(N), my(N);
        for (size_t i = 0; i < N; ++i) {
            const size_t a = (i == 0) ? 0 : i - 1, b = (i + 1 < N) ? i : N - 2;
            const double n0x = -dy[a], n0y = dx[a], n1x = -dy[b], n1y = dx[b];
            double sx = n0x + n1x, sy = n0y + n1y;
            const double sl = std::sqrt(sx * sx + sy * sy);
            if (sl < 1e-9) { sx = n0x; sy = n0y; } else { sx /= sl; sy /= sl; }
            double k = sx * n0x + sy * n0y;
            if (k < 0.25) k = 0.25;                 // mitre limit; turns here are small
            mx[i] = sx / k; my[i] = sy / k;
        }
        // One centerline serves all three additive stroke layers. The
        // vertex shader selects width and color by instance ID.
        {
            auto V = [&](size_t i, double ox, double oy, double lx, double ly) {
                CrackVert v;
                v.cx = (float)c.pts[i][0]; v.cy = (float)c.pts[i][1];
                v.ox = (float)ox; v.oy = (float)oy; v.lx = (int8_t)lx; v.ly = (int8_t)ly;
                v.n = (int8_t)c.n; v.m = (int8_t)c.m;
                v.phase = (float)c.phase; v.flick = (float)c.flick; v.base = (float)c.base;
                out.push_back(v);
            };
            for (size_t i = 0; i < N; ++i) {
                if (i) quad(static_cast<GLuint>(out.size()) - 2);
                V(i,  mx[i],  my[i], 0,  1);
                V(i, -mx[i], -my[i], 0, -1);
            }
            // Round caps: a square beyond each end, the corners at distance
            // (along, across) from the end point.
            auto cap = [&](size_t i, double ux, double uy, double nx, double ny) {
                quad(static_cast<GLuint>(out.size()));
                V(i,  nx,       ny,      0,  1);
                V(i, -nx,      -ny,      0, -1);
                V(i,  nx + ux,  ny + uy, 1,  1);
                V(i, -nx + ux, -ny + uy, 1, -1);
            };
            cap(0,     -dx[0],     -dy[0],     -dy[0],     dx[0]);
            cap(N - 1,  dx[N - 2],  dy[N - 2], -dy[N - 2], dx[N - 2]);
        }
    }
}

// The sprite: createRadialGradient(64,64,0, 64,64,64) on a 128x128 canvas,
// stops as in the page, sampled at pixel centres, stored premultiplied 8-bit.
void BuildSprite(std::vector<uint8_t>& px) {
    const int s = 128;
    px.assign((size_t)s * s * 4, 0);
    struct Stop { double t, r, g, b, a; };
    const Stop st[4] = { {0.00, 255, 232, 205, 0.90}, {0.22, 255, 150, 95, 0.70},
                         {0.50, 230,  55,  45, 0.35}, {1.00, 200,  30, 30, 0.00} };
    for (int y = 0; y < s; ++y)
        for (int x = 0; x < s; ++x) {
            const double ddx = x + 0.5 - 64.0, ddy = y + 0.5 - 64.0;
            double t = std::sqrt(ddx * ddx + ddy * ddy) / 64.0;
            if (t > 1.0) t = 1.0;
            int k = 0;
            while (k < 2 && t > st[k + 1].t) ++k;
            const double f = (t - st[k].t) / (st[k + 1].t - st[k].t);
            auto L = [&](double a, double b) { return a + (b - a) * f; };
            const double r = L(st[k].r, st[k + 1].r), gg = L(st[k].g, st[k + 1].g),
                         b = L(st[k].b, st[k + 1].b), a = L(st[k].a, st[k + 1].a);
            const double a8 = std::nearbyint(a * 255.0);
            uint8_t* p = &px[((size_t)y * s + x) * 4];
            p[0] = (uint8_t)std::nearbyint(r * a8 / 255.0);
            p[1] = (uint8_t)std::nearbyint(gg * a8 / 255.0);
            p[2] = (uint8_t)std::nearbyint(b * a8 / 255.0);
            p[3] = (uint8_t)a8;
        }
}

// A single strip supplies the four corners (8 floats). Each ember's
// full-precision parameters (16 floats) advance once per instance instead of
// once per vertex.
void BuildEmberData(const Layout& L, std::vector<float>& ev) {
    ev = {-0.5f,-0.5f, 0.5f,-0.5f, -0.5f,0.5f, 0.5f,0.5f};
    ev.reserve(8 + L.embers.size() * 16);
    for (const Ember& e : L.embers) {
        const float v[16] = {
            (float)e.x, (float)e.y, (float)e.cycles, (float)e.offset,
            (float)e.rise, (float)e.ampA, (float)e.skA, (float)e.phA,
            (float)e.ampB, (float)e.skB, (float)e.phB, (float)e.fi,
            (float)e.fs, (float)e.size, (float)e.bright, 0.0f };
        ev.insert(ev.end(), v, v + 16);
    }
}

uint32_t SeedFromEnv() {
    if (const char* s = std::getenv("KAIDAN_DEV_BG_SEED")) return (uint32_t)std::strtoul(s, nullptr, 10);
    return kSeed;
}

bool Setup() {
    g.tried = true;
    if (!LoadGl()) { engine::DebugLog("[menubg] GL entry points missing - using the video\n"); return false; }
    g.progBg    = Link(kVsBg,    kFsBg,    "backdrop");
    g.progCrack = Link(kVsCrack, kFsCrack, "cracks");
    g.progEmber = Link(kVsEmber, kFsEmber, "embers");
    if (!g.progBg || !g.progCrack || !g.progEmber) return false;

    Layout L;
    Generate(SeedFromEnv(), L);

    // Backdrop: one quad over the design rectangle.
    const float quad[12] = { 0, 0, 3840, 0, 0, 2160,  3840, 0, 3840, 2160, 0, 2160 };
    p_GenVertexArrays(1, &g.vaoBg); p_GenBuffers(1, &g.vboBg);
    p_BindVertexArray(g.vaoBg); p_BindBuffer(KGL_ARRAY_BUFFER, g.vboBg);
    p_BufferData(KGL_ARRAY_BUFFER, sizeof(quad), quad, KGL_STATIC_DRAW);
    p_EnableVertexAttribArray(0);
    p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (const void*)0);

    // Cracks.
    std::vector<CrackVert> cv;
    std::vector<GLuint> indices;
    BuildCrackMesh(L, cv, indices);
    g.nCrackIndices = (GLsizei)indices.size();
    p_GenVertexArrays(1, &g.vaoCrack); p_GenBuffers(1, &g.vboCrack);
    p_BindVertexArray(g.vaoCrack); p_BindBuffer(KGL_ARRAY_BUFFER, g.vboCrack);
    p_BufferData(KGL_ARRAY_BUFFER, (KGLsizeiptr)(cv.size() * sizeof(CrackVert)), cv.data(), KGL_STATIC_DRAW);
    p_GenBuffers(1, &g.crackIndices);
    p_BindBuffer(KGL_ELEMENT_ARRAY_BUFFER, g.crackIndices);
    // Keep 0xffff reserved for fixed-index primitive restart on ES.
    if (cv.size() <= 65535) {
        g.crackIndexType = GL_UNSIGNED_SHORT;
        const std::vector<GLushort> compact(indices.begin(), indices.end());
        p_BufferData(KGL_ELEMENT_ARRAY_BUFFER, compact.size() * sizeof(GLushort), compact.data(), KGL_STATIC_DRAW);
    } else {
        p_BufferData(KGL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(GLuint), indices.data(), KGL_STATIC_DRAW);
    }
    const GLsizei cs = (GLsizei)sizeof(CrackVert);
    auto off = [](size_t f) { return (const void*)(f * sizeof(float)); };
    p_EnableVertexAttribArray(0); p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, cs, off(0));
    p_EnableVertexAttribArray(1); p_VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, cs, off(2));
    p_EnableVertexAttribArray(2); p_VertexAttribIPointer(2, 4, GL_BYTE, cs, off(4));
    p_EnableVertexAttribArray(4); p_VertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, cs, off(5));

    std::vector<float> ev;
    BuildEmberData(L, ev);
    const size_t cornerFloats = 8;
    g.nEmbers = (GLsizei)L.embers.size();
    p_GenVertexArrays(1, &g.vaoEmber); p_GenBuffers(1, &g.vboEmber);
    p_BindVertexArray(g.vaoEmber); p_BindBuffer(KGL_ARRAY_BUFFER, g.vboEmber);
    p_BufferData(KGL_ARRAY_BUFFER, (KGLsizeiptr)(ev.size() * sizeof(float)), ev.data(), KGL_STATIC_DRAW);
    p_EnableVertexAttribArray(0);
    p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2*sizeof(float), off(0));
    for (GLuint i = 1; i <= 4; ++i) {
        p_EnableVertexAttribArray(i);
        p_VertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, 16*sizeof(float), off(cornerFloats + (i-1)*4));
        p_VertexAttribDivisor(i, 1);
    }
    p_BindVertexArray(0);
    p_BindBuffer(KGL_ARRAY_BUFFER, 0);

    // Textures: the noise tile (repeats, filtered) and the ember sprite.
    GLint prevTex = 0;
    gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    GLint prevAlign = 4;
    gfx::glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
    gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gfx::glGenTextures(1, &g.texNoise);
    gfx::glBindTexture(GL_TEXTURE_2D, g.texNoise);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    gfx::glTexImage2D(GL_TEXTURE_2D, 0, KGL_R8, 128, 128, 0, KGL_RED, GL_UNSIGNED_BYTE, L.noise);
    std::vector<uint8_t> sp;
    BuildSprite(sp);
    gfx::glGenTextures(1, &g.texSprite);
    gfx::glBindTexture(GL_TEXTURE_2D, g.texSprite);
    // One level, filtered: the embers as they have always been shown (the
    // mip chain this once built was never sampled; see RenderCallback).
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, KGL_CLAMP_TO_EDGE);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, KGL_CLAMP_TO_EDGE);
    gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, sp.data());
    gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
    gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);

    g.bgRect    = p_GetUniformLocation(g.progBg, "uRect");
    g.bgDisplay = p_GetUniformLocation(g.progBg, "uDisplay");
    g.bgNoise   = p_GetUniformLocation(g.progBg, "uNoise");
    g.crRect    = p_GetUniformLocation(g.progCrack, "uRect");
    g.crDisplay = p_GetUniformLocation(g.progCrack, "uDisplay");
    g.crGp      = p_GetUniformLocation(g.progCrack, "uGp");
    g.crMargin  = p_GetUniformLocation(g.progCrack, "uMargin");
    g.crScale   = p_GetUniformLocation(g.progCrack, "uScale");
    g.crBias    = p_GetUniformLocation(g.progCrack, "uBias");
    g.emRect    = p_GetUniformLocation(g.progEmber, "uRect");
    g.emDisplay = p_GetUniformLocation(g.progEmber, "uDisplay");
    g.emGp      = p_GetUniformLocation(g.progEmber, "uGp");
    g.emSprite  = p_GetUniformLocation(g.progEmber, "uSprite");
    g.emBias    = p_GetUniformLocation(g.progEmber, "uBias");

    engine::DebugLog("[menubg] live background ready: %zu cracks, %zu embers, %d crack vertices, %d indices\n",
                     L.cracks.size(), L.embers.size(), (int)cv.size(), (int)g.nCrackIndices);
    return true;
}

// ── Matching the browser's 8-bit arithmetic ──────────────────────────────────
// Light added in tiny amounts is where an 8-bit pipeline gains or loses: each
// stroke or ember adds a fraction of a level to most of the pixels it
// touches. Measured against the page (rendered by Edge, its light summed
// channel by channel), the browser's raster code comes out about half a level
// per touched pixel brighter than an exact sum rounded once — it rounds its
// premultiplied fractions up. Without matching that, the game's embers came
// out 1-5% dimmer than the page and the cracks 4-13% (worst in green and
// blue, the smallest values). So each layer adds the browser's share back:
//   embers  0.50 of a level  -> 1.004 / 1.001 / 1.000 of the page's light
//   cracks  0.35 of a level  (their shader already reproduces the page's
//                             whole-level colours at 4K, which carries most
//                             of the difference itself)
// That holds for a GPU that ROUNDS when it stores a blended pixel, as Aimer's
// does. One that truncates loses another half level per touch, so the card
// is asked once: add 0.6 of a level to a cleared 1x1 target and read it back
// (0 means it truncates).
constexpr float kEmberBias = 0.50f / 255.0f;
constexpr float kCrackBias = 0.35f / 255.0f;
const char* kVsCal = R"(#version 330 core
void main(){
  vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
  gl_Position = vec4(p, 0.0, 1.0);
})";
const char* kFsCal = R"(#version 330 core
uniform float uV; out vec4 o;
void main(){ o = vec4(uV); })";

float g_trunc = 0.0f;   // 0.5/255 on a GPU that truncates, else 0

void Calibrate() {
    g_trunc = 0.0f;
    GLuint prog = Link(kVsCal, kFsCal, "calibration");
    if (!prog) return;
    GLint prevFbo = 0, vp[4] = { 0, 0, 0, 0 };
    GLfloat cc[4] = { 0, 0, 0, 0 };
    gfx::glGetIntegerv(KGL_FRAMEBUFFER_BINDING, &prevFbo);
    gfx::glGetIntegerv(GL_VIEWPORT, vp);
    gfx::glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
    GLint prevTex = 0;
    gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    GLuint tex = 0, fbo = 0;
    gfx::glGenTextures(1, &tex);
    gfx::glBindTexture(GL_TEXTURE_2D, tex);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    p_GenFramebuffers(1, &fbo);
    p_BindFramebuffer(KGL_FRAMEBUFFER, fbo);
    p_FramebufferTexture2D(KGL_FRAMEBUFFER, KGL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (p_CheckFramebufferStatus(KGL_FRAMEBUFFER) == KGL_FRAMEBUFFER_COMPLETE) {
        gfx::glViewport(0, 0, 1, 1);
        gfx::glDisable(GL_SCISSOR_TEST);
        gfx::glClearColor(0, 0, 0, 0);
        gfx::glClear(GL_COLOR_BUFFER_BIT);
        gfx::glEnable(GL_BLEND);
        p_BlendEquation(KGL_FUNC_ADD);
        gfx::glBlendFunc(GL_ONE, GL_ONE);
        p_UseProgram(prog);
        p_Uniform1f(p_GetUniformLocation(prog, "uV"), 0.6f / 255.0f);
        p_BindVertexArray(g.vaoBg);            // any VAO: the shader uses gl_VertexID
        gfx::glDrawArrays(GL_TRIANGLES, 0, 3);
        unsigned char px[4] = { 0, 0, 0, 0 };
        gfx::glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        g_trunc = (px[0] == 0) ? 0.5f / 255.0f : 0.0f;
        engine::DebugLog("[menubg] GPU blending %s (0.6 of a level stored as %d)\n",
                         px[0] == 0 ? "truncates - adding half a level" : "rounds", (int)px[0]);
    }
    p_BindFramebuffer(KGL_FRAMEBUFFER, (GLuint)prevFbo);
    p_DeleteFramebuffers(1, &fbo);
    gfx::glDeleteTextures(1, &tex);
    gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
    gfx::glViewport(vp[0], vp[1], vp[2], vp[3]);
    gfx::glClearColor(cc[0], cc[1], cc[2], cc[3]);
    p_DeleteProgram(prog);
}


#ifdef _WIN32
// Native Direct3D 11: the same layout, geometry and textures, drawn by
// native/backdrop_d3d11.cpp with HLSL ports of the shaders above.
bool SetupNative() {
    Layout L;
    Generate(SeedFromEnv(), L);
    std::vector<CrackVert> cv;
    std::vector<GLuint> indices;
    BuildCrackMesh(L, cv, indices);
    std::vector<float> ev;
    BuildEmberData(L, ev);
    std::vector<uint8_t> sp;
    BuildSprite(sp);
    gpu::backdrop::Data d;
    d.crackVerts = cv.data();
    d.crackVertCount = (unsigned)cv.size();
    d.indices = indices.data();
    d.indexCount = (unsigned)indices.size();
    d.embers = ev.data();
    d.emberCount = (unsigned)L.embers.size();
    d.noise = L.noise;
    d.sprite = sp.data();
    const bool vk = gpu::Vulkan();
    if (!(vk ? gpu::backdrop_vk::Setup(d) : gpu::backdrop::Setup(d))) return false;
    const int level = vk ? gpu::backdrop_vk::CalibrateLevel() : gpu::backdrop::CalibrateLevel();
    g_trunc = (level == 0) ? 0.5f / 255.0f : 0.0f;
    engine::DebugLog("[menubg] GPU blending %s (0.6 of a level stored as %d)\n",
                     level == 0 ? "truncates - adding half a level" : "rounds", level);
    engine::DebugLog("[menubg] live background ready (%s): %zu cracks, %zu embers, %d crack vertices, %d indices\n",
                     vk ? "Vulkan" : "Direct3D 11", L.cracks.size(), L.embers.size(), (int)cv.size(), (int)indices.size());
    return true;
}
#endif

// Runs inside ImGui's renderer, in draw order. ImGui's own state is put back
// by the ImDrawCallback_ResetRenderState that Draw queues right after this.
void RenderCallback(const ImDrawList*, const ImDrawCmd*) {
#ifdef _WIN32
    if (gfx::Native()) {
        if (!g.tried) { g.tried = true; g.ok = SetupNative(); }
        if (!g.ok) return;
        static const char* parts = std::getenv("KAIDAN_DEV_BG_PARTS");
        const Frame& f = g_frame;
        const gpu::backdrop::Frame nf{f.x0, f.y0, f.x1, f.y1, f.dispW, f.dispH, f.gp,
                                      kCrackBias + g_trunc, kEmberBias + g_trunc,
                                      !parts || std::strcmp(parts, "cracks") == 0,
                                      !parts || std::strcmp(parts, "embers") == 0};
        if (gpu::Vulkan()) gpu::backdrop_vk::Render(nf);
        else gpu::backdrop::Render(nf);
        return;
    }
#endif
    if (!g.tried) { g.ok = Setup(); if (g.ok) Calibrate(); }
    if (!g.ok) return;
    const Frame& f = g_frame;
    GLint vp[4] = { 0, 0, 0, 0 };
    gfx::glGetIntegerv(GL_VIEWPORT, vp);                 // ImGui sets it to the framebuffer
    const float fbw = (float)vp[2], fbh = (float)vp[3];
    if (fbw <= 0 || fbh <= 0 || f.dispW <= 0 || f.dispH <= 0) return;
    // Screen pixels per design pixel, and one screen pixel in design pixels.
    const float sx = (f.x1 - f.x0) * (fbw / f.dispW) / 3840.0f;
    const float sy = (f.y1 - f.y0) * (fbh / f.dispH) / 2160.0f;
    const float scale = std::sqrt(sx * sy);
    if (scale <= 0) return;

    p_ActiveTexture(KGL_TEXTURE0);
    // ImGui binds its own sampler object to unit 0 (linear, clamped), and a
    // sampler object outranks a texture's own settings: the grain tile
    // stopped repeating past the top-left corner, where the design page tiles
    // it over the whole screen. Unbind it so the textures' own settings hold
    // (ImGui's reset callback, queued right after this one, binds it again).
    if (p_BindSampler) p_BindSampler(0, 0);
    // ImGui does not set a scissor for a callback: whatever the previous
    // command clipped to would still apply. The background covers its whole
    // rectangle, so no scissor (ImGui's reset turns it back on after).
    gfx::glDisable(GL_SCISSOR_TEST);
    // Backdrop: replaces what is under it, as the page's source-over of an
    // opaque canvas does.
    gfx::glDisable(GL_BLEND);
    const float ySign = gfx::TopDownSurface() ? 1.0f : -1.0f;
    p_UseProgram(g.progBg);
    p_Uniform4f(g.bgRect, f.x0, f.y0, f.x1, f.y1);
    p_Uniform4f(g.bgDisplay, f.dispW, f.dispH, ySign, fbh);
    p_Uniform1i(g.bgNoise, 0);
    gfx::glBindTexture(GL_TEXTURE_2D, g.texNoise);
    p_BindVertexArray(g.vaoBg);
    gfx::glDrawArrays(GL_TRIANGLES, 0, 6);

    // Cracks and embers: 'lighter', i.e. added on, premultiplied.
    gfx::glEnable(GL_BLEND);
    p_BlendEquation(KGL_FUNC_ADD);
    gfx::glBlendFunc(GL_ONE, GL_ONE);
    // KAIDAN_DEV_BG_PARTS=cracks|embers: one layer only (dev comparisons).
    static const char* s_parts = std::getenv("KAIDAN_DEV_BG_PARTS");
    const bool want_cracks = !s_parts || std::strcmp(s_parts, "cracks") == 0;
    const bool want_embers = !s_parts || std::strcmp(s_parts, "embers") == 0;
    if (want_cracks) {
    p_UseProgram(g.progCrack);
    p_Uniform4f(g.crRect, f.x0, f.y0, f.x1, f.y1);
    p_Uniform4f(g.crDisplay, f.dispW, f.dispH, ySign, fbh);
    p_Uniform1f(g.crGp, f.gp);
    p_Uniform1f(g.crMargin, 1.0f / scale);
    p_Uniform1f(g.crScale, scale);
    p_Uniform1f(g.crBias, kCrackBias + g_trunc);
    p_BindVertexArray(g.vaoCrack);
    p_DrawElementsInstanced(GL_TRIANGLES, g.nCrackIndices, g.crackIndexType, nullptr, 3);
    }

    if (want_embers) {
    p_UseProgram(g.progEmber);
    p_Uniform4f(g.emRect, f.x0, f.y0, f.x1, f.y1);
    p_Uniform4f(g.emDisplay, f.dispW, f.dispH, ySign, fbh);
    p_Uniform1f(g.emGp, f.gp);
    p_Uniform1i(g.emSprite, 0);
    p_Uniform1f(g.emBias, kEmberBias + g_trunc);
    gfx::glBindTexture(GL_TEXTURE_2D, g.texSprite);
    p_BindVertexArray(g.vaoEmber);
    p_DrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, g.nEmbers);
    }
    p_BindVertexArray(0);
}

} // namespace

bool IsLive(std::string_view video_path) {
    // Only the basename prefix matters. Avoid allocating a filesystem
    // path and converting its encoding on every menu and duel frame.
    const auto slash = video_path.find_last_of("/\\");
    if (slash != std::string_view::npos) video_path.remove_prefix(slash + 1);
    const auto dot = video_path.find('.');
    if (dot != std::string_view::npos) video_path = video_path.substr(0, dot);
    constexpr std::string_view name = kLiveName;
    if (video_path.size() != name.size()) return false;
    for (size_t i = 0; i < name.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(video_path[i])) != name[i]) return false;
    return true;
}

bool Available() { return !g.tried || g.ok; }

bool ReplacesClear(const ImDrawData* data, int width, int height) {
    if (!g.ok || !data || !data->Valid || data->TotalVtxCount == 0 ||
        width <= 0 || height <= 0 ||
        int(data->DisplaySize.x * data->FramebufferScale.x) != width ||
        int(data->DisplaySize.y * data->FramebufferScale.y) != height) return false;
    const auto& f = g_frame;
    if (f.dispW <= 0 || f.dispH <= 0 || f.x0 != 0 || f.y0 != 0 ||
        f.x1 != f.dispW || f.y1 != f.dispH) return false;
    // RenderCallback sets its own viewport-relative mapping and disables
    // blending for the entire first pass. Earlier draws may need a clear.
    for (const auto* list : data->CmdLists)
        for (const auto& cmd : list->CmdBuffer)
            if (cmd.UserCallback || cmd.ElemCount)
                return cmd.UserCallback == RenderCallback;
    return false;
}

bool CoversWindow() {
    if (!g.ok || settings::GetBackgroundMode() == settings::BackgroundMode::Image) return false;
    const char* path = settings::BackgroundPath();
    return path && IsLive(path);
}

void Draw(ImDrawList* dl, const ImVec2& p0, const ImVec2& p1) {
    if (!Available() || !dl) return;
    // Where the loop is: the page's (performance.now()/1000 % 16) / 16.
    // KAIDAN_DEV_BG_GP freezes it (dev screenshots compared against the page).
    double gp;
    static const char* s_dev_gp = std::getenv("KAIDAN_DEV_BG_GP");
    if (s_dev_gp) gp = std::atof(s_dev_gp);
    else          gp = std::fmod((double)SDL_GetTicks64() / 1000.0, kLoopSec) / kLoopSec;
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    g_frame = { p0.x, p0.y, p1.x, p1.y, ds.x, ds.y, (float)gp };
    dl->AddCallback(RenderCallback, nullptr);
    dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

void Shutdown() {
    if (!g.ok) return;
#ifdef _WIN32
    if (gfx::Native()) {
        if (gpu::Vulkan()) gpu::backdrop_vk::Shutdown();
        else gpu::backdrop::Shutdown();
        g = Gpu{}; g.tried = true; return;
    }
#endif
    if (gfx::GetCurrentContext() == nullptr) { g = Gpu{}; g.tried = true; return; }
    p_DeleteProgram(g.progBg); p_DeleteProgram(g.progCrack); p_DeleteProgram(g.progEmber);
    const GLuint vaos[3] = { g.vaoBg, g.vaoCrack, g.vaoEmber };
    const GLuint vbos[4] = { g.vboBg, g.vboCrack, g.vboEmber, g.crackIndices };
    p_DeleteVertexArrays(3, vaos);
    p_DeleteBuffers(4, vbos);
    const GLuint tex[2] = { g.texNoise, g.texSprite };
    gfx::glDeleteTextures(2, tex);
    g = Gpu{};
    g.tried = true;   // not rebuilt after shutdown
}

} // namespace kaidan::menu_bg
