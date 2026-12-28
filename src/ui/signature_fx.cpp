// ui/signature_fx.cpp: see signature_fx.hpp.
//
// The door to every card's own cut-in, and Aeternum's half of the work: this
// keeps the time, where he is in his movement, how bright each light
// is, all as thirty-two numbers a frame. The shader (native/shaders/
// aeternum.fx) does the rest for every pixel.
#include "ui/signature_fx.hpp"
#include "ui/textures.hpp"
#include "signature_geas.hpp"
#include "signature_zorga.hpp"
#include "signature_accursed.hpp"
#include "signature_velitrus.hpp"
#include "signature_angramalog.hpp"
#include "signature_hotaru.hpp"
#include "signature_tenshin.hpp"
#include "signature_amakagami.hpp"
#include "signature_malbriva.hpp"
#include "signature_plagrixva.hpp"
#include "signature_belial.hpp"
#include "signature_astaroth.hpp"
#include "signature_vobingo.hpp"

#include "imgui.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include "graphics.hpp"
#ifdef _WIN32
#include "../native/signature_d3d11.hpp"
#include "native_gpu.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

namespace kaidan { namespace engine { void DebugLog(const char* fmt, ...); } }

namespace kaidan::signature_fx {

namespace {
#ifndef APIENTRY
#define APIENTRY
#endif
#include "../native/shaders/aeternum_src.inc"

constexpr const char* kPicture = "cut-ins/aeternum";
constexpr int kNumbers = 8;                       // vec4s, as the shader's V

// His clock. He strikes at kStrike, his eye flares a little after, and he holds
// the field until kLeave.
constexpr float kStrike = 1.02f, kEye = kStrike + 0.35f, kLeave = 3.11f, kEnd = 3.37f;

float cl(float x) { return std::clamp(x, 0.0f, 1.0f); }
float sm(float a, float b, float x) { const float k = cl((x - a) / (b - a)); return k * k * (3.0f - 2.0f * k); }

// The staff and sword: up slowly, down hard, a small bounce.
float Lift(float t) {
    if (t < 0.94f) return sm(0.40f, 0.86f, t);
    if (t < kStrike) return 1.0f - 1.32f * std::pow((t - 0.94f) / (kStrike - 0.94f), 1.7f);
    const float u = t - kStrike;
    return -0.32f * std::exp(-u * 3.2f) * std::cos(u * 7.0f);
}

struct Job { float v[kNumbers][4]; float dispW, dispH; };
std::vector<Job> g_jobs;
int g_jobs_frame = -1;
float g_veil = 0.0f;                              // of the frame in g_veil_frame
int g_veil_frame = -1;

void Numbers(Job& j, float t, float bx, float by, bool top_down) {
    const float ap = t - kStrike, after = std::max(ap, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float kk = sm(-0.012f, 0.055f, ap), hit = std::exp(-after / 0.30f) * kk;
    const float r = cl((t - 0.10f) / 0.42f) - 1.0f;                                // his arms spread as he forms
    const float rise = -(2.2f * r * r * r + 1.2f * r * r);
    const float lift = Lift(t), breath = std::sin(t * 3.0f);
    const float charge = std::max(sm(0.45f, 0.92f, t) * (1.0f - kk), hit);
    const float on = sm(0.0f, 0.10f, t), off = 1.0f - sm(0.15f, 1.0f, out);
    const float mood = (0.42f * sm(0.05f, 0.40f, t) + 0.25f * sm(0.50f, 0.92f, t) * (1.0f - kk) +
                        (0.16f + 0.62f * std::exp(-after * 2.6f)) * kk) * off;
    const float swirl = (0.10f + 0.10f * sm(0.40f, 0.92f, t) + 0.50f * std::exp(-after * 2.9f) * kk) * sm(0.20f, 0.50f, t) * off;
    const float u = t - kEye, flare = sm(-0.05f, 0.05f, u);
    // He never stops growing, fast at first.
    const float size = 1.10f * (0.82f + 0.105f * (1.0f - std::exp(-t / 0.13f)) + 0.0377f * t);
    const float v[kNumbers][4] = {
        { 0, 0, 0, 0 },                                                            // where on the screen: filled when drawn
        { j.dispW, j.dispH, bx, by },
        { 1080.0f / j.dispH, 436.0f, top_down ? 0.80f : 0.44f, t },
        { size, ap, u, out },
        { lift, hit, kk, -13.0f * hit + 9.0f * lift + 2.4f * breath },
        { rise, charge, on * off, mood },
        { sm(-0.12f, 0.30f, t) * 1130.0f - 40.0f, cl((t - 0.05f) / 0.34f), swirl, 1.0f - std::exp(-after * 3.4f) },
        { u > -0.05f ? flare * (1.0f - sm(0.0f, 0.8f, out)) : 0.0f, flare * std::exp(-std::max(u, 0.0f) / 0.20f), 0.76f * on * off, 0.0f },
    };
    std::copy(&v[0][0], &v[0][0] + kNumbers * 4, &j.v[0][0]);
}

// OpenGL: the few entry points past 1.1 this needs.
typedef GLuint (APIENTRY* PFN_New)(GLenum);
typedef GLuint (APIENTRY* PFN_NewProgram)();
typedef void   (APIENTRY* PFN_One)(GLuint);
typedef void   (APIENTRY* PFN_Two)(GLuint, GLuint);
typedef void   (APIENTRY* PFN_GetIv)(GLuint, GLenum, GLint*);
typedef void   (APIENTRY* PFN_GetLog)(GLuint, GLsizei, GLsizei*, char*);
typedef GLint  (APIENTRY* PFN_Where)(GLuint, const char*);
typedef void   (APIENTRY* PFN_Uniform4fv)(GLint, GLsizei, const GLfloat*);
typedef void   (APIENTRY* PFN_Uniform1i)(GLint, GLint);
typedef void   (APIENTRY* PFN_Arrays)(GLsizei, GLuint*);
typedef void   (APIENTRY* PFN_KillArrays)(GLsizei, const GLuint*);
typedef void   (APIENTRY* PFN_Enum)(GLenum);
struct Gl {
    PFN_New CreateShader; gfx::SourceFn ShaderSource; PFN_One CompileShader; PFN_GetIv GetShaderiv; PFN_GetLog GetShaderInfoLog;
    PFN_One DeleteShader; PFN_NewProgram CreateProgram; PFN_Two AttachShader; PFN_One LinkProgram; PFN_GetIv GetProgramiv;
    PFN_One DeleteProgram, UseProgram; PFN_Where GetUniformLocation; PFN_Uniform4fv Uniform4fv; PFN_Uniform1i Uniform1i;
    PFN_Arrays GenVertexArrays; PFN_One BindVertexArray; PFN_KillArrays DeleteVertexArrays; PFN_Enum ActiveTexture, BlendEquation;
    GLuint prog = 0, vao = 0, vs = 0, fs = 0;
    bool polls = false;                            // the driver says when it is done, instead of holding us up
    GLint numbers = -1;
} gl{};

// A driver can take a quarter of a second over a shader this long, so it is
// never waited for: natively another thread sets up, and OpenGL is only asked
// for its answer once it has one.
enum class Stage { None, Working, Good, Bad };
Stage g_stage = Stage::None;
std::thread g_worker;
std::atomic<int> g_done{ 0 };                     // the worker's answer: 1 good, 2 bad

bool StartGl() {
    bool ok = true;
    auto get = [&](auto& f, const char* n) {
        f = reinterpret_cast<std::decay_t<decltype(f)>>(gfx::GetProcAddress(n));
        if (!f) ok = false;
    };
    get(gl.CreateShader, "glCreateShader"); get(gl.ShaderSource, "glShaderSource"); get(gl.CompileShader, "glCompileShader");
    get(gl.GetShaderiv, "glGetShaderiv"); get(gl.GetShaderInfoLog, "glGetShaderInfoLog"); get(gl.DeleteShader, "glDeleteShader");
    get(gl.CreateProgram, "glCreateProgram"); get(gl.AttachShader, "glAttachShader"); get(gl.LinkProgram, "glLinkProgram");
    get(gl.GetProgramiv, "glGetProgramiv"); get(gl.DeleteProgram, "glDeleteProgram"); get(gl.UseProgram, "glUseProgram");
    get(gl.GetUniformLocation, "glGetUniformLocation"); get(gl.Uniform4fv, "glUniform4fv"); get(gl.Uniform1i, "glUniform1i");
    get(gl.GenVertexArrays, "glGenVertexArrays"); get(gl.BindVertexArray, "glBindVertexArray");
    get(gl.DeleteVertexArrays, "glDeleteVertexArrays"); get(gl.ActiveTexture, "glActiveTexture"); get(gl.BlendEquation, "glBlendEquation");
    if (!ok) return false;
    gl.polls = gfx::GetProcAddress("glMaxShaderCompilerThreadsKHR") != nullptr;

    const char* vs = R"(#version 330 core
uniform vec4 V[8];
out vec2 uv;
void main(){
  vec2 k = vec2((gl_VertexID == 1 || gl_VertexID == 2 || gl_VertexID == 4) ? 1.0 : 0.0,
                (gl_VertexID == 2 || gl_VertexID == 4 || gl_VertexID == 5) ? 1.0 : 0.0);
  uv = k;
  gl_Position = vec4(mix(V[0].xy, V[0].zw, k), 0.0, 1.0);
})";
    std::string fs = R"(#version 330 core
uniform vec4 V[8];
uniform sampler2D uTex;
in vec2 uv;
out vec4 o;
vec4 T(vec2 p){ return textureLod(uTex, p, 0.0); }
#define ATAN2(y, x) atan(y, x)
)";
    for (const char* const* p = kAeternumFx; *p; ++p) fs += *p;
    fs += "void main(){ o = cutin(uv, gl_FragCoord.xy); }\n";
    auto compile = [&](GLenum type, const char* src) -> GLuint {
        const GLuint s = gl.CreateShader(type);
        gfx::ShaderSource(gl.ShaderSource, s, src);
        gl.CompileShader(s);
        return s;
    };
    gl.vs = compile(0x8B31 /*GL_VERTEX_SHADER*/, vs); gl.fs = compile(0x8B30 /*GL_FRAGMENT_SHADER*/, fs.c_str());
    gl.prog = gl.CreateProgram();
    gl.AttachShader(gl.prog, gl.vs); gl.AttachShader(gl.prog, gl.fs);
    gl.LinkProgram(gl.prog);
    return true;
}

bool FinishGl() {
    GLint good = 0;
    gl.GetProgramiv(gl.prog, 0x8B82 /*GL_LINK_STATUS*/, &good);
    for (GLuint* s : { &gl.vs, &gl.fs }) {
        GLint fine = 0;
        if (!good) gl.GetShaderiv(*s, 0x8B81 /*GL_COMPILE_STATUS*/, &fine);
        if (!good && !fine) {
            char log[1024] = { 0 }; GLsizei n = 0;
            gl.GetShaderInfoLog(*s, (GLsizei)sizeof(log) - 1, &n, log);
            engine::DebugLog("[signature] shader failed: %s\n", log);
        }
        gl.DeleteShader(*s);
        *s = 0;
    }
    if (!good) {
        if (gl.prog) gl.DeleteProgram(gl.prog);
        gl.prog = 0;
        return false;
    }
    gl.numbers = gl.GetUniformLocation(gl.prog, "V");
    GLint was = 0;
    gfx::glGetIntegerv(0x8B8D /*GL_CURRENT_PROGRAM*/, &was);
    gl.UseProgram(gl.prog);
    gl.Uniform1i(gl.GetUniformLocation(gl.prog, "uTex"), 0);
    gl.UseProgram((GLuint)was);
    gl.GenVertexArrays(1, &gl.vao);
    return true;
}

void Start() {
    g_stage = Stage::Working;
#ifdef _WIN32
    if (gfx::Native()) {
        g_done = 0;
        g_worker = std::thread([vulkan = gpu::Vulkan()] { g_done = (vulkan ? gpu::signature_vk::Setup() : gpu::signature::Setup()) ? 1 : 2; });
        return;
    }
#endif
    if (!StartGl()) g_stage = Stage::Bad;
}

// Whether the set-up is over, without waiting for it.
Stage Look() {
    if (g_stage != Stage::Working) return g_stage;
    bool good = false;
    if (g_worker.joinable()) {
        if (!g_done) return g_stage;
        g_worker.join();
        good = g_done == 1;
    } else {
        GLint over = 1;
        if (gl.polls) gl.GetProgramiv(gl.prog, 0x91B1 /*GL_COMPLETION_STATUS_KHR*/, &over);
        if (!over) return g_stage;
        good = FinishGl();
    }
    g_stage = good ? Stage::Good : Stage::Bad;
    engine::DebugLog("[signature] %s\n", good ? "ready" : "setup failed: the cards' own cut-ins are off");
    return g_stage;
}

void DrawCallback(const ImDrawList*, const ImDrawCmd* cmd) {
    const size_t at = (size_t)(intptr_t)cmd->UserCallbackData;
    const ImDrawData* dd = ImGui::GetDrawData();
    if (g_stage != Stage::Good || at >= g_jobs.size() || !dd || dd->DisplaySize.x <= 0 || dd->DisplaySize.y <= 0) return;
    Job& j = g_jobs[at];
    const ImTextureID pic = textures::GetUI(kPicture);
    if (!pic) return;
    // The duel's stage inside the window, as the draw data places it (see cutin_fx.cpp).
    const float x0 = -dd->DisplayPos.x / dd->DisplaySize.x * 2.0f - 1.0f, x1 = x0 + j.dispW / dd->DisplaySize.x * 2.0f;
    const float y0 = -dd->DisplayPos.y / dd->DisplaySize.y * 2.0f, y1 = y0 + j.dispH / dd->DisplaySize.y * 2.0f;     // down from the top, 0..2
    j.v[0][0] = x0; j.v[0][2] = x1;
#ifdef _WIN32
    if (gfx::Native()) {
        const int fbw = (int)std::lround(dd->DisplaySize.x * dd->FramebufferScale.x), fbh = (int)std::lround(dd->DisplaySize.y * dd->FramebufferScale.y);
        const float s = gpu::Vulkan() ? 1.0f : -1.0f;                              // Vulkan's y runs down
        j.v[0][1] = (y0 - 1.0f) * s; j.v[0][3] = (y1 - 1.0f) * s;
        if (gpu::Vulkan()) gpu::signature_vk::Draw(j.v, pic, fbw, fbh);
        else gpu::signature::Draw(j.v, pic, fbw, fbh);
        return;
    }
#endif
    GLint fbo = 0;
    gfx::glGetIntegerv(0x8CA6 /*GL_FRAMEBUFFER_BINDING*/, &fbo);
    const float s = fbo == 0 && gfx::TopDownSurface() ? 1.0f : -1.0f;
    j.v[0][1] = (y0 - 1.0f) * s; j.v[0][3] = (y1 - 1.0f) * s;
    gfx::glDisable(GL_SCISSOR_TEST);
    gfx::glDisable(GL_DEPTH_TEST);
    gfx::glDisable(GL_CULL_FACE);
    gfx::glEnable(GL_BLEND);
    gl.BlendEquation(0x8006 /*GL_FUNC_ADD*/);
    gfx::glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl.UseProgram(gl.prog);
    gl.Uniform4fv(gl.numbers, kNumbers, &j.v[0][0]);
    gl.ActiveTexture(0x84C0 /*GL_TEXTURE0*/);
    gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)(intptr_t)pic);
    gl.BindVertexArray(gl.vao);
    gfx::glDrawArrays(GL_TRIANGLES, 0, 6);
    gl.BindVertexArray(0);
}
} // namespace

