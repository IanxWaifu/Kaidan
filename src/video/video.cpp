// ─────────────────────────────────────────────────────────────────────────────
// video.cpp  —  Looping WebM video player (see video.hpp)
//
// When KAIDAN_HAVE_FFMPEG is defined, this decodes VP8/VP9 via FFmpeg, converts
// each frame to RGB with swscale (downscaled to at most 720p), and uploads it
// into a single OpenGL texture
// that the UI draws as a background. Without the macro, every method no-ops so
// the build still succeeds and callers fall back to a static background.
// ─────────────────────────────────────────────────────────────────────────────

#include "video/video.hpp"
#include "ui/textures.hpp"   // DeferDeleteTexture — see Teardown

#include <SDL.h>
#include <cctype>
#include <cstring>

// Same forward declaration textures.cpp uses. SDL_LogWarn does not reach the
// engine log file, and the one thing this file cannot currently answer is a
// question about the log.
namespace kaidan { namespace engine { void DebugLog(const char* fmt, ...); } }
#include <filesystem>
#include <system_error>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace fs = std::filesystem;

namespace kaidan::video {

// ── Pipeline cost counters (always compiled) ─────────────────────────────────
//
// See the Stats doc comment in video.hpp for what these are for and what each
// reading would mean. Defined here rather than inside the FFmpeg block so a
// no-FFmpeg build still links — it simply never writes to them and TakeStats()
// reports zeros. The upload fields are written on the main thread inside
// VideoPlayer::Update; the decode fields (dec_ms, dec_worst, frames) are
// written by each player's decode worker, so those writes and TakeStats() hold
// g_vstats_mtx.
static Stats      g_vstats;
// Never destroyed, on purpose. The players live in screen objects that are
// statics of OTHER files, so their destructors (which join the decode
// workers) can run after this file's statics are gone; a worker finishing its
// last frame must not lock a mutex that no longer exists.
static std::mutex& g_vstats_mtx = *new std::mutex;

// Milliseconds elapsed since `t0`, using SDL's high-resolution counter (the same
// clock app.cpp's frame timing uses, so the numbers are directly comparable).
static inline double MsSince(Uint64 t0) {
    const Uint64 f = SDL_GetPerformanceFrequency();
    if (!f) return 0.0;
    return (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)f;
}

// Fold one sample into a total + worst pair.
static inline void Accum(double ms, double& total, double& worst) {
    total += ms;
    if (ms > worst) worst = ms;
}

Stats TakeStats() {
    std::lock_guard<std::mutex> lk(g_vstats_mtx);
    Stats out = g_vstats;
    g_vstats = Stats{};
    return out;
}

} // namespace kaidan::video


#ifdef KAIDAN_HAVE_FFMPEG
// ═════════════════════════════════════════════════════════════════════════════
//  Full FFmpeg-backed implementation
// ═════════════════════════════════════════════════════════════════════════════
#include <SDL_opengl.h>
#include "graphics.hpp"
#include "native_gpu.hpp"
#ifdef _WIN32
#include "../native/video_d3d11.hpp"
#include "../native/video_vulkan.hpp"
#endif
#include <GL/gl.h>
#include <vector>
#include <cstdint>
#include <cmath>            // std::sqrt — destination size cap in Setup()

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
}

