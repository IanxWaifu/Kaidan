// ─────────────────────────────────────────────────────────────────────────────
// aux_window.cpp  —  see aux_window.hpp for why these two live together.
// ─────────────────────────────────────────────────────────────────────────────
#include "ui/aux_window.hpp"
#include "ui/textures.hpp"

#include "ui/skin.hpp"
#include "imgui.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl3.h"

#include <SDL.h>
#include <SDL_opengl.h>
#include "graphics.hpp"
#include "native_gpu.hpp"
#include <cstdlib>
#include <cstring>
#include <vector>
#include <GL/gl.h>

namespace kaidan { namespace engine { void DebugLog(const char* fmt, ...); } }

namespace kaidan::auxwin {

namespace {
// ── What an auxiliary window actually costs ──────────────────────────────────
//
// The [perf] line measures the MAIN window's frame and nothing else, so when Aimer
// reported the card editor pushing the process to 8-9% CPU — roughly double a
// duel — there was no number anywhere for the thing he was pointing at. The main
// window's own cost in those seconds reads a healthy 1.7ms/frame; the editor's
// frame is a second full ImGui build, layout and draw, and it was invisible.
//
// One slot per window rather than one accumulator for all of them: see the
// header for why subtracting one window's total from another's is not a
// measurement. Two slots is enough for the two windows that exist; a third
// auxiliary window would need one more, and the lookup is a string compare over
// a list this short, once a frame.
//
// Reported once a second and only while a window is actually being drawn, so it
// costs nothing when no auxiliary window is open.
struct AuxSlot {
    const char* name    = nullptr;
    double   build_ms   = 0.0;   // ImGui NewFrame + body + Render
    double   present_ms = 0.0;   // clear + RenderDrawData + SwapWindow
    double   mkcur_ms   = 0.0;   // SDL_GL_MakeCurrent, in and back out
    double   ival_ms    = 0.0;   // swap-interval Get + Set(0) + Set(restore)
    double   worst      = 0.0;   // worst WHOLE frame in the window
    unsigned n          = 0;
    Uint32   t0         = 0;
};
AuxSlot g_slots[4];

// ── The saved MAIN-window state, restored ONCE per presented frame ──────────
//
// Every auxiliary window used to switch back to the main context the instant it
// had swapped, so two open windows cost FOUR SDL_GL_MakeCurrent calls a frame:
// into the editor, back to main, into Artwork, back to main. The measurement
// says that is the entire cost — Artwork's frame is 2.39ms of which 2.27ms is
// mkcur, against a `build` of 0.04ms — so the switches, not the drawing, are
// what to remove.
//
// The two windows render back to back in app.cpp with nothing between them that
// touches GL, so the bounce through main in the middle is pure waste. The first
// RenderFrame of a presented frame saves main's context and interval here, each
// window then switches straight into the next, and EndAuxFrames puts main back
// once at the end. Four switches become three, and two interval restores become
// one.
//
// The per-window SDL_GL_SetSwapInterval(0) is deliberately NOT deferred with it.
// Whether the interval is per-drawable or per-share-group on WGL is exactly the
// kind of thing this file has already been bitten by, and setting it once for
// the first window would, if it turns out to be per-drawable, leave the second
// window swapping on a vblank — a 13.89ms stall traded for a 0.01ms saving. It
// costs Artwork 0.01ms a frame to keep. Not a trade worth making.
bool          g_saved      = false;
ImGuiContext* g_prev_ctx   = nullptr;
SDL_Window*   g_prev_win   = nullptr;
SDL_GLContext g_prev_glctx = nullptr;
int           g_prev_ival  = 1;

// The single restore, measured on its own. `mkcur` in each window's line is now
// purely the switch INTO that window, so the two directions are separated
// without needing another field.
// Split the same two ways as a window's own line, because the measurement that
// made this call visible also made it the whole remaining cost — and it lumped
// two different driver calls together.
//
// Round 149's result: the Artwork window's own frame fell from 2.39ms to 0.31ms
// (mkcur 2.27 -> 0.21), which is the switch INTO it. What the deferral did NOT
// remove is the switch back out, and this line now carries it:
//
//   editor only        [aux] restore  6.0ms/s over 28 frames (avg 0.22ms)
//   editor + Artwork   [aux] restore 63.4ms/s over 28 frames (avg 2.26ms)
//
// The SAME call, ten times dearer, depending only on which context it is leaving.
// That is the finding, and it is not something to guess the mechanism of: the two
// candidates are the context switch (wglMakeCurrent flushing the outgoing
// context, i.e. waiting on the Artwork window's just-queued present) and the
// swap-interval restore. They are separated here for the same reason mkcur and
// ival were separated in the window lines, and with the same consequence — one of
// them is removable and the other one is not.
double   g_restore_mkcur = 0.0;
double   g_restore_ival  = 0.0;
double   g_restore_worst = 0.0;
unsigned g_restore_n     = 0;
Uint32   g_restore_t0    = 0;

AuxSlot& SlotFor(const char* name) {
    for (AuxSlot& s : g_slots) {
        if (s.name && std::strcmp(s.name, name) == 0) return s;
        if (!s.name) { s.name = name; return s; }
    }
    return g_slots[0];   // more windows than slots: fold into the first
}

// Milliseconds between two performance counter reads.
inline double MsBetween(Uint64 a, Uint64 b) {
    return (double)(b - a) * 1000.0 / (double)SDL_GetPerformanceFrequency();
}
// Dev: KAIDAN_DEV_AUX_SHOT=<path.bmp> saves the editor window's 60th frame,
// so its renderers can be compared (see KAIDAN_DEV_OPEN_EDITOR in app.cpp).
void DevShot(SDL_Window* win, const char* name) {
    static const char* path = std::getenv("KAIDAN_DEV_AUX_SHOT");
    static int frames = 0;
    if (!path || !*path || std::strcmp(name, "editor") != 0 || ++frames != 60) return;
    std::vector<unsigned char> px;
    int w = 0, h = 0;
    if (gfx::Native()) {
        if (!gpu::CaptureWindow(win, px, w, h)) return;
    } else {
        gfx::GetDrawableSize(win, &w, &h);
        if (w <= 0 || h <= 0) return;
        std::vector<unsigned char> up((size_t)w * h * 4);
        gfx::glPixelStorei(GL_PACK_ALIGNMENT, 1);
        gfx::glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, up.data());
        px.resize(up.size());
        const bool topDown = gfx::TopDownSurface();
        for (int y = 0; y < h; ++y)
            std::memcpy(px.data() + (size_t)y * w * 4, up.data() + (size_t)(topDown ? y : h - 1 - y) * w * 4, (size_t)w * 4);
    }
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    if (SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom(px.data(), w, h, 32, w * 4, SDL_PIXELFORMAT_ABGR8888)) {
        SDL_SaveBMP(s, path);
        SDL_FreeSurface(s);
        engine::DebugLog("[dev] editor window shot -> %s (%dx%d)\n", path, w, h);
    }
}
} // namespace

