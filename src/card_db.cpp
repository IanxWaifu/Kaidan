// ─────────────────────────────────────────────────────────────────────────────
// card_db.cpp  —  SQLite-backed loader for EdoPro .cdb card databases
// ─────────────────────────────────────────────────────────────────────────────

#include "card_db.hpp"
#include "net/repo_sync.hpp"
#include "file_scan.hpp"

#include <thread>
#include <atomic>
#include <sqlite3.h>

#include <filesystem>
#include <unordered_map>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <regex>

namespace fs = std::filesystem;

namespace kaidan {
// Forward declaration (defined in duel_engine.cpp) — appends to engine_log.txt.
namespace engine { void DebugLog(const char* fmt, ...); }
}

namespace kaidan::card_db {

// Race dropdown — index 0 = All, then aligned name/mask pairs.
const char* const kRaceNames[] = {
    "ALL", "Warrior", "Spellcaster", "Fairy", "Fiend", "Zombie", "Machine",
    "Aqua", "Pyro", "Rock", "Winged Beast", "Plant", "Insect", "Thunder",
    "Dragon", "Beast", "Beast-Warrior", "Dinosaur", "Fish", "Sea Serpent",
    "Reptile", "Psychic", "Divine-Beast", "Creator God", "Wyrm", "Cyberse",
    "Illusion",
    // Rush Duel races
    "Cyborg", "Magical Knight", "High Dragon", "Omega Psychic",
    "Celestial Warrior", "Galaxy"
};
const unsigned kRaceMasks[] = {
    0, 0x1, 0x2, 0x4, 0x8, 0x10, 0x20, 0x40, 0x80, 0x100, 0x200, 0x400, 0x800,
    0x1000, 0x2000, 0x4000, 0x8000, 0x10000, 0x20000, 0x40000, 0x80000,
    0x100000, 0x200000, 0x400000, 0x800000, 0x1000000, 0x2000000,
    // Rush Duel races
    0x4000000, 0x8000000, 0x10000000, 0x20000000, 0x40000000, 0x80000000u
};
const int kRaceCount = (int)(sizeof(kRaceMasks)/sizeof(kRaceMasks[0]));

namespace {

// ── The store, and a second one to build into ────────────────────────────────
// Everything a load fills lives in one struct so that a reload can be built in a
// SEPARATE copy on a worker thread and swapped in whole on the main thread. The
// names the rest of this file uses (g_cards, g_index, ...) are macros onto the
// "current" store: the live one normally, or — on the thread that is building a
// reload, and only on that thread — the staging one. So LoadOne and friends are
// unchanged, readers on the main thread keep seeing a complete live store while
// a reload is in flight, and nothing is ever half-built in view.
struct Store {
    std::vector<Card>                       cards;        // master store
    std::unordered_map<uint32_t, size_t>    index;        // id -> position in cards
    std::vector<std::string>                sources = { "All Repos", "Your Cards" }; // [0]=all, [1]=Expansions
    std::unordered_map<uint32_t, uint64_t>  card_src;     // id -> bitmask of source indices
    std::vector<std::string>                cdbs = { "All Files" };
    std::vector<int>                        cdb_source = { -1 };
    std::unordered_map<uint32_t, std::vector<int>> card_cdb;
    // Cards that exist only in a database the player switched off (a whole
    // repository, or one .cdb inside one): id -> { name, "Repo/file.cdb" }. Not
    // loaded, only remembered, so a deck holding one can say WHY it cannot duel.
    std::unordered_map<uint32_t, std::pair<std::string, std::string>> off_cards;
    // Name + str1..16 per id (see card_db::Text). Read by the same query as
    // the card rows, so each .cdb is opened and scanned once, not twice.
    std::unordered_map<uint32_t, CardText>  texts;
    // Parallel to `cards`: lower-case "name\x01desc", made once per load so a
    // search compares against it directly instead of lower-casing every card's
    // name and text again on every keystroke.
    std::vector<std::string>                lc;
};
Store               g_live;
thread_local Store* t_stage = nullptr;
inline Store& CurStore() { return t_stage ? *t_stage : g_live; }
#define g_cards      (CurStore().cards)
#define g_index      (CurStore().index)
#define g_sources    (CurStore().sources)
#define g_card_src   (CurStore().card_src)
#define g_cdbs       (CurStore().cdbs)
#define g_cdb_source (CurStore().cdb_source)
#define g_card_cdb   (CurStore().card_cdb)
#define g_off_cards  (CurStore().off_cards)
#define g_texts      (CurStore().texts)
#define g_lc         (CurStore().lc)

// Per-file tracking (parallel to sources, but at .cdb-file granularity, with no
// 64-file limit). g_cdbs[0] is the "All Files" placeholder; real files start at
// index 1. g_card_cdb maps a card id to every .cdb-file index it appears in.
// Which SOURCE (index into g_sources) each g_cdbs entry belongs to — so the deck
// editor can filter the CDB dropdown down to just the currently selected repo.
// Index 0 ("All Files") has no real source; kept as -1 (never filtered out).

std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c){ return (char)std::tolower(c); });
    return s;
}

