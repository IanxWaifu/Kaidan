#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// deck_store.hpp  —  Save / load / list decks as EdoPro-compatible .ydk files.
//
// .ydk format (plain text):
//     #created by <author>
//     #main
//     <card id per line>
//     #extra
//     <card id per line>
//     !side
//     <card id per line>
//
// Files live in a "decks/" folder next to the executable.
// ─────────────────────────────────────────────────────────────────────────────

#include <string>
#include <vector>
#include <cstdint>

namespace kaidan {

struct DeckData {
    std::string name;                 // display name (file name without .ydk)
    std::vector<uint32_t> main;
    std::vector<uint32_t> extra;
    std::vector<uint32_t> side;
    // Foil key per copy, parallel to the lists above ("" = no foil). May be
    // shorter than its list (or empty): the missing tail has no foils. Saved
    // as "#foil" comment lines, which other .ydk readers skip.
    std::vector<std::string> main_foil, extra_foil, side_foil;
};

namespace deck_store {

// Folder where decks are stored (created on first save).
const char* Dir();

// Return the display names of every .ydk in the decks folder, sorted.
std::vector<std::string> List();

// Save a deck to decks/<name>.ydk. Returns false on write failure.
bool Save(const DeckData& deck, const std::string& author = "KAIDAN");

// Load decks/<name>.ydk into out. Returns false if missing/unreadable.
bool Load(const std::string& name, DeckData& out);

// Delete decks/<name>.ydk. Returns false if it couldn't be removed.
bool Delete(const std::string& name);

// Remember which deck was last open (persists across game restarts).
// Stored in a small file next to the decks folder.
void SetLastDeck(const std::string& name);
std::string GetLastDeck();   // "" if none remembered

// Changes whenever this module writes anything (Save, Delete, SetLastDeck), so
// a screen that shows something read from the deck files can re-read only
// when it might have changed instead of polling the disk. Main thread.
uint32_t Revision();

} // namespace deck_store
} // namespace kaidan
