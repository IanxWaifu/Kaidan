// ─────────────────────────────────────────────────────────────────────────────
// music.cpp  —  SDL_mixer-backed background music.
//
// Per group: up to 20 tracks scanned from a folder, played either RANDOM
// (no-repeat per cycle) or SEQUENTIAL. Individual tracks can be disabled, and a
// specific track can be started on demand. Volume, music on/off, the randomize
// flag, and each group's disabled-track list all persist in settings.cfg.
// ─────────────────────────────────────────────────────────────────────────────

#include "audio/music.hpp"
#include "audio/sfx.hpp"
#include "duel_engine.hpp"   // engine::DebugLog — startup timing

#include <SDL.h>
#include <SDL_mixer.h>

#include "prefs.hpp"
#include <filesystem>
#include <algorithm>
#include <random>
#include <atomic>
#include <thread>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdlib>

namespace fs = std::filesystem;

namespace kaidan::music {

// ── Internal state ───────────────────────────────────────────────────────────
namespace {

constexpr int kMaxTracks  = 20;   // tracks scanned per folder
constexpr int kMaxMembers = 64;   // songs a single group may hold

// ── The library ──────────────────────────────────────────────────────────────
// One entry per DISTINCT song across all three folders. "Distinct" is by
// filename stem, case-insensitively: menu/Tranquility.mp3 and
// deckedit/Tranquility.mp3 are the same song stored twice, and collapsing them
// here is what lets the user delete one copy without losing a playlist entry.
//
// `seed_mask` remembers which folders the stem was found in — bit 0 menu, bit 1
// deckedit, bit 2 duel. It is used ONCE, on a profile that has no saved
// membership yet, to reproduce the old folder-bound playlists exactly.
struct LibTrack {
    std::string path;         // the file that actually gets loaded
    std::string name;         // display name (filename without extension)
    unsigned    seed_mask = 0;
};

// A group slot: a pointer into the library plus this group's own enable flag.
// The flag is PER GROUP on purpose — the same song may be on in the duel list
// and off in the menu list.
struct Member {
    int  lib     = -1;
    bool enabled = true;
};

struct Playlist {
    std::vector<Member> tracks;
    std::vector<int>    unplayed;   // ENABLED slots not yet played this cycle (random)
    int                 current = -1;  // slot currently playing (or -1)
    int                 seq_next = 0;  // next slot to try (sequential)
};

std::vector<LibTrack> g_lib;

// Test duels share the Duel playlist — there is no separate TestDuel group.
Playlist    g_lists[3];      // index: 0 Menu, 1 DeckEdit, 2 Duel
Group       g_active   = Group::None;
Mix_Music*  g_current  = nullptr;
bool        g_enabled  = true;
bool        g_random   = true;     // randomized playback (default ON)
int         g_volume   = 50;       // 0..100 (default; overridden by saved settings)

// SDL_mixer's full scale is 128, but the raw mix is painfully loud. We curb the
// output hard: at slider 50% the level matches what used to be ~10%. The slider
// still spans 0–100; only the delivered gain is scaled (output = pct% of kMixCeil).
constexpr int kMixCeil = 8;

// Map the 0..100 slider to SDL_mixer's 0..128 scale, curbed to kMixCeil.
//
// Floored at 1 for every non-zero slider position, and that floor is the whole
// point of this function. Rounding alone was not enough: kMixCeil is 8, so the
// arithmetic is (pct * 8 + 50) / 100 in integers, and 6 * 8 + 50 = 98, which
// divides to 0. Slider positions 1 through 6 were therefore not "very quiet" —
// they were Mix_VolumeMusic(0), muted outright, which is exactly the reported
// symptom of nothing playing until 7%. Silence is a thing the player asks for
// by dragging to zero; it should never be something the mapping invents.
//
// This closes the dead zone. It does NOT make the low end fine-grained, and it
// can't: curbing 100 slider steps into a ceiling of 8 leaves nine distinct
// output levels in total (0, then 1 through 8), so 1% and 18% now both play,
// at the identical gain. Fixing THAT means widening kMixCeil, which changes how
// loud every other position on the slider is — including 100% — and that is a
// different change from the one that was asked for, so the ceiling stays put.
// Ducking: g_duck is the current gain (1 = full), eased toward 0.5 while a
// duck is active and back to 1 afterwards. Applied inside MixVol so every
// existing Mix_VolumeMusic(MixVol()) call respects it without knowing.
float  g_duck = 1.0f;
Uint32 g_duck_until = 0;
Uint32 g_duck_last  = 0;
int    g_duck_applied = -1;
int MixVol() {
    if (g_volume <= 0) return 0;
    const int v = (int)((float)((g_volume * kMixCeil + 50) / 100) * g_duck + 0.5f);
    return v > 0 ? v : 1;
}

// Audio init runs on a BACKGROUND THREAD. Mix_OpenAudio blocks for ~8 SECONDS and
// then fails when the machine has no active playback device (no speakers/headset
// selected) — that was 95% of the game's entire startup, and the window sat "not
// responding" the whole time for music that was never going to play. Nothing here
// is needed to draw a frame, so it must not gate the window.
//
// g_ready stays FALSE until the thread finishes, and every public entry point
// already checks it, so the rest of the module simply behaves as "no audio yet".
std::atomic<bool> g_ready{false};
std::atomic<bool> g_init_started{false};
// SetGroup called before audio is up just records the wish; Update() applies it
// once the thread lands, so menu music still starts on its own.
std::atomic<int>  g_pending_group{-1};
// ── Manually chosen track ("pinned") ─────────────────────────────────────────
// Clicking a track in Settings is an explicit request to hear THAT song, so it
// owns the speakers until it ends — changing screens (menu -> deck edit -> duel)
// must not cut it off. While pinned, SetGroup() only REMEMBERS where the game
// wants to go (g_deferred); Update() takes it there the moment the track finishes,
// after which everything is normal again.
bool  g_pinned   = false;
Group g_deferred = Group::None;
std::mt19937 g_rng{ std::random_device{}() };

// Disabled-track names per group, loaded from settings.cfg before scanning and
// applied as each group is built. Kept in sync as the user toggles tracks.
std::vector<std::string> g_disabled_names[3];

// Saved MEMBERSHIP per group, by track name, loaded before scanning. Names (not
// indices) because the library is rebuilt from the filesystem every launch and a
// stored index would point at a different song the moment a file is added.
//
// g_have_membership distinguishes "the user emptied this list" from "this
// profile predates membership". Absent key => seed from the folders exactly like
// the old build did; present-but-empty => honour it as a deliberately empty list.
std::vector<std::string> g_member_names[3];
bool                     g_have_membership[3] = { false, false, false };

// Every song name this profile has ever seen in the library, persisted as
// "songs_seen". Once membership is authoritative the folders stop deciding what
// plays — but dropping a NEW .mp3 into menu/ should still make it play in the
// menu, the way it always has. This ledger is what tells those two cases apart:
// a library entry missing from songs_seen is a file the player just added, so it
// gets seeded into the folders it was found in; an entry that IS in songs_seen
// but absent from a group's list was deliberately removed from that group and
// must stay out. g_have_seen is false for a profile written before this key
// existed, in which case nothing is treated as new.
std::vector<std::string> g_seen_names;
bool                     g_have_seen = false;

// Has settings.cfg been READ yet? Audio initialises on a worker thread, so a
// SaveSettings() triggered from the UI (volume, mute) can land first — and at
// that moment the in-memory lists are empty defaults, not the user's data.
// Rewriting the list keys from empty defaults would silently wipe the saved
// arrangement, which is why the list keys are only rewritten once this is true.
// Until then their existing lines pass through the save untouched.
bool                     g_settings_loaded = false;

// Library lookup helpers. Out-of-range is normal (a saved name whose file was
// deleted), so both return something harmless rather than asserting.
const std::string& LibNameAt(int lib) {
    static const std::string kEmpty;
    if (lib < 0 || lib >= (int)g_lib.size()) return kEmpty;
    return g_lib[(size_t)lib].name;
}
const std::string& LibPathAt(int lib) {
    static const std::string kEmpty;
    if (lib < 0 || lib >= (int)g_lib.size()) return kEmpty;
    return g_lib[(size_t)lib].path;
}
// Name of a group SLOT — the string the UI shows and the persisted lists use.
const std::string& SlotName(const Playlist& pl, int i) {
    static const std::string kEmpty;
    if (i < 0 || i >= (int)pl.tracks.size()) return kEmpty;
    return LibNameAt(pl.tracks[(size_t)i].lib);
}

std::string LowerOf(const std::string& s) {
    std::string o = s;
    std::transform(o.begin(), o.end(), o.begin(),
                   [](unsigned char c){ return (char)std::tolower(c); });
    return o;
}

// ── Persisted settings ───────────────────────────────────────────────────────
// configs/settings.cfg. Resolved once (prefs::ConfigPath migrates a legacy
// root-level settings.cfg into configs/ on first call, so saved volume/track
// choices survive the move). NOTE music and sfx deliberately SHARE this file.
const char* SettingsFile() {
    static const std::string p = prefs::ConfigPath("settings.cfg");
    return p.c_str();
}

// Keys this module owns (rewritten on every save). Any OTHER line in the file
// (e.g. sfx=, sfxvolume=) is preserved untouched.
// The per-track LIST keys — the ones that are only safe to rewrite once the file
// has actually been read (see g_settings_loaded).
// "disabled_testduel" is still listed so an OLD settings.cfg written before the
// Test Duel group was folded into Duel gets its stale line dropped on the next
// save, rather than lingering forever.
bool IsListKey(const std::string& k) {
    return k == "disabled_menu" || k == "disabled_deckedit" ||
           k == "disabled_testduel" || k == "disabled_duel" ||
           k == "tracks_menu" || k == "tracks_deckedit" || k == "tracks_duel" ||
           k == "songs_seen";
}

// Keys this module rewrites on THIS save. Anything else in the file (sfx=,
// sfxvolume=, the UI's own keys) is preserved verbatim.
bool IsOwnedKey(const std::string& k) {
    if (k == "volume" || k == "music" || k == "randomized") return true;
    return g_settings_loaded && IsListKey(k);
}

const char* DisabledKey(int idx) {
    switch (idx) { case 0: return "disabled_menu";
                   case 1: return "disabled_deckedit";
                   case 2: return "disabled_duel"; default: return "disabled_menu"; }
}

const char* MembersKey(int idx) {
    switch (idx) { case 0: return "tracks_menu";
                   case 1: return "tracks_deckedit";
                   case 2: return "tracks_duel"; default: return "tracks_menu"; }
}

// Build the "a|b|c" disabled list for a group from its current track states
// (authoritative once scanned), falling back to the loaded names otherwise.
std::string BuildDisabledList(int idx) {
    std::string out;
    if (!g_lists[idx].tracks.empty()) {
        for (int i = 0; i < (int)g_lists[idx].tracks.size(); ++i)
            if (!g_lists[idx].tracks[(size_t)i].enabled) {
                if (!out.empty()) out += "|";
                out += SlotName(g_lists[idx], i);
            }
    } else {
        for (auto& n : g_disabled_names[idx]) { if (!out.empty()) out += "|"; out += n; }
    }
    return out;
}

// Build the "a|b|c" MEMBERSHIP list for a group. Same fallback shape as the
// disabled list: before the scan lands, echo back what was loaded, so a save
// triggered by an early volume change can't wipe the user's arrangement.
std::string BuildMembersList(int idx) {
    std::string out;
    if (!g_lib.empty()) {
        for (int i = 0; i < (int)g_lists[idx].tracks.size(); ++i) {
            const std::string& n = SlotName(g_lists[idx], i);
            if (n.empty()) continue;
            if (!out.empty()) out += "|";
            out += n;
        }
    } else {
        for (auto& n : g_member_names[idx]) { if (!out.empty()) out += "|"; out += n; }
    }
    return out;
}

// Build the "a|b|c" SEEN ledger — every library entry, whether or not any group
// currently uses it. Same "echo what was loaded" fallback as the other lists so
// an early save can't erase it.
std::string BuildSeenList() {
    std::string out;
    if (!g_lib.empty()) {
        for (auto& t : g_lib) { if (!out.empty()) out += "|"; out += t.name; }
    } else {
        for (auto& n : g_seen_names) { if (!out.empty()) out += "|"; out += n; }
    }
    return out;
}

void SaveSettings() {
    // Preserve all non-music lines, then re-append our keys.
    std::vector<std::string> keep;
    {
        std::ifstream f(SettingsFile());
        std::string line;
        while (std::getline(f, line)) {
            // strip a trailing CR (files may be CRLF)
            if (!line.empty() && line.back() == '\r') line.pop_back();
            auto eq = line.find('=');
            std::string k = (eq == std::string::npos) ? line : line.substr(0, eq);
            if (IsOwnedKey(k)) continue;
            keep.push_back(line);
        }
    }
    std::ofstream f(SettingsFile(), std::ios::out | std::ios::trunc);
    if (!f.is_open()) return;
    for (auto& l : keep) f << l << "\n";
    f << "volume="     << g_volume << "\n";
    f << "music="      << (g_enabled ? 1 : 0) << "\n";
    f << "randomized=" << (g_random ? 1 : 0) << "\n";
    // Bounds: the group arrays are sized to GroupCount(). This used to be a bare
    // `i < 4` and collapsing the Test Duel group to 3 would have walked one past
    // the end of both g_lists and g_disabled_names on every save.
    // The list keys are skipped entirely before LoadSettings() has run — their
    // old lines were kept above by IsOwnedKey() and have already been written
    // back out, so the user's arrangement survives an early save intact.
    if (g_settings_loaded) {
        for (int i = 0; i < GroupCount(); ++i)
            f << DisabledKey(i) << "=" << BuildDisabledList(i) << "\n";
        // Membership. Written on every save once the module is running, so the
        // first save promotes a folder-seeded profile into an explicit one —
        // from then on the arrangement is the user's, not the filesystem's.
        for (int i = 0; i < GroupCount(); ++i)
            f << MembersKey(i) << "=" << BuildMembersList(i) << "\n";
        f << "songs_seen=" << BuildSeenList() << "\n";
    }
}

void SplitDisabled(const std::string& v, std::vector<std::string>& out) {
    out.clear();
    std::stringstream ss(v);
    std::string item;
    while (std::getline(ss, item, '|'))
        if (!item.empty()) out.push_back(item);
}

void LoadSettings() {
    std::ifstream f(SettingsFile());
    // No file yet → keep defaults (vol 20, on, random). Still counts as loaded:
    // there is nothing on disk to preserve, so saving is safe from here on.
    if (!f.is_open()) { g_settings_loaded = true; return; }
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "volume") {
            int val = std::atoi(v.c_str());
            if (val < 0) val = 0; if (val > 100) val = 100;
            g_volume = val;
        } else if (k == "music") {
            g_enabled = (std::atoi(v.c_str()) != 0);
        } else if (k == "randomized") {
            g_random = (std::atoi(v.c_str()) != 0);
        } else if (k == "disabled_menu") {
            SplitDisabled(v, g_disabled_names[0]);
        } else if (k == "disabled_deckedit") {
            SplitDisabled(v, g_disabled_names[1]);
        } else if (k == "disabled_duel") {
            SplitDisabled(v, g_disabled_names[2]);
        } else if (k == "tracks_menu") {
            SplitDisabled(v, g_member_names[0]);   g_have_membership[0] = true;
        } else if (k == "tracks_deckedit") {
            SplitDisabled(v, g_member_names[1]);   g_have_membership[1] = true;
        } else if (k == "tracks_duel") {
            SplitDisabled(v, g_member_names[2]);   g_have_membership[2] = true;
        } else if (k == "songs_seen") {
            SplitDisabled(v, g_seen_names);        g_have_seen = true;
        }
    }
    g_settings_loaded = true;   // publish last: everything above is now in memory
}

