#include "updater.hpp"
#include "version.hpp"
#include "prefs.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #include <windows.h>
  #include <winhttp.h>
  #include <bcrypt.h>
  #pragma comment(lib, "winhttp.lib")
  #pragma comment(lib, "bcrypt.lib")
#endif
#ifdef KAIDAN_HAVE_ZLIB
  #include <zlib.h>
#endif

namespace fs = std::filesystem;

namespace kaidan::updater {
namespace {

// ── Where releases come from ─────────────────────────────────────────────────
// A PUBLIC GitHub repository holding only releases (the game's code stays in
// the private one). Each release "v<version>" carries manifest.txt, its update
// pack update-<version>.kpk and the full installer. GitHub serves the newest
// release's manifest at  <base>/latest/download/manifest.txt .
constexpr const char* kReleasesBase = "https://github.com/IanxWaifu/kaidan-releases/releases";

// The public half of the update-signing key (installer/update_keygen.ps1). Only
// a manifest signed with the matching private key is ever believed.
const unsigned char kUpdatePublicKey[] = {
    0x45,0x43,0x53,0x31,0x20,0x00,0x00,0x00,0xA1,0x9A,0xE0,0xC1,0xDA,0xE5,0x1E,0x0D,
    0x4F,0x5E,0x30,0x5D,0x95,0x70,0x3C,0xD4,0x83,0xF3,0xFD,0x46,0x32,0x93,0xF1,0x5A,
    0xAD,0xDB,0x51,0x64,0xD7,0xA2,0xF3,0x85,0x10,0xEF,0x8E,0xC8,0xFA,0x21,0x7D,0xA6,
    0xE0,0xF8,0x2D,0x62,0x27,0xFC,0xB3,0x95,0x3F,0x60,0x72,0xF0,0x4F,0x55,0x55,0x68,
    0xD8,0xDD,0xEB,0xFB,0xA3,0x71,0x95,0xA9 };

constexpr const char* kDir      = "update";
constexpr size_t      kMaxManifest = 16u * 1024u * 1024u;
constexpr long long   kMaxPack     = 2000LL * 1024 * 1024;
constexpr long long   kMaxFile     = 512LL * 1024 * 1024;

std::mutex        g_mtx;
Status            g_st;
std::atomic<bool> g_busy{false};

void SetPhase(Phase p) { std::lock_guard<std::mutex> lk(g_mtx); g_st.phase = p; }
void Log(const std::string& s);
void Fail(const std::string& why) {
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_st.phase = Phase::Error;
        g_st.error = why;
    }
    Log("[update] " + why);
}

// ── Versions ─────────────────────────────────────────────────────────────────
std::vector<int> ParseVer(const std::string& v) {
    std::vector<int> out;
    int cur = 0; bool any = false;
    for (char c : v) {
        if (c >= '0' && c <= '9') { cur = cur * 10 + (c - '0'); any = true; }
        else if (c == '.') { out.push_back(cur); cur = 0; any = false; }
        else break;
    }
    if (any || !out.empty()) out.push_back(cur);
    while (out.size() < 3) out.push_back(0);
    return out;
}
int CmpVer(const std::string& a, const std::string& b) {
    const auto x = ParseVer(a), y = ParseVer(b);
    for (size_t i = 0; i < 3; ++i) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

// ── Paths an update may touch ────────────────────────────────────────────────
// Relative, inside the game's own folders, nothing Windows treats specially.
bool SafeUpdatePath(const std::string& p) {
    if (p.empty() || p.size() > 400 || p[0] == '/' || p[0] == '\\') return false;
    for (unsigned char ch : p)
        if (ch < 32 || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
            return false;
    size_t st = 0;
    std::string first;
    while (st <= p.size()) {
        size_t e = p.find_first_of("/\\", st);
        if (e == std::string::npos) e = p.size();
        const std::string part = p.substr(st, e - st);
        if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ') return false;
        if (first.empty()) first = part;
        st = e + 1;
        if (e == p.size()) break;
    }
    for (const char* ok : { "bin", "assets", "expansions", "configs" })
        if (first == ok) return true;
    return false;
}

#ifdef _WIN32
// ── SHA-256 and signature checks (Windows CNG) ──────────────────────────────
struct Sha256 {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    bool ok = false;
    Sha256() {
        ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
             BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0;
    }
    ~Sha256() { if (h) BCryptDestroyHash(h); if (alg) BCryptCloseAlgorithmProvider(alg, 0); }
    void Add(const void* p, size_t n) { if (ok && n) BCryptHashData(h, (PUCHAR)p, (ULONG)n, 0); }
    std::string Hex() {
        unsigned char d[32] = {};
        if (ok) BCryptFinishHash(h, d, 32, 0);
        static const char* x = "0123456789abcdef";
        std::string s;
        for (unsigned char c : d) { s += x[c >> 4]; s += x[c & 15]; }
        return s;
    }
    void Digest(unsigned char out[32]) { if (ok) BCryptFinishHash(h, out, 32, 0); }
};

std::string FileSha256(const fs::path& p, long long* size = nullptr) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    Sha256 s;
    std::vector<char> buf(1 << 16);
    long long total = 0;
    while (f) {
        f.read(buf.data(), (std::streamsize)buf.size());
        const std::streamsize n = f.gcount();
        if (n <= 0) break;
        s.Add(buf.data(), (size_t)n);
        total += n;
    }
    if (size) *size = total;
    return s.Hex();
}

bool VerifySignature(const std::string& body, const std::vector<unsigned char>& sig) {
    if (sig.size() != 64) return false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    bool good = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key,
                                (PUCHAR)kUpdatePublicKey, (ULONG)sizeof(kUpdatePublicKey), 0) == 0) {
            Sha256 s; s.Add(body.data(), body.size());
            unsigned char d[32]; s.Digest(d);
            good = BCryptVerifySignature(key, nullptr, d, 32, (PUCHAR)sig.data(), (ULONG)sig.size(), 0) == 0;
            BCryptDestroyKey(key);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return good;
}

// ── HTTPS (WinHTTP follows GitHub's redirect to its download host) ──────────
// `to_file` empty: the body comes back in `mem` (capped). Otherwise it streams
// to the file and `progress` is told how far it has got.
bool HttpGet(const std::string& url, std::string* mem, size_t mem_cap,
             const fs::path& to_file, long long file_cap,
             const std::function<void(long long)>& progress, std::string& err) {
    std::wstring wurl(url.begin(), url.end());
    URL_COMPONENTS uc{}; uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path;  uc.dwUrlPathLength = 2047;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) { err = "bad address"; return false; }
    const bool https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    // Plain http only for a test server on this very PC (KAIDAN_DEV_UPDATE_URL).
    if (!https && std::wstring(host) != L"127.0.0.1" && std::wstring(host) != L"localhost") {
        err = "refusing an unencrypted download"; return false;
    }
    HINTERNET ses = WinHttpOpen(L"Kaidan-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) { err = "network unavailable"; return false; }
    WinHttpSetTimeouts(ses, 10000, 10000, 15000, 60000);
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0)
                        : nullptr;
    bool ok = req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(req, nullptr);
    if (ok) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_FLAG_NUMBER | WINHTTP_QUERY_STATUS_CODE,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        if (status == 404) { err = "not found"; ok = false; }
        else if (status < 200 || status >= 300) { err = "server answered " + std::to_string(status); ok = false; }
    } else {
        err = "could not reach the update server";
    }
    std::ofstream out;
    if (ok && !to_file.empty()) {
        std::error_code ec; fs::create_directories(to_file.parent_path(), ec);
        out.open(to_file, std::ios::binary | std::ios::trunc);
        if (!out) { err = "cannot write " + to_file.string(); ok = false; }
    }
    long long got = 0;
    if (ok) {
        std::vector<char> buf(1 << 16);
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail)) { err = "download interrupted"; ok = false; break; }
            if (avail == 0) break;
            DWORD rd = 0;
            if (avail > buf.size()) avail = (DWORD)buf.size();
            if (!WinHttpReadData(req, buf.data(), avail, &rd)) { err = "download interrupted"; ok = false; break; }
            got += rd;
            if (mem) {
                if (mem->size() + rd > mem_cap) { err = "too large"; ok = false; break; }
                mem->append(buf.data(), rd);
            } else {
                if (got > file_cap) { err = "too large"; ok = false; break; }
                out.write(buf.data(), rd);
                if (progress) progress(got);
            }
        }
    }
    if (out.is_open()) out.close();
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}
#endif

