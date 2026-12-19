#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// video.hpp  —  Looping WebM (VP8/VP9) video background player.
//
// Decodes a .webm on the MAIN THREAD (one paced frame at a time) and exposes the
// current frame as an OpenGL texture for ImGui to draw as a full-window
// background. Designed for short, silent, looping clips (e.g. a menu backdrop) —
// audio tracks are ignored.
//
// Build-optional: when the engine is compiled WITHOUT FFmpeg (the macro
// KAIDAN_HAVE_FFMPEG is not defined), every method is a safe no-op — Open()
// returns false and Texture() returns 0 — so callers transparently fall back to
// their static background. Supported() reports whether decoding is compiled in.
//
// The header intentionally pulls in no FFmpeg/GL headers (all of that lives
// behind an opaque Impl), so it's cheap to include widely.
// ─────────────────────────────────────────────────────────────────────────────

#include "imgui.h"
#include <memory>
#include <string>

namespace kaidan::video {

class VideoPlayer {
public:
    VideoPlayer();
    ~VideoPlayer();
    VideoPlayer(const VideoPlayer&)            = delete;
    VideoPlayer& operator=(const VideoPlayer&) = delete;

    // Open a video file (e.g. an absolute or assets-relative .webm path).
    // Returns true on success. Re-opening closes any previous clip first.
    bool Open(const std::string& path);
    bool IsOpen() const;
    void Close();

    // Advance playback by `dt` wall-clock seconds. Decodes and uploads frames as
    // their presentation time arrives, and seamlessly loops at end-of-stream.
    // Call once per frame, before drawing Texture().
    void Update(float dt);

    ImTextureID Texture() const;  // 0 until the first frame is decoded
    int Width()  const;
    int Height() const;

    // True if video decoding was compiled into this build.
    static bool Supported();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ── Per-stage cost of the background-video pipeline ──────────────────────────
//
// Aimer reported the GPU graph jumping ~4% every second or two with ANY video
// background on, and sitting flat with a static image — a periodic spike, not a
// steady extra load. The clip itself already rules out the obvious suspects:
// the old main_menu.webm clip was 16s of 720p30 VP9 at 188 kbps with exactly
// ONE keyframe in the whole file, so neither loop boundaries (16s apart) nor
// keyframe decodes (there are none to hit) can be producing a 1-2s cadence, and
// at that bitrate the decode itself is a rounding error.
//
// That leaves the upload, which is the one thing here that is genuinely large:
// 1280*720*3 = 2.76 MB pushed with glTexSubImage2D 30 times a second, ~83 MB/s
// sustained. Two mechanisms could turn that into a PERIODIC spike rather than a
// flat cost, and they want opposite fixes:
//
//   1. Driver stalls. glTexSubImage2D straight from client memory into a texture
//      the GPU is still reading forces the driver to either block or stage a
//      copy. Staging pools fill at a rate set by bytes/second, and a ~64-128 MB
//      pool at 83 MB/s fills in roughly the 1-2s Aimer is seeing. Fix would be a
//      PBO ring so the upload becomes an async DMA.
//   2. Format expansion. No GPU stores RGB8 natively, so GL_RGB uploads make the
//      driver expand every 3-byte pixel to 4 bytes on the CPU during the call.
//      Fix would be going back to RGBA (the RGB24 switch was itself a past
//      reasoning-only change made to save bytes).
//
// Rather than guess between them — the project rule, and the thing that has
// worked every time — these counters measure each stage separately. A periodic
// multi-millisecond jump in up_worst is suspect 1; a steadily high up_ms with a
// flat worst is suspect 2; a jump in dec_ms would mean the decoder after all.
//
// OUTCOME (Round 121). Both suspects were real and both are now fixed, and these
// counters are what proved each one:
//
//   Suspect 2 first. cvt_ms was 110.9ms per SECOND — swscale, more than half the
//   whole pipeline. Replaced with a GPU YUV->RGB pass into an FBO, so the planes
//   upload at 1.5 bytes/pixel instead of 3 and the conversion happens in VRAM.
//   cvt_ms is now a flat 0.00 in every window, and the clip plays at native 1080p
//   rather than the downscaled 720p that comment above describes.
//
//   Suspect 1 next, and it was the periodic spike Aimer originally reported.
//   up_worst was reaching 63.76ms on a single upload — the whole of a 65ms frame.
//   The planes now stage through a PBO ring (3 slots x 3 planes, mapped
//   unsynchronised), which turns the texture write into a GPU-side copy queued
//   behind the pending work instead of a call that blocks on it. up_worst's
//   ceiling across a full session fell to 5.05ms, and no frame spike in the log
//   after it is dominated by a video upload.
//
// What these counters still earn their keep for: up_ms went slightly UP at the
// median (7.7 -> 9.9 ms/s) because the PBO path adds a memcpy the direct path did
// not pay. That is the expected trade and it is visible here rather than being
// argued about — if it ever grows enough to matter, the answer is persistent
// mapped buffers (GL_ARB_buffer_storage), not more staging.
//
// Times are milliseconds accumulated since the last TakeStats(). Safe to call in
// a build without FFmpeg — everything simply reads zero.
struct Stats {
    double   dec_ms    = 0;   // avcodec_receive_frame + packet feeding
    double   cvt_ms    = 0;   // sws_scale (colour convert + downscale)
    double   up_ms     = 0;   // glTexSubImage2D (driver-side upload cost)
    double   dec_worst = 0;   // worst single occurrence of each, same window
    double   cvt_worst = 0;
    double   up_worst  = 0;
    unsigned frames    = 0;   // frames decoded in the window
    unsigned uploads   = 0;   // texture uploads actually performed
    // Round 123. up_ms brackets the whole upload — map, memcpy and the driver's
    // own copy — so a slow one could be any of the three, and they want
    // different fixes. These two say which:
    //   map_worst large  -> the ring mapped a slot the GPU was still reading.
    //   direct nonzero   -> the ring ran out of free slots and fell back to a
    //                       plain glTexSubImage2D for that frame, which is the
    //                       cheap bad option rather than the expensive one.
    double   map_ms    = 0;   // glMapBufferRange only
    double   map_worst = 0;
    unsigned direct    = 0;   // uploads that took the non-PBO fallback
};

// Read the accumulated stats and reset them. Called once per [perf] window.
Stats TakeStats();

} // namespace kaidan::video