int GroupIndex(Group g) {
    switch (g) {
        case Group::Menu:     return 0;
        case Group::DeckEdit: return 1;
        // TestDuel folds onto Duel: a test duel plays the real duel playlist.
        case Group::TestDuel:
        case Group::Duel:     return 2;
        default:              return -1;
    }
}

// Folder by GROUP INDEX (0/1/2) rather than by Group — the library scan walks
// the folders positionally and has no Group value to hand.
const char* GroupFolderAt(int idx) {
    switch (idx) { case 0: return "assets/audio/music/menu";
                   case 1: return "assets/audio/music/deckedit";
                   case 2: return "assets/audio/music/duel";
                   default: return nullptr; }
}

// (The old by-Group GroupFolder() is gone: nothing maps a Group to a folder any
// more. Folders supply FILES to the library; they no longer define playlists.)

bool HasAudioExt(const fs::path& p) {
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(),
                   [](unsigned char c){ return (char)std::tolower(c); });
    // The formats SDL_mixer can stream in this build (it has no FLAC or Opus
    // decoder, so those are not offered).
    return e == ".mp3" || e == ".ogg" || e == ".wav" || e == ".wv";
}

// Scan all three folders into ONE deduplicated library.
//
// Folders are walked in group order (menu, deckedit, duel) and a stem that has
// already been seen only sets another bit in seed_mask — its second copy on disk
// is ignored, which is the whole point: two identical files become one song. The
// FIRST folder to contain a stem supplies the path that will be loaded, so the
// menu/ copy wins for anything menu/ and deckedit/ share. That is arbitrary but
// stable, and both copies are the same audio anyway.
//
// The per-folder kMaxTracks cap is preserved from the folder-bound version so a
// pathologically full folder still can't blow the list up; the library as a
// whole may therefore hold up to three times that many distinct songs.
void ScanLibrary() {
    g_lib.clear();
    std::unordered_map<std::string,int> by_stem;   // lowercased stem -> library index

    for (int idx = 0; idx < 3; ++idx) {
        const char* folder = GroupFolderAt(idx);
        if (!folder) continue;
        std::error_code ec;
        if (!fs::exists(folder, ec)) continue;

        std::vector<std::pair<std::string,std::string>> found;   // (path, stem)
        for (auto& entry : fs::directory_iterator(folder, ec)) {
            if (ec) break;
            if (!entry.is_regular_file()) continue;
            if (!HasAudioExt(entry.path())) continue;
            found.emplace_back(entry.path().string(), entry.path().stem().string());
        }
        std::sort(found.begin(), found.end(),
                  [](auto& a, auto& b){ return a.first < b.first; });
        if ((int)found.size() > kMaxTracks) found.resize(kMaxTracks);

        for (auto& fr : found) {
            std::string key = LowerOf(fr.second);
            auto it = by_stem.find(key);
            if (it != by_stem.end()) {
                g_lib[(size_t)it->second].seed_mask |= (1u << idx);   // duplicate file
                continue;
            }
            LibTrack lt;
            lt.path      = fr.first;
            lt.name      = fr.second;
            lt.seed_mask = (1u << idx);
            by_stem.emplace(key, (int)g_lib.size());
            g_lib.push_back(std::move(lt));
        }
    }

    // Alphabetical, so the arranger's source list reads like a song list rather
    // than like three concatenated directory listings.
    std::sort(g_lib.begin(), g_lib.end(),
              [](const LibTrack& a, const LibTrack& b) {
                  return LowerOf(a.name) < LowerOf(b.name);
              });
}