namespace kaidan::video {

// ═════════════════════════════════════════════════════════════════════════════
//  GPU YUV path — hand-resolved GL entry points
// ═════════════════════════════════════════════════════════════════════════════
//
// WHY THIS EXISTS, measured rather than assumed (Round 116):
//
// The old pipeline decoded to YUV, had swscale convert to RGB24 on the CPU, and
// pushed the result at 3 bytes/pixel. Instrumenting each stage separately gave,
// at 60fps with the shipped 720p clip: dec 14.6 ms/s, cvt 6.7 ms/s, up 14.2 ms/s
// (0.477 ms per glTexSubImage2D of 2.76 MB) and gpu avg 2.21 ms/frame. With a
// 1080p source the SAME 2.76 MB texture cost 0.527 ms to upload but swscale's
// resize blew up to 111 ms/s — 20% of a core spent throwing pixels away.
//
// The decoder already hands us exactly what the GPU wants: three separate 8-bit
// planes. yuv420p is 1.5 bytes/pixel, HALF of RGB24, and the colour conversion
// is three multiply-adds that a fragment shader does for free. So the planes go
// up untouched, a tiny offscreen pass converts them into the RGB texture the
// rest of the app already draws, and swscale disappears from the frame entirely.
//
// The conversion is done into an FBO rather than in an ImGui draw callback on
// purpose. A callback would have to match ImGui's vertex attribute locations and
// restore its render state exactly, so a mistake there breaks the whole UI's
// rendering; an offscreen pass owns its own program, VAO and buffer, touches
// nothing ImGui knows about, and leaves Texture() returning an ordinary RGB
// texture so no call site changes at all. The extra pass is VRAM-to-VRAM and
// costs far less than the PCIe transfer it removes.
//
// Same constraint as the Round 113 GPU timers: this codebase has no general GL
// loader (app.cpp/video.cpp see only OpenGL 1.1's static exports on Windows, and
// ImGui's private loader deliberately carries only the symbols ImGui itself
// calls — it has the shader entry points but no framebuffer ones). So these are
// resolved by hand through SDL_GL_GetProcAddress, exactly as that round did. If
// ANY of them fails to resolve, or the shader fails to compile, or the source is
// not 8-bit planar YUV, g_gl_ok stays false and every frame falls back to the
// original swscale path below — the background keeps working, just at the old
// cost.
#ifndef APIENTRY
#define APIENTRY
#endif

typedef char        KGLchar;
typedef ptrdiff_t   KGLsizeiptr;
typedef ptrdiff_t   KGLintptr;
// GLsync is an opaque POINTER in the GL headers, so a void* is layout- and
// ABI-identical; declaring it this way keeps the file free of a GL 3.2 header.
typedef void*              KGLsync;
typedef unsigned long long KGLuint64;

// Constants that live past OpenGL 1.1 and so are absent from Windows' gl.h.
// Prefixed to avoid colliding with anything a future header pulls in.
enum : GLenum {
    KGL_FRAGMENT_SHADER      = 0x8B30, KGL_VERTEX_SHADER       = 0x8B31,
    KGL_COMPILE_STATUS       = 0x8B81, KGL_LINK_STATUS         = 0x8B82,
    KGL_INFO_LOG_LENGTH      = 0x8B84, KGL_ARRAY_BUFFER        = 0x8892,
    KGL_STATIC_DRAW          = 0x88E4, KGL_FRAMEBUFFER         = 0x8D40,
    KGL_COLOR_ATTACHMENT0    = 0x8CE0, KGL_FRAMEBUFFER_COMPLETE= 0x8CD5,
    KGL_FRAMEBUFFER_BINDING  = 0x8CA6, KGL_TEXTURE0            = 0x84C0,
    KGL_R8                   = 0x8229, KGL_RED                 = 0x1903,
    KGL_VERTEX_ARRAY_BINDING = 0x85B5, KGL_CURRENT_PROGRAM     = 0x8B8D,
    KGL_ACTIVE_TEXTURE       = 0x84E0, KGL_ARRAY_BUFFER_BINDING= 0x8894,
    KGL_UNPACK_ROW_LENGTH    = 0x0CF2,
    // Pixel-buffer streaming (see UploadYuv). The MAP_* values are bits of a
    // GLbitfield rather than enumerants, but they share this block because they
    // are absent from Windows' gl.h for exactly the same reason as the rest.
    KGL_PIXEL_UNPACK_BUFFER          = 0x88EC,
    KGL_PIXEL_UNPACK_BUFFER_BINDING  = 0x88EF,
    KGL_STREAM_DRAW                  = 0x88E0,
    KGL_MAP_WRITE_BIT                = 0x0002,
    KGL_MAP_INVALIDATE_RANGE_BIT     = 0x0004,
    KGL_MAP_UNSYNCHRONIZED_BIT       = 0x0020,
    // Fence sync (GL 3.2), used to ask whether a ring slot is still being read.
    KGL_SYNC_GPU_COMMANDS_COMPLETE   = 0x9117,
    KGL_SYNC_FLUSH_COMMANDS_BIT      = 0x00000001,
    KGL_ALREADY_SIGNALED             = 0x911A,
    KGL_TIMEOUT_EXPIRED              = 0x911B,
    KGL_CONDITION_SATISFIED          = 0x911C,
    KGL_WAIT_FAILED                  = 0x911D,
};

typedef GLuint (APIENTRY* PFN_glCreateShader)(GLenum);
typedef void   (APIENTRY* PFN_glShaderSource)(GLuint, GLsizei, const KGLchar* const*, const GLint*);
typedef void   (APIENTRY* PFN_glCompileShader)(GLuint);
typedef void   (APIENTRY* PFN_glGetShaderiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY* PFN_glGetShaderInfoLog)(GLuint, GLsizei, GLsizei*, KGLchar*);
typedef void   (APIENTRY* PFN_glDeleteShader)(GLuint);
typedef GLuint (APIENTRY* PFN_glCreateProgram)(void);
typedef void   (APIENTRY* PFN_glAttachShader)(GLuint, GLuint);
typedef void   (APIENTRY* PFN_glLinkProgram)(GLuint);
typedef void   (APIENTRY* PFN_glGetProgramiv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY* PFN_glGetProgramInfoLog)(GLuint, GLsizei, GLsizei*, KGLchar*);
typedef void   (APIENTRY* PFN_glDeleteProgram)(GLuint);
typedef void   (APIENTRY* PFN_glUseProgram)(GLuint);
typedef GLint  (APIENTRY* PFN_glGetUniformLocation)(GLuint, const KGLchar*);
typedef void   (APIENTRY* PFN_glUniform1i)(GLint, GLint);
typedef void   (APIENTRY* PFN_glUniform3fv)(GLint, GLsizei, const GLfloat*);
typedef void   (APIENTRY* PFN_glUniformMatrix3fv)(GLint, GLsizei, GLboolean, const GLfloat*);
typedef void   (APIENTRY* PFN_glGenVertexArrays)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_glBindVertexArray)(GLuint);
typedef void   (APIENTRY* PFN_glDeleteVertexArrays)(GLsizei, const GLuint*);
typedef void   (APIENTRY* PFN_glGenBuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_glBindBuffer)(GLenum, GLuint);
typedef void   (APIENTRY* PFN_glBufferData)(GLenum, KGLsizeiptr, const void*, GLenum);
typedef void   (APIENTRY* PFN_glDeleteBuffers)(GLsizei, const GLuint*);
typedef void   (APIENTRY* PFN_glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
typedef void   (APIENTRY* PFN_glEnableVertexAttribArray)(GLuint);
typedef void   (APIENTRY* PFN_glGenFramebuffers)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_glBindFramebuffer)(GLenum, GLuint);
typedef void   (APIENTRY* PFN_glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef void   (APIENTRY* PFN_glDeleteFramebuffers)(GLsizei, const GLuint*);
typedef GLenum (APIENTRY* PFN_glCheckFramebufferStatus)(GLenum);
typedef void   (APIENTRY* PFN_glActiveTexture)(GLenum);
typedef void*  (APIENTRY* PFN_glMapBufferRange)(GLenum, KGLintptr, KGLsizeiptr, GLbitfield);
typedef GLboolean (APIENTRY* PFN_glUnmapBuffer)(GLenum);
typedef KGLsync (APIENTRY* PFN_glFenceSync)(GLenum, GLbitfield);
typedef GLenum  (APIENTRY* PFN_glClientWaitSync)(KGLsync, GLbitfield, KGLuint64);
typedef void    (APIENTRY* PFN_glDeleteSync)(KGLsync);

static PFN_glCreateShader            p_CreateShader            = nullptr;
static PFN_glShaderSource            p_ShaderSource            = nullptr;
static PFN_glCompileShader           p_CompileShader           = nullptr;
static PFN_glGetShaderiv             p_GetShaderiv             = nullptr;
static PFN_glGetShaderInfoLog        p_GetShaderInfoLog        = nullptr;
static PFN_glDeleteShader            p_DeleteShader            = nullptr;
static PFN_glCreateProgram           p_CreateProgram           = nullptr;
static PFN_glAttachShader            p_AttachShader            = nullptr;
static PFN_glLinkProgram             p_LinkProgram             = nullptr;
static PFN_glGetProgramiv            p_GetProgramiv            = nullptr;
static PFN_glGetProgramInfoLog       p_GetProgramInfoLog       = nullptr;
static PFN_glDeleteProgram           p_DeleteProgram           = nullptr;
static PFN_glUseProgram              p_UseProgram              = nullptr;
static PFN_glGetUniformLocation      p_GetUniformLocation      = nullptr;
static PFN_glUniform1i               p_Uniform1i               = nullptr;
static PFN_glUniform3fv              p_Uniform3fv              = nullptr;
static PFN_glUniformMatrix3fv        p_UniformMatrix3fv        = nullptr;
static PFN_glGenVertexArrays         p_GenVertexArrays         = nullptr;
static PFN_glBindVertexArray         p_BindVertexArray         = nullptr;
static PFN_glDeleteVertexArrays      p_DeleteVertexArrays      = nullptr;
static PFN_glGenBuffers              p_GenBuffers              = nullptr;
static PFN_glBindBuffer              p_BindBuffer              = nullptr;
static PFN_glBufferData              p_BufferData              = nullptr;
static PFN_glDeleteBuffers           p_DeleteBuffers           = nullptr;
static PFN_glVertexAttribPointer     p_VertexAttribPointer     = nullptr;
static PFN_glEnableVertexAttribArray p_EnableVertexAttribArray = nullptr;
static PFN_glGenFramebuffers         p_GenFramebuffers         = nullptr;
static PFN_glBindFramebuffer         p_BindFramebuffer         = nullptr;
static PFN_glFramebufferTexture2D    p_FramebufferTexture2D    = nullptr;
static PFN_glDeleteFramebuffers      p_DeleteFramebuffers      = nullptr;
static PFN_glCheckFramebufferStatus  p_CheckFramebufferStatus  = nullptr;
static PFN_glActiveTexture           p_ActiveTexture           = nullptr;
// Optional, and deliberately NOT part of g_gl_ok below: a driver missing these
// still gets the whole YUV path, just with direct uploads instead of the PBO
// ring. Both are core since OpenGL 3.0, so in practice they are always here.
static PFN_glMapBufferRange          p_MapBufferRange          = nullptr;
static PFN_glUnmapBuffer             p_UnmapBuffer             = nullptr;
// Also optional, and for a sharper reason than the two above: without fences the
// ring cannot tell whether the slot it is about to map is still being read, and
// mapping one that is turns a 0.3ms upload into a 19ms one (see UploadYuv).
// Absent, the ring simply stays at its starting depth and behaves as before.
static PFN_glFenceSync               p_FenceSync               = nullptr;
static PFN_glClientWaitSync          p_ClientWaitSync          = nullptr;
static PFN_glDeleteSync              p_DeleteSync              = nullptr;

static bool g_gl_tried = false;   // resolve attempted (once per process)
static bool g_gl_ok    = false;   // every entry point above is non-null

static bool GlLoad() {
    if (g_gl_tried) return g_gl_ok;
    g_gl_tried = true;
    bool ok = true;
    auto get = [&](const char* n) -> void* {
        void* f = gfx::GetProcAddress(n);
        if (!f) ok = false;
        return f;
    };
    p_CreateShader            = (PFN_glCreateShader)           get("glCreateShader");
    p_ShaderSource            = (PFN_glShaderSource)           get("glShaderSource");
    p_CompileShader           = (PFN_glCompileShader)          get("glCompileShader");
    p_GetShaderiv             = (PFN_glGetShaderiv)            get("glGetShaderiv");
    p_GetShaderInfoLog        = (PFN_glGetShaderInfoLog)       get("glGetShaderInfoLog");
    p_DeleteShader            = (PFN_glDeleteShader)           get("glDeleteShader");
    p_CreateProgram           = (PFN_glCreateProgram)          get("glCreateProgram");
    p_AttachShader            = (PFN_glAttachShader)           get("glAttachShader");
    p_LinkProgram             = (PFN_glLinkProgram)            get("glLinkProgram");
    p_GetProgramiv            = (PFN_glGetProgramiv)           get("glGetProgramiv");
    p_GetProgramInfoLog       = (PFN_glGetProgramInfoLog)      get("glGetProgramInfoLog");
    p_DeleteProgram           = (PFN_glDeleteProgram)          get("glDeleteProgram");
    p_UseProgram              = (PFN_glUseProgram)             get("glUseProgram");
    p_GetUniformLocation      = (PFN_glGetUniformLocation)     get("glGetUniformLocation");
    p_Uniform1i               = (PFN_glUniform1i)              get("glUniform1i");
    p_Uniform3fv              = (PFN_glUniform3fv)             get("glUniform3fv");
    p_UniformMatrix3fv        = (PFN_glUniformMatrix3fv)       get("glUniformMatrix3fv");
    p_GenVertexArrays         = (PFN_glGenVertexArrays)        get("glGenVertexArrays");
    p_BindVertexArray         = (PFN_glBindVertexArray)        get("glBindVertexArray");
    p_DeleteVertexArrays      = (PFN_glDeleteVertexArrays)     get("glDeleteVertexArrays");
    p_GenBuffers              = (PFN_glGenBuffers)             get("glGenBuffers");
    p_BindBuffer              = (PFN_glBindBuffer)             get("glBindBuffer");
    p_BufferData              = (PFN_glBufferData)             get("glBufferData");
    p_DeleteBuffers           = (PFN_glDeleteBuffers)          get("glDeleteBuffers");
    p_VertexAttribPointer     = (PFN_glVertexAttribPointer)    get("glVertexAttribPointer");
    p_EnableVertexAttribArray = (PFN_glEnableVertexAttribArray)get("glEnableVertexAttribArray");
    p_GenFramebuffers         = (PFN_glGenFramebuffers)        get("glGenFramebuffers");
    p_BindFramebuffer         = (PFN_glBindFramebuffer)        get("glBindFramebuffer");
    p_FramebufferTexture2D    = (PFN_glFramebufferTexture2D)   get("glFramebufferTexture2D");
    p_DeleteFramebuffers      = (PFN_glDeleteFramebuffers)     get("glDeleteFramebuffers");
    p_CheckFramebufferStatus  = (PFN_glCheckFramebufferStatus) get("glCheckFramebufferStatus");
    p_ActiveTexture           = (PFN_glActiveTexture)          get("glActiveTexture");
    // Resolved past `get` on purpose — see their declarations. A null here must
    // not fail the load, only turn the PBO ring off.
    p_MapBufferRange = (PFN_glMapBufferRange)gfx::GetProcAddress("glMapBufferRange");
    p_UnmapBuffer    = (PFN_glUnmapBuffer)   gfx::GetProcAddress("glUnmapBuffer");
    p_FenceSync      = (PFN_glFenceSync)     gfx::GetProcAddress("glFenceSync");
    p_ClientWaitSync = (PFN_glClientWaitSync)gfx::GetProcAddress("glClientWaitSync");
    p_DeleteSync     = (PFN_glDeleteSync)    gfx::GetProcAddress("glDeleteSync");
    g_gl_ok = ok;
    return g_gl_ok;
}

// Full-screen pass. gl_Position.y = -1 is the framebuffer's FIRST row, and vUV.y
// there is 0 — the plane textures' first row, which is the top of the picture.
// So the target ends up in the same row order swscale produced, and the draw site
// keeps its default UVs.
static const char* kVS =
    "#version 330 core\n"
    "layout(location=0) in vec2 aPos;\n"
    "out vec2 vUV;\n"
    "void main(){ vUV = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }\n";

// uYuvMat/uYuvOff carry the colour conversion so ONE shader covers BT.601 and
// BT.709 at limited or full range — picking the wrong one is a subtle,
// hard-to-notice colour shift, so it is read from the stream rather than assumed.
static const char* kFS =
    "#version 330 core\n"
    "in vec2 vUV;\n"
    "out vec4 FragColor;\n"
    "uniform sampler2D uY;\n"
    "uniform sampler2D uU;\n"
    "uniform sampler2D uV;\n"
    "uniform vec3 uYuvOff;\n"
    "uniform mat3 uYuvMat;\n"
    "void main(){\n"
    "    vec3 yuv = vec3(texture(uY, vUV).r, texture(uU, vUV).r, texture(uV, vUV).r);\n"
    "    vec3 rgb = uYuvMat * (yuv - uYuvOff);\n"
    "    FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);\n"
    "}\n";

// Column-major 3x3 for glUniformMatrix3fv(transpose=GL_FALSE): column 0 scales Y
// into R,G,B, column 1 is the U contribution, column 2 the V contribution.
static void YuvCoefficients(int colorspace, int range, float off[3], float mat[9]) {
    const bool full = (range == AVCOL_RANGE_JPEG);
    // BT.601 for SD-era colour primaries, BT.709 otherwise (which is what every
    // 720p/1080p clip in this project is).
    const bool bt601 = (colorspace == AVCOL_SPC_BT470BG ||
                        colorspace == AVCOL_SPC_SMPTE170M);
    off[0] = full ? 0.0f : 16.0f / 255.0f;
    off[1] = 0.5f;
    off[2] = 0.5f;
    const float ys = full ? 1.0f : 255.0f / 219.0f;
    const float cs = full ? 1.0f : 255.0f / 224.0f;
    float ur, ug, ub, vr, vg, vb;
    if (bt601) { vr = 1.402f;  ug = -0.344136f; vg = -0.714136f; ub = 1.772f;  }
    else       { vr = 1.5748f; ug = -0.187324f; vg = -0.468124f; ub = 1.8556f; }
    ur = 0.0f; vb = 0.0f;
    mat[0] = ys; mat[1] = ys; mat[2] = ys;                  // column 0: Y
    mat[3] = ur * cs; mat[4] = ug * cs; mat[5] = ub * cs;   // column 1: U (Cb)
    mat[6] = vr * cs; mat[7] = vg * cs; mat[8] = vb * cs;   // column 2: V (Cr)
}

struct VideoPlayer::Impl {
    AVFormatContext* fmt   = nullptr;
    AVCodecContext*  cctx  = nullptr;
    SwsContext*      sws   = nullptr;
    AVFrame*         frame = nullptr;
    AVPacket*        pkt   = nullptr;
    int              vidx  = -1;

    // Two sizes, deliberately. sw/sh are the CLIP's native dimensions — what the
    // decoder produces and what sws_scale must be told to read. w/h are the
    // TEXTURE's dimensions, which are capped well below that (see kMaxDstPixels).
    // Conflating the two is how this used to send eight megabytes to the GPU
    // thirty times a second for a decorative backdrop.
    int     sw = 0, sh = 0;        // source (decoder) size
    int     w  = 0, h  = 0;        // destination / texture size
    GLuint  tex = 0;
    std::vector<uint8_t> rgb;      // w*h*3 conversion target (+ SIMD slack)

    float   frame_interval = 1.0f / 30.0f;  // seconds per frame (from stream fps)
    float   clock   = 0.0f;        // real-time accumulator vs. frame_interval
    bool    have_first = false;    // a frame has been uploaded at least once
    bool    eof_drained = false;   // sent the null flush packet already

    // ── GPU YUV path ─────────────────────────────────────────────────────────
    // Live only when yuv_ok. Everything here is torn down with the clip, and any
    // failure at setup leaves yuv_ok false so Upload() takes the swscale branch.
    bool    yuv_ok = false;
    GLuint  tex_y = 0, tex_u = 0, tex_v = 0;   // the decoder's three planes
    GLuint  fbo = 0, fbo_alt = 0, vao = 0, vbo = 0, prog = 0;
    GLint   loc_y = -1, loc_u = -1, loc_v = -1, loc_off = -1, loc_mat = -1;
    int     cw = 0, ch = 0;                    // chroma plane size (w/2, h/2)
    bool    yuv_coef_set = false;   // colour matrix latched from a real frame
    int     ctx_colorspace = 0, ctx_color_range = 0;   // cctx's, copied at Setup
    // Second conversion target, alternated with `tex` — see UploadYuv's swap.
    GLuint  tex_alt = 0;
    bool    target_valid = false;   // `tex` holds a converted frame, not
                                    // undefined VRAM (see Texture())
    float   yuv_off[3] = {0, 0, 0};
    float   yuv_mat[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
#ifdef _WIN32
    // Native Direct3D 11 (gfx::Native()): the planes and the conversion pass
    // live in native/video_d3d11, and `tex` is that pass's target.
    gpu::video::Yuv* nyuv = nullptr;
    gpu::video_vk::Yuv* vyuv = nullptr;   // the same on native Vulkan
#endif

    // Pixel-buffer streaming ring, three slots of three plane buffers. Optional
    // on top of the YUV path: pbo_ok false just means UploadYuv uploads from the
    // decoder's memory directly, as it did before. Three slots because the GPU
    // is allowed to be a couple of frames behind — by the time slot N comes
    // round again, the copy that read it has long since retired, so the map can
    // be unsynchronised and never waits.
    // The ring GROWS on evidence rather than being sized by guesswork.
    //
    // Three slots is right whenever the driver is a frame or two ahead, which is
    // the normal case and measures at 0.31ms per upload. It is NOT enough when
    // the presentation queue gets deeper — changing the fps cap does exactly
    // that, because a 30fps cap on a 144Hz screen is swap interval 5, and the
    // driver then holds several frames. Aimer's log caught it precisely: a steady
    // 0.35ms/upload, then 4.74ms the second the interval went to 5, then
    // 19.11ms — 35x baseline, 554ms of a single second — while it drained, then
    // back to 0.31ms. Mapping a slot the GPU has not finished reading is where
    // all of that went.
    //
    // So each slot carries a fence, the fence is asked (never waited on) before
    // the slot is reused, and a slot still in flight makes the ring take on one
    // more. Storage is allocated per slot on first use, so a session that never
    // leaves interval 1 never pays for slots 4-6; at 1080p each costs ~3.1MB.
    static constexpr int kPboRingMax  = 6;
    static constexpr int kPboRingInit = 3;
    bool        pbo_ok = false;
    bool        fence_ok = false;
    GLuint      pbo[kPboRingMax][3] = {};
    KGLsizeiptr pbo_cap[kPboRingMax][3] = {};   // bytes currently allocated
    KGLsync     pbo_fence[kPboRingMax] = {};    // set after that slot's uploads
    int         pbo_ring = kPboRingInit;        // slots in rotation right now
    int         pbo_slot = 0;

    // ── Decode worker ────────────────────────────────────────────────────────
    // Demux + decode used to run inside Update, on the thread that draws the
    // game: ~75 ms of every second of the main menu (2-3 ms a frame, 30 times a
    // second), landing on whichever frames the clip's cadence happened to hit.
    // Once the first frame is up, a worker decodes up to kAhead frames in front
    // and Tick only takes the next one and uploads it — the GL work stays on
    // the main thread, where the context lives. Pacing, the one-upload-per-Tick
    // rule and the loop-boundary hold are exactly as before (see Tick).
    static constexpr size_t kAhead = 1;   // each 1080p 4:2:0 frame is ~3 MB
    std::thread             dec_thread;
    std::mutex              dec_mtx;
    std::condition_variable dec_cv;
    std::deque<AVFrame*>    ready;        // oldest first; nullptr = the clip looped here
    bool                    dec_stop = false;
    AVFrame*                dframe = nullptr;   // the worker's own decode target

    ~Impl() { Teardown(); }

    void StopWorker() {
        if (dec_thread.joinable()) {
            { std::lock_guard<std::mutex> lk(dec_mtx); dec_stop = true; }
            dec_cv.notify_all();
            dec_thread.join();
        }
        for (AVFrame*& f : ready) if (f) av_frame_free(&f);
        ready.clear();
        if (dframe) av_frame_free(&dframe);
        dec_stop = false;
    }

    void Teardown() {
        // The worker first: it is the only other user of the decoder, the
        // demuxer and the packet below.
        StopWorker();
        // The texture goes on the shared deferred-delete queue rather than being
        // freed here. Close() is called from a screen's OnExit, which App::GoTo
        // runs SYNCHRONOUSLY from inside that screen's Render — the frame has
        // already recorded a full-window AddImage of this very texture, and a
        // glGenTextures later in the same frame could otherwise be handed the
        // name back and have something else appear across the whole screen for
        // a frame. textures::BeginFrame drains the queue between frames.
        if (tex)  { textures::DeferDeleteTexture(tex); tex = 0; }
        if (sws)  { sws_freeContext(sws); sws = nullptr; }
        if (frame){ av_frame_free(&frame); }
        if (pkt)  { av_packet_free(&pkt); }
        if (cctx) { avcodec_free_context(&cctx); }
        if (fmt)  { avformat_close_input(&fmt); }
        TeardownYuv();
        vidx = -1; sw = sh = 0; w = h = 0; have_first = false; eof_drained = false;
        target_valid = false;
        rgb.clear();
    }

    // Plane textures go on the same deferred-delete queue as `tex` and for the
    // same reason (see Teardown): Close() can run synchronously from inside a
    // screen's Render, after this frame's draw list already references them.
    // The FBO/VAO/VBO/program are NOT texture names, so nothing can hand them
    // back to an AddImage — they are safe to delete immediately.
    void TeardownYuv() {
#ifdef _WIN32
        if (nyuv) { gpu::video::Destroy(nyuv); nyuv = nullptr; }
        if (vyuv) { gpu::video_vk::Destroy(vyuv); vyuv = nullptr; }
#endif
        if (tex_alt) { textures::DeferDeleteTexture(tex_alt); tex_alt = 0; }
        if (tex_y) { textures::DeferDeleteTexture(tex_y); tex_y = 0; }
        if (tex_u) { textures::DeferDeleteTexture(tex_u); tex_u = 0; }
        if (tex_v) { textures::DeferDeleteTexture(tex_v); tex_v = 0; }
        // No GL context, no GL calls. The menu's and the duel's players are
        // statics, so on quit their destructors run during static destruction —
        // after App has deleted the context and called SDL_Quit. Calling GL
        // through these resolved pointers then is undefined behaviour (a crash
        // on exit on some drivers). The context took these objects with it, so
        // forgetting the names is the whole of the cleanup. SDL answers NULL
        // here, safely, even after SDL_Quit.
        const bool gl_live = gfx::GetCurrentContext() != nullptr;
        if (!gl_live) {
            for (int sl = 0; sl < kPboRingMax; ++sl) {
                pbo_fence[sl] = nullptr;
                for (int i = 0; i < 3; ++i) { pbo[sl][i] = 0; pbo_cap[sl][i] = 0; }
            }
            fbo_alt = fbo = vbo = vao = 0; prog = 0;
        }
        for (int sl = 0; sl < kPboRingMax; ++sl) {
            if (pbo_fence[sl] && p_DeleteSync) p_DeleteSync(pbo_fence[sl]);
            pbo_fence[sl] = nullptr;
            for (int i = 0; i < 3; ++i) {
                if (pbo[sl][i] && p_DeleteBuffers) p_DeleteBuffers(1, &pbo[sl][i]);
                pbo[sl][i] = 0; pbo_cap[sl][i] = 0;
            }
        }
        pbo_ok = false; fence_ok = false;
        pbo_ring = kPboRingInit; pbo_slot = 0;
        if (fbo_alt && p_DeleteFramebuffers) { p_DeleteFramebuffers(1, &fbo_alt); fbo_alt = 0; }
        if (fbo && p_DeleteFramebuffers)  { p_DeleteFramebuffers(1, &fbo);  fbo = 0; }
        if (vbo && p_DeleteBuffers)       { p_DeleteBuffers(1, &vbo);       vbo = 0; }
        if (vao && p_DeleteVertexArrays)  { p_DeleteVertexArrays(1, &vao);  vao = 0; }
        if (prog && p_DeleteProgram)      { p_DeleteProgram(prog);          prog = 0; }
        loc_y = loc_u = loc_v = loc_off = loc_mat = -1;
        cw = ch = 0;
        yuv_ok = false; yuv_coef_set = false;
    }

    // Compile one stage and report why it failed rather than silently falling
    // back — a shader that fails only on someone else's driver is exactly the
    // bug that is impossible to diagnose from "the background looks different".
    GLuint CompileStage(GLenum type, const char* src, const char* label) {
        GLuint s = p_CreateShader(type);
        if (!s) return 0;
        gfx::ShaderSource(p_ShaderSource, s, src);
        p_CompileShader(s);
        GLint ok = 0;
        p_GetShaderiv(s, KGL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512]; log[0] = '\0';
            GLsizei n = 0;
            p_GetShaderInfoLog(s, (GLsizei)sizeof(log) - 1, &n, log);
            log[(n > 0 && n < (GLsizei)sizeof(log)) ? n : 0] = '\0';
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "[video] %s shader failed to compile: %s", label, log);
            p_DeleteShader(s);
            return 0;
        }
        return s;
    }

    // Build the conversion pass. `tex` must already exist at w x h — it becomes
    // the colour attachment, so the rest of the app keeps drawing exactly the
    // RGB texture it always did. Returns false on any failure, having cleaned up
    // whatever it managed to create, so the caller can fall back to swscale.
    bool InitYuvGpu() {
        if ((w & 1) || (h & 1)) return false;   // 4:2:0 needs even dimensions
        cw = w / 2; ch = h / 2;

        GLuint vs = CompileStage(KGL_VERTEX_SHADER,   kVS, "video YUV vertex");
        if (!vs) return false;
        GLuint fs = CompileStage(KGL_FRAGMENT_SHADER, kFS, "video YUV fragment");
        if (!fs) { p_DeleteShader(vs); return false; }
        prog = p_CreateProgram();
        if (!prog) { p_DeleteShader(vs); p_DeleteShader(fs); return false; }
        p_AttachShader(prog, vs);
        p_AttachShader(prog, fs);
        p_LinkProgram(prog);
        GLint linked = 0;
        p_GetProgramiv(prog, KGL_LINK_STATUS, &linked);
        // The shader objects are reference-counted by the program; deleting them
        // straight after link is the standard idiom and frees their source.
        p_DeleteShader(vs);
        p_DeleteShader(fs);
        if (!linked) {
            char log[512]; log[0] = '\0';
            GLsizei n = 0;
            p_GetProgramInfoLog(prog, (GLsizei)sizeof(log) - 1, &n, log);
            log[(n > 0 && n < (GLsizei)sizeof(log)) ? n : 0] = '\0';
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "[video] YUV program failed to link: %s", log);
            TeardownYuv();
            return false;
        }
        loc_y   = p_GetUniformLocation(prog, "uY");
        loc_u   = p_GetUniformLocation(prog, "uU");
        loc_v   = p_GetUniformLocation(prog, "uV");
        loc_off = p_GetUniformLocation(prog, "uYuvOff");
        loc_mat = p_GetUniformLocation(prog, "uYuvMat");

        // One triangle covering the viewport. A triangle rather than a quad
        // avoids the diagonal seam a two-triangle quad can show on some drivers,
        // and it is one fewer vertex to transform.
        const float verts[6] = { -1.0f, -1.0f,  3.0f, -1.0f,  -1.0f, 3.0f };
        p_GenVertexArrays(1, &vao);
        p_GenBuffers(1, &vbo);
        if (!vao || !vbo) { TeardownYuv(); return false; }
        GLint prev_vao = 0, prev_vbo = 0;
        gfx::glGetIntegerv(KGL_VERTEX_ARRAY_BINDING, &prev_vao);
        gfx::glGetIntegerv(KGL_ARRAY_BUFFER_BINDING, &prev_vbo);
        p_BindVertexArray(vao);
        p_BindBuffer(KGL_ARRAY_BUFFER, vbo);
        p_BufferData(KGL_ARRAY_BUFFER, (KGLsizeiptr)sizeof(verts), verts, KGL_STATIC_DRAW);
        p_EnableVertexAttribArray(0);
        p_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * (GLsizei)sizeof(float), (const void*)0);
        p_BindVertexArray((GLuint)prev_vao);
        p_BindBuffer(KGL_ARRAY_BUFFER, (GLuint)prev_vbo);

        // Three single-channel planes, allocated once and updated in place.
        // Saved/restored for the same reason UploadYuv does it: Setup() runs from
        // inside a screen's Render, so it must not leave a binding behind.
        GLint prev_bind = 0, prev_al = 4;
        gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_bind);
        gfx::glGetIntegerv(GL_UNPACK_ALIGNMENT, &prev_al);
        auto make_plane = [&](GLuint& t, int pw, int ph) {
            gfx::glGenTextures(1, &t);
            if (!t) return;
            gfx::glBindTexture(GL_TEXTURE_2D, t);
            gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            gfx::glTexImage2D(GL_TEXTURE_2D, 0, KGL_R8, pw, ph, 0,
                         KGL_RED, GL_UNSIGNED_BYTE, nullptr);
        };
        make_plane(tex_y, w,  h);
        make_plane(tex_u, cw, ch);
        make_plane(tex_v, cw, ch);
        gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)prev_bind);
        gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, prev_al);
        if (!tex_y || !tex_u || !tex_v) { TeardownYuv(); return false; }

        // The second conversion target. Same format and size as `tex`, because
        // the two are swapped every video frame and either may be the one the
        // background quad is sampling. Allocated here rather than in Setup's
        // make_target so the swscale path, which has no conversion pass and no
        // hazard, never pays for it.
        {
            GLint pb = 0, pa = 4;
            gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &pb);
            gfx::glGetIntegerv(GL_UNPACK_ALIGNMENT, &pa);
            gfx::glGenTextures(1, &tex_alt);
            if (tex_alt) {
                gfx::glBindTexture(GL_TEXTURE_2D, tex_alt);
                gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0,
                             GL_RGB, GL_UNSIGNED_BYTE, nullptr);
            }
            gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)pb);
            gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, pa);
            if (!tex_alt) { TeardownYuv(); return false; }
        }

        GLint prev_fbo = 0;
        gfx::glGetIntegerv(KGL_FRAMEBUFFER_BINDING, &prev_fbo);
        p_GenFramebuffers(1, &fbo);
        if (!fbo) { TeardownYuv(); return false; }
        p_GenFramebuffers(1, &fbo_alt);
        if (!fbo_alt) { TeardownYuv(); return false; }
        // ONE FBO PER TARGET, each attached once and never re-attached.
        //
        // The first version of the double-buffering kept a single FBO and called
        // glFramebufferTexture2D every pass to point it at whichever target was
        // being written. That measured worse, and the shape of the regression
        // said what it was: the video's cost stopped depending on its RESOLUTION
        // (1080p and 720p came out within 3% of each other, where before 1080p
        // cost nearly twice 720p) and became a flat ~50ms/s. A cost that ignores
        // how many pixels are being touched is not pixel work — it is per-CALL
        // work, 30 times a second, and changing an FBO's attachment makes the
        // driver re-validate framebuffer completeness and can force the render
        // target out of whatever compressed layout it was in.
        //
        // Two complete framebuffers cost nothing to keep and turn the per-pass
        // work back into a single bind. `fbo` is always the one attached to
        // `tex`, which the swap below maintains by swapping BOTH.
        GLenum st = KGL_FRAMEBUFFER_COMPLETE;
        for (int i = 0; i < 2 && st == KGL_FRAMEBUFFER_COMPLETE; ++i) {
            p_BindFramebuffer(KGL_FRAMEBUFFER, i ? fbo_alt : fbo);
            p_FramebufferTexture2D(KGL_FRAMEBUFFER, KGL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_2D, i ? tex_alt : tex, 0);
            st = p_CheckFramebufferStatus(KGL_FRAMEBUFFER);
        }
        p_BindFramebuffer(KGL_FRAMEBUFFER, (GLuint)prev_fbo);
        if (st != KGL_FRAMEBUFFER_COMPLETE) {
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "[video] YUV framebuffer incomplete (0x%X)", (unsigned)st);
            TeardownYuv();
            return false;
        }

        // Last, and allowed to fail without taking the rest down with it. The
        // buffers are only named here; their storage is sized on the first
        // frame, because how many bytes a plane occupies depends on the stride
        // the decoder chose, which is not known until it hands one back.
        pbo_ok = InitPbo();
        if (!pbo_ok)
            SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                        "[video] PBO streaming unavailable; uploading directly");
        return true;
    }

    // Name the ring's buffers. Failure here is not fatal — see the call site.
    bool InitPbo() {
        if (!p_MapBufferRange || !p_UnmapBuffer || !p_GenBuffers ||
            !p_BindBuffer || !p_BufferData || !p_DeleteBuffers) return false;
        // Every slot's NAMES are created up front — names are free, storage is
        // not, and storage is only allocated when a slot is actually reached.
        for (int sl = 0; sl < kPboRingMax; ++sl)
            for (int i = 0; i < 3; ++i) {
                p_GenBuffers(1, &pbo[sl][i]);
                if (!pbo[sl][i]) return false;
            }
        fence_ok = p_FenceSync && p_ClientWaitSync && p_DeleteSync;
        return true;
    }

    // Push the decoder's three planes and convert them into `tex` on the GPU.
    // Replaces sws_scale + a 3-bytes/pixel upload with a 1.5-bytes/pixel upload
    // and a VRAM-to-VRAM pass.
    void LatchCoefficients() {
        if (!yuv_coef_set) {
            // The codec context's own values are copies taken at Setup: once
            // the decode worker runs, the context is the worker's alone.
            int cs = (frame->colorspace  != AVCOL_SPC_UNSPECIFIED)
                   ? (int)frame->colorspace  : ctx_colorspace;
            int cr = (frame->color_range != AVCOL_RANGE_UNSPECIFIED)
                   ? (int)frame->color_range : ctx_color_range;
            // Unspecified primaries: BT.601 is the convention for SD-sized
            // pictures, BT.709 for anything larger.
            if (cs == AVCOL_SPC_UNSPECIFIED)
                cs = (h <= 576) ? AVCOL_SPC_BT470BG : AVCOL_SPC_BT709;
            YuvCoefficients(cs, cr, yuv_off, yuv_mat);
            yuv_coef_set = true;
        }
    }

