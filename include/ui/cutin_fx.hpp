#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// ui/cutin_fx.hpp  —  the five Extra-Deck summon cut-ins, drawn live.
//
// They used to be sprite sheets (assets/ui/cutins/*_cutin.png): 10-22 MB PNGs
// holding 64-240 small frames each, streamed a frame at a time and drawn
// stretched 3-5x over the mat. Each sheet was exported from a canvas design
// (fusion_summon.html, xyz_summon.html, ritual_summon.dc.html; the design
// pages are kept with the art sources, outside the game's files). This module
// draws the designs instead, ported
// line for line and drawn on the GPU at screen resolution. All five have
// since been redesigned for the game (ritual_final.html, fusion_final.html,
// xyz_final.html, synchro_final.html, link_final.html) and run on its clock
// in seconds. The Ritual's circle lies on the mat, so it is seen through the
// duel view's camera (round in the flat view).
//
// Framing and size are the sheets': Draw takes the rectangle the sheet frame
// was drawn into (anchored on the board's centre by the duel screen). Timing
// is each design's own: Duration() is its run time in seconds.
// ─────────────────────────────────────────────────────────────────────────────

struct ImDrawList;
struct ImDrawCmd;
struct ImVec2;

namespace kaidan::cutin_fx {

enum class Kind { Ritual = 0, Fusion = 1, Xyz = 2, Synchro = 3, Link = 4 };

// How long the cut-in runs: the design's own run time, in seconds.
float Duration(Kind k);

// Compile the shaders now (main thread, GL context current) so the first
// cut-in of a duel does not pay for it. Returns Available().
bool Warm();

// False once the GPU setup has failed: the cut-ins then do not play.
bool Available();
// Benchmark ID of the last composite this frame (Kind + 1), or zero.
int RenderedThisFrame();

// Queue the cut-in at `t` seconds into `dl`, filling p0..p1 (screen pixels):
// the rectangle the sheet's frame used to fill.
void Draw(ImDrawList* dl, Kind k, float t, const ImVec2& p0, const ImVec2& p1);

// Call once a frame while no cut-in is playing: frees the offscreen targets
// a second after the last one ended (at once with `now`, e.g. leaving a duel).
void Idle(bool now = false);

// Free the GPU objects. Call while the GL context is still current.
void Shutdown();

// Dev only: KAIDAN_DEV_CUTIN="kind;param1,param2,...;scale;outprefix" renders
// frames offscreen at `scale` x the design size, at times in seconds on the
// game's clock (a fifth field "full" renders the whole reach; the Ritual uses
// the 3D mat's camera, or the flat view's with KAIDAN_DEV_VIEW=flat), and writes
// <outprefix><param>.rgba (int32 w, int32 h, premultiplied RGBA bytes, top
// row first). Queue DevDumpCallback on any draw list while pending.
bool DevDumpPending();
void DevDumpCallback(const ImDrawList* dl, const ImDrawCmd* cmd);

} // namespace kaidan::cutin_fx