// Fill in a group's membership from the saved list, or seed it from the folders
// when this profile has never saved one.
void BuildGroup(int idx) {
    if (idx < 0 || idx >= 3) return;
    Playlist& pl = g_lists[idx];
    pl.tracks.clear();
    pl.unplayed.clear();
    pl.current  = -1;
    pl.seq_next = 0;

    auto disabled_for = [&](const std::string& name) {
        return std::find(g_disabled_names[idx].begin(),
                         g_disabled_names[idx].end(), name)
               != g_disabled_names[idx].end();
    };
    auto push = [&](int lib) {
        if (lib < 0 || lib >= (int)g_lib.size()) return;
        if ((int)pl.tracks.size() >= kMaxMembers) return;
        for (auto& m : pl.tracks) if (m.lib == lib) return;   // never twice in one group
        Member m;
        m.lib     = lib;
        m.enabled = !disabled_for(g_lib[(size_t)lib].name);
        pl.tracks.push_back(m);
    };

    if (g_have_membership[idx]) {
        // Saved arrangement wins. Names whose file has since disappeared are
        // dropped silently — the next save rewrites the list without them.
        for (auto& n : g_member_names[idx]) {
            std::string key = LowerOf(n);
            for (int i = 0; i < (int)g_lib.size(); ++i)
                if (LowerOf(g_lib[(size_t)i].name) == key) { push(i); break; }
        }
        // ...then adopt anything BRAND NEW. A library entry the seen-ledger has
        // never heard of is a file the player just dropped into a folder, so it
        // joins that folder's group exactly as it would have under the old
        // build. Songs already in the ledger are skipped: their absence here is
        // a removal the player made on purpose.
        if (g_have_seen) {
            for (int i = 0; i < (int)g_lib.size(); ++i) {
                if (!(g_lib[(size_t)i].seed_mask & (1u << idx))) continue;
                std::string key = LowerOf(g_lib[(size_t)i].name);
                bool known = false;
                for (auto& n : g_seen_names)
                    if (LowerOf(n) == key) { known = true; break; }
                if (!known) push(i);
            }
        }
    } else {
        // First run on this profile: whatever was in THIS group's folder, which
        // is byte-for-byte the playlist the folder-bound build produced.
        for (int i = 0; i < (int)g_lib.size(); ++i)
            if (g_lib[(size_t)i].seed_mask & (1u << idx)) push(i);
    }
}

