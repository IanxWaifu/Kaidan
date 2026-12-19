#pragma once
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// prefs.hpp  —  Tiny persisted key=value store for user preferences.
//
// Written to configs/settings.conf next to the executable's content root, in the
// same plain "key=value per line" shape as configs/strings.conf, so it can be
// hand-edited and diffed. There was no general settings persistence before this:
// music/SFX state lived only in memory and reset every launch.
//
// Writes are COALESCED: a Set() marks the store dirty and Tick() persists it
// within 250ms (Flush() forces it immediately, and runs at shutdown). This used
// to write the whole file inside every Set(), which is fine for a click and
// pathological for a slider — one open/write/close per frame while it is
// dragged. A preference still survives a crash to within a quarter second.
// ─────────────────────────────────────────────────────────────────────────────

namespace kaidan::prefs {

// Load configs/settings.conf. Safe (and a no-op) if the file doesn't exist yet —
// every getter then returns its supplied default.
void Init();

// Read a value, or `def` when the key is absent/unparseable.
std::string GetStr(const char* key, const std::string& def = "");
int         GetInt(const char* key, int def = 0);
bool        GetBool(const char* key, bool def = false);

// Write a value. The file is persisted by Tick() within a quarter second rather
// than synchronously here — see Tick below. Setting a key to the value it
// already holds does nothing at all.
void SetStr(const char* key, const std::string& value);
void SetInt(const char* key, int value);
void SetBool(const char* key, bool value);

// Persist pending changes, at most once every 250ms. Call once per frame.
//
// Set* used to write the whole file on the spot, which is invisible for a click
// and pathological for a slider: dragging one calls Set* every frame, so at
// 144Hz the game performed 144 open/write/close cycles a second. Coalescing them
// costs at most 250ms of crash-window and removes the churn entirely.
void Tick();

// Write anything outstanding right now. For shutdown, or before anything that
// might not return.
void Flush();

// Force a write immediately, whether or not anything is pending.
void Save();

// ─────────────────────────────────────────────────────────────────────────────
// Resolve a config file to configs/<name>, creating the folder if needed.
//
// These used to be written to the PROJECT ROOT (settings.cfg, deckedit.cfg,
// handtest.cfg, lan.cfg), which cluttered it. If a legacy root-level copy exists
// and configs/ has none yet, it is MOVED on first call — so a user's saved volume,
// deck-editor state, hand-test options and LAN details survive the change instead
// of silently reverting to defaults.
//
// Cache the result; the migration only needs to happen once per run.
std::string ConfigPath(const char* name);

} // namespace kaidan::prefs