// ── The manifest ─────────────────────────────────────────────────────────────
struct PackInfo { std::string to, from, sha; long long size = 0; std::string name; };
struct FileInfo { std::string sha; long long size = 0; };
struct Manifest {
    std::string version, notes;
    std::vector<PackInfo> packs;                 // every release's pack, any order
    std::map<std::string, FileInfo> files;       // the newest release's full file list
};

std::string BaseUrl() {
    if (const char* dev = std::getenv("KAIDAN_DEV_UPDATE_URL")) return dev;
    return kReleasesBase;
}

std::vector<unsigned char> FromB64(const std::string& s) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62; if (c == '/') return 63;
        return -1;
    };
    std::vector<unsigned char> out;
    unsigned acc = 0; int bits = 0;
    for (char c : s) {
        if (c == '=') break;
        const int v = val(c);
        if (v < 0) continue;
        acc = (acc << 6) | (unsigned)v; bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back((unsigned char)((acc >> bits) & 0xFF)); }
    }
    return out;
}

// Parse and verify. Body = everything before the final "sig " line, exactly as
// it was signed (installer/make_release.ps1).
bool ParseManifest(const std::string& text, Manifest& m, std::string& err) {
    const size_t sp = text.rfind("\nsig ");
    if (sp == std::string::npos) { err = "the update list is not signed"; return false; }
    const std::string body = text.substr(0, sp + 1);
    std::string sigline = text.substr(sp + 5);
    while (!sigline.empty() && (sigline.back() == '\n' || sigline.back() == '\r' || sigline.back() == ' '))
        sigline.pop_back();
#ifdef _WIN32
    if (!VerifySignature(body, FromB64(sigline))) {
        err = "the update list's signature is not valid - ignored for safety"; return false;
    }
#else
    err = "updates are only supported on Windows"; return false;
#endif
    std::istringstream in(body);
    std::string line;
    if (!std::getline(in, line) || line.rfind("KAIDAN-UPDATE 1", 0) != 0) { err = "unknown update list format"; return false; }
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("version ", 0) == 0) m.version = line.substr(8);
        else if (line.rfind("notes ", 0) == 0) m.notes = line.substr(6);
        else if (line.rfind("pack ", 0) == 0) {
            PackInfo p; std::istringstream ls(line.substr(5));
            if (ls >> p.to >> p.from >> p.sha >> p.size >> p.name) m.packs.push_back(p);
        } else if (line.rfind("file ", 0) == 0) {
            FileInfo f; std::string rest = line.substr(5);
            std::istringstream ls(rest); std::string sha; long long sz = 0;
            if (!(ls >> sha >> sz)) continue;
            std::string path; std::getline(ls, path);
            while (!path.empty() && path.front() == ' ') path.erase(path.begin());
            f.sha = sha; f.size = sz;
            if (SafeUpdatePath(path)) m.files[path] = f;
        }
    }
    if (m.version.empty()) { err = "the update list names no version"; return false; }
    return true;
}

