#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// textures.hpp  —  Loads card-art images as OpenGL textures, cached by card id.
//
// Looks in Expansions/pics/ for <id>.png (also .jpg/.jpeg/.bmp). Decoding uses
// SDL2_image; the result is uploaded to an OpenGL texture and cached so each
// image loads once. Returns an ImTextureID usable directly with ImGui::Image.
// ─────────────────────────────────────────────────────────────────────────────

#include <cstdint>
#include <cstddef>   // size_t
#include "imgui.h"
#include <string>

namespace kaidan::textures {

// Initialise SDL2_image. Call once at startup. Returns false if it fails
// (cards then just render without art).
bool Init();

// Free all cached textures and shut down SDL2_image.
void Shutdown();

// Call at the start of each window's frame.
//
// `primary` MUST be false for an auxiliary window (the Card Editor, the Artwork
// crop). Both of those render a second ImGui frame through
// aux_window::RenderFrame, which calls this again with a DIFFERENT ImGui context
// current — and almost everything here is per-PRESENTED-FRAME state, not
// per-window:
//
//   • the frame counter drives every cache's idle sweep and its
//     "drawn this frame" test. Advancing it twice per presented frame halves
//     every timeout the caches were tuned against.
//   • the pre-filtered variant cache is purged when the window HEIGHT changes,
//     because a resize moves every card into a new size bucket. With two windows
//     of different heights alternating, that test is true on EVERY call, so the
//     whole variant cache was destroyed and rebuilt twice a frame for as long as
//     the editor stayed open. That is the card editor's CPU spike.
//
// What an auxiliary window legitimately needs is its own upload budget, so its
// textures are not starved by whatever the main window already spent, and a turn
// of the upload pump so they actually arrive. That is all `primary=false` does.
void BeginFrame(bool primary = true);

// Get the texture for a card id, loading it on first request.
// Returns 0 (no texture) if the image file doesn't exist or fails to load.
// out_w / out_h receive the pixel dimensions when available.
ImTextureID Get(uint32_t card_id, int* out_w = nullptr, int* out_h = nullptr);

// Absolute-or-relative path to a card's picture on disk, or "" if there is none.
//
// The same lookup Get() uses — the pre-built path index across Expansions/pics,
// pics/ and repositories/ — exposed because the Card Editor needs the PATH rather
// than a texture: it points its art field at the file, and for a picture that
// turns out to be a full card render it crops the illustration back out of the
// frame. Cheap after the first call (one hash probe); the first call may build
// the index.
std::string CardArtPath(uint32_t card_id);

// ── Close-up arts ────────────────────────────────────────────────────────────
// Optional transparent "close-up" artwork that hovers above a monster on the
// field. Keyed by card passcode, exactly like Get(), but loaded from Closeup/
// folders instead of pics/:
//     expansions/Closeup/<id>.png      ← checked FIRST
//     Closeup/<id>.png                 ← a top-level folder, if present
//     repositories/<repo>/Closeup/<id>.png
// First hit wins, so if a repo ships a close-up for an id the expansions folder
// already covers, the repo's copy is NOT loaded.
//
// A very thin purple outline is traced onto the artwork's own alpha edge (not
// the image's bounding box) once, at decode time, and baked into the texture —
// so drawing a close-up costs exactly one textured quad.
//
// ASYNC ONLY: this never decodes on the render thread. The first call for an id
// queues the work and returns 0; once resident, every later call returns the
// texture. Most cards have no close-up at all — those are marked as a permanent
// miss after one cheap lookup and return 0 forever, so calling this per card per
// frame is safe. out_w / out_h receive the texture size (which INCLUDES the few
// pixels of outline padding) when available.
ImTextureID GetCloseup(uint32_t card_id, int* out_w = nullptr, int* out_h = nullptr);

// ── Named UI sprites (game overlay icons) ────────────────────────────────────
// Loads UI textures (chain-link numbers, card back, activation circle, attack
// sword, limited/forbidden marks, negation icon, equip/target icons, …) from
// assets/ui/<name>.png. Cached by name; missing files return 0. These are the
// EdoPro-style game sprites, separate from card art. `name` is the filename
// without extension, e.g. GetUI("attack"), GetUI("chain"), GetUI("act").
ImTextureID GetUI(const char* name, int* out_w = nullptr, int* out_h = nullptr);

// GetUI, but pre-filtered for how small it is about to be drawn.
//
// `want_h` is the pixel HEIGHT the caller is about to draw the sprite at. If the
// source is more than ~1.6x taller than that, this returns a cached copy that
// was box-filtered down to roughly that height ONCE, at load time, instead of
// making the sampler shrink the full-resolution image on every frame.
//
// That distinction is the entire point. GL_LINEAR reads four texels however far
// a texture is being minified, so a 480x700 card back drawn into a ~157px hand
// card samples 4 of the ~19 source texels under each pixel and throws the rest
// away — and WHICH four shifts as the card moves, which is what the crawling
// shimmer on the arced hands actually is. Three separate attempts at mipmapping
// failed to fix it because the sampler never read the levels it was given; this
// does not ask the sampler for anything. The image it receives is already the
// right size.
//
// Safe to call from anywhere, at any size:
//   • want_h at or near the source height → the plain full-resolution texture,
//     byte-identical to GetUI. Large previews are never softened.
//   • sprite missing, decode failed, or the per-frame upload budget is spent →
//     the full-resolution texture. The variant is a quality improvement, never
//     a prerequisite for something appearing.
//   • want_h is bucketed to 64px steps, so a window resize reuses one variant
//     across a range of sizes rather than rebuilding every frame.
//
// out_w/out_h report the dimensions of whichever texture is returned, so
// aspect-preserving callers stay correct either way.
ImTextureID GetUIScaled(const char* name, int want_h,
                        int* out_w = nullptr, int* out_h = nullptr);

// GetUIScaled for line work (card backs, icons, buttons, lettering): finely shrunk and kept half
// as large again as it is drawn, so it stays crisp at every size. draw_h is the height the whole
// picture is about to be drawn at, a sheet's too. Small copies only: leave big paintings to
// GetUIScaled.
ImTextureID GetUICrisp(const char* name, float draw_h,
                       int* out_w = nullptr, int* out_h = nullptr);

// Get, but pre-filtered for how small the card is about to be drawn.
//
// The card-art counterpart of GetUIScaled, with identical semantics: pass the
// pixel HEIGHT you are about to draw at, and if the illustration is more than
// ~1.6x taller than that you get a copy box-filtered down to roughly that size
// once, at load, rather than making the sampler shrink the full image every
// frame. Ask for a large height — the previewer, a close-up — and you get the
// untouched original back.
//
// Worth having for the same reason the card back was: a 512x745 illustration in
// a ~157px hand card is a ~4.7x reduction, and with MD Hands those cards are
// drawn ROTATED, so the four texels a linear fetch reads are four out of about
// twenty and which four shifts as the arc tilts. That is what reads as crawling
// or jagged edges on a fanned hand.
//
// Variants are keyed on (card id, height bucket) and are dropped by
// Invalidate(card_id) alongside the full-size entry they were filtered from, so
// editing a card's art cannot leave a stale small copy behind.
ImTextureID GetScaled(uint32_t card_id, int want_h,
                      int* out_w = nullptr, int* out_h = nullptr);

// ── Thumbnails: the small variant only, backed by a cache on disk ────────────
//
// GetScaled, minus the full-size art. GetScaled starts by calling Get(), which
// queues a megapixel decode and a ~3.9MB upload for the card — right for the
// duel, where the same card is about to be shown large, and pure waste for a
// list that draws each card 70 pixels tall and scrolls past hundreds of them.
// GetThumb asks for the pre-filtered variant and nothing else.
//
// The variant comes from cache/thumbs/<id>_<bucket>.kth when a valid file is
// there (a read and an inflate, no image decode) and is otherwise built on a
// dedicated worker and stored for next time. Each file records a fingerprint of
// the artwork it was made from, so replacing a picture invalidates its
// thumbnails by itself; Invalidate(card_id) also deletes them.
//
// Same height buckets and the same cache as GetScaled — the two serve each
// other's results. Returns 0 while the thumbnail is on its way (draw a
// placeholder); never blocks, never decodes or reads a file on the calling
// thread.
//
//   • want_h above 512, or before Init → behaves exactly like GetScaled.
//   • The full-size art already resident → GetScaled's instant GPU variant.
//   • No thumbnail can exist (no art file, or art no taller than the bucket) →
//     falls back to Get(), so the "unknown card" face still appears.
//
// out_fade, when given, receives the alpha to draw with: 1 for a thumbnail that
// was ready within a frame or two of first being drawn (the normal case once the
// disk cache is warm — it should simply appear), easing 0→1 over ~160ms for one
// that kept its placeholder on screen for longer. Use it in place of ArtFade for
// anything drawn through GetThumb.
ImTextureID GetThumb(uint32_t card_id, int want_h,
                     int* out_w = nullptr, int* out_h = nullptr,
                     float* out_fade = nullptr);

// Ask for a thumbnail ahead of need — rows just outside a scrolling list. Cheap
// enough to call every frame for every such row: one hash probe once it is
// resident or in flight, and calling it is also what keeps a not-yet-visible
// thumbnail from idling out. New requests are capped per frame and in total, and
// a request nobody repeats for ~300ms is dropped from the queue, so a fast fling
// cannot bury what is on screen under what it passed.
void PreloadThumbAsync(uint32_t card_id, int want_h);

// A resident thumbnail of this card at ANY size (largest first), or 0. Pure
// probe: never loads, never queues. For showing something immediately in a
// larger box while the full-size art is still on its way.
ImTextureID PeekThumb(uint32_t card_id, int* out_w = nullptr, int* out_h = nullptr);

// Make sure the DISK cache holds a thumbnail at this height for each of these
// cards, in the background, at the lowest priority the pipeline has: one worker,
// only while no real request is waiting, pausing between items. Nothing is
// uploaded — this only prepares files, so that scrolling afterwards is all cache
// hits. Each call REPLACES the previous list (so a new search cancels the old
// warm-up); pass count 0 to cancel. At most the first 4000 ids are taken.
void WarmThumbCache(const uint32_t* ids, size_t count, int want_h);

// Disk-cache hits and misses so far this session, and the thumbnails currently
// resident with their GPU bytes. The same numbers the "[perf] thumbs" log line
// prints; any pointer may be null.
void ThumbCacheStats(unsigned* out_hits, unsigned* out_misses,
                     int* out_live, size_t* out_live_bytes);

// How many pre-filtered card variants are live, and how many bytes of GPU
// texture they hold. Reported once a second in the [perf] log line so this can
// be answered with a measurement instead of an argument.
void ScaledCacheStats(int* out_count, size_t* out_bytes);

// How many full-size card arts and close-up arts are resident, and their GPU
// bytes. Both caches are now swept: an entry nobody has drawn for ~30 seconds is
// freed (and sooner once they are over their soft cap), so a long deck-editor
// session settles instead of growing until the process exits. Reported in the
// same per-second [perf] line.
void ArtCacheStats(int* out_cards, size_t* out_card_bytes,
                   int* out_cu, size_t* out_cu_bytes);

// Resident named sprites and their GPU bytes. This is where the summon cut-in
// sheets live — by far the largest textures in the program — so it is the number
// that moves when summon animations are turned on or off.
void UiCacheStats(int* out_count, size_t* out_bytes);

// The `top` biggest resident UI textures as one "name 24.8MB, name 5.6MB" string,
// for the [perf] mem line. Valid until the next call.
const char* UiCacheTopString(int top);


// ── Background preload for card art ─────────────────────────────────────────
// Queue a card's art to load WITHOUT touching the render thread: the file is
// resolved + decoded on a background worker pool, then streamed to the GPU a
// few MB per frame, landing in the normal Get() cache. Callers keep calling
// Get(id) — it returns 0 until the preload completes, then the texture.
// Safe to call for an already-cached or already-queued id (no-op). Use this to
// warm a whole deck's art (deck load, duel start, screen entry) so the cards
// draw with their art already resident instead of popping in one by one.
void PreloadCardAsync(uint32_t card_id);

// Which of the two Link card designs this card's picture is: 0 Kaidan's own (red arrows),
// 1 the proxy one (orange arrows, a little larger and placed a little differently), -1 not
// looked at yet. The picture is looked at once, off the render thread. marks: the Link
// Arrows printed on it, in the core's bits.
int LinkDesign(uint32_t card_id, uint32_t marks);

// Queue the pre-filtered copy GetScaled(card_id, want_h) will want, ahead of
// the first draw at that size. A card flying into the hand asks for its
// resting size here, so the copy is ready when it lands instead of replacing
// the unfiltered art a few frames after (a visible one-off settle on the
// first duel of a session). No-op if it is ready, queued, or not needed.
void PreloadScaledCard(uint32_t card_id, int want_h);

// GetScaled for a card that is sitting still where the eye rests on it (a
// hand card): never hands back a stand-in that will be swapped later. If the
// finished copy is not ready it is built on the spot (one decode, a few ms),
// outside the variant budget. The art itself still fades in if it has not
// loaded at all. PreloadScaledCard ahead of time keeps that build rare.
ImTextureID GetScaledFinal(uint32_t card_id, int want_h, int* out_w, int* out_h);

// 0..1 fade-in factor for a card whose art has just streamed in: 0 on the frame
// it became resident, easing to 1 over ~160ms, and 1 forever after (and for art
// that was already loaded). Multiply the image alpha by this so late art blends
// in over its placeholder instead of popping.
float ArtFade(uint32_t card_id);

// ── Background preload for large UI sprites (combat FX sheets, …) ───────────
// Queues a UI sprite to be loaded WITHOUT blocking the render thread: the image
// is decoded on a background worker thread, then streamed to the GPU a few MB
// per frame (inside BeginFrame), so even a several-thousand-pixel sprite sheet
// arrives without a single dropped frame. Once complete it lands in the normal
// GetUI cache, so callers just keep calling GetUI(name) — it returns 0 until
// the preload finishes, then the texture. Safe to call for an already-cached or
// already-queued name (no-op). Missing files are marked failed like GetUI does.
// `urgent` puts the job at the FRONT of the decode and upload queues, for a
// sprite the screen cannot do without (the menu's wordmark): queued behind a
// duel's worth of card art it arrived seconds late.
void PreloadUIAsync(const char* name, bool urgent = false);
// Actor badges 0..2, card type badges 3..5. UVs include the standalone fallback.
// px = the whole pixels it is drawn across; start it on a whole pixel too.
ImTextureID LogBadge(int index, int px, ImVec2& uv0, ImVec2& uv1);

// ── Release a named UI sprite ────────────────────────────────────────────────
// Deletes the GL texture behind GetUI(name) and forgets the cache entry, so the
// memory goes back to the driver and the next GetUI/PreloadUIAsync for that name
// loads it again from scratch.
//
// Exists for the handful of sprites that are enormous and only wanted on one
// screen, such as the combat FX sheets. Everything else
// is small enough that caching it for the life of the process is the right call,
// so this is a deliberate, targeted release rather than a general eviction
// policy: nothing is ever dropped unless a caller names it.
//
// Safe to call for a name that was never loaded (no-op). A name currently being
// preloaded in the background is left alone — the in-flight job still publishes,
// and the caller is free to release it again afterwards.
// NOTE: both of these QUEUE the release; the textures are actually freed at the
// top of the next frame (see BeginFrame). Screens call them from OnExit, which
// runs mid-frame with draw commands for those very textures already recorded —
// freeing on the spot would let end-of-frame rendering bind a dead GL name, or
// let a later glGenTextures in the same frame recycle it under an existing draw
// command. Calling either one twice in a frame is harmless.
void ReleaseUI(const char* name);

// True while a named sprite is queued for (or mid-) async load. Distinguishes
// "not ready yet" from "no such file" when GetUI returns 0 — use it to hold a
// fallback back rather than flashing it during a warm-up.
bool UiLoading(const char* name);

// Queue a GL texture created outside this module for deletion at the top of the
// next frame. Same reasoning as ReleaseUI's deferral — for systems that own their
// own textures (the video player) but free them from a mid-frame OnExit.
void DeferDeleteTexture(unsigned int gl_id);

// ReleaseUI for a whole family of sprites: releases everything whose name starts
// with `prefix` (e.g. "field/"). Scaled "@bucket" variants go with their parents.
// Sprites still mid-preload are left alone, exactly as ReleaseUI leaves them.
void ReleaseUIPrefix(const char* prefix);

// ── Skin sprites (UI chrome: buttons, frames, tabs, ornaments, backgrounds) ──
// Loads themeable skin textures from assets/skin/<name>.(png|gif|...), where
// `name` is a sub-path without extension, e.g. GetSkin("buttons/btn_primary_normal"),
// GetSkin("frames/frame_panel"), GetSkin("textures/bg_main"). Cached like GetUI;
// missing files return 0 so callers can fall back to flat drawing.
ImTextureID GetSkin(const char* name, int* out_w = nullptr, int* out_h = nullptr);

// ── Card-art cache invalidation ──────────────────────────────────────────────
// Drop the cached art texture for a card id so the next Get() reloads it from
// disk (call after writing/overwriting Expansions/pics/<id>.*). Pass 0 to drop
// ALL cached card-art textures.
void Invalidate(uint32_t card_id);

// ── Arbitrary image file → texture (cached by full path) ─────────────────────
// Loads any image from a relative or absolute path (png/jpg/jpeg/bmp) and caches
// it keyed by the path string. Used by the card editor for the card-frame /
// attribute / pip assets under assets/cardgen/ AND for the user's chosen artwork.
// Pass force_reload=true to drop the cached copy and re-read from disk (e.g. when
// the user overwrites the same art file). Returns 0 if the file can't be loaded.
ImTextureID GetExternal(const char* path, int* out_w = nullptr, int* out_h = nullptr,
                        bool force_reload = false);

// Queue the same load on a worker thread instead of doing it inline.
//
// GetExternal is synchronous, and for the card editor's assets that is a real
// cost: `assets/cardgen/frames/effect.png` is 813x1185, and Aimer's log shows the
// first draw after the editor opens paying `[tex] SYNC load 14.1ms` for it — the
// only synchronous load left in a whole session, and the reason the editor's
// first measured second reads 44.7ms/s against a 27ms/s steady state.
//
// Called at the moment the editor is OPENED, several frames before it first
// draws, so the decode lands off-thread and the first GetExternal is a cache hit.
// It is a no-op for a path that is already resident, already a permanent miss, or
// already queued, so calling it speculatively costs nothing.
//
// This is strictly a head start, not a replacement: if the job has not published
// by the time something actually draws the image, GetExternal returns 0 for those
// frames rather than loading it a second time (a double load would leak the first
// texture — see the pending check there). Every caller already handles 0, because
// GetExternal has always been able to return it when the per-frame sync budget is
// spent.
void PreloadExternalAsync(const char* path);

// A Field Spell's ARTWORK, never its card frame: the picture in a `field` folder
// (pics/field/<code>) when there is one, otherwise the card's own picture with
// uv0..uv1 set to its art box. A picture that is not a framed card is used whole.
// 0 until it has loaded.
ImTextureID GetFieldArt(uint32_t card_id, int* out_w, int* out_h, ImVec2* uv0, ImVec2* uv1);
// The colour of that picture as a light, 0-255 each: worked out once per card on a worker.
// False until it is known, or when there is no picture.
bool FieldTone(uint32_t card_id, float rgb[3]);

// Is this path resident RIGHT NOW, with a usable texture? Pure cache probe: it
// never loads, never queues, never evicts, and never charges a budget.
//
// For callers that can show something else while an image is still arriving. The
// card editor uses it to keep drawing the PREVIOUS frame base for the frame or
// two after you change a card's type, instead of blanking — GetExternal returning
// 0 means "not yet", and without a probe the only way to find that out is to ask
// for a load you did not want.
bool HasExternal(const char* path);

// GetExternal, but for a caller that cannot accept "not yet".
//
// GetExternal can return 0 for two good reasons — the per-frame sync budget is
// spent, or a worker is already decoding this path — and every on-screen caller
// handles that by drawing nothing for a frame. ExportPng cannot: it renders once,
// into an FBO, and a 0 there is a card exported with no frame base. It used to be
// safe by accident (nothing else could be loading these paths); the moment the
// editor started prewarming them asynchronously, its pre-warm calls could hit the
// pending check and hand back 0 for the very assets it was making sure of.
//
// So this one ignores both gates and loads on the spot. Only for one-shot,
// offscreen, must-succeed work — never in a per-frame path, where those gates are
// the entire reason frames stay smooth.
ImTextureID GetExternalNow(const char* path, int* out_w = nullptr, int* out_h = nullptr);
// GetUICrisp for a file outside assets/ui.
ImTextureID GetExternalCrisp(const char* path, float draw_h, int* out_w = nullptr, int* out_h = nullptr);

// Free every external image that was not drawn in the frame before — for a
// window that has just closed (the Card Editor's frames, orbs and artwork, the
// Settings background picker). They otherwise stay resident, up to the 96 MB
// external budget, until something else needs the room. Whatever is still on
// screen (the menu or duel background) was drawn last frame and is kept.
// Deferred to the next BeginFrame, like every release.
void TrimExternal();

// ── Per-stage cost of the streaming texture loader ───────────────────────────
//
// Why this exists, so the next person does not have to re-derive it.
//
// Round 121 fixed the background video's upload stall with a PBO ring, and the
// log after it is unambiguous about what it fixed: the worst single video upload
// fell from 63.76ms to 5.05ms, and not one frame spike is dominated by a video
// upload any more. What is left, in that same log, is 17 frame spikes >=10ms of
// which **8 are GPU-side** — gpu_worst between 8.17ms and 43.53ms while the CPU
// averaged 1-4ms, so the render thread was blocked waiting on the GPU rather
// than doing work of its own.
//
// The obvious suspect is this loader, because it is the only other thing in the
// process that hands the driver megabytes at a time. But the [perf] line cannot
// currently test that: `tex art=12/21MB` is how much art is RESIDENT, not how
// much was uploaded in that second, and PumpAsyncUploads measures its own
// transfer time only to feed the adaptive budget and then throws the number
// away. So the correlation between "spiky window" and "loader busy" is currently
// unmeasurable, and acting on it would be exactly the reasoning-only change this
// project has learned not to make.
//
// Hence these counters, split the same way video.hpp's are, because the two
// halves point at different fixes:
//
//   xfer_*  — the glTexSubImage2D slices. High here is the same problem the
//             video path had, and the same fix applies: stage through a PBO.
//   alloc_* — glTexImage2D with a null pointer (which commits the WHOLE texture,
//             12-16MB for a field mat) plus the glGetError check around it.
//             PumpAsyncUploads already suspects this one — it deliberately
//             excludes it from the budget clock, see the comment there — but has
//             never actually timed it. High here is NOT a PBO problem; it is an
//             allocation-scheduling one, and the fix would be to commit big
//             textures ahead of when they are needed instead of on demand.
//
// A third outcome is live too: both readings small on the very windows that
// spiked, which would clear the loader entirely and move the search to the draw
// path. That is a real result and the reason to measure rather than assume.
//
// Times are milliseconds accumulated since the last TakeUploadStats().
struct UploadStats {
    double   xfer_ms     = 0;   // glTexSubImage2D slices
    double   xfer_worst  = 0;   // worst single frame's slices, same window
    double   alloc_ms    = 0;   // glTexImage2D(null) + GlUploadOk's glGetError
    double   alloc_worst = 0;   // worst single allocation
    unsigned slices      = 0;   // slice uploads performed
    unsigned allocs      = 0;   // textures committed
    size_t   bytes       = 0;   // pixel bytes transferred
    size_t   budget      = 0;   // adaptive per-frame allowance at window end
    // Round 124. Everything above is the ASYNC streamer. These three are the
    // paths that bypass it entirely — IMG_Load plus an upload, on the render
    // thread, inside the frame. See LoadAndUploadSync in textures.cpp for why
    // they are suspected and what the readings decide. Any single load over a
    // few milliseconds also names its file in the log.
    double   sync_ms     = 0;   // IMG_Load + UploadSurface, synchronous
    double   sync_worst  = 0;
    unsigned syncs       = 0;
};

// Read the accumulated stats and reset them. Called once per [perf] window.
UploadStats TakeUploadStats();

// Decoded bytes currently held by the async pipeline: jobs that have finished
// decoding and are waiting to upload, plus the estimate charged against a job
// still decoding. Without it a large sprite in flight appeared nowhere in the
// cache totals. Reported alongside the caches so a
// memory reading can be told apart from a memory leak.
size_t PendingDecodeBytes();

} // namespace kaidan::textures
