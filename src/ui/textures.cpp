// ─────────────────────────────────────────────────────────────────────────────
// textures.cpp  —  card-art texture loading & caching (SDL2_image + OpenGL)
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/textures.hpp"
#include "ui/signature_fx.hpp"
#include "net/repo_sync.hpp"
#include "file_scan.hpp"

#include <unordered_set>
#include <SDL.h>
#include <SDL_image.h>
#if defined(_WIN32)
// BEFORE SDL_opengl.h, not after: on Windows that header includes <windows.h>
// itself, so anything defined below it arrives after the include guard is
// already set and does nothing. This file is full of std::min/std::max, and
// windows.h defines min/max as FUNCTION-LIKE MACROS unless NOMINMAX is in effect
// — `std::min(a, b)` expands and fails to compile. It happens to work today only
// because SDL's own header defines NOMINMAX first; relying on that is relying on
// someone else's implementation detail.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <SDL_opengl.h>
#include "graphics.hpp"
#include "native_gpu.hpp"
#include <windows.h>   // SetThreadPriority — see AsyncWorkerMain
#else
#include <GL/gl.h>
#endif

#include <filesystem>
#include <unordered_map>
#include <string>
#include <algorithm>
#include <vector>
#include <utility>   // std::pair — UiCacheTopString ranks the cache
#include <cstdio>    // std::snprintf — same
#include <cstdint>          // int64_t / uint64_t in the area resampler's accumulators
#if defined(KAIDAN_HAVE_ZLIB)
  // Compression for the on-disk pixel cache. OPTIONAL by design: without it the
  // cache stores raw pixels. zlib is already in the dependency graph (SDL2_image
  // -> libpng -> zlib), so this normally resolves; CMake makes it a soft find so
  // a miss can never break the build.
  #include <zlib.h>
#endif
#include <array>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif
#include <cstdlib>
#include <cstring>
#include <atomic>            // thumbnail-cache counters, bumped on workers
#include <fstream>           // the on-disk thumbnail cache (workers only)
#include <chrono>            // the slicer's yield interval
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <future>

namespace fs = std::filesystem;

namespace kaidan {
// Forward declaration (defined in duel_engine.cpp) — appends to engine_log.txt.
// Nothing in this file calls it at the moment: the mip-chain self-check was its
// one caller and went out with the chain. Kept because it is the right way to
// report from here if anything ever needs to — SDL_Log goes to a console nobody
// running the shipped build ever sees, whereas engine_log.txt is the file the
// bug reports actually arrive with.
namespace engine { void DebugLog(const char* fmt, ...); }
}

namespace kaidan::textures {
namespace { void ClearNameMemos(); }

namespace {

struct Tex { GLuint id; int w; int h; int tries; };

std::unordered_map<uint32_t, Tex> g_cache;   // card id -> texture
std::unordered_map<std::string, Tex> g_ui_cache;  // UI sprite name -> texture
std::unordered_map<uint32_t, Tex> g_cu_cache;    // card id -> close-up art texture

// ── Deferred GL deletion ─────────────────────────────────────────────────────
// A screen's OnExit runs SYNCHRONOUSLY from inside App::GoTo, and GoTo is called
// from inside a screen's Render — mid-frame, with the outgoing screen's draw
// commands already recorded and the outgoing screen still drawing afterwards.
// Deleting a texture there means ImGui_ImplOpenGL3_RenderDrawData binds a freed
// GL name at end of frame, and worse: any glGenTextures on the tail of that same
// frame may RECYCLE the freed name, so the earlier full-screen field mat quad
// samples whatever texture inherited it. The symptom is a wrong image flashed
// over the whole board for one frame, on a click, which is the sort of defect
// that gets chased for weeks.
//
// So release requests are queued and executed at the top of the NEXT frame, in
// BeginFrame — which is after the previous frame has been fully submitted and
// presented, and before anything new is recorded. This covers the sprite cache
// and callers outside this file (VideoPlayer's frame texture).
std::vector<std::string> g_release_deferred;         // UI cache keys
std::vector<std::string> g_release_prefix_deferred;  // ReleaseUIPrefix arguments
std::vector<GLuint>      g_delete_tex_deferred;      // raw names from other systems
} // namespace

// Defined far below, next to the rest of the cache code; declared here because
// BeginFrame drains the queues above and needs them.
bool ReleaseUINow(const char* name);
bool ReleaseUIPrefixNow(const char* prefix);

namespace {
// Pre-filtered card art, keyed by (card id, height bucket) packed into one 64-bit
// key. Separate from g_cache rather than folded into it because the FULL image is
// still wanted — the previewer and the close-ups draw a card large — so these are
// an addition to the cache, never a replacement for the entry they came from.
// A variant plus the frame it was last handed out on. The frame stamp is the
// whole reason this is a struct: without it the map only ever grows, and it
// grows by every card the session has drawn at every size it was drawn at.
//
// `thumb` marks an entry that came in through the thumbnail pipeline (GetThumb /
// PreloadThumbAsync) rather than GetScaled. Same map, same key, same pixels —
// either caller is served by whichever exists — but the two are ACCOUNTED apart
// (g_thumb_bytes vs g_scaled_bytes) and idle out on different clocks, because a
// deck-editor scroll legitimately holds hundreds of thumbnails and must not be
// able to push the duel's GetScaled over kScaledBudget, where it stops building
// variants and falls back to the shimmering full-size image.
// `born_ms` is nonzero only for a thumbnail that arrived visibly late; it drives
// the fade GetThumb reports. Zero means "just draw it".
struct ScaledTex { Tex t; uint32_t used = 0; bool thumb = false; uint32_t born_ms = 0;
                   bool interim = false; };   // interim: GetScaled's GPU stand-in, replaced later
std::unordered_map<uint64_t, ScaledTex> g_scaled_cache;
inline uint64_t ScaledKey(uint32_t card_id, int bucket) {
    return ((uint64_t)card_id << 16) | (uint64_t)(uint16_t)bucket;
}


// Two hard limits on that map, because unlike the card BACK — one sprite, at
// most a handful of sizes — this one multiplies by every card the session has
// ever drawn, and nothing in the tree calls Invalidate().
//
//   1. A byte budget. Past it, GetScaled simply stops making new variants and
//      hands back the full-resolution texture, which is what it did before any
//      of this existed. Quality degrades to the old behaviour; memory does not
//      run away. 48MB buys roughly 150 small variants, far more than any one
//      board can show at once.
//   2. A purge whenever the window height changes. Card size follows the window,
//      so a resize walks every card through a NEW bucket and the old one becomes
//      unreachable — that is the only way this map can grow without bound in
//      normal use, and dropping it costs a few decodes nobody is waiting on.
// A ceiling AND an eviction, because the ceiling alone was the wrong tool. A
// budget only stops the map growing past a number; it does nothing about the
// fact that almost everything in it is a card nobody has looked at for minutes.
// Ten cards are on screen at once, and a variant of one is a few hundred KB, so
// the working set is single-digit megabytes — anything above that is history.
//
// 12MB rather than the 48MB this first shipped with. 48 was sized as "how much
// can we afford", which is the wrong question; 12 is "comfortably more than the
// board can show", which is the right one.
constexpr size_t   kScaledBudget = 16u << 20;
// The height a card's face is shrunk to for being drawn `want_h` tall: 64 px steps, and at
// least a fifth larger, because the sampler softens a copy that is no bigger than the card.
inline int CardBucket(int want_h) { return std::min(8192, std::max(64, ((want_h * 6 / 5 + 63) / 64) * 64)); }
constexpr uint32_t kScaledIdleFrames = 600;   // ~10s at 60fps before a variant is cold
constexpr uint32_t kScaledSweepEvery = 120;   // ~2s between sweeps

size_t   g_scaled_bytes = 0;
// GPU bytes held by `thumb` entries of g_scaled_cache. Render thread only, like
// g_scaled_bytes. Capped by kThumbBudget (see the thumbnail pipeline below).
size_t   g_thumb_bytes  = 0;
// Give back an entry's bytes to whichever counter it was charged to. Every path
// that erases or replaces a g_scaled_cache entry goes through this, so the two
// counters cannot drift into each other.
inline void ScaledUncharge(const ScaledTex& s) {
    if (s.t.id == 0) return;                          // misses hold no memory
    const size_t b = (size_t)s.t.w * s.t.h * 4;
    size_t& ctr = s.thumb ? g_thumb_bytes : g_scaled_bytes;
    ctr = (ctr >= b) ? ctr - b : 0;
}
uint32_t g_tex_frame    = 0;    // frames since start, for the sweep interval
uint32_t g_ui_stamp     = 1;    // moves whenever a named sprite is published or freed
uint32_t g_tex_now_ms   = 0;    // SDL_GetTicks at the top of this frame
float    g_scaled_for_h = 0.0f; // window height the live variants were sized for
// Last frame each external image was asked for. See GetExternal's eviction.
std::unordered_map<std::string, uint32_t> g_ext_used;
constexpr size_t kExtBudget = 96u << 20;   // resident external images
bool g_ext_trim = false;                   // TrimExternal asked; done in BeginFrame

// ── Art caches: last-touched stamps, in milliseconds ─────────────────────────
// Neither the full-resolution card cache nor the close-up cache has ever had an
// eviction path. Both grow by one entry per DISTINCT card the session has ever
// displayed and hold it until the process exits — a full-size card art is about
// 1.5MB, so a deck editor session that scrolls past a hundred cards is 150MB of
// pictures nobody is looking at any more. That is the memory, and it predates
// the pre-filter work by a long way; the pre-filter cache turned out to be half
// a megabyte, which is what the [perf] line was added to find out.
//
// Stamped in MILLISECONDS rather than frames because the idle window wants to
// mean "half a minute", and a frame is worth 7ms on a 144Hz display and 33ms on
// a laptop throttled to 30.
std::unordered_map<uint32_t, uint32_t> g_cache_used;      // card id -> last use (ms)
std::unordered_map<uint32_t, uint32_t> g_cu_used;         // close-up id -> last use
size_t g_cache_bytes = 0;
size_t g_cu_bytes    = 0;

// A card off screen for this long is very unlikely to be the next thing looked
// at, and re-decoding one costs a few milliseconds on a background worker. Long
// enough that flipping between the duel and a pile browser never re-loads.
//
// These were briefly halved to 15s/4s/48MB on the theory that a smaller ceiling
// means a smaller steady state. Measured, it went the OTHER way, and the reason
// is worth writing down so nobody tries it again:
//
// Evicting a card does not hand memory back the way the accounting implies. The
// re-decode that follows allocates a full 3.9MB face on a worker, parks it in
// the upload queue (which is allowed a 48MB backlog of decoded pixels), and only
// then frees it — so a tighter cap buys a smaller RESIDENT texture set at the
// cost of a permanently larger churn of large short-lived buffers. The CRT heap
// and the GL driver both keep the ground they gain from that churn. The number
// in Task Manager is the working set, and the working set went up.
//
// The lesson is the same one the animation round taught: a cap is a ceiling, not
// a steady state, and lowering a ceiling nothing was hitting only pays for
// re-work. Back to the values that were tuned against an actual log.
constexpr uint32_t kArtIdleMs      = 30000;   // 30s
constexpr uint32_t kArtIdleBusyMs  =  6000;   // 6s once the cache is over its cap
constexpr size_t   kArtSoftCap     = 96u << 20;

// A HARD ceiling, enforced on insert rather than on a timer.
//
// The timed sweep alone is not enough, and the log proved it: scrolling a deck
// editor loaded 117 card faces and peaked at 391MB before a single sweep was due.
// These are complete card faces, not art crops — 813x1185 RGBA is 3.9MB each —
// so a fast scroll can add a hundred megabytes between two sweeps. The sweep
// then correctly brought it back down to 9MB, which is the right steady state
// but says nothing about the peak, and the peak is the number in Task Manager.
//
// So: after every insert, if the cache is over this, evict least-recently-used
// until it is under. Anything drawn this frame is untouchable, so this can never
// evict something on screen — it can only refuse to remember what you scrolled
// past. 160MB is roughly forty cards' worth, far more than any view shows at
// once.
// Briefly 96MB, reverted to 160MB with the idle windows above and for the same
// measured reason: the lower ceiling did not reduce the working set, it just
// bought more re-decodes. See the note on kArtIdleMs.
constexpr size_t   kArtHardCap     = 160u << 20;
bool g_ready = false;

// ── Card-art path index ──────────────────────────────────────────────────────
// The old FindFile did up to 12 fs::exists probes AND a full recursive walk of
// repositories/ PER CARD on a miss — with a 40+ card deck that walk repeated
// dozens of times in one second and was the bulk of the "blank cards for a
// moment" delay. Instead, walk the pics roots ONCE, indexing every numeric
// image stem → path; after that every lookup is a hash probe. Mutex-guarded
// because the async decode workers resolve paths too (which also means the
// one-time build usually happens on a WORKER thread, off the render path).
std::unordered_map<uint32_t, std::string> g_path_index;
bool       g_path_index_built = false;
std::mutex g_path_mtx;
// Every folder the build found a card picture in, in precedence order. When one
// card's entry is dropped (Invalidate, after its art was edited or the card
// editor opened it) the miss probe below re-checks these as well as the fixed
// roots: a repository card's picture lives in repositories/<repo>/pics/, which
// the fixed roots never reach, so without them a repo card lost its picture
// for good the second time the editor opened it.
std::vector<std::string> g_pic_dirs;

constexpr const char* kPicRoots[] = { "Expansions/pics", "pics", "repositories" };

bool IsImageExt(std::string e) {
    std::transform(e.begin(), e.end(), e.begin(),
                   [](unsigned char ch){ return (char)std::tolower(ch); });
    return e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp";
}

// A numeric image stem ("12345678.jpg") as its card id, else 0.
uint32_t StemId(const std::string& name) {
    const size_t dot = name.rfind('.');
    const std::string stem = name.substr(0, dot);
    if (stem.empty()) return 0;
    char* end = nullptr;
    unsigned long v = std::strtoul(stem.c_str(), &end, 10);
    if (!end || *end != '\0' || v == 0) return 0;   // non-numeric stem
    return (uint32_t)v;
}

bool IsCloseupDirName(const std::string& name);   // below, with the Closeup index

// Is this file inside a Closeup/ folder (at any depth)? Those are the cut-out
// arts drawn over a card, keyed by the same passcode as its picture, so a
// repository that ships both would otherwise have its cut-out taken for the
// card's art.
bool InCloseupDir(std::string_view path) {
    size_t start = 0;
    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] != '/' && path[i] != '\\') continue;
        if (i > start && IsCloseupDirName(std::string(path.substr(start, i - start)))) return true;
        start = i + 1;
    }
    return false;   // the last component is the file name itself
}

void BuildPathIndexLocked() {
    g_path_index_built = true;
    g_pic_dirs.clear();
    std::unordered_set<std::string> seen_dirs;
    auto note_dir = [&](const std::string& file) {
        const std::string dir = fs::path(file).parent_path().string();
        if (!dir.empty() && seen_dirs.insert(dir).second) g_pic_dirs.push_back(dir);
    };
    // Expansions/pics and repositories/ come from the shared walk (file_scan),
    // in the same order a walk of each root gave. First hit wins (Expansions
    // pics before repositories, so a local copy of a card's art beats a repo's
    // copy of the same id).
    const std::shared_ptr<const file_scan::Tree> tree = file_scan::Get();
    if (!tree->exp_root.empty()) {
        std::string pre = tree->exp_root + "/pics/";
        for (char& ch : pre) ch = (ch == '/') ? '\\' : (char)std::tolower((unsigned char)ch);
        for (const file_scan::Entry& e : tree->exp) {
            if (e.kind != file_scan::Kind::Image || e.path.size() <= pre.size()) continue;
            bool under = true;
            for (size_t i = 0; i < pre.size() && under; ++i) {
                char ch = e.path[i];
                ch = (ch == '/') ? '\\' : (char)std::tolower((unsigned char)ch);
                under = (ch == pre[i]);
            }
            if (!under) continue;
            if (const uint32_t v = StemId(e.Name())) { g_path_index.emplace(v, e.Path()); note_dir(e.Path()); }
        }
    }
    // A plain top-level pics/ (old layout) is outside the shared walk.
    {
        std::error_code ec;
        if (fs::exists("pics", ec)) {
            for (auto& entry : fs::recursive_directory_iterator(
                     "pics", fs::directory_options::skip_permission_denied, ec)) {
                if (ec) break;
                if (!entry.is_regular_file(ec)) continue;
                const auto& p = entry.path();
                if (!IsImageExt(p.extension().string())) continue;
                if (const uint32_t v = StemId(p.filename().string())) { g_path_index.emplace(v, p.string()); note_dir(p.string()); }
            }
        }
    }
    const std::vector<char> dis = file_scan::DisabledFolders(*tree);
    for (const file_scan::Entry& e : tree->repo) {
        if (e.kind != file_scan::Kind::Image || file_scan::IsOff(dis, e)) continue;   // turned off
        if (InCloseupDir(e.path)) continue;   // a cut-out, not the card's picture
        if (const uint32_t v = StemId(e.Name())) { g_path_index.emplace(v, e.Path()); note_dir(e.Path()); }
    }
}

std::string FindFile(uint32_t id) {
    std::lock_guard<std::mutex> lk(g_path_mtx);
    if (!g_path_index_built) BuildPathIndexLocked();
    auto it = g_path_index.find(id);
    if (it != g_path_index.end()) return it->second;

    // Index miss: probe the direct root paths (cheap — no recursion). Covers art
    // written AFTER startup (the card editor saves Expansions/pics/<id>.png);
    // a hit is added to the index so the probe never repeats.
    const char* exts[] = { ".png", ".jpg", ".jpeg", ".bmp" };
    for (const char* root : kPicRoots) {
        for (const char* e : exts) {
            std::string path = std::string(root) + "/" + std::to_string(id) + e;
            std::error_code ec;
            if (fs::exists(path, ec)) {
                g_path_index.emplace(id, path);
                return path;
            }
        }
    }
    for (const std::string& dir : g_pic_dirs) {
        for (const char* e : exts) {
            // Joined the way the build wrote it, so the path (and the texture
            // cache entry keyed on it) is the same string as before the drop.
            const std::string path = (fs::path(dir) / (std::to_string(id) + e)).string();
            std::error_code ec;
            if (fs::exists(path, ec)) {
                g_path_index.emplace(id, path);
                return path;
            }
        }
    }
    return "";
}

// ── Close-up art path index ──────────────────────────────────────────────────
// Same shape as the card-art index above, but over Closeup/ folders instead of
// pics/. Two things make it worth keeping separate rather than folding into
// g_path_index: the ids overlap by design (a card has BOTH a pic and, maybe, a
// close-up), and the folders are tiny, so this index can be built with a couple
// of shallow directory scans instead of walking the huge pics trees again.
//
// Precedence is the whole point of the ordering: expansions is collected FIRST,
// then a top-level Closeup/, then each repo's own. emplace() keeps the first hit,
// so a repo shipping a close-up for an id expansions already covers is skipped.
std::unordered_map<uint32_t, std::string> g_cu_index;
bool g_cu_index_built = false;   // guarded by g_path_mtx, like g_path_index

// Does this folder name look like a close-up folder? Tolerant of the spellings a
// user actually types — "Closeup", "closeups", "Close-Ups", "close_up".
bool IsCloseupDirName(const std::string& name) {
    std::string s;
    s.reserve(name.size());
    for (unsigned char ch : name) {
        if (ch == '-' || ch == '_' || ch == ' ' || ch == '\'') continue;
        s.push_back((char)std::tolower(ch));
    }
    return s.compare(0, 7, "closeup") == 0;
}

// Append every immediate child of `parent` that looks like a close-up folder.
// Shallow on purpose: probing one level under expansions/ costs nothing, whereas
// recursing it would re-walk the whole pics tree.
void AddCloseupDirsLocked(const fs::path& parent, std::vector<std::string>& out) {
    std::error_code ec;
    if (!fs::is_directory(parent, ec)) return;
    for (auto& e : fs::directory_iterator(
             parent, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        if (!e.is_directory(ec)) continue;
        if (IsCloseupDirName(e.path().filename().string()))
            out.push_back(e.path().string());
    }
}

void BuildCloseupIndexLocked() {
    g_cu_index_built = true;

    std::vector<std::string> dirs;
    AddCloseupDirsLocked("Expansions", dirs);   // 1. expansions wins every tie
    AddCloseupDirsLocked(".", dirs);            // 2. a plain top-level Closeup/
    {                                           // 3. then each repo's own folder
        std::error_code ec;
        if (fs::is_directory("repositories", ec)) {
            for (auto& e : fs::directory_iterator(
                     "repositories", fs::directory_options::skip_permission_denied, ec)) {
                if (ec) break;
                if (e.is_directory(ec) && !net::repo_sync::PathInDisabledRepo(e.path().string()))
                    AddCloseupDirsLocked(e.path(), dirs);
            }
        }
    }

    for (const std::string& dir : dirs) {
        std::error_code ec;
        for (auto& entry : fs::recursive_directory_iterator(
                 dir, fs::directory_options::skip_permission_denied, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            const auto& p = entry.path();
            if (!IsImageExt(p.extension().string())) continue;   // drops desktop.ini
            const std::string stem = p.stem().string();
            if (stem.empty()) continue;
            char* end = nullptr;
            unsigned long v = std::strtoul(stem.c_str(), &end, 10);
            if (!end || *end != '\0' || v == 0) continue;   // non-numeric stem
            g_cu_index.emplace((uint32_t)v, p.string());    // first hit wins
        }
    }
}

std::string FindCloseupFile(uint32_t id) {
    std::lock_guard<std::mutex> lk(g_path_mtx);
    if (!g_cu_index_built) BuildCloseupIndexLocked();
    auto it = g_cu_index.find(id);
    return (it == g_cu_index.end()) ? std::string() : it->second;
}

// ── Field Spell artwork index ────────────────────────────────────────────────
// Pictures inside a folder called `field` (Expansions/pics/field, a repo's
// pics/field): the art alone, named by passcode. Expansions first, like the card
// pictures.
std::unordered_map<uint32_t, std::string> g_fa_index;   // guarded by g_path_mtx
bool g_fa_index_built = false;

bool InFieldArtDir(std::string_view path) {
    const size_t end = path.find_last_of("/\\");
    if (end == std::string_view::npos || end < 5) return false;
    const std::string_view dir = path.substr(0, end);
    if (dir.size() > 5 && dir[dir.size() - 6] != '/' && dir[dir.size() - 6] != '\\') return false;
    static const char kName[] = "field";
    for (int i = 0; i < 5; ++i)
        if (std::tolower((unsigned char)dir[dir.size() - 5 + i]) != kName[i]) return false;
    return true;
}

std::string FindFieldArt(uint32_t id) {
    std::lock_guard<std::mutex> lk(g_path_mtx);
    if (!g_fa_index_built) {
        g_fa_index_built = true;
        const std::shared_ptr<const file_scan::Tree> tree = file_scan::Get();
        const std::vector<char> dis = file_scan::DisabledFolders(*tree);
        for (const file_scan::Entry& e : tree->exp)
            if (e.kind == file_scan::Kind::Image && InFieldArtDir(e.path))
                if (const uint32_t v = StemId(e.Name())) g_fa_index.emplace(v, e.Path());
        for (const file_scan::Entry& e : tree->repo)
            if (e.kind == file_scan::Kind::Image && !file_scan::IsOff(dis, e) && InFieldArtDir(e.path))
                if (const uint32_t v = StemId(e.Name())) g_fa_index.emplace(v, e.Path());
        std::error_code ec;
        if (fs::exists("pics/field", ec))
            for (auto& entry : fs::directory_iterator("pics/field", ec)) {
                if (ec) break;
                if (!IsImageExt(entry.path().extension().string())) continue;
                if (const uint32_t v = StemId(entry.path().filename().string()))
                    g_fa_index.emplace(v, entry.path().string());
            }
    }
    auto it = g_fa_index.find(id);
    return it == g_fa_index.end() ? std::string() : it->second;
}

// ── Close-up outline bake ────────────────────────────────────────────────────
// Traces a very thin purple line around the ARTWORK's own alpha silhouette — not
// the image rectangle — and bakes it into the pixels, so drawing a close-up at
// runtime is one ordinary textured quad with no shader and no second pass.
//
// Pixels arrive tightly packed as R,G,B,A (that byte order is what
// SDL_PIXELFORMAT_ABGR8888 gives us in memory), so alpha is byte 3. The buffer
// grows by pad px on every side first, so art that touches the image border
// still has somewhere to put its outline.
void BakeCloseupOutline(std::vector<unsigned char>& px, int& w, int& h) {
    if (w <= 0 || h <= 0 || px.size() < (size_t)w * (size_t)h * 4) return;

    // Thickness scales gently with the source so a 300px and a 570px close-up
    // both read as the same hairline on screen: 1px at ~300, 2px at ~550.
    const int minwh = (w < h) ? w : h;
    int r = 1 + minwh / 320;
    if (r < 1) r = 1;
    if (r > 3) r = 3;

    const int pad = r + 1;
    const int nw  = w + pad * 2;
    const int nh  = h + pad * 2;

    // The project's astral violet, brightened so a hairline still reads against
    // dark card art and a dark mat.
    const unsigned char PR = 168, PG = 112, PB = 255;
    // "Art" = meaningfully opaque. Treating the antialiased fringe as empty is
    // what makes the line hug the visible silhouette instead of floating off it.
    const unsigned char kSolid = 96;

    std::vector<unsigned char> out((size_t)nw * (size_t)nh * 4, 0);
    const int r2 = r * r;

    // Pass 1 — paint the line into every non-art pixel within r of art. Round
    // (dx²+dy² <= r²) rather than square, so corners stay corners.
    for (int y = 0; y < nh; ++y) {
        for (int x = 0; x < nw; ++x) {
            const int sx = x - pad, sy = y - pad;
            if (sx >= 0 && sy >= 0 && sx < w && sy < h &&
                px[((size_t)sy * w + sx) * 4 + 3] >= kSolid)
                continue;                       // this IS art — pass 2 draws it
            bool near_art = false;
            for (int dy = -r; dy <= r && !near_art; ++dy) {
                const int ay = sy + dy;
                if (ay < 0 || ay >= h) continue;
                for (int dx = -r; dx <= r; ++dx) {
                    if (dx * dx + dy * dy > r2) continue;
                    const int ax = sx + dx;
                    if (ax < 0 || ax >= w) continue;
                    if (px[((size_t)ay * w + ax) * 4 + 3] >= kSolid) {
                        near_art = true;
                        break;
                    }
                }
            }
            if (!near_art) continue;
            unsigned char* d = &out[((size_t)y * nw + x) * 4];
            d[0] = PR; d[1] = PG; d[2] = PB; d[3] = 255;
        }
    }

    // Pass 2 — composite the original art OVER the line in straight alpha, so a
    // soft art edge blends into the purple instead of punching a hole in it.
    for (int sy = 0; sy < h; ++sy) {
        for (int sx = 0; sx < w; ++sx) {
            const unsigned char* s = &px[((size_t)sy * w + sx) * 4];
            if (s[3] == 0) continue;
            unsigned char* d = &out[((size_t)(sy + pad) * nw + (sx + pad)) * 4];
            const float aA = s[3] / 255.0f;
            const float aB = d[3] / 255.0f;
            const float aO = aA + aB * (1.0f - aA);
            if (aO <= 0.0f) continue;
            for (int c = 0; c < 3; ++c) {
                float v = ((float)s[c] * aA + (float)d[c] * aB * (1.0f - aA)) / aO;
                if (v < 0.0f)   v = 0.0f;
                if (v > 255.0f) v = 255.0f;
                d[c] = (unsigned char)(v + 0.5f);
            }
            float ao = aO * 255.0f + 0.5f;
            d[3] = (unsigned char)(ao > 255.0f ? 255.0f : ao);
        }
    }

    px.swap(out);
    w = nw;
    h = nh;
}

// ── Minification ─────────────────────────────────────────────────────────────
// There is no mip chain. Every texture is created with GL_LINEAR minification
// and level 0 only, which is where this renderer started.
//
// Rounds 46, 47 and 48 each shipped a different attempt at mipmapping to kill
// the shimmer on the arced card backs — the driver's glGenerateMipmap, then a
// verified driver path, then a full CPU-filtered chain with the sampler's level
// range stated explicitly. None of the three changed the picture by one pixel.
// A pixel-for-pixel comparison of the reported screenshot against offline
// renders of the same source showed the on-screen result was still the
// point-sampled one, so whatever the sampler was doing, it was not reading the
// levels being handed to it.
//
// Three rounds of machinery for no visible benefit is a bad trade on its own,
// and it had stopped being free: the CPU chain cost a pass of alpha-weighted
// box filtering over ~1.3x the image plus a glTexImage2D per level, and for the
// multi-thousand-pixel summon sheets that was tens of millions of integer
// divides and ~49MB of driver traffic per sheet — a visible stall at duel
// entry. Removing it costs nothing that was working and gives the load time
// back.
//
// If the shimmer is worth another attempt, the honest next move is not a fourth
// mipmap variant. It is to stop asking the sampler to shrink a 480x700 source
// into a ~113px card at draw time — either ship the card back near its drawn
// size, or filter it down ONCE on load and upload that as level 0, where there
// is no sampler behaviour left to be wrong about.

// Box-filter an RGBA image down to an arbitrary smaller size, in one pass.
//
// This is the load-time half of the "don't minify at draw time" idea. Each
// destination texel averages the whole source RECTANGLE it covers, so nothing
// is thrown away — which is precisely what GL_LINEAR cannot do, since it reads
// four texels no matter how far the image is being shrunk. Shrinking here and
// handing the sampler an image close to its drawn size means the four taps
// actually cover the footprint, and there is no sampler behaviour left to be
// wrong about.
//
// ALPHA-WEIGHTED, for the same reason the old mip filter was: a transparent
// texel still carries some RGB, and averaging that in drags a dark halo out of
// the artwork's edges as it shrinks.
//
// Upscaling is refused (returns false) — this only ever shrinks.
bool ResampleAreaRGBA(std::vector<unsigned char>& px, int& w, int& h,
                      int tw, int th) {
    if (tw <= 0 || th <= 0 || w <= 0 || h <= 0) return false;
    if (tw >= w || th >= h) return false;
    if (px.size() < (size_t)w * h * 4) return false;

    std::vector<unsigned char> dst((size_t)tw * th * 4);
    for (int y = 0; y < th; ++y) {
        // Source row span this destination row covers. The ends are computed
        // from the destination index rather than stepped, so rounding error
        // cannot accumulate down the image.
        int sy0 = (int)((int64_t)y * h / th);
        int sy1 = (int)((int64_t)(y + 1) * h / th);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int x = 0; x < tw; ++x) {
            int sx0 = (int)((int64_t)x * w / tw);
            int sx1 = (int)((int64_t)(x + 1) * w / tw);
            if (sx1 <= sx0) sx1 = sx0 + 1;

            uint64_t r = 0, g = 0, b = 0, asum = 0;
            uint32_t n = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                const unsigned char* row = &px[((size_t)sy * w) * 4];
                for (int sx = sx0; sx < sx1; ++sx) {
                    const unsigned char* p = row + (size_t)sx * 4;
                    const unsigned a = p[3];
                    r += (uint64_t)p[0] * a;
                    g += (uint64_t)p[1] * a;
                    b += (uint64_t)p[2] * a;
                    asum += a;
                    ++n;
                }
            }
            unsigned char* d = &dst[((size_t)y * tw + x) * 4];
            if (asum == 0) {
                d[0] = d[1] = d[2] = d[3] = 0;
            } else {
                d[0] = (unsigned char)(r / asum);
                d[1] = (unsigned char)(g / asum);
                d[2] = (unsigned char)(b / asum);
                d[3] = (unsigned char)(asum / n);
            }
        }
    }
    px.swap(dst);
    w = tw;
    h = th;
    return true;
}

