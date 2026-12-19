// strings.cpp  —  see strings.hpp for the design.

#include "strings.hpp"
#include "net/repo_sync.hpp"
#include "card_db.hpp"     // ExpansionsDir()
#include "file_scan.hpp"
#include "duel_engine.hpp" // engine::DebugLog — startup timing
#include <SDL.h>           // SDL_GetTicks

#include <sqlite3.h>

#include <algorithm>   // std::sort — repository .cdb order
#include <array>
#include <cctype>
#include <vector>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <mutex>

namespace fs = std::filesystem;

namespace kaidan::strings {

namespace {

// Everything Init fills, in one struct, so a reload can build a complete new
// set on the card reload's worker thread and the main thread only swaps it in
// (BuildStaged / ApplyStaged) — the same arrangement card_db uses. The names
// below are macros onto the CURRENT tables: the live ones, or, on the thread
// that is building a staged set and only there, that set.
struct Tables {
    std::unordered_map<uint32_t, std::string>                 sys;       // !system
    std::unordered_map<uint32_t, std::string>                 setname;   // !setname
    std::unordered_map<uint32_t, std::string>                 counter;   // !counter
    std::unordered_map<uint32_t, std::array<std::string,16>>  hl;        // Kaidan-Text-Highlight overlay
};
Tables               g_live;
thread_local Tables* t_stage = nullptr;
inline Tables& Cur() { return t_stage ? *t_stage : g_live; }
#define sys_      (Cur().sys)
#define setname_  (Cur().setname)
#define counter_  (Cur().counter)
#define hl_str_   (Cur().hl)

std::mutex g_stage_mtx;      // guards the two below
Tables     g_staged;
bool       g_have_staged = false;

// The overlay database filename (matched case-insensitively). These files hold
// ONLY highlight text (previewer effect-span matching) and must never be loaded
// as card data or as normal card strings — card_db.cpp skips them by this same
// name, and the str1..16 scan below skips them too.
constexpr const char* kHighlightCdbName = "kaidan-text-highlight.cdb";

// Trim leading/trailing ASCII whitespace (incl. CR from Windows line-endings).
std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Candidate roots so the loader works whether the exe runs from the project root
// or from build/. Mirrors the approach used by the script-path resolver.
const char* kRoots[] = { ".", "..", "../..", "../../.." };

} // namespace

void LoadConf(const std::string& path) {
    std::ifstream in(path);
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        std::string t = Trim(line);
        if (t.empty() || t[0] == '#') continue;
        if (t[0] != '!') continue;
        // Split into: !keyword  code  rest-of-line(text)
        std::istringstream ss(t);
        std::string kw, code;
        ss >> kw >> code;
        if (code.empty()) continue;
        std::string text;
        std::getline(ss, text);
        text = Trim(text);
        if (kw == "!system") {
            uint32_t id = (uint32_t)std::strtoul(code.c_str(), nullptr, 10);
            sys_[id] = text;
        } else if (kw == "!setname") {
            uint32_t hx = (uint32_t)std::strtoul(code.c_str(), nullptr, 16);
            setname_[hx] = text;
        } else if (kw == "!counter") {
            uint32_t hx = (uint32_t)std::strtoul(code.c_str(), nullptr, 16);
            counter_[hx] = text;
        }
        // Other keywords (!victory, etc.) are ignored for now.
    }
}