// Refill the random-cycle pool with every currently-ENABLED track index.
void RefillCycle(Playlist& pl) {
    pl.unplayed.clear();
    for (int i = 0; i < (int)pl.tracks.size(); ++i)
        if (pl.tracks[i].enabled) pl.unplayed.push_back(i);
}

void StopCurrent() {
    Mix_HaltMusic();
    if (g_current) { Mix_FreeMusic(g_current); g_current = nullptr; }
}

// Load and start a specific track index in a playlist (no enable check; callers
// pick valid indices). Updates the cycle / sequential bookkeeping.
void StartIndex(Playlist& pl, int track) {
    if (track < 0 || track >= (int)pl.tracks.size()) return;
    const std::string& path = LibPathAt(pl.tracks[(size_t)track].lib);
    if (path.empty()) return;          // dangling slot (file vanished mid-session)
    StopCurrent();
    g_current = Mix_LoadMUS(path.c_str());
    if (!g_current) { pl.current = -1; return; }   // file failed to load; stay silent
    Mix_VolumeMusic(MixVol());
    Mix_PlayMusic(g_current, 1);   // play once; Update() triggers the next
    pl.current  = track;
    pl.seq_next = track + 1;
    // Don't replay this one until the cycle refills.
    auto it = std::find(pl.unplayed.begin(), pl.unplayed.end(), track);
    if (it != pl.unplayed.end()) pl.unplayed.erase(it);
}