namespace {
enum { kNone, kAeternum, kBinghoul, kGeas, kZorga, kAccursed, kVelitrus, kAngramalog, kHotaru, kTenshin, kAmakagami, kMalbriva, kPlagrixva, kBelial, kAstaroth };
// How fast they all play. Each one's own times are written at 1.
constexpr float kPace = 1.12f;
}

int Named(const char* name) {
    const std::string n = name ? name : "";
    return n == "aeternum" ? kAeternum : n == "binghoul" ? kBinghoul : n == "geas" ? kGeas : n == "zorga" ? kZorga : n == "accursed" ? kAccursed : n == "velitrus" ? kVelitrus : n == "angramalog" ? kAngramalog : n == "hotaru" ? kHotaru : n == "tenshin" ? kTenshin : n == "amakagami" ? kAmakagami : n == "malbriva" ? kMalbriva : n == "plagrixva" ? kPlagrixva : n == "belial" ? kBelial : n == "astaroth" ? kAstaroth : kNone;
}
const char* Picture(int which) { return which == kBinghoul ? vobingo::kPicture : which == kGeas ? geas::kPicture : which == kZorga ? zorga::kPicture : which == kAccursed ? accursed::kPicture : which == kVelitrus ? velitrus::kPicture : which == kAngramalog ? angramalog::kPicture : which == kHotaru ? hotaru::kPicture : which == kTenshin ? tenshin::kPicture : which == kAmakagami ? amakagami::kPicture : which == kMalbriva ? malbriva::kPicture : which == kPlagrixva ? plagrixva::kPicture : which == kBelial ? belial::kPicture : which == kAstaroth ? astaroth::kPicture : kPicture; }
float Duration(int which) { return (which == kBinghoul ? vobingo::kEnd : which == kGeas ? geas::kEnd : which == kZorga ? zorga::kEnd : which == kAccursed ? accursed::kEnd : which == kVelitrus ? velitrus::kEnd : which == kAngramalog ? angramalog::kEnd : which == kHotaru ? hotaru::kEnd : which == kTenshin ? tenshin::kEnd : which == kAmakagami ? amakagami::kEnd : which == kMalbriva ? malbriva::kEnd : which == kPlagrixva ? plagrixva::kEnd : which == kBelial ? belial::kEnd : which == kAstaroth ? astaroth::kEnd : kEnd) / kPace; }

