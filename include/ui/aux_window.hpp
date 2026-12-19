#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// aux_window.hpp  —  The parts an auxiliary OS window (Card Editor, Artwork
// crop) must get EXACTLY right, factored out so there is one copy of them.
//
// Both of those windows are a second/third SDL window plus their own ImGui
// context, sharing the main window's GL objects and font atlas. crop_window.cpp
// was deliberately written as a near-copy of editor_window.cpp — the two differ
// in creation size, in what they draw and in what closing them means, so most of
// that duplication is the right call and is left alone.
//
// These two pieces are the exception, because they are the ones that must not
// drift:
//
//   RenderFrame  — the swap-interval dance. Both contexts SHARE with the main
//                  one, and on WGL the interval follows the share group, so an
//                  auxiliary window that sets interval 0 and does not put the
//                  previous value back silently turns VSYNC OFF FOR THE MAIN
//                  WINDOW. That is invisible while windowed (DWM paces the
//                  frame anyway) and tears in borderless fullscreen, which is a
//                  miserable thing to track down. crop_window.cpp's own header
//                  already said this "MUST stay identical" between the two —
//                  a rule copy-paste cannot enforce, which is why it lives here
//                  now instead of being restated in a comment twice.
//
//   EventWindowID — pulling the window id out of an SDL_Event. Purely a big
//                  switch over the event union; it was byte-identical in both.
// ─────────────────────────────────────────────────────────────────────────────

#include <SDL.h>

struct ImGuiContext;

