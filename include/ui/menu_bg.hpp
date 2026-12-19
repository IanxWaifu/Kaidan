#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// ui/menu_bg.hpp  —  the main-menu background, drawn live.
//
// The "main_menu" background used to be a video: a render of the design
// piece menu_bg_2x.html, kept with the art sources (glowing cracks and rising
// embers on a 16-second loop), compressed to a 376 KB WebM. Compression and
// the 1080p frame cost it its fine lines and soft glows (blocks, banding).
//
// This draws the same piece directly, from the same algorithm: the layout is
// generated with the design's own code path and a seeded generator, and the
// backdrop, cracks and embers are drawn on the GPU at whatever size the window
// is. Nothing is decoded and almost nothing runs on the CPU per frame — the
// pulsing and the ember motion are computed on the GPU from the loop phase.
//
// Draw() queues it into a draw list (as a draw-list callback), so it lands in
// the same place in the frame a background AddImage would.
// ─────────────────────────────────────────────────────────────────────────────
#include <string_view>

struct ImDrawList;
struct ImDrawData;
struct ImVec2;

namespace kaidan::menu_bg {

// The built-in background choice this module draws. It is listed in Settings ->
// Background with the video clips but needs no file in assets/background/.
inline constexpr const char* kLiveName = "main_menu";

// Is this background choice (a path from Settings -> Background) the built-in
// one this module draws? Only an exact "main_menu" (with or without an
// extension) counts, so a clip such as main_menu_video.webm plays as
// the video it is.
bool IsLive(std::string_view video_path);

// False once the GPU setup has failed (the background is then left black).
bool Available();

// True only after the opaque live renderer has successfully initialized.
bool CoversWindow();
// Inspect the final command stream before deciding whether to clear the drawable.
bool ReplacesClear(const ImDrawData* data, int width, int height);

// Queue the background into `dl`, filling p0..p1 (screen pixels).
void Draw(ImDrawList* dl, const ImVec2& p0, const ImVec2& p1);

// Free the GPU objects. Call while the GL context is still current.
void Shutdown();

} // namespace kaidan::menu_bg
