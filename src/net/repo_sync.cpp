#include "net/repo_sync.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>
#include <chrono>
#include <mutex>
#include <atomic>
#include <filesystem>
#include <algorithm>
#include <cctype>
#include <map>
#include <sqlite3.h>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
  #include <winhttp.h>
  #include <bcrypt.h>
  #pragma comment(lib, "winhttp.lib")
  #pragma comment(lib, "bcrypt.lib")
#endif

namespace fs = std::filesystem;

namespace kaidan::net::repo_sync {

// ── Live progress (see SyncProgress) ─────────────────────────────────────────
static std::mutex            g_prog_mtx;
static std::vector<Progress> g_prog;
template <class F> static void WithProg(const std::string& folder, F&& f) {
    std::lock_guard<std::mutex> lk(g_prog_mtx);
    for (auto& p : g_prog) if (p.folder == folder) { f(p); return; }
}
std::vector<Progress> SyncProgress() {
    std::lock_guard<std::mutex> lk(g_prog_mtx);
    return g_prog;
}

// ── Config: repositories/sync.cfg, one line per repo ─────────────────────────
// Format: owner|repo|branch|folder   (blank lines and lines starting with '#'
// are ignored, so the file can carry comments).
static fs::path ConfigPath() { return fs::path("repositories") / "sync.cfg"; }

std::vector<RepoConfig> LoadConfig() {
    std::vector<RepoConfig> out;
    std::ifstream f(ConfigPath());
    if (!f.is_open()) return out;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> parts;
        size_t start = 0;
        while (true) {
            size_t bar = line.find('|', start);
            parts.push_back(line.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
            if (bar == std::string::npos) break;
            start = bar + 1;
        }
        if (parts.size() < 4) continue;
        RepoConfig rc;
        rc.owner = parts[0]; rc.repo = parts[1]; rc.branch = parts[2]; rc.folder = parts[3];
        for (size_t k = 4; k < parts.size(); ++k) {
            if (parts[k] == "off")      rc.enabled = false;
            if (parts[k] == "noupdate") rc.auto_update = false;
        }
        if (rc.owner.empty() || rc.repo.empty() || rc.folder.empty()) continue;
        if (rc.branch.empty()) rc.branch = "main";
        out.push_back(std::move(rc));
    }
    return out;
}

// ── Which folders are turned off (cached; loaders ask from worker threads) ───
static std::mutex             g_dis_mtx;
static bool                   g_dis_loaded = false;
static std::vector<std::string> g_dis_folders;     // lower-case
static std::vector<std::string> g_dis_cdbs;        // lower-case "folder/rel/path.cdb"
static std::atomic<bool>      g_reload_req{false};

// One switched-off .cdb: "!cdb|<folder>|<path relative to the folder>".
struct CdbOff { std::string folder, rel; };

static std::string LowerStr(std::string s) {
    for (auto& ch : s) ch = (char)std::tolower((unsigned char)ch);
    return s;
}
static void InvalidateDisabledCache() {
    std::lock_guard<std::mutex> lk(g_dis_mtx);
    g_dis_loaded = false;
}

// Folders of repositories that were REMOVED from the list while turned off, with
// their files kept. They are no longer synced, but the player switched them off
// and removing them from the list must not switch them back on — every loader
// walks every folder under repositories/. Stored in sync.cfg as "!off|<folder>"
// lines, which LoadConfig skips (fewer than four fields).
static std::vector<std::string> LoadOrphanOff() {
    std::vector<std::string> out;
    std::ifstream f(ConfigPath());
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("!off|", 0) == 0 && line.size() > 5) out.push_back(line.substr(5));
    }
    return out;
}

// '/' separators, so a path written on one machine matches on another.
static std::string SlashPath(std::string s) {
    for (auto& ch : s) if (ch == '\\') ch = '/';
    return s;
}

// Folders the player DELETED but Windows would not fully remove (a file was
// open at the time). "!del|<folder>": never loaded, and deleted again at the
// next start-up (RetryPendingDeletes), before anything has opened them.
static std::vector<std::string> LoadDelPending() {
    std::vector<std::string> out;
    std::ifstream f(ConfigPath());
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("!del|", 0) == 0 && line.size() > 5) out.push_back(line.substr(5));
    }
    return out;
}

static std::vector<CdbOff> LoadCdbOff() {
    std::vector<CdbOff> out;
    std::ifstream f(ConfigPath());
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("!cdb|", 0) != 0) continue;
        const size_t bar = line.find('|', 5);
        if (bar == std::string::npos || bar == 5 || bar + 1 >= line.size()) continue;
        out.push_back({ line.substr(5, bar - 5), SlashPath(line.substr(bar + 1)) });
    }
    return out;
}

static void SaveConfig(const std::vector<RepoConfig>& repos,
                       const std::vector<std::string>* orphans_in = nullptr,
                       const std::vector<CdbOff>* cdbs_in = nullptr,
                       const std::vector<std::string>* dels_in = nullptr) {
    fs::create_directories("repositories");
    // Read the orphan list BEFORE the file is truncated. A folder that is in the
    // list again, or no longer on disk, stops being an orphan.
    std::vector<std::string> orphans = orphans_in ? *orphans_in : LoadOrphanOff();
    // Same for the switched-off databases: kept while their folder is on disk.
    std::vector<CdbOff> cdbs = cdbs_in ? *cdbs_in : LoadCdbOff();
    // And the deletes still pending: kept until the folder is really gone.
    std::vector<std::string> dels = dels_in ? *dels_in : LoadDelPending();
    {
        std::error_code ec;
        orphans.erase(std::remove_if(orphans.begin(), orphans.end(), [&](const std::string& o) {
            for (const auto& r : repos) if (LowerStr(r.folder) == LowerStr(o)) return true;
            return !fs::exists(fs::path("repositories") / o, ec);
        }), orphans.end());
        dels.erase(std::remove_if(dels.begin(), dels.end(), [&](const std::string& d) {
            for (const auto& r : repos) if (LowerStr(r.folder) == LowerStr(d)) return true;
            return !fs::exists(fs::path("repositories") / d, ec);
        }), dels.end());
        cdbs.erase(std::remove_if(cdbs.begin(), cdbs.end(), [&](const CdbOff& c) {
            return !fs::exists(fs::path("repositories") / c.folder, ec);
        }), cdbs.end());
    }
    {
        std::ofstream f(ConfigPath(), std::ios::trunc);
        if (!f.is_open()) return;
        f << "# Friend / community card repositories, auto-synced from GitHub.\n";
        f << "# Format: owner|repo|branch|folder\n";
        f << "# A fifth field \"off\" means the repository is kept but not loaded.\n";
        f << "# \"noupdate\" (after the folder, or after \"off\") means it is never auto-updated.\n";
        f << "# \"!off|folder\" is a removed repository whose files were kept, still off.\n";
        f << "# \"!cdb|folder|path\" is one card database inside a repository, switched off.\n";
        for (auto& r : repos) {
            f << r.owner << "|" << r.repo << "|" << r.branch << "|" << r.folder;
            if (!r.enabled) f << "|off";
            if (!r.auto_update) f << "|noupdate";
            f << "\n";
        }
        for (const auto& o : orphans) f << "!off|" << o << "\n";
        for (const auto& c : cdbs) f << "!cdb|" << c.folder << "|" << c.rel << "\n";
        for (const auto& d : dels) f << "!del|" << d << "\n";
    }   // closed (and flushed) BEFORE the cache is dropped: a loader thread that
        // re-reads it the moment the cache is invalid must see the whole file
    InvalidateDisabledCache();
}

