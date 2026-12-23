#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// card_db.hpp  —  Loads EdoPro-format .cdb files and provides card search.
//
// On Load(), every .cdb in the Expansions/ folder is opened with SQLite and its
// cards merged into one in-memory list. SearchFilter describes the deck-editor
// query; Search() returns matching cards.
// ─────────────────────────────────────────────────────────────────────────────

#include "card.hpp"
#include <string>
#include <vector>
#include <cstdint>

namespace kaidan {

struct SearchFilter {
    std::string name;          // substring match on card name (case-insensitive)
    int   category   = 0;      // 0 All, 1 Monster, 2 Spell, 3 Trap
    int   race       = 0;      // 0 All, else index into race list (monsters only)
    int   subtype    = 0;      // index into the category's subtype list (0 = All)
    int   attribute  = 0;      // 0 All, else index into attribute list
    int   atk_min    = -1;     // -1 = unset
    int   atk_max    = -1;
    int   def_min    = -1;
    int   def_max    = -1;
    int   level      = -1;     // -1 = any
    int   link       = -1;     // -1 = any (Link rating)
    int   source     = -1;     // card source: -1 all; 0 = Your Cards (Expansions); 1.. = repo folder
    int   cdb        = 0;      // specific .cdb file: 0 = All Files; 1.. = index into Cdbs().
                               // When >= 1 this takes precedence over `source`.
    bool  regex      = false;  // `name` is a regular expression (ECMAScript, case-
                               // insensitive) matched against name and card text.
                               // A query written /like this/ is one too.
};

namespace card_db {

// Race dropdown list (index 0 = "All"). Raw bitmask per index in kRaceMasks.
extern const char* const kRaceNames[];
extern const unsigned   kRaceMasks[];
extern const int        kRaceCount;

// Sort modes matching EdoPro's search sort dropdown.
enum class SortMode { Standard, Level, Attack, Defense, Name };

// The canonical Kaidan sort comparator (Monster→Spell→Trap, type bitmask, level).
// Exposed so deck sorting matches search sorting exactly.
bool StandardLessPublic(const Card* a, const Card* b);

// The canonical Kaidan sort: Monster→Spell→Trap, then by type bitmask (smaller
// first), then monsters by level high→low. Used for BOTH the search list and
// the deck so they always match. Sorts the given card-pointer vector in place.
void SortCards(std::vector<const Card*>& cards, SortMode mode = SortMode::Standard);

// Load all .cdb files under the Expansions/ folder. Returns the number of cards
// loaded. Safe to call again to reload after dropping in new files.
int Load();

// Reload without stalling the frame: LoadAsync() builds a complete new store on
// a worker thread; once AsyncReady() is true the main thread calls ApplyAsync()
// to swap it in (cheap). Card pointers stay valid until ApplyAsync, which bumps
// Generation() exactly like Load(). ApplyAsync returns the card count, or -1 if
// nothing was ready.
// ApplyAsync returns -2 when a direct Load() overtook the build (build again)
// and -3 when the build failed (the live store is kept).
// `also`, if given, runs on the same worker right after the cards are built,
// before AsyncReady() turns true (the app passes strings::BuildStaged).
void LoadAsync(void (*also)() = nullptr);
// Wait for a reload still building (at exit, so its thread cannot outlive main).
void WaitAsync();
bool AsyncBusy();
bool AsyncReady();
int  ApplyAsync();

// Bumped by every Load(). Load() clears and shrink_to_fit()s the master card
// store, so EVERY `const Card*` handed out by Find() or Search() dangles the
// moment it returns — and Load() is not only called at startup: the friend-repo
// sync finishes on a background thread minutes into a session and reloads the
// database from the main loop, on whatever iteration the poll happens to notice.
//
// Anything that keeps card pointers across frames must therefore record this
// value alongside them and re-fetch when it changes. Ids (uint32_t) are always
// safe to keep; pointers never are.
uint32_t Generation();

// Card-source list for the deck editor's REPO dropdown. Index 0 is always
// "Your Cards" (the Expansions cdbs); indices 1.. are the capitalized names of
// the sub-folders found under repositories/. Populated by Load(). Pass the chosen
// index as SearchFilter::source to restrict a search to that source's cards only.
const std::vector<std::string>& Sources();

// Per-file list for the deck editor's CDB dropdown. Index 0 is always
// "All Files" (no restriction); indices 1.. name every individual .cdb scanned
// from Expansions/ and repositories/. Populated by Load(). Pass the chosen index
// as SearchFilter::cdb to restrict a search to that one .cdb file's cards.
const std::vector<std::string>& Cdbs();
// A card that is not loaded because the only database holding it is switched
// off (a whole repository, or one .cdb in it). Fills its name and where it is
// ("Repo/file.cdb"). False for a card that is loaded, or unknown altogether.
bool SwitchedOffCard(uint32_t id, std::string* name, std::string* where);
// Parallel to Cdbs(): the SOURCE (index into Sources()) each Cdbs() entry
// belongs to. Index 0 ("All Files") is -1 (no real source, never filtered).
// Lets the deck editor restrict the CDB dropdown to just the selected repo.
const std::vector<int>& CdbSources();

// How many cards are currently loaded.
int Count();

// Which of these TYPE_* bits any loaded card has. Walks every card: keep the answer.
uint32_t AnyTypes(uint32_t mask);

// Look up a single card by passcode. Returns nullptr if not found.
const Card* Find(uint32_t id);

// A card's `texts` row as the duel prompts use it: its name and str1..str16
// (the "which effect?" labels). Read in the same pass as the cards, with the
// same priority (your cards win, a repository only fills ids not loaded yet),
// and kept for text-only rows too. Swapped with the card store, so it follows
// every reload. nullptr when no loaded database has that id. Main thread.
struct CardText {
    std::string name;
    std::string str[16];
};
const CardText* Text(uint32_t id);
int TextCount();

// Run a search. Results are pointers into the loaded card store (stable until
// the next Load()).
//
// max_results is a SAFETY VALVE, not a page size — it used to default to 300, which
// silently truncated. Search walks the DB in load order and stops at the cap, so the
// 300 you got were simply the first 300 matched, NOT the best 300: high-passcode
// cards (the Kaidan customs at 999xxx) fell off the end and looked "missing" from
// every unfiltered search. The results list is virtualized now, so returning
// everything costs nothing to draw.
std::vector<const Card*> Search(const SearchFilter& f, int max_results = 100000);

// Folder that gets scanned (relative to the working directory).
// The custom-card root: "expansions" (EdoPro) or the legacy "Expansions",
// whichever is on disk. Fresh installs get the EdoPro name.
const char* ExpansionsDir();

// The card-script folder name under it: "script" (EdoPro) or legacy "scripts".
const char* ScriptDirName();

} // namespace card_db
} // namespace kaidan
