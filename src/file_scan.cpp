// file_scan.cpp  —  see file_scan.hpp.

#include "file_scan.hpp"
#include "card_db.hpp"   // ExpansionsDir()
#include "net/repo_sync.hpp"

#include <chrono>
#include <cctype>
#include <filesystem>
#include <mutex>

namespace fs = std::filesystem;

namespace kaidan::engine { void DebugLog(const char* fmt, ...); }

namespace kaidan::file_scan {

namespace {

// Long enough for every start-up consumer (and a reload's card, strings,
// script and picture passes) to share one walk; short enough that the list
// is not kept around once loading is over.
constexpr double kKeepSec = 20.0;

std::mutex                  g_build_mtx;   // one walk at a time
std::mutex                  g_mtx;         // the cache below; held briefly
std::shared_ptr<const Tree> g_tree;
uint64_t                    g_epoch = 0;        // bumped by Invalidate
uint64_t                    g_tree_epoch = 0;   // the epoch g_tree was walked in
std::chrono::steady_clock::time_point g_built;

bool IEquals(const std::string& a, const char* b) {
    size_t i = 0;
    for (; i < a.size() && b[i]; ++i)
        if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
    return i == a.size() && !b[i];
}

// Which consumer cares about this file, if any. The matching rules are each
// consumer's own, unchanged: card databases and pictures by extension in any
// case, scripts by an exact ".lua", strings files by their exact name.
bool Classify(const std::string& name, Kind& out) {
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0) return false;
    const std::string ext = name.substr(dot);
    if (IEquals(ext, ".cdb")) {
        out = IEquals(name, "kaidan-text-highlight.cdb") ? Kind::Highlight : Kind::Cdb;
        return true;
    }
    if (ext == ".lua") { out = Kind::Lua; return true; }
    if (IEquals(ext, ".png") || IEquals(ext, ".jpg") || IEquals(ext, ".jpeg") || IEquals(ext, ".bmp")) {
        out = Kind::Image; return true;
    }
    if (name == "strings.conf") { out = Kind::StringsConf; return true; }
    return false;
}

// Paths are appended to `chars` and their (offset, length) kept in `spans`;
// the string_views are made once the buffer has stopped growing.
struct Sink {
    std::vector<Entry>& out;
    std::string& chars;
    std::vector<std::pair<uint32_t, uint32_t>>& spans;
    size_t& seen;
    int errors = 0;
};

// One file, if a consumer wants it. path::string() THROWS for a name the
// Windows code page cannot spell (a Japanese-named picture, say); such a file
// could not be opened by the narrow-string loaders anyway, so it is skipped
// and counted rather than allowed to end the walk — or, on a worker thread,
// the game.
void AddFile(const fs::directory_entry& e, int16_t top, Sink& s) {
    try {
        std::error_code tec;
        if (!e.is_regular_file(tec)) return;
        const std::string name = e.path().filename().string();
        Kind k;
        if (!Classify(name, k)) return;
        const std::string full = e.path().string();
        Entry en;
        en.name_off = (uint16_t)(full.size() - name.size());
        en.kind = k;
        en.top = top;
        s.spans.emplace_back((uint32_t)s.chars.size(), (uint32_t)full.size());
        s.chars += full;
        s.out.push_back(en);
    } catch (...) {
        ++s.errors;
    }
}

// Everything under `root`. An error the iterator cannot step past (a path
// longer than Windows allows, an I/O error) ends THIS subtree only — which is
// why each repository is walked on its own below: one broken folder costs that
// repository's remaining files, never every repository after it.
void WalkTree(const fs::path& root, int16_t top, Sink& s) {
    std::error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    if (ec) { ++s.errors; return; }
    const fs::recursive_directory_iterator end;
    while (it != end) {
        ++s.seen;
        AddFile(*it, top, s);
        it.increment(ec);
        if (ec) { ++s.errors; break; }
    }
}

// repositories/: each top-level folder is one repository, walked separately
// (and opened even when it is a junction or link, as the card loader always
// did); a file sitting directly in repositories/ belongs to none (top -1).
void WalkRepos(const std::string& root, std::vector<std::string>& tops, Sink& s) {
    std::error_code ec;
    fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    if (ec) { ++s.errors; return; }
    const fs::directory_iterator end;
    while (it != end) {
        ++s.seen;
        const fs::directory_entry& e = *it;
        std::error_code tec;
        if (e.is_directory(tec)) {
            try {
                tops.push_back(e.path().filename().string());
                WalkTree(e.path(), (int16_t)(tops.size() - 1), s);
            } catch (...) {
                ++s.errors;   // a folder name the code page cannot spell
            }
        } else {
            AddFile(e, -1, s);
        }
        it.increment(ec);
        if (ec) { ++s.errors; break; }
    }
}

std::shared_ptr<const Tree> Build() {
    const auto t0 = std::chrono::steady_clock::now();
    auto t = std::make_shared<Tree>();
    std::error_code ec;
    if (fs::is_directory(card_db::ExpansionsDir(), ec)) t->exp_root = card_db::ExpansionsDir();
    if (fs::is_directory("repositories", ec))           t->repo_root = "repositories";
    std::vector<std::pair<uint32_t, uint32_t>> exp_spans, repo_spans;
    int errors = 0;
    if (!t->exp_root.empty()) {
        Sink s{t->exp, t->chars, exp_spans, t->seen};
        WalkTree(t->exp_root, -1, s);
        errors += s.errors;
    }
    if (!t->repo_root.empty()) {
        Sink s{t->repo, t->chars, repo_spans, t->seen};
        WalkRepos(t->repo_root, t->repo_folders, s);
        errors += s.errors;
    }
    if (errors)
        engine::DebugLog("[files] %d file(s) or folder(s) could not be read and were skipped\n", errors);
    t->chars.shrink_to_fit();   // final size: the views below never move
    t->exp.shrink_to_fit();
    t->repo.shrink_to_fit();
    for (size_t i = 0; i < t->exp.size(); ++i)
        t->exp[i].path = std::string_view(t->chars.data() + exp_spans[i].first, exp_spans[i].second);
    for (size_t i = 0; i < t->repo.size(); ++i)
        t->repo[i].path = std::string_view(t->chars.data() + repo_spans[i].first, repo_spans[i].second);
    t->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    engine::DebugLog("[files] one walk: %zu entries, %zu kept (%.1f MB of paths), in %.1f ms\n",
                     t->seen, t->exp.size() + t->repo.size(), t->chars.size() / 1048576.0, t->ms);
    return t;
}

double AgeSec() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_built).count();
}

} // namespace