// The same job done finely, for a picture made of line work: a card back. A plain average
// softens thin lines, so this weighs the texels by distance (Lanczos, three lobes), rows first
// and then columns. Alpha-weighted and shrink-only, like the one above.
bool ResampleFineRGBA(std::vector<unsigned char>& px, int& w, int& h, int tw, int th) {
    if (tw <= 0 || th <= 0 || tw >= w || th >= h || px.size() < (size_t)w * h * 4) return false;
    struct Taps { int first = 0; std::vector<float> k; };
    auto taps = [](int n, int m) {
        std::vector<Taps> out((size_t)m);
        const float s = (float)n / (float)m, r = 3.0f * s;
        for (int i = 0; i < m; ++i) {
            const float c = ((float)i + 0.5f) * s;
            const int a = std::max(0, (int)std::floor(c - r)), b = std::min(n, (int)std::ceil(c + r));
            Taps& t = out[(size_t)i];
            t.first = a; t.k.resize((size_t)(b - a));
            float sum = 0.0f;
            for (int j = a; j < b; ++j) {
                const float x = std::fabs(((float)j + 0.5f - c) / s) * 3.14159265f;
                const float v = x < 1e-4f ? 1.0f : x >= 3.0f * 3.14159265f ? 0.0f : 3.0f * std::sin(x) * std::sin(x / 3.0f) / (x * x);
                t.k[(size_t)(j - a)] = v; sum += v;
            }
            for (float& v : t.k) v /= sum;
        }
        return out;
    };
    const std::vector<Taps> tx = taps(w, tw), ty = taps(h, th);
    std::vector<float> mid((size_t)tw * h * 4), row((size_t)w * 4), acc((size_t)tw * 4);
    for (int y = 0; y < h; ++y) {
        const unsigned char* s = &px[(size_t)y * w * 4];
        for (int x = 0; x < w; ++x, s += 4) {
            const float a = (float)s[3] / 255.0f;
            row[(size_t)x * 4] = s[0] * a; row[(size_t)x * 4 + 1] = s[1] * a; row[(size_t)x * 4 + 2] = s[2] * a; row[(size_t)x * 4 + 3] = s[3];
        }
        float* d = &mid[(size_t)y * tw * 4];
        for (int x = 0; x < tw; ++x, d += 4) {
            const float* p = &row[(size_t)tx[(size_t)x].first * 4];
#if defined(_M_X64) || defined(__SSE2__)
            __m128 c = _mm_setzero_ps();
            for (const float k : tx[(size_t)x].k) { c = _mm_add_ps(c, _mm_mul_ps(_mm_set1_ps(k), _mm_loadu_ps(p))); p += 4; }
            _mm_storeu_ps(d, c);
#else
            float c0 = 0, c1 = 0, c2 = 0, c3 = 0;
            for (const float k : tx[(size_t)x].k) { c0 += k * p[0]; c1 += k * p[1]; c2 += k * p[2]; c3 += k * p[3]; p += 4; }
            d[0] = c0; d[1] = c1; d[2] = c2; d[3] = c3;
#endif
        }
    }
    std::vector<unsigned char> out((size_t)tw * th * 4);
    for (int y = 0; y < th; ++y) {
        std::fill(acc.begin(), acc.end(), 0.0f);
        const Taps& t = ty[(size_t)y];
        for (size_t j = 0; j < t.k.size(); ++j) {
            const float k = t.k[j]; const float* s = &mid[((size_t)t.first + j) * tw * 4];
            for (size_t i = 0; i < acc.size(); ++i) acc[i] += k * s[i];
        }
        unsigned char* d = &out[(size_t)y * tw * 4];
        for (int x = 0; x < tw; ++x, d += 4) {
            const float* s = &acc[(size_t)x * 4], a = std::min(255.0f, std::max(0.0f, s[3]));
            for (int c = 0; c < 3; ++c) d[c] = a < 0.5f ? 0 : (unsigned char)(std::min(255.0f, std::max(0.0f, s[c] * 255.0f / a)) + 0.5f);
            d[3] = (unsigned char)(a + 0.5f);
        }
    }
    px.swap(out);
    w = tw; h = th;
    return true;
}

// Turn the outermost texel of an RGBA image into a zero-alpha copy of itself.
//
// This is edge antialiasing for rotated cards, and it has to live in the texture
// because there is nowhere else to put it. ImGui antialiases lines and filled
// convex shapes, but AddImageQuad — which is how every tilted card is drawn —
// emits two bare triangles with no AA fringe at all. So a card lying at an angle
// on the MD Hands arc has a hard, stair-stepped silhouette however clean its
// texture is, and better filtering INSIDE the image does not touch it.
//
// A transparent border fixes it for free, in the sampler: bilinear filtering
// across that texel ramps card→nothing over about one screen pixel, which is
// what an antialiased edge is. It works at any angle.
//
// FADING the existing border rather than ADDING one is the important detail. The
// first version grew the image by a ring, and that changes the reported
// dimensions — which every caller aspect-fits against — so each card came out
// ~3% smaller inside its own zone, the hover and target rims no longer hugged
// it, cards at different pre-filter sizes shrank by different amounts, and a
// card falling back to full resolution popped as it changed. Consuming one texel
// of the card's own black frame edge instead costs nothing anybody can see and
// keeps the dimensions, the aspect ratio and every rim exactly where they were.
//
// The RGB is left alone and only the alpha is zeroed. GL blends with straight
// (non-premultiplied) alpha and interpolates colour and alpha independently, so
// a border of transparent BLACK would drag the colour toward black as well as
// the alpha toward zero, and every card would gain a dark halo along its tilted
// edges — visibly worse than the aliasing it replaced. Keeping the colour and
// dropping only the coverage makes the edge fade out instead of darkening.
void FadeEdgeAlpha(std::vector<unsigned char>& px, int w, int h) {
    if (w < 3 || h < 3) return;                       // nothing left underneath
    if (px.size() < (size_t)w * h * 4) return;

    for (int x = 0; x < w; ++x) {
        px[((size_t)x) * 4 + 3]                     = 0;   // top row
        px[((size_t)(h - 1) * w + x) * 4 + 3]       = 0;   // bottom row
    }
    for (int y = 0; y < h; ++y) {
        px[((size_t)y * w) * 4 + 3]                 = 0;   // left column
        px[((size_t)y * w + (w - 1)) * 4 + 3]       = 0;   // right column
    }
}

// ── Did the upload actually succeed? ─────────────────────────────────────────
// Nothing in this file used to ask. glTexImage2D reports GL_OUT_OF_MEMORY by
// setting the error flag and leaving the texture object valid-but-UNDEFINED — so
// an upload the driver refused got cached and handed out exactly like a good
// one, and the failure surfaced later as garbage on screen, or as a fault inside
// the driver during a draw, with nothing in the log either way.
//
// That matters more here than it would in most programs. A duel keeps a lot of
// textures resident (card art, mats, effect sheets), and a window that has been minimized
// for minutes has had its GPU memory paged out by Windows and has to re-commit
// all of it on restore. If that re-commit is where the process dies, this is the
// line that will say so — and if these never appear, that hypothesis is dead and
// the search moves on. Either way it stops being a guess.
//
// GlFlushErrors clears anything an earlier call left behind first, so a stale
// flag can never be blamed on the upload being tested.
void GlFlushErrors() { while (gfx::glGetError() != GL_NO_ERROR) {} }

bool GlUploadOk(const char* what, int w, int h) {
    const GLenum e = gfx::glGetError();
    if (e == GL_NO_ERROR) return true;
    engine::DebugLog("[tex] UPLOAD FAILED %s (%dx%d, %.1fMB) glGetError=0x%04X%s\n",
                     what ? what : "?", w, h,
                     (double)((size_t)w * h * 4) / (1024.0 * 1024.0), (unsigned)e,
                     (e == GL_OUT_OF_MEMORY) ? " GL_OUT_OF_MEMORY" : "");
    return false;
}

// Upload an SDL_Surface to an OpenGL texture. Returns 0 on failure.
// ── Immediate variant, built on the GPU from the texture already resident ────
//
// Why this exists, after the async variant path had already been made
// concurrent and given queue priority: none of that helped the case Aimer keeps
// seeing, because in that case there is nothing to wait for. The opening hand's
// art is preloaded by ScreenDuel::OnEnter, so by the time a card is drawn its
// full-resolution texture is ALREADY resident (`tex art=20/33MB` in the log,
// unchanged across the whole duel). The variant job then re-reads the same jpg
// off disk, re-decodes it, resamples and uploads — ~10ms of worker time and two
// or three frames of latency to produce pixels the GPU is already holding.
//
// So build it from those. Successive halving with a linear blit is a true box
// filter: each 2:1 step averages exactly the four texels it covers, which is the
// same reduction ResampleAreaRGBA performs, and the final step is never more than
// 2:1 so its four taps still cover the footprint. No file, no decode, no worker —
// the variant exists on the frame it is first asked for.
//
// This is the INTERIM image, not the final one. The CPU variant is still queued
// and still replaces this when it lands, because it is alpha-weighted and applies
// FadeEdgeAlpha, and that soft edge is what keeps a rotated hand card from
// showing a staircase. Losing it would trade one artifact for another. What this
// removes is the window in between, which is the part that was ugly.
//
// Entirely optional: if any entry point fails to resolve, the function returns 0
// and everything behaves exactly as it did before.
namespace {
typedef void (APIENTRY* PFN_GenFramebuffers)(GLsizei, GLuint*);
typedef void (APIENTRY* PFN_BindFramebuffer)(GLenum, GLuint);
typedef void (APIENTRY* PFN_FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef void (APIENTRY* PFN_DeleteFramebuffers)(GLsizei, const GLuint*);
typedef GLenum (APIENTRY* PFN_CheckFramebufferStatus)(GLenum);
typedef void (APIENTRY* PFN_BlitFramebuffer)(GLint, GLint, GLint, GLint,
                                             GLint, GLint, GLint, GLint,
                                             GLbitfield, GLenum);
PFN_GenFramebuffers        p_GenFB    = nullptr;
PFN_BindFramebuffer        p_BindFB   = nullptr;
PFN_FramebufferTexture2D   p_FBTex2D  = nullptr;
PFN_DeleteFramebuffers     p_DelFB    = nullptr;
PFN_CheckFramebufferStatus p_CheckFB  = nullptr;
PFN_BlitFramebuffer        p_BlitFB   = nullptr;
bool g_blit_tried = false, g_blit_ok = false;

enum : GLenum {
    KFB_READ = 0x8CA8, KFB_DRAW = 0x8CA9, KFB = 0x8D40,
    KFB_COLOR0 = 0x8CE0, KFB_COMPLETE = 0x8CD5,
    KFB_READ_BINDING = 0x8CAA, KFB_DRAW_BINDING = 0x8CA6,
};

bool BlitLoad() {
    if (g_blit_tried) return g_blit_ok;
    g_blit_tried = true;
    bool ok = true;
    auto get = [&](const char* n) { void* f = gfx::GetProcAddress(n); if (!f) ok = false; return f; };
    p_GenFB   = (PFN_GenFramebuffers)       get("glGenFramebuffers");
    p_BindFB  = (PFN_BindFramebuffer)       get("glBindFramebuffer");
    p_FBTex2D = (PFN_FramebufferTexture2D)  get("glFramebufferTexture2D");
    p_DelFB   = (PFN_DeleteFramebuffers)    get("glDeleteFramebuffers");
    p_CheckFB = (PFN_CheckFramebufferStatus)get("glCheckFramebufferStatus");
    p_BlitFB  = (PFN_BlitFramebuffer)       get("glBlitFramebuffer");
    g_blit_ok = ok;
    return g_blit_ok;
}

// ── Texture ids ──────────────────────────────────────────────────────────────
// Every cache in this file keeps a 32-bit texture id and hands it to ImGui
// through TexRef. On OpenGL (native or ANGLE) the id IS the GL texture name and
// both helpers are the identity, so nothing about the GL path changes. They are
// the one seam a native renderer replaces: there a Direct3D or Vulkan texture
// is a pointer that does not fit the caches' 32 bits, so its id indexes a table
// and TexRef returns the object the renderer backend expects.
// (See NATIVE_RENDERER.md.)
inline ImTextureID TexRef(GLuint id) {
    return gfx::Native() ? gpu::TexRef(id) : (ImTextureID)(intptr_t)id;
}
inline GLuint TexIdOf(ImTextureID t) { return gfx::Native() ? gpu::TexId(t) : (GLuint)(intptr_t)t; }
inline void TexDelete(GLuint id) {
    if (gfx::Native()) gpu::TexDestroy(id);
    else gfx::glDeleteTextures(1, &id);
}

// The one kind of texture this file makes: RGBA8, linear, clamped, level 0
// only; `px` may be null to allocate without filling. On OpenGL this is the
// exact call sequence every upload site used to spell out, and the caller
// still checks glGetError afterwards; natively a failure simply returns 0.
GLuint NewRgbaTexture(int w, int h, const void* px) {
    if (gfx::Native()) return gpu::TexCreate(w, h, px);
    GLuint t = 0;
    gfx::glGenTextures(1, &t);
    if (!t) return 0;
    gfx::glBindTexture(GL_TEXTURE_2D, t);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    return t;
}
// Replace rows [y, y+rows) of a texture made above; tightly packed RGBA.
void WriteRgbaRows(GLuint t, int y, int w, int rows, const void* px) {
    if (gfx::Native()) { gpu::TexWrite(t, 0, y, w, rows, px); return; }
    gfx::glBindTexture(GL_TEXTURE_2D, t);
    gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gfx::glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y, w, rows, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

// Allocate an empty RGBA texture with the sampler state every variant uses.
GLuint MakeRgbaTarget(int w, int h) {
    GLuint t = 0;
    gfx::glGenTextures(1, &t);
    if (!t) return 0;
    gfx::glBindTexture(GL_TEXTURE_2D, t);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    return t;
}

// Box-reduce `src` to dw x dh by repeated halving. Returns 0 on any failure,
// having cleaned up, so the caller simply falls back to what it did before.
GLuint GpuScaleTexture(GLuint src, int sw, int sh, int dw, int dh) {
    if (!src || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return 0;
    if (gfx::Native() || !BlitLoad()) return 0;   // natively the CPU variant serves

    GLint prev_read = 0, prev_draw = 0, prev_tex = 0;
    gfx::glGetIntegerv(KFB_READ_BINDING, &prev_read);
    gfx::glGetIntegerv(KFB_DRAW_BINDING, &prev_draw);
    gfx::glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);

    GLuint fb[2] = {0, 0};
    p_GenFB(2, fb);
    GLuint cur = src, scratch = 0, out = 0;
    int cw = sw, ch = sh;
    bool ok = (fb[0] && fb[1]);

    // Halve while a halving still leaves us at or above the target, so the last
    // blit is always a reduction of 2:1 or less.
    while (ok && (cw / 2 >= dw) && (ch / 2 >= dh) && (cw / 2 > 0) && (ch / 2 > 0)) {
        const int nw = cw / 2, nh = ch / 2;
        GLuint dst = MakeRgbaTarget(nw, nh);
        if (!dst) { ok = false; break; }
        p_BindFB(KFB_READ, fb[0]);
        p_FBTex2D(KFB_READ, KFB_COLOR0, GL_TEXTURE_2D, cur, 0);
        p_BindFB(KFB_DRAW, fb[1]);
        p_FBTex2D(KFB_DRAW, KFB_COLOR0, GL_TEXTURE_2D, dst, 0);
        if (p_CheckFB(KFB_READ) != KFB_COMPLETE || p_CheckFB(KFB_DRAW) != KFB_COMPLETE) {
            TexDelete(dst); ok = false; break;
        }
        p_BlitFB(0, 0, cw, ch, 0, 0, nw, nh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        if (scratch) TexDelete(scratch);
        scratch = dst; cur = dst; cw = nw; ch = nh;
    }

    if (ok) {
        out = MakeRgbaTarget(dw, dh);
        if (out) {
            p_BindFB(KFB_READ, fb[0]);
            p_FBTex2D(KFB_READ, KFB_COLOR0, GL_TEXTURE_2D, cur, 0);
            p_BindFB(KFB_DRAW, fb[1]);
            p_FBTex2D(KFB_DRAW, KFB_COLOR0, GL_TEXTURE_2D, out, 0);
            if (p_CheckFB(KFB_READ) == KFB_COMPLETE && p_CheckFB(KFB_DRAW) == KFB_COMPLETE) {
                p_BlitFB(0, 0, cw, ch, 0, 0, dw, dh, GL_COLOR_BUFFER_BIT, GL_LINEAR);

                // The RIM — and this is the part that was actually wrong.
                //
                // Aimer: "the entire rim of the cards are not smooth at first
                // frame". Not the artwork, the EDGE. The interim was a correct
                // box reduction of the interior and still looked wrong, because
                // the CPU variant does one more thing this did not:
                // FadeEdgeAlpha zeroes the ALPHA of the outermost one-pixel
                // border, leaving RGB untouched. That soft silhouette is the only
                // antialiasing a rotated hand card gets — AddImageQuad has none —
                // so without it the card's outline is a hard staircase, and it
                // popped smooth the moment the CPU variant replaced it. An
                // interim that does not match the final image just moves the
                // artifact rather than removing it.
                //
                // Reproduced exactly here, alpha only: a colour mask that admits
                // nothing but alpha, and four scissored clears over the border
                // strips. Uploading transparent pixels instead would zero RGB
                // too, and GL_LINEAR would then drag black out of the edge — the
                // dark halo the CPU filter is alpha-weighted specifically to
                // avoid.
                if (dw >= 3 && dh >= 3) {
                    GLboolean cm[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
                    GLfloat   cc[4] = {0, 0, 0, 0};
                    GLint     sb[4] = {0, 0, 0, 0};
                    gfx::glGetBooleanv(GL_COLOR_WRITEMASK, cm);
                    gfx::glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
                    gfx::glGetIntegerv(GL_SCISSOR_BOX, sb);
                    const GLboolean had_scissor = gfx::glIsEnabled(GL_SCISSOR_TEST);

                    gfx::glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
                    gfx::glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                    gfx::glEnable(GL_SCISSOR_TEST);
                    const GLint strips[4][4] = {
                        { 0,      0,      dw, 1  },   // bottom row
                        { 0,      dh - 1, dw, 1  },   // top row
                        { 0,      0,      1,  dh },   // left column
                        { dw - 1, 0,      1,  dh },   // right column
                    };
                    for (const auto& r : strips) {
                        gfx::glScissor(r[0], r[1], r[2], r[3]);
                        gfx::glClear(GL_COLOR_BUFFER_BIT);
                    }

                    if (!had_scissor) gfx::glDisable(GL_SCISSOR_TEST);
                    gfx::glScissor(sb[0], sb[1], sb[2], sb[3]);
                    gfx::glClearColor(cc[0], cc[1], cc[2], cc[3]);
                    gfx::glColorMask(cm[0], cm[1], cm[2], cm[3]);
                }
            }
            else { TexDelete(out); out = 0; }
        }
    }

    if (scratch) TexDelete(scratch);
    if (fb[0] || fb[1]) p_DelFB(2, fb);
    p_BindFB(KFB_READ, (GLuint)prev_read);
    p_BindFB(KFB_DRAW, (GLuint)prev_draw);
    gfx::glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
    return out;
}
} // namespace

GLuint UploadSurface(SDL_Surface* surf, int& w, int& h) {
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0);
    if (!conv) return 0;

    w = conv->w;
    h = conv->h;
    if (w <= 0 || h <= 0) { SDL_FreeSurface(conv); return 0; }

    // Ensure tightly-packed rows (pitch == w*4). If the surface is padded,
    // copy into a packed buffer so the GL upload is never garbled.
    const int packed_pitch = w * 4;
    unsigned char* pixels = static_cast<unsigned char*>(conv->pixels);
    std::vector<unsigned char> packed;
    if (conv->pitch != packed_pitch) {
        packed.resize((size_t)packed_pitch * h);
        for (int row = 0; row < h; ++row)
            std::memcpy(&packed[(size_t)row * packed_pitch],
                        pixels + (size_t)row * conv->pitch, packed_pitch);
        pixels = packed.data();
    }

    GlFlushErrors();
    GLuint tex = NewRgbaTexture(w, h, pixels);
    if (tex == 0) { SDL_FreeSurface(conv); return 0; }
    // A refused upload must not be cached as if it worked. Returning 0 sends the
    // caller down its existing "no texture" path (a flat panel now, a retry on a
    // later frame) instead of drawing from an undefined texture object.
    if (!GlUploadOk("sync", w, h)) {
        TexDelete(tex);
        SDL_FreeSurface(conv);
        return 0;
    }

    SDL_FreeSurface(conv);
    return tex;
}

// ── Sprites that are STORED smaller than the file on disk ────────────────────
// Measured, in a duel: `ui=63/130MB`, and the single biggest entry was
// fx/column_zap_spritesheet at 24.8MB. That sheet and the two zone-negated ones
// are gone now — the zone effects are drawn live (screen_duel_zonefx.cpp) — and
// the effect sheets left below are the next most over-sampled textures.
//
// Each is a 6x5 or 6x4 grid whose cells are drawn into ONE FIELD ZONE — roughly
// 120x160 screen pixels at 1080p. A 400x450 source cell in a 120x160 quad is
// throwing away nine of every ten texels it stores. Halving each dimension is a
// quarter of the memory for an image that is still oversampled at every window
// size we support.
//
// This is safe precisely because they are drawn with FRACTIONAL uvs computed
// from their grid (col/kCols, row/kRows) and never from the returned pixel size:
// DrawHitSplat ignores the w/h it is handed. A stored size
// change is therefore invisible to every call site.
//
// Anything not listed loads at full size, which is every card face and every
// gilded UI piece.
float UiLoadScale(const std::string& key) {
    struct Entry { const char* name; float scale; };
    static const Entry kTable[] = {
        { "fx/hit_splat_spritesheet",     0.5f },
        // Measured from the duel log's `top ui` line: 9.0MB each. The chain ring
        // is a 6x6 rotation sheet whose cell is drawn at a ring radius of about a
        // hundred screen pixels, and the spiral is an icon inside one card slot —
        // both are several times larger than anything they are ever drawn into.
        // Both use fractional or 0..1 uvs and only read w/h for an aspect ratio,
        // which uniform scaling preserves.
        { "chain_ring",                   0.5f },
        { "effects/spiral_ring_gold",     0.5f },
    };
    for (const Entry& e : kTable)
        if (key == e.name) return e.scale;
    return 1.0f;
}

// ── Persistent thumbnail cache (cache/thumbs) ────────────────────────────────
//
// A card face on disk is about 813x1185 and costs 4-17ms to decode. A deck-editor
// row draws it ~70px tall. Every thumbnail the editor has ever shown was made by
// decoding that megapixel file and box-filtering it down to a few kilobytes of
// pixels, and then the result was thrown away with the texture — so scrolling
// back past the same card ten seconds later, or opening the editor tomorrow,
// paid the whole decode again. That decode is the placeholder you see while
// scrolling fast; nothing else in the path is slow.
//
// So the FINISHED variant is kept on disk, keyed by (card id, height bucket).
// Loading one is a file read and an inflate of ~45-180KB of pixels: no image
// decode, no resample. Everything here runs on worker threads only — the render
// thread never opens one of these files.
//
// File: cache/thumbs/<card id>_<bucket>.kth
//   48-byte header (ThumbFileHeader, little-endian, no padding) followed by
//   `payload` bytes: the tightly packed RGBA rows exactly as they are uploaded
//   (edge alpha already faded), deflated when zlib is linked and it helps.
//
// A thumbnail is only as good as the artwork it was made from, so the header
// carries a fingerprint of the SOURCE file — size, last-write time and a hash of
// its path. The card editor rewriting a picture, or a repo update replacing one,
// changes the fingerprint and the stale thumbnail is deleted and rebuilt the
// next time it is asked for. The fingerprint is always taken BEFORE the source
// is decoded: if the file is replaced mid-decode the stored stamp is the old
// one, and the mismatch is caught on the next load rather than baked in.
//
// Nothing in here trusts the file. Every size is checked against the header and
// the header against the file length before a byte is used, and anything that
// does not add up is deleted and treated as a miss.
constexpr int         kThumbMaxBucket = 512;          // taller than this is not a thumbnail
constexpr uint64_t    kThumbDiskCap   = 400ull << 20; // folder ceiling
constexpr uint32_t    kThumbMagic     = 0x3148544Bu;  // "KTH1"
constexpr uint32_t    kThumbVersion   = 2;            // 2: finely shrunk, not averaged
constexpr const char* kThumbDir       = "cache/thumbs";

struct ThumbFileHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t w, h;            // pixel size of the payload once inflated
    uint32_t bucket;          // the height bucket it was built for (== h)
    uint32_t flags;           // bit 0: payload is zlib-deflated
    uint64_t src_size;        // ┐
    int64_t  src_mtime;       // ├ fingerprint of the artwork it was made from
    uint32_t src_path_hash;   // ┘
    uint32_t payload;         // bytes following this header
};
static_assert(sizeof(ThumbFileHeader) == 48, "thumbnail header must have no padding");

struct ThumbStamp { uint64_t size = 0; int64_t mtime = 0; uint32_t path_hash = 0; };

// Counters. Bumped on workers, read on the render thread for the log line, so
// they are atomics rather than something that needs a lock.
std::atomic<uint64_t> g_ts_hits{0};        // variants served from disk
std::atomic<uint64_t> g_ts_misses{0};      // variants that had to be decoded
std::atomic<uint64_t> g_ts_fails{0};       // no source / undecodable / too small
std::atomic<uint64_t> g_ts_read{0};        // bytes read from cache files
std::atomic<uint64_t> g_ts_wrote{0};       // bytes written to cache files
std::atomic<uint64_t> g_ts_folder{0};      // folder size as last counted
std::atomic<uint64_t> g_ts_warm_seen{0};   // warm-up: already cached
std::atomic<uint64_t> g_ts_warm_built{0};  // warm-up: built and stored

// Folder accounting. Taken by WORKERS only (the thumbnail workers and the main
// decode workers, when either stores a file) — never by the render thread, and
// never while g_async_mtx or g_thumb_mtx is held.
std::mutex g_tdisk_mtx;
bool       g_tdisk_scanned = false;   // guarded by g_tdisk_mtx
uint64_t   g_tdisk_total   = 0;       // guarded by g_tdisk_mtx

bool ThumbStampSource(const std::string& path, ThumbStamp& st) {
    std::error_code ec;
    const uintmax_t sz = fs::file_size(path, ec);
    if (ec) return false;
    const fs::file_time_type t = fs::last_write_time(path, ec);
    if (ec) return false;
    st.size  = (uint64_t)sz;
    st.mtime = (int64_t)t.time_since_epoch().count();
    uint32_t hsh = 2166136261u;                       // FNV-1a
    for (unsigned char ch : path) { hsh ^= ch; hsh *= 16777619u; }
    st.path_hash = hsh;
    return true;
}

std::string ThumbFilePath(uint32_t id, int bucket) {
    char b[96];
    std::snprintf(b, sizeof(b), "%s/%u_%d.kth", kThumbDir, (unsigned)id, bucket);
    return std::string(b);
}

// Create the folder on first use. Resolved once per session; if it cannot be
// made the cache is simply off and every request takes the decode path.
bool ThumbDirReady() {
    static std::atomic<int> s_state{0};               // 0 unknown, 1 ok, 2 unusable
    const int s = s_state.load();
    if (s != 0) return s == 1;
    std::error_code ec;
    fs::create_directories(kThumbDir, ec);
    const bool ok = fs::is_directory(kThumbDir, ec);
    s_state.store(ok ? 1 : 2);
    return ok;
}

// Count the folder and, if it is over the cap, delete oldest-written files until
// it is back to three quarters of it. Also clears temp files a crash left behind
// (older than an hour, so a file another worker is writing right now is safe).
// Call with g_tdisk_mtx held. Returns the folder's size afterwards.
uint64_t ThumbDiskSweepLocked() {
    struct Ent { fs::file_time_type t; uint64_t sz; fs::path p; };
    std::vector<Ent> files;
    uint64_t total = 0;
    std::error_code ec;
    const fs::file_time_type now = fs::file_time_type::clock::now();
    // Stepped with increment(ec) rather than a range-for: operator++ THROWS on
    // an I/O error, and an exception escaping a worker thread ends the process.
    for (fs::directory_iterator dit(kThumbDir,
                                    fs::directory_options::skip_permission_denied, ec), dend;
         !ec && dit != dend; dit.increment(ec)) {
        const fs::directory_entry& e = *dit;
        std::error_code e2;
        if (!e.is_regular_file(e2)) continue;
        const fs::path& p = e.path();
        const fs::file_time_type t = e.last_write_time(e2);
        if (e2) continue;
        if (p.extension() == ".tmp") {
            if (now - t > std::chrono::hours(1)) fs::remove(p, e2);
            continue;
        }
        if (p.extension() != ".kth") continue;
        const uintmax_t sz = e.file_size(e2);
        if (e2) continue;
        files.push_back(Ent{t, (uint64_t)sz, p});
        total += (uint64_t)sz;
    }
    if (total > kThumbDiskCap) {
        std::sort(files.begin(), files.end(),
                  [](const Ent& a, const Ent& b) { return a.t < b.t; });
        const uint64_t target = kThumbDiskCap / 4 * 3;
        for (const Ent& f : files) {
            if (total <= target) break;
            std::error_code e2;
            if (fs::remove(f.p, e2) && !e2)
                total = (total >= f.sz) ? total - f.sz : 0;
        }
    }
    return total;
}

// A file of `added` bytes was just stored. The folder is counted once, by the
// first store of the session, and after that only when a store pushes the
// running total over the cap — so the directory walk is a rare event, and it is
// always on a worker.
void ThumbDiskAccount(uint64_t added) {
    std::lock_guard<std::mutex> lk(g_tdisk_mtx);
    if (!g_tdisk_scanned) {
        g_tdisk_total   = ThumbDiskSweepLocked();     // includes the new file
        g_tdisk_scanned = true;
    } else {
        g_tdisk_total += added;
        if (g_tdisk_total > kThumbDiskCap) g_tdisk_total = ThumbDiskSweepLocked();
    }
    g_ts_folder.store(g_tdisk_total);
}

// Try to load a cached variant. `out` null means "only tell me whether a valid
// one exists" (the warm-up pass), which reads the header and nothing else.
// Returns false on a miss; a file that exists but is stale, truncated or corrupt
// is deleted on the way out so it is rebuilt instead of being tripped over again.
bool ThumbDiskLoad(uint32_t id, int bucket, const ThumbStamp& st,
                   std::vector<unsigned char>* out, int& w, int& h) {
    if (bucket <= 0 || bucket > kThumbMaxBucket) return false;
    const std::string fp = ThumbFilePath(id, bucket);
    bool bad = false;
    {
        std::ifstream f(fp, std::ios::binary);
        if (!f) return false;                          // plain miss
        ThumbFileHeader hd{};
        f.read(reinterpret_cast<char*>(&hd), (std::streamsize)sizeof(hd));
        if (f.gcount() != (std::streamsize)sizeof(hd)) bad = true;
        if (!bad && (hd.magic != kThumbMagic || hd.version != kThumbVersion ||
                     hd.bucket != (uint32_t)bucket || hd.h != (uint32_t)bucket ||
                     hd.w == 0 || hd.w > 4096u || hd.payload == 0 ||
                     (hd.flags & ~1u) != 0))
            bad = true;
        // Made from a different picture than the one on disk now.
        if (!bad && (hd.src_size != st.size || hd.src_mtime != st.mtime ||
                     hd.src_path_hash != st.path_hash))
            bad = true;
        const bool   deflated = !bad && (hd.flags & 1u) != 0;
        const size_t raw      = bad ? 0 : (size_t)hd.w * hd.h * 4;
        if (!bad && !deflated && (size_t)hd.payload != raw) bad = true;
        if (!bad &&  deflated && (size_t)hd.payload >= raw) bad = true;
        if (!bad) {
            // A truncated write (power loss, full disk) shows up here.
            std::error_code ec;
            const uintmax_t fsz = fs::file_size(fp, ec);
            if (ec || fsz != (uintmax_t)sizeof(hd) + (uintmax_t)hd.payload) bad = true;
        }
        if (!bad && out) {
            std::vector<unsigned char> buf((size_t)hd.payload);
            f.read(reinterpret_cast<char*>(buf.data()), (std::streamsize)buf.size());
            if (f.gcount() != (std::streamsize)buf.size()) {
                bad = true;
            } else if (deflated) {
#if defined(KAIDAN_HAVE_ZLIB)
                std::vector<unsigned char> px(raw);
                uLongf got = (uLongf)raw;
                if (uncompress(px.data(), &got, buf.data(), (uLong)buf.size()) == Z_OK &&
                    (size_t)got == raw)
                    out->swap(px);
                else
                    bad = true;
#else
                bad = true;   // written by a build with zlib; this one cannot read it
#endif
            } else {
                out->swap(buf);
            }
            if (!bad) g_ts_read.fetch_add((uint64_t)sizeof(hd) + hd.payload);
        }
        if (!bad) { w = (int)hd.w; h = (int)hd.h; }
    }   // stream closed here — Windows will not delete a file that is still open
    if (bad) {
        std::error_code ec;
        fs::remove(fp, ec);
        return false;
    }
    return true;
}

// Store a finished variant. Written to a temp file and renamed into place, so a
// reader can never see half of one and a crash mid-write leaves the previous
// file (or none) rather than a torn one.
void ThumbDiskStore(uint32_t id, int bucket, const ThumbStamp& st,
                    const std::vector<unsigned char>& px, int w, int h) {
    if (bucket <= 0 || bucket > kThumbMaxBucket) return;
    if (w <= 0 || w > 4096 || h != bucket) return;
    if (px.size() != (size_t)w * h * 4) return;
    if (!ThumbDirReady()) return;

    ThumbFileHeader hd{};
    hd.magic   = kThumbMagic;
    hd.version = kThumbVersion;
    hd.w = (uint32_t)w;  hd.h = (uint32_t)h;
    hd.bucket  = (uint32_t)bucket;
    hd.flags   = 0;
    hd.src_size      = st.size;
    hd.src_mtime     = st.mtime;
    hd.src_path_hash = st.path_hash;

    const unsigned char* payload = px.data();
    size_t n = px.size();
#if defined(KAIDAN_HAVE_ZLIB)
    // Level 1, as for the animation sheets: nearly all of the saving for a
    // fraction of the time, and it is the inflate that sits on the hot path.
    std::vector<unsigned char> z;
    {
        uLongf bound = compressBound((uLong)px.size());
        z.resize((size_t)bound);
        if (compress2(z.data(), &bound, px.data(), (uLong)px.size(), 1) == Z_OK &&
            (size_t)bound < px.size()) {
            payload  = z.data();
            n        = (size_t)bound;
            hd.flags = 1u;
        }
    }
#endif
    hd.payload = (uint32_t)n;

    const std::string fp = ThumbFilePath(id, bucket);
    // Unique per thread, so two workers storing the same card (the duel's variant
    // job and a thumbnail job can overlap) never write through the same temp.
    char suffix[32];
    std::snprintf(suffix, sizeof(suffix), ".%08x.tmp",
                  (unsigned)std::hash<std::thread::id>{}(std::this_thread::get_id()));
    const std::string tmp = fp + suffix;
    bool ok = false;
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (f) {
            f.write(reinterpret_cast<const char*>(&hd), (std::streamsize)sizeof(hd));
            f.write(reinterpret_cast<const char*>(payload), (std::streamsize)n);
            f.flush();
            ok = f.good();
        }
    }
    std::error_code ec;
    if (ok) {
        fs::rename(tmp, fp, ec);                       // replaces an existing file
        if (ec) ok = false;
    }
    if (!ok) { fs::remove(tmp, ec); return; }
    g_ts_wrote.fetch_add((uint64_t)sizeof(hd) + n);
    ThumbDiskAccount((uint64_t)sizeof(hd) + n);
}

// Read a picture. "one.png|two.png" is the second laid over the first, at the first's size (a card
// cover and its band). CPU only, any thread.
SDL_Surface* LoadPicture(const std::string& path) {
    const size_t cut = path.find('|');
    if (cut == std::string::npos) return IMG_Load(path.c_str());
    auto rgba = [](const std::string& p) {
        SDL_Surface* s = IMG_Load(p.c_str());
        SDL_Surface* c = s ? SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ABGR8888, 0) : nullptr;
        if (s) SDL_FreeSurface(s);
        return c;
    };
    SDL_Surface* under = rgba(path.substr(0, cut));
    SDL_Surface* over  = under ? rgba(path.substr(cut + 1)) : nullptr;
    if (over && over->w > 1 && over->h > 1 && under->w > 1 && under->h > 1) {
        const float sx = (float)(over->w - 1) / (float)(under->w - 1), sy = (float)(over->h - 1) / (float)(under->h - 1);
        for (int y = 0; y < under->h; ++y) {
            const float fy = (float)y * sy; const int y0 = std::min((int)fy, over->h - 2); const float ky = fy - (float)y0;
            const unsigned char *r0 = (const unsigned char*)over->pixels + (size_t)y0 * over->pitch, *r1 = r0 + over->pitch;
            unsigned char* to = (unsigned char*)under->pixels + (size_t)y * under->pitch;
            for (int x = 0; x < under->w; ++x, to += 4) {
                const float fx = (float)x * sx; const int x0 = std::min((int)fx, over->w - 2); const float kx = fx - (float)x0;
                const unsigned char *p[4] = { r0 + x0 * 4, r0 + x0 * 4 + 4, r1 + x0 * 4, r1 + x0 * 4 + 4 };
                const float w[4] = { (1 - kx) * (1 - ky) * p[0][3], kx * (1 - ky) * p[1][3], (1 - kx) * ky * p[2][3], kx * ky * p[3][3] };
                const float a = (w[0] + w[1] + w[2] + w[3]) / 255.0f;
                if (a <= 0.0f) continue;
                for (int c = 0; c < 3; ++c)
                    to[c] = (unsigned char)std::min(255.0f, (w[0] * p[0][c] + w[1] * p[1][c] + w[2] * p[2][c] + w[3] * p[3][c]) / 255.0f + (float)to[c] * (1.0f - a) + 0.5f);
                to[3] = (unsigned char)std::min(255.0f, a * 255.0f + (float)to[3] * (1.0f - a) + 0.5f);
            }
        }
    }
    if (over) SDL_FreeSurface(over);
    return under;
}