namespace kaidan::auxwin {

// Which window an SDL event belongs to, or 0 for events that carry no window.
Uint32 EventWindowID(const SDL_Event& e);

// Draw one frame of an auxiliary window: make its context current, run `body`
// to build the UI, present it, and hand the previous context — and its swap
// interval — back exactly as they were. `body` is the only part that differs
// between the two windows.
//
// `name` labels this window in the `[aux]` log line, and it is not decoration.
// The first version of that counter was a single accumulator shared by every
// auxiliary window, which was enough to prove the Card Editor alone is cheap
// (~0.87ms a frame) but useless the moment Aimer opened the Artwork window as well:
// the line then read ~88ms/s over ~55 frames for TWO windows, and there was no
// way to say which of them the extra was in. Subtracting one from the other put
// Artwork at roughly 2.4ms a frame — against a window that is SMALLER than the
// editor (980x640 vs 1180x760) and draws a fraction as much, which is backwards
// enough that it should not be acted on as if it were a fact.
//
// So the counter now reports per window AND splits the frame into the three
// things it is actually made of, because they have completely different fixes:
//
//   build    ImGui NewFrame + `body` + Render. Our own UI work. If Artwork is
//            heavy HERE, the body is doing something per-frame it should cache.
//   present  glClear + RenderDrawData + SwapWindow. GPU submission. Heavy here
//            means the driver, not us.
//   mkcur    SDL_GL_MakeCurrent INTO this window's context.
//   ival     the swap-interval save + Set(0).
//
// The switch back to main is no longer per window — see EndAuxFrames below — so
// it is reported separately as `[aux] restore`.
//
// MEASURED (Round 147's log), and it settled the question outright:
//
//   [aux] crop   59.0ms/s over 28 frames (avg 2.11ms) build 1.0/0.03ms present 1.7/0.06ms ctx 56.3/2.01ms
//   [aux] editor 22.7ms/s over 28 frames (avg 0.81ms) build 6.1/0.22ms present 2.0/0.07ms ctx 14.6/0.52ms
//
// The Artwork window's own UI costs 0.03ms a frame — SEVEN TIMES LESS than the
// editor's — and its present costs 0.06ms. 95% of its frame is context overhead.
// Whatever makes Artwork feel expensive, it is not what Artwork draws, and no
// amount of optimising that body would have moved the number. (The same split
// also placed the multi-second freeze while the file-open dialog is up squarely
// in `build`, which is exactly where a modal called from inside the body belongs.)
//
// The mkcur/ival split then named it outright:
//
//   [aux] crop   66.9ms/s over 28 frames (avg 2.39ms) build 1.0/0.04ms present 1.8/0.07ms mkcur 63.7/2.27ms ival 0.4/0.01ms
//   [aux] editor 24.3ms/s over 28 frames (avg 0.87ms) build 6.6/0.24ms present 2.1/0.07ms mkcur 8.0/0.28ms ival 7.7/0.28ms
//
// It is `mkcur` — the context switch. Artwork spends 2.27ms of a 2.39ms frame in
// SDL_GL_MakeCurrent, and its swap-interval calls are free (0.01ms) precisely
// because by the time it runs the interval is already 0. So the thing to remove
// is switches, and there were four a frame for two windows: into the editor,
// back to main, into Artwork, back to main.
//
// The bounce through main in the middle buys nothing — app.cpp calls the two
// windows back to back with nothing between them that touches GL — which is what
// EndAuxFrames is for.
void RenderFrame(SDL_Window* win, SDL_GLContext glctx, ImGuiContext* ctx,
                 void (*body)(), const char* name);

// Hand the main window its context and swap interval back.
//
// RenderFrame no longer restores them itself: the first auxiliary window of a
// presented frame saves main's state, each window then switches STRAIGHT into
// the next, and this puts main back once at the end. Four SDL_GL_MakeCurrent
// calls a frame become three, and two interval restores become one.
//
// MUST be called after the last RenderFrame of every presented frame, and before
// anything else touches GL or ImGui — app.cpp calls it immediately after
// crop_window::Render(). A no-op when no auxiliary window drew, so it is safe to
// call unconditionally. Anyone adding a THIRD auxiliary window puts its Render()
// before this call, not after.
void EndAuxFrames();

// The REAL main window / GL context / ImGui context, even while an auxiliary
// window's context is current.
//
// These exist because deferring the restore broke an assumption two other files
// were quietly making. Both editor_window::Create() and crop_window::Create()
// captured "whatever is current" as the main state to share with and return to.
// That was true when every RenderFrame switched back to main before returning;
// it stopped being true the moment it did not. The Artwork window is created
// from inside crop_window::Render(), which now runs with the CARD EDITOR's
// context current — so it would have recorded the editor as its main window and
// made the editor's context current on shutdown, long after app.cpp had reason
// to expect main.
//
// Sharing would still have worked (share groups are transitive), which is what
// makes this the nastiest kind of bug: correct-looking, silent, and only visible
// as a wrong context at teardown. Ask here instead of asking GL.
//
// Before any auxiliary window has drawn, nothing is saved and these return the
// live current values — which are main's, correctly.
SDL_Window*   MainWindow();
SDL_GLContext MainGLContext();
ImGuiContext* MainImGuiContext();

// ── Display scaling, for windows whose size is written as a literal ──────────
// 1.0 at 100%, 1.25 at 125%, and so on. Clamped to [1.0, 3.0]; 1.0 whenever the
// display refuses to say, so a machine that cannot answer behaves exactly as it
// did before this existed.
//
// Round 250 made the game DPI-aware, which is what stopped Windows rendering it
// small and stretching the result. Everything laid out through theme::S() scales
// itself from the window size and needed nothing; the two AUXILIARY windows are
// the exception, because their creation sizes are literals (1180x760, 980x640).
// While the process was unaware those literals were logical units and the
// compositor blew them up — on a 150% display the Card Editor filled most of the
// screen. Afterwards they are real pixels, so on that same display the editor
// would open at two thirds the size it used to, and card_editor::AuxScale derives
// its font sizes from that height, so the text inside would shrink with it.
//
// Multiplying the literals by this puts them back where they were, without the
// stretching. Lives here rather than in either window because both need it and
// neither owns it.
float DisplayScale();

} // namespace kaidan::auxwin
