#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// editor_window.hpp — the Card Editor in its OWN OS window.
//
// Multi-viewport ImGui can't be used here (the game's screens draw in absolute
// (0,0)-origin coordinates, which multi-viewport breaks). Instead this module
// opens a *second* SDL window with its own GL context and its own ImGui context.
// The second GL context is created shared with the main one, so card-frame and
// art textures uploaded by the game are usable here; the second ImGui context
// shares the main font atlas, so every font (Cinzel + the card fonts) just works.
//
// The main game window and its render loop are left completely untouched.
//
// Wiring in app.cpp:
//   • event pump:   if (editor_window::HandleEvent(e)) continue; // it was ours
//   • after the main EndFrame():  editor_window::Render();
//   • F4 key:       editor_window::Toggle();
//   • on shutdown:  editor_window::Shutdown();
// ─────────────────────────────────────────────────────────────────────────────

union SDL_Event;
struct SDL_Window;

namespace kaidan::editor_window {

// Show the Card Editor window (creating it on first use), or hide it if already
// shown. Falls back to the in-game overlay if the second window can't be created.
void Toggle();

// Keep the editor floating above the game window, or not. Safe to call before the
// window exists — the preference is remembered and applied on create.
//
// NOT currently called: the editor stays pinned at all times, which is what you
// want. Un-pinning it was tried as a fullscreen flicker fix and was the WRONG
// lever — the flicker came from Windows' Fullscreen Optimizations re-triggering on
// Z-order changes, which App now dodges by sizing the fullscreen window 1px taller
// than the display (see App::ToggleFullscreen). Kept as an escape hatch in case a
// driver still misbehaves with a pinned window over a fullscreen one.
void SetAlwaysOnTop(bool on);

// The editor's own SDL window, or nullptr while it has never been created (or
// the editor fell back to the in-game overlay). Used by ui/crop_window to make
// the Artwork window an OWNED window of this one, so it can never be buried by it.
SDL_Window* Window();

// Is the dedicated editor window currently visible?
bool IsVisible();

// Route an SDL event. Returns true if the event belonged to the editor window
// (and was handled here), so the caller should not feed it to the main context.
bool HandleEvent(const SDL_Event& e);

// Render the editor window for this frame. Safe to call every frame; does
// nothing while the window is hidden. Restores the main GL/ImGui context after.
void Render();

// Destroy the window/contexts. Call once before ImGui/SDL teardown.
void Shutdown();

} // namespace kaidan::editor_window