// Decode an image file to tightly packed RGBA. CPU only, any thread. The same
// three steps the async worker performs inline; kept separate so the thumbnail
// workers do not have to go through an AsyncJob to get pixels.
bool DecodeFileRGBA(const std::string& path, std::vector<unsigned char>& px,
                    int& w, int& h) {
    SDL_Surface* surf = LoadPicture(path);
    if (!surf) return false;
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0);
    SDL_FreeSurface(surf);
    if (!conv) return false;
    bool ok = false;
    if (conv->w > 0 && conv->h > 0) {
        w = conv->w; h = conv->h;
        const int packed_pitch = conv->w * 4;
        px.resize((size_t)packed_pitch * conv->h);
        const unsigned char* src = static_cast<const unsigned char*>(conv->pixels);
        for (int row = 0; row < conv->h; ++row)
            std::memcpy(&px[(size_t)row * packed_pitch],
                        src + (size_t)row * conv->pitch, (size_t)packed_pitch);
        ok = true;
    }
    SDL_FreeSurface(conv);
    return ok;
}

// Produce one card thumbnail on a worker: from the disk cache if a valid file is
// there, otherwise by the full decode → box filter → edge fade chain, storing
// the result for next time. `out` null is the warm-up form — make sure the file
// exists, hand back no pixels. `*built` reports whether the slow path ran.
bool ThumbProduce(uint32_t card, int bucket, std::vector<unsigned char>* out,
                  int& w, int& h, bool warm, bool* built) {
    if (built) *built = false;
    const std::string path = FindFile(card);
    if (path.empty()) { if (!warm) g_ts_fails.fetch_add(1); return false; }
    ThumbStamp st;
    const bool stamped = ThumbStampSource(path, st);   // BEFORE the decode
    if (stamped && ThumbDiskLoad(card, bucket, st, out, w, h)) {
        (warm ? g_ts_warm_seen : g_ts_hits).fetch_add(1);
        return true;
    }
    std::vector<unsigned char> px;
    int sw = 0, sh = 0;
    bool ok = DecodeFileRGBA(path, px, sw, sh);
    if (ok) {
        int tw = (int)((int64_t)sw * bucket / sh);
        if (tw < 1) tw = 1;
        // Refuses to upscale: artwork already at or under the bucket has no
        // thumbnail, and the caller falls back to the full image for it.
        ok = ResampleFineRGBA(px, sw, sh, tw, bucket);
    }
    if (!ok) { if (!warm) g_ts_fails.fetch_add(1); return false; }
    FadeEdgeAlpha(px, sw, sh);                         // identical to the variant job
    if (built) *built = true;
    (warm ? g_ts_warm_built : g_ts_misses).fetch_add(1);
    if (stamped) ThumbDiskStore(card, bucket, st, px, sw, sh);
    w = sw; h = sh;
    if (out) out->swap(px);
    return true;
}

// ── Thumbnail pipeline ───────────────────────────────────────────────────────
//
// Separate from the big async pipeline below on purpose, because everything that
// pipeline is tuned for is wrong for a thumbnail:
//
//   • its workers gate on a 48MB decoded-bytes backlog and charge every job at
//     least 1MB while it decodes, so a 45KB thumbnail queues behind — and is
//     paced like — a full-size sprite sheet;
//   • its uploader streams ONE job at a time in budgeted glTexSubImage2D slices,
//     each preceded by a null-pointer allocation and a glGetError sync;
//   • its queue is only ever reordered, never pruned, so a fast fling leaves
//     every row it passed queued ahead of the rows now on screen.
//
// A thumbnail wants the opposite on all three counts: its own worker so it never
// waits behind a 100MB decode, a single glTexImage2D with the pixels attached
// (dozens of them fit in a couple of milliseconds), and a queue that forgets
// what nobody is asking for any more.
//
// Results land in g_scaled_cache under the same (id, bucket) key GetScaled uses,
// so the two are one cache: the duel reuses what the editor made and vice versa.
//
// THREADING — every shared structure, and who touches it:
//   g_thumb_mtx guards g_thumb_queue, g_thumb_done, g_thumb_done_bytes,
//     g_thumb_purge, g_warm_ids / g_warm_next / g_warm_bucket / g_warm_busy and
//     g_thumb_quit. Render thread and thumbnail workers. Held only for queue
//     surgery — never across file I/O, a decode or a GL call, and never together
//     with g_async_mtx.
//   g_thumb_inflight, g_thumb_ready, g_thumb_workers and the plain counters are
//     RENDER THREAD ONLY. The per-frame prune reads g_thumb_inflight while
//     holding g_thumb_mtx; that is still the render thread reading its own data.
//   A ThumbJob belongs to exactly one side at a time: the queue (lock), then one
//     worker (no lock — nothing else can reach it), then g_thumb_done (lock),
//     then the render thread.
//   FindFile takes g_path_mtx, as it does for the other workers.
constexpr size_t   kThumbBudget      = 64u << 20;  // GPU bytes of live thumbnails
constexpr uint32_t kThumbIdleFrames  = 3600;       // ~60s undrawn before one is cold
constexpr uint32_t kThumbStaleMs     = 300;        // unasked-for this long → dequeued
constexpr uint32_t kThumbPopMs       = 45;         // on-screen wait that earns a fade
constexpr double   kThumbUploadMs    = 2.0;        // render-thread time per frame
constexpr size_t   kThumbDoneCap     = 16u << 20;  // finished pixels awaiting upload
constexpr int      kThumbNewPerFrame = 64;         // new look-ahead requests a frame
constexpr size_t   kThumbMaxInflight = 512;        // look-ahead stops queueing here
constexpr size_t   kThumbWarmMax     = 4000;       // ids one warm-up will cover

struct ThumbJob {
    uint64_t key = 0;
    uint32_t card = 0;
    int      bucket = 0;
    bool     visible = false;            // drawn last frame; only read under the lock
    std::vector<unsigned char> px;       // finished RGBA, edge already faded
    int      w = 0, h = 0;
    bool     failed = false;
};
// What the render thread remembers about a request that is somewhere in flight.
struct ThumbWant {
    uint32_t want_ms       = 0;   // last time anything asked (draw or look-ahead)
    uint32_t vis_frame     = 0;   // last frame a DRAW asked
    uint32_t first_draw_ms = 0;   // when it was first drawn as a placeholder; 0 = never
};

std::mutex               g_thumb_mtx;
std::condition_variable  g_thumb_cv;
std::deque<ThumbJob*>    g_thumb_queue;          // waiting for a worker
std::vector<ThumbJob*>   g_thumb_done;           // finished; waiting for the render thread
size_t                   g_thumb_done_bytes = 0; // pixels finished but not yet uploaded
std::vector<uint32_t>    g_thumb_purge;          // card ids whose files must go
std::vector<uint32_t>    g_warm_ids;             // background warm-up list
size_t                   g_warm_next   = 0;
int                      g_warm_bucket = 0;
bool                     g_warm_busy   = false;  // one worker warms at a time
bool                     g_warm_paused = false;  // nobody is drawing thumbnails
bool                     g_thumb_quit  = false;

std::unordered_map<uint64_t, ThumbWant> g_thumb_inflight;   // render thread only
std::deque<ThumbJob*>    g_thumb_ready;          // render thread only: taken, not uploaded
std::vector<std::thread> g_thumb_workers;        // render thread only
bool     g_thumb_start_failed   = false;
int      g_thumb_new_this_frame = 0;
int      g_thumb_calls          = 0;             // GetThumb/PreloadThumbAsync calls this frame
bool     g_warm_paused_shadow   = false;         // render thread's copy of g_warm_paused
uint32_t g_thumb_dropped        = 0;             // stale jobs pruned, for the log
uint32_t g_thumb_uploads        = 0;
double   g_thumb_up_worst       = 0.0;           // worst frame's upload ms
uint64_t g_thumb_logged_act     = 0;
uint32_t g_thumb_log_ms         = 0;

void ThumbWorkerMain() {
    // Below normal, for the reason AsyncWorkerMain gives: a thumbnail that lands
    // a frame late is invisible and a dropped frame is not.
#if defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
    for (;;) {
        ThumbJob* job = nullptr;
        bool     do_purge = false, do_warm = false;
        uint32_t id = 0;
        int      warm_bucket = 0;
        {
            std::unique_lock<std::mutex> lk(g_thumb_mtx);
            g_thumb_cv.wait(lk, [] {
                return g_thumb_quit || !g_thumb_purge.empty() ||
                       (!g_thumb_queue.empty() && g_thumb_done_bytes < kThumbDoneCap) ||
                       (!g_warm_busy && !g_warm_paused &&
                        g_warm_next < g_warm_ids.size());
            });
            if (g_thumb_quit) return;
            // Order matters: a purge first (so an invalidated card's files are
            // gone before its replacement is built), then real requests, and the
            // warm-up only when there is nothing anybody is waiting for.
            if (!g_thumb_purge.empty()) {
                id = g_thumb_purge.back();
                g_thumb_purge.pop_back();
                do_purge = true;
            } else if (!g_thumb_queue.empty() && g_thumb_done_bytes < kThumbDoneCap) {
                job = g_thumb_queue.front();
                g_thumb_queue.pop_front();
            } else {
                id          = g_warm_ids[g_warm_next++];
                warm_bucket = g_warm_bucket;
                g_warm_busy = true;
                do_warm     = true;
            }
        }
        if (do_purge) {
            for (int b = 64; b <= kThumbMaxBucket; b += 64) {
                std::error_code ec;
                fs::remove(ThumbFilePath(id, b), ec);
            }
            continue;
        }
        if (job) {
            job->failed = !ThumbProduce(job->card, job->bucket, &job->px,
                                        job->w, job->h, /*warm=*/false, nullptr);
            if (job->failed) { job->px.clear(); job->px.shrink_to_fit(); }
            std::lock_guard<std::mutex> lk(g_thumb_mtx);
            g_thumb_done_bytes += job->px.size();
            g_thumb_done.push_back(job);
            continue;
        }
        if (do_warm) {
            int  ww = 0, wh = 0;
            bool built = false;
            ThumbProduce(id, warm_bucket, nullptr, ww, wh, /*warm=*/true, &built);
            // The warm-up is the one thing here nobody is waiting for, so it
            // hands the core back after every item — a real pause after a decode,
            // a yield after a header check. On a two-core machine that core is
            // the render thread's.
            if (built) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            else       std::this_thread::yield();
            std::lock_guard<std::mutex> lk(g_thumb_mtx);
            g_warm_busy = false;
        }
    }
}

// Start the thumbnail workers on first use. Render thread only. One worker,
// two on a machine with cores to spare — these run alongside the main decode
// workers, and the same "do not starve the render thread" arithmetic that caps
// those applies to the sum. False means none could be started, and callers fall
// back to GetScaled, i.e. to exactly what happened before any of this existed.
bool ThumbWorkersStart() {
    if (!g_thumb_workers.empty()) return true;
    if (g_thumb_start_failed) return false;
    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned n  = (hw >= 8) ? 2u : 1u;
    try {
        for (unsigned i = 0; i < n; ++i)
            g_thumb_workers.emplace_back(ThumbWorkerMain);
    } catch (...) {
        // std::thread throws when the OS refuses; whatever did start still works.
    }
    if (g_thumb_workers.empty()) g_thumb_start_failed = true;
    return !g_thumb_workers.empty();
}

// Ask for a thumbnail. Render thread only. `visible` means a draw call is
// showing a placeholder for it right now; false is look-ahead. Returns false
// only when there is no worker to do it.
bool ThumbRequest(uint32_t card, int bucket, bool visible) {
    const uint64_t key = ScaledKey(card, bucket);
    auto it = g_thumb_inflight.find(key);
    if (it != g_thumb_inflight.end()) {
        // Already somewhere in flight: just say it is still wanted. This stamp
        // is what keeps a queued job from being pruned as stale.
        it->second.want_ms = g_tex_now_ms;
        if (visible) {
            it->second.vis_frame = g_tex_frame;
            if (it->second.first_draw_ms == 0) it->second.first_draw_ms = g_tex_now_ms | 1u;
        }
        return true;
    }
    if (!visible) {
        // Look-ahead is bounded twice over: so many new requests a frame, and
        // none at all once enough are in flight. A draw is never refused.
        if (g_thumb_new_this_frame >= kThumbNewPerFrame) return true;
        if (g_thumb_inflight.size() >= kThumbMaxInflight) return true;
    }
    if (!ThumbWorkersStart()) return false;
    if (!visible) ++g_thumb_new_this_frame;

    ThumbWant wnt;
    wnt.want_ms = g_tex_now_ms;
    if (visible) { wnt.vis_frame = g_tex_frame; wnt.first_draw_ms = g_tex_now_ms | 1u; }
    g_thumb_inflight[key] = wnt;

    ThumbJob* job = new ThumbJob;
    job->key = key; job->card = card; job->bucket = bucket; job->visible = visible;
    {
        std::lock_guard<std::mutex> lk(g_thumb_mtx);
        // What is on screen goes ahead of what is merely nearby.
        if (visible) g_thumb_queue.push_front(job);
        else         g_thumb_queue.push_back(job);
    }
    g_thumb_cv.notify_one();
    return true;
}

inline float FadeFromBorn(uint32_t born_ms) {
    if (born_ms == 0) return 1.0f;
    // Signed: the stamp has its low bit forced on (0 is reserved for "no fade"),
    // so it can sit one millisecond in the future, and an unsigned difference
    // would read that as 49 days old — full alpha for one frame, then the fade.
    int32_t age = (int32_t)(SDL_GetTicks() - born_ms);
    if (age < 0) age = 0;
    if (age >= 160) return 1.0f;
    const float t = (float)age / 160.0f;
    return 1.0f - (1.0f - t) * (1.0f - t);            // ease-out, same as ArtFade
}

// Keep live thumbnails under kThumbBudget: least recently drawn first, and never
// one touched in the last couple of frames. Called from BeginFrame only, before
// this frame has recorded a draw command, so deleting on the spot is safe (the
// same argument SweepArtCaches makes).
void TrimThumbsToBudget() {
    if (g_thumb_bytes <= kThumbBudget) return;
    static thread_local std::vector<std::pair<uint32_t, uint64_t>> cold;
    cold.clear();  // (last used frame, key)
    for (const auto& kv : g_scaled_cache) {
        if (!kv.second.thumb || kv.second.t.id == 0) continue;
        if (g_tex_frame - kv.second.used <= 2u) continue;
        cold.emplace_back(kv.second.used, kv.first);
    }
    std::sort(cold.begin(), cold.end());
    const size_t target = kThumbBudget / 4 * 3;
    for (const auto& c : cold) {
        if (g_thumb_bytes <= target) break;
        auto it = g_scaled_cache.find(c.second);
        if (it == g_scaled_cache.end()) continue;
        TexDelete(it->second.t.id);
        ScaledUncharge(it->second);
        g_scaled_cache.erase(it);
    }
}

// Take finished thumbnails from the workers and put them on the GPU. Render
// thread, from BeginFrame.
//
// One glTexImage2D each, pixels attached. A row thumbnail is 88x128 — 45KB — so
// there is nothing to slice and nothing to budget in megabytes; what is bounded
// instead is TIME (kThumbUploadMs a frame, first one always proceeds), which is
// the currency that stays right on a slow GPU. The error check is one
// glGetError for the whole batch rather than one per texture, because on several
// drivers that call is itself the sync point.
void PumpThumbUploads() {
    {
        std::lock_guard<std::mutex> lk(g_thumb_mtx);
        for (ThumbJob* j : g_thumb_done) g_thumb_ready.push_back(j);
        g_thumb_done.clear();
    }
    if (g_thumb_ready.empty()) return;

    const Uint64 pc0  = SDL_GetPerformanceCounter();
    const double freq = (double)SDL_GetPerformanceFrequency();
    auto elapsed_ms = [&]() {
        return (freq > 0.0)
             ? (double)(SDL_GetPerformanceCounter() - pc0) * 1000.0 / freq : 0.0;
    };

    size_t freed = 0;
    int    done  = 0;
    static thread_local std::vector<uint64_t> batch;
    batch.clear(); // reuse staging keys across upload bursts
    GlFlushErrors();
    while (!g_thumb_ready.empty()) {
        if (done > 0 && elapsed_ms() >= kThumbUploadMs) break;
        ThumbJob* job = g_thumb_ready.front();
        g_thumb_ready.pop_front();
        freed += job->px.size();
        ++done;

        auto inf = g_thumb_inflight.find(job->key);
        if (inf == g_thumb_inflight.end()) {
            // Cancelled while a worker had it (Invalidate, or pruned as stale).
            // The cache file it wrote is still good; the pixels are not wanted.
            delete job;
            continue;
        }
        const ThumbWant wnt = inf->second;
        g_thumb_inflight.erase(inf);

        auto ex = g_scaled_cache.find(job->key);
        if (ex != g_scaled_cache.end() && ex->second.t.id != 0) {
            // GetScaled got there first (a GPU interim or its own variant).
            delete job;
            continue;
        }
        ScaledTex s;
        s.used  = g_tex_frame;
        s.thumb = true;
        s.t     = Tex{0, 0, 0, 3};                     // a resolved miss until proven otherwise
        const bool usable = !job->failed && job->w > 0 && job->h > 0 &&
                            job->px.size() >= (size_t)job->w * job->h * 4;
        if (usable) {
            const GLuint id = NewRgbaTexture(job->w, job->h, job->px.data());
            if (id) {
                s.t = Tex{id, job->w, job->h, 0};
                // Fade only what the eye was already waiting on. A thumbnail
                // that was never drawn as a placeholder (look-ahead), or was one
                // for a frame or two (a cache hit), is simply there.
                const uint32_t now = SDL_GetTicks();
                if (wnt.first_draw_ms != 0 &&
                    (int32_t)(now - wnt.first_draw_ms) > (int32_t)kThumbPopMs)
                    s.born_ms = now | 1u;
                g_thumb_bytes += (size_t)job->w * job->h * 4;
                batch.push_back(job->key);
                ++g_thumb_uploads;
            }
        }
        g_scaled_cache[job->key] = s;
        delete job;
    }
    // One check for the batch. A refused upload leaves a texture object that is
    // valid but undefined (see GlUploadOk), and there is no telling which one it
    // was — so on any error the whole batch is withdrawn and marked unbuildable,
    // which sends those cards to the full-size art instead of drawing garbage.
    if (!batch.empty() && gfx::glGetError() != GL_NO_ERROR) {
        GlFlushErrors();
        engine::DebugLog("[thumb] UPLOAD FAILED for a batch of %d — falling back to full art\n",
                         (int)batch.size());
        for (uint64_t k : batch) {
            auto it = g_scaled_cache.find(k);
            if (it == g_scaled_cache.end() || it->second.t.id == 0) continue;
            TexDelete(it->second.t.id);
            ScaledUncharge(it->second);
            it->second.t = Tex{0, 0, 0, 3};
            it->second.born_ms = 0;
        }
    }
    const double ms = elapsed_ms();
    if (ms > g_thumb_up_worst) g_thumb_up_worst = ms;
    {
        std::lock_guard<std::mutex> lk(g_thumb_mtx);
        g_thumb_done_bytes = (g_thumb_done_bytes >= freed) ? g_thumb_done_bytes - freed : 0;
    }
    g_thumb_cv.notify_all();                           // the done-cap may have reopened
    TrimThumbsToBudget();
}

