// ui/signature_rules.cpp: which cards have a cut-in of their own and what plays
// it. Read from, in this order:
//
//   cut-ins/*.cfg                       the player's own
//   repositories/<name>/cut-ins/*.cfg   each repository that is turned on, by name
//
// The first file that names a card has the whole say over it. How a file is
// written is explained in assets/cutins_example.cfg, which the game puts into
// cut-ins/ when that folder is not there yet.
#include "ui/signature_fx.hpp"
#include "net/repo_sync.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace kaidan { namespace engine { void DebugLog(const char* fmt, ...); } }

namespace kaidan::signature_fx {
namespace {
constexpr const char* kFolder  = "cut-ins";
constexpr const char* kExample = "assets/cutins_example.cfg";
constexpr uintmax_t   kMaxFile   = 256 * 1024;   // far more than anyone writes by hand
constexpr int         kMaxErrors = 20;           // of one reading: a file that is no config at all would fill the Console
constexpr int         kNoCutin   = -1;           // "cutin = none"

enum SummonBit : uint32_t { kNormal = 1, kTribute = 2, kFlip = 4, kSpecial = 8, kRitual = 16, kFusion = 32, kSynchro = 64, kXyz = 128, kPendulum = 256, kLink = 512 };
struct Rule {
    int      cutin = 0;
    Moment::Kind kind = Moment::Effect;
    std::vector<int> lines;      // e1, e3; none = any
    uint32_t summons = 0;        // SummonBit; 0 = any
    uint32_t from = 0;           // LOCATION_*; 0 = anywhere
};
using Rules = std::unordered_map<uint32_t, std::vector<Rule>>;      // by card; a card with no rules in it shows none
Rules g_rules;
std::unordered_map<uint32_t, int> g_mats;   // by card: the scene it has on the duel mat
std::unordered_map<uint32_t, std::string> g_from;   // by card: the repository whose file has the say, empty = the player's own
std::unordered_map<int, bool> g_drawn;      // by cut-in: is its picture there?

// A file as it was when it was last read.
struct Source {
    fs::path path;
    uintmax_t size = 0;
    fs::file_time_type time{};
    bool operator==(const Source& o) const { return size == o.size && time == o.time && path == o.path; }
};
std::vector<Source> g_read;
bool g_loaded = false;

struct Name { const char* name; uint32_t bit; };
constexpr Name kPlaces[] = { { "hand", 0x02 }, { "field", 0x0C }, { "monster zone", 0x04 }, { "spell zone", 0x08 }, { "graveyard", 0x10 }, { "gy", 0x10 },
                             { "banished", 0x20 }, { "deck", 0x01 }, { "extra deck", 0x40 } };
constexpr Name kSummons[] = { { "normal", kNormal }, { "tribute", kTribute }, { "flip", kFlip }, { "special", kSpecial }, { "ritual", kRitual }, { "fusion", kFusion },
                              { "synchro", kSynchro }, { "xyz", kXyz }, { "pendulum", kPendulum }, { "link", kLink } };

std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}
// Lower case, with one space between words.
std::string Plain(const std::string& s) {
    std::string o;
    for (char c : Trim(s)) {
        if (std::isspace((unsigned char)c)) { if (o.back() != ' ') o += ' '; }
        else o += (char)std::tolower((unsigned char)c);
    }
    return o;
}
std::vector<std::string> Split(const std::string& s) {
    std::vector<std::string> out;
    for (size_t a = 0; a <= s.size();) {
        const size_t b = std::min(s.find(',', a), s.size());
        out.push_back(Trim(s.substr(a, b - a)));
        a = b + 1;
    }
    return out;
}
template <size_t N> uint32_t Find(const Name (&list)[N], const std::string& s) {
    for (const Name& n : list) if (s == n.name) return n.bit;
    return 0;
}
// The number at the end of an effect's name: e1 is 1. 0 = it has none.
int LineOf(const std::string& s) {
    size_t a = s.size();
    while (a > 0 && std::isdigit((unsigned char)s[a - 1])) --a;
    const int n = a < s.size() && a > 0 && s.size() - a <= 3 ? std::atoi(s.c_str() + a) : 0;
    return n <= 255 ? n : 0;
}

// "effect e1 from hand, field". Returns what is wrong with it, or nothing.
std::string Read(const std::string& text, Rule& r) {
    if (text.empty()) return "nothing after \"plays =\"";
    std::string what = text, from;
    if (const size_t at = (" " + text + " ").find(" from "); at != std::string::npos) {
        what = Trim(text.substr(0, at)); from = Trim(text.substr(std::min(at + 4, text.size())));
        if (from.empty()) return "nothing after \"from\"";
        for (const std::string& p : Split(from)) {
            const uint32_t bit = Find(kPlaces, p);
            if (!bit) return "unknown place \"" + p + "\"";
            r.from |= bit;
        }
    }
    const size_t sp = what.find(' ');
    const std::string first = what.substr(0, sp), rest = sp == std::string::npos ? std::string() : what.substr(sp + 1);
    if (first == "card") { r.kind = Moment::Card; return rest.empty() ? "" : "\"" + rest + "\" after \"card\""; }
    if (first == "effect") {
        r.kind = Moment::Effect;
        if (!rest.empty()) for (const std::string& e : Split(rest)) {
            const int n = LineOf(e);
            if (!n) return "\"" + e + "\" is not an effect's name, like e1";
            r.lines.push_back(n);
        }
        return "";
    }
    if (first == "summon") {
        r.kind = Moment::Summon;
        if (!rest.empty()) for (const std::string& t : Split(rest)) {
            const uint32_t bit = Find(kSummons, t);
            if (!bit) return "unknown Summon \"" + t + "\"";
            r.summons |= bit;
        }
        return "";
    }
    return "\"" + first + "\" is not card, effect or summon";
}

uint32_t SummonOf(uint32_t type) {
    switch (type & 0xFF000000u) {
        case 0x11000000u: return kTribute;
        case 0x20000000u: return kFlip;
        case 0x43000000u: return kFusion;
        case 0x45000000u: return kRitual;
        case 0x46000000u: return kSynchro;
        case 0x49000000u: return kXyz;
        case 0x4A000000u: return kPendulum;
        case 0x4C000000u: return kLink;
        default:          return (type & 0x40000000u) ? kSpecial : kNormal;
    }
}

std::string Shown(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}

void AddFile(const fs::path& p, std::vector<Source>& out) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return;
    Source s;
    s.path = p;
    s.size = fs::file_size(p, ec);       if (ec) return;
    s.time = fs::last_write_time(p, ec); if (ec) return;
    out.push_back(std::move(s));
}
// What is directly in `dir`, by name.
std::vector<fs::path> List(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
        out.push_back(it->path());
    std::sort(out.begin(), out.end());
    return out;
}
void AddFolder(const fs::path& dir, std::vector<Source>& out) {
    for (const fs::path& p : List(dir)) {
        std::string ext = Shown(p.extension());
        for (char& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext == ".cfg") AddFile(p, out);
    }
}
bool TurnedOff(const fs::path& repo) {
    try { return net::repo_sync::PathInDisabledRepo(repo.string()); }
    catch (...) { return false; }        // a name the code page cannot spell: no list of ours can hold it
}
// Every file to read, the ones that come first in front. Only these few folders
// are looked at, never what else a repository holds.
std::vector<Source> Sources() {
    std::vector<Source> out;
    AddFolder(kFolder, out);
    for (const fs::path& repo : List("repositories"))
        if (!TurnedOff(repo)) AddFolder(repo / kFolder, out);
    return out;
}

