// ─────────────────────────────────────────────────────────────────────────────
// app.cpp  —  SDL2 + OpenGL + ImGui initialisation and main loop
// ─────────────────────────────────────────────────────────────────────────────

#include "app.hpp"
#include "ui/theme.hpp"
#include "ui/skin.hpp"        // ClaimEscape / EscapeClaimed — the Escape router
#include "ui/fonts.hpp"
#include "ui/settings_overlay.hpp"
#include "ui/textures.hpp"
#include "ui/menu_bg.hpp"
#include "ui/cutin_fx.hpp"
#include "ui/signature_fx.hpp"
#include "ui/card_editor.hpp"
#include "ui/editor_window.hpp"
#include "ui/crop_window.hpp"
#include "ui/aux_window.hpp"
#include "audio/music.hpp"
#include "audio/sfx.hpp"
#include "util/open_path.hpp"   // crash report folder
#include "replay.hpp"
#include "ui/whats_new.hpp"
#include "prefs.hpp"        // prefs::Tick / Flush — deferred settings writes
#include "duel_state.hpp"
#include "card_db.hpp"
#include "file_scan.hpp"
#include "strings.hpp"
#include "duel_engine.hpp"   // engine::DebugLog — startup timing
#include "screens/all_screens.hpp"
#include "net/lan.hpp"
#include "net/bot_bridge.hpp"
#include "net/ping.hpp"
#include "net/repo_sync.hpp"
#include "updater.hpp"
#include "video/video.hpp"   // video::TakeStats — background-video cost breakdown

#include "imgui.h"
#include "imgui_internal.h"   // InputEventsQueue — mouse is remapped into stage space
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl3.h"
#ifdef KAIDAN_NATIVE_REPLAY
#include "native/replay.hpp"
#include "screens/screen_duel_zonefx.hpp"
#endif

#include <SDL.h>
#if defined(_WIN32)
#include <SDL_opengl.h>
#include "graphics.hpp"
#include "dev_net.hpp"
#include "ui/rps.hpp"
#include "native_gpu.hpp"
#else
#include <GL/gl.h>
#endif

#include <cmath>
#include <ctime>
#include <string>
#include <cstring>            // std::floor — letterbox stage is snapped to whole pixels
#include <cfloat>           // FLT_MAX — the backend's "pointer outside" sentinel
#include <filesystem>       // std::filesystem::exists — which Cinzel Decorative cut is on disk
#include <cstdlib>          // std::abs(int) — aspect-locked resize deltas, std::abort
#include <cstdio>           // std::snprintf — crash handler formats without allocating
#include <exception>        // std::set_terminate
#include <thread>           // the start-up card/strings loader
#include <memory>
#include <array>
#include <vector>
#include <algorithm>

static bool g_dev_step60 = false;   // see KAIDAN_DEV_STEP
namespace kaidan {


// ── Internal: screen instances live here ─────────────────────────────────────
static std::unique_ptr<IScreen> g_screens[6];

static IScreen* ScreenFor(Screen s) {
    return g_screens[static_cast<int>(s)].get();
}

// ── Covered-transition state ─────────────────────────────────────────────────
// File-static rather than App members so app.hpp doesn't have to grow an enum
// and four fields that nothing outside this file ever names. There is exactly
// one App, so a single instance's worth of state is all that can ever exist.
//
// The phases, in order:
//   Idle     nothing happening, curtain alpha is 0, DrawCurtain returns early.
//   Closing  the request has been made and the curtain is easing UP from
//            transparent to black over kCloseMs. The action has not run and
//            the outgoing screen keeps rendering underneath, so what the
//            player sees is the interface they were using dimming away.
//   Raised   the curtain reached full black. Exactly one frame is spent here,
//            and it is the frame that gets PRESENTED — which is the entire
//            point. Running the action any earlier would pay its cost before
//            anything black had reached the glass, and the player would see
//            the freeze.
//   Working  the action has run. Hold opaque until kHoldMs has elapsed since it
//            finished, then fade.
//   Fading   easing alpha down over kFadeMs; back to Idle at zero.
enum class TransPhase { Idle, Closing, Raised, Working, Fading };

// ── Fixed-aspect stage ───────────────────────────────────────────────────────
// The game lays out in ONE aspect ratio and is letterboxed inside whatever shape
// the window happens to be, instead of being stretched to fill it.
//
// Everything on screen is positioned as a fraction of io.DisplaySize — the mat,
// the hand arcs, the LP bars, the panels — so handing that a 21:9 window made
// the board genuinely wider rather than bigger, and a tall one squashed it. The
// art was drawn for one shape; this keeps it in that shape and pays for the
// mismatch in bars, which is what every game that cares about its layout does.
//
// 16:9 to match the reference the UI scale curve is already built against (a
// 2560x1440 window, see theme::SetUIScaleFromWindow).
//
// The mechanism is two lines in two places, and deliberately nothing else:
//   • BeginFrame shrinks io.DisplaySize to the stage, so every screen lays out
//     inside it without knowing this exists, and offsets the mouse to match.
//   • EndFrame patches the finished draw data's DisplayPos/DisplaySize so the
//     backend's ortho and scissor place that stage in the middle of the real
//     window. No screen code changes, no coordinate translation per widget.
constexpr float kStageAspect = 16.0f / 9.0f;

static float g_stage_x = 0.0f, g_stage_y = 0.0f;   // bar sizes (top-left offset)
static float g_stage_w = 0.0f, g_stage_h = 0.0f;   // the laid-out area
static float g_win_w   = 0.0f, g_win_h   = 0.0f;   // the real window

// See BeginFrame: a popup open when the frame began owns this frame's Escape.
static bool  g_popup_open_at_start = false;

static TransPhase            g_trans_phase = TransPhase::Idle;
static std::function<void()> g_trans_action;
static uint32_t              g_trans_close_ms     = 0;
static uint32_t              g_trans_work_done_ms = 0;
static float                 g_curtain_a = 0.0f;

// ── Why there is a Closing phase now ─────────────────────────────────────────
// There wasn't one. RequestTransition set g_curtain_a straight to 1.0 and the
// very next presented frame was solid black — a one-frame cut from a fully lit
// interface to nothing. That is the "abrupt" part: the transition only ever
// faded on the way IN, so every screen change read as a hard slam followed by a
// gentle arrival, which is worse than either being hard or both being soft.
//
// Closing costs nothing that the old snap didn't already cost, because these
// frames are spent rendering the OUTGOING screen, which was already up and warm.
// The deferred action still runs against a frame that was presented fully black
// — Closing hands over to Raised only once alpha has actually reached 1.0 and
// been drawn — so the property the whole mechanism exists for is untouched.
//
// ── Durations ────────────────────────────────────────────────────────────────
// The old hold was 1200 ms measured from the action finishing, of which the last
// 260 was the fade — so 940 ms of dead black on every screen change, on top of
// however long the action itself stalled. That is long enough to feel like the
// game stopped responding rather than like it moved.
//
// The budget now: 200 ms out, then the stall, then 460 ms opaque, then 240 ms
// back in. Just under a second of total cover versus the old 1200-plus-stall,
// and the part that was dead air is roughly halved.
//
// kHoldMs is still measured from the moment the action FINISHES, not from the
// request, so a slow StartDuel doesn't eat into the window the async texture
// workers get, and it is still deliberately a CONSTANT: a hold that waited on
// "are the textures in yet" would run for a different length on each machine,
// and in a LAN duel that means two players staring at boards that came up at
// different times. 460 ms of opaque at 60 Hz is ~27 frames, and the uploader
// takes 8 textures a frame, so ~220 are in before the fade even starts — with
// another ~14 frames' worth landing during it, behind a curtain that is still
// mostly black over the first half.
static constexpr uint32_t kCloseMs = 200;
static constexpr uint32_t kHoldMs  = 700;
static constexpr uint32_t kFadeMs  = 240;

// ── The QUICK profile ────────────────────────────────────────────────────────
// A plain screen change has nothing to hide but itself: no deck shuffle, no Lua
// compile, just OnExit + OnEnter and one frame of un-solved layout. The Heavy
// numbers above would spend 700ms of black on that, which reads as a load screen
// where there is no load. These are the same three phases at about a third of
// the length — out fast, a breath of opaque while the swap happens, then a fade
// that is the longest part of it because that is the half the eye actually
// reads. (Round 213.)
static constexpr uint32_t kQuickCloseMs = 120;
static constexpr uint32_t kQuickHoldMs  = 260;
static constexpr uint32_t kQuickFadeMs  = 190;

// Which profile the in-flight transition is running.
static bool g_trans_quick = false;
// See RequestTransition's `in_place`: the action changes this screen's contents
// without navigating, so "the screen did not change" must not be read as "the
// action declined".
static bool g_trans_in_place = false;
static uint32_t TransCloseMs() { return g_trans_quick ? kQuickCloseMs : kCloseMs; }
static uint32_t TransHoldMs()  { return g_trans_quick ? kQuickHoldMs  : kHoldMs;  }
static uint32_t TransFadeMs()  { return g_trans_quick ? kQuickFadeMs  : kFadeMs;  }

// Smoothstep. Both ends of both fades run through this, so the curtain leaves
// and arrives at zero velocity — a linear ramp has a visible corner at each end
// where the alpha starts and stops moving, and that corner is most of what makes
// a short fade read as a cut.
static inline float TransEase(float f) {
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    return f * f * (3.0f - 2.0f * f);
}

// ── Last-words handler ───────────────────────────────────────────────────────
// A hard crash on Windows — an access violation, a stack overflow, a heap
// corruption __fastfail — terminates the process with no C++ unwinding, so every
// destructor, every buffered write and every "something went wrong" path is
// skipped. The result is an engine_log.txt that simply STOPS, which is precisely
// what the "minimize for a while, restore, it dies" report produced: a log whose
// last line is an ordinary one, with nothing to say what happened next.
//
// This makes the process say one last thing. It is deliberately as close to
// nothing as it can be — an exception filter runs in a corrupted process, so
// anything clever (allocating, locking, formatting through the CRT, touching a
// std::string) risks dying inside the handler and losing the line it exists to
// write. std::snprintf into a fixed stack buffer plus engine::DebugLog's
// fputs+fflush is about the most that can be justified.
//
// What the line is worth: the exception CODE names the failure class
// immediately. 0xC0000005 is an access violation (a dangling pointer — look at
// what was freed), and the read/write address distinguishes a null deref from a
// freed-heap walk. 0xC00000FD is a stack overflow (runaway recursion).
// 0xC0000374 is heap corruption, which means the damage was done earlier and
// elsewhere. Without this, all three look identical from the log: silence.
// Where the frame had got to when it died.
//
// The crash line already names the failure CLASS and the faulting address, which
// is what turned "the log just stops" into "null pointer read on the first frame
// after 81 minutes hidden". What it cannot say is WHICH CODE — an absolute PC is
// meaningless without the matching .pdb, and the module is ASLR-relocated so the
// number changes every launch.
//
// Two cheap additions fix that. This breadcrumb narrows the fault to a phase of
// the frame with no symbols needed at all, and the crash line below now prints
// the module base and the RVA (pc - base), which IS stable across launches and
// can be looked up directly in a linker .map.
//
// A plain global assigned a string literal: no allocation, no lock, no ordering
// requirement. Torn reads are not a concern because every value written is a
// pointer to a static literal that outlives the process.
namespace { const char* volatile g_crash_phase = "startup"; }

// Performance counters bracketing SDL_GL_SwapWindow, so the frame-time watch
// can report CPU work and the present call's OWN duration separately. Round
// 106 found that a driver's vsync wait lives inside the present call and is
// implemented as a SPIN, not a sleep — g_pc_before_swap existed to keep that
// spin out of the "cpu avg" number; g_pc_after_swap (added for the Round 110
// FPS-cap investigation) is what actually MEASURES it, as "present=" in the
// 1s line, instead of just excluding it and hoping the exclusion is enough.
// Both are written once per frame in EndFrame, read once per frame in Run —
// same thread, no synchronisation needed.
namespace { Uint64 g_pc_before_swap = 0; Uint64 g_pc_after_swap = 0; }
static inline void CrashPhase(const char* p) { g_crash_phase = p; }

// Wheel travel held back from ImGui and released a little each frame (smooth
// scrolling), and a queued card-database reload (0 none, 1 announce, 2 run).
static float g_wheel_pending_x = 0.0f, g_wheel_pending_y = 0.0f;
// Add wheel travel to what is held back. Turning the other way must reverse
// at once: netted against the glide, as it first was, three quick notches
// down and one up still moved the page DOWN and up-down-up read as a pause.
// But a hard flick also throws in a stray notch the other way (the wheel's
// sensor bounces, more so on a worn wheel), and dropping the glide for that
// stopped a long scroll dead after a moment of travel. Told apart by timing:
// no hand turns a wheel back within 80 ms of a notch the other way, so an
// opposite notch that close behind is held, not obeyed. A second one within
// the hold makes it a real reversal; a notch the old way, or 150 ms with
// nothing more, drops it as a bounce. Later than 80 ms, it reverses at once.
static int    g_wheel_dir     = 0;      // direction of the last believed notch
static Uint32 g_wheel_dir_ms  = 0;      // and when it came
static float  g_wheel_rev_y   = 0.0f;   // other-way travel not yet believed
static Uint32 g_wheel_rev_ms  = 0;
static void QueueWheel(float dx, float dy) {
    if (dx != 0.0f && g_wheel_pending_x != 0.0f && (dx > 0.0f) != (g_wheel_pending_x > 0.0f)) g_wheel_pending_x = 0.0f;
    g_wheel_pending_x += dx;
    if (dy == 0.0f) return;
    const Uint32 now = SDL_GetTicks();
    const int dir = dy > 0.0f ? 1 : -1;
    if (g_wheel_dir == 0 || dir == g_wheel_dir) {           // the same way: carry on
        g_wheel_rev_y = 0.0f;                               // and any stray was a bounce
        if (g_wheel_pending_y != 0.0f && (g_wheel_pending_y > 0.0f) != (dy > 0.0f)) g_wheel_pending_y = 0.0f;
        g_wheel_pending_y += dy;
        g_wheel_dir = dir; g_wheel_dir_ms = now;
        return;
    }
    if (now - g_wheel_dir_ms >= 80 && g_wheel_rev_y == 0.0f) {   // a hand turned it back
        g_wheel_pending_y = dy;
        g_wheel_dir = dir; g_wheel_dir_ms = now;
        return;
    }
    if (g_wheel_rev_y == 0.0f) g_wheel_rev_ms = now;
    g_wheel_rev_y += dy;
    if (std::fabs(g_wheel_rev_y) >= 2.0f) {                 // two of them: it is meant
        g_wheel_pending_y = g_wheel_rev_y; g_wheel_rev_y = 0.0f;
        g_wheel_dir = dir; g_wheel_dir_ms = now;
    }
}
// Once a frame: a held stray that nothing has confirmed in 150 ms is dropped.
static void SettleWheelReverse() {
    if (g_wheel_rev_y != 0.0f && SDL_GetTicks() - g_wheel_rev_ms >= 150) g_wheel_rev_y = 0.0f;
}
static int   g_db_reload_pending = 0;
static bool  g_db_reload_again   = false;   // more changed while a load was building

// GPU-side frame timing (Round 113, the GPU-usage investigation). `cpu avg`
// above says how long WE spent building a frame's GL command stream; it says
// nothing about how long the GPU took to actually EXECUTE it, and "is there
// GPU work worth cutting" cannot be answered without that number — a driver
// idling at low clocks between wide, mostly-empty frames looks nothing like
// one genuinely saturated executing an expensive one, and the two call for
// opposite fixes. Guessing which one this is, the way three earlier rounds
// guessed at the CPU side before measuring, is exactly the mistake this
// project has already paid for once.
//
// GL_TIME_ELAPSED queries answer this directly, but the GPU is always some
// frames behind the CPU, so reading a query back the same frame it was
// recorded would stall the CPU waiting on the GPU — precisely the kind of
// wait the last several rounds removed from the CPU side. A small ring of
// query objects avoids that: each frame BEGINS a new query and only CHECKS
// an older one (already ended, GPU-side) for whether its result has arrived
// — never blocks, and a result not ready this frame is simply checked again
// next frame.
//
// `glGenQueries`/`glBeginQuery`/`glEndQuery`/`glGetQueryObject*` are not
// core-exported by opengl32.dll on Windows (only OpenGL 1.1 is), and this
// project carries no general GL function loader: imgui_impl_opengl3_loader.h
// is private to imgui_impl_opengl3.cpp and is deliberately stripped down to
// only the symbols ImGui's own backend calls — timer queries are not among
// them. So the handful of entry points needed here are resolved once, by
// hand, via SDL_GL_GetProcAddress (see GpuTimerInit(), called from Init()
// right after the context is made current). If a driver somehow doesn't
// expose them, gpu_supported stays false and every gpu= field below simply
// reads 0.00(0) instead of the app dereferencing a null function pointer.
namespace {
typedef unsigned long long KaidanGLuint64;   // our own name: avoids colliding
                                              // with any GLuint64 a transitive
                                              // include might define
#ifndef GL_QUERY_RESULT
#define GL_QUERY_RESULT 0x8866
#endif
#ifndef GL_QUERY_RESULT_AVAILABLE
#define GL_QUERY_RESULT_AVAILABLE 0x8867
#endif
#ifndef GL_TIME_ELAPSED
#define GL_TIME_ELAPSED 0x88BF
#endif

typedef void (APIENTRY *PFNKAIDANGENQUERIESPROC)(GLsizei n, GLuint* ids);
typedef void (APIENTRY *PFNKAIDANDELETEQUERIESPROC)(GLsizei n, const GLuint* ids);
typedef void (APIENTRY *PFNKAIDANBEGINQUERYPROC)(GLenum target, GLuint id);
typedef void (APIENTRY *PFNKAIDANENDQUERYPROC)(GLenum target);
typedef void (APIENTRY *PFNKAIDANGETQUERYOBJECTIVPROC)(GLuint id, GLenum pname, GLint* params);
typedef void (APIENTRY *PFNKAIDANGETQUERYOBJECTUI64VPROC)(GLuint id, GLenum pname, KaidanGLuint64* params);

PFNKAIDANGENQUERIESPROC          g_gpu_gen_queries     = nullptr;
PFNKAIDANDELETEQUERIESPROC       g_gpu_delete_queries  = nullptr;
PFNKAIDANBEGINQUERYPROC          g_gpu_begin_query     = nullptr;
PFNKAIDANENDQUERYPROC            g_gpu_end_query       = nullptr;
PFNKAIDANGETQUERYOBJECTIVPROC    g_gpu_get_query_iv    = nullptr;
PFNKAIDANGETQUERYOBJECTUI64VPROC g_gpu_get_query_ui64v = nullptr;
bool g_gpu_supported = false;
bool g_gpu_recording = false;
bool g_clear_skipped = false;

// Main UI submissions only. No GPU readback or dependency on timer support.
ImGui_ImplOpenGL3_Work g_uiWork;
constexpr int kGpuQuerySlots = 4;   // GPU is typically 1-3 frames behind; 4
                                    // leaves headroom without the ring ever
                                    // needing to grow.
GLuint g_gpu_query_ids[kGpuQuerySlots]     = { 0, 0, 0, 0 };
bool   g_gpu_query_pending[kGpuQuerySlots] = { false, false, false, false };
int    g_gpu_query_write = 0;   // slot the CURRENT frame's query is recorded into

// DirectX 11 and Vulkan (native): the same ring, as timestamp queries
// (gpu::Timer*); a sample that straddled a clock change is dropped there.
bool g_gpu_native = false;
// KAIDAN_DEV_RESIZE "min": when to restore the window again. No frames run
// while it is minimized, so the hidden-window loop does it.
Uint32 g_dev_restore_at = 0;

void GpuTimerInit() {
    if (gfx::Native()) {
        g_gpu_native = true;
        g_gpu_supported = gpu::TimerInit(kGpuQuerySlots);
        if (!g_gpu_supported)
            engine::DebugLog("[perf] gpu timer queries unavailable (Direct3D 11 timestamp queries)\n");
        return;
    }
    const char* sfx = "";
    auto load = [&](const char* base) {
        char name[64];
        std::snprintf(name, sizeof(name), "%s%s", base, sfx);
        return gfx::GetProcAddress(name);
    };
    g_gpu_gen_queries     = (PFNKAIDANGENQUERIESPROC)         load("glGenQueries");
    g_gpu_delete_queries  = (PFNKAIDANDELETEQUERIESPROC)      load("glDeleteQueries");
    g_gpu_begin_query     = (PFNKAIDANBEGINQUERYPROC)         load("glBeginQuery");
    g_gpu_end_query       = (PFNKAIDANENDQUERYPROC)           load("glEndQuery");
    g_gpu_get_query_iv    = (PFNKAIDANGETQUERYOBJECTIVPROC)   load("glGetQueryObjectiv");
    g_gpu_get_query_ui64v = (PFNKAIDANGETQUERYOBJECTUI64VPROC)load("glGetQueryObjectui64v");

    g_gpu_supported = g_gpu_gen_queries && g_gpu_delete_queries && g_gpu_begin_query &&
                       g_gpu_end_query && g_gpu_get_query_iv && g_gpu_get_query_ui64v;
    if (g_gpu_supported) {
        g_gpu_gen_queries(kGpuQuerySlots, g_gpu_query_ids);
    } else {
        engine::DebugLog(
            "[perf] gpu timer queries unavailable (driver did not expose "
            "glGenQueries/glBeginQuery/glEndQuery/glGetQueryObject*) -- "
            "gpu avg/worst will read 0.00\n");
    }
}
} // namespace

#if defined(_WIN32)
// NOMINMAX and WIN32_LEAN_AND_MEAN are not optional here. windows.h is being
// pulled in half way down a translation unit, so its min/max function-like
// macros would apply to every std::min / std::max BELOW this point — an error
// that reads as a bizarre template failure hundreds of lines away from its
// cause. LEAN_AND_MEAN keeps the rest of the Win32 surface (winsock included,
// which the net code has its own opinions about) out of this file entirely.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <SDL_syswm.h>
namespace {
// Show a test window under every other one, without taking the keyboard or a place on
// the taskbar.
void SendToBack(SDL_Window* w) {
    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(w, &wm)) return;
    const HWND h = wm.info.win.window;
    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
    if (IsIconic(h)) ShowWindow(h, SW_SHOWNOACTIVATE);
    SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
}
LONG WINAPI KaidanCrashFilter(EXCEPTION_POINTERS* ep) {
    char buf[512];
    const EXCEPTION_RECORD* er = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord : nullptr;
    if (er) {
        unsigned long long addr = 0, op = 0;
        // For an access violation the first parameter is 0=read, 1=write, 8=DEP,
        // and the second is the address that was touched. That pair is the whole
        // diagnosis for a dangling-pointer crash, so print it when it is there.
        if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
            op   = (unsigned long long)er->ExceptionInformation[0];
            addr = (unsigned long long)er->ExceptionInformation[1];
        }
        // RVA = pc - module base. The absolute pc is useless across launches
        // (ASLR moves the image); the RVA is not, and is exactly what a linker
        // .map file is indexed by, so this one number names the function.
        const unsigned char* base = (const unsigned char*)GetModuleHandleW(nullptr);
        const unsigned char* pc   = (const unsigned char*)er->ExceptionAddress;
        const unsigned long long rva =
            (base && pc >= base) ? (unsigned long long)(pc - base) : 0ull;
        std::snprintf(buf, sizeof(buf),
                      "[crash] code=0x%08lX %s%s addr=0x%llX  pc=0x%p base=0x%p "
                      "rva=0x%llX  phase=%s\n",
                      (unsigned long)er->ExceptionCode,
                      (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) ? "access-violation " : "",
                      (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
                          ? (op == 1 ? "writing" : op == 8 ? "executing" : "reading") : "",
                      addr, er->ExceptionAddress, (void*)base, rva,
                      g_crash_phase ? g_crash_phase : "?");
    } else {
        std::snprintf(buf, sizeof(buf), "[crash] unhandled exception (no record) phase=%s\n",
                      g_crash_phase ? g_crash_phase : "?");
    }
    engine::DebugLog("%s", buf);
    // Leave a marker for the next launch, which gathers the logs into a report
    // folder and tells the player where it is (see CollectCrashReport).
    if (FILE* mf = std::fopen("crash_pending.txt", "w")) { std::fputs(buf, mf); std::fclose(mf); }
    return EXCEPTION_CONTINUE_SEARCH;   // still let Windows report it normally
}
} // namespace
#else
static void SendToBack(SDL_Window* w) { SDL_ShowWindow(w); }
#endif