// The packs that lead from `have` to the newest version, oldest first — or an
// empty list when there is no unbroken chain (too old: use the installer).
std::vector<PackInfo> PackChain(const Manifest& m, const std::string& have) {
    std::vector<PackInfo> chain;
    std::string at = have;
    for (int guard = 0; guard < 200 && CmpVer(at, m.version) < 0; ++guard) {
        const PackInfo* next = nullptr;
        for (const auto& p : m.packs)
            if (CmpVer(p.from, at) == 0 && CmpVer(p.to, at) > 0 &&
                (!next || CmpVer(p.to, next->to) < 0)) next = &p;
        if (!next) return {};
        chain.push_back(*next);
        at = next->to;
    }
    return chain;
}

Manifest g_manifest;     // the verified newest manifest (worker thread only)

// ── Unpacking a .kpk ─────────────────────────────────────────────────────────
// Header lines, then the compressed blobs in "put" order:
//   KPK1 / from <v> / to <v>
//   put <sha>\t<size>\t<csize>\t<oldsha or ->\t<path>
//   del <oldsha or ->\t<path>
//   end
struct StageEntry { bool put = true; std::string sha; std::string oldsha; };

bool UnpackInto(const fs::path& pack, const fs::path& staging,
                std::map<std::string, StageEntry>& plan, std::string& err) {
    std::ifstream f(pack, std::ios::binary);
    if (!f) { err = "cannot open the update pack"; return false; }
    std::string line;
    std::getline(f, line);
    if (line != "KPK1") { err = "not an update pack"; return false; }
    struct Put { std::string path, sha, oldsha; long long size, csize; };
    std::vector<Put> puts;
    while (std::getline(f, line)) {
        if (line == "end") break;
        if (line.rfind("put ", 0) == 0) {
            std::vector<std::string> t; size_t st = 4;
            for (int k = 0; k < 4; ++k) { size_t e = line.find('\t', st); if (e == std::string::npos) break; t.push_back(line.substr(st, e - st)); st = e + 1; }
            if (t.size() != 4) { err = "damaged update pack"; return false; }
            Put p{ line.substr(st), t[0], t[3], std::atoll(t[1].c_str()), std::atoll(t[2].c_str()) };
            if (!SafeUpdatePath(p.path) || p.size < 0 || p.size > kMaxFile || p.csize < 0 || p.csize > kMaxFile + 1024)
                { err = "the update pack names an unsafe file"; return false; }
            puts.push_back(p);
        } else if (line.rfind("del ", 0) == 0) {
            const size_t e = line.find('\t', 4);
            if (e == std::string::npos) continue;
            const std::string oldsha = line.substr(4, e - 4), path = line.substr(e + 1);
            if (!SafeUpdatePath(path)) { err = "the update pack names an unsafe file"; return false; }
            StageEntry& se = plan[path];
            if (se.oldsha.empty()) se.oldsha = oldsha;   // first pack that touched it
            se.put = false; se.sha.clear();
            std::error_code ec; fs::remove(staging / path, ec);
        }
        // from / to lines: informational
    }
#ifdef KAIDAN_HAVE_ZLIB
    std::vector<unsigned char> cbuf, ubuf;
    for (const Put& p : puts) {
        cbuf.resize((size_t)p.csize);
        if (p.csize && !f.read((char*)cbuf.data(), (std::streamsize)p.csize)) { err = "the update pack is cut short"; return false; }
        ubuf.resize((size_t)p.size);
        uLongf dl = (uLongf)p.size;
        if (p.size > 0 && (uncompress(ubuf.data(), &dl, cbuf.data(), (uLong)p.csize) != Z_OK || (long long)dl != p.size))
            { err = "a file in the update pack is damaged"; return false; }
#ifdef _WIN32
        Sha256 s; s.Add(ubuf.data(), (size_t)p.size);
        if (s.Hex() != p.sha) { err = "a file in the update pack failed its check: " + p.path; return false; }
#endif
        const fs::path dst = staging / p.path;
        std::error_code ec; fs::create_directories(dst.parent_path(), ec);
        std::ofstream o(dst, std::ios::binary | std::ios::trunc);
        if (!o) { err = "cannot write " + dst.string(); return false; }
        o.write((const char*)ubuf.data(), (std::streamsize)p.size);
        StageEntry& se = plan[p.path];
        if (se.oldsha.empty()) se.oldsha = p.oldsha;
        se.put = true; se.sha = p.sha;
    }
    return true;
#else
    err = "this build cannot unpack updates (no zlib)";
    return false;
#endif
}