// owner / repo names as GitHub allows them; also keeps them safe in a URL.
static bool RepoNameOk(const std::string& p) {
    if (p.empty() || p.size() > 100 || p == "." || p == "..") return false;
    for (unsigned char ch : p)
        if (!(std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.')) return false;
    return true;
}

bool ParseRepoInput(const std::string& text, RepoConfig& out, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    std::string t;
    for (char c : text) if (c != ' ' && c != '\t' && c != '\r' && c != '\n') t += c;
    if (t.empty()) return fail("Paste a GitHub link or type owner/repo.");
    // Strip a scheme and the host if it is a link.
    for (const char* pre : { "https://", "http://" })
        if (t.rfind(pre, 0) == 0) { t = t.substr(std::strlen(pre)); break; }
    if (t.rfind("www.", 0) == 0) t = t.substr(4);
    if (t.rfind("github.com/", 0) == 0) t = t.substr(11);
    else if (t.find('.') != std::string::npos && t.find('/') != std::string::npos &&
             t.find('.') < t.find('/'))
        return fail("Only GitHub repositories can be synced.");
    // owner / repo [ / tree / branch ]
    std::vector<std::string> parts;
    size_t st = 0;
    while (st <= t.size()) {
        size_t sl = t.find('/', st);
        if (sl == std::string::npos) sl = t.size();
        if (sl > st) parts.push_back(t.substr(st, sl - st));
        st = sl + 1;
    }
    if (parts.size() < 2) return fail("Use the form owner/repo, or paste the repository's GitHub link.");
    RepoConfig rc;
    rc.owner = parts[0];
    rc.repo  = parts[1];
    if (rc.repo.size() > 4 && rc.repo.compare(rc.repo.size() - 4, 4, ".git") == 0)
        rc.repo.resize(rc.repo.size() - 4);
    rc.branch = (parts.size() >= 4 && parts[2] == "tree") ? parts[3] : "main";
    if (!RepoNameOk(rc.owner) || !RepoNameOk(rc.repo))
        return fail("That owner or repository name has characters GitHub does not use.");
    if (!RepoNameOk(rc.branch)) return fail("That branch name cannot be synced.");
    auto repos = LoadConfig();
    for (auto& r : repos)
        if (r.owner == rc.owner && r.repo == rc.repo) return fail("That repository is already in the list.");
    // Folder: the repository's name, lower case, made unique.
    std::string base;
    for (unsigned char ch : rc.repo) base += (char)std::tolower(ch);
    std::string folder = base;
    for (int n = 2; ; ++n) {
        bool taken = false;
        for (auto& r : repos) if (r.folder == folder) { taken = true; break; }
        std::error_code ec;
        if (!taken && !fs::exists(fs::path("repositories") / folder, ec)) break;
        folder = base + "-" + std::to_string(n);
        if (n > 500) return fail("Could not find a free folder name for it.");
    }
    rc.folder = folder;
    out = rc;
    return true;
}

bool RemoveRepo(const std::string& folder, bool delete_files) {
    auto repos = LoadConfig();
    const size_t before = repos.size();
    bool was_off = false;
    for (const auto& r : repos) if (r.folder == folder && !r.enabled) was_off = true;
    repos.erase(std::remove_if(repos.begin(), repos.end(),
                               [&](const RepoConfig& r) { return r.folder == folder; }),
                repos.end());
    if (repos.size() == before) return false;
    // Delete only a folder name that is safe AND exactly itself on Windows: a
    // trailing dot or space is stripped by the file system, so "foo." would
    // remove "foo" — which can be another repository's folder.
    const bool safe_name = RepoNameOk(folder) && folder.back() != '.' && folder.back() != ' ';
    if (delete_files && safe_name) {
        // Its switched-off databases go with its files.
        std::vector<CdbOff> cdbs = LoadCdbOff();
        cdbs.erase(std::remove_if(cdbs.begin(), cdbs.end(), [&](const CdbOff& c) {
            return LowerStr(c.folder) == LowerStr(folder);
        }), cdbs.end());
        SaveConfig(repos, nullptr, &cdbs);
        std::error_code ec;
        const fs::path dir = fs::path("repositories") / folder;
        fs::remove_all(dir, ec);
        // Windows refuses to delete a file something has open (a card load
        // reading its .cdb, an antivirus scan), and remove_all stops part-way.
        // What is left is in no list, so every loader would pick it up as a
        // fresh, switched-ON source. Mark it as a pending delete instead: never
        // loaded, deleted again at the next start-up (RetryPendingDeletes), and
        // the mark goes by itself once the folder is finally gone.
        std::error_code xec;
        if (fs::exists(dir, xec)) {
            std::vector<std::string> dels = LoadDelPending();
            dels.push_back(folder);
            SaveConfig(repos, nullptr, &cdbs, &dels);
        }
    } else {
        // Files kept. A repository the player had turned OFF stays off.
        std::vector<std::string> orphans = LoadOrphanOff();
        if (was_off) orphans.push_back(folder);
        SaveConfig(repos, &orphans);
    }
    RequestReload();
    return true;
}

bool SetRepoAutoUpdate(const std::string& folder, bool on) {
    auto repos = LoadConfig();
    bool found = false;
    for (auto& r : repos) if (r.folder == folder) { r.auto_update = on; found = true; }
    if (!found) return false;
    SaveConfig(repos);
    return true;
}

bool SetRepoEnabled(const std::string& folder, bool on) {
    auto repos = LoadConfig();
    bool found = false;
    for (auto& r : repos) if (r.folder == folder) { r.enabled = on; found = true; }
    if (!found) return false;
    SaveConfig(repos);
    RequestReload();
    return true;
}

// Fills both caches from sync.cfg. Caller holds g_dis_mtx.
static void EnsureDisabledCacheLocked() {
    if (g_dis_loaded) return;
    g_dis_folders.clear();
    g_dis_cdbs.clear();
    for (const auto& r : LoadConfig())
        if (!r.enabled) g_dis_folders.push_back(LowerStr(r.folder));
    for (const auto& o : LoadOrphanOff()) g_dis_folders.push_back(LowerStr(o));
    for (const auto& d : LoadDelPending()) g_dis_folders.push_back(LowerStr(d));
    for (const auto& c : LoadCdbOff()) g_dis_cdbs.push_back(LowerStr(c.folder + "/" + c.rel));
    g_dis_loaded = true;
}

void RetryPendingDeletes() {
    const auto dels = LoadDelPending();
    if (dels.empty()) return;
    for (const auto& d : dels) {
        // The same name rules RemoveRepo deletes under — never a path that
        // could resolve to another repository's folder.
        if (!RepoNameOk(d) || d.back() == '.' || d.back() == ' ') continue;
        std::error_code ec;
        fs::remove_all(fs::path("repositories") / d, ec);
    }
    SaveConfig(LoadConfig());   // drops the marks of folders that are now gone
}

std::vector<std::string> RepoCdbFiles(const std::string& folder) {
    std::vector<std::string> out;
    if (folder.empty() || folder == "." || folder == "..") return out;
    const fs::path root = fs::path("repositories") / folder;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return out;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const fs::path& p = it->path();
        if (LowerStr(p.extension().string()) != ".cdb") continue;
        if (LowerStr(p.filename().string()) == "kaidan-text-highlight.cdb") continue;
        out.push_back(SlashPath(p.lexically_relative(root).generic_string()));
        if (out.size() >= 500) break;   // a runaway tree is not a card set
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return LowerStr(a) < LowerStr(b);
    });
    return out;
}