// ── Process-wide memory, for the [perf] line ─────────────────────────────────
// Every figure the [perf] line reported until now was a texture figure, and the
// texture figures add up to a fraction of what Task Manager shows. That gap is
// the whole of the remaining question — card database, decoded audio, decoder
// buffers, the GL driver's own copies of everything we upload, the CRT heap —
// and none of it can be attributed by reading the code, which is exactly the
// mistake that cost a round on the animation work. So read the real number from
// the OS and print it next to ours.
//
//   working set   the pages of ours currently resident, INCLUDING shared ones
//                 (the GL driver, SDL, every DLL): Task Manager's "Memory"
//                 column, and therefore the number being quoted at us.
//   private       pages belonging to this process alone. This is the one that
//                 MOVES when we free something — a working set can sit still
//                 because a DLL page stayed mapped, which would read as "the fix
//                 did nothing" when it did.
//
// Deliberately placed BELOW the windows.h include above rather than pulling in
// its own: including that header a second time higher up in the file would win
// the include guard and defeat the NOMINMAX defined there, breaking every
// std::min in this translation unit. K32GetProcessMemoryInfo lives in kernel32
// on anything since Vista, so this needs no new link library either.
#if defined(_WIN32)
#include <psapi.h>
// Belt and braces: with PSAPI_VERSION 2 (the default on any modern SDK) the
// entry point is the kernel32 forwarder and no import library is needed, but an
// older toolchain resolves it out of psapi.lib. Naming the library here rather
// than in CMakeLists keeps the whole of this diagnostic in one file, and linking
// a library that is not needed costs nothing.
#if defined(_MSC_VER)
#pragma comment(lib, "psapi.lib")
#endif
#endif
namespace {
// False when the platform cannot answer, in which case the line is omitted
// rather than printing a zero that would read as a win.
bool ProcessMemory(size_t* out_working, size_t* out_private) {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX pmc;
    ZeroMemory(&pmc, sizeof(pmc));
    pmc.cb = sizeof(pmc);
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(),
                                 (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc)))
        return false;
    if (out_working) *out_working = (size_t)pmc.WorkingSetSize;
    if (out_private) *out_private = (size_t)pmc.PrivateUsage;
    return true;
#else
    (void)out_working; (void)out_private;
    return false;
#endif
}
} // namespace

// std::terminate covers what the SEH filter does not: an uncaught C++ exception
// and, most relevantly here, a std::bad_alloc. This program keeps roughly half a
// gigabyte of textures resident, so "the allocation that finally failed" is a
// live hypothesis for the restore crash and deserves to be distinguishable from
// a pointer bug rather than looking the same in the log.
static void KaidanTerminateHandler() {
    engine::DebugLog("[crash] std::terminate — uncaught exception or bad_alloc  phase=%s\n",
                     g_crash_phase ? g_crash_phase : "?");
    std::abort();
}

// ── Crash reports ────────────────────────────────────────────────────────────
// If the last session ended in a crash it left crash_pending.txt behind. On the
// next launch, BEFORE this session writes a line of its own, copy that marker
// and the engine logs into crash_reports/<date-time>/ so they cannot be
// overwritten, and remember the folder so the menu can say where it is.
static std::string g_crash_report_dir;
static bool        g_crash_notice = false;
static void CollectCrashReport() {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists("crash_pending.txt", ec)) return;
    char stamp[32];
    {
        std::time_t now = std::time(nullptr);
        std::tm tmv{};
#if defined(_WIN32)
        localtime_s(&tmv, &now);
#else
        localtime_r(&now, &tmv);
#endif
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &tmv);
    }
    const fs::path dir = fs::path("crash_reports") / stamp;
    fs::create_directories(dir, ec);
    if (ec) return;
    for (const char* f : { "crash_pending.txt", "engine_log.txt", "engine_log_host.txt",
                           "engine_log_guest.txt", "kaidan_core_diag.txt" }) {
        std::error_code e2;
        if (fs::exists(f, e2)) fs::copy_file(f, dir / f, fs::copy_options::overwrite_existing, e2);
    }
    fs::remove("crash_pending.txt", ec);
    g_crash_report_dir = dir.string();
    g_crash_notice = true;
}

static void InstallCrashHandlers() {
#if defined(_WIN32)
    SetUnhandledExceptionFilter(KaidanCrashFilter);
#endif
    std::set_terminate(KaidanTerminateHandler);
}

// ─────────────────────────────────────────────────────────────────────────────
// Tell Windows this process draws its own pixels.
// ─────────────────────────────────────────────────────────────────────────────
// This is the fix for round 250: "his screen is very pixelated in comparison ...
// he even set the resolution in the graphics settings to match his screen's
// resolution but it remains this pixelated."
//
// The exe carried no application manifest (MSVC's default manifest says nothing
// about DPI) and nothing ever called the awareness API, so the process was
// DPI-UNAWARE. On any Windows display set above 100% scaling — which is the
// default Windows picks for most 1080p laptops and plenty of 1080p monitors —
// that means two things happen at once, and both of them are invisible from
// inside the program:
//
//   1. The desktop is VIRTUALISED. SDL_GetDisplayBounds and
//      SDL_GetDisplayUsableBounds come back in logical units, so a 1920x1080
//      panel at 150% reports itself as 1280x720. Every clamp below is then
//      measured against a screen two thirds the real size, which is exactly why
//      choosing "1920 x 1080" in the graphics settings changed nothing: the
//      window physically could not be told to be that big.
//
//   2. Whatever we do render is BITMAP-STRETCHED by the compositor on its way to
//      the panel. At 150% a 1280x720 render is blown up to 1920x1080 by DWM with
//      a bilinear filter and no knowledge of what any of it is. There is no
//      in-game setting that can undo that — the damage happens after we present.
//
// Declaring per-monitor-v2 awareness stops both. SDL then reports the display in
// real pixels, the resolution setting means what it says, and every pixel we draw
// lands on exactly one physical pixel.
//
// Done by hand rather than through a manifest so it travels with the source and
// cannot be lost by a build that forgets to attach one, and BEFORE SDL_Init —
// awareness is a process-wide, one-shot decision that the first window creation
// locks in.
//
// Three entry points, newest first. v2 is worth preferring for the non-client
// area — Windows rescales the title bar and menus with the monitor under it —
// but note what none of them do: with SDL_HINT_WINDOWS_DPI_SCALING left off (see
// the call site), nothing resizes the window when it is dragged between monitors
// of different scale. Windows used to do that FOR us precisely because the
// process was unaware. A window moved from a 100% monitor to a 150% one now keeps
// its pixel size and so looks physically smaller there until it is resized.
// Single-monitor and matched-monitor setups — which is nearly everyone — are
// unaffected, and everything it costs is bought back many times over by not
// having every pixel stretched. Worth a WM_DPICHANGED handler one day.
//
//   SetProcessDpiAwarenessContext  (user32,  Windows 10 1703+)
//   SetProcessDpiAwareness         (shcore,  Windows 8.1+)
//   SetProcessDPIAware             (user32,  Vista+)
// All three are resolved at runtime; none is linked against, so the exe still
// starts on a machine that has none of them.
#if defined(_WIN32)
// GetProcAddress hands back FARPROC and every Win32 codebase casts it to the
// real signature. The two compilers this tree is checked with disagree about how:
// GCC's -Wcast-function-type objects to casting FARPROC straight to another
// function pointer, and MSVC's C4054 objects to hopping through void* to avoid
// that. Wrapping the cast once means the argument happens in one place, and the
// three call sites below read as what they are.
template <typename Fn>
static Fn KaidanGetProc(HMODULE mod, const char* name) {
#if defined(__GNUC__)
#   pragma GCC diagnostic push
#   pragma GCC diagnostic ignored "-Wcast-function-type"
#endif
    return (Fn)::GetProcAddress(mod, name);
#if defined(__GNUC__)
#   pragma GCC diagnostic pop
#endif
}

static void KaidanMakeProcessDpiAware() {
    // Values from the Windows SDK, repeated here so this compiles against any
    // SDK version without pulling in shellscalingapi.h.
    typedef HANDLE KaidanDpiContext;
    const KaidanDpiContext kPerMonitorV2 = (KaidanDpiContext)(LONG_PTR)-4;

    if (HMODULE user32 = ::GetModuleHandleW(L"user32.dll")) {
        typedef BOOL (WINAPI *PFN_SetCtx)(KaidanDpiContext);
        if (auto set_ctx = KaidanGetProc<PFN_SetCtx>(
                               user32, "SetProcessDpiAwarenessContext")) {
            if (set_ctx(kPerMonitorV2)) return;
            // ERROR_ACCESS_DENIED here means awareness was already set (by a
            // manifest, or by a shim). That is a success for our purposes.
            if (::GetLastError() == ERROR_ACCESS_DENIED) return;
        }
    }
    // LOAD_LIBRARY_SEARCH_SYSTEM32, not a bare LoadLibraryW: shcore is not a
    // KnownDLL, so the default search order would look in the application
    // directory first — and that is bin/, a folder that sits next to SDL2.dll and
    // the FFmpeg DLLs and that a player's own tooling writes into. A file planted
    // there would get its DllMain run before SDL_Init. The flag needs Windows 8 or
    // a patched 7; where it is unsupported LoadLibraryExW fails, and the old
    // SetProcessDPIAware below still covers those machines.
    if (HMODULE shcore = ::LoadLibraryExW(L"shcore.dll", nullptr,
                                          LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        typedef HRESULT (WINAPI *PFN_SetAwareness)(int);
        if (auto set_aw = KaidanGetProc<PFN_SetAwareness>(
                              shcore, "SetProcessDpiAwareness")) {
            const int kProcessPerMonitorDpiAware = 2;
            const HRESULT hr = set_aw(kProcessPerMonitorDpiAware);
            // S_OK, or E_ACCESSDENIED for "already set" — either way, done.
            // shcore stays LOADED on the success path, deliberately: the module
            // is a system DLL that Windows keeps resident anyway, and freeing it
            // between setting awareness and creating the first window is the kind
            // of tidiness that buys nothing and can only go wrong.
            if (SUCCEEDED(hr) || hr == E_ACCESSDENIED) return;
        }
        ::FreeLibrary(shcore);
    }
    if (HMODULE user32 = ::GetModuleHandleW(L"user32.dll")) {
        typedef BOOL (WINAPI *PFN_SetAware)(void);
        if (auto set_old = KaidanGetProc<PFN_SetAware>(user32, "SetProcessDPIAware"))
            set_old();
    }
}
#endif

// ── One rule for "how big a window does this resolution become here?" ────────
// Shared by the two places that turn a Display > Resolution choice into a window:
// App::Init at launch, and the live request handler in App::Run. They used to
// disagree — launching with "1920 x 1080" and re-picking "1920 x 1080" from the
// settings produced two different windows on the same desktop, because one
// reserved room for the title bar and the other did not.
//
// `usable` already excludes the taskbar. What comes back also excludes the window
// FRAME — SDL sizes the CLIENT rect, and the title bar and resize borders live
// outside it — and leaves a deliberate margin, so the result is a window whose
// title bar is on screen with a little desktop visible around it.
//
// The frame numbers are estimates; SDL_GetWindowBordersSize needs a window, and
// at launch there isn't one yet. They only have to be close enough that the first
// presented frame is not wrong — the real borders are measured and applied right
// after SDL_CreateWindow.
//
// Returns true when the request survived untouched. Note what that means for a
// request equal to the panel's own size: it can never be true. A 1080-tall client
// area does not fit on a 1080-tall screen that also has a taskbar and a title
// bar, at any scaling — so "1920 x 1080" on a 1920x1080 monitor becomes the
// largest window the desktop can hold, which is the honest windowed answer to it.
// F11 is the rest of the way.
static bool FitWindowToDesktop(const SDL_Rect& usable, int& w, int& h) {
    const int frame_h = 40;   // title bar + bottom border, approx
    const int frame_w = 16;   // left + right borders, approx
    const int margin  = 24;   // deliberate breathing room around the window

    const int max_w = usable.w - frame_w - margin;
    const int max_h = usable.h - frame_h - margin;

    if (w <= max_w && h <= max_h) return true;

    if (w > max_w) w = max_w;
    if (h > max_h) h = max_h;
    if (w < 640) w = 640;     // never shrink below a sane minimum
    if (h < 480) h = 480;
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
App::App()  = default;
App::~App() = default;

// ─────────────────────────────────────────────────────────────────────────────
bool App::Init() {
    CollectCrashReport();     // before this session's first log line
    InstallCrashHandlers();   // before anything that could fault

    // Before SDL_Init, and before any window exists: see KaidanMakeProcessDpiAware
    // above. Without this the whole game is rendered small and then bitmap-
    // stretched by Windows on every display above 100% scaling.
#if defined(_WIN32)
    KaidanMakeProcessDpiAware();
    // Belt and braces for SDL builds that take their own view of this. The hint
    // is only consulted by SDL's Windows video driver during SDL_Init, and it is
    // a no-op once awareness is already set, so the two cannot disagree.
    //
    // NOT SDL_HINT_WINDOWS_DPI_SCALING: that one asks SDL to keep reporting sizes
    // in DPI-scaled points, which is the opposite of what this whole change is
    // for. We want raw pixels everywhere.
  #ifdef SDL_HINT_WINDOWS_DPI_AWARENESS
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
  #endif
#endif

    // ── SDL2 ─────────────────────────────────────────────────────────────────
    // Dev screenshot runs are SILENT: route audio to SDL's dummy device so a
    // capture never plays music or effects over whatever the user is doing.
    // Saved volume preferences are not touched.
    { const char* dv = std::getenv("KAIDAN_DEV_SHOT"); if (dv && *dv) {
        SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
        SDL_SetHint("SDL_WINDOW_NO_ACTIVATION_WHEN_SHOWN", "1");   // and never takes the keyboard from it
    } }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Kaidan TCG",
            "SDL_Init failed. Check your graphics drivers.", nullptr);
        return false;
    }

    // Request OpenGL 3.3 Core (widely supported, works on any modern Windows PC)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    // No depth buffer and no stencil buffer are requested, deliberately.
    //
    // This renderer is ImGui and nothing else: every draw is a 2D triangle list
    // submitted back-to-front in explicit submission order, and EndFrame clears
    // colour only. Nothing has ever read or written depth or stencil. Asking for
    // 24+8 bits of them anyway cost a second full-resolution attachment on every
    // buffer of the swapchain — at 1600x900 that is ~5.5 MB of VRAM per buffer,
    // and on a 4K display closer to 33 MB per buffer, allocated and bandwidth-
    // touched for data that is never sampled. Dropping the request also lets the
    // driver pick a cheaper framebuffer configuration outright.
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);

    // ── Startup timing (whole of Init) ────────────────────────────────────────
    // App::Init measured only 94 ms end-to-end, yet the window sits "not
    // responding" for ~8 s before the menu appears — so the cost is in a phase
    // that WASN'T timed. Cover every one of them.
    // Now also carries a MEMORY delta, for the reason the log makes obvious: at
    // the main menu the process is ~338MB of private bytes while holding 11MB of
    // textures, so the memory is not textures and never was — it is whatever
    // these phases allocate. Timing them told us where the 8-second startup went;
    // measuring them the same way is the only way to find out which one owns
    // three hundred megabytes, instead of guessing again.
    uint32_t t_phase = SDL_GetTicks();
    size_t   m_phase = 0;
    ProcessMemory(nullptr, &m_phase);
    auto lap = [&](const char* what) {
        uint32_t now = SDL_GetTicks();
        size_t   mem = 0;
        const double kMB = 1024.0 * 1024.0;
        if (ProcessMemory(nullptr, &mem)) {
            // Signed: a phase that frees more than it takes is worth seeing as a
            // negative rather than as an enormous unsigned number.
            const double delta = ((double)mem - (double)m_phase) / kMB;
            engine::DebugLog("[perf] %-22s %5u ms  %+7.1fMB  (private %.0fMB)\n",
                             what, now - t_phase, delta, (double)mem / kMB);
            m_phase = mem;
        } else {
            engine::DebugLog("[perf] %-22s %5u ms\n", what, now - t_phase);
        }
        t_phase = now;
    };

    // ── Persisted user preferences ───────────────────────────────────────────
    // Loaded HERE, before the window exists, rather than down beside card_db and
    // strings where it used to sit. The reason is the Display > Resolution
    // setting: it decides how big the window is, so it has to be known before
    // SDL_CreateWindow. Reading it afterwards would mean opening at 1600x900 and
    // then visibly snapping to the user's real choice a moment later.
    //
    // Safe this early — InitPrefs touches no SDL subsystem beyond the one already
    // initialised above, and no card or string data. It is a settings-file read
    // plus a directory scan of assets/background/.
    settings::InitPrefs();
    ui::whats_new::Init();
    lap("settings::InitPrefs");

    // ── Card database + string tables, on a worker ───────────────────────────
    // Neither needs a window, a GL context or anything else below, and nothing
    // below reads them until the screens are built — so they load here, on a
    // thread of their own, while SDL_CreateWindow (the slowest step of start-up,
    // ~180 ms) and the font atlas run on this one. Joined just before the
    // screens are constructed.
    //
    // Loads every .cdb under Expansions/ and repositories/ (one shared folder
    // walk, see file_scan) and configs/strings.conf + every strings.conf and
    // highlight overlay. Zero cards is fine (deck editor shows an empty search).
    //
    // First, finish any repository delete Windows refused last time (a file was
    // open): nothing has opened anything under repositories/ yet.
    net::repo_sync::RetryPendingDeletes();
    signature_fx::LoadRules();
    std::thread db_loader([] {
        const uint32_t t0 = SDL_GetTicks();
        try {
            card_db::Load();
            strings::Init();
        } catch (const std::exception& e) {
            engine::DebugLog("[perf] card/strings loader failed: %s\n", e.what());
        } catch (...) {
            engine::DebugLog("[perf] card/strings loader failed\n");
        }
        engine::DebugLog("[perf]   loader thread: cards + strings in %u ms\n", SDL_GetTicks() - t0);
    });
    // Init can return early (no window, no GL): never leave the thread running
    // past this function, which std::thread would turn into a crash.
    struct JoinOnExit {
        std::thread& t;
        ~JoinOnExit() { if (t.joinable()) t.join(); }
    } db_loader_guard{db_loader};

    // Start from the user's saved Display resolution. The default entry is
    // 1600x900, i.e. kWinW x kWinH — exactly what this used to hard-code — so an
    // install that never opens the setting opens at the same size it always did.
    int winW = kWinW, winH = kWinH;
    settings::StartupResolutionSize(winW, winH);
    // What was ASKED for, kept for the [video] diagnostic below — everything from
    // here on may reshape winW/winH, and the log is only useful if it can show
    // both the request and what the desktop allowed.
    const int req_w = winW, req_h = winH;

    // Fit the request to the display's usable area (which excludes the taskbar /
    // dock). Without this, a desktop smaller than the chosen resolution — common
    // on laptops, and guaranteed the moment someone asks for 3840x2160 on a 1080p
    // panel — gets an oversized window that Windows auto-snaps to fill the screen
    // edge to edge, with no visible title bar or resize border left to grab. That
    // reads as a stuck fullscreen window with no way out, even though
    // SDL_WINDOW_RESIZABLE is set.
    //
    // What it no longer does is shrink a request that DID fit.
    //
    // This block used to clamp unconditionally and then take 80% of the result,
    // and that pair is half of round 250's bug report. On a 1920x1080 desktop at
    // 100% scaling, asking for "1920 x 1080" produced:
    //
    //     fit     -> 1880 x  976      (usable minus frame minus margin)
    //     x 0.80  -> 1504 x  781
    //     aspect  -> 1388 x  781      -> theme scale 1.085
    //
    // A 781-tall window for a 1080-tall request. Every sprite and glyph in the
    // game is authored against a 1440p reference (theme scale 2.0), so that window
    // minifies the whole interface by 1.84x — which is what "very pixelated in
    // comparison" looks like, and why picking a bigger entry never visibly helped:
    // the 80% ate most of the difference and the fit ate the rest. The frame
    // reserve and the margin inside FitWindowToDesktop are what keep the result
    // "obviously a window", which was the 80%'s real job, and they do it without
    // lying about what was asked for.
    SDL_Rect usable{};
    const bool have_usable =
        (SDL_GetDisplayUsableBounds(0, &usable) == 0 && usable.w > 0 && usable.h > 0);
    // Whether the desktop had room for the request as asked. Meaningful only when
    // the bounds could be read — hence the third state in the [video] line below,
    // rather than a bool that would claim "fits" for a check that never ran.
    bool res_fits = false;
    if (have_usable) res_fits = FitWindowToDesktop(usable, winW, winH);

    if (winW < 640) winW = 640;
    if (winH < 360) winH = 360;

    // Start on the locked aspect. The clamps above fit the window to the usable
    // desktop area and pay no attention to shape, so on most screens they hand
    // back something slightly off 16:9 — which the resize lock would then snap on
    // the first SIZE_CHANGED, i.e. the window would visibly twitch a moment after
    // it appeared. Shrinking the offending axis here means it is already right.
    if (winW / (float)winH > kStageAspect) winW = (int)(winH * kStageAspect + 0.5f);
    else                                   winH = (int)(winW / kStageAspect + 0.5f);

    // Placed explicitly rather than with SDL_WINDOWPOS_CENTERED.
    //
    // CENTERED centres against the display's FULL bounds and centres the CLIENT
    // rect, so it ignores both the taskbar and the title bar. On a maximal-ish
    // window that puts the frame's top edge above y=0 and the title bar off
    // screen — the reported bug. Centring inside the USABLE rect, with an offset
    // for the frame's own height, puts the whole frame where it belongs.
    int win_x = SDL_WINDOWPOS_CENTERED, win_y = SDL_WINDOWPOS_CENTERED;
    if (have_usable) {
        win_x = usable.x + (usable.w - winW) / 2;
        win_y = usable.y + (usable.h - winH) / 2 + 16;   // nudged down off the frame
        if (win_x < usable.x) win_x = usable.x;
        if (win_y < usable.y) win_y = usable.y;
    }

    // A test capture keeps out of the way: a small window in the top right corner,
    // behind everything else, that never takes the keyboard.
    const bool dev_shot = [] { const char* v = std::getenv("KAIDAN_DEV_SHOT"); return v && *v; }();
    auto openDisplay = [&] {
        Uint32 flags = gfx::WindowFlag() | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
        if (dev_shot) {
            flags |= SDL_WINDOW_HIDDEN;
            int pw = 1600, ph = 900;
            if (const char* dz = std::getenv("KAIDAN_DEV_SIZE")) std::sscanf(dz, "%dx%d", &pw, &ph);
            winW = pw; winH = ph;
            if (gfx::NativeD3D11() && !std::getenv("KAIDAN_DEV_RESIZE")) {
                gfx::SetDevPicture(pw, ph);
                winW = 400; winH = (int)(400.0f * (float)ph / (float)pw + 0.5f);
            } else gfx::SetDevPicture(0, 0);
            if (have_usable) { win_x = usable.x + usable.w - winW - 10; win_y = usable.y + 34; }
        }
        window_ = SDL_CreateWindow(kTitle, win_x, win_y, winW, winH, flags);
        if (!window_) return false;
        if (dev_shot) SendToBack(window_);
        gl_ctx_ = gfx::CreateContext(window_);
        if (gl_ctx_) return true;
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        return false;
    };
    gfx::Begin();
    if (!openDisplay()) {
        if (gfx::Native()) {
            gfx::Fallback();
            openDisplay();
        } else if (gfx::Preference() == 0) {
            // Automatic: OpenGL would not start, so try DirectX 11.
            gfx::Begin(true);
            if (gfx::Native() && !openDisplay()) gfx::Fallback();
        }
    }
    if (!gl_ctx_) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Kaidan TCG",
            "Could not initialize the graphics device. Check your graphics drivers.", nullptr);
        return false;
    }
    lap("Window and graphics context");

    // Now that a window exists, ask the OS what its frame ACTUALLY costs and fix
    // up anything the estimates above got wrong. This is the step that makes the
    // title bar reliably visible rather than probably visible: border sizes vary
    // with the Windows version, the theme, and the display scaling, and there is
    // no way to know them before the window is created.
    //
    // Only ever shrinks and only ever moves the window DOWN/RIGHT into view, so
    // on a display where the estimates were already fine this does nothing.
    if (have_usable && !dev_shot) {
        int bt = 0, bl = 0, bb = 0, br = 0;
        if (SDL_GetWindowBordersSize(window_, &bt, &bl, &bb, &br) == 0) {
            const int margin  = 24;
            const int max_w   = usable.w - (bl + br) - margin;
            const int max_h   = usable.h - (bt + bb) - margin;
            int w = winW, h = winH;
            if (w > max_w) { w = max_w; h = (int)(w / kStageAspect + 0.5f); }
            if (h > max_h) { h = max_h; w = (int)(h * kStageAspect + 0.5f); }
            if (w < 640) { w = 640; h = (int)(640 / kStageAspect + 0.5f); }
            if (w != winW || h != winH) {
                winW = w; winH = h;
                SDL_SetWindowSize(window_, winW, winH);
            }
            // Re-centre the FRAME (not the client rect) inside the usable area,
            // then clamp so the title bar cannot sit above the top edge.
            int x = usable.x + (usable.w - (winW + bl + br)) / 2 + bl;
            int y = usable.y + (usable.h - (winH + bt + bb)) / 2 + bt;
            if (x - bl < usable.x) x = usable.x + bl;
            if (y - bt < usable.y) y = usable.y + bt;
            SDL_SetWindowPosition(window_, x, y);
        }
    }

    const auto renderer = reinterpret_cast<decltype(&::glGetString)>(gfx::GetProcAddress("glGetString"));
    if (renderer) engine::DebugLog("[graphics] %s / %s\n",
        reinterpret_cast<const char*>(renderer(GL_RENDERER)), reinterpret_cast<const char*>(renderer(GL_VERSION)));

    // ── One line that says why the picture looks the way it does ─────────────
    // Round 250 was diagnosed by inference — two screenshots, one crisp and one
    // soft, and a lot of arithmetic about what the window sizing code MUST have
    // produced on the other machine. There was no way to check, because nothing
    // in the log said how big the display was, whether Windows was scaling it,
    // how big the window actually came out, or what theme scale that worked out
    // to. All four are known right here, and all four are one line.
    //
    // Read it like this: `ui_scale` is theme::g_ui_scale, and 2.000 is the scale
    // every sprite and glyph in the game is authored for. A value below that is a
    // minification of the entire interface by 2.0/ui_scale, and that ratio is the
    // whole story of how sharp the game looks. `dpi` is the display's scaling
    // factor — it should now read the panel's real one (1.25, 1.50) rather than
    // 1.00 on every machine, which is what a DPI-unaware process always saw.
    {
        SDL_Rect db{}, ub{};
        const int di = SDL_GetWindowDisplayIndex(window_);
        SDL_GetDisplayBounds(di < 0 ? 0 : di, &db);
        SDL_GetDisplayUsableBounds(di < 0 ? 0 : di, &ub);
        int ww = 0, wh = 0, dw = 0, dh = 0;
        SDL_GetWindowSize(window_, &ww, &wh);
        gfx::GetDrawableSize(window_, &dw, &dh);
        float ddpi = 0.0f;
        const bool have_dpi = (SDL_GetDisplayDPI(di < 0 ? 0 : di, &ddpi, nullptr, nullptr) == 0);
        // The stage is 16:9 inside the window, and the stage HEIGHT is what the
        // theme scale is derived from. The scale itself comes from theme's own
        // two functions — the same ones BeginFrame assigns from — rather than
        // being worked out again here. This line exists to end guesswork about
        // why the picture looks the way it does, so a copy of the curve that
        // could drift from the real one would make it worse than useless.
        const float sh = (dw > 0 && dh > 0 && (float)dw / (float)dh > kStageAspect)
                       ? (float)dh : (float)dw / kStageAspect;
        const float user_k = settings::UiScaleFactor();
        const float ui = theme::WithUserScale(theme::ScaleForHeight(sh), user_k);
        // Three states, not two: "fits" would be a lie on a display whose bounds
        // could not be read, because then nothing was compared.
        const char* fit = !have_usable ? "desktop unknown"
                                       : (res_fits ? "fits" : "reduced to fit");
        engine::DebugLog(
            "[video] display %dx%d  usable %dx%d  dpi %.2fx  window %dx%d  "
            "drawable %dx%d  requested %dx%d (%s)  ui x%.2f  ui_scale %.3f  "
            "minify %.2fx\n",
            db.w, db.h, ub.w, ub.h,
            have_dpi && ddpi > 0.0f ? (double)(ddpi / 96.0f) : 0.0,
            ww, wh, dw, dh, req_w, req_h, fit, (double)user_k,
            (double)ui, ui > 0.0f ? (double)(2.0f / ui) : 0.0);
    }

    // GPU-side frame timing — see the g_gpu_* globals' doc comment near the
    // top of this file. Must run after MakeCurrent (a current context is
    // what SDL_GL_GetProcAddress resolves function pointers against) and
    // before the render loop's first frame.
    GpuTimerInit();

    // ── Frame-rate cap ───────────────────────────────────────────────────────
    // Plain vsync means this program renders at the DISPLAY's refresh rate, and
    // on a 144Hz panel that is 144 complete frames per second — every card, every
    // ornament, the whole draw list rebuilt and submitted — for a board that is
    // usually not moving at all. That is the CPU cost: not any one expensive
    // thing, just doing everything two and a half times more often than a card
    // game needs to. The measured 12-16% is one core's worth of exactly that.
    //
    // The cap is applied as a SWAP INTERVAL rather than as a sleep, deliberately.
    // An interval of N presents on every Nth vblank, so frames stay locked to the
    // display and there is no tearing and no jitter; sleeping to a wall-clock
    // deadline while vsync is also on gives a beat between the two and a visibly
    // uneven cadence. The cost is that only divisors of the refresh rate are
    // reachable — on 144Hz a target of 60 lands on 72 — which for a target that
    // exists to stop wasted work is the right side of the trade.
    //
    // Plain vsync to begin with; App::Run applies the actual cap every frame from
    // the Settings values, and re-applies it live when they change or when the
    // duel gives way to a menu. See the pacing block there.
    gfx::SetSwapInterval(1);
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);   // allow drag-and-drop of art files

    // ── ImGui ─────────────────────────────────────────────────────────────────
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // don't write imgui.ini to disk

    // Apply Kaidan visual theme
    theme::Apply();

    // ── Load Cinzel fonts ─────────────────────────────────────────────────────
    // Font files must sit in  assets/fonts/  next to the executable.
    // If a file is missing, ImGui silently falls back to its default font,
    // so the app still runs — it just won't look right.
    {
        ImGuiIO& fio = ImGui::GetIO();
        const char* kCinzel       = "assets/fonts/Cinzel-Regular.ttf";
        const char* kCinzelSemi   = "assets/fonts/Cinzel-SemiBold.ttf";
        const char* kCinzelDecoB  = "assets/fonts/CinzelDecorative-Bold.ttf";

        const float k = theme::UI_SCALE;

        // Caption (13px) and Body (18px) use Cinzel Regular
        // Each font is followed IMMEDIATELY by fonts::MergeSymbols at the same
        // size. Cinzel has no glyph for ①②③ or the other enclosed/geometric
        // symbols card text uses, so without the merge those render as question
        // marks; the merge layers a symbol face over the missing codepoints only,
        // leaving every Latin glyph exactly as Cinzel drew it. It MUST happen
        // immediately after the base font so ImGui merges into the right face.
        fonts::Caption = fio.Fonts->AddFontFromFileTTF(kCinzel, 13.0f * k);
        fonts::MergeSymbols(fonts::Caption, 13.0f * k);
        fonts::Body    = fio.Fonts->AddFontFromFileTTF(kCinzel, 18.0f * k);
        fonts::MergeSymbols(fonts::Body, 18.0f * k);

        // Menu labels (20px) use Cinzel SemiBold
        fonts::Label   = fio.Fonts->AddFontFromFileTTF(kCinzelSemi, 20.0f * k);
        fonts::MergeSymbols(fonts::Label, 20.0f * k);

        // Big logo (64px) uses Cinzel Decorative. The Bold cut is asked for
        // first; the file in assets/fonts/ is the REGULAR cut, and has been,
        // so AddFontFromFileTTF was returning null every launch and fonts::Display
        // fell through to whatever its users fall back on. Try the Bold in case
        // it is ever dropped in, then the Regular that is actually there.
        // (Round 210 asset audit: CinzelDecorative-Regular.ttf showed as
        // "unreferenced" because nothing referenced it — this is the reference.)
        {
            const char* kCinzelDecoR = "assets/fonts/CinzelDecorative-Regular.ttf";
            fonts::Display = std::filesystem::exists(kCinzelDecoB)
                ? fio.Fonts->AddFontFromFileTTF(kCinzelDecoB, 64.0f * k)
                : fio.Fonts->AddFontFromFileTTF(kCinzelDecoR, 64.0f * k);
        }

        // Gilded numerals (26px) for LP / ATK / DEF / Level — Cinzel SemiBold.
        fonts::Numeral = fio.Fonts->AddFontFromFileTTF(kCinzelSemi, 26.0f * k);
        fonts::MergeSymbols(fonts::Numeral, 26.0f * k);

        // Body / rules / metadata serif — EB Garamond (SIL OFL). Place
        // EBGaramond-Regular.ttf in assets/fonts/; if it's missing we fall back
        // to Cinzel Body so the duel still renders.
        const char* kGaramond = "assets/fonts/EBGaramond-Regular.ttf";
        // Only ASK for it when it is there. Asking for a missing file made ImGui
        // log "Could not load font file!" on every single launch, for a font
        // that is documented as optional.
        if (std::filesystem::exists(kGaramond)) {
            fonts::Serif = fio.Fonts->AddFontFromFileTTF(kGaramond, 17.0f * k);
            fonts::MergeSymbols(fonts::Serif, 17.0f * k);
        }
        if (!fonts::Serif) fonts::Serif = fonts::Body;

        // Make Body the default so any un-pushed text uses Cinzel, not ProggyClean
        if (fonts::Body) fio.FontDefault = fonts::Body;

        // Card editor's genuine card fonts (Matrix / Stone Serif) — must be added
        // before the first frame. ImGui 1.92 streams glyphs on demand.
        card_editor::LoadFonts();
        lap("fonts: AddFont*");
    }

    if (gfx::Native()) {
        ImGui_ImplSDL2_InitForD3D(window_);
        gpu::InitUI();
    } else {
        ImGui_ImplSDL2_InitForOpenGL(window_, gl_ctx_);
        ImGui_ImplOpenGL3_Init(gfx::ShaderVersion());
    }
    lap("ImGui backends");

    // ── Card art textures ─────────────────────────────────────────────────────
    // BEFORE the screens, and that ordering is the whole point of moving it here.
    //
    // Init() is one IMG_Init call — 0ms, no dependency on the card database or
    // the string tables — but it is what sets the loader's `g_ready`, and every
    // async preload begins `if (!g_ready) return;`. It used to run at the very
    // END of Init(), long after ScreenFor(current_)->OnEnter(), so MainMenu's two
    // `PreloadUIAsync("logo")` / `("logo_glow")` calls were SILENT NO-OPS. The
    // logos were then decoded on the render thread by the first frame that drew
    // them: 17.8ms and 17.1ms in Aimer's log, the last two synchronous loads left
    // in the process, from a preload that had been written correctly and had
    // simply been unreachable.
    //
    // Nothing between here and its old position touches textures, so this is a
    // pure move. Anything a screen preloads on entry now actually queues.
    textures::Init();
    lap("textures::Init");

    // The screens (and everything after) may read cards and strings.
    if (db_loader.joinable()) db_loader.join();
    ui::whats_new::InitCutIns();
    lap("wait for cards + strings");

    // ── Screens ───────────────────────────────────────────────────────────────
    g_screens[static_cast<int>(Screen::MainMenu)]    = std::make_unique<ScreenMainMenu>();
    g_screens[static_cast<int>(Screen::Multiplayer)] = std::make_unique<ScreenMultiplayer>();
    g_screens[static_cast<int>(Screen::LAN)]         = std::make_unique<ScreenLAN>();
    g_screens[static_cast<int>(Screen::DeckEditor)]  = std::make_unique<ScreenDeckEditor>();
    g_screens[static_cast<int>(Screen::Duel)]        = std::make_unique<ScreenDuel>();
    {
        // The Multiplayer waiting room: a second ScreenLAN, told it is the
        // multiplayer one. Two instances of one class rather than two copies of
        // one lobby — the state (roster, ready flags, deck handshake, the whole
        // message protocol) is per-instance, so the two sessions cannot tread on
        // each other, and there is exactly one implementation to fix when the
        // lobby changes.
        auto mp = std::make_unique<ScreenLAN>();
        mp->SetMultiplayerMode(true);
        g_screens[static_cast<int>(Screen::MPLobby)] = std::move(mp);
    }

    lap("screens: construct");

    ScreenFor(current_)->OnEnter();
    lap("MainMenu::OnEnter");

    // ── Audio ─────────────────────────────────────────────────────────────────
    // Safe even if it fails — the game just runs silently.
    music::Init();
    lap("music::Init");
    music::SetGroup(music::Group::Menu);  // Main Menu is the starting screen
    lap("music::SetGroup");
    // NOTE: sfx::Init() is deliberately NOT called here. It needs an OPEN audio
    // device, and music::Init() is asynchronous now — the mixer isn't up yet at this
    // point. The music worker calls sfx::Init() itself once Mix_OpenAudio succeeds.

    // ── Card repositories ──────────────────────────────────────────────────────
    // Friend/community repos (repositories/sync.cfg) sync from GitHub on a
    // background thread — non-blocking, so a slow/offline connection can't hang
    // startup. The first card load (top of Init, on the loader thread) used
    // whatever was already on disk from a previous sync; App::Run() reloads
    // automatically once this sync finishes with anything new, so
    // freshly-updated cards show up without a restart.
    net::repo_sync::StartSyncAll();
    lap("repo_sync::StartSyncAll");
    // Is there a newer version? Background, like the sync. Not in a dev
    // screenshot run, unless that run is a test of the updater itself.
    if (updater::AutoCheck() &&
        (!std::getenv("KAIDAN_DEV_SHOT") || std::getenv("KAIDAN_DEV_UPDATE_URL")))
        updater::StartCheck();
    // (Persisted user preferences — card back, background, Display resolution —
    //  are loaded at the TOP of Init now, before SDL_CreateWindow, because the
    //  saved resolution determines the window size. They still land well before
    //  any screen renders, which is all the duel's card-back lookup needs.)

    engine::DebugLog("[perf] ---- Init() returned ----\n");

    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