// ── Worker threads ───────────────────────────────────────────────────────────
void CheckWorker() {
#ifdef _WIN32
    std::string text, err;
    if (!HttpGet(BaseUrl() + "/latest/download/manifest.txt", &text, kMaxManifest, {}, 0, {}, err)) {
        Fail(err == "not found" ? "no releases have been published yet" : err);
        g_busy = false; return;
    }
    Manifest m;
    if (!ParseManifest(text, m, err)) { Fail(err); g_busy = false; return; }
    g_manifest = m;
    long long total = 0;
    const auto chain = PackChain(m, KAIDAN_VER_STR);
    for (const auto& p : chain) total += p.size;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_st.latest = m.version;
        g_st.notes  = m.notes;
        g_st.bytes_total = total;
        g_st.bytes_done  = 0;
        if (CmpVer(m.version, KAIDAN_VER_STR) <= 0) g_st.phase = Phase::UpToDate;
        else if (chain.empty())                    g_st.phase = Phase::NeedsInstaller;
        else                                       g_st.phase = Phase::Available;
    }
#else
    Fail("updates are only supported on Windows");
#endif
    g_busy = false;
}

void DownloadWorker() {
#ifdef _WIN32
    const Manifest m = g_manifest;
    const auto chain = PackChain(m, KAIDAN_VER_STR);
    if (chain.empty()) { Fail("no update path from this version"); g_busy = false; return; }
    const fs::path dl = fs::path(kDir) / "download";
    const fs::path staging = fs::path(kDir) / "staging";
    std::error_code ec;
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    long long before = 0;
    std::map<std::string, StageEntry> plan;
    for (const auto& p : chain) {
        if (p.name.find_first_of("/\\:") != std::string::npos || p.size <= 0 || p.size > kMaxPack)
            { Fail("the update list names an unsafe pack"); g_busy = false; return; }
        const fs::path file = dl / p.name;
        long long have = 0;
        // Already downloaded (an earlier attempt)? Keep it if it checks out.
        if (!(fs::exists(file, ec) && FileSha256(file, &have) == p.sha && have == p.size)) {
            std::string err;
            const std::string url = BaseUrl() + "/download/v" + p.to + "/" + p.name;
            if (!HttpGet(url, nullptr, 0, file, p.size + 1,
                         [&](long long got) { std::lock_guard<std::mutex> lk(g_mtx); g_st.bytes_done = before + got; },
                         err)) {
                Fail("download failed: " + err); g_busy = false; return;
            }
            if (FileSha256(file, &have) != p.sha || have != p.size) {
                fs::remove(file, ec);
                Fail("the downloaded update failed its check - try again"); g_busy = false; return;
            }
        }
        before += p.size;
        { std::lock_guard<std::mutex> lk(g_mtx); g_st.bytes_done = before; }
        std::string err;
        if (!UnpackInto(file, staging, plan, err)) { Fail(err); g_busy = false; return; }
    }
    // Every staged file must be exactly what the signed manifest says the new
    // version contains.
    for (const auto& [path, se] : plan) {
        if (!se.put) continue;
        auto it = m.files.find(path);
        if (it == m.files.end() || it->second.sha != se.sha)
            { Fail("the update does not match its release list: " + path); g_busy = false; return; }
    }
    // The plan the next start applies.
    // Checked: a plan cut short (a full disk) must never be marked READY — the
    // next start would apply half an update.
    bool wrote = false;
    {
        std::ofstream o(fs::path(kDir) / "plan.txt", std::ios::trunc);
        o << "to " << m.version << "\n";
        for (const auto& [path, se] : plan)
            o << (se.put ? "put " : "del ") << (se.oldsha.empty() ? "-" : se.oldsha) << "\t" << path << "\n";
        o << "end\n";
        o.flush();
        wrote = o.good();
    }
    if (wrote) {
        std::ofstream o(fs::path(kDir) / "READY", std::ios::trunc);
        o << m.version << "\n";
        o.flush();
        wrote = o.good();
    }
    if (!wrote) { Fail("could not save the update (is the disk full?)"); g_busy = false; return; }
    SetPhase(Phase::Ready);
#else
    Fail("updates are only supported on Windows");
#endif
    g_busy = false;
}