bool CdbEnabled(const std::string& folder, const std::string& rel) {
    const std::string key = LowerStr(folder + "/" + SlashPath(rel));
    std::lock_guard<std::mutex> lk(g_dis_mtx);
    EnsureDisabledCacheLocked();
    return std::find(g_dis_cdbs.begin(), g_dis_cdbs.end(), key) == g_dis_cdbs.end();
}

bool SetCdbEnabled(const std::string& folder, const std::string& rel, bool on) {
    if (folder.empty() || rel.empty()) return false;
    const std::string r = SlashPath(rel);
    std::vector<CdbOff> cdbs = LoadCdbOff();
    auto same = [&](const CdbOff& c) {
        return LowerStr(c.folder) == LowerStr(folder) && LowerStr(c.rel) == LowerStr(r);
    };
    const bool was_off = std::any_of(cdbs.begin(), cdbs.end(), same);
    if (on == !was_off) return true;   // already that way
    if (on) cdbs.erase(std::remove_if(cdbs.begin(), cdbs.end(), same), cdbs.end());
    else    cdbs.push_back({ folder, r });
    SaveConfig(LoadConfig(), nullptr, &cdbs);
    RequestReload();
    return true;
}

bool PathIsDisabledCdb(const std::string& path) {
    std::vector<std::string> off;
    {
        std::lock_guard<std::mutex> lk(g_dis_mtx);
        EnsureDisabledCacheLocked();
        if (g_dis_cdbs.empty()) return false;
        off = g_dis_cdbs;
    }
    // ".../repositories/<folder>/<rest>": every "repositories" component is tried,
    // for the same reason as PathInDisabledRepo below.
    std::vector<std::string> comps;
    for (const auto& part : fs::path(path)) comps.push_back(LowerStr(part.string()));
    for (size_t i = 0; i + 2 < comps.size(); ++i) {
        if (comps[i] != "repositories") continue;
        std::string key = comps[i + 1];
        for (size_t j = i + 2; j < comps.size(); ++j) key += "/" + comps[j];
        if (std::find(off.begin(), off.end(), key) != off.end()) return true;
    }
    return false;
}

bool PathInDisabledRepo(const std::string& path) {
    std::vector<std::string> off;
    {
        std::lock_guard<std::mutex> lk(g_dis_mtx);
        EnsureDisabledCacheLocked();
        if (g_dis_folders.empty()) return false;
        off = g_dis_folders;
    }
    // Find ".../repositories/<folder>/..." in the path. Every "repositories"
    // component is tried, not just the first: an install that itself sits under
    // a folder called "repositories" must still find the repository folder.
    bool next_is_folder = false;
    for (const auto& part : fs::path(path)) {
        const std::string comp = LowerStr(part.string());
        if (next_is_folder && std::find(off.begin(), off.end(), comp) != off.end()) return true;
        next_is_folder = (comp == "repositories");
    }
    return false;
}

std::vector<std::string> ActiveRepoFolders() {
    std::vector<std::string> out;
    for (const auto& r : LoadConfig()) if (r.enabled) out.push_back(r.folder);
    return out;
}

void RequestReload()      { g_reload_req.store(true); }
bool TakeReloadRequest()  { return g_reload_req.exchange(false); }

bool AddRepoToConfig(const RepoConfig& rc) {
    auto repos = LoadConfig();
    for (auto& r : repos)
        if (r.owner == rc.owner && r.repo == rc.repo) return false;   // already tracked
    repos.push_back(rc);
    SaveConfig(repos);
    return true;
}