// Decode the packed datas.level column: low 8 bits = level/rank,
// pendulum scale is packed in higher bytes (EdoPro uses 0x0000FF00 region).
void DecodeLevel(int64_t raw, int32_t& level_out, int32_t& scale_out) {
    level_out = (int32_t)(raw & 0xFF);
    // Pendulum scale stored at bits 24-31 (and mirrored 16-23) in YGOPro packing.
    scale_out = (int32_t)((raw >> 24) & 0xFF);
}

// ─────────────────────────────────────────────────────────────────────────────
// Replace codepoints the UI fonts don't actually contain. The .cdb text is fine
// UTF-8 — the problem is Cinzel (which every UI font resolves to) has no glyph
// for U+25CF BLACK CIRCLE, the bullet real Yu-Gi-Oh! text uses to separate
// multiple effects. ImGui then draws its fallback glyph, which is why they came
// through as "?". Cinzel DOES have U+2022 BULLET, which is the same mark visually,
// so swap them at load and every render path (previewer, deck editor, card editor)
// gets it for free.
//
// Both are 3 bytes in UTF-8 (E2 97 8F -> E2 80 A2), so this is a same-length
// in-place patch — no reallocation, no chance of splitting a multi-byte sequence.
static void SubstituteUnsupportedGlyphs(std::string& s) {
    // Written as UTF-8 byte literals rather than assigning (char)0x80 / (char)0xA2,
    // which MSVC warns about (C4310) because `char` is signed there and those
    // values overflow it. The bytes were correct, but this says it without the cast.
    static const std::string kBlackCircle = "\xE2\x97\x8F";   // U+25CF ●
    static const std::string kBullet      = "\xE2\x80\xA2";   // U+2022 •
    for (size_t p = s.find(kBlackCircle); p != std::string::npos;
         p = s.find(kBlackCircle, p + kBullet.size()))
        s.replace(p, kBlackCircle.size(), kBullet);
}