#ifdef _WIN32
    // UploadYuv for native Direct3D 11: the same guards and colour latch, the
    // planes straight from the decoder's memory, converted on the GPU.
    void UploadYuvNative() {
        if (frame->width != w || frame->height != h ||
            frame->format != AV_PIX_FMT_YUV420P) return;
        for (int i = 0; i < 3; ++i)
            if (!frame->data[i] || frame->linesize[i] <= 0) return;
        const Uint64 t_up = SDL_GetPerformanceCounter();
        LatchCoefficients();
        const unsigned char* planes[3] = { frame->data[0], frame->data[1], frame->data[2] };
        const int pitch[3] = { frame->linesize[0], frame->linesize[1], frame->linesize[2] };
        const bool done = vyuv ? gpu::video_vk::Convert(vyuv, planes, pitch, yuv_off, yuv_mat)
                               : gpu::video::Convert(nyuv, planes, pitch, yuv_off, yuv_mat);
        if (done) target_valid = true;
        Accum(MsSince(t_up), g_vstats.up_ms, g_vstats.up_worst);
        ++g_vstats.uploads;
    }
#endif

    void UploadYuv() {
        // A negative linesize means the decoder handed back a bottom-up picture,
        // and a null plane means it handed back nothing at all. Neither can be
        // fed to GL_UNPACK_ROW_LENGTH (negative is a GL error, and the pointer
        // would be walked the wrong way), and neither happens for planar 8-bit
        // VP8/VP9 — but "cannot happen" is how a frame of garbage across the
        // whole screen gets shipped. Hold the previous frame instead.
        // Geometry AND format are re-checked every frame, not just at Setup.
        // VP9 permits a mid-stream resolution change, and the plane textures were
        // sized once; uploading a smaller frame's rows with the OLD width would
        // walk (ph-1)*linesize + pw bytes off a buffer that no longer holds that
        // much. Cheap comparisons against a heap over-read.
        if (frame->width != w || frame->height != h ||
            frame->format != AV_PIX_FMT_YUV420P) return;
        for (int i = 0; i < 3; ++i)
            if (!frame->data[i] || frame->linesize[i] <= 0) return;

        const Uint64 t_up = SDL_GetPerformanceCounter();

        // Colour metadata is taken from the decoded FRAME, not the codec context.
        // For VP8/VP9 in WebM it usually arrives in the bitstream, so at
        // avcodec_open2 time it is still UNSPECIFIED — reading it there made every
        // full-range clip get the limited-range expansion applied on top of
        // already-full-range samples, crushing blacks and blowing highlights for
        // the whole clip. Latched once, on the first frame that actually has it.
        LatchCoefficients();

        // Everything this pass touches is saved and put back, and the snapshot is
        // taken BEFORE the first thing that modifies any of it. This runs from a
        // screen's Render, in the middle of whatever state the previous ImGui
        // frame left behind — SCISSOR_TEST especially, which would otherwise clip
        // the pass to the last widget's rectangle and leave most of the
        // background frozen on the previous frame.
        GLint prev_fbo = 0, prev_vao = 0, prev_prog = 0, prev_active = 0;
        GLint prev_tex0 = 0, prev_texN = 0, prev_align = 4, prev_rowlen = 0;
        GLint prev_vp[4] = { 0, 0, 0, 0 };
        gfx::glGetIntegerv(KGL_FRAMEBUFFER_BINDING, &prev_fbo);
        gfx::glGetIntegerv(KGL_VERTEX_ARRAY_BINDING, &prev_vao);
        gfx::glGetIntegerv(KGL_CURRENT_PROGRAM, &prev_prog);
        gfx::glGetIntegerv(KGL_ACTIVE_TEXTURE, &prev_active);
        gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_texN);   // on the ACTIVE unit
        gfx::glGetIntegerv(GL_UNPACK_ALIGNMENT, &prev_align);
        gfx::glGetIntegerv(GL_UNPACK_ROW_LENGTH, &prev_rowlen);
        gfx::glGetIntegerv(GL_VIEWPORT, prev_vp);
        // Only meaningful on the PBO path, and only read when it is live: with
        // pbo_ok false nothing here ever touches this binding, so asking for it
        // would be a state query for its own sake.
        GLint prev_pbo = 0;
        if (pbo_ok) gfx::glGetIntegerv(KGL_PIXEL_UNPACK_BUFFER_BINDING, &prev_pbo);
        // Unit 0 is where the uploads and the luma sampler go, so its binding has
        // to be captured too — and it is only the same as prev_texN when the
        // active unit already WAS unit 0.
        p_ActiveTexture(KGL_TEXTURE0 + 0);
        gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex0);

        gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        const struct { GLuint t; int pw, ph, plane; } P[3] = {
            { tex_y, w,  h,  0 }, { tex_u, cw, ch, 1 }, { tex_v, cw, ch, 2 } };

        // Why the planes go through a buffer object instead of straight from the
        // decoder's memory.
        //
        // glTexSubImage2D with a client pointer is synchronous twice over: the
        // driver has to have copied the pointer's contents before it returns,
        // AND it has to wait for any queued work that still samples the texture
        // it is about to overwrite — which here is the previous frame's
        // conversion pass. The measurement: 80-95ms of every second spent inside
        // this function during an ordinary window, and one 63.8ms frame when the
        // GPU had fallen a few frames behind. For 3MB of plane data 30 times a
        // second that is not transfer cost, it is waiting.
        //
        // Staging through a PBO turns the second call into a GPU-side copy that
        // is queued behind the pending work rather than blocking on it, and the
        // ring keeps the map from becoming the new stall: slot N is written
        // three uploads before anything reads it again, so it can be mapped
        // unsynchronised and never waits either. The memcpy is a cost we did not
        // pay before, but it is a plain copy into fresh memory with nothing to
        // synchronise against, which is the whole point.
        bool staged = false;
        if (pbo_ok) {
            int sl = pbo_slot;
            // Ask — do not wait. A zero timeout makes this a query: it returns
            // TIMEOUT_EXPIRED immediately if the slot's uploads are still in
            // flight rather than blocking until they are not. Blocking here is
            // the very thing being avoided.
            bool slot_free = true;
            if (fence_ok && pbo_fence[sl]) {
                // FLUSH_COMMANDS_BIT rather than 0. A fence that has been
                // created but never flushed to the GPU can never signal, and
                // this query would then report TIMEOUT_EXPIRED forever — the
                // ring would grow to its maximum and then fall back to direct
                // uploads permanently, silently losing the whole optimisation
                // with nothing in the log to say so. SDL_GL_SwapWindow does
                // flush every frame, so in practice the bit costs nothing; it
                // is here to make that a guarantee rather than an assumption.
                const GLenum st = p_ClientWaitSync(
                    pbo_fence[sl], KGL_SYNC_FLUSH_COMMANDS_BIT, 0);
                if (st == KGL_TIMEOUT_EXPIRED) {
                    if (pbo_ring < kPboRingMax) {
                        // Take on a slot rather than map a busy one. The new slot
                        // has never been used, so it cannot be in flight.
                        sl = pbo_ring++;
                    } else {
                        // Already as deep as it goes. A direct upload costs about
                        // 2.7ms; mapping a busy slot cost 19ms in the log this
                        // was written from. Take the cheaper bad option.
                        slot_free = false;
                    }
                } else {
                    p_DeleteSync(pbo_fence[sl]);
                    pbo_fence[sl] = nullptr;
                }
            }
            staged = slot_free;
            for (int i = 0; i < 3 && staged; ++i) {
                const auto& p = P[i];
                // Exactly the extent GL will read back out: full strides for
                // every row but the last, which stops at its real width. Copying
                // the whole last stride instead would read past the end of a
                // plane whose final row is not padded.
                const KGLsizeiptr need =
                    (KGLsizeiptr)frame->linesize[p.plane] * (KGLsizeiptr)(p.ph - 1)
                    + (KGLsizeiptr)p.pw;
                if (need <= 0) { staged = false; break; }
                p_BindBuffer(KGL_PIXEL_UNPACK_BUFFER, pbo[sl][i]);
                if (pbo_cap[sl][i] < need) {
                    p_BufferData(KGL_PIXEL_UNPACK_BUFFER, need, nullptr, KGL_STREAM_DRAW);
                    pbo_cap[sl][i] = need;
                }
                const Uint64 t_map = SDL_GetPerformanceCounter();
                void* dst = p_MapBufferRange(
                    KGL_PIXEL_UNPACK_BUFFER, 0, need,
                    KGL_MAP_WRITE_BIT | KGL_MAP_INVALIDATE_RANGE_BIT |
                    KGL_MAP_UNSYNCHRONIZED_BIT);
                // Timed on its own, because up= alone cannot say whether a slow
                // upload was the map blocking, the memcpy being slow, or the
                // driver's own copy — and those want three different fixes. If
                // map= is where a spike lives, the ring is too shallow.
                Accum(MsSince(t_map), g_vstats.map_ms, g_vstats.map_worst);
                if (!dst) { staged = false; break; }
                std::memcpy(dst, frame->data[p.plane], (size_t)need);
                // FALSE means the driver lost the buffer's contents (a display
                // mode change can do it). Uploading it anyway would put one
                // frame of garbage across the whole screen, so drop to the
                // direct path for this frame instead.
                if (!p_UnmapBuffer(KGL_PIXEL_UNPACK_BUFFER)) { staged = false; break; }
                // linesize is the plane's stride in BYTES; at one byte per pixel
                // for GL_RED that is also its row length in pixels, which is what
                // lets the decoder's padded rows upload with no repacking on our
                // side. With a buffer bound, the last argument is an offset into
                // it rather than a pointer.
                gfx::glPixelStorei(KGL_UNPACK_ROW_LENGTH, frame->linesize[p.plane]);
                gfx::glBindTexture(GL_TEXTURE_2D, p.t);
                gfx::glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, p.pw, p.ph,
                                KGL_RED, GL_UNSIGNED_BYTE, (const void*)0);
            }
            // Unbound before the fallback below can run: while a buffer is bound
            // GL reads the pointer argument as an offset, so a direct upload with
            // one still bound would sample from the wrong place entirely.
            if (slot_free) p_BindBuffer(KGL_PIXEL_UNPACK_BUFFER, 0);
            if (staged) {
                // Fence AFTER the three glTexSubImage2D calls, so it signals
                // once the GPU has finished reading this slot's buffers and the
                // next pass round the ring can tell.
                if (fence_ok) {
                    if (pbo_fence[sl]) p_DeleteSync(pbo_fence[sl]);
                    pbo_fence[sl] = p_FenceSync(KGL_SYNC_GPU_COMMANDS_COMPLETE, 0);
                }
                pbo_slot = (sl + 1) % pbo_ring;
            }
        }
        if (!staged) {
            ++g_vstats.direct;
            // Either no PBO ring at all, or this frame bailed out of it partway.
            // In the second case a plane or two is uploaded twice; that is a
            // wasted copy on a frame that was already going wrong, and it keeps
            // the three planes guaranteed consistent with each other.
            for (const auto& p : P) {
                gfx::glPixelStorei(KGL_UNPACK_ROW_LENGTH, frame->linesize[p.plane]);
                gfx::glBindTexture(GL_TEXTURE_2D, p.t);
                gfx::glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, p.pw, p.ph,
                                KGL_RED, GL_UNSIGNED_BYTE, frame->data[p.plane]);
            }
        }
        const GLboolean was_blend   = gfx::glIsEnabled(GL_BLEND);
        const GLboolean was_scissor = gfx::glIsEnabled(GL_SCISSOR_TEST);
        const GLboolean was_depth   = gfx::glIsEnabled(GL_DEPTH_TEST);
        const GLboolean was_cull    = gfx::glIsEnabled(GL_CULL_FACE);

        gfx::glDisable(GL_BLEND);
        gfx::glDisable(GL_SCISSOR_TEST);
        gfx::glDisable(GL_DEPTH_TEST);
        gfx::glDisable(GL_CULL_FACE);

        // Write into the target the screen is NOT currently sampling.
        //
        // Why this exists, from Aimer's controlled log (same scene, art=20, GPU
        // milliseconds per SECOND so frame rate cannot skew it):
        //
        //   image background @60      67.8      @144   66.2     <- flat, the baseline
        //   video 1080p      @60     148.8      @144   80.6
        //
        // The baseline being identical at both rates is what makes the video rows
        // readable, and they are not consistent with each other: the video does
        // exactly the same work per second at either frame rate — 30 decodes, 30
        // conversion passes, 30 uploads — yet costs +81ms/s at 60 and +14ms/s at
        // 144. Identical work cannot cost five times more; the difference is the
        // GPU WAITING, and there is only one thing here for it to wait on.
        //
        // `tex` is written by this pass and sampled by the full-screen background
        // quad every frame. With one target, the pass for a new video frame
        // cannot start until the draws still reading `tex` have retired — a
        // read-after-write hazard on the same object. At 144Hz those draws are
        // 7ms apart and mostly done; at 60Hz with swap interval 2 the queue is
        // deeper and the pass sits behind them. Same shape as the PBO ring, one
        // level up: alternate two targets so the pass never writes the one being
        // read, and the wait has nothing to happen on.
        //
        // Texture() returns `tex`, so swapping BEFORE the pass means the caller
        // gets the frame this pass produces, and the previous frame's texture —
        // which in-flight draws are still sampling — is safely parked in tex_alt
        // for a full video-frame interval before it is written again.
        // Swap the PAIR, so `fbo` stays the framebuffer whose attachment is
        // `tex`. Nothing is re-attached — see InitYuvGpu for why that mattered.
        if (tex_alt && fbo_alt) {
            GLuint t = tex; tex = tex_alt; tex_alt = t;
            GLuint f = fbo; fbo = fbo_alt; fbo_alt = f;
        }
        p_BindFramebuffer(KGL_FRAMEBUFFER, fbo);
        gfx::glViewport(0, 0, w, h);
        p_UseProgram(prog);
        if (loc_off >= 0) p_Uniform3fv(loc_off, 1, yuv_off);
        if (loc_mat >= 0) p_UniformMatrix3fv(loc_mat, 1, GL_FALSE, yuv_mat);
        if (loc_y >= 0) p_Uniform1i(loc_y, 0);
        if (loc_u >= 0) p_Uniform1i(loc_u, 1);
        if (loc_v >= 0) p_Uniform1i(loc_v, 2);
        p_ActiveTexture(KGL_TEXTURE0 + 0); gfx::glBindTexture(GL_TEXTURE_2D, tex_y);
        p_ActiveTexture(KGL_TEXTURE0 + 1); gfx::glBindTexture(GL_TEXTURE_2D, tex_u);
        p_ActiveTexture(KGL_TEXTURE0 + 2); gfx::glBindTexture(GL_TEXTURE_2D, tex_v);
        p_BindVertexArray(vao);
        gfx::glDrawArrays(GL_TRIANGLES, 0, 3);

        // Put every unit back the way it was: 1 and 2 cleared (nothing downstream
        // set them, so 0 is their correct prior value), 0 restored to whatever the
        // app had, and the active unit selector restored last.
        p_ActiveTexture(KGL_TEXTURE0 + 2); gfx::glBindTexture(GL_TEXTURE_2D, 0);
        p_ActiveTexture(KGL_TEXTURE0 + 1); gfx::glBindTexture(GL_TEXTURE_2D, 0);
        p_ActiveTexture(KGL_TEXTURE0 + 0); gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex0);
        p_ActiveTexture((GLenum)prev_active);
        gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)prev_texN);
        gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, prev_align);
        gfx::glPixelStorei(KGL_UNPACK_ROW_LENGTH, prev_rowlen);
        if (pbo_ok && prev_pbo) p_BindBuffer(KGL_PIXEL_UNPACK_BUFFER, (GLuint)prev_pbo);
        p_BindVertexArray((GLuint)prev_vao);
        p_UseProgram((GLuint)prev_prog);
        p_BindFramebuffer(KGL_FRAMEBUFFER, (GLuint)prev_fbo);
        gfx::glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
        if (was_blend)   gfx::glEnable(GL_BLEND);
        if (was_scissor) gfx::glEnable(GL_SCISSOR_TEST);
        if (was_depth)   gfx::glEnable(GL_DEPTH_TEST);
        if (was_cull)    gfx::glEnable(GL_CULL_FACE);

        // The conversion pass has now written a real frame into `tex`, so it is
        // safe for Texture() to hand it out. This MUST be set on this path too,
        // not only in the swscale Upload() below: the GPU path returns before
        // ever reaching that function, so setting it there alone left
        // target_valid false forever and Texture() returned 0 on every frame —
        // which is not a subtle glitch, it is the background silently never
        // appearing at all, for every clip.
        target_valid = true;
        Accum(MsSince(t_up), g_vstats.up_ms, g_vstats.up_worst);
        ++g_vstats.uploads;
    }

    bool Setup(const std::string& path) {
        if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) return false;
        if (avformat_find_stream_info(fmt, nullptr) < 0) return false;

        const AVCodec* codec = nullptr;
        vidx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
        if (vidx < 0 || !codec) return false;

        AVStream* st = fmt->streams[vidx];
        cctx = avcodec_alloc_context3(codec);
        if (!cctx) return false;
        if (avcodec_parameters_to_context(cctx, st->codecpar) < 0) return false;
        // Threading, capped deliberately rather than left to FFmpeg.
        //
        // thread_count = 0 means "use one thread per core", and for VP8/VP9 that
        // defaults to FRAME threading: every thread decodes a different frame at
        // once, so every thread needs its own working frame plus the reference
        // frames it points at. On a 12- or 16-core machine that is a dozen-plus
        // copies of a 1080p YUV picture set held permanently by the decoder —
        // tens to hundreds of megabytes, scaling with the player's CPU, for a
        // decorative loop that this file has already capped at 30 fps and 720p.
        //
        // SLICE threading instead: the threads split ONE frame between them and
        // share a single picture set. Two of them is ample — a 30 fps VP9
        // backdrop is a fraction of one core's work — and the memory stops
        // depending on how many cores the player happens to own.
        //
        // If a codec cannot do slice threading FFmpeg falls back to single
        // threaded, which for this workload is still fast enough.
        cctx->thread_type  = FF_THREAD_SLICE;
        cctx->thread_count = 2;
        if (avcodec_open2(cctx, codec, nullptr) < 0) return false;

        sw = cctx->width;
        sh = cctx->height;
        ctx_colorspace  = (int)cctx->colorspace;    // see UploadYuv
        ctx_color_range = (int)cctx->color_range;
        if (sw <= 0 || sh <= 0) return false;

        // Cap what actually reaches the GPU.
        //
        // The upload is the single largest recurring GPU cost in this program:
        // nothing else re-sends a screen-sized surface on a schedule. At the
        // clip's native 1920x1080 in RGBA that is 8.3 MB per video frame, and on
        // a high-refresh display it lands on one frame in four or five — which
        // reads on a usage graph exactly as reported: a baseline with a spike
        // jumping out of it every so often, for a frame or two, at no cadence
        // the eye can predict.
        //
        // Two changes, together about a 3x cut. First the size: this is a
        // BACKDROP, drawn behind a duel mat or under a menu, usually dimmed. It
        // does not need to be resolved past 720p, and sws_scale does the
        // reduction as part of a conversion it was already performing, so the
        // downscale is very nearly free on the CPU side. Second the format:
        // RGB24 instead of RGBA8888 drops a quarter of the bytes for a channel
        // no background clip has ever used — GL fills alpha with 1.0, and the
        // draw site's tint alpha still works exactly as before.
        //
        // Width is rounded DOWN to a multiple of 4 so the destination stride
        // stays 4-byte aligned, which keeps swscale on its fast paths.
        // Computed unconditionally but only USED by the swscale fallback — the
        // GPU path below keeps the clip at native size, because there the two
        // costs this cap was protecting against (a CPU resize and a
        // 3-bytes/pixel upload) do not exist.
        int capped_w = sw, capped_h = sh;
        {
            constexpr int64_t kMaxDstPixels = 1280 * 720;
            const int64_t px = (int64_t)sw * sh;
            if (px > kMaxDstPixels) {
                // Scale both axes by sqrt(kMaxDstPixels / px), in integer math.
                double k = std::sqrt((double)kMaxDstPixels / (double)px);
                capped_w = (int)((double)sw * k);
                capped_h = (int)((double)sh * k);
            }
            capped_w &= ~3;                // multiple of 4 → aligned dst stride
            if (capped_w < 4)  capped_w = 4;
            if (capped_h < 1)  capped_h = 1;
            if (capped_w > sw) capped_w = sw;
            if (capped_h > sh) capped_h = sh;
        }

        // Frame rate → real-time pacing interval.
        AVRational fr = av_guess_frame_rate(fmt, st, nullptr);
        if (fr.num > 0 && fr.den > 0)
            frame_interval = (float)fr.den / (float)fr.num;
        if (frame_interval <= 0.0f || frame_interval > 1.0f) frame_interval = 1.0f / 30.0f;
        // Floor the interval at 1/30 s — i.e. cap the background at 30 fps no
        // matter how fast the source file is.
        //
        // Every advanced frame costs a full-resolution sws_scale plus a full
        // glTexSubImage2D of the whole texture, and that upload is the single
        // largest recurring GPU cost in an idle duel: nothing else in the scene
        // re-sends a screen-sized surface every frame. A 60 fps source doubles
        // that bill for motion nobody is watching — it is a decorative loop
        // behind a static board, and the eye has no reference for its cadence
        // the way it does for the UI's.
        //
        // This does slow a >30 fps clip's playback rather than dropping frames
        // from it, because Tick advances the decoder one frame per interval and
        // the decoder has no notion of seeking forward cheaply. That is the
        // right trade here and arguably an improvement: these are ambient
        // backdrops, and half speed reads as calmer, not as broken. Clips at or
        // below 30 fps — which is all of the shipped ones — are untouched.
        if (frame_interval < 1.0f / 30.0f) frame_interval = 1.0f / 30.0f;

        frame = av_frame_alloc();
        pkt   = av_packet_alloc();
        if (!frame || !pkt) return false;

        // Can the GPU do the conversion? Requires plain 8-bit 4:2:0 (every VP8/
        // VP9 profile-0 clip, which is all of the shipped backgrounds) and all of
        // the GL entry points resolving. Anything else — 10-bit, 4:2:2, 4:4:4, a
        // driver missing a symbol — silently keeps the swscale path.
        const bool want_yuv = (cctx->pix_fmt == AV_PIX_FMT_YUV420P) &&
                              (gfx::Native() ? (gpu::Direct3D() || gpu::Vulkan()) && !(sw & 1) && !(sh & 1) : GlLoad());

        // The 720p cap exists ONLY to bound swscale's work and the 3-bytes/pixel
        // upload. On the GPU path neither applies: the planes go up at
        // 1.5 bytes/pixel and there is no CPU resize at all, so the clip is kept
        // at its native size and nothing is thrown away.
        if (want_yuv) { w = sw; h = sh; }
        else          { w = capped_w; h = capped_h; }

        // What this clip actually costs, stated once per open.
        //
        // Aimer still sees roughly 1.2% of GPU with a video background on, and the
        // per-stage counters say the GPU is not doing the work: `gpu avg` is
        // 0.84ms with video and 0.88ms without — statistically identical, so the
        // conversion pass is free at this size. Decode is CPU, and the upload
        // measures 0.41ms per frame with 0.10ms of that in the map. What is left
        // is the TRANSFER itself, host to device, which Windows attributes to the
        // GPU's copy engine and folds into the percentage the Task Manager graph
        // shows.
        //
        // That number is decided entirely by pixels x rate, and the one thing
        // nothing in the log has ever said is whether those pixels are all being
        // USED. On the YUV path the clip is kept at its native size on purpose
        // (nothing is thrown away), but the background is drawn to the window —
        // so a 1080p clip in a smaller window is uploading rows the display can
        // never resolve, at no benefit. This line is what makes that visible; if
        // clip and drawable match, the transfer is irreducible without giving up
        // resolution, and there is nothing further to do.
        {
            int dw = 0, dh = 0;
            if (SDL_Window* win = gfx::GetCurrentWindow())
                gfx::GetDrawableSize(win, &dw, &dh);
            const double mbps = (double)w * h * 1.5 /
                                (1024.0 * 1024.0) / (double)(frame_interval > 0.0f
                                                             ? frame_interval : 1.0f);
            kaidan::engine::DebugLog(
                "[video] clip %dx%d @%.0ffps -> upload %dx%d (%s) %.1fMB/s | "
                "window drawable %dx%d\n",
                sw, sh, frame_interval > 0.0f ? 1.0f / frame_interval : 0.0f,
                w, h, want_yuv ? "yuv-gpu" : "swscale", mbps, dw, dh);
        }

        // The RGB texture the rest of the app draws. Identical in both paths —
        // on the GPU path it is the conversion pass's colour attachment, on the
        // swscale path it is uploaded into directly — so Texture() and every
        // call site stay exactly as they were.
        auto make_target = [&]() -> bool {
            if (gfx::Native()) {
                // The swscale target here; the YUV path's comes with its planes.
                if (tex) { textures::DeferDeleteTexture(tex); tex = 0; }
                tex = gpu::TexCreate(w, h, nullptr);
                return tex != 0;
            }
            GLint pb = 0, pa = 4;
            gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &pb);
            gfx::glGetIntegerv(GL_UNPACK_ALIGNMENT, &pa);
            if (tex) { textures::DeferDeleteTexture(tex); tex = 0; }
            gfx::glGenTextures(1, &tex);
            if (!tex) return false;
            gfx::glBindTexture(GL_TEXTURE_2D, tex);
            gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0,
                         GL_RGB, GL_UNSIGNED_BYTE, nullptr);
            gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)pb);
            gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, pa);
            return true;
        };