void Warm(int which) {
    if (which == kBinghoul) { textures::PreloadUIAsync(vobingo::kPicture); return; }
    if (which == kGeas) { textures::PreloadUIAsync(geas::kPicture); return; }
    if (which == kZorga) { textures::PreloadUIAsync(zorga::kPicture); return; }
    if (which == kAccursed) { textures::PreloadUIAsync(accursed::kPicture); return; }
    if (which == kVelitrus) { textures::PreloadUIAsync(velitrus::kPicture); return; }
    if (which == kAngramalog) { textures::PreloadUIAsync(angramalog::kPicture); return; }
    if (which == kHotaru) { textures::PreloadUIAsync(hotaru::kPicture); return; }
    if (which == kTenshin) { textures::PreloadUIAsync(tenshin::kPicture); return; }
    if (which == kAmakagami) { textures::PreloadUIAsync(amakagami::kPicture); return; }
    if (which == kMalbriva) { textures::PreloadUIAsync(malbriva::kPicture); return; }
    if (which == kPlagrixva) { textures::PreloadUIAsync(plagrixva::kPicture); return; }
    if (which == kBelial) { textures::PreloadUIAsync(belial::kPicture); return; }
    if (which == kAstaroth) { textures::PreloadUIAsync(astaroth::kPicture); return; }
    if (g_stage == Stage::None) Start();
    if (g_stage != Stage::Bad) textures::PreloadUIAsync(kPicture);
}