std::shared_ptr<const Tree> Get() {
    // Builders queue on g_build_mtx, so two threads asking at once (the card
    // reload and the picture index) share one walk, not two. The cache itself
    // (g_mtx) is only ever held for a moment, never across a walk, so the
    // main loop's Trim and an Invalidate cannot stall a frame behind a walk
    // running on a worker.
    std::lock_guard<std::mutex> build(g_build_mtx);
    uint64_t epoch;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        if (g_tree && g_tree_epoch == g_epoch && AgeSec() <= kKeepSec) return g_tree;
        epoch = g_epoch;
    }
    std::shared_ptr<const Tree> t = Build();
    std::lock_guard<std::mutex> lk(g_mtx);
    // Invalidated while walking: this caller still gets the walk it asked
    // for, and the next Get() walks again.
    g_tree       = t;
    g_tree_epoch = epoch;
    g_built      = std::chrono::steady_clock::now();
    return t;
}

void Invalidate() {
    std::lock_guard<std::mutex> lk(g_mtx);
    ++g_epoch;
    g_tree.reset();
}

void Trim() {
    std::lock_guard<std::mutex> lk(g_mtx);
    // use_count 1: only this cache holds it, nobody is reading it right now.
    if (g_tree && g_tree.use_count() == 1 && AgeSec() > kKeepSec) {
        g_tree.reset();
        engine::DebugLog("[files] file list released\n");
    }
}

std::vector<char> DisabledFolders(const Tree& t) {
    std::vector<char> dis(t.repo_folders.size(), 0);
    for (size_t i = 0; i < dis.size(); ++i)
        dis[i] = net::repo_sync::PathInDisabledRepo((fs::path(t.repo_root) / t.repo_folders[i]).string()) ? 1 : 0;
    return dis;
}

} // namespace kaidan::file_scan
