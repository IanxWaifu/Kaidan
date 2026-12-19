#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// card_editor.hpp  —  In-game card editor (TCG-Editor-style) as a draggable
//                     overlay window.
//
// The editor reproduces the field layout and card anatomy of the standalone
// "TCG Editor": a form on the left feeds a live card preview on the right, and
// the preview is composited from the genuine card-base frames, attribute orbs,
// level/rank pips, and card fonts that live in  assets/cardgen/ .
//
// The WINDOW CHROME (panel, title bar, inputs, buttons) uses Kaidan's own theme
// — crimson/gold, Cinzel — so it matches the rest of the game. Only the rendered
// CARD uses the imported TCG assets.
//
// Lifecycle / wiring (mirrors ui/settings_overlay):
//   • App::Init(), inside the font block, right BEFORE  Fonts->Build():
//         card_editor::LoadFonts();
//   • App::RenderCurrentScreen(), AFTER the active screen's Render() (so it
//     overlays everything, just like settings::Render()):
//         card_editor::Render();
//   • Anywhere you want to open it (e.g. F4 on the main menu):
//         card_editor::Toggle();
//
// It's a normal ImGui window with a title bar, so it is draggable by that bar,
// movable anywhere, and closable — no extra drag code needed.
// ─────────────────────────────────────────────────────────────────────────────

namespace kaidan::card_editor {

// Register the genuine card fonts (assets/cardgen/fonts/*) into the ImGui font
// atlas. MUST be called once during App::Init, after the UI fonts are added and
// BEFORE ImGui's Fonts->Build(), because the atlas is built only once.
void LoadFonts();

// Draw the editor window when open. Call once per frame, AFTER the active
// screen's Render(), so the window layers on top of the game. No-op while the
// editor is shown in its own OS window (see RenderStandalone).
void Render();

// Draw the editor filling the current window, for the dedicated Card Editor OS
// window (which runs its own ImGui context). Called by the editor_window module.
void RenderStandalone();

// Tell the editor it is (or isn't) being shown in its own OS window. While true,
// the in-game Render() is suppressed so it isn't drawn twice.
void SetExternal(bool external);

// Open / close / toggle the editor window. The open state is global so it
// persists across screen changes (the window simply floats over whatever screen
// is active).
void Open();
// Dev screenshot harness only: start with the form scrolled to this offset.
void DevScroll(float y);
// Dev screenshots only: as if the section tab with this title was clicked.
void DevJump(const char* title);
void Close();
void Toggle();
bool IsOpen();

// ── Escape, in the editor's OWN window ───────────────────────────────────────
// That window has its own ImGui context and its own event stream, so the game's
// Escape router never sees the key (editor_window::HandleEvent consumes it).
// RenderStandalone handles it there: the Artwork sub-window first if the
// in-window fallback is up, otherwise a confirm prompt. Answering "close" raises
// this flag; editor_window polls it after rendering and hides the window, which
// is the one thing card_editor cannot do for itself (editor_window owns the
// SDL window, and it already includes this header).
bool CloseRequested();
void ClearCloseRequest();

// ── The "Artwork" crop/position editor ───────────────────────────────────────
// It is normally its OWN OS window (see ui/crop_window.hpp). These let that
// module drive it: ask whether the user has opened it, close it when the window's
// X is clicked, and tell the editor to stop drawing the floating fallback copy.
bool IsCropOpen();
void SetCropOpen(bool open);
void SetCropExternal(bool external);

// Draw the Artwork editor filling the current window, for its dedicated OS window.
void RenderCropStandalone();

// Feed a dropped file path (SDL_DROPFILE) to the editor. If the editor is open
// and the file is an image, it becomes the current card's artwork.
void OnDropFile(const char* path);

} // namespace kaidan::card_editor
