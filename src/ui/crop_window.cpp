// ─────────────────────────────────────────────────────────────────────────────
// crop_window.cpp — the "Artwork" crop editor as its own OS window (third SDL
// window + third ImGui context, sharing the main GL objects and font atlas).
//
// Deliberately a near-copy of editor_window.cpp rather than a shared template:
// the two windows differ in creation size, in what they draw, and in what
// closing them means, so most of that duplication is the right call.
//
// The two exceptions moved out to ui/aux_window.hpp: the swap-interval dance in
// Render(), which this header used to note "MUST stay identical" between the two
// (a rule copy-paste cannot enforce), and EventWindowID, which was byte-identical.
// ─────────────────────────────────────────────────────────────────────────────
#include "ui/crop_window.hpp"
#include "ui/card_editor.hpp"
#include "ui/editor_window.hpp"
#include "ui/theme.hpp"
#include "ui/textures.hpp"
#include "ui/aux_window.hpp"

#include "imgui.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_opengl3.h"

#include <SDL.h>
#include <SDL_opengl.h>
#include "graphics.hpp"
#include "native_gpu.hpp"
#include <SDL_syswm.h>
#include <GL/gl.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

namespace kaidan::crop_window {
namespace {

SDL_Window*   g_win     = nullptr;
SDL_GLContext g_glctx   = nullptr;
ImGuiContext* g_ctx     = nullptr;
Uint32        g_winid   = 0;
bool          g_visible = false;
bool          g_failed  = false;   // couldn't create → card_editor keeps the floating copy
// Frames of "raise me" still owed. Spent one per frame after a show or an owner
// change, because Windows applies a new owner's z-order on the next activation
// rather than immediately.
int           g_reraise = 0;

SDL_Window*   g_main_win   = nullptr;
SDL_GLContext g_main_glctx = nullptr;
ImGuiContext* g_main_ctx   = nullptr;

using auxwin::EventWindowID;   // shared — see ui/aux_window.hpp

// Make this window an OWNED window of the Card Editor's window.
//
// The problem: both windows are ALWAYS_ON_TOP, and among topmost windows Windows
// orders by activation — so the moment the editor took focus it went over the
// Artwork window, which is intolerable when you are dragging a crop box and
// glancing back at the card. Raising the Artwork window back each time would
// fight the z-order and flicker.
//
// Ownership is the actual mechanism for this. An owned window is ALWAYS above its
// owner and can never be buried by it, no matter what gets clicked or focused,
// and it costs one call. The owner also can't be left holding a destroyed child:
// app.cpp shuts this module down BEFORE editor_window, and Windows would close an
// owned window with its owner anyway.
//
// Falls back to the main game window when the editor is running as the in-game
// overlay rather than its own window. No-op off Windows (SDL has no portable
// owner concept; the game is a Windows build).
// Returns true when the owner ACTUALLY CHANGED, so the caller knows whether a
// raise is owed. Re-asserted every frame rather than only on show — see Render().
bool SetOwnerWindow() {
#if defined(_WIN32)
    if (!g_win) return false;
    SDL_Window* owner = editor_window::Window();
    if (!owner) owner = g_main_win;
    if (!owner) return false;

    SDL_SysWMinfo self_i, own_i;
    SDL_VERSION(&self_i.version);
    SDL_VERSION(&own_i.version);
    if (SDL_GetWindowWMInfo(g_win, &self_i) != SDL_TRUE) return false;
    if (SDL_GetWindowWMInfo(owner,  &own_i)  != SDL_TRUE) return false;
    if (self_i.subsystem != SDL_SYSWM_WINDOWS || own_i.subsystem != SDL_SYSWM_WINDOWS)
        return false;

    HWND want = own_i.info.win.window;
    HWND have = (HWND)GetWindowLongPtrW(self_i.info.win.window, GWLP_HWNDPARENT);
    if (have == want) return false;              // already right: nothing to do

    SetWindowLongPtrW(self_i.info.win.window, GWLP_HWNDPARENT, (LONG_PTR)want);
    return true;
#else
    return false;
#endif
}

bool Create() {
    if (g_failed) return false;

    // NOT "whatever is current" — see auxwin::MainWindow. An auxiliary window's
    // context can be current here now that the switch back to main is deferred
    // to once per frame.
    g_main_win   = auxwin::MainWindow();
    g_main_glctx = auxwin::MainGLContext();
    g_main_ctx   = auxwin::MainImGuiContext();

    // Share the main font atlas so every font pointer stays valid in this context.
    ImFontAtlas* shared_atlas = ImGui::GetIO().Fonts;

    gfx::MakeCurrent(g_main_win, g_main_glctx);
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
    // Scaled by the display's factor for the same reason the Card Editor's size
    // is — see auxwin::DisplayScale. Unchanged at 100%.
    const float dpik = auxwin::DisplayScale();
    int cw = (int)(980 * dpik + 0.5f), ch = (int)(640 * dpik + 0.5f);
    {
        SDL_Rect ub{};
        if (SDL_GetDisplayUsableBounds(0, &ub) == 0 && ub.w > 0 && ub.h > 0) {
            if (cw > ub.w - 40) cw = ub.w - 40;
            if (ch > ub.h - 60) ch = ub.h - 60;
        }
        if (cw < 820) cw = 820;
        if (ch < 560) ch = 560;
    }
    g_win = SDL_CreateWindow("Kaidan  —  Artwork",
                             SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             cw, ch,
                             gfx::WindowFlag() | SDL_WINDOW_RESIZABLE |
                             SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_ALWAYS_ON_TOP);
    if (!g_win) { g_failed = true; return false; }
    // A floor, so the window cannot be dragged down to a size its own contents
    // have no chance of fitting. The layout inside scales itself to this window
    // now (card_editor::AuxScale), and it shrinks gracefully — but below about
    // this the source pane and the control column have nothing left to show.
    {
        int min_w = (int)(820 * dpik + 0.5f), min_h = (int)(560 * dpik + 0.5f);
        if (min_w > cw) min_w = cw;
        if (min_h > ch) min_h = ch;
        SDL_SetWindowMinimumSize(g_win, min_w, min_h);
    }
    g_winid = SDL_GetWindowID(g_win);

    g_glctx = gfx::CreateContext(g_win);
    if (!g_glctx) { SDL_DestroyWindow(g_win); g_win = nullptr; g_failed = true; return false; }

    gfx::MakeCurrent(g_win, g_glctx);
    // The swap interval is NOT set here — the contexts SHARE, and on WGL the
    // interval follows the share group, so setting it once at creation turns
    // vsync off for the MAIN window too and nothing turns it back on (invisible
    // while windowed, tearing in borderless fullscreen). Render() sets 0 for its
    // own swap and restores the previous value immediately after.
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);