#ifdef _WIN32
namespace {
// A one-shot timer avoids rounding every wait to whole milliseconds.
// Older Windows releases can reject the high-resolution flag. Keep the
// SDL limiter available in that case and on any runtime timer failure.
class FrameTimer {
    static constexpr DWORD highResolution = 0x00000002;
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, highResolution,
                                          TIMER_MODIFY_STATE | SYNCHRONIZE);
public:
    FrameTimer() = default;
    FrameTimer(const FrameTimer&) = delete;
    FrameTimer& operator=(const FrameTimer&) = delete;
    ~FrameTimer() { if (timer) CloseHandle(timer); }
    bool available() const { return timer != nullptr; }
    bool wait(double ms) {
        if (!timer || ms < 0.1) return false;
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(ms * 10000.0);
        if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) &&
            WaitForSingleObject(timer, INFINITE) == WAIT_OBJECT_0) return true;
        CloseHandle(timer);
        timer = nullptr;
        return false;
    }
};
}
#endif

void App::Run() {
    const Uint32 main_id = SDL_GetWindowID(window_);
    // Bracket the FIRST presented frame. If Init() is fast but this line lands
    // seconds later, the cost is in the first frame (font atlas upload, first
    // video decode, first texture batch) — not in Init at all.
    bool first_frame_logged = false;
    uint32_t t_run0 = SDL_GetTicks();

    // ── Presentation gating ──────────────────────────────────────────────────
    //
    // SDL_GL_SetSwapInterval(1) in Init() was the ONLY pacing this loop had, and
    // vsync does nothing for a window nobody is looking at: a minimized Kaidan
    // still built and submitted a complete frame sixty times a second — full
    // background video decode, every card image bound, the whole draw list — to
    // a surface that cannot be seen. A window merely buried behind a browser did
    // the same. That is where a large slice of the idle GPU cost was going.
    //
    // The two states are handled differently on purpose:
    //
    //   minimized  There is no surface to present to, so the entire frame is
    //              waste and is skipped outright. Events, the Card Editor's own
    //              OS window, music::Update() and the repo-sync poll all still
    //              run below, so audio keeps playing, a track still rolls over
    //              at its end, and the editor window stays live and responsive.
    //   unfocused  Still visible — possibly only partly covered, and the user
    //              may well be watching it while typing elsewhere — so it MUST
    //              keep drawing. It just drops to kIdleFPS instead of the
    //              display's refresh rate.
    //
    // The focused, visible case is untouched: same code path, same vsync, same
    // frame rate as before. Nothing the user is actually looking at gets slower.
    // Frame-time watch accumulators (see the block after EndFrame below).
    Uint32 perf_window0     = SDL_GetTicks();
    Uint32 perf_frames      = 0;
    Uint32 perf_frames_slow = 0;
    Uint32 perf_ms_total    = 0;
    Uint32 perf_ms_worst    = 0;
    // The half of a frame that is actually ours. See the split in EndFrame.
    Uint64 perf_cpu_us_total = 0;
    Uint32 perf_cpu_us_worst = 0;
    Uint32 perf_cpu_frames   = 0;
    // The present call itself — g_pc_before_swap to g_pc_after_swap. This is
    // the half Round 106 deliberately kept OUT of cpu avg because it is a
    // driver spin-wait, not our work; it is measured here anyway (added for
    // the Round 110 FPS-cap CPU investigation) so "the vsync wait costs
    // nothing" is something the log demonstrates rather than something the
    // code merely assumes by not looking.
    Uint64 perf_present_us_total = 0;
    Uint32 perf_present_us_worst = 0;
    // Time spent in the precise-limiter's own tail spin (see precise_mode
    // below) — a SEPARATE cost from the present above: this one is our own
    // busy-wait, deliberately bounded to the last couple of milliseconds of
    // each frame's wait, not the driver's.
    Uint64 perf_spin_us_total = 0;
    Uint32 perf_spin_us_worst = 0;
    Uint32 perf_spin_frames   = 0;
    // GPU execution time for the same span as cpu avg above, harvested
    // asynchronously via the GL_TIME_ELAPSED query ring — see g_gpu_* near
    // the top of this file. Counted by HARVEST time, not by which frame the
    // query was recorded in: the GPU is always a few frames behind, so
    // whichever of this window's queries are still pending when the window
    // closes simply count in the next one instead of being lost or double
    // counted.
    Uint64 perf_gpu_us_total = 0;
    Uint32 perf_gpu_us_worst = 0;
    Uint32 perf_gpu_frames   = 0;
    ImGui_ImplOpenGL3_Work uiTotal{}, uiPeak{};

    // Live frame-cap state. -1 forces the pacing block below to apply whatever
    // Settings currently says on the very first iteration.
    int    fps_target        = -1;
    bool   vsync_want_applied = false;   // last V-Sync preference actually applied
    // ── The precise wall-clock limiter ───────────────────────────────────────
    // A swap interval can only reach refresh/N — a whole number of vblanks.
    // Most caps a player actually picks are NOT one of those: a 60fps cap on a
    // 144Hz panel is refresh/2.4, which SetSwapInterval cannot express at all,
    // and rounding it to the nearest interval (2, i.e. 72fps) used to be silently
    // presented as "60 fps" — the cap was real in the settings file and fake on
    // screen. This is the fallback for every target that isn't an exact divisor
    // (see the recompute block below for which targets qualify for the free,
    // zero-CPU interval path instead): it gates when a frame is allowed to
    // START, on an absolute schedule rather than "sleep N ms and hope", so a
    // frame that runs long borrows time from itself and not from every frame
    // after it. V-Sync, independently, still governs only whether the PRESENT
    // that follows tears or waits for a vblank.
    bool    precise_mode    = false;   // wall-clock limiter is driving this cap
    double  frame_period_ms = 0.0;     // exact target period while precise_mode
    Uint64  next_frame_pc   = 0;       // performance-counter deadline for it
    // How much of the wait, at the tail end, is spent SPINNING rather than
    // asleep — see the wait branch below. Self-tuned exactly like
    // idle_sleep_ms further down: the field logs from the first cut of this
    // limiter (a fixed 2ms margin) showed it spinning on essentially every
    // single frame, which on a machine whose timer is finer than that is nine
    // or ten percent of a CPU core spent doing nothing but polling a clock.
    // Persists across a fps-cap/V-Sync change rather than resetting — it is a
    // property of THIS machine's timer, not of the target being asked for.
    using Pacing = settings::Pacing;
    auto pacing = settings::GetPacing();
#ifdef _WIN32
    FrameTimer limiterTimer;
    bool outputSync = false;
    bool pacedFullscreen = fullscreen_;
    // Every renderer returns promptly from present and can use the fine timer.
    auto useFineTimer = [&] { return true; };
#endif
    auto initialMargin = [&]() {
        if (pacing == Pacing::Efficient) return 0.20f;
        if (pacing == Pacing::Precise) return 1.50f;
#ifdef _WIN32
        if (useFineTimer() && limiterTimer.available()) return 0.45f;
#endif
        return 2.0f;
    };
    float spin_margin_ms = initialMargin();
    Uint32  spin_tune_frames = 0;      // frames observed in the tuning window
    Uint32  spin_tune_late   = 0;      // of those, how many overshot the deadline
    // ── The vsync wait, and how much of it we can hand back ─────────────────
    // Measured, not guessed: every `[perf] 1s:` line in the field logs reads
    // `cpu avg` within a hair of the frame time and "(100% of frame)" — at 144Hz
    // that is 6.9ms inside a 6.94ms frame, and at 72fps 13.8 inside 13.9. That
    // span ENDS just before SDL_GL_SwapWindow, so it is not the swap: the driver
    // is waiting for the previous frame's vblank inside the first GL calls of
    // this one, and it is waiting by SPINNING — which is why the process shows as
    // one core pinned (~13%) and Windows flags it as a high-power app, while the
    // real work in that same second is well under a millisecond.
    //
    // Since the wait happens INSIDE the measured span there is no way to subtract
    // it and be left with an honest cost estimate, so this does not try to
    // predict how long a frame needs. It sleeps a little at the top of the frame
    // and watches what happens: a window of frames that all still landed inside
    // one vsync period earns another millisecond; a window that overran gives
    // half of it straight back. The sleep converges on the machine's actual slack
    // without anyone having to know what that slack is.
    //
    // Presents are still paced entirely by vsync — nothing here changes WHEN a
    // frame is shown, only how much of the wait for it is spent asleep. The
    // back-off is what protects against the failure this file has been bitten by
    // before (see the guard below): oversleeping pushes a present onto the
    // FOLLOWING vblank, which reads as judder. Here that costs one window of
    // frames and then corrects itself.
    float  vsync_period_ms = 0.0f;   // 1000 * interval / refresh; 0 = unknown
    Uint32 idle_sleep_ms   = 0;      // what the controller currently hands back
    Uint32 idle_worst_ms   = 0;      // worst PRESENT-TO-PRESENT gap in the window
    Uint32 idle_frames     = 0;
    Uint32 idle_prev_present = 0;    // previous present, to measure that gap
    // When the player last touched anything. Seeded to "now" so the first second
    // after launch runs at the interactive rate rather than the idle one.
    Uint32 last_input_ms = SDL_GetTicks();

    const Uint32 kIdleFPS     = 30;
    const Uint32 kIdleFrameMs = 1000u / kIdleFPS;
    const Uint32 kHiddenMs    = 32;   // ~30 Hz event/music pump while minimized

    const Uint32 win_flags0 = SDL_GetWindowFlags(window_);
    bool minimized = (win_flags0 & SDL_WINDOW_MINIMIZED) != 0;
    // Explicit benchmark runs must keep the selected frame cap even when
    // another window has focus. Record swap completion times in memory so
    // filesystem latency cannot masquerade as a stutter.
    const bool benchmark = std::getenv("KAIDAN_DEV_SHOT") && std::getenv("KAIDAN_DEV_BENCH");
    struct FrameSample {
        Uint64 start, before, after;
        Uint32 spinUs;
        ImGui_ImplOpenGL3_Work ui;
        int cutin;
        Uint64 refreshWait;
        bool skippedClear;
        double gpuMs = -1;
    };
    size_t querySample[kGpuQuerySlots]{};
    std::vector<FrameSample> samples;
    if (benchmark) samples.reserve(32768);
    bool focused   = (win_flags0 & SDL_WINDOW_INPUT_FOCUS) != 0;
    Uint32 last_present = SDL_GetTicks();
    Uint32 hidden_at    = 0;   // when the window went away; 0 = visible

    // Last size the aspect lock settled on, so a SIZE_CHANGED can tell WHICH
    // dimension the user dragged. Seeded from the real window rather than from
    // zero, or the very first resize would look like a huge change on both axes.
    int lock_w = 0, lock_h = 0;
    SDL_GetWindowSize(window_, &lock_w, &lock_h);

    while (running_) {
        // ── Event pump ───────────────────────────────────────────────────────
        // Marked as its own phase: the restore, SIZE_CHANGED and aspect-lock
        // handling all live in here, and it is the last thing that runs before
        // the first frame after a restore. Without a marker of its own a fault
        // in this block would report the PREVIOUS iteration's phase — which is
        // the sync poll, the last marker set before the loop wraps — and point
        // the investigation at exactly the wrong place.
        CrashPhase("events");
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            // A capture ignores the real keyboard: a space typed elsewhere would
            // pause the replay it is filming.
            static const bool s_capture = std::getenv("KAIDAN_DEV_SHOT") != nullptr;
            if (s_capture && (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP || e.type == SDL_TEXTINPUT)) continue;
            // Global handling first (works regardless of which window has focus).
            if (e.type == SDL_QUIT) running_ = false;
            if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE
                && e.window.windowID == main_id)
                running_ = false;

            // Track visibility/focus for the presentation gating below. Filtered
            // on windowID so the Card Editor's own window — which raises exactly
            // the same events — can never blank the game's frames by being
            // minimized or by taking focus away from it.
            if (e.type == SDL_WINDOWEVENT && e.window.windowID == main_id) {
                // Hide/restore is logged with the DURATION of the hidden spell.
                // The [perf] line is deliberately not emitted on skipped frames,
                // so a minimized session leaves a silent gap in engine_log.txt
                // that is indistinguishable from a hang or a crash. These two
                // lines make the gap legible, and — because a crash on restore
                // dies before any other line is written — they put the elapsed
                // idle time immediately above the point of death, which is the
                // one number that says whether time-since-idle is the trigger.
                const bool was_min = minimized;
                switch (e.window.event) {
#if SDL_VERSION_ATLEAST(2, 0, 18)
                    case SDL_WINDOWEVENT_DISPLAY_CHANGED:
                        fps_target = -1; // reselect the output and refresh rate
                        break;
#endif
                    case SDL_WINDOWEVENT_MINIMIZED:
                    case SDL_WINDOWEVENT_HIDDEN:
                        minimized = true;  break;
                    case SDL_WINDOWEVENT_RESTORED:
                    case SDL_WINDOWEVENT_MAXIMIZED:
                    case SDL_WINDOWEVENT_SHOWN:
                    case SDL_WINDOWEVENT_EXPOSED:
                        minimized = false; break;
                    case SDL_WINDOWEVENT_FOCUS_GAINED:
                        focused = true;
                        minimized = false;   // focus implies a visible window
                        break;
                    case SDL_WINDOWEVENT_FOCUS_LOST:
                        focused = false;   break;

                    // ── Aspect-locked resize ─────────────────────────────────
                    // The window itself is held at kStageAspect, so dragging a
                    // corner or an edge scales the whole application instead of
                    // squashing it. The letterbox stage below is still there and
                    // still correct, but with the window locked it has nothing
                    // left to letterbox: the bars only appear where the OS
                    // decides the size for us and that size is not 16:9 —
                    // fullscreen on a 16:10 monitor, or maximized on an
                    // ultrawide. Those are exactly the cases where bars are the
                    // right answer, because the alternative is stretching.
                    case SDL_WINDOWEVENT_SIZE_CHANGED: {
                        // Not while something other than the user owns the size.
                        //
                        // fullscreen_ is checked FIRST and is the one that
                        // matters: ToggleFullscreen implements borderless
                        // fullscreen by removing the border and sizing the window
                        // to the display, and never calls SDL_SetWindowFullscreen
                        // — so the SDL flags below are never set by it and cannot
                        // see it. Without this test, F11 on any display that is
                        // not 16:9 would have its size "corrected" to the locked
                        // aspect and end up LARGER than the screen: 3440x1440
                        // becomes 3440x1935, hanging 495px off the bottom.
                        if (fullscreen_) break;
                        { int pw, ph; if (gfx::DevPicture(&pw, &ph)) break; }
#ifdef KAIDAN_NATIVE_REPLAY
                        // A fixed-size validation capture may exceed the desktop work area.
                        if (std::getenv("KAIDAN_DEV_NATIVE_REPLAY") && std::getenv("KAIDAN_DEV_SHOT") &&
                            std::getenv("KAIDAN_DEV_SIZE")) break;
#endif
                        const Uint32 wf = SDL_GetWindowFlags(window_);
                        if (wf & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP |
                                  SDL_WINDOW_MAXIMIZED  | SDL_WINDOW_MINIMIZED))
                            break;

                        const int nw = e.window.data1;
                        const int nh = e.window.data2;
                        if (nw <= 0 || nh <= 0) break;

                        // Which edge did the user actually drag? Deriving height
                        // from width unconditionally would make the bottom edge
                        // feel dead — you would pull it down and the window would
                        // spring straight back. Comparing the two deltas against
                        // the size we last settled on picks whichever dimension
                        // the user moved further and lets the other follow it, so
                        // every edge and every corner does something.
                        const int dw = std::abs(nw - lock_w);
                        const int dh = std::abs(nh - lock_h);

                        int want_w = nw, want_h = nh;
                        if (dw >= dh) want_h = (int)(nw / kStageAspect + 0.5f);
                        else          want_w = (int)(nh * kStageAspect + 0.5f);

                        // Deriving one axis from the other can GROW the window,
                        // and that quietly undid the usable-bounds clamp every
                        // other size path is careful to apply: a 1880x1040 window
                        // fitted to a 1080p desktop would come back out of here as
                        // 1880x1058, back under the taskbar. Fit to the usable
                        // area, preserving the aspect, so the lock can only ever
                        // land on a size that fits.
                        {
                            int di = SDL_GetWindowDisplayIndex(window_);
                            if (di < 0) di = 0;
                            SDL_Rect ub{};
                            if (SDL_GetDisplayUsableBounds(di, &ub) == 0 &&
                                ub.w > 0 && ub.h > 0) {
                                const int margin = 40;
                                const int max_w = ub.w - margin;
                                const int max_h = ub.h - margin;
                                if (want_w > max_w) {
                                    want_w = max_w;
                                    want_h = (int)(want_w / kStageAspect + 0.5f);
                                }
                                if (want_h > max_h) {
                                    want_h = max_h;
                                    want_w = (int)(want_h * kStageAspect + 0.5f);
                                }
                            }
                        }

                        if (want_w < 640) { want_w = 640; want_h = (int)(640 / kStageAspect + 0.5f); }
                        if (want_h < 360) { want_h = 360; want_w = (int)(360 * kStageAspect + 0.5f); }

                        lock_w = want_w;
                        lock_h = want_h;

                        // Only correct when it is actually off. SDL_SetWindowSize
                        // raises another SIZE_CHANGED, so setting it every time
                        // would be an endless volley between this handler and the
                        // window manager; the tolerance also absorbs the ±1px
                        // rounding of an odd width.
                        if (std::abs(nw - want_w) > 1 || std::abs(nh - want_h) > 1)
                            SDL_SetWindowSize(window_, want_w, want_h);
                        break;
                    }
                    default: break;
                }
                if (was_min != minimized) {
                    if (minimized) {
                        hidden_at = SDL_GetTicks();
                        engine::DebugLog("[win] hidden (minimized)\n");
                    } else {
                        engine::DebugLog("[win] restored after %.1fs hidden\n",
                                         hidden_at ? (SDL_GetTicks() - hidden_at) / 1000.0 : 0.0);
                        hidden_at = 0;
                    }
                }
            }
            // A Controls row is waiting for its new key: this press IS the answer,
            // and must not also act as whatever it is currently bound to.
            if (e.type == SDL_KEYDOWN && e.key.repeat == 0 && settings::KeyCaptureActive()) {
                settings::KeyCaptureFeed((int)e.key.keysym.sym);
                continue;
            }
            // A shortcut bound to a printable key must stay a keystroke while
            // the player is typing a deck name or a chat line.
            const bool key_typing = (e.type == SDL_KEYDOWN) && ImGui::GetIO().WantTextInput &&
                                    e.key.keysym.sym < 0x40000000;
            if (e.type == SDL_KEYDOWN && e.key.repeat == 0 && e.key.keysym.sym == SDLK_F4 &&
                (e.key.keysym.mod & KMOD_ALT) && e.key.windowID == main_id) {
                running_ = false;                        // Alt+F4 on the game window quits
            } else if (e.type == SDL_KEYDOWN && e.key.repeat == 0 && !key_typing &&
                       !(e.key.keysym.mod & KMOD_ALT) &&
                       (int)e.key.keysym.sym == settings::KeyFor(settings::KeyAction::CardEditor)) {
                editor_window::Toggle();                 // opens/closes the Card Editor window
            }
            if (e.type == SDL_KEYDOWN && e.key.repeat == 0 && !key_typing &&
                e.key.windowID == main_id &&
                (int)e.key.keysym.sym == settings::KeyFor(settings::KeyAction::Settings)) {
                settings::ToggleDetachedFromKey();
            }
            // F11 — borderless fullscreen toggle (see App::ToggleFullscreen).
            // The original handler was a ONE-WAY escape hatch that always forced
            // windowed mode, which is why F11 never maximized. Its restore
            // behaviour survives as the "leaving fullscreen" half, so a window
            // stuck edge-to-edge is still rescued by pressing F11 twice.
            if (e.type == SDL_KEYDOWN && e.key.repeat == 0 && !key_typing &&
                (int)e.key.keysym.sym == settings::KeyFor(settings::KeyAction::Fullscreen) &&
                e.key.windowID == main_id) {
                ToggleFullscreen();
                settings::NoteWindowFullscreen(fullscreen_);   // the Settings row follows F11
                // Re-seed the drag heuristic from whatever the window actually
                // became. Entering or leaving fullscreen moves both axes by
                // hundreds of pixels at once, and the first real drag afterwards
                // would compare against that stale pair and guess the wrong edge.
                SDL_GetWindowSize(window_, &lock_w, &lock_h);
            }

            // Anything the player did with their hands counts as ACTIVITY, and
            // activity is what lifts the menu frame cap (see the pacing block
            // below). A hover highlight that updates at 30fps reads as sluggish
            // even though the frame rate is technically fine: what the hand
            // feels is latency between moving the mouse and the interface
            // answering, and at 30fps that is up to 33ms of it.
            switch (e.type) {
                case SDL_MOUSEMOTION:
                case SDL_MOUSEBUTTONDOWN:
                case SDL_MOUSEBUTTONUP:
                case SDL_MOUSEWHEEL:
                case SDL_KEYDOWN:
                case SDL_KEYUP:
                case SDL_TEXTINPUT:
                    last_input_ms = SDL_GetTicks();
                    break;
                default: break;
            }

            // The Card Editor window owns its own events. If it handled this one,
            // don't also feed it to the main game's ImGui context.
            bool consumed = editor_window::HandleEvent(e);
            // ...and so does the Artwork crop window, which is a separate one.
            if (!consumed) consumed = crop_window::HandleEvent(e);
            if (!consumed && e.type == SDL_MOUSEWHEEL && e.wheel.windowID == main_id) {
                // Held back and fed to ImGui a little per frame (see BeginFrame),
                // so lists glide to a stop instead of jumping a fixed step.
                QueueWheel(-e.wheel.preciseX, e.wheel.preciseY);
                consumed = true;
            }
            if (!consumed) {
                ImGui_ImplSDL2_ProcessEvent(&e);
                if (e.type == SDL_DROPFILE && e.drop.file)
                    kaidan::card_editor::OnDropFile(e.drop.file);
            }
            if (e.type == SDL_DROPFILE && e.drop.file) SDL_free(e.drop.file);
        }

        // ── Display > Resolution ─────────────────────────────────────────────
        // The settings overlay deliberately includes no SDL and cannot see
        // window_, so picking a size there raises a one-shot request and the
        // actual resize happens here, once, on the frame after the click.
        //
        // Clamped with the SAME margin and floor as App::Init above, so asking
        // for 4K on a 1080p panel gives the biggest window that fits rather than
        // one hanging off the bottom of the screen. The bounds are read for the
        // display the window is CURRENTLY on, not display 0 — on a two-monitor
        // desk those are routinely different sizes.
        //
        // Re-centred rather than resized about the top-left corner, which would
        // walk a growing window off the right/bottom edge.
        //
        // Ignored while F11 fullscreen is active: that mode owns the geometry,
        // and resizing underneath it would leave the borderless window the wrong
        // size when it restores. The choice is still saved either way, so it
        // applies on the next request or the next launch.
        // Window mode from Settings (or the saved choice, on the first frame).
        // Never in a dev screenshot run, which sizes its own window.
        {
            bool want_fs = false;
            if (settings::ConsumeFullscreenRequest(want_fs) && !std::getenv("KAIDAN_DEV_SHOT")) {
                if (want_fs != fullscreen_) ToggleFullscreen();
                // ToggleFullscreen can bail (no display bounds). Make the saved
                // setting say what the window actually is, not what was asked for.
                if (settings::GetWindowFullscreen() != fullscreen_)
                    settings::NoteWindowFullscreen(fullscreen_);
            }
        }
        {
            int rw = 0, rh = 0;
            if (settings::ConsumeResolutionRequest(rw, rh) && !fullscreen_) {
                // A maximized window ignores SDL_SetWindowSize on Windows; drop
                // it back to normal first so the new size actually takes.
                if (SDL_GetWindowFlags(window_) & SDL_WINDOW_MAXIMIZED)
                    SDL_RestoreWindow(window_);

                int di = SDL_GetWindowDisplayIndex(window_);
                if (di < 0) di = 0;
                SDL_Rect ub{};
                if (SDL_GetDisplayUsableBounds(di, &ub) == 0 && ub.w > 0 && ub.h > 0) {
                    // The same rule App::Init uses — see FitWindowToDesktop.
                    // These two used to reserve different amounts (a flat 40px
                    // here, frame-plus-margin there), so launching with
                    // "1920 x 1080" and re-picking "1920 x 1080" from the settings
                    // gave two different windows on one desktop. Whatever a
                    // resolution means, it has to mean the same thing both ways
                    // round.
                    FitWindowToDesktop(ub, rw, rh);
                    // Snap to the locked aspect HERE, shrink-only, rather than
                    // letting the resize handler do it afterwards. The handler
                    // would derive whichever axis the (now stale) drag heuristic
                    // preferred and could grow the other one straight back past
                    // the clamp just applied; snapping first means the size that
                    // reaches the window is already final, and everything below
                    // records the truth.
                    if (rw / (float)rh > kStageAspect) rw = (int)(rh * kStageAspect + 0.5f);
                    else                               rh = (int)(rw / kStageAspect + 0.5f);
                    SDL_SetWindowSize(window_, rw, rh);
                    SDL_SetWindowPosition(window_,
                                          ub.x + (ub.w - rw) / 2,
                                          ub.y + (ub.h - rh) / 2);
                } else {
                    SDL_SetWindowSize(window_, rw, rh);
                    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED,
                                                   SDL_WINDOWPOS_CENTERED);
                }

                // Keep F11's restore geometry in step, so leaving fullscreen
                // later returns to the size just chosen instead of the one that
                // happened to be current when fullscreen was entered. Read back
                // from the window rather than trusting rw/rh — the window manager
                // is entitled to refuse a size, and a saved geometry that never
                // existed is worse than none.
                SDL_GetWindowSize(window_, &saved_w_, &saved_h_);
                SDL_GetWindowPosition(window_, &saved_x_, &saved_y_);
                // Re-seed the drag heuristic. It works out which edge the user
                // pulled by comparing against the last size the lock settled on,
                // and a programmatic jump of several hundred pixels would
                // otherwise look like an enormous drag on both axes.
                lock_w = saved_w_;
                lock_h = saved_h_;
            }
        }

        // Trust the WINDOW, not just the event.
        //
        // `minimized` is driven by SDL_WINDOWEVENT_RESTORED, which can arrive on
        // an iteration where the OS still reports the window as minimized. On
        // that one frame ImGui_ImplSDL2_NewFrame sets io.DisplaySize to (0,0) —
        // and the letterbox block in BeginFrame is guarded on
        // `g_win_w > 0 && g_win_h > 0`, so it is skipped, leaving DisplaySize at
        // zero for the whole frame. Every screen then lays out at 0x0: zero-sized
        // child windows, negative content regions, a UI scale computed from
        // nothing. That is the single least-tested state this program can be in,
        // it happens ONLY on the first frame after a restore, and it is exactly
        // where a null-pointer crash on that frame would come from.
        //
        // This is a SEPARATE local rather than an assignment to `minimized`, and
        // that distinction matters twice over. Writing `minimized = true` here
        // would be one-way — nothing else re-reads the OS flag, and `minimized`
        // only ever clears on an SDL event — so if the RESTORED event were
        // consumed on the very iteration this re-armed it, the loop would sit in
        // the hidden branch forever, pumping events and music and never drawing
        // again. A frozen window is a worse bug than the one being fixed. It
        // would also desync the hide/restore log above, which keys off
        // `minimized` and would then report a phantom second restore of 0.0s
        // directly above the point of any future crash — corrupting the one
        // number those lines exist to carry.
        //
        // Recomputed from the live flag every iteration, so it heals by itself
        // the moment the OS agrees the window is back.
        const bool render_ok =
            !minimized && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) == 0;

        if (!render_ok) {
            // Nothing to present to. Skip the frame entirely — no ImGui frame is
            // begun, so no ImGui call may be made until the next iteration; note
            // that everything after this block (editor window, music, sync poll)
            // is deliberately outside any ImGui frame already.
            //
            // What this branch must NOT skip is the network. A LAN duel's entire
            // pump — the socket read, the relayed-line drain, the chain pacing,
            // engine::Process() — lives inside the duel screen's Render(), which
            // is exactly what is not being called here. Left out, a minimized
            // HOST silently stops reading the guest's answers: the guest clicks,
            // its options clear because the response was sent, and the duel just
            // stops, with no error and no log line on either side.
            //
            // Each step below gets its own CrashPhase rather than riding under
            // idle:hidden, so a fault in Process() on a hidden frame is not
            // reported as the sleep.

            // A LAN session must also finish whatever screen change is in
            // flight. UpdateTransition is what actually RUNS a deferred GoTo —
            // StartDuel included — and skipping it means "click START, then
            // minimize while it loads" leaves current_ stuck on Screen::LAN with
            // the duel never begun and neither pump below able to reach it. The
            // action runs outside any ImGui frame, which is where UpdateTransition
            // wants to run anyway. Scoped to LAN: a solo session keeps the old
            // behaviour of simply resuming its curtain on restore, since a wedged
            // transition costs it nothing.
            if (engine::GetNetRole() != 0) {
                CrashPhase("transition:hidden");
                UpdateTransition();
            }
            if (current_ == Screen::Duel) {
                CrashPhase("lan:hidden");
                PumpLanWhileHidden((float)kHiddenMs / 1000.0f);
            } else if (current_ == Screen::LAN) {
                // The LOBBY has the same trap and cannot use the same cure: it
                // shares one message queue with the duel, and the duel's drain
                // pops every line and discards anything that isn't M/R/Q — so
                // running that here would eat START, RDY and NAME outright.
                //
                // Update() alone is the safe half. It is the socket read and, for
                // a host, the accept(): without it a guest's connect() completes
                // at the TCP level, the guest reports "connected", and the host
                // never learns it exists. Lines it queues stay queued and the
                // lobby drains them normally on restore.
                CrashPhase("lan:lobby-hidden");
                net::lan::Update();
            }
            // The SDL_Delay stands in for the vsync block we are not performing.
            // Without it this loop would spin a core flat out doing nothing,
            // which would be a far worse outcome than the frames it saves.
            CrashPhase("idle:hidden");
            if (g_dev_restore_at && SDL_GetTicks() >= g_dev_restore_at) {
                g_dev_restore_at = 0;
                SDL_RestoreWindow(window_);
            }
            SDL_Delay(kHiddenMs);
        } else {
            // ── Frame pacing ─────────────────────────────────────────────────
            // The largest CPU control in the program. Vsync alone ties the WORK
            // rate to the panel: on a 144Hz display this loop rebuilt and
            // submitted 144 complete frames a second — every card, every
            // ornament, the whole draw list — for a board that is usually not
            // moving. Nothing here is individually expensive; it was simply all
            // of it, two and a half times more often than a card game needs.
            //
            // V-Sync and the frame-rate limit are two independent settings (see
            // settings_overlay.hpp) that combine into whichever of three
            // mechanisms actually reaches the requested target, decided fresh
            // every time either one changes, by MEASURING the driver rather
            // than assuming it:
            //
            //   free (swap interval)  The target divides the refresh rate
            //                  evenly, so presenting on every Nth vblank IS the
            //                  target rate exactly. Zero CPU cost, no tearing,
            //                  no wall clock involved — this is the case to
            //                  land in whenever the display allows it.
            //   precise limiter  The target does NOT divide the refresh rate
            //                  (60 on a 144Hz panel; anything above the panel's
            //                  own refresh), or V-Sync is off, or the driver
            //                  refused the interval asked for. A performance-
            //                  counter deadline gates when each frame is
            //                  allowed to start, so the number in the menu is
            //                  always the number delivered — never rounded to
            //                  the nearest vblank multiple the way a swap-
            //                  interval-only cap used to be.
            //   uncapped     "Unlimited" with V-Sync off: no interval, no
            //                  limiter, the loop simply runs as fast as it can.
            //
            // The target itself follows the screen: a duel may be animating
            // something being watched closely, a title screen never is.
            {
                // Menus run at the idle rate only while nobody is TOUCHING them.
                // The first cut held the menu at 30fps unconditionally, and
                // hovering the main menu immediately felt slow — correctly,
                // because it was: the interface could not answer a mouse move for
                // up to 33ms. Interaction is exactly the moment worth spending
                // frames on, and it lasts seconds rather than the whole time the
                // screen is open.
                //
                // 800ms of hysteresis, so a pause between movements does not drop
                // the rate mid-gesture and the swap interval is not rewritten
                // several times a second (some drivers hitch on that). The duel is
                // never throttled this way: it animates on its own schedule, and a
                // card that starts moving while the mouse is still is the one
                // thing this must not make choppy.
                const bool interacting = (SDL_GetTicks() - last_input_ms) < 800u;
                const int  idle_menu   = settings::GetMenuFpsCap();
                const int  want = (current_ == Screen::Duel || interacting
                                   || idle_menu <= 0)
                                  ? settings::GetFpsCap()
                                  : idle_menu;
                const bool want_vsync = settings::GetVsyncEnabled();
                if (pacing != settings::GetPacing()) {
                    pacing = settings::GetPacing();
                    spin_margin_ms = initialMargin();
                    spin_tune_frames = spin_tune_late = 0;
                }

#ifdef _WIN32
                if (pacedFullscreen != fullscreen_) {
                    pacedFullscreen = fullscreen_;
                    fps_target = -1;
                }
#endif
                if (want != fps_target || want_vsync != vsync_want_applied) {
                    fps_target         = want;
                    vsync_want_applied = want_vsync;

                    SDL_DisplayMode dm;
                    int hz = 0;
                    if (SDL_GetCurrentDisplayMode(
                            SDL_GetWindowDisplayIndex(window_), &dm) == 0)
                        hz = dm.refresh_rate;
                    if (hz <= 0) hz = 60;      // driver would not say

                    // What we ASK for. Plain vsync (or off) unless a capped
                    // target happens to be a whole-vblank divisor of the
                    // refresh rate, in which case a bigger interval does the
                    // limiting for free — the display simply doesn't present
                    // that often, at zero CPU cost and with no wall clock
                    // involved at all. There is no upper bound on the interval
                    // tried here: a big interval that turns out to be wrong is
                    // caught below by MEASURING what the driver actually did,
                    // not by refusing to trust a big number up front — trusting
                    // a guess instead of a measurement is exactly the class of
                    // mistake this project has been burned by before.
                    int interval = want_vsync ? 1 : 0;
                    if (fps_target > 0 && want_vsync) {
                        int cand = (hz + fps_target / 2) / fps_target;  // nearest
                        if (cand < 1) cand = 1;
                        interval = cand;
                    }
                    if (gfx::SetSwapInterval(interval) != 0) {
                        // Refused outright (an interval the driver won't do at
                        // all, off included on some setups). Fall back to the
                        // one every driver accepts and let the measurement
                        // below decide whether that alone reaches the target.
                        gfx::SetSwapInterval(1);
                    }

                    // What the driver ACTUALLY did — never assumed. `got` is
                    // 0 when vsync is genuinely off, N for an accepted
                    // interval of N; it may match neither `interval` above nor
                    // `want_vsync` (some drivers silently clamp a big interval,
                    // or refuse to disable vsync from a forced control-panel
                    // setting), and everything past this line is keyed off
                    // this measured value rather than the request.
                    const int   got            = gfx::GetSwapInterval();
                    const float rate_from_got  = (got > 0) ? (float)hz / (float)got : 0.0f;
                    // Does vsync alone already land on the target (within a
                    // fraction of a frame — hz and interval are both integers,
                    // so a real match is exact; this only absorbs float noise)?
                    // "Unlimited" (fps_target <= 0) always counts as reached by
                    // whatever vsync is doing, since there is no lower target
                    // to fall short of — Unlimited means "no cap of ours on top
                    // of V-Sync", not "force V-Sync off". Turning V-Sync off is
                    // what actually uncaps it; that is V-Sync's job, not this
                    // cap's.
                    const bool vsync_reaches_target =
                        got > 0 &&
                        (fps_target <= 0 ||
                         std::fabs(rate_from_got - (float)fps_target) < 0.5f);

                    precise_mode = (fps_target > 0) && !vsync_reaches_target;
                    frame_period_ms = precise_mode ? (1000.0 / (double)fps_target) : 0.0;
#ifdef _WIN32
                    const bool useOutput = want_vsync && got == 1 && fps_target == hz &&
                        hz >= 120 && !fullscreen_;
                    outputSync = gfx::ConfigureRefreshWait(useOutput ? hz : 0);
#endif
                    next_frame_pc   = 0;   // reseed: schedule from the next frame
                    // Fresh tuning window for the new target — NOT a reset of
                    // spin_margin_ms itself, which is what this machine's
                    // timer needs and doesn't change just because the target
                    // did.
                    spin_tune_frames = 0;
                    spin_tune_late   = 0;

                    // The period vsync is ACTUALLY holding, from the measured
                    // interval — this feeds the self-tuning idle-sleep
                    // controller below, which only means something when vsync
                    // itself is the metronome (i.e. NOT precise_mode).
                    vsync_period_ms = (got > 0) ? (1000.0f * (float)got / (float)hz) : 0.0f;
                    // New pacing, new slack: start from zero and let the
                    // controller find it again rather than carrying a value
                    // earned under a different period.
                    idle_sleep_ms = idle_worst_ms = idle_frames = 0;
                    idle_prev_present = 0;

                    engine::DebugLog(
                        "[perf] fps cap: target=%d vsync=%s(%s) interval req=%d got=%d "
                        "mode=%s vsync=%.2fms (~%dfps)\n",
                        fps_target, want_vsync ? "on" : "off",
                        got == 0 ? "off" : "on",
                        interval, gfx::GetSwapInterval(),
#ifdef _WIN32
                        outputSync ? "display-clock" :
#endif
                        precise_mode ? "precise-limiter"
                                     : (got == 0 ? "uncapped" : "vsync-locked"),
                        vsync_period_ms,
                        vsync_period_ms > 0.0f ? (int)(1000.0f / vsync_period_ms + 0.5f) : 0);
                }
            }

            // How long THIS frame's tail spin (below) actually ran, in
            // microseconds — measured, not assumed, same as everything else in
            // this investigation. 0 on any frame that doesn't take the
            // precise_mode branch at all.
            Uint32 frame_spin_us = 0;
            Uint64 refreshWait = 0;

            // ── Does an AUXILIARY window hold the input focus? ───────────
            //
            // `focused` is the MAIN window's flag, and the Card Editor lives in
            // its own OS window — so the moment you click into the editor, main
            // goes unfocused and the branch below paces the entire loop at
            // kIdleFPS. The auxiliary windows are rendered once per loop
            // iteration, so THEY drop to 30fps too. Every log in this
            // investigation shows it: `[aux] editor ... over 27 frames`, in
            // every window, while the main window managed 53-61 whenever it had
            // focus. Aimer reported it as scroll wheeling in the card editor
            // feeling "very slightly choppy", which is exactly what a 28fps
            // scroll looks like.
            //
            // The idle throttle is right — a window nobody is looking at should
            // not burn a core — it was just asking the wrong question. What it
            // wants to know is whether the USER is looking at this process, not
            // whether they are looking at one particular window of it. With the
            // whole app in the background both checks fail and the throttle
            // still applies, which is the case it was written for.
            //
            // Costs the main window's own frame (~1.6ms) at 60Hz instead of
            // 30Hz while the editor is up. Not the video decoder: the clip is
            // 30fps and Tick paces off its own clock, so `vid dec` is unchanged
            // either way.
            bool aux_focused = false;
            {
                auto has_focus = [](SDL_Window* w) {
                    return w && (SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS) != 0;
                };
                aux_focused = has_focus(editor_window::Window())
                           || has_focus(crop_window::Window());
            }

            if (!benchmark && !focused && !aux_focused) {
                // Nothing of ours has the focus: hold to kIdleFPS. The wait goes
                // BEFORE the frame rather than after the swap so the cadence is
                // measured present-to-present and stays honest no matter what
                // the frame itself ends up costing.
                const Uint32 now   = SDL_GetTicks();
                const Uint32 since = now - last_present;
                if (since < kIdleFrameMs) SDL_Delay(kIdleFrameMs - since);
#ifdef _WIN32
            } else if (outputSync) {
                const Uint64 waitStart = SDL_GetPerformanceCounter();
                outputSync = gfx::WaitForRefresh();
                refreshWait = SDL_GetPerformanceCounter() - waitStart;
#endif
            } else if (precise_mode) {
                // Schedules off an ABSOLUTE performance-counter deadline rather
                // than "sleep the period and repeat" — the latter accumulates
                // drift the instant one frame runs long (a cut-in decoding, a
                // GC-style stall), permanently pushing every frame after it
                // back by the same amount. Anchoring each deadline to the last
                // one instead means a single slow frame costs exactly one
                // frame, never a creeping lag.
                //
                // Sleep for most of the wait — SDL_Delay is Sleep() underneath,
                // only as precise as the OS timer, commonly 1-15ms of slop —
                // then spin the last sliver on the performance counter for the
                // precision Sleep can't give. This is the SAME split the
                // vsync-spin fix elsewhere in this file is built on: a bounded
                // spin that is deliberate and measured costs nothing worth
                // worrying about; an UNbounded one (a full vsync wait
                // misread as CPU work) is the bug that fix exists for.
                //
                // "The last sliver" is spin_margin_ms, not a fixed 2ms — the
                // field logs from the first cut of this limiter (a hard-coded
                // 2ms) showed it spinning that long on essentially EVERY
                // frame, which at 60fps is ~120ms of pure busy-loop a second —
                // close to an eighth of one core doing nothing but polling a
                // clock. See spin_margin_ms's declaration above for the tuner
                // that replaces the guess with a measurement.
                const Uint64 freq  = SDL_GetPerformanceFrequency();
                const Uint64 now0  = SDL_GetPerformanceCounter();
                if (next_frame_pc == 0) next_frame_pc = now0;

                if (now0 < next_frame_pc) {
                    const double remain_ms =
                        (double)(next_frame_pc - now0) * 1000.0 / (double)freq;
                    if (remain_ms > (double)spin_margin_ms) {
                        const double want_ms = remain_ms - (double)spin_margin_ms;
#ifdef _WIN32
                        if (!useFineTimer() || !limiterTimer.wait(want_ms))
#endif
                        {
                            const double rounded = want_ms + 0.5;
                            const Uint32 delay = (Uint32)(rounded <= remain_ms ? rounded : want_ms);
                            SDL_Delay(delay);
                        }
                    }
                    const Uint64 spin_start = SDL_GetPerformanceCounter();
                    // Did the timer already carry us PAST the deadline? Windows'
                    // timer is only as fine as the current scheduling quantum,
                    // and that is not guaranteed to be the ~1ms this file
                    // otherwise gets by asking for it — an overshoot here means
                    // this frame's margin was too small, and is exactly what
                    // feeds the tuner below.
                    const bool delay_overshot = spin_start >= next_frame_pc;
                    while (SDL_GetPerformanceCounter() < next_frame_pc) {
#ifdef _WIN32
                        if (useFineTimer()) YieldProcessor();
#endif
                    }
                    const Uint64 spin_end = SDL_GetPerformanceCounter();
                    if (spin_end > spin_start)
                        frame_spin_us = (Uint32)((double)(spin_end - spin_start)
                                                  * 1e6 / (double)freq);

                    // ── Self-tuning spin margin ──────────────────────────────
                    // Same shape as the idle-sleep controller a few hundred
                    // lines below (64-frame windows, so one noisy frame can't
                    // swing it): shrink towards zero whenever this machine's
                    // SDL_Delay is consistently precise enough not to need a
                    // safety margin at all, grow the moment it isn't. A fixed
                    // margin is either wasted CPU on a machine whose timer is
                    // finer than the guess, or not enough on one whose timer
                    // is coarser — there is no one constant that is right for
                    // every machine this runs on.
                    if (delay_overshot) ++spin_tune_late;
                    if (++spin_tune_frames >= 64) {
                        // Tune only the CPU wait. Preserve absolute deadlines,
                        // the selected refresh interval and all render work.
                        const bool efficient = pacing == Pacing::Efficient;
                        const float floor_ms = pacing == Pacing::Precise ? 1.0f : (efficient ? 0.10f : 0.20f);
                        const float ceiling_ms = efficient ? 0.45f : 4.0f;
                        spin_margin_ms = std::clamp(spin_margin_ms + (spin_tune_late ? 0.25f : -0.05f),
                                                    floor_ms, ceiling_ms);
                        spin_tune_frames = 0;
                        spin_tune_late   = 0;
                    }
                }

                const Uint64 period_ticks =
                    (Uint64)(frame_period_ms * (double)freq / 1000.0);
                next_frame_pc += period_ticks;

                // A real stall (alt-tab, a breakpoint, a multi-second hitch)
                // must not be repaid by firing a burst of frames back-to-back
                // with no wait at all until the schedule "catches up" — that
                // would read as a freeze followed by a stutter of fast frames
                // instead of just a freeze. Resync to now rather than chase it.
                const Uint64 now1 = SDL_GetPerformanceCounter();
                if (next_frame_pc < now1) next_frame_pc = now1;
            } else if (vsync_period_ms > 2.0f && idle_sleep_ms > 0) {
                // vsync is the metronome; this just hands back the slack the
                // controller has proven is there. See vsync_period_ms above.
                const Uint32 now   = SDL_GetTicks();
                const Uint32 since = now - last_present;
                if (since < idle_sleep_ms) {
                    const Uint32 delay = idle_sleep_ms - since;
#ifdef _WIN32
                    // Same gate as the precise path: legacy D3D11 presentation
                    // with Balanced pacing keeps the SDL wait it was tuned on.
                    if (!useFineTimer() || !limiterTimer.wait(delay))
#endif
                        SDL_Delay(delay);
                }
            }

            // Advance the covered transition BEFORE the frame opens. On the
            // frame after a request this is where the deferred action actually
            // runs — screen switch, StartDuel and all — against a window that
            // was already presented black on the previous pass.
            CrashPhase("transition");
            UpdateTransition();

            const Uint32 t_frame0  = SDL_GetTicks();
            const Uint64 pc_frame0 = SDL_GetPerformanceCounter();

            // Begin this frame's GPU timer query (see g_gpu_* near the top
            // of this file) — must bracket the same span as the CPU
            // pc_frame0..g_pc_before_swap measurement below, closed in
            // EndFrame, so gpu= and cpu= in the 1s log describe the same
            // work rather than two differently-scoped measurements.
            // Leave pending results intact when the GPU falls behind the ring.
            g_gpu_recording = g_gpu_supported && !g_gpu_query_pending[g_gpu_query_write];
            if (g_gpu_recording) {
                querySample[g_gpu_query_write] = samples.size();
                if (g_gpu_native) gpu::TimerBegin(g_gpu_query_write);
                else g_gpu_begin_query(GL_TIME_ELAPSED, g_gpu_query_ids[g_gpu_query_write]);
            }

            CrashPhase("BeginFrame");
            BeginFrame();
            CrashPhase("RenderCurrentScreen");
            RenderCurrentScreen();
            CrashPhase("EndFrame");
            EndFrame();
            if (benchmark && samples.size() < samples.capacity())
                samples.push_back({pc_frame0, g_pc_before_swap, g_pc_after_swap, frame_spin_us, g_uiWork,
                                   cutin_fx::RenderedThisFrame(), refreshWait, g_clear_skipped});
            CrashPhase("presented");
            last_present = SDL_GetTicks();

            // ── Frame-time watch ─────────────────────────────────────────────
            // One line per second into engine_log.txt, and only while focused
            // and out of a transition, so it describes ordinary play rather than
            // loading.
            //
            // This exists because "it spikes every so often for a frame or two"
            // is impossible to chase by reading code: three separate rounds have
            // now produced three plausible culprits, and a plausible culprit is
            // not a measurement. WORST is the number that matters — an average
            // hides exactly the one frame being complained about — and the ratio
            // of worst to average says immediately whether there is a spike at
            // all or just a high baseline.
            //
            // Cost is two SDL_GetTicks calls and a comparison per frame, and one
            // formatted line per second. SDL_GetTicks is millisecond-resolution,
            // so a frame under 1 ms reads as 0; that is fine here, since the
            // question is which frames are LONG.
            {
                const Uint32 fms = last_present - t_frame0;
                // ── Idle-sleep controller ────────────────────────────────────
                // Judged on PRESENT-TO-PRESENT, not on `fms`. `fms` is stamped
                // after the sleep, so it shrinks by exactly as much as the sleep
                // grows and would report everything as fine right up until the
                // display was running at half rate. The gap between presents is
                // the thing the eye actually sees, and it is flat at one vsync
                // period for as long as the sleep is safe — the moment a present
                // slips a vblank it doubles, which is unmistakable.
                //
                // Grow by 1ms per clean window, halve on a slipped one, cap at
                // 80% of the period so there is always margin for a frame that
                // suddenly costs more than its neighbours (a cut-in spinning up,
                // an art upload landing) without that frame having to be
                // predicted.
                // Skipped while precise_mode is driving the cap: cadence there
                // is deliberately not a fixed vsync interval (that is the whole
                // point of the limiter), so the "worst present-to-present gap"
                // this controller watches for would be measuring the wrong
                // thing and slowly growing a sleep nothing is reading.
                // Also skipped under the display clock, which waits on the
                // vblank itself and never reads idle_sleep_ms: left running, the
                // sleep climbed to its cap there, and the first frames after a
                // fall-back to native vsync then slept straight past refreshes.
                if (vsync_period_ms > 2.0f && !precise_mode && !outputSync) {
                    if (idle_prev_present != 0) {
                        const Uint32 cad = last_present - idle_prev_present;
                        if (cad > idle_worst_ms) idle_worst_ms = cad;
                    }
                    idle_prev_present = last_present;
                    // Give the next frame its full budget immediately on a
                    // missed refresh. Do not wait 64 frames to recover.
                    if (idle_worst_ms > vsync_period_ms * 1.5f) {
                        idle_sleep_ms /= 2;
                        idle_worst_ms = idle_frames = 0;
                    } else if (++idle_frames >= 64) {
                        // Direct D3D11 shares the swap-chain buffer with the
                        // compositor. Leave room for a late timer wake and GPU
                        // submission before the next vblank, especially at 144 Hz.
                        const float fraction = gfx::TopDownSurface() ? 0.45f : 0.80f;
                        const Uint32 cap = (Uint32)(vsync_period_ms * fraction);
                        if (idle_sleep_ms < cap) ++idle_sleep_ms;
                        idle_worst_ms = 0;
                        idle_frames   = 0;
                    }
                }
                ++perf_frames;
                auto countWork = [](unsigned value, unsigned& sum, unsigned& peak) {
                    sum += value;
                    if (peak < value) peak = value;
                };
                countWork(g_uiWork.draws, uiTotal.draws, uiPeak.draws);
                countWork(g_uiWork.binds, uiTotal.binds, uiPeak.binds);
                countWork(g_uiWork.triangles, uiTotal.triangles, uiPeak.triangles);
                countWork(g_uiWork.culled, uiTotal.culled, uiPeak.culled);
                perf_ms_total += fms;
                if (fms > perf_ms_worst) perf_ms_worst = fms;
                if (fms >= 8) ++perf_frames_slow;      // ~2x a 144Hz budget

                // CPU work, separated from the vsync wait, in MICROSECONDS —
                // millisecond ticks cannot resolve a 2ms frame at all, and 2ms
                // versus 5ms is the entire question when the total is pinned at
                // one refresh interval either way.
                if (g_pc_before_swap > pc_frame0) {
                    const double freq = (double)SDL_GetPerformanceFrequency();
                    const Uint64 dcpu = g_pc_before_swap - pc_frame0;
                    const Uint32 cpu_us =
                        (Uint32)((double)dcpu * 1e6 / (freq > 0.0 ? freq : 1.0));
                    perf_cpu_us_total += cpu_us;
                    if (cpu_us > perf_cpu_us_worst) perf_cpu_us_worst = cpu_us;
                    ++perf_cpu_frames;

                    // The present call itself. Round 106 excluded this span
                    // from cpu avg above because it is a driver spin-wait, not
                    // our work — measuring it here (Round 110) turns that into
                    // something the log shows rather than something the code
                    // just doesn't look at. A high number here on a frame that
                    // otherwise took the free/zero-cost swap-interval path
                    // (not precise_mode) is exactly Round 106's original bug;
                    // a high number here WITH precise_mode active is this
                    // investigation's own new suspect — our wall-clock
                    // schedule not landing on a vblank boundary, leaving the
                    // driver to spin out the remainder.
                    if (g_pc_after_swap > g_pc_before_swap) {
                        const Uint64 dpresent = g_pc_after_swap - g_pc_before_swap;
                        const Uint32 present_us =
                            (Uint32)((double)dpresent * 1e6 / (freq > 0.0 ? freq : 1.0));
                        perf_present_us_total += present_us;
                        if (present_us > perf_present_us_worst)
                            perf_present_us_worst = present_us;
                    }
                }

                // Our OWN tail spin inside the precise limiter — see
                // frame_spin_us above. Kept entirely separate from the present
                // accounting just above: that one is the DRIVER spinning,
                // this one is US spinning, and conflating them would leave no
                // way to tell which side of the frame to fix.
                if (frame_spin_us > 0) {
                    perf_spin_us_total += frame_spin_us;
                    if (frame_spin_us > perf_spin_us_worst)
                        perf_spin_us_worst = frame_spin_us;
                    ++perf_spin_frames;
                }

                // Harvest GPU timer results — see g_gpu_* near the top of
                // this file. NEVER blocks: this only reads a query that was
                // ENDED in some earlier frame, and only once the driver
                // itself says the result has arrived. A slot with nothing
                // ready yet is left exactly as it was and checked again
                // next frame; there is no polling loop and no wait here.
                if (g_gpu_supported) {
                    for (int gi = 0; gi < kGpuQuerySlots; ++gi) {
                        if (!g_gpu_query_pending[gi]) continue;
                        KaidanGLuint64 gpu_ns = 0;
                        if (g_gpu_native) {
                            unsigned long long ns = 0;
                            const int r = gpu::TimerResult(gi, ns);
                            if (r == 0) continue;
                            g_gpu_query_pending[gi] = false;
                            if (r < 0) continue;   // the clock changed mid-frame: void
                            gpu_ns = (KaidanGLuint64)ns;
                        } else {
                            GLint avail = 0;
                            g_gpu_get_query_iv(g_gpu_query_ids[gi], GL_QUERY_RESULT_AVAILABLE, &avail);
                            if (!avail) continue;
                            g_gpu_get_query_ui64v(g_gpu_query_ids[gi], GL_QUERY_RESULT, &gpu_ns);
                            g_gpu_query_pending[gi] = false;
                        }
                        if (benchmark && querySample[gi] < samples.size())
                            samples[querySample[gi]].gpuMs = double(gpu_ns) / 1.0e6;
                        const Uint32 gpu_us = (Uint32)(gpu_ns / 1000ull);
                        perf_gpu_us_total += gpu_us;
                        if (gpu_us > perf_gpu_us_worst) perf_gpu_us_worst = gpu_us;
                        ++perf_gpu_frames;
                    }
                }
                if (last_present - perf_window0 >= 1000u) {
                    // Harvested HERE, before the focused/transition guard below,
                    // and not inside it.
                    //
                    // Every perf_* counter is reset at the bottom of this block
                    // unconditionally, but these two are reset by the act of
                    // reading them — so while they were read only on the frames
                    // that actually PRINT, a window skipped for being unfocused
                    // or mid-transition rolled its video and streaming work into
                    // whatever window printed next. The result is a line that
                    // reports several seconds of decode against one second of
                    // frames, and it is not a subtle distortion: one window in
                    // Aimer's log read `dec=722.8ms n=291/266` for a 30fps clip,
                    // which reads as the decoder eating 72% of a second and is
                    // really three or four seconds' worth stacked into one line.
                    // Chasing that would have been a whole round spent on a
                    // pacing bug that does not exist — Tick already clamps the
                    // backlog to two frames and guarantees at most one upload
                    // per call, and the code was right all along.
                    //
                    // Reading them unconditionally makes a skipped window
                    // DISCARD its stats, which is what every other counter here
                    // already does, so a printed line always describes exactly
                    // the second it belongs to.
                    const auto vst = kaidan::video::TakeStats();
                    const auto ust = textures::TakeUploadStats();
                    if ((focused || benchmark) && !TransitionActive() && perf_frames > 0) {
                        int    sc_n = 0, art_n = 0, cu_n = 0, ui_n = 0;
                        size_t sc_b = 0, art_b = 0, cu_b = 0, ui_b = 0;
                        textures::ScaledCacheStats(&sc_n, &sc_b);
                        textures::ArtCacheStats(&art_n, &art_b, &cu_n, &cu_b);
                        textures::UiCacheStats(&ui_n, &ui_b);
                        // The largest single UI sprite resident right now, by
                        // name. `ui=` being large says nothing about WHICH
                        // sprite is large, and that is always the next question.
                        const char* big_n = textures::UiCacheTopString(3);
                        // What the OS thinks we cost. Printed even when the
                        // texture numbers look fine, because the gap between
                        // the two IS the remaining work.
                        size_t ws = 0, pv = 0;
                        const bool have_proc = ProcessMemory(&ws, &pv);
                        const double kMB = 1024.0 * 1024.0;
                        engine::DebugLog(
                            "[perf] 1s: frames=%u avg=%.2fms worst=%ums slow(>=8ms)=%u "
                            "cpu avg=%.2fms worst=%.2fms (%.0f%% of frame) "
                            "present avg=%.2fms worst=%.2fms "
                            "gpu avg=%.2fms worst=%.2fms(%u) "
                            "spin avg=%.2fms worst=%.2fms(%u) "
                            "margin=%.2fms "
                            "vid dec=%.1f/%.2fms cvt=%.1f/%.2fms up=%.1f/%.2fms map=%.1f/%.2fms n=%u/%u/%u "
                            "str xfer=%.1f/%.2fms alloc=%.1f/%.2fms sync=%.1f/%.2fms(%u) n=%u/%u/%.1fMB bud=%.1fMB "
                            "tex art=%d/%.0fMB ui=%d/%.0fMB cu=%d/%.0fMB scaled=%d/%.1fMB "
                            "total=%.0fMB idle=%ums\n",
                            perf_frames,
                            (double)perf_ms_total / (double)perf_frames,
                            perf_ms_worst, perf_frames_slow,
                            // CPU work per frame, and what share of the presented
                            // frame time it actually is. The remainder used to be
                            // described as "the vsync block, which costs
                            // nothing" — present= and spin= just below are what
                            // actually check that claim instead of repeating it.
                            perf_cpu_frames
                                ? (double)perf_cpu_us_total / (double)perf_cpu_frames / 1000.0
                                : 0.0,
                            (double)perf_cpu_us_worst / 1000.0,
                            (perf_cpu_frames && perf_ms_total)
                                ? ((double)perf_cpu_us_total / 1000.0)
                                      / (double)perf_ms_total * 100.0
                                : 0.0,
                            // The present call: SDL_GL_SwapWindow itself. This is
                            // where a driver's vsync wait lives (Round 106) — high
                            // here on a frame that took the free swap-interval
                            // path is that original bug; high here WHILE spin=
                            // below is also nonzero is the wall-clock limiter's
                            // schedule missing the vblank and the driver eating
                            // the remainder.
                            perf_cpu_frames
                                ? (double)perf_present_us_total / (double)perf_cpu_frames / 1000.0
                                : 0.0,
                            (double)perf_present_us_worst / 1000.0,
                            // GPU EXECUTION time for the same span as cpu=
                            // above — see the g_gpu_* globals' doc comment
                            // near the top of this file for why this lags a
                            // few frames behind rather than matching cpu=
                            // frame-for-frame, and reads 0.00(0) outright if
                            // the driver never exposed timer queries at all
                            // (gpu_supported false). This is the number that
                            // actually answers "is the GPU doing a lot of
                            // work", where cpu= only says how long WE spent
                            // building the command list it then executes.
                            perf_gpu_frames
                                ? (double)perf_gpu_us_total / (double)perf_gpu_frames / 1000.0
                                : 0.0,
                            (double)perf_gpu_us_worst / 1000.0,
                            perf_gpu_frames,
                            // OUR tail spin inside the precise limiter (see
                            // frame_spin_us). Averaged over every frame in the
                            // window, not just the ones that spun, so this
                            // number times frame rate is directly "how much of
                            // one core this alone is costing" — the count in
                            // parens is how many of this window's frames spun
                            // at all, so a nonzero average with a low count
                            // reads as occasional, not constant.
                            perf_frames
                                ? (double)perf_spin_us_total / (double)perf_frames / 1000.0
                                : 0.0,
                            (double)perf_spin_us_worst / 1000.0,
                            perf_spin_frames,
                            // The tuner's current setting, so a run can be
                            // watched converging instead of only inferred from
                            // spin= after the fact. 0.00 outside precise_mode
                            // (the margin means nothing when nothing is
                            // spinning against it).
                            precise_mode ? (double)spin_margin_ms : 0.0,
                            // Each pair is TOTAL ms spent in that stage across
                            // the whole 1s window, then the worst single call in
                            // it. Totals rather than per-call averages because
                            // the question is "how much of this second went
                            // here", which compares directly against cpu= and
                            // gpu= above; the worst is what separates a steady
                            // cost from a periodic stall. n= is frames decoded /
                            // textures uploaded, so a decode:upload ratio above
                            // 1 shows the skip-without-uploading path working.
                            vst.dec_ms, vst.dec_worst,
                            vst.cvt_ms, vst.cvt_worst,
                            vst.up_ms,  vst.up_worst,
                            // Inside up= above, not additional to it. A spike
                            // that shows up here is the ring mapping a slot the
                            // GPU has not finished with; one that does not is
                            // the copy or the driver. The third count is how
                            // many uploads gave up on the ring entirely.
                            vst.map_ms, vst.map_worst,
                            vst.frames, vst.uploads, vst.direct,
                            // Same reading convention as the vid= group above:
                            // total ms across the window, then the worst single
                            // call in it. A large total with a small worst is a
                            // steady bandwidth cost; a small total with a large
                            // worst is a stall, and a stall is what the spikes
                            // look like.
                            ust.xfer_ms,  ust.xfer_worst,
                            ust.alloc_ms, ust.alloc_worst,
                            // The synchronous paths, which are NOT part of the
                            // two above — they never touch the streamer at all.
                            ust.sync_ms, ust.sync_worst, ust.syncs,
                            ust.slices, ust.allocs, (double)ust.bytes / kMB,
                            (double)ust.budget / kMB,
                            art_n, (double)art_b / kMB,
                            ui_n,  (double)ui_b  / kMB,
                            cu_n,  (double)cu_b  / kMB,
                            sc_n,  (double)sc_b  / kMB,
                            (double)(art_b + ui_b + cu_b + sc_b) / kMB,
                            // What the idle-sleep controller settled on. If this
                            // is 0 while frames are pinned at the refresh rate,
                            // the sleep is being refused by the back-off and the
                            // spin is still being paid — that is the number to
                            // read first when power looks wrong.
                            idle_sleep_ms);
                        const double frames = perf_frames;
                        engine::DebugLog("[work] main UI avg/peak per frame draws=%.1f/%u binds=%.1f/%u triangles=%.1f/%u culled=%.1f/%u\n",
                            uiTotal.draws/frames, uiPeak.draws, uiTotal.binds/frames, uiPeak.binds,
                            uiTotal.triangles/frames, uiPeak.triangles, uiTotal.culled/frames, uiPeak.culled);
                        // Second line rather than a longer first one: this pair
                        // is read on its own, and a 200-column log line is read
                        // by nobody.
                        // (A `_heapmin` probe lived here. It tested whether the
                        // unaccounted private bytes were pages the CRT was
                        // holding rather than memory in use, and answered
                        // "443MB -> 443MB, +0.0MB reclaimed" on every run. The
                        // hypothesis is dead and the probe walked the whole heap
                        // after every decode burst to keep proving it, so it is
                        // gone. The finding is in the project history; the gap is
                        // init-time subsystems the texture accounting never knew
                        // about, not a leak.)
                        if (have_proc)
                            engine::DebugLog(
                                "[perf] mem: working=%.0fMB private=%.0fMB "
                                "(tex accounted %.0fMB "
                                "+ sfx %.1fMB) top ui: %s\n",
                                (double)ws / kMB, (double)pv / kMB,
                                (double)(art_b + ui_b + cu_b + sc_b) / kMB,
                                (double)sfx::MemoryBytes() / kMB,
                                big_n ? big_n : "(none)");
                    }
                    perf_window0     = last_present;
                    perf_frames      = 0;
                    perf_frames_slow = 0;
                    perf_ms_total    = 0;
                    perf_ms_worst    = 0;
                    perf_cpu_us_total = 0;
                    perf_cpu_us_worst = 0;
                    perf_cpu_frames   = 0;
                    perf_present_us_total = 0;
                    perf_present_us_worst = 0;
                    perf_gpu_us_total     = 0;
                    perf_gpu_us_worst     = 0;
                    perf_gpu_frames       = 0;
                    uiTotal = uiPeak = {};
                    perf_spin_us_total    = 0;
                    perf_spin_us_worst    = 0;
                    perf_spin_frames      = 0;
                }
            }

            if (!first_frame_logged) {
                first_frame_logged = true;
                engine::DebugLog("[perf] FIRST FRAME presented  %5u ms after Init()\n",
                                 SDL_GetTicks() - t_run0);
            }
        }

        CrashPhase("editor_window");
        // Dev: KAIDAN_DEV_OPEN_EDITOR opens the Card Editor's own window once the
        // game is up (with KAIDAN_DEV_AUX_SHOT, aux_window saves a frame of it).
        {
            static bool s_dev_editor_opened = false;
            static const bool s_dev_open_editor = std::getenv("KAIDAN_DEV_OPEN_EDITOR") != nullptr;
            if (s_dev_open_editor && !s_dev_editor_opened && ImGui::GetTime() > 0.5) {
                s_dev_editor_opened = true;
                if (!editor_window::IsVisible()) editor_window::Toggle();
            }
        }
        editor_window::Render();   // draw the Card Editor's own OS window (if open)

        CrashPhase("crop_window");
        crop_window::Render();     // ...and the Artwork crop window it can spawn

        // Give the main window its GL context and swap interval back — ONCE,
        // after every auxiliary window has drawn, rather than each of them
        // bouncing through main on its way out. See ui/aux_window.hpp: the
        // context switch is the entire cost of an auxiliary window (2.27ms of
        // Artwork's 2.39ms frame), so removing one of the four is worth more
        // than anything that could be done to what those windows draw.
        //
        // A no-op when neither window is open. A THIRD auxiliary window's
        // Render() goes ABOVE this line.
        auxwin::EndAuxFrames();

        // Advance background music (track-end → next random song)
        CrashPhase("music");
        music::Update();

        // A WindBot opponent's link: handshake in the lobby, answers in the duel.
        // A no-op unless a bot was added to a room.
        CrashPhase("bot_bridge");
        net::bot::Pump();

        CrashPhase("repo_sync_poll");

        // Friend-repo sync (see StartSyncAll() call at startup) runs on a
        // background thread; once it finishes, reload the card database if it
        // actually changed anything, so new/updated cards appear without a
        // restart. Cheap to poll — TakeResult() only returns true once, right
        // after a sync completes.
        //
        // NOTE this poll sits OUTSIDE the minimized/visible split above, so it
        // can fire on an iteration where no frame was drawn — which is exactly
        // how a reload used to land, unobserved, in the middle of a long
        // minimize. card_db::Load() invalidates every `const Card*` in the
        // program (it clears and shrink_to_fit()s the store), so anything
        // holding one across frames must watch card_db::Generation(); the deck
        // editor's search results do, at the top of its Render(). The log line
        // below is the marker that says a reload happened here — if a crash ever
        // follows it, a stale card pointer somewhere is the first suspect.
        // The shared file list (file_scan) is only for loading; let it go a
        // few seconds after the last load that used it.
        file_scan::Trim();
        {
            std::vector<net::repo_sync::SyncStats> results;
            if (net::repo_sync::TakeResult(results)) {
                ui::whats_new::OnSync(results);        // what the corner of the menu tells of
                bool any_updated = false;
                for (auto& r : results) if (r.ok && r.updated > 0) any_updated = true;
                if (any_updated)
                    engine::DebugLog("[sync] repo update -> reloading card database "
                                     "(invalidates every card pointer)\n");
                // Not here, and never in the middle of a duel: the reload stalls
                // the frame and invalidates card pointers. It is queued, announced
                // on screen, and run from RenderCurrentScreen once it is safe.
                // A load already building was started BEFORE these files landed:
                // queue another for after it, rather than writing 1 over its 2 and
                // having the old store applied as if it held the new cards.
                if (any_updated) {
                    file_scan::Invalidate();   // new files landed: the next load walks again
                    if (g_db_reload_pending == 2) g_db_reload_again = true;
                    else                          g_db_reload_pending = 1;
                }
            }
        }
    }

    // ── Cleanup ──────────────────────────────────────────────────────────────
    // Before anything else: a preference changed in the last 250ms is still
    // sitting in memory, and the write is now deferred rather than synchronous.
    if (benchmark && !samples.empty()) {
        if (FILE* out = std::fopen("frame-times.csv", "w")) {
            const double ms = 1000.0 / SDL_GetPerformanceFrequency();
            std::fprintf(out, "elapsed_ms,gap_ms,cpu_ms,swap_ms,spin_ms,ui_draws,ui_binds,ui_triangles,ui_culled,cutin,refresh_wait_ms,skipped_clear,gpu_ms,ui_reused_bytes\n");
            Uint64 last = samples.front().after;
            for (const auto& frame : samples) {
                std::fprintf(out, "%.3f,%.3f,%.3f,%.3f,%.3f,%u,%u,%u,%u,%d,%.3f,%d,",
                    (frame.after - samples.front().after) * ms, (frame.after - last) * ms,
                    (frame.before - frame.start) * ms, (frame.after - frame.before) * ms, frame.spinUs / 1000.0,
                    frame.ui.draws, frame.ui.binds, frame.ui.triangles, frame.ui.culled,
                    frame.cutin, frame.refreshWait * ms, int(frame.skippedClear));
                if (frame.gpuMs >= 0) std::fprintf(out, "%.4f", frame.gpuMs);
                std::fprintf(out, ",%u\n", frame.ui.reusedBytes);
                last = frame.after;
            }
            std::fclose(out);
        }
    }
    prefs::Flush();
    card_db::WaitAsync();        // a card reload still building must not outlive main
    crop_window::Shutdown();     // destroy the Artwork window/context first (if any)
    editor_window::Shutdown();   // ...then the editor window/context
    menu_bg::Shutdown();         // its GL objects, while the context is still current
    cutin_fx::Shutdown();        // likewise
    signature_fx::Shutdown();
    textures::Shutdown();
    // Joins the connection-probe thread. A detached socket thread outliving main
    // is how a clean exit turns into a hang or a crash on Winsock teardown; a
    // no-op if the Multiplayer screen was never opened.
    net::ping::Stop();
    // The audio start-up worker loads the sound effects as its last step. Quit
    // while the device is still opening (seconds on a machine with no output)
    // and it used to load them AFTER sfx::Shutdown had run — never freed, and
    // written while the mixer was being closed under them. Let it land first.
    music::WaitForInit();
    sfx::Shutdown();
    music::Shutdown();
    replay::FinishRecording();   // quitting mid-duel: close LastDuel/LastTestHand cleanly
    if (gfx::Native()) gpu::ShutdownUI();
    else ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    // Free the GPU timer query ring (see g_gpu_* near the top of this file)
    // while the context that owns them is still current — must run before
    // SDL_GL_DeleteContext below, not after.
    if (g_gpu_supported) {
        if (g_gpu_native) gpu::TimerShutdown();
        else g_gpu_delete_queries(kGpuQuerySlots, g_gpu_query_ids);
    }
    gfx::DeleteContext(gl_ctx_);
    SDL_DestroyWindow(window_);
    SDL_Quit();
}