// Pick the next track to play in the active group, honouring random/sequential
// and skipping disabled tracks. No-op if nothing is enabled.
void PlayNext() {
    if (!g_ready || !g_enabled) return;
    int idx = GroupIndex(g_active);
    if (idx < 0) return;
    Playlist& pl = g_lists[idx];
    if (pl.tracks.empty()) return;

    // Count enabled tracks.
    int enabled = 0, first_enabled = -1;
    for (int i = 0; i < (int)pl.tracks.size(); ++i)
        if (pl.tracks[i].enabled) { ++enabled; if (first_enabled < 0) first_enabled = i; }
    if (enabled == 0) { StopCurrent(); pl.current = -1; return; }

    if (g_random) {
        // Drop any stale (now-disabled) entries; refill when exhausted.
        pl.unplayed.erase(std::remove_if(pl.unplayed.begin(), pl.unplayed.end(),
            [&](int i){ return i < 0 || i >= (int)pl.tracks.size() || !pl.tracks[i].enabled; }),
            pl.unplayed.end());
        if (pl.unplayed.empty()) RefillCycle(pl);
        if (pl.unplayed.empty()) return;
        std::uniform_int_distribution<int> dist(0, (int)pl.unplayed.size() - 1);
        int slot  = dist(g_rng);
        int track = pl.unplayed[slot];
        pl.unplayed.erase(pl.unplayed.begin() + slot);
        StartIndex(pl, track);
    } else {
        // Sequential: from seq_next, find the next enabled track (wrapping).
        int n = (int)pl.tracks.size();
        int start = pl.seq_next % n; if (start < 0) start += n;
        for (int step = 0; step < n; ++step) {
            int i = (start + step) % n;
            if (pl.tracks[i].enabled) { StartIndex(pl, i); return; }
        }
        StartIndex(pl, first_enabled);   // fallback (shouldn't reach)
    }
}

} // anonymous namespace