void Log(const std::string& s) {
    std::error_code ec; fs::create_directories(kDir, ec);
    std::ofstream o(fs::path(kDir) / "update_log.txt", std::ios::app);
    o << s << "\n";
}

} // namespace

const char* CurrentVersion() { return KAIDAN_VER_STR; }

void StartCheck() {
    if (g_busy.exchange(true)) return;
    { std::lock_guard<std::mutex> lk(g_mtx); if (g_st.phase == Phase::Ready || g_st.phase == Phase::Downloading) { g_busy = false; return; }
      g_st = Status{}; g_st.phase = Phase::Checking; }
    std::thread(CheckWorker).detach();
}

void StartDownload() {
    { std::lock_guard<std::mutex> lk(g_mtx); if (g_st.phase != Phase::Available) return; }
    if (g_busy.exchange(true)) return;
    SetPhase(Phase::Downloading);
    std::thread(DownloadWorker).detach();
}

Status State() { std::lock_guard<std::mutex> lk(g_mtx); return g_st; }

bool AutoCheck()          { return prefs::GetBool("update_autocheck", true); }
static bool g_auto_restart_ok = true;
bool AutoRestartAllowed() { return g_auto_restart_ok; }
void ForbidAutoRestart()  { g_auto_restart_ok = false; }
void SetAutoCheck(bool on){ prefs::SetBool("update_autocheck", on); }