// Load one Kaidan-Text-Highlight.cdb into the overlay table. The file needs a
// `texts` table with just id + str1..str16 — no datas table, no name/desc
// (though extras are harmless if an editor adds them; only these columns are
// read). Nothing here touches card data or card_db's per-card strings (card_db::Text). Merge
// rule: a slot only fills if it's still EMPTY, so whoever loads FIRST wins
// per-slot — Init() loads Expansions before repositories, which is exactly the
// "Expansions id wins" priority.
static int LoadHighlightCdb(const std::string& cdb_path) {
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(cdb_path.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return 0;
    }
    const char* sql =
        "SELECT id, str1, str2, str3, str4, str5, str6, str7, str8, "
        "str9, str10, str11, str12, str13, str14, str15, str16 FROM texts;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        return 0;
    }
    // The card text these snippets must match went through card_db's
    // SubstituteUnsupportedGlyphs at load (● U+25CF → • U+2022, the one glyph the
    // UI font lacks). Text pasted from an official card still carries ●, so apply
    // the SAME swap here or the substring match would silently fail on that
    // single glyph. Both encode as 3-byte UTF-8, so an in-place patch is safe.
    auto fixGlyphs = [](std::string& s) {
        static const std::string kBlackCircle = "\xE2\x97\x8F";   // ●
        static const std::string kBullet      = "\xE2\x80\xA2";   // •
        for (size_t p = s.find(kBlackCircle); p != std::string::npos;
             p = s.find(kBlackCircle, p + kBullet.size()))
            s.replace(p, kBlackCircle.size(), kBullet);
    };
    int rows = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        uint32_t id = (uint32_t)sqlite3_column_int64(stmt, 0);
        if (id == 0) continue;
        auto& arr = hl_str_[id];              // creates an all-empty row if new
        bool any = false;
        for (int i = 0; i < 16; ++i) {
            if (!arr[i].empty()) continue;    // earlier (higher-priority) file won
            const unsigned char* s = sqlite3_column_text(stmt, 1 + i);
            if (!s || !*s) continue;
            std::string v = reinterpret_cast<const char*>(s);
            fixGlyphs(v);
            arr[i] = std::move(v);
            any = true;
        }
        if (any) ++rows;
    }
    sqlite3_finalize(stmt);
    sqlite3_close(db);
    return rows;
}

void Init() {
    sys_.clear(); setname_.clear(); counter_.clear();
    hl_str_.clear();

    // Timed: this runs in the silent window between "carddb total" and the main
    // menu, and it does several FULL recursive walks of Expansions/ and
    // repositories/ plus a SQLite open+read per .cdb. Log each part so a slow
    // startup names its own culprit instead of us guessing.
    uint32_t t_s = SDL_GetTicks();
    auto slap = [&](const char* what) {
        uint32_t now = SDL_GetTicks();
        engine::DebugLog("[perf]   strings: %-18s %5u ms\n", what, now - t_s);
        t_s = now;
    };

    // 1) Base engine strings, then custom-card strings (loaded last so they win).
    for (const char* root : kRoots) {
        LoadConf(std::string(root) + "/configs/strings.conf");
    }
    // Expansions/ and repositories/ at the install root come from the one
    // shared walk (file_scan); a copy of either further up is still walked
    // the old way (the game always runs from its install folder, so in
    // practice there is none).
    const std::shared_ptr<const file_scan::Tree> tree = file_scan::Get();
    const std::vector<char> dis = file_scan::DisabledFolders(*tree);
    for (const char* root : kRoots) {
        LoadConf((fs::path(root) / card_db::ExpansionsDir() / "strings.conf").string());
        std::error_code ec;
        if (std::string(root) == ".") {
            // Any strings.conf nested under Expansions/ subfolders.
            for (const file_scan::Entry& e : tree->exp)
                if (e.kind == file_scan::Kind::StringsConf) LoadConf(e.Path());
            // Friend/community repos (repositories/<name>/...) get the same
            // treatment — their own strings.conf carries the setnames/archetype
            // names their custom cards reference, wherever it sits in their repo.
            for (const file_scan::Entry& e : tree->repo)
                if (e.kind == file_scan::Kind::StringsConf && !file_scan::IsOff(dis, e)) LoadConf(e.Path());
            continue;
        }
        fs::path exp = fs::path(root) / card_db::ExpansionsDir();
        if (fs::exists(exp, ec)) {
            for (auto& e : fs::recursive_directory_iterator(exp, ec)) {
                if (ec) break;
                if (e.is_regular_file(ec) && e.path().filename() == "strings.conf")
                    LoadConf(e.path().string());
            }
        }
        fs::path repos = fs::path(root) / "repositories";
        if (fs::exists(repos, ec)) {
            for (auto& e : fs::recursive_directory_iterator(repos, ec)) {
                if (ec) break;
                if (e.is_regular_file(ec) && e.path().filename() == "strings.conf" &&
                    !net::repo_sync::PathInDisabledRepo(e.path().string()))
                    LoadConf(e.path().string());
            }
        }
    }

    slap("conf scans");

    // 2) Per-card str1..str16 are no longer read here: card_db reads them in
    //    the same query as the cards themselves (card_db::Text), so every .cdb
    //    is opened once instead of twice, and they follow every card reload.

    // 3) The effect-highlight overlay: EVERY "Kaidan-Text-Highlight.cdb" under
    //    Expansions/ and repositories/ (matched case-insensitively, wherever it
    //    nests). Expansions is scanned FIRST — with the fill-only-empty-slots
    //    merge in LoadHighlightCdb, that makes an Expansions entry win over a
    //    repository entry for the same id/slot, per the design.
    {
        int files = 0, rows = 0;
        for (const file_scan::Entry& e : tree->exp)
            if (e.kind == file_scan::Kind::Highlight) { ++files; rows += LoadHighlightCdb(e.Path()); }
        for (const file_scan::Entry& e : tree->repo)
            if (e.kind == file_scan::Kind::Highlight && !file_scan::IsOff(dis, e)) {
                ++files;
                rows += LoadHighlightCdb(e.Path());
            }
        engine::DebugLog("[strings] highlight overlay: %d file(s), %d card row(s)\n",
                         files, rows);
        slap("highlight cdbs");
    }
}