// Load one .cdb file, merging its cards into the master store. `src_index` tags
// each card with its source (0 = Your Cards, 1.. = a repository folder). When
// `allow_override` is false, ids already loaded are kept (so a repository never
// clobbers one of your own cards).
int LoadOne(const fs::path& path, int src_index = 0, bool allow_override = true,
            int cdb_index = -1) {
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(path.string().c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return 0;
    }

// Standard YGOPro schema: datas (stats) and texts (name/desc/str1..16) on id.
    // ONE pass reads both the card and its effect strings: driven from texts,
    // so a text-only row (no datas) still gives its strings, as the separate
    // strings pass used to. Column 12 says whether the row has card data.
    const char* sql_full =
        "SELECT t.id, d.ot, d.type, d.atk, d.def, d.level, d.race, d.attribute, "
        "       d.setcode, t.name, t.desc, d.alias, d.id IS NOT NULL, "
        "       t.str1, t.str2, t.str3, t.str4, t.str5, t.str6, t.str7, t.str8, "
        "       t.str9, t.str10, t.str11, t.str12, t.str13, t.str14, t.str15, t.str16 "
        "FROM texts t LEFT JOIN datas d ON d.id = t.id;";
    // A database without the str columns (non-standard schema) still loads
    // its cards, as before; it just has no effect strings.
    const char* sql_cards =
        "SELECT d.id, d.ot, d.type, d.atk, d.def, d.level, d.race, d.attribute, "
        "       d.setcode, t.name, t.desc, d.alias, 1 "
        "FROM datas d JOIN texts t ON d.id = t.id;";

    sqlite3_stmt* stmt = nullptr;
    bool with_strs = true;
    if (sqlite3_prepare_v2(db, sql_full, -1, &stmt, nullptr) != SQLITE_OK) {
        with_strs = false;
        stmt = nullptr;
        if (sqlite3_prepare_v2(db, sql_cards, -1, &stmt, nullptr) != SQLITE_OK) {
            sqlite3_close(db);
            return 0;
        }
    }

    int added = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (with_strs) {
            // Same priority as the cards: your cards (allow_override) are
            // last-wins, a repository only fills an id nobody loaded yet.
            const uint32_t tid = (uint32_t)sqlite3_column_int64(stmt, 0);
            auto ti = g_texts.find(tid);
            if (ti == g_texts.end() || allow_override) {
                CardText& t = (ti == g_texts.end()) ? g_texts[tid] : ti->second;
                const unsigned char* nm = sqlite3_column_text(stmt, 9);
                t.name = nm ? reinterpret_cast<const char*>(nm) : "";
                for (int i = 0; i < 16; ++i) {
                    const unsigned char* s = sqlite3_column_text(stmt, 13 + i);
                    t.str[i] = s ? reinterpret_cast<const char*>(s) : "";
                }
            }
        }
        if (sqlite3_column_int(stmt, 12) == 0) continue;   // text-only row: no card
        Card c;
        c.id        = (uint32_t)sqlite3_column_int64(stmt, 0);
        c.ot        =            sqlite3_column_int64(stmt, 1);
        c.type_raw  = (uint32_t)sqlite3_column_int64(stmt, 2);
        c.atk       = (int32_t) sqlite3_column_int(stmt, 3);
        int64_t def =            sqlite3_column_int64(stmt, 4);
        int64_t lvl =            sqlite3_column_int64(stmt, 5);
        c.race_raw  = (uint32_t)sqlite3_column_int64(stmt, 6);
        c.attr_raw  = (uint32_t)sqlite3_column_int64(stmt, 7);
        c.setcode   =            sqlite3_column_int64(stmt, 8);

        const unsigned char* nm = sqlite3_column_text(stmt, 9);
        const unsigned char* ds = sqlite3_column_text(stmt, 10);
        c.name = nm ? reinterpret_cast<const char*>(nm) : "";
        c.desc = ds ? reinterpret_cast<const char*>(ds) : "";
        c.alias = (uint32_t)sqlite3_column_int64(stmt, 11);
        SubstituteUnsupportedGlyphs(c.name);
        SubstituteUnsupportedGlyphs(c.desc);

        DecodeLevel(lvl, c.level, c.scale);
        c.rscale = (int32_t)((lvl >> 16) & 0xFF);   // right pendulum scale

        // For Link monsters, def column actually holds the link-marker bitmask.
        if (c.type_raw & TYPE_LINK) {
            c.link_markers = (uint32_t)def;
            c.def = 0;
        } else {
            c.def = (int32_t)def;
        }

        // Skip pure tokens/pre-release placeholder rows with no name.
        if (c.name.empty()) continue;

        // Merge. A card's data is loaded once (Expansions may override; repos do
        // not), but its SOURCE bit is OR'd in every time it appears — so the same
        // card can be found under both "Your Cards" and a repository folder.
        uint64_t srcbit = (src_index < 64) ? (1ULL << src_index) : 0ULL;
        uint32_t cid = c.id;
        auto it = g_index.find(cid);
        if (it == g_index.end()) {
            g_index[cid] = g_cards.size();
            g_card_src[cid] = srcbit;
            g_cards.push_back(std::move(c));
        } else {
            g_card_src[cid] |= srcbit;
            if (allow_override) g_cards[it->second] = std::move(c);
        }
        if (cdb_index >= 1) g_card_cdb[cid].push_back(cdb_index);
        ++added;   // counts every valid card row tagged with this source
    }

    sqlite3_finalize(stmt);
    sqlite3_close(db);
    return added;
}