// ── Public API ───────────────────────────────────────────────────────────────
// The real work, run on a worker thread (see g_ready above).
void InitWorker() {
    uint32_t t_m = SDL_GetTicks();
    auto mlap = [&](const char* what) {
        uint32_t now = SDL_GetTicks();
        engine::DebugLog("[perf]   music(bg): %-18s %5u ms\n", what, now - t_m);
        t_m = now;
    };

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        engine::DebugLog("[music] SDL audio subsystem failed: %s\n", SDL_GetError());
        return;
    }
    mlap("SDL_InitSubSystem");

    int flags = MIX_INIT_MP3 | MIX_INIT_OGG | MIX_INIT_WAVPACK;
    int got = Mix_Init(flags); // partial success is fine
    mlap("Mix_Init (codecs)");

    if (!(got & MIX_INIT_MP3))
        engine::DebugLog("[music] MP3 support unavailable - .mp3 tracks will NOT play.\n");
    if (!(got & MIX_INIT_OGG))
        engine::DebugLog("[music] OGG support unavailable - .ogg tracks will not play.\n");
    if (!(got & MIX_INIT_WAVPACK))
        engine::DebugLog("[music] WavPack support unavailable - .wv files will not play.\n");

    // THE 8-SECOND CALL. With no active playback device this blocks on a timeout
    // and then fails. On this thread that costs nothing but silence.
    if (Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 2048) != 0) {
        engine::DebugLog("[music] Mix_OpenAudio failed (no playback device?): %s\n",
                         Mix_GetError());
        return;                      // g_ready stays false → the game runs silently
    }
    mlap("Mix_OpenAudio (device)");

    // Restore saved settings (defaults: 20%, on, randomized) BEFORE scanning so
    // the disabled-track lists apply as each group is read.
    LoadSettings();
    Mix_VolumeMusic(MixVol());

    ScanLibrary();
    for (int i = 0; i < 3; ++i) BuildGroup(i);

    // Write the membership lists back out right away, even if the player never
    // opens the arranger. Until tracks_* exists in settings.cfg the groups are
    // still being SEEDED from the folders, which means deleting a duplicate file
    // would silently shrink a playlist. Persisting here makes the seeding a
    // one-time event: from the very first launch the arrangement is a saved
    // choice and the folders are only a file store.
    SaveSettings();
    mlap("LoadSettings + scans");

    // SFX load their files through SDL_mixer, so they can only be loaded once
    // Mix_OpenAudio above has SUCCEEDED. This used to be called from App::Init right
    // after music::Init() — which was fine while that was synchronous, but this
    // function now runs on a worker thread, so App::Init raced ahead and sfx::Init()
    // ran with NO DEVICE OPEN: every Mix_LoadWAV returned null and the game lost
    // every sound effect. Load them here, where the mixer is guaranteed up.
    sfx::Init();

    g_ready.store(true);             // publish LAST — everything above is now valid
    engine::DebugLog("[music] ready. library=%d distinct | menu=%d deckedit=%d duel=%d (random=%d)\n",
                     (int)g_lib.size(),
                     (int)g_lists[0].tracks.size(), (int)g_lists[1].tracks.size(),
                     (int)g_lists[2].tracks.size(), g_random ? 1 : 0);
}

// The init worker, KEPT rather than detached. Mix_OpenAudio is the eight-second
// call on a machine with no playback device, and a detached thread still inside
// it when the player quits carried on into LoadSettings, ScanLibrary, SaveSettings
// and sfx::Init AFTER App::Run had already run SDL_Quit and returned from main —
// writing g_chunks[] and g_lists[] whose destructors may have run, against a
// mixer that no longer exists. Hang or crash on exit, and only on the machines
// least able to report it. The identical hazard was recognised one line above in
// app.cpp for the ping socket thread ("a detached socket thread outliving main is
// how a clean exit turns into a hang or a crash") and fixed there; this one was
// missed. Round 223.
static std::thread g_init_thread;

bool Init() {
    // Non-blocking: hand the whole thing to a worker and return immediately, so
    // the window opens in ~350 ms whether or not this machine has audio.
    if (g_init_started.exchange(true)) return true;
    g_init_thread = std::thread(InitWorker);
    return true;
}

void WaitForInit() {
    if (g_init_thread.joinable()) g_init_thread.join();
}

void Shutdown() {
    // JOIN FIRST, and outside the g_ready guard. g_ready is stored at the very
    // END of InitWorker, so the old `if (!g_ready) return;` was precisely the
    // wrong test: it returned early in the one case that matters — the worker
    // still running — and left it to outlive SDL_Quit.
    if (g_init_thread.joinable()) g_init_thread.join();
    if (!g_ready) return;
    StopCurrent();
    Mix_CloseAudio();
    Mix_Quit();
    g_ready = false;
}

void SetGroup(Group g) {
    // Audio comes up on a worker thread, so this can land BEFORE it is ready
    // (App::Init calls it immediately). Record the wish either way; Update()
    // applies it once the thread lands, so menu music still starts by itself.
    g_pending_group.store((int)g);
    if (!g_ready) return;
    if (g == g_active) return;   // same group → keep current song playing
    // A hand-picked track outranks a screen change: note where we're wanted and
    // go there when it ends (see g_pinned).
    if (g_pinned) { g_deferred = g; return; }
    g_active = g;

    int idx = GroupIndex(g);
    if (idx >= 0) { RefillCycle(g_lists[idx]); g_lists[idx].current = -1; }

    StopCurrent();
    if (g_enabled) PlayNext();
}

void Duck(float seconds) {
    if (seconds <= 0.0f) return;
    const Uint32 until = SDL_GetTicks() + (Uint32)(seconds * 1000.0f);
    if (until > g_duck_until) g_duck_until = until;
}