bool ApplyPendingAtStartup() {
    std::error_code ec;
#ifdef _WIN32
    // Started by "Restart to Update" (or by a previous apply): wait for the copy
    // that started us to exit first. Until it has, it may still hold files open
    // or write its settings on the way out, over files this is about to replace.
    {
        const wchar_t* cl = GetCommandLineW();
        const wchar_t* at = cl ? wcsstr(cl, L"--after-pid ") : nullptr;
        if (at) {
            const DWORD pid = (DWORD)wcstoul(at + 12, nullptr, 10);
            if (pid && pid != GetCurrentProcessId()) {
                HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
                if (h) { WaitForSingleObject(h, 15000); CloseHandle(h); }
            }
        }
    }
#endif
    // Tidy up after the previous update: the binaries it renamed aside.
    for (auto& e : fs::directory_iterator("bin", ec))
        if (e.path().extension() == ".old") fs::remove(e.path(), ec);

    // READY = downloaded, not yet started. APPLYING = an apply began and has not
    // finished (it crashed, the power went, or a file could not be replaced):
    // it is resumed, up to kMaxApplyTries times, rather than leaving a mixed
    // install behind that the version number says is complete.
    constexpr int kMaxApplyTries = 3;
    const fs::path ready    = fs::path(kDir) / "READY";
    const fs::path applying = fs::path(kDir) / "APPLYING";
    std::string to;
    int tries = 0;
    if (fs::exists(applying, ec)) {
        std::ifstream r(applying);
        std::getline(r, to);
        std::string t; std::getline(r, t);
        tries = std::atoi(t.c_str());
    } else if (fs::exists(ready, ec)) {
        std::ifstream r(ready);
        std::getline(r, to);
    } else {
        return false;
    }
    fs::remove(ready, ec);
    auto give_up = [&](const char* why) {
        fs::remove(applying, ec);
        fs::remove_all(fs::path(kDir) / "staging", ec);
        fs::remove(fs::path(kDir) / "plan.txt", ec);
        Log(std::string("[update] ") + why);
        return false;
    };
    if (to.empty() || CmpVer(to, KAIDAN_VER_STR) < 0) return give_up("nothing to apply");
    if (tries >= kMaxApplyTries) return give_up("gave up after repeated failures; run the installer to repair");
#ifdef _WIN32
    // One applier at a time: two quick launches must not both work on the files.
    HANDLE one = CreateMutexW(nullptr, TRUE, L"Local\\KaidanTCG_UpdateApply");
    if (!one) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(one); return false; }
    {
        std::ofstream a(applying, std::ios::trunc);
        a << to << "\n" << (tries + 1) << "\n";
    }

    const fs::path staging = fs::path(kDir) / "staging";
    const fs::path backup  = fs::path(kDir) / ("backup-" + to);
    struct Step { bool put; std::string oldsha, path; };
    std::vector<Step> steps;
    {
        std::ifstream plan(fs::path(kDir) / "plan.txt");
        std::string line;
        std::getline(plan, line);
        bool ended = false;
        while (std::getline(plan, line)) {
            if (line == "end") { ended = true; break; }
            if (line.size() < 5) continue;
            const size_t tab = line.find('\t', 4);
            if (tab == std::string::npos) continue;
            steps.push_back({ line.rfind("put ", 0) == 0, line.substr(4, tab - 4), line.substr(tab + 1) });
        }
        if (!ended) { CloseHandle(one); return give_up("the update plan was incomplete"); }
    }
    // The game itself LAST: if anything stops this part-way, the version that
    // starts next is still the old one, which resumes the apply.
    std::stable_partition(steps.begin(), steps.end(), [](const Step& st) {
        return st.path != "bin/kaidan-client.exe";
    });

    int put = 0, del = 0, kept = 0, failed = 0, done = 0;
    for (const Step& st : steps) {
        if (!SafeUpdatePath(st.path)) { ++failed; continue; }
        const fs::path target = st.path;
        const fs::path src = staging / st.path;
        if (st.put && !fs::exists(src, ec)) {
            // Moved in by an earlier, interrupted attempt.
            if (fs::exists(target, ec)) { ++done; continue; }
            ++failed; continue;
        }
        // The player changed this file themselves (a card edited in the card
        // editor, say): keep a copy before the update replaces or removes it.
        if (fs::exists(target, ec) && st.oldsha != "-" && FileSha256(target) != st.oldsha &&
            !fs::exists(backup / st.path, ec)) {
            fs::create_directories((backup / st.path).parent_path(), ec);
            fs::copy_file(target, backup / st.path, fs::copy_options::overwrite_existing, ec);
            ++kept;
        }
        if (st.put) {
            fs::create_directories(target.parent_path(), ec);
            const fs::path aside = target.string() + ".old";
            if (fs::exists(target, ec)) {
                // A running .exe or loaded .dll cannot be overwritten, but it
                // CAN be renamed: move it aside (removed next start).
                fs::remove(aside, ec);
                ec.clear();
                fs::rename(target, aside, ec);
                if (ec) { ec.clear(); fs::remove(target, ec); }
            }
            ec.clear();
            fs::rename(src, target, ec);
            if (ec) { ec.clear(); fs::copy_file(src, target, fs::copy_options::overwrite_existing, ec); }
            if (ec) {
                ++failed;
                // Put the original back if it was moved aside, so a failed file
                // is never simply missing.
                std::error_code e2;
                if (!fs::exists(target, e2) && fs::exists(aside, e2)) fs::rename(aside, target, e2);
                continue;
            }
            ++put;
            // Non-binaries moved aside can go straight away.
            if (target.parent_path().filename() != "bin") fs::remove(aside, ec);
        } else {
            fs::remove(target, ec);
            ++del;
        }
    }
    char msg[260];
    std::snprintf(msg, sizeof(msg), "[update] %s -> %s (attempt %d): %d replaced, %d removed, %d already done, "
                  "%d player-changed kept in %s, %d failed",
                  KAIDAN_VER_STR, to.c_str(), tries + 1, put, del, done, kept, backup.string().c_str(), failed);
    Log(msg);
    if (failed == 0) {
        // Complete: only now are the plan and the staging area let go.
        fs::remove_all(staging, ec);
        fs::remove(fs::path(kDir) / "plan.txt", ec);
        fs::remove(applying, ec);
    }
    // (With failures, APPLYING stays: the next start tries the failed files
    // again — usually a file another program held for a moment.)
    CloseHandle(one);
    if (failed != 0 && tries + 1 >= kMaxApplyTries) {
        give_up("some files could not be replaced; run the installer to repair");
        return false;   // carry on with whatever version this is
    }
    // Start the updated game and let this (old) one exit.
    return RestartToApply();
#else
    return false;
#endif
}

bool RestartToApply() {
#ifdef _WIN32
    wchar_t exe[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return false;
    // The renamed-aside copy is the one running; start the file at its old name.
    std::wstring path = exe;
    if (path.size() > 4 && path.compare(path.size() - 4, 4, L".old") == 0) path.resize(path.size() - 4);
    wchar_t cwd[MAX_PATH] = {};
    GetCurrentDirectoryW(MAX_PATH, cwd);
    std::wstring cmd = L"\"" + path + L"\" --after-pid " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(path.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, cwd, &si, &pi))
        return false;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return true;
#else
    return false;
#endif
}

} // namespace kaidan::updater