// Once per presented frame, from BeginFrame: forget what nobody wants, put what
// is on screen first, upload what is finished, and say how it is going.
void ThumbBeginFrame() {
    g_thumb_new_this_frame = 0;

    // The warm-up only runs while something is actually drawing thumbnails. The
    // deck editor has no exit hook to cancel it from, and a search that matched
    // four thousand cards would otherwise keep a worker decoding through the
    // test duel the player just started — exactly when the render thread can
    // least spare a core. No GetThumb/PreloadThumbAsync call in the frame that
    // just ended means no thumbnail screen is up; the list resumes where it
    // stopped when one is. The lock is taken only when the answer changes.
    {
        const bool pause = (g_thumb_calls == 0);
        g_thumb_calls = 0;
        if (pause != g_warm_paused_shadow) {
            g_warm_paused_shadow = pause;
            {
                std::lock_guard<std::mutex> lk(g_thumb_mtx);
                g_warm_paused = pause;
            }
            if (!pause) g_thumb_cv.notify_one();
        }
    }

    // The prune. PromoteWantedCards only ever REORDERS the big queue, which is
    // fine for a deck's worth of jobs and wrong for a list of thousands: fling
    // the scrollbar and every row that flashed past stays queued, each one a
    // full decode on a cold cache, all of it ahead of nothing but the rows being
    // looked at only because those were pushed to the front. Here a job that has
    // not been asked for again within kThumbStaleMs is deleted outright. Rows on
    // screen and rows in the look-ahead window are re-requested every frame, so
    // they can never go stale; a job a worker has already taken is not in this
    // queue and simply finishes.
    if (!g_thumb_inflight.empty()) {
        std::lock_guard<std::mutex> lk(g_thumb_mtx);
        if (!g_thumb_queue.empty()) {
            for (auto it = g_thumb_queue.begin(); it != g_thumb_queue.end(); ) {
                ThumbJob* j = *it;
                auto f = g_thumb_inflight.find(j->key);
                if (f == g_thumb_inflight.end() ||
                    g_tex_now_ms - f->second.want_ms > kThumbStaleMs) {
                    if (f != g_thumb_inflight.end()) g_thumb_inflight.erase(f);
                    delete j;
                    it = g_thumb_queue.erase(it);
                    ++g_thumb_dropped;
                } else {
                    // Drawn during the frame that just ended?
                    j->visible = f->second.vis_frame != 0 &&
                                 g_tex_frame - f->second.vis_frame <= 1u;
                    ++it;
                }
            }
            std::stable_partition(g_thumb_queue.begin(), g_thumb_queue.end(),
                                  [](ThumbJob* j) { return j->visible; });
        }
    }

    PumpThumbUploads();

    // One line when the cache is first used and then every five seconds while
    // anything is happening, so engine_log.txt can answer "is it working" with
    // numbers: `disk hit` should dwarf `miss` on any run after the first.
    const uint64_t act = g_ts_hits.load() + g_ts_misses.load() + g_ts_fails.load() +
                         g_ts_warm_seen.load() + g_ts_warm_built.load();
    if (act != g_thumb_logged_act &&
        (g_thumb_logged_act == 0 || g_tex_now_ms - g_thumb_log_ms >= 5000u)) {
        size_t queued = 0, warm_left = 0;
        {
            std::lock_guard<std::mutex> lk(g_thumb_mtx);
            queued    = g_thumb_queue.size();
            warm_left = (g_warm_next < g_warm_ids.size()) ? g_warm_ids.size() - g_warm_next : 0;
        }
        int live = 0;
        for (const auto& kv : g_scaled_cache)
            if (kv.second.thumb && kv.second.t.id) ++live;
        const double mb = 1024.0 * 1024.0;
        engine::DebugLog(
            "[perf] thumbs disk hit=%llu miss=%llu fail=%llu read=%.1fMB wrote=%.1fMB "
            "folder=%.0fMB | warm cached=%llu built=%llu left=%u | live=%d/%.1fMB "
            "inflight=%u queued=%u dropped=%u uploads=%u worst=%.2fms\n",
            (unsigned long long)g_ts_hits.load(), (unsigned long long)g_ts_misses.load(),
            (unsigned long long)g_ts_fails.load(),
            (double)g_ts_read.load() / mb, (double)g_ts_wrote.load() / mb,
            (double)g_ts_folder.load() / mb,
            (unsigned long long)g_ts_warm_seen.load(),
            (unsigned long long)g_ts_warm_built.load(), (unsigned)warm_left,
            live, (double)g_thumb_bytes / mb,
            (unsigned)g_thumb_inflight.size(), (unsigned)queued,
            (unsigned)g_thumb_dropped, (unsigned)g_thumb_uploads, g_thumb_up_worst);
        g_thumb_logged_act = act;
        g_thumb_log_ms     = g_tex_now_ms;
        g_thumb_up_worst   = 0.0;
    }
}

// Stop the thumbnail workers and free whatever is still in flight. From Shutdown.
void ShutdownThumbs() {
    {
        std::lock_guard<std::mutex> lk(g_thumb_mtx);
        g_thumb_quit = true;
    }
    g_thumb_cv.notify_all();
    for (std::thread& w : g_thumb_workers)
        if (w.joinable()) w.join();
    g_thumb_workers.clear();
    g_thumb_quit = false;
    g_thumb_start_failed = false;
    for (ThumbJob* j : g_thumb_queue) delete j;
    g_thumb_queue.clear();
    for (ThumbJob* j : g_thumb_done) delete j;
    g_thumb_done.clear();
    for (ThumbJob* j : g_thumb_ready) delete j;
    g_thumb_ready.clear();
    g_thumb_done_bytes = 0;
    g_thumb_purge.clear();
    g_warm_ids.clear();
    g_warm_next = 0;
    g_warm_busy = false;
    g_warm_paused = false;
    g_warm_paused_shadow = false;
    g_thumb_calls = 0;
    g_thumb_inflight.clear();
}

// ── Async preload pipeline ───────────────────────────────────────────────────
// Big sprites (the old summon cut-in sheets were thousands of pixels per side) are
// too heavy to decode OR upload in one go on the render thread — either way is
// a visible hitch. So preloads run in two decoupled stages:
//   1. DECODE on a background worker thread (IMG_Load + convert + tight-pack —
//      pure CPU work, no GL calls, safe off-thread).
//   2. UPLOAD on the render thread inside BeginFrame, a few MB of rows per
//      frame via glTexSubImage2D, so no single frame pays the whole transfer.
// When the last slice lands, the finished texture is published into g_ui_cache
// and GetUI starts returning it — callers never know it happened in pieces.
struct AsyncJob {
    std::string key;                     // pending-key (and g_ui_cache key for UI jobs)
    std::string path;                    // resolved file to decode ("" = resolve on worker)
    // True decoded size, captured before any path is allowed to release `pixels`.
    // The backlog is charged this and MUST be refunded the same number: reading
    // pixels.size() at refund time silently subtracted 0 once a path had freed
    // the buffer, which pins g_upload_bytes above the gate and stops every
    // decode worker in the process for the rest of the session.
    size_t   decoded_size = 0;
    uint32_t card_id = 0;                // nonzero → publish into g_cache (card art)
    bool     urgent = false;             // jump the decode and upload queues
    // Pre-filtered VARIANT jobs (see GetScaled / GetUIScaled). scale_bucket is
    // the target height; the worker resamples to it and fades the edge alpha,
    // which is the whole 4.7-9.8ms chain those two used to run inside a frame.
    // scale_card nonzero publishes into g_scaled_cache under ScaledKey; zero with
    // a nonzero bucket is a NAMED variant and publishes into g_ui_cache under
    // `key`, which is already "name@bucket" — the same slot GetUIScaled reads.
    int      scale_bucket = 0;
    uint32_t scale_card   = 0;
    bool     scale_plain  = false;       // leave its outline as it is (no FadeEdgeAlpha)
    uint32_t closeup_id = 0;             // nonzero → close-up art: resolve from the
                                         // Closeup index, bake the outline, publish
                                         // into g_cu_cache (takes precedence over
                                         // card_id, which close-up jobs leave at 0)
    std::vector<unsigned char> pixels;   // tightly-packed ABGR8888 (decode result)
    int    w = 0, h = 0;
    bool   failed = false;
    GLuint tex = 0;                      // created lazily on the render thread
    int    rows_done = 0;                // upload progress
    // Decoded-size estimate computed by the QUEUEING side, when it already knows
    // the path. See the worker's backlog charge for why this exists.
    size_t est = 0;
    size_t reserved = 0;                 // bytes charged to g_upload_bytes while
                                         // this job is DECODING (see the backlog
                                         // gate in AsyncWorkerMain)
};

std::mutex               g_async_mtx;
std::condition_variable  g_async_cv;
std::deque<AsyncJob*>    g_decode_queue;   // waiting for a worker
std::deque<AsyncJob*>    g_upload_queue;   // decoded; waiting for GL slices
size_t                   g_upload_bytes = 0;  // decoded bytes sitting in g_upload_queue
// A hash set, not a vector: every not-yet-resident sprite asks "is my job in
// flight?" once per draw call, under g_async_mtx, and a linear scan of string
// compares there was thousands of compares per frame while a deck streamed in.
std::unordered_set<std::string> g_pending_keys;   // keys anywhere in the pipeline

// Render-thread-only mirror of the CARD-ART jobs in flight, keyed by card id.
// Lets Get() answer "not yet" for a loading card with one integer hash probe —
// no string build, no mutex — which is the hot path while a list scrolls.
std::unordered_set<uint32_t> g_card_inflight;
// Cards that were actually DRAWN (asked for via Get) while still loading. At
// the top of the next frame their decode jobs are moved to the front of the
// queue, so what is on screen right now decodes before speculative prefetch
// and before cards that have already scrolled out of view.
std::vector<uint32_t>        g_card_wanted;
// When each card's art became resident (ms). Drives ArtFade().
std::unordered_map<uint32_t, uint32_t> g_card_born;
std::vector<std::thread> g_workers;
bool                     g_worker_quit    = false;

// How far decode may run ahead of upload, in DECODED bytes. One huge sprite
// fills this alone — matching the old "2 jobs ahead" behavior — while 512x512 card arts (~1MB each) can pile up ~48 deep, so a whole deck's
// art decodes in parallel without waiting on the per-frame upload pacing.
constexpr size_t kMaxUploadBacklog = 48u << 20;

// Estimated DECODED size of an image file, used to charge a job against the
// backlog while it is still being decoded.
//
// The gate above only ever counted bytes that had ALREADY finished decoding, so
// during the decode itself a job weighed nothing: every idle worker would pop
// another job and three huge sprite sheets could be held in memory, fully
// decoded and uncompressed, at the same time — several hundred megabytes of
// transient CPU-side allocation that the backlog limit was written to prevent.
// Charging an estimate up front makes the limit mean what it says.
//
// PNG compresses these sheets by roughly 6:1, so file_size * 6 is a serviceable
// guess; it does not have to be accurate, only big enough that one huge sheet
// fills the backlog on its own and small enough that ordinary card arts still
// decode many-at-once. The estimate is replaced by the true size the moment the
// decode finishes, so a bad guess costs nothing beyond a little pacing.
size_t EstimateDecodedBytes(const std::string& path) {
    std::error_code ec;
    uintmax_t fsz = fs::file_size(path, ec);
    if (ec || fsz == 0) return 4u << 20;            // unknown → a modest charge
    size_t est = (size_t)fsz * 6u;
    if (est < (1u << 20))        est = 1u << 20;
    if (est > kMaxUploadBacklog) est = kMaxUploadBacklog;
    return est;
}

bool IsPendingLocked(const std::string& key) {
    return g_pending_keys.find(key) != g_pending_keys.end();
}

void RemovePendingLocked(const std::string& key) {
    g_pending_keys.erase(key);
}

std::string FindUIFile(const char* name);
constexpr char kBadgeAtlas[] = "icons/log_atlas";
constexpr const char* kBadges[] = {"icons/log_you", "icons/log_opponent", "icons/log_system",
                                   "icons/log_monster", "icons/log_spell", "icons/log_trap"};
constexpr int kBadgeSize = 128, kCell = kBadgeSize + 2;
constexpr int kAtlasW = kCell * 3, kAtlasH = kCell * 2;

// "icons/log_atlas", or "icons/log_atlas@18" for the same six at the 18 pixels they are drawn at.
bool IsBadgeAtlas(const std::string& key) {
    constexpr size_t n = sizeof(kBadgeAtlas) - 1;
    return key.compare(0, n, kBadgeAtlas) == 0 && (key.size() == n || key[n] == '@');
}
int BadgeAtlasPx(const std::string& key) {
    const size_t at = key.find('@');
    const int px = at == std::string::npos ? kBadgeSize : std::atoi(key.c_str() + at + 1);
    return px >= 4 && px < kBadgeSize ? px : kBadgeSize;
}

// Pack the badges on a decode worker, each finely shrunk to the size asked for. Duplicate the
// border so bilinear samples at each edge match an individually clamped texture.
bool BuildBadgeAtlas(AsyncJob& job) {
    const int size = BadgeAtlasPx(job.key), cell = size + 2;
    job.w = cell * 3;
    job.h = cell * 2;
    job.pixels.resize((size_t)job.w * job.h * 4);
    for (int i = 0; i < 6; ++i) {
        const auto path = FindUIFile(kBadges[i]);
        SDL_Surface* src = path.empty() ? nullptr : IMG_Load(path.c_str());
        if (!src) return false;
        SDL_Surface* rgba = src->w == kBadgeSize && src->h == kBadgeSize
            ? SDL_ConvertSurfaceFormat(src, SDL_PIXELFORMAT_ABGR8888, 0) : nullptr;
        SDL_FreeSurface(src);
        if (!rgba) return false;
        std::vector<unsigned char> px((size_t)kBadgeSize * kBadgeSize * 4);
        for (int y = 0; y < kBadgeSize; ++y)
            std::memcpy(&px[(size_t)y * kBadgeSize * 4], static_cast<unsigned char*>(rgba->pixels) + y * rgba->pitch, kBadgeSize * 4);
        SDL_FreeSurface(rgba);
        int w = kBadgeSize, h = kBadgeSize;
        if (size < kBadgeSize && !ResampleFineRGBA(px, w, h, size, size)) return false;
        for (int y = 0; y < cell; ++y) {
            const int sy = y == 0 ? 0 : (y == cell-1 ? size-1 : y-1);
            const unsigned char* row = &px[(size_t)sy * size * 4];
            auto* dst = job.pixels.data() + ((size_t)(i/3*cell+y)*job.w + i%3*cell)*4;
            std::memcpy(dst, row, 4);
            std::memcpy(dst+4, row, size*4);
            std::memcpy(dst+4*(cell-1), row+4*(size-1), 4);
        }
    }
    return true;
}

void AsyncWorkerMain() {
    // Below-normal priority, set from inside the thread so it applies to this
    // thread whatever created it.
    //
    // Decode work is never urgent: nothing on screen is waiting for a specific
    // texture, and a sprite that arrives two frames later is invisible. A DROPPED
    // FRAME is not invisible. At equal priority the OS is entitled to schedule a
    // decoder over the render thread, and on a machine with few cores it will —
    // which is the entire mechanism behind "the game stutters while a duel
    // loads". Lowering these threads costs a little load time and buys smooth
    // frames, which is the right side of that trade on every machine.
#if defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
    for (;;) {
        AsyncJob* job = nullptr;
        {
            std::unique_lock<std::mutex> lk(g_async_mtx);
            // Gate on decoded-bytes backlog (see kMaxUploadBacklog) so decode
            // never runs unboundedly ahead of the per-frame GPU uploads.
            g_async_cv.wait(lk, [] {
                return g_worker_quit ||
                       (!g_decode_queue.empty() && g_upload_bytes < kMaxUploadBacklog);
            });
            if (g_worker_quit) return;
            job = g_decode_queue.front();
            g_decode_queue.pop_front();
            // Charge this job against the backlog for the whole of its decode.
            // UI jobs already know their file, so they can be charged accurately
            // right here; card and close-up jobs resolve their path below and are
            // re-charged then (a small placeholder until they do).
            // A FLAT placeholder, never a file_size() call: this runs with
            // g_async_mtx held, that mutex is on the render thread's hot path
            // (PumpAsyncUploads takes it once per job, GetUI takes it for every
            // pending check), and a filesystem stat is a syscall of unbounded
            // duration on a cold cache or a network drive. With the workers now
            // at below-normal priority it is worse than it looks: Windows locks
            // have no priority inheritance, so a worker preempted inside the stat
            // holds the render thread out for a whole scheduling quantum — the
            // exact hitch the priority change exists to prevent. The accurate
            // charge happens a few lines below, outside the lock, for every job
            // kind, so nothing is lost by not doing it here.
            // Charge the REAL estimate when the queueing side already knew the
            // path, and only fall back to the flat placeholder when it did not.
            //
            // The placeholder alone is what let memory spike. The backlog gate
            // above admits a worker while g_upload_bytes is under the cap, and
            // the charge happens after the job is popped — so with a flat 4MB
            // charge, three workers could each admit themselves and only THEN
            // discover they were holding a huge sprite sheet. Aimer's log caught
            // the result exactly: private bytes peaked at 606MB while the
            // caches reported nothing new resident — the spike was the raw
            // decode buffers, held concurrently, and invisible to the accounting.
            //
            // Charging the true size here, under the same lock that pops the
            // job, means the next worker's gate check sees it and waits. The
            // estimate itself is computed by the caller OUTSIDE this lock — the
            // comment above about never stat-ing a file while holding it still
            // stands.
            job->reserved = job->est ? job->est : (4u << 20);
            g_upload_bytes += job->reserved;
        }
        // Card jobs resolve their path here, on the worker — the very first
        // resolution builds the whole path index (a one-time recursive walk of
        // the pics folders), and doing that off-thread keeps it out of a frame.
        if (job->path.empty() && job->card_id != 0)
            job->path = FindFile(job->card_id);
        // Close-up jobs resolve against their own (much smaller) index — also on
        // the worker, so the folder scan never lands inside a frame.
        if (job->path.empty() && job->closeup_id != 0)
            job->path = FindCloseupFile(job->closeup_id);
        // Path known now: swap the placeholder charge for a real estimate. This
        // job is already past the gate, so this only paces the OTHER workers.
        if (!job->path.empty()) {
            const size_t est = EstimateDecodedBytes(job->path);
            std::lock_guard<std::mutex> lk(g_async_mtx);
            g_upload_bytes = (g_upload_bytes >= job->reserved)
                           ? g_upload_bytes - job->reserved : 0;
            job->reserved  = est;
            g_upload_bytes += est;
        }
        // Card-art VARIANT: the finished pixels may already be on disk from an
        // earlier session (see the thumbnail cache above). A hit replaces the
        // whole decode-resample-fade chain below with a file read. Card art
        // only — named sprites have no fingerprinted cache — and no lock is
        // held here.
        bool       thumb_hit     = false;
        bool       thumb_stamped = false;
        ThumbStamp thumb_stamp;
        if (!job->path.empty() && job->scale_card != 0 &&
            job->scale_bucket > 0 && job->scale_bucket <= kThumbMaxBucket) {
            thumb_stamped = ThumbStampSource(job->path, thumb_stamp);   // BEFORE decoding
            if (thumb_stamped &&
                ThumbDiskLoad(job->scale_card, job->scale_bucket, thumb_stamp,
                              &job->pixels, job->w, job->h)) {
                thumb_hit = true;
                g_ts_hits.fetch_add(1);
            }
        }
        if (IsBadgeAtlas(job->key)) {
            job->failed = !BuildBadgeAtlas(*job);
        } else if (job->path.empty()) {
            job->failed = true;
        } else if (thumb_hit) {
            // job->pixels / w / h are the finished variant; nothing left to do.
        } else {
            // Decode + convert + tight-pack. CPU only — no GL on this thread.
            SDL_Surface* surf = LoadPicture(job->path);
            if (surf) {
                SDL_Surface* conv = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0);
                SDL_FreeSurface(surf);
                if (conv && conv->w > 0 && conv->h > 0) {
                    job->w = conv->w; job->h = conv->h;
                    const int packed_pitch = conv->w * 4;
                    job->pixels.resize((size_t)packed_pitch * conv->h);
                    const unsigned char* src = static_cast<const unsigned char*>(conv->pixels);
                    for (int row = 0; row < conv->h; ++row)
                        std::memcpy(&job->pixels[(size_t)row * packed_pitch],
                                    src + (size_t)row * conv->pitch, packed_pitch);
                    // Store-time downscale for the over-sampled effect sheets
                    // (see UiLoadScale). Done HERE, on the worker, so the full
                    // resolution never reaches the GPU and never occupies the
                    // cache — a variant built later would leave the original
                    // resident, which is the opposite of the point. Named jobs
                    // only: card faces and close-ups keep their own paths.
                    if (job->card_id == 0 && job->closeup_id == 0) {
                        const float sc = UiLoadScale(job->key);
                        if (sc > 0.0f && sc < 1.0f) {
                            int tw = (int)((float)job->w * sc);
                            int th = (int)((float)job->h * sc);
                            if (tw < 1) tw = 1;
                            if (th < 1) th = 1;
                            ResampleAreaRGBA(job->pixels, job->w, job->h, tw, th);
                        }
                    }
                    // Pre-filtered variant: the same decode-resample-fade chain
                    // GetScaled and GetUIScaled ran on the render thread, moved
                    // here. ResampleAreaRGBA takes w/h by reference and updates
                    // them, so FadeEdgeAlpha below sees the NEW size — matching
                    // the synchronous version exactly, which relied on the same
                    // property.
                    if (job->scale_bucket > 0 && job->h > 0) {
                        int th = job->scale_bucket;
                        int tw = (int)((int64_t)job->w * th / job->h);
                        if (tw < 1) tw = 1;
                        if (ResampleFineRGBA(job->pixels, job->w, job->h, tw, th)) {
                            if (!job->scale_plain) FadeEdgeAlpha(job->pixels, job->w, job->h);
                            // Keep the result, so this decode is the last one
                            // this card ever needs at this size.
                            if (thumb_stamped) {
                                g_ts_misses.fetch_add(1);
                                ThumbDiskStore(job->scale_card, job->scale_bucket,
                                               thumb_stamp, job->pixels, job->w, job->h);
                            }
                        } else {
                            job->failed = true;
                        }
                    }
                    // Trace the purple silhouette outline now, off the render
                    // thread. This resizes the buffer (it pads for the line), so
                    // it must run before the upload stage reads w/h.
                    if (job->closeup_id != 0)
                        BakeCloseupOutline(job->pixels, job->w, job->h);
                } else {
                    job->failed = true;
                }
                if (conv) SDL_FreeSurface(conv);
            } else {
                job->failed = true;
            }
        }
        job->decoded_size = job->pixels.size();
        {
            std::lock_guard<std::mutex> lk(g_async_mtx);
            // Decode finished: drop the estimate and charge the real thing. The
            // job now sits in the upload queue, where PumpAsyncUploads subtracts
            // pixels.size() again once the last slice has gone to the GPU.
            g_upload_bytes = (g_upload_bytes >= job->reserved)
                           ? g_upload_bytes - job->reserved : 0;
            job->reserved  = 0;
            g_upload_bytes += job->decoded_size;
            // An urgent job goes right behind the front one, never in front of
            // it: the uploader streams the front job in slices and may be part
            // way through it.
            if (job->urgent && !g_upload_queue.empty())
                g_upload_queue.insert(g_upload_queue.begin() + 1, job);
            else
                g_upload_queue.push_back(job);
        }
        // The estimate was usually larger than the truth (and for a failed decode
        // it was all of it), so the backlog may have just shrunk enough to let a
        // waiting worker start — say so rather than leaving it asleep until the
        // next upload slice lands.
        g_async_cv.notify_all();
    }
}

// Spin up the decode workers (up to 3, scaled to the machine) on first use.
// Call with g_async_mtx held.
void StartWorkersLocked() {
    if (!g_workers.empty()) return;
    unsigned hw = std::thread::hardware_concurrency();
    unsigned n  = hw ? hw / 2 : 1;
    if (n < 1) n = 1;
    if (n > 3) n = 3;
    // A cap of 3 is fine on this machine and wrong on a weak one: hw/2 on a
    // four-core laptop is two decoders competing with the render thread on EQUAL
    // TERMS for two remaining cores, and every timeslice the render thread loses
    // is a dropped frame at exactly the moment (duel entry) the player is most
    // likely to notice. Two is still plenty of decode throughput — the pipeline
    // is gated by the upload budget long before it is gated by decode, and one
    // worker cannot stall the pipeline: PumpAsyncUploads drains the queue head
    // every frame and notifies, so the backlog gate always reopens.
    if (hw && hw <= 4 && n > 1) n = 1;
    for (unsigned i = 0; i < n; ++i)
        g_workers.emplace_back(AsyncWorkerMain);
}

// Bring g_cache back under the hard cap by dropping least-recently-used entries.
//
// Called after an insert, so it runs at the moment the cache can actually grow —
// which is what a timed sweep cannot cover. Entries stamped with the CURRENT
// millisecond are skipped unconditionally: those are the cards being drawn right
// now, and evicting one would delete a texture this very frame is about to use.
//
// A linear scan for the oldest, repeated until under the cap, is O(n) per
// eviction — but n is bounded by the cap itself (a few dozen entries) and the
// loop only runs on the frames that actually overflow. A heap would be more code
// than the problem deserves.
void TrimArtCacheToCap() {
    while (g_cache_bytes > kArtHardCap) {
        uint32_t victim = 0;
        uint32_t oldest = 0;
        bool     found  = false;
        for (const auto& kv : g_cache) {
            if (kv.second.id == 0) continue;              // misses hold no memory
            auto u = g_cache_used.find(kv.first);
            const uint32_t last = (u == g_cache_used.end()) ? 0u : u->second;
            if (last == g_tex_now_ms) continue;           // in use THIS frame
            if (!found || (g_tex_now_ms - last) > (g_tex_now_ms - oldest)) {
                oldest = last;
                victim = kv.first;
                found  = true;
            }
        }
        if (!found) break;   // everything left is on screen — stop, do not thrash
        auto it = g_cache.find(victim);
        if (it == g_cache.end()) break;
        TexDelete(it->second.id);
        const size_t b = (size_t)it->second.w * it->second.h * 4;
        g_cache_bytes = (g_cache_bytes >= b) ? g_cache_bytes - b : 0;
        g_cache.erase(it);
        g_cache_used.erase(victim);
    }
}

