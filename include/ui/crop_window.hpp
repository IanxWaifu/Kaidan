#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// crop_window.hpp — the Card Editor's "Artwork" crop/position editor in its OWN
// OS window.
//
// Same construction as ui/editor_window.hpp, and for the same reason: the game's
// screens draw in absolute (0,0)-origin coordinates, so multi-viewport ImGui is
// off the table. This opens a third SDL window with its own GL context (created
// shared with the main one, so the art textures the editor already uploaded are
// usable here) and its own ImGui context sharing the main font atlas.
//
// Ownership of the OPEN STATE stays with card_editor — the "Adjust/Crop" button
// sets it, the footer's Done clears it. Sync() reads that flag once a frame and
// shows or hides the window to match, so nothing else has to know this module
// exists beyond the four calls wired into app.cpp.
//
// Wiring in app.cpp (all four alongside the editor_window ones):
//   • event pump:   if (crop_window::HandleEvent(e)) continue;
//   • each frame, after editor_window::Render():  crop_window::Render();
//   • on shutdown:  crop_window::Shutdown();
// ─────────────────────────────────────────────────────────────────────────────

union SDL_Event;
struct SDL_Window;

namespace kaidan::crop_window {

// Show/hide to match card_editor::IsCropOpen(), creating the window on first
// need. Called from Render(), so app.cpp does not have to call it separately.
void Sync();

// Is the Artwork window currently visible?
bool IsVisible();

// This window's SDL handle, or nullptr before it has ever been created. Mirrors
// editor_window::Window(). app.cpp asks both of them whether an auxiliary window
// holds the OS input focus, because that decides how fast the whole loop runs —
// see the pacing block there.
SDL_Window* Window();

// Route an SDL event. Returns true if it belonged to this window.
bool HandleEvent(const SDL_Event& e);

// Draw this window for the frame. No-op while hidden. Restores the previously
// current GL/ImGui context before returning.
void Render();

// Destroy the window/context. Call once before ImGui/SDL teardown.
void Shutdown();

} // namespace kaidan::crop_window
