#include "prefs.hpp"
#include "duel_engine.hpp"   // engine::DebugLog — the per-change memory trace

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>

// Windows-only, and only to answer one question: WHICH setting grows the
// process. "Changing things in Settings adds about 0.1MB each time, permanently"
// is a real report that two rounds of reasoning have failed to explain, and the
// per-second [perf] mem line shows the total moving without ever saying which
// control moved it. Every setting in the game funnels through SetStr below, so
// one probe here labels each change with the key, the new value and the private
// bytes immediately after it — the log then names the culprit instead of us
// guessing at it a third time.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace fs = std::filesystem;

namespace kaidan::prefs {
namespace {

const char* kPath = "configs/settings.conf";   // already under configs/

std::map<std::string, std::string> g_kv;
bool g_loaded = false;

// ── Write coalescing ─────────────────────────────────────────────────────────
// Every Set* used to rewrite the whole file, synchronously, on the calling
// thread. That is fine for a click; it is not fine for a SLIDER, which calls
// Set* on EVERY FRAME it is dragged — at 144Hz that is a hundred and forty
// fopen/fwrite/fclose cycles a second, each one a kernel transition and a fresh
// CRT stdio buffer, which is the "settings creep up the memory by a tenth of a
// megabyte" effect: heap the allocator grew to service the churn and has no
// reason to hand back.
//
// So Set* now marks the store dirty and Tick() does the writing, at most once
// per kFlushMs and only when something actually changed. A dragged slider is one
// write every quarter second instead of one per frame, and the crash-safety the
// original design was after is preserved to within 250ms. Flush() forces it out
// on shutdown so a clean exit never loses the last keystroke.
bool g_dirty = false;
std::chrono::steady_clock::time_point g_last_write{};
constexpr int kFlushMs = 250;

void WriteNow();

std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

} // namespace

void Init() {
    g_kv.clear();
    g_loaded = true;
    g_dirty  = false;                       // nothing to write: this IS the file
    g_last_write = std::chrono::steady_clock::now();
    FILE* f = std::fopen(kPath, "rb");
    if (!f) return;                     // first run — defaults apply
    char line[1024];
    while (std::fgets(line, sizeof(line), f)) {
        std::string s(line);
        // Blank lines and #/; comments.
        std::string t = Trim(s);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string k = Trim(t.substr(0, eq));
        std::string v = Trim(t.substr(eq + 1));
        if (!k.empty()) g_kv[k] = v;
    }
    std::fclose(f);
}

namespace {
void WriteNow() {
    FILE* f = std::fopen(kPath, "wb");
    if (!f) { g_dirty = false; return; }   // configs/ missing — don't spin on it
    std::fprintf(f, "# Kaidan TCG user preferences. Written by the game; safe to edit.\n");
    for (const auto& [k, v] : g_kv)
        std::fprintf(f, "%s=%s\n", k.c_str(), v.c_str());
    std::fclose(f);
    g_dirty     = false;
    g_last_write = std::chrono::steady_clock::now();
}
} // namespace

// Called once per frame. Cheap when nothing changed: one bool test.
void Tick() {
    if (!g_dirty) return;
    const auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - g_last_write).count()
        < kFlushMs)
        return;
    WriteNow();
}

// Unconditional write of anything outstanding — shutdown, or before an action
// that might not come back.
void Flush() { if (g_dirty) WriteNow(); }

// Kept for the callers that already say Save(). One implementation, so the
// dirty flag can never be cleared by one path and left set by the other.
void Save() { WriteNow(); }

std::string GetStr(const char* key, const std::string& def) {
    if (!g_loaded) Init();
    auto it = g_kv.find(key);
    return (it == g_kv.end() || it->second.empty()) ? def : it->second;
}

int GetInt(const char* key, int def) {
    if (!g_loaded) Init();
    auto it = g_kv.find(key);
    if (it == g_kv.end()) return def;
    try { return std::stoi(it->second); } catch (...) { return def; }
}

bool GetBool(const char* key, bool def) {
    if (!g_loaded) Init();
    auto it = g_kv.find(key);
    if (it == g_kv.end()) return def;
    const std::string& v = it->second;
    if (v == "1" || v == "true"  || v == "yes" || v == "on")  return true;
    if (v == "0" || v == "false" || v == "no"  || v == "off") return false;
    return def;
}

std::string ConfigPath(const char* name) {
    std::error_code ec;
    fs::create_directories("configs", ec);
    fs::path dst = fs::path("configs") / name;
    // One-time migration from the old root-level location. Only when configs/ has
    // no copy yet, so a fresh file is never clobbered by a stale one.
    if (!fs::exists(dst, ec) && fs::exists(name, ec)) {
        fs::rename(name, dst, ec);
        if (ec) {                                  // e.g. across volumes — copy then
            ec.clear();
            fs::copy_file(name, dst, fs::copy_options::overwrite_existing, ec);
            if (!ec) fs::remove(name, ec);
        }
    }
    return dst.string();
}

namespace {
// Private bytes right now, or 0 where the platform will not say.
size_t PrivateBytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX pmc;
    ZeroMemory(&pmc, sizeof(pmc));
    pmc.cb = sizeof(pmc);
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(),
                                 (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc)))
        return 0;
    return (size_t)pmc.PrivateUsage;
#else
    return 0;
#endif
}
} // namespace

void SetStr(const char* key, const std::string& value) {
    if (!g_loaded) Init();
    auto it = g_kv.find(key);
    // Writing the same value again is what a held slider mostly does once it
    // reaches the end of its travel, and what a UI that calls Set* every frame
    // from its current state does always. Neither should cost a file write.
    if (it != g_kv.end() && it->second == value) return;
    g_kv[key] = value;
    g_dirty = true;      // Tick() writes it; Flush() forces it

    // Memory trace. The delta is measured against the PREVIOUS setting change,
    // not against this call's own start: the cost of a setting is almost never
    // paid inside SetStr — it is paid by whatever the UI does next (rebuilding a
    // texture, resizing the window, re-opening a video), and that lands before
    // the next change is made. So each line answers "what did the last setting
    // cost", and a key that reliably shows +0.1MB is the one to chase.
    {
        static size_t s_last = 0;
        const size_t now = PrivateBytes();
        if (now) {
            const double delta_kb = s_last ? ((double)now - (double)s_last) / 1024.0 : 0.0;
            engine::DebugLog("[settings] %s = %s   (private %.1fMB, %+0.0fKB since last change)\n",
                             key, value.c_str(), (double)now / (1024.0 * 1024.0), delta_kb);
            s_last = now;
        }
    }
}
void SetInt(const char* key, int value)   { SetStr(key, std::to_string(value)); }
void SetBool(const char* key, bool value) { SetStr(key, value ? "1" : "0"); }

} // namespace kaidan::prefs
