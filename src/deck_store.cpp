// ─────────────────────────────────────────────────────────────────────────────
// deck_store.cpp
// ─────────────────────────────────────────────────────────────────────────────

#include "deck_store.hpp"

#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cctype>
#include <cstdio>

namespace fs = std::filesystem;

namespace kaidan::deck_store {

const char* Dir() { return "decks"; }

static void EnsureDir() {
    std::error_code ec;
    fs::create_directories(Dir(), ec);
}

// Strip leading/trailing whitespace.
static std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::vector<std::string> List() {
    std::vector<std::string> names;
    std::error_code ec;
    if (!fs::exists(Dir(), ec)) return names;

    for (auto& entry : fs::directory_iterator(Dir(), ec)) {
        if (ec) break;
        if (!entry.is_regular_file()) continue;
        auto p = entry.path();
        if (p.extension() == ".ydk")
            names.push_back(p.stem().string());
    }
    std::sort(names.begin(), names.end());
    return names;
}

// Bumped by every write below. See Revision() in the header.
static uint32_t g_revision = 0;
uint32_t Revision() { return g_revision; }

bool Save(const DeckData& deck, const std::string& author) {
    ++g_revision;
    EnsureDir();
    fs::path path = fs::path(Dir()) / (deck.name + ".ydk");

    std::ofstream f(path, std::ios::out | std::ios::trunc);
    if (!f.is_open()) return false;

    f << "#created by " << author << "\n";
    f << "#main\n";
    for (uint32_t id : deck.main)  f << id << "\n";
    f << "#extra\n";
    for (uint32_t id : deck.extra) f << id << "\n";
    f << "!side\n";
    for (uint32_t id : deck.side)  f << id << "\n";
    // Foils last, as comments: "#foil <m|e|s> <index> <key>". EDOPro and every
    // other .ydk reader treat a # line they do not know as a comment.
    const std::vector<std::string>* fl[3] = { &deck.main_foil, &deck.extra_foil, &deck.side_foil };
    const char sec[3] = { 'm', 'e', 's' };
    for (int s = 0; s < 3; ++s)
        for (size_t i = 0; i < fl[s]->size(); ++i)
            if (!(*fl[s])[i].empty()) f << "#foil " << sec[s] << " " << i << " " << (*fl[s])[i] << "\n";

    return f.good();
}

bool Load(const std::string& name, DeckData& out) {
    fs::path path = fs::path(Dir()) / (name + ".ydk");
    std::ifstream f(path);
    if (!f.is_open()) return false;

    out = DeckData{};
    out.name = name;

    enum Section { NONE, MAIN, EXTRA, SIDE } sec = NONE;
    std::string line;
    while (std::getline(f, line)) {
        std::string t = Trim(line);
        if (t.empty()) continue;

        // Section markers
        if (t[0] == '#' || t[0] == '!') {
            if (t == "#main")       sec = MAIN;
            else if (t == "#extra") sec = EXTRA;
            else if (t == "!side")  sec = SIDE;
            else if (t.rfind("#foil ", 0) == 0) {
                // "#foil <m|e|s> <index> <key>"
                char which = 0; unsigned long idx = 0; char key[64] = {};
                if (std::sscanf(t.c_str() + 6, " %c %lu %63s", &which, &idx, key) == 3 && idx < 4096) {
                    std::vector<std::string>* dst = which == 'm' ? &out.main_foil
                                                  : which == 'e' ? &out.extra_foil
                                                  : which == 's' ? &out.side_foil : nullptr;
                    if (dst) {
                        if (dst->size() <= idx) dst->resize(idx + 1);
                        (*dst)[idx] = key;
                    }
                }
            }
            // "#created by ..." and any other comment: ignore
            continue;
        }

        // Card id line — must be all digits
        bool numeric = !t.empty() &&
            std::all_of(t.begin(), t.end(), [](unsigned char c){ return std::isdigit(c); });
        if (!numeric) continue;

        // strtoul, not stoul. The check above proves the line is all DIGITS, not
        // that it fits in an unsigned long — and std::stoul throws out_of_range on
        // a digit string that is too long. There is no try/catch in this file and
        // no handler in main(), so one hand-edited, truncated or corrupted .ydk
        // line like "99999999999999999999" reached std::terminate and killed the
        // game outright, with no message (the Windows build has no console).
        // prefs.cpp already wraps its std::stoi for exactly this reason.
        // Round 223. strtoul saturates at ULONG_MAX instead of throwing; an id
        // that large is not a real card, so the row is skipped rather than
        // silently truncated into a DIFFERENT card's passcode.
        errno = 0;
        const unsigned long raw = std::strtoul(t.c_str(), nullptr, 10);
        if (errno == ERANGE || raw > 0xFFFFFFFFul) continue;
        uint32_t id = static_cast<uint32_t>(raw);
        switch (sec) {
            case MAIN:  out.main.push_back(id);  break;
            case EXTRA: out.extra.push_back(id); break;
            case SIDE:  out.side.push_back(id);  break;
            default: break;
        }
    }
    return true;
}

bool Delete(const std::string& name) {
    ++g_revision;
    fs::path path = fs::path(Dir()) / (name + ".ydk");
    std::error_code ec;
    return fs::remove(path, ec);
}

// ── Last-open-deck memory ────────────────────────────────────────────────────
static fs::path LastDeckFile() { return fs::path(Dir()) / ".lastdeck"; }

void SetLastDeck(const std::string& name) {
    ++g_revision;
    EnsureDir();
    std::ofstream f(LastDeckFile(), std::ios::out | std::ios::trunc);
    if (f.is_open()) f << name;
}

std::string GetLastDeck() {
    std::ifstream f(LastDeckFile());
    if (!f.is_open()) return "";
    std::string name;
    std::getline(f, name);
    return Trim(name);
}

} // namespace kaidan::deck_store