// Publish a finished (or failed) async job's result into the right cache.
void PublishJob(AsyncJob* job, GLuint tex) {
    Tex t{tex, job->w, job->h, tex ? 0 : 3};
    if (job->key == kBadgeAtlas)
        engine::DebugLog("[tex] duel badge atlas %s\n", tex ? "ready" : "using individual files");
    // Card-art variant. Checked FIRST because such a job also carries the card id
    // it was filtered from, and publishing it into g_cache would overwrite the
    // full-resolution entry with a thumbnail — every later draw at any other size
    // would then be built from that.
    if      (job->scale_card != 0 && job->scale_bucket > 0) {
        const uint64_t skey = ScaledKey(job->scale_card, job->scale_bucket);
        // An interim GPU-built variant may be sitting here already. Overwriting
        // the entry without freeing it would orphan a live GL name every time a
        // card was drawn — a leak proportional to play length.
        auto old = g_scaled_cache.find(skey);
        if (old != g_scaled_cache.end() && old->second.t.id) {
            // A FAILED job must not replace a working interim. PublishJob is
            // called with tex == 0 for failures, and writing that through would
            // swap a perfectly good GPU-built variant for a permanent miss —
            // turning a decode error into a visible downgrade.
            if (!tex) return;
            DeferDeleteTexture(old->second.t.id);
            // The entry being replaced may be a thumbnail-pipeline one, which is
            // charged to its own counter.
            ScaledUncharge(old->second);
        }
        g_scaled_cache[skey] = ScaledTex{t, g_tex_frame};
        if (tex) g_scaled_bytes += (size_t)job->w * job->h * 4;
        // First time this card is visible in any form → start its fade-in.
        // (emplace: a later full-size arrival must not restart the fade.)
        if (tex) {
            auto full = g_cache.find(job->scale_card);
            if (full == g_cache.end() || full->second.id == 0)
                g_card_born.emplace(job->scale_card, SDL_GetTicks());
        }
    }
    else if (job->closeup_id != 0) {
        g_cu_cache[job->closeup_id] = t;
        g_cu_used[job->closeup_id]  = g_tex_now_ms;
        if (tex) g_cu_bytes += (size_t)job->w * job->h * 4;
    }
    else if (job->card_id != 0) {
        g_cache[job->card_id]      = t;
        g_cache_used[job->card_id] = g_tex_now_ms;
        if (tex) g_card_born.emplace(job->card_id, SDL_GetTicks());
        if (tex) {
            g_cache_bytes += (size_t)job->w * job->h * 4;
            TrimArtCacheToCap();
        }
    }
    else {
        ++g_ui_stamp;
        // Free whatever this replaces before overwriting it.
        //
        // This branch used to assign straight over the entry, which is safe only
        // as long as nothing can publish twice for one key. That held while
        // PreloadUIAsync was the only producer; it stops holding the moment a
        // synchronous loader can also fill the same slot while a job for it is in
        // flight, and the result is a GL name nothing owns any more — a leak
        // proportional to how often the race is hit. GetExternal's pending check
        // is what prevents the race; this is what makes losing it survivable.
        auto old_it = g_ui_cache.find(job->key);
        if (old_it != g_ui_cache.end() && old_it->second.id && old_it->second.id != tex) {
            // A FAILED job must not replace a working texture — same rule the
            // scale branch above already follows. Writing tries=3 over a good
            // entry would turn a decode error into a sprite that never comes
            // back for the rest of the session.
            if (!tex) return;
            ClearNameMemos();
            DeferDeleteTexture(old_it->second.id);
        }
        g_ui_cache[job->key] = t;
    }
}

// Async upload work; called once per frame from BeginFrame, on the render
// thread (the only thread that owns the GL context). Spends up to ~10MB of
// transfer per frame ACROSS jobs: a batch of 512x512 card arts (~1MB each)
// all land in one or two frames, while a giant sprite sheet still streams in
// slices — either way no single frame pays a visible cost.
// The per-frame upload allowance, adapted to what the GPU is actually keeping up
// with. See PumpAsyncUploads.
size_t g_upload_budget = 10u << 20;
constexpr size_t kUploadBudgetMax = 10u << 20;
constexpr size_t kUploadBudgetMin =  1u << 20;
// A large picture goes over in pieces, with a look at the clock between them: handed over
// whole, 8MB held a frame up for 10 ms in the middle of a duel.
constexpr size_t kUploadSlice     =  2u << 20;

// Reported to the [perf] line and reset with it — see textures.hpp's UploadStats
// comment for what each half is meant to distinguish. Only ever touched from the
// render thread (PumpAsyncUploads and TakeUploadStats both run there), so no
// synchronisation.
UploadStats g_ustats;

// Charged by every synchronous texture path in this file and read by
// SyncBudgetSpent() further down, which is where the reasoning lives. Declared
// here because the two timers that charge it are defined above their only
// caller and below nothing else.
double g_sync_ms_this_frame = 0.0;

double MsSincePc(Uint64 pc0) {
    const double freq = (double)SDL_GetPerformanceFrequency();
    if (freq <= 0.0) return 0.0;
    return (double)(SDL_GetPerformanceCounter() - pc0) * 1000.0 / freq;
}

// ── Synchronous "decode and upload, right now, on this thread" ───────────────
//
// Four call sites did this identically, and every one of them is SYNCHRONOUS:
// IMG_Load reads the file off disk and decodes it INSIDE the frame, then
// UploadSurface hands the pixels straight to the driver. That is the entire cost
// of a texture paid in one frame — precisely what the async streamer exists to
// avoid. These paths predate it, or were never moved across.
//
// What made this worth naming rather than assuming: in Aimer's log, eight of the
// sixteen remaining frame spikes are seconds where the app is doing essentially
// nothing — CPU averaging 0.2-0.9ms against a 60fps cap, GPU idle, the async
// streamer reporting zero slices and zero allocations — and yet one frame takes
// 10 to 43ms, and the card-art cache count goes UP across exactly those windows
// (7 textures -> 13 -> 16). Async work cannot produce that shape. A synchronous
// load is the only thing that can.
//
// So it is timed, counted, and any single load over kSyncLoudMs names itself and
// its size in the log. The next log therefore says WHICH files and HOW much,
// which is what decides whether the fix is routing one path through the streamer
// or all four — the sites carry comments about wanting immediacy, so that is a
// behavioural change and not one to make from a correlation.
constexpr double kSyncLoudMs = 4.0;

GLuint LoadAndUploadSync(const char* path, int& w, int& h,
                         bool* out_file_ok = nullptr) {
    const Uint64 pc = SDL_GetPerformanceCounter();
    SDL_Surface* surf = path ? LoadPicture(path) : nullptr;
    if (out_file_ok) *out_file_ok = (surf != nullptr);
    GLuint id = 0;
    if (surf) {
        id = UploadSurface(surf, w, h);
        SDL_FreeSurface(surf);
    }
    const double ms = MsSincePc(pc);
    g_ustats.sync_ms += ms;
    g_sync_ms_this_frame += ms;
    if (ms > g_ustats.sync_worst) g_ustats.sync_worst = ms;
    ++g_ustats.syncs;
    if (ms >= kSyncLoudMs)
        engine::DebugLog("[tex] SYNC load %.1fms %s (%dx%d)\n",
                         ms, path ? path : "?", w, h);
    return id;
}

// The heavier synchronous class, and the one the log points at hardest.
//
// GetScaled/GetUIScaled build a pre-filtered variant by decoding the source file
// AGAIN (the async pipeline frees its decode buffer on upload), converting the
// format, packing the rows, box-filtering with ResampleAreaRGBA, fading the edge
// alpha and uploading — the whole chain, on the render thread, inside one frame.
// That is a great deal more work than the plain load above, and `scaled=` in the
// [perf] line climbs across exactly the idle-60fps windows that contain a lone
// 10-43ms frame.
//
// Folded into the same counters rather than given their own column, because the
// question the next log has to answer is "how much synchronous texture work
// happened in the spiking second", which is one number. The loud line names the
// class and the subject, so attribution survives anyway. Deliberately NOT fixed
// yet: unlike a plain load these need the source pixels, so moving them off the
// render thread is a design change, not a re-route.
struct SyncScope {
    const char* what;
    std::string who;
    Uint64      pc = SDL_GetPerformanceCounter();
    ~SyncScope() {
        const double ms = MsSincePc(pc);
        g_ustats.sync_ms += ms;
        g_sync_ms_this_frame += ms;
        if (ms > g_ustats.sync_worst) g_ustats.sync_worst = ms;
        ++g_ustats.syncs;
        if (ms >= kSyncLoudMs)
            engine::DebugLog("[tex] SYNC %s %.1fms %s\n", what, ms, who.c_str());
    }
};

void PumpAsyncUploads() {
    // 10MB per frame was a fixed number chosen against a fast GPU. At 144Hz that
    // is a theoretical 1.4 GB/s of glTexSubImage2D — comfortable on a discrete
    // card and a stall on integrated graphics, where it shows up as the load
    // hitch rather than as anything a memory number would reveal.
    //
    // So measure the transfer itself and adapt: over 4ms in a frame and the
    // allowance halves, under 2ms and it climbs back a megabyte at a time. A fast
    // machine sits at the ceiling and loads exactly as it does now; a slow one
    // finds its own level within a few frames without anybody choosing a setting.
    // Gated on the WORK done, not on frame time, so it stays correct at any
    // frame-rate cap.
    size_t budget = g_upload_budget;

    // Measured by a scope guard rather than inline, because this function returns
    // from the middle when a job runs out of budget mid-slice — and the frame
    // where the transfer was heaviest is exactly the frame that takes that exit.
    struct BudgetAdapt {
        size_t& left;
        size_t  start;
        Uint64  pc0;
        ~BudgetAdapt() {
            const size_t spent = (start > left) ? (start - left) : 0;
            if (spent == 0) return;                 // idle frame: no evidence
            const double freq = (double)SDL_GetPerformanceFrequency();
            if (freq <= 0.0) return;
            const double ms =
                (double)(SDL_GetPerformanceCounter() - pc0) * 1000.0 / freq;
            if (ms > 4.0) {
                g_upload_budget /= 2;
                if (g_upload_budget < kUploadBudgetMin)
                    g_upload_budget = kUploadBudgetMin;
            } else if (ms < 2.0 && g_upload_budget < kUploadBudgetMax) {
                g_upload_budget += (1u << 20);
                if (g_upload_budget > kUploadBudgetMax)
                    g_upload_budget = kUploadBudgetMax;
            }
        }
    } adapt{budget, budget, SDL_GetPerformanceCounter()};
    // The adaptive byte cap cannot bound a burst of small driver allocations.
    // Yield between complete jobs, never in the middle of publishing one.
    const Uint64 pumpStart = adapt.pc0;
    while (budget > 0) {
        AsyncJob* job = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_async_mtx);
            if (!g_upload_queue.empty()) job = g_upload_queue.front();
        }
        if (!job) return;

        // Refund EXACTLY what the worker charged, which is job->decoded_size (see
        // the charge at the end of AsyncWorkerMain) — never pixels.size().
        //
        // This has now been got wrong twice, in two different ways, so it is worth
        // being explicit: if any path empties `pixels` before this runs, it reads 0. Subtracting 0
        // from a backlog charged 147 MB pins g_upload_bytes above kMaxUploadBacklog
        // permanently, and since every decode worker gates on that value, ALL
        // decoding in the process stops for the rest of the session — card art,
        // close-ups, UI sprites and the other four cut-ins included. decoded_size is
        // captured before anything is allowed to release the buffer and is the only
        // number that stays true on every path.
        const size_t decoded_bytes = job->decoded_size;

        bool finished = false;
        if (job->failed) {
            PublishJob(job, 0);   // permanent miss — callers stop waiting/rescanning
            finished = true;
        } else {
            if (job->tex == 0) {
                // First slice: create + size the texture (no pixel data yet —
                // the allocation itself is cheap; the data streams in below).
                GlFlushErrors();
                {
                    // Timed across the commit AND the error check, because they
                    // are one indivisible cost from the frame's point of view:
                    // the glGetError inside GlUploadOk is what makes the commit
                    // observable, and on several drivers it is where the wait
                    // actually lands. Separating them would just move the number
                    // between two columns.
                    const Uint64 pc_alloc = SDL_GetPerformanceCounter();
                    job->tex = NewRgbaTexture(job->w, job->h, nullptr);
                    // The WHOLE sheet is committed here, before a single row of
                    // pixels is streamed — so this is exactly where a huge
                    // sprite sheet runs the GPU out of memory, and exactly where
                    // it has to be caught. Publishing 0 marks the key
                    // resolved-but-empty, which is what stops the request being
                    // re-queued every frame forever.
                    const bool alloc_ok = job->tex != 0 &&
                        GlUploadOk(job->key.empty() ? "async" : job->key.c_str(),
                                   job->w, job->h);
                    const double alloc_ms = MsSincePc(pc_alloc);
                    g_ustats.alloc_ms += alloc_ms;
                    if (alloc_ms > g_ustats.alloc_worst) g_ustats.alloc_worst = alloc_ms;
                    ++g_ustats.allocs;
                    if (!alloc_ok) {
                        if (job->tex) TexDelete(job->tex);
                        job->tex = 0;
                        PublishJob(job, 0);
                        finished = true;
                    }
                }
            }
            if (!finished) {
                // Re-stamp the adaptation clock past the allocation.
                //
                // glTexImage2D with a null pointer commits the WHOLE texture —
                // 12-16MB for a field mat — and the two glGetError sync points
                // around it are driver stalls in their own right. None of that is
                // transfer, and none of it counts toward `spent`, so leaving it
                // inside the measured window would charge several milliseconds
                // against zero bytes and halve the budget on exactly the frames a
                // burst starts. Three of those in a row and the loader is pinned
                // at the 1MB floor for the rest of the load, on every machine —
                // the opposite of what an adaptive budget is for.
                adapt.pc0 = SDL_GetPerformanceCounter();
                adapt.start = budget;
                const size_t row_bytes = (size_t)job->w * 4;
                int rows = (int)(std::min(budget, kUploadSlice) / row_bytes);
                if (rows < 1) rows = 1;   // always make progress
                int todo = job->h - job->rows_done;
                if (todo > rows) todo = rows;
                const Uint64 pc_xfer = SDL_GetPerformanceCounter();
                WriteRgbaRows(job->tex, job->rows_done, job->w, todo,
                              job->pixels.data() + (size_t)job->rows_done * row_bytes);
                // Per SLICE, not per frame: a frame can take several passes round
                // this loop, and it is the individual driver call that either
                // blocks or does not. The window total below still adds up to the
                // whole cost either way.
                const double xfer_ms = MsSincePc(pc_xfer);
                g_ustats.xfer_ms += xfer_ms;
                if (xfer_ms > g_ustats.xfer_worst) g_ustats.xfer_worst = xfer_ms;
                ++g_ustats.slices;
                g_ustats.bytes += (size_t)todo * row_bytes;
                job->rows_done += todo;
                size_t spent = (size_t)todo * row_bytes;
                budget = (spent >= budget) ? 0 : budget - spent;
                if (job->rows_done >= job->h) {
                    // Last slice landed: level 0 is the whole texture, and
                    // level 0 is all there is. Publish; Get/GetUI serve it from
                    // here on.
                    PublishJob(job, job->tex);
                    finished = true;
                }
            }
        }
        if (finished) {
            {
                std::lock_guard<std::mutex> lk(g_async_mtx);
                if (!g_upload_queue.empty() && g_upload_queue.front() == job)
                    g_upload_queue.pop_front();
                if (g_upload_bytes >= decoded_bytes) g_upload_bytes -= decoded_bytes;
                else                                 g_upload_bytes = 0;
                RemovePendingLocked(job->key);
            }
            if (job->card_id != 0 && job->scale_card == 0 && job->closeup_id == 0)
                g_card_inflight.erase(job->card_id);
            delete job;
            g_async_cv.notify_all();   // backlog shrank — workers may decode more
            if (MsSincePc(pumpStart) >= 1.0) return;
        } else if (MsSincePc(pumpStart) >= 1.5) {
            return;   // enough for one frame; the rest of this picture follows in the next
        }
    }
}

// Visible-first decode order. Jobs were strictly FIFO, so scrolling a card list
// left everything already scrolled PAST queued ahead of what is on screen, and
// an 80-card prefetch sat in front of the row under the cursor. Any card that
// was drawn last frame while still waiting moves to the front here (order among
// them preserved), in one pass under one lock.
void PromoteWantedCards() {
    if (g_card_wanted.empty()) return;
    std::unordered_set<uint32_t> want(g_card_wanted.begin(), g_card_wanted.end());
    g_card_wanted.clear();
    std::lock_guard<std::mutex> lk(g_async_mtx);
    if (g_decode_queue.size() < 2) return;
    auto wanted = [&](AsyncJob* j) {
        // Variant jobs are already queued at the front; keep them there.
        if (j->scale_bucket > 0) return true;
        return j->card_id != 0 && j->closeup_id == 0 && want.count(j->card_id) != 0;
    };
    std::stable_partition(g_decode_queue.begin(), g_decode_queue.end(), wanted);
}

// Stop the workers and free anything still in the pipeline. Called from Shutdown.
void ShutdownAsync() {
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        g_worker_quit = true;
    }
    g_async_cv.notify_all();
    for (std::thread& w : g_workers)
        if (w.joinable()) w.join();
    g_workers.clear();
    g_worker_quit = false;
    for (AsyncJob* j : g_decode_queue) delete j;
    g_decode_queue.clear();
    for (AsyncJob* j : g_upload_queue) {
        if (j->tex) TexDelete(j->tex);   // partial upload — discard
        delete j;
    }
    g_upload_queue.clear();
    g_upload_bytes = 0;
    g_pending_keys.clear();
    g_card_inflight.clear();
    g_card_wanted.clear();
    g_card_born.clear();
}

} // anonymous namespace

namespace { bool g_jpg_ok = false; }

bool Init() {
    int flags = IMG_INIT_PNG | IMG_INIT_JPG;
    int got = IMG_Init(flags);
    g_ready  = (got & IMG_INIT_PNG) != 0;
    g_jpg_ok = (got & IMG_INIT_JPG) != 0;

    // If JPG support is missing, the sdl2-image build lacks the libjpeg feature.
    // PNGs will still work; JPGs will fail to load until it's installed:
    //   vcpkg install sdl2-image[libjpeg-turbo]:x64-windows
    if (!g_jpg_ok)
        SDL_Log("[textures] JPG support unavailable - only PNG will load. "
                "Install: vcpkg install \"sdl2-image[libjpeg-turbo]\":x64-windows");

    return g_ready;
}

void Shutdown() {
    ShutdownAsync();
    ShutdownThumbs();
    // Anything still queued refers to this context, which is about to go. The
    // cache entries below are deleted wholesale regardless, and a raw id in
    // g_delete_tex_deferred belongs to no cache at all — leaving them would let a
    // second Init()/BeginFrame delete names that a FRESH context had issued.
    g_release_deferred.clear();
    g_release_prefix_deferred.clear();
    g_delete_tex_deferred.clear();
    // Drop the name→texture fast-path entries before any of the GL names they
    // hold are deleted below.
    ClearNameMemos();
    for (auto& kv : g_cache) {
        if (kv.second.id) TexDelete(kv.second.id);
    }
    g_cache.clear();
    g_cache_used.clear();
    g_cache_bytes = 0;
    for (auto& kv : g_ui_cache) {
        if (kv.second.id) TexDelete(kv.second.id);
    }
    g_ui_cache.clear();
    g_ext_used.clear();
    for (auto& kv : g_cu_cache) {
        if (kv.second.id) TexDelete(kv.second.id);
    }
    g_cu_cache.clear();
    g_cu_used.clear();
    g_cu_bytes = 0;
    for (auto& kv : g_scaled_cache) {
        if (kv.second.t.id) TexDelete(kv.second.t.id);
    }
    g_scaled_cache.clear();
    g_scaled_bytes = 0;
    g_thumb_bytes  = 0;
    IMG_Quit();
    g_ready = false;
}

// Limit how many NEW textures we create per frame, so loading a 60-card deck
// doesn't stall — the rest fill in over the next few frames.
namespace {
int    g_uploads_this_frame  = 0;

// Why a time budget sits alongside the count.
//
// Every one of the frame spikes in Aimer's fe8109d9 log — five of five, nothing
// unattributed and nothing from the video path — was synchronous texture work on
// the render thread. The guard that was supposed to prevent that counted ITEMS:
// `g_uploads_this_frame >= 8`. But the items are not cheap and they are not
// alike. The log named them: 16.8ms for assets/ui/logo_glow.png, 5.5ms for a
// 813x1185 card jpg, 9.8ms to build one pre-filtered card variant. Eight of those
// in a frame is what the guard permits BY DESIGN — up to ~80ms, and one window
// really did spend 47ms across 9 of them.
//
// Counting items cannot express "this frame has done enough"; time can, and time
// is also the only currency that stays right across machines. So: the first item
// in a frame always proceeds (progress must never stall), and once the frame has
// spent kSyncBudgetMs on synchronous texture work the rest defer to the next
// frame. Every call site already had a clean "return and try again next frame"
// path for the count guard, so nothing new had to be invented to defer them.
//
// The count cap stays alongside it as a backstop for pathological cases; the
// time budget is what actually paces things. Making a single expensive item
// cheap is a different job again, and is what moved the variant builds onto the
// async worker.
// A TIME budget, not a count of one — and the count of one was a mistake worth
// recording, because the arithmetic that motivated it does not hold up.
//
// The case for one-per-frame was that a time budget cannot bound work whose cost
// is unknown until it runs: a frame that began with a cheap 1.9ms load still had
// budget and could then start a 17ms one, giving a 20ms frame from a 3ms budget.
// That much is true. But the bound it was being compared against is
// `budget + largest item`, and one-per-frame's bound is `largest item` — for the
// real numbers, 20ms versus 17ms. The count bought almost nothing.
//
// What it cost was everything cheap. The card editor asks for several cardgen
// assets in a single frame — frames, attribute orbs, pips — each well under a
// millisecond. Rationing them to ONE per frame meant the others returned 0 and
// drew NOTHING that frame, so they strobed. Aimer's log has
// assets/cardgen/frames/effect.png loading 257 times and the attribute symbols
// "flickering like crazy". Starving six sub-millisecond icons to save 3ms of
// worst-case frame time is the wrong trade by any measure.
//
// Back to time, therefore: six small icons fit inside 3ms and all appear on the
// same frame, while one expensive item still stops everything behind it.
constexpr double kSyncBudgetMs = 3.0;

bool SyncBudgetSpent() {
    return g_uploads_this_frame >= 8 || g_sync_ms_this_frame >= kSyncBudgetMs;
}
}

