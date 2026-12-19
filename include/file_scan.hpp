#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// file_scan.hpp  —  one shared walk of expansions/ and repositories/.
//
// The card list, the strings files, the highlight overlays, the script index
// and the picture index all need to know what files sit under those two trees,
// and each used to walk them itself (about 50,000 entries for a player with a
// couple of repositories, five or six times over at start-up and on every
// reload). Get() walks once and hands the same list to all of them.
//
// Only the files someone reads are kept (card databases, highlight overlays,
// scripts, pictures, strings.conf), in the walk's own order, so every
// consumer's "first one found wins" rules come out exactly as before.
//
// The list is a snapshot. It is dropped a few seconds after it was taken
// (Trim, from the main loop), so it costs no memory once loading is over, and
// anything that knows the files changed calls Invalidate() so the next Get()
// walks again. Thread-safe: the card reload and the picture index build on
// worker threads.
// ─────────────────────────────────────────────────────────────────────────────
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace kaidan::file_scan {

enum class Kind : uint8_t {
    Cdb,          // *.cdb (any case), not a highlight overlay
    Highlight,    // kaidan-text-highlight.cdb (any case)
    Lua,          // *.lua (exactly, as the script index always matched)
    Image,        // *.png / *.jpg / *.jpeg / *.bmp (any case)
    StringsConf,  // a file named exactly "strings.conf"
};

struct Entry {
    // As the walk produced it, e.g. "repositories\\Foo\\script\\c1.lua". Points
    // into Tree::chars, so it lives exactly as long as the Tree it came from.
    std::string_view path;
    uint16_t    name_off;  // where the file name starts in `path`
    Kind        kind;
    int16_t     top;       // repositories: index into Tree::repo_folders; expansions: -1
    std::string Path() const { return std::string(path); }
    std::string Name() const { return std::string(path.substr(name_off)); }
};

struct Tree {
    // Every path, end to end, in ONE allocation. Tens of thousands of small
    // strings left the heap fragmented after the list was dropped (about 6 MB
    // stayed in use for good); one block is handed straight back.
    std::string chars;
    std::string exp_root;                   // ExpansionsDir() if it exists, else ""
    std::string repo_root;                  // "repositories" if it exists, else ""
    std::vector<Entry> exp;                 // files under exp_root, walk order
    std::vector<Entry> repo;                // files under repo_root, walk order
    std::vector<std::string> repo_folders;  // top-level folders of repo_root, walk order
    size_t seen = 0;                        // every entry the walk visited
    double ms   = 0.0;                      // how long the walk took
};

// The current snapshot, walking first if there is none (or it has expired).
std::shared_ptr<const Tree> Get();
// Files changed on disk: the next Get() walks again.
void Invalidate();
// Main loop: drop a snapshot that is older than a few seconds and unused.
void Trim();
// Per Tree::repo_folders: 1 when that repository is turned off (or pending
// delete). Asked once per folder rather than once per file. A file directly
// in repositories/ (top -1) belongs to no repository and is never off.
std::vector<char> DisabledFolders(const Tree& t);
inline bool IsOff(const std::vector<char>& dis, const Entry& e) {
    return e.top >= 0 && (size_t)e.top < dis.size() && dis[(size_t)e.top];
}

} // namespace kaidan::file_scan