// The first time, the player gets the folder with the explained example in it.
// Not again after that: a file they removed stays removed.
void MakeFolder() {
    std::error_code ec;
    if (fs::exists(kFolder, ec) || ec || !fs::exists(kExample, ec)) return;
    if (fs::create_directory(kFolder, ec)) fs::copy_file(kExample, fs::path(kFolder) / "cut-ins.cfg", ec);
}

struct Errors {
    int count = 0;
    void Say(const std::string& file, int line, const std::string& what) {
        if (++count > kMaxErrors) return;
        if (line) engine::DebugLog("[cut-ins] error in %s, line %d: %s", file.c_str(), line, what.c_str());
        else      engine::DebugLog("[cut-ins] error in %s: %s", file.c_str(), what.c_str());
    }
};

// A card's ID: digits and nothing else. 0 = it is not one.
uint32_t IdOf(const std::string& s) {
    if (s.empty() || s.size() > 10 || !std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) return 0;
    const unsigned long long n = std::strtoull(s.c_str(), nullptr, 10);
    return n <= 0xFFFFFFFFull ? (uint32_t)n : 0;
}

// Adds what one file says to `rules`, leaving out the cards an earlier file has.
// False = it could not be opened just now.
bool ReadFile(const Source& src, Rules& rules, std::unordered_map<uint32_t, int>& mats, std::unordered_map<uint32_t, std::string>& from, Errors& errors) {
    const std::string name = Shown(src.path);
    if (src.size > kMaxFile) { errors.Say(name, 0, "it is too big to be a list of cut-ins"); return true; }
    std::ifstream f(src.path, std::ios::binary);
    if (!f) return false;
    std::string text((size_t)src.size, '\0');
    f.read(text.data(), (std::streamsize)text.size());
    text.resize((size_t)f.gcount());
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);                // Notepad's mark at the start of a file
    if (text.compare(0, 2, "\xFF\xFE") == 0 || text.compare(0, 2, "\xFE\xFF") == 0) { errors.Say(name, 0, "save it as UTF-8, not UTF-16"); return true; }

    const fs::path folder = src.path.parent_path().parent_path();      // repositories/<name>, or nothing
    std::unordered_map<uint32_t, bool> mine;      // the cards this file names: does it have the say?
    std::vector<Rule>* card = nullptr;            // the card the lines are about
    enum class Skip { No, Card, Plays } skip = Skip::No;      // lines passed over in silence: the reason was already given
    uint32_t about = 0;
    int cutin = 0, n = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        const std::string raw = text.substr(at, end - at);
        at = end + 1; ++n;
        const std::string line = Plain(raw.substr(0, raw.find('#')));
        if (line.empty()) continue;
        if (line[0] == '[') {
            card = nullptr; cutin = 0; skip = Skip::Card;
            const uint32_t code = line.back() == ']' ? IdOf(Trim(line.substr(1, line.size() - 2))) : 0;
            if (!code) { errors.Say(name, n, "a card's ID goes in brackets, like [900800]"); continue; }
            const auto [it, first] = mine.try_emplace(code, false);
            if (first) {
                it->second = rules.try_emplace(code).second;
                if (it->second) from[code] = Shown(folder.filename());
                else engine::DebugLog("[cut-ins] %u in %s is not used: a file before it has that card", code, name.c_str());
            }
            if (it->second) { card = &rules[code]; about = code; skip = Skip::No; }
            continue;
        }
        if (skip == Skip::Card) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) { errors.Say(name, n, "expected \"cutin = ...\" or \"plays = ...\""); continue; }
        const std::string key = Trim(line.substr(0, eq)), value = Trim(line.substr(eq + 1));
        if (key != "cutin" && key != "plays" && key != "mat") errors.Say(name, n, "\"" + key + "\" is not cutin, plays or mat");
        else if (!card) errors.Say(name, n, "it is under no card's ID");
        else if (key == "mat") {                              // a Field Spell's scene on the duel mat
            const int scene = Named(value.c_str());
            if (HasMat(scene)) mats[about] = scene;
            else errors.Say(name, n, "nothing called \"" + value + "\" lives on the mat");
        } else if (key == "cutin") {
            cutin = value == "none" ? kNoCutin : Named(value.c_str());
            skip = cutin ? Skip::No : Skip::Plays;
            if (!cutin) errors.Say(name, n, "there is no cut-in called \"" + value + "\"");
        } else if (skip != Skip::Plays) {
            Rule r;
            r.cutin = cutin;
            const std::string wrong = cutin ? Read(value, r) : "its \"cutin = ...\" line has to come first";
            if (!wrong.empty()) errors.Say(name, n, wrong);
            else if (cutin != kNoCutin) card->push_back(std::move(r));
        }
    }
    return true;
}
} // namespace