#ifdef _WIN32

// ── Minimal WinHTTP GET (HTTPS) ───────────────────────────────────────────────
// Ships with Windows — no extra dependency. Follows redirects (WinHTTP does
// this by default). `accept` is sent as the Accept header (GitHub's API wants
// "application/vnd.github+json"; raw file fetches don't care).
static constexpr size_t kMaxDownloadBytes = 48u * 1024u * 1024u;

// Security: a path that comes from a repository (or the config file) may only
// name something INSIDE that repository's own folder: relative, no "..", no
// drive letter, nothing Windows treats specially.
static bool SafeRelPath(const std::string& p) {
    if (p.empty() || p.size() > 400) return false;
    if (p[0] == '/' || p[0] == '\\') return false;
    size_t start = 0;
    while (start <= p.size()) {
        size_t end = p.find_first_of("/\\", start);
        if (end == std::string::npos) end = p.size();
        const std::string part = p.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (part.back() == '.' || part.back() == ' ') return false;
        // Windows device names (CON, NUL, COM1, LPT1, ... with any extension)
        // open the DEVICE, not a file: "script/COM1.lua" would write to a port.
        {
            std::string stem = part.substr(0, part.find('.'));
            for (auto& ch : stem) ch = (char)std::toupper((unsigned char)ch);
            if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
                stem == "CONIN$" || stem == "CONOUT$")
                return false;
            if (stem.size() == 4 && (stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0) &&
                stem[3] >= '0' && stem[3] <= '9')
                return false;
        }
        start = end + 1;
        if (end == p.size()) break;
    }
    for (unsigned char ch : p)
        if (ch < 32 || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
            return false;
    return true;
}
// owner / repo / branch go into a URL; keep them to what GitHub itself allows.
static bool SafeUrlPart(const std::string& p) {
    if (p.empty() || p.size() > 100) return false;
    for (unsigned char ch : p)
        if (!(std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.')) return false;
    return p != "." && p != "..";
}

// One connection to one host, reused for every request made through it.
// WinHTTP keeps the secure connection alive between requests on the same
// session and connection handles (and quietly reopens it if GitHub drops it),
// so a repository's ~2,000 files cost one handshake per worker instead of one
// each. Measured against raw.githubusercontent.com: 137 ms a file with a new
// connection every time, 17 ms reusing one.
class HttpsClient {
public:
    explicit HttpsClient(const std::wstring& host) {
        session_ = WinHttpOpen(L"Kaidan-RepoSync/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session_) return;
        // Reasonable timeouts so a bad connection can't hang the game indefinitely.
        WinHttpSetTimeouts(session_, 8000, 8000, 8000, 15000);
        connect_ = WinHttpConnect(session_, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    }
    ~HttpsClient() {
        if (connect_) WinHttpCloseHandle(connect_);
        if (session_) WinHttpCloseHandle(session_);
    }
    HttpsClient(const HttpsClient&) = delete;
    HttpsClient& operator=(const HttpsClient&) = delete;

    bool Get(const std::wstring& path, const wchar_t* accept, std::string& out_body, std::string& err) {
        out_body.clear();
        if (!session_) { err = "WinHttpOpen failed"; return false; }
        if (!connect_) { err = "WinHttpConnect failed"; return false; }
        HINTERNET hRequest = WinHttpOpenRequest(connect_, L"GET", path.c_str(),
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!hRequest) { err = "WinHttpOpenRequest failed"; return false; }

        std::wstring headers = L"User-Agent: Kaidan-RepoSync\r\n";
        if (accept) { headers += L"Accept: "; headers += accept; headers += L"\r\n"; }
        WinHttpAddRequestHeaders(hRequest, headers.c_str(), (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);

        bool ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                     WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                  WinHttpReceiveResponse(hRequest, nullptr);
        if (ok) {
            DWORD status = 0, sz = sizeof(status);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_FLAG_NUMBER | WINHTTP_QUERY_STATUS_CODE,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
            if (status < 200 || status >= 300) {
                char buf[64]; std::snprintf(buf, sizeof(buf), "HTTP %lu", (unsigned long)status);
                err = buf; ok = false;
            }
        }
        if (ok) {
            // The whole body must be read, even past an error, for WinHTTP to
            // hand the connection back for the next request.
            DWORD avail = 0;
            for (;;) {
                // A connection lost half way is a failure, never a finished file.
                if (!WinHttpQueryDataAvailable(hRequest, &avail)) { err = "connection lost"; ok = false; out_body.clear(); break; }
                if (avail == 0) break;
                const size_t at = out_body.size();
                out_body.resize(at + avail);
                DWORD read = 0;
                if (!WinHttpReadData(hRequest, &out_body[at], avail, &read)) { err = "connection lost"; ok = false; out_body.clear(); break; }
                out_body.resize(at + read);
                // Security: no card file (or repo listing) is anywhere near this.
                if (out_body.size() > kMaxDownloadBytes) {
                    err = "file too large"; ok = false; out_body.clear(); break;
                }
            }
        } else if (err.empty()) {
            err = "request failed";
        }
        WinHttpCloseHandle(hRequest);
        return ok;
    }

private:
    HINTERNET session_ = nullptr;
    HINTERNET connect_ = nullptr;
};

// The SHA GitHub lists for a file: SHA-1 of "blob <size>\0" and its bytes. Empty
// if Windows cannot work it out.
static std::string BlobSha(const std::string& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    unsigned char d[20] = {};
    const std::string head = "blob " + std::to_string(data.size());
    const bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, nullptr, 0) == 0 &&
                    BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0 &&
                    BCryptHashData(h, (PUCHAR)head.c_str(), (ULONG)head.size() + 1, 0) == 0 &&
                    BCryptHashData(h, (PUCHAR)data.data(), (ULONG)data.size(), 0) == 0 &&
                    BCryptFinishHash(h, d, sizeof(d), 0) == 0;
    if (h) BCryptDestroyHash(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    std::string s;
    if (ok) for (unsigned char c : d) { s += "0123456789abcdef"[c >> 4]; s += "0123456789abcdef"[c & 15]; }
    return s;
}

// A single request on a connection of its own (the repository listing).
static bool HttpsGet(const std::wstring& host, const std::wstring& path,
                     const wchar_t* accept, std::string& out_body, std::string& err) {
    HttpsClient c(host);
    return c.Get(path, accept, out_body, err);
}

static std::wstring Widen(const std::string& s) {
    return std::wstring(s.begin(), s.end());   // ASCII-only inputs (hostnames/paths we build)
}

// ── Minimal JSON scanning for GitHub's tree API ───────────────────────────────
// GitHub's `GET /repos/{owner}/{repo}/git/trees/{branch}?recursive=1` response is
// a flat, predictable shape: {"tree":[{"path":"...","type":"blob"|"tree",
// "sha":"...",...}, ...]}. Rather than pull in a full JSON library for this one
// narrow, stable shape, this walks each `{...}` object inside the "tree" array
// and pulls out the three string fields we care about.
struct TreeEntry { std::string path, type, sha; };

static std::string ExtractJsonString(const std::string& obj, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    size_t p = obj.find(pat);
    if (p == std::string::npos) return {};
    p = obj.find(':', p + pat.size());
    if (p == std::string::npos) return {};
    p = obj.find('"', p);
    if (p == std::string::npos) return {};
    ++p;
    std::string out;
    while (p < obj.size() && obj[p] != '"') {
        if (obj[p] == '\\' && p + 1 < obj.size()) { out.push_back(obj[p+1]); p += 2; continue; }
        out.push_back(obj[p]); ++p;
    }
    return out;
}

static std::vector<TreeEntry> ParseTree(const std::string& json) {
    std::vector<TreeEntry> out;
    size_t arr = json.find("\"tree\"");
    if (arr == std::string::npos) return out;
    arr = json.find('[', arr);
    if (arr == std::string::npos) return out;
    int depth = 0;
    size_t objStart = std::string::npos;
    for (size_t i = arr; i < json.size(); ++i) {
        char c = json[i];
        if (c == '{') { if (depth == 0) objStart = i; ++depth; }
        else if (c == '}') {
            --depth;
            if (depth == 0 && objStart != std::string::npos) {
                std::string obj = json.substr(objStart, i - objStart + 1);
                TreeEntry te;
                te.path = ExtractJsonString(obj, "path");
                te.type = ExtractJsonString(obj, "type");
                te.sha  = ExtractJsonString(obj, "sha");
                if (!te.path.empty()) out.push_back(std::move(te));
                objStart = std::string::npos;
            }
        } else if (c == ']' && depth == 0) {
            break;   // end of the "tree" array
        }
    }
    return out;
}

// ── Per-repo manifest: path -> last-synced blob SHA, so unchanged files are
// skipped on subsequent syncs instead of re-downloaded every time.
static fs::path ManifestPath(const std::string& folder) {
    return fs::path("repositories") / folder / ".sync_manifest";
}
static std::vector<std::pair<std::string,std::string>> LoadManifest(const std::string& folder) {
    std::vector<std::pair<std::string,std::string>> out;
    std::ifstream f(ManifestPath(folder));
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t bar = line.find('|');
        if (bar == std::string::npos) continue;
        out.emplace_back(line.substr(0, bar), line.substr(bar + 1));
    }
    return out;
}
static void SaveManifest(const std::string& folder,
                         const std::vector<std::pair<std::string,std::string>>& entries) {
    fs::create_directories(fs::path("repositories") / folder);
    std::ofstream f(ManifestPath(folder), std::ios::trunc);
    for (auto& e : entries) f << e.first << "|" << e.second << "\n";
}

// "cut-ins/anything.cfg" at the top of the repository: which of its cards have a
// cut-in (ui/signature_rules.cpp). No other .cfg is any business of ours.
static bool IsCutInFile(const std::string& path) {
    const std::string p = LowerStr(path);
    return p.size() > 12 && p.compare(0, 8, "cut-ins/") == 0 && p.find('/', 8) == std::string::npos &&
           p.compare(p.size() - 4, 4, ".cfg") == 0;
}

static bool ShouldTrack(const std::string& path) {
    if (IsCutInFile(path)) return true;
    auto ends_with = [&](const char* suf) {
        size_t n = std::strlen(suf);
        return path.size() >= n && path.compare(path.size() - n, n, suf) == 0;
    };
    // .cdb (card data) + .lua (scripts) + card art + strings.conf (archetype /
    // setname / system-message text their custom cards reference). Art and
    // strings.conf usually live under pics/ and a top-level strings.conf in
    // these repos, but nothing here assumes a fixed layout — anything matching
    // is synced no matter where it sits, matching how card_db/textures/strings
    // all search repositories/ recursively rather than a fixed path.
    return ends_with(".cdb") || ends_with(".lua") ||
           ends_with(".png") || ends_with(".jpg") || ends_with(".jpeg") || ends_with(".bmp") ||
           ends_with("strings.conf");
}

// ── What a sync changed ──────────────────────────────────────────────────────
// The cards of the databases it replaces, read before and after: a hash of each one's
// numbers and one of its words is enough to say what became of it.

struct CardRow { std::string name, all; size_t stats = 0, text = 0; };
using CardRows = std::unordered_map<uint32_t, CardRow>;
static void ReadRows(const fs::path& path, CardRows& out) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return;
    sqlite3* db = nullptr;
    const std::u8string u = path.u8string();
    if (sqlite3_open_v2(reinterpret_cast<const char*>(u.c_str()), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) { if (db) sqlite3_close(db); return; }
    sqlite3_stmt* q = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT d.id, t.name, t.desc, d.type, d.atk, d.def, d.level, d.race, d.attribute, d.setcode "
                               "FROM datas d JOIN texts t ON t.id = d.id", -1, &q, nullptr) == SQLITE_OK) {
        auto text = [&](int c) { const unsigned char* s = sqlite3_column_text(q, c); return std::string(s ? reinterpret_cast<const char*>(s) : ""); };
        while (sqlite3_step(q) == SQLITE_ROW) {
            CardRow r; r.name = text(1);
            const std::string desc = text(2);
            r.text = std::hash<std::string>{}(r.name + '\n' + desc);
            std::string n; for (int c = 3; c <= 9; ++c) n += std::to_string(sqlite3_column_int64(q, c)) + ',';
            r.stats = std::hash<std::string>{}(n);
            r.all = r.name + '\x1f' + n + '\x1f' + desc;
            out[(uint32_t)sqlite3_column_int64(q, 0)] = std::move(r);
        }
    }
    sqlite3_finalize(q);
    sqlite3_close(db);
}
static bool EndsWith(const std::string& s, const char* suf) { const size_t n = std::strlen(suf); return s.size() >= n && s.compare(s.size() - n, n, suf) == 0; }
// The passcode a script or picture is named for ("c12345.lua", "12345.jpg"), 0 = none.
static uint32_t FileCard(const std::string& path) {
    const size_t a = path.find_last_of('/') + 1, dot = path.find_last_of('.');      // npos + 1 = 0
    if (dot == std::string::npos || dot <= a) return 0;
    std::string s = path.substr(a, dot - a);
    if (EndsWith(path, ".lua")) { if (s.empty() || s[0] != 'c') return 0; s.erase(0, 1); }
    if (s.empty() || s.size() > 10 || s.find_first_not_of("0123456789") != std::string::npos) return 0;
    return (uint32_t)std::strtoull(s.c_str(), nullptr, 10);
}

static SyncStats SyncOne(const RepoConfig& rc, size_t max_workers) {
    SyncStats st; st.folder = rc.folder; st.name = DisplayName(rc);
    if (!SafeUrlPart(rc.owner) || !SafeUrlPart(rc.repo) || !SafeRelPath(rc.branch) ||
        !SafeRelPath(rc.folder) || rc.folder.find_first_of("/\\") != std::string::npos) {
        st.error = "repository entry has an unsafe name"; return st;
    }
    std::string body, err;
    std::wstring path = L"/repos/" + Widen(rc.owner) + L"/" + Widen(rc.repo) +
                        L"/git/trees/" + Widen(rc.branch) + L"?recursive=1";
    std::string branch = rc.branch;
    if (!HttpsGet(L"api.github.com", path, L"application/vnd.github+json", body, err)) {
        // A link pasted without a branch is saved as "main"; older repositories
        // still use "master". Try that before giving up.
        std::string err2;
        const std::wstring alt = L"/repos/" + Widen(rc.owner) + L"/" + Widen(rc.repo) +
                                 L"/git/trees/master?recursive=1";
        if (rc.branch == "main" && HttpsGet(L"api.github.com", alt, L"application/vnd.github+json", body, err2)) {
            branch = "master";
        } else {
            st.error = "couldn't reach GitHub (" + err + ")"; return st;
        }
    }
    auto entries = ParseTree(body);
    if (entries.empty()) { st.error = "repo tree was empty or unreadable"; return st; }
    // The very version that was listed. The files are asked for by the branch's name, but for
    // some minutes after a change that can still give the old copy: a file that did not come,
    // or not as listed, is asked for again by this.
    std::string at_version = ExtractJsonString(body.substr(0, body.find("\"tree\":")), "sha");
    if (at_version.size() != 40 || at_version.find_first_not_of("0123456789abcdef") != std::string::npos) at_version = branch;

    // What is on disk now, by path (a map: the old linear search was run once
    // per file, which is ~4 million string compares for a 2,000-file repo).
    std::unordered_map<std::string, std::string> on_disk;
    for (auto& e : LoadManifest(rc.folder)) on_disk[e.first] = e.second;
    auto findSha = [&](const std::string& p) -> std::string {
        auto it = on_disk.find(p);
        return it == on_disk.end() ? std::string() : it->second;
    };

    // The files this repository tracks, in tree order, and which need fetching.
    // The manifest records what is ON DISK: a file's new SHA goes in only once
    // that file has actually been written; until then it keeps the old one (or
    // none, for a new file), so a timed-out fetch is retried on the next sync.
    struct Item { const TreeEntry* te; std::string old_sha; bool fetch; bool ok; };
    std::vector<Item> items;
    std::vector<size_t> jobs;
    for (auto& te : entries) {
        if (te.type != "blob" || !ShouldTrack(te.path)) continue;
        if (!SafeRelPath(te.path)) continue;   // never write outside this repo's folder
        ++st.checked;
        Item it{ &te, findSha(te.path), false, false };
        it.fetch = te.sha.empty() || it.old_sha != te.sha;
        if (it.fetch) jobs.push_back(items.size());
        items.push_back(std::move(it));
    }
    st.fresh = on_disk.empty();
    CardRows before, after;
    if (!st.fresh)
        for (size_t j : jobs)
            if (EndsWith(items[j].te->path, ".cdb")) ReadRows(fs::path("repositories") / rc.folder / items[j].te->path, before);
    // For the download box's percentage.
    WithProg(rc.folder, [&](Progress& p) { p.listed = true; p.total = (int)jobs.size(); p.done = 0; });
    auto tick = [&]() { WithProg(rc.folder, [](Progress& p) { ++p.done; }); };

    // Fetch them several at a time (up to max_workers), each worker on one
    // kept-alive connection:
    // a file is mostly waiting on the network, so eight in flight finish about
    // three times sooner again than one reused connection (6 ms a file against
    // 17, measured). Each worker writes only its own files.
    std::vector<size_t> todo = jobs;
    std::atomic<size_t> next{0};
    bool first_round = true, last_round = false;
    auto worker = [&]() {
        HttpsClient raw(L"raw.githubusercontent.com");
        for (size_t j; (j = next.fetch_add(1)) < todo.size(); ) {
            Item& it = items[todo[j]];
            const std::string& rel = it.te->path;
            std::string fbody, ferr;
            const std::wstring rawPath = L"/" + Widen(rc.owner) + L"/" + Widen(rc.repo) + L"/" +
                                         Widen(first_round ? branch : at_version) + L"/" + Widen(rel);
            // One file failing shouldn't abort the whole sync — it retries next time.
            // What came has to be the very file the list names, or an old or broken
            // copy would be noted down as the new one and stay.
            bool got = raw.Get(rawPath, nullptr, fbody, ferr);
            if (got && !it.te->sha.empty()) {
                const std::string sha = BlobSha(fbody);
                got = sha.empty() || sha == it.te->sha;
            }
            if (got) {
                // Written beside the real file and moved over it only when
                // complete, so a full disk or a crash mid-write never leaves a
                // truncated .cdb or .lua for the loaders to read.
                fs::path dest = fs::path("repositories") / rc.folder / rel;
                fs::path tmp  = dest; tmp += ".part";
                std::error_code ec;
                fs::create_directories(dest.parent_path(), ec);
                bool wrote = false;
                {
                    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                    if (out.is_open()) {
                        out.write(fbody.data(), (std::streamsize)fbody.size());
                        out.flush();
                        wrote = out.good();
                    }
                }
                if (wrote) {
                    // Replaces the old copy. Windows refuses while anything has
                    // either file open without delete sharing — most often an
                    // antivirus scan of the .part written a moment ago — so a
                    // short retry keeps that from being reported as a failure.
                    for (int attempt = 0; attempt < 4; ++attempt) {
                        ec.clear();
                        fs::rename(tmp, dest, ec);
                        if (!ec) break;
                        std::this_thread::sleep_for(std::chrono::milliseconds(60));
                    }
                    wrote = !ec;
                }
                if (!wrote) { std::error_code rec; fs::remove(tmp, rec); }
                it.ok = wrote;
            }
            if (it.ok || last_round) tick();
        }
    };
    // One stalled download among many used to leave its file out until the game was
    // next started (a new cut-in's picture, say), so what did not come is asked for
    // again, on new connections. Not when nothing at all came: then it is the network.
    constexpr int kRounds = 3;
    for (int round = 1; !todo.empty(); ++round) {
        first_round = round == 1;
        last_round = round == kRounds;
        next.store(0);
        const size_t n_workers = std::min<size_t>(std::max<size_t>(1, max_workers), todo.size());
        std::vector<std::thread> pool;
        for (size_t i = 1; i < n_workers; ++i) pool.emplace_back(worker);
        worker();                               // this thread is the eighth
        for (auto& t : pool) t.join();
        todo.erase(std::remove_if(todo.begin(), todo.end(), [&](size_t k) { return items[k].ok; }), todo.end());
        if (last_round || todo.empty()) break;
        if (todo.size() == jobs.size() && jobs.size() > 3) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(700 * round));
    }

    std::vector<std::pair<std::string,std::string>> newManifest;
    newManifest.reserve(items.size());
    for (const Item& it : items) {
        if (!it.fetch)      newManifest.emplace_back(it.te->path, it.te->sha);   // unchanged
        else if (it.ok)   { newManifest.emplace_back(it.te->path, it.te->sha); ++st.updated; }
        else {
            if (!it.old_sha.empty()) newManifest.emplace_back(it.te->path, it.old_sha);
            ++st.failed;
        }
    }
    // A list of cut-ins the repository no longer has would go on counting for good, so it
    // goes from here too. Only one that came from the repository, and only when GitHub
    // sent the whole file list.
    if (body.find("\"truncated\":true") == std::string::npos && body.find("\"truncated\": true") == std::string::npos) {
        for (const auto& [rel, sha] : on_disk) {
            if (!IsCutInFile(rel) || !SafeRelPath(rel)) continue;
            if (std::any_of(items.begin(), items.end(), [&](const Item& it) { return LowerStr(it.te->path) == LowerStr(rel); })) continue;
            std::error_code ec;
            fs::remove(fs::path("repositories") / rc.folder / rel, ec);
            if (ec) newManifest.emplace_back(rel, sha);      // in use: the next sync tries again
        }
    }
    SaveManifest(rc.folder, newManifest);
    if (st.updated > 0) {
        for (size_t j : jobs)
            if (items[j].ok && EndsWith(items[j].te->path, ".cdb")) ReadRows(fs::path("repositories") / rc.folder / items[j].te->path, after);
        if (st.fresh) st.total = (int)after.size();
        else {
            std::map<uint32_t, CardChange> got;                      // by passcode, so a set stays together
            auto mark = [&](uint32_t id, uint8_t what) -> CardChange& { CardChange& c = got[id]; c.id = id; c.what |= what; return c; };
            for (const auto& [id, r] : after) {
                const auto was = before.find(id);
                if (was == before.end()) mark(id, kCardNew).name = r.name;
                else if (was->second.text != r.text || was->second.stats != r.stats) {
                    CardChange& c = mark(id, (uint8_t)((was->second.text != r.text ? kCardText : 0) | (was->second.stats != r.stats ? kCardStats : 0)));
                    c.name = r.name; c.was = was->second.all; c.now = r.all;
                }
            }
            // A database that failed to come down is still the old one: nothing in it is gone.
            if (st.failed == 0) for (const auto& [id, r] : before) if (!after.count(id)) ++st.removed;
            for (size_t j : jobs)
                if (items[j].ok && !EndsWith(items[j].te->path, ".cdb"))
                    if (const uint32_t id = FileCard(items[j].te->path)) {
                        CardChange& c = mark(id, EndsWith(items[j].te->path, ".lua") ? kCardEffect : kCardArt);
                        if (const auto r = after.find(id); r != after.end()) c.name = r->second.name;
                    }
            for (auto& [id, c] : got) st.cards.push_back(std::move(c));
        }
    }
    st.ok = true;
    return st;
}

#else  // !_WIN32 — repo sync is a Windows-only convenience feature (WinHTTP)

static SyncStats SyncOne(const RepoConfig& rc, size_t max_workers) {
    (void)max_workers;
    SyncStats st; st.folder = rc.folder;
    st.error = "repo auto-sync is only available on Windows builds";
    return st;
}

#endif

// ── Background execution ─────────────────────────────────────────────────────
static std::atomic<bool> g_busy{false};
static std::mutex        g_result_mutex;
static std::vector<SyncStats> g_pending_result;
static bool               g_has_result = false;
static std::vector<SyncStats> g_last_result;      // kept for the manager window
static double             g_last_time = -1.0;
static const auto         g_t0 = std::chrono::steady_clock::now();

// Asked for while a sync was already running (a repository was installed from
// the first-launch prompt during the start-up sync, say): run once more after
// it, so the new repository is not left waiting for the next launch.
static std::atomic<bool> g_again{false};

std::string DisplayName(const RepoConfig& rc) {
    for (const auto& s : StandardRepos())
        if (LowerStr(s.cfg.owner) == LowerStr(rc.owner) && LowerStr(s.cfg.repo) == LowerStr(rc.repo))
            return s.name;
    return rc.repo;
}

void StartSyncAll() {
    if (g_busy.exchange(true)) { g_again.store(true); return; }   // already running
    g_again.store(false);
    std::thread([]() {
        auto repos = LoadConfig();
        SortStandardFirst(repos);   // download (and list) in the same order as Settings
        {
            std::lock_guard<std::mutex> lk(g_prog_mtx);
            g_prog.clear();
            for (auto& rc : repos) {
                if (!rc.enabled || !rc.auto_update) continue;
                Progress p;
                p.folder = rc.folder;
                p.name   = DisplayName(rc);
                // No manifest yet: nothing of it has been downloaded to this PC.
                std::error_code mec;
                p.fresh  = !fs::exists(fs::path("repositories") / rc.folder / ".sync_manifest", mec);
                g_prog.push_back(std::move(p));
            }
        }
        // Every repository at once, each on its own thread, so one big
        // repository does not hold the others back. Up to 8 downloads each,
        // shared out so the total stays near 24 connections however many
        // repositories there are (8 each for the three standard ones).
        std::vector<const RepoConfig*> todo;
        for (auto& rc : repos)
            if (rc.enabled && rc.auto_update) todo.push_back(&rc);   // off, or auto-update off: not synced
        std::vector<SyncStats> results(todo.size());
        const size_t per_repo = todo.empty() ? 1
            : std::max<size_t>(2, std::min<size_t>(8, 24 / todo.size()));
        auto run = [&](size_t i) {
            const RepoConfig& rc = *todo[i];
            results[i] = SyncOne(rc, per_repo);
            const bool ok = results[i].ok;
            WithProg(rc.folder, [&](Progress& p) {
                p.finished = true; p.ok = ok;
                if (!p.listed) { p.listed = true; p.total = 0; }
            });
        };
        std::vector<std::thread> repo_threads;
        for (size_t i = 1; i < todo.size(); ++i) repo_threads.emplace_back(run, i);
        if (!todo.empty()) run(0);
        for (auto& t : repo_threads) t.join();
        {
            std::lock_guard<std::mutex> lock(g_result_mutex);
            g_last_result = results;
            g_last_time = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count();
            // A pass the app has not collected yet is kept, not overwritten: its
            // "something was updated" is what triggers the card reload.
            if (g_has_result)
                g_pending_result.insert(g_pending_result.end(), results.begin(), results.end());
            else
                g_pending_result = std::move(results);
            g_has_result = true;
        }
        g_busy.store(false);
        if (g_again.exchange(false)) StartSyncAll();
    }).detach();
}

// ── The standard repositories ────────────────────────────────────────────────
const std::vector<StandardRepo>& StandardRepos() {
    static const std::vector<StandardRepo> k = {
        // In the order they are listed everywhere: the install page, the
        // download box and Settings > Advanced.
        // Aimer's cards in their Kaidan edition: scripts that use Kaidan's own
        // engine helpers, so not the EDOPro repository (AimersCustoms) itself.
        { "AimersCustoms", { "IanxWaifu",   "AimersCustoms-Kaidan", "main", "aimerscustoms" } },
        { "Reflexxion",    { "lakevin",     "EdoProCustom",         "main", "reflexxion"    } },
        { "Spagrolls",     { "spaghettirolls", "Spagroll-Customs",  "main", "spagroll"      } },
    };
    return k;
}

bool IsTracked(const std::string& owner, const std::string& repo) {
    const std::string o = LowerStr(owner), r = LowerStr(repo);
    for (const auto& rc : LoadConfig())
        if (LowerStr(rc.owner) == o && LowerStr(rc.repo) == r) return true;
    return false;
}

void SortStandardFirst(std::vector<RepoConfig>& repos) {
    const auto& std_list = StandardRepos();
    auto rank = [&](const RepoConfig& rc) {
        for (size_t i = 0; i < std_list.size(); ++i)
            if (LowerStr(std_list[i].cfg.owner) == LowerStr(rc.owner) &&
                LowerStr(std_list[i].cfg.repo)  == LowerStr(rc.repo)) return i;
        return std_list.size();
    };
    std::stable_sort(repos.begin(), repos.end(),
                     [&](const RepoConfig& a, const RepoConfig& b) { return rank(a) < rank(b); });
}

bool AllStandardTracked() {
    for (const auto& s : StandardRepos())
        if (!IsTracked(s.cfg.owner, s.cfg.repo)) return false;
    return true;
}

bool InstallStandard(size_t i, bool start_sync) {
    const auto& list = StandardRepos();
    if (i >= list.size()) return false;
    const auto& s = list[i];
    if (IsTracked(s.cfg.owner, s.cfg.repo)) return false;
    // The folder it prefers, if no tracked repository uses it and nothing is on
    // disk there (a removed repository's kept files, say); otherwise the same
    // free-name rule as a pasted link.
    RepoConfig rc = s.cfg;
    bool free = true;
    for (const auto& r : LoadConfig()) if (LowerStr(r.folder) == LowerStr(rc.folder)) free = false;
    std::error_code ec;
    if (fs::exists(fs::path("repositories") / rc.folder, ec)) free = false;
    if (!free) {
        RepoConfig parsed; std::string err;
        if (!ParseRepoInput(rc.owner + "/" + rc.repo, parsed, &err)) return false;
        rc.folder = parsed.folder;
    }
    rc.enabled = true;
    if (!AddRepoToConfig(rc)) return false;
    if (start_sync) StartSyncAll();
    return true;
}

bool IsBusy() { return g_busy.load(); }

std::vector<SyncStats> LastResults() {
    std::lock_guard<std::mutex> lock(g_result_mutex);
    return g_last_result;
}
double LastSyncTime() {
    std::lock_guard<std::mutex> lock(g_result_mutex);
    return g_last_time;
}

bool TakeResult(std::vector<SyncStats>& out) {
    std::lock_guard<std::mutex> lock(g_result_mutex);
    if (!g_has_result) return false;
    out = std::move(g_pending_result);
    g_pending_result.clear();
    g_has_result = false;
    return true;
}

} // namespace kaidan::net::repo_sync