int Ready(int which) {
    if (which == kBinghoul) return textures::GetUI(vobingo::kPicture) ? 1 : textures::UiLoading(vobingo::kPicture) ? 0 : -1;
    if (which == kGeas) return textures::GetUI(geas::kPicture) ? 1 : textures::UiLoading(geas::kPicture) ? 0 : -1;
    if (which == kZorga) return textures::GetUI(zorga::kPicture) ? 1 : textures::UiLoading(zorga::kPicture) ? 0 : -1;
    if (which == kAccursed) return textures::GetUI(accursed::kPicture) ? 1 : textures::UiLoading(accursed::kPicture) ? 0 : -1;
    if (which == kVelitrus) return textures::GetUI(velitrus::kPicture) ? 1 : textures::UiLoading(velitrus::kPicture) ? 0 : -1;
    if (which == kAngramalog) return textures::GetUI(angramalog::kPicture) ? 1 : textures::UiLoading(angramalog::kPicture) ? 0 : -1;
    if (which == kHotaru) return textures::GetUI(hotaru::kPicture) ? 1 : textures::UiLoading(hotaru::kPicture) ? 0 : -1;
    if (which == kTenshin) return textures::GetUI(tenshin::kPicture) ? 1 : textures::UiLoading(tenshin::kPicture) ? 0 : -1;
    if (which == kAmakagami) return textures::GetUI(amakagami::kPicture) ? 1 : textures::UiLoading(amakagami::kPicture) ? 0 : -1;
    if (which == kMalbriva) return textures::GetUI(malbriva::kPicture) ? 1 : textures::UiLoading(malbriva::kPicture) ? 0 : -1;
    if (which == kPlagrixva) return textures::GetUI(plagrixva::kPicture) ? 1 : textures::UiLoading(plagrixva::kPicture) ? 0 : -1;
    if (which == kBelial) return textures::GetUI(belial::kPicture) ? 1 : textures::UiLoading(belial::kPicture) ? 0 : -1;
    if (which == kAstaroth) return textures::GetUI(astaroth::kPicture) ? 1 : textures::UiLoading(astaroth::kPicture) ? 0 : -1;
    const Stage at = Look();
    if (at != Stage::Good) return at == Stage::Bad ? -1 : 0;
    if (textures::GetUI(kPicture)) return 1;
    return textures::UiLoading(kPicture) ? 0 : -1;
}