void Update() {
    if (!g_ready) return;
    {
        // Ease the duck gain: down quickly (so the stinger's attack is clear),
        // back up slowly (so the return is not noticed).
        const Uint32 now = SDL_GetTicks();
        float ddt = g_duck_last ? (float)(now - g_duck_last) / 1000.0f : 0.0f;
        if (ddt > 0.1f) ddt = 0.1f;
        g_duck_last = now;
        const float want = (now < g_duck_until) ? 0.5f : 1.0f;
        const float rate = (want < g_duck) ? 9.0f : 1.6f;
        g_duck += (want - g_duck) * (ddt * rate > 1.0f ? 1.0f : ddt * rate);
        const int mv = MixVol();
        if (mv != g_duck_applied && g_enabled) { g_duck_applied = mv; Mix_VolumeMusic(mv); }
    }
    // Audio just finished coming up: honour the group the game asked for while
    // it was still initialising.
    int want = g_pending_group.exchange(-1);
    if (want >= 0 && g_pinned && (Group)want != g_active) {
        g_deferred = (Group)want;   // pinned: honour it once the track ends
        want = -1;
    }
    if (want >= 0 && (Group)want != g_active) {
        Group g = (Group)want;
        g_active = g;
        int gi = GroupIndex(g);
        if (gi >= 0) { RefillCycle(g_lists[gi]); g_lists[gi].current = -1; }
        StopCurrent();
        if (g_enabled) PlayNext();
    }
    if (!g_enabled) return;
    if (g_active != Group::None && !Mix_PlayingMusic() && !Mix_PausedMusic()) {
        if (g_pinned) {
            // The hand-picked track just finished — hand control back to the game
            // and jump to whatever screen it moved to while we were holding.
            g_pinned = false;
            Group go = g_deferred; g_deferred = Group::None;
            if (go != Group::None && go != g_active) {
                g_active = go;
                int gi = GroupIndex(go);
                if (gi >= 0) RefillCycle(g_lists[gi]);
            }
        }
        int idx = GroupIndex(g_active);
        if (idx >= 0) g_lists[idx].current = -1;
        PlayNext();
    }
}

void SetEnabled(bool on) {
    if (on == g_enabled) return;
    g_enabled = on;
    SaveSettings();
    if (!g_ready) return;

    if (!on) {
        StopCurrent();
        // Muting cancels the hand-picked track outright — it isn't "still playing"
        // in any sense, so it must not keep holding the group hostage.
        g_pinned = false; g_deferred = Group::None;
        int idx = GroupIndex(g_active);
        if (idx >= 0) g_lists[idx].current = -1;
    } else {
        int idx = GroupIndex(g_active);
        if (idx >= 0) RefillCycle(g_lists[idx]);
        PlayNext();
    }
}

bool IsEnabled() { return g_enabled; }

void SetVolume(int pct) {
    g_volume = std::clamp(pct, 0, 100);
    if (g_ready) Mix_VolumeMusic(MixVol());
    SaveSettings();
}

int GetVolume() { return g_volume; }

// ── Soundtrack arrangement ───────────────────────────────────────────────────
int GroupCount() { return 3; }   // Menu, Deck Edit, Dueling

const char* GroupLabel(int gi) {
    switch (gi) { case 0: return "Main Screens";
                  case 1: return "Deck Edit";
                  case 2: return "Dueling"; default: return ""; }
}

Group GroupAt(int gi) {
    switch (gi) { case 0: return Group::Menu;
                  case 1: return Group::DeckEdit;
                  case 2: return Group::Duel;
                  case 3: return Group::Duel; default: return Group::None; }
}

int TrackCount(Group g) {
    int idx = GroupIndex(g);
    return (idx < 0) ? 0 : (int)g_lists[idx].tracks.size();
}

const char* TrackName(Group g, int i) {
    int idx = GroupIndex(g);
    if (idx < 0 || i < 0 || i >= (int)g_lists[idx].tracks.size()) return "";
    return SlotName(g_lists[idx], i).c_str();
}

bool IsTrackEnabled(Group g, int i) {
    int idx = GroupIndex(g);
    if (idx < 0 || i < 0 || i >= (int)g_lists[idx].tracks.size()) return false;
    return g_lists[idx].tracks[i].enabled;
}

void SetTrackEnabled(Group g, int i, bool on) {
    int idx = GroupIndex(g);
    if (idx < 0 || i < 0 || i >= (int)g_lists[idx].tracks.size()) return;
    Playlist& pl = g_lists[idx];
    if (pl.tracks[i].enabled == on) return;
    pl.tracks[i].enabled = on;

    // Keep the persisted disabled-name list in sync with the live states.
    g_disabled_names[idx].clear();
    for (int k = 0; k < (int)pl.tracks.size(); ++k)
        if (!pl.tracks[(size_t)k].enabled)
            g_disabled_names[idx].push_back(SlotName(pl, k));
    SaveSettings();

    if (!on && pl.current == i && g == g_active && g_enabled) {
        // The track that's playing was just disabled → move on immediately.
        PlayNext();
    }
}

bool IsRandomized() { return g_random; }

void SetRandomized(bool on) {
    if (on == g_random) { return; }
    g_random = on;
    SaveSettings();
    // When switching to sequential, continue from after the current track.
    int idx = GroupIndex(g_active);
    if (idx >= 0) {
        if (g_random) RefillCycle(g_lists[idx]);
        else if (g_lists[idx].current >= 0) g_lists[idx].seq_next = g_lists[idx].current + 1;
    }
}