#ifdef _WIN32
        if (gfx::Native() && want_yuv) {
            if (gpu::Vulkan()) {
                vyuv = gpu::video_vk::Create(w, h);
                if (vyuv) { tex = gpu::video_vk::Target(vyuv); yuv_ok = true; }
            } else {
                nyuv = gpu::video::Create(w, h);
                if (nyuv) { tex = gpu::video::Target(nyuv); yuv_ok = true; }
            }
            if (!yuv_ok) { w = capped_w; h = capped_h; }
        }
        if (!gfx::Native() && !make_target()) return false;
        if (gfx::Native() && !yuv_ok && !make_target()) return false;
#else
        if (!make_target()) return false;
#endif

        if (want_yuv && !gfx::Native()) {
            yuv_ok = InitYuvGpu();
            if (!yuv_ok) {
                // Fall back cleanly: go back to the capped size, rebuild the
                // target at it, and set up swscale as before.
                w = capped_w; h = capped_h;
                if (!make_target()) return false;
            }
        }

        if (!yuv_ok) {
            // Native textures are RGBA only: swscale fills the alpha (opaque).
            const int bpp = gfx::Native() ? 4 : 3;
            sws = sws_getContext(sw, sh, cctx->pix_fmt, w, h,
                                 bpp == 4 ? AV_PIX_FMT_RGBA : AV_PIX_FMT_RGB24,
                                 SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!sws) return false;
            // 64 bytes of slack past the last row: swscale's SIMD paths are
            // entitled to write a little beyond the exact end of a line, and a
            // tightly sized buffer turns that into a heap corruption that only
            // shows up on some machines with some builds.
            rgb.assign((size_t)w * h * bpp + 64, 0);
        }

        // Decode & show the very first frame immediately.
        if (DecodeOne()) have_first = true;

        // From here on the worker decodes; see the members above.
        dframe = av_frame_alloc();
        if (dframe) {
            dec_stop = false;
            dec_thread = std::thread([this] { DecodeWorker(); });
        }
        return true;
    }

    // The worker's decode step: the next frame into `f`. 1 = a frame, 0 = end
    // of the clip, -1 = a decode error. Same demux/flush logic as DecodeOne.
    int DecodeInto(AVFrame* f) {
        for (;;) {
            int ret = avcodec_receive_frame(cctx, f);
            if (ret == 0) return 1;
            if (ret == AVERROR_EOF) return 0;
            if (ret == AVERROR(EAGAIN)) {
                int rret = av_read_frame(fmt, pkt);
                if (rret < 0) {
                    if (!eof_drained) { avcodec_send_packet(cctx, nullptr); eof_drained = true; }
                    continue;
                }
                if (pkt->stream_index == vidx)
                    avcodec_send_packet(cctx, pkt);
                av_packet_unref(pkt);
                continue;
            }
            return -1;
        }
    }

    void DecodeWorker() {
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(dec_mtx);
                dec_cv.wait(lk, [&] { return dec_stop || ready.size() < kAhead; });
                if (dec_stop) return;
            }
            const Uint64 t0 = SDL_GetPerformanceCounter();
            const int r = DecodeInto(dframe);
            {
                std::lock_guard<std::mutex> sl(g_vstats_mtx);
                Accum(MsSince(t0), g_vstats.dec_ms, g_vstats.dec_worst);
                if (r == 1) ++g_vstats.frames;
            }
            AVFrame* out = nullptr;
            if (r == 1) {
                out = av_frame_alloc();
                if (!out) { av_frame_unref(dframe); continue; }
                av_frame_move_ref(out, dframe);
            } else {
                // End of the clip (or a broken frame): rewind here and leave a
                // marker where the loop falls, so Tick can keep its old hold
                // at the cut. A stream that keeps failing must not spin a core.
                av_seek_frame(fmt, vidx, 0, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(cctx);
                eof_drained = false;
                if (r < 0) SDL_Delay(20);
            }
            std::lock_guard<std::mutex> lk(dec_mtx);
            if (dec_stop) { if (out) av_frame_free(&out); return; }
            ready.push_back(out);
        }
    }

    // The next decoded frame, if the worker has one. `*got` false = none yet.
    AVFrame* TakeReady(bool* got) {
        AVFrame* f = nullptr;
        {
            std::lock_guard<std::mutex> lk(dec_mtx);
            *got = !ready.empty();
            if (*got) { f = ready.front(); ready.pop_front(); }
        }
        if (*got) dec_cv.notify_one();
        return f;
    }

    // Show a frame the worker decoded (moves it into `frame`, then frees it).
    void ShowFrame(AVFrame*& f) {
        av_frame_move_ref(frame, f);
        Upload();
        av_frame_unref(frame);
        av_frame_free(&f);
    }

    // Convert the freshly decoded `frame` to RGB at the capped size and push it
    // into the texture.
    void Upload() {
        // GPU path when it is live: no swscale, planes straight up, converted in
        // the offscreen pass. cvt_ms stays zero for it on purpose — the stage no
        // longer exists, and a zero there next to a populated up_ms is how the
        // [perf] line shows which path a run actually took.
        if (yuv_ok) {
#ifdef _WIN32
            if (nyuv || vyuv) { UploadYuvNative(); return; }
#endif
            UploadYuv();
            return;
        }

        const int bpp = gfx::Native() ? 4 : 3;
        uint8_t* dst[4]   = { rgb.data(), nullptr, nullptr, nullptr };
        int      dstst[4] = { w * bpp, 0, 0, 0 };
        // Slice height is the SOURCE height — sws_scale is told how much of the
        // decoded frame to consume, not how much to produce. Passing the
        // destination height here would silently convert only the top fraction
        // of every frame.
        const Uint64 t_cvt = SDL_GetPerformanceCounter();
        sws_scale(sws, frame->data, frame->linesize, 0, sh, dst, dstst);
        Accum(MsSince(t_cvt), g_vstats.cvt_ms, g_vstats.cvt_worst);

        // Timed on its own. This measures the DRIVER's synchronous cost for the
        // upload — a pipeline stall waiting on the GPU to release the texture, a
        // staging copy, and the CPU-side RGB8→RGBA8 expansion no desktop GPU can
        // avoid — all of which land inside this call. It does NOT measure the
        // GPU's own execution of the transfer; the existing gpu= timer query in
        // app.cpp already brackets that, so between the two fields a spike can be
        // attributed to the right side of the bus. See video.hpp's Stats comment.
        const Uint64 t_up = SDL_GetPerformanceCounter();
        if (gfx::Native()) {
            gpu::TexWrite(tex, 0, 0, w, h, rgb.data());
        } else {
            gfx::glBindTexture(GL_TEXTURE_2D, tex);
            gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);   // 3-byte rows are not 4-aligned
            gfx::glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h,
                            GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        }
        target_valid = true;
        Accum(MsSince(t_up), g_vstats.up_ms, g_vstats.up_worst);
        ++g_vstats.uploads;
    }

    // Pull the next frame. Returns false at true end-of-stream.
    //
    // `upload` exists so a frame can be advanced past WITHOUT paying for it.
    // The decoder has to walk frames in order — there is no cheap forward seek
    // for a single step — but the only frame anybody sees is the last one of a
    // Tick, so every earlier one in the same Tick can skip the sws_scale and,
    // more importantly, the full-texture glTexSubImage2D. Callers that advance
    // more than one frame pass false for all but the final step.
    bool DecodeOne(bool upload = true) {
        // Whole-call time, minus whatever Upload() books to its own two stages,
        // so dec_ms stays purely demux + decode and the three fields sum to the
        // real cost instead of double-counting.
        const Uint64 t_dec = SDL_GetPerformanceCounter();
        const double cvt0 = g_vstats.cvt_ms, up0 = g_vstats.up_ms;
        auto book_decode = [&]() {
            double ms = MsSince(t_dec)
                      - (g_vstats.cvt_ms - cvt0)
                      - (g_vstats.up_ms  - up0);
            if (ms < 0.0) ms = 0.0;
            std::lock_guard<std::mutex> lk(g_vstats_mtx);   // another player's worker writes these too
            Accum(ms, g_vstats.dec_ms, g_vstats.dec_worst);
        };
        for (;;) {
            int ret = avcodec_receive_frame(cctx, frame);
            if (ret == 0) {
                if (upload) Upload();
                av_frame_unref(frame);
                book_decode();
                { std::lock_guard<std::mutex> lk(g_vstats_mtx); ++g_vstats.frames; }
                return true;
            }
            if (ret == AVERROR_EOF) { book_decode(); return false; }
            if (ret == AVERROR(EAGAIN)) {
                int rret = av_read_frame(fmt, pkt);
                if (rret < 0) {
                    // No more input: flush the decoder once, then drain.
                    if (!eof_drained) { avcodec_send_packet(cctx, nullptr); eof_drained = true; }
                    continue;
                }
                if (pkt->stream_index == vidx)
                    avcodec_send_packet(cctx, pkt);
                av_packet_unref(pkt);
                continue;
            }
            book_decode();
            return false;  // hard error
        }
    }

    void Loop() {
        av_seek_frame(fmt, vidx, 0, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(cctx);
        eof_drained = false;
        clock = 0.0f;
    }

    void Tick(float dt) {
        if (!fmt) return;
        const bool threaded = dec_thread.joinable();
        if (!have_first) {
            // A newly opened video has no elapsed presentation time yet.
            // A late first frame must not cause two uploads in the same tick.
            if (!threaded) { if (DecodeOne()) have_first = true; }
            else {
                bool got = false;
                AVFrame* f = TakeReady(&got);
                if (got && f) { ShowFrame(f); have_first = true; }
            }
            return;
        }
        clock += dt;
        // Discard any backlog beyond two frames outright rather than trying to
        // decode through it. Without this the step cap below would still catch up
        // eventually — two frames decoded per Tick against one frame of dt added
        // — but "eventually" means running at double decode cost for a quarter
        // of a second after every stall, which is precisely when the frame
        // budget is already blown. Throwing the backlog away costs a skip in a
        // looping decorative background that nobody is timing.
        const float kMaxBacklog = frame_interval * 2.0f;
        if (clock > kMaxBacklog) clock = kMaxBacklog;
        // `steps` caps how many frames may be advanced in one Tick. It was 8, which
        // meant a single hitch — an asset load, a window drag, the duel start —
        // could be followed by eight full-resolution sws_scale conversions AND
        // eight full-texture uploads inside one frame, turning one dropped frame
        // into a much worse one. 2 is enough to absorb ordinary jitter (a 30 fps
        // video against a 60 fps loop never needs more than one per frame, and
        // the spare covers a late frame) while making a long stall resolve as a
        // small skip in playback rather than as a second stall. The background
        // video is decorative and loops; nobody is tracking its frame numbers.
        //
        // The count is now worked out BEFORE any decoding, rather than being
        // discovered by a loop that decodes as it goes, and that reordering is
        // the point: knowing up front that this Tick advances two frames means
        // the first one can be advanced past without being uploaded. What the
        // player sees is identical either way — the second frame overwrites the
        // first in the same Tick, so the first never reaches the glass — but
        // the old shape paid a full-screen texture upload for it regardless.
        //
        // The result is a hard guarantee of AT MOST ONE upload per Tick, which
        // is what actually smooths the GPU. The old code's cost per frame was
        // 0, 1 or 2 uploads depending on where the video's cadence happened to
        // sit against the display's — a beat frequency, so it wandered slowly
        // through all three rather than alternating predictably, and that
        // wandering is exactly the shape of a graph that sits at 6-8% and then
        // climbs to 13-15% for a while for no visible reason.
        int steps = 0;
        while (clock >= frame_interval && steps < 2) {
            clock -= frame_interval;
            ++steps;
        }
        if (threaded) {
            AVFrame* newest = nullptr;
            for (int i = 0; i < steps; ++i) {
                bool got = false;
                AVFrame* f = TakeReady(&got);
                if (!got) {
                    clock += frame_interval * (float)(steps - i);
                    break;
                }
                if (!f) { clock = 0.0f; break; }
                // Keep the latest available frame if the second one is late.
                if (newest) av_frame_free(&newest);
                newest = f;
            }
            if (newest) ShowFrame(newest);
            return;
        }
        for (int i = 0; i < steps; ++i) {
            const bool last = (i == steps - 1);
            if (!DecodeOne(last)) {
                // Reached the end. Rewind and stop for this Tick rather than
                // immediately decoding the new loop's first frame.
                //
                // That extra decode was a guaranteed spike: every loop boundary
                // cost a seek, a decoder flush and then TWO full uploads inside
                // one frame, on a schedule set by the clip's length. A clip
                // that runs 20 seconds put a reliable double-cost frame on the
                // graph every 20 seconds — which is precisely the kind of
                // periodic jump that looks inexplicable while idling.
                //
                // Nothing is visibly lost. Loop() zeroes the clock, so the last
                // frame of the clip stays up for at most one frame_interval
                // longer before the new loop's first frame replaces it, and a
                // 33 ms hold at a cut nobody is watching for is invisible.
                Loop();
                break;
            }
        }
    }
};

