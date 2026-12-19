// ─────────────────────────────────────────────────────────────────────────────
// editor_window.cpp — Card Editor in its own OS window (second SDL window +
// second ImGui context, sharing the main GL textures and font atlas).
// ─────────────────────────────────────────────────────────────────────────────
#include "ui/editor_window.hpp"
#include "ui/card_editor.hpp"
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
#include <GL/gl.h>

namespace kaidan::editor_window {
namespace {

SDL_Window*   g_win        = nullptr;
SDL_GLContext g_glctx      = nullptr;
ImGuiContext* g_ctx        = nullptr;
Uint32        g_winid      = 0;
bool          g_visible    = false;
bool          g_failed     = false;   // second window couldn't be created → use overlay

// Main window/context, captured the first time we create the editor window.
SDL_Window*   g_main_win   = nullptr;
// Should the editor float above the game? Dropped while the game is in
// borderless fullscreen (a topmost window over a display-filling one makes
// Windows fight over Z-order → flicker). Remembered so a window created while
// already fullscreen is born non-topmost rather than flickering once first.
bool          g_want_on_top = true;
SDL_GLContext g_main_glctx = nullptr;
ImGuiContext* g_main_ctx   = nullptr;

using auxwin::EventWindowID;   // shared — see ui/aux_window.hpp

void Hide() {
    g_visible = false;
    if (g_win) SDL_HideWindow(g_win);
    card_editor::SetExternal(false);
    card_editor::Close();
}

bool Create() {
    if (g_failed) return false;

    // NOT "whatever is current" — see auxwin::MainWindow. An auxiliary window's
    // context can be current here now that the switch back to main is deferred
    // to once per frame.
    g_main_win   = auxwin::MainWindow();
    g_main_glctx = auxwin::MainGLContext();
    g_main_ctx   = auxwin::MainImGuiContext();

    // Grab the main font atlas (main context is current here) so the second ImGui
    // context can SHARE it — every font pointer then stays valid in both windows.
    ImFontAtlas* shared_atlas = ImGui::GetIO().Fonts;

    // Create the window with a GL context that SHARES objects with the main one.
    gfx::MakeCurrent(g_main_win, g_main_glctx);
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
    // 1180x760 is the size this window was designed at, in PIXELS now that the
    // process is DPI-aware — so it is scaled by the display's own factor, and
    // then held inside the usable desktop so a 200% display cannot ask for a
    // window taller than the screen. See auxwin::DisplayScale for why round 250
    // made this necessary. At 100% every number below is unchanged.
    const float dpik = auxwin::DisplayScale();
    int ew = (int)(1180 * dpik + 0.5f), eh = (int)(760 * dpik + 0.5f);
    {
        SDL_Rect ub{};
        if (SDL_GetDisplayUsableBounds(0, &ub) == 0 && ub.w > 0 && ub.h > 0) {
            if (ew > ub.w - 40) ew = ub.w - 40;
            if (eh > ub.h - 60) eh = ub.h - 60;
        }
        if (ew < 900) ew = 900;
        if (eh < 620) eh = 620;
    }
    g_win = SDL_CreateWindow("Kaidan  —  Card Editor",
                             SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             ew, eh,
                             gfx::WindowFlag() | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI |
                             (g_want_on_top ? SDL_WINDOW_ALWAYS_ON_TOP : 0));
    if (!g_win) { g_failed = true; return false; }
    // A floor. The editor's layout scales itself to THIS window now
    // (card_editor::AuxScale) rather than to the game's, so it shrinks properly
    // — but the form and the preview column both need a minimum to mean
    // anything, and a window smaller than this is just a broken picture.
    // The floor scales too, but never above the size actually created — a
    // minimum larger than the window is a window the user cannot shrink at all.
    {
        int min_w = (int)(900 * dpik + 0.5f), min_h = (int)(620 * dpik + 0.5f);
        if (min_w > ew) min_w = ew;
        if (min_h > eh) min_h = eh;
        SDL_SetWindowMinimumSize(g_win, min_w, min_h);
    }
    g_winid = SDL_GetWindowID(g_win);

    g_glctx = gfx::CreateContext(g_win);
    if (!g_glctx) { SDL_DestroyWindow(g_win); g_win = nullptr; g_failed = true; return false; }

    gfx::MakeCurrent(g_win, g_glctx);
    // NOTE: the swap interval is deliberately NOT set here. It used to be forced to
    // 0 once, at creation — but the contexts SHARE (SDL_GL_SHARE_WITH_CURRENT_CONTEXT
    // above) and on WGL the interval follows the context/share group, so that single
    // call silently turned VSYNC OFF FOR THE MAIN WINDOW TOO and nothing ever turned
    // it back on. Invisible while windowed (DWM composites and paces the frame
    // regardless), but in borderless fullscreen Windows steps composition aside, the
    // app's own interval finally applies, and the main window TEARS.
    // Render() now sets 0 for the editor's own swap and restores the previous value
    // when it hands the context back — see there.
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);

