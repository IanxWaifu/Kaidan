#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// ui/whats_new.hpp  —  what an update brought.
//
//   * the corner window on the main menu, bottom left (the Ace card has the right): a game update to fetch
//     or restart for, the version just installed, and the cards the last sync
//     brought down, fanned out. Each has More Info; the last two can be closed;
//   * the Recent Updates window it opens: every version's changes, and every
//     card repository update with the cards that are new, changed or have a new cut-in.
//
// Card updates are kept in configs/updates.log, newest last. The cut-ins a player has
// already been told of are in configs/cut-ins.seen.
// ─────────────────────────────────────────────────────────────────────────────
#include "imgui.h"
#include <vector>

namespace kaidan::net::repo_sync { struct SyncStats; }

namespace kaidan::ui::whats_new {

// Once, after prefs::Init(): notices that the game has been updated since it last ran.
void Init();
// Once, after signature_fx::LoadRules() and the cards are loaded: keeps the cut-ins the game or a sync has brought since it last ran.
void InitCutIns();
// A finished card sync, on the main thread. Keeps what it changed.
void OnSync(const std::vector<net::repo_sync::SyncStats>& results);

// The corner. Call inside the menu's background window. True = the player asked to
// restart into the downloaded update and the new game is starting: quit.
bool DrawCorner(ImDrawList* dl, float sw, float sh);
// The Recent Updates window. Call once per menu frame, after the menu's own windows.
void Frame(float sw, float sh);
void OpenRecent(bool cards);
bool IsOpen();

} // namespace kaidan::ui::whats_new