// ─────────────────────────────────────────────────────────────────────────────
// Map a screen to its music group. Main Menu, Multiplayer, and LAN all share
// the Menu group so music doesn't restart when moving between them.
static music::Group GroupForScreen(Screen s) {
    switch (s) {
        case Screen::MainMenu:
        case Screen::Multiplayer:
        case Screen::LAN:
            return music::Group::Menu;
        case Screen::DeckEditor:
            return music::Group::DeckEdit;
        case Screen::Duel:
            // The Duel screen serves both the deck-editor Test Hand and (future)
            // regular dueling. active_test is set by the test-start paths, so it
            // picks the Test Duel playlist; a real duel leaves it false → Dueling.
            // Test duels use the SAME playlist as real duels — there is no
            // separate Test Duel group any more.
            return music::Group::Duel;
        default:
            return music::Group::Menu;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// ─────────────────────────────────────────────────────────────────────────────
// F11 — borderless fullscreen toggle.
//
// Deliberately NOT SDL_WINDOW_FULLSCREEN_DESKTOP. A true fullscreen window makes
// Windows bypass DWM composition, and with the Card Editor (F4) open as a SECOND
// window the compositor cannot reconcile the two — the screen flickers badly. A
// bordered-off window sized to the display looks exactly the same, keeps normal
// composition, alt-tabs cleanly, and lets the editor float above it as usual.
// ─────────────────────────────────────────────────────────────────────────────
void App::ToggleFullscreen() {
    if (!window_) return;

    if (!fullscreen_) {
        // Remember exactly what to come back to.
        SDL_RestoreWindow(window_);                    // never measure a maximized rect
        SDL_GetWindowPosition(window_, &saved_x_, &saved_y_);
        SDL_GetWindowSize(window_, &saved_w_, &saved_h_);

        int di = SDL_GetWindowDisplayIndex(window_);
        SDL_Rect b{};
        // FULL display bounds, not the "usable" area: usable excludes the taskbar,
        // which is precisely what fullscreen should cover.
        if (SDL_GetDisplayBounds(di < 0 ? 0 : di, &b) != 0 || b.w <= 0 || b.h <= 0) {
            engine::DebugLog("[app] fullscreen: no display bounds: %s\n", SDL_GetError());
            return;
        }
        SDL_SetWindowBordered(window_, SDL_FALSE);     // drop the title bar
        SDL_SetWindowPosition(window_, b.x, b.y);
        // ONE PIXEL TALLER THAN THE DISPLAY — deliberately.
        //
        // A borderless window whose rect EXACTLY matches the display trips Windows'
        // "Fullscreen Optimizations": it treats the window as true fullscreen and
        // stops compositing it normally. Any Z-order event against it then re-runs
        // that decision — which is why SHOWING the Card Editor (F4 does
        // SDL_ShowWindow -> SetWindowPos(HWND_TOPMOST)) while already fullscreen
        // flickered, while an editor that was ALREADY open before F11 never did:
        // its Z-order had settled and nothing re-triggered the check.
        //
        // Being 1px off the exact size fails that check, so the window stays a
        // normal composited window. The extra pixel hangs off the bottom edge of
        // the screen, so nothing visible is lost.
        SDL_SetWindowSize(window_, b.w, b.h + 1);
        fullscreen_ = true;
    } else {
        SDL_SetWindowBordered(window_, SDL_TRUE);
        // Clamp on the way back: the saved size may not fit the CURRENT display if
        // the window was moved to a smaller monitor while fullscreen.
        int di = SDL_GetWindowDisplayIndex(window_);
        SDL_Rect usable{};
        int rw = saved_w_, rh = saved_h_;
        if (SDL_GetDisplayUsableBounds(di < 0 ? 0 : di, &usable) == 0 &&
            usable.w > 0 && usable.h > 0) {
            const int margin = 40;
            rw = std::max(640, std::min(rw, usable.w - margin));
            rh = std::max(480, std::min(rh, usable.h - margin));
        }
        SDL_SetWindowSize(window_, rw, rh);
        SDL_SetWindowPosition(window_, saved_x_, saved_y_);
        fullscreen_ = false;
    }
}

namespace {
const char* ScreenName(Screen s) {
    switch (s) {
        case Screen::MainMenu:    return "MainMenu";
        case Screen::Multiplayer: return "Multiplayer";
        case Screen::LAN:         return "LAN";
        case Screen::DeckEditor:  return "DeckEditor";
        case Screen::Duel:        return "Duel";
        default:                  return "?";
    }
}

// ── Where private bytes grow AFTER Init ──────────────────────────────────────
//
// The startup lap() marks already split the first ~180MB by phase: window 59MB,
// GL context 22MB, fonts 36MB, card_db 28-45MB, strings 5-14MB, music 11MB. Two
// of the three things worth suspecting are therefore already measured — the card
// database is ~35MB, not hundreds.
//
// What no instrument can currently see is the rest. Private climbs from ~215MB
// after init to ~408MB sitting in a duel, and only about 100MB of that climb is
// textures. The other ~90MB has never been attributed.
//
// This is lap(), pointed at run time. It deliberately does NOT try to enumerate
// allocators — it answers the cheaper and far more decisive question of WHEN the
// memory appears. A step that shows up entering a duel and does not come back on
// leaving it names its own owner; a step that never comes back names a leak.
// Both are things a total cannot tell you.
void MemMark(const char* what) {
    static size_t s_last = 0;
    size_t mem = 0;
    if (!ProcessMemory(nullptr, &mem)) return;
    int a_n = 0, cu_n = 0, ui_n = 0;
    size_t a_b = 0, cu_b = 0, ui_b = 0;
    textures::ArtCacheStats(&a_n, &a_b, &cu_n, &cu_b);
    textures::UiCacheStats(&ui_n, &ui_b);
    const double kMB = 1024.0 * 1024.0;
    const double known = (double)(a_b + cu_b + ui_b +
                                  textures::PendingDecodeBytes()) / kMB;
    engine::DebugLog("[mem] %-24s private %6.0fMB %+8.1fMB | tex %.0f "
                     "inflight %.1f | unaccounted %.0fMB\n",
                     what, (double)mem / kMB,
                     s_last ? ((double)mem - (double)s_last) / kMB : 0.0,
                     (double)(a_b + cu_b + ui_b) / kMB,
                     (double)textures::PendingDecodeBytes() / kMB,
                     (double)mem / kMB - known);
    s_last = mem;
}
} // namespace

void App::GoTo(Screen s) {
    // Bracketed, not sampled once. A screen's OnExit frees and the next screen's
    // OnEnter allocates; lumping them together is exactly what would hide a
    // screen that gives back less than it took.
    MemMark(ScreenName(current_));
    ScreenFor(current_)->OnExit();
    MemMark("  after OnExit");
    current_ = s;
    ScreenFor(current_)->OnEnter();
    MemMark(ScreenName(s));

    // Switch playlists. SetGroup is a no-op if the group is unchanged, so
    // moving Main Menu ↔ Multiplayer ↔ LAN keeps the same track playing.
    music::SetGroup(GroupForScreen(s));
}

// Every menu navigation goes through here. The GoTo runs inside the curtain's
// action, which UpdateTransition calls BETWEEN frames — so the outgoing screen
// is already covered when OnExit fires and the incoming one is still covered
// through OnEnter and its first frames. That is the whole reason the LAN and
// Multiplayer pages no longer need private entry curtains of their own.
void App::GoToFaded(Screen s) {
    App* self = this;
    RequestTransition([self, s] { self->GoTo(s); }, TransSpeed::Quick);
}

void App::RequestTransition(std::function<void()> action, TransSpeed speed,
                            bool in_place) {
    if (!action) return;
    // A second request while one is pending is dropped. This is not defensive
    // padding — the deck editor's TEST HAND button and the LAN lobby's START
    // both stay clickable on the frame the curtain goes up (the outgoing screen
    // keeps rendering underneath, it is only hidden), so a fast double-click
    // genuinely produces two requests. Taking the second would run StartDuel
    // twice.
    if (g_trans_phase != TransPhase::Idle) return;

    g_trans_quick    = (speed == TransSpeed::Quick);
    g_trans_in_place = in_place;
    g_trans_action   = std::move(action);
    g_trans_phase    = TransPhase::Closing;
    g_trans_close_ms = SDL_GetTicks();
    // Alpha stays where it is (0) and is eased up by UpdateTransition from the
    // next frame on. Deliberately NOT nudged off zero here: the curtain should
    // begin from exactly the frame the player clicked on, not one step into the
    // fade, or the very first thing they see is a jump.
}

bool App::TransitionActive() const {
    return g_trans_phase != TransPhase::Idle;
}

float App::CurtainAlpha() const {
    return g_curtain_a;
}

// Called once per presented frame, immediately BEFORE BeginFrame().
//
// Before, specifically, so that when the action runs it runs outside any ImGui
// frame at all. GoTo → OnExit/OnEnter is thereby freed from the constraint every
// other GoTo call site labours under (they all fire from inside a screen's
// Render, mid-frame, so the outgoing screen carries on drawing after the switch).
// Here the switch is clean: the frame that follows is the new screen's, whole.
//
// Deliberately NOT called on skipped frames — a minimized window presents
// nothing, so there is nothing to cover and no reason to burn the hold against
// a window the player cannot see. The transition simply resumes on restore.
void App::UpdateTransition() {
    // Silence every sound effect for as long as the curtain is anywhere but down.
    //
    // Asserted by LEVEL, once per presented frame, before the phase machine runs
    // — the same discipline as engine::SetChainHold, and for the same reason: an
    // edge-driven version could be stranded by an aborted transition or a frame
    // that never arrived, and a permanently muted game is a far worse failure
    // than half a second of extra quiet.
    //
    // This is what stops the duel's opening from happening in the dark. The
    // "match begins" cue, the deck shuffle, the new-turn and phase cues all fire
    // from inside engine::StartDuel and its first Process(), which run on the
    // Raised frame — behind full black, by design, because that is the point of
    // the curtain. Before this they were simply spent into a screen the player
    // could not see, and the duel appeared already underway and already audible.
    //
    // Closing is deliberately NOT muted. During those 200 ms the OUTGOING screen
    // is still on view, dimming; the player is looking at the interface they just
    // used, and a click or hover cue there belongs to that screen, not to the one
    // being loaded. Silence starts at Raised — the first fully black frame — and
    // runs to Idle, which is the exact span nothing is visible enough to be worth
    // hearing. (The frame a transition is REQUESTED is Idle at this point anyway,
    // so the cue that triggered it is never at risk either way.)
    sfx::SetSuspended(g_trans_phase == TransPhase::Raised  ||
                      g_trans_phase == TransPhase::Working ||
                      g_trans_phase == TransPhase::Fading);

    switch (g_trans_phase) {
    case TransPhase::Idle:
        return;

    case TransPhase::Closing: {
        // Easing the curtain UP over the outgoing screen, which is still
        // rendering underneath and still fully interactive-looking. Nothing has
        // been torn down yet; the player is watching the interface they were
        // just using dim out, which is the half of the transition that did not
        // exist before.
        //
        // Same SDL_GetTicks reasoning as the tail phases below: BeginFrame
        // clamps a long frame's dt to a nominal 1/60, so a dt-driven timer here
        // would stretch the close-out across however many frames it took rather
        // than across 200 ms of wall clock.
        const uint32_t elapsed = SDL_GetTicks() - g_trans_close_ms;

        if (elapsed >= TransCloseMs()) {
            // Hand over to Raised — but set alpha to a hard 1.0 FIRST and
            // return without running anything. This frame is drawn and
            // presented at full black, and only the NEXT call runs the action.
            // That ordering is the invariant the whole curtain exists to hold:
            // the expensive work must be paid for behind a black frame that has
            // already reached the glass, not behind one that is about to.
            g_curtain_a   = 1.0f;
            g_trans_phase = TransPhase::Raised;
            return;
        }

        g_curtain_a = TransEase((float)elapsed / (float)TransCloseMs());
        return;
    }

    case TransPhase::Raised: {
        // The previous frame was presented fully black. Pay the cost now.
        std::function<void()> act;
        act.swap(g_trans_action);          // swap out first: if the action
                                           // requests another transition, it
                                           // must not stomp what we're running
        const Screen before = current_;
        if (act) act();

        if (current_ == before && !g_trans_in_place) {
            // The action declined to change screens. engine::StartDuel returning
            // false is the real case for this — the LAN host paths check it and
            // set duel_start_failed_ instead of calling GoTo. Drop the curtain
            // this instant rather than fading it, so the player reads "that
            // didn't work" rather than watching a mysterious black blink.
            //
            // NOT for an action that meant to stay put. `in_place` is how the
            // caller says so, and without it starting or stopping hosting — which
            // swaps the LAN screen between two completely different faces — faded
            // out and then cut back in.
            g_trans_phase = TransPhase::Idle;
            g_curtain_a   = 0.0f;
            sfx::SetSuspended(false);   // nothing is covering the screen anymore
            return;
        }

        g_trans_work_done_ms = SDL_GetTicks();
        g_trans_phase        = TransPhase::Working;
        g_curtain_a          = 1.0f;
        return;
    }

    case TransPhase::Working:
    case TransPhase::Fading: {
        // Elapsed is measured with SDL_GetTicks and NOT with io.DeltaTime. It has
        // to be: BeginFrame clamps any frame longer than 100 ms down to a nominal
        // 1/60, so a dt-driven timer would have counted the whole StartDuel stall
        // as a single frame — and the very reason this curtain exists is that
        // StartDuel stalls.
        const uint32_t elapsed = SDL_GetTicks() - g_trans_work_done_ms;

        if (elapsed >= TransHoldMs()) {
            g_trans_phase = TransPhase::Idle;
            g_curtain_a   = 0.0f;
            // Lifted here rather than left to next frame's level assert, so the
            // very first uncovered frame is already audible. That frame is the
            // one the duel screen starts its opening deal on, and its draw cue
            // has to land with the card, not one frame behind it.
            sfx::SetSuspended(false);
            return;
        }

        const uint32_t opaque_ms = TransHoldMs() - TransFadeMs();
        if (elapsed < opaque_ms) {
            g_trans_phase = TransPhase::Working;
            g_curtain_a   = 1.0f;
            return;
        }

        g_trans_phase = TransPhase::Fading;
        // Through the SAME easing function as the close-out, just read
        // backwards. Sharing the curve is not tidiness for its own sake: the
        // two halves of a transition are seen seconds apart but are remembered
        // as one motion, and an ease-out that does not match its ease-in reads
        // as the fade "landing" differently from how it left, even when both
        // are individually smooth. One function, one feel, both directions.
        const float f = (float)(elapsed - opaque_ms) / (float)TransFadeMs();  // 0 → 1
        g_curtain_a = 1.0f - TransEase(f);
        return;
    }
    }
}

// Drawn at the very end of RenderCurrentScreen, after settings::Render() and
// card_editor::Render(), on the FOREGROUND draw list.
//
// Both of those details matter. The foreground list is the only one that sits
// above the duel's own full-screen "##duel_bg" window; and the settings tab
// draws on the foreground list itself (settings_overlay.cpp), so being last in
// submission order is what puts the curtain over it rather than under it.
void App::DrawCurtain() {
    if (g_curtain_a <= 0.0f) return;
    ImGuiIO& io = ImGui::GetIO();
    // The WHOLE window, expressed in stage coordinates — not just the stage.
    // The letterbox bars are cleared to #08080C, which is the same colour this
    // curtain is, so at full opacity the two are indistinguishable. Mid-fade
    // they are not: the stage would be a 50% blend while the bars sat at solid
    // black, drawing a bright seam along the stage border for the length of
    // every transition. Covering the bars as well keeps the fade uniform across
    // the entire window.
    const ImVec2 tl(-g_stage_x, -g_stage_y);
    const ImVec2 br(tl.x + (g_win_w > 0.0f ? g_win_w : io.DisplaySize.x),
                    tl.y + (g_win_h > 0.0f ? g_win_h : io.DisplaySize.y));
    ImGui::GetForegroundDrawList()->AddRectFilled(
        tl, br, theme::U32(theme::HEX_BLACK, g_curtain_a));
}

void App::RequestQuit() {
    running_ = false;
}

// ─────────────────────────────────────────────────────────────────────────────
void DevMouseInject();   // defined with the other dev-shot hooks, below
void App::BeginFrame() {
    if (gfx::Native()) gpu::NewFrame();
    else ImGui_ImplOpenGL3_NewFrame();
    // ── Smooth wheel ─────────────────────────────────────────────────────────
    // Release a share of the held-back wheel travel this frame: an exponential
    // approach, so a notch starts moving at once and eases out over ~120ms, the
    // same at any frame rate. Every reader of io.MouseWheel in the game scales
    // by it, so fractional steps are fine everywhere.
    //
    // ImGui's input queue normally "trickles": a mouse move queued behind a
    // wheel event waits for the next frame, and a wheel behind a move waits
    // too. With a wheel event added EVERY frame while the travel glides out,
    // each frame got through only half of what arrived, so the queue of mouse
    // moves grew without end — the cursor-anchored hover box then replayed
    // stale positions and leapt about while the wheel was spun over a card.
    // While the glide is running, the whole queue is taken each frame instead.
    SettleWheelReverse();
    const bool wheel_gliding = g_wheel_pending_x != 0.0f || g_wheel_pending_y != 0.0f;
    ImGui::GetIO().ConfigInputTrickleEventQueue = !wheel_gliding;
    if (wheel_gliding) {
        float wdt = ImGui::GetIO().DeltaTime;
        if (wdt <= 0.0f || wdt > 0.1f) wdt = 1.0f / 60.0f;
        float share = 1.0f - std::exp(-wdt * 20.0f);
        // Never less than 0.03 of a notch a frame (or what is left). ImGui
        // rounds a window's scroll to whole pixels every frame, so a slice
        // worth under half a pixel was thrown away outright. At a high frame
        // rate the share is small, the tail of every notch went that way, and
        // on a short scroll step a gentle notch could vanish entirely: the
        // list just sat there, which read as the wheel sticking.
        auto slice = [share](float pend) {
            const float want = pend * share;
            const float floor_amt = std::min(std::fabs(pend), 0.03f);
            return std::fabs(want) >= floor_amt ? want : std::copysign(floor_amt, pend);
        };
        float ox = slice(g_wheel_pending_x), oy = slice(g_wheel_pending_y);
        g_wheel_pending_x -= ox;
        g_wheel_pending_y -= oy;
        ImGui::GetIO().AddMouseWheelEvent(ox, oy);
    }
    // The wheel belongs to whatever is under the pointer, every frame. ImGui marks
    // it as owned by the window being scrolled until the wheel is still for a
    // frame, and a fast roll glides without one. It also lets go of that window
    // when the mouse moves 6 px, and over a block nested in the page (a fold in
    // Settings) the roll was then refused until the hand paused. An item that has
    // taken the wheel for itself keeps it.
    if (wheel_gliding)
        for (ImGuiKey k : { ImGuiKey_MouseWheelX, ImGuiKey_MouseWheelY })
            if (const ImGuiID own = ImGui::GetKeyOwner(k); own != ImGuiKeyOwner_NoOwner && ImGui::FindWindowByID(own))
                ImGui::SetKeyOwner(k, ImGuiKeyOwner_NoOwner);
    ImGui_ImplSDL2_NewFrame();
    { int pw, ph; if (gfx::DevPicture(&pw, &ph)) ImGui::GetIO().DisplaySize = ImVec2((float)pw, (float)ph); }
    DevMouseInject();   // dev shots only: a scripted mouse, after the backend's own

    // Clamp the frame delta before anything consumes it.
    //
    // ImGui_ImplSDL2_NewFrame sets io.DeltaTime to the real wall-clock gap since
    // the previous NewFrame, and every animation in the game reads it: particles,
    // cut-ins, fades, the phase slide, the effect-highlight timers. Any pause in
    // the loop therefore arrives as one enormous dt and makes all of them jump a
    // long way in a single frame — a card that should drift across the field
    // teleports, a 2.5 s highlight window expires instantly.
    //
    // The loop below now deliberately stops drawing while the window is minimized,
    // so a pause of minutes is a NORMAL occurrence rather than a pathology, but
    // this bites without that too: a driver hitch, a big synchronous asset load, or
    // simply dragging the window (Windows blocks inside the event pump) all produce
    // the same spike. A frame that took longer than kMaxDelta to arrive is treated
    // as one nominal frame, which is exactly right — nothing was presented in the
    // interval, so nothing should have advanced through it.
    {
        ImGuiIO& iod = ImGui::GetIO();
        const float kMaxDelta = 0.10f;              // 100 ms == 10 fps
        if (iod.DeltaTime > kMaxDelta || iod.DeltaTime <= 0.0f)
            iod.DeltaTime = 1.0f / 60.0f;
    }

    // ── Letterbox: fit a 16:9 stage inside the window ────────────────────────
    // Done HERE — after the backend has filled in the real window size, before
    // ImGui::NewFrame consumes it — so that every subsequent io.DisplaySize read,
    // in this file and in every screen, already means "the stage".
    {
        ImGuiIO& iod = ImGui::GetIO();
        g_win_w = iod.DisplaySize.x;
        g_win_h = iod.DisplaySize.y;
        // A zero DisplaySize should now be unreachable — the loop re-checks the
        // live SDL_WINDOW_MINIMIZED flag and skips the frame while it is set —
        // but if it ever happens again, substituting a sane size is far better
        // than laying the whole UI out at 0x0. This is the frame after a restore;
        // it is presented for a few milliseconds and then corrected, so a
        // momentarily wrong size costs nothing and a zero one has cost a crash.
        if (g_win_w <= 0.0f || g_win_h <= 0.0f) {
            int fw = 0, fh = 0;
            SDL_GetWindowSize(window_, &fw, &fh);
            if (fw <= 0 || fh <= 0) { fw = 1280; fh = 720; }
            // Latched: if a zero DisplaySize ever persisted across frames this
            // would otherwise write — and fflush — one line per frame, at 60fps,
            // into the same log the crash is being read out of.
            static bool reported = false;
            if (!reported) {
                reported = true;
                engine::DebugLog("[win] DisplaySize was 0x0 — substituting %dx%d "
                                 "(reported once)\n", fw, fh);
            }
            g_win_w = (float)fw;
            g_win_h = (float)fh;
            iod.DisplaySize = ImVec2(g_win_w, g_win_h);
        }
        if (g_win_w > 0.0f && g_win_h > 0.0f) {
            // ── Only the DUEL is letterboxed ──────────────────────────────────
            // The stage exists for the board: the mat, the hand arcs, the zones
            // and the LP bars are all positioned as fractions of DisplaySize
            // against art drawn for one shape, so a 21:9 window made the field
            // genuinely wider rather than bigger. None of that is true of the
            // menus. They are LAID OUT — panels with derived widths, columns
            // that divide up whatever they are given — so letterboxing them buys
            // nothing and costs two black pillars on every wide screen, which is
            // what Aimer is looking at: "the entire screen is not being used for
            // any of our ui. not for lan, main menu, deck edit, multiplayer."
            //
            // So the stage is per-screen. The duel keeps its fixed shape; every
            // other screen gets the whole window and the extra width goes into
            // the layout — the deck editor's grid, the LAN browser's table.
            //
            // Switching between the two changes DisplaySize between frames,
            // which is exactly what a window resize already does, and every
            // screen re-reads it each frame. The transition curtain covers the
            // one frame it happens on either way.
            const bool fixed_aspect = (current_ == Screen::Duel);
            if (!fixed_aspect) {
                g_stage_w = g_win_w;
                g_stage_h = g_win_h;
            } else if (g_win_w / g_win_h > kStageAspect) {
                // Window is WIDER than the stage → bars left and right.
                g_stage_h = g_win_h;
                g_stage_w = g_stage_h * kStageAspect;
            } else {
                // Window is TALLER → bars top and bottom.
                g_stage_w = g_win_w;
                g_stage_h = g_stage_w / kStageAspect;
            }
            // Floor to whole pixels. A half-pixel offset would put every rect in
            // the game on a fractional boundary and soften every 1px rim line.
            g_stage_w = std::floor(g_stage_w);
            g_stage_h = std::floor(g_stage_h);
            g_stage_x = std::floor((g_win_w - g_stage_w) * 0.5f);
            g_stage_y = std::floor((g_win_h - g_stage_h) * 0.5f);
            iod.DisplaySize = ImVec2(g_stage_w, g_stage_h);

            // The mouse arrives in WINDOW coordinates and everything it will be
            // tested against is now in STAGE coordinates, so every queued mouse
            // position is rewritten in place, here, between the backend filling
            // the queue and NewFrame draining it.
            //
            // In place, and not by appending a corrected event after the
            // backend's. That was the first version and it is subtly wrong:
            // ImGui trickles its input queue by default, and on any frame that
            // also carries a button, key or wheel event it stops draining at
            // that event and leaves the rest for next frame. The appended
            // correction is exactly what gets left behind — so on the one frame
            // that matters most, the frame of a click, io.MousePos would still
            // hold raw window coordinates and the click would miss by the width
            // of a bar. Rewriting every event means there is no uncorrected
            // value in the queue for trickling to settle on, whatever order it
            // consumes them in.
            //
            // Correcting the queue also beats patching io.MousePos after
            // NewFrame: hover and capture are decided inside NewFrame, right
            // after the drain, so anything done afterwards is a frame too late.
            //
            // -FLT_MAX is the backend's "pointer is not over this window"
            // sentinel and must pass through untouched — offsetting it would
            // turn "nowhere" into a real coordinate.
            if (ImGuiContext* gctx = ImGui::GetCurrentContext()) {
                for (ImGuiInputEvent& ev : gctx->InputEventsQueue) {
                    if (ev.Type != ImGuiInputEventType_MousePos) continue;
                    if (ev.MousePos.PosX == -FLT_MAX || ev.MousePos.PosY == -FLT_MAX)
                        continue;
                    ev.MousePos.PosX -= g_stage_x;
                    ev.MousePos.PosY -= g_stage_y;
                }
            }
        }
    }

    // ── Escape bookkeeping, BEFORE NewFrame ──────────────────────────────────
    // Whether a popup is open has to be read here: ImGui's own keyboard nav
    // closes a combo on Escape INSIDE NewFrame, so by the time the router runs
    // the popup is gone and the press would fall through to the screen — one
    // key closing a dropdown and leaving the screen behind it. Read before the
    // frame, it still says "there was a popup", and the router stops there.
    g_popup_open_at_start = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId |
                                                   ImGuiPopupFlags_AnyPopupLevel);
    ui::skin::ResetEscapeClaim();

    // KAIDAN_DEV_STEP: while a dev capture runs, every frame is exactly 1/60 s
    // however long saving it takes, so the frames play back at true speed.
    if (g_dev_step60) ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    textures::BeginFrame();   // reset per-frame texture upload budget
    // Persist any preference the UI changed, coalesced to at most one file write
    // every 250ms. A no-op (one bool test) on the overwhelming majority of
    // frames; see prefs::Tick.
    prefs::Tick();

    // Proportional scaling: update the live UI scale from the window size. All
    // LAYOUT uses theme::S() which reads this. Font *rendering* for WIDGETS is
    // scaled below via FontGlobalScale (fonts are rasterized at the 2x reference).
    //
    // Manual draw-list text is sized with theme::S(), NOT SB(). The explicit-size
    // ImDrawList::AddText(font, size, ...) overload draws at exactly `size` pixels
    // and never consults FontGlobalScale, so SB()'s fixed 2x leaves such text
    // frozen at one size while everything around it scales. See the long note on
    // SB() in theme.hpp — this comment used to say the opposite, and that is what
    // froze the main-menu strings and then the shared chrome-bar titles.
    ImGuiIO& io = ImGui::GetIO();
    theme::SetUIScaleFromWindow(io.DisplaySize.x, io.DisplaySize.y);

    // User "Interface Scale" preference, applied on TOP of the automatic curve
    // rather than replacing it. SetUIScaleFromWindow is a straight ratio against
    // a 1440p reference, which is right in shape but leaves a 1080p laptop at
    // ~0.7 of the scale a 1440p desktop gets — every control 70% of its designed
    // size, and the smallest sub-scaled labels down around 7-9px. The multiplier
    // lets that be corrected without changing the curve for anyone happy with it,
    // because the default is exactly 1.0.
    //
    // Applied HERE, in the one place per frame the scale is refreshed, instead of
    // inside SetUIScaleFromWindow: theme.cpp has no dependency on settings and
    // giving it one to read a preference would invert the layering for no gain.
    {
        // theme::WithUserScale owns the multiplier AND the widened re-clamp, so
        // the startup [video] diagnostic can report the same number this assigns
        // without restating the formula. See the note on it in theme.hpp.
        theme::g_ui_scale = theme::WithUserScale(theme::g_ui_scale,
                                                 settings::UiScaleFactor());
    }

    io.FontGlobalScale = theme::g_ui_scale / theme::UI_SCALE;
}

namespace { void DevShotCapture(SDL_Window* win); }
void App::EndFrame() {
    kaidan::ui::skin::DrawScrollbars();   // repaint ImGui's scrollbars in the game's style
#ifdef KAIDAN_NATIVE_REPLAY
    // Exercise the same blend transitions as the duel's zone effects.
    if (std::getenv("KAIDAN_DEV_SHOT") && std::getenv("KAIDAN_DEV_NATIVE_REPLAY")) {
        auto* probe = ImGui::GetForegroundDrawList();
        probe->AddRectFilled(ImVec2(8, 64), ImVec2(48, 104), IM_COL32(25, 40, 65, 255));
        zonefx::Additive(probe, true);
        probe->AddRectFilled(ImVec2(12, 68), ImVec2(44, 100), IM_COL32(31, 93, 130, 127));
        zonefx::Additive(probe, false);
        probe->AddRectFilled(ImVec2(20, 76), ImVec2(36, 92), IM_COL32(30, 20, 10, 127));
    }
#endif
    ImGui::Render();

    // The whole WINDOW, not the stage. io.DisplaySize is the stage now, so using
    // it here would clear only the middle and leave the bars holding whatever the
    // driver last left in the buffer — which on a resize is the previous frame,
    // smeared.
    // Drawable size, not window size: SDL_WINDOW_ALLOW_HIGHDPI is set, so on a
    // scaled display the framebuffer is larger than the logical window and a
    // viewport in logical units would cover only part of it.
    int vw = 0, vh = 0;
    gfx::GetDrawableSize(window_, &vw, &vh);
    if (vw <= 0 || vh <= 0) {
        vw = (int)(g_win_w > 0.0f ? g_win_w : ImGui::GetIO().DisplaySize.x);
        vh = (int)(g_win_h > 0.0f ? g_win_h : ImGui::GetIO().DisplaySize.y);
    }
    gfx::glViewport(0, 0, vw, vh);

    // Clear to the Kaidan background colour (#08080C). This is also what the
    // letterbox bars are: near-black, the same colour the game's own backdrop
    // falls back to, so they read as part of the frame rather than as a fault.
    gfx::glClearColor(0.031f, 0.031f, 0.047f, 1.0f);

    // Place the stage in the middle of the window.
    //
    // The backend builds its orthographic projection from DisplayPos..DisplayPos+
    // DisplaySize and sets the GL viewport from DisplaySize alone. Handing it the
    // full window size with a NEGATIVE origin therefore does both jobs at once:
    // the viewport covers the whole window, and content drawn at stage coordinate
    // 0 lands at window pixel g_stage_x. Scissor rectangles come out right for
    // free — the backend subtracts this same DisplayPos from every clip rect.
    ImDrawData* dd = ImGui::GetDrawData();
    if (dd && g_stage_w > 0.0f) {
        dd->DisplayPos  = ImVec2(-g_stage_x, -g_stage_y);
        dd->DisplaySize = ImVec2(g_win_w, g_win_h);
    }

    g_clear_skipped = menu_bg::ReplacesClear(dd, vw, vh);
    g_uiWork = {};
    if (gfx::Native()) {
        static const float kClear[4] = {0.031f, 0.031f, 0.047f, 1.0f};
        gpu::Render(dd, g_clear_skipped ? nullptr : kClear);
    } else {
        if (!g_clear_skipped) gfx::glClear(GL_COLOR_BUFFER_BIT);
        if (dd) ImGui_ImplOpenGL3_RenderDrawData(dd, gfx::TopDownSurface(), &g_uiWork);
    }

    // End this frame's GPU timer query — see the g_gpu_* globals' doc
    // comment near the top of this file. Must close exactly here, right
    // before the present, so the query's span matches the CPU
    // pc_frame0..g_pc_before_swap span below exactly rather than including
    // or excluding a few GL calls one side doesn't.
    if (g_gpu_recording) {
        if (g_gpu_native) gpu::TimerEnd(g_gpu_query_write);
        else g_gpu_end_query(GL_TIME_ELAPSED);
        g_gpu_query_pending[g_gpu_query_write] = true;
        g_gpu_query_write = (g_gpu_query_write + 1) % kGpuQuerySlots;
    }

    // Stamped immediately before the present so Run() can separate the two halves
    // of a frame: everything above this line is WORK, and SwapWindow below is the
    // vsync WAIT. Without the split, `avg=6.9ms` on a 144Hz display says nothing
    // at all — 6.94ms IS one refresh, so the number is the display's, not ours,
    // and it would read identically whether the frame cost 1ms or 6ms of CPU.
    DevShotCapture(window_);
    static const bool checkGraphics = std::getenv("KAIDAN_DEV_SHOT") != nullptr;
    if (checkGraphics) {
        static int reports = 0;
        if (reports < 4) {
            GLenum err = gfx::glGetError();
            if (err) { engine::DebugLog("[graphics] GL error 0x%x\n", err); ++reports; }
        }
    }
    g_pc_before_swap = SDL_GetPerformanceCounter();
    gfx::SwapWindow(window_);
    gfx::ConfirmStartup();
    // See g_pc_after_swap's declaration: this is what turns "the vsync wait
    // costs nothing" from an assumption back into a measurement.
    g_pc_after_swap = SDL_GetPerformanceCounter();
}

// ── Dev screenshot harness ───────────────────────────────────────────────────
// Set KAIDAN_DEV_SHOT="scene|out.png[|arg]" and the game opens straight into
// that scene, saves one PNG of its own back buffer a few seconds later, and
// quits. It exists so UI work can be LOOKED at without anyone driving the mouse.
// Scenes: menu, settings, settings_win, settings_bottom, deck, editor (arg =
// form scroll in points). Does nothing at all when the variable is not set.
} namespace kaidan { bool g_dev_start_handtest = false; bool g_dev_force_hand_shuffle = false; bool g_dev_fx_demo = false; bool g_dev_open_replays = false; bool g_dev_fx_rec = false; }
namespace kaidan {
namespace {
struct DevShot {
    bool        checked = false, on = false, applied = false, done = false;
    std::string scene, path, arg;
    double      t0 = 0.0, delay = 3.5;
    bool        duel_kicked = false, shuf_kicked = false;
    bool        seq_checked = false;
    std::string rp_op;          // replay scene: operation to apply before the shot
    bool        rp_done = false, rec_saved = false;
    int         seq_n = 1, seq_i = 0;
    // editor / settings scenes, arg "jump:A;B;...": tab clicks, one every
    // 1.5 s from 1.5 s in (editor: section titles; settings: category numbers).
    std::vector<std::string> jumps;
    size_t      jump_i = 0;
    double      seq_step = 0.05;
    bool        net_shot_set = false;
} g_dev;
void DevShotInit() {
    if (g_dev.checked) return;
    g_dev.checked = true;
    const char* e = std::getenv("KAIDAN_DEV_SHOT");
    if (!e || !*e) return;
    std::string s = e;
    size_t a = s.find('|');
    if (a == std::string::npos) return;
    size_t b = s.find('|', a + 1);
    g_dev.scene = s.substr(0, a);
    g_dev.path  = s.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
    if (b != std::string::npos) g_dev.arg = s.substr(b + 1);
    g_dev.on = true;
}
void DevShotCapture(SDL_Window* win) {
    if (!g_dev.on || g_dev.done || !g_dev.applied) return;
    // A staged effect (KAIDAN_DEV_FXLIVE) says itself when to start: its "rec" op.
    static const bool wait_rec = std::getenv("KAIDAN_DEV_FXLIVE") != nullptr;
    if (wait_rec && !g_dev_fx_rec) return;
    if (ImGui::GetTime() - g_dev.t0 < g_dev.delay) return;
    // KAIDAN_DEV_SEQ="count,step_seconds": save a short run of frames instead of
    // one, as out_00.bmp, out_01.bmp, ... so motion can be looked at.
    if (!g_dev.seq_checked) {
        g_dev.seq_checked = true;
        if (const char* sq = std::getenv("KAIDAN_DEV_SEQ")) {
            g_dev.seq_n = std::atoi(sq);
            if (const char* c = std::strchr(sq, ',')) g_dev.seq_step = std::atof(c + 1);
            if (g_dev.seq_n < 1) g_dev.seq_n = 1;
            if (g_dev.seq_n > 40 && !std::getenv("KAIDAN_DEV_STEP")) g_dev.seq_n = 40;
            g_dev_step60 = std::getenv("KAIDAN_DEV_STEP") != nullptr;
        }
    }
    if (ImGui::GetTime() - g_dev.t0 < g_dev.delay + g_dev.seq_i * g_dev.seq_step) return;
    std::string out_path = g_dev.path;
    if (g_dev.seq_n > 1) {
        char suf[16]; std::snprintf(suf, sizeof(suf), "_%02d", g_dev.seq_i);
        const size_t dot = out_path.rfind('.');
        out_path.insert(dot == std::string::npos ? out_path.size() : dot, suf);
    }
    if (++g_dev.seq_i >= g_dev.seq_n) g_dev.done = true;
    int w = 0, h = 0;
    gfx::GetDrawableSize(win, &w, &h);
    if (w <= 0 || h <= 0) return;
    std::vector<unsigned char> px((size_t)w * h * 4), row((size_t)w * 4);
    if (gfx::Native()) {
        if (!gpu::Capture(px, w, h)) return;
    } else {
        gfx::glPixelStorei(GL_PACK_ALIGNMENT, 1);
        gfx::glReadBuffer(GL_BACK);
        gfx::glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        if (!gfx::TopDownSurface()) for (int y = 0; y < h / 2; ++y) {
            unsigned char* r0 = &px[(size_t)y * w * 4];
            unsigned char* r1 = &px[(size_t)(h - 1 - y) * w * 4];
            std::memcpy(row.data(), r0, row.size());
            std::memcpy(r0, r1, row.size());
            std::memcpy(r1, row.data(), row.size());
        }
        for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    }
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormatFrom(px.data(), w, h, 32, w * 4,
                                                           SDL_PIXELFORMAT_ABGR8888);
    if (surf) { SDL_SaveBMP(surf, out_path.c_str()); SDL_FreeSurface(surf); }
#ifdef KAIDAN_NATIVE_REPLAY
    if (!gfx::Native() && std::getenv("KAIDAN_DEV_NATIVE_REPLAY"))
        native::Replay(ImGui::GetDrawData(), w, h, px.data());
#endif
    engine::DebugLog("[dev] shot %s -> %s (%dx%d)\n", g_dev.scene.c_str(), g_dev.path.c_str(), w, h);
}
} // namespace

// KAIDAN_DEV_MOUSE="t:x,y:act;...": drive the mouse at time t (seconds from the
// start of a dev shot), x,y as fractions of the window, act one of move | click
// | dbl | down | up | rclick. Fed into ImGui's input queue AFTER the SDL backend
// has run, every frame, so the backend's "real cursor outside the window"
// fallback cannot override it — and the user's own cursor is never moved.
void DevMouseInject() {
    if (!g_dev.on || !g_dev.applied) return;
    {
        struct MouseStep { double t; float x, y; int kind; };   // kind: 0 move 1 down 2 up 3 rdown 4 rup
        static std::vector<MouseStep> s_steps;
        static bool   s_parsed = false;
        static size_t s_i = 0;
        static bool   s_have = false;
        static ImVec2 s_pos;
        if (!s_parsed) {
            s_parsed = true;
            if (const char* m = std::getenv("KAIDAN_DEV_MOUSE")) {
                std::string all = m;
                for (size_t a = 0; a < all.size();) {
                    size_t b = all.find(';', a);
                    if (b == std::string::npos) b = all.size();
                    const std::string one = all.substr(a, b - a);
                    double t = 0; float x = 0, y = 0; char act[16] = "move";
                    if (std::sscanf(one.c_str(), "%lf:%f,%f:%15s", &t, &x, &y, act) >= 3) {
                        const std::string ac = act;
                        s_steps.push_back({ t, x, y, 0 });
                        if (ac == "click" || ac == "dbl") {
                            s_steps.push_back({ t + 0.05, x, y, 1 });
                            s_steps.push_back({ t + 0.10, x, y, 2 });
                        }
                        if (ac == "dbl") {
                            s_steps.push_back({ t + 0.15, x, y, 1 });
                            s_steps.push_back({ t + 0.20, x, y, 2 });
                        }
                        if (ac == "down")   s_steps.push_back({ t + 0.05, x, y, 1 });
                        if (ac == "up")     s_steps.push_back({ t + 0.05, x, y, 2 });
                        if (ac == "rclick") { s_steps.push_back({ t + 0.05, x, y, 3 });
                                              s_steps.push_back({ t + 0.10, x, y, 4 }); }
                        // "wheel" / "wheeldn": one notch, through the same
                        // smoothing a real wheel goes through.
                        if (ac == "wheel")   s_steps.push_back({ t + 0.01, x, y, 5 });
                        if (ac == "wheeldn") s_steps.push_back({ t + 0.01, x, y, 6 });
                        // A key press: kup | kdown | kenter | kesc.
                        for (int k = 0; k < 4; ++k)
                            if (ac == std::array<const char*, 4>{ "kup", "kdown", "kenter", "kesc" }[(size_t)k]) {
                                s_steps.push_back({ t + 0.01, x, y, 10 + k });
                                s_steps.push_back({ t + 0.06, x, y, 20 + k });
                            }
                    }
                    a = b + 1;
                }
            }
        }
        ImGuiIO& io = ImGui::GetIO();
        const double el = ImGui::GetTime() - g_dev.t0;
        if (s_i < s_steps.size() && el >= s_steps[s_i].t) {
            const MouseStep& st = s_steps[s_i++];
            s_pos  = ImVec2(st.x * io.DisplaySize.x, st.y * io.DisplaySize.y);
            s_have = true;
            io.AddMousePosEvent(s_pos.x, s_pos.y);
            if (st.kind >= 10)
                io.AddKeyEvent(std::array<ImGuiKey, 4>{ ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Enter,
                                                        ImGuiKey_Escape }[(size_t)(st.kind % 10)], st.kind < 20);
            else if (st.kind == 5 || st.kind == 6)
                QueueWheel(0.0f, (st.kind == 5) ? 1.0f : -1.0f);
            else if (st.kind != 0)
                io.AddMouseButtonEvent(st.kind >= 3 ? ImGuiMouseButton_Right : ImGuiMouseButton_Left,
                                       st.kind == 1 || st.kind == 3);
            engine::DebugLog("[dev] mouse %d at %.0f,%.0f\n", st.kind, s_pos.x, s_pos.y);
        } else if (s_have) {
            io.AddMousePosEvent(s_pos.x, s_pos.y);   // hold it there
        }
    }
}

void App::RenderCurrentScreen() {
    DevShotInit();
    if (g_dev.on && !g_dev.applied) {
        g_dev.applied = true;
        g_dev.t0 = ImGui::GetTime();
        SendToBack(window_);
        // KAIDAN_DEV_SIZE="1280x720": run the capture at another window size,
        // to check that a layout holds when the window is resized.
        if (const char* dz = std::getenv("KAIDAN_DEV_SIZE")) {
            int dw = std::atoi(dz), dh = 0;
            if (const char* x = std::strchr(dz, 'x')) dh = std::atoi(x + 1);
            int pw, ph;
            if (dw >= 640 && dh >= 360 && !gfx::DevPicture(&pw, &ph)) SDL_SetWindowSize(window_, dw, dh);
        }
        const std::string& sc = g_dev.scene;
        if (sc == "deck") { GoTo(Screen::DeckEditor); if (!g_dev.arg.empty()) g_dev.delay = std::atof(g_dev.arg.c_str()); }
        else if (sc == "rps") { g_dev.delay = 1.5; }
        else if (sc == "lan") { GoTo(Screen::LAN); if (!g_dev.arg.empty()) g_dev.delay = std::atof(g_dev.arg.c_str()); }
        else if (sc == "replays") g_dev_open_replays = true;
        else if (sc == "replay") {
            // Play back the newest saved replay.
            // arg = "<delay>[,back|fwd|opp|seek0]": an operation applied 2s before the shot.
            g_dev.delay = g_dev.arg.empty() ? 7.0 : std::atof(g_dev.arg.c_str());
            { const size_t c = g_dev.arg.find(','); if (c != std::string::npos) g_dev.rp_op = g_dev.arg.substr(c + 1); }
            auto list = replay::List();
            // KAIDAN_DEV_REPLAY=<file name>: that replay instead of the newest.
            if (const char* want = std::getenv("KAIDAN_DEV_REPLAY"))
                for (size_t i = 0; i < list.size(); ++i)
                    if (list[i].file == want) { std::swap(list[0], list[i]); break; }
            std::string err;
            if (!list.empty() && replay::StartPlayback(list.front().path, &err)) {
                // KAIDAN_DEV_SPECTATE: watch it the way a LAN spectator would —
                // no seat, public cards only — to test what a spectator can do.
                if (std::getenv("KAIDAN_DEV_SPECTATE")) engine::SetSpectator(true);
                GoTo(Screen::Duel);
            }
            else engine::DebugLog("[dev] replay scene: nothing to play (%s)\n", err.c_str());
        }
        else if (sc == "mp") GoTo(Screen::MPLobby);
        else if (sc == "duelshuf") { GoTo(Screen::DeckEditor); g_dev.delay = 6.0 + std::atof(g_dev.arg.c_str()); }
        else if (sc == "fx") { GoTo(Screen::DeckEditor); g_dev_fx_demo = true; g_dev.delay = g_dev.arg.empty() ? 9.0 : std::atof(g_dev.arg.c_str()); }
        else if (sc == "duelrec") { GoTo(Screen::DeckEditor); g_dev.delay = g_dev.arg.empty() ? 8.0 : std::atof(g_dev.arg.c_str()); }
        else if (sc == "duel") { GoTo(Screen::DeckEditor); g_dev.delay = g_dev.arg.empty() ? 9.0 : std::atof(g_dev.arg.c_str()); }
        else if (sc == "settings")        settings::DevOpen(false, false);
        else if (sc == "settings_jump")   settings::DevOpen(false, false);
        else if (sc == "settings_win")    settings::DevOpen(true,  g_dev.arg == "b");
        else if (sc == "settings_bottom") settings::DevOpen(false, true);
        else if (sc == "repos")           settings::DevOpenRepos();
        else if (sc == "editor") {
            card_editor::SetExternal(false);
            card_editor::Open();
            if (g_dev.arg.rfind("jump:", 0) != 0)
                card_editor::DevScroll((float)std::atof(g_dev.arg.c_str()));
        }
        if (const char* duration = std::getenv("KAIDAN_DEV_BENCH"))
            g_dev.delay = std::clamp(std::atof(duration), 5.0, 120.0);
        if (g_dev.arg.rfind("jump:", 0) == 0) {
            std::string rest = g_dev.arg.substr(5);
            for (size_t a = 0; a <= rest.size();) {
                size_t b = rest.find(';', a);
                if (b == std::string::npos) b = rest.size();
                if (b > a) g_dev.jumps.push_back(rest.substr(a, b - a));
                a = b + 1;
            }
            // The shot waits for the last jump (one every 1.5 s) to settle.
            g_dev.delay = std::max(g_dev.delay, 1.5 * (double)(g_dev.jumps.size() + 1) + 1.5);
        }
    }
    if (g_dev.on && g_dev.jump_i < g_dev.jumps.size() &&
        ImGui::GetTime() - g_dev.t0 > 1.5 * (double)(g_dev.jump_i + 1)) {
        const std::string& j = g_dev.jumps[g_dev.jump_i++];
        if (g_dev.scene == "editor") card_editor::DevJump(j.c_str());
        else                         settings::DevJump(std::atoi(j.c_str()));
        engine::DebugLog("[dev] jump %s\n", j.c_str());
    }
    // KAIDAN_DEV_RESIZE="t:WxH;t:fs;t:min": window changes at t seconds into a
    // dev shot (fs toggles borderless fullscreen; min minimizes for 0.7 s), to
    // check that the renderer follows resizes, fullscreen and minimizing.
    if (g_dev.on) {
        static std::vector<std::pair<double, std::string>> s_steps;
        static size_t s_step = 0;
        static bool s_parsed = false;
        if (!s_parsed) {
            s_parsed = true;
            if (const char* rz = std::getenv("KAIDAN_DEV_RESIZE")) {
                const std::string all = rz;
                for (size_t a = 0; a < all.size();) {
                    size_t b = all.find(';', a);
                    if (b == std::string::npos) b = all.size();
                    const std::string item = all.substr(a, b - a);
                    const size_t c = item.find(':');
                    if (c != std::string::npos) s_steps.emplace_back(std::atof(item.c_str()), item.substr(c + 1));
                    a = b + 1;
                }
            }
        }
        while (s_step < s_steps.size() && ImGui::GetTime() - g_dev.t0 > s_steps[s_step].first) {
            const std::string& op = s_steps[s_step++].second;
            if (op == "fs") ToggleFullscreen();
            else if (op == "min") {
                SDL_MinimizeWindow(window_);
                g_dev_restore_at = SDL_GetTicks() + 700;
            }
            else {
                const int rw = std::atoi(op.c_str());
                const size_t x = op.find('x');
                const int rh = x == std::string::npos ? 0 : std::atoi(op.c_str() + x + 1);
                if (rw >= 320 && rh >= 200) SDL_SetWindowSize(window_, rw, rh);
            }
            int pw = 0, ph = 0;
            SDL_GetWindowSizeInPixels(window_, &pw, &ph);
            engine::DebugLog("[dev] window %s -> %dx%d\n", op.c_str(), pw, ph);
        }
    }
    if (g_dev.on && g_dev.scene == "duelshuf" && g_dev.duel_kicked && !g_dev.shuf_kicked && ImGui::GetTime() - g_dev.t0 > 6.0) {
        g_dev.shuf_kicked = true;
        g_dev_force_hand_shuffle = true;
    }
    if (g_dev.on && (g_dev.scene == "duel" || g_dev.scene == "duelshuf" || g_dev.scene == "duelrec" || g_dev.scene == "fx") && !g_dev.duel_kicked && ImGui::GetTime() - g_dev.t0 > 1.2) {
        g_dev.duel_kicked = true;
        g_dev_start_handtest = true;
    }
    if (g_dev.on && g_dev.scene == "replay" && !g_dev.rp_op.empty() && !g_dev.rp_done &&
        ImGui::GetTime() - g_dev.t0 > g_dev.delay - 2.0) {
        g_dev.rp_done = true;
        if (g_dev.rp_op == "back")       { replay::SetPaused(true); replay::StepBack(); }
        else if (g_dev.rp_op == "fwd")   { replay::SetPaused(true); replay::StepForward(); }
        else if (g_dev.rp_op == "opp")   { replay::SetViewOpponent(true); }
        else if (g_dev.rp_op == "seek0") { replay::SetPaused(true); replay::SeekToStep(0); }
        engine::DebugLog("[dev] replay op %s: step %d / %d\n", g_dev.rp_op.c_str(),
                         replay::CurrentStep(), replay::StepCount());
    }
    // "duelrec" with KAIDAN_DEV_AUTOPLAY set: the test hand plays itself a little
    // at each idle prompt (a Normal Summon, then Sets and activations), so the
    // recording has real board changes for replay tests.
    if (g_dev.on && g_dev.scene == "duelrec" && g_dev.duel_kicked && std::getenv("KAIDAN_DEV_AUTOPLAY")) {
        static double s_next = 0.0;
        static int    s_done = 0;
        const double now = ImGui::GetTime();
        if (now - g_dev.t0 > 4.0 && now >= s_next && engine::AwaitingChain() && !engine::ChainForced()) {
            engine::DebugLog("[dev] autoplay: pass chain\n");
            engine::DeclineChain();
            s_next = now + 0.8;
        }
        if (now - g_dev.t0 > 4.0 && now >= s_next && engine::AwaitingPlace()) {
            bool placed = false;
            for (uint8_t loc : { (uint8_t)0x04, (uint8_t)0x08 })
                for (uint32_t sq = 0; sq < 5 && !placed; ++sq)
                    if (engine::IsPlaceableZone(loc, sq, 0)) {
                        engine::DebugLog("[dev] autoplay: place %02X/%u\n", loc, sq);
                        engine::ChoosePlacement(loc, sq, 0);
                        placed = true;
                    }
            s_next = now + 0.8;
        }
        if (now - g_dev.t0 > 4.0 && now >= s_next && engine::AwaitingPosition()) {
            const uint8_t m = engine::PositionMask();
            for (uint8_t b = 1; b <= 8; b <<= 1)
                if (m & b) { engine::ChoosePosition(b); break; }
            s_next = now + 0.8;
        }
        if (now - g_dev.t0 > 4.0 && now >= s_next && engine::AwaitingEffectYN()) {
            engine::AnswerEffectYN(false);
            s_next = now + 0.8;
        }
        if (now - g_dev.t0 > 4.0 && now >= s_next && engine::AwaitingOption()) {
            engine::ChooseOption(0);
            s_next = now + 0.8;
        }
        if (now - g_dev.t0 > 4.0 && now >= s_next && engine::AwaitingIdle() && s_done < 6) {
            const auto& acts = engine::IdleActions();
            const engine::IdleKind order[] = { engine::IdleKind::Summon, engine::IdleKind::Activate,
                                               engine::IdleKind::SpellSet, engine::IdleKind::Activate,
                                               engine::IdleKind::SpellSet, engine::IdleKind::Activate };
            for (int k = s_done; k < 6; ++k) {
                const engine::IdleAction* pick = nullptr;
                for (const auto& a : acts)
                    if (a.kind == order[k] && (a.kind != engine::IdleKind::Activate || a.location == 0x02 ||
                                               a.location == 0x08)) { pick = &a; break; }
                if (!pick) continue;
                engine::DebugLog("[dev] autoplay %d: kind %d code %u\n", k, (int)pick->kind, pick->code);
                s_done = k + 1;
                s_next = now + 2.5;
                const engine::IdleAction chosen = *pick;
                engine::ChooseIdleAction(chosen);
                break;
            }
            if (now >= s_next) s_next = now + 1.0;
        }
    }
    // "duelrec": a test duel whose recording is saved as "devtest" just before the shot.
    if (g_dev.on && g_dev.scene == "duelrec" && g_dev.duel_kicked && !g_dev.rec_saved &&
        ImGui::GetTime() - g_dev.t0 > g_dev.delay - 0.5) {
        g_dev.rec_saved = true;
        std::string err;
        const bool ok = replay::SaveLastAs(replay::UnsavedKind(), "devtest", &err);
        engine::DebugLog("[dev] save pending: %s %s\n", ok ? "ok" : "FAILED", err.c_str());
    }
    // KAIDAN_DEV_NET: play this client's part of a LAN duel, and take the
    // shot a few seconds after its result notice is up.
    devnet::Tick(current_ == Screen::Duel);
    if (g_dev.on && devnet::On() && devnet::Finished() && !g_dev.net_shot_set) {
        g_dev.net_shot_set = true;
        g_dev.delay = (ImGui::GetTime() - g_dev.t0) + 3.0;
    }
    if (g_dev.done) RequestQuit();
    // Dev only (updater test): download an available update without a click.
    if (std::getenv("KAIDAN_DEV_UPDATE_AUTODL") &&
        updater::State().phase == updater::Phase::Available)
        updater::StartDownload();
    // ── Automatic update (Settings > Update Automatically) ──────────────────
    // Only the launch-time check can bring an update here (nothing checks
    // again mid-session). A newer version is downloaded in the background,
    // never while a card sync is running. The restart that puts it in only
    // happens while the player is still on the main menu the game opened on,
    // with no transition under way; once they have gone anywhere else it is
    // left staged, and ApplyPendingAtStartup puts it in at the next launch.
    if (current_ != Screen::MainMenu) updater::ForbidAutoRestart();
    if (updater::AutoCheck() && !net::repo_sync::IsBusy()) {
        const updater::Phase ph = updater::State().phase;
        if (ph == updater::Phase::Available) {
            updater::StartDownload();
        } else if (ph == updater::Phase::Ready && updater::AutoRestartAllowed() &&
                   current_ == Screen::MainMenu && !TransitionActive()) {
            static double s_ready_t = -1.0;              // a moment to read the notice
            if (s_ready_t < 0.0) s_ready_t = ImGui::GetTime();
            if (ImGui::GetTime() - s_ready_t > 1.5) {
                prefs::Flush();
                if (updater::RestartToApply()) RequestQuit();
                else updater::ForbidAutoRestart();     // leave it for the next launch
            }
        }
    }
    ScreenFor(current_)->Render(*this);
    // The persistent Settings tab + overlay, drawn on top of every screen.
    settings::Render(*this, current_ == Screen::Duel);
    // In-game Card Editor overlay (suppressed while it's shown in its own window).
    card_editor::Render();
    // KAIDAN_DEV_SHOT scene "rps": a forced rock-paper-scissors reveal over the
    // menu, 1.5 s in, for capturing The Clash.
    if (g_dev.on && g_dev.scene == "rps" && ImGui::GetTime() - g_dev.t0 > 1.5)
        rps::DevRender(g_dev.arg.c_str(), ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);

    // The Card Editor's frames, orbs and artwork, and the Settings background
    // picker's previews, are external images that used to stay resident (up to
    // 96 MB) after the window closed. Let them go the frame after it does.
    {
        static bool s_editor_was = false, s_settings_was = false;
        const bool editor = card_editor::IsOpen(), sett = settings::IsOpen();
        if ((s_editor_was && !editor) || (s_settings_was && !sett)) textures::TrimExternal();
        s_editor_was = editor;
        s_settings_was = sett;
    }

    // ── Card-database reload, off the frame ──────────────────────────────────
    // A finished repo sync queues a reload (g_db_reload_pending = 1). The new
    // store is built on a worker thread while the game carries on; only the
    // swap happens here, and never while a duel is on screen or a transition
    // is running, because the swap is the moment card pointers go stale.
    // A card repository was turned on or off in Settings: reload what the game
    // reads from repositories/ — the same off-frame reload a sync uses.
    // Taken only when no load is already running: a load in flight was started
    // with the OLD on/off list, so a switch flipped during it must start another
    // load afterwards rather than be folded into that one and lost.
    if (g_db_reload_pending != 2 && net::repo_sync::TakeReloadRequest()) {
        file_scan::Invalidate();   // a repository may have been deleted
        engine::ForceScriptIndexRebuild();
        textures::Invalidate(0);
        if (g_db_reload_pending == 0) g_db_reload_pending = 1;
    }
    if (g_db_reload_pending == 1) {
        // The string tables are rebuilt on the same worker (strings were the
        // last part of a reload still built on the main thread — a visible
        // hitch after every repository switch or sync).
        card_db::LoadAsync(&strings::BuildStaged);
        g_db_reload_pending = 2;
        ui::skin::Toast("Updating card database...");
    }
    if (g_db_reload_pending == 2 && card_db::AsyncReady() &&
        current_ != Screen::Duel && !TransitionActive()) {
        // -2: the cards were reloaded directly (a Card Editor save) while this
        // one was building, so what it built is older than what is live. It is
        // thrown away and built again rather than applied over the save.
        const int applied = card_db::ApplyAsync();
        if (applied == -2) {
            g_db_reload_pending = 1;
            g_db_reload_again   = false;   // the rebuild reads everything on disk anyway
        } else if (applied == -3) {
            // The reload failed on its worker; the cards already loaded stay.
            engine::DebugLog("[carddb] background reload failed - keeping the current cards\n");
            g_db_reload_pending = g_db_reload_again ? 1 : 0;
            g_db_reload_again = false;
            if (g_db_reload_pending == 0) ui::skin::Toast("Card database could not be updated");
        } else {
            // Built beside the cards; only swapped in here. (Nothing staged —
            // it failed on the worker — means loading them the old way.)
            if (!strings::ApplyStaged()) strings::Init();
            g_db_reload_pending = g_db_reload_again ? 1 : 0;
            g_db_reload_again = false;
            if (g_db_reload_pending == 0) ui::skin::Toast("Card database updated");
        }
    }

    // ── A report from last session's crash ───────────────────────────────────
    {
        const ImVec2 ds = ImGui::GetIO().DisplaySize;
        float bw = 0.0f;
        if (ui::skin::DpModalBegin("##crash_notice", g_crash_notice, theme::S(460.0f), ds.x, ds.y, &bw)) {
            ui::skin::DpSectionHead(bw, "KAIDAN CLOSED UNEXPECTEDLY");
            ui::skin::DpRule(bw);
            ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(15.0f)));
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_INK, 1.0f));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw);
            ImGui::TextUnformatted("The last session ended in a crash. Its logs were saved as a "
                                   "report you can send to the developer:");
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_GOLD_HI, 1.0f));
            ImGui::TextUnformatted(g_crash_report_dir.c_str());
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(bw, theme::S(4.0f)));
            const int r = ui::skin::DpModalFoot(bw, "DISMISS", "OPEN FOLDER");
            if (r == 1) { platform::OpenWithDefaultApp(g_crash_report_dir); ui::skin::DpModalClose(g_crash_notice); }
            else if (r == -1) ui::skin::DpModalClose(g_crash_notice);
            ui::skin::DpModalEnd();
        }
    }

    // ── Performance readout ──────────────────────────────────────────────────
    if (settings::PerfOverlayShown()) {
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        ImFont* f = fonts::Body ? fonts::Body : ImGui::GetFont();
        const float fr = ImGui::GetIO().Framerate;
        char pb[48]; std::snprintf(pb, sizeof(pb), "%.0f FPS   %.1f MS", fr, fr > 0.0f ? 1000.0f / fr : 0.0f);
        const float fsz = theme::S(12.0f);
        const ImVec2 ts = f->CalcTextSizeA(fsz, FLT_MAX, 0.0f, pb);
        const ImVec2 a(theme::S(8.0f), ImGui::GetIO().DisplaySize.y - ts.y - theme::S(14.0f));
        fg->AddRectFilled(a, ImVec2(a.x + ts.x + theme::S(12.0f), a.y + ts.y + theme::S(6.0f)),
                          IM_COL32(0, 0, 0, 150), theme::S(3.0f));
        fg->AddText(f, fsz, ImVec2(a.x + theme::S(6.0f), a.y + theme::S(3.0f)),
                    theme::U32(fr >= 55.0f ? theme::HEX_DP_OK : theme::HEX_DP_DANGER, 1.0f), pb);
    }

    ui::skin::RenderToasts();
    RouteEscape();
    DrawCurtain();
}

void App::RouteEscape() {
    if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return;
    if (ui::skin::EscapeClaimed()) return;        // a modal or prompt took it
    if (TransitionActive()) return;               // the curtain is up
    // A focused text field owns Escape (ImGui reverts and deactivates it);
    // WantTextInput was computed in NewFrame from the field that was active
    // when the frame began, so it is still true on the frame the field lets go.
    if (ImGui::GetIO().WantTextInput) return;

    if (settings::IsOpen()) { settings::Close(); return; }
    // (The card editor's in-window fallback used to be closed from here. It
    // handles its own Escape now — with a confirm prompt, the same one its OS
    // window shows — and claims the press, so the check above has already
    // returned by the time this line would run. Round 213.)

    if (g_popup_open_at_start) {
        // ImGui's nav may already have closed it; if not, close it now. Modals
        // handle their own Escape and claim it, so they never reach this line.
        if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId |
                                   ImGuiPopupFlags_AnyPopupLevel))
            ImGui::ClosePopupToLevel(0, true);
        return;
    }

    ScreenFor(current_)->OnEscape(*this);
}

} // namespace kaidan