    g_ctx = ImGui::CreateContext(shared_atlas);   // shared atlas => not owned by this ctx
    ImGui::SetCurrentContext(g_ctx);
    ImGui::GetIO().IniFilename = nullptr;
    theme::Apply();
    // ...then the Settings-panel palette on top, so the Card Editor wears the
    // same warm near-black, gold rules and crimson controls as the rest of the
    // rebuilt interface instead of the older neutral-grey style. Applied to THIS
    // context only — the game's own windows keep the base style, so nothing that
    // was tuned against it moves.
    theme::ApplyPanelStyle();
    if (gfx::Native()) {
        ImGui_ImplSDL2_InitForD3D(g_win);
        gpu::InitWindowUI();
    } else {
        ImGui_ImplSDL2_InitForOpenGL(g_win, g_glctx);
        ImGui_ImplOpenGL3_Init(gfx::ShaderVersion());
    }

    // Restore the main context + window so the game keeps rendering normally.
    ImGui::SetCurrentContext(g_main_ctx);
    gfx::MakeCurrent(g_main_win, g_main_glctx);
    return true;
}

void Show() {
    g_visible = true;
    card_editor::Open();
    card_editor::SetExternal(true);
    SDL_ShowWindow(g_win);
    SDL_RaiseWindow(g_win);
}

} // namespace

void SetAlwaysOnTop(bool on) {
    if (g_want_on_top == on) return;          // nothing to do
    g_want_on_top = on;
    if (!g_win) return;                       // remembered for when it is created
#if SDL_VERSION_ATLEAST(2, 0, 16)
    SDL_SetWindowAlwaysOnTop(g_win, on ? SDL_TRUE : SDL_FALSE);
#else
    // Older SDL has no runtime toggle. The flag is only settable at creation, so
    // the preference still applies to the NEXT window; an already-open editor keeps
    // whatever it was born with rather than us recreating it under the user.
    (void)on;
#endif
}

void Toggle() {
    if (!g_win && !g_failed) {
        if (Create()) { Show(); return; }
        // Couldn't make a second window → fall back to the in-game overlay.
        card_editor::SetExternal(false);
        card_editor::Toggle();
        return;
    }
    if (g_failed) {                       // no second window available
        card_editor::SetExternal(false);
        card_editor::Toggle();
        return;
    }
    if (g_visible) Hide(); else Show();
}

SDL_Window* Window() { return g_win; }

bool IsVisible() { return g_visible; }

bool HandleEvent(const SDL_Event& e) {
    if (!g_win) return false;
    if (EventWindowID(e) != g_winid) return false;   // not for the editor window

    // Clicking the editor window's X hides it (and does NOT quit the game).
    if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE) {
        Hide();
        return true;
    }
    // Drag-and-drop an image onto the editor window → set the card art.
    // (The caller still owns e.drop.file and frees it.)
    if (e.type == SDL_DROPFILE && e.drop.file)
        card_editor::OnDropFile(e.drop.file);

    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_ctx);
    ImGui_ImplSDL2_ProcessEvent(&e);
    ImGui::SetCurrentContext(prev);
    return true;
}

void Render() {
    if (!g_visible || !g_win || !g_ctx) return;
    // Context switch, swap-interval dance and present all live in one place now,
    // shared with crop_window — see ui/aux_window.hpp.
    auxwin::RenderFrame(g_win, g_glctx, g_ctx, &card_editor::RenderStandalone, "editor");
    // Escape inside that window puts up a confirm prompt (card_editor handles
    // it: the window has its own ImGui context and the game's Escape router
    // never sees the key). Answering "close" raises this, and hiding the SDL
    // window is the one part of it that lives here. Polled AFTER the frame, not
    // during it: Hide() ends the editor's ImGui state, and doing that from
    // inside its own NewFrame/Render pair would tear the context down mid-frame.
    if (card_editor::CloseRequested()) {
        card_editor::ClearCloseRequest();
        Hide();
    }
}

void Shutdown() {
    if (!g_win) return;
    gfx::MakeCurrent(g_win, g_glctx);
    ImGui::SetCurrentContext(g_ctx);
    if (gfx::Native()) gpu::ShutdownWindowUI();
    else ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext(g_ctx);     // shared atlas is owned by the main context, not freed here
    g_ctx = nullptr;
    gfx::DeleteContext(g_glctx);
    g_glctx = nullptr;
    SDL_DestroyWindow(g_win);
    g_win = nullptr;

    if (g_main_ctx) ImGui::SetCurrentContext(g_main_ctx);
    if (g_main_win) gfx::MakeCurrent(g_main_win, g_main_glctx);
}

} // namespace kaidan::editor_window