namespace {
void PurgeScaledCache() {
    for (auto& kv : g_scaled_cache)
        if (kv.second.t.id) TexDelete(kv.second.t.id);
    g_scaled_cache.clear();
    g_scaled_bytes = 0;
    g_thumb_bytes  = 0;
}

// Free card art and close-up art nobody has asked for lately.
//
// Safe from BeginFrame because that runs after ImGui::NewFrame has reset every
// draw list and before this frame builds any, so nothing can be referencing a
// texture this deletes. (TrimArtCacheToCap above runs mid-frame instead, and
// earns its safety differently — by refusing to evict anything stamped with the
// current millisecond, which is every card drawn this frame.)
//
// The window tightens once the cache is over its soft cap, which is what turns a
// long deck-editor session from "grows until you quit" into "settles". A card
// that is actually on screen is touched every frame and can never be caught.
void SweepArtCaches() {
    const uint32_t idle = (g_cache_bytes + g_cu_bytes > kArtSoftCap)
                        ? kArtIdleBusyMs : kArtIdleMs;

    for (auto it = g_cache.begin(); it != g_cache.end(); ) {
        auto u = g_cache_used.find(it->first);
        const uint32_t last = (u == g_cache_used.end()) ? 0u : u->second;
        // NEGATIVE entries stay forever. An id of 0 holds no GPU memory, so
        // evicting one frees nothing — but it is the only record that this card
        // has no art file, and dropping it sends the next lookup back through
        // FindFile's twelve fs::exists probes under the global path mutex, on
        // the render thread, for every artless card on screen. A deck-editor
        // grid would pay that in one frame, on a timer, forever.
        if (it->second.id != 0 && g_tex_now_ms - last > idle) {
            if (it->second.id) {
                TexDelete(it->second.id);
                const size_t b = (size_t)it->second.w * it->second.h * 4;
                g_cache_bytes = (g_cache_bytes >= b) ? g_cache_bytes - b : 0;
            }
            if (u != g_cache_used.end()) g_cache_used.erase(u);
            it = g_cache.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = g_cu_cache.begin(); it != g_cu_cache.end(); ) {
        auto u = g_cu_used.find(it->first);
        const uint32_t last = (u == g_cu_used.end()) ? 0u : u->second;
        // Same reasoning: "this card has no close-up" is the common case, and
        // re-discovering it means re-queueing an async job per card.
        if (it->second.id != 0 && g_tex_now_ms - last > idle) {
            if (it->second.id) {
                TexDelete(it->second.id);
                const size_t b = (size_t)it->second.w * it->second.h * 4;
                g_cu_bytes = (g_cu_bytes >= b) ? g_cu_bytes - b : 0;
            }
            if (u != g_cu_used.end()) g_cu_used.erase(u);
            it = g_cu_cache.erase(it);
        } else {
            ++it;
        }
    }
    // Stamps whose cache entry never materialised — a card asked for on a frame
    // where the upload budget was already spent, and never asked for again.
    // Tiny, but this is the one map the change would otherwise leave growing,
    // which is the exact defect it exists to remove.
    for (auto it = g_cache_used.begin(); it != g_cache_used.end(); ) {
        if (g_tex_now_ms - it->second > idle && g_cache.find(it->first) == g_cache.end())
            it = g_cache_used.erase(it);
        else
            ++it;
    }
    for (auto it = g_cu_used.begin(); it != g_cu_used.end(); ) {
        if (g_tex_now_ms - it->second > idle && g_cu_cache.find(it->first) == g_cu_cache.end())
            it = g_cu_used.erase(it);
        else
            ++it;
    }
    // NOTE: ClearNameMemos() is deliberately NOT called here. Those tables are
    // only ever written by GetUI and GetSkin, so they cannot hold a card-art or
    // close-up id — nothing this sweep deletes can be in them. Clearing them
    // would throw away the named-sprite fast path every couple of seconds, for
    // the few hundred GetUI calls the duel board makes per frame, which is a
    // self-inflicted periodic bump in exactly the worst-frame number the [perf]
    // line exists to watch.
}

// Drop pre-filtered variants nobody has asked for in a while. Same idea as the
// art sweep above and for the same reason: a duel draws about ten cards, so ten
// cards' worth of variants is the working set and the rest is history.
void SweepScaledCache() {
    for (auto it = g_scaled_cache.begin(); it != g_scaled_cache.end(); ) {
        // Thumbnails idle out on a longer clock. Ten seconds is right for a
        // board of ten cards; in a list of hundreds it is shorter than one trip
        // down and back, and every row would be re-read on the way up. They are
        // a few tens of KB each and have their own byte cap (kThumbBudget).
        const uint32_t idle = it->second.thumb ? kThumbIdleFrames : kScaledIdleFrames;
        if (g_tex_frame - it->second.used > idle) {
            if (it->second.t.id) TexDelete(it->second.t.id);
            ScaledUncharge(it->second);
            it = g_scaled_cache.erase(it);
        } else {
            ++it;
        }
    }

    // The 12 MB budget is checked before a variant is QUEUED, so the ones still
    // being built when it fills all land on top of it. Bring it back under by
    // dropping the least recently drawn — never one drawn in the last frame, so
    // nothing on screen changes; a later request simply builds it again.
    while (g_scaled_bytes > kScaledBudget) {
        auto victim = g_scaled_cache.end();
        for (auto it = g_scaled_cache.begin(); it != g_scaled_cache.end(); ++it) {
            if (it->second.thumb || !it->second.t.id) continue;   // own budget / nothing held
            if (it->second.used + 1 >= g_tex_frame) continue;     // on screen
            if (victim == g_scaled_cache.end() || it->second.used < victim->second.used) victim = it;
        }
        if (victim == g_scaled_cache.end()) break;
        TexDelete(victim->second.t.id);
        ScaledUncharge(victim->second);
        g_scaled_cache.erase(victim);
    }

    // Fade-in start times (ArtFade). One per card ever shown, and never
    // removed, so a long session kept one for every card it had displayed. A
    // card none of whose art is still loaded no longer needs its entry: if it
    // comes back, that is a fresh appearance and fading in again is right. One
    // that still has a texture keeps it, so its full-size art arriving after
    // the scaled copy does not restart the fade (the reason it is kept at all).
    if (!g_card_born.empty()) {
        const uint32_t now = SDL_GetTicks();
        std::unordered_set<uint32_t> live;
        for (const auto& kv : g_scaled_cache)
            if (kv.second.t.id) live.insert((uint32_t)(kv.first >> 16));
        for (auto it = g_card_born.begin(); it != g_card_born.end(); ) {
            const bool old = now - it->second >= 1000u;   // the fade is 160 ms
            auto full = g_cache.find(it->first);
            const bool has_full = full != g_cache.end() && full->second.id != 0;
            if (old && !has_full && !live.count(it->first)) it = g_card_born.erase(it);
            else ++it;
        }
    }
}
} // namespace

// Live size of the pre-filtered variant caches, for the per-second [perf] line.
// Exists because three rounds of this have now been argued from reasoning about
// the code rather than from a number, and reasoning keeps being wrong.
void ScaledCacheStats(int* out_count, size_t* out_bytes) {
    // Thumbnail-pipeline entries live in the same map and are counted here too,
    // so the [perf] line keeps reporting everything this cache holds.
    if (out_count) *out_count = (int)g_scaled_cache.size();
    if (out_bytes) *out_bytes = g_scaled_bytes + g_thumb_bytes;
}

// See textures.hpp for what this is trying to settle. The budget is copied out
// rather than reset, because it is a level the tuner is holding, not a total
// accumulated over the window — a reading pinned at the 1MB floor is itself the
// finding.
size_t PendingDecodeBytes() {
    std::lock_guard<std::mutex> lk(g_async_mtx);
    return g_upload_bytes;
}

UploadStats TakeUploadStats() {
    UploadStats out = g_ustats;
    out.budget = g_upload_budget;
    g_ustats = UploadStats{};
    return out;
}

void ArtCacheStats(int* out_cards, size_t* out_card_bytes,
                   int* out_cu, size_t* out_cu_bytes) {
    if (out_cards)      *out_cards      = (int)g_cache.size();
    if (out_card_bytes) *out_card_bytes = g_cache_bytes;
    if (out_cu)         *out_cu         = (int)g_cu_cache.size();
    if (out_cu_bytes)   *out_cu_bytes   = g_cu_bytes;
}

void UiCacheStats(int* out_count, size_t* out_bytes) {
    // Summed on demand rather than tracked with a running counter. This map is
    // written from five different places and holds sprites, skins, scaled
    // variants and negative markers; a counter across all of that is five more
    // things to keep in step for a number read once a second. A few hundred
    // entries is nothing to walk.
    //
    // It matters that this is visible at all: the effect sheets, chain ring and
    // field mats live here, among the largest textures in the program. The first [perf] line
    // reported card art and close-ups and left this cache entirely unlit, which
    // is a large blind spot to have while chasing memory.
    size_t b = 0;
    int    n = 0;
    for (const auto& kv : g_ui_cache) {
        if (kv.second.id == 0) continue;
        b += (size_t)kv.second.w * kv.second.h * 4;
        ++n;
    }
    if (out_count) *out_count = n;
    if (out_bytes) *out_bytes = b;
}

// The N biggest resident UI textures, formatted for one log line.
//
// The single largest name answered "what is the worst offender" and immediately
// raised "and what is behind it" — in the duel log, `ui=63/130MB` with a 24.8MB
// column_zap left a hundred megabytes unnamed across sixty-two other sprites.
// Three names cover the shape of that distribution; the caller prints the string
// as-is. Static buffer, refreshed per call, same contract as UiCacheLargest.
const char* UiCacheTopString(int top) {
    static std::string s_out;
    if (top < 1) top = 1;
    if (top > 8) top = 8;
    // Only the largest few entries are displayed. Keep a small ordered
    // prefix on the stack instead of allocating and sorting the entire cache.
    std::pair<size_t, const std::string*> v[8]{};
    int n = 0;
    for (const auto& kv : g_ui_cache) {
        if (!kv.second.id) continue;
        const size_t bytes = size_t(kv.second.w) * kv.second.h * 4;
        if (n == top && bytes <= v[n - 1].first) continue;
        if (n < top) ++n;
        int pos = n - 1;
        while (pos > 0 && bytes > v[pos - 1].first) {
            v[pos] = v[pos - 1];
            --pos;
        }
        v[pos] = {bytes, &kv.first};
    }
    s_out.clear();
    char num[32];
    for (int i = 0; i < n; ++i) {
        if (i) s_out += ", ";
        s_out += *v[(size_t)i].second;
        std::snprintf(num, sizeof(num), " %.1fMB",
                      (double)v[(size_t)i].first / (1024.0 * 1024.0));
        s_out += num;
    }
    if (s_out.empty()) s_out = "(none)";
    return s_out.c_str();
}


void BeginFrame(bool primary) {
    // Per-WINDOW: an auxiliary window gets its own budget so its textures are not
    // starved by what the main window already spent this frame.
    g_uploads_this_frame = 0;
    g_sync_ms_this_frame = 0.0;

    // Everything below is per-PRESENTED-FRAME and must run exactly once. See the
    // header for what went wrong when an auxiliary window ran it too.
    if (!primary) {
        PumpAsyncUploads();
        return;
    }

    ++g_tex_frame;
    g_tex_now_ms = SDL_GetTicks();

    // Deferred releases first, before anything this frame can allocate a texture
    // name. Everything queued here was requested during the PREVIOUS frame, which
    // has since been submitted and presented, so nothing on the GPU still refers
    // to it. Draining before the uploads below also means a name freed here can
    // legitimately be reused by this frame's own decodes.
    if (!g_release_prefix_deferred.empty()) {
        std::vector<std::string> pending;
        pending.swap(g_release_prefix_deferred);
        for (const std::string& p : pending)
            if (!ReleaseUIPrefixNow(p.c_str()))
                g_release_prefix_deferred.push_back(p);   // still preloading
    }
    if (!g_release_deferred.empty()) {
        std::vector<std::string> pending;
        pending.swap(g_release_deferred);
        for (const std::string& k : pending)
            if (!ReleaseUINow(k.c_str()))
                g_release_deferred.push_back(k);          // still preloading
    }
    // TrimExternal: every "ext:" image not drawn in the frame just presented
    // (stamped g_tex_frame - 1 by GetExternal). Never one still decoding — the
    // worker is about to publish into that slot (same rule as ReleaseUINow).
    if (g_ext_trim) {
        g_ext_trim = false;
        size_t freed = 0, bytes = 0;
        for (auto it = g_ui_cache.begin(); it != g_ui_cache.end(); ) {
            if (it->first.compare(0, 4, "ext:") != 0) { ++it; continue; }
            auto u = g_ext_used.find(it->first);
            const uint32_t used = (u == g_ext_used.end()) ? 0 : u->second;
            bool pending = false;
            {
                std::lock_guard<std::mutex> lk(g_async_mtx);
                pending = IsPendingLocked(it->first);
            }
            if (pending || used + 1 >= g_tex_frame) { ++it; continue; }
            if (it->second.id) {
                TexDelete(it->second.id);
                bytes += (size_t)it->second.w * it->second.h * 4;
            }
            ++freed;
            if (u != g_ext_used.end()) g_ext_used.erase(u);
            it = g_ui_cache.erase(it);
        }
        if (freed) {
            ClearNameMemos();   // the fast-path tables may hold a name just freed
            engine::DebugLog("[tex] released %zu external image(s), %.1f MB\n",
                             freed, bytes / 1048576.0);
        }
    }
    if (!g_delete_tex_deferred.empty()) {
        for (GLuint id : g_delete_tex_deferred)
            if (id) TexDelete(id);
        g_delete_tex_deferred.clear();
    }
    if ((g_tex_frame % kScaledSweepEvery) == 0) {
        SweepScaledCache();
        SweepArtCaches();
    }

    // Card size tracks the window, so a resize invalidates every pre-filtered
    // variant at once: each card is now drawn at a different height, lands in a
    // different bucket, and the old entry can never be asked for again. Left
    // alone they would accumulate one dead set per resize step. Keyed on HEIGHT
    // because that is what the buckets are, and because the window is aspect
    // locked, so width carries no information height doesn't.
    const float wh = ImGui::GetIO().DisplaySize.y;
    if (wh > 0.0f && wh != g_scaled_for_h) {
        if (g_scaled_for_h != 0.0f) PurgeScaledCache();
        g_scaled_for_h = wh;
    }

    PromoteWantedCards();
    // Thumbnails first: they are tiny, time-boxed, and the thing a scrolling
    // list is waiting on. They do not draw on the megabyte budget below.
    ThumbBeginFrame();
    PumpAsyncUploads();   // stream one slice of any pending background preload
}

float ArtFade(uint32_t card_id) {
    if (g_card_born.empty()) return 1.0f;
    auto it = g_card_born.find(card_id);
    if (it == g_card_born.end()) return 1.0f;
    const uint32_t age = SDL_GetTicks() - it->second;
    if (age >= 160u) return 1.0f;
    const float t = (float)age / 160.0f;
    return 1.0f - (1.0f - t) * (1.0f - t);   // ease-out
}

// Full-card placeholder for a card with no art file on disk
// (assets/ui/cards/unknown.png). This is a COMPLETE card face — frame, name plate,
// art window, text box — not just an artwork crop, so it stands in for the whole
// card and every caller that letterboxes a card rect gets it at the right shape.
//
// Only used for a PERMANENT miss (no file found anywhere). A transient miss — the
// per-frame upload budget being spent — still returns 0 so the real art appears a
// frame later instead of flashing the placeholder first.
static bool NoArt(uint32_t card_id) {         // looked for and not there
    const auto it = g_cache.find(card_id);
    return it != g_cache.end() && it->second.id == 0 && it->second.tries >= 3;
}
static ImTextureID MissingCardTex(int* out_w, int* out_h) {
    return GetUI("cards/unknown", out_w, out_h);
}

ImTextureID Get(uint32_t card_id, int* out_w, int* out_h) {
    if (card_id) g_cache_used[card_id] = g_tex_now_ms;   // touched → keep alive
    auto it = g_cache.find(card_id);
    if (it != g_cache.end()) {
        // Already loaded successfully → return it.
        if (it->second.id != 0) {
            if (out_w) *out_w = it->second.w;
            if (out_h) *out_h = it->second.h;
            return TexRef(it->second.id);
        }
        // Previously failed. Give up only after several tries (handles transient
        // failures / a busy first frame). Otherwise fall through and retry.
        if (it->second.tries >= 3) {
            return MissingCardTex(out_w, out_h);   // no art on disk → placeholder
        }
    }

    // Mid-preload (PreloadCardAsync has it in flight): report "not yet" WITHOUT
    // falling through to a synchronous load — the async result lands in a frame
    // or two, and loading it twice would waste both the decode and the upload.
    if (g_card_inflight.find(card_id) != g_card_inflight.end()) {
        g_card_wanted.push_back(card_id);   // on screen now → decode it first
        if (out_w) *out_w = 0;
        if (out_h) *out_h = 0;
        return (ImTextureID)0;
    }

    // Hand a miss to the async worker instead of decoding it here.
    //
    // This function has always been able to decode a card inline, and that is
    // where the great majority of the frame spikes now come from: 237 synchronous
    // loads in one of Aimer's sessions, 1389ms in total, 4-17ms each, and every one
    // of the 14 frame spikes in that log attributable to synchronous texture
    // work. Meanwhile PreloadCardAsync has existed all along and does exactly
    // this job off-thread — the duel board and the deck editor already call it
    // for the cards they know about in advance. What was missing is the case
    // nobody could predict: a card drawn before anything thought to preload it,
    // a search result scrolled into view, a hover.
    //
    // Queuing and returning 0 is not a new behaviour for callers to cope with.
    // The block directly above already returns 0 for a card whose job is in
    // flight, so every caller has always had to handle "not yet"; this only makes
    // that the answer on the first frame as well as the second. Art appears a
    // frame or two later and no frame pays for the decode.
    //
    // The inline path below is kept for the case the queue cannot take the work
    // — that is what SyncBudgetSpent's one-item allowance is now for, and it is
    // also the reason this is not simply deleted.
    // The fallthrough matters: PreloadCardAsync starts the workers, so an empty
    // g_workers afterwards means thread creation failed outright. In that case
    // nothing will ever deliver the texture and the inline path below is the
    // only way art appears at all — which is why it is kept rather than deleted.
    PreloadCardAsync(card_id);
    if (card_id) g_card_wanted.push_back(card_id);
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        if (!g_workers.empty()) {
            if (out_w) *out_w = 0;
            if (out_h) *out_h = 0;
            return (ImTextureID)0;
        }
    }

    // Respect the per-frame budget; try again next frame if this frame is spent.
    if (SyncBudgetSpent()) {
        if (out_w) *out_w = 0;
        if (out_h) *out_h = 0;
        return (ImTextureID)0;
    }

    Tex t{0, 0, 0, 0};
    if (it != g_cache.end()) t.tries = it->second.tries;

    if (g_ready) {
        std::string path = FindFile(card_id);
        if (!path.empty()) {
            t.id = LoadAndUploadSync(path.c_str(), t.w, t.h);
            if (t.id != 0) ++g_uploads_this_frame;
        } else {
            // No file at all → mark as permanently missing (don't keep scanning).
            t.tries = 3;
        }
    }
    if (t.id == 0) t.tries += 1;  // count this failed attempt
    // This can only ever overwrite an entry with id == 0, which has contributed
    // nothing to g_cache_bytes: both earlier lookups return unconditionally when
    // an entry exists with a live texture, or with tries >= 3. Those returns are
    // load-bearing for the byte accounting, not just for speed — remove one and
    // this line starts double-counting and orphaning a GL name.
    g_cache[card_id]      = t;
    g_cache_used[card_id] = g_tex_now_ms;
    if (t.id) {
        g_cache_bytes += (size_t)t.w * t.h * 4;
        TrimArtCacheToCap();
    }

    // Permanently missing → hand back the placeholder now, rather than drawing an
    // empty frame for one frame and the placeholder from the next call on.
    if (t.id == 0 && t.tries >= 3)
        return MissingCardTex(out_w, out_h);

    if (out_w) *out_w = t.w;
    if (out_h) *out_h = t.h;
    return TexRef(t.id);
}

static std::unordered_map<uint32_t, std::shared_future<int>> g_link_design;      // render thread only
static int LinkDesignOf(const std::string& path, uint32_t marks) {
    static const struct { uint32_t bit; float x, y; } at[8] = {              // inside both designs' arrows
        { 0x40u, 0.108f, 0.176f }, { 0x80u, 0.500f, 0.168f }, { 0x100u, 0.892f, 0.176f }, { 0x8u, 0.099f, 0.443f },
        { 0x20u, 0.901f, 0.443f }, { 0x1u, 0.108f, 0.709f }, { 0x2u, 0.500f, 0.718f }, { 0x4u, 0.892f, 0.709f } };
    std::vector<unsigned char> px;
    int w = 0, h = 0;
    if (path.empty() || !DecodeFileRGBA(path, px, w, h)) return 0;
    const int k = std::max(1, w / 200);
    int64_t warm = 0, n = 0;                                   // green over blue: orange has it, red does not
    for (const auto& a : at) {
        if (!(marks & a.bit)) continue;
        const int cx = (int)(a.x * (float)w), cy = (int)(a.y * (float)h);
        for (int y = std::max(0, cy - k); y <= std::min(h - 1, cy + k); ++y)
            for (int x = std::max(0, cx - k); x <= std::min(w - 1, cx + k); ++x) {
                const unsigned char* p = &px[((size_t)y * w + x) * 4];
                warm += (int)p[1] - (int)p[2]; ++n;
            }
    }
    return n && warm > 26 * n ? 1 : 0;
}
int LinkDesign(uint32_t card_id, uint32_t marks) {
    auto it = g_link_design.find(card_id);
    if (it == g_link_design.end())
        it = g_link_design.emplace(card_id, std::async(std::launch::async, [path = FindFile(card_id), marks] { return LinkDesignOf(path, marks); }).share()).first;
    return it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready ? it->second.get() : -1;
}

std::string CardArtPath(uint32_t card_id) {
    if (card_id == 0) return std::string();
    return FindFile(card_id);
}


// ── Named UI sprites ─────────────────────────────────────────────────────────
namespace {
// Find a UI sprite file under assets/ui/ (png/jpg/jpeg/bmp). "cards/one+two" is two of them,
// cards/two laid over cards/one (see LoadPicture); without the second it is just the first.
std::string FindUIFile(const char* name) {
    if (std::strncmp(name, "cut-ins/", 8) == 0) return signature_fx::PictureFile(name);      // comes with the cards
    if (const char* plus = std::strchr(name, '+')) {
        const std::string one(name, plus);
        const std::string under = FindUIFile(one.c_str()), over = FindUIFile((one.substr(0, one.find_last_of('/') + 1) + (plus + 1)).c_str());
        return under.empty() || over.empty() ? under : under + "|" + over;
    }
    const char* roots[] = { "assets/ui", "ui" };
    const char* exts[]  = { ".png", ".jpg", ".jpeg", ".bmp" };
    std::error_code ec;
    for (const char* root : roots)
        for (const char* e : exts) {
            std::string path = std::string(root) + "/" + name + e;
            if (fs::exists(path, ec)) return path;
        }
    // Also try next to the executable.
    char* base = SDL_GetBasePath();
    if (base) {
        for (const char* root : roots)
            for (const char* e : exts) {
                std::string path = std::string(base) + root + "/" + name + e;
                if (fs::exists(path, ec)) { SDL_free(base); return path; }
            }
        SDL_free(base);
    }
    return std::string();
}

// Find a skin texture under assets/skin/ (png/gif/jpg/jpeg/bmp). `name` may be a
// sub-path like "buttons/btn_primary_normal".
std::string FindSkinFile(const char* name) {
    const char* roots[] = { "assets/skin", "assets/skins", "skin", "skins" };
    const char* exts[]  = { ".png", ".gif", ".jpg", ".jpeg", ".bmp" };
    std::error_code ec;
    for (const char* root : roots)
        for (const char* e : exts) {
            std::string path = std::string(root) + "/" + name + e;
            if (fs::exists(path, ec)) return path;
        }
    char* base = SDL_GetBasePath();
    if (base) {
        for (const char* root : roots)
            for (const char* e : exts) {
                std::string path = std::string(base) + root + "/" + name + e;
                if (fs::exists(path, ec)) { SDL_free(base); return path; }
            }
        SDL_free(base);
    }
    return std::string();
}
} // namespace

void PreloadUIAsync(const char* name, bool urgent) {
    if (!name || !*name || !g_ready) return;
    std::string key(name);
    // Wanted again: a release still queued for it (a screen left a moment ago,
    // or one still retrying because the sprite was mid-load) must not now free
    // what the screen being entered is about to draw — that freed it on the next
    // frame and the new screen then decoded it again on the render thread. A
    // queued FAMILY release ("field/") that covers it is dropped too: entering a
    // duel again means that family is in use again.
    if (!g_release_deferred.empty())
        g_release_deferred.erase(std::remove(g_release_deferred.begin(), g_release_deferred.end(), key),
                                 g_release_deferred.end());
    if (!g_release_prefix_deferred.empty())
        g_release_prefix_deferred.erase(
            std::remove_if(g_release_prefix_deferred.begin(), g_release_prefix_deferred.end(),
                           [&](const std::string& p) { return key.compare(0, p.size(), p) == 0; }),
            g_release_prefix_deferred.end());
    if (g_ui_cache.find(key) != g_ui_cache.end()) return;   // loaded (or failed) already
    if (urgent) {
        // Already queued (normally, earlier)? Move it up rather than queue it twice.
        std::lock_guard<std::mutex> lk(g_async_mtx);
        for (auto it = g_decode_queue.begin(); it != g_decode_queue.end(); ++it)
            if ((*it)->key == key) {
                AsyncJob* job = *it;
                job->urgent = true;
                g_decode_queue.erase(it);
                g_decode_queue.push_front(job);
                return;
            }
    }
    // Resolve the path up front (cheap filesystem existence checks); a missing
    // file becomes a permanent miss immediately, same as the synchronous path.
    const bool atlas = IsBadgeAtlas(key);
    std::string path = atlas ? std::string{} : FindUIFile(name);
    if (!atlas && path.empty()) {
        g_ui_cache[key] = Tex{0, 0, 0, 3};
        return;
    }
    // Sized OUTSIDE the lock — see the worker's charge for why the real number
    // has to be known before the job is admitted, and the comment there for why
    // it must not be measured while holding g_async_mtx.
    const size_t est = atlas ? kAtlasW*kAtlasH*4 : EstimateDecodedBytes(path);
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        if (IsPendingLocked(key)) return;                   // already queued
        g_pending_keys.insert(key);
        AsyncJob* job = new AsyncJob;
        job->key  = key;
        job->path = path;
        job->est  = est;
        job->urgent = urgent;
        if (urgent) g_decode_queue.push_front(job);
        else        g_decode_queue.push_back(job);
        StartWorkersLocked();
    }
    g_async_cv.notify_one();
}

// Same job, but for an image addressed by PATH rather than by UI name — the
// asynchronous twin of GetExternal. See the header for why the card editor wants
// it. The only differences from PreloadUIAsync above are that the path is taken
// verbatim (there is no FindUIFile step to resolve) and the cache key carries the
// same "ext:" namespace GetExternal reads, so the worker publishes straight into
// the slot GetExternal will look in.
void PreloadExternalAsync(const char* path) {
    if (!path || !*path || !g_ready) return;
    const std::string key = std::string("ext:") + path;
    if (g_ui_cache.find(key) != g_ui_cache.end()) return;   // resident or a resolved miss
    const size_t est = EstimateDecodedBytes(path);
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        if (IsPendingLocked(key)) return;                   // already queued
        g_pending_keys.insert(key);
        AsyncJob* job = new AsyncJob;
        job->key  = key;
        job->path = path;
        job->est  = est;
        g_decode_queue.push_back(job);
        StartWorkersLocked();
    }
    g_async_cv.notify_one();
}

// ── Pre-filtered variant, built on a worker ──────────────────────────────────
//
// The last synchronous texture work left in the process. GetScaled and
// GetUIScaled decoded the source file, converted it, packed the rows,
// box-filtered it to the bucket, faded the edge alpha and uploaded — the whole
// chain, on the render thread, inside one frame, at 4.7-9.8ms a time. The
// one-item-per-frame cap made that survivable (a 10ms frame rather than an 80ms
// one) but rationing is not removing.
//
// The worker already ran every stage of that chain for its own store-time
// downscale, so this adds a job KIND, not a pipeline. `bucket` is the target
// height; `card_id` zero means a NAMED sprite, whose `key` is the "name@bucket"
// slot GetUIScaled already reads out of g_ui_cache.
//
// Returns true when the work is queued or already in flight — i.e. when the
// caller should keep showing the unfiltered image and ask again next frame.
// False means no worker exists to do it, and the caller must fall back to
// building it itself.
// Internal: nothing outside this file builds variants, and the file's convention
// is that such helpers have internal linkage.
namespace {
bool PreloadScaledAsync(const std::string& key, int bucket,
                        uint32_t card_id, const char* ui_name, int outline = 1) {        // outline: 1 softened, 2 left alone
    if (!g_ready || bucket <= 0) return false;
    // Pending check FIRST, before the path is resolved, and that ordering is not
    // cosmetic: this runs every frame for every card still waiting on a variant,
    // and FindUIFile walks candidate folders with filesystem existence checks.
    // Resolving up front would put a handful of syscalls per sprite per frame on
    // the render thread — a slower version of the cost being removed. Safe to do
    // in two steps because every caller is the render thread.
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        if (IsPendingLocked(key)) return true;          // already queued
    }
    const std::string path = card_id ? FindFile(card_id)
                                     : !ui_name ? std::string()
                                     : std::strncmp(ui_name, "ext:", 4) == 0 ? std::string(ui_name + 4) : FindUIFile(ui_name);
    if (path.empty()) return false;                     // no source → build nothing
    bool have_worker = false;
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        g_pending_keys.insert(key);
        AsyncJob* job     = new AsyncJob;
        job->key          = key;
        job->path         = path;
        job->scale_bucket = bucket;
        job->scale_card   = card_id;
        job->scale_plain  = outline == 2;
        // FRONT of the queue, not the back.
        //
        // A variant is a quality upgrade to something ALREADY on screen: until it
        // lands the caller draws the full-resolution image, which is the jagged,
        // shimmering version the variants exist to replace. Queued behind a
        // duel's worth of card-art decodes it arrived seconds late, and Aimer saw
        // exactly that — hand cards "look jagged and not smooth, but after a few
        // seconds the jaggedness smooths out". Card art queued behind a variant
        // merely leaves a blank card slightly longer, which is far less
        // noticeable than a card visibly resolving in your hand.
        g_decode_queue.push_front(job);
        StartWorkersLocked();
        have_worker = !g_workers.empty();
    }
    g_async_cv.notify_one();
    return have_worker;
}
} // namespace

void PreloadCardAsync(uint32_t card_id) {
    if (card_id == 0 || !g_ready) return;
    auto it = g_cache.find(card_id);
    if (it != g_cache.end() && (it->second.id != 0 || it->second.tries >= 3))
        return;                                             // loaded (or permanent miss)
    if (g_card_inflight.find(card_id) != g_card_inflight.end())
        return;                                             // already queued
    std::string key = "card:" + std::to_string(card_id);
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        if (IsPendingLocked(key)) return;                   // already queued
        g_pending_keys.insert(key);
        g_card_inflight.insert(card_id);
        AsyncJob* job = new AsyncJob;
        job->key     = key;
        job->card_id = card_id;
        // job->path stays empty: the WORKER resolves it (building the shared
        // path index off-thread on first use — see AsyncWorkerMain).
        g_decode_queue.push_back(job);
        StartWorkersLocked();
    }
    g_async_cv.notify_one();
}

// ── Allocation-free fast path for GetUI / GetSkin ────────────────────────────
// These two are the most-called functions in the whole renderer: the duel board
// alone asks for a couple of hundred named sprites per frame, and the skin does
// the same again for every button, frame and ornament. Each call built a
// std::string from the name — a heap allocation for anything past the small-string
// limit, which "frames/frame_panel" and friends comfortably exceed — hashed it,
// probed the map, and then threw the string away. For GetSkin it was worse: the
// key is "skin:" + name, which allocates unconditionally.
//
// Every one of those call sites passes a string LITERAL, so the const char* it
// hands over is a fixed address for the life of the process, unique per site.
// That makes the pointer itself a near-perfect cache key. A small direct-mapped
// table keyed on it turns the common case into a hash of one pointer and a short
// strcmp, with no allocation at all.
//
// The strcmp is not paranoia. A caller is free to pass something that ISN'T a
// literal — a std::string's c_str(), a stack buffer — and such an address can be
// reused later by completely different text. Comparing the live bytes against the
// copy stored at insert time is what makes a pointer collision impossible to turn
// into a wrong texture. Names too long for the inline buffer simply aren't
// memoised, so the slow path stays correct for them.
//
// Only successfully-resident textures (id != 0) are memoised: a miss, a pending
// preload or a failed load must keep falling through to the real logic below so
// it can retry, publish, or count its tries.
namespace {

constexpr size_t kNameMemoSlots = 256;   // power of two
constexpr size_t kNameMemoMax   = 64;    // longest name we will memoise (incl. NUL)

struct NameMemo {
    const char* key = nullptr;           // the caller's pointer — the fast compare
    char        name[kNameMemoMax] = {}; // a copy of the bytes — the safe compare
    GLuint      id = 0;
    int         w = 0, h = 0;
};

NameMemo g_ui_memo[kNameMemoSlots];
NameMemo g_skin_memo[kNameMemoSlots];
// Scaled UI sprites use the same deletion lifecycle. Only exact bucket
// hits are memoized so a pending sharper variant can still replace a fallback.
NameMemo g_variant_memo[kNameMemoSlots];
int g_variant_height[kNameMemoSlots] = {};

inline size_t NameMemoSlot(const char* p) {
    uint64_t v = (uint64_t)(uintptr_t)p;
    v ^= v >> 33; v *= 0xff51afd7ed558ccdULL; v ^= v >> 29;
    return (size_t)(v & (kNameMemoSlots - 1));
}

inline const NameMemo* NameMemoFind(const NameMemo* table, const char* name) {
    const NameMemo& m = table[NameMemoSlot(name)];
    if (m.key == name && m.id != 0 && std::strcmp(m.name, name) == 0) return &m;
    return nullptr;
}

inline void NameMemoStore(NameMemo* table, const char* name, GLuint id, int w, int h) {
    if (id == 0) return;
    const size_t n = std::strlen(name);
    if (n + 1 > kNameMemoMax) return;    // too long to validate cheaply — skip it
    NameMemo& m = table[NameMemoSlot(name)];
    m.key = name;
    std::memcpy(m.name, name, n + 1);
    m.id = id; m.w = w; m.h = h;
}

// Any texture deletion invalidates the memos wholesale. Deletion happens exactly
// twice in this file (ReleaseUI and Shutdown), neither of them on a hot path, so
// clearing 512 small structs there costs nothing and removes any chance of a
// dangling GL name being handed back.
void ClearNameMemos() {
    ++g_ui_stamp;
    for (size_t i = 0; i < kNameMemoSlots; ++i) {
        g_ui_memo[i]   = NameMemo{};
        g_skin_memo[i] = NameMemo{};
        g_variant_memo[i] = NameMemo{};
    }
}

} // namespace

ImTextureID LogBadge(int index, int px, ImVec2& uv0, ImVec2& uv1) {
    if (index < 0 || index >= 6) return 0;
    auto from = [&](const Tex& t) {
        const float cell = (float)t.h * 0.5f, x = float(index%3)*cell + 1.0f, y = float(index/3)*cell + 1.0f;
        uv0 = ImVec2(x/(float)t.w, y/(float)t.h);
        uv1 = ImVec2((x+cell-2.0f)/(float)t.w, (y+cell-2.0f)/(float)t.h);
        return TexRef(t.id);
    };
    // One set for each size they are drawn at, pixel for pixel: at under twenty pixels across
    // the sampler would skip most of a 128-pixel picture. The full size stands in till it is made.
    if (px >= 4 && px < kBadgeSize) {
        char key[40];
        std::snprintf(key, sizeof(key), "%s@%d", kBadgeAtlas, px);
        const auto own = g_ui_cache.find(key);
        if (own == g_ui_cache.end()) PreloadUIAsync(key);
        else if (own->second.id) return from(own->second);
    }
    const auto it = g_ui_cache.find(kBadgeAtlas);
    if (it != g_ui_cache.end() && it->second.id) return from(it->second);
    // A custom-sized or missing badge must not disable the other five.
    uv0 = ImVec2(0,0);
    uv1 = ImVec2(1,1);
    if (it == g_ui_cache.end() && UiLoading(kBadgeAtlas)) return 0;
    return GetUI(kBadges[index]);
}