VideoPlayer::VideoPlayer() : impl_(std::make_unique<Impl>()) {}
VideoPlayer::~VideoPlayer() = default;

bool VideoPlayer::Open(const std::string& path) {
    impl_->Teardown();
    if (!impl_->Setup(path)) { impl_->Teardown(); return false; }
    return true;
}
bool VideoPlayer::IsOpen() const { return impl_->fmt != nullptr; }
void VideoPlayer::Close() { impl_->Teardown(); }
void VideoPlayer::Update(float dt) { impl_->Tick(dt); }
ImTextureID VideoPlayer::Texture() const {
    // target_valid, not just have_first: on the GPU path `tex` is allocated with
    // no initial data, so a first frame that was skipped by UploadYuv's guards
    // would otherwise be handed to ImGui as undefined VRAM, stretched full-screen.
    if (!(impl_->have_first && impl_->target_valid && impl_->tex)) return (ImTextureID)0;
    return gfx::Native() ? gpu::TexRef(impl_->tex) : (ImTextureID)(intptr_t)impl_->tex;
}
int VideoPlayer::Width()  const { return impl_->w; }
int VideoPlayer::Height() const { return impl_->h; }
bool VideoPlayer::Supported() { return true; }

} // namespace kaidan::video

#else
// ═════════════════════════════════════════════════════════════════════════════
//  Stub implementation (FFmpeg not available) — everything no-ops.
// ═════════════════════════════════════════════════════════════════════════════
namespace kaidan::video {

struct VideoPlayer::Impl {};

VideoPlayer::VideoPlayer() : impl_(nullptr) {}
VideoPlayer::~VideoPlayer() = default;
bool VideoPlayer::Open(const std::string&) { return false; }
bool VideoPlayer::IsOpen() const { return false; }
void VideoPlayer::Close() {}
void VideoPlayer::Update(float) {}
ImTextureID VideoPlayer::Texture() const { return (ImTextureID)0; }
int VideoPlayer::Width()  const { return 0; }
int VideoPlayer::Height() const { return 0; }
bool VideoPlayer::Supported() { return false; }

} // namespace kaidan::video
#endif // KAIDAN_HAVE_FFMPEG