    g_ctx = ImGui::CreateContext(shared_atlas);   // shared atlas => not owned here
    ImGui::SetCurrentContext(g_ctx);
    ImGui::GetIO().IniFilename = nullptr;
    theme::Apply();
    theme::ApplyPanelStyle();                     // same palette as the editor
    if (gfx::Native()) {
        ImGui_ImplSDL2_InitForD3D(g_win);
        gpu::InitWindowUI();
    } else {
        ImGui_ImplSDL2_InitForOpenGL(g_win, g_glctx);
        ImGui_ImplOpenGL3_Init(gfx::ShaderVersion());
    }

    ImGui::SetCurrentContext(g_main_ctx);
    gfx::MakeCurrent(g_main_win, g_main_glctx);
    return true;
}

} // namespace

void Sync() {
    const bool want = card_editor::IsCropOpen();
    if (want == g_visible) return;

    if (want) {
        if (!g_win && !Create()) {
            // No third window available: leave the flag alone and let card_editor
            // draw the floating copy inside the editor, exactly as it used to.
            card_editor::SetCropExternal(false);
            return;
        }
        g_visible = true;
        card_editor::SetCropExternal(true);
        // Re-asserted on every show, not just at creation: the editor window may
        // not have existed the first time round (or may have been recreated), and
        // an owner set to a dead HWND is worse than no owner at all.
        SetOwnerWindow();
        SDL_ShowWindow(g_win);
        SDL_RaiseWindow(g_win);
        g_reraise = 3;   // see Render(): the owner may still be arriving
    } else {
        g_visible = false;
        card_editor::SetCropExternal(false);
        if (g_win) SDL_HideWindow(g_win);
    }
}

bool IsVisible() { return g_visible; }

SDL_Window* Window() { return g_win; }

bool HandleEvent(const SDL_Event& e) {
    if (!g_win) return false;
    if (EventWindowID(e) != g_winid) return false;

    // The X closes the Artwork editor — it does not close the Card Editor and it
    // certainly does not quit the game. Sync() hides the window on the next frame.
    if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE) {
        card_editor::SetCropOpen(false);
        return true;
    }
    // Dropping an image here sets the card's artwork, same as on the editor.
    if (e.type == SDL_DROPFILE && e.drop.file)
        card_editor::OnDropFile(e.drop.file);

    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_ctx);
    ImGui_ImplSDL2_ProcessEvent(&e);
    ImGui::SetCurrentContext(prev);
    return true;
}

void Render() {
    Sync();
    if (!g_visible || !g_win || !g_ctx) return;

    // ── The owner is re-asserted EVERY frame ─────────────────────────────────
    //
    // Ownership is what keeps this window above the editor (see SetOwnerWindow),
    // and it was set once, on show. That is one frame too early in the case Aimer
    // hit: the Card Editor's OS window is created lazily by its own Sync, and if
    // the Artwork window opens before that has happened, editor_window::Window()
    // is still null and this window gets OWNED BY THE GAME WINDOW instead — after
    // which the editor, being a separate topmost window, can bury it. Hence
    // "sometimes created behind it": it depends on which window existed first.
    //
    // Re-asserting is nearly free — SetOwnerWindow compares before it writes and
    // returns false when nothing moved — and it costs a raise only on the frame
    // the owner genuinely changes, so there is nothing to flicker.
    if (SetOwnerWindow()) g_reraise = 2;
    if (g_reraise > 0) { --g_reraise; SDL_RaiseWindow(g_win); }

    // Shared with editor_window — see ui/aux_window.hpp. Sync() stays here: it is
    // this window's own follow-the-editor placement, not part of the frame.
    auxwin::RenderFrame(g_win, g_glctx, g_ctx, &card_editor::RenderCropStandalone, "crop");
}

void Shutdown() {
    if (!g_win) return;
    gfx::MakeCurrent(g_win, g_glctx);
    ImGui::SetCurrentContext(g_ctx);
    if (gfx::Native()) gpu::ShutdownWindowUI();
    else ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext(g_ctx);     // shared atlas belongs to the main context
    g_ctx = nullptr;
    gfx::DeleteContext(g_glctx);
    g_glctx = nullptr;
    SDL_DestroyWindow(g_win);
    g_win = nullptr;
    g_visible = false;

    if (g_main_ctx) ImGui::SetCurrentContext(g_main_ctx);
    if (g_main_win) gfx::MakeCurrent(g_main_win, g_main_glctx);
}

} // namespace kaidan::crop_window