std::string PictureFile(const std::string& name) {
    std::error_code ec;
    const fs::path file = name + ".png";                      // "cut-ins/geas.png"
    if (fs::is_regular_file(file, ec)) return file.generic_string();
    for (const fs::path& repo : List("repositories")) {
        if (!fs::is_regular_file(repo / file, ec) || TurnedOff(repo)) continue;
        try { return (repo / file).generic_string(); } catch (...) {}
    }
    return "";
}

void LoadRules() {
    MakeFolder();
    g_drawn.clear();                                          // looked for again: a sync may have brought it
    std::vector<Source> now = Sources();
    if (g_loaded && now == g_read) return;
    Rules rules;
    std::unordered_map<uint32_t, int> mats;
    std::unordered_map<uint32_t, std::string> from;
    Errors errors;
    bool all = true;
    for (const Source& s : now)
        if (!ReadFile(s, rules, mats, from, errors)) { all = false; engine::DebugLog("[cut-ins] %s could not be opened just now", Shown(s.path).c_str()); }
    if (errors.count > kMaxErrors) engine::DebugLog("[cut-ins] and %d more errors", errors.count - kMaxErrors);
    engine::DebugLog("[cut-ins] read %zu cards from %zu files", rules.size(), now.size());
    g_rules.swap(rules);
    g_mats.swap(mats);
    g_from.swap(from);
    g_read.swap(now);
    g_loaded = all;      // one that was busy (being saved or synced) is tried again next time
}