ImTextureID GetUI(const char* name, int* out_w, int* out_h) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!name || !*name) return (ImTextureID)0;

    if (const NameMemo* m = NameMemoFind(g_ui_memo, name)) {
        if (out_w) *out_w = m->w;
        if (out_h) *out_h = m->h;
        return TexRef(m->id);
    }

    std::string key(name);
    auto it = g_ui_cache.find(key);
    if (it != g_ui_cache.end()) {
        if (it->second.id != 0 || it->second.tries >= 3) {
            NameMemoStore(g_ui_memo, name, it->second.id, it->second.w, it->second.h);
            if (out_w) *out_w = it->second.w;
            if (out_h) *out_h = it->second.h;
            return TexRef(it->second.id);
        }
    }

    // Mid-preload (PreloadUIAsync has it in flight): report "not yet" WITHOUT
    // falling through to a synchronous load — that would decode the same huge
    // file a second time, on the render thread, defeating the whole point.
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        if (IsPendingLocked(key)) return (ImTextureID)0;
    }

    // A sprite with a store-time downscale must never come in through the
    // synchronous path: this one uploads the surface as-is, so it would publish
    // the full-resolution sheet under the same key the async path was going to
    // fill with a quarter-size one — and whichever landed first would win for the
    // rest of the session. Queue the preload and report "not yet"; these are
    // large sheets that have no business being decoded inside a frame anyway.
    //
    // NOT extended to every miss, though it was tried. GetUI is how the UI learns
    // a sprite's SIZE as well as its pixels — settings_overlay's plateW sizes its
    // buttons from the returned w/h and falls back to a guess when there is no
    // texture yet — so making every first request return 0 would pop the layout
    // of a page for a frame or two the first time it opens. A caller that wants a
    // big sprite off the render thread asks for it ahead of time instead; see
    // MainMenu::OnEnter, which is where the two 17ms logos went.
    if (UiLoadScale(key) < 1.0f) {
        PreloadUIAsync(name);
        return (ImTextureID)0;
    }

    if (SyncBudgetSpent()) return (ImTextureID)0;

    Tex t{0, 0, 0, 0};
    if (it != g_ui_cache.end()) t.tries = it->second.tries;

    if (g_ready) {
        std::string path = FindUIFile(name);
        if (!path.empty()) {
            t.id = LoadAndUploadSync(path.c_str(), t.w, t.h);
            if (t.id != 0) ++g_uploads_this_frame;
        } else {
            t.tries = 3;   // no file → stop scanning
        }
    }
    if (t.id == 0) t.tries += 1;
    g_ui_cache[key] = t;
    NameMemoStore(g_ui_memo, name, t.id, t.w, t.h);

    if (out_w) *out_w = t.w;
    if (out_h) *out_h = t.h;
    return TexRef(t.id);
}


// The pre-filtered copy built NOW, on the render thread, exactly as the worker
// would build it (same decode, ResampleAreaRGBA, FadeEdgeAlpha), so a worker
// result for the same key that lands later replaces it with identical pixels.
// Returns the entry's texture, or 0 if the art cannot be decoded.
namespace {
GLuint BuildScaledNow(uint32_t card_id, int bucket, int& out_w, int& out_h) {
    SyncScope _ss{"scale-card-now", std::to_string(card_id) + "@" + std::to_string(bucket)};
    const std::string path = FindFile(card_id);
    if (path.empty()) return 0;
    SDL_Surface* surf = IMG_Load(path.c_str());
    SDL_Surface* conv = surf ? SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0) : nullptr;
    if (surf) SDL_FreeSurface(surf);
    GLuint id = 0;
    if (conv && conv->w > 0 && conv->h > 0) {
        int sw = conv->w, sh = conv->h;
        std::vector<unsigned char> px((size_t)sw * 4 * sh);
        const unsigned char* src = static_cast<const unsigned char*>(conv->pixels);
        for (int row = 0; row < sh; ++row)
            std::memcpy(&px[(size_t)row * sw * 4], src + (size_t)row * conv->pitch, (size_t)sw * 4);
        int tw = (int)((int64_t)sw * bucket / sh);
        if (tw < 1) tw = 1;
        if (ResampleFineRGBA(px, sw, sh, tw, bucket)) {
            FadeEdgeAlpha(px, sw, sh);
            GlFlushErrors();
            id = NewRgbaTexture(sw, sh, px.data());
            if (id && !gfx::Native() && !GlUploadOk("scale-now", sw, sh)) { TexDelete(id); id = 0; }
            if (id) { out_w = sw; out_h = sh; ++g_uploads_this_frame; }
        }
    }
    if (conv) SDL_FreeSurface(conv);
    return id;
}
} // namespace

ImTextureID GetScaledFinal(uint32_t card_id, int want_h, int* out_w, int* out_h) {
    if (card_id != 0 && want_h > 0 && NoArt(card_id)) { g_cache_used[card_id] = g_tex_now_ms; return GetUICrisp("cards/unknown", (float)want_h, out_w, out_h); }
    int fw = 0, fh = 0;
    ImTextureID full = Get(card_id, &fw, &fh);
    if (out_w) *out_w = fw;
    if (out_h) *out_h = fh;
    if (card_id == 0 || want_h <= 0 || want_h > 400 || !g_ready)
        return GetScaled(card_id, want_h, out_w, out_h);
    const int bucket = CardBucket(want_h);
    const uint64_t key = ScaledKey(card_id, bucket);
    auto it = g_scaled_cache.find(key);
    if (it != g_scaled_cache.end() && it->second.t.id != 0 && !it->second.interim) {
        it->second.used = g_tex_frame;
        if (out_w) *out_w = it->second.t.w;
        if (out_h) *out_h = it->second.t.h;
        return TexRef(it->second.t.id);
    }
    // Art not resident yet: the card is still fading in from its placeholder,
    // and GetScaled's own handling (which may already hand back a finished
    // copy) is what that path has always shown.
    if (!full || fh <= 0) return GetScaled(card_id, want_h, out_w, out_h);
    // Small enough that the original IS the final image.
    if (fh <= (int)(bucket * 1.3f)) return full;
    if (it != g_scaled_cache.end() && it->second.t.tries >= 3) {   // cannot be built
        // Kept alive while it is drawn: a card with no picture otherwise idled out
        // every few seconds and was looked for on disk again in the middle of a frame.
        it->second.used = g_tex_frame;
        return full;
    }

    // Not built (or only the GPU stand-in): build it now. Deliberately outside
    // the variant byte budget and the per-frame sync budget, because this is
    // only asked for by cards resting in a hand, which is never more than a
    // dozen, and the alternative is drawing the unfiltered art and swapping it
    // a few frames later in front of the player.
    int tw = 0, th = 0;
    const GLuint id = BuildScaledNow(card_id, bucket, tw, th);
    if (!id) {
        const ImTextureID r = GetScaled(card_id, want_h, out_w, out_h);
        // A card with no picture at all: the copy of the placeholder that call made is
        // the final one. Left as a stand-in it was looked for on disk again every frame.
        auto c = g_cache.find(card_id);
        if (c != g_cache.end() && c->second.id == 0 && c->second.tries >= 3)
            if (auto s = g_scaled_cache.find(key); s != g_scaled_cache.end()) s->second.interim = false;
        return r;
    }
    if (it != g_scaled_cache.end() && it->second.t.id) {
        DeferDeleteTexture(it->second.t.id);
        ScaledUncharge(it->second);
    }
    g_scaled_cache[key] = ScaledTex{Tex{id, tw, th, 0}, g_tex_frame};
    g_scaled_bytes += (size_t)tw * th * 4;
    if (out_w) *out_w = tw;
    if (out_h) *out_h = th;
    return TexRef(id);
}

void PreloadScaledCard(uint32_t card_id, int want_h) {
    if (card_id == 0 || want_h <= 0 || want_h > 400 || !g_ready) return;   // as GetScaled
    const int bucket = CardBucket(want_h);
    auto vit = g_scaled_cache.find(ScaledKey(card_id, bucket));
    if (vit != g_scaled_cache.end() && (vit->second.t.id != 0 || vit->second.t.tries >= 3)) {
        // A ready entry made by GetScaled's GPU interim is replaced by the CPU
        // build anyway; leave it to that path.
        return;
    }
    PreloadScaledAsync("scaled:" + std::to_string(card_id) + "@" + std::to_string(bucket),
                       bucket, card_id, nullptr);
}

ImTextureID GetScaled(uint32_t card_id, int want_h, int* out_w, int* out_h) {
    if (card_id != 0 && want_h > 0 && NoArt(card_id)) { g_cache_used[card_id] = g_tex_now_ms; return GetUICrisp("cards/unknown", (float)want_h, out_w, out_h); }
    // Same shape as GetUIScaled below, and for the same reason: card ART is the
    // other badly minified sprite in the duel view. A 512x745 illustration drawn
    // into a ~157px hand card is a ~4.7x reduction, and with MD Hands every one
    // of those cards is drawn ROTATED — so the four texels GL_LINEAR reads are
    // four out of roughly twenty, and which four shifts as the arc tilts. That
    // is the same crawl the card backs had, arriving by the same route.
    //
    // Keyed on the card id AND the height, so the previewer's large draw and the
    // hand's small one are different entries and neither softens the other.
    int fw = 0, fh = 0;
    ImTextureID full = Get(card_id, &fw, &fh);
    if (out_w) *out_w = fw;
    if (out_h) *out_h = fh;

    // Start the VARIANT before the full art has arrived, not after it.
    //
    // This is why a card dealt at duel start looked jagged for a few frames. The
    // two decodes were strictly sequential: Get() queues the full art and returns
    // 0, so this function returned 0 too and never reached the variant request;
    // only once the full art had decoded, uploaded and become resident did the
    // NEXT frame's call finally queue the variant — which then decoded the very
    // same file a second time and uploaded again. Two file decodes and two upload
    // cycles end to end, with the unfiltered image on screen for all of it, which
    // is precisely the shimmer the variants exist to remove.
    //
    // Queued here the two run CONCURRENTLY, and since variant jobs go to the
    // front of the decode queue the small one usually finishes first — so the
    // card's first drawn frame tends to be the filtered one.
    //
    // Guarded on want_h rather than on the source size, because the source size
    // is exactly what is not known yet. Card illustrations run 592-1185 tall, so
    // a draw height at or under 400 is a reduction of at least 1.5x on the
    // smallest of them and well past 1.6x on everything else — the threshold the
    // real test below uses. Above 400 (the previewer, a close-up) this waits for
    // fh and decides properly, because there a variant is often not wanted at all
    // and speculatively building one would be pure waste.
    const int bucket = (want_h > 0)
                     ? CardBucket(want_h)
                     : 64;

    if (card_id != 0 && want_h > 0) {
        // A variant already built for this bucket is the right answer whether or
        // not the full-resolution art happens to be resident yet — and with both
        // decodes running concurrently the small one often wins, so this is the
        // path that actually removes the jagged frames rather than shortening
        // them. Without it the `!full` guard below would return 0 and the ready
        // variant would sit unused until its own source arrived.
        auto vit = g_scaled_cache.find(ScaledKey(card_id, bucket));
        if (vit != g_scaled_cache.end() && vit->second.t.id != 0) {
            vit->second.used = g_tex_frame;
            if (out_w) *out_w = vit->second.t.w;
            if (out_h) *out_h = vit->second.t.h;
            return TexRef(vit->second.t.id);
        }
        if (!full && want_h <= 400 && g_ready)
            PreloadScaledAsync("scaled:" + std::to_string(card_id) + "@" +
                               std::to_string(bucket), bucket, card_id, nullptr);
    }

    if (!full || fw <= 0 || fh <= 0 || want_h <= 0 || card_id == 0) return full;

    if (fh <= (int)(bucket * 1.3f)) return full;

    // Only the FAILED case is left to check here. A live variant for this bucket
    // was already returned by the lookup above, which runs before the `!full`
    // guard so that a ready variant is used even while its source art is still
    // loading — so the "found a good one" branch that used to sit here was
    // unreachable and is gone.
    const uint64_t key = ScaledKey(card_id, bucket);
    auto it = g_scaled_cache.find(key);
    if (it != g_scaled_cache.end()) {
        it->second.used = g_tex_frame;                 // touched: keep it alive
        if (it->second.t.tries >= 3) return full;      // cannot be built
    }

    if (g_scaled_bytes >= kScaledBudget) return full;

    // Interim variant, built on the GPU from the texture already resident, so
    // there is no frame in which the unfiltered image is on screen. See
    // GpuScaleTexture. The async build below still runs and still replaces this
    // with the alpha-weighted, edge-faded version; this only fills the gap.
    if (full && fw > 0 && fh > 0) {
        int tw = (int)((int64_t)fw * bucket / fh);
        if (tw < 1) tw = 1;
        GLuint gid = GpuScaleTexture(TexIdOf(full), fw, fh, tw, bucket);
        if (gid) {
            g_scaled_cache[key] = ScaledTex{Tex{gid, tw, bucket, 0}, g_tex_frame, false, 0, true};
            g_scaled_bytes += (size_t)tw * bucket * 4;
            if (out_w) *out_w = tw;
            if (out_h) *out_h = bucket;
            // Queue the CPU version before returning, so the upgrade is already
            // in flight rather than waiting for the next frame to notice.
            PreloadScaledAsync("scaled:" + std::to_string(card_id) + "@" +
                               std::to_string(bucket), bucket, card_id, nullptr);
            return TexRef(gid);
        }
    }

    // No GPU path (entry points missing). Build it on a worker and keep drawing
    // the full-resolution image meanwhile.
    // Showing `full` for a frame or two is not a new state — it is exactly what
    // this function already returned whenever the per-frame budget was spent, or
    // the byte budget was, so every caller has always handled it.
    //
    // The pending check is inside PreloadScaledAsync, so repeat calls while the
    // job is in flight cost one map probe and do not re-queue.
    {
        const std::string akey = "scaled:" + std::to_string(card_id) + "@" +
                                 std::to_string(bucket);
        if (PreloadScaledAsync(akey, bucket, card_id, nullptr))
            return full;
    }

    // No worker could take it (thread creation failed). Build it here, rationed,
    // exactly as before — otherwise the variants would simply never exist.
    if (SyncBudgetSpent()) return full;

    Tex t{0, 0, 0, 0};
    if (it != g_scaled_cache.end()) t.tries = it->second.t.tries;

    if (g_ready) {
        SyncScope _ss{"scale-card",
                      std::to_string(card_id) + "@" + std::to_string(bucket)};
        // FindFile consults the path index the async loader already built, so
        // this is a map lookup and a decode, not a folder scan.
        std::string path = FindFile(card_id);
        SDL_Surface* surf = path.empty() ? nullptr : IMG_Load(path.c_str());
        SDL_Surface* conv = surf ? SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0)
                                 : nullptr;
        if (surf) SDL_FreeSurface(surf);
        if (conv && conv->w > 0 && conv->h > 0) {
            int sw = conv->w, sh = conv->h;
            const int packed_pitch = sw * 4;
            std::vector<unsigned char> px((size_t)packed_pitch * sh);
            const unsigned char* src = static_cast<const unsigned char*>(conv->pixels);
            for (int row = 0; row < sh; ++row)
                std::memcpy(&px[(size_t)row * packed_pitch],
                            src + (size_t)row * conv->pitch, packed_pitch);

            int th = bucket;
            int tw = (int)((int64_t)sw * th / sh);
            if (tw < 1) tw = 1;
            if (ResampleFineRGBA(px, sw, sh, tw, th)) {
                // Fade the outermost texel to zero alpha, so a card drawn at an
                // angle gets a soft silhouette instead of a staircase. See
                // FadeEdgeAlpha — this is the only place AddImageQuad's total
                // lack of edge antialiasing can be answered. Dimensions are
                // unchanged, so nothing downstream shifts by a pixel.
                FadeEdgeAlpha(px, sw, sh);
                t.id = NewRgbaTexture(sw, sh, px.data());
                if (t.id) {
                    t.w = sw; t.h = sh;
                    g_scaled_bytes += (size_t)sw * sh * 4;
                    ++g_uploads_this_frame;
                }
            }
        }
        if (conv) SDL_FreeSurface(conv);
        if (path.empty()) t.tries = 3;
    }
    if (t.id == 0) t.tries += 1;
    g_scaled_cache[key] = ScaledTex{t, g_tex_frame};

    if (t.id == 0) return full;
    if (out_w) *out_w = t.w;
    if (out_h) *out_h = t.h;
    return TexRef(t.id);
}

// ── Thumbnails: the small variant WITHOUT the full-size art ──────────────────
//
// GetScaled opens with Get(), and for the duel that is right: the same card is
// about to be drawn large in the previewer, so the full face is wanted anyway.
// For a deck-editor list it is pure waste. Scrolling past a card queued a
// megapixel decode and a 3.9MB upload for a picture drawn 70 pixels tall — the
// log caught 117 of them, 391MB, in one scroll — and those jobs sat in the same
// queue, on the same workers, under the same upload budget as the small images
// the list was actually waiting for.
//
// This asks for the variant and nothing else. Same cache, same buckets, same
// pixels as GetScaled; it just never touches the full-size path unless the
// thumbnail genuinely cannot be made.
namespace {
inline int ThumbBucketFor(int want_h) {
    return CardBucket(want_h);   // as GetScaled
}
} // namespace

ImTextureID GetThumb(uint32_t card_id, int want_h, int* out_w, int* out_h,
                     float* out_fade) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (out_fade) *out_fade = 1.0f;
    if (card_id == 0) return (ImTextureID)0;
    ++g_thumb_calls;                                   // a thumbnail screen is up

    const int bucket = (want_h > 0) ? ThumbBucketFor(want_h) : 0;
    // Not a thumbnail-sized request (or nothing initialised): the ordinary path.
    if (!g_ready || bucket <= 0 || bucket > kThumbMaxBucket) {
        if (out_fade) *out_fade = ArtFade(card_id);
        return GetScaled(card_id, want_h, out_w, out_h);
    }

    const uint64_t key = ScaledKey(card_id, bucket);
    auto it = g_scaled_cache.find(key);
    if (it != g_scaled_cache.end()) {
        it->second.used = g_tex_frame;                 // touched: keep it alive
        if (it->second.t.id != 0) {
            if (out_w) *out_w = it->second.t.w;
            if (out_h) *out_h = it->second.t.h;
            if (out_fade) *out_fade = FadeFromBorn(it->second.born_ms);
            return TexRef(it->second.t.id);
        }
        if (it->second.t.tries >= 3) {
            // No thumbnail can exist: there is no art file (Get hands back the
            // "unknown card" face for that), or the art is already no taller
            // than the bucket (and the full image IS the right size).
            if (out_fade) *out_fade = ArtFade(card_id);
            if (NoArt(card_id)) return GetScaled(card_id, want_h, out_w, out_h);
            return Get(card_id, out_w, out_h);
        }
    }

    // The full face happens to be resident already — the previewer showed this
    // card, or a duel just ended. GetScaled builds its interim variant from that
    // on the GPU this very frame, which beats any file read. Probed directly
    // rather than through Get(), because Get() would QUEUE the face when it is
    // not there, and not doing that is the reason this function exists.
    auto full = g_cache.find(card_id);
    if (full != g_cache.end()) {
        if (full->second.id != 0) {
            if (out_fade) *out_fade = ArtFade(card_id);
            // GetScaled stops building once its own 12MB budget is spent and
            // hands back the full image from then on — which, called every
            // frame, would also keep that 3.9MB face resident for as long as the
            // card is on screen. Thumbnails have a budget of their own, so past
            // that point ask for a real one and show the full image only until
            // it lands.
            if (g_scaled_bytes >= kScaledBudget)
                ThumbRequest(card_id, bucket, /*visible=*/false);
            return GetScaled(card_id, want_h, out_w, out_h);
        }
        if (full->second.tries >= 3)                   // known to have no art
            return GetScaled(card_id, want_h, out_w, out_h);
    }

    // Ask a thumbnail worker for it and draw the placeholder meanwhile. With a
    // warm disk cache the answer is back before the next frame or the one after.
    if (!ThumbRequest(card_id, bucket, /*visible=*/true)) {
        // No worker could be started. Do what was done before.
        if (out_fade) *out_fade = ArtFade(card_id);
        return GetScaled(card_id, want_h, out_w, out_h);
    }
    return (ImTextureID)0;
}

void PreloadThumbAsync(uint32_t card_id, int want_h) {
    if (card_id == 0 || want_h <= 0 || !g_ready) return;
    ++g_thumb_calls;
    const int bucket = ThumbBucketFor(want_h);
    if (bucket > kThumbMaxBucket) return;
    auto it = g_scaled_cache.find(ScaledKey(card_id, bucket));
    if (it != g_scaled_cache.end()) {
        // Already here (or known unbuildable). Touching it is the point of
        // calling this every frame: a thumbnail waiting just off screen must not
        // idle out and be fetched a second time when it finally scrolls in.
        it->second.used = g_tex_frame;
        return;
    }
    auto full = g_cache.find(card_id);
    if (full != g_cache.end() && (full->second.id != 0 || full->second.tries >= 3))
        return;                                        // GetThumb has a faster answer
    ThumbRequest(card_id, bucket, /*visible=*/false);
}

ImTextureID PeekThumb(uint32_t card_id, int* out_w, int* out_h) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (card_id == 0) return (ImTextureID)0;
    // Largest first: this is for stretching into a bigger box.
    for (int b = kThumbMaxBucket; b >= 64; b -= 64) {
        auto it = g_scaled_cache.find(ScaledKey(card_id, b));
        if (it == g_scaled_cache.end() || it->second.t.id == 0) continue;
        if (out_w) *out_w = it->second.t.w;
        if (out_h) *out_h = it->second.t.h;
        return TexRef(it->second.t.id);
    }
    return (ImTextureID)0;
}

void WarmThumbCache(const uint32_t* ids, size_t count, int want_h) {
    if (!g_ready) return;
    const int bucket = (want_h > 0) ? ThumbBucketFor(want_h) : 0;
    std::vector<uint32_t> list;
    if (ids && count > 0 && bucket > 0 && bucket <= kThumbMaxBucket) {
        if (count > kThumbWarmMax) count = kThumbWarmMax;
        list.reserve(count);
        for (size_t i = 0; i < count; ++i)
            if (ids[i] != 0) list.push_back(ids[i]);
    }
    if (!list.empty() && !ThumbWorkersStart()) return;
    if (list.empty() && g_thumb_workers.empty()) return;   // nothing to cancel
    {
        // Replaces whatever was being warmed: the previous list belonged to a
        // result set that is no longer on screen. The item a worker is in the
        // middle of finishes; nothing after it starts.
        std::lock_guard<std::mutex> lk(g_thumb_mtx);
        g_warm_ids.swap(list);
        g_warm_next   = 0;
        g_warm_bucket = bucket;
    }
    g_thumb_cv.notify_one();
}

void ThumbCacheStats(unsigned* out_hits, unsigned* out_misses,
                     int* out_live, size_t* out_live_bytes) {
    if (out_hits)   *out_hits   = (unsigned)g_ts_hits.load();
    if (out_misses) *out_misses = (unsigned)g_ts_misses.load();
    if (out_live) {
        int n = 0;
        for (const auto& kv : g_scaled_cache)
            if (kv.second.thumb && kv.second.t.id) ++n;
        *out_live = n;
    }
    if (out_live_bytes) *out_live_bytes = g_thumb_bytes;
}

ImTextureID GetUIScaled(const char* name, int want_h, int* out_w, int* out_h) {
    // Full-resolution first, always. It answers three things at once: whether
    // the sprite exists, how big it actually is, and what to hand back when
    // shrinking is not worth it — and it keeps every existing cache, retry and
    // preload behaviour exactly as it was for callers that land in that case.
    int fw = 0, fh = 0;
    ImTextureID full = GetUI(name, &fw, &fh);
    if (out_w) *out_w = fw;
    if (out_h) *out_h = fh;
    if (!full || fw <= 0 || fh <= 0 || want_h <= 0) return full;

    // Bucket the requested height hard. Card sizes move continuously with the
    // window, and a variant per pixel height would mean a fresh decode and a
    // fresh texture on every frame of a resize. Rounding UP to the next 64px
    // means a whole range of window sizes shares one variant, and the variant
    // is never SMALLER than what was asked for.
    int bucket = ((want_h + 63) / 64) * 64;
    if (bucket <   64) bucket =   64;
    if (bucket > 8192) bucket = 8192;

    // Under about a 1.6x reduction, GL_LINEAR's four taps already cover most of
    // the source footprint and the result is not what anybody would call
    // aliased. Below that threshold a variant would cost memory and a decode to
    // fix a problem that isn't there.
    if (fh <= (int)(bucket * 1.6f)) return full;

    const size_t slot = NameMemoSlot(name);
    if (g_variant_height[slot] == bucket) {
        if (const auto* m = NameMemoFind(g_variant_memo, name)) {
            if (out_w) *out_w = m->w;
            if (out_h) *out_h = m->h;
            return TexRef(m->id);
        }
    }
    std::string key = std::string(name) + "@" + std::to_string(bucket);
    auto it = g_ui_cache.find(key);
    if (it != g_ui_cache.end()) {
        // tries >= 3 means the variant could not be built; fall back to the
        // full-resolution texture rather than drawing nothing.
        if (it->second.id != 0) {
            if (std::strlen(name) < kNameMemoMax) {
                NameMemoStore(g_variant_memo, name, it->second.id, it->second.w, it->second.h);
                g_variant_height[slot] = bucket;
            }
            if (out_w) *out_w = it->second.w;
            if (out_h) *out_h = it->second.h;
            return TexRef(it->second.id);
        }
        if (it->second.tries >= 3) return full;
    } else {
        // Reuse an already-built variant one or two buckets up rather than
        // rebuilding, when it costs nothing in quality. The card-art path no
        // longer needs this — it builds its variant instantly on the GPU from a
        // texture it already has — but named sprites have no such shortcut, so
        // the cheap reuse still earns its place here. The log caught
        // cards/Custom_Cover being rebuilt twice within seconds as its draw
        // height crossed a bucket boundary. Larger only, never smaller, so
        // nothing is ever upscaled.
        // 2.0 rather than the 1.6 the BUILD test uses: buckets round UP, so
        // want_h can sit just above a boundary — a 157px draw buckets to 192 and
        // its neighbour at 256 would miss a 1.6 limit of 251 by five pixels.
        const int limit = (int)(want_h * 2.0f);
        for (int step = 1; step <= 2; ++step) {
            const int b = bucket + step * 64;
            if (b > 8192 || b > limit) break;
            auto n2 = g_ui_cache.find(std::string(name) + "@" + std::to_string(b));
            if (n2 == g_ui_cache.end() || n2->second.id == 0) continue;
            if (n2->second.h > limit) continue;
            if (out_w) *out_w = n2->second.w;
            if (out_h) *out_h = n2->second.h;
            return TexRef(n2->second.id);
        }
    }

    // Not built yet. Queue it on a worker and keep drawing the full-resolution
    // texture until it lands — the variant is a quality improvement, never a
    // prerequisite for something appearing on screen, which is why returning
    // `full` here has always been the correct "not yet" answer.
    //
    // `key` is already "name@bucket", which is the slot this function reads at
    // the top, so the worker's result publishes straight into it through
    // PublishJob's ordinary named-sprite branch.
    if (PreloadScaledAsync(key, bucket, 0, name)) return full;

    // No worker could take it — build it here, rationed, exactly as before.
    if (SyncBudgetSpent()) return full;

    Tex t{0, 0, 0, 0};
    if (it != g_ui_cache.end()) t.tries = it->second.tries;

    if (g_ready) {
        SyncScope _ss{"scale-ui",
                      std::string(name ? name : "?") + "@" + std::to_string(bucket)};
        // Decoded a second time rather than kept from the first load. The async
        // pipeline frees its decode buffer the moment the upload finishes, and
        // holding every sprite's pixels in RAM on the chance a scaled variant is
        // wanted later would cost far more than re-reading one file once per
        // bucket for the handful of sprites this is used on.
        std::string path = FindUIFile(name);
        SDL_Surface* surf = path.empty() ? nullptr : LoadPicture(path);
        SDL_Surface* conv = surf ? SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0)
                                 : nullptr;
        if (surf) SDL_FreeSurface(surf);
        if (conv && conv->w > 0 && conv->h > 0) {
            int sw = conv->w, sh = conv->h;
            const int packed_pitch = sw * 4;
            std::vector<unsigned char> px((size_t)packed_pitch * sh);
            const unsigned char* src = static_cast<const unsigned char*>(conv->pixels);
            for (int row = 0; row < sh; ++row)
                std::memcpy(&px[(size_t)row * packed_pitch],
                            src + (size_t)row * conv->pitch, packed_pitch);

            // Preserve the aspect ratio off the HEIGHT, because that is what the
            // caller asked in. A card is taller than it is wide, so height is
            // also the dimension being reduced hardest.
            int th = bucket;
            int tw = (int)((int64_t)sw * th / sh);
            if (tw < 1) tw = 1;
            if (ResampleFineRGBA(px, sw, sh, tw, th)) {
                // Fade the outermost texel to zero alpha, so a card drawn at an
                // angle gets a soft silhouette instead of a staircase. See
                // FadeEdgeAlpha — this is the only place AddImageQuad's total
                // lack of edge antialiasing can be answered. Dimensions are
                // unchanged, so nothing downstream shifts by a pixel.
                FadeEdgeAlpha(px, sw, sh);
                t.id = NewRgbaTexture(sw, sh, px.data());
                if (t.id) {
                    t.w = sw; t.h = sh;
                    ++g_uploads_this_frame;
                }
            }
        }
        if (conv) SDL_FreeSurface(conv);
        if (path.empty()) t.tries = 3;   // no file → stop retrying
    }
    if (t.id == 0) t.tries += 1;
    g_ui_cache[key] = t;

    if (t.id == 0) return full;          // build failed — full-res is still right
    if (out_w) *out_w = t.w;
    if (out_h) *out_h = t.h;
    return TexRef(t.id);
}