void PlayTrack(Group g, int i) {
    if (!g_ready) return;
    int idx = GroupIndex(g);
    if (idx < 0 || i < 0 || i >= (int)g_lists[idx].tracks.size()) return;
    if (!g_enabled) { g_enabled = true; SaveSettings(); }   // un-mute so the click is audible

    // Make this group active (without the no-op early-out in SetGroup).
    if (g != g_active) {
        g_active = g;
        RefillCycle(g_lists[idx]);
    }
    StartIndex(g_lists[idx], i);
    // You asked for this song: hold it across screen changes until it ends.
    g_pinned   = true;
    g_deferred = Group::None;
}

// ── Library + membership ─────────────────────────────────────────────────────
int LibraryCount() { return (int)g_lib.size(); }

const char* LibraryName(int lib) {
    if (lib < 0 || lib >= (int)g_lib.size()) return "";
    return g_lib[(size_t)lib].name.c_str();
}

int TrackLibraryIndex(Group g, int i) {
    int idx = GroupIndex(g);
    if (idx < 0 || i < 0 || i >= (int)g_lists[idx].tracks.size()) return -1;
    return g_lists[idx].tracks[(size_t)i].lib;
}

bool GroupHasTrack(Group g, int lib) {
    int idx = GroupIndex(g);
    if (idx < 0 || lib < 0) return false;
    for (auto& m : g_lists[idx].tracks) if (m.lib == lib) return true;
    return false;
}

void AddTrackToGroup(Group g, int lib) {
    int idx = GroupIndex(g);
    if (idx < 0 || lib < 0 || lib >= (int)g_lib.size()) return;
    Playlist& pl = g_lists[idx];
    if ((int)pl.tracks.size() >= kMaxMembers) return;
    for (auto& m : pl.tracks) if (m.lib == lib) return;   // already here: a no-op copy

    Member m;
    m.lib = lib;
    // A song dropped into a group arrives ENABLED even if it is disabled in some
    // other group — the enable flag belongs to the slot, not to the song. But if
    // this group's saved disabled list still names it (it was removed and is now
    // being put back), honour that.
    m.enabled = std::find(g_disabled_names[idx].begin(), g_disabled_names[idx].end(),
                          g_lib[(size_t)lib].name) == g_disabled_names[idx].end();
    pl.tracks.push_back(m);

    // A group that was empty (and therefore silent) now has something to play.
    if (g_random) RefillCycle(pl);
    SaveSettings();
    if (g_ready && g_enabled && g == g_active && pl.current < 0 &&
        !Mix_PlayingMusic() && !g_pinned)
        PlayNext();
}

// Shift every stored slot index that sits above `removed` down by one, so
// current / seq_next / the random cycle keep pointing at the same songs.
namespace { void ReindexAfterRemoval(Playlist& pl, int removed) {
    if (pl.current > removed) --pl.current;
    else if (pl.current == removed) pl.current = -1;
    if (pl.seq_next > removed) --pl.seq_next;
    pl.unplayed.erase(std::remove(pl.unplayed.begin(), pl.unplayed.end(), removed),
                      pl.unplayed.end());
    for (auto& u : pl.unplayed) if (u > removed) --u;
} }

void RemoveTrackFromGroup(Group g, int i) {
    int idx = GroupIndex(g);
    if (idx < 0 || i < 0 || i >= (int)g_lists[idx].tracks.size()) return;
    Playlist& pl = g_lists[idx];

    bool was_playing = (pl.current == i && g == g_active);
    pl.tracks.erase(pl.tracks.begin() + i);
    ReindexAfterRemoval(pl, i);

    // The name may still be in the disabled list; drop it so re-adding the song
    // later doesn't arrive silently pre-muted from a decision made long ago.
    g_disabled_names[idx].clear();
    for (int k = 0; k < (int)pl.tracks.size(); ++k)
        if (!pl.tracks[(size_t)k].enabled)
            g_disabled_names[idx].push_back(SlotName(pl, k));
    SaveSettings();

    // Pulling the song out from under the speakers has to move playback along,
    // exactly like disabling the playing track does.
    if (was_playing && g_ready && g_enabled) {
        g_pinned = false; g_deferred = Group::None;
        PlayNext();
    }
}

void MoveTrackInGroup(Group g, int from, int to) {
    int idx = GroupIndex(g);
    if (idx < 0) return;
    Playlist& pl = g_lists[idx];
    int n = (int)pl.tracks.size();
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;

    Member m = pl.tracks[(size_t)from];
    pl.tracks.erase(pl.tracks.begin() + from);
    pl.tracks.insert(pl.tracks.begin() + to, m);

    // Reordering must not restart or lose the song that's playing: translate the
    // stored slot indices through the same move.
    auto shift = [&](int v) {
        if (v < 0) return v;
        if (v == from) return to;
        if (from < to) return (v > from && v <= to) ? v - 1 : v;
        return (v >= to && v < from) ? v + 1 : v;
    };
    pl.current = shift(pl.current);
    for (auto& u : pl.unplayed) u = shift(u);
    pl.seq_next = (pl.current >= 0) ? pl.current + 1 : shift(pl.seq_next);

    SaveSettings();
}

int CurrentTrack(Group g) {
    if (g != g_active) return -1;   // only the active group has a playing track
    int idx = GroupIndex(g);
    if (idx < 0) return -1;
    return g_lists[idx].current;
}

} // namespace kaidan::music
