// ui/cutin_fx.cpp  —  see cutin_fx.hpp.
//
// Two halves:
//
//  * a small canvas-2D work-alike ("Canvas"): it records the designs' fills,
//    strokes, gradients and drawImage calls as triangles in the way the
//    browser's rasteriser treats them (pixel-centre gradient sampling, area
//    coverage at edges, 'lighter' = premultiplied add, 'source-over' =
//    premultiplied over), and plays them into a 16-bit offscreen target that
//    is then laid over the mat like the sheet frame was;
//
//  * the five designs, ported line for line from their pages. Every constant,
//    seed and formula is the page's; the order random numbers are drawn in is
//    the page's, so the same particles come out.
//
// The target is 16 bits a channel where the page's canvas was 8: thousands of
// faint additive dots sum without the rounding the 8-bit canvas did on each,
// and the soft glows do not band. The result is put on screen once, dithered.

#include "ui/cutin_fx.hpp"
#include "ui/settings_overlay.hpp"

#include "imgui.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include "graphics.hpp"
#ifdef _WIN32
#include "../native/cutin_d3d11.hpp"
#include "../native/cutin_vulkan.hpp"
#include "native_gpu.hpp"
// The native players: Direct3D 11 or Vulkan, whichever device is running.
namespace kaidan::ncut {
inline bool Vk() { return gpu::Vulkan(); }
inline bool Setup(const float* spr, int layers) { return Vk() ? gpu::cutin_vk::Setup(spr, layers) : gpu::cutin::Setup(spr, layers); }
inline bool Render(const gpu::cutin::Streams& st, int w, int h, int cw, int ch) {
    return Vk() ? gpu::cutin_vk::Render(st, w, h, cw, ch) : gpu::cutin::Render(st, w, h, cw, ch);
}
inline void Draw(const gpu::cutin::Composite& c) { if (Vk()) gpu::cutin_vk::Draw(c); else gpu::cutin::Draw(c); }
inline bool ReadBack(int w, int h, std::vector<uint16_t>& px) { return Vk() ? gpu::cutin_vk::ReadBack(w, h, px) : gpu::cutin::ReadBack(w, h, px); }
inline bool HasTarget() { return Vk() ? gpu::cutin_vk::HasTarget() : gpu::cutin::HasTarget(); }
inline void FreeTarget() { if (Vk()) gpu::cutin_vk::FreeTarget(); else gpu::cutin::FreeTarget(); }
inline void Shutdown() { if (Vk()) gpu::cutin_vk::Shutdown(); else gpu::cutin::Shutdown(); }
// Vulkan records into the frame unless told to play on its own (and wait),
// as the dev dump needs to read each frame back at once.
inline void Standalone(bool on) { if (Vk()) gpu::cutin_vk::Standalone(on); }
}
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace kaidan { namespace engine { void DebugLog(const char* fmt, ...); } }

namespace kaidan::cutin_fx {

namespace {

// ── OpenGL entry points past 1.1 ─────────────────────────────────────────────
#ifndef APIENTRY
#define APIENTRY
#endif
typedef char      KGLchar;
typedef ptrdiff_t KGLsizeiptr;
enum : GLenum {
    KGL_FRAGMENT_SHADER = 0x8B30, KGL_VERTEX_SHADER = 0x8B31,
    KGL_COMPILE_STATUS  = 0x8B81, KGL_LINK_STATUS   = 0x8B82,
    KGL_ARRAY_BUFFER    = 0x8892, KGL_STREAM_DRAW   = 0x88E0,
    KGL_TEXTURE0        = 0x84C0, KGL_FUNC_ADD      = 0x8006, KGL_CLAMP_TO_EDGE = 0x812F,
    KGL_FRAMEBUFFER     = 0x8D40, KGL_COLOR_ATTACHMENT0 = 0x8CE0,
    KGL_FRAMEBUFFER_COMPLETE = 0x8CD5, KGL_FRAMEBUFFER_BINDING = 0x8CA6,
    KGL_TEXTURE_2D_ARRAY = 0x8C1A, KGL_RGBA16F = 0x881A, KGL_RGBA16 = 0x805B, KGL_RGBA32F = 0x8814,
    KGL_ACTIVE_TEXTURE  = 0x84E0,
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
typedef void   (APIENTRY* PFN_Uniform2i)(GLint, GLint, GLint);
typedef void   (APIENTRY* PFN_Uniform1f)(GLint, GLfloat);
typedef void   (APIENTRY* PFN_Uniform2f)(GLint, GLfloat, GLfloat);
typedef void   (APIENTRY* PFN_Uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void   (APIENTRY* PFN_GenVertexArrays)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_BindVertexArray)(GLuint);
typedef void   (APIENTRY* PFN_DeleteVertexArrays)(GLsizei, const GLuint*);
typedef void   (APIENTRY* PFN_GenBuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_BindBuffer)(GLenum, GLuint);
typedef void   (APIENTRY* PFN_BufferData)(GLenum, KGLsizeiptr, const void*, GLenum);
typedef void   (APIENTRY* PFN_DeleteBuffers)(GLsizei, const GLuint*);
typedef void   (APIENTRY* PFN_VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
typedef void   (APIENTRY* PFN_EnableVertexAttribArray)(GLuint);
typedef void   (APIENTRY* PFN_ActiveTexture)(GLenum);
typedef void   (APIENTRY* PFN_BlendEquation)(GLenum);
typedef void   (APIENTRY* PFN_GenFramebuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_BindFramebuffer)(GLenum, GLuint);
typedef void   (APIENTRY* PFN_FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (APIENTRY* PFN_CheckFramebufferStatus)(GLenum);
typedef void   (APIENTRY* PFN_DeleteFramebuffers)(GLsizei, const GLuint*);
typedef void   (APIENTRY* PFN_TexImage3D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*);
typedef void   (APIENTRY* PFN_VertexAttribDivisor)(GLuint, GLuint);
typedef void   (APIENTRY* PFN_DrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei);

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
PFN_Uniform2i               p_Uniform2i;
PFN_Uniform1f               p_Uniform1f;
PFN_Uniform2f               p_Uniform2f;
PFN_Uniform4f               p_Uniform4f;
PFN_GenVertexArrays         p_GenVertexArrays;
PFN_BindVertexArray         p_BindVertexArray;
PFN_DeleteVertexArrays      p_DeleteVertexArrays;
PFN_GenBuffers              p_GenBuffers;
PFN_BindBuffer              p_BindBuffer;
PFN_BufferData              p_BufferData;
PFN_DeleteBuffers           p_DeleteBuffers;
PFN_VertexAttribPointer     p_VertexAttribPointer;
PFN_EnableVertexAttribArray p_EnableVertexAttribArray;
PFN_ActiveTexture           p_ActiveTexture;
PFN_BlendEquation           p_BlendEquation;
PFN_GenFramebuffers         p_GenFramebuffers;
PFN_BindFramebuffer         p_BindFramebuffer;
PFN_FramebufferTexture2D    p_FramebufferTexture2D;
PFN_CheckFramebufferStatus  p_CheckFramebufferStatus;
PFN_DeleteFramebuffers      p_DeleteFramebuffers;
PFN_TexImage3D              p_TexImage3D;
PFN_VertexAttribDivisor     p_VertexAttribDivisor;
PFN_DrawArraysInstanced     p_DrawArraysInstanced;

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
    p_Uniform2i               = (PFN_Uniform2i)              get("glUniform2i");
    p_Uniform1f               = (PFN_Uniform1f)              get("glUniform1f");
    p_Uniform2f               = (PFN_Uniform2f)              get("glUniform2f");
    p_Uniform4f               = (PFN_Uniform4f)              get("glUniform4f");
    p_GenVertexArrays         = (PFN_GenVertexArrays)        get("glGenVertexArrays");
    p_BindVertexArray         = (PFN_BindVertexArray)        get("glBindVertexArray");
    p_DeleteVertexArrays      = (PFN_DeleteVertexArrays)     get("glDeleteVertexArrays");
    p_GenBuffers              = (PFN_GenBuffers)             get("glGenBuffers");
    p_BindBuffer              = (PFN_BindBuffer)             get("glBindBuffer");
    p_BufferData              = (PFN_BufferData)             get("glBufferData");
    p_DeleteBuffers           = (PFN_DeleteBuffers)          get("glDeleteBuffers");
    p_VertexAttribPointer     = (PFN_VertexAttribPointer)    get("glVertexAttribPointer");
    p_EnableVertexAttribArray = (PFN_EnableVertexAttribArray)get("glEnableVertexAttribArray");
    p_ActiveTexture           = (PFN_ActiveTexture)          get("glActiveTexture");
    p_BlendEquation           = (PFN_BlendEquation)          get("glBlendEquation");
    p_GenFramebuffers         = (PFN_GenFramebuffers)        get("glGenFramebuffers");
    p_BindFramebuffer         = (PFN_BindFramebuffer)        get("glBindFramebuffer");
    p_FramebufferTexture2D    = (PFN_FramebufferTexture2D)   get("glFramebufferTexture2D");
    p_CheckFramebufferStatus  = (PFN_CheckFramebufferStatus) get("glCheckFramebufferStatus");
    p_DeleteFramebuffers      = (PFN_DeleteFramebuffers)     get("glDeleteFramebuffers");
    p_TexImage3D              = (PFN_TexImage3D)             get("glTexImage3D");
    p_VertexAttribDivisor     = (PFN_VertexAttribDivisor)    get("glVertexAttribDivisor");
    p_DrawArraysInstanced     = (PFN_DrawArraysInstanced)    get("glDrawArraysInstanced");
    return ok;
}

// ── The designs' random numbers ──────────────────────────────────────────────
// mulberry32, exactly as the pages write it (`mulberry32` / `mul`).
struct Mul {
    uint32_t a;
    explicit Mul(uint32_t seed) : a(seed) {}
    double operator()() {
        a += 0x6D2B79F5u;
        uint32_t t = (a ^ (a >> 15)) * (1u | a);
        t = (t + ((t ^ (t >> 7)) * (61u | t))) ^ t;
        return (double)(t ^ (t >> 14)) / 4294967296.0;
    }
};

// ── The recorder ─────────────────────────────────────────────────────────────
// One vertex format for everything; the fragment shader picks a coverage
// model (shape) and a colour source (paint) per vertex.
struct Vtx {
    float x, y;               // target pixels
    float r, g, b, a;         // premultiplied colour multiplier
    float s0, s1, s2, s3;     // shape: stroke (across, +-half width, beyond start, beyond end) /
                              //        ellipse (rel x, rel y, rx, ry) / any-ellipse (unit-circle u, v)
    float g0, g1, g2, g3;     // paint: linear t / radial (rel x, rel y in user units, r0, r1) / sprite (u, v, layer)
    float shape, paint;       // shape id; paint kind + 8 * (gradient row + 1)
};
// SH_ELLIPSE: an axis-aligned ellipse in target pixels. SH_ELLIPSE_ANY: any
// ellipse (rotated, or under a non-uniform scale), as the unit circle it maps
// back to. A stroke with a negative half width has round caps.
enum { SH_NONE = 0, SH_STROKE = 1, SH_ELLIPSE = 2, SH_FADE = 3, SH_ELLIPSE_ANY = 4 };
enum { PK_SOLID = 0, PK_LINEAR = 1, PK_RADIAL = 2, PK_SPRITE = 3 };
enum { BL_OVER = 0, BL_LIGHTER = 1 };


struct Paint {
    int kind = PK_SOLID;
    float c[4] = { 0, 0, 0, 0 };
    double lx = 0, ly = 0, ldx = 0, ldy = 0;      // linear: t = (p - l) . ld  (target pixels)
    double cx = 0, cy = 0, r0 = 0, r1 = 1;        // radial, concentric: centre in target px, radii in user units
    double inv[4] = { 1, 0, 0, 1 };               // radial: target px offset -> user units (the transform's inverse)
    double sy = 1;                                // radial: vertical stretch (1/sy), for elliptical glows
    int row = -1;                                 // gradient table row; meaningful only when exact
    bool exact = false;                           // row is a stop list (Canvas::Grad)
};

struct Stop { double t, r, g, b, a; };

// A gradient kept as its stops (<= 6), evaluated exactly per pixel the way the
// canvas does (unpremultiplied between stops, padded past the ends): 8 RGBA32F
// texels a gradient - stops 0..5 as straight colour, then the six offsets and
// the count - so a design with hundreds of gradients a frame uploads a few KB.
constexpr int kGradTexels = 8, kGradMax = 6;

// A canvas colour: 0..255 channels, alpha clamped to 0..1, premultiplied.
inline std::array<float, 4> Pm(double r, double g, double b, double a) {
    a = std::max(0.0, std::min(1.0, a));
    return { (float)(r / 255.0 * a), (float)(g / 255.0 * a), (float)(b / 255.0 * a), (float)a };
}

struct P2 { double x, y; };

// A disc, filled solid or with a radial gradient fading from the centre (the
// designs' dots, stars and glows): one 32-byte instance, expanded on the GPU.
struct Dot { float cx, cy, r, gr; float c[4]; };

// One straight piece of a short solid stroke (a "filament"): an instance the
// GPU expands into a quad. flags: 1 = the start is a free end, 2 = the end is
// a free end, 4 = round caps, 8 = the start is mitred into the previous piece
// (slope k0), 16 = the end is mitred into the next piece (slope k1). An end
// with neither flag is a plain square cut. k0/k1 come from Canvas::Joint:
// that end's corner = end point - across * k * direction.
struct Seg { float x0, y0, x1, y1, hw, flags, k0, k1; float c[4]; };

struct Canvas {
    struct Batch { int first, count, blend, type; };   // type 0: triangles, 1: dots, 2: filaments
    std::vector<Vtx> v;
    std::vector<Dot> dots;
    std::vector<Seg> segs;
    std::vector<Batch> batches;
    std::vector<float> grads;      // rows of kGradTexels RGBA (see Grad)
    int gradRows = 0;
    int blend = BL_LIGHTER;
    double s = 1, ox = 0, oy = 0;  // design -> target pixels
    double m[6] = { 1, 0, 0, 1, 0, 0 };
    std::vector<std::array<double, 6>> stack;

    int viewportW = 0, viewportH = 0;
    bool Outside(P2 center, double ex, double ey) const {
        return center.x + ex < -1 || center.x - ex > viewportW + 1 ||
               center.y + ey < -1 || center.y - ey > viewportH + 1;
    }
    void Begin(double scale, double offx, double offy, int width, int height) {
        viewportW = width;
        viewportH = height;
        v.clear(); dots.clear(); segs.clear(); batches.clear();
        grads.clear(); gradRows = 0; runStart = 0;
        blend = BL_LIGHTER;
        s = scale; ox = offx; oy = offy;
        Identity(); stack.clear();
    }
    void Identity() { m[0] = 1; m[1] = 0; m[2] = 0; m[3] = 1; m[4] = 0; m[5] = 0; lenC = -1; }
    void Save() { std::array<double, 6> a; std::memcpy(a.data(), m, sizeof(m)); stack.push_back(a); }
    void Restore() { if (stack.empty()) return; std::memcpy(m, stack.back().data(), sizeof(m)); stack.pop_back(); lenC = -1; }
    void Translate(double x, double y) { m[4] += m[0] * x + m[2] * y; m[5] += m[1] * x + m[3] * y; }
    void Rotate(double a) {
        const double c = std::cos(a), sn = std::sin(a);
        const double n0 = m[0] * c + m[2] * sn, n1 = m[1] * c + m[3] * sn;
        const double n2 = -m[0] * sn + m[2] * c, n3 = -m[1] * sn + m[3] * c;
        m[0] = n0; m[1] = n1; m[2] = n2; m[3] = n3;
        lenC = -1;
    }
    void Scale(double sx, double sy) { m[0] *= sx; m[1] *= sx; m[2] *= sy; m[3] *= sy; lenC = -1; }
    P2 Map(double x, double y) const {
        const double ux = m[0] * x + m[2] * y + m[4], uy = m[1] * x + m[3] * y + m[5];
        return { ox + ux * s, oy + uy * s };
    }
    // The transform's length scale (cached: only Identity/Restore/Rotate/Scale change it).
    mutable double lenC = -1;
    double Len() const { if (lenC < 0) lenC = s * std::sqrt(std::fabs(m[0] * m[3] - m[1] * m[2])); return lenC; }
    // The inverse of the user -> target linear part (s * m), row-major.
    void Inverse(double out[4]) const {
        const double a = m[0] * s, b = m[2] * s, c = m[1] * s, d = m[3] * s;   // [a b; c d]
        double det = a * d - b * c;
        if (std::fabs(det) < 1e-12) det = det < 0 ? -1e-12 : 1e-12;
        out[0] = d / det; out[1] = -b / det; out[2] = -c / det; out[3] = a / det;
    }
    // True while the transform is a plain uniform scale (no rotation, no
    // squash): the fast axis-aligned shapes apply.
    bool Plain() const { return std::fabs(m[1]) < 1e-12 && std::fabs(m[2]) < 1e-12 && std::fabs(m[0] - m[3]) < 1e-12 && m[0] > 0; }

    // ── paints ──
    Paint Solid(const std::array<float, 4>& c) const { Paint p; std::memcpy(p.c, c.data(), sizeof(p.c)); return p; }
    // createLinearGradient: t is affine in user space, so it is affine in
    // target space too, through the inverse transform.
    Paint Linear(double x0, double y0, double x1, double y1, int row, const std::array<float, 4>& c) const {
        Paint p; p.kind = PK_LINEAR; p.row = row; std::memcpy(p.c, c.data(), sizeof(p.c));
        const P2 a = Map(x0, y0);
        const double dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
        p.lx = a.x; p.ly = a.y;
        if (l2 > 0) {
            double iv[4]; Inverse(iv);
            // t = (Inv (p - a)) . d / |d|^2  =  (p - a) . (Inv^T d) / |d|^2
            p.ldx = (iv[0] * dx + iv[2] * dy) / l2;
            p.ldy = (iv[1] * dx + iv[3] * dy) / l2;
        }
        return p;
    }
    // createRadialGradient(cx, cy, r0, cx, cy, r1), evaluated in user space
    // (so a squashed or rotated transform gives an elliptical glow, as canvas).
    Paint Radial(double cx, double cy, double r0, double r1, int row, const std::array<float, 4>& c) const {
        Paint p; p.kind = PK_RADIAL; p.row = row; std::memcpy(p.c, c.data(), sizeof(p.c));
        const P2 q = Map(cx, cy);
        p.cx = q.x; p.cy = q.y; p.r0 = r0; p.r1 = r1;
        Inverse(p.inv);
        return p;
    }
    // A gradient's stops, as addColorStop collects them: kept in offset order
    // (a stop goes after any at the same offset), offsets clamped to 0..1.
    int Grad(const Stop* st, int n) {
        n = std::max(1, std::min(n, kGradMax));
        Stop q[kGradMax];
        int k = 0;
        for (int i = 0; i < n; ++i) {
            Stop sv = st[i];
            sv.t = std::max(0.0, std::min(1.0, sv.t));
            int j = k;
            while (j > 0 && q[j - 1].t > sv.t) { q[j] = q[j - 1]; --j; }
            q[j] = sv; ++k;
        }
        const size_t base = grads.size();
        grads.resize(base + (size_t)kGradTexels * 4, 0.0f);
        float* o = &grads[base];
        for (int i = 0; i < kGradMax; ++i) {
            const Stop& sv = q[std::min(i, n - 1)];
            o[i * 4 + 0] = (float)(sv.r / 255.0); o[i * 4 + 1] = (float)(sv.g / 255.0);
            o[i * 4 + 2] = (float)(sv.b / 255.0); o[i * 4 + 3] = (float)std::max(0.0, std::min(1.0, sv.a));
        }
        for (int i = 0; i < kGradMax; ++i) o[24 + i] = (float)q[std::min(i, n - 1)].t;
        o[30] = (float)n;
        return gradRows++;
    }
    // createLinearGradient / createRadialGradient (concentric) with the stops
    // kept exact; `mult` is the paint's multiplier (globalAlpha, premultiplied).
    Paint LinearX(double x0, double y0, double x1, double y1, const Stop* st, int n, const std::array<float, 4>& mult) {
        Paint p = Linear(x0, y0, x1, y1, Grad(st, n), mult);
        p.exact = true;
        if (x0 == x1 && y0 == y1) std::memset(p.c, 0, sizeof(p.c));   // a zero-length gradient paints nothing
        return p;
    }
    Paint RadialX(double cx, double cy, double r0, double r1, const Stop* st, int n, const std::array<float, 4>& mult) {
        Paint p = Radial(cx, cy, r0, r1, Grad(st, n), mult);
        p.exact = true;
        return p;
    }

    // ── emission ──
    // The batch the next primitive of `type` goes into (`first`: where it
    // lands in that type's array). A run of additive ('lighter') drawing on
    // is order-free, so each type keeps a single batch:
    // a design that interleaves dots, filaments and fills thousands of times
    // a frame still plays back in a few draw calls. Anything else (source-over
    // smoke) ends the run and keeps its order.
    int runStart = 0;
    int BatchFor(int type, int first) {
        if (!batches.empty()) {
            const Batch& b = batches.back();
            if (b.blend == blend && b.type == type) return (int)batches.size() - 1;
        }
        if (blend == BL_LIGHTER)
            for (int i = (int)batches.size() - 1; i >= runStart; --i) {
                const Batch& b = batches[(size_t)i];
                if (b.blend != BL_LIGHTER) break;
                if (b.type == type && b.first + b.count == first) return i;
            }
        if (batches.empty() || batches.back().blend != blend) runStart = (int)batches.size();
        batches.push_back({ first, 0, blend, type });
        return (int)batches.size() - 1;
    }
    void Emit(const Vtx& q) {
        const int bi = BatchFor(0, (int)v.size());
        v.push_back(q);
        batches[(size_t)bi].count++;
    }
    // A short solid open stroke through `n` user-space points (a quadratic
    // curve already flattened into a few points), as filament instances.
    // Each piece is its own instance. Where two pieces meet, both are cut on
    // the line that bisects the turn (the canvas's default miter join), so the
    // joint is covered exactly once: no notch on the outside of a bend and no
    // doubled light on the inside. A turn past the canvas's miter limit, or
    // too sharp for pieces this short, keeps the plain square cut.
    static double Dir(const P2& a, const P2& b, double& ux, double& uy) {
        const double dx = b.x - a.x, dy = b.y - a.y, L = std::sqrt(dx * dx + dy * dy);
        if (L > 1e-6) { ux = dx / L; uy = dy / L; } else { ux = 1; uy = 0; }
        return L;
    }
    // The joint between piece A (direction u, length la) and piece B (v, lb):
    // ka / kb give how far each piece's end moves along it per unit of
    // across-offset (corner = end - across * k * dir), putting both ends on
    // the bisector. False when the join should stay a square cut.
    static bool Joint(double ux, double uy, double la, double vx, double vy, double lb, double hw,
                      double& ka, double& kb) {
        if (la < 1e-3 || lb < 1e-3) return false;
        double bx = ux + vx, by = uy + vy;
        const double bl = std::sqrt(bx * bx + by * by);
        if (bl < 1e-9) return false;
        bx /= bl; by /= bl;
        const double cu = ux * bx + uy * by;             // cos of half the turn
        if (cu < 0.1) return false;                      // past the miter limit (10)
        ka = (-uy * bx + ux * by) / cu;
        kb = (-vy * bx + vx * by) / cu;
        // Each end may retreat at most half its piece, so no quad folds over.
        const double reach = (hw + 1.0) * std::max(std::fabs(ka), std::fabs(kb));
        return reach <= 0.5 * std::min(la, lb);
    }
    std::vector<P2> fpts;                                // Filament's mapped points (reused)
    void Filament(const P2* pts, int n, double lw, const std::array<float, 4>& c, bool roundCap) {
        if (n < 2) return;
        const double hw = lw * Len() * 0.5;
        if (!(hw > 0) || !(c[3] > 0)) return;
        // Map the points, dropping any that repeats the previous one: a
        // zero-length piece has no direction, so it would block the joint and
        // turn a cap the wrong way (the canvas skips it the same way). A
        // filament that is all one point stays one zero-length piece (a dot
        // with round caps, nothing with butt caps), as the canvas draws it.
        fpts.clear();
        for (int i = 0; i < n; ++i) {
            const P2 p = Map(pts[i].x, pts[i].y);
            if (!fpts.empty()) {
                const double dx = p.x - fpts.back().x, dy = p.y - fpts.back().y;
                if (dx * dx + dy * dy < 1e-12) continue;
            }
            fpts.push_back(p);
        }
        if (fpts.size() < 2) fpts.push_back(fpts.back());
        const int np = (int)fpts.size();
        const int bi = BatchFor(2, (int)segs.size());
        P2 a = fpts[0], b = fpts[1];
        double ux, uy;
        double L = Dir(a, b, ux, uy);
        double k0 = 0;                                   // this piece's start joint
        bool j0 = false;
        for (int i = 1; i < np; ++i) {
            P2 nx = b;
            double vx = 1, vy = 0, ln = 0, k1 = 0, kn = 0;
            bool j1 = false;
            if (i + 1 < np) {
                nx = fpts[(size_t)i + 1];
                ln = Dir(b, nx, vx, vy);
                j1 = Joint(ux, uy, L, vx, vy, ln, hw, k1, kn);
            }
            const int flags = (i == 1 ? 1 : 0) | (i == np - 1 ? 2 : 0) | (roundCap ? 4 : 0) | (j0 ? 8 : 0) | (j1 ? 16 : 0);
            segs.push_back({ (float)a.x, (float)a.y, (float)b.x, (float)b.y, (float)hw, (float)flags,
                             j0 ? (float)k0 : 0.0f, j1 ? (float)k1 : 0.0f, { c[0], c[1], c[2], c[3] } });
            a = b; b = nx; ux = vx; uy = vy; L = ln;
            j0 = j1; k0 = kn;
        }
        batches[(size_t)bi].count += np - 1;
    }
    // arc(cx, cy, r) + fill() with a solid colour (`gradient` false) or with
    // createRadialGradient(cx, cy, 0, cx, cy, r) running from `c` to clear.
    void FillDot(double cx, double cy, double r, const std::array<float, 4>& c, bool gradient) {
        const double R = r * Len();
        if (!(R > 0)) return;
        const P2 p = Map(cx, cy);
        const double extent = std::max(R, 1.0) + 1.5;
        if (Outside(p, extent, extent)) return;
        const int bi = BatchFor(1, (int)dots.size());
        dots.push_back({ (float)p.x, (float)p.y, (float)R, gradient ? (float)R : 0.0f, { c[0], c[1], c[2], c[3] } });
        batches[(size_t)bi].count++;
    }
    static void PaintAttr(Vtx& o, const Paint& p, double X, double Y) {
        o.r = p.c[0]; o.g = p.c[1]; o.b = p.c[2]; o.a = p.c[3];
        o.g0 = o.g1 = o.g2 = o.g3 = 0;
        if (p.kind == PK_LINEAR) o.g0 = (float)((X - p.lx) * p.ldx + (Y - p.ly) * p.ldy);
        else if (p.kind == PK_RADIAL) {
            const double dx = X - p.cx, dy = Y - p.cy;
            o.g0 = (float)(p.inv[0] * dx + p.inv[1] * dy);
            o.g1 = (float)((p.inv[2] * dx + p.inv[3] * dy) * p.sy);
            o.g2 = (float)p.r0; o.g3 = (float)p.r1;
        }
        o.paint = (float)(p.kind + (p.exact ? 4 : 0) + 8 * (p.row + 1));
    }
    void Vert(double X, double Y, int shape, float s0, float s1, float s2, float s3, const Paint& p) {
        Vtx o;
        o.x = (float)X; o.y = (float)Y;
        o.s0 = s0; o.s1 = s1; o.s2 = s2; o.s3 = s3;
        o.shape = (float)shape;
        PaintAttr(o, p, X, Y);
        Emit(o);
    }

    // ── shapes ──
    // ellipse()/arc() + fill(): area coverage from the distance to the edge.
    void FillEllipse(double cx, double cy, double rx, double ry, const Paint& p, double rot = 0.0) {
        if (!(rx > 0) || !(ry > 0)) return;
        if (rot != 0.0 || !Plain()) { FillEllipseAny(cx, cy, rx, ry, rot, p); return; }
        const double L = Len();
        const double RX = rx * L, RY = ry * L;
        const P2 c = Map(cx, cy);
        const double mn = std::min(RX, RY);
        const double ex = (mn < 1 ? RX / mn : RX) + 1.5, ey = (mn < 1 ? RY / mn : RY) + 1.5;
        if (Outside(c, ex, ey)) return;
        const double xs[4] = { -ex, ex, ex, -ex }, ys[4] = { -ey, -ey, ey, ey };
        const int idx[6] = { 0, 1, 2, 0, 2, 3 };
        for (int k : idx)
            Vert(c.x + xs[k], c.y + ys[k], SH_ELLIPSE, (float)xs[k], (float)ys[k], (float)RX, (float)RY, p);
    }
    void FillCircle(double cx, double cy, double r, const Paint& p) { FillEllipse(cx, cy, r, r, p); }
    // Any ellipse: rotated by `rot`, under any transform. In target pixels it
    // is c + A u for |u| <= 1; each corner of its bounding box carries
    // u = A^-1 (corner - c), which the shader turns into coverage.
    void FillEllipseAny(double cx, double cy, double rx, double ry, double rot, const Paint& p) {
        const double cr = std::cos(rot), sr = std::sin(rot);
        // A = s * M * R(rot) * diag(rx, ry)
        const double a = s * (m[0] * cr + m[2] * sr) * rx, b = s * (-m[0] * sr + m[2] * cr) * ry;
        const double c = s * (m[1] * cr + m[3] * sr) * rx, d = s * (-m[1] * sr + m[3] * cr) * ry;
        const double det = a * d - b * c;
        if (!(std::fabs(det) > 1e-9)) return;
        const double ia = d / det, ib = -b / det, ic = -c / det, id = a / det;
        const double ex = std::hypot(a, b) + 1.5, ey = std::hypot(c, d) + 1.5;
        const P2 C = Map(cx, cy);
        if (Outside(C, ex, ey)) return;
        const double xs[4] = { -ex, ex, ex, -ex }, ys[4] = { -ey, -ey, ey, ey };
        const int idx[6] = { 0, 1, 2, 0, 2, 3 };
        for (int k : idx)
            Vert(C.x + xs[k], C.y + ys[k], SH_ELLIPSE_ANY, (float)(ia * xs[k] + ib * ys[k]), (float)(ic * xs[k] + id * ys[k]), 0, 0, p);
    }

    // stroke() of a polyline: a mitred strip, area coverage across it.
    // `seg` (optional): a paint per segment (segment i runs from point i to
    // i + 1; for a path without repeated points), for one outline whose parts
    // take different paints but keep their mitres where the parts meet.
    // Scratch for StrokePoly, kept between calls (no allocation per stroke).
    std::vector<P2> q_, dir, off, qq;
    std::vector<double> along, al;

    void StrokePoly(const std::vector<P2>& user, bool closed, double lw, const Paint& p, bool roundCap = false,
                    const Paint* const* seg = nullptr) {
        std::vector<P2>& q = q_;
        q.clear();
        for (const P2& u : user) {
            const P2 w = Map(u.x, u.y);
            if (!q.empty() && std::fabs(w.x - q.back().x) < 1e-9 && std::fabs(w.y - q.back().y) < 1e-9) continue;
            q.push_back(w);
        }
        if (closed && q.size() > 2 && std::fabs(q.front().x - q.back().x) < 1e-9 && std::fabs(q.front().y - q.back().y) < 1e-9) q.pop_back();
        const size_t n = q.size();
        if (n < 2) return;
        const double hw = lw * Len() * 0.5;
        if (!(hw > 0)) return;
        const double e = hw + 1.0;
        const size_t nseg = closed ? n : n - 1;
        dir.resize(nseg);
        for (size_t i = 0; i < nseg; ++i) {
            const P2& a = q[i]; const P2& b = q[(i + 1) % n];
            double dx = b.x - a.x, dy = b.y - a.y; const double l = std::sqrt(dx * dx + dy * dy);
            if (l > 0) { dx /= l; dy /= l; }
            dir[i] = { dx, dy };
        }
        off.resize(n);
        for (size_t i = 0; i < n; ++i) {
            size_t sp, sn;
            if (closed) { sp = (i + nseg - 1) % nseg; sn = i % nseg; }
            else { sp = (i == 0) ? 0 : i - 1; sn = (i < nseg) ? i : nseg - 1; }
            const double n0x = -dir[sp].y, n0y = dir[sp].x, n1x = -dir[sn].y, n1y = dir[sn].x;
            double sx = n0x + n1x, sy = n0y + n1y;
            const double sl = std::sqrt(sx * sx + sy * sy);
            if (sl < 1e-9) { sx = n0x; sy = n0y; } else { sx /= sl; sy /= sl; }
            double k = sx * n0x + sy * n0y;
            if (k < 0.1) k = 0.1;                       // the canvas mitre limit (10)
            off[i] = { sx / k * e, sy / k * e };
        }
        // Ends of an open path: the strip runs past each end (a pixel for butt
        // caps, the half width and a pixel for round ones) and carries the
        // distance beyond the start (s2) and the end (s3), so the end pixels
        // get the coverage the canvas gives them.
        along.assign(n, 0.0);
        for (size_t i = 1; i < n; ++i) along[i] = along[i - 1] + std::hypot(q[i].x - q[i - 1].x, q[i].y - q[i - 1].y);
        const double total = along[n - 1];
        qq = q;
        al = along;
        if (!closed) {
            const double ext = roundCap ? hw + 1.0 : 1.0;
            qq[0] = { q[0].x - dir[0].x * ext, q[0].y - dir[0].y * ext }; al[0] = -ext;
            qq[n - 1] = { q[n - 1].x + dir[nseg - 1].x * ext, q[n - 1].y + dir[nseg - 1].y * ext }; al[n - 1] = total + ext;
        }
        const float fe = (float)e, fh = (float)(roundCap && !closed ? -hw : hw);
        auto V = [&](const P2& pos, size_t i, float across, const Paint& pt) {
            const float s2 = closed ? -1e4f : (float)(-al[i]);
            const float s3 = closed ? -1e4f : (float)(al[i] - total);
            Vert(pos.x, pos.y, SH_STROKE, across, fh, s2, s3, pt);
        };
        for (size_t i = 0; i < nseg; ++i) {
            const size_t j = (i + 1) % n;
            const Paint& pt = seg ? *seg[i] : p;
            const P2 Li = { qq[i].x + off[i].x, qq[i].y + off[i].y }, Ri = { qq[i].x - off[i].x, qq[i].y - off[i].y };
            const P2 Lj = { qq[j].x + off[j].x, qq[j].y + off[j].y }, Rj = { qq[j].x - off[j].x, qq[j].y - off[j].y };
            V(Li, i, fe, pt); V(Ri, i, -fe, pt); V(Lj, j, fe, pt);
            V(Ri, i, -fe, pt); V(Rj, j, -fe, pt); V(Lj, j, fe, pt);
        }
    }
    std::vector<P2> path;   // scratch for StrokeLine / StrokeEllipse
    void StrokeLine(double x0, double y0, double x1, double y1, double lw, const Paint& p, bool roundCap = false) {
        path.assign({ { x0, y0 }, { x1, y1 } });
        StrokePoly(path, false, lw, p, roundCap);
    }
    // ellipse(cx, cy, rx, ry, rot, 0, 2pi) + stroke(): flattened the way a
    // rasteriser does, into as few segments as keep every chord within a
    // tenth of a pixel of the true curve.
    void StrokeEllipse(double cx, double cy, double rx, double ry, double lw, const Paint& p, double rot = 0.0) {
        if (!(rx > 0) || !(ry > 0)) return;
        const double Rpx = std::max(rx, ry) * Len();
        const double step = 2.0 * std::sqrt(2.0 * 0.1 / std::max(Rpx, 0.2));   // chord angle for 0.1px sagitta
        const int N = std::max(16, std::min(1024, (int)std::ceil(6.283185307179586 / step)));
        const double cr = std::cos(rot), sr = std::sin(rot);
        path.resize((size_t)N);
        for (int i = 0; i < N; ++i) {
            const double a = (double)i / N * 6.283185307179586;
            const double ex = rx * std::cos(a), ey = ry * std::sin(a);
            path[(size_t)i] = { cx + ex * cr - ey * sr, cy + ex * sr + ey * cr };
        }
        StrokePoly(path, true, lw, p);
    }
    // Path helpers: quadraticCurveTo / bezierCurveTo from the last point,
    // flattened into `n` pieces.
    static void QuadTo(std::vector<P2>& pts, double cx, double cy, double x, double y, int n = 12) {
        const P2 a = pts.back();
        for (int i = 1; i <= n; ++i) {
            const double t = (double)i / n, u = 1 - t;
            pts.push_back({ u * u * a.x + 2 * u * t * cx + t * t * x, u * u * a.y + 2 * u * t * cy + t * t * y });
        }
    }
    static void CubicTo(std::vector<P2>& pts, double c1x, double c1y, double c2x, double c2y, double x, double y, int n = 16) {
        const P2 a = pts.back();
        for (int i = 1; i <= n; ++i) {
            const double t = (double)i / n, u = 1 - t;
            pts.push_back({ u * u * u * a.x + 3 * u * u * t * c1x + 3 * u * t * t * c2x + t * t * t * x,
                            u * u * u * a.y + 3 * u * u * t * c1y + 3 * u * t * t * c2y + t * t * t * y });
        }
    }
    // fill() of a polygon that is star-shaped about `c` (all of the designs' are).
    void FillPoly(const std::vector<P2>& user, P2 c, const Paint& p) {
        if (user.size() < 3) return;
        const P2 C = Map(c.x, c.y);
        for (size_t i = 0; i < user.size(); ++i) {
            const P2 a = Map(user[i].x, user[i].y), b = Map(user[(i + 1) % user.size()].x, user[(i + 1) % user.size()].y);
            Vert(C.x, C.y, SH_NONE, 0, 0, 0, 0, p);
            Vert(a.x, a.y, SH_NONE, 0, 0, 0, 0, p);
            Vert(b.x, b.y, SH_NONE, 0, 0, 0, 0, p);
        }
    }
    void FillRect(double x, double y, double w, double h, const Paint& p) {
        const P2 a = Map(x, y), b = Map(x + w, y), c = Map(x + w, y + h), d = Map(x, y + h);
        const P2 k[6] = { a, b, c, a, c, d };
        for (const P2& q : k) Vert(q.x, q.y, SH_NONE, 0, 0, 0, 0, p);
    }
    // FillRect whose light tapers to nothing over `edge` (a fraction of h)
    // at its top and bottom, instead of ending square.
    void FillRectFadeY(double x, double y, double w, double h, double edge, const Paint& p) {
        const P2 a = Map(x, y), b = Map(x + w, y), c = Map(x + w, y + h), d = Map(x, y + h);
        const P2 k[6] = { a, b, c, a, c, d };
        const float tpos[6] = { 0, 0, 1, 0, 1, 1 };
        for (int i = 0; i < 6; ++i) Vert(k[i].x, k[i].y, SH_FADE, tpos[i], (float)edge, 0, 0, p);
    }
    // drawImage(sprite, x, y, w, h) at globalAlpha `alpha`, kept in 8 bits
    // (`alpha8`) or exact: measured on the Ritual's faint, squashed sprites,
    // the browser's pixels follow the exact globalAlpha.
    void Sprite(int layer, double x, double y, double w, double h, double alpha, bool alpha8 = true) {
        alpha = std::max(0.0, std::min(1.0, alpha));
        if (alpha8) alpha = std::round(alpha * 255.0) / 255.0;
        if (!(alpha > 0)) return;
        if (w < 0) { x += w; w = -w; }
        if (h < 0) { y += h; h = -h; }
        if (!(w > 0) || !(h > 0)) return;
        const P2 a = Map(x, y), c = Map(x + w, y + h);
        if (Outside({(a.x + c.x) * 0.5, (a.y + c.y) * 0.5},
                    std::fabs(c.x - a.x) * 0.5, std::fabs(c.y - a.y) * 0.5)) return;
        const double X[4] = { a.x, c.x, c.x, a.x }, Y[4] = { a.y, a.y, c.y, c.y };
        const float U[4] = { 0, 1, 1, 0 }, V[4] = { 0, 0, 1, 1 };
        const int idx[6] = { 0, 1, 2, 0, 2, 3 };
        for (int k : idx) {
            Vtx o;
            o.x = (float)X[k]; o.y = (float)Y[k];
            o.r = o.g = o.b = o.a = (float)alpha;
            o.s0 = o.s1 = o.s2 = o.s3 = 0;
            o.g0 = U[k]; o.g1 = V[k]; o.g2 = (float)layer; o.g3 = 0;
            o.shape = SH_NONE; o.paint = (float)(blend == BL_OVER ? PK_SPRITE + 4 : PK_SPRITE);   // 7: source-over rounding
            Emit(o);
        }
    }
};

// ── Small helpers shared by the ports ────────────────────────────────────────
constexpr double kTau = 6.283185307179586;
constexpr double kPi  = 3.141592653589793;
inline double Clamp(double lo, double hi, double v) { return std::max(lo, std::min(hi, v)); }

// ── Shared by the ports ──────────────────────────────────────────────────────
// A 64x64 sprite layer: the radial gradient a page paints into its sprite
// canvas (n <= 6 stops, centre out to radius 32) sampled at pixel centres and
// premultiplied. Stored in float, so it does not band when drawn large.
void BakeSpriteN(std::vector<float>& out, const double* st, const double (*col)[4], int n) {
    const int s = 64;
    const size_t base = out.size();
    out.resize(base + (size_t)s * s * 4, 0.0f);
    for (int y = 0; y < s; ++y)
        for (int xx = 0; xx < s; ++xx) {
            const double dx = xx + 0.5 - 32, dy = y + 0.5 - 32;
            const double t = std::min(1.0, std::sqrt(dx * dx + dy * dy) / 32);
            int k = 0;
            while (k < n - 2 && t > st[k + 1]) ++k;
            const double f = (t - st[k]) / (st[k + 1] - st[k]);
            const double* A = col[k]; const double* B = col[k + 1];
            const double a = A[3] + (B[3] - A[3]) * f;
            float* o = &out[base + ((size_t)y * s + xx) * 4];
            o[0] = (float)((A[0] + (B[0] - A[0]) * f) / 255 * a);
            o[1] = (float)((A[1] + (B[1] - A[1]) * f) / 255 * a);
            o[2] = (float)((A[2] + (B[2] - A[2]) * f) / 255 * a);
            o[3] = (float)a;
        }
}
void BakeSprite4(std::vector<float>& out, const double st[4], const double col[4][4]) { BakeSpriteN(out, st, col, 4); }
// The sprite layers, in the order Setup() bakes them.
enum { SPR_RIT_W = 0, SPR_RIT_V, SPR_RIT_M, SPR_RIT_B, SPR_RIT_O, SPR_RIT_R, SPR_RIT_Y, SPR_RIT_VB, SPR_RIT_HB, SPR_RIT_K,
       SPR_SYNCHRO, SPR_LINK, SPR_FUS_W, SPR_FUS_R, SPR_FUS_B, SPR_XYZ_G, SPR_XYZ_L, SPR_LAYERS };
const std::array<float, 4> kOne = { 1, 1, 1, 1 };
// A gradient's globalAlpha, as the multiplier a gradient paint carries.
inline std::array<float, 4> Ga(double a) { const float f = (float)Clamp(0, 1, a); return { f, f, f, f }; }
// sin and cos together, without the library calls (fdlibm's kernels after a
// two-part pi/2 reduction; within 1e-16 of std::sin/cos over |x| < 1e5),
// for the projections that run tens of thousands of times a frame.
inline void SinCos(double x, double& sn, double& cs) {
    const double q = x * 0.63661977236758134308;
    const long long ki = (long long)(q >= 0 ? q + 0.5 : q - 0.5);   // the nearest quadrant
    const double k = (double)ki;
    const double r = (x - k * 1.57079632673412561417e+00) - k * 6.07710050650619224932e-11;
    const double z = r * r;
    const double s = r + z * r * (-1.66666666666666324348e-01 + z * (8.33333333332248946124e-03 + z * (-1.98412698298579493134e-04
                   + z * (2.75573137070700676789e-06 + z * (-2.50507602534068634195e-08 + z * 1.58969099521155010221e-10)))));
    const double c = 1 - 0.5 * z + z * z * (4.16666666666666019037e-02 + z * (-1.38888888888741095749e-03 + z * (2.48015872894767294178e-05
                   + z * (-2.75573143513906633035e-07 + z * (2.08757232129817482790e-09 + z * -1.13596475577881948265e-11)))));
    switch (ki & 3) {
    case 0:  sn = s;  cs = c;  break;
    case 1:  sn = c;  cs = -s; break;
    case 2:  sn = -s; cs = -c; break;
    default: sn = -c; cs = s;  break;
    }
}
// Math.round of a value >= 0 (no library call: these run thousands of times a frame).
inline double RoundP(double x) { return (double)(long long)(x + 0.5); }
// Number.prototype.toFixed(4) of an alpha the page clamps first.
inline double A4(double a) { a = a < 0 ? 0 : a > 1 ? 1 : a; return RoundP(a * 1e4) / 1e4; }

// ══ RITUAL (ritual_final.html) ═══════════════════════════════════════════════
// 600x960 frame, 2.36 s, t in seconds, the circle's centre at (300, 662.4) =
// (0.50, 0.69) of the frame. A magic circle lying on the mat, every point
// projected through a perspective camera set lower and closer than the 3D
// mat's, so the circle reads as lying back on the table with depth (straight
// down in the flat view, where the circle is round): light heads
// inscribe its rings, an 8-point star, a square, runes, ticks, rim beads and
// teeth; a fire runner laps the rim lighting eight flame posts; the circle
// charges and inhales; then a pillar of light rises from its centre (pink
// foot, violet body, blue and red chroma edges, a slim white core) and
// dissolves well inside the window while the inner rings rise into it as
// echoes. A release wave clears the inner parts and the rim is erased the way
// it was written. Lighter everywhere but the dark pad and the smoke, which
// are source-over. No blur.
namespace ritual {
constexpr double W = 600, H = 960, DUR = 2.36, CX = 300, CY = 662.4;
constexpr double BX0 = -14, BY0 = 106, BX1 = 614, BY1 = 975;
typedef std::array<double, 3> C3;
struct P3 { double x, y, f; };

inline double C01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline double sm(double a, double b, double x) { x = C01((x - a) / (b - a)); return x * x * (3 - 2 * x); }
inline double eoX(double u, double k) { u = C01(u); return (1 - std::exp(-k * u)) / (1 - std::exp(-k)); }
inline double ein(double u) { u = C01(u); return u * u; }
inline double win(double a, double b, double c, double d, double x) { return sm(a, b, x) * (1 - sm(c, d, x)); }
inline double frac(double x) { return x - std::floor(x); }
inline C3 mix(const C3& A, const C3& B, double f) { return { A[0] + (B[0] - A[0]) * f, A[1] + (B[1] - A[1]) * f, A[2] + (B[2] - A[2]) * f }; }
// The page's rgba(col, a): channels rounded, alpha clamped, 4 decimals.
inline std::array<float, 4> rgba(const C3& c, double a) { return Pm(RoundP(c[0]), RoundP(c[1]), RoundP(c[2]), A4(a)); }
inline Stop Sg(double o, const C3& c, double a) { return { o, RoundP(c[0]), RoundP(c[1]), RoundP(c[2]), A4(a) }; }

// ── camera: the disk (the mat plane) seen at elevation ELEV from CD. In the
// 3D view the camera sits lower and closer than the mat's own (42 deg from
// 1100, against the mat's ~53 deg from 1400): the circle lies back on the table, its
// near rim clearly larger than its far rim, and the pillar, the flame posts
// and the rising echoes stand up out of it instead of reading as a flat
// sticker on the mat. Heights rise with that same camera there. The flat
// view is straight down (90 deg, from 1400), so the circle is round, and its
// heights keep the old 53 deg constants so the pillar looks as it did. ──
double CD = 1400;
double lC = std::cos(53 * kPi / 180), lS = std::sin(53 * kPi / 180);
double cP = 0, sP = 1, ASP = 1;                   // set per frame (setCam)
// 3D point (x right, y up off the disk, z away from the camera) -> screen + scale
inline P3 pj(double x, double y, double z) {
    const double f = CD / (CD + z * cP), g = CD / (CD - y * lS);
    return { CX + x * f * g, CY - (z * sP * f + y * lC) * g, f * g };
}
// polar on the disk: th increasing turns clockwise on screen; sin(th) > 0 is the near side
inline P3 pp(double r, double th, double h = 0) { double sn, cs; SinCos(th, sn, cs); return pj(r * cs, h, -r * sn); }
struct Ell { double x, y, a, b; };
// projected circle of radius r at height h: ellipse centre and half axes
Ell circEll(double r, double h = 0) {
    auto f = [](double z) { return CD / (CD + z * cP); };
    const double g = CD / (CD - h * lS);
    const double yF = -r * sP * f(r), yN = r * sP * f(-r);
    double a = 0;
    for (int i = 0; i <= 24; ++i) { const double th = (double)i / 24 * kPi, x = r * std::sin(th), z = r * std::cos(th); a = std::max(a, x * f(z)); }
    return { CX, CY + ((yF + yN) / 2 - h * lC) * g, a * g, (yN - yF) / 2 * g };
}
constexpr double ELEV_3D = 42, CD_3D = 1100;
void setCam(bool flat) {
    const double e = (flat ? 90 : ELEV_3D) * kPi / 180;
    const double eh = (flat ? 53 : ELEV_3D) * kPi / 180;   // heights
    CD = flat ? 1400 : CD_3D;
    cP = std::cos(e); sP = std::sin(e);
    lC = std::cos(eh); lS = std::sin(eh);
    const Ell E = circEll(40); ASP = E.b / E.a;
}
// screen width of one disk unit across the in-plane direction th at radius r
double across(double r, double th) {
    const double x = r * std::cos(th), z = -r * std::sin(th), nx = std::sin(th), nz = std::cos(th);
    const P3 A = pj(x, 0, z), B = pj(x + nx, 0, z + nz);
    return std::hypot(B.x - A.x, B.y - A.y);
}

// ── colour ──
// hsl(h, 90%, l) as the page's hue() computes it (channels 0..255, unrounded)
C3 hue(double h, double l) {
    h = frac(h / 360);
    const double s = 0.9, q = l < 0.5 ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
    auto f = [&](double t) {
        t = frac(t);
        return 255 * (t < 1.0 / 6 ? p + (q - p) * 6 * t : t < 0.5 ? q : t < 2.0 / 3 ? p + (q - p) * (2.0 / 3 - t) * 6 : p);
    };
    return { f(h + 1.0 / 3), f(h), f(h - 1.0 / 3) };
}
const C3 WHITE = { 255, 255, 255 }, PALEV = { 226, 214, 255 }, VIOLET = { 170, 130, 255 }, MAG = { 240, 110, 220 },
         BLUE = { 110, 165, 255 }, ORANGE = { 255, 150, 60 }, AMBER = { 255, 196, 110 }, EMBER = { 255, 120, 70 },
         GOLDC = { 255, 214, 130 }, DARK = { 10, 6, 18 };

// ── primitives ──
// soft elliptical glow: a concentric radial gradient squashed by a scale
void ellGlow(Canvas& c, double x, double y, double a, double b, const Stop* st, int n) {
    if (a < 0.5) return;
    c.Save(); c.Translate(x, y); c.Scale(1, b / a);
    c.FillEllipse(0, 0, a, a, c.RadialX(0, 0, 0, a, st, n, kOne));
    c.Restore();
}
// soft band around a circle on the disk (or at height h): long soft inside,
// peak just inside the radius, soft outside; no drawn outline
void ringBand(Canvas& c, double R, double w, const C3& col, double a, double h = 0, double wm = 0.45) {
    if (a < 0.001 || R < 2) return;
    const Ell E = circEll(R, h);
    const double ao = E.a + 2.0 * w, ai = std::max(0.0, E.a - 3.2 * w), o1 = std::max(ai + 0.01, E.a - 1.6 * w);
    const Stop st[6] = { Sg(0, col, 0), Sg(ai / ao, col, 0), Sg(o1 / ao, col, 0.22 * a), Sg((E.a - 0.35 * w) / ao, mix(col, WHITE, wm), a),
                         Sg((E.a + 0.55 * w) / ao, col, 0.36 * a), Sg(1, col, 0) };
    ellGlow(c, E.x, E.y, ao, E.b * ao / E.a, st, 6);
}
// soft light streak between two screen points (squashed concentric radial gradient)
const double PROF_SPK[5][2] = { { 0, 1 }, { 0.22, 0.55 }, { 0.55, 0.18 }, { 0.82, 0.04 }, { 1, 0 } };
void streak(Canvas& c, P2 p0, P2 p1, double w, const C3& col, double a) {
    if (a < 0.0015) return;
    const double dx = p1.x - p0.x, dy = p1.y - p0.y, L = std::hypot(dx, dy) / 2;
    if (L < 1) return;
    c.Save(); c.Translate((p0.x + p1.x) / 2, (p0.y + p1.y) / 2); c.Rotate(std::atan2(dy, dx)); c.Scale(1, std::min(1.0, w / L));
    Stop st[5];
    for (int i = 0; i < 5; ++i) st[i] = Sg(PROF_SPK[i][0], col, a * PROF_SPK[i][1]);
    c.FillEllipse(0, 0, L, L, c.RadialX(0, 0, 0, L, st, 5, kOne));
    c.Restore();
}
void planeStreak(Canvas& c, double r0, double r1, double th, double w, const C3& col, double a) {
    if (a < 0.0015) return;
    const P3 A = pp(r0, th), B = pp(r1, th);
    streak(c, { A.x, A.y }, { B.x, B.y }, w * across((r0 + r1) / 2, th), col, a);
}

// A path as canvas builds one: open or closed polylines (subpaths), stroked
// together by one stroke() call.
struct Path {
    std::vector<std::vector<P2>> sub; std::vector<char> closed; int n = 0;
    void Begin() { n = 0; }
    void Move(double x, double y) {
        if (n == (int)sub.size()) { sub.emplace_back(); closed.push_back(0); }
        sub[(size_t)n].clear(); sub[(size_t)n].push_back({ x, y }); closed[(size_t)n] = 0; ++n;
    }
    void Line(double x, double y) { if (n == 0) Move(x, y); else sub[(size_t)n - 1].push_back({ x, y }); }
    void Close() { if (n > 0) closed[(size_t)n - 1] = 1; }
    void Set(const std::vector<P2>& pts) { Begin(); for (size_t i = 0; i < pts.size(); ++i) i ? Line(pts[i].x, pts[i].y) : Move(pts[i].x, pts[i].y); }
};
void strokePath(Canvas& c, const Path& p, double lw, const Paint& pt) {
    for (int i = 0; i < p.n; ++i) c.StrokePoly(p.sub[(size_t)i], p.closed[(size_t)i] != 0, lw, pt);
}

// ── the pillar's glare. Line work behind the column (the far half of the
// circle, the echo rings) is dimmed across the axis by a 6-stop horizontal
// linear gradient (depth d on the axis, gone at |x - CX| >= w), so crisp lines
// never sum with the column into hard white. Paths that also reach the near
// side are cut into a far and a near part at points outside the band. ──
struct Att { double d, w; };
Paint lstyle(Canvas& c, const C3& col, double a, const Att* ca) {
    if (!ca || ca->d < 0.004) return c.Solid(rgba(col, a));
    const double d = ca->d;
    const Stop st[6] = { Sg(0, col, a), Sg(0.22, col, a * (1 - 0.5 * d)), Sg(0.4, col, a * (1 - d)),
                         Sg(0.6, col, a * (1 - d)), Sg(0.78, col, a * (1 - 0.5 * d)), Sg(1, col, a) };
    return c.LinearX(CX - ca->w, 0, CX + ca->w, 0, st, 6, kOne);
}
// the same profile at one screen x (for sprites)
inline double attAt(double x, const Att& ca) {
    if (ca.d < 0.004) return 1;
    const double s = std::fabs(x - CX) / ca.w;
    return s >= 1 ? 1 : s >= 0.56 ? 1 - 0.5 * ca.d * (1 - s) / 0.44 : s >= 0.2 ? 1 - ca.d + 0.5 * ca.d * (s - 0.2) / 0.36 : 1 - ca.d;
}
// graded line profile: wide faint halo -> thin near-white core (no crisp rim).
// wide: the outer halo's width in line widths (0: 5; the star uses 3: no mitre spikes)
const double GRADE[4][3] = { { 5.0, 0.06, 0 }, { 2.4, 0.17, 0 }, { 1.15, 0.5, 0 }, { 0.5, 0.8, 1 } };
void graded(Canvas& c, const Path& p, double lw, const C3& col, double a, double hot = 0.5, double wide = 0, const Att* ca = nullptr) {
    if (a < 0.004) return;
    const C3 core = mix(col, WHITE, hot);
    for (int i = 0; i < 4; ++i) {
        const double m = i == 0 && wide ? wide : GRADE[i][0], al = i == 0 && wide ? 0.08 : GRADE[i][1];
        strokePath(c, p, lw * m, lstyle(c, GRADE[i][2] ? core : col, al * a, ca));
    }
}
// A closed polygon (screen points, clockwise) whose far part is under the
// glare. The page strokes it as two open chains (polyChains): the far one
// from just before its leftmost vertex over the top to just after its
// rightmost (glare), the near one back (plain), cut mid-edge 3% of an edge
// from those vertices, so the butt ends meet seamlessly and every vertex keeps
// its mitre. Here it is one closed mitred strip whose edges over the top take
// the glare's paint: the cuts lie outside the glare band, where the two
// paints are the same colour, so the outline is the page's. (Split, the
// 3% end piece next to a sharp tip is shorter than the tip's inner mitre and
// would fold the strip.)
void gradedSplit(Canvas& c, const std::vector<P2>& V, double lw, const C3& col, double a, double hot, double wide, const Att& ca) {
    const int n = (int)V.size();
    if (a < 0.004 || n > 16) return;
    int iL = 0, iR = 0;
    for (int i = 1; i < n; ++i) { if (V[(size_t)i].x < V[(size_t)iL].x) iL = i; if (V[(size_t)i].x > V[(size_t)iR].x) iR = i; }
    const int m = (iR - iL + n) % n;                  // edges iL .. iR - 1 run over the top
    const C3 core = mix(col, WHITE, hot);
    const Paint* seg[16];
    for (int i = 0; i < 4; ++i) {
        const double w = i == 0 && wide ? wide : GRADE[i][0], al = i == 0 && wide ? 0.08 : GRADE[i][1];
        const C3& cc = GRADE[i][2] ? core : col;
        const Paint farP = lstyle(c, cc, al * a, &ca), nearP = c.Solid(rgba(cc, al * a));
        for (int j = 0; j < n; ++j) seg[j] = (j - iL + n) % n < m ? &farP : &nearP;
        c.StrokePoly(V, true, lw * w, nearP, false, seg);
    }
}
// the same profile on one short piece whose alpha runs k0 -> k1 along it (2-stop linear gradients)
void gradedPiece(Canvas& c, const std::vector<P2>& pts, double lw, const C3& col, double a, double k0, double k1) {
    if (a * std::max(k0, k1) < 0.004) return;
    const C3 core = mix(col, WHITE, 0.5);
    const P2 P0 = pts.front(), P1 = pts.back();
    for (int i = 0; i < 4; ++i) {
        const C3& cc = GRADE[i][2] ? core : col;
        const Stop st[2] = { Sg(0, cc, GRADE[i][1] * a * k0), Sg(1, cc, GRADE[i][1] * a * k1) };
        c.StrokePoly(pts, false, lw * GRADE[i][0], c.LinearX(P0.x, P0.y, P1.x, P1.y, st, 2, kOne));
    }
}
// filament: one moveTo + <= 3 lineTo, solid colour
inline void fil(Canvas& c, const P2* pts, int n, const C3& col, double a, double lw, bool round) {
    if (a < 0.0015 || n < 2) return;
    c.Filament(pts, n, lw, rgba(col, a), round);
}
inline void dot(Canvas& c, double x, double y, double r, const C3& col, double a) {
    if (a < 0.002 || r < 0.15) return;
    c.FillDot(x, y, r, rgba(col, a), true);
}
// drawImage of a sprite (axis-aligned, squashed only) at globalAlpha a
inline void spr(Canvas& c, int layer, double x, double y, double w, double h, double a) {
    if (!(a >= 0.004) || w < 0.3) return;
    c.Sprite(layer, x - w / 2, y - h / 2, w, h, std::min(1.0, a), false);
}
// The page's ten sprites (64x64 radial blobs): white, violet, magenta, blue,
// orange, red, yellow and the column's violet body and blue haze (stops 0,
// .2, .45, .72, 1), then the dark smoke (stops 0, .3, .6, .85, 1). Kept in
// whole 8-bit levels as the page's sprite canvases hold them: the browser
// rounds each drawn pixel up to a level, so a faint tail texel the 8-bit
// canvas holds as 0 must stay 0, or this design's many large faint sprites
// gain a few percent of light.
void BakeSprites(std::vector<float>& out) {
    const size_t base = out.size();
    const double st[5] = { 0, 0.2, 0.45, 0.72, 1 };
    const double cols[9][4][3] = {
        { { 255, 255, 255 }, { 246, 238, 255 }, { 214, 192, 255 }, { 176, 146, 255 } },   // SPR_RIT_W
        { { 232, 214, 255 }, { 176, 132, 255 }, { 132,  88, 245 }, { 100,  66, 222 } },   // SPR_RIT_V
        { { 255, 222, 250 }, { 245, 128, 226 }, { 214,  66, 190 }, { 160,  40, 150 } },   // SPR_RIT_M
        { { 222, 238, 255 }, { 134, 188, 255 }, {  76, 134, 246 }, {  46,  96, 226 } },   // SPR_RIT_B
        { { 255, 240, 210 }, { 255, 182,  92 }, { 244, 112,  44 }, { 200,  64,  26 } },   // SPR_RIT_O
        { { 255, 206, 184 }, { 255, 112,  82 }, { 222,  48,  52 }, { 156,  24,  40 } },   // SPR_RIT_R
        { { 255, 255, 242 }, { 255, 236, 186 }, { 255, 192, 112 }, { 238, 136,  64 } },   // SPR_RIT_Y
        { { 200, 170, 255 }, { 170, 128, 255 }, { 130,  88, 245 }, { 100,  66, 222 } },   // SPR_RIT_VB
        { { 160, 190, 255 }, { 120, 168, 255 }, {  76, 128, 246 }, {  46,  96, 226 } },   // SPR_RIT_HB
    };
    for (const auto& q : cols) {
        const double col[5][4] = { { q[0][0], q[0][1], q[0][2], 1 }, { q[1][0], q[1][1], q[1][2], 0.75 }, { q[2][0], q[2][1], q[2][2], 0.32 },
                                   { q[3][0], q[3][1], q[3][2], 0.08 }, { q[3][0], q[3][1], q[3][2], 0 } };
        BakeSpriteN(out, st, col, 5);
    }
    const double kst[5] = { 0, 0.3, 0.6, 0.85, 1 };
    const double k[5][4] = { { 12, 7, 20, 1 }, { 12, 7, 20, 0.72 }, { 10, 6, 18, 0.3 }, { 8, 5, 16, 0.06 }, { 8, 5, 16, 0 } };
    BakeSpriteN(out, kst, k, 5);   // SPR_RIT_K
    for (size_t i = base; i < out.size(); ++i) out[i] = (float)(RoundP(out[i] * 255.0) / 255.0);
}

// ── tabulated integrals (pure functions of t) ──
constexpr double SDT = 1.0 / 2000, IT0 = -0.05;
const int NIT = (int)std::ceil((DUR + 0.2) / SDT) + 2;
struct Integ {
    std::vector<double> A;
    template <class Fn> void Make(Fn fn) {
        A.assign((size_t)NIT, 0.0);
        for (int i = 1; i < NIT; ++i) { const double t0 = IT0 + (i - 1) * SDT; A[i] = A[i - 1] + 0.5 * (fn(t0) + fn(t0 + SDT)) * SDT; }
    }
    double operator()(double t) const {
        const double f = (t - IT0) / SDT;
        const int i = std::max(0, std::min(NIT - 2, (int)std::floor(f)));
        return A[i] + (A[i + 1] - A[i]) * (f - i);
    }
};

// ── timeline ──
constexpr double T_IGN = 1.08;                                    // the summoning moment
constexpr double T_F0 = 0.30, T_F1 = 0.72;                        // the fire runner's lap
constexpr double R0 = 214;                                        // circle radius on the disk
inline double OPEN(double t) { return sm(0, 0.1, t); }            // master envelope of the opening
inline double INH(double t) { return sm(0.97, 1.065, t) * (1 - sm(T_IGN - 0.01, T_IGN + 0.04, t)); }   // the inhale
inline double DISS(double rho) { return 1.52 + 0.38 * rho; }      // inner parts clear from the centre outward
inline double CHG(double t) { return sm(0.62, 1.02, t) * (1 - sm(T_IGN, T_IGN + 0.25, t)); }          // the charge
inline double runP(double t) { const double u = C01((t - T_F0) / (T_F1 - T_F0)); return 0.55 * u + 0.45 * u * u * (3 - 2 * u); }
inline double radiusAt(double t) {
    return R0 * (0.86 + 0.14 * eoX(t / 0.45, 3)) * (1 - 0.03 * INH(t)) * (1 + 0.035 * sm(T_IGN, T_IGN + 0.25, t)) * (1 + 0.03 * sm(1.7, 2.3, t));
}
inline double shockR(double u) { return 30 + 200 * eoX(u / 0.6, 4); }
inline double shockE(double u) { return sm(0, 0.05, u) * (1 - sm(0.12, 0.36, u)); }
double cascade(double rho, double t) {
    double s = 0;
    for (double w0 : { 0.70, 0.86 }) {
        const double u = (t - w0) / 0.24;
        if (u <= 0 || u >= 1.15) continue;
        const double rw = 1.1 - 1.25 * ein(u);
        s += std::exp(-std::pow((rho - rw) / 0.07, 2)) * sm(0, 0.1, u) * (1 - sm(0.85, 1.1, u));
    }
    return s;
}
// the rim's erasure: two soft fronts run from the far point round both sides to the near point
constexpr double T_E0 = 1.88, T_E1 = 2.17, ESW = 1.1, TH_FAR = -kPi / 2;
inline double eraseF(double t) { return -ESW + (kPi + ESW) * sm(T_E0, T_E1, t); }   // front (rad from the far point)
inline double dFar(double th) { const double d = frac((th - TH_FAR) / kTau) * kTau; return d > kPi ? kTau - d : d; }
inline double keepRim(double th, double t) { return t <= T_E0 ? 1 : sm(eraseF(t), eraseF(t) + ESW, dFar(th)); }
// brightness of the circle's line work at radius fraction rho (rim: erased instead of dissolved)
double ringLevel(double rho, double t, bool rim) {
    const double u = t - T_IGN;
    double b = (1 + 0.3 * CHG(t) + 0.8 * cascade(rho, t)) * (1 - 0.2 * INH(t));
    if (u > 0) b += 0.25 * std::exp(-std::pow((rho * R0 - shockR(u)) / 30, 2)) * shockE(u);
    b *= 1 - 0.55 * sm(T_IGN + 0.02, T_IGN + 0.36, t);           // the circle hands its light to the pillar
    if (rim) b *= 1 + 0.3 * win(T_E0 - 0.14, T_E0 - 0.02, T_E0 + 0.04, T_E0 + 0.24, t);   // a breath before it goes
    else {
        const double td = DISS(rho);
        b *= (1 + 1.5 * win(td - 0.1, td - 0.01, td + 0.01, td + 0.1, t)) * (1 - sm(td, td + 0.2, t));
    }
    return b * OPEN(t);
}

// ── the circle's parts (fixed tables) ──
// rho, hue, line width, alpha, inscription start/duration, start angle of the
// two heads; rim rings are erased, the three inner ones lift off as echoes
struct Ring { double rho, h, lw, a, t0, d, s; bool rim, hasEch; double ech; };
const Ring RINGS[7] = {
    { 1.00,  214, 2.0, 0.78, 0.14,  0.30, -kPi / 2, true,  false, 0 },
    { 0.955, 262, 1.1, 0.62, 0.19,  0.26,  kPi / 2, true,  false, 0 },
    { 0.80,  160, 1.5, 0.66, 0.12,  0.27,  0,       false, false, 0 },
    { 0.62,  204, 1.4, 0.62, 0.09,  0.24,  kPi,     false, false, 0 },
    { 0.45,  290, 1.7, 0.70, 0.07,  0.22, -kPi / 2, false, true,  0.04 },
    { 0.27,  178, 1.4, 0.66, 0.055, 0.18,  kPi / 2, false, true,  0.0 },
    { 0.13,  206, 1.3, 0.70, 0.04,  0.14,  0,       false, true,  0.08 },
};
inline double ringProg(const Ring& g, double t) { const double p = C01((t - g.t0) / g.d); return 0.4 * p + 0.6 * p * p * (3 - 2 * p); }
// a decoration d rad from its ring's start (lead: its trailing half width) is
// written in behind the ring's head: it fades in over 0.2 of the ring's
// progress once the head has passed all of it
inline double wrote(double prog, double d, double lead) { const double pd = std::min(0.985, (d + lead) / kPi); return sm(pd, std::min(1.0, pd + 0.2), prog); }
inline double echoDim(const Ring& g, double t) { return !g.hasEch ? 1 : 1 - 0.5 * sm(T_IGN + 0.02 + g.ech, T_IGN + 0.2 + g.ech, t); }
const int GORDER[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 2, 0, 3, 6, 7, 5, 1, 4 };

// ── pillar state (shared by the column, the echo rings and the motes) ──
constexpr double YTOP = 500;
struct PSt { double u, env, Hh, Lb, wf, pk; };
inline PSt pillarState(double t) {
    PSt S;
    S.u = t - T_IGN;
    S.env = sm(-0.04, 0.06, S.u) * (1 - sm(1.62, 2.1, t));
    S.Hh = 560 * eoX(S.u / 0.26, 3.0);                                                  // the rising head
    S.Lb = -60 + 380 * ein((t - 1.58) / 0.54);                                          // the lifting foot
    S.wf = (0.3 + 0.7 * eoX(S.u / 0.24, 3)) * (1 + 0.2 * win(0.02, 0.12, 0.2, 0.6, S.u)) * (1 - 0.4 * sm(1.6, 2.1, t));   // swells at the payoff
    S.pk = 1 + 0.45 * win(-0.04, 0.06, 0.18, 0.56, S.u);                                // the payoff surge
    return S;
}
// the glare the column casts on the line work behind it (see lstyle)
inline Att colAtt(double t) { const PSt S = pillarState(t); return { 0.95 * S.env * (1 - sm(1.72, 2.0, t)), std::min(76.0, 40 + 32 * S.wf) }; }
// the body stays full until it has cleared the far rim and the flames, then
// dissolves (each layer by its own top Y); the white core runs from just
// above the disk. sp: the halo swells just above the rim.
inline double colProf(double Y, double top, double sp) {
    return (0.8 + 0.2 * std::exp(-Y / 140)) * (1 + sp * win(110, 230, 300, 430, Y)) * (1 - sm(top - 170, top, Y));
}
inline double coreProf(double Y) { return sm(10, 100, Y) * (1 - sm(220, 400, Y)); }
inline double colMask(const PSt& S, double Y, bool core, double top, double sp) {
    return (1 - sm(S.Hh - 120, S.Hh, Y)) * sm(S.Lb - 50, S.Lb + 60, Y) * (core ? coreProf(Y) : colProf(Y, top, sp));
}
// the column: stacks of soft sprites. sprite, step, width, height, alpha,
// core?, x offset, top Y, share of the payoff surge, swell above the rim.
// Rows: haze, violet body, magenta, blue-left and red-right chroma edges,
// white core (wide, slim).
struct Lay { int layer; double dy, ws, hs, al; bool cr; double xo, top, pw, sp; };
const Lay LAY[7] = {
    { SPR_RIT_HB, 32, 290, 160, 0.09,  false,   0, 420, 1,    0.6 },
    { SPR_RIT_VB, 26, 200, 140, 0.12,  false,   0, 460, 0,   -0.25 },
    { SPR_RIT_M,  26, 104, 120, 0.07,  false,   0, 450, 0,   -0.3 },
    { SPR_RIT_B,  26, 124, 130, 0.13,  false, -18, 455, 0.3,  0.45 },
    { SPR_RIT_R,  26, 112, 130, 0.11,  false,  18, 455, 0.3,  0.45 },
    { SPR_RIT_W,  22,  40, 110, 0.024, true,    0,   0, 0,    0 },
    { SPR_RIT_W,  20,  14, 105, 0.036, true,    0,   0, 0,    0 },
};

// ── particle tables (fixed seed) ──
struct Inw   { double a, d, ts, b, sw; };                       // motes spiralling inward in the charge
struct Mote  { double ph, rr, v, off, sz; C3 col; double tw, f; };   // motes rising in the pillar
struct Spark { int k; double da, V, vy, life, dl, b; bool hot; };   // thrown by the flames at the summon
struct Smoke { double a, r0, dr, sz, up, life; };                // rolled out over the mat at the summon
struct Ray   { double a, m; C3 col; };                           // in-plane rays at the summon
struct Emb   { int k; double sp, h, sx, ph; };                   // flame embers, cycling until the summon
struct DMote { int i; double a, up, dr, life, dl, sz, te; };     // the rings breaking into motes
struct Data {
    bool built = false;
    Integ rot;
    double postT[8] = {};
    std::vector<std::vector<P2>> glyph[8];     // runes: marks (u along the ring, v outward), unit 7.5 design px
    std::vector<Inw> inw; std::vector<Mote> motes; std::vector<Spark> sparks; std::vector<Smoke> smoke;
    std::vector<Ray> rays; std::vector<Emb> emb; std::vector<DMote> dm;
    Path path; std::vector<P2> pts;            // per-frame scratch
} D;

inline double LIT(double t) { double s = 0; for (int k = 0; k < 8; ++k) s += sm(D.postT[k], D.postT[k] + 0.08, t); return s / 8; }

void Build() {
    if (D.built) return;
    // spins up, brakes at the summon
    D.rot.Make([](double t) { return 0.24 + 0.72 * sm(0.62, 1.04, t) - 0.8 * sm(T_IGN, T_IGN + 0.4, t); });
    // when the runner passes each flame post
    for (int k = 0; k < 8; ++k) {
        double a = T_F0 - 0.01, b = T_F1 + 0.01;
        for (int i = 0; i < 40; ++i) { const double m = (a + b) / 2; if (runP(m) < k / 8.0) a = m; else b = m; }
        D.postT[k] = k == 0 ? T_F0 : (a + b) / 2;
    }
    {
        typedef std::vector<P2> L;
        L oct;
        for (int i = 0; i <= 8; ++i) oct.push_back({ 0.75 * std::cos(i * kTau / 8), 0.75 * std::sin(i * kTau / 8) });
        D.glyph[0] = { L{ { -1, 0 }, { 0, 1 }, { 1, 0 }, { 0, -1 }, { -1, 0 } }, L{ { -0.4, 0 }, { 0.4, 0 } } };
        D.glyph[1] = { L{ { 0, -1.1 }, { 0, 1.1 } }, L{ { -0.7, 1.1 }, { -0.7, 0.3 }, { 0.7, 0.3 }, { 0.7, 1.1 } } };
        D.glyph[2] = { oct, L{ { 0, -1.2 }, { 0, 1.2 } } };
        D.glyph[3] = { L{ { -0.9, -0.9 }, { 0, 0 }, { 0.9, -0.9 } }, L{ { -0.9, 0.15 }, { 0, 1.05 }, { 0.9, 0.15 } } };
        D.glyph[4] = { L{ { -0.9, -0.8 }, { 0.9, -0.8 }, { 0, 0.9 }, { -0.9, -0.8 } }, L{ { -0.9, 1.15 }, { 0.9, 1.15 } } };
        D.glyph[5] = { L{ { -0.8, -1 }, { 0.8, -1 }, { -0.8, 1 }, { 0.8, 1 } } };
        D.glyph[6] = { L{ { 0, -1.1 }, { 0, 1.1 } }, L{ { -0.75, -0.4 }, { 0.75, -0.4 } }, L{ { -0.75, 0.4 }, { 0.75, 0.4 } } };
        D.glyph[7] = { L{ { -0.8, -1 }, { 0, 1 }, { 0.8, -1 } }, L{ { -0.45, -0.2 }, { 0.45, -0.2 } } };
    }
    Mul rnd(4407);
    for (int i = 0; i < 64; ++i) {
        Inw m;
        m.d = 0.17 + 0.12 * rnd();
        m.a = rnd() * kTau;
        m.ts = 0.62 + (T_IGN - 0.01 - m.d - 0.62) * rnd();
        m.b = 0.5 + 0.5 * rnd();
        m.sw = 1.6 + 1.4 * rnd();
        D.inw.push_back(m);
    }
    for (int i = 0; i < 96; ++i) {
        const double r = rnd();
        Mote m;
        m.ph = rnd() * kTau;
        m.rr = 6 + 56 * std::pow(rnd(), 0.8);
        m.v = 170 + 230 * rnd();
        m.off = rnd();
        m.sz = 0.7 + 1.5 * rnd();
        m.col = r < 0.35 ? PALEV : r < 0.6 ? VIOLET : r < 0.8 ? MAG : BLUE;
        m.tw = rnd() * kTau;
        m.f = 2.5 + 3.5 * rnd();
        D.motes.push_back(m);
    }
    for (int i = 0; i < 56; ++i) {
        Spark s;
        s.k = i % 8;
        s.da = (rnd() - 0.5) * 0.35;
        s.V = 70 + 170 * rnd();
        s.vy = 90 + 220 * rnd();
        s.life = 0.28 + 0.22 * rnd();
        s.dl = 0.03 * rnd();
        s.b = 0.5 + 0.5 * rnd();
        s.hot = rnd() < 0.3;
        D.sparks.push_back(s);
    }
    for (int i = 0; i < 14; ++i) {
        Smoke s;
        s.a = (i + rnd() * 0.7) / 14 * kTau;
        s.r0 = 0.4 + 0.3 * rnd();
        s.dr = 0.25 + 0.35 * rnd();
        s.sz = 0.7 + 0.6 * rnd();
        s.up = 20 + 40 * rnd();
        s.life = 0.7 + 0.4 * rnd();
        D.smoke.push_back(s);
    }
    for (int i = 0; i < 10; ++i) {
        Ray q;
        q.a = (i + 0.5 * rnd()) / 10 * kTau;
        q.m = 0.6 + 0.4 * rnd();
        q.col = i % 3 == 0 ? BLUE : i % 3 == 1 ? MAG : VIOLET;
        D.rays.push_back(q);
    }
    for (int k = 0; k < 8; ++k)
        for (int e = 0; e < 6; ++e) {
            Emb m;
            m.k = k;
            m.sp = 1.3 + 0.9 * rnd();
            m.h = rnd();
            m.sx = rnd() * 2 - 1;
            m.ph = rnd() * kTau;
            D.emb.push_back(m);
        }
    // inner rings break into motes at DISS; rim rings as the erasure front passes
    for (int gi = 0; gi < 7; ++gi) {
        const Ring& g = RINGS[gi];
        const int n = (int)RoundP(10 + 34 * g.rho);
        for (int j = 0; j < n; ++j) {
            DMote m;
            m.i = gi;
            m.a = (j + 0.7 * rnd()) / n * kTau;
            m.up = 25 + 55 * rnd();
            m.dr = (rnd() - 0.3) * 14;
            m.life = 0.24 + 0.1 * rnd();
            m.dl = 0.05 * rnd();
            m.sz = 0.8 + 0.9 * rnd();
            m.te = 0;
            if (g.rim) {
                m.life = 0.15 + 0.06 * rnd();
                m.dl = 0.02 * rnd();
                m.up = 18 + 40 * rnd();
                // when the front's middle passes it
                const double goal = (dFar(m.a) + 0.6 * ESW) / (kPi + ESW);
                double lo = T_E0, hi = T_E1;
                for (int q = 0; q < 40; ++q) { const double mm = (lo + hi) / 2; if (sm(T_E0, T_E1, mm) < goal) lo = mm; else hi = mm; }
                m.te = (lo + hi) / 2;
            }
            D.dm.push_back(m);
        }
    }
    D.built = true;
}

// ── layers ──
void drawDark(Canvas& c, double t) {
    // a soft shadow pools under the circle while it charges (source-over occlusion, peak ~0.22)
    const double dk = 0.19 * sm(0.3, 0.95, t) * (1 - sm(1.55, 2.2, t)) * (1 + 0.15 * INH(t));
    if (dk > 0.003) {
        const Ell E = circEll(R0 * 1.3);
        c.blend = BL_OVER;
        const Stop st[4] = { Sg(0, DARK, dk * 0.85), Sg(0.45, DARK, dk), Sg(0.75, DARK, dk * 0.5), Sg(1, DARK, 0) };
        ellGlow(c, E.x, E.y, E.a, E.b, st, 4);
    }
    // smoke rolling out over the mat
    const double u = t - T_IGN;
    if (u > 0) {
        c.blend = BL_OVER;
        for (const Smoke& s : D.smoke) {
            const double v = u / s.life;
            if (v >= 1) continue;
            const double r = R0 * (s.r0 + s.dr * eoX(v, 2.5));
            const P3 P = pp(r, s.a, s.up * v);
            const double sz = (50 + 62 * eoX(v, 2)) * s.sz * P.f;
            spr(c, SPR_RIT_K, P.x, P.y, sz, sz * 0.62, 0.24 * sm(0, 0.12, v) * (1 - sm(0.3, 1, v)));
        }
    }
    c.blend = BL_LIGHTER;
}
void ringPath(Path& P, double r, double th0, double th1, int n) {
    P.Begin();
    for (int i = 0; i <= n; ++i) { const P3 q = pp(r, th0 + (th1 - th0) * i / n); i ? P.Line(q.x, q.y) : P.Move(q.x, q.y); }
}
// a rim ring while it is being erased: the kept arc (round the near point) as
// one path, the two soft fronts as short pieces whose alpha runs along them
void rimErased(Canvas& c, double r, double lw, const C3& col, double L, double t) {
    const double F = eraseF(t), dk = std::max(0.0, F + ESW);
    if (dk < kPi) {
        ringPath(D.path, r, TH_FAR + dk, TH_FAR + kTau - dk, std::max(4, (int)std::ceil((kTau - 2 * dk) / kTau * 150)));
        graded(c, D.path, lw, col, L);
    }
    const double d0 = std::max(0.0, F), d1 = std::min(kPi, dk);
    if (d1 <= d0) return;
    const int ns = std::max(1, (int)std::ceil((d1 - d0) / (kTau / 44)));
    for (int si = 0; si < 2; ++si) {
        const double sg = si ? -1 : 1;
        for (int j = 0; j < ns; ++j) {
            const double a0 = d0 + (d1 - d0) * j / ns, a1 = d0 + (d1 - d0) * (j + 1) / ns, k0 = sm(F, F + ESW, a0), k1 = sm(F, F + ESW, a1);
            if (k1 < 0.003) continue;
            std::vector<P2>& pts = D.pts;
            pts.clear();
            for (int i = 0; i <= 3; ++i) { const P3 q = pp(r, TH_FAR + sg * (a0 + (a1 - a0) * i / 3)); pts.push_back({ q.x, q.y }); }
            gradedPiece(c, pts, lw, col, L, k0, k1);
        }
    }
}
// the angular distance of th from a ring's start, both ways round
inline double fromStart(double th, double s) { return std::fabs(frac((th - s) / kTau + 0.5) - 0.5) * kTau; }
void drawCircle(Canvas& c, double t) {
    const double R = radiusAt(t), rot = D.rot(t), hd = 10 * std::sin(1.7 * t), op = OPEN(t);
    const Att CA = colAtt(t), CAR = { CA.d * (1 - sm(1.6, 1.86, t)), CA.w };   // the rim's glare is gone before its erasure
    Path& P = D.path;
    // the seed: a small soft light at the centre before anything is written
    const double sd = sm(0, 0.12, t) * (1 - sm(0.22, 0.55, t));
    if (sd > 0.003) {
        const Ell E = circEll(40);
        const Stop st[4] = { Sg(0, WHITE, 0.4 * sd), Sg(0.2, PALEV, 0.2 * sd), Sg(0.5, VIOLET, 0.07 * sd), Sg(1, VIOLET, 0) };
        ellGlow(c, E.x, E.y, E.a, E.b, st, 4);
    }
    // body: faint violet glow lying in the disk, warm rim glow once the fire is lit
    const double ug = sm(0.05, 0.45, t) * (1 + 0.7 * CHG(t)) * (1 - 0.6 * sm(T_IGN - 0.02, T_IGN + 0.25, t)) * (1 - sm(1.6, 2.15, t));
    if (ug > 0.003) {
        const Ell E = circEll(R * 0.92);
        const Stop st[4] = { Sg(0, PALEV, 0.06 * ug), Sg(0.35, VIOLET, 0.07 * ug), Sg(0.75, BLUE, 0.045 * ug), Sg(1, BLUE, 0) };
        ellGlow(c, E.x, E.y, E.a, E.b, st, 4);
    }
    const double lit = runP(t), fireG = (0.3 + 0.7 * lit) * sm(T_F0, T_F0 + 0.1, t) * (1 + 0.3 * CHG(t)) * (1 - sm(T_IGN + 0.05, T_IGN + 0.45, t));
    if (fireG > 0.003) ringBand(c, R * 1.0, 16, { 236, 84, 120 }, 0.13 * fireG);
    // cascade waves: soft bands rolling inward
    for (double w0 : { 0.70, 0.86 }) {
        const double v = (t - w0) / 0.24;
        if (v <= 0 || v >= 1) continue;
        const double rw = 1.1 - 1.25 * ein(v);
        if (rw > 0.06) ringBand(c, R * rw, 9, { 190, 160, 255 }, 0.22 * sm(0, 0.12, v) * (1 - sm(0.75, 1, v)));
    }
    // release wave: a soft band runs outward with the clearing, each ring flares as it passes
    {
        const double v = (t - DISS(0) + 0.02) / 0.42;
        if (v > 0 && v < 1) ringBand(c, R * (0.02 + v * 0.98), 8, { 200, 176, 255 }, 0.11 * sm(0, 0.1, v) * (1 - sm(0.75, 1, v)));
    }
    // rings, drawn by two light heads that sweep round and meet
    for (int gi = 0; gi < 7; ++gi) {
        const Ring& g = RINGS[gi];
        const double prog = ringProg(g, t);
        if (prog <= 0) continue;
        // the two innermost rings stand in the column's foot: dimmed whole; the others: far half dimmed
        const bool inner = g.rho < 0.3;
        const Att* ca = inner ? nullptr : g.rim ? &CAR : &CA;
        const double L = ringLevel(g.rho, t, g.rim) * g.a * echoDim(g, t) * (inner ? 1 - 0.85 * CA.d : 1);
        if (L < 0.004) continue;
        const double r = R * g.rho, span = kPi * prog;
        const C3 col = hue(g.h + hd, 0.66);
        if (g.rim && t > T_E0) rimErased(c, r, g.lw, col, L, t);
        else if (prog >= 0.9999 && ca && ca->d >= 0.004) {
            const int n = (int)std::ceil(20 + 55 * g.rho);     // cut at the left/right extremes, |x - CX| >= 96 > w
            ringPath(P, r, -kPi, 0, n); graded(c, P, g.lw, col, L, 0.5, 0, ca);
            ringPath(P, r, 0, kPi, n); graded(c, P, g.lw, col, L);
        } else {
            const int n = std::max(6, (int)std::ceil((40 + 110 * g.rho) * prog));
            P.Begin();
            for (int i = 0; i <= n; ++i) { const P3 q = pp(r, g.s - span + 2 * span * i / n); i ? P.Line(q.x, q.y) : P.Move(q.x, q.y); }
            if (prog >= 0.9999) P.Close();
            graded(c, P, g.lw, col, L);
        }
        if (prog < 1) {
            const double ha = 0.85 * (1 - sm(0.9, 1, prog)) * sm(0, gi == 6 ? 0.2 : 0.08, prog) * op;
            for (int si = 0; si < 2; ++si) { const P3 q = pp(r, g.s + (si ? 1 : -1) * span); spr(c, SPR_RIT_W, q.x, q.y, 13 * q.f, 10 * q.f, ha); }
        }
        const double tc = g.t0 + g.d, cg = win(tc - 0.03, tc, tc + 0.02, tc + 0.14, t) * op;
        if (cg > 0.01) { const P3 q = pp(r, g.s + kPi); spr(c, SPR_RIT_W, q.x, q.y, 24 * q.f, 16 * q.f, 0.7 * cg); }
    }
    // ticks between the two outer rings: written in behind the outer ring's heads, erased with the rim
    {
        const Ring& g = RINGS[0];
        const double prog = ringProg(g, t), L = ringLevel(0.98, t, true) * 0.55;
        if (prog > 0 && L > 0.004) {
            const double span = kPi * prog;
            const C3 col = hue(214 + hd, 0.7);
            double grp[2][36], part[36][2]; int ng[2] = { 0, 0 }, np = 0;
            for (int i = 0; i < 36; ++i) {
                const double th = i / 36.0 * kTau + rot, d = fromStart(th, g.s);
                if (d > span) continue;
                const double k = keepRim(th, t) * wrote(prog, d, 0);
                if (k < 0.003) continue;
                if (k >= 0.999) { const int s = std::sin(th) < 0 ? 0 : 1; grp[s][ng[s]++] = th; }
                else { part[np][0] = th; part[np][1] = k; ++np; }
            }
            auto tick = [&](double th) { const P3 A = pp(R * 0.958, th), B = pp(R * 0.997, th); P.Move(A.x, A.y); P.Line(B.x, B.y); };
            for (int s = 0; s < 2; ++s)
                if (ng[s]) { P.Begin(); for (int i = 0; i < ng[s]; ++i) tick(grp[s][i]); graded(c, P, 1.2, col, L, 0.5, 0, s ? nullptr : &CAR); }
            for (int i = 0; i < np; ++i) {
                P.Begin(); tick(part[i][0]);
                graded(c, P, 1.2, col, L * part[i][1], 0.5, 0, std::sin(part[i][0]) < 0 ? &CAR : nullptr);
            }
        }
    }
    // rim beads: magenta points on the outer ring that brighten as the flames are lit
    {
        const Ring& g = RINGS[0];
        const double prog = ringProg(g, t), L = ringLevel(1, t, true) * (0.3 + 0.7 * LIT(t)) * (1 + 0.3 * CHG(t));
        if (prog > 0 && L > 0.01) {
            const double span = kPi * prog;
            for (int i = 0; i < 24; ++i) {
                const double th = (i + 0.5) / 24 * kTau + rot, d = fromStart(th, g.s);
                if (d > span) continue;
                const double k = keepRim(th, t) * wrote(prog, d, 0.04);
                if (k < 0.01) continue;
                const P3 q = pp(R, th);
                spr(c, SPR_RIT_M, q.x, q.y, 11 * q.f, 11 * q.f * std::max(ASP, 0.8), 0.7 * L * k * (std::sin(th) < 0 ? attAt(q.x, CAR) : 1));
            }
        }
    }
    // erasure glints: dim heads that carry the rim's light away, meeting at the near point
    {
        const double ge = win(T_E0, T_E0 + 0.06, T_E1 - 0.1, T_E1 + 0.01, t);
        if (ge > 0.003) {
            const double dg = std::min(kPi, std::max(0.0, eraseF(t) + 0.32 * ESW)), mg = 1 - 0.45 * sm(kPi - 0.35, kPi, dg);
            for (int si = 0; si < 2; ++si) {
                const P3 q = pp(R, TH_FAR + (si ? -1 : 1) * dg);
                spr(c, SPR_RIT_W, q.x, q.y, 12 * q.f, 9 * q.f, 0.42 * ge * mg);
                spr(c, SPR_RIT_V, q.x, q.y, 34 * q.f, 24 * q.f, 0.22 * ge * mg);
            }
        }
    }
    // runes: light one by one round the band
    {
        const double L0 = ringLevel(0.875, t, false);
        for (int k = 0; k < 16; ++k) {
            const double tg = 0.22 + 0.016 * k, ga = sm(tg, tg + 0.09, t);
            if (ga <= 0) continue;
            const double L = L0 * ga * (0.62 + 0.9 * win(tg, tg + 0.04, tg + 0.06, tg + 0.22, t));
            if (L < 0.004) continue;
            const double th = -kPi / 2 + k * kTau / 16 - rot * 0.8, rr = R * 0.876, s = 7.5 * R / R0;
            P.Begin();
            for (const std::vector<P2>& line : D.glyph[GORDER[k]])
                for (size_t i = 0; i < line.size(); ++i) {
                    const P3 q = pp(rr + line[i].y * s, th + line[i].x * s / rr);
                    i ? P.Line(q.x, q.y) : P.Move(q.x, q.y);
                }
            graded(c, P, 1.15, hue(160 + hd, 0.66), L * 0.85, 0.45, 0, std::sin(th) < 0 ? &CA : nullptr);
        }
    }
    // teeth pointing inward, written in behind their ring's heads
    {
        const Ring& g = RINGS[3];
        const double prog = ringProg(g, t), L = ringLevel(0.56, t, false) * 0.5;
        if (prog > 0 && L > 0.004) {
            const double span = kPi * prog, trot = rot * 0.6;
            const C3 col = hue(266 + hd, 0.7);
            double grp[2][12], part[12][2]; int ng[2] = { 0, 0 }, np = 0;
            for (int i = 0; i < 12; ++i) {
                const double th = i / 12.0 * kTau + trot, d = fromStart(th, g.s);
                if (d > span) continue;
                const double k = wrote(prog, d, 0.1);
                if (k < 0.003) continue;
                if (k >= 0.999) { const int s = std::sin(th) < 0 ? 0 : 1; grp[s][ng[s]++] = th; }
                else { part[np][0] = th; part[np][1] = k; ++np; }
            }
            auto tooth = [&](double th) {
                const P3 A = pp(R * 0.615, th - 0.1), B = pp(R * 0.5, th), C2 = pp(R * 0.615, th + 0.1);
                P.Move(A.x, A.y); P.Line(B.x, B.y); P.Line(C2.x, C2.y);
            };
            for (int s = 0; s < 2; ++s)
                if (ng[s]) { P.Begin(); for (int i = 0; i < ng[s]; ++i) tooth(grp[s][i]); graded(c, P, 1.2, col, L, 0.5, 0, s ? nullptr : &CA); }
            for (int i = 0; i < np; ++i) { P.Begin(); tooth(part[i][0]); graded(c, P, 1.2, col, L * part[i][1]); }
        }
    }
    // square, traced edge by edge (whole: far and near chains, the far one under the glare)
    {
        const double q = 4 * sm(0.17, 0.38, t), L = ringLevel(0.4, t, false) * 0.55;
        if (q > 0 && L > 0.004) {
            const double srot = -rot * 0.5;
            const C3 col = hue(192 + hd, 0.68);
            if (q >= 4 && CA.d >= 0.004) {
                std::vector<P2>& V = D.pts;
                V.clear();
                for (int i = 0; i < 4; ++i) { const P3 v = pp(R * 0.45, srot + i * kPi / 2); V.push_back({ v.x, v.y }); }
                // corners reach |x - CX| >= 68: a narrower glare keeps the cuts outside it
                gradedSplit(c, V, 1.4, col, L, 0.5, 0, { CA.d, std::min(CA.w, 62.0) });
            } else {
                P.Begin();
                for (int i = 0; i <= (int)std::ceil(q); ++i) {
                    const double e = std::min((double)i, q);
                    const int i0 = (int)std::floor(e);
                    const double fr = e - i0;
                    const P3 A = pp(R * 0.45, srot + i0 * kPi / 2), B = pp(R * 0.45, srot + (i0 + 1) * kPi / 2);
                    const double x = A.x + (B.x - A.x) * fr, y = A.y + (B.y - A.y) * fr;
                    i ? P.Line(x, y) : P.Move(x, y);
                }
                graded(c, P, 1.4, col, L);
            }
        }
    }
    // 8-point star, traced along its outline, with a faint gold fill that warms
    // in the charge; its white core cools at the summon
    {
        const double uu = C01((t - 0.15) / 0.3), q = 16 * (0.6 * uu + 0.4 * uu * uu * (3 - 2 * uu)), L = ringLevel(0.3, t, false) * (0.62 + 0.22 * CHG(t));
        const double hot = 0.55 - 0.4 * sm(T_IGN - 0.06, T_IGN + 0.08, t);
        const C3 col = hue(46 + hd * 0.5, 0.7);
        if (q > 0 && L > 0.004) {
            const double srot = rot * 1.15;
            auto V = [&](int i) { return pp(R * (i % 2 ? 0.19 : 0.41), srot + (double)i / 16 * kTau); };
            if (q >= 16) {
                std::vector<P2>& VV = D.pts;
                VV.clear();
                for (int i = 0; i < 16; ++i) { const P3 v = V(i); VV.push_back({ v.x, v.y }); }
                const double fa = (0.04 + 0.12 * CHG(t)) * L * sm(0.45, 0.56, t) * (1 - sm(T_IGN - 0.04, T_IGN + 0.08, t));   // spent at the summon
                if (fa > 0.002) c.FillPoly(VV, { CX, CY }, c.Solid(rgba(GOLDC, fa)));
                if (CA.d >= 0.004) gradedSplit(c, VV, 1.45, col, L, hot, 3, CA);   // cuts next to the outer tips at |x - CX| >= 80
                else { P.Set(VV); P.Close(); graded(c, P, 1.45, col, L, hot, 3); }
            } else {
                P.Begin();
                double hx = 0, hy = 0;
                for (int i = 0; i <= (int)std::ceil(q); ++i) {
                    const double e = std::min((double)i, q);
                    const int i0 = (int)std::floor(e);
                    const double fr = e - i0;
                    const P3 A = V(i0), B = V(i0 + 1);
                    hx = A.x + (B.x - A.x) * fr; hy = A.y + (B.y - A.y) * fr;
                    i ? P.Line(hx, hy) : P.Move(hx, hy);
                }
                graded(c, P, 1.45, col, L, hot, 3);
                spr(c, SPR_RIT_Y, hx, hy, 14, 11, 0.8 * sm(0, 0.5, q) * (1 - sm(14.6, 16, q)) * op);   // the tracing head fades as the outline closes
            }
        }
    }
}
void drawDissolve(Canvas& c, double t) {
    if (t < 1.5) return;
    const double R = radiusAt(t), rot = D.rot(t), hd = 10 * std::sin(1.7 * t);
    for (const DMote& m : D.dm) {
        const Ring& g = RINGS[m.i];
        const double t0 = g.rim ? m.te : DISS(g.rho), v = (t - t0 - m.dl) / m.life;
        if (v <= 0 || v >= 1) continue;
        const P3 q = pp(R * g.rho + m.dr * eoX(v, 2), g.rim ? m.a : m.a + rot * 0.3, m.up * eoX(v, 2));
        const double a = g.a * 0.75 * sm(0, 0.12, v) * (1 - sm(0.35, 1, v)) * echoDim(g, t);
        dot(c, q.x, q.y, m.sz * 1.9 * q.f, mix(hue(g.h + hd, 0.68), WHITE, 0.35), a);
    }
}
// a flame standing on the rim: screen-vertical, scaled by the perspective f
void flame(Canvas& c, double X, double Y, double f, double size, double inten, double pop, double seed, double t) {
    if (inten < 0.003) return;
    const double fl = 1 + 0.12 * std::sin(kTau * 5.1 * t + seed) + 0.07 * std::sin(kTau * 7.9 * t + seed * 2.3);
    const double sw = std::sin(kTau * 3.3 * t + seed * 1.3);
    const double h = size * f * fl, w = size * f * 0.5 * (1 + 0.25 * pop);
    spr(c, SPR_RIT_O, X, Y - h * 0.06, w * 3.8, w * 3.8 * ASP, 0.4 * inten);   // light pooled on the disk
    spr(c, SPR_RIT_R, X + sw * w * 0.06, Y - h * 0.32, w * 1.7, h * 1.15, 0.62 * inten);
    spr(c, SPR_RIT_O, X + sw * w * 0.1, Y - h * 0.34, w * 1.15, h * 0.95, 0.72 * inten);
    spr(c, SPR_RIT_M, X + sw * w * 0.24, Y - h * 0.74, w * 0.7, h * 0.6, 0.4 * inten);
    spr(c, SPR_RIT_Y, X, Y - h * 0.2, w * 0.58, h * 0.5, 0.62 * inten);
}
void drawFire(Canvas& c, double t) {
    if (t < T_F0 - 0.02) return;
    const double R = radiusAt(t) * 1.012, rotF = 0.6 * D.rot(t), TH0 = -kPi / 2, p = runP(t), u = t - T_IGN;
    const double hr = sm(T_F0 - 0.02, T_F0 + 0.03, t) * (1 - sm(T_F1 - 0.03, T_F1 + 0.07, t));
    const double cf = win(T_F1 - 0.04, T_F1, T_F1 + 0.03, T_F1 + 0.22, t);
    const double fireL = (1 + 0.25 * sm(0.7, 1.0, t)) * (1 - 0.2 * INH(t)) * (1 - sm(T_IGN + 0.04, T_IGN + 0.34, t));
    const Att CA = colAtt(t);                                     // the pillar's glare on the far rim's fire
    auto isFar = [](double th) { return std::sin(th) < 0; };
    // the ring of fire left behind the runner
    if (fireL > 0.003) {
        const int NB = 24;
        for (int j = 0; j < NB; ++j) {
            const double q0 = (double)j / NB, q1 = std::min(p, (double)(j + 1) / NB);
            if (q1 <= q0) break;
            const double qc = (q0 + q1) / 2, behind = p - qc;
            const Att* ca = isFar(TH0 + rotF + kTau * qc) ? &CA : nullptr;
            const double a = fireL * (0.42 + 0.95 * std::exp(-behind / 0.07) * hr + 0.4 * cf) * (0.86 + 0.14 * std::sin(kTau * 4.3 * t + j * 2.1));
            std::vector<P2>& pts = D.pts;
            pts.clear();
            for (int i = 0; i <= 5; ++i) { const P3 q = pp(R, TH0 + rotF + kTau * (q0 + (q1 - q0) * i / 5)); pts.push_back({ q.x, q.y }); }
            c.StrokePoly(pts, false, 9, lstyle(c, { 245, 90, 50 }, 0.12 * a, ca));
            c.StrokePoly(pts, false, 3.4, lstyle(c, ORANGE, 0.34 * a, ca));
            c.StrokePoly(pts, false, 1.3, lstyle(c, { 255, 226, 170 }, 0.58 * a, ca));
        }
        // small tongues along the ring of fire
        for (int k = 0; k < 24; ++k) {
            const double q = (k + 0.5) / 24;
            if (q > p) break;
            const double ti = sm(q, q + 0.04, p), th = TH0 + rotF + kTau * q;
            const P3 P = pp(R, th);
            const double fl = 0.75 + 0.25 * std::sin(kTau * 4.7 * t + k * 1.7) + 0.12 * std::sin(kTau * 7.3 * t + k * 2.9);
            const double hh = (14 + 5 * std::sin(k * 2.3)) * P.f * fl, a = fireL * ti * (0.6 + 0.5 * std::exp(-(p - q) / 0.07) * hr) * (isFar(th) ? attAt(P.x, CA) : 1);
            spr(c, SPR_RIT_O, P.x, P.y - hh * 0.4, hh * 0.55, hh * 1.1, 0.5 * a);
            spr(c, SPR_RIT_Y, P.x, P.y - hh * 0.25, hh * 0.26, hh * 0.5, 0.5 * a);
        }
    }
    // the runner's head
    if (hr > 0.003 && p < 1) {
        const P3 P = pp(R, TH0 + rotF + kTau * p);
        spr(c, SPR_RIT_O, P.x, P.y - 6 * P.f, 48 * P.f, 38 * P.f, 0.8 * hr);
        spr(c, SPR_RIT_Y, P.x, P.y - 8 * P.f, 16 * P.f, 22 * P.f, 0.95 * hr);
        spr(c, SPR_RIT_W, P.x, P.y - 5 * P.f, 7 * P.f, 8 * P.f, 0.9 * hr);
    }
    // flame posts: lit as the runner passes, beat at the closing flare, swell in
    // the charge, flare briefly at the summon (a ~0.08 s ramp), die (dimmed behind the column)
    const double ipop = win(-0.04, 0.06, 0.07, 0.24, u);
    for (int k = 0; k < 8; ++k) {
        const double tk = D.postT[k], lit = sm(tk, tk + 0.07, t);
        if (lit <= 0) continue;
        const double pop = win(tk - 0.005, tk + 0.02, tk + 0.05, tk + 0.2, t) + 0.5 * cf, th = TH0 + rotF + k * kTau / 8;
        const P3 P = pp(R, th);
        const double inten = (lit * std::max(fireL, 0.0) * (1 + 0.3 * pop) + ipop * 0.35) * (isFar(th) ? attAt(P.x, CA) : 1);
        flame(c, P.x, P.y, P.f, 42 * (1 + 0.12 * std::sin(k * 1.7)) * (1 + 0.15 * CHG(t) + 0.45 * pop + 0.3 * ipop) * (1 - 0.2 * INH(t)),
              std::min(1.1, inten), pop + ipop, k * 1.7, t);
    }
    // embers rising from the posts (they stop at the summon: the sparks take over)
    const double ee = 1 - sm(T_IGN - 0.02, T_IGN + 0.12, t);
    if (ee > 0.003)
        for (const Emb& e : D.emb) {
            const double tk = D.postT[e.k];
            if (t < tk) continue;
            const double lt = frac((t - tk) * e.sp + e.h);
            const P3 P = pp(R, TH0 + rotF + e.k * kTau / 8);
            const double a = sm(tk, tk + 0.1, t) * ee * (1 - lt) * sm(0, 0.12, lt) * 0.75;
            const double x = P.x + (e.sx * 10 * lt + std::sin(lt * 7 + e.ph) * 3.5) * P.f, y = P.y - (10 + 58 * lt) * P.f;
            dot(c, x, y, (2.6 - 1.2 * lt) * P.f, mix(AMBER, EMBER, lt), a);
        }
}
// charge: motes spiral inward off the rim, carrying the fire's light to the centre
void drawInflow(Canvas& c, double t) {
    if (t < 0.62 || t > T_IGN + 0.02) return;
    const double R = radiusAt(t), rot = 0.6 * D.rot(t);
    for (const Inw& m : D.inw) {
        const double v = (t - m.ts) / m.d;
        if (v <= 0 || v >= 1) continue;
        auto pos = [&](double vv) { vv = C01(vv); const double r = R * (1 - 0.96 * std::pow(vv, 1.6)); return pp(r, m.a + rot + m.sw * vv * vv); };
        const P3 B0 = pos(v), B1 = pos(v - 0.035), B2 = pos(v - 0.07), B3 = pos(v - 0.105);
        const P2 A0 = { B0.x, B0.y }, A1 = { B1.x, B1.y }, A2 = { B2.x, B2.y }, A3 = { B3.x, B3.y };
        const double f0 = B0.f;
        const C3 col = v < 0.5 ? mix(ORANGE, MAG, v / 0.5) : mix(MAG, PALEV, (v - 0.5) / 0.5);
        const double a = m.b * sm(0, 0.15, v) * (1 - sm(0.82, 1, v)) * 0.95;
        // tapered trail in two filaments (each <= 38 px)
        auto cl = [](const P2& A, const P2& B) {
            const double L = std::hypot(A.x - B.x, A.y - B.y);
            if (L <= 19) return B;
            const double k = 19 / L;
            return P2{ A.x + (B.x - A.x) * k, A.y + (B.y - A.y) * k };
        };
        const P2 Q1 = cl(A0, A1), Q2 = cl(Q1, A2), Q3 = cl(Q2, A3);
        const P2 f1[2] = { Q3, Q2 }, f2[3] = { Q2, Q1, A0 };
        fil(c, f1, 2, col, a * 0.14, 1.0 * f0, true);
        fil(c, f2, 3, col, a * 0.32, 1.3 * f0, true);
        dot(c, A0.x, A0.y, 2.6 * f0, col, a * 0.8);
    }
}
void drawCore(Canvas& c, double t) {
    const double u = t - T_IGN;
    // hot point in the eye of the circle: grows in the charge, tightens on the inhale
    const double cw = sm(0.55, 1.0, t) * (1 - sm(T_IGN, T_IGN + 0.1, t));
    if (cw > 0.003) {
        const double rc = (7 + 15 * sm(0.6, 1.0, t)) * (1 - 0.35 * INH(t)), ci = cw * (0.55 + 0.45 * INH(t));
        const Ell E = circEll(rc * 2.2);
        const Stop s1[4] = { Sg(0, WHITE, 0.5 * ci), Sg(0.18, PALEV, 0.32 * ci), Sg(0.45, VIOLET, 0.12 * ci), Sg(1, VIOLET, 0) };
        ellGlow(c, E.x, E.y, E.a, E.b, s1, 4);
        const Ell E2 = circEll(60);
        const Stop s2[3] = { Sg(0, { 200, 170, 255 }, 0.12 * cw), Sg(0.5, { 150, 110, 240 }, 0.05 * cw), Sg(1, { 120, 80, 220 }, 0) };
        ellGlow(c, E2.x, E2.y, E2.a, E2.b, s2, 3);
    }
    // anticipation: a thread of light flickers up from the centre
    const double pre = sm(0.8, 1.02, t) * (1 - sm(T_IGN - 0.005, T_IGN + 0.05, t));
    if (pre > 0.003) {
        const double hp = 40 + 110 * sm(0.82, 1.06, t), fk = 1 + 0.18 * std::sin(kTau * 9 * t) + 0.1 * std::sin(kTau * 13 * t + 1);
        for (double Y = 6; Y <= hp; Y += 10) {
            const P3 P = pj(0, Y, 0);
            spr(c, SPR_RIT_W, P.x, P.y, 6 * P.f, 44 * P.f, pre * 0.18 * fk * (1 - Y / (hp + 14)) * (1 + 0.3 * INH(t)));
        }
    }
    if (u <= -0.05) return;
    // the summon on the disk: a flash that clears from the middle, leaving as a ring
    const double fl2 = sm(-0.05, 0.04, u) * std::exp(-std::max(0.0, u - 0.04) / 0.11) * (1 - sm(0.2, 0.45, u));
    if (fl2 > 0.002) {
        const double cen = 1 - 0.95 * sm(0.01, 0.11, u);
        const Ell E = circEll(60 + 180 * eoX(u / 0.25, 3));
        const Stop st[5] = { Sg(0, WHITE, 0.15 * fl2 * cen), Sg(0.2, PALEV, 0.12 * fl2 * cen), Sg(0.42, VIOLET, 0.1 * fl2), Sg(0.7, MAG, 0.05 * fl2), Sg(1, MAG, 0) };
        ellGlow(c, E.x, E.y, E.a, E.b, st, 5);
    }
    // shock bands crossing the rings (the outer one gone before it leaves the
    // circle; a violet, barely white peak: where it passes behind the column it must not clip)
    if (u > 0) {
        const double e1 = shockE(u);
        if (e1 > 0.002) ringBand(c, shockR(u), 5 + 18 * C01(u / 0.5), { 200, 176, 255 }, 0.2 * e1, 0, 0.12);
        const double R2 = 20 + 190 * eoX((u - 0.04) / 0.9, 3.5), e2 = sm(0.04, 0.1, u) * (1 - sm(0.2, 0.55, u));
        if (e2 > 0.002) ringBand(c, R2, 4 + 12 * C01(u / 0.7), { 236, 120, 220 }, 0.13 * e2);
    }
    // soft rays lying in the disk
    const double us = u / 0.45, es = sm(0, 0.12, us) * (1 - sm(0.22, 0.85, us));
    if (es > 0.002) {
        const double rr = D.rot(t) * 0.4;
        const Att CA = colAtt(t);
        for (const Ray& k : D.rays) {
            const double L = (50 + 140 * eoX(us, 3.5)) * k.m, r0 = 10 + 22 * eoX(us, 3), th = k.a + rr;
            const double at = std::sin(th) < 0 ? attAt(pp(r0 + L * 0.4, th).x, CA) : 1;   // a ray behind the column is under its glare
            planeStreak(c, r0, r0 + L, th, 7, k.col, 0.16 * es * at);
            planeStreak(c, r0, r0 + L * 0.6, th, 1.8, mix(k.col, WHITE, 0.6), 0.5 * es * at);
        }
    }
}
void drawPillar(Canvas& c, double t) {
    const PSt S = pillarState(t);
    if (S.u <= -0.04 || S.env < 0.002) return;
    const double up = std::max(0.0, S.u), boost = 1 + 0.3 * std::exp(-up / 0.1), breathe = 1 + 0.035 * std::sin(kTau * 2.4 * t);
    // ignition glint along the axis (a brief soft streak shooting up from the disk)
    const double gn = sm(-0.03, 0.02, S.u) * (1 - sm(0.02, 0.13, S.u));
    if (gn > 0.003) {
        const P3 A = pj(0, -6, 0), B = pj(0, 300, 0);
        streak(c, { A.x, A.y }, { B.x, B.y }, 9, PALEV, 0.09 * gn);
        streak(c, { A.x, A.y }, { B.x, B.y }, 2.2, WHITE, 0.1 * gn);
    }
    // foot of the column on the disk: the pink summoning core
    const double fe = S.env * (0.6 + 0.4 * std::exp(-up / 0.12)) * (1 - sm(1.58, 1.85, t));
    if (fe > 0.003) {
        const Ell E = circEll(62);
        const Stop st[6] = { Sg(0, WHITE, 0.24 * fe), Sg(0.16, PALEV, 0.2 * fe), Sg(0.36, MAG, 0.16 * fe), Sg(0.62, VIOLET, 0.08 * fe),
                             Sg(0.85, { 140, 90, 235 }, 0.025 * fe), Sg(1, { 120, 80, 220 }, 0) };
        ellGlow(c, E.x, E.y, E.a, E.b, st, 6);
        ringBand(c, 48, 6, { 226, 170, 250 }, 0.2 * fe);
    }
    for (const Lay& l : LAY) {
        // the birth boost goes into the outer haze, not the body or the core (the centre keeps headroom)
        const double bst = (l.layer == SPR_RIT_HB ? boost : 1 + 0.3 * (boost - 1)) * (1 + l.pw * (S.pk - 1));
        for (double Y = l.hs * 0.3; Y <= YTOP; Y += l.dy) {
            const double m = colMask(S, Y, l.cr, l.top, l.sp);
            if (!(m >= 0.004)) continue;
            const double taper = 1 - 0.28 * Y / 420, hm = 1 - 0.35 * sm(280, 470, Y);
            const P3 P = pj(l.xo * S.wf * taper, Y, 0);
            spr(c, l.layer, P.x, P.y, l.ws * S.wf * taper * P.f, l.hs * hm * P.f, l.al * m * S.env * bst * breathe);
        }
    }
    // the head of the column as it rises
    const double hg = (1 - sm(180, 470, S.Hh)) * sm(0, 0.03, S.u) * S.env;
    if (hg > 0.003) {
        const P3 P = pj(0, std::max(0.0, S.Hh - 80), 0);
        spr(c, SPR_RIT_W, P.x, P.y, 18 * P.f, 50 * P.f, 0.13 * hg);
        spr(c, SPR_RIT_V, P.x, P.y, 84 * P.f, 124 * P.f, 0.32 * hg);
    }
}
// the three inner rings lift off the circle and rise, shrinking, into the column
void drawEchoes(Canvas& c, double t) {
    const double u = t - T_IGN;
    if (u <= 0.02) return;
    const double R = radiusAt(t), hd = 10 * std::sin(1.7 * t);
    const Att C0 = colAtt(t), CA = { C0.d, 1.35 * C0.w };          // a wider glare: they sit inside the column
    for (const Ring& g : RINGS) {
        if (!g.hasEch) continue;
        const double ue = (u - 0.02 - g.ech) / 0.46;
        if (ue <= 0 || ue >= 1) continue;
        const double r = g.rho * R * (1 - 0.72 * eoX(ue, 2.2)) + 7, y = 300 * eoX(ue, 2.0);
        const Ell E = circEll(r, y);
        const double a = 0.42 * sm(0, 0.1, ue) * std::pow(1 - ue, 2.2);
        const C3 col = hue(g.h + hd, 0.7);
        c.StrokeEllipse(E.x, E.y, E.a, E.b, 4.5, lstyle(c, col, 0.14 * a, &CA));
        c.StrokeEllipse(E.x, E.y, E.a, E.b, 1.4, lstyle(c, mix(col, WHITE, 0.35), a, &CA));
    }
}
void drawMotes(Canvas& c, double t) {
    const PSt S = pillarState(t);
    const double me = sm(T_IGN + 0.06, T_IGN + 0.22, t) * (1 - sm(1.88, 2.24, t));
    if (me < 0.003) return;
    for (const Mote& m : D.motes) {
        const double Y = 500 * frac(m.off + t * m.v / 500), ph = m.ph + 1.6 * t + Y / 110, rr = m.rr * (1 + 0.4 * Y / 500);
        double sn, cs; SinCos(ph, sn, cs);
        const P3 P = pj(rr * cs, Y, -rr * sn);
        const double a = me * sm(0, 50, Y) * (1 - sm(280, 460, Y)) * (1 - sm(300, 392, CY - P.y)) * (0.45 + 0.55 * sm(-0.5, 0.5, sn)) *
                         (0.7 + 0.3 * std::sin(m.tw + kTau * m.f * t)) * (1 - sm(S.Hh - 60, S.Hh, Y)) * 0.6;
        dot(c, P.x, P.y, m.sz * 1.4 * P.f, m.col, a);
        if (m.sz > 1.5) dot(c, P.x, P.y, 0.8 * P.f, WHITE, a * 0.8);
    }
}
void drawSparks(Canvas& c, double t) {
    const double u = t - T_IGN;
    if (u <= 0) return;
    const double R = radiusAt(T_IGN) * 1.012, rotF = 0.6 * D.rot(T_IGN);
    for (const Spark& s : D.sparks) {
        const double tau = u - s.dl;
        if (tau <= 0 || tau >= s.life) continue;
        const double th = -kPi / 2 + rotF + s.k * kTau / 8 + s.da;
        auto pos = [&](double tt) {
            tt = std::max(0.0, tt);
            const double r = R + s.V * (1 - std::exp(-3 * tt)) / 3, y = std::max(0.0, s.vy * tt - 280 * tt * tt);
            return pp(r, th, y);
        };
        const P3 P0 = pos(tau), P1 = pos(tau - 0.016), P2_ = pos(tau - 0.034);
        const double a = s.b * std::pow(1 - tau / s.life, 1.5) * sm(0, 0.04, tau) * 0.85;
        const C3 col = mix(AMBER, { 255, 236, 200 }, tau / s.life);
        const P2 f1[2] = { { P2_.x, P2_.y }, { P1.x, P1.y } }, f2[2] = { { P1.x, P1.y }, { P0.x, P0.y } };
        fil(c, f1, 2, col, a * 0.16, 0.9 * P0.f, true);
        fil(c, f2, 2, col, a * 0.4, 1.2 * P0.f, true);
        dot(c, P0.x, P0.y, 2.0 * P0.f, col, a * 0.75);
        if (s.hot) dot(c, P0.x, P0.y, 0.9 * P0.f, WHITE, a * 0.7);
    }
    // smoke, lit violet from the inside by the pillar (the dark part is drawn first)
    for (const Smoke& s : D.smoke) {
        const double v = u / s.life;
        if (v >= 1) continue;
        const double r = R0 * (s.r0 + s.dr * eoX(v, 2.5));
        const P3 P = pp(r * 0.96, s.a, s.up * v + 6);
        const double sz = (40 + 50 * eoX(v, 2)) * s.sz * P.f;
        spr(c, SPR_RIT_V, P.x, P.y, sz, sz * 0.6, 0.08 * sm(0, 0.1, v) * (1 - sm(0.25, 0.9, v)));
    }
}
// flat: the duel's flat (top-down) view, the one camera constant that changes
void Draw(Canvas& c, double t, bool flat) {
    Build();
    if (!(t > 0 && t < DUR)) return;
    setCam(flat);
    c.blend = BL_LIGHTER;
    drawDark(c, t);
    drawCircle(c, t);
    drawDissolve(c, t);
    drawInflow(c, t);
    drawFire(c, t);
    drawCore(c, t);
    drawPillar(c, t);
    drawEchoes(c, t);
    drawMotes(c, t);
    drawSparks(c, t);
}
} // namespace ritual

// ══ SYNCHRO (synchro_final.html) ═════════════════════════════════════════════
// 400x640 frame, 2.35 s, t in seconds. A silver filament vortex (the page's was gold) on one tilted
// disk seen through a perspective camera, which lowers as the run goes on so
// the disk flattens to the end instead of turning to face the viewer: it
// winds tight, collapses into a white core, bursts out across the disk and
// clears from the inside out.
namespace synchro {
constexpr double W = 400, H = 640, DUR = 2.35, CX = W / 2, CY = H / 2;
constexpr double BX0 = -82, BY0 = 178, BX1 = 498, BY1 = 518;
constexpr double T_IGN = 1.22;
typedef std::array<double, 3> C3;
struct P3 { double x, y, f; };

inline double C01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline double sm(double a, double b, double x) { x = C01((x - a) / (b - a)); return x * x * (3 - 2 * x); }
inline double eoX(double u, double k) { u = C01(u); return (1 - std::exp(-k * u)) / (1 - std::exp(-k)); }
inline double ein(double u) { u = C01(u); return u * u; }
inline double PULL(double t) { return sm(T_IGN - 0.13, T_IGN, t); }
inline C3 mix(const C3& A, const C3& B, double f) { return { A[0] + (B[0] - A[0]) * f, A[1] + (B[1] - A[1]) * f, A[2] + (B[2] - A[2]) * f }; }
// The page's rgba(col, a): channels rounded, alpha clamped, 4 decimals.
inline std::array<float, 4> rgba(const C3& c, double a) { return Pm(RoundP(c[0]), RoundP(c[1]), RoundP(c[2]), A4(a)); }
inline Stop Sg(double o, const C3& c, double a) { return { o, RoundP(c[0]), RoundP(c[1]), RoundP(c[2]), A4(a) }; }

const C3 PAL[5] = { { 251, 252, 255 }, { 234, 239, 249 }, { 208, 215, 232 }, { 166, 174, 196 }, { 212, 224, 248 } };
enum { WHITE = 0, PALE, MID, DEEP, COOL };

// ── camera (set per frame) ──
double cP, sP, CD, CS, cR, sR, ROLL, ASP;
// 3D point (x right, y up off the disk, z away from the camera) -> screen + scale
inline P3 pj(double x, double y, double z) {
    const double f = CS * CD / (CD + z * cP - y * sP);
    const double px = x * f, py = -(z * sP + y * cP) * f;
    return { CX + px * cR - py * sR, CY + px * sR + py * cR, f };
}
// polar on the disk; sin(th) > 0 is the near side
inline P3 pp(double r, double th, double h = 0) { double sn, cs; SinCos(th, sn, cs); return pj(r * cs, h, -r * sn); }
struct Ell { double x, y, a, b; };
// a projected circle of radius r (height h): centre and half axes, before the roll
Ell circEll(double r, double h = 0) {
    auto f = [&](double z) { return CS * CD / (CD + z * cP - h * sP); };
    const double yF = -(r * sP + h * cP) * f(r), yN = -(-r * sP + h * cP) * f(-r);
    const double yc = (yF + yN) / 2, b = std::fabs(yN - yF) / 2;
    double a = 0;
    for (int i = 0; i <= 24; ++i) { const double th = (double)i / 24 * kPi, x = r * std::sin(th), z = r * std::cos(th); a = std::max(a, x * f(z)); }
    return { CX - yc * sR, CY + yc * cR, a, b };
}
void setCam(double t) {
    const double deg = 39 - 2.5 * sm(0.3, 1.1, t) - 9 * sm(T_IGN, 2.35, t);
    const double ph = deg * kPi / 180; cP = std::cos(ph); sP = std::sin(ph); CD = 950;
    const double kick = 0.03 * sm(T_IGN - 0.01, T_IGN + 0.05, t) * (1 - sm(T_IGN + 0.05, T_IGN + 0.6, t));
    CS = 0.93 + 0.07 * sm(0.0, 1.15, t) + kick;
    ROLL = -0.09 - 0.05 * sm(0.2, 2.2, t); cR = std::cos(ROLL); sR = std::sin(ROLL);
    const Ell E = circEll(60); ASP = E.b / E.a;
}

// soft elliptical glow lying in the disk: a concentric radial gradient,
// rolled with the disk and squashed to its aspect
void ellGlow(Canvas& c, double x, double y, double a, double b, const Stop* st, int n, double inner = 0) {
    if (a < 0.5) return;
    c.Save(); c.Translate(x, y); c.Rotate(ROLL); c.Scale(1, b / a);
    c.FillEllipse(0, 0, a, a, c.RadialX(0, 0, inner, a, st, n, kOne));
    c.Restore();
}
struct Prof { double o, k; };
const Prof PROF_STAR[4] = { { 0, 1 }, { 0.12, 0.55 }, { 0.4, 0.14 }, { 1, 0 } };
const Prof PROF_SPK[5]  = { { 0, 1 }, { 0.22, 0.55 }, { 0.55, 0.18 }, { 0.82, 0.04 }, { 1, 0 } };
// soft light streak between two screen points: a concentric radial gradient
// squashed into a long thin ellipse
void streak(Canvas& c, P2 p0, P2 p1, double w, const C3& col, double a, const Prof* prof, int np) {
    if (a < 0.0015) return;
    const double dx = p1.x - p0.x, dy = p1.y - p0.y, L = std::hypot(dx, dy) / 2;
    if (L < 1) return;
    c.Save(); c.Translate((p0.x + p1.x) / 2, (p0.y + p1.y) / 2); c.Rotate(std::atan2(dy, dx)); c.Scale(1, std::min(1.0, w / L));
    Stop st[kGradMax];
    for (int i = 0; i < np; ++i) st[i] = Sg(prof[i].o, col, a * prof[i].k);
    c.FillEllipse(0, 0, L, L, c.RadialX(0, 0, 0, L, st, np, kOne));
    c.Restore();
}
// a ray through pc along pA->pB, centred on pc, half length the mean of the
// two projected halves
void ray(Canvas& c, P3 pc, P3 pA, P3 pB, double w, const C3& col, double a, const Prof* prof, int np) {
    const double L = (std::hypot(pA.x - pc.x, pA.y - pc.y) + std::hypot(pB.x - pc.x, pB.y - pc.y)) / 2;
    const double an = std::atan2(pB.y - pA.y, pB.x - pA.x), dx = std::cos(an) * L, dy = std::sin(an) * L;
    streak(c, { pc.x - dx, pc.y - dy }, { pc.x + dx, pc.y + dy }, w, col, a, prof, np);
}
// screen px one disk unit spans across the in-plane direction th at radius r
double across(double r, double th) {
    const double x = r * std::cos(th), z = -r * std::sin(th), nx = std::sin(th), nz = std::cos(th);
    const P3 A = pj(x, 0, z), B = pj(x + nx, 0, z + nz);
    return std::hypot(B.x - A.x, B.y - A.y);
}
// a streak lying in the disk along th from radius r0 to r1
void planeStreak(Canvas& c, double r0, double r1, double th, double w, const C3& col, double a, const Prof* prof, int np) {
    if (a < 0.0015) return;
    const P3 A = pp(r0, th), B = pp(r1, th);
    streak(c, { A.x, A.y }, { B.x, B.y }, w * across((r0 + r1) / 2, th), col, a, prof, np);
}
// a filament: one moveTo + <= 3 lineTo, solid colour
inline void fil(Canvas& c, const P2* pts, int n, const C3& col, double a, double lw, bool round) {
    if (a < 0.0015 || n < 2) return;
    c.Filament(pts, n, lw, rgba(col, a), round);
}
inline void dot(Canvas& c, double x, double y, double r, const C3& col, double a) {
    if (a < 0.002 || r < 0.15) return;
    c.FillDot(x, y, r, rgba(col, a), true);
}
inline void sprite(Canvas& c, double x, double y, double size, double a) {
    if (a < 0.01) return;
    c.Sprite(SPR_SYNCHRO, x - size / 2, y - size / 2, size, size, std::min(1.0, a));
}
void BakeSprite(std::vector<float>& out) {
    const double st[4] = { 0, 0.18, 0.45, 1 };
    const double col[4][4] = { { 250, 252, 255, 1 }, { 235, 240, 249, 0.55 }, { 212, 219, 235, 0.16 }, { 198, 206, 224, 0 } };
    BakeSprite4(out, st, col);
}

// ── light-density grid: tone-maps the vortex's additive overlap ──
// Each frame the vortex's strands, threads and dust are laid out, their light
// (alpha x covered area) splatted bilinearly into a 1.5-design-px grid, and
// each is then drawn with its alpha x tone(C), C the density where it lies.
// Float storage, as the page's Float32Array.
constexpr double GC = 1.5, IGC = 1 / GC, GX0 = BX0, GY0 = BY0;
const int GW = (int)std::ceil((BX1 - BX0) / GC) + 2, GH = (int)std::ceil((BY1 - BY0) / GC) + 2;
std::vector<float> GRID;
double TONE_T = 0.55;
// The grid cell under (x, y) and the bilinear weights (the page's floor and
// range test; a point outside the grid adds and reads nothing).
inline bool cell(double x, double y, int& o, double& ax, double& ay) {
    const double fx = (x - GX0) * IGC - 0.5, fy = (y - GY0) * IGC - 0.5;
    if (!(fx >= 0 && fy >= 0 && fx < GW - 1 && fy < GH - 1)) return false;
    const int i = (int)fx, j = (int)fy;
    ax = fx - i; ay = fy - j; o = j * GW + i;
    return true;
}
inline void gAdd(double x, double y, double m) {
    int o; double ax, ay;
    if (!cell(x, y, o, ax, ay)) return;
    float* G = GRID.data();
    const double bx = 1 - ax, by = 1 - ay;
    G[o]          = (float)(G[o]          + m * bx * by);
    G[o + 1]      = (float)(G[o + 1]      + m * ax * by);
    G[o + GW]     = (float)(G[o + GW]     + m * bx * ay);
    G[o + GW + 1] = (float)(G[o + GW + 1] + m * ax * ay);
}
// The bilinear grid value (times GC^2: callers divide once).
inline double gRaw(double x, double y) {
    int o; double ax, ay;
    if (!cell(x, y, o, ax, ay)) return 0;
    const float* G = GRID.data();
    const double bx = 1 - ax, by = 1 - ay;
    return (double)G[o] * bx * by + (double)G[o + 1] * ax * by + (double)G[o + GW] * bx * ay + (double)G[o + GW + 1] * ax * ay;
}
inline double gGet(double x, double y) { return gRaw(x, y) / (GC * GC); }
// The cells a polyline's steps fell in, kept from the pass that adds its
// light for the pass that reads the density back (the same steps).
struct GStep { int o; float ax, ay; };
std::vector<GStep> GSTEPS;
// walk a polyline in ~1 px steps adding light m per unit length; the steps
// are appended to GSTEPS
void gLineAdd(const P2* pts, int n, double m) {
    for (int i = 1; i < n; ++i) {
        const double x0 = pts[i - 1].x, y0 = pts[i - 1].y, dx = pts[i].x - x0, dy = pts[i].y - y0, L = std::sqrt(dx * dx + dy * dy);
        const int k = std::max(1, (int)std::ceil(L));
        const double ik = 1.0 / k, sx = dx * ik, sy = dy * ik, mk = m * L * ik;
        double x = x0 + 0.5 * sx, y = y0 + 0.5 * sy;
        float* G = GRID.data();
        for (int q = 0; q < k; ++q, x += sx, y += sy) {
            int o; double ax, ay;
            if (!cell(x, y, o, ax, ay)) { GSTEPS.push_back({ -1, 0, 0 }); continue; }
            GSTEPS.push_back({ o, (float)ax, (float)ay });
            const double bx = 1 - ax, by = 1 - ay;
            G[o]          = (float)(G[o]          + mk * bx * by);
            G[o + 1]      = (float)(G[o + 1]      + mk * ax * by);
            G[o + GW]     = (float)(G[o + GW]     + mk * bx * ay);
            G[o + GW + 1] = (float)(G[o + GW + 1] + mk * ax * ay);
        }
    }
}
// the mean density over the steps [s0, s1) of GSTEPS
double gStepsMean(int s0, int s1) {
    if (s1 <= s0) return 0;
    const float* G = GRID.data();
    double acc = 0;
    for (int i = s0; i < s1; ++i) {
        const GStep& st = GSTEPS[(size_t)i];
        if (st.o < 0) continue;
        const double ax = st.ax, ay = st.ay, bx = 1 - ax, by = 1 - ay;
        acc += (double)G[st.o] * bx * by + (double)G[st.o + 1] * ax * by + (double)G[st.o + GW] * bx * ay + (double)G[st.o + GW + 1] * ax * ay;
    }
    return acc / ((s1 - s0) * (GC * GC));
}
inline double tone(double C) { return 1 / std::sqrt(1 + (C / TONE_T) * (C / TONE_T)); }

// ── tabulated integrals (pure functions of t) ──
constexpr double SDT = 1.0 / 2000, IT0 = -0.1;
const int NIT = (int)std::ceil((DUR + 0.4) / SDT) + 2;
struct Integ {
    std::vector<double> A;
    template <class Fn> void Make(Fn fn) {
        A.assign((size_t)NIT, 0.0);
        for (int i = 1; i < NIT; ++i) { const double t0 = IT0 + (i - 1) * SDT; A[i] = A[i - 1] + 0.5 * (fn(t0) + fn(t0 + SDT)) * SDT; }
    }
    double operator()(double t) const {
        const double f = (t - IT0) / SDT;
        const int i = std::max(0, std::min(NIT - 2, (int)std::floor(f)));
        return A[i] + (A[i + 1] - A[i]) * (f - i);
    }
};
// vortex spin: accelerates, peaks at the collapse, brakes at the ignition
inline double omega(double t) {
    const double w = 1.3 + 8.4 * sm(0.04, 0.95, t) + 5.0 * sm(0.84, 1.02, t);
    return w * (1 - 0.95 * sm(T_IGN - 0.03, T_IGN + 0.12, t));
}
inline double RC(double t) { return 1 - 0.92 * ein((t - 0.55) / 0.67); }

// ── vortex state at t ──
inline double GS(double s) { return -std::log(0.15 + s); }
struct VSt { double Rout, Rin, k, sp, spread, burst; };
struct RT { double r, th; };
// (gs = GS(s), which the tables keep per particle)
inline RT vrt(int arm, double j, double rj, double ev, const VSt& S, double s, double gs) {
    const double r = (S.Rin + (S.Rout - S.Rin) * s) * (1 + rj * (1 + 1.0 * S.burst)) * (1 + (ev - 1) * S.burst);
    return { r, arm * kTau / 3 - S.sp - S.k * gs + j * S.spread };
}
inline RT vrt(int arm, double j, double rj, double ev, const VSt& S, double s) { return vrt(arm, j, rj, ev, S, s, GS(s)); }

// ── particle tables (fixed seed) ──
// Besides the page's fields, each keeps what depends only on its own s.
struct Strand { int arm; double s, j, rj, len, b; int col; double ev; double gs, profV, profB0, hot2; };
struct DustP  { int arm; double s, j, rj, sz, b; int col; double ev, ph, f; bool hot; double gs, profA, profB, hot2; };
struct Thread { int arm; double j, rj, s0, s1, b; int col; double ev; double gs[61]; };
struct Glint  { int arm; double s, j, rj, ev, ph, fr, b; double gs; };
struct Debris { double a, V, dl, life, vy, sw, b; int col; bool hot; double ph, f; };
struct Spike  { double a, m; bool silver; };
struct Mote   { int ring; double a, dr, b, sz; int col; };
struct RGlint { int p; double f, ph, sz; };
struct Orb    { double f, a, len, b; int col; double w; };
struct FLe    { P2 p[4]; int n; C3 col; double a, lw; bool round; int g0, g1; };   // g0..g1: its steps in GSTEPS
struct DTe    { double x, y, r; C3 col; double a; };
struct Data {
    bool built = false;
    std::vector<Strand> strands; std::vector<DustP> dust; std::vector<Thread> threads; std::vector<Glint> glints;
    std::vector<Debris> debris; std::vector<Spike> spikes; std::vector<Mote> RING; std::vector<RGlint> RGL; std::vector<Orb> ORB;
    Integ spin, ringPh, orbPh;
    std::vector<FLe> FL; std::vector<DTe> DT;          // per-frame scratch
} D;

VSt VS(double t) {
    const double u = t - T_IGN, bu = eoX(u / 0.9, 4.6), bi = eoX((u - 0.03) / 1.0, 3.4);
    VSt S;
    S.Rout = 245 - 133 * sm(-0.1, 0.66, t) - 68 * sm(0.56, 0.93, t) - 36 * ein((t - 0.88) / 0.2) + 200 * bu;
    S.Rin = 15 * sm(0.6, 0.86, t) - 12 * sm(0.86, 1.05, t) + 95 * bi;
    S.k = 2.0 + 2.6 * sm(0.05, 0.7, t) + 3.2 * sm(0.55, 0.97, t) - 2.4 * sm(T_IGN, T_IGN + 0.75, t);
    S.sp = D.spin(t);
    S.spread = 0.85 + 0.35 * sm(T_IGN, T_IGN + 0.4, t);
    S.burst = sm(T_IGN - 0.01, T_IGN + 0.25, t);
    return S;
}

void Build() {
    if (D.built) return;
    GRID.assign((size_t)GW * GH, 0.0f);
    D.spin.Make(omega);
    D.ringPh.Make([](double t) { return std::pow(std::max(0.25, RC(t)), -1.5) * (1 - 0.85 * sm(T_IGN, T_IGN + 0.15, t)); });
    D.orbPh.Make([](double t) { return 1 + 2.2 * PULL(t) * PULL(t); });
    Mul rnd(90210);
    auto gauss = [&]() { const double a = rnd(); const double b = rnd(); const double c = rnd(); return (a + b + c - 1.5) / 1.5; };
    auto colPick = [&]() { const double r = rnd(); return r < 0.42 ? (int)MID : r < 0.68 ? (int)PALE : r < 0.9 ? (int)DEEP : (int)COOL; };
    for (int i = 0; i < 2200; ++i) {
        Strand p; p.arm = i % 3;
        p.s = std::pow(rnd(), 0.85); p.j = gauss() * 0.38; p.rj = gauss() * 0.17;
        p.len = 0.5 + 0.5 * rnd(); p.b = 0.45 + 0.55 * rnd(); p.col = colPick(); p.ev = 0.82 + 0.28 * rnd();
        D.strands.push_back(p);
    }
    for (int i = 0; i < 2500; ++i) {
        DustP p; p.arm = i % 3;
        p.s = std::pow(rnd(), 0.8); p.j = gauss() * 0.7; p.rj = gauss() * 0.15;
        p.sz = 0.6 + 1.0 * rnd(); p.b = 0.35 + 0.65 * rnd(); p.col = colPick(); p.ev = 0.8 + 0.32 * rnd();
        p.ph = rnd() * kTau; p.f = 8 + 12 * rnd(); p.hot = i % 5 == 0;
        D.dust.push_back(p);
    }
    for (int i = 0; i < 60; ++i) {
        Thread p; p.arm = i % 3;
        p.j = gauss() * 0.32; p.rj = gauss() * 0.11; p.s0 = 0.04 + 0.16 * rnd(); p.s1 = 0.7 + 0.3 * rnd();
        p.b = 0.5 + 0.5 * rnd(); p.col = rnd() < 0.5 ? PALE : MID; p.ev = 0.9 + 0.2 * rnd();
        D.threads.push_back(p);
    }
    for (int i = 0; i < 110; ++i) {
        Glint p; p.arm = i % 3;
        p.s = rnd(); p.j = gauss() * 0.8; p.rj = gauss() * 0.12; p.ev = 0.75 + 0.5 * rnd();
        p.ph = rnd() * kTau; p.fr = 7 + 9 * rnd(); p.b = 0.5 + 0.5 * rnd();
        D.glints.push_back(p);
    }
    for (Strand& p : D.strands) {
        const double s = p.s;
        p.gs = GS(s);
        p.profV = (0.4 + 0.6 * std::pow(1 - s, 1.4)) * (1 - 0.85 * sm(0.8, 1.0, s));
        p.profB0 = 0.7 * (0.25 + 0.75 * sm(0.1, 0.75, s)) * (1 - 0.6 * sm(0.9, 1.0, s)) * (0.3 + 0.7 * sm(0, 0.15, s));
        p.hot2 = std::pow(1 - s, 2);
    }
    for (DustP& p : D.dust) {
        const double s = p.s;
        p.gs = GS(s);
        p.profA = (0.35 + 0.65 * (1 - s)) * (1 - 0.8 * sm(0.85, 1.0, s));
        p.profB = 0.3 + 0.7 * sm(0.0, 0.8, s);
        p.hot2 = std::pow(1 - s, 2);
    }
    for (Thread& p : D.threads)
        for (int i = 0; i <= 60; ++i) p.gs[i] = GS(p.s0 + (p.s1 - p.s0) * i / 60);
    for (Glint& p : D.glints) p.gs = GS(p.s);
    for (int i = 0; i < 600; ++i) {
        const bool lift = rnd() < 0.3;
        Debris d;
        d.a = rnd() * kTau; d.V = 260 + 360 * std::pow(rnd(), 0.7); d.dl = std::pow(rnd(), 1.5) * 0.12;
        d.life = 0.5 + 0.45 * rnd(); d.vy = lift ? 40 + 120 * rnd() : 0; d.sw = 0.25 + 0.5 * rnd(); d.b = 0.4 + 0.6 * rnd();
        if (rnd() < 0.35) d.col = PALE; else d.col = rnd() < 0.75 ? MID : WHITE;
        d.hot = i % 5 == 0; d.ph = rnd() * kTau; d.f = 9 + 12 * rnd();
        D.debris.push_back(d);
    }
    for (int i = 0; i < 12; ++i) {
        Spike k; k.a = i * kTau / 12 + (rnd() - 0.5) * 0.22; k.m = 0.6 + 0.5 * rnd(); k.silver = i % 3 == 1;
        D.spikes.push_back(k);
    }
    for (int i = 0; i < 5; ++i)
        for (int k = 0; k < 230; ++k) {
            Mote p; p.ring = i;
            p.a = (k + rnd() * 0.8) / 230 * kTau; p.dr = gauss() * 2.4;
            const double g = gauss();
            p.b = 0.2 + 0.8 * std::pow(0.5 + 0.5 * std::sin(3 * p.a + i * 1.7 + g), 2);
            p.sz = rnd(); p.col = colPick();
            D.RING.push_back(p);
        }
    for (int i = 0; i < 36; ++i) {
        RGlint q; q.p = (i * 53) % (int)D.RING.size(); q.f = 8 + rnd() * 8; q.ph = rnd() * kTau; q.sz = rnd();
        D.RGL.push_back(q);
    }
    for (int i = 0; i < 72; ++i) {
        Orb o; o.f = 1.25 + std::pow(rnd(), 1.3) * 1.9; o.a = rnd() * kTau; o.len = 0.6 + rnd() * 0.8;
        o.b = 0.4 + rnd() * 0.6; o.col = colPick(); o.w = 0.5 + rnd() * 0.5;
        D.ORB.push_back(o);
    }
    D.built = true;
}

// ── layers ──
void drawVortex(Canvas& c, double t) {
    const int NSMP = 4; const double DTB = 0.05;
    // motion blur: each strand is its own path over the last dtb seconds; the
    // shutter shortens while the burst expands fastest and opens in the tail
    const double u = t - T_IGN;
    const double dtb = DTB * (1 - 0.5 * sm(0.02, 0.06, u) * (1 - sm(0.18, 0.4, u))) * (1 + 2.4 * sm(1.45, 1.95, t));
    VSt S[NSMP];
    for (int j = 0; j < NSMP; ++j) S[j] = VS(t - dtb * j / (NSMP - 1));
    const VSt& S0 = S[0];
    const double bu = S0.burst;
    const double dens = std::min(1.0, std::pow(std::max(8.0, S0.Rout) / 85, 1.2));
    const double Av = (sm(0.0, 0.14, t) * (0.45 + 0.55 * sm(0.12, 0.8, t)) * (1 - 0.12 * sm(0.55, 0.75, t)) * (1 - sm(0.92, 1.1, t))
                     + sm(T_IGN, T_IGN + 0.05, t) * (0.45 + 0.55 * sm(T_IGN + 0.05, T_IGN + 0.2, t)) * 0.85) * dens;
    auto fS = [&](double s) { return 1 - sm(1.42 + 0.48 * s, 1.82 + 0.5 * s, t); };
    const double hotT = t < T_IGN ? 0.3 + 0.6 * sm(0.5, 0.97, t) : 0.35 * (1 - sm(T_IGN + 0.03, T_IGN + 0.3, t));
    const double pale = 0.65 * sm(1.6, 2.05, t);
    // (hot2 = (1 - s)^2)
    auto hotCol = [&](const C3& base, double hot2) {
        const double hot = hot2 * hotT;
        C3 col = mix(base, PAL[PALE], 0.75 * C01(hot / 0.5));
        col = mix(col, PAL[WHITE], 0.5 * C01((hot - 0.45) / 0.4));
        return pale > 0 ? mix(col, PAL[PALE], pale) : col;
    };
    const double rk = 1 - 0.75 * sm(T_IGN + 0.12, T_IGN + 0.4, t);
    std::fill(GRID.begin(), GRID.end(), 0.0f);
    GSTEPS.clear();
    TONE_T = 0.55 + 0.09 * sm(T_IGN + 0.04, T_IGN + 0.2, t);
    std::vector<FLe>& FL = D.FL; std::vector<DTe>& DT = D.DT;
    FL.clear(); DT.clear();
    if (Av > 0.0015) {
        for (const Strand& p : D.strands) {
            const double s = p.s;
            const double profB = p.profB0 * (bu > 0 ? fS(s) : 1);
            double a = Av * p.b * (p.profV * (1 - bu) * 0.8 + profB * bu) * 0.36;
            if (a < 0.0015) continue;
            FLe e; e.n = 0;
            double cum = 0, cumL = 0, thp = 0, xp = 0, yp = 0, fh = 1, r0 = 0;
            const double nUse = p.len * (NSMP - 1), cap = 1.0, LMAX = 38;
            for (int j = 0; j < NSMP; ++j) {
                RT rt = vrt(p.arm, p.j, p.rj, p.ev, S[j], s, p.gs);
                if (j == 0) r0 = rt.r; else rt.r = r0 + (rt.r - r0) * rk;
                const P3 P = pp(rt.r, rt.th);
                if (j == 0) { fh = P.f; e.p[e.n++] = { P.x, P.y }; thp = rt.th; xp = P.x; yp = P.y; continue; }
                const double d = std::fabs(rt.th - thp), dl = std::sqrt((P.x - xp) * (P.x - xp) + (P.y - yp) * (P.y - yp));
                double fr = 1;
                if (cum + d > cap) fr = std::min(fr, (cap - cum) / d);
                if (cumL + dl > LMAX) fr = std::min(fr, (LMAX - cumL) / dl);
                if (j > nUse) fr = std::min(fr, nUse - (j - 1));
                if (fr < 1) { if (fr > 0.02) e.p[e.n++] = { xp + (P.x - xp) * fr, yp + (P.y - yp) * fr }; break; }
                e.p[e.n++] = { P.x, P.y }; cum += d; cumL += dl; thp = rt.th; xp = P.x; yp = P.y;
            }
            if (e.n < 2) continue;
            const double fh15 = fh * std::sqrt(fh);
            a *= fh15;
            e.col = p.col == COOL ? (pale > 0 ? mix(PAL[COOL], PAL[PALE], pale) : PAL[COOL]) : hotCol(PAL[p.col], p.hot2);
            e.a = a; e.lw = 0.78 * fh15; e.round = true;
            e.g0 = (int)GSTEPS.size();
            gLineAdd(e.p, e.n, a * e.lw);
            e.g1 = (int)GSTEPS.size();
            FL.push_back(e);
        }
        // long silk filaments along the arms, cut into filament pieces
        const double At = Av * 1.15 * (1 - 0.65 * sm(T_IGN + 0.2, T_IGN + 0.55, t));
        P3 P[61];
        for (const Thread& p : D.threads) {
            const int NSEG = 60;
            for (int i = 0; i <= NSEG; ++i) {
                const double s = p.s0 + (p.s1 - p.s0) * i / NSEG;
                const RT rt = vrt(p.arm, p.j, p.rj, p.ev, S0, s, p.gs[i]);
                P[i] = pp(rt.r, rt.th);
            }
            int i0 = 0;
            while (i0 < NSEG) {
                int i1 = i0; double L = 0;
                while (i1 < NSEG && i1 - i0 < 3) {
                    const double ddx = P[i1 + 1].x - P[i1].x, ddy = P[i1 + 1].y - P[i1].y, d = std::sqrt(ddx * ddx + ddy * ddy);
                    if (i1 > i0 && L + d > 38) break;
                    L += d; ++i1;
                }
                const double um = (double)(i0 + i1) / 2 / NSEG, s = p.s0 + (p.s1 - p.s0) * um;
                const double env = std::pow(std::sin(kPi * um), 0.9);
                const double prof = (0.45 + 0.55 * std::pow(1 - s, 1.2)) * (1 - bu) + (0.25 + 0.75 * std::sin(kPi * std::min(1.0, s))) * bu * 0.6 * fS(s);
                FLe e; e.n = 0; double fs = 0;
                for (int i = i0; i <= i1; ++i) { e.p[e.n++] = { P[i].x, P[i].y }; fs += P[i].f; }
                fs /= i1 - i0 + 1;
                const double a = At * p.b * env * prof * (fs * std::sqrt(fs)) * 0.6, lw = fs < 1.05 ? 0.8 : 1.1;
                if (a > 0.0015) {
                    e.col = hotCol(PAL[p.col], (1 - s) * (1 - s)); e.a = a; e.lw = lw; e.round = false;
                    e.g0 = (int)GSTEPS.size();
                    gLineAdd(e.p, e.n, a * lw);
                    e.g1 = (int)GSTEPS.size();
                    FL.push_back(e);
                }
                i0 = i1;
            }
        }
    }
    // dust (dots): lingers a little into the burst; the tail thins to glitter, inner dust first
    const double Ad =(sm(0.0, 0.2, t) * (0.35 + 0.65 * sm(0.2, 0.85, t)) * (1 - sm(0.95, 1.08, t))
                     + sm(T_IGN, T_IGN + 0.06, t) * (0.5 + 0.5 * sm(T_IGN + 0.05, T_IGN + 0.2, t))) * dens;
    const double hotG = sm(1.62, 1.8, t);
    if (Ad > 0.002) {
        for (const DustP& p : D.dust) {
            const double s = p.s, dc = p.col == DEEP ? 0.1 : p.col == MID ? 0.05 : 0;
            const double ff = 1 - sm(1.5 + 0.45 * s - dc, 1.9 + 0.42 * s - dc, t);
            if (ff < 0.002) continue;
            const RT rt = vrt(p.arm, p.j, p.rj, p.ev, S0, s, p.gs);
            const P3 P = pp(rt.r, rt.th);
            const double prof = p.profA * (1 - bu) + p.profB * bu;
            const double tw = 0.75 + 0.25 * std::sin(p.ph + t * 11);
            const double r = p.sz * 1.5 * P.f, a = Ad * p.b * prof * tw * 0.42 * P.f * ff;
            if (a > 0.002) { DT.push_back({ P.x, P.y, r, hotCol(PAL[p.col], p.hot2), a }); gAdd(P.x, P.y, a * kPi * r * r / 3); }
            if (p.hot && hotG > 0.01) {
                const double tw2 = std::pow(0.5 + 0.5 * std::sin(p.ph * 3 + t * p.f), 3);
                dot(c, P.x, P.y, (0.8 + 0.5 * p.sz) * P.f, PAL[WHITE], hotG * p.b * tw2 * 0.6 * ff);
            }
        }
    }
    // the laid-out particles, each dimmed by the light density where it lies
    for (const FLe& f : FL) fil(c, f.p, f.n, f.col, f.a * tone(gStepsMean(f.g0, f.g1)), f.lw, f.round);
    for (const DTe& d : DT) dot(c, d.x, d.y, d.r, d.col, d.a * tone(gGet(d.x, d.y)));
    // nebular body along each arm: soft glows lying in the disk
    const double Aa = Av * (1 - bu) * 0.3 * (1 - sm(0.8, 0.95, t));
    if (Aa > 0.002) {
        for (int arm = 0; arm < 3; ++arm)
            for (int i = 0; i < 13; ++i) {
                const double s = 0.08 + 0.88 * i / 12;
                const RT rt = vrt(arm, 0, 0, 1, S0, s);
                const P3 P = pp(rt.r, rt.th);
                const double R = (11 + 24 * s) * P.f * (0.5 + 0.5 * S0.Rout / 245), A = Aa * (1 - 0.5 * s) * (1 - 0.7 * sm(0.8, 1.0, s));
                const Stop g[4] = { Sg(0, { 229, 234, 246 }, A * 0.62), Sg(0.3, { 208, 215, 232 }, A * 0.3), Sg(0.65, { 175, 182, 203 }, A * 0.08), Sg(1, { 154, 162, 184 }, 0) };
                ellGlow(c, P.x, P.y, R, R * ASP, g, 4);
            }
    }
    // glints: twinkling sparkles riding the vortex
    const double Ag = sm(0.05, 0.3, t) * (1 - sm(0.95, 1.06, t)) + sm(T_IGN + 0.05, T_IGN + 0.2, t);
    if (Ag > 0.01) {
        for (const Glint& p : D.glints) {
            const double tw = std::pow(std::max(0.0, std::sin(p.ph + t * p.fr)), 6) * (t > T_IGN ? fS(p.s) : 1);
            if (tw * Ag < 0.02) continue;
            const RT rt = vrt(p.arm, p.j, p.rj, p.ev, S0, p.s, p.gs);
            const P3 P = pp(rt.r, rt.th);
            sprite(c, P.x, P.y, (7 + 6 * p.b) * P.f, tw * Ag * p.b * 0.8);
            dot(c, P.x, P.y, 1.3 * P.f, PAL[WHITE], tw * Ag * 0.8);
        }
    }
    // warm under-glow giving the disk body (low in the eye, so the eye reads as a hole)
    const double Au = sm(0.05, 0.5, t) * (1 - sm(0.9, 1.06, t)) * 0.11;
    if (Au > 0.002) {
        const Ell E = circEll(S0.Rout * 0.85);
        const Stop g[4] = { Sg(0, { 221, 227, 240 }, Au * 0.7), Sg(0.18, { 216, 223, 237 }, Au * 1.25), Sg(0.42, { 170, 178, 199 }, Au * 0.85), Sg(1, { 134, 142, 164 }, 0) };
        ellGlow(c, CX, CY, E.a, E.b, g, 4);
    }
    const double Aub = sm(T_IGN, T_IGN + 0.1, t) * (1 - sm(1.3, 1.75, t)) * 0.06;
    if (Aub > 0.002) {
        const Ell E = circEll((S0.Rin + S0.Rout) * 0.5);
        const double rr = E.a, w = std::max(10.0, (S0.Rout - S0.Rin) * 0.6);
        const Stop g[4] = { Sg(0, { 170, 178, 199 }, 0), Sg(std::max(0.01, (rr - w) / (rr + w)), { 170, 178, 199 }, 0), Sg(rr / (rr + w), { 198, 206, 224 }, Aub), Sg(1, { 154, 162, 184 }, 0) };
        ellGlow(c, E.x, E.y, rr + w, E.b * (rr + w) / rr, g, 4);
    }
}
// dust rings: contract into the core, then are thrown back out as echoes
void drawDustRings(Canvas& c, double t) {
    const double env = sm(0.5, 0.72, t) * (1 - sm(T_IGN - 0.03, T_IGN + 0.01, t));
    const double ph = D.ringPh(t);
    if (env > 0.002) {
        const double cr = RC(t);
        for (const Mote& p : D.RING) {
            const double R0 = 58 + 28 * p.ring, Rr = R0 * cr, fe = sm(13, 30, Rr);
            if (fe < 0.01) continue;
            const double th = p.a - 1.7 * std::pow(46 / R0, 1.5) * ph + p.ring * 0.9;
            const P3 P = pp(Rr + p.dr * cr, th);
            const double dn = 0.45 + 0.55 * sm(12, 70, Rr);
            dot(c, P.x, P.y, (1.1 + 0.9 * p.sz) * P.f, PAL[p.col], env * fe * dn * p.b * 0.34 * (1 - p.ring * 0.1) * P.f * P.f);
        }
        for (const RGlint& q : D.RGL) {
            const Mote& p = D.RING[(size_t)q.p];
            const double R0 = 58 + 28 * p.ring, Rr = R0 * cr, fe = sm(13, 30, Rr);
            if (fe < 0.01) continue;
            const double tw = std::pow(0.5 + 0.5 * std::sin(q.f * t + q.ph), 4);
            const P3 P = pp(Rr + p.dr * cr, p.a - 1.7 * std::pow(46 / R0, 1.5) * ph + p.ring * 0.9);
            sprite(c, P.x, P.y, (7 + 7 * q.sz) * P.f, env * fe * tw * 0.6 * P.f);
        }
    }
    // echo: the swallowed rings thrown back out; the outer ones linger longest
    const double ue = (t - T_IGN - 0.03) / 1.0;
    if (ue > 0 && ue < 1.12) {
        for (const Mote& p : D.RING) {
            const double e = sm(0, 0.08, ue) * (1 - sm(0.3 + 0.1 * p.ring, 0.82 + 0.07 * p.ring, ue));
            if (e < 0.002) continue;
            const double R = 12 + (100 + 32 * p.ring) * eoX(ue, 3.8 - 0.4 * p.ring) + p.dr * (1 + 3 * ue);
            const double R0 = 58 + 28 * p.ring;
            const P3 P = pp(R, p.a - 1.7 * std::pow(46 / R0, 1.5) * ph + p.ring * 0.9);
            const C3 col = mix(PAL[p.col], PAL[PALE], 0.5 * sm(0.3, 0.7, ue));
            dot(c, P.x, P.y, (1.0 + 0.8 * p.sz) * P.f, col, e * sm(35, 95, R) * p.b * 0.26 * (1 - 0.06 * p.ring) * P.f * P.f);
        }
    }
}
// light streaks orbiting the core in the disk plane, pulled in on the inhale
void drawOrbits(Canvas& c, double t) {
    const double oe = sm(0.86, 1.0, t) * (1 - sm(T_IGN - 0.04, T_IGN + 0.01, t));
    if (oe < 0.002) return;
    const double pl = PULL(t), ph = D.orbPh(t);
    // tail -> head in 5 pieces with a gentle alpha ramp; butt caps but the head
    const double PCS[5][3] = { { 1, 0.8, 0.1 }, { 0.8, 0.6, 0.26 }, { 0.6, 0.4, 0.46 }, { 0.4, 0.2, 0.7 }, { 0.2, 0, 1.0 } };
    for (const Orb& o : D.ORB) {
        const double r = 19 * o.f * (1 + 0.3 * (1 - sm(0.9, 1.06, t))) * (1 - 0.72 * std::pow(pl, 1.4));
        const double om = 7.5 / std::pow(o.f, 1.5), th = o.a - om * ph;
        const double dth = std::min(1.3, (0.35 + 0.4 * o.len) / std::sqrt(o.f) * (1 + 0.8 * pl));
        const double fh = pp(r, th).f;
        const double a0 = oe * o.b * 0.55 * (1.25 - 0.2 * o.f / 1.6) * (1 + 0.6 * pl) * fh * fh;
        const C3 col = mix(PAL[o.col], PAL[WHITE], 0.35 + 0.4 * pl);
        for (int k = 0; k < 5; ++k) {
            const double* q = PCS[k];
            P2 pts[4];
            for (int i = 0; i <= 3; ++i) { const double v = q[0] + (q[1] - q[0]) * i / 3; const P3 P = pp(r, th + dth * v); pts[i] = { P.x, P.y }; }
            fil(c, pts, 4, col, a0 * q[2], o.w * fh, k == 4);
        }
    }
}
// soft wave around a circle on the disk: long soft inner rise, peak just
// inside the radius, long soft outer falloff (no drawn outline)
void ringBand(Canvas& c, double R, double w, const C3& col, double a) {
    if (a < 0.001) return;
    const Ell E = circEll(R);
    const double ao = E.a + 2.0 * w, ai = std::max(0.0, E.a - 3.2 * w), o1 = std::max(ai, E.a - 1.6 * w);
    const Stop g[6] = { Sg(0, col, 0), Sg(ai / ao, col, 0), Sg(o1 / ao, col, 0.22 * a), Sg((E.a - 0.35 * w) / ao, { 239, 243, 251 }, a),
                        Sg((E.a + 0.55 * w) / ao, col, 0.36 * a), Sg(1, col, 0) };
    ellGlow(c, E.x, E.y, ao, E.b * ao / E.a, g, 6);
}
void drawBurst(Canvas& c, double t) {
    const double u = t - T_IGN;
    if (u <= 0) return;
    // main shock wave: a soft band, gone (smoothly) before it grows huge and faint
    const double R1 = 14 + 216 * eoX(u / 1.0, 5.0), e1 = sm(0, 0.03, u) * (1 - sm(0.15, 0.62, u));
    if (e1 > 0.001) ringBand(c, R1, 5 + 24 * C01(u / 0.8), { 212, 219, 235 }, 0.22 * e1);
    // second, slower wave
    const double R2 = 10 + 150 * eoX((u - 0.03) / 1.1, 4.0), e2 = sm(0.03, 0.08, u) * (1 - sm(0.18, 0.6, u));
    if (e2 > 0.001) ringBand(c, R2, 4 + 14 * C01(u / 0.8), { 221, 227, 240 }, 0.12 * e2);
    // spikes: soft in-plane streaks; the hot thin core covers the inner part
    const double us = u / 0.62, es = sm(0, 0.07, us) * (1 - sm(0.25, 0.78, us));
    if (es > 0.0015) {
        const double rot = -(D.spin(t) - D.spin(T_IGN)) * 0.12;
        for (const Spike& k : D.spikes) {
            const double L = (40 + 190 * eoX(us, 3.6)) * k.m, r0 = 8 + 30 * eoX(us, 3), ang = k.a + rot;
            planeStreak(c, r0, r0 + L, ang, 7, k.silver ? C3{ 232, 234, 244 } : C3{ 216, 223, 237 }, 0.2 * es, PROF_SPK, 5);
            planeStreak(c, r0, r0 + L * 0.6, ang, 2.0, k.silver ? C3{ 245, 246, 252 } : C3{ 238, 242, 251 }, 0.75 * es, PROF_SPK, 5);
        }
    }
    // debris: sparks thrown across the disk, a few hop off it and fall back
    const double pale = 0.6 * sm(1.6, 2.0, t);
    for (const Debris& d : D.debris) {
        const double tau = u - d.dl;
        if (tau <= 0 || tau >= d.life) continue;
        const double a = d.b * std::pow(1 - tau / d.life, 1.6) * sm(0, 0.03, tau) * (0.3 + 0.7 * sm(0.04, 0.18, tau)) * 0.75;
        if (a < 0.003) continue;
        auto pos = [&](double tt) {
            tt = std::max(0.0, tt);
            const double r = 10 + d.V * (1 - std::exp(-3 * tt)) / 3;
            const double th = d.a - d.sw * (1 - std::exp(-2 * tt));
            const double y = std::max(0.0, d.vy * tt - 250 * tt * tt);
            return pp(r, th, y);
        };
        const bool lift = d.vy > 0;
        const double k1 = lift ? 0.011 : 0.018, k2 = lift ? 0.024 : 0.042;
        const P3 P0 = pos(tau), P1 = pos(tau - k1), P2_ = pos(tau - k2);
        const C3 col = pale > 0 ? mix(PAL[d.col], PAL[WHITE], pale) : PAL[d.col];
        const double lw = 0.8 * std::pow(P0.f, 1.5), at = a * 0.5 * (1 - 0.8 * sm(0.25, 0.55, tau));
        const P2 tail[2] = { { P2_.x, P2_.y }, { P1.x, P1.y } }, head[2] = { { P1.x, P1.y }, { P0.x, P0.y } };
        fil(c, tail, 2, col, at * 0.4, lw * 0.75, false);
        fil(c, head, 2, col, at, lw, true);
        dot(c, P0.x, P0.y, 1.3 * P0.f, col, a * 0.6);
        if (d.hot && t > 1.6) {
            const double tw = std::pow(0.5 + 0.5 * std::sin(d.ph + t * d.f), 3);
            dot(c, P0.x, P0.y, 1.1 * P0.f, PAL[WHITE], sm(1.6, 1.75, t) * tw * std::min(1.0, a * 2.2));
        }
    }
}
void drawCore(Canvas& c, double t) {
    const double u = t - T_IGN, pl = PULL(t);
    // warm heart of the young vortex, faded before the eye opens
    const double cg = sm(0.08, 0.55, t) * (1 - sm(0.6, 0.85, t)) * 0.2;
    if (cg > 0.002) {
        const Ell E = circEll(30);
        const Stop g[3] = { Sg(0, { 227, 232, 244 }, cg), Sg(0.35, { 198, 206, 224 }, cg * 0.42), Sg(1, { 154, 162, 184 }, 0) };
        ellGlow(c, CX, CY, E.a, E.b, g, 3);
    }
    // the hot point in the eye: swells into the white core, pops at ignition
    const double cw = sm(0.6, 0.95, t) * (1 - sm(T_IGN + 0.03, T_IGN + 0.18, t));
    if (cw > 0.002) {
        const double rc = 4 + 13 * sm(0.7, 0.99, t) - 4 * sm(0.99, 1.1, t) - 6 * pl + 9 * (u > 0 ? eoX(u / 0.1, 3) : 0);
        const double ci = cw * (1 + 0.3 * pl);
        const Ell E = circEll(rc);
        const Stop g1[5] = { Sg(0, { 254, 255, 255 }, ci), Sg(0.16, { 250, 252, 255 }, ci * 0.72), Sg(0.42, { 235, 240, 249 }, ci * 0.3),
                             Sg(0.72, { 221, 227, 240 }, ci * 0.08), Sg(1, { 212, 219, 235 }, 0) };
        ellGlow(c, CX, CY, E.a * 1.3, E.b * 1.3, g1, 5);
        const Ell H2 = circEll(rc * 3.2 * (1 - 0.25 * pl));
        const Stop g2[3] = { Sg(0, { 239, 243, 251 }, 0.3 * cw * (1 - 0.4 * pl)), Sg(0.4, { 212, 219, 235 }, 0.11 * cw * (1 - 0.4 * pl)), Sg(1, { 154, 162, 184 }, 0) };
        ellGlow(c, CX, CY, H2.a, H2.b, g2, 3);
        // lens bloom, in the disk's aspect
        const double br = 0.11 * cw * (1 - 0.5 * pl) * sm(0.8, 1.0, t);
        if (br > 0.002) {
            const Stop g3[2] = { Sg(0, { 247, 250, 254 }, br), Sg(1, { 208, 215, 232 }, 0) };
            ellGlow(c, CX, CY, 60, 60 * ASP, g3, 2);
        }
    }
    // charge: a bloom that swells while everything is pulled in
    const double ch = pl * pl * (1 - sm(T_IGN, T_IGN + 0.08, t));
    if (ch > 0.002) {
        const double R = 16 + 40 * ch;
        const Stop g[4] = { Sg(0, { 252, 253, 255 }, 0.55 * ch), Sg(0.18, { 238, 242, 251 }, 0.3 * ch), Sg(0.5, { 212, 219, 235 }, 0.09 * ch), Sg(1, { 170, 178, 199 }, 0) };
        ellGlow(c, CX, CY, R, R * ASP, g, 4);
    }
    // star flare lying in the disk: 4 soft rays through the core (8 points)
    const double fe = (0.5 * sm(0.64, 0.84, t) + 0.5 * sm(0.94, 1.08, t)) * (1 - 0.35 * pl + 0.55 * sm(T_IGN, T_IGN + 0.02, t)) * (1 - sm(T_IGN + 0.02, T_IGN + 0.2, t));
    if (fe > 0.0015) {
        const double grow = (0.2 + 0.25 * sm(0.64, 0.95, t) + 0.55 * sm(0.95, 1.12, t)) * (1 - 0.12 * pl) + 0.5 * sm(T_IGN, T_IGN + 0.1, t), rot = 0.4 - 0.9 * t;
        const P3 pc = pj(0, 0, 0);
        for (int i = 0; i < 4; ++i) {
            const double L = (i % 2 ? 46 : 104) * grow, ang = rot + i * kPi / 4, k = across(0, ang);
            const P3 p0 = pp(L, ang + kPi), p1 = pp(L, ang);
            ray(c, pc, p0, p1, (i % 2 ? 7 : 9.5) * k, { 225, 230, 243 }, 0.3 * fe, PROF_STAR, 4);
            ray(c, pc, p0, p1, (i % 2 ? 1.6 : 2.2) * k, { 250, 252, 255 }, 0.85 * fe, PROF_STAR, 4);
        }
    }
    if (u > -0.03) {
        // ignition flash spreading on the disk; its middle clears first
        const double fl2 = sm(-0.02, 0.035, u) * std::exp(-std::max(0.0, u - 0.035) / 0.13) * (1 - sm(0.16, 0.4, u));
        if (fl2 > 0.001) {
            const double cen = 1 - 0.97 * sm(0, 0.09, u);
            const Ell E = circEll(70 + 130 * eoX(u / 0.2, 3));
            const Stop g1[6] = { Sg(0, { 250, 252, 255 }, 0.28 * fl2 * cen), Sg(0.16, { 236, 241, 250 }, 0.16 * fl2 * cen), Sg(0.42, { 221, 227, 240 }, 0.1 * fl2),
                                 Sg(0.66, { 184, 192, 212 }, 0.045 * fl2), Sg(0.86, { 170, 178, 199 }, 0.012 * fl2), Sg(1, { 134, 142, 164 }, 0) };
            ellGlow(c, CX, CY, E.a, E.b, g1, 6);
            const double R = 110 * (0.8 + 0.2 * eoX(u / 0.15, 3));
            const Stop g2[3] = { Sg(0, { 251, 253, 255 }, 0.2 * fl2 * cen), Sg(0.3, { 233, 238, 248 }, 0.08 * fl2), Sg(1, { 208, 215, 232 }, 0) };
            ellGlow(c, CX, CY, R, R * ASP, g2, 3);
        }
        // glint along the disk's normal, centred on the core
        const double gn = sm(-0.01, 0.03, u) * (1 - sm(0.03, 0.26, u));
        if (gn > 0.0015) {
            const double hh = 66 * (0.7 + 0.3 * sm(0, 0.1, u));
            const P3 up = pj(0, hh, 0), dn = pj(0, -hh, 0), pc = pj(0, 0, 0);
            ray(c, pc, dn, up, 6, { 239, 243, 251 }, 0.22 * gn, PROF_STAR, 4);
            ray(c, pc, dn, up, 1.7, { 251, 252, 255 }, 0.8 * gn, PROF_STAR, 4);
        }
        // soft afterglow filling the eye of the burst
        const double ag = sm(0, 0.05, u) * (1 - sm(0.12, 0.45, u)) * 0.3;
        if (ag > 0.002) {
            const Ell E = circEll(45 + 60 * eoX(u / 0.5, 3));
            const Stop g[3] = { Sg(0, { 227, 232, 244 }, ag), Sg(0.45, { 194, 201, 220 }, ag * 0.4), Sg(1, { 154, 162, 184 }, 0) };
            ellGlow(c, CX, CY, E.a, E.b, g, 3);
        }
    }
}
void Draw(Canvas& c, double t) {
    Build();
    setCam(t);
    c.blend = BL_LIGHTER;
    drawVortex(c, t);
    drawDustRings(c, t);
    drawOrbits(c, t);
    drawBurst(c, t);
    drawCore(c, t);
}
} // namespace synchro

// ══ LINK (link_final.html) ═══════════════════════════════════════════════════
// 480x480 frame, 2.36 s, t in seconds. A cybernetic hyperdrive tunnel: a real
// perspective tunnel of hex rings (screen r = F rho / z) with circuitry on its
// walls, star streaks stretching from the vanishing point as speed builds, a
// held breath, the jump, the exit gate rushing past into an arrival flash, and
// a circuit seal settling around the core as it clears.
namespace link {
constexpr double W = 480, H = 480, DUR = 2.36, CX = W / 2, CY = H / 2, F = 120, RD = 0.5, HEX = kPi / 3;
constexpr double BX0 = -80, BY0 = -80, BX1 = 560, BY1 = 560;
inline double sm(double a, double b, double x) { x = std::min(1.0, std::max(0.0, (x - a) / (b - a))); return x * x * (3 - 2 * x); }
inline double easeOut(double u) { return 1 - std::pow(1 - std::min(1.0, std::max(0.0, u)), 3); }
inline double win(double a, double b, double c, double d, double x) { return sm(a, b, x) * (1 - sm(c, d, x)); }
inline double fmodp(double a, double m) { return std::fmod(std::fmod(a, m) + m, m); }
inline double clamp(double x, double a, double b) { return std::max(a, std::min(b, x)); }
inline double mixr(double a, double b, double k) { return std::floor(a + (b - a) * k + 0.5); }   // Math.round

// ── camera ──
constexpr double T_EXIT = 1.58, T_GC = T_EXIT - 0.04, GATE_RC = 130, GATE_K = 11;
inline double vCruise(double t) { return 0.6 + 2.6 * sm(0, 0.4, t) + 4.6 * sm(0.35, 0.95, t); }
inline double inhale(double t) { return win(0.95, 1.04, 1.09, 1.14, t); }
inline double jumpV(double t) { return 6.2 * sm(1.11, 1.21, t) + 1.0 * sm(1.21, 1.5, t); }
inline double dropOut(double t) { return 1 - 0.95 * sm(T_EXIT - 0.02, T_EXIT + 0.24, t); }
inline double vel(double t) { return (vCruise(t) * (1 - 0.44 * inhale(t)) + jumpV(t)) * dropOut(t); }
inline double velStreak(double t) { return (vCruise(t) + jumpV(t)) * dropOut(t); }
inline double fovOf(double t) { return 1 + 0.05 * sm(0.4, 0.95, t) - 0.03 * win(0.96, 1.06, 1.10, 1.16, t) + 0.12 * sm(1.11, 1.24, t); }
inline double rollOf(double t) { return -0.16 + 0.34 * sm(0, 1.6, t) + 0.06 * sm(1.12, 1.6, t); }
constexpr double STEP = 0.0005;
const int NS = (int)std::ceil((DUR + 0.05) / STEP) + 2;

struct Part { double x, y, rho, sp, zb, lp, s0, w, b; bool fat; double cy; };
struct Pulse { int k; double s0, b; };
struct Bus { int k; double pts[4][2]; double h, b; };
struct Wave { double t0, vp, g; };
const Wave WAVES[3] = { { 0.45, 18, 0.5 }, { 0.84, 24, 0.7 }, { 1.115, 34, 1 } };
constexpr double VR0 = 130, VR1 = 258, SMAX = 4.5, LPU = 7.5, SPMAX = 3.0, LT = 3;
const double US[6] = { 0, 0.3, 0.56, 0.78, 0.92, 1 };
const double CYAN[2] = { 120, 205 }, ICE[2] = { 170, 222 }, PULSE[2] = { 140, 215 };
struct Data {
    bool built = false;
    std::vector<double> STAB;
    double Z_EXIT = 0;
    double HV[6][2];
    std::vector<Part> parts; std::vector<Pulse> pulses; std::vector<Bus> buses;
    double nodeH[400];
    std::vector<P2> path, sub;                 // scratch
} D;

// travelled distance, tabulated once
inline double travel(double t) {
    const double x = std::max(0.0, t) / STEP;
    const int i = std::min(NS - 2, (int)std::floor(x));
    const double f = x - i;
    return D.STAB[i] + (D.STAB[i + 1] - D.STAB[i]) * f;
}
inline double gateR(double t) {
    if (t < T_GC) return F * fovOf(t) / std::max(0.05, D.Z_EXIT - travel(t));
    return GATE_RC * std::exp(GATE_K * (t - T_GC));
}
// per frame
double ZC = 0, V = 0, FG = F, PHI = 0, cP = 1, sP = 0, REV = 0, KX = 0, KY = 0, RIN0 = 4, RIN1 = 28;
// screen position of the cross-section point (x, y) at depth z
inline P2 proj(double x, double y, double z) { const double s = FG / z; return { CX + (x * cP - y * sP) * s + KX * z, CY + (x * sP + y * cP) * s + KY * z }; }
inline P2 ctr(double z) { return { CX + KX * z, CY + KY * z }; }
inline double reveal(double r) { return 1 - sm(REV - 80, REV, r); }
inline double dfx(double x) { x = clamp(x, 0, 1); return 0.4 * x + 0.6 * x * x * (3 - 2 * x); }
inline double softSat(double x) { return x < 0.6 ? x : 1 - 0.4 * std::exp(-(x - 0.6) / 0.4); }
// speed-aware outer fade by depth (always spread over >= 4.5 frames of travel)
inline double dfade(double z, double vrel, double r0, double r1) {
    const double zN = FG / r1, zF = std::max(FG / r0, zN + 4.5 * vrel / 60);
    return dfx((z - zN) / (zF - zN));
}
inline double waveS(const Wave& w, double t) { return D.Z_EXIT - w.vp * (t - w.t0); }
inline double passGlow(const Wave& w, double sw, double t) {
    if (t < w.t0) return 0;
    const double ti = w.t0 + (D.Z_EXIT - sw) / w.vp;
    return w.g * sm(w.t0, w.t0 + 0.03, t) * (t >= ti ? std::exp(-(t - ti) / 0.2) : std::exp(-std::pow((ti - t) / 0.03, 2)));
}
inline double surgeAt(double sw, double t) { double s = 0; for (const Wave& w : WAVES) s += passGlow(w, sw, t); return std::min(1.2, s); }
inline double launchAt(double t) { double s = 0; for (const Wave& w : WAVES) s += w.g * win(w.t0 - 0.03, w.t0, w.t0 + 0.02, w.t0 + 0.22, t); return s; }
inline double tunnelEnv(double t) { return sm(0.0, 0.22, t) * (1 - sm(T_EXIT, T_EXIT + 0.16, t)); }
inline double vig(double r) { return sm(RIN0, RIN1, r) * (1 - sm(VR0, VR1, r)); }
inline double stretchOf(double t) { return std::min(SMAX, velStreak(t) * (0.07 + 0.25 * sm(0.3, 0.95, t))); }

inline void spr(Canvas& c, double x, double y, double s, double a) {
    if (a <= 0.004) return;
    c.Sprite(SPR_LINK, x - s, y - s, 2 * s, 2 * s, std::min(1.0, a));
}
void BakeSprite(std::vector<float>& out) {
    const double st[4] = { 0, 0.18, 0.45, 1 };
    const double col[4][4] = { { 255, 255, 255, 1 }, { 210, 240, 255, 0.85 }, { 100, 185, 255, 0.28 }, { 40, 120, 255, 0 } };
    BakeSprite4(out, st, col);
}
inline Paint Sol(Canvas& c, double r, double g, double b, double a) { return c.Solid(Pm(r, g, b, a)); }
inline void fillCircle(Canvas& c, double x, double y, double r, const Stop* st, int n, double r0 = 0) {
    c.FillEllipse(x, y, r, r, c.RadialX(x, y, r0, r, st, n, kOne));
}

void Build() {
    if (D.built) return;
    D.STAB.assign((size_t)NS, 0.0);
    for (int i = 1; i < NS; ++i) D.STAB[i] = D.STAB[i - 1] + vel((i - 0.5) * STEP) * STEP;
    D.Z_EXIT = travel(T_GC) + F * fovOf(T_GC) / GATE_RC;
    for (int k = 0; k < 6; ++k) { D.HV[k][0] = std::cos(k * HEX); D.HV[k][1] = std::sin(k * HEX); }
    Mul rnd(5150);
    for (int i = 0; i < 300; ++i) {
        double x, y;
        if (rnd() < 0.5) {
            const int k = (int)std::floor(rnd() * 6); const double u = rnd();
            const double* a = D.HV[k]; const double* b = D.HV[(k + 1) % 6];
            x = 0.96 * (a[0] + (b[0] - a[0]) * u); y = 0.96 * (a[1] + (b[1] - a[1]) * u);
        } else {
            const double th = rnd() * kTau; const double r = 0.2 + 0.62 * std::sqrt(rnd());
            x = r * std::cos(th); y = r * std::sin(th);
        }
        Part p; p.x = x; p.y = y; p.rho = std::hypot(x, y);
        p.sp = 0.9 + rnd() * 0.2;
        p.zb = F * p.rho / VR1 - SMAX * p.sp - 0.1;
        p.lp = -p.zb + 3.0 + rnd() * 0.6;
        p.s0 = rnd() * p.lp; p.w = 0.55 + rnd() * 0.8; p.b = 0.4 + 0.6 * rnd(); p.fat = rnd() < 0.12; p.cy = rnd();
        D.parts.push_back(p);
    }
    for (int i = 0; i < 36; ++i) { Pulse p; p.k = i % 6; p.s0 = rnd() * LPU; p.b = 0.6 + 0.4 * rnd(); D.pulses.push_back(p); }
    for (int k = 0; k < 6; ++k)
        for (int sg = 0; sg < 6; ++sg) {
            if (rnd() < 0.3) continue;
            const double sA = 0.25 + sg * RD;
            const int nb = 1 + (int)std::floor(rnd() * 3);
            const int dir = rnd() < 0.5 ? -1 : 1;
            const double sp = 0.055;
            const double ub = 0.14 + 0.52 * rnd(), du = dir * (0.1 + 0.14 * rnd());
            const double za = sA + RD * (0.06 + 0.16 * rnd());
            const double zb = za + RD * (0.1 + 0.18 * rnd());
            const double len = RD * (0.12 + 0.25 * rnd());
            const double h = rnd(), b = 0.55 + 0.45 * rnd();
            for (int q = 0; q < nb; ++q) {
                const double u0 = ub + q * sp, u1 = clamp(u0 + du, 0.05, 0.95);
                const double zbk = zb + (dir > 0 ? (nb - 1 - q) : q) * RD * 0.045;
                const double zj = zbk + RD * 1.3 * std::fabs(u1 - u0);
                const double zc = std::min(sA + RD * 0.95, zj + len);
                Bus B; B.k = k; B.h = h; B.b = b;
                B.pts[0][0] = u0; B.pts[0][1] = za + q * RD * 0.03;
                B.pts[1][0] = u0; B.pts[1][1] = zbk;
                B.pts[2][0] = u1; B.pts[2][1] = zj;
                B.pts[3][0] = u1; B.pts[3][1] = std::max(zj + 0.01, zc);
                D.buses.push_back(B);
            }
        }
    for (int i = 0; i < 400; ++i) D.nodeH[i] = rnd();
    D.built = true;
}

// ── helpers ──
void hexAt(double x0, double y0, double r, double rot) {
    D.path.clear();
    for (int k = 0; k < 6; ++k) { const double a = rot + k * HEX; D.path.push_back({ x0 + std::cos(a) * r, y0 + std::sin(a) * r }); }
}
// the hex with a gap in the middle of every edge, stroked (round caps)
void segHexStroke(Canvas& c, double x0, double y0, double r, double rot, double f, double lw, const Paint& p) {
    for (int k = 0; k < 6; ++k) {
        const double a = rot + k * HEX, ap = a - HEX, an = a + HEX, vx = std::cos(a) * r, vy = std::sin(a) * r;
        D.sub.assign({ { x0 + vx + (std::cos(ap) * r - vx) * f, y0 + vy + (std::sin(ap) * r - vy) * f }, { x0 + vx, y0 + vy },
                       { x0 + vx + (std::cos(an) * r - vx) * f, y0 + vy + (std::sin(an) * r - vy) * f } });
        c.StrokePoly(D.sub, false, lw, p, true);
    }
}
// graded 4-layer line profile on the current (closed) path: wide faint blue
// halo -> thin ice core
void graded(Canvas& c, double th, double a, double core) {
    c.StrokePoly(D.path, true, th * 4.4, Sol(c, 50, 135, 250, std::min(1.0, 0.06 * a)));
    c.StrokePoly(D.path, true, th * 2.5, Sol(c, 80, 165, 255, std::min(1.0, 0.13 * a)));
    c.StrokePoly(D.path, true, th * 1.3, Sol(c, 140, 205, 255, std::min(1.0, 0.32 * a)));
    c.StrokePoly(D.path, true, th * 0.5, Sol(c, 225, 245, 255, std::min(1.0, core * a)));
}
// one light streak along a tunnel ray, tail at depth zt -> head at zh; the
// paint rises from 0 at the tail to a white-hot head and carries the inner
// fade and the vignette; the line stops at VR1. Returns the drawn length.
double rayStroke(Canvas& c, double x, double y, double rho, double zt, double zh, double a, const double* mid, double w, double halo) {
    const double zcl = FG * rho / VR1;
    if (zt <= zcl) return 0;
    const double ze = std::max(zh, zcl);
    const P2 Tp = proj(x, y, zt), Ep = proj(x, y, ze);
    const double len = std::hypot(Ep.x - Tp.x, Ep.y - Tp.y);
    if (len < 0.8) return len;
    const double rt = FG * rho / zt, re = FG * rho / ze, span = std::max(1e-4, zt - zh);
    Stop st[6];
    for (int i = 0; i < 6; ++i) {
        const double u = US[i], r = rt + (re - rt) * u, q = clamp((zt - FG * rho / r) / span, 0, 1);
        const double k1 = sm(0.3, 0.86, q), k2 = sm(0.86, 1, q);
        st[i] = { u, mixr(mixr(45, mid[0], k1), 242, k2), mixr(mixr(115, mid[1], k1), 250, k2), 255, A4(clamp(a * std::pow(q, 1.5) * vig(r), 0, 1)) };
    }
    const int row = c.Grad(st, 6);
    D.sub.assign({ Tp, Ep });
    if (halo > 0.004) {
        Paint g = c.Linear(Tp.x, Tp.y, Ep.x, Ep.y, row, Ga(std::min(1.0, halo))); g.exact = true;
        c.StrokePoly(D.sub, false, w * 2.2, g, true);
    }
    Paint g = c.Linear(Tp.x, Tp.y, Ep.x, Ep.y, row, kOne); g.exact = true;
    c.StrokePoly(D.sub, false, w, g, true);
    return len;
}

// ── layers ──
void drawDark(Canvas& c, double t) {
    const double dk = 0.3 * sm(0.0, 0.35, t) * (1 - sm(T_EXIT - 0.06, T_EXIT + 0.3, t));
    if (dk <= 0.003) return;
    c.blend = BL_OVER;
    const Stop g[6] = { { 0, 2, 6, 18, 0.3 * dk }, { 0.12, 2, 6, 18, 0.8 * dk }, { 0.3, 2, 6, 18, dk }, { 0.6, 2, 6, 18, 0.55 * dk }, { 0.84, 2, 6, 18, 0.1 * dk }, { 1, 2, 6, 18, 0 } };
    fillCircle(c, CX, CY, 290, g, 6);
    c.blend = BL_LIGHTER;
}
// the tunnel walls glow as one soft tube of light (builds with speed)
void drawTube(Canvas& c, double t) {
    const double a = tunnelEnv(t) * (0.06 + 0.15 * std::pow(sm(0.4, 1.3, t), 1.2));
    if (a <= 0.003) return;
    const Stop g[6] = { { 0, 30, 95, 230, 0 }, { 0.3, 35, 105, 235, 0.45 * a }, { 0.56, 40, 110, 240, a }, { 0.78, 25, 80, 220, 0.3 * a }, { 0.92, 22, 72, 212, 0.05 * a }, { 1, 20, 70, 210, 0 } };
    fillCircle(c, CX, CY, 290, g, 6);
}
void drawRings(Canvas& c, double t) {
    const double A = tunnelEnv(t);
    if (A <= 0.002) return;
    const double minorK = 1 - sm(0.5, 0.72, t) + win(0.95, 1.03, 1.1, 1.17, t);   // fine rings only at low speed (and in the inhale)
    const double dzT = std::min(0.3, V * 0.024);                                    // shutter: depth swept in ~1.4 frames
    const double smK = 1 - 0.5 * inhale(t);
    const int i0 = std::max(0, (int)std::floor((ZC - 0.6) / RD)), i1 = (int)std::floor((D.Z_EXIT - 0.35 - 0.25) / RD);
    for (int i = i1; i >= i0; --i) {
        const double sw = 0.25 + i * RD, z = sw - ZC;
        if (z < 0.3) continue;
        const double r = FG / z;
        if (r < 9) continue;
        const bool major = i % 2 == 0;
        const double su = surgeAt(sw, t), wh = std::min(1.0, su);
        const double a0r = A * sm(10, 42, r) * reveal(r) * (major ? 1 : 0.5 * minorK * (1 - 0.3 * sm(110, 200, r))) / (1 + 0.03 * V);
        const double a = a0r * dfade(z, V, 135, 235);
        if (a <= 0.003) continue;
        const double lw = std::min(2.6, std::max(0.6, 0.4 + r / 95));
        const P2 c0 = ctr(z);
        const double x0 = c0.x, y0 = c0.y;
        // motion smear: per edge a trapezoid from where the edge was a shutter
        // time ago to just ahead of it, with a gradient across the band
        const double zb = z + dzT, rb = FG / zb, mv = r - rb, sa = std::min(1.0, a * (1 + 0.5 * su)) * 0.42 * sm(3, 10, mv) * smK;
        if (major && sa > 0.006) {
            const P2 cb = ctr(zb);
            const double xb = cb.x, yb = cb.y, rf = r + 1.3 * lw, uR = (r - rb) / (rf - rb);
            for (int k = 0; k < 6; ++k) {
                const double a0 = PHI + k * HEX, a1 = a0 + HEX, c0_ = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
                const double bx0 = xb + c0_ * rb, by0 = yb + s0 * rb, bx1 = xb + c1 * rb, by1 = yb + s1 * rb;
                const double fx0 = x0 + c0_ * rf, fy0 = y0 + s0 * rf, fx1 = x0 + c1 * rf, fy1 = y0 + s1 * rf;
                const Stop g[5] = { { 0, 60, 140, 250, 0 }, { 0.5 * uR, 70, 155, 250, A4(0.22 * sa) }, { 0.84 * uR, 95, 175, 255, A4(0.62 * sa) },
                                    { uR, 120, 195, 255, A4(sa) }, { 1, 120, 195, 255, 0 } };
                const Paint pg = c.LinearX((bx0 + bx1) / 2, (by0 + by1) / 2, (fx0 + fx1) / 2, (fy0 + fy1) / 2, g, 5, kOne);
                D.sub.assign({ { bx0, by0 }, { bx1, by1 }, { fx1, fy1 }, { fx0, fy0 } });
                c.FillPoly(D.sub, { (bx0 + bx1 + fx0 + fx1) / 4, (by0 + by1 + fy0 + fy1) / 4 }, pg);
            }
        }
        if (major) { hexAt(x0, y0, r, PHI); graded(c, lw * 1.05, a * (1 + 0.6 * su), 0.8 + 0.3 * wh); }
        else segHexStroke(c, x0, y0, r, PHI, 0.36, lw * 0.75, Sol(c, mixr(80, 190, wh), mixr(165, 232, wh), 250, std::min(1.0, 0.8 * a * (1 + 1.2 * su))));
        if (major)
            for (int k = 0; k < 6; ++k) {
                const double h = D.nodeH[(i * 6 + k) % 400], bl = 0.3 + 0.7 * std::pow(0.5 + 0.5 * std::sin(kTau * (h + t * (1.1 + h))), 2);
                const double ang = PHI + k * HEX;
                spr(c, x0 + std::cos(ang) * r, y0 + std::sin(ang) * r, (2.6 + r * 0.045) * (1 + 0.4 * wh), a0r * dfade(z, V, 110, 200) * (0.85 * bl + 1.0 * su));   // nodes fade first
            }
    }
}
void drawRails(Canvas& c, double t) {
    const double A = tunnelEnv(t);
    if (A <= 0.002) return;
    const double zf = std::min(8.0, D.Z_EXIT - ZC), zn = FG / 270;
    const double B = 0.36 * (1 + 0.5 * sm(1.0, 1.3, t)) * sm(1.4, 3, zf / zn);   // the rails retract smoothly as the exit nears
    if (B <= 0.003) return;
    for (int k = 0; k < 6; ++k) {
        const double* v = D.HV[k];
        D.path.clear();
        for (int j = 0; j <= 14; ++j) {
            const double z = zn * std::pow(zf / zn, (double)j / 14);
            if (j < 14 && reveal(FG / z) < 0.02) continue;
            D.path.push_back(proj(v[0], v[1], z));
        }
        if (D.path.size() < 2) continue;
        const P2 p0 = D.path.front(), p1 = D.path.back();
        if (std::hypot(p1.x - p0.x, p1.y - p0.y) < 2) continue;   // never a zero-length gradient
        const Stop g[5] = { { 0, 60, 140, 250, 0 }, { 0.3, 80, 165, 250, 0.4 }, { 0.62, 130, 205, 255, 1 }, { 0.88, 90, 175, 255, 0.4 }, { 1, 80, 170, 255, 0 } };
        const int row = c.Grad(g, 5);
        Paint halo = c.Linear(p0.x, p0.y, p1.x, p1.y, row, Ga(0.16 * A * B)); halo.exact = true;
        Paint core = c.Linear(p0.x, p0.y, p1.x, p1.y, row, Ga(A * B)); core.exact = true;
        c.StrokePoly(D.path, false, 4.5, halo, true);
        c.StrokePoly(D.path, false, 1.0, core, true);
    }
}
// circuitry: PCB buses on the walls, each trace with its own continuous
// brightness (a travelling data wave, a surge as a signal passes)
void drawBuses(Canvas& c, double t) {
    const double A = tunnelEnv(t);
    if (A <= 0.002) return;
    const double zc = FG / 280, B = A * 0.85 * (1 + 0.5 * sm(1.0, 1.3, t));
    struct Pad { double x, y, r, a; };
    static std::vector<Pad> pads;
    pads.clear();
    for (const Bus& bu : D.buses) {
        const double* a0 = D.HV[bu.k]; const double* a1 = D.HV[(bu.k + 1) % 6];
        const double(*P)[2] = bu.pts;
        const int n0 = (int)std::ceil((ZC + zc - P[3][1]) / LT), n1 = (int)std::floor((ZC + 6.5 - P[0][1]) / LT);
        for (int n = n0; n <= n1; ++n) {
            const double o = n * LT;
            if (P[3][1] + o > D.Z_EXIT - 0.25) continue;
            double pts[4][3];
            for (int j = 0; j < 4; ++j) {
                const double u = P[j][0], s = P[j][1];
                pts[j][0] = 0.985 * (a0[0] + (a1[0] - a0[0]) * u); pts[j][1] = 0.985 * (a0[1] + (a1[1] - a0[1]) * u); pts[j][2] = s + o - ZC;
            }
            int st = 0;
            while (st < 3 && pts[st + 1][2] < zc) ++st;
            if (pts[3][2] < zc) continue;
            double p0[3] = { pts[st][0], pts[st][1], pts[st][2] };
            if (p0[2] < zc) {
                const double* q = pts[st + 1]; const double f = (zc - p0[2]) / (q[2] - p0[2]);
                p0[0] = p0[0] + (q[0] - p0[0]) * f; p0[1] = p0[1] + (q[1] - p0[1]) * f; p0[2] = zc;
            }
            const double rn = FG / p0[2], rf = FG / pts[3][2];
            const double fo = dfade(p0[2], V, 135, 235) * sm(10, 45, rf) * (1 - sm(5, 6.4, p0[2])) * reveal(rn);
            if (fo < 0.01) continue;
            const double wave = 0.3 + 0.7 * std::pow(0.5 + 0.5 * std::sin(kTau * ((P[0][1] + o) * 0.5 + t * 2.6 + bu.h)), 3);
            const double al = softSat(B * bu.b * wave * (1 + 0.9 * surgeAt(P[0][1] + o, t)) * fo);
            if (al < 0.01) continue;
            D.path.clear();
            D.path.push_back(proj(p0[0], p0[1], p0[2]));
            for (int j = st + 1; j < 4; ++j) D.path.push_back(proj(pts[j][0], pts[j][1], pts[j][2]));
            const double rm = 0.5 * (rn + rf), lw = clamp(0.45 + rm / 120, 0.6, 1.5), hot = sm(0.5, 1, al);
            if (hot > 0.02) c.StrokePoly(D.path, false, std::min(3.0, lw * 2.6), Sol(c, 60, 150, 255, A4(0.16 * al * hot)), true);
            c.StrokePoly(D.path, false, lw, Sol(c, mixr(95, 165, hot), mixr(180, 228, hot), 255, A4(al)), true);
            const P2 e = D.path.back();
            pads.push_back({ e.x, e.y, 0.75 + 0.75 * sm(40, 170, rf), al });
            if (st == 0) pads.push_back({ D.path[0].x, D.path[0].y, 0.75 + 0.75 * sm(40, 170, rn), al });
        }
    }
    for (const Pad& p : pads) {
        const double aa = std::min(1.0, 1.1 * p.a);
        if (aa <= 0.01) continue;
        c.FillDot(p.x, p.y, p.r, Pm(185, 232, 255, A4(aa)), false);
    }
}
void drawPulses(Canvas& c, double t) {
    const double A = tunnelEnv(t);
    if (A <= 0.002) return;
    const double S = std::min(SPMAX, 0.2 + 0.6 * stretchOf(t)), B = 0.7 + 0.4 * sm(1.0, 1.3, t), ze = D.Z_EXIT - ZC, zcl = FG / VR1;
    for (const Pulse& p : D.pulses) {
        const double* v = D.HV[p.k];
        const double zb = F / VR1 - SPMAX - 0.1, d = fmodp(p.s0 - ZC - 2.2 * t, LPU), z = zb + d;
        const double a = std::min(1.0, A * p.b * B * (1 - sm(LPU - 1.6, LPU - 0.1, d)) * sm(0, 0.5, ze - z));
        if (a <= 0.004) continue;
        const double rh = z > zcl ? FG / z : VR1;
        rayStroke(c, v[0], v[1], 1, z + S, z, a, PULSE, 1.1 + rh / 120, 0);
        if (z > zcl) { const P2 h = proj(v[0], v[1], z); spr(c, h.x, h.y, 2.6 + rh * 0.04, a * 0.85 * dfade(z, V + 2.2, 110, 240) * sm(8, 30, rh)); }
    }
    // signal-wave heads: all six rails fire together
    for (const Wave& w : WAVES) {
        if (t < w.t0) continue;
        const double z = waveS(w, t) - ZC;
        const double tail = std::min(std::max(0.0, ze - z), 0.45 + 0.02 * (w.vp + V));
        if (tail < 0.02) continue;
        const double a = A * 0.8 * w.g * sm(w.t0, w.t0 + 0.05, t);
        if (a <= 0.004) continue;
        const double rh = z > zcl ? FG / z : VR1;
        for (int k = 0; k < 6; ++k) {
            const double* v = D.HV[k];
            rayStroke(c, v[0], v[1], 1, z + tail, z, a, PULSE, 1.2 + rh / 110, 0.08);
            if (z > zcl) { const P2 h = proj(v[0], v[1], z); spr(c, h.x, h.y, 4 + rh * 0.06, a * dfade(z, V + w.vp, 110, 240) * sm(6, 30, rh)); }
        }
    }
}
void drawStreaks(Canvas& c, double t) {
    const double env = sm(0.03, 0.3, t) * (1 - 0.35 * sm(T_EXIT + 0.02, T_EXIT + 0.14, t)) * (1 - sm(T_EXIT + 0.06, 2.06, t));
    if (env <= 0.003) return;
    const double S = stretchOf(t), boost = (0.62 + 0.38 * sm(0.45, 1.25, t)) * (1 + 0.15 * sm(1.15, 1.4, t));
    const double bootDot = 0.35 + 0.65 * sm(0.3, 0.75, t);
    for (const Part& p : D.parts) {
        const double d = fmodp(p.s0 - ZC * p.sp, p.lp), zh = p.zb + d, zt = zh + S * p.sp, zcl = FG * p.rho / VR1;
        if (zt <= zcl) continue;
        const double a = std::min(1.0, env * boost * p.b * (1 - sm(p.lp - 1.0, p.lp - 0.05, d)));
        if (a <= 0.006) continue;
        const double rh = zh > zcl ? FG * p.rho / zh : VR1, rt = FG * p.rho / zt;
        const double w = p.w * (0.5 + 0.5 * std::min(1.4, rh / 130)) * (p.fat ? 1.3 : 1);
        const double len = rayStroke(c, p.x, p.y, p.rho, zt, zh, a, p.cy < 0.35 ? CYAN : ICE, w, p.fat ? 0.11 * sm(8, 26, rh - rt) : 0);
        if (zh > zcl) {   // star point while short; it grows with nearness
            const double da = a * 0.8 * (1 - sm(3, 12, len)) * bootDot * vig(rh);
            if (da > 0.006) {
                const P2 h = proj(p.x, p.y, zh);
                c.FillDot(h.x, h.y, (0.25 + 0.55 * sm(10, 150, rh)) * (0.6 + 0.5 * p.w), Pm(235, 248, 255, A4(da)), false);
            }
        }
    }
}
void drawExit(Canvas& c, double t) {
    const double ze = D.Z_EXIT - ZC, ho = 1 - sm(T_EXIT - 0.05, T_EXIT + 0.03, t);
    if (ho <= 0.002) return;
    const double re = gateR(t);
    const P2 ec = ctr(std::max(ze, 0.3));
    const double ex = ec.x, ey = ec.y, vis = sm(0.0, 0.3, t), lf = launchAt(t);
    // the light at the end: a peaked point; its white core stays small
    const double I = std::min(0.7, vis * (0.5 + 0.25 * sm(0.9, 1.45, t) + 0.15 * inhale(t) + 0.3 * lf)) * (1 - 0.55 * sm(90, 200, re)) * ho;
    const double RL = std::min(220.0, re * 1.15 + 14);
    if (I > 0.003) {
        const double o1 = std::min(0.1, (4 + 0.05 * re) / RL), o2 = std::min(0.45, o1 + 0.14 + 0.16 * sm(30, 160, re));
        const Stop g[6] = { { 0, 255, 255, 255, I }, { o1, 205, 235, 255, 0.45 * I }, { o2, 110, 185, 255, 0.2 * I }, { 0.66, 60, 135, 245, 0.06 * I },
                            { 0.86, 40, 105, 235, 0.015 * I }, { 1, 30, 90, 230, 0 } };
        fillCircle(c, ex, ey, RL, g, 6);
        spr(c, ex, ey, (6 + re * 0.07) * (1 + 0.35 * lf), I * 0.75);
    }
    const double hz = vis * (0.1 + 0.14 * sm(1.0, 1.4, t) + 0.08 * lf) * (1 - sm(T_EXIT - 0.1, T_EXIT, t));
    if (hz > 0.003) {
        const double R = 80 + 70 * sm(1.0, 1.45, t);
        const Stop g[3] = { { 0, 120, 200, 255, hz }, { 0.35, 60, 135, 245, 0.45 * hz }, { 1, 30, 80, 220, 0 } };
        fillCircle(c, ex, ey, R, g, 3);
    }
    // the exit gate: rushes in, then sweeps out over 4-5 frames
    const double pa = vis * (0.45 + 0.55 * sm(0.9, 1.4, t)) * (1 - dfx((re - 140) / 170)) * sm(10, 24, re);
    if (pa > 0.003) {
        const double th = std::min(3.0, 0.9 + re / 110);
        hexAt(ex, ey, re, PHI); graded(c, th, pa, 0.85);
        const double ns = pa * 0.85 * (1 - sm(110, 210, re));
        for (int k = 0; k < 6; ++k) { const double a = PHI + k * HEX; spr(c, ex + std::cos(a) * re, ey + std::sin(a) * re, 4 + re * 0.05, ns); }
    }
}
// boot: the light at the end ignites with a glint, and a power-on hex runs
// outward as the tunnel lights up
void drawBoot(Canvas& c, double t) {
    const P2 vc = ctr(D.Z_EXIT - ZC);
    const double vx = vc.x, vy = vc.y;
    const double ig = win(0.0, 0.07, 0.1, 0.32, t);
    if (ig > 0.003) {
        spr(c, vx, vy, 10 + 26 * ig, ig);
        const double L = 40 + 70 * sm(0.02, 0.2, t);
        const double dirs[2][3] = { { 1, 0, 1 }, { 0, 1, 0.45 } };
        for (const auto& dd : dirs) {
            const double dx = dd[0], dy = dd[1], m = dd[2];
            const double x0 = vx - dx * L * m, y0 = vy - dy * L * m, x1 = vx + dx * L * m, y1 = vy + dy * L * m;
            const Stop g[3] = { { 0, 90, 170, 255, 0 }, { 0.5, 230, 247, 255, 1 }, { 1, 90, 170, 255, 0 } };
            const int row = c.Grad(g, 3);
            Paint pa = c.Linear(x0, y0, x1, y1, row, Ga(0.12 * ig)); pa.exact = true;
            Paint pb = c.Linear(x0, y0, x1, y1, row, Ga(0.75 * ig)); pb.exact = true;
            D.sub.assign({ { x0, y0 }, { x1, y1 } });
            c.StrokePoly(D.sub, false, 4.5, pa, true);
            c.StrokePoly(D.sub, false, 1.4, pb, true);
        }
    }
    const double r = std::max(4.0, REV - 45), bp = sm(0.04, 0.1, t) * (1 - sm(0.3, 0.45, t)) * (1 - sm(150, 250, r));
    if (bp > 0.003) {
        const P2 hc = ctr(FG / r);
        hexAt(hc.x, hc.y, r, PHI);
        c.StrokePoly(D.path, true, 6, Sol(c, 60, 150, 255, 0.12 * bp));
        c.StrokePoly(D.path, true, 1.3, Sol(c, 170, 225, 255, 0.6 * bp));
    }
}
// inhale: two faint hexes, aligned with the tunnel, contract into the light
void drawCharge(Canvas& c, double t) {
    const double ze = std::max(0.3, D.Z_EXIT - ZC);
    const P2 ec = ctr(ze);
    const double re = gateR(t);
    const double ch[2][2] = { { 0.97, 1 }, { 1.04, 0.7 } };
    for (const auto& cc : ch) {
        const double t0 = cc[0], m = cc[1], u = (t - t0) / 0.17;
        if (u <= 0 || u >= 1) continue;
        const double e = u * u * (3 - 2 * u), r = re + (105 - re) * (1 - e) * (1 - e), a = m * std::sin(kPi * u) * 0.5 * sm(re + 4, re + 30, r);
        if (a <= 0.003) continue;
        hexAt(ec.x, ec.y, r, PHI + 0.08 * (1 - e)); graded(c, 1.0, a, 0.85);
    }
}
void drawArrival(Canvas& c, double t) {
    const double cool = sm(1.66, 2.1, t);   // the lingering light cools from ice-white to blue
    // arrival flash: a broad blue-white wash, up within 2 frames, decaying over ~0.12 s
    const double fw = sm(T_EXIT - 0.035, T_EXIT, t) * std::exp(-std::max(0.0, t - T_EXIT) / 0.13);
    if (fw > 0.002) {
        const Stop g[6] = { { 0, 160, 210, 255, 0.36 * fw }, { 0.2, 125, 190, 255, 0.3 * fw }, { 0.42, 85, 160, 250, 0.19 * fw }, { 0.64, 50, 120, 240, 0.08 * fw },
                            { 0.84, 30, 85, 215, 0.02 * fw }, { 1, 20, 60, 190, 0 } };
        fillCircle(c, CX, CY, 290, g, 6);
    }
    // core bloom: a peaked falloff; lingers and cools
    const double fl = sm(1.50, T_EXIT, t) * std::exp(-std::max(0.0, t - T_EXIT) / 0.18) * (1 - sm(2.0, 2.3, t));
    if (fl > 0.002) {
        const Stop g[6] = { { 0, mixr(225, 150, cool), mixr(240, 210, cool), 255, 0.42 * fl }, { 0.07, mixr(185, 110, cool), mixr(225, 185, cool), 255, 0.26 * fl },
                            { 0.2, 95, 175, 255, 0.11 * fl }, { 0.45, 50, 125, 240, 0.04 * fl }, { 0.75, 30, 85, 215, 0.01 * fl }, { 1, 20, 60, 190, 0 } };
        fillCircle(c, CX, CY, 190, g, 6);
    }
    const double ce = sm(1.47, T_EXIT, t) * (1 - sm(1.9, 2.36, t));   // hot pinpoint core
    if (ce > 0.002) {
        const double cr = 6 + 5 * fl + 3 * ce;
        const Stop g[4] = { { 0, mixr(255, 165, cool), mixr(255, 218, cool), 255, ce }, { 0.35, mixr(235, 140, cool), mixr(248, 205, cool), 255, 0.55 * ce },
                            { 0.7, 130, 200, 255, 0.18 * ce }, { 1, 90, 170, 255, 0 } };
        fillCircle(c, CX, CY, cr, g, 4);
    }
    const double PH = rollOf(T_EXIT + 0.04), PS = PH + kPi / 6;   // the shock hexes are turned 30 degrees off the tunnel
    // soft pressure wave (concentric annulus, no rim)
    {
        const double u = (t - T_EXIT - 0.015) / 0.5;
        if (u > 0 && u < 1) {
            const double r = 18 + 240 * easeOut(u), w = 18 + 44 * u, a = 0.15 * sm(0, 0.1, u) * std::pow(1 - u, 2);
            const Stop g[3] = { { 0, 50, 130, 255, 0 }, { 0.5, 80, 160, 255, a }, { 1, 50, 130, 255, 0 } };
            fillCircle(c, CX, CY, r + w, g, 3, std::max(0.0, r - w));
        }
    }
    // shock hexes born at the core after the gate has swept out
    const double sh[2][2] = { { 0.05, 1 }, { 0.13, 0.55 } };
    for (const auto& s : sh) {
        const double u = (t - T_EXIT - s[0]) / 0.6;
        if (u <= 0 || u >= 1) continue;
        const double r = 14 + 216 * easeOut(u), a = std::pow(1 - u, 1.6) * 0.75 * s[1] * sm(0, 0.09, u);
        hexAt(CX, CY, r, PS + 0.1 * u); graded(c, 1.6, a, 0.75);
    }
    // six hex-aligned spokes from the core, brief and low
    const double ae = sm(T_EXIT - 0.03, T_EXIT, t) * (1 - sm(T_EXIT + 0.03, T_EXIT + 0.2, t));
    if (ae > 0.003) {
        const double L = 50 + 80 * easeOut((t - T_EXIT + 0.03) / 0.22);
        for (int k = 0; k < 6; ++k) {
            const double an = PH + k * HEX, x1 = CX + std::cos(an) * L, y1 = CY + std::sin(an) * L;
            const Stop g[3] = { { 0, 235, 250, 255, 1 }, { 0.3, 150, 210, 255, 0.5 }, { 1, 70, 150, 255, 0 } };
            const int row = c.Grad(g, 3);
            D.sub.assign({ { CX, CY }, { x1, y1 } });
            const double lws[3] = { 6, 2.6, 1.1 }, gas[3] = { 0.07, 0.15, 0.5 };
            for (int q = 0; q < 3; ++q) {
                Paint p = c.Linear(CX, CY, x1, y1, row, Ga(gas[q] * ae)); p.exact = true;
                c.StrokePoly(D.sub, false, lws[q], p, true);
            }
        }
    }
    // anamorphic cross flare: graded profile; the white centre dies first
    const double fe = sm(T_EXIT - 0.07, T_EXIT + 0.01, t) * (1 - sm(T_EXIT + 0.2, T_EXIT + 0.62, t));
    if (fe > 0.002) {
        const double L = 140 + 70 * sm(T_EXIT - 0.07, T_EXIT + 0.05, t) - 40 * sm(T_EXIT + 0.22, T_EXIT + 0.62, t), wc = fe * fe;
        const double arms[2][4] = { { 1, 0, L, 2.6 }, { 0, 1, L * 0.42, 2.0 } };
        for (const auto& ar : arms) {
            const double dx = ar[0], dy = ar[1], len = ar[2], th = ar[3];
            const double x0 = CX - dx * len, y0 = CY - dy * len, x1 = CX + dx * len, y1 = CY + dy * len;
            const Stop lg[6] = { { 0, 70, 150, 255, 0 }, { 0.3, 100, 180, 255, 0.12 * fe }, { 0.45, 160, 215, 255, 0.55 * fe }, { 0.55, 160, 215, 255, 0.55 * fe },
                                 { 0.7, 100, 180, 255, 0.12 * fe }, { 1, 70, 150, 255, 0 } };
            const int row = c.Grad(lg, 6);
            D.sub.assign({ { x0, y0 }, { x1, y1 } });
            const double lwk[3] = { 4.4, 2.5, 1.3 }, gas[3] = { 0.06, 0.13, 0.3 };
            for (int q = 0; q < 3; ++q) {
                Paint p = c.Linear(x0, y0, x1, y1, row, Ga(gas[q])); p.exact = true;
                c.StrokePoly(D.sub, false, th * lwk[q], p, true);
            }
            const Stop lc[5] = { { 0.3, 110, 190, 255, 0 }, { 0.43, 160, 215, 255, 0.45 * fe }, { 0.5, 240, 250, 255, 0.3 * fe + 0.6 * wc },
                                 { 0.57, 160, 215, 255, 0.45 * fe }, { 0.7, 110, 190, 255, 0 } };
            c.StrokePoly(D.sub, false, th * 0.5, c.LinearX(x0, y0, x1, y1, lc, 5, Ga(0.75)), true);
        }
    }
    // circuit seal: the summon's mark settles around the core, then expands and dissolves
    const double se = sm(T_EXIT + 0.03, T_EXIT + 0.16, t) * (1 - sm(1.95, 2.36, t));
    if (se > 0.002) {
        const double g0 = easeOut((t - T_EXIT - 0.03) / 0.32), r = 62 + 8 * g0 + 10 * sm(1.95, 2.36, t), rot = PH + 0.35 * (1 - g0);
        {
            const Stop g[3] = { { 0, 40, 120, 250, 0 }, { 0.5, 60, 145, 255, 0.07 * se }, { 1, 40, 120, 250, 0 } };
            fillCircle(c, CX, CY, r + 16, g, 3, r - 16);   // soft glow band under the seal
        }
        hexAt(CX, CY, r, rot); graded(c, 1.7, se, 0.6);
        hexAt(CX, CY, r * 0.64, rot + kPi / 6);
        c.StrokePoly(D.path, true, 3, Sol(c, 60, 150, 255, 0.07 * se));
        c.StrokePoly(D.path, true, 0.9, Sol(c, 110, 195, 255, 0.4 * se));
        const double ln = 48 * easeOut((t - T_EXIT - 0.07) / 0.35);
        for (int k = 0; k < 6; ++k) {
            const double a = rot + k * HEX, dx = std::cos(a), dy = std::sin(a), nx = -dy, ny = dx, sg = k % 2 ? 1 : -1;
            const double x0 = CX + dx * r, y0 = CY + dy * r, x1 = x0 + dx * ln * 0.5, y1 = y0 + dy * ln * 0.5;
            const double x2 = x1 + (dx * 0.7 + nx * 0.7 * sg) * ln * 0.35, y2 = y1 + (dy * 0.7 + ny * 0.7 * sg) * ln * 0.35;
            if (ln > 1) {
                D.sub.assign({ { x0, y0 }, { x1, y1 }, { x2, y2 } });
                c.StrokePoly(D.sub, false, 2.8, Sol(c, 60, 150, 255, 0.07 * se), true);
                c.StrokePoly(D.sub, false, 1.0, Sol(c, 120, 200, 255, 0.5 * se), true);
                c.FillDot(x2, y2, 1.6, Pm(200, 240, 255, 0.65 * se), false);
            }
            spr(c, x0, y0, 6.5, se * 0.8);
        }
    }
}
void Draw(Canvas& c, double t) {
    Build();
    if (!(t > 0 && t < DUR)) return;
    ZC = travel(t); V = vel(t); FG = F * fovOf(t); PHI = rollOf(t); cP = std::cos(PHI); sP = std::sin(PHI);
    const double bend = 2.6 * sm(0.05, 0.4, t) * (1 - sm(0.5, 1.3, t)), psi = 0.9 + 1.4 * t;
    KX = bend * std::cos(psi); KY = bend * std::sin(psi) * 0.7;
    REV = 20 + 440 * sm(0.03, 0.5, t);
    const double kc = win(1.42, 1.52, 1.7, 1.85, t);   // around the arrival, streak heads stay out of the hot centre
    RIN0 = 4 + 8 * kc; RIN1 = 28 + 18 * kc;
    c.blend = BL_LIGHTER;
    drawDark(c, t);
    drawTube(c, t);
    drawExit(c, t);
    drawBuses(c, t);
    drawRails(c, t);
    drawRings(c, t);
    drawPulses(c, t);
    drawStreaks(c, t);
    drawBoot(c, t);
    drawCharge(c, t);
    drawArrival(c, t);
}
} // namespace link

// ══ FUSION (fusion_final.html) ═══════════════════════════════════════════════
// 400x640 frame, 2.25 s, t in seconds. Two small spiral galaxies, a warm red
// one and a cool blue one, lie on one tilted disk seen through a perspective
// camera (the Synchro's roll). They spiral in and are stripped into one
// shared spiral that turns magenta from the core; the nuclei whirl together
// with interlocking comet trails, the spiral inhales and they touch. The
// contact bloom cools to a magenta heart while a warm and a cool shock wave
// convert every strand to magenta/pink as they pass it; the fused spiral
// unfurls and clears from the inside out. No blur: every soft edge is a
// gradient.
namespace fusion {
constexpr double W = 400, H = 640, DUR = 2.25, CX = W / 2, CY = H / 2;
constexpr double BX0 = -52, BY0 = 176, BX1 = 452, BY1 = 480;
constexpr double T_IGN = 1.25;                    // contact / ignition
typedef std::array<double, 3> C3;
struct P3 { double x, y, f; };

inline double C01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline double sm(double a, double b, double x) { x = C01((x - a) / (b - a)); return x * x * (3 - 2 * x); }
inline double eoX(double u, double k) { u = C01(u); return (1 - std::exp(-k * u)) / (1 - std::exp(-k)); }
inline double ein(double u) { u = C01(u); return u * u; }
inline double PULL(double t) { return sm(T_IGN - 0.15, T_IGN, t); }   // the inhale before contact
inline C3 mix(const C3& A, const C3& B, double f) { return { A[0] + (B[0] - A[0]) * f, A[1] + (B[1] - A[1]) * f, A[2] + (B[2] - A[2]) * f }; }
// The page's rgba(col, a): channels rounded, alpha clamped, 4 decimals.
inline std::array<float, 4> rgba(const C3& c, double a) { return Pm(RoundP(c[0]), RoundP(c[1]), RoundP(c[2]), A4(a)); }
inline Stop Sg(double o, const C3& c, double a) { return { o, RoundP(c[0]), RoundP(c[1]), RoundP(c[2]), A4(a) }; }

// ── palette ──
const C3 RP[4] = { { 255, 64, 40 }, { 255, 112, 58 }, { 255, 165, 125 }, { 236, 42, 84 } };     // warm energy
const C3 BP[4] = { { 56, 100, 255 }, { 82, 152, 255 }, { 165, 198, 255 }, { 104, 82, 255 } };   // cool energy
const C3 MAG = { 255, 68, 206 }, PINK = { 255, 160, 228 }, HOT = { 255, 222, 244 }, PWHITE = { 255, 230, 246 },
         WHITE = { 255, 250, 253 }, VIOL = { 160, 84, 255 }, LILAC = { 222, 186, 255 };
const C3 NUC[2] = { { 255, 98, 62 }, { 84, 132, 255 } };
struct NucT { C3 deep, mid, hot; };
const NucT NUCT[2] = { { { 255, 54, 40 }, { 255, 108, 72 }, { 255, 206, 170 } }, { { 58, 110, 255 }, { 112, 170, 255 }, { 205, 228, 255 } } };
const C3 POOL[2] = { { 255, 64, 40 }, { 52, 96, 255 } };

// ── camera (set per frame) ──
double cP, sP, CS, cR, sR, ROLL, ASP;
constexpr double CD = 950;
// 3D point (x right, y up off the disk, z away from the camera) -> screen + scale
inline P3 pj(double x, double y, double z) {
    const double f = CS * CD / (CD + z * cP - y * sP);
    const double px = x * f, py = -(z * sP + y * cP) * f;
    return { CX + px * cR - py * sR, CY + px * sR + py * cR, f };
}
// polar on the disk (sin(th) > 0 = near side), and disk cartesian
inline P3 pp(double r, double th, double h = 0) { double sn, cs; SinCos(th, sn, cs); return pj(r * cs, h, -r * sn); }
inline P3 dp(double X, double Y) { return pj(X, 0, -Y); }
struct Ell { double x, y, a, b; };
// a projected circle of radius r (height h): centre and half axes, before the roll
Ell circEll(double r, double h = 0) {
    auto f = [&](double z) { return CS * CD / (CD + z * cP - h * sP); };
    const double yF = -(r * sP + h * cP) * f(r), yN = -(-r * sP + h * cP) * f(-r);
    const double yc = (yF + yN) / 2, b = std::fabs(yN - yF) / 2;
    double a = 0;
    for (int i = 0; i <= 24; ++i) { const double th = (double)i / 24 * kPi, x = r * std::sin(th), z = r * std::cos(th); a = std::max(a, x * f(z)); }
    return { CX - yc * sR, CY + yc * cR, a, b };
}
void setCam(double t) {
    const double deg = 35 - 2 * sm(0.2, 1.2, t) - 6 * sm(T_IGN, DUR, t);
    const double ph = deg * kPi / 180; cP = std::cos(ph); sP = std::sin(ph);
    const double kick = 0.025 * sm(T_IGN - 0.01, T_IGN + 0.05, t) * (1 - sm(T_IGN + 0.05, T_IGN + 0.6, t));
    CS = 0.94 + 0.06 * sm(0.0, 1.2, t) + kick;
    ROLL = -0.09 - 0.05 * sm(0.2, 2.2, t); cR = std::cos(ROLL); sR = std::sin(ROLL);
    const Ell E = circEll(60); ASP = E.b / E.a;
}

// soft elliptical glow lying in the disk: a concentric radial gradient,
// rolled with the disk and squashed to its aspect
void ellGlow(Canvas& c, double x, double y, double a, double b, const Stop* st, int n) {
    if (a < 0.5) return;
    c.Save(); c.Translate(x, y); c.Rotate(ROLL); c.Scale(1, b / a);
    c.FillEllipse(0, 0, a, a, c.RadialX(0, 0, 0, a, st, n, kOne));
    c.Restore();
}
// soft round glow facing the viewer (a light source)
void roundGlow(Canvas& c, double x, double y, double R, const Stop* st, int n) {
    if (R < 0.5) return;
    c.FillEllipse(x, y, R, R, c.RadialX(x, y, 0, R, st, n, kOne));
}
// soft wave around a circle on the disk (no drawn outline)
void ringBand(Canvas& c, double R, double w, const C3& col, const C3& peak, double a) {
    if (a < 0.001) return;
    const Ell E = circEll(R);
    const double ao = E.a + 2.0 * w, ai = std::max(0.0, E.a - 3.2 * w), o1 = std::max(ai, E.a - 1.6 * w);
    const Stop g[6] = { Sg(0, col, 0), Sg(ai / ao, col, 0), Sg(o1 / ao, col, 0.22 * a), Sg((E.a - 0.35 * w) / ao, peak, a),
                        Sg((E.a + 0.55 * w) / ao, col, 0.36 * a), Sg(1, col, 0) };
    ellGlow(c, E.x, E.y, ao, E.b * ao / E.a, g, 6);
}
// a filament: one moveTo + <= 3 lineTo, solid colour
inline void fil(Canvas& c, const P2* pts, int n, const C3& col, double a, double lw, bool round) {
    if (a < 0.0015 || n < 2) return;
    c.Filament(pts, n, lw, rgba(col, a), round);
}
inline void dot(Canvas& c, double x, double y, double r, const C3& col, double a) {
    if (a < 0.002 || r < 0.15) return;
    c.FillDot(x, y, r, rgba(col, a), true);
}
// drawImage of a sprite at globalAlpha a, squashed vertically by sq
inline void sprite(Canvas& c, int layer, double x, double y, double size, double a, double sq = 1) {
    if (a < 0.01) return;
    c.Sprite(layer, x - size / 2, y - size * sq / 2, size, size * sq, std::min(1.0, a));
}
// The page's three sprites: white-pink, red and blue blobs (stops 0, .18, .45, 1).
void BakeSprites(std::vector<float>& out) {
    const double st[4] = { 0, 0.18, 0.45, 1 };
    const double w[4][4] = { { 255, 250, 253, 1 }, { 255, 214, 240, 0.55 }, { 240, 140, 222, 0.16 }, { 200, 90, 230, 0 } };
    const double r[4][4] = { { 255, 240, 230, 1 }, { 255, 150, 110, 0.55 }, { 255, 80, 50, 0.16 }, { 255, 50, 30, 0 } };
    const double b[4][4] = { { 235, 242, 255, 1 }, { 140, 180, 255, 0.55 }, { 70, 110, 255, 0.16 }, { 50, 80, 255, 0 } };
    BakeSprite4(out, st, w);   // SPR_FUS_W
    BakeSprite4(out, st, r);   // SPR_FUS_R
    BakeSprite4(out, st, b);   // SPR_FUS_B
}

// ── tabulated integrals (pure functions of t) ──
constexpr double SDT = 1.0 / 2000, IT0 = -0.1;
const int NIT = (int)std::ceil((DUR + 0.4) / SDT) + 2;
struct Integ {
    std::vector<double> A;
    template <class Fn> void Make(Fn fn) {
        A.assign((size_t)NIT, 0.0);
        for (int i = 1; i < NIT; ++i) { const double t0 = IT0 + (i - 1) * SDT; A[i] = A[i - 1] + 0.5 * (fn(t0) + fn(t0 + SDT)) * SDT; }
    }
    double operator()(double t) const {
        const double f = (t - IT0) / SDT;
        const int i = std::max(0, std::min(NIT - 2, (int)std::floor(f)));
        return A[i] + (A[i + 1] - A[i]) * (f - i);
    }
};
// separation of the two nuclei: a slow approach, then the plunge into contact at T_IGN
inline double sepD(double t) { return t >= T_IGN ? 0 : 206 * (1 - 0.14 * sm(0, 0.55, t)) * std::pow(C01((T_IGN - t) / T_IGN), 0.6); }
// binary orbit: Kepler-like, faster as they close, with a smooth cap (no
// kink in the plunge, never more than ~18 deg a 60 fps frame)
constexpr double WMAX = 19;
inline double orbW(double t) {
    if (t >= T_IGN) return 0;
    const double w = 1.6 * std::pow(206 / std::max(1.0, sepD(t)), 1.5);
    return w / std::cbrt(1 + std::pow(w / WMAX, 3));
}
// shock wave (disk units) and the conversion front just ahead of its crest
inline double shockR(double u) { return 14 + 186 * eoX(u / 1.0, 5.0); }
inline double shockW(double u) { return 5 + 22 * C01(u / 0.8); }
inline double convR(double u) { return u <= 0 ? -99 : shockR(u) + 2.2 * shockW(u); }

// ── particle tables (fixed seed) ──
inline double GS(double s) { return -std::log(0.15 + s); }
// A galaxy particle (strand, dust grain, glint or a nebula anchor): the
// page's fields, its prep() constants, and what depends only on its own s.
struct Gp {
    int g = 0, arm = 0; double s = 0, j = 0, rj = 0, ev = 1, b = 0; int c = 0; double w0 = 0, w1 = 0;
    double len = 0, sz = 0, ph = 0, f = 0, fr = 0; bool hot = false;
    double gsv = 0, gP = 0, lb = 0, rcf = 0, rlf = 0;
    double kS = 0, hot2 = 0; C3 base{}, pre{}, post{};          // colour
    double pv0 = 0, pvq = 0, pv3 = 0, pb0 = 0, pA = 0, pB = 0;  // light profiles
};
struct Ember { double a, V, dl, life, vy, sw, b; int g, c; bool hot; double ph, f; };
struct Rip { double t0, r0; };
// the state at time t
struct St {
    double t, u, d, ph, gs, pc, Rg, kw, Rc, kc, bu, po;
    double centerX[2], centerY[2];
};
struct Data {
    bool built = false;
    Integ orbPh, galPh, diskPh;
    std::vector<Gp> strands, dust, glints;
    Gp NEB[2][9];
    std::vector<Ember> embers;
    std::vector<Rip> RIP;                      // chirp ripples: one per quarter turn of the pair from 0.5 s
    double ARMOFF = 0;                         // arm-tip orientation for the clear-out
    std::vector<P2> path;                      // scratch
} D;

St ST(double t) {
    St S;
    S.t = t; S.u = t - T_IGN;
    S.d = sepD(t); S.ph = D.orbPh(t); S.gs = D.galPh(t); S.pc = D.diskPh(t);
    // The two galaxy centres are shared by all particles and trail samples.
    for (int i = 0; i < 2; ++i) {
        double sn, cs;
        SinCos(i * kPi - S.ph, sn, cs);
        S.centerX[i] = (S.d / 2) * cs;
        S.centerY[i] = (S.d / 2) * sn;
    }
    S.Rg = 64 * (1 - 0.35 * sm(0.35, 1.2, t));
    S.kw = 2.3 + 1.2 * sm(0.2, 1.1, t);
    // the shared spiral contracts from 120 to 70 (never to a dot), then unfurls to ~188
    S.Rc = 120 - 30 * sm(0.45, 1.05, t) - 20 * ein((t - 1.05) / 0.2) + 118 * eoX(S.u / 0.95, 4.2);
    S.kc = 1.3 + 2.2 * sm(0.35, 1.2, t) - 2.3 * sm(T_IGN, T_IGN + 0.8, t);
    S.bu = sm(T_IGN - 0.01, T_IGN + 0.25, t);
    // a small extra turn during the burst: the clearing arm tips end up left and right
    S.po = D.ARMOFF * sm(T_IGN, T_IGN + 0.5, t);
    return S;
}
// angle of a strand on the shared spiral
inline double thShared(const Gp& p, const St& S) { return p.gP - S.pc - S.po + p.j * (0.6 + 0.45 * S.bu) - S.kc * p.gsv; }
struct Q { double X, Y, w; };
// particle -> disk cartesian (w = how far it has been stripped into the
// shared spiral). R: the state whose galaxy centre and stripping weight are
// used (the motion-blur samples pass the current state, so a trail shows the
// strand's turn, not the galaxy's travel). ds != 0: the same strand's
// neighbour along its own structure (toward the tip of its arm or tidal tail).
Q ppos(const Gp& p, const St& S, const St& R, double ds = 0) {
    double s = p.s, gsv = p.gsv, rcf = p.rcf, rlf = p.rlf, w0 = p.w0, w1 = p.w1;
    if (ds != 0) { s += ds; gsv = GS(s); rcf = 0.05 + 0.95 * s; rlf = (0.04 + 0.96 * s) * (1 + p.rj); w0 -= 0.57 * ds; w1 = std::min(w0 + 0.45, T_IGN - 0.02); }
    const double rc = S.Rc * rcf * (1 + p.rj * (1 + 0.5 * S.bu)) * (1 + (p.ev - 1) * S.bu);
    const double thc = p.gP - S.pc - S.po + p.j * (0.6 + 0.45 * S.bu) - S.kc * gsv;
    double sn, cs; SinCos(thc, sn, cs);
    double X = rc * cs, Y = rc * sn;
    const double w = R.t >= w1 ? 1 : sm(w0, w1, R.t);
    if (w < 1) {
        const double thl = p.lb - S.ph - S.kw * gsv - S.gs;
        double sl, cl; SinCos(thl, sl, cl);
        const double gx = R.centerX[p.g] + S.Rg * rlf * cl;
        const double gy = R.centerY[p.g] + S.Rg * rlf * sl;
        if (w == 0) return { gx, gy, w };
        // while it is being stripped it is flung a little outward first (tidal tail), then settles
        const double tp = 1 + 0.38 * std::sin(kPi * w) * s;
        X = (gx + (X - gx) * w) * tp; Y = (gy + (Y - gy) * w) * tp;
    }
    return { X, Y, w };
}

// colour of a galaxy particle: its parent colour, turning magenta from the
// core as it is stripped; after contact the shock converts it as the wave
// front passes (cv), the arm tips keeping ~30% of the parent
struct GCol { double u, kC, mixT, hotT, pinkMax, pale; };
C3 colOf(const Gp& p, double w, double cv, const GCol& G) {
    C3 col;
    if (G.u < 0) col = mix(p.base, MAG, w * G.mixT * p.kS * 0.85);
    else col = cv <= 0 ? p.pre : cv >= 1 ? p.post : mix(p.pre, p.post, cv);
    const double hot = p.hot2 * G.hotT;
    col = mix(col, PINK, G.pinkMax * C01(hot / 0.5));
    if (G.kC > 0) col = mix(col, WHITE, 0.45 * G.kC * C01((hot - 0.4) / 0.4));   // white only from contact
    return G.pale > 0 ? mix(col, LILAC, G.pale) : col;
}

void Build() {
    if (D.built) return;
    D.orbPh.Make(orbW);
    D.galPh.Make([](double t) { return 2.4 + 2.6 * sm(0.3, 1.1, t); });                       // each galaxy's own spin
    D.diskPh.Make([](double t) { return (1.5 + 5.0 * sm(0.45, T_IGN, t) + 3.0 * PULL(t)) * (1 - 0.82 * sm(T_IGN, T_IGN + 0.55, t)); });   // shared spiral
    Mul rnd(271828);
    auto gauss = [&]() { const double a = rnd(); const double b = rnd(); const double c = rnd(); return (a + b + c - 1.5) / 1.5; };
    auto colPick = [&]() { const double r = rnd(); return r < 0.45 ? 0 : r < 0.7 ? 1 : r < 0.85 ? 2 : 3; };
    auto mkP = [&]() {
        Gp p;
        p.s = std::pow(rnd(), 0.8);
        p.w0 = 0.38 + 0.52 * std::pow(1 - p.s, 1.1) + 0.06 * gauss();
        p.j = gauss() * 0.42;
        p.rj = gauss() * 0.14;
        p.ev = 0.82 + 0.26 * rnd();
        p.b = 0.45 + 0.55 * rnd();
        p.c = colPick();
        p.w1 = std::min(p.w0 + 0.45, T_IGN - 0.02);
        return p;
    };
    auto prep = [](Gp& p) {
        p.gsv = GS(p.s); p.gP = p.g * kPi; p.lb = p.g * kPi + p.arm * kPi + p.j;
        p.rcf = 0.05 + 0.95 * p.s; p.rlf = (0.04 + 0.96 * p.s) * (1 + p.rj);
    };
    for (int i = 0; i < 2000; ++i) {
        Gp p = mkP(); p.g = i % 2; p.arm = (i >> 1) % 2;
        p.len = 0.5 + 0.5 * rnd();
        prep(p); D.strands.push_back(p);
    }
    for (int i = 0; i < 1600; ++i) {
        Gp p = mkP(); p.g = i % 2; p.arm = (i >> 1) % 2; p.j *= 1.5;
        p.sz = 0.6 + 1.0 * rnd(); p.ph = rnd() * kTau; p.hot = i % 6 == 0; p.f = 8 + 12 * rnd();
        prep(p); D.dust.push_back(p);
    }
    for (int i = 0; i < 90; ++i) {
        Gp p = mkP(); p.g = i % 2; p.arm = (i >> 1) % 2; p.j *= 1.6;
        p.ph = rnd() * kTau; p.fr = 7 + 9 * rnd();
        prep(p); D.glints.push_back(p);
    }
    for (int i = 0; i < 320; ++i) {
        const bool lift = rnd() < 0.25;
        Ember e;
        e.a = rnd() * kTau; e.V = 220 + 330 * std::pow(rnd(), 0.7); e.dl = std::pow(rnd(), 1.5) * 0.1;
        e.life = 0.45 + 0.45 * rnd(); e.vy = lift ? 40 + 110 * rnd() : 0; e.sw = 0.3 + 0.5 * rnd(); e.b = 0.4 + 0.6 * rnd();
        e.g = i % 2; e.c = colPick(); e.hot = i % 4 == 0; e.ph = rnd() * kTau; e.f = 9 + 12 * rnd();
        D.embers.push_back(e);
    }
    for (int g = 0; g < 2; ++g)
        for (int i = 0; i < 9; ++i) {
            Gp& p = D.NEB[g][i];
            p.g = g; p.arm = 0; p.s = 0.1 + 0.85 * i / 8; p.j = 0; p.rj = 0; p.ev = 1; p.w0 = -2; p.w1 = -1;
            prep(p);
        }
    // what each strand's and grain's colour and light profile take from its s alone
    auto perS = [](Gp& p) {
        const double s = p.s;
        p.base = (p.g ? BP : RP)[p.c];
        p.kS = 0.3 + 0.7 * (1 - s);
        p.pre = mix(p.base, MAG, (0.3 + 0.7 * (1 - s)) * 0.85);
        p.post = mix(mix(p.base, MAG, 0.7 + 0.25 * (1 - sm(0.3, 0.85, s))), PINK, 0.3 * (1 - s) * (1 - s));
        p.hot2 = std::pow(1 - s, 2);
        p.pv0 = (0.45 + 0.55 * sm(0.0, 0.25, s)) * (1 + 0.25 * (1 - s)) * (1 - 0.75 * sm(0.8, 1, s));
        p.pvq = 1 - sm(0.05, 0.4, s);
        p.pv3 = 1 - 0.25 * (1 - sm(0.12, 0.34, s));
        p.pb0 = (0.25 + 0.75 * sm(0.1, 0.75, s)) * (1 - 0.5 * sm(0.9, 1, s)) * (0.3 + 0.7 * sm(0, 0.15, s));
        p.pA = (0.3 + 0.7 * sm(0.02, 0.3, s)) * (1 - 0.75 * sm(0.85, 1.0, s));
        p.pB = 0.3 + 0.7 * sm(0.0, 0.8, s);
    };
    for (Gp& p : D.strands) perS(p);
    for (Gp& p : D.dust) perS(p);
    // chirp ripples: they come quicker as the orbit tightens
    {
        double last = std::floor(D.orbPh(0.5) / (kPi / 2));
        for (double t = 0.5; t < T_IGN - 0.07; t += 1.0 / 1200) {
            const double k = std::floor(D.orbPh(t) / (kPi / 2));
            if (k > last) { D.RIP.push_back({ t, std::max(20.0, sepD(t) / 2) }); last = k; }
        }
    }
    // the extra turn (|ARMOFF| <= pi/2) that puts the outer arm tips across
    // the view at ~1.95 s, the middle of their fade, so both clear together
    {
        const St S = ST(1.95);
        const double th = -S.pc - S.kc * GS(0.95);
        D.ARMOFF = th - std::floor(th / kPi + 0.5) * kPi;    // Math.round
    }
    D.path.reserve(16);
    D.built = true;
}

// ── layers ──
void drawGalaxies(Canvas& c, double t) {
    const int NSMP = 4;
    const double u = t - T_IGN;
    // shutter (~2.7 frames): a touch shorter while the burst expands fastest
    const double dtb = 0.045 * (1 - 0.35 * sm(0.0, 0.05, u) * (1 - sm(0.2, 0.45, u)));
    St S[NSMP];
    for (int j = 0; j < NSMP; ++j) S[j] = ST(t - dtb * j / (NSMP - 1));
    const St& S0 = S[0];
    const double bu = S0.bu;
    // contact blend weight: every pre/post-contact difference is a 50 ms cross-fade
    const double kC = sm(-0.02, 0.03, u);
    const double Reff = std::max(S0.Rc, S0.d / 2 + S0.Rg * 0.8);
    const double dens = std::min(1.0, std::pow(Reff / 95, 1.1));
    const double env = sm(0, 0.38, t) * (0.55 + 0.45 * sm(0.25, 0.8, t));
    // the inhale dims the spiral to ~1/4 over the last 0.15 s
    const double AvPre = env * (1 - 0.15 * sm(0.8, 1.0, t)) * (1 - 0.72 * PULL(t)), AvPost = 0.4 + 0.5 * sm(T_IGN, T_IGN + 0.15, t);
    const double Av = (AvPre + (AvPost - AvPre) * kC) * dens;
    auto fS = [&](double s) { return 1 - sm(1.45 + 0.35 * s, 1.8 + 0.35 * s, t); };
    const double hotPre = 0.15 + 0.5 * sm(0.8, 1.22, t), hotPost = 0.6 * (1 - sm(T_IGN + 0.05, T_IGN + 0.5, t));
    GCol G;
    G.u = u; G.kC = kC; G.mixT = sm(0.45, 1.2, t);
    G.hotT = hotPre + (hotPost - hotPre) * kC;
    G.pinkMax = 0.35 + 0.45 * kC;
    G.pale = 0.4 * sm(1.65, 2.1, t);
    auto fR = [](double r) { return 1 - sm(140, 195, r); };   // spatial fade at the rim of the opening disk
    const double Rcv = convR(u), cvOn = sm(0, 0.04, u);
    // after contact the perspective gain is neutralised (the near arm is not heavier)
    const double fhA = 0.3 - 1.0 * sm(T_IGN, T_IGN + 0.3, t), fhW = 0.6 - 0.35 * sm(T_IGN, T_IGN + 0.3, t);
    const double inner = 0.38 * sm(0.75, 1.0, t) * (1 - kC);   // the packed inner turns of the merge are held back
    const double gcd = 0.75 * sm(0.55, 0.8, t) * (1 - kC);     // ...and so are the two galaxy cores while they close in
    double RX[NSMP] = {}, RY[NSMP] = {};
    if (Av > 0.0015) {
        const double mT = 1 - 0.3 * (1 - G.mixT), k6 = 0.6 * sm(0.5, 0.85, t);
        for (const Gp& p : D.strands) {
            const double s = p.s;
            // (pv0, pvq, pv3, pb0: the page's s-only factors, in its order)
            const double profV = p.pv0 * mT * (1 - k6 * p.pvq) * p.pv3;
            const double profB = p.pb0 * fS(s);
            double a = Av * p.b * (profV * (1 - bu) + profB * bu) * 0.3;
            if (a < 0.0015) continue;
            const double nUse = p.len * (NSMP - 1), LMAX = 38;
            const Q q = ppos(p, S0, S0);
            const double r0 = std::hypot(q.X, q.Y), w0 = q.w;
            // light piles up where the arms wind into each galaxy's core: thin it there
            if (gcd > 0 && w0 < 1) {
                const double dg = std::hypot(q.X - S0.centerX[p.g], q.Y - S0.centerY[p.g]);
                a *= 1 - gcd * (1 - sm(6, 30, dg));
            }
            const P3 P0 = dp(q.X, q.Y);
            const double fh = P0.f;
            RX[0] = P0.x; RY[0] = P0.y;
            const double wt = std::sin(kPi * w0);
            // trail samples: before contact the strand's true path over the
            // shutter (a strand being stripped lays it along its tidal tail);
            // after contact it follows the arm through the strand. kC cross-fades.
            if (kC < 1) {
                for (int j = 1; j < NSMP; ++j) { const Q qj = ppos(p, S[j], S0); const P3 P = dp(qj.X, qj.Y); RX[j] = P.x; RY[j] = P.y; }
                if (wt > 0.01) {
                    const Q qn = ppos(p, S0, S0, 0.03);
                    const P3 Pn = dp(qn.X, qn.Y);
                    double ux = Pn.x - RX[0], uy = Pn.y - RY[0];
                    const double un = std::hypot(ux, uy);
                    if (un > 1e-4) {
                        ux /= un; uy /= un;
                        for (int j = 1; j < NSMP; ++j) {
                            const double L = std::hypot(RX[j] - RX[0], RY[j] - RY[0]);
                            RX[j] += (RX[0] + ux * L - RX[j]) * wt; RY[j] += (RY[0] + uy * L - RY[j]) * wt;
                        }
                    }
                }
            }
            if (kC > 0) {
                const double th0 = thShared(p, S0), g0 = 0.15 + s, rf0 = 0.05 + 0.95 * s;
                for (int j = 1; j < NSMP; ++j) {
                    const double th = thShared(p, S[j]), sj = std::max(0.0, g0 * std::exp((th - th0) / S0.kc) - 0.15), rr = r0 * (0.05 + 0.95 * sj) / rf0;
                    double sn, cs; SinCos(th, sn, cs);
                    const P3 P = dp(rr * cs, rr * sn);
                    if (kC >= 1) { RX[j] = P.x; RY[j] = P.y; } else { RX[j] += (P.x - RX[j]) * kC; RY[j] += (P.y - RY[j]) * kC; }
                }
            }
            P2 pts[NSMP];
            int n = 0;
            pts[n++] = { RX[0], RY[0] };
            double cumL = 0, xp = RX[0], yp = RY[0];
            for (int j = 1; j < NSMP; ++j) {
                const double dl = std::hypot(RX[j] - xp, RY[j] - yp);
                double fr = 1;
                if (cumL + dl > LMAX) fr = std::min(fr, (LMAX - cumL) / dl);
                if (j > nUse) fr = std::min(fr, nUse - (j - 1));
                if (fr < 1) { if (fr > 0.02) pts[n++] = { xp + (RX[j] - xp) * fr, yp + (RY[j] - yp) * fr }; break; }
                pts[n++] = { RX[j], RY[j] }; cumL += dl; xp = RX[j]; yp = RY[j];
            }
            if (n < 2) continue;
            double cv = 0, glow = 0;
            if (u > 0) { cv = sm(-14, 10, Rcv - r0) * cvOn; glow = cv * std::exp(-std::max(0.0, Rcv - r0) / 40) * (1 - sm(0.25, 0.45, u)); }
            a *= std::pow(fh, fhA) * (1 + 0.3 * wt) * (bu > 0 ? fR(r0) : 1) * (1 + 0.7 * glow) * (1 - inner * (1 - sm(25, 80, r0)));
            if (a < 0.0015) continue;
            C3 col = colOf(p, w0, cv, G);
            if (glow > 0.05) col = mix(col, PINK, 0.45 * glow);
            fil(c, pts, n, col, a, 0.8 * std::pow(fh, fhW), true);
        }
    }
    // dust (dots), lingers as glitter in the tail
    const double AdPre = sm(0, 0.3, t) * (0.45 + 0.55 * sm(0.2, 0.8, t)) * (1 - 0.72 * PULL(t)), AdPost = 0.42 + 0.38 * sm(T_IGN, T_IGN + 0.15, t);
    const double Ad = (AdPre + (AdPost - AdPre) * kC) * dens;
    const double hotG = sm(1.55, 1.75, t);
    if (Ad > 0.002) {
        for (const Gp& p : D.dust) {
            const double s = p.s, ff = 1 - sm(1.62 + 0.35 * s, 2.02 + 0.2 * s, t);
            if (ff < 0.002) continue;
            const Q q = ppos(p, S0, S0);
            const P3 P = dp(q.X, q.Y);
            const double r = std::hypot(q.X, q.Y);
            const double prof = p.pA * (1 - bu) + p.pB * bu * fR(r);
            const double tw = 0.75 + 0.25 * std::sin(p.ph + t * 11);
            const double a = Ad * p.b * prof * tw * 0.4 * ff;
            // near-side gain neutralised after contact
            const double dr = p.sz * 1.5 * std::pow(P.f, 1 - 0.4 * bu), da = a * std::pow(P.f, -0.5 * bu);
            if (da >= 0.002 && dr >= 0.15) {
                const double cv = u > 0 ? sm(-14, 10, Rcv - r) * cvOn : 0;
                dot(c, P.x, P.y, dr, colOf(p, q.w, cv, G), da);
            }
            if (p.hot && hotG > 0.01) {
                const double tw2 = std::pow(0.5 + 0.5 * std::sin(p.ph * 3 + t * p.f), 3);
                dot(c, P.x, P.y, (0.8 + 0.5 * p.sz) * P.f, WHITE, hotG * p.b * tw2 * 0.5 * ff);
            }
        }
    }
    // the two galaxies' soft bodies (red, blue); where they overlap the light adds to magenta
    const double Ab = env * 0.2 * (1 - 0.55 * sm(0.5, 1.15, t)) * (1 - sm(T_IGN - 0.1, T_IGN + 0.02, t));
    if (Ab > 0.002) {
        const double hd = S0.d / 2;
        for (int g = 0; g < 2; ++g) {
            const double Ak = g * kPi - S0.ph;
            double sn, cs; SinCos(Ak, sn, cs);
            const P3 P = dp(hd * cs, hd * sn);
            const double R = S0.Rg * 1.35 * P.f;
            const C3 col = g ? C3{ 80, 120, 255 } : C3{ 255, 84, 52 };
            const Stop st[5] = { Sg(0, mix(col, WHITE, 0.25), Ab * 1.1), Sg(0.14, col, Ab * 0.75), Sg(0.38, col, Ab * 0.3), Sg(0.68, col, Ab * 0.08), Sg(1, col, 0) };
            ellGlow(c, P.x, P.y, R, R * ASP, st, 5);
        }
    }
    // nebular body along the two shared arms
    const double Aa = sm(0.3, 0.8, t) * (1 - bu) * 0.1 * (1 - 0.72 * PULL(t));
    if (Aa > 0.002) {
        for (int g = 0; g < 2; ++g)
            for (int i = 0; i < 9; ++i) {
                const double s = 0.1 + 0.85 * i / 8;
                const Q q = ppos(D.NEB[g][i], S0, S0);
                const P3 P = dp(q.X, q.Y);
                const double R = (9 + 20 * s) * P.f * (0.5 + 0.5 * S0.Rc / 118), A = Aa * (1 - 0.5 * s) * (1 - 0.7 * sm(0.8, 1.0, s));
                const C3 col = mix(g ? C3{ 90, 130, 255 } : C3{ 255, 90, 60 }, MAG, G.mixT * (0.4 + 0.5 * (1 - s)));
                const Stop st[3] = { Sg(0, col, A), Sg(0.35, col, A * 0.45), Sg(1, col, 0) };
                ellGlow(c, P.x, P.y, R, R * ASP, st, 3);
            }
    }
    // glints riding the arms; a halo turns from the parent colour to pink-white as it is stripped
    const double Ag = sm(0.05, 0.35, t) * (1 - sm(T_IGN - 0.1, T_IGN, t)) + sm(T_IGN + 0.08, T_IGN + 0.22, t);
    if (Ag > 0.01) {
        for (const Gp& p : D.glints) {
            double tw = std::pow(std::max(0.0, std::sin(p.ph + t * p.fr)), 6) * (u > 0 ? fS(p.s) : 1);
            if (tw * Ag < 0.02) continue;
            const Q q = ppos(p, S0, S0);
            const P3 P = dp(q.X, q.Y);
            if (u > 0) { const double r = std::hypot(q.X, q.Y); tw *= fR(r) * sm(45, 70, r); }   // none right next to the heart
            const double ww = sm(0.4, 0.8, q.w), sz = (7 + 6 * p.b) * P.f, ga = tw * Ag * p.b * 0.7;
            if (ww < 1) sprite(c, p.g ? SPR_FUS_B : SPR_FUS_R, P.x, P.y, sz, ga * (1 - ww));
            if (ww > 0) sprite(c, SPR_FUS_W, P.x, P.y, sz, ga * ww);
        }
    }
    // after the burst: a faint under-glow band across the opening disk
    const double Aub = sm(T_IGN, T_IGN + 0.1, t) * (1 - sm(1.35, 1.85, t)) * 0.06;
    if (Aub > 0.002) {
        const Ell E = circEll(S0.Rc * 0.55);
        const double rr = E.a, w = std::max(10.0, S0.Rc * 0.35);
        const Stop g[4] = { Sg(0, VIOL, 0), Sg(std::max(0.01, (rr - w) / (rr + w)), VIOL, 0), Sg(rr / (rr + w), { 240, 110, 220 }, Aub), Sg(1, VIOL, 0) };
        ellGlow(c, E.x, E.y, rr + w, E.b * (rr + w) / rr, g, 4);
    }
}
// chirp ripples on the mat (faint violet, faded before they get far, gone at contact)
void drawRipples(Canvas& c, double t) {
    const double gone = 1 - sm(T_IGN - 0.1, T_IGN, t);
    if (gone < 0.002) return;
    for (const Rip& rp : D.RIP) {
        const double age = t - rp.t0;
        if (age <= 0 || age > 0.7) continue;
        const double R = rp.r0 + 220 * age * (1 - 0.35 * age), w = 7 + 22 * age;
        const double a = 0.1 * sm(0, 0.06, age) * (1 - sm(0.12, 0.5, age)) * (1 - sm(130, 185, R)) * gone;
        ringBand(c, R, w, VIOL, { 224, 140, 255 }, a);
    }
}
// the two nuclei: bright points that orbit, close in and whirl together
void drawNuclei(Canvas& c, double t) {
    const double e = sm(0.0, 0.3, t) * (1 - sm(T_IGN - 0.004, T_IGN + 0.02, t));
    if (e < 0.002) return;
    const double pl = PULL(t), d = sepD(t);
    const double I = e * (0.75 + 0.25 * sm(0.6, 1.2, t)) * (1 + 0.5 * pl);
    const double hv = 1 - sm(T_IGN - 0.03, T_IGN + 0.01, t);   // hand-over to the contact bloom
    const double om = orbW(t), span = std::min(0.1, 1.8 / std::max(1.0, om));
    const int NJ = 14;
    for (int g = 0; g < 2; ++g) {
        auto posAt = [&](double tt) {
            const double q = sepD(tt) / 2, A = g * kPi - D.orbPh(tt);
            double sn, cs; SinCos(A, sn, cs);
            return dp(q * cs, q * sn);
        };
        const P3 P = posAt(t);
        const C3& col = NUC[g];
        const C3 hc = mix(col, WHITE, 0.55);
        const NucT& NT = NUCT[g];
        // pool of the light on the mat under it
        const double Ap = e * 0.15 * sm(0.45, 1.0, t) * (1 - sm(T_IGN - 0.06, T_IGN, t));
        if (Ap > 0.002) {
            const double R = 46 * P.f;
            const Stop st[3] = { Sg(0, POOL[g], Ap), Sg(0.45, POOL[g], Ap * 0.33), Sg(1, POOL[g], 0) };
            ellGlow(c, P.x, P.y, R, R * ASP, st, 3);
        }
        // comet trail: one graded polyline (14 segments, 3 passes)
        std::vector<P2>& pts = D.path;
        pts.clear();
        for (int j = 0; j <= NJ; ++j) { const P3 Q3 = posAt(t - span * j / NJ); pts.push_back({ Q3.x, Q3.y }); }
        const P2 h = pts[0], ee = pts[NJ];
        const double L = std::hypot(h.x - ee.x, h.y - ee.y);
        const double ce = I * sm(3, 14, L) * (0.15 + 0.85 * hv);
        if (ce > 0.003) {
            const double LW[3] = { 9, 3.6, 1.4 }, GA[3] = { 0.06, 0.17, 0.34 };
            const C3* CC[3] = { &NT.deep, &NT.mid, &NT.hot };
            for (int k = 0; k < 3; ++k) {
                const Stop st[3] = { Sg(0, *CC[k], GA[k] * ce), Sg(0.35, *CC[k], GA[k] * ce * 0.5), Sg(1, *CC[k], 0) };
                c.StrokePoly(pts, false, LW[k], c.LinearX(h.x, h.y, ee.x, ee.y, st, 3, kOne), true);
            }
        }
        // white only at the very centre and capped below clipping; over the
        // last 40 ms the cores hand their light over to the contact bloom
        const double R = (30 + 8 * pl) * P.f;
        const double Iw = std::min(I, 1.1) * (0.3 + 0.7 * sm(4, 30, d)) * hv;
        const Stop st[5] = { Sg(0, WHITE, 0.34 * Iw), Sg(0.06, hc, 0.32 * Iw), Sg(0.2, col, 0.2 * I), Sg(0.5, col, 0.06 * I), Sg(1, col, 0) };
        ellGlow(c, P.x, P.y, R, R * 0.72, st, 5);
        sprite(c, g ? SPR_FUS_B : SPR_FUS_R, P.x, P.y, 14 * P.f, 0.3 * Iw, 0.8);
    }
    // the light between them charges as they close; on the inhale its halo tightens while it brightens
    const double ch = sm(110, 15, d) * e;
    if (ch > 0.002) {
        const double R = (16 + 30 * ch) * (1 - 0.42 * pl), hc2 = ch * (0.25 + 0.75 * hv);
        const Stop st[4] = { Sg(0, HOT, 0.24 * hc2 * (1 + 0.4 * pl)), Sg(0.25, PINK, 0.13 * hc2 * (1 + 0.5 * pl)), Sg(0.6, MAG, 0.05 * ch), Sg(1, MAG, 0) };
        ellGlow(c, CX, CY, R, R * ASP, st, 4);
    }
}
void drawBurst(Canvas& c, double t) {
    const double u = t - T_IGN;
    if (u <= 0) return;
    // soft wash over the mat
    const double wa = sm(0, 0.04, u) * (1 - sm(0.08, 0.55, u));
    if (wa > 0.002) {
        const Ell E = circEll(200);
        const Stop g[5] = { Sg(0, PINK, 0.15 * wa), Sg(0.3, MAG, 0.085 * wa), Sg(0.62, VIOL, 0.03 * wa), Sg(0.85, VIOL, 0.008 * wa), Sg(1, VIOL, 0) };
        ellGlow(c, E.x, E.y, E.a, E.b, g, 5);
    }
    // shock waves: a warm one and a cool one a little ahead of it (magenta
    // where they overlap, a red fringe outside and a blue one inside), then a
    // slower violet wave
    const double R1 = shockR(u), e1 = sm(0, 0.03, u) * (1 - sm(0.15, 0.6, u));
    if (e1 > 0.001) {
        const double w1 = shockW(u), dr = 0.55 * w1;
        ringBand(c, R1 + dr, w1, { 255, 62, 44 }, { 255, 150, 110 }, 0.17 * e1);
        ringBand(c, std::max(4.0, R1 - dr), w1, { 64, 96, 255 }, { 150, 175, 255 }, 0.17 * e1);
    }
    const double R2 = 10 + 140 * eoX((u - 0.04) / 1.1, 4.0), e2 = sm(0.04, 0.09, u) * (1 - sm(0.2, 0.62, u));
    if (e2 > 0.001) ringBand(c, R2, 4 + 14 * C01(u / 0.8), { 150, 95, 255 }, { 215, 185, 255 }, 0.13 * e2);
    // sparks thrown across the disk (some hop off it): they show only once
    // clear of the core, born hot, cooling to their parent colour
    const double pale = 0.5 * sm(1.6, 2.0, t);
    for (const Ember& d : D.embers) {
        const double tau = u - d.dl;
        if (tau <= 0 || tau >= d.life) continue;
        const double rr = 10 + d.V * (1 - std::exp(-3 * tau)) / 3;
        const double a = d.b * std::pow(1 - tau / d.life, 1.6) * sm(0, 0.03, tau) * (0.3 + 0.7 * sm(0.04, 0.18, tau)) * sm(35, 65, rr) * 0.6;
        if (a < 0.003) continue;
        auto pos = [&](double tt) {
            tt = std::max(0.0, tt);
            const double r = 10 + d.V * (1 - std::exp(-3 * tt)) / 3;
            const double th = d.a - d.sw * (1 - std::exp(-2 * tt));
            const double y = std::max(0.0, d.vy * tt - 250 * tt * tt);
            return pp(r, th, y);
        };
        const double early = 0.5 + 0.5 * sm(0.05, 0.12, tau);
        const bool lift = d.vy > 0;
        const double k1 = (lift ? 0.01 : 0.014) * early, k2 = (lift ? 0.022 : 0.032) * early;
        const P3 P0 = pos(tau), P1 = pos(tau - k1), P2_ = pos(tau - k2);
        C3 col = mix(PINK, mix((d.g ? BP : RP)[d.c], MAG, 0.3), sm(0.0, 0.16, tau));
        if (pale > 0) col = mix(col, LILAC, pale);
        const double lw = 0.8 * std::pow(P0.f, 1.5), at = a * 0.32 * early * (1 - 0.8 * sm(0.25, 0.55, tau));
        const P2 tail[2] = { { P2_.x, P2_.y }, { P1.x, P1.y } }, head[2] = { { P1.x, P1.y }, { P0.x, P0.y } };
        fil(c, tail, 2, col, at * 0.4, lw * 0.75, false);
        fil(c, head, 2, col, at, lw, true);
        dot(c, P0.x, P0.y, 1.8 * P0.f, col, a * 0.55);
        if (d.hot && t > 1.55) {
            const double tw = std::pow(0.5 + 0.5 * std::sin(d.ph + t * d.f), 3);
            dot(c, P0.x, P0.y, 1.1 * P0.f, WHITE, sm(1.55, 1.7, t) * tw * std::min(1.0, a * 2.2));
        }
    }
}
void drawCore(Canvas& c, double t) {
    const double u = t - T_IGN;
    if (u < -0.03) return;
    const P3 pc = pj(0, 0, 0);
    // contact flash spreading on the disk; its middle clears first, so it leaves as a ring
    const double fl = sm(-0.02, 0.03, u) * std::exp(-std::max(0.0, u - 0.03) / 0.16) * (1 - sm(0.2, 0.45, u));
    if (fl > 0.001) {
        const double cen = 1 - 0.95 * sm(0, 0.12, u);
        const Ell E = circEll(70 + 130 * eoX(u / 0.22, 3));
        const Stop g[6] = { Sg(0, HOT, 0.3 * fl * cen), Sg(0.14, PINK, 0.26 * fl * cen), Sg(0.38, MAG, 0.19 * fl), Sg(0.62, VIOL, 0.08 * fl),
                            Sg(0.84, VIOL, 0.02 * fl), Sg(1, VIOL, 0) };
        ellGlow(c, CX, CY, E.a, E.b, g, 6);
    }
    // the newborn star: a broad round bloom with a peaked centre (white only
    // at its very middle, the layers there summing to just under clipping)
    // that cools to a magenta heart in ~0.12 s
    const double fb = sm(-0.025, 0.02, u) * (0.12 + 0.88 * std::exp(-std::max(0.0, u - 0.02) / 0.12)) * (1 - sm(0.26, 0.7, u));
    if (fb > 0.002) {
        const double R = (90 + 38 * eoX(u / 0.1, 3)) * CS * (1 - 0.3 * sm(0.05, 0.4, u)), cool = sm(0.0, 0.16, u);
        const Stop g[6] = { Sg(0, mix(WHITE, PINK, cool), 0.64 * fb), Sg(0.04, mix(PWHITE, PINK, cool), 0.46 * fb), Sg(0.12, mix(PINK, MAG, cool), 0.27 * fb),
                            Sg(0.3, MAG, 0.1 * fb), Sg(0.62, mix(MAG, VIOL, 0.6), 0.024 * fb), Sg(1, VIOL, 0) };
        roundGlow(c, pc.x, pc.y, R, g, 6);
    }
    // the fused heart lingers: it settles in as the bloom cools, breathes
    // once (u = 0.36) and cools from white-hot to pink-magenta
    const double fs = sm(0.02, 0.13, u) * (1 - sm(0.5, 0.8, u));
    if (fs > 0.002) {
        const double br = 1 + 0.3 * std::exp(-std::pow((u - 0.36) / 0.08, 2)), R = (22 + 6 * br) * CS, deep = sm(0.3, 0.75, u);
        const Stop g1[3] = { Sg(0, PINK, 0.15 * fs * br), Sg(0.35, MAG, 0.06 * fs * br), Sg(1, VIOL, 0) };
        roundGlow(c, pc.x, pc.y, R * 2.6, g1, 3);
        const Stop g2[4] = { Sg(0, mix(WHITE, PINK, 0.55 * deep), 0.55 * fs), Sg(0.14, mix({ 255, 214, 244 }, MAG, 0.35 * deep), 0.38 * fs * br),
                             Sg(0.4, MAG, 0.15 * fs * br), Sg(1, MAG, 0) };
        roundGlow(c, pc.x, pc.y, R, g2, 4);
    }
}
void Draw(Canvas& c, double t) {
    Build();
    if (!(t > 0 && t < DUR)) return;
    setCam(t);
    c.blend = BL_LIGHTER;
    drawRipples(c, t);
    drawGalaxies(c, t);
    drawNuclei(c, t);
    drawBurst(c, t);
    drawCore(c, t);
}
} // namespace fusion

// ══ XYZ (xyz_final.html) ═════════════════════════════════════════════════════
// 400x640 frame, 2.6 s, t in seconds, centred on (200, 320). A gravity well on
// one slightly tilted disc seen through a mild perspective: five golden
// spiral arms and accretion motes swirl into a dark well, the stars behind it
// are lensed into short arcs, and three materials (gold, lilac, gold) spiral
// in on tapering trails; each plunges through the rim with a flash whose
// light runs both ways round it. The overlay raises a lilac aura, contracts
// one wave of space onto the rim and fills the hole with lilac-white light;
// then everything implodes into a point, and a soft flash with a four-ray
// glint releases a thin ring that fades. The well is explicit source-over
// darkness (alpha 0.82), so the composite is not keyed. No blur.
namespace xyz {
constexpr double W = 400, H = 640, DUR = 2.6, CX = W / 2, CY = H / 2;
constexpr double BX0 = -48, BY0 = 118, BX1 = 448, BY1 = 518;
typedef std::array<double, 3> C3;
struct P3 { double x, y, f; };

inline double C01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline double sm(double a, double b, double x) { x = C01((x - a) / (b - a)); return x * x * (3 - 2 * x); }
inline double eoX(double u, double k) { u = C01(u); return (1 - std::exp(-k * u)) / (1 - std::exp(-k)); }
inline C3 mix(const C3& A, const C3& B, double f) { return { A[0] + (B[0] - A[0]) * f, A[1] + (B[1] - A[1]) * f, A[2] + (B[2] - A[2]) * f }; }
// The page's rgba(col, a): channels rounded, alpha clamped, 4 decimals.
inline std::array<float, 4> rgba(const C3& c, double a) { return Pm(RoundP(c[0]), RoundP(c[1]), RoundP(c[2]), A4(a)); }
inline Stop Sg(double o, const C3& c, double a) { return { o, RoundP(c[0]), RoundP(c[1]), RoundP(c[2]), A4(a) }; }

// ── palette ──
const C3 WHITE = { 255, 250, 240 }, PALE = { 255, 233, 190 }, GOLD = { 255, 200, 112 }, AMBER = { 236, 148, 62 },
         SILVER = { 222, 226, 246 }, LILAC = { 192, 168, 255 }, DEEP = { 214, 98, 52 }, DARK = { 7, 3, 15 },
         VIOLET = { 70, 50, 140 }, VIOLET2 = { 92, 68, 172 };
// Doppler colour: the side turning toward the viewer (right, cos th > 0) paler, the receding side amber
inline C3 dopCol(const C3& col, double th) { const double d = std::cos(th); return d > 0 ? mix(col, PALE, 0.35 * d) : mix(col, AMBER, -0.35 * d); }

// ── camera: a disc tilted away from the viewer, mild perspective ──
constexpr double SP = 0.85, CD = 1300;
const double CP = std::sqrt(1 - SP * SP);
// Set once a frame in Draw: lifts the whole disc so the projected rim
// ellipse is centred exactly on (200, 320) (a tilted circle seen in
// perspective otherwise sits ~3 px low).
double PDY = 0;
// 3D point (x right, y up off the disc, z away from the camera) -> screen + scale
inline P3 pj(double x, double y, double z) { const double f = CD / (CD + z * CP - y * SP); return { CX + x * f, CY - (z * SP + y * CP) * f - PDY, f }; }
// polar on the disc: th increasing turns clockwise on screen; sin(th) > 0 is the near (lower) side
inline P3 pp(double r, double th, double h = 0) { double sn, cs; SinCos(th, sn, cs); return pj(r * cs, h, -r * sn); }
struct Ell { double x, y, a, b; };
// projected circle of radius r at height h: ellipse centre and half axes
Ell circEll(double r, double h = 0) {
    auto f = [&](double z) { return CD / (CD + z * CP - h * SP); };
    const double yF = -(r * SP + h * CP) * f(r), yN = -(-r * SP + h * CP) * f(-r);
    const double yc = (yF + yN) / 2, b = std::fabs(yN - yF) / 2;
    double a = 0;
    for (int i = 0; i <= 16; ++i) { const double th = (double)i / 16 * kPi, x = r * std::sin(th), z = r * std::cos(th); a = std::max(a, x * f(z)); }
    return { CX, CY + yc - PDY, a, b };
}
// the same shape, centred exactly on the effect centre (release ring, echo)
inline Ell cen(const Ell& E) { return { CX, CY, E.a, E.b }; }
// soft elliptical gradient: a concentric radial gradient squashed by a scale
void ellGlow(Canvas& c, double x, double y, double a, double b, const Stop* st, int n) {
    if (a < 0.3) return;
    c.Save(); c.Translate(x, y); c.Scale(1, b / a);
    c.FillEllipse(0, 0, a, a, c.RadialX(0, 0, 0, a, st, n, kOne));
    c.Restore();
}
// soft band around radius rr (along the ellipse's a axis), gaussian-like, no plateau, no hard rim
void band(Canvas& c, const Ell& E, double rr, double w, const C3& col, double a, const C3* core) {
    if (a < 0.001 || rr < 0.3 || E.a < 0.3) return;
    const double ao = rr + 3 * w, k = E.b / E.a;
    auto o = [&](double x) { return C01(x / ao); };
    const Stop st[6] = { Sg(0, col, 0), Sg(o(rr - 3 * w), col, 0), Sg(o(rr - 1.3 * w), col, 0.33 * a), Sg(o(rr), core ? *core : col, a),
                         Sg(o(rr + 1.3 * w), col, 0.33 * a), Sg(1, col, 0) };
    ellGlow(c, E.x, E.y, ao, ao * k, st, 6);
}
// soft streak through (x, y) along ang: a concentric gradient squashed into a thin ellipse
struct Prof { double o, k; };
const Prof PROF_RAY[4] = { { 0, 1 }, { 0.12, 0.5 }, { 0.42, 0.12 }, { 1, 0 } };
void streak(Canvas& c, double x, double y, double ang, double L, double w, const C3& col, double a) {
    if (a < 0.0015 || L < 1) return;
    c.Save(); c.Translate(x, y); c.Rotate(ang); c.Scale(1, std::min(1.0, w / L));
    Stop st[4];
    for (int i = 0; i < 4; ++i) st[i] = Sg(PROF_RAY[i].o, col, a * PROF_RAY[i].k);
    c.FillEllipse(0, 0, L, L, c.RadialX(0, 0, 0, L, st, 4, kOne));
    c.Restore();
}
// every light fades out well inside the visible window (up 182, down 170, sides 230 from the centre)
inline double vig(double x, double y, double e0 = 0.8) {
    const double dx = (x - CX) / 230, dy = (y - CY) / (y < CY ? 182 : 170);
    return 1 - sm(e0, 1.0, std::sqrt(dx * dx + dy * dy));
}
// a filament: one moveTo + <= 3 lineTo, solid colour
inline void fil(Canvas& c, const P2* pts, int n, const C3& col, double a, double lw, bool round) {
    if (a < 0.0015 || n < 2) return;
    c.Filament(pts, n, lw, rgba(col, a), round);
}
// a filament no longer than L (shrunk toward its first point); returns its length before
double capLen(P2* pts, int n, double L) {
    double s = 0;
    for (int i = 1; i < n; ++i) s += std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
    if (s > L) {
        const double f = L / s;
        for (int i = 1; i < n; ++i) { pts[i].x = pts[0].x + (pts[i].x - pts[0].x) * f; pts[i].y = pts[0].y + (pts[i].y - pts[0].y) * f; }
    }
    return s;
}
inline void dot(Canvas& c, double x, double y, double r, const C3& col, double a) {
    if (a < 0.002 || r < 0.15) return;
    c.FillDot(x, y, r, rgba(col, a), true);
}
// drawImage of a sprite at globalAlpha a, squashed vertically by sq
inline void sprite(Canvas& c, double x, double y, double size, double a, double sq = 1, int layer = SPR_XYZ_G) {
    if (a < 0.01) return;
    c.Sprite(layer, x - size / 2, y - size * sq / 2, size, size * sq, std::min(1.0, a));
}
// The page's two sprites: gold and lilac (stops 0, .2, .5, 1).
void BakeSprites(std::vector<float>& out) {
    const double st[4] = { 0, 0.2, 0.5, 1 };
    const double g[4][4] = { { 255, 248, 230, 1 }, { 255, 226, 170, 0.5 }, { 255, 196, 110, 0.14 }, { 255, 180, 90, 0 } };
    const double l[4][4] = { { 250, 246, 255, 1 }, { 222, 206, 255, 0.5 }, { 190, 165, 255, 0.13 }, { 180, 150, 255, 0 } };
    BakeSprite4(out, st, g);   // SPR_XYZ_G
    BakeSprite4(out, st, l);   // SPR_XYZ_L
}

// ── tabulated integrals (pure functions of t) ──
constexpr double SDT = 1.0 / 2000, IT0 = -0.2;
const int NIT = (int)std::ceil((DUR + 0.5) / SDT) + 2;
struct Integ {
    std::vector<double> A;
    template <class Fn> void Make(Fn fn) {
        A.assign((size_t)NIT, 0.0);
        for (int i = 1; i < NIT; ++i) { const double t0 = IT0 + (i - 1) * SDT; A[i] = A[i - 1] + 0.5 * (fn(t0) + fn(t0 + SDT)) * SDT; }
    }
    double operator()(double t) const {
        const double f = (t - IT0) / SDT;
        const int i = std::max(0, std::min(NIT - 2, (int)std::floor(f)));
        return A[i] + (A[i + 1] - A[i]) * (f - i);
    }
};

// ── timeline ──
constexpr double T_CL = 1.83, T_IMP = 2.06;                       // implosion: starts, reaches a point
inline double clim(double t) { return sm(1.56, 1.8, t) * (1 - sm(1.84, 1.97, t)); }   // the overlay climax
inline double colP(double t) { return std::pow(C01((t - T_CL) / (T_IMP - T_CL)), 1.8); }   // implosion progress (accelerating)
// the overlay wave: a pulse of light runs inward along the arms and reaches the rim at ~1.78
inline double waveS(double t) { return 1.15 - 1.25 * sm(1.5, 1.8, t); }
inline double waveE(double t) { return sm(1.48, 1.56, t) * (1 - sm(1.74, 1.82, t)); }
inline double grow(double t) { const double u = std::max(0.0, t - 0.05); return std::min(1.0, (1 - std::exp(-std::pow(u / 0.42, 1.5))) / 0.995); }
constexpr double RH = 92;                                         // well radius at full size (design px)
inline double Rof(double t) { return RH * grow(t) * (1 + 0.05 * sm(1.4, 1.84, t)) * (1 - colP(t)); }
inline double omega(double t) { return 1.1 + 1.2 * sm(0.7, 1.6, t) + 2.0 * sm(1.5, 1.86, t) + 8 * sm(1.86, 2.04, t); }
inline double fallV(double t) { return 0.6 + 0.25 * sm(0.9, 1.6, t) + 0.45 * sm(1.55, 1.85, t); }
inline double wind(double t) { return 2.3 + 0.7 * sm(0.5, 1.7, t) + 0.5 * sm(1.62, 1.84, t) + 1.1 * sm(1.84, 2.06, t); }
// light flowing down the throat: a faint stir from ~1.0, full in the overlay
inline double throatS(double t) { return (0.25 * sm(0.95, 1.3, t) + 0.75 * clim(t)) * (1 - colP(t)); }
// the overlay beat: the hole fills with lilac-white light (1.64-1.84), held
// while the implosion draws it into the point, gone as the well closes
inline double OVL(double t) { return sm(1.64, 1.84, t) * (1 - sm(1.99, 2.06, t)); }
// the release (after the implosion)
constexpr double T_RING = 2.045;
inline double ringR(double t) { return 10 + 165 * eoX((t - T_RING) / 0.46, 3.0); }
inline double ringE(double t) { const double u = t - T_RING; return u <= 0 ? 0 : sm(0, 0.035, u) * (1 - sm(0.12, 0.44, u)); }
inline double kick(double t) { const double u = t - T_IMP; return 0.03 * sm(-0.02, 0.03, u) * (1 - sm(0.05, 0.3, u)); }   // 3% scale kick at the release
// comets: the three materials, spiralling in; each lands on the rim and its light runs round it
struct Comet { double a, t0, D; C3 col; int spr; };
const Comet COM[3] = { { 0.5, 0.73, 0.56, { 255, 222, 165 }, SPR_XYZ_G }, { 0.5 + kTau / 3, 0.87, 0.56, { 220, 204, 255 }, SPR_XYZ_L },
                       { 0.5 + 2 * kTau / 3, 1.01, 0.56, { 255, 234, 196 }, SPR_XYZ_G } };
inline double comLand(const Comet& cm) { return cm.t0 + cm.D; }  // 1.29, 1.43, 1.57
constexpr double T_RUN = 0.13;                                    // runners meet on the far side after this
inline double rimPulse(double t) {
    double s = 0;
    for (const Comet& cm : COM) { const double u = t - comLand(cm); s += sm(-0.03, 0.015, u) * std::exp(-std::max(0.0, u - 0.015) / 0.16); }
    return s;
}

// ── particle tables (fixed seed) ──
struct Star { double e, a; int layer; double sz, b, ph, f; C3 col; double sw, m, ret; };
struct Part { int arm; double ph, rate, j, rj, b; const C3* col; double w; bool hot; double tp, tf; bool drop; };
struct Strand { int arm; double dj, dr, b, w; };
struct RMote { double a, dr, ph, f, b; bool lil; };
struct Arc { P2 p[4]; C3 col; double a, k; };
struct Data {
    bool built = false;
    Integ spin, fall;
    std::vector<Star> stars; std::vector<Part> parts; std::vector<Strand> strands; std::vector<RMote> rsp;
    std::vector<Arc> arcs;                     // per-frame scratch: the lensed arcs, drawn after the well
} D;

struct VSt { double R, sp, k, fall; };
VSt VS(double t) { return { Rof(t), D.spin(t), wind(t), D.fall(t) }; }

void Build() {
    if (D.built) return;
    D.spin.Make(omega);
    D.fall.Make(fallV);
    Mul rnd(60331);
    auto gauss = [&]() { const double a = rnd(); const double b = rnd(); const double c = rnd(); return (a + b + c - 1.5) / 1.5; };
    const double SZ[3] = { 1.6, 2.2, 2.8 }, SB[3] = { 0.5, 0.72, 0.95 };
    for (int i = 0; i < 200; ++i) {
        // every draw is unconditional and in a fixed order: r0..r6, c1, c2
        double r[9];
        for (int k = 0; k < 9; ++k) r[k] = rnd();
        Star s;
        s.e = std::sqrt(r[0]); s.a = r[1] * kTau; s.layer = r[2] < 0.6 ? 0 : r[2] < 0.9 ? 1 : 2;
        s.sz = SZ[s.layer] + 0.6 * r[3]; s.b = SB[s.layer] * (0.7 + 0.3 * r[4]);
        s.ph = r[5] * kTau; s.f = 1.5 + 3 * r[6];
        s.col = r[7] < 0.2 ? C3{ 255, 234, 206 } : r[8] < 0.25 ? C3{ 214, 212, 255 } : C3{ 246, 246, 255 };
        D.stars.push_back(s);
    }
    // the implosion swallows the inner field (e < ~0.55); the outer stars are
    // pulled part way and blown back out by the release
    for (Star& s : D.stars) {
        const double sw = 1 - sm(0.5, 0.62, s.e);
        s.sw = sw; s.m = sw + (1 - sw) * (1 - 0.5 * sm(0.55, 1.0, s.e)); s.ret = 1 - sw;
    }
    auto colPick = [&]() -> const C3* { const double r = rnd(); return r < 0.38 ? &GOLD : r < 0.62 ? &PALE : r < 0.82 ? &AMBER : &SILVER; };
    for (int i = 0; i < 480; ++i) {
        const bool bound = i % 3 == 0;
        Part p;
        p.arm = i % 5;
        p.ph = rnd();
        p.rate = 0.5 + 0.35 * rnd();
        p.j = gauss() * (bound ? 0.1 : 0.42);
        p.rj = gauss() * 0.1;
        p.b = 0.4 + 0.6 * rnd();
        p.col = colPick();
        p.w = 0.7 + 0.5 * rnd();
        p.hot = i % 7 == 0;
        p.tp = rnd() * kTau;
        p.tf = 7 + 9 * rnd();
        p.drop = i % 2 == 1;                   // half the motes thin out before the implosion
        D.parts.push_back(p);
    }
    const double DJ[4] = { -0.07, 0, 0.06, 0.14 }, DR[4] = { -0.03, 0, 0.03, 0.06 }, BS[4] = { 0.5, 1, 0.7, 0.4 }, WS[4] = { 0.8, 1.25, 0.95, 0.7 };
    for (int arm = 0; arm < 5; ++arm)
        for (int j = 0; j < 4; ++j) {
            Strand s; s.arm = arm;
            s.dj = DJ[j] + 0.03 * gauss();
            s.dr = DR[j];
            s.b = BS[j] * (0.85 + 0.3 * rnd());
            s.w = WS[j];
            D.strands.push_back(s);
        }
    for (int i = 0; i < 40; ++i) {
        RMote q;
        q.a = rnd() * kTau;
        q.dr = gauss() * 0.035;
        q.ph = rnd() * kTau;
        q.f = 0.6 + 0.9 * rnd();              // slow shimmer (0.6-1.5 Hz)
        q.b = 0.4 + 0.6 * rnd();
        q.lil = rnd() < 0.35;
        D.rsp.push_back(q);
    }
    D.arcs.reserve(D.stars.size());
    D.built = true;
}

// ── layers ──
// stars: drawn before the well (it darkens what lies behind it); the lensed
// arcs are kept and drawn after it, since that light is bent around the well
inline double pullOf(const Star& s, double t) { return std::pow(C01((t - (T_CL - 0.05 + 0.03 * s.e)) / 0.27), 2.2); }   // inner stars first
inline double relOf(double t) { return eoX((t - T_IMP + 0.01) / 0.5, 2.5); }                                         // blown back out by the release
struct SA { double x, y, mt, mr, img, ux, uy, beta, P; };
SA starAt(const Star& s, double t, double R, double sp) {
    const double th = s.a + sp * (0.015 + 0.05 * (1 - s.e) * (1 - s.e));
    const double P = pullOf(s, t);
    const double sc = (1 - s.m * P * (1 - s.ret * relOf(t))) * (1 + 0.6 * kick(t));
    double sn, cs; SinCos(th, sn, cs);
    const double dx = cs * s.e * 236 * sc, dyn = sn * s.e * (sn < 0 ? 186 : 176) * sc / SP;   // disc-plane metric (y unsquashed)
    const double beta = std::hypot(dx, dyn), RL = 1.04 * R;
    // lens: every image is pushed out of the rim (img^3 = beta^3 + RL^3), stretched along it near the rim
    double mt = 1, mr = 1, img = beta;
    if (RL > 0.5 && beta > 0.01) { img = std::cbrt(beta * beta * beta + RL * RL * RL); mt = img / beta; mr = (beta * beta) / (img * img); }
    const double bn = beta != 0 ? beta : 1;
    const double ux = dx / bn, uy = dyn / bn;
    // the lens is centred on the effect centre, which is where the rim is (PDY centres the disc on it)
    return { CX + ux * img, CY + uy * img * SP, mt, mr, img, ux, uy, beta, P };
}
void drawStars(Canvas& c, double t, const VSt& S, const VSt& Sp) {
    const double R = S.R;
    const double rE = ringE(t);
    Ell Er{ CX, CY, 1, 1 };
    if (rE > 0) Er = circEll(ringR(t) * (1 + kick(t)));   // the release ring (only while it is on)
    // streak weight: full while the field is inhaled, faint and brief while it is blown back out
    const double stw = 1 - 0.6 * sm(T_IMP - 0.02, T_IMP + 0.03, t) - 0.4 * sm(T_IMP + 0.08, T_IMP + 0.24, t);
    D.arcs.clear();
    for (const Star& s : D.stars) {
        const double fin = sm(0.0 + 0.25 * s.e, 0.3 + 0.25 * s.e, t), fout = 1 - sm(2.16 + 0.24 * s.e, 2.38 + 0.2 * s.e, t);
        if (fin * fout < 0.003) continue;
        const SA q = starAt(s, t, R, S.sp);
        const double x = q.x, y = q.y;
        const double tw = 0.8 + 0.2 * std::sin(s.ph + t * s.f);
        // the release ring makes a star flare as it passes (distance measured on the centred ring ellipse)
        const double flare = rE > 0 ? rE * std::exp(-std::pow((std::hypot((x - CX) / Er.a, (y - CY) / Er.b) - 1) * Er.a / 10, 2)) : 0;
        const double len = 2 * s.sz * q.mt, vg = vig(x, y, 0.62);
        const double a = s.b * tw * fin * fout * vg * (1 - sm(22, 40, len)) * (1 + 1.3 * flare) * (1 - q.P * (1 - sm(3, 30, q.beta))) * (1 - s.sw * sm(0.7, 1.0, q.P));
        if (a < 0.004) continue;
        const C3 col = flare > 0.05 ? mix(s.col, PALE, 0.6 * C01(flare * 2)) : s.col;
        // implosion inhale (and the push back out after the release): the star
        // stretches into a short teardrop of three butt-capped pieces, and its
        // own dot dims while it streaks
        const double sk = C01(q.P * 6) * stw * (s.layer == 0 ? 0.65 : 1);
        double dd = 1;
        if (sk > 0.01) {
            const SA qp = starAt(s, t - 0.03, Sp.R, Sp.sp);
            double bx = qp.x - x, by = qp.y - y;
            const double d = std::hypot(bx, by);
            if (d > 1.5) {
                const double L = std::min(10.0, d);
                bx /= d; by /= d;
                const double vt = std::min(1.0, vig(x + bx * L, y + by * L, 0.62) / std::max(0.05, vg));
                for (int m = 0; m < 3; ++m) {
                    const double f0 = 1 - m / 3.0, f1 = f0 - 1 / 3.0, wm = (m + 1) / 3.0;
                    const P2 pts[2] = { { x + bx * L * f0, y + by * L * f0 }, { x + bx * L * f1, y + by * L * f1 } };
                    fil(c, pts, 2, col, a * sk * (0.04 + 0.24 * wm * wm) * (m < 2 ? vt : 1), std::min(2.4, (0.3 + 0.55 * wm) * s.sz), false);
                }
                dd = 1 - 0.45 * sk;
            }
        }
        // near the rim the star turns into a lensed arc (cross-faded, so nothing pops)
        const double arcW = sm(1.3, 1.6, q.mt), dotW = 1 - arcW;
        if (arcW > 0) {
            const double L = std::min(22.0, len), half = L / 2 / q.img, phi = std::atan2(q.uy, q.ux);
            Arc A;
            for (int i = 0; i < 4; ++i) { const double p = phi - half + 2 * half * i / 3; A.p[i] = { CX + std::cos(p) * q.img, CY + std::sin(p) * q.img * SP }; }
            A.col = mix(col, PALE, 0.35); A.a = a * arcW; A.k = s.sz * std::max(0.5, q.mr);
            D.arcs.push_back(A);
        }
        if (dotW > 0) {
            const double ad = a * dotW * dd;
            dot(c, x, y, s.sz * (1 + 0.5 * flare), col, ad);
            if (s.layer > 0) dot(c, x, y, 0.75 * s.sz, WHITE, ad * 0.55);
            if (s.layer == 2 || flare > 0.2) sprite(c, x, y, (8 + 3 * s.sz) * (1 + flare), ad * 0.3 * (s.layer == 2 ? 1 : 0.6));
        }
    }
}
void drawArcs(Canvas& c) {
    for (const Arc& q : D.arcs) {
        fil(c, q.p, 4, q.col, q.a * 0.16, std::min(3.0, 2.4 * q.k), true);
        fil(c, q.p, 4, q.col, q.a * 0.3, std::min(3.0, 0.8 * q.k), true);
    }
}
// the well: one soft source-over darkness (core + shadow halo in a single
// gradient), then a faint violet depth inside it, so the hole is a bowl
void drawWell(Canvas& c, double t, const VSt& S) {
    const double R = S.R;
    if (R < 0.8) return;
    const Ell E = circEll(R);
    const double A = 0.82 * sm(1, 16, R), ao = E.a * 1.62, k = E.b / E.a;
    c.blend = BL_OVER;
    {
        const Stop st[6] = { Sg(0, DARK, A), Sg(0.53, DARK, A), Sg(0.6, DARK, 0.62 * A), Sg(0.68, DARK, 0.26 * A), Sg(0.82, DARK, 0.05 * A), Sg(1, DARK, 0) };
        ellGlow(c, E.x, E.y, ao, ao * k, st, 6);
    }
    c.blend = BL_LIGHTER;
    const double v = 0.075 * sm(0.3, 0.9, t) * (1 + 0.7 * clim(t)) * (1 - colP(t));
    if (v > 0.002) {
        const double ad = E.a * 0.92;
        const Stop st[4] = { Sg(0, VIOLET, 0.5 * v), Sg(0.6, VIOLET2, v), Sg(0.85, VIOLET2, 0.55 * v), Sg(1, VIOLET2, 0) };
        ellGlow(c, E.x, E.y + 0.1 * R, ad, ad * k, st, 4);
    }
    // the overlay: the well lights from within (peak below white, nothing past
    // ~0.88R); the implosion shrinks it with the well into the point
    const double ov = OVL(t);
    if (ov > 0.002) {
        const double ag = E.a * 0.88;
        const Stop st[5] = { Sg(0, { 250, 245, 255 }, 0.6 * ov), Sg(0.22, { 234, 222, 255 }, 0.5 * ov), Sg(0.48, LILAC, 0.3 * ov), Sg(0.74, VIOLET2, 0.1 * ov), Sg(1, VIOLET2, 0) };
        ellGlow(c, E.x, E.y + 0.05 * R, ag, ag * k, st, 5);
    }
}
// disc body: a faint gold annulus under the swirl
void drawDiscBody(Canvas& c, double t, const VSt& S) {
    const double R = S.R;
    if (R < 1) return;
    const double A = 0.09 * sm(0.1, 0.6, t) * (1 - sm(1.95, 2.06, t));
    if (A < 0.002) return;
    const Ell E = circEll(R * 1.4);
    const double ao = E.a * 1.36, k = E.b / E.a;   // outer edge ~1.9R
    const Stop st[6] = { Sg(0, GOLD, 0), Sg(0.5, GOLD, 0), Sg(0.6, PALE, A), Sg(0.74, GOLD, 0.55 * A), Sg(0.88, AMBER, 0.15 * A), Sg(1, AMBER, 0) };
    ellGlow(c, E.x, E.y, ao, ao * k, st, 6);
}
inline double beam(double th) { return 1 + 0.32 * std::cos(th); }   // the side turning toward the viewer (right) is brighter
void drawArms(Canvas& c, double t, const VSt& S) {
    const double R = S.R;
    if (R < 1.5) return;
    const double A = sm(0.12, 0.6, t) * (1 - sm(1.96, 2.06, t)) * (1 + 0.5 * colP(t));
    if (A < 0.002) return;
    // the overlay wave adds a band of light that runs in along every arm
    const double wE = waveE(t), wS = waveS(t);
    auto wv = [&](double s) { return wE * std::exp(-std::pow((s - wS) / 0.11, 2)); };
    // nebular body along each arm (sprites, squashed into the disc)
    for (int arm = 0; arm < 5; ++arm)
        for (int i = 0; i < 7; ++i) {
            const double s = 0.04 + 0.11 * i, th = arm * kTau / 5 + S.sp - S.k * s;
            const P3 P = pp(R * (1 + 0.95 * s), th);
            const double sz = R * (0.36 + 0.3 * s) * P.f;
            sprite(c, P.x, P.y, sz, A * (0.15 * std::pow(1 - s, 1.3) + 0.26 * wv(s) * sm(0.02, 0.22, s)) * beam(th) * vig(P.x, P.y), SP);
        }
    // fine strands: tapered, cut into short butt-capped filament pieces that
    // meet edge to edge (round caps would double up into a bead at every joint)
    const int NSEG = 56;
    // All twenty strands share the same sampled brightness and wave.
    double profile[NSEG + 1], wave[NSEG + 1];
    for (int i = 0; i <= NSEG; ++i) {
        const double s = (double)i / NSEG;
        profile[i] = sm(0.02, 0.2, s) * std::pow(1 - s, 1.5);
        wave[i] = wv(s) * sm(0.02, 0.22, s);
    }
    struct AP { double x, y, f, s, th; };
    AP P[NSEG + 1];
    for (const Strand& st : D.strands) {
        for (int i = 0; i <= NSEG; ++i) {
            const double s = (double)i / NSEG, th = st.arm * kTau / 5 + S.sp - S.k * s + st.dj * (0.25 + s);
            const P3 q = pp(R * (1 + 0.95 * s) * (1 + st.dr * s), th);
            P[i] = { q.x, q.y, q.f, s, th };
        }
        int i0 = 0;
        while (i0 < NSEG) {
            int i1 = i0; double L = 0;
            while (i1 < NSEG && i1 - i0 < 2) {
                const double d = std::hypot(P[i1 + 1].x - P[i1].x, P[i1 + 1].y - P[i1].y);
                if (i1 > i0 && L + d > 38) break;
                L += d; ++i1;
            }
            const int mid = (i0 + i1) >> 1;
            const AP& m = P[mid];
            const double s = m.s;
            const double prof = profile[mid], w = wave[mid];
            // each strand stays below white on its own (the overlap of an arm's 4 strands is the highlight)
            const double a = std::min(0.38, A * st.b * (prof + 0.3 * w) * beam(m.th) * std::pow(m.f, 1.5) * vig(m.x, m.y) * 0.6);
            if (a > 0.0015) {
                P2 pts[3]; int n = 0;
                for (int i = i0; i <= i1; ++i) pts[n++] = { P[i].x, P[i].y };
                fil(c, pts, n, mix(dopCol(mix(PALE, AMBER, std::min(1.0, s * 1.3)), m.th), WHITE, C01(w * 0.4)), a, (1.5 - 0.9 * s + 0.25 * w) * st.w * m.f, false);
            }
            i0 = i1;
        }
    }
}
// accretion motes: spiral in along the arms, accelerate, slide down the far wall of the well
constexpr int NSMP = 4;
constexpr double DTB = 0.055;
struct DPos { double r, th, h, s, life; };
inline DPos discPos(const Part& p, const VSt& S, double L) {
    const double n = std::floor(L), life = L - n;
    const double s = 0.95 - 1.25 * std::pow(life, 1.5);            // 0.95 outer .. -0.3 inside the well
    const int arm = (p.arm + 2 * (int)n) % 5;
    double r, h = 0, th = arm * kTau / 5 + S.sp + p.j * (0.35 + 0.65 * std::max(0.0, s));
    if (s >= 0) { r = S.R * (1 + 0.95 * s) * (1 + p.rj * s); th -= S.k * s; }
    else { const double q = -s; r = S.R * (1 - 0.62 * q / 0.3 * 0.5); h = -S.R * 0.95 * q / 0.3 * 0.5; th += S.k * q * 1.8; }
    return { r, th, h, s, life };
}
void drawMotes(Canvas& c, double t, const VSt& S0, const VSt* SS) {
    // (in the opening the motes also grow in with the well's size, or they stack on one pixel)
    const double A = sm(0.04, 0.4, t) * (1 - sm(1.98, 2.08, t)) * (t < 1 ? sm(0.5, 12, S0.R) : 1);
    if (A < 0.002) return;
    const double wE = waveE(t), wS = waveS(t);
    // implosion: trails are capped short (36 -> 16 px) and dimmed as they
    // stretch, and half the motes have thinned out before it starts
    const double imp = sm(1.82, 1.92, t), capL = 36 - 20 * imp, dropE = 1 - sm(1.7, 1.84, t);
    for (const Part& p : D.parts) {
        if (p.drop && dropE == 0) continue;
        const double L0 = p.ph + p.rate * S0.fall, n0 = std::floor(L0);
        const DPos q0 = discPos(p, S0, L0);
        const double life = q0.life, s = q0.s;
        const double env = sm(0, 0.16, life) * (1 - sm(0.84, 1.0, life)) * (p.drop ? dropE : 1);
        if (env < 0.003) continue;
        double prof;
        if (s >= 0) prof = 0.28 + 0.72 * std::pow(1 - s / 0.95, 1.6);
        else { const double q = -s, vis = 1 - sm(-0.2, 0.3, std::sin(q0.th)) * sm(0, 0.06, q); prof = (1 - sm(0, 0.3, q)) * vis * 0.8; }
        const P3 P0 = pp(q0.r, q0.th, q0.h);
        const double f15 = std::pow(P0.f, 1.5);
        const double waveGain = wE == 0 ? 1 : 1 + 0.4 * wE * std::exp(-std::pow((s - wS) / 0.15, 2));
        const double fade = vig(P0.x, P0.y);
        const double a = std::min(0.5, A * p.b * env * prof * beam(q0.th) * f15 * fade * 0.46 * waveGain);
        if (a < 0.002) continue;
        P2 pts[NSMP]; int n = 0;
        pts[n++] = { P0.x, P0.y };
        double L = 0;
        for (int j = 1; j < NSMP; ++j) {
            const double Lj = p.ph + p.rate * SS[j].fall;
            if (std::floor(Lj) != n0) break;
            const DPos q = discPos(p, SS[j], Lj);
            const P3 P = pp(q.r, q.th, q.h);
            const P2 b = pts[n - 1];
            const double d = std::hypot(P.x - b.x, P.y - b.y);
            if (L + d > capL) {
                const double f = (capL - L) / d;
                if (f > 0.05) { pts[n++] = { b.x + (P.x - b.x) * f, b.y + (P.y - b.y) * f }; L = capL; }
                break;
            }
            pts[n++] = { P.x, P.y }; L += d;
        }
        const double hot = std::pow(C01(1 - s / 0.95), 2) * 0.6;
        C3 col = p.col == &SILVER ? SILVER : dopCol(mix(*p.col, WHITE, hot), q0.th);
        if (s < 0) col = mix(col, DEEP, sm(0, 0.25, -s));
        // the trail's far end must also lie inside the window fade (in the implosion trails point outward)
        const double blur = 1 - imp * (1 - std::min(1.0, 8 / std::max(8.0, L)));
        fil(c, pts, n, col, a * 0.7 * blur * std::min(1.0, vig(pts[n - 1].x, pts[n - 1].y) / std::max(0.05, fade)), 0.85 * p.w * f15, true);
        dot(c, P0.x, P0.y, 1.5 * P0.f * (0.8 + 0.4 * p.w), col, a);
        if (p.hot && s > 0) { const double tw = std::pow(0.5 + 0.5 * std::sin(p.tp + t * p.tf), 4); sprite(c, P0.x, P0.y, 9 * P0.f, a * tw * 1.1); }
    }
}
// light falling into the well: three ripples flow down the throat, each a
// band of butt-capped filament arcs weighted to the far wall, with a bright
// lobe that turns with the swirl
const double ROFF[3] = { 0, 0.31, 0.64 };
void drawThroat(Canvas& c, double t, const VSt& S) {
    const double str = throatS(t);
    if (str < 0.003) return;
    const double R = S.R, ph = t * 1.7;
    const int N = 48;
    for (int i = 0; i < 3; ++i) {
        const double q = std::fmod(std::fmod(ROFF[i] + ph, 1.0) + 1, 1.0);
        const double amp = str * 0.19 * std::pow(1 - q, 1.3) * sm(0, 0.12, q);
        if (amp < 0.002) continue;
        const double r = R * (1 - 0.62 * q), h = -R * 0.95 * q, thS = 0.8 * S.sp + i * 2.1;
        const C3 col = mix(LILAC, { 242, 234, 255 }, 0.55 * (1 - q));
        for (int j = 0; j < N; ++j) {
            const double th0 = 0.8 * S.sp + (double)j / N * kTau, th1 = th0 + kTau / N, thm = (th0 + th1) / 2;
            const double a = amp * (0.08 + 0.92 * sm(-0.35, 0.9, -std::sin(thm))) * (0.55 + 0.45 * std::cos(thm - thS));
            if (a < 0.003) continue;
            P2 pts[4];
            for (int k = 0; k <= 3; ++k) { const P3 P = pp(r, th0 + (th1 - th0) * k / 3, h); pts[k] = { P.x, P.y }; }
            fil(c, pts, 4, col, a * 0.42, 3, false);
            fil(c, pts, 4, col, a, 1.1, false);
        }
    }
    const double cl = clim(t) * (1 - colP(t));
    if (cl > 0.003) {
        const P3 Pt = pj(0, -R * 0.95 * 0.85, 0);
        const Ell Et = circEll(R * 0.42, -R * 0.8);
        const Stop st[3] = { Sg(0, { 246, 240, 255 }, 0.24 * cl), Sg(0.3, LILAC, 0.12 * cl), Sg(1, LILAC, 0) };
        ellGlow(c, Pt.x, Pt.y, Et.a, Et.b, st, 3);
    }
}
void drawRim(Canvas& c, double t, const VSt& S) {
    const double R = S.R;
    if (R < 0.3) return;
    const Ell E = circEll(R);
    const double cl = clim(t), cp = colP(t), pu = rimPulse(t);
    // the opening pinprick grows in with the well's size: it fades up instead
    // of switching on when R first becomes drawable
    const double A = sm(0.03, 0.22, t) * (1 - sm(2.0, 2.07, t)) * (cp > 0 ? 1 : sm(0.3, 9, R));
    if (A < 0.002) return;
    const double boost = 1 + 0.7 * cl + 1.3 * cp + 0.7 * pu;
    // the overlay: a wide, soft lilac aura round the rim
    const double lil = cl * (1 - cp);
    if (lil > 0.003) {
        band(c, E, E.a * 1.1, 12 + 0.08 * R, LILAC, 0.16 * lil * A, nullptr);
        band(c, E, E.a * 1.03, 5 + 0.04 * R, { 236, 228, 255 }, 0.06 * lil * A, nullptr);
    }
    // wide gold halo outward from the rim (its peak just outside it, so it widens the glow)
    {
        const double ao = E.a * 1.62, k = E.b / E.a, hb = std::min(1.25, boost);
        const Stop st[6] = { Sg(0, GOLD, 0), Sg(0.52, GOLD, 0), Sg(0.65, GOLD, 0.15 * A * hb), Sg(0.73, GOLD, 0.08 * A * hb), Sg(0.86, AMBER, 0.025 * A * hb), Sg(1, AMBER, 0) };
        ellGlow(c, E.x, E.y, ao, ao * k, st, 6);
    }
    // lilac lip on the far wall just inside the rim, plus a soft highlight along its far half
    const Ell El = circEll(R * 0.93, -R * 0.1);
    const double lipA = A * (1 + 0.7 * cl) * (1 - cp);
    band(c, El, El.a, 2.6 + 0.03 * R, LILAC, 0.26 * lipA, nullptr);
    if (lipA > 0.003) {
        // 24 butt-capped pieces; the envelope is zero at both ends, so no free caps show
        for (int j = 0; j < 24; ++j) {
            const double th0 = kPi + (double)j / 24 * kPi, th1 = th0 + kPi / 24, thm = (th0 + th1) / 2;
            const double a = lipA * 0.15 * std::pow(std::max(0.0, -std::sin(thm)), 1.5);
            if (a < 0.003) continue;
            P2 pts[4];
            for (int q = 0; q <= 3; ++q) { const P3 P = pp(R * 0.95, th0 + (th1 - th0) * q / 3, -R * 0.07); pts[q] = { P.x, P.y }; }
            fil(c, pts, 4, { 226, 214, 255 }, 0.4 * a, 3, false);
            fil(c, pts, 4, { 240, 234, 255 }, a, 1.2, false);
        }
    }
    // soft gold body of the photon ring (capped: never a white plateau)
    band(c, E, E.a, 2.2 + 0.03 * R, GOLD, std::min(0.18, 0.14 * A * boost), &PALE);
    // the photon ring itself: a fixed count of 64 butt-capped pieces whose
    // boundaries turn with the disc, brighter on the side turning toward the
    // viewer, with hot clumps riding round
    const int N = 64;
    const double fb = std::min(1.15, boost);
    const C3 base = mix(PALE, WHITE, C01((boost - 1) * 0.35));
    for (int i = 0; i < N; ++i) {
        const double th0 = S.sp + (double)i / N * kTau, th1 = th0 + kTau / N, thm = (th0 + th1) / 2;
        P2 pts[4];
        for (int q = 0; q <= 3; ++q) { const P3 P = pp(R, th0 + (th1 - th0) * q / 3); pts[q] = { P.x, P.y }; }
        const double flow = 0.62 + 0.38 * std::pow(0.5 + 0.5 * std::sin(3 * thm - 2.4 * S.sp), 2);
        const double a = A * std::pow(beam(thm), 1.3) * flow * fb;
        const C3 col = mix(dopCol(base, thm), { 238, 230, 255 }, 0.6 * lil);
        fil(c, pts, 4, col, 0.09 * a, 3, false);
        fil(c, pts, 4, col, 0.21 * a, 1.2, false);
    }
    // two hot knots orbit the rim (brighter on the approaching side)
    for (int i = 0; i < 2; ++i) {
        const double th = S.sp * 1.6 + i * kPi;
        const P3 P = pp(R * 1.03, th);
        sprite(c, P.x, P.y, R * 0.3 * P.f + 6, A * 0.14 * beam(th) * beam(th) * (1 + 0.3 * cl), SP);
    }
}
// one wave of space contracts across the disc onto the rim during the
// overlay (the mirror of the release ring): a soft lilac band only
void drawInhale(Canvas& c, double t, const VSt& S) {
    const double u = (t - 1.5) / 0.3;
    if (u <= 0 || u >= 1) return;
    const double Rd = S.R * 1.06;
    if (Rd < 5) return;
    const double rw = Rd + (172 - Rd) * (1 - u * u);
    const Ell E = circEll(rw), Erim = circEll(Rd);
    // narrow and saturated; faint while it is large, brightening as it arrives at the rim
    const double a = 0.15 * (0.3 + 0.7 * u * u) * sm(0, 0.25, u) * (1 - sm(0.84, 1, u));
    if (a < 0.002) return;
    const C3 core = { 212, 194, 255 };
    band(c, { CX, CY + (Erim.y - CY) * (Rd / rw), E.a, E.b }, E.a, 2.4 + 3.2 * (1 - u), { 172, 138, 255 }, a, &core);
}
// the materials: comets with a bright head and a long tapering two-layer trail
inline P3 comPos(const Comet& cm, double uu, double tt) {
    uu = C01(uu);
    const double R = Rof(tt);
    return pp(R * (1.03 + 1.0 * std::pow(1 - uu, 1.3)), cm.a + 0.45 * D.spin(tt) + 3.0 * std::pow(uu, 1.7));
}
void drawComets(Canvas& c, double t, const VSt& S) {
    for (const Comet& cm : COM) {
        const double u = (t - cm.t0) / cm.D;
        if (u > 0 && u < 1.45) {
            const double fa = sm(0, 0.2, u) * (1 - sm(1.0, 1.4, u));   // the trail drains in after the head has landed
            P3 P[19]; int np = 0;
            for (int j = 0; j <= 18; ++j) {
                const double tt = t - j * 0.012, uu = (tt - cm.t0) / cm.D;
                if (uu < 0) break;
                P[np++] = comPos(cm, uu, tt);
            }
            // one butt-capped piece per sample step, each a little dimmer and
            // thinner than the one before; while the comet has only just
            // appeared the taper spans what exists, so the tail never shows a cut
            const int nT = std::max(1, std::min(18, np - 1));
            for (int k = 0; k < nT; ++k) {
                if (k + 1 >= np) break;
                P2 pts[2] = { { P[k].x, P[k].y }, { P[k + 1].x, P[k + 1].y } };
                const double L = capLen(pts, 2, 39);
                if (L < 0.2) continue;
                const double fk = 1 - (k + 0.5) / nT, fh = P[k].f, v = vig(pts[1].x, pts[1].y);
                fil(c, pts, 2, cm.col, fa * 0.16 * fk * v, std::min(3.0, 3 * fh), false);                                                   // soft wide sheath
                fil(c, pts, 2, mix(cm.col, WHITE, 0.35 * fk), fa * 0.8 * std::pow(fk, 1.4) * v, std::max(0.5, (0.5 + 1.5 * fk) * fh), false);   // bright tapering core
            }
            if (u < 1) {
                const double fh = sm(0, 0.2, u) * (1 - sm(0.95, 1.0, u));
                const P3& H0 = P[0];
                const double v = vig(H0.x, H0.y);
                sprite(c, H0.x, H0.y, (30 + 8 * u) * H0.f, 0.85 * fh * v, 1, cm.spr);
                dot(c, H0.x, H0.y, 3.8 * H0.f, WHITE, 0.95 * fh * v);
            }
        }
        // landing: a plunge flash at the entry point, then its light races both ways round the rim
        const double ul = t - comLand(cm);
        if (ul > -0.02 && ul < 0.4) {
            const double R = S.R, thL = cm.a + 0.45 * D.spin(t) + 3.0;
            const P3 P = pp(R * 1.01, thL);
            const double ue = std::max(0.0, ul), fin = sm(-0.02, 0.01, ul);
            sprite(c, P.x, P.y, (60 + 50 * ue) * P.f, 0.75 * std::exp(-ue / 0.08) * fin, SP, cm.spr);   // soft plunge flash
            sprite(c, P.x, P.y, 20 * P.f, std::exp(-ue / 0.045) * fin, 1, cm.spr);                      // hot point of entry
            dot(c, P.x, P.y, 3.6 * P.f, WHITE, 0.9 * std::exp(-ue / 0.04) * fin);
            const double tau = ul - 0.015;
            if (tau > 0 && tau < T_RUN + 0.07) {
                const double prog = eoX(tau / T_RUN, 2.2), fade = (1 - 0.4 * prog) * (1 - sm(T_RUN - 0.01, T_RUN + 0.07, tau)) * sm(0, 0.02, tau);
                const double tail = std::min(0.9, 0.15 + 3.5 * prog * kPi / 8);
                const C3 rc = mix(cm.col, WHITE, 0.3), rh = mix(cm.col, WHITE, 0.6);
                for (int dir = -1; dir <= 1; dir += 2) {
                    const double th = thL + dir * kPi * prog;
                    // six butt-capped pieces from the faint end of the tail (v = 1) to the runner's head (v = 0)
                    for (int m = 0; m < 6; ++m) {
                        const double v0 = 1 - m / 6.0, v1 = v0 - 1 / 6.0, wv = 0.9 * std::pow(1 - (v0 + v1) / 2, 1.4);
                        P2 pts[4];
                        for (int k = 0; k < 4; ++k) { const double v = v0 + (v1 - v0) * k / 3; const P3 Q = pp(R * 1.02, th - dir * tail * v); pts[k] = { Q.x, Q.y }; }
                        capLen(pts, 4, 39);
                        fil(c, pts, 4, rc, 0.3 * fade * wv, 3, false);     // soft sheath
                        fil(c, pts, 4, rh, 0.9 * fade * wv, 1.9, false);   // bright core
                    }
                    const P3 Q = pp(R * 1.02, th);
                    sprite(c, Q.x, Q.y, 26 * Q.f, fade, 1, cm.spr);
                    dot(c, Q.x, Q.y, 2.6 * Q.f, WHITE, 0.85 * fade);
                }
            }
        }
    }
}
// the point everything is drawn into, the release flash, its wash and the centre afterglow
void drawFlash(Canvas& c, double t) {
    const double u = t - T_IMP;
    const double ch = sm(-0.07, 0, u) * (1 - sm(-0.01, 0.035, u));   // pinpoint as the last of the well closes
    if (ch > 0.002) {
        const Stop st[3] = { Sg(0, WHITE, 0.85 * ch), Sg(0.3, PALE, 0.36 * ch), Sg(1, GOLD, 0) };
        ellGlow(c, CX, CY, 5 + 9 * ch, 5 + 9 * ch, st, 3);
    }
    if (u < -0.06 || u > 0.62) return;
    // a brief, wide, soft wash: the whole well lights up for a few frames
    const double ws = sm(-0.02, 0.006, u) * (1 - sm(0.03, 0.15, u));
    if (ws > 0.002) {
        const Stop st[4] = { Sg(0, { 255, 236, 210 }, 0.15 * ws), Sg(0.3, { 228, 204, 255 }, 0.075 * ws), Sg(0.65, { 195, 170, 255 }, 0.025 * ws), Sg(1, { 170, 140, 250 }, 0) };
        ellGlow(c, CX, CY, 180, 180, st, 4);
    }
    const double fl = sm(-0.06, 0.006, u) * std::exp(-std::max(0.0, u - 0.006) / 0.075) * (1 - sm(0.18, 0.3, u));
    if (fl > 0.002) {
        const Ell E1 = circEll(28), E2 = circEll(90), E3 = circEll(132);
        // the core is a peaked bell (no flat white disc): only the innermost few px reach white
        const Stop s1[5] = { Sg(0, WHITE, 0.56 * fl), Sg(0.1, { 255, 244, 220 }, 0.38 * fl), Sg(0.3, PALE, 0.18 * fl), Sg(0.6, PALE, 0.05 * fl), Sg(1, PALE, 0) };
        ellGlow(c, CX, CY, E1.a, E1.b, s1, 5);
        const Stop s2[4] = { Sg(0, PALE, 0.22 * fl), Sg(0.3, GOLD, 0.13 * fl), Sg(0.65, GOLD, 0.045 * fl), Sg(1, GOLD, 0) };
        ellGlow(c, CX, CY, E2.a, E2.b, s2, 4);
        const Stop s3[3] = { Sg(0, LILAC, 0.12 * fl), Sg(0.45, LILAC, 0.05 * fl), Sg(1, LILAC, 0) };
        ellGlow(c, CX, CY, E3.a, E3.b, s3, 3);
        // a small four-point glint: two symmetric streaks at right angles
        const double g = sm(-0.03, 0.01, u) * (1 - sm(0.02, 0.2, u));
        for (int i = 0; i < 2; ++i) {
            const double L = (i ? 44 : 64) * (0.7 + 0.3 * sm(-0.03, 0.05, u)), ang = 0.35 + i * kPi / 2;
            streak(c, CX, CY, ang, L, i ? 4.5 : 5.5, PALE, 0.3 * g);
            streak(c, CX, CY, ang, L * 0.8, 1.3, WHITE, 0.6 * g);
        }
    }
    // afterglow where the summon lands: gold to lilac
    const double ag = 0.2 * sm(0.03, 0.08, u) * (1 - sm(0.15, 0.42, u));
    if (ag > 0.002) {
        const Stop st[3] = { Sg(0, { 255, 240, 215 }, ag), Sg(0.35, { 230, 205, 255 }, ag * 0.4), Sg(1, LILAC, 0) };
        ellGlow(c, CX, CY, 40, 40, st, 3);
    }
}
// the ring's near side reads brighter (it lies on the mat): six nested
// ellipse strokes of equal small alpha whose vertical gradient runs from
// nothing at the far (top) side to full at the near (bottom) side
const double NL_W[6] = { 5.5, 4.2, 3.2, 2.4, 1.7, 1.1 };
void nearLight(Canvas& c, const Ell& E, double w, const C3& col, double a) {
    if (a < 0.002) return;
    const double k = a / 6;
    const Stop st[4] = { Sg(0, col, 0), Sg(0.42, col, 0.1 * k), Sg(0.75, col, 0.6 * k), Sg(1, col, k) };
    const Paint g = c.LinearX(CX, CY - E.b - 6 * w, CX, CY + E.b + 6 * w, st, 4, kOne);
    for (double lw : NL_W) c.StrokeEllipse(CX, CY, E.a, E.b, lw * w, g);
}
void drawRing(Canvas& c, double t) {
    const double e = ringE(t);
    if (e < 0.002) return;
    const double kk = 1 + kick(t), R = ringR(t) * kk;
    const Ell E = cen(circEll(R));
    const double w = 1.3 + 0.006 * R;
    const C3 hot = { 255, 250, 238 };
    band(c, E, E.a + 1.5, w * 5, LILAC, 0.09 * e, nullptr);   // soft lilac outer halo
    band(c, E, E.a, w * 2.4, GOLD, 0.2 * e, nullptr);         // gold halo
    band(c, E, E.a, w, PALE, 0.44 * e, &hot);                 // thin hot ring
    nearLight(c, E, w, { 255, 232, 196 }, 0.2 * e);           // near side ~30% brighter
    // a fainter inner echo
    const double u = t - T_RING, e2 = sm(0.03, 0.08, u) * (1 - sm(0.12, 0.4, u));
    if (e2 > 0.002) {
        const double R2 = (8 + 112 * eoX((u - 0.03) / 0.5, 3.0)) * kk;
        const Ell E2 = cen(circEll(R2));
        const C3 ec = { 236, 228, 255 };
        band(c, E2, E2.a, 1.4 + 0.01 * R2, LILAC, 0.3 * e2, &ec);
    }
    // motes riding the main ring (on the same centred ellipse, turning slowly with the disc)
    const double em = e * sm(0.04, 0.12, u);
    if (em > 0.004)
        for (const RMote& q : D.rsp) {
            const double ph = q.a + 0.4 * u, ex = E.a * (1 + q.dr) * std::cos(ph), ey = E.b * (1 + q.dr) * std::sin(ph);
            const double tw = 0.8 + 0.2 * std::sin(q.ph + u * q.f * kTau);
            const double sc = 1 + 0.15 * std::sin(ph);   // near side (bottom) a little larger
            dot(c, CX + ex, CY + ey, 1.9 * sc, q.lil ? LILAC : PALE, em * q.b * tw * 0.5 * sc);
        }
}
void Draw(Canvas& c, double t) {
    Build();
    if (!(t > 0 && t < DUR)) return;
    c.blend = BL_LIGHTER;
    PDY = 0; PDY = circEll(Rof(t)).y - CY;     // centre the disc's rim ellipse on (200, 320) this frame
    VSt SS[NSMP];
    const double dtb = DTB * (1 - 0.5 * sm(1.86, 2.0, t));
    for (int j = 0; j < NSMP; ++j) SS[j] = VS(t - dtb * j / (NSMP - 1));
    const VSt S = SS[0];
    // motion trails follow the swirl only; in the implosion they keep 40% of
    // the radial motion, so the disc is visibly drawn inward without the
    // trails standing out radially like a fringe
    const double kr = 0.4 * sm(1.8, 1.9, t);
    for (int j = 1; j < NSMP; ++j) SS[j].R = S.R + (SS[j].R - S.R) * kr;
    drawStars(c, t, S, VS(t - 0.03));
    drawWell(c, t, S);
    drawArcs(c);
    drawDiscBody(c, t, S);
    drawArms(c, t, S);
    drawMotes(c, t, S, SS);
    drawThroat(c, t, S);
    drawRim(c, t, S);
    drawInhale(c, t, S);
    drawComets(c, t, S);
    drawFlash(c, t);
    drawRing(c, t);
}
} // namespace xyz

// ── Per-kind framing and clock ───────────────────────────────────────────────
// fw x fh is the sheet's frame, which Draw's rectangle maps. bx0..by1 (design
// px) is how far the effect can actually reach: the sheets cut everything at
// their frame, so a ring or glow wider than the frame ended in a straight
// edge. Drawing out to these bounds lets every part fade out on its own.
struct KindInfo {
    double fw, fh; double frames, fps; bool keyed; double bx0, by0, bx1, by1;
};
const KindInfo kInfo[5] = {
    // All five were designed for the game's clock (t in seconds, one "frame"
    // a second), with their own bounds: every bit of light stays 20+ design
    // px inside them at every t. None is keyed: the Xyz's dark well and the
    // Ritual's dark pad and smoke are drawn as explicit source-over darkness.
    { ritual::W,  ritual::H,  ritual::DUR,  1, false, ritual::BX0,  ritual::BY0,  ritual::BX1,  ritual::BY1 },
    { fusion::W,  fusion::H,  fusion::DUR,  1, false, fusion::BX0,  fusion::BY0,  fusion::BX1,  fusion::BY1 },
    { xyz::W,     xyz::H,     xyz::DUR,     1, false, xyz::BX0,     xyz::BY0,     xyz::BX1,     xyz::BY1 },
    { synchro::W, synchro::H, synchro::DUR, 1, false, synchro::BX0, synchro::BY0, synchro::BX1, synchro::BY1 },
    { link::W,    link::H,    link::DUR,    1, false, link::BX0,    link::BY0,    link::BX1,    link::BY1 },
};

// Record kind `k` at game time `t` (seconds since the cut-in began). The
// Ritual's circle lies on the mat, so its camera follows the duel view.
void RecordAtGameTime(Canvas& c, Kind k, double t) {
    switch (k) {
    case Kind::Fusion:  fusion::Draw(c, std::min(t, fusion::DUR)); break;
    case Kind::Xyz:     xyz::Draw(c, std::min(t, xyz::DUR)); break;
    case Kind::Ritual:  ritual::Draw(c, std::min(t, ritual::DUR), !settings::Is3DPerspective()); break;
    case Kind::Synchro: synchro::Draw(c, std::min(t, synchro::DUR)); break;
    case Kind::Link:    link::Draw(c, t); break;
    }
}

// ── Shaders ──────────────────────────────────────────────────────────────────
const char* kVsMain = R"(#version 330 core
layout(location=0) in vec2 aPos;
layout(location=1) in vec4 aCol;
layout(location=2) in vec4 aShape;
layout(location=3) in vec4 aGrad;
layout(location=4) in vec2 aMode;
uniform vec2 uSize;
out vec4 vCol; out vec4 vShape; out vec4 vGrad; flat out vec2 vMode;
void main(){
  gl_Position = vec4(aPos.x / uSize.x * 2.0 - 1.0, 1.0 - aPos.y / uSize.y * 2.0, 0.0, 1.0);
  vCol = aCol; vShape = aShape; vGrad = aGrad; vMode = aMode;
})";

// Dots: a quad per instance, around the disc plus the anti-aliasing margin,
// handing the fragment shader what FillEllipse + a radial paint would.
const char* kVsDot = R"(#version 330 core
layout(location=0) in vec2 aCorner;
layout(location=1) in vec4 iGeom;      // centre, radius, gradient radius (0: solid)
layout(location=2) in vec4 iCol;
uniform vec2 uSize;
out vec4 vCol; out vec4 vShape; out vec4 vGrad; flat out vec2 vMode;
void main(){
  float r = iGeom.z;
  vec2 rel = aCorner * (max(r, 1.0) + 1.5);
  vec2 p = iGeom.xy + rel;
  gl_Position = vec4(p.x / uSize.x * 2.0 - 1.0, 1.0 - p.y / uSize.y * 2.0, 0.0, 1.0);
  vCol = iCol;
  vShape = vec4(rel, r, r);
  vGrad = vec4(rel, 0.0, max(iGeom.w, 1e-6));
  vMode = vec2(2.0, iGeom.w > 0.0 ? 2.0 : 0.0);
})";

// Filament pieces: a quad along each piece, out past its free ends, handing
// the fragment shader exactly what a stroke strip would. At a joint with the
// next or previous piece (flags 8 / 16), the quad's end lies on the turn's
// bisector (Canvas::Joint), which the neighbour's quad shares. Each end's
// corners are built from that end's own point plus a small offset, so the
// two pieces' copies of a shared corner agree to within float rounding.
const char* kVsSeg = R"(#version 330 core
layout(location=0) in vec2 aCorner;    // x: start (-1) / end (+1) side, y: across (-1/+1)
layout(location=1) in vec4 iP;         // p0, p1 (target px)
layout(location=2) in vec4 iW;         // half width, flags, start / end joint slopes
layout(location=3) in vec4 iCol;
uniform vec2 uSize;
out vec4 vCol; out vec4 vShape; out vec4 vGrad; flat out vec2 vMode;
void main(){
  vec2 p0 = iP.xy, p1 = iP.zw, d = p1 - p0;
  float L = length(d);
  vec2 u = L > 1e-6 ? d / L : vec2(1.0, 0.0), n = vec2(-u.y, u.x);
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
  gl_Position = vec4(p.x / uSize.x * 2.0 - 1.0, 1.0 - p.y / uSize.y * 2.0, 0.0, 1.0);
  vCol = iCol;
  vShape = vec4(across, rnd ? -hw : hw, fs ? -along : -1e4, fe ? along - L : -1e4);
  vGrad = vec4(0.0);
  vMode = vec2(1.0, 0.0);
})";

// Coverage: a stroke's band [-hw, hw] against the pixel's 1px footprint
// across it; an ellipse from its distance estimate (with radii under a pixel
// grown to one and the coverage scaled by the area lost, so a tiny dot still
// carries exactly its own area). Paint: gradients sampled at the pixel
// centre, as the canvas does.
const char* kFsMain = R"(#version 330 core
in vec4 vCol; in vec4 vShape; in vec4 vGrad; flat in vec2 vMode;
uniform sampler2DArray uSpr;
uniform sampler2D uGrads;
out vec4 o;
// A stop-list gradient (Canvas::Grad) at t: straight colour mixed between the
// two stops around t, padded with the end stops, then premultiplied.
vec4 gradAt(int row, float t){
  vec4 T0 = texelFetch(uGrads, ivec2(6, row), 0), T1 = texelFetch(uGrads, ivec2(7, row), 0);
  // Canvas::Grad repeats the last stop through slot 5. Use fixed lanes
  // even for short gradients, preserving the last match at coincident stops.
  vec4 c;
  if (t <= T0.x) c = texelFetch(uGrads, ivec2(0, row), 0);
  else if (t >= T1.y) c = texelFetch(uGrads, ivec2(5, row), 0);
  else {
    int k = 0;
    vec2 bounds = T0.xy;
    if (t >= T0.y) { k = 1; bounds = T0.yz; }
    if (t >= T0.z) { k = 2; bounds = T0.zw; }
    if (t >= T0.w) { k = 3; bounds = vec2(T0.w, T1.x); }
    if (t >= T1.x) { k = 4; bounds = T1.xy; }
    float f = (t - bounds.x) / max(bounds.y - bounds.x, 1e-9);
    c = mix(texelFetch(uGrads, ivec2(k, row), 0), texelFetch(uGrads, ivec2(k + 1, row), 0), clamp(f, 0.0, 1.0));
  }
  return vec4(c.rgb * c.a, c.a);
}
void main(){
  float cov = 1.0;
#if defined(CUTIN_DOT)
  const int sh = 2;
#elif defined(CUTIN_SEG)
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
    // Any ellipse: u is the point mapped back onto the unit circle; the
    // distance to the edge in pixels comes from how fast |u|^2 changes.
    float e = dot(vShape.xy, vShape.xy) - 1.0;
    vec2 g = vec2(dFdx(e), dFdy(e));
    cov = clamp(0.5 - e / max(length(g), 1e-6), 0.0, 1.0);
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
#if defined(CUTIN_SEG)
  o = vCol * cov;
#elif defined(CUTIN_DOT)
  vec4 c = vCol;
  if (vMode.y > 0.0)
    c *= 1.0 - clamp(length(vGrad.xy) / max(vGrad.w, 1e-6), 0.0, 1.0);
  o = c * cov;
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
    // drawImage ('lighter'): the browser rounds each pixel of the drawn image
    // UP to a whole 8-bit level (measured: 96% of its pixels are exactly that), so a
    // big sprite at a low globalAlpha leaves a haze of whole levels where
    // the exact product is a fraction of one. The Ritual's look has it.
    c *= texture(uSpr, vec3(vGrad.xy, vGrad.z));
    c = ceil(c * 255.0 - 0.001) / 255.0;
  } else if (kind == 7) {
    // drawImage under source-over takes the browser's 8-bit path instead:
    // the filtered texel in whole levels times (globalAlpha level + 1),
    // shifted down by 8 (measured: 93-99% of pixels exactly; a faint dark
    // sprite there adds no colour at all, where rounding up would add a level).
    vec4 T = floor(texture(uSpr, vec3(vGrad.xy, vGrad.z)) * 255.0 + 0.05);
    c = floor(T * (floor(vCol.a * 255.0 + 0.5) + 1.0) / 256.0) / 255.0;
  }
  o = c * cov;
#endif
})";

// Onto the screen: premultiplied over (keyed on brightness instead for a kind
// whose KindInfo asks; none does now), dithered once to 8 bits. Light that
// reaches the stage's border (the window's, unless the duel is letterboxed)
// fades out over its last uEdge px, so no cut-in ever ends in a straight cut
// at the edge of the stage, whatever the window's shape (the designs keep
// their light well inside the 16:9 stage; this is the safety net).
const char* kVsComp = R"(#version 330 core
uniform vec4 uRect;
void main(){
  vec2 k = vec2((gl_VertexID == 1 || gl_VertexID == 2 || gl_VertexID == 4) ? 1.0 : 0.0,
                (gl_VertexID == 2 || gl_VertexID == 4 || gl_VertexID == 5) ? 1.0 : 0.0);
  gl_Position = vec4(mix(uRect.xy, uRect.zw, k), 0.0, 1.0);
})";
const char* kFsComp = R"(#version 330 core
uniform sampler2D uTex; uniform ivec2 uOff; uniform int uKey;
uniform vec4 uWin; uniform float uEdge; uniform float uFlipHeight;
out vec4 o;
float h(vec2 p){ return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
void main(){
  vec2 fc = gl_FragCoord.xy;
  if (uFlipHeight > 0.0) fc.y = uFlipHeight - fc.y;
  vec4 c = texelFetch(uTex, ivec2(fc) - uOff, 0);
  if (uKey == 1) c.a = max(c.r, max(c.g, c.b));
  float d = min(min(fc.x - uWin.x, uWin.x + uWin.z - fc.x), min(fc.y - uWin.y, uWin.y + uWin.w - fc.y));
  c *= smoothstep(0.0, uEdge, d);
  if (c.a <= 0.0) discard;
  float n = h(fc) + h(fc + vec2(17.31, 5.77)) - 1.0;
  c.rgb = max(c.rgb + vec3(n / 255.0), vec3(0.0));
  o = c;
})";

// ── GPU state ────────────────────────────────────────────────────────────────
struct Target { GLuint tex = 0, fbo = 0; int w = 0, h = 0; };
struct Gpu {
    bool tried = false, ok = false;
    GLuint progMain = 0, progDot = 0, progSeg = 0, progComp = 0;
    GLuint vao = 0, vbo = 0, vaoEmpty = 0, vaoDot = 0, vboCorner = 0, vboDot = 0;
    GLuint vaoSeg = 0, vboSegCorner = 0, vboSeg = 0;
    GLint sSize = -1;
    GLuint texSpr = 0;
    struct GradientTable {
        GLuint texture = 0;
        int rows = 0;
        std::vector<float> uploaded;
    };
    GradientTable gradients[3];
    unsigned nextGradient = 0;
    GLint mSize = -1;
    GLint dSize = -1;
    GLint cRect = -1, cTex = -1, cOff = -1, cKey = -1, cWin = -1, cEdge = -1, cFlipHeight = -1;
    Target main;
    Uint64 lastUse = 0;
} g;

Canvas g_canvas;

GLuint Compile(GLenum type, const char* src, const char* what) {
    GLuint s = p_CreateShader(type);
    gfx::ShaderSource(p_ShaderSource, s, src);
    p_CompileShader(s);
    GLint ok = 0;
    p_GetShaderiv(s, KGL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = { 0 }; GLsizei n = 0;
        p_GetShaderInfoLog(s, (GLsizei)sizeof(log) - 1, &n, log);
        engine::DebugLog("[cutin] %s shader failed: %s\n", what, log);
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
        char log[1024] = { 0 }; GLsizei n = 0;
        p_GetProgramInfoLog(p, (GLsizei)sizeof(log) - 1, &n, log);
        engine::DebugLog("[cutin] %s program failed: %s\n", what, log);
        p_DeleteProgram(p);
        return 0;
    }
    return p;
}

void FreeTarget(Target& t);
bool EnsureTarget(Target& t, int w, int h, int capW, int capH);

#ifdef _WIN32
// Direct3D 11 without OpenGL: the same recordings, played by native/cutin_d3d11.
static_assert(sizeof(Vtx) == 64 && sizeof(Dot) == 32 && sizeof(Seg) == 48, "cutin_d3d11 strides");
static_assert(sizeof(Canvas::Batch) == sizeof(gpu::cutin::Batch), "cutin_d3d11 batches");
bool SetupNative() {
    std::vector<float> spr;
    ritual::BakeSprites(spr);
    synchro::BakeSprite(spr);
    link::BakeSprite(spr);
    fusion::BakeSprites(spr);
    xyz::BakeSprites(spr);
    if (!ncut::Setup(spr.data(), SPR_LAYERS)) {
        engine::DebugLog("[cutin] %s setup failed - summon cut-ins off\n", gpu::Vulkan() ? "Vulkan" : "Direct3D 11");
        return false;
    }
    fusion::Build(); xyz::Build(); ritual::Build(); synchro::Build(); link::Build();
    engine::DebugLog("[cutin] live cut-ins ready (%s)\n", gpu::Vulkan() ? "Vulkan" : "Direct3D 11");
    return true;
}
#endif

bool Setup() {
    g.tried = true;
#ifdef _WIN32
    if (gfx::Native()) return SetupNative();
#endif
    if (!LoadGl()) { engine::DebugLog("[cutin] GL entry points missing - summon cut-ins off\n"); return false; }
    g.progMain = Link(kVsMain, kFsMain, "draw");
    // Compile the same coverage math with known instance types. These passes
    // never sample a sprite or a gradient table, even for radial dots.
    auto instanceProgram = [](const char* vs, const char* variant, const char* name) {
        std::string fs(kFsMain);
        fs.insert(fs.find('\n') + 1, variant);
        return Link(vs, fs.c_str(), name);
    };
    g.progDot = instanceProgram(kVsDot, "#define CUTIN_DOT\n", "dots");
    g.progSeg = instanceProgram(kVsSeg, "#define CUTIN_SEG\n", "filaments");
    // The final composite onto the frame. It was linked beside the two blur
    // programs and went with them when they were removed, which made Setup fail
    // on every API and switched every summon's cut-in off.
    g.progComp = Link(kVsComp, kFsComp, "composite");
    if (!g.progMain || !g.progDot || !g.progSeg || !g.progComp) {
        engine::DebugLog("[cutin] a shader failed to link - summon cut-ins off\n");
        return false;
    }
    // The 16-bit offscreen target is core in desktop GL but an extension on
    // OpenGL ES (EXT_texture_norm16). Prove it works here, once, so a driver
    // without it turns the cut-ins off cleanly instead of every summon failing its
    // target on the frame it plays and drawing nothing at all.
    {
        GLint prevFbo = 0;
        gfx::glGetIntegerv(0x8CA6 /*GL_FRAMEBUFFER_BINDING*/, &prevFbo);
        Target probe;
        const bool ok16 = EnsureTarget(probe, 8, 8, 8, 8);
        FreeTarget(probe);
        p_BindFramebuffer(KGL_FRAMEBUFFER, (GLuint)prevFbo);
        if (!ok16) {
            // Drain the error the rejected format left, so the next glGetError
            // somewhere else does not take it as its own.
            for (int i = 0; i < 8 && gfx::glGetError() != GL_NO_ERROR; ++i) {}
            engine::DebugLog("[cutin] no 16-bit render target on this driver - summon cut-ins off\n");
            return false;
        }
    }

    GLint prevArr = 0;
    gfx::glGetIntegerv(0x8894 /*GL_ARRAY_BUFFER_BINDING*/, &prevArr);
    p_GenVertexArrays(1, &g.vao); p_GenBuffers(1, &g.vbo);
    p_BindVertexArray(g.vao); p_BindBuffer(KGL_ARRAY_BUFFER, g.vbo);
    const GLsizei st = (GLsizei)sizeof(Vtx);
    auto off = [](size_t f) { return (const void*)(f * sizeof(float)); };
    p_EnableVertexAttribArray(0); p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, st, off(0));
    p_EnableVertexAttribArray(1); p_VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, st, off(2));
    p_EnableVertexAttribArray(2); p_VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, st, off(6));
    p_EnableVertexAttribArray(3); p_VertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, st, off(10));
    p_EnableVertexAttribArray(4); p_VertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, st, off(14));
    p_GenVertexArrays(1, &g.vaoEmpty);
    // Dots: six fixed corners, then one instance per dot.
    {
        const float corners[12] = { -1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1 };
        p_GenVertexArrays(1, &g.vaoDot);
        p_BindVertexArray(g.vaoDot);
        p_GenBuffers(1, &g.vboCorner);
        p_BindBuffer(KGL_ARRAY_BUFFER, g.vboCorner);
        p_BufferData(KGL_ARRAY_BUFFER, sizeof(corners), corners, 0x88E4 /*GL_STATIC_DRAW*/);
        p_EnableVertexAttribArray(0); p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), off(0));
        p_GenBuffers(1, &g.vboDot);
        p_BindBuffer(KGL_ARRAY_BUFFER, g.vboDot);
        const GLsizei ds = (GLsizei)sizeof(Dot);
        p_EnableVertexAttribArray(1); p_VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, ds, off(0));
        p_EnableVertexAttribArray(2); p_VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, ds, off(4));
        p_VertexAttribDivisor(1, 1);
        p_VertexAttribDivisor(2, 1);
    }
    // Filaments: six fixed corners, then one instance per piece.
    {
        const float corners[12] = { -1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1 };
        p_GenVertexArrays(1, &g.vaoSeg);
        p_BindVertexArray(g.vaoSeg);
        p_GenBuffers(1, &g.vboSegCorner);
        p_BindBuffer(KGL_ARRAY_BUFFER, g.vboSegCorner);
        p_BufferData(KGL_ARRAY_BUFFER, sizeof(corners), corners, 0x88E4 /*GL_STATIC_DRAW*/);
        p_EnableVertexAttribArray(0); p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), off(0));
        p_GenBuffers(1, &g.vboSeg);
        p_BindBuffer(KGL_ARRAY_BUFFER, g.vboSeg);
        const GLsizei ss = (GLsizei)sizeof(Seg);
        p_EnableVertexAttribArray(1); p_VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, ss, off(0));
        p_EnableVertexAttribArray(2); p_VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, ss, off(4));
        p_EnableVertexAttribArray(3); p_VertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, ss, off(8));
        p_VertexAttribDivisor(1, 1);
        p_VertexAttribDivisor(2, 1);
        p_VertexAttribDivisor(3, 1);
    }
    p_BindVertexArray(0);
    p_BindBuffer(KGL_ARRAY_BUFFER, (GLuint)prevArr);

    GLint prevActive = KGL_TEXTURE0, prevTex = 0, prevArrTex = 0;
    gfx::glGetIntegerv(KGL_ACTIVE_TEXTURE, &prevActive);
    p_ActiveTexture(KGL_TEXTURE0 + 2);
    gfx::glGetIntegerv(0x8C1D /*GL_TEXTURE_BINDING_2D_ARRAY*/, &prevArrTex);
    std::vector<float> spr;
    ritual::BakeSprites(spr);
    synchro::BakeSprite(spr);
    link::BakeSprite(spr);
    fusion::BakeSprites(spr);
    xyz::BakeSprites(spr);
    gfx::glGenTextures(1, &g.texSpr);
    gfx::glBindTexture(KGL_TEXTURE_2D_ARRAY, g.texSpr);
    gfx::glTexParameteri(KGL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gfx::glTexParameteri(KGL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::glTexParameteri(KGL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, KGL_CLAMP_TO_EDGE);
    gfx::glTexParameteri(KGL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, KGL_CLAMP_TO_EDGE);
    p_TexImage3D(KGL_TEXTURE_2D_ARRAY, 0, KGL_RGBA16F, 64, 64, SPR_LAYERS, 0, GL_RGBA, GL_FLOAT, spr.data());
    gfx::glBindTexture(KGL_TEXTURE_2D_ARRAY, (GLuint)prevArrTex);
    p_ActiveTexture(KGL_TEXTURE0 + 3);
    gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    // Rotate small stop tables to avoid overwriting the previous frame's
    // shader inputs while the GPU is reading them. Keep full float precision.
    for (auto& table : g.gradients) {
        gfx::glGenTextures(1, &table.texture);
        gfx::glBindTexture(GL_TEXTURE_2D, table.texture);
        gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, KGL_CLAMP_TO_EDGE);
        gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, KGL_CLAMP_TO_EDGE);
        table.rows = 64;
        gfx::glTexImage2D(GL_TEXTURE_2D, 0, KGL_RGBA32F, kGradTexels, table.rows, 0, GL_RGBA, GL_FLOAT, nullptr);
    }
    gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
    p_ActiveTexture((GLenum)prevActive);

    g.mSize = p_GetUniformLocation(g.progMain, "uSize");
    GLint previousProgram = 0;
    gfx::glGetIntegerv(0x8B8D /* GL_CURRENT_PROGRAM */, &previousProgram);
    // Units 2 and 3 on every program built from kFsMain, including the dot and
    // filament variants that never sample: left at their default (both 0), a
    // 2D-array and a 2D sampler would share a unit, which a driver may reject
    // at draw time even though neither is read.
    for (GLuint prog : { g.progMain, g.progDot, g.progSeg }) {
        p_UseProgram(prog);
        p_Uniform1i(p_GetUniformLocation(prog, "uSpr"), 2);
        p_Uniform1i(p_GetUniformLocation(prog, "uGrads"), 3);
    }
    p_UseProgram((GLuint)previousProgram);

    g.dSize = p_GetUniformLocation(g.progDot, "uSize");
    g.sSize = p_GetUniformLocation(g.progSeg, "uSize");
    g.cRect = p_GetUniformLocation(g.progComp, "uRect");
    g.cTex = p_GetUniformLocation(g.progComp, "uTex");
    g.cOff = p_GetUniformLocation(g.progComp, "uOff");
    g.cKey = p_GetUniformLocation(g.progComp, "uKey");
    g.cWin = p_GetUniformLocation(g.progComp, "uWin");
    g.cFlipHeight = p_GetUniformLocation(g.progComp, "uFlipHeight");
    g.cEdge = p_GetUniformLocation(g.progComp, "uEdge");
    // The designs' particle tables, made now rather than on a summon's frame.
    fusion::Build(); xyz::Build(); ritual::Build(); synchro::Build(); link::Build();
    engine::DebugLog("[cutin] live cut-ins ready\n");
    return true;
}

void FreeTarget(Target& t) {
    if (t.fbo) p_DeleteFramebuffers(1, &t.fbo);
    if (t.tex) gfx::glDeleteTextures(1, &t.tex);
    t = Target{};
}

// A 16-bit target at least w x h (grown with headroom, so a cut-in growing
// in over its first frames does not reallocate every frame).
bool EnsureTarget(Target& t, int w, int h, int capW, int capH) {
    if (t.tex && t.w >= w && t.h >= h) return true;
    const int nw = std::min(std::max(w, (int)(w * 1.3f)), std::max(w, capW));
    const int nh = std::min(std::max(h, (int)(h * 1.3f)), std::max(h, capH));
    FreeTarget(t);
    GLint prevTex = 0;
    gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    gfx::glGenTextures(1, &t.tex);
    gfx::glBindTexture(GL_TEXTURE_2D, t.tex);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, KGL_CLAMP_TO_EDGE);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, KGL_CLAMP_TO_EDGE);
    gfx::glTexImage2D(GL_TEXTURE_2D, 0, KGL_RGBA16, nw, nh, 0, GL_RGBA, GL_UNSIGNED_SHORT, nullptr);
    gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
    p_GenFramebuffers(1, &t.fbo);
    p_BindFramebuffer(KGL_FRAMEBUFFER, t.fbo);
    p_FramebufferTexture2D(KGL_FRAMEBUFFER, KGL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    const bool ok = p_CheckFramebufferStatus(KGL_FRAMEBUFFER) == KGL_FRAMEBUFFER_COMPLETE;
    t.w = nw; t.h = nh;
    if (!ok) { engine::DebugLog("[cutin] offscreen target %dx%d incomplete\n", nw, nh); FreeTarget(t); }
    return ok;
}

void SetBlend(int bl) {
    if (bl == BL_LIGHTER) gfx::glBlendFunc(GL_ONE, GL_ONE);
    else gfx::glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

// Play the recorded canvas into g.main (iw x ih). The caller saves and puts
// back the framebuffer and viewport. Returns false if nothing could be drawn.
bool Render(const Canvas& c, int iw, int ih, int capW, int capH) {
    if (!EnsureTarget(g.main, iw, ih, capW, capH)) return false;
    gfx::glDisable(GL_SCISSOR_TEST);
    gfx::glDisable(GL_DEPTH_TEST);
    gfx::glDisable(GL_CULL_FACE);
    gfx::glEnable(GL_BLEND);
    p_BlendEquation(KGL_FUNC_ADD);
    gfx::glClearColor(0, 0, 0, 0);

    // Empty streams have no batches. Retain their storage for the next frame.
    auto upload = [](GLuint buffer, const auto& stream) {
        if (stream.empty()) return;
        p_BindBuffer(KGL_ARRAY_BUFFER, buffer);
        p_BufferData(KGL_ARRAY_BUFFER, (KGLsizeiptr)(stream.size() * sizeof(stream[0])),
                     stream.data(), KGL_STREAM_DRAW);
    };
    upload(g.vbo, c.v);
    upload(g.vboDot, c.dots);
    upload(g.vboSeg, c.segs);
    p_ActiveTexture(KGL_TEXTURE0 + 2);
    gfx::glBindTexture(KGL_TEXTURE_2D_ARRAY, g.texSpr);
    p_ActiveTexture(KGL_TEXTURE0 + 3);
    auto& table = g.gradients[g.nextGradient++ % 3];
    gfx::glBindTexture(GL_TEXTURE_2D, table.texture);
    if (c.gradRows > 0) {
        if (c.gradRows > table.rows) {
            table.rows = c.gradRows + c.gradRows / 2;
            gfx::glTexImage2D(GL_TEXTURE_2D, 0, KGL_RGBA32F, kGradTexels, table.rows, 0, GL_RGBA, GL_FLOAT, nullptr);
            table.uploaded.clear();
        }
        // Compare the actual float texels. Keep unchanged rows resident,
        // uploading one contiguous span when a gradient changes.
        constexpr size_t rowFloats = kGradTexels * 4;
        size_t first = 0;
        size_t end = c.grads.size();
        if (table.uploaded.size() == end) {
            auto equalRow = [&](size_t offset) {
                return std::memcmp(table.uploaded.data() + offset, c.grads.data() + offset,
                                   rowFloats * sizeof(float)) == 0;
            };
            while (first < end && equalRow(first)) first += rowFloats;
            while (end > first && equalRow(end - rowFloats)) end -= rowFloats;
        }
        if (first != end) {
            gfx::glTexSubImage2D(GL_TEXTURE_2D, 0, 0, int(first / rowFloats), kGradTexels,
                                 int((end - first) / rowFloats), GL_RGBA, GL_FLOAT, c.grads.data() + first);
            table.uploaded = c.grads;
        }
    }
    p_ActiveTexture(KGL_TEXTURE0);

    // The recorded batches, in order, switching between triangles and dots.
    auto drawBatches = [&](float sw, float sh) {
        int cur = -1, lastBlend = -1;
        for (const auto& b : c.batches) {
            if (b.count <= 0) continue;
            if (b.type != cur) {
                cur = b.type;
                if (cur == 0)      { p_UseProgram(g.progMain); p_Uniform2f(g.mSize, sw, sh); p_BindVertexArray(g.vao); }
                else if (cur == 1) { p_UseProgram(g.progDot);  p_Uniform2f(g.dSize, sw, sh); p_BindVertexArray(g.vaoDot); }
                else               { p_UseProgram(g.progSeg);  p_Uniform2f(g.sSize, sw, sh); p_BindVertexArray(g.vaoSeg); }
            }
            if (lastBlend != b.blend) { SetBlend(b.blend); lastBlend = b.blend; }
            if (b.type == 0) gfx::glDrawArrays(GL_TRIANGLES, b.first, b.count);
            else if (b.type == 2) {
                p_BindBuffer(KGL_ARRAY_BUFFER, g.vboSeg);
                const GLsizei ss = (GLsizei)sizeof(Seg);
                const size_t base = (size_t)b.first * sizeof(Seg);
                p_VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, ss, (const void*)base);
                p_VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, ss, (const void*)(base + 4 * sizeof(float)));
                p_VertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, ss, (const void*)(base + 8 * sizeof(float)));
                p_DrawArraysInstanced(GL_TRIANGLES, 0, 6, b.count);
            } else {
                // Instanced attributes start at the batch's first dot.
                p_BindBuffer(KGL_ARRAY_BUFFER, g.vboDot);
                const GLsizei ds = (GLsizei)sizeof(Dot);
                const size_t base = (size_t)b.first * sizeof(Dot);
                p_VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, ds, (const void*)base);
                p_VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, ds, (const void*)(base + 4 * sizeof(float)));
                p_DrawArraysInstanced(GL_TRIANGLES, 0, 6, b.count);
            }
        }
    };
    p_BindFramebuffer(KGL_FRAMEBUFFER, g.main.fbo);
    gfx::glViewport(0, 0, iw, ih);
    gfx::glClear(GL_COLOR_BUFFER_BIT);
    drawBatches((float)iw, (float)ih);
    p_BindVertexArray(0);
    return true;
}

// Play the canvas on whichever renderer is running.
bool PlayBack(const Canvas& c, int iw, int ih, int capW, int capH) {
#ifdef _WIN32
    if (gfx::Native()) {
        gpu::cutin::Streams st;
        st.verts = c.v.data();     st.vertCount = (int)c.v.size();
        st.dots = c.dots.data();   st.dotCount = (int)c.dots.size();
        st.segs = c.segs.data();   st.segCount = (int)c.segs.size();
        st.batches = reinterpret_cast<const gpu::cutin::Batch*>(c.batches.data());
        st.batchCount = (int)c.batches.size();
        st.grads = c.grads.data(); st.gradRows = c.gradRows;
        return ncut::Render(st, iw, ih, capW, capH);
    }
#endif
    return Render(c, iw, ih, capW, capH);
}

bool Native() {
#ifdef _WIN32
    return gfx::Native();
#else
    return false;
#endif
}

// ── What Draw queued this frame ──────────────────────────────────────────────
struct Job { Kind kind; float t; float x0, y0, x1, y1, dispW, dispH; };
std::vector<Job> g_jobs;
int g_jobs_frame = -1;
int g_rendered_frame = -1;
int g_rendered_kind = 0;

void RenderCallback(const ImDrawList*, const ImDrawCmd* cmd) {
    if (!g.ok) return;
    const size_t idx = (size_t)(intptr_t)cmd->UserCallbackData;
    if (idx >= g_jobs.size()) return;
    const Job& j = g_jobs[idx];
    GLint vp[4] = { 0, 0, 0, 0 };
    if (Native()) {
        // ImGui's Direct3D 11 renderer draws to the whole framebuffer.
        if (const ImDrawData* d = ImGui::GetDrawData()) {
            vp[2] = (GLint)std::lround(d->DisplaySize.x * d->FramebufferScale.x);
            vp[3] = (GLint)std::lround(d->DisplaySize.y * d->FramebufferScale.y);
        }
    } else {
        gfx::glGetIntegerv(GL_VIEWPORT, vp);
    }
    const int fbw = vp[2], fbh = vp[3];
    // Map through the draw data being rendered, not the display size Draw()
    // saw. In the duel the app letterboxes a 16:9 stage inside the window:
    // ImGui lays out in stage coordinates (DisplaySize = the stage), and at the
    // end of the frame the draw data is widened to the whole window with a
    // negative DisplayPos, which is what the viewport here covers.
    const ImDrawData* dd = ImGui::GetDrawData();
    if (!dd || fbw <= 0 || fbh <= 0 || dd->DisplaySize.x <= 0 || dd->DisplaySize.y <= 0 ||
        j.dispW <= 0 || j.dispH <= 0) return;
    const double fsx = fbw / (double)dd->DisplaySize.x, fsy = fbh / (double)dd->DisplaySize.y;
    const double ox = -dd->DisplayPos.x, oy = -dd->DisplayPos.y;      // stage origin, display units
    const double X0 = (j.x0 + ox) * fsx, Y0 = (j.y0 + oy) * fsy, X1 = (j.x1 + ox) * fsx;
    const KindInfo& I = kInfo[(int)j.kind];
    const double s = (X1 - X0) / I.fw;                 // screen px per design px
    if (!(s > 0)) return;
    // The stage in framebuffer pixels (top-left origin): the light ends there,
    // never in the letterbox bars.
    const double sx0 = ox * fsx, sy0 = oy * fsy;
    const double sx1 = sx0 + j.dispW * fsx, sy1 = sy0 + j.dispH * fsy;
    // Everything the effect can reach, not just the sheet's frame, on the stage.
    const int rx0 = std::max(std::max(0, (int)std::floor(sx0)),   (int)std::floor(X0 + I.bx0 * s));
    const int ry0 = std::max(std::max(0, (int)std::floor(sy0)),   (int)std::floor(Y0 + I.by0 * s));
    const int rx1 = std::min(std::min(fbw, (int)std::ceil(sx1)),  (int)std::ceil (X0 + I.bx1 * s));
    const int ry1 = std::min(std::min(fbh, (int)std::ceil(sy1)),  (int)std::ceil (Y0 + I.by1 * s));
    const int iw = rx1 - rx0, ih = ry1 - ry0;
    if (iw <= 0 || ih <= 0) return;

#ifdef _WIN32
    if (Native()) {
        Canvas& c = g_canvas;
        c.Begin(s, X0 - rx0, Y0 - ry0, iw, ih);
        RecordAtGameTime(c, j.kind, j.t);
        if (!PlayBack(c, iw, ih, fbw, fbh)) return;
        g_rendered_frame = ImGui::GetFrameCount();
        g_rendered_kind = (int)j.kind + 1;
        const double sh = sy1 - sy0;
        ncut::Draw({ rx0, ry0, rx1, ry1, fbw, fbh, I.keyed,
                           (float)sx0, (float)(fbh - sy1), (float)(sx1 - sx0), (float)sh,
                           (float)std::max(8.0, 0.045 * sh) });
        return;
    }
#endif
    GLint prevFbo = 0;
    gfx::glGetIntegerv(KGL_FRAMEBUFFER_BINDING, &prevFbo);
    GLfloat cc[4] = { 0, 0, 0, 0 };
    gfx::glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);

    Canvas& c = g_canvas;
    c.Begin(s, X0 - rx0, Y0 - ry0, iw, ih);
    RecordAtGameTime(c, j.kind, j.t);
    const bool drawn = Render(c, iw, ih, fbw, fbh);

    p_BindFramebuffer(KGL_FRAMEBUFFER, (GLuint)prevFbo);
    gfx::glViewport(vp[0], vp[1], vp[2], vp[3]);
    gfx::glClearColor(cc[0], cc[1], cc[2], cc[3]);
    if (drawn) {
        gfx::glDisable(GL_SCISSOR_TEST);
        gfx::glEnable(GL_BLEND);
        p_BlendEquation(KGL_FUNC_ADD);
        gfx::glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        p_UseProgram(g.progComp);
        g_rendered_frame = ImGui::GetFrameCount();
        g_rendered_kind = (int)j.kind + 1;
        const float cx0 = (float)(rx0 / (double)fbw * 2 - 1), cx1 = (float)(rx1 / (double)fbw * 2 - 1);
        const float cy0 = (float)(1 - ry1 / (double)fbh * 2), cy1 = (float)(1 - ry0 / (double)fbh * 2);
        // Only reflect the final composite. All effect targets stay bottom-up.
        const bool topDown = prevFbo == 0 && gfx::TopDownSurface();
        p_Uniform1f(g.cFlipHeight, topDown ? float(fbh) : 0.0f);
        p_Uniform4f(g.cRect, cx0, topDown ? -cy0 : cy0, cx1, topDown ? -cy1 : cy1);
        p_Uniform1i(g.cTex, 0);
        // Target row 0 is the region's bottom edge, at window row fbh - ry1.
        p_Uniform2i(g.cOff, vp[0] + rx0, vp[1] + (fbh - ry1));
        p_Uniform1i(g.cKey, I.keyed ? 1 : 0);
        // The border fade at the stage's edges (the window's, unless the duel
        // is letterboxed), in GL window coordinates (bottom-left origin):
        // ~4.5% of the stage height (62 px at 1375).
        const double sh = sy1 - sy0;
        p_Uniform4f(g.cWin, (float)(vp[0] + sx0), (float)(vp[1] + fbh - sy1), (float)(sx1 - sx0), (float)sh);
        p_Uniform1f(g.cEdge, (float)std::max(8.0, 0.045 * sh));
        p_ActiveTexture(KGL_TEXTURE0);
        gfx::glBindTexture(GL_TEXTURE_2D, g.main.tex);
        p_BindVertexArray(g.vaoEmpty);
        gfx::glDrawArrays(GL_TRIANGLES, 0, 6);
        p_BindVertexArray(0);
    }
    p_ActiveTexture(KGL_TEXTURE0);
}

} // namespace

float Duration(Kind k) {
    const KindInfo& I = kInfo[(int)k];
    return (float)(I.frames / I.fps);
}

bool Warm() {
    if (!g.tried) {
        if (gfx::GetCurrentContext() == nullptr) return true;   // not yet: try at the first Draw
        g.ok = Setup();
    }
    return g.ok;
}

bool Available() { return !g.tried || g.ok; }

int RenderedThisFrame() { return g_rendered_frame == ImGui::GetFrameCount() ? g_rendered_kind : 0; }

void Draw(ImDrawList* dl, Kind k, float t, const ImVec2& p0, const ImVec2& p1) {
    if (!dl || !Warm()) return;
    const int frame = ImGui::GetFrameCount();
    if (frame != g_jobs_frame) { g_jobs.clear(); g_jobs_frame = frame; }
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    g_jobs.push_back({ k, t, p0.x, p0.y, p1.x, p1.y, ds.x, ds.y });
    g.lastUse = SDL_GetTicks64();
    dl->AddCallback(RenderCallback, (void*)(intptr_t)(g_jobs.size() - 1));
    dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

void Idle(bool now) {
    if (!g.ok) return;
#ifdef _WIN32
    if (Native()) {
        if (!ncut::HasTarget()) return;
        if (!now && SDL_GetTicks64() - g.lastUse < 1000) return;
        ncut::FreeTarget();
        return;
    }
#endif
    if (!g.main.tex) return;
    if (!now && SDL_GetTicks64() - g.lastUse < 1000) return;
    FreeTarget(g.main);
}

void Shutdown() {
    if (!g.ok) return;
#ifdef _WIN32
    if (Native()) { ncut::Shutdown(); g = Gpu{}; g.tried = true; return; }
#endif
    if (gfx::GetCurrentContext() == nullptr) { g = Gpu{}; g.tried = true; return; }
    FreeTarget(g.main);
    p_DeleteProgram(g.progMain); p_DeleteProgram(g.progDot);
    p_DeleteProgram(g.progComp); p_DeleteProgram(g.progSeg);
    const GLuint vaos[4] = { g.vao, g.vaoEmpty, g.vaoDot, g.vaoSeg };
    p_DeleteVertexArrays(4, vaos);
    const GLuint vbos[5] = { g.vbo, g.vboCorner, g.vboDot, g.vboSegCorner, g.vboSeg };
    p_DeleteBuffers(5, vbos);
    gfx::glDeleteTextures(1, &g.texSpr);
    for (auto& table : g.gradients) gfx::glDeleteTextures(1, &table.texture);
    g = Gpu{};
    g.tried = true;
}

// ── Dev: offscreen frames for comparing against the pages ────────────────────
static bool g_dev_done = false;

bool DevDumpPending() {
    static const char* s = std::getenv("KAIDAN_DEV_CUTIN");
    return s && *s && !g_dev_done;
}

void DevDumpCallback(const ImDrawList*, const ImDrawCmd*) {
    if (g_dev_done) return;
    g_dev_done = true;
    if (!Warm()) return;
    const std::string spec = std::getenv("KAIDAN_DEV_CUTIN");
    std::vector<std::string> parts;
    { size_t a = 0; for (;;) { size_t b = spec.find(';', a); parts.push_back(spec.substr(a, b - a)); if (b == std::string::npos) break; a = b + 1; } }
    if (parts.size() < 4) return;
    Kind k = Kind::Fusion;
    if (parts[0] == "ritual") k = Kind::Ritual; else if (parts[0] == "xyz") k = Kind::Xyz;
    else if (parts[0] == "synchro") k = Kind::Synchro; else if (parts[0] == "link") k = Kind::Link;
    const KindInfo& I = kInfo[(int)k];
    const double scale = std::atof(parts[2].c_str());
    // A fifth field "full" renders everything the effect reaches (as in the
    // game), not only the sheet's frame (as the reference pages draw it).
    const bool full = parts.size() > 4 && parts[4] == "full";
    const double bx0 = full ? I.bx0 : 0, by0 = full ? I.by0 : 0;
    const double bx1 = full ? I.bx1 : I.fw, by1 = full ? I.by1 : I.fh;
    const int iw = (int)std::lround((bx1 - bx0) * scale), ih = (int)std::lround((by1 - by0) * scale);
    // The Ritual's camera: the 3D mat's (as its page draws by default), or the
    // flat view's with KAIDAN_DEV_VIEW=flat (the page's ?view=flat).
    const char* dv = std::getenv("KAIDAN_DEV_VIEW");
    const bool flat = dv && std::strcmp(dv, "flat") == 0;
    GLint prevFbo = 0, vp[4] = { 0, 0, 0, 0 };
#ifdef _WIN32
    if (Native()) ncut::Standalone(true);
#endif
    if (!Native()) {
        gfx::glGetIntegerv(KGL_FRAMEBUFFER_BINDING, &prevFbo);
        gfx::glGetIntegerv(GL_VIEWPORT, vp);
    }
    size_t a = 0;
    const std::string& list = parts[1];
    for (;;) {
        const size_t b = list.find(',', a);
        const std::string ps = list.substr(a, b - a);
        const double param = std::atof(ps.c_str());
        Canvas& c = g_canvas;
        // Timed: the recording (CPU) over a few runs, then the GPU playback.
        const Uint64 f0 = SDL_GetPerformanceCounter();
        const int reps = 8;
        for (int r = 0; r < reps; ++r) {
            c.Begin(scale, -bx0 * scale, -by0 * scale, iw, ih);
            switch (k) {
            case Kind::Fusion: fusion::Draw(c, param); break;
            case Kind::Xyz:    xyz::Draw(c, param); break;
            case Kind::Ritual: ritual::Draw(c, param, flat); break;
            case Kind::Synchro: synchro::Draw(c, param); break;
            case Kind::Link:    link::Draw(c, param); break;
            }
        }
        const Uint64 f1 = SDL_GetPerformanceCounter();
        gfx::glFinish();
        const Uint64 f2 = SDL_GetPerformanceCounter();
        const bool rendered = PlayBack(c, iw, ih, iw, ih);
        gfx::glFinish();
        const Uint64 f3 = SDL_GetPerformanceCounter();
        const double pf = (double)SDL_GetPerformanceFrequency() / 1000.0;
        engine::DebugLog("[cutin] dev time %s %s: record %.3f ms, render+finish %.3f ms | %d batches %d verts %d dots %d segs %d grads\n",
                         parts[0].c_str(), ps.c_str(), (f1 - f0) / pf / reps, (f3 - f2) / pf, (int)c.batches.size(),
                         (int)c.v.size(), (int)c.dots.size(), (int)c.segs.size(), c.gradRows);
        if (rendered) {
            // 16-bit rows, bottom row first on OpenGL and top row first natively.
            std::vector<uint16_t> px((size_t)iw * ih * 4);
            bool topFirst = false;
#ifdef _WIN32
            if (Native()) topFirst = ncut::ReadBack(iw, ih, px);
#endif
            if (!topFirst) {
                gfx::glPixelStorei(GL_PACK_ALIGNMENT, 1);
                gfx::glReadPixels(0, 0, iw, ih, GL_RGBA, GL_UNSIGNED_SHORT, px.data());
            }
            std::vector<uint8_t> out((size_t)iw * ih * 4);
            for (int y = 0; y < ih; ++y) {
                const size_t src = (size_t)(topFirst ? y : ih - 1 - y) * iw * 4;
                for (int xx = 0; xx < iw * 4; ++xx)
                    out[(size_t)y * iw * 4 + xx] = (uint8_t)((px[src + xx] * 255u + 32767u) / 65535u);
            }
            const std::string path = parts[3] + ps + ".rgba";
            if (FILE* f = std::fopen(path.c_str(), "wb")) {
                const int32_t wh[2] = { iw, ih };
                std::fwrite(wh, sizeof(wh), 1, f);
                std::fwrite(out.data(), 1, out.size(), f);
                std::fclose(f);
            }
            engine::DebugLog("[cutin] dev frame %s %s -> %s (%d vertices)\n", parts[0].c_str(), ps.c_str(), path.c_str(), (int)c.v.size());
        }
        if (b == std::string::npos) break;
        a = b + 1;
    }
#ifdef _WIN32
    if (Native()) { ncut::Standalone(false); ncut::FreeTarget(); return; }
#endif
    p_BindFramebuffer(KGL_FRAMEBUFFER, (GLuint)prevFbo);
    gfx::glViewport(vp[0], vp[1], vp[2], vp[3]);
    FreeTarget(g.main);
}

} // namespace kaidan::cutin_fx