Uint32 EventWindowID(const SDL_Event& e) {
    switch (e.type) {
        case SDL_WINDOWEVENT:                              return e.window.windowID;
        case SDL_KEYDOWN: case SDL_KEYUP:                  return e.key.windowID;
        case SDL_TEXTINPUT:                                return e.text.windowID;
        case SDL_TEXTEDITING:                              return e.edit.windowID;
        case SDL_MOUSEMOTION:                              return e.motion.windowID;
        case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP:  return e.button.windowID;
        case SDL_MOUSEWHEEL:                               return e.wheel.windowID;
        case SDL_DROPFILE: case SDL_DROPTEXT:
        case SDL_DROPBEGIN: case SDL_DROPCOMPLETE:         return e.drop.windowID;
        default:                                           return 0;
    }
}

void RenderFrame(SDL_Window* win, SDL_GLContext glctx, ImGuiContext* ctx,
                 void (*body)(), const char* name) {
    if (!win || !glctx || !ctx || !body) return;
    if (!name) name = "aux";

    const Uint64 t_begin = SDL_GetPerformanceCounter();

    // Only the FIRST auxiliary window of a presented frame saves main's state;
    // the rest inherit it and EndAuxFrames puts it back once. Reading the
    // interval while main's context is still current is the whole reason this is
    // captured here rather than in EndAuxFrames.
    if (!g_saved) {
        g_prev_ctx   = ImGui::GetCurrentContext();
        g_prev_win   = gfx::GetCurrentWindow();
        g_prev_glctx = gfx::GetCurrentContext();
        g_prev_ival  = gfx::GetSwapInterval();
        g_saved      = true;
    }

    const Uint64 t_i0 = SDL_GetPerformanceCounter();
    gfx::MakeCurrent(win, glctx);
    const Uint64 t_m0 = SDL_GetPerformanceCounter();
    gfx::SetSwapInterval(0);            // this window only: no second vblank wait
    const Uint64 t_i1 = SDL_GetPerformanceCounter();

    ImGui::SetCurrentContext(ctx);

    const Uint64 t_build0 = SDL_GetPerformanceCounter();

    // false = auxiliary. This window gets its own upload budget and a turn of the
    // upload pump, and nothing else: the frame counter and the variant-cache
    // resize purge are per-presented-frame and belong to the main window alone.
    // Running them here made the height test alternate between two windows and
    // purge every pre-filtered card variant twice a frame.
    textures::BeginFrame(/*primary=*/false);

    if (gfx::Native()) gpu::WindowNewFrame();
    else ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    body();

    kaidan::ui::skin::DrawScrollbars();   // repaint ImGui's scrollbars in the game's style
    ImGui::Render();

    const Uint64 t_present0 = SDL_GetPerformanceCounter();

    if (gfx::Native()) {
        static const float kClear[4] = { 0.031f, 0.031f, 0.047f, 1.0f };
        gpu::RenderWindow(win, ImGui::GetDrawData(), kClear);
    } else {
        int w = 0, h = 0;
        gfx::GetDrawableSize(win, &w, &h);
        gfx::glViewport(0, 0, w, h);
        gfx::glClearColor(0.031f, 0.031f, 0.047f, 1.0f);
        gfx::glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
    DevShot(win, name);
    gfx::SwapWindow(win);

    // No restore here: this window's context simply stays current for whichever
    // auxiliary window renders next, and EndAuxFrames hands main back at the end.
    const Uint64 t_end = SDL_GetPerformanceCounter();

    AuxSlot& sl = SlotFor(name);
    const double build   = MsBetween(t_build0,   t_present0);
    const double present = MsBetween(t_present0, t_end);
    // Both ends of the context dance: entering it before the build, and leaving
    // it after the swap. One number, because one fix would remove both.
    // The two halves of the old `ctx` number, separated because they have
    // completely different fixes. Round 147 measured ctx at 2.01ms of the crop
    // window's 2.11ms frame — 95% of it — against a `build` of 0.03ms, so the
    // crop UI is not and never was the cost. What is left is which of these two
    // driver calls it is:
    //   mkcur  the context switch itself. On WGL this flushes the outgoing
    //          context, and there is no cheap way around it short of not
    //          switching per window.
    //   ival   wglGetSwapIntervalEXT + two wglSwapIntervalEXT. These exist only
    //          because the contexts SHARE and the interval follows the share
    //          group. If the time is here, it is removable: set 0 once before
    //          the first auxiliary window and restore once after the last,
    //          rather than four calls a frame for two windows.
    const double mkcur   = MsBetween(t_i0,   t_m0);   // switch INTO this window
    const double ival    = MsBetween(t_begin, t_i0)   // save (first window only)
                         + MsBetween(t_m0,   t_i1);   // SetSwapInterval(0)
    const double whole   = MsBetween(t_begin, t_end);

    sl.build_ms   += build;
    sl.present_ms += present;
    sl.mkcur_ms   += mkcur;
    sl.ival_ms    += ival;
    if (whole > sl.worst) sl.worst = whole;
    ++sl.n;

    const Uint32 now = SDL_GetTicks();
    if (sl.t0 == 0) sl.t0 = now;
    else if (now - sl.t0 >= 1000u) {
        const double total = sl.build_ms + sl.present_ms + sl.mkcur_ms + sl.ival_ms;
        engine::DebugLog("[aux] %-6s %.1fms/s over %u frames (avg %.2fms worst %.2fms) "
                         "build %.1f/%.2fms present %.1f/%.2fms "
                         "mkcur %.1f/%.2fms ival %.1f/%.2fms\n",
                         sl.name, total, sl.n,
                         sl.n ? total / (double)sl.n : 0.0, sl.worst,
                         sl.build_ms,   sl.n ? sl.build_ms   / (double)sl.n : 0.0,
                         sl.present_ms, sl.n ? sl.present_ms / (double)sl.n : 0.0,
                         sl.mkcur_ms,   sl.n ? sl.mkcur_ms   / (double)sl.n : 0.0,
                         sl.ival_ms,    sl.n ? sl.ival_ms    / (double)sl.n : 0.0);
        sl.build_ms = sl.present_ms = sl.mkcur_ms = sl.ival_ms = 0.0;
        sl.worst = 0.0; sl.n = 0; sl.t0 = now;
    }
}

SDL_Window*   MainWindow()      { return g_saved ? g_prev_win   : gfx::GetCurrentWindow(); }
SDL_GLContext MainGLContext()   { return g_saved ? g_prev_glctx : gfx::GetCurrentContext(); }
ImGuiContext* MainImGuiContext(){ return g_saved ? g_prev_ctx   : ImGui::GetCurrentContext(); }

void EndAuxFrames() {
    if (!g_saved) return;                 // no auxiliary window drew this frame
    g_saved = false;

    const Uint64 t0 = SDL_GetPerformanceCounter();
    ImGui::SetCurrentContext(g_prev_ctx);
    gfx::MakeCurrent(g_prev_win, g_prev_glctx);
    const Uint64 t1 = SDL_GetPerformanceCounter();
    gfx::SetSwapInterval(g_prev_ival);  // give the main window its vsync back
    const Uint64 t2 = SDL_GetPerformanceCounter();

    const double mkcur = MsBetween(t0, t1);
    const double ival  = MsBetween(t1, t2);
    g_restore_mkcur += mkcur;
    g_restore_ival  += ival;
    if (mkcur + ival > g_restore_worst) g_restore_worst = mkcur + ival;
    ++g_restore_n;

    const Uint32 now = SDL_GetTicks();
    if (g_restore_t0 == 0) g_restore_t0 = now;
    else if (now - g_restore_t0 >= 1000u) {
        const double total = g_restore_mkcur + g_restore_ival;
        engine::DebugLog("[aux] restore %.1fms/s over %u frames (avg %.2fms worst %.2fms) "
                         "mkcur %.1f/%.2fms ival %.1f/%.2fms\n",
                         total, g_restore_n,
                         g_restore_n ? total / (double)g_restore_n : 0.0,
                         g_restore_worst,
                         g_restore_mkcur, g_restore_n ? g_restore_mkcur / (double)g_restore_n : 0.0,
                         g_restore_ival,  g_restore_n ? g_restore_ival  / (double)g_restore_n : 0.0);
        g_restore_mkcur = 0.0; g_restore_ival = 0.0;
        g_restore_worst = 0.0; g_restore_n = 0; g_restore_t0 = now;
    }
}

float DisplayScale() {
    // Display 0 rather than the window's own: this is called while CREATING a
    // window, so there is no window to ask about yet, and every caller centres on
    // the primary display anyway.
    float ddpi = 0.0f;
    if (SDL_GetDisplayDPI(0, &ddpi, nullptr, nullptr) != 0 || ddpi <= 0.0f)
        return 1.0f;
    float k = ddpi / 96.0f;
    // Never below 1.0 — a display reporting less than 96 DPI would otherwise
    // SHRINK windows that were already sized for it — and never above 3.0, which
    // is past any real Windows scaling setting and into "the driver is lying".
    if (k < 1.0f) k = 1.0f;
    if (k > 3.0f) k = 3.0f;
    return k;
}

} // namespace kaidan::auxwin