void BuildStaged() {
    // A set staged by an earlier build that was thrown away must not be
    // applied in place of this one if this one fails: clear it first, so a
    // failure leaves nothing staged and the app loads the strings directly.
    {
        std::lock_guard<std::mutex> lk(g_stage_mtx);
        g_staged      = Tables{};
        g_have_staged = false;
    }
    Tables t;
    t_stage = &t;
    try { Init(); } catch (...) { t_stage = nullptr; throw; }   // never left pointing at `t`
    t_stage = nullptr;
    std::lock_guard<std::mutex> lk(g_stage_mtx);
    g_staged      = std::move(t);
    g_have_staged = true;
}

bool ApplyStaged() {
    Tables old;
    {
        std::lock_guard<std::mutex> lk(g_stage_mtx);
        if (!g_have_staged) return false;
        old           = std::move(g_live);
        g_live        = std::move(g_staged);
        g_staged      = Tables{};
        g_have_staged = false;
    }
    return true;   // `old` is freed here, outside the lock
}

std::string GetSystem(uint32_t id) {
    auto it = sys_.find(id);
    return it != sys_.end() ? it->second : "";
}

std::string GetSetName(uint32_t code) {
    auto it = setname_.find(code);
    return it != setname_.end() ? it->second : "";
}

std::string GetCounter(uint32_t code) {
    auto it = counter_.find(code);
    return it != counter_.end() ? it->second : "";
}

std::string GetCardName(uint32_t code) {
    if (const card_db::CardText* t = card_db::Text(code)) return t->name;
    return "";
}

std::string GetDesc(uint64_t desc) {
    uint32_t code = (uint32_t)(desc >> 20);
    uint32_t idx  = (uint32_t)(desc & 0xFFFFF);
    if (code == 0) {
        // System string (idx == desc here, since the high bits are zero).
        return GetSystem(idx);
    }
    const card_db::CardText* t = card_db::Text(code);
    if (t && idx < 16 && !t->str[idx].empty())
        return t->str[idx];
    // Fall back to the card's name so something meaningful still shows.
    return GetCardName(code);
}

std::string GetDescRaw(uint64_t desc) {
    uint32_t code = (uint32_t)(desc >> 20);
    uint32_t idx  = (uint32_t)(desc & 0xFFFFF);
    if (code == 0) {
        // System strings have no name to fall back to anyway, so this is the
        // same lookup as GetDesc's — just trimmed.
        return Trim(GetSystem(idx));
    }
    const card_db::CardText* t = card_db::Text(code);
    if (t && idx < 16)
        return Trim(t->str[idx]);
    return "";
}

std::string GetHighlight(uint64_t desc) {
    uint32_t code = (uint32_t)(desc >> 20);
    uint32_t idx  = (uint32_t)(desc & 0xFFFFF);
    if (code == 0) return "";               // system strings have no per-card overlay
    auto it = hl_str_.find(code);
    if (it != hl_str_.end() && idx < 16 && !it->second[idx].empty())
        return it->second[idx];
    return "";
}

} // namespace kaidan::strings