std::vector<Listed> AllListed() {
    std::vector<Listed> out;
    for (const auto& [code, card] : g_rules)
        for (const Rule& r : card) {
            const std::string name = NameOf(r.cutin);
            if (std::any_of(out.begin(), out.end(), [&](const Listed& l) { return l.code == code && l.cutin == name; })) continue;
            const auto [it, first] = g_drawn.try_emplace(r.cutin, false);
            if (first) it->second = !PictureFile(Picture(r.cutin)).empty();
            if (it->second) out.push_back({ code, name, g_from[code] });
        }
    std::sort(out.begin(), out.end(), [](const Listed& a, const Listed& b) { return a.code != b.code ? a.code < b.code : a.cutin < b.cutin; });
    return out;
}

int For(const Moment& m) {
    const auto card = g_rules.find(m.code);
    if (card == g_rules.end()) return 0;
    for (const Rule& r : card->second) {
        if (r.from && !(r.from & m.from)) continue;
        bool yes = false;
        switch (r.kind) {
            case Moment::Card:   yes = m.kind == Moment::Card; break;
            case Moment::Summon: yes = m.kind == Moment::Summon && (!r.summons || (r.summons & SummonOf(m.summon))); break;
            case Moment::Effect:
                // A Spell or Trap's own activation is an effect line of its script too, when it is asked for by name.
                if (r.lines.empty()) yes = m.kind == Moment::Effect;
                else if (m.kind != Moment::Summon) for (int l : r.lines) yes |= l == m.line;
                break;
        }
        if (!yes) continue;
        const auto [it, first] = g_drawn.try_emplace(r.cutin, false);
        if (first && !(it->second = !PictureFile(Picture(r.cutin)).empty()))
            engine::DebugLog("[cut-ins] %s.png is in no cut-ins folder: the usual one plays", Picture(r.cutin));
        return it->second ? r.cutin : 0;
    }
    return 0;
}

int MatFor(uint32_t code) {
    const auto it = g_mats.find(code);
    if (it == g_mats.end()) return 0;
    const auto [d, first] = g_drawn.try_emplace(it->second, false);
    if (first && !(d->second = !PictureFile(Picture(it->second)).empty()))
        engine::DebugLog("[cut-ins] %s.png is in no cut-ins folder: its artwork lies on the mat", Picture(it->second));
    return d->second ? it->second : 0;
}

void WarmFor(uint32_t code) {
    if (const auto card = g_rules.find(code); card != g_rules.end())
        for (const Rule& r : card->second) Warm(r.cutin);
    if (const int scene = MatFor(code)) Warm(scene);
}
} // namespace kaidan::signature_fx