// A sprite, crisp at the height it is about to be drawn at.
//
// The sampler reads four texels whatever the size: a picture much larger than it is drawn is
// mostly skipped, and breaks up into dots; a copy made at just the drawn size is blurred a
// little and loses a third of its detail. A finely shrunk copy half as large again comes out as
// sharp as the art allows, straight or tilted, and does not shimmer.
//
// Copies come in steps of an eighth, so each size gets one that is right for it. A sprite
// changing size as it moves borrows the nearest copy; one is only made for a size that stays.
namespace {
constexpr int   kCrispSteps = 44;             // 16 px up to about 2500
constexpr float kCrispStep  = 1.125f;
inline int CrispHeight(int i) {
    static const std::array<int, kCrispSteps> h = [] { std::array<int, kCrispSteps> a{}; for (int k = 0; k < kCrispSteps; ++k) a[(size_t)k] = (int)(16.0f * std::pow(kCrispStep, (float)k) + 0.5f); return a; }();
    return h[(size_t)i];
}
struct CrispSet {
    struct Step { GLuint id = 0; int w = 0, h = 0; bool tried = false; uint32_t last = 0; int run = 0; };
    std::array<Step, kCrispSteps> steps;
    ImTextureID full = 0;
    uint32_t    seen = 0;                     // g_ui_stamp when `steps` was read
};
std::unordered_map<std::string, CrispSet> g_crisp;
}
ImTextureID GetUICrisp(const char* name, float draw_h, int* out_w, int* out_h) {
    int fw = 0, fh = 0;
    const bool ext = std::strncmp(name, "ext:", 4) == 0;       // a file outside assets/ui (GetExternalCrisp)
    const ImTextureID full = ext ? GetExternal(name + 4, &fw, &fh) : GetUI(name, &fw, &fh);
    if (out_w) *out_w = fw;
    if (out_h) *out_h = fh;
    const float want = draw_h * 1.5f;
    if (!full || fw <= 0 || fh <= 0 || draw_h < 1.0f || want * 1.06f >= (float)fh) return full;
    const int at = std::min(kCrispSteps - 1, std::max(0, (int)std::floor(std::log(want / 16.0f) / std::log(kCrispStep) + 0.5f)));
    const int bucket = CrispHeight(at);
    if (bucket >= fh) return full;

    // Read again whenever a named sprite came or went: copies arrive from the workers, and all
    // of them go when the player picks another card back.
    CrispSet& set = g_crisp[name];
    if (set.seen != g_ui_stamp || set.full != full) {
        if (set.full != full) set.steps.fill({});
        set.full = full; set.seen = g_ui_stamp;
        const std::string base = std::string(name) + "@f";
        for (int i = 0; i < kCrispSteps && CrispHeight(i) < fh; ++i) {
            const auto it = g_ui_cache.find(base + std::to_string(CrispHeight(i)));
            CrispSet::Step& s = set.steps[(size_t)i];
            s.tried = it != g_ui_cache.end();
            s.id = s.tried ? it->second.id : 0;
            if (s.tried) { s.w = it->second.w; s.h = it->second.h; }
        }
    }
    auto give = [&](const CrispSet::Step& s) { if (ext) g_ext_used[std::string(name) + "@f" + std::to_string(s.h)] = g_tex_frame; if (out_w) *out_w = s.w; if (out_h) *out_h = s.h; return TexRef(s.id); };
    CrispSet::Step& s = set.steps[(size_t)at];
    if (s.id) return give(s);

    int near_i = -1;
    for (int d = 1; d < kCrispSteps && near_i < 0; ++d) {
        if (at + d < kCrispSteps && set.steps[(size_t)(at + d)].id) near_i = at + d;
        else if (at - d >= 0 && set.steps[(size_t)(at - d)].id) near_i = at - d;
    }
    if (!s.tried) {
        if (s.last != g_tex_frame) { s.run = s.last + 1 == g_tex_frame ? s.run + 1 : 1; s.last = g_tex_frame; }
        const bool close = near_i >= 0 && std::abs(near_i - at) <= 2;
        if (!close || s.run >= 12)            // a whole card's outline is softened as well, for when it lies tilted
            PreloadScaledAsync(std::string(name) + "@f" + std::to_string(bucket), bucket, 0, name, std::strncmp(name, "cards/", 6) == 0 ? 1 : 2);
    }
    // Until then the nearest copy, unless it is so small that it would show.
    return near_i >= 0 && set.steps[(size_t)near_i].h * 10 >= (int)(draw_h * 8.0f) ? give(set.steps[(size_t)near_i]) : full;
}

ImTextureID GetSkin(const char* name, int* out_w, int* out_h) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!name || !*name) return (ImTextureID)0;

    // Its own memo table, NOT the one GetUI uses: the same literal could in
    // principle be handed to both functions, and they resolve to different files.
    if (const NameMemo* m = NameMemoFind(g_skin_memo, name)) {
        if (out_w) *out_w = m->w;
        if (out_h) *out_h = m->h;
        return TexRef(m->id);
    }

    // Share the UI cache, namespaced so skin keys never collide with UI sprites.
    std::string key = std::string("skin:") + name;
    auto it = g_ui_cache.find(key);
    if (it != g_ui_cache.end()) {
        if (it->second.id != 0 || it->second.tries >= 3) {
            NameMemoStore(g_skin_memo, name, it->second.id, it->second.w, it->second.h);
            if (out_w) *out_w = it->second.w;
            if (out_h) *out_h = it->second.h;
            return TexRef(it->second.id);
        }
    }

    if (SyncBudgetSpent()) return (ImTextureID)0;

    Tex t{0, 0, 0, 0};
    if (it != g_ui_cache.end()) t.tries = it->second.tries;

    if (g_ready) {
        std::string path = FindSkinFile(name);
        if (!path.empty()) {
            t.id = LoadAndUploadSync(path.c_str(), t.w, t.h);
            if (t.id != 0) ++g_uploads_this_frame;
        } else {
            t.tries = 3;   // no file → stop scanning
        }
    }
    if (t.id == 0) t.tries += 1;
    g_ui_cache[key] = t;
    NameMemoStore(g_skin_memo, name, t.id, t.w, t.h);

    if (out_w) *out_w = t.w;
    if (out_h) *out_h = t.h;
    return TexRef(t.id);
}

// ── Card-art cache invalidation ──────────────────────────────────────────────
// NOTE ON DELETION ORDER (applies to this whole function): the cache ENTRIES are
// dropped immediately — nothing may hand out a stale id after an art edit — but
// the GL names go on the deferred queue and are freed at the top of the next
// frame. Invalidate is reachable mid-Render from the card editor, and the frame
// that calls it has already recorded AddImage commands referencing these very
// textures; freeing here lets end-of-frame rendering bind a dead name, or lets a
// glGenTextures later in the same frame recycle it under an existing command.
// Same reasoning as ReleaseUI — see the note on g_release_deferred.
void Invalidate(uint32_t card_id) {
    if (card_id) g_link_design.erase(card_id); else g_link_design.clear();
    if (card_id == 0) {                  // drop every card-art texture
        for (auto& kv : g_cache)
            if (kv.second.id) DeferDeleteTexture(kv.second.id);
        g_cache.clear();
        g_cache_used.clear();
        g_cache_bytes = 0;
        for (auto& kv : g_cu_cache)      // close-ups too: same "art changed" event
            if (kv.second.id) DeferDeleteTexture(kv.second.id);
        g_cu_cache.clear();
        g_cu_used.clear();
        g_cu_bytes = 0;
        for (auto& kv : g_scaled_cache)  // and every pre-filtered variant of them
            if (kv.second.t.id) DeferDeleteTexture(kv.second.t.id);
        g_scaled_cache.clear();
        g_scaled_bytes = 0;
        g_thumb_bytes  = 0;
        // Anything a thumbnail worker is holding was made from art that may no
        // longer be current: forgetting the requests makes the upload step throw
        // those results away. The FILES are left alone here — each carries a
        // fingerprint of its source, so one made from replaced artwork fails the
        // check and is rebuilt on its own, and wiping the folder would make the
        // next scroll pay every decode again for the cards that did not change.
        g_thumb_inflight.clear();
        std::lock_guard<std::mutex> lk(g_path_mtx);
        g_path_index.clear();            // force a fresh scan on next lookup
        g_path_index_built = false;
        g_cu_index.clear();
        g_cu_index_built = false;
        g_fa_index.clear();
        g_fa_index_built = false;
        return;
    }
    auto it = g_cache.find(card_id);
    if (it != g_cache.end()) {
        if (it->second.id) {
            DeferDeleteTexture(it->second.id);
            const size_t b = (size_t)it->second.w * it->second.h * 4;
            g_cache_bytes = (g_cache_bytes >= b) ? g_cache_bytes - b : 0;
        }
        g_cache.erase(it);
        g_cache_used.erase(card_id);
    }
    auto cu = g_cu_cache.find(card_id);
    if (cu != g_cu_cache.end()) {
        if (cu->second.id) {
            DeferDeleteTexture(cu->second.id);
            const size_t b = (size_t)cu->second.w * cu->second.h * 4;
            g_cu_bytes = (g_cu_bytes >= b) ? g_cu_bytes - b : 0;
        }
        g_cu_cache.erase(cu);
        g_cu_used.erase(card_id);
    }
    // Every pre-filtered size of this card. Keyed on (id, bucket), so the id is
    // the high 48 bits and one card's variants are a contiguous span of keys —
    // but an unordered_map has no order to exploit, so this is a sweep. It runs
    // only when a card's art is edited, which is a hand-driven event.
    for (auto sit = g_scaled_cache.begin(); sit != g_scaled_cache.end(); ) {
        if ((uint32_t)(sit->first >> 16) == card_id) {
            if (sit->second.t.id) DeferDeleteTexture(sit->second.t.id);
            ScaledUncharge(sit->second);
            sit = g_scaled_cache.erase(sit);
        } else {
            ++sit;
        }
    }
    // The thumbnail side of the same event. Requests in flight for this card
    // are forgotten, so a result decoded from the OLD picture is discarded when
    // it comes back instead of being published; and the card's cache files are
    // queued for deletion on a worker (file I/O stays off this thread). The
    // source fingerprint would catch a stale file anyway — deleting is what
    // keeps a card whose art was REMOVED from leaving thumbnails behind.
    for (auto fit = g_thumb_inflight.begin(); fit != g_thumb_inflight.end(); ) {
        if ((uint32_t)(fit->first >> 16) == card_id) fit = g_thumb_inflight.erase(fit);
        else                                         ++fit;
    }
    if (g_ready && ThumbWorkersStart()) {
        {
            std::lock_guard<std::mutex> tlk(g_thumb_mtx);
            g_thumb_purge.push_back(card_id);
        }
        g_thumb_cv.notify_one();
    }
    // The art file may have been rewritten under a different extension/location;
    // drop the indexed path so the next lookup re-probes the disk.
    std::lock_guard<std::mutex> lk(g_path_mtx);
    g_path_index.erase(card_id);
    g_cu_index.erase(card_id);
}

// ── Release a named UI sprite ────────────────────────────────────────────────
// Public entry points: QUEUE the release, never perform it here. See the note on
// g_release_deferred — OnExit runs mid-frame, so freeing a GL name at this
// moment can be sampled by draw commands already recorded, or handed straight
// back out by a glGenTextures later in the same frame.
void ReleaseUI(const char* name) {
    if (!name || !*name) return;
    for (const auto& k : g_release_deferred) if (k == name) return;   // already queued
    g_release_deferred.emplace_back(name);
}

void ReleaseUIPrefix(const char* prefix) {
    if (!prefix || !*prefix) return;
    for (const auto& k : g_release_prefix_deferred) if (k == prefix) return;
    g_release_prefix_deferred.emplace_back(prefix);
}

// Hand a GL texture created OUTSIDE this file (the video player's frame target)
// to the same deferred queue, for the same reason: VideoPlayer::Close is called
// from a screen's OnExit, mid-frame, after that frame already drew the video.
void DeferDeleteTexture(unsigned int gl_id) {
    // The g_ready gate is not an optimisation. VideoPlayer instances live inside
    // the screen objects, which are namespace-scope statics that are never reset,
    // so ~Impl runs during STATIC DESTRUCTION — after Shutdown(), after main, and
    // in an order relative to this file's own globals that the standard leaves
    // unspecified. Pushing onto a vector whose destructor may already have run is
    // undefined behaviour on every exit with a video open. After Shutdown there
    // is no GL context and no further BeginFrame to drain the queue anyway, so
    // dropping the id is both safe and correct: the context took it with it.
    if (gl_id != 0 && g_ready) g_delete_tex_deferred.push_back((GLuint)gl_id);
}

// The real work. Only ever called from BeginFrame — see g_release_deferred.
// Returns TRUE when the release completed (or there was nothing to do), FALSE
// when it was skipped because the sprite is still in the async pipeline — the
// caller re-queues in that case. Dropping a skipped release silently is how an
// exit that happens during a preload would pin the sprite for the rest of the
// process: leave the menu inside the two or three frames "logo" takes to warm
// and 11MB never comes back.
bool ReleaseUINow(const char* name) {
    if (!name || !*name) return true;
    std::string key(name);
    // Never yank an entry out from under the async pipeline: a job in flight is
    // about to publish into this very key, and freeing the (not yet existing)
    // texture now would just leave the fresh one resident anyway. Leaving it
    // alone is both safe and honest — the caller can release again later.
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        if (IsPendingLocked(key)) return false;   // try again next frame
    }
    // Any pre-filtered variants of this sprite go with it. GetUIScaled stores
    // those under "<name>@<bucket>", and releasing only the base name would
    // leave them resident with nothing able to reach them — a slow leak across
    // repeated screen entries, and a stale image if the file behind the name
    // ever changes. The "@" is safe to split on because it cannot occur in a
    // sprite name: names are file paths under assets/ui.
    {
        const std::string prefix = key + "@";
        for (auto vit = g_ui_cache.begin(); vit != g_ui_cache.end(); ) {
            if (vit->first.compare(0, prefix.size(), prefix) == 0) {
                if (vit->second.id) TexDelete(vit->second.id);
                vit = g_ui_cache.erase(vit);
            } else {
                ++vit;
            }
        }
    }

    auto it = g_ui_cache.find(key);
    if (it == g_ui_cache.end()) { ClearNameMemos(); return true; }
    if (it->second.id) TexDelete(it->second.id);
    g_ui_cache.erase(it);
    // The fast-path tables may be holding the GL name we just deleted. They are
    // keyed on caller pointers rather than on this key, so there is nothing to
    // look up surgically — clear both. This runs once per screen exit at most.
    ClearNameMemos();
    return true;
}

// Is this sprite currently somewhere in the async decode/upload pipeline?
//
// GetUI returns 0 both for "this file does not exist" and for "a preload is in
// flight", and a caller with a text fallback needs to tell those apart: drawing
// the fallback for the two or three frames a warm-up takes is a visible flash,
// and in the menu's case a layout jump as well, because the text logo and the
// image logo occupy different heights.
bool UiLoading(const char* name) {
    if (!name || !*name) return false;
    std::lock_guard<std::mutex> lk(g_async_mtx);
    return IsPendingLocked(std::string(name));
}

// Release every resident sprite whose name starts with `prefix`.
//
// Exists because the things worth giving back on a screen exit come in families
// — "field/", "fx/", "buttons/" — and naming each member at the call site means
// the release list silently rots the moment a new file joins the folder. The
// duel's two field mats are 16.3MB and 12.4MB and BOTH stay resident (the skin
// setting picks one; the other was merely loaded once), which is nearly thirty
// megabytes pinned behind every menu and deck-editor session.
//
// Same safety rules as ReleaseUI: a sprite still mid-preload is skipped rather
// than torn out from under the decode worker, and scaled "@bucket" variants go
// with their parent because their keys share the prefix by construction.
// The real work. Only ever called from BeginFrame — see g_release_deferred.
// Same contract as ReleaseUINow: FALSE means at least one member of the family
// was mid-preload and the whole request should be tried again next frame.
bool ReleaseUIPrefixNow(const char* prefix) {
    if (!prefix || !*prefix) return true;
    const std::string p(prefix);
    std::vector<std::string> doomed;
    doomed.reserve(8);
    for (const auto& kv : g_ui_cache)
        if (kv.first.compare(0, p.size(), p) == 0) doomed.push_back(kv.first);

    bool any = false, all = true;
    // A member still DECODING has no cache entry yet, so the scan above cannot
    // see it — and a request that saw nothing pending used to report itself
    // done. Leave a duel within the second its two field mats take to load and
    // both landed AFTER the release, ~29 MB pinned behind the menu until the
    // next duel exit. Any pending key in the family keeps the request alive.
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        for (const std::string& k : g_pending_keys)
            if (k.compare(0, p.size(), p) == 0) { all = false; break; }
    }
    for (const std::string& key : doomed) {
        {
            std::lock_guard<std::mutex> lk(g_async_mtx);
            if (IsPendingLocked(key)) { all = false; continue; }
        }
        auto it = g_ui_cache.find(key);
        if (it == g_ui_cache.end()) continue;
        if (it->second.id) { TexDelete(it->second.id); any = true; }
        g_ui_cache.erase(it);
    }
    if (any) ClearNameMemos();
    return all;
}

// ── Close-up arts ────────────────────────────────────────────────────────────
// Async only, by design. Called once per on-field monster per frame, and most
// cards have no close-up at all, so the two things that matter are (a) never
// decoding on the render thread — the outline bake alone is millions of pixel
// tests — and (b) a permanent miss being a single hash probe forever after.
ImTextureID GetCloseup(uint32_t card_id, int* out_w, int* out_h) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (card_id == 0 || !g_ready) return (ImTextureID)0;

    g_cu_used[card_id] = g_tex_now_ms;                   // touched → keep alive
    auto it = g_cu_cache.find(card_id);
    if (it != g_cu_cache.end()) {
        // A resolved entry is final either way: a texture, or id == 0 meaning
        // "this card has no close-up" — which is the normal case, not an error,
        // so there is no retry and no placeholder.
        if (out_w) *out_w = it->second.w;
        if (out_h) *out_h = it->second.h;
        return TexRef(it->second.id);
    }

    // Not looked up yet → queue it and draw nothing this frame.
    std::string key = "cu:" + std::to_string(card_id);
    {
        std::lock_guard<std::mutex> lk(g_async_mtx);
        if (IsPendingLocked(key)) return (ImTextureID)0;   // already in flight
        g_pending_keys.insert(key);
        AsyncJob* job = new AsyncJob;
        job->key        = key;
        job->closeup_id = card_id;
        // job->path stays empty: the worker resolves it, building the Closeup
        // index off-thread on first use.
        g_decode_queue.push_back(job);
        StartWorkersLocked();
    }
    g_async_cv.notify_one();
    return (ImTextureID)0;
}

// ── Arbitrary path → texture (card editor: frames, attribute orbs, art) ───────
// Set only by GetExternalNow, only around its own call, only on the render
// thread. A flag rather than another parameter because every other caller must
// keep the gates, and this is deliberately awkward to reach for.
bool g_ext_now = false;

ImTextureID GetExternal(const char* path, int* out_w, int* out_h, bool force_reload) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!path || !*path) return (ImTextureID)0;

    // Share the UI cache, namespaced so external keys never collide.
    std::string key = std::string("ext:") + path;
    auto it = g_ui_cache.find(key);
    if (it != g_ui_cache.end() && !force_reload) {
        if (it->second.id != 0 || it->second.tries >= 3) {
            g_ext_used[key] = g_tex_frame;   // touched: keep it alive
            if (out_w) *out_w = it->second.w;
            if (out_h) *out_h = it->second.h;
            return TexRef(it->second.id);
        }
    }
    if (force_reload && it != g_ui_cache.end() && it->second.id != 0) {
        // Entry now, texture next frame — force_reload is a user action taken
        // from inside the settings overlay, i.e. mid-Render, after this frame has
        // already drawn the background it is about to replace.
        DeferDeleteTexture(it->second.id);
        g_ui_cache.erase(it);
        for (int i = 0; i < kCrispSteps; ++i)            // and the copies made from the old picture
            if (auto c = g_ui_cache.find(key + "@f" + std::to_string(CrispHeight(i))); c != g_ui_cache.end()) { if (c->second.id) DeferDeleteTexture(c->second.id); g_ui_cache.erase(c); }
        ++g_ui_stamp;
        it = g_ui_cache.end();
    }

    // A worker is already decoding this exact path — wait for it rather than
    // doing the same work inline. GetExternalNow sets g_ext_now to opt out; see
    // the header for why one caller must. Loading it here as well would spend the 14ms
    // the preload exists to avoid AND leave two textures for one cache slot, so
    // this check is what makes PreloadExternalAsync worth anything. Returning 0
    // is the same answer the budget check below has always been able to give,
    // and every caller already handles it.
    if (!force_reload && !g_ext_now) {
        bool pending = false;
        {
            std::lock_guard<std::mutex> lk(g_async_mtx);
            pending = IsPendingLocked(key);
        }
        if (pending) return (ImTextureID)0;
    }

    // Frame assets are big (813x1185); honour the per-frame budget unless the
    // caller forced a reload (a user action that should take effect immediately).
    if (SyncBudgetSpent() && !force_reload && !g_ext_now) return (ImTextureID)0;

    Tex t{0, 0, 0, 0};
    if (it != g_ui_cache.end()) t.tries = it->second.tries;

    if (g_ready) {
        bool file_ok = false;
        t.id = LoadAndUploadSync(path, t.w, t.h, &file_ok);
        if (file_ok) {
            if (t.id != 0) ++g_uploads_this_frame;
        } else {
            t.tries = 3;   // missing/unreadable → stop retrying
        }
    }
    if (t.id == 0) t.tries += 1;

    // Evict by BUDGET and least-recent use — never "keep exactly one".
    //
    // This used to drop every other `ext:` entry on each load, justified by
    // "every caller of this is a background... exactly one is ever drawn". That
    // was true when it was written and false the moment the card editor existed:
    // the editor draws the frame, the attribute orb, the level pips, the type
    // icon and the artwork — five or more external images IN THE SAME FRAME.
    // Each call evicted the others, so they round-robinned, one reload per call,
    // for as long as the editor was open. Aimer's log has
    // assets/cardgen/frames/effect.png loading 257 times, and on screen it reads
    // as the levels and attribute symbols flickering like crazy.
    //
    // The comment that shipped with that rule predicted this exactly — "not
    // benign the day two external images are drawn in one frame, which is one
    // feature away" — so the failure mode was known and the guard was simply
    // never revisited when the feature landed.
    //
    // What replaces it keeps the original intent (a folder of 4K backdrops
    // clicked through in Settings must not stay resident forever) without the
    // assumption: hold external images up to a byte budget and drop the
    // least-recently-drawn first, never anything drawn THIS frame. Anything on
    // screen therefore stays on screen, which is the actual requirement.
    {
        size_t ext_bytes = 0;
        for (auto& kv : g_ui_cache)
            if (kv.first.compare(0, 4, "ext:") == 0 && kv.second.id)
                ext_bytes += (size_t)kv.second.w * kv.second.h * 4;
        ext_bytes += (size_t)t.w * t.h * 4;          // the one about to be added
        while (ext_bytes > kExtBudget) {
            // Oldest first, and never this frame's, so a single frame that draws
            // more than the budget degrades to reloading rather than to evicting
            // something it is still using.
            std::string victim; uint32_t oldest = 0xFFFFFFFFu;
            for (auto& kv : g_ui_cache) {
                if (kv.first == key || kv.first.compare(0, 4, "ext:") != 0) continue;
                auto u = g_ext_used.find(kv.first);
                const uint32_t used = (u == g_ext_used.end()) ? 0 : u->second;
                if (used == g_tex_frame) continue;   // drawn this frame — keep
                if (used < oldest) { oldest = used; victim = kv.first; }
            }
            if (victim.empty()) break;               // nothing evictable left
            auto vit = g_ui_cache.find(victim);
            if (vit == g_ui_cache.end()) break;
            const size_t b = (size_t)vit->second.w * vit->second.h * 4;
            // Deferred, like every other deletion reachable from inside a frame.
            if (vit->second.id) DeferDeleteTexture(vit->second.id);
            g_ui_cache.erase(vit);
            ++g_ui_stamp;
            g_ext_used.erase(victim);
            ext_bytes = (ext_bytes >= b) ? ext_bytes - b : 0;
        }
    }
    g_ext_used[key] = g_tex_frame;
    g_ui_cache[key] = t;

    if (out_w) *out_w = t.w;
    if (out_h) *out_h = t.h;
    return TexRef(t.id);
}

ImTextureID GetFieldArt(uint32_t card_id, int* out_w, int* out_h, ImVec2* uv0, ImVec2* uv1) {
    *uv0 = ImVec2(0.0f, 0.0f); *uv1 = ImVec2(1.0f, 1.0f);
    const std::string path = FindFieldArt(card_id);
    if (!path.empty()) {
        if (!HasExternal(path.c_str())) PreloadExternalAsync(path.c_str());
        return GetExternal(path.c_str(), out_w, out_h);
    }
    int w = 0, h = 0;
    const ImTextureID t = Get(card_id, &w, &h);
    // No picture on disk: Get answers with the blank stand-in card, and a blank
    // card is not artwork.
    if (t && t == MissingCardTex(nullptr, nullptr)) return (ImTextureID)0;
    if (t && w > 0 && h > 0) {
        // A framed card is 813 x 1185. Its square art box, taken in a little so
        // none of the frame's bevel comes with it.
        const float a = (float)w / (float)h, card = 813.0f / 1185.0f;
        if (std::fabs(a - card) < card * 0.06f) {
            const float l = 99.0f / 813.0f, r = 716.0f / 813.0f, tp = 218.0f / 1185.0f, b = 835.0f / 1185.0f;
            const float ix = (r - l) * 0.015f, iy = (b - tp) * 0.015f;
            *uv0 = ImVec2(l + ix, tp + iy); *uv1 = ImVec2(r - ix, b - iy);
        }
    }
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return t;
}

// The hue most of its colour lies in, made bright. Grey pictures give a pale light.
static bool ToneOfFile(const std::string& path, bool framed, float rgb[3]) {
    std::vector<unsigned char> px; int w = 0, h = 0;
    if (path.empty() || !DecodeFileRGBA(path, px, w, h)) return false;
    int x0 = 0, y0 = 0, x1 = w, y1 = h;
    if (framed && std::fabs((float)w / (float)h - 813.0f / 1185.0f) < 0.05f) { x0 = w * 99 / 813; x1 = w * 716 / 813; y0 = h * 218 / 1185; y1 = h * 835 / 1185; }
    const int step = std::max(1, std::min(x1 - x0, y1 - y0) / 96);
    double bin[24][4] = {}, all[3] = {}, n = 0.0;
    for (int y = y0; y < y1; y += step)
        for (int x = x0; x < x1; x += step) {
            const unsigned char* p = &px[((size_t)y * (size_t)w + (size_t)x) * 4];
            const float r = p[0], g = p[1], b = p[2], mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b)), c = mx - mn;
            all[0] += r; all[1] += g; all[2] += b; n += 1.0;
            if (c < 12.0f) continue;
            float hue = mx == r ? (g - b) / c : mx == g ? 2.0f + (b - r) / c : 4.0f + (r - g) / c;
            if (hue < 0.0f) hue += 6.0f;
            const double k = (double)c * c;
            double* q = bin[std::min(23, (int)(hue * 4.0f))];
            q[0] += r * k; q[1] += g * k; q[2] += b * k; q[3] += k;
        }
    if (n <= 0.0) return false;
    int best = 0; double most = -1.0;
    for (int i = 0; i < 24; ++i) { const double k = bin[i][3] + 0.6 * (bin[(i + 1) % 24][3] + bin[(i + 23) % 24][3]); if (k > most) { most = k; best = i; } }
    double s[4] = {};
    for (int d = -1; d <= 1; ++d) for (int c = 0; c < 4; ++c) s[c] += bin[(best + d + 24) % 24][c];
    for (int c = 0; c < 3; ++c) rgb[c] = (float)(s[3] > n * 60.0 ? s[c] / s[3] : all[c] / n);
    const float mx = std::max(1.0f, std::max(rgb[0], std::max(rgb[1], rgb[2])));
    for (int c = 0; c < 3; ++c) rgb[c] *= 255.0f / mx;
    return true;
}
bool FieldTone(uint32_t card_id, float rgb[3]) {
    struct Tone { float rgb[3] = { 0, 0, 0 }; std::atomic<int> state{ 0 }; };      // 0 being worked out, 1 known, 2 none
    static std::unordered_map<uint32_t, std::shared_ptr<Tone>> s_tones;             // render thread only; a worker holds just its own entry
    std::shared_ptr<Tone>& t = s_tones[card_id];
    if (!t) {
        t = std::make_shared<Tone>();
        const std::string own = FindFieldArt(card_id), path = own.empty() ? CardArtPath(card_id) : own;
        const bool framed = own.empty();
        std::thread([t = t, path, framed]() { t->state = ToneOfFile(path, framed, t->rgb) ? 1 : 2; }).detach();
    }
    if (t->state != 1) return false;
    for (int c = 0; c < 3; ++c) rgb[c] = t->rgb[c];
    return true;
}

void TrimExternal() { g_ext_trim = true; }

bool HasExternal(const char* path) {
    if (!path || !*path) return false;
    auto it = g_ui_cache.find(std::string("ext:") + path);
    return it != g_ui_cache.end() && it->second.id != 0;
}

ImTextureID GetExternalCrisp(const char* path, float draw_h, int* out_w, int* out_h) {
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!path || !*path) return (ImTextureID)0;
    return GetUICrisp((std::string("ext:") + path).c_str(), draw_h, out_w, out_h);
}

ImTextureID GetExternalNow(const char* path, int* out_w, int* out_h) {
    g_ext_now = true;
    ImTextureID t = GetExternal(path, out_w, out_h, /*force_reload=*/false);
    g_ext_now = false;
    return t;
}

} // namespace kaidan::textures