// A switched-off database: read only the ids and names, into g_off_cards.
int ReadOffCards(const fs::path& path, const std::string& where) {
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(path.string().c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return 0;
    }
    sqlite3_stmt* stmt = nullptr;
    int n = 0;
    if (sqlite3_prepare_v2(db, "SELECT d.id, t.name FROM datas d JOIN texts t ON d.id = t.id;",
                           -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const uint32_t id = (uint32_t)sqlite3_column_int64(stmt, 0);
            const unsigned char* nm = sqlite3_column_text(stmt, 1);
            if (!id || !nm || !*nm) continue;
            g_off_cards.emplace(id, std::make_pair(std::string(reinterpret_cast<const char*>(nm)), where));
            ++n;
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(db);
    return n;
}

} // anonymous namespace

// Category rank for sorting: Monster(0) → Spell(1) → Trap(2).
static int CategoryRank(const Card& c) {
    // Tokens sort BELOW everything, ahead only of junk. They aren't deck cards —
    // you can't add them to a deck — so having them interleaved with real monsters
    // just pushes the cards you're looking for down the list. Checked FIRST because
    // a Token is also a monster and would otherwise rank 0.
    if (c.type_raw & TYPE_TOKEN) return 3;
    if (c.isMonster()) return 0;
    if (c.isSpell())   return 1;
    if (c.isTrap())    return 2;
    return 4;                       // no category at all — below even Tokens
}

// Requested monster ordering for the search results (and the deck list, which
// shares this comparator). A monster sorts under the LATEST-listed type it
// carries, so ability monsters group by their ability while Extra-Deck
// mechanics fall at the end — e.g. a Synchro Tuner sorts as Synchro, a Pendulum
// Effect as Pendulum, a Pendulum Xyz as Xyz.
static int MonsterTypeRank(const Card& c) {
    static const uint32_t order[] = {
        TYPE_NORMAL, TYPE_EFFECT, TYPE_TUNER, TYPE_GEMINI, TYPE_UNION,
        TYPE_SPIRIT, TYPE_FLIP, TYPE_TOON, TYPE_PENDULUM, TYPE_RITUAL,
        TYPE_FUSION, TYPE_SYNCHRO, TYPE_XYZ, TYPE_LINK
    };
    int rank = -1;
    for (int i = 0; i < (int)(sizeof(order) / sizeof(order[0])); ++i)
        if (c.type_raw & order[i]) rank = i;   // keep the highest matching index
    return (rank < 0) ? 99 : rank;             // oddball monsters sort last
}

// The canonical Kaidan ordering comparator.
//   1) Monster, then Spell, then Trap
//   2) monsters: by the requested type sequence (MonsterTypeRank); S/T: bitmask
//   3) monsters: higher level before lower level
//   4) tiebreak by name, then id (stable, deterministic)
static bool StandardLess(const Card* a, const Card* b) {
    int ca = CategoryRank(*a), cb = CategoryRank(*b);
    if (ca != cb) return ca < cb;

    if (ca == 0) {   // real monsters (Tokens rank 3): follow the requested type order
        int ra = MonsterTypeRank(*a), rb = MonsterTypeRank(*b);
        if (ra != rb) return ra < rb;
        if (a->level != b->level) return a->level > b->level;  // high→low within a type
    } else {         // spells / traps keep the simple bitmask order
        if (a->type_raw != b->type_raw) return a->type_raw < b->type_raw;
    }

    if (a->name != b->name) return a->name < b->name;
    return a->id < b->id;
}

bool StandardLessPublic(const Card* a, const Card* b) {
    return StandardLess(a, b);
}

void SortCards(std::vector<const Card*>& cards, SortMode mode) {
    switch (mode) {
        case SortMode::Level:
            std::stable_sort(cards.begin(), cards.end(),
                [](const Card* a, const Card* b){
                    if (a->level != b->level) return a->level > b->level;
                    return StandardLess(a, b);
                });
            break;
        case SortMode::Attack:
            std::stable_sort(cards.begin(), cards.end(),
                [](const Card* a, const Card* b){
                    if (a->atk != b->atk) return a->atk > b->atk;
                    return StandardLess(a, b);
                });
            break;
        case SortMode::Defense:
            std::stable_sort(cards.begin(), cards.end(),
                [](const Card* a, const Card* b){
                    if (a->def != b->def) return a->def > b->def;
                    return StandardLess(a, b);
                });
            break;
        case SortMode::Name:
            std::stable_sort(cards.begin(), cards.end(),
                [](const Card* a, const Card* b){
                    if (a->name != b->name) return a->name < b->name;
                    return a->id < b->id;
                });
            break;
        case SortMode::Standard:
        default:
            std::stable_sort(cards.begin(), cards.end(), StandardLess);
            break;
    }
}

// The custom-card root. EdoPro spells it lowercase "expansions", which is what we
// prefer — but an existing Kaidan install has "Expansions", so DETECT rather than
// force: whichever is actually on disk wins, and a fresh install gets the EdoPro
// name. (Windows is case-insensitive so both resolve to the same folder there; this
// only bites on case-sensitive filesystems.) Resolved once, then cached.
const char* ExpansionsDir() {
    static const std::string dir = [] {
        std::error_code ec;
        if (fs::exists("expansions", ec)) return std::string("expansions");
        if (fs::exists("Expansions", ec)) return std::string("Expansions");
        return std::string("expansions");          // fresh install → EdoPro layout
    }();
    return dir.c_str();
}

// The card-script folder under it. EdoPro uses "script" (singular); Kaidan used
// "scripts". Same detect-don't-force rule.
const char* ScriptDirName() {
    static const std::string dir = [] {
        std::error_code ec;
        fs::path root = ExpansionsDir();
        if (fs::exists(root / "script", ec))  return std::string("script");
        if (fs::exists(root / "scripts", ec)) return std::string("scripts");
        return std::string("script");              // fresh install → EdoPro layout
    }();
    return dir.c_str();
}

// Capitalize the first letter of a folder name for display in the REPO dropdown.
static std::string Capitalize(std::string s) {
    if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
    return s;
}

namespace { uint32_t g_generation = 0; }

uint32_t Generation() { return g_generation; }

static int LoadIntoCurrent();


// ── Background reload ────────────────────────────────────────────────────────
// LoadAsync builds a complete new store on a worker thread (the SQLite reads
// and the folder walks are the slow part, and none of it touches the live
// store). ApplyAsync, called from the main thread once AsyncReady() says so,
// swaps it in — a handful of moves — and bumps the generation at that moment,
// which is the instant every outstanding `const Card*` goes stale.
namespace {
Store             g_staged;
std::atomic<int>  g_async_state{0};      // 0 idle, 1 building, 2 ready to apply
// KEPT, not detached: a reload still building when the player quits used to run
// on after main returned — writing g_staged after its destructor, with SQLite
// files still open. WaitAsync joins it at exit (the same fix the audio start-up
// thread got).
std::thread       g_async_thread;
std::atomic<bool> g_async_stale{false};  // a direct Load() overtook the build
std::atomic<bool> g_async_failed{false}; // the build threw; nothing to apply
}
bool AsyncBusy()  { return g_async_state.load() == 1; }
bool AsyncReady() { return g_async_state.load() == 2; }
void WaitAsync()  { if (g_async_thread.joinable()) g_async_thread.join(); }
void LoadAsync(void (*also)()) {
    int expect = 0;
    if (!g_async_state.compare_exchange_strong(expect, 1)) return;   // already building / waiting
    // State was 0, so any previous worker has finished; collect it.
    if (g_async_thread.joinable()) g_async_thread.join();
    g_async_thread = std::thread([also] {
        Store st;
        t_stage = &st;
        // An exception escaping a std::thread ends the process. A reload that
        // fails keeps the cards already loaded instead: the half-built store
        // is thrown away and ApplyAsync reports -3.
        bool ok = true;
        try { LoadIntoCurrent(); } catch (...) { ok = false; }
        t_stage = nullptr;
        // e.g. the string tables, staged the same way. A failure there must not
        // take the card reload (or, on a worker, the whole game) down with it;
        // the app falls back to loading them on the main thread.
        if (ok && also) { try { also(); } catch (...) {} }
        if (ok) g_staged = std::move(st);
        g_async_failed.store(!ok);
        g_async_state.store(2);
    });
}
int Load() {
    // Every pointer previously returned by Find()/Search() dies on the next
    // line. Bump FIRST, so that even if the reload throws part-way through, any
    // holder comparing generations sees a change and drops its pointers rather
    // than trusting them against a half-built store.
    ++g_generation;
    // A background build already under way started before whatever this load
    // is picking up: mark it so ApplyAsync throws it away instead of applying
    // an older store over this one.
    if (g_async_state.load() != 0) g_async_stale.store(true);
    return LoadIntoCurrent();
}

int ApplyAsync() {
    if (g_async_state.load() != 2) return -1;
    if (g_async_failed.exchange(false)) {   // see LoadAsync: the live store stays
        g_async_stale.store(false);
        g_staged = Store{};
        g_async_state.store(0);
        return -3;
    }
    // A direct Load() ran while this store was building (the Card Editor saves
    // and reloads at once). The live store is newer than the staged one — and
    // the staged one may even have read the Expansions .cdb mid-write and come
    // back without the player's own cards. Discard it; the caller builds again.
    if (g_async_stale.exchange(false)) {
        g_staged = Store{};
        g_async_state.store(0);
        return -2;
    }
    ++g_generation;
    g_live = std::move(g_staged);
    g_staged = Store{};
    g_async_state.store(0);
    return (int)g_live.cards.size();
}

static int LoadIntoCurrent() {
    g_cards.clear();
    g_index.clear();
    g_card_src.clear();
    g_sources = { "All Repos", "Your Cards" };   // [0]=All Repos (no filter), [1]=your Expansions cards
    g_cdbs.assign(1, "All Files");        // [0] = no per-file restriction
    g_cdb_source.assign(1, -1);
    g_card_cdb.clear();
    g_off_cards.clear();
    g_texts.clear();

    // Register a .cdb file in the dropdown list and return its index (>= 1). The
    // display name is "<parent folder>/<file>" so same-named files stay distinct.
    // `src` is the SOURCE this file belongs to, so the deck editor can filter the
    // CDB dropdown down to just the currently selected repo.
    auto registerCdb = [](const fs::path& p, int src) -> int {
        std::string parent = p.parent_path().filename().string();
        std::string disp = parent.empty() ? p.filename().string()
                                           : parent + "/" + p.filename().string();
        g_cdbs.push_back(disp);
        g_cdb_source.push_back(src);
        return (int)g_cdbs.size() - 1;
    };

    std::error_code ec;
    engine::DebugLog("[carddb] load: cwd=%s\n",
                     fs::current_path(ec).string().c_str());

    // Every file comes from the one shared walk (file_scan), in the walk's
    // own order, so "last of your cards wins / first repository wins" picks
    // exactly the rows the per-folder walks used to.
    const std::shared_ptr<const file_scan::Tree> tree = file_scan::Get();

    // 1) Your cards: every .cdb under Expansions/ (source 1, may override).
    //    "Kaidan-Text-Highlight.cdb" files are SKIPPED here (and in the repo scan
    //    below): they're effect-highlight text overlays for the duel previewer
    //    (loaded by strings::Init), not card databases — a full-schema one would
    //    otherwise load as real card rows and could clobber the actual cards.
    int yours = 0;
    if (!tree->exp_root.empty()) {
        for (const file_scan::Entry& e : tree->exp) {
            if (e.kind != file_scan::Kind::Cdb) continue;
            const fs::path p(e.path);
            yours += LoadOne(p, 1, /*allow_override=*/true, registerCdb(p, 1));
        }
    } else {
        engine::DebugLog("[carddb] Expansions/ NOT FOUND at cwd\n");
    }
    engine::DebugLog("[carddb] Expansions: %d cards (source 1 'Your Cards')\n", yours);

    // 2) Each top-level sub-folder of repositories/ becomes its own source. Its
    //    .cdb files (scanned recursively within that folder) are loaded WITHOUT
    //    overriding your own cards.
    if (tree->repo_root.empty()) {
        engine::DebugLog("[carddb] repositories/ NOT FOUND at cwd\n");
    } else {
        engine::DebugLog("[carddb] repositories/ -> %s\n", tree->repo_root.c_str());
        // (folder path, index into tree->repo_folders), alphabetical.
        std::vector<std::pair<fs::path, int>> folders;
        for (size_t i = 0; i < tree->repo_folders.size(); ++i)
            folders.emplace_back(fs::path(tree->repo_root) / tree->repo_folders[i], (int)i);
        std::sort(folders.begin(), folders.end());   // stable, alphabetical order
        if (folders.empty())
            engine::DebugLog("[carddb] repositories/ has no sub-folders\n");
        // Each folder's .cdb files, in walk order.
        std::vector<std::vector<const file_scan::Entry*>> cdbs_of(tree->repo_folders.size());
        for (const file_scan::Entry& e : tree->repo)
            if (e.kind == file_scan::Kind::Cdb && e.top >= 0) cdbs_of[(size_t)e.top].push_back(&e);

        // "Repo/sub/file.cdb", for a deck check to name where a card went.
        auto offWhere = [](const fs::path& folder, const fs::path& p) {
            fs::path rel = p.lexically_relative(folder);
            std::string r = rel.empty() ? p.filename().string() : rel.generic_string();
            return Capitalize(folder.filename().string()) + "/" + r;
        };
        int off_rows = 0;
        for (auto& [folder, fi] : folders) {
            // Turned off in Settings → Card Repositories: kept on disk, not
            // loaded. Its card names are still read, see Store::off_cards.
            if (net::repo_sync::PathInDisabledRepo(folder.string())) {
                engine::DebugLog("[carddb]   repo '%s' is turned off - skipped\n",
                                 folder.filename().string().c_str());
                for (const file_scan::Entry* e : cdbs_of[(size_t)fi])
                    off_rows += ReadOffCards(fs::path(e->path), offWhere(folder, fs::path(e->path)));
                continue;
            }
            int src = (int)g_sources.size();
            std::string disp = Capitalize(folder.filename().string());
            g_sources.push_back(disp);
            int cnt = 0, cdbs = 0, skipped = 0;
            for (const file_scan::Entry* e : cdbs_of[(size_t)fi]) {
                const fs::path p(e->path);
                // One database switched off on its own (Settings → Card
                // Repositories → expand the repository).
                if (net::repo_sync::PathIsDisabledCdb(e->Path())) {
                    ++skipped;
                    off_rows += ReadOffCards(p, offWhere(folder, p));
                    continue;
                }
                ++cdbs;
                cnt += LoadOne(p, src, /*allow_override=*/false, registerCdb(p, src));
            }
            engine::DebugLog("[carddb]   repo '%s' (source %d): %d .cdb file(s), %d cards tagged, %d .cdb switched off\n",
                             disp.c_str(), src, cdbs, cnt, skipped);
        }
        // A card that is ALSO in a database still on is simply loaded.
        for (auto it = g_off_cards.begin(); it != g_off_cards.end();)
            it = g_index.count(it->first) ? g_off_cards.erase(it) : std::next(it);
        engine::DebugLog("[carddb] switched-off databases hold %d card row(s), %d not loaded elsewhere\n",
                         off_rows, (int)g_off_cards.size());
    }

    // Resolve alternate-artwork flags now that every card is loaded. A card is an
    // alt-art when it has an alias AND shares the exact name of the card that alias
    // points to (the reliable signal — an alt-art always has the base card's name).
    // A same-alias card with a different name (e.g. a numbered token) is left as a
    // plain "counts-as" alias. Done here, not at row-read time, because a card's
    // alias target may load after it.
    {
        int flagged = 0;
        for (Card& c : g_cards) {
            if (!c.alias) continue;
            auto it = g_index.find(c.alias);
            if (it == g_index.end()) continue;          // target not present
            if (g_cards[it->second].name == c.name) { c.alt_art_ = true; ++flagged; }
        }
        engine::DebugLog("[carddb] alt-art aliases flagged: %d\n", flagged);
    }

    g_cards.shrink_to_fit();
    g_lc.clear();
    g_lc.reserve(g_cards.size());
    for (const Card& c : g_cards) {
        std::string s = ToLower(c.name);
        s += '\x01';   // never in a search box, so a match cannot straddle the two
        s += ToLower(c.desc);
        g_lc.push_back(std::move(s));
    }
    engine::DebugLog("[carddb] total %d cards across %d source(s), effect text for %d\n",
                     (int)g_cards.size(), (int)g_sources.size(), (int)g_texts.size());
    return (int)g_cards.size();
}

const std::vector<std::string>& Sources() { return g_sources; }

const std::vector<std::string>& Cdbs() { return g_cdbs; }

bool SwitchedOffCard(uint32_t id, std::string* name, std::string* where) {
    auto it = g_off_cards.find(id);
    if (it == g_off_cards.end()) return false;
    if (name)  *name  = it->second.first;
    if (where) *where = it->second.second;
    return true;
}
const std::vector<int>& CdbSources() { return g_cdb_source; }

const CardText* Text(uint32_t id) {
    auto it = g_texts.find(id);
    return it == g_texts.end() ? nullptr : &it->second;
}
int TextCount() { return (int)g_texts.size(); }

int Count() { return (int)g_cards.size(); }

uint32_t AnyTypes(uint32_t mask) {
    uint32_t any = 0;
    for (const Card& c : g_cards) if ((any |= c.type_raw & mask) == mask) break;
    return any;
}

const Card* Find(uint32_t id) {
    auto it = g_index.find(id);
    if (it == g_index.end()) return nullptr;
    return &g_cards[it->second];
}

// Map the deck-editor's subtype dropdown index to a TYPE_* mask, per category.
// These indices MUST match the kMonsterTypes/kSpellTypes/kTrapTypes arrays in
// the deck editor (index 0 = "All").
static uint32_t SubtypeMask(int category, int subtype) {
    if (subtype <= 0) return 0; // "All"
    if (category == 1) { // Monster: matches kMonsterTypes order
        switch (subtype) {
            case 1: return TYPE_NORMAL;   case 2: return TYPE_EFFECT;
            case 3: return TYPE_RITUAL;   case 4: return TYPE_FUSION;
            case 5: return TYPE_SYNCHRO;  case 6: return TYPE_XYZ;
            case 7: return TYPE_PENDULUM; case 8: return TYPE_LINK;
            case 9: return TYPE_TUNER;    case 10: return TYPE_FLIP;
            case 11: return TYPE_TOON;    case 12: return TYPE_SPIRIT;
            case 13: return TYPE_UNION;   case 14: return TYPE_GEMINI;
            case 15: return TYPE_ASTRAL;  // Kaidan custom typing
            case 16: return TYPE_MANIFEST;
            case 17: return TYPE_AMBUSH;
        }
    } else if (category == 2) { // Spell: matches kSpellTypes order
        switch (subtype) {
            case 1: return TYPE_NORMAL;     // (Normal spell = none of the others)
            case 2: return TYPE_QUICKPLAY;  case 3: return TYPE_CONTINUOUS;
            case 4: return TYPE_EQUIP;      case 5: return TYPE_FIELD;
            case 6: return TYPE_RITUAL;
        }
    } else if (category == 3) { // Trap: matches kTrapTypes order
        switch (subtype) {
            case 1: return TYPE_NORMAL;     // (Normal trap)
            case 2: return TYPE_CONTINUOUS; case 3: return TYPE_COUNTER;
        }
    }
    return 0;
}

// Map attribute dropdown index (1-based, matching kAttributes) to ATTR_* bit.
static uint32_t AttrMask(int attr_idx) {
    switch (attr_idx) {
        case 1: return ATTR_DARK;   case 2: return ATTR_LIGHT;
        case 3: return ATTR_EARTH;  case 4: return ATTR_WATER;
        case 5: return ATTR_FIRE;   case 6: return ATTR_WIND;
        case 7: return ATTR_DIVINE;
        default: return 0;
    }
}

std::vector<const Card*> Search(const SearchFilter& f, int max_results) {
    std::vector<const Card*> out;
    std::string needle = ToLower(f.name);

    // Regular expression: the toggle, or a query wrapped in slashes (/^dark.*/).
    // A pattern that does not compile falls back to the plain substring search,
    // so a half-typed expression still finds something sensible.
    std::unique_ptr<std::regex> rx;
    {
        std::string pat = f.name;
        bool want = f.regex;
        if (pat.size() >= 2 && pat.front() == '/' && pat.back() == '/') {
            pat = pat.substr(1, pat.size() - 2);
            want = true;
        }
        if (want && !pat.empty()) {
            try {
                rx = std::make_unique<std::regex>(pat,
                        std::regex::ECMAScript | std::regex::icase | std::regex::optimize);
            } catch (const std::regex_error&) {
                rx.reset();
                if (!f.regex) needle = ToLower(pat);   // /typo( -> search "typo("
            }
        }
    }

    uint32_t cat_mask = 0;
    if (f.category == 1) cat_mask = TYPE_MONSTER;
    else if (f.category == 2) cat_mask = TYPE_SPELL;
    else if (f.category == 3) cat_mask = TYPE_TRAP;

    uint32_t sub_mask  = SubtypeMask(f.category, f.subtype);
    uint32_t attr_mask = AttrMask(f.attribute);

    // "Normal Spell"/"Normal Trap" mean: spell/trap with none of the variant
    // bits set. We special-case that since there's no TYPE_NORMAL bit for them.
    bool normal_spell = (f.category == 2 && f.subtype == 1);
    bool normal_trap  = (f.category == 3 && f.subtype == 1);

    for (size_t ci_pos = 0; ci_pos < g_cards.size(); ++ci_pos) {
        const Card& c = g_cards[ci_pos];
        // Skip cards with NO category bit (not a monster, spell or trap). Those are
        // placeholder/scaffolding rows — named entries that exist only so scripts
        // and archetype lookups resolve — and they are never playable, so they have
        // no business in a card search.
        if (!(c.type_raw & (TYPE_MONSTER | TYPE_SPELL | TYPE_TRAP))) continue;

        // NOTE: alternate artworks (alias to a same-named base) are intentionally
        // NOT hidden here — they stay searchable and selectable so both printings
        // are usable. They still share the base card's 3-copy limit (see CopiesOf)
        // and are treated as the base card in play (via the alias fed to the core).

        // A specific .cdb file is the most specific scope: when chosen it wins
        // over the repo/source filter. Otherwise fall back to the source filter.
        if (f.cdb >= 1) {
            auto ci = g_card_cdb.find(c.id);
            if (ci == g_card_cdb.end()) continue;
            const auto& v = ci->second;
            if (std::find(v.begin(), v.end(), f.cdb) == v.end()) continue;
        } else if (f.source >= 1) {
            uint64_t want = (f.source < 64) ? (1ULL << f.source) : 0ULL;
            auto si = g_card_src.find(c.id);
            if (si == g_card_src.end() || !(si->second & want)) continue;
        }
        // Category
        if (cat_mask && !(c.type_raw & cat_mask)) continue;

        // Subtype
        if (normal_spell) {
            uint32_t variants = TYPE_QUICKPLAY|TYPE_CONTINUOUS|TYPE_EQUIP|TYPE_FIELD|TYPE_RITUAL;
            if (c.type_raw & variants) continue;
        } else if (normal_trap) {
            uint32_t variants = TYPE_CONTINUOUS|TYPE_COUNTER;
            if (c.type_raw & variants) continue;
        } else if (sub_mask) {
            if (!(c.type_raw & sub_mask)) continue;
        }

        // Attribute (monsters only matter, but the filter is generic)
        if (attr_mask && !(c.attr_raw & attr_mask)) continue;

        // Monster race (Warrior, Fairy, Dragon, ...). Only filters when set.
        if (f.race > 0 && f.race < kRaceCount) {
            if (c.race_raw != kRaceMasks[f.race]) continue;
        }

        // ATK / DEF ranges (skip "?" stats encoded as -2)
        if (f.atk_min >= 0 && (c.atk < f.atk_min)) continue;
        if (f.atk_max >= 0 && (c.atk > f.atk_max)) continue;
        if (f.def_min >= 0 && (c.def < f.def_min)) continue;
        if (f.def_max >= 0 && (c.def > f.def_max)) continue;

        // Level / Rank exact
        if (f.level >= 0 && c.level != f.level) continue;

        // Link rating (Link monsters store their rating in the level field)
        if (f.link >= 0) {
            if (!(c.type_raw & TYPE_LINK)) continue;
            if (c.level != f.link) continue;
        }

        // Substring match (case-insensitive) against the card NAME or its
        // card TEXT (effect/flavor). A single query box now finds cards by what
        // they're called or by what they do.
        if (rx) {
            if (!std::regex_search(c.name, *rx) && !std::regex_search(c.desc, *rx)) continue;
        } else if (!needle.empty()) {
            // Name and text at once, from the copy made at load (g_lc).
            if (ci_pos < g_lc.size()) {
                if (g_lc[ci_pos].find(needle) == std::string::npos) continue;
            } else {
                bool in_name = ToLower(c.name).find(needle) != std::string::npos;
                bool in_text = !in_name && ToLower(c.desc).find(needle) != std::string::npos;
                if (!in_name && !in_text) continue;
            }
        }

        out.push_back(&c);
        if ((int)out.size() >= max_results) break;
    }
    // Always return in the canonical order (caller may re-sort by a chosen mode).
    SortCards(out, SortMode::Standard);
    return out;
}

} // namespace kaidan::card_db