void Draw(int which, ImDrawList* dl, float t, float board_x, float board_y, bool top_down) {
    if (!dl || t < 0.0f || t >= Duration(which) || Ready(which) != 1) return;
    t *= kPace;
    const int frame = ImGui::GetFrameCount();
    g_veil_frame = frame;
    if (which == kBinghoul) { g_veil = vobingo::Draw(dl, textures::GetUI(vobingo::kPicture), t, board_x, board_y); return; }
    if (which == kGeas) { g_veil = geas::Draw(dl, textures::GetUI(geas::kPicture), t, board_x, board_y); return; }
    if (which == kZorga) { g_veil = zorga::Draw(dl, textures::GetUI(zorga::kPicture), t, board_x, board_y); return; }
    if (which == kAccursed) { g_veil = accursed::Draw(dl, textures::GetUI(accursed::kPicture), t, board_x, board_y); return; }
    if (which == kVelitrus) { g_veil = velitrus::Draw(dl, textures::GetUI(velitrus::kPicture), t, board_x, board_y); return; }
    if (which == kAngramalog) { g_veil = angramalog::Draw(dl, textures::GetUI(angramalog::kPicture), t, board_x, board_y); return; }
    if (which == kHotaru) { g_veil = hotaru::Draw(dl, textures::GetUI(hotaru::kPicture), t, board_x, board_y); return; }
    if (which == kTenshin) { g_veil = tenshin::Draw(dl, textures::GetUI(tenshin::kPicture), t, board_x, board_y); return; }
    if (which == kAmakagami) { g_veil = amakagami::Draw(dl, textures::GetUI(amakagami::kPicture), t, board_x, board_y); return; }
    if (which == kMalbriva) { g_veil = malbriva::Draw(dl, textures::GetUI(malbriva::kPicture), t, board_x, board_y); return; }
    if (which == kPlagrixva) { g_veil = plagrixva::Draw(dl, textures::GetUI(plagrixva::kPicture), t, board_x, board_y); return; }
    if (which == kBelial) { g_veil = belial::Draw(dl, textures::GetUI(belial::kPicture), t, board_x, board_y); return; }
    if (which == kAstaroth) { g_veil = astaroth::Draw(dl, textures::GetUI(astaroth::kPicture), t, board_x, board_y); return; }
    if (frame != g_jobs_frame) { g_jobs.clear(); g_jobs_frame = frame; }
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    if (ds.x <= 0.0f || ds.y <= 0.0f) return;
    Job j{};
    j.dispW = ds.x; j.dispH = ds.y;
    Numbers(j, t, board_x, board_y, top_down);
    g_jobs.push_back(j);
    g_veil = j.v[7][2];
    dl->AddCallback(DrawCallback, (void*)(intptr_t)(g_jobs.size() - 1));
    dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

float Veil() { return g_veil_frame == ImGui::GetFrameCount() ? g_veil : 0.0f; }

void Release() {
    textures::ReleaseUI(kPicture);
    textures::ReleaseUI(vobingo::kPicture);
    textures::ReleaseUI(geas::kPicture);
    textures::ReleaseUI(zorga::kPicture);
    textures::ReleaseUI(accursed::kPicture);
    textures::ReleaseUI(velitrus::kPicture);
    textures::ReleaseUI(angramalog::kPicture);
    textures::ReleaseUI(hotaru::kPicture);
    textures::ReleaseUI(tenshin::kPicture);
    textures::ReleaseUI(amakagami::kPicture);
    textures::ReleaseUI(malbriva::kPicture);
    textures::ReleaseUI(plagrixva::kPicture);
    textures::ReleaseUI(belial::kPicture);
    textures::ReleaseUI(astaroth::kPicture);
}

void Shutdown() {
    if (g_stage == Stage::None) return;
    if (g_worker.joinable()) g_worker.join();
#ifdef _WIN32
    if (gfx::Native()) { if (gpu::Vulkan()) gpu::signature_vk::Shutdown(); else gpu::signature::Shutdown(); }
    else
#endif
    {
        if (gl.prog) gl.DeleteProgram(gl.prog);
        if (gl.vao) gl.DeleteVertexArrays(1, &gl.vao);
        gl.prog = gl.vao = 0;
    }
    g_stage = Stage::None;
}

} // namespace kaidan::signature_fx
