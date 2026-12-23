// ─────────────────────────────────────────────────────────────────────────────
// replay.cpp — duel replays. See replay.hpp for the format and the idea.
//
// Everything here runs on the main thread: the engine hooks are called from
// engine::Process(), and playback is ticked from the duel screen's Render.
// ─────────────────────────────────────────────────────────────────────────────
#include "replay.hpp"
#include <chrono>
#include "duel_state.hpp"

#include "duel_engine.hpp"
#include "net/lan.hpp"
#include "prefs.hpp"
#include "profile.hpp"
#include "audio/sfx.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

// The core's own message ids, for grouping the recorded buffers into steps. The
// header is only on the include path when the core was found; a build without
// it cannot play a replay at all (StartPlayback refuses), so the fallbacks below
// exist only to keep this file compiling there. They are the canonical values.
#if defined(KAIDAN_HAVE_OCGCORE)
  #include "ocgapi_constants.h"
#endif
#ifndef MSG_WIN
  #define MSG_WIN 5
#endif
#ifndef MSG_NEW_TURN
  #define MSG_NEW_TURN 40
#endif
#ifndef MSG_NEW_PHASE
  #define MSG_NEW_PHASE 41
#endif
#ifndef MSG_MOVE
  #define MSG_MOVE 50
#endif
#ifndef MSG_POS_CHANGE
  #define MSG_POS_CHANGE 53
#endif
#ifndef MSG_SET
  #define MSG_SET 54
#endif
#ifndef MSG_SUMMONING
  #define MSG_SUMMONING 60
#endif
#ifndef MSG_SPSUMMONING
  #define MSG_SPSUMMONING 62
#endif
#ifndef MSG_FLIPSUMMONING
  #define MSG_FLIPSUMMONING 64
#endif
#ifndef MSG_CHAINING
  #define MSG_CHAINING 70
#endif
#ifndef MSG_CHAIN_SOLVED
  #define MSG_CHAIN_SOLVED 73
#endif
#ifndef MSG_DRAW
  #define MSG_DRAW 90
#endif
#ifndef MSG_DAMAGE
  #define MSG_DAMAGE 91
#endif
#ifndef MSG_RECOVER
  #define MSG_RECOVER 92
#endif
#ifndef MSG_ATTACK
  #define MSG_ATTACK 110
#endif
#ifndef MSG_BATTLE
  #define MSG_BATTLE 111
#endif

namespace fs = std::filesystem;

namespace kaidan::replay {

namespace {

const int    kFormatVersion = 1;
const size_t kKeepNewest    = 50;     // older NAMED replays are deleted
// The two recordings that are always kept, indexed by Kind. Each is overwritten
// by the next duel of its kind and by nothing else.
const char* const kLastFiles[2] = { "LastDuel.kdr", "LastTestHand.kdr" };
const char* const kPrefAlways  = "replay_always_save";
const uint8_t kMsgNewTurn   = 40;     // MSG_NEW_TURN (ocgapi_constants.h)

// ── Small text helpers ───────────────────────────────────────────────────────

std::string HexEncode(const uint8_t* data, size_t len) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(hex[(data[i] >> 4) & 0xF]);
        out.push_back(hex[data[i] & 0xF]);
    }
    return out;
}

void AppendIds(std::string& line, const std::vector<uint32_t>& ids) {
    char b[16];
    for (uint32_t id : ids) {
        std::snprintf(b, sizeof(b), " %u", (unsigned)id);
        line += b;
    }
}

std::vector<uint32_t> ParseIds(const std::string& s) {
    std::vector<uint32_t> out;
    const char* p = s.c_str();
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        char* end = nullptr;
        unsigned long v = std::strtoul(p, &end, 10);
        if (end == p) break;
        out.push_back((uint32_t)v);
        p = end;
    }
    return out;
}

// A name is one line of the header and part of a file name, so it must carry
// neither a line break nor anything a file system objects to.
std::string OneLine(const std::string& s) {
    std::string out;
    for (char c : s) out.push_back((c == '\n' || c == '\r') ? ' ' : c);
    return out;
}

// A typed name made safe to be a file name on Windows: no path separators, none
// of the characters the file system forbids, no control characters, no leading
// or trailing spaces or dots, and not one of the reserved device names. Bytes
// above ASCII become '_' — the paths in this file are narrow strings, and a name
// the ANSI code page cannot hold would fail to rename (or to list) later.
std::string SafeName(const std::string& in) {
    std::string out;
    for (char c : in) {
        const unsigned char u = (unsigned char)c;
        if (u < 0x20 || u == 0x7F) continue;
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') continue;
        out.push_back(u >= 0x80 ? '_' : c);
    }
    auto trim = [](std::string& t) {
        while (!t.empty() && (t.back() == ' ' || t.back() == '.')) t.pop_back();
        size_t i = 0;
        while (i < t.size() && (t[i] == ' ' || t[i] == '.')) ++i;
        t.erase(0, i);
    };
    trim(out);
    // The extension is added by the caller; typing it is not a mistake.
    if (out.size() >= 4) {
        std::string tail = out.substr(out.size() - 4);
        for (char& c : tail) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (tail == ".kdr") { out.erase(out.size() - 4); trim(out); }
    }
    if (out.size() > 60) { out.resize(60); trim(out); }
    std::string up;
    for (char c : out) up.push_back((c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c);
    static const char* const kReserved[] = {
        "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6",
        "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6",
        "LPT7", "LPT8", "LPT9" };
    for (const char* r : kReserved) if (up == r) { out += "_"; break; }
    return out;
}

void LocalTime(std::tm& out) {
    const std::time_t t = std::time(nullptr);
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
}

// ── The recorder ─────────────────────────────────────────────────────────────

struct Recorder {
    bool        armed = false;        // BeginRecording was called; no file yet
    StartInfo   info;
    std::FILE*  f = nullptr;
    std::chrono::steady_clock::time_point t0;
    std::string last_state[4];        // M0, M1, S0, S1 — the last one written
    int         turns = 0;
    bool        result_written = false;
};
Recorder    g_rec;
std::string g_opp_override;           // SetOpponentName, consumed by the next file
// The duel recorded most recently in THIS session is on disk as a Last* file and
// has not been copied to a name. A Last* file left by an earlier session is not
// this: it stays where it is, but nothing offers it as "the duel just played".
bool        g_unsaved = false;
Kind        g_unsaved_kind = Kind::Duel;
std::string g_last_saved;             // the name SaveLastAs last used
uint32_t    g_revision = 0;           // see Revision()

fs::path LastPath(Kind k) { return fs::path(Dir()) / kLastFiles[(int)k & 1]; }

// File names compare without case, as the file system this runs on does.
std::string Lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}
bool IsLastName(const fs::path& file) {
    const std::string n = Lower(file.filename().string());
    return n == Lower(kLastFiles[0]) || n == Lower(kLastFiles[1]);
}

uint32_t RecMs() {
    using namespace std::chrono;
    const auto d = duration_cast<milliseconds>(steady_clock::now() - g_rec.t0).count();
    return (d < 0) ? 0u : (uint32_t)d;
}

void WriteLine(const std::string& line) {
    if (!g_rec.f) return;
    std::fputs(line.c_str(), g_rec.f);
    std::fputc('\n', g_rec.f);
    // Every line, so a crash leaves everything up to the last buffer on disk.
    std::fflush(g_rec.f);
}

// Who the other player is, as well as this client can tell. The duel code is
// never told a name — the lobby holds the roster privately — so this asks the
// link: a guest's peer is the host, a host's peer is its guest. In a room with
// spectators or a tag roster that is "a name from the room", not a seat-exact
// answer, which is why SetOpponentName exists and wins when it was called.
std::string GuessOpponentName(bool is_test, int role) {
    if (!g_opp_override.empty()) return g_opp_override;
    if (is_test || role == 0) return "test";
    std::string name;
    if (role == 1 && net::lan::IsMultiHost()) {
        for (int s = 0; s < net::lan::kMaxGuests && name.empty(); ++s)
            if (net::lan::GuestConnected(s)) name = net::lan::GuestInfo(s).name;
    } else {
        name = net::lan::Peer().name;
    }
    if (name.empty()) name = "opponent";
    return name;
}

// Keep the newest kKeepNewest NAMED replays; the two Last* files are not
// counted and never removed. By the file's own timestamp: a saved replay
// carries whatever name the player gave it, so the names no longer sort by
// age. (A rename keeps the time the recording was last written; a copy is
// stamped when it is made.)
void Prune() {
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    for (auto& e : fs::directory_iterator(Dir(), ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec)) continue;
        if (e.path().extension() != ".kdr") continue;
        if (IsLastName(e.path())) continue;
        std::error_code tec;
        const fs::file_time_type t = fs::last_write_time(e.path(), tec);
        if (tec) continue;                      // unreadable: leave it alone
        files.emplace_back(t, e.path());
    }
    if (files.size() <= kKeepNewest) return;
    std::sort(files.begin(), files.end(),
              [](const std::pair<fs::file_time_type, fs::path>& a,
                 const std::pair<fs::file_time_type, fs::path>& b) { return a.first < b.first; });
    const size_t drop = files.size() - kKeepNewest;
    for (size_t i = 0; i < drop; ++i) {
        std::error_code rec;
        fs::remove(files[i].second, rec);
    }
    ++g_revision;
}

// Create the file and write the header. Called from the first RecordBuffer, by
// which time the role and the seat are set on every start path.
void OpenFile() {
    g_rec.armed = false;
    std::error_code ec;
    fs::create_directories(Dir(), ec);

    const int  role    = engine::GetNetRole();
    const bool is_test = g_rec.info.is_test;
    const std::string opp = OneLine(GuessOpponentName(is_test, role));
    g_opp_override.clear();

    std::tm tmv{};
    LocalTime(tmv);
    char date[40];
    std::strftime(date,  sizeof(date),  "%Y-%m-%d %H:%M:%S", &tmv);

    // Straight into the Last* file of this duel's kind, overwriting the duel
    // before it: that one was settled by BeginRecording (copied to a name if
    // Always save is on), and it is the only thing that ever replaces it.
    const Kind kind = is_test ? Kind::Test : Kind::Duel;
    const fs::path path = LastPath(kind);
    g_unsaved = false;
    g_rec.f = std::fopen(path.string().c_str(), "wb");
    if (!g_rec.f) {
        engine::DebugLog("[replay] could not create %s\n", path.string().c_str());
        return;
    }
    g_unsaved      = true;
    g_unsaved_kind = kind;
    ++g_revision;
    g_rec.t0 = std::chrono::steady_clock::now();
    for (auto& s : g_rec.last_state) s.clear();
    g_rec.turns = 0;
    g_rec.result_written = false;

    char b[96];
    std::snprintf(b, sizeof(b), "KDR %d", kFormatVersion);          WriteLine(b);
    WriteLine(std::string("date ") + date);
    WriteLine("me "  + OneLine(profile::Name()));
    WriteLine("opp " + opp);
    std::snprintf(b, sizeof(b), "role %d", role);                    WriteLine(b);
    std::snprintf(b, sizeof(b), "test %d", is_test ? 1 : 0);         WriteLine(b);
    std::snprintf(b, sizeof(b), "seat %d", engine::LocalSeat() & 1); WriteLine(b);
    std::snprintf(b, sizeof(b), "tag %d %d %d", engine::IsTagDuel() ? 1 : 0,
                  engine::TagTeam(), engine::TagDuelist());          WriteLine(b);
    std::snprintf(b, sizeof(b), "lp %d", g_rec.info.start_lp);       WriteLine(b);
    std::snprintf(b, sizeof(b), "hand %d", g_rec.info.starting_hand); WriteLine(b);
    static const char* const kDeckKeys[4] = { "d0m", "d0e", "d1m", "d1e" };
    for (int p = 0; p < 2; ++p) {
        std::string m = kDeckKeys[p * 2];     AppendIds(m, g_rec.info.main[p]);  WriteLine(m);
        std::string e = kDeckKeys[p * 2 + 1]; AppendIds(e, g_rec.info.extra[p]); WriteLine(e);
    }
    WriteLine("begin");
    engine::DebugLog("[replay] recording to %s\n", path.string().c_str());
}

// ── Reading a file back ──────────────────────────────────────────────────────

struct Header {
    int  role = 0;
    int  seat = 0;
    bool tag = false;
    int  team = 0, duelist = 0;
    int  lp = 8000;
    std::vector<uint32_t> main[2], extra[2];
};

struct Rec {
    uint32_t    ms = 0;
    bool        state = false;   // false: a message buffer; true: a field-state line
    std::string text;            // ready to hand to the engine as-is
};

bool ParseMs(const std::string& line, size_t& pos, uint32_t& ms) {
    // "<K> <ms> ..." — pos starts just past the kind letter and its space.
    const char* p = line.c_str() + pos;
    char* end = nullptr;
    const unsigned long v = std::strtoul(p, &end, 10);
    if (end == p) return false;
    ms = (uint32_t)v;
    pos = (size_t)(end - line.c_str());
    if (pos < line.size() && line[pos] == ' ') ++pos;
    return true;
}

// ── Playback time is ACTION time, not wall-clock time ────────────────────────
// A recording stamps every line with when it happened, idle stretches included:
// a player who sat on a prompt for ten seconds put ten seconds into the file.
// Playback does not honour those gaps. Each action is fed as soon as the engine
// has finished showing the one before it (its own paced hold), with at least
// kBaseGapSec between two actions, so a replay runs at the engine's own pace.
// The times the player sees — the progress bar, the clock, the length in the
// Replays list — are on that same scale: kStepMs per action, from ParseFile, so
// nothing on screen still counts the recorded waits.
constexpr uint32_t kStepMs     = 500;
constexpr float    kBaseGapSec = 0.40f;   // the engine's default action hold
bool BufferStartsStep(const std::string& hex, size_t first_byte = 2);

// One pass over a file. `recs` may be null (the browser only wants the header
// and the totals). Every line is written whole and ends in a line break, so a
// last line WITHOUT one was cut mid-write by a crash: it is dropped, rather
// than trusting that half a buffer happens to fail to parse. A file with no R
// line is not an error — the recording simply ends there (has_result false).
bool ParseFile(const std::string& path, Entry& e, Header* h, std::vector<Rec>* recs) {
    // A shared replay is a stranger's file. Even a very long duel is a few MB;
    // anything past this is refused before a byte of it is read.
    {
        std::error_code sec;
        const auto sz = fs::file_size(fs::path(path), sec);
        if (sec || sz > 64ull * 1024ull * 1024ull) return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string line;
    if (!std::getline(in, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("KDR ", 0) != 0) return false;
    if (std::atoi(line.c_str() + 4) != kFormatVersion) return false;

    e = Entry{};
    e.path = path;
    e.file = fs::path(path).filename().string();
    e.name = fs::path(path).stem().string();
    e.is_last = IsLastName(fs::path(path));
    Header hd;
    bool began = false;
    uint32_t vms = 0;            // action time (see kStepMs)
    bool     seen_step = false;  // the first action does not open a gap
    while (std::getline(in, line)) {
        if (in.eof()) break;                // no line break after it: cut mid-write
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (!began) {
            if (line == "begin") { began = true; continue; }
            const size_t sp = line.find(' ');
            const std::string key = line.substr(0, sp);
            const std::string val = (sp == std::string::npos) ? std::string() : line.substr(sp + 1);
            if      (key == "date") e.date = val;
            else if (key == "me")   e.me = val;
            else if (key == "opp")  e.opponent = val;
            else if (key == "test") e.is_test = (std::atoi(val.c_str()) != 0);
            else if (key == "role") { hd.role = std::atoi(val.c_str()); e.role = hd.role; }
            else if (key == "seat") hd.seat = std::atoi(val.c_str()) & 1;
            else if (key == "lp")   hd.lp = std::atoi(val.c_str());
            else if (key == "tag") {
                int t = 0, team = 0, du = 0;
                std::sscanf(val.c_str(), "%d %d %d", &t, &team, &du);
                hd.tag = (t != 0); hd.team = team & 1; hd.duelist = du & 1;
            }
            else if (key == "d0m") hd.main[0]  = ParseIds(val);
            else if (key == "d0e") hd.extra[0] = ParseIds(val);
            else if (key == "d1m") hd.main[1]  = ParseIds(val);
            else if (key == "d1e") hd.extra[1] = ParseIds(val);
            continue;                       // unknown keys are a newer writer's; skip
        }
        if (line.size() < 3 || line[1] != ' ') continue;
        const char kind = line[0];
        size_t pos = 2;
        uint32_t ms = 0;
        if (!ParseMs(line, pos, ms)) continue;
        if (kind == 'T') {
            const int n = std::atoi(line.c_str() + pos);
            if (n > e.turns) e.turns = n;
        } else if (kind == 'R') {
            const int r = std::atoi(line.c_str() + pos);
            e.has_result = true;
            e.result = (r > 0) ? 1 : (r < 0 ? -1 : 0);
        } else if (kind == 'B') {
            // "<serial> <hex>" → the wire form a guest is sent: two serial bytes
            // (little-endian) in front of the buffer, all as one hex string.
            const char* p = line.c_str() + pos;
            char* end = nullptr;
            const unsigned long serial = std::strtoul(p, &end, 10);
            if (end == p || *end != ' ') continue;
            const std::string hex(end + 1);
            if (hex.empty() || (hex.size() & 1)) continue;   // cut short by a crash
            // Action time: every action after the first is kStepMs later. The
            // same rule BuildSteps uses, so step i starts at i * kStepMs.
            if (BufferStartsStep(hex, 0)) {
                if (seen_step) vms += kStepMs;
                seen_step = true;
            }
            if (recs) {
                const uint8_t sb[2] = { (uint8_t)(serial & 0xFF), (uint8_t)((serial >> 8) & 0xFF) };
                Rec r; r.ms = vms; r.state = false;
                r.text = HexEncode(sb, 2) + hex;
                recs->push_back(std::move(r));
            }
        } else if (kind == 'Q' && recs) {
            // "<M|S><player> <hex>" is already the line ApplyFieldStateLine takes.
            const std::string rest = line.substr(pos);
            const size_t sp = rest.find(' ');
            if (rest.size() < 4 || sp != 2) continue;
            if ((rest.size() - 3) & 1) continue;             // cut short by a crash
            Rec r; r.ms = vms; r.state = true; r.text = rest;
            recs->push_back(std::move(r));
        }
    }
    // The length a viewer sits through: the last action's start, plus one more
    // action's worth for it to play out.
    e.total_ms = seen_step ? vms + kStepMs : 0;
    if (!began) return false;
    if (h) *h = std::move(hd);
    return true;
}

// ── The player ───────────────────────────────────────────────────────────────

// What a queued request asks the next Tick to do. One at a time: a second
// request made before the first has run replaces it, which is what a player
// clicking faster than the frame rate means anyway.
enum class Req { None, StepForward, StepBack, Seek, Rebuild };

struct Player {
    bool             active = false;
    Entry            entry;
    Header           hdr;             // kept: a seek starts the mirror again from it
    std::vector<Rec> recs;
    // steps[i] is the index of step i's first line; step i ends where i+1 begins.
    std::vector<size_t> steps;
    size_t           next = 0;
    double           clock_ms = 0.0;
    bool             paused = false;
    int              speed = 1;
    // Lines before this index are fed regardless of the clock (a Step Forward);
    // 0 when no step is being fed.
    size_t           feed_to = 0;
    // Seconds (at 1x) before the next action may start — see kBaseGapSec.
    float            gap_left = 0.0f;
    double           played_sec = 0.0;   // wall time spent playing (for the log)
    int              prev_host_seat = 0;
    bool             view_opp = false;   // watched from the other chair
    Req              req = Req::None;
    int              req_step = 0;
    bool             seek_flag = false;  // a rebuild happened; see TakeSeekFlag
};
Player g_play;
const Entry g_no_entry{};
const std::string g_no_name;

// ── Steps ────────────────────────────────────────────────────────────────────

bool IsStepMessage(uint8_t type) {
    switch (type) {
        case MSG_MOVE: case MSG_DRAW:
        case MSG_SUMMONING: case MSG_SPSUMMONING: case MSG_FLIPSUMMONING:
        case MSG_SET: case MSG_CHAINING: case MSG_CHAIN_SOLVED: case MSG_POS_CHANGE:
        case MSG_ATTACK: case MSG_BATTLE: case MSG_DAMAGE: case MSG_RECOVER:
        case MSG_NEW_TURN: case MSG_NEW_PHASE:
            return true;
        // Not MSG_WIN: the win belongs to the action that caused it (the damage,
        // the empty draw). As its own step it was an action with nothing to see —
        // and in a hand test, where the win is ignored, Step Back from the very
        // end appeared to do nothing at all.
        default:
            return false;
    }
}

int HexNib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// Does this message-buffer line carry any message that begins an action? Only
// the framing is read — the same [u32 length][u8 type][payload] walk the
// engine's Process() and RecordBuffer make, the length counting the type byte —
// straight off the hex, after the two prompt-serial bytes at the front.
// `first_byte` is 2 for a fed line (serial bytes in front), 0 for a file's hex.
bool BufferStartsStep(const std::string& hex, size_t first_byte) {
    const size_t nbytes = hex.size() / 2;
    auto byte_at = [&](size_t i) -> uint32_t {
        const int hi = HexNib(hex[i * 2]), lo = HexNib(hex[i * 2 + 1]);
        return (hi < 0 || lo < 0) ? 0u : (uint32_t)((hi << 4) | lo);
    };
    size_t off = first_byte;
    while (off + 5 <= nbytes) {
        const uint32_t mlen = byte_at(off) | (byte_at(off + 1) << 8) |
                              (byte_at(off + 2) << 16) | (byte_at(off + 3) << 24);
        if (mlen == 0 || mlen > nbytes - off - 4) break;
        if (IsStepMessage((uint8_t)byte_at(off + 4))) return true;
        off += 4 + (size_t)mlen;
    }
    return false;
}

// Cards that go together (destroyed at once, or sent off a Deck) are one action, though each has a line of its own.
int RunKind(const std::string& hex) {
    std::vector<uint8_t> b;
    for (size_t i = 4; i + 1 < hex.size(); i += 2) {             // past the prompt serial
        const int hi = HexNib(hex[i]), lo = HexNib(hex[i + 1]);
        if (hi < 0 || lo < 0) return 0;
        b.push_back((uint8_t)((hi << 4) | lo));
    }
    return engine::RunKind(b.data(), (uint32_t)b.size());
}

// Build the step table. The first action does not open a second step: whatever
// came before it (there is normally nothing) belongs with it, so step 0 is
// never an empty-looking preamble.
void BuildSteps(Player& p) {
    p.steps.clear();
    p.steps.push_back(0);
    bool seen = false;
    int  in_run = 0;
    for (size_t i = 0; i < p.recs.size(); ++i) {
        const Rec& r = p.recs[i];
        if (r.state) continue;
        const int  run = RunKind(r.text);
        const bool joins = run && run == in_run;
        in_run = run;
        if (joins || !BufferStartsStep(r.text)) continue;
        if (seen) p.steps.push_back(i);
        seen = true;
    }
}

size_t StepEnd(const Player& p, int step) {
    if (step < 0) return 0;
    if ((size_t)step + 1 < p.steps.size()) return p.steps[(size_t)step + 1];
    return p.recs.size();
}

// The step holding line `idx`.
int StepOfLine(const Player& p, size_t idx) {
    if (p.steps.empty()) return 0;
    const auto it = std::upper_bound(p.steps.begin(), p.steps.end(), idx);
    return (int)(it - p.steps.begin()) - 1;
}

// ── Feeding ──────────────────────────────────────────────────────────────────

// ── Field-state lines: applied at their own moment, once ─────────────────────
// A state line ("Q") is a snapshot of one zone row taken right after the moves
// recorded before it, and the recording writes a row only when it CHANGES. So
// each line has exactly one right moment: when every message line before it has
// been parsed and none after it has. It is applied then, once, and the feed
// waits for that moment rather than running past it:
//   * applied later (after a newer move) it puts the board back in the past —
//     re-applying the last line every frame deleted every monster summoned
//     after an "all zones empty" line ("once they reach the zone they
//     disappear");
//   * dropped instead, the change it carried (an ATK boost, a negation) is
//     lost until that row next changes — the recording never repeats it.
// The message lines are fed straight into the engine's inbox; RelayInboxEmpty
// says every one of them has been parsed.
void FeedOne(const Rec& r) {
    if (!r.state) engine::FeedRelayedLine(r.text, /*is_response=*/false);
    else          engine::ApplyFieldStateLine(r.text);
}

// Run the engine until its inbox is empty, releasing every pacing hold at once.
// Process() returns early while a hold is up and PaceTick is what lets go of
// one (and re-enters Process itself), so the two are alternated until neither
// has anything left. Stops by itself once the stream names a winner.
void DrainEngine() {
    for (int guard = 0; guard < 400000; ++guard) {
        if (engine::PaceActive()) { engine::PaceTick(3600.0f); continue; }
        engine::Process();
        if (!engine::PaceActive()) break;
    }
}

// Feed every line before `end` at once (a rebuild), each state line at its own
// moment: everything before it is parsed first. Puts the clock where the last
// line was recorded, so the time readout and the lines still to come agree.
void FeedUpTo(Player& p, size_t end) {
    if (end > p.recs.size()) end = p.recs.size();
    while (p.next < end) {
        const Rec& r = p.recs[p.next++];
        if (r.state) DrainEngine();
        FeedOne(r);
    }
    if (p.next > 0) {
        const double at = (double)p.recs[p.next - 1].ms;
        if (at > p.clock_ms || p.next == end) p.clock_ms = at;
    }
    if (p.next >= p.recs.size()) p.clock_ms = (double)p.entry.total_ms;
}

// Put the engine into the guest mirror the header describes, seen from the
// chair the view asks for. The same three steps a real guest's START handler
// runs, in the same order. No turn clock: its numbers were the host's and are
// not in the stream.
bool StartMirror(Player& p) {
    const Header& h = p.hdr;
    if (!engine::StartGuestDuel(h.main[0], h.extra[0], h.main[1], h.extra[1], h.lp, 0))
        return false;
    engine::SetNetRole(2 /* Guest */);
    // The local seat is the whole of "whose eyes": the stream is the raw one and
    // names every card, and the screen shows face-up the hand of the seat
    // LocalSeat() reports. A guest's seat is the one the host does NOT hold, so
    // the recorder's chair is SetHostSeat(1 - seat) and the other chair is
    // SetHostSeat(seat). In a tag duel the seat is the team.
    if (h.tag) engine::SetTagSeat(p.view_opp ? (1 - h.team) : h.team, h.duelist);
    else       engine::SetHostSeat(p.view_opp ? h.seat : (1 - h.seat));
    // A hand test was recorded with NO opponent (seat 1 owns no cards). The core
    // decks that seat out during the opening deal and announces a win, which the
    // live engine ignores in that mode — and that ignored announcement is in the
    // file. The mirror must be in the same mode, or playback ends on a bogus
    // "Victory" the moment the first hand is dealt.
    if (p.entry.is_test && h.main[1].empty()) duel::Current().no_opponent = true;
    // A guest answers by sending. There is nobody to send to, and with these
    // empty the engine's one response path for a guest does nothing at all.
    // Every real duel start installs its own callbacks again.
    engine::SetNetSendCallbacks({}, {});
    engine::SetNetStateCallback({});
    return true;
}

// Start the mirror again and bring it, at once and without a sound, to the
// board as it stood when line `upto` was about to be fed. This is every way of
// going backwards, and of changing chair: the engine cannot rewind, so the
// stream is parsed again from its first line.
void RebuildTo(Player& p, size_t upto) {
    if (upto > p.recs.size()) upto = p.recs.size();
    // Hundreds of buffers go through the parser in one call here, and each one
    // would play its cue. The scratch mute is the one the transition curtain
    // uses; App asserts its own level again on the next presented frame.
    const bool was_suspended = sfx::Suspended();
    sfx::SetSuspended(true);
    const auto rb_t0 = std::chrono::steady_clock::now();
    // And each one would write (and flush) its log lines a second time. Every
    // one of them was logged when it was first fed; the catch-up says nothing.
    engine::SetLogMuted(true);
    if (StartMirror(p)) {
        p.next = 0;
        p.clock_ms = 0.0;
        p.feed_to = 0;
        FeedUpTo(p, upto);
        DrainEngine();
        p.seek_flag = true;
    }
    engine::SetLogMuted(false);
    // Measured, because "replay the stream from the start" sounds expensive and
    // the honest answer is a number: this line says how long a jump backwards
    // actually took and over how many recorded lines.
    engine::DebugLog("[replay] rebuilt to line %u of %u in %.2f ms\n", (unsigned)upto,
                     (unsigned)p.recs.size(),
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - rb_t0).count());
    sfx::SetSuspended(was_suspended);
}

} // namespace

// ── Recording ────────────────────────────────────────────────────────────────

void BeginRecording(const StartInfo& info) {
    // A replay being watched starts a guest mirror through the same engine call
    // a real guest does; that must not record itself.
    if (g_play.active) return;
    // The duel before this one, if it was never settled: a test duel's Restart
    // comes through here without leaving the screen.
    DuelLeft();
    g_rec.info  = info;
    g_rec.armed = true;
}

void RecordBuffer(const void* msg, uint32_t len, uint16_t prompt_serial) {
    if (!g_rec.armed && !g_rec.f) return;
    if (g_play.active || !msg || len == 0) return;
    // A spectator records nothing. The stream it is sent names every card, and
    // a replay plays back from a player's chair — a spectator's recording would
    // show both players' hidden hands and Sets.
    if (engine::IsSpectator()) { g_rec.armed = false; return; }
    if (g_rec.armed) OpenFile();
    if (!g_rec.f) return;

    const uint8_t* b = (const uint8_t*)msg;
    const uint32_t ms = RecMs();
    char head[40];
    std::snprintf(head, sizeof(head), "B %u %u ", (unsigned)ms, (unsigned)prompt_serial);
    WriteLine(head + HexEncode(b, len));

    // Count turns for the browser. The framing is the core's own —
    // [u32 length][u8 type][payload], the length counting the type byte — and
    // only the type is read, so this cannot disagree with the engine's parse.
    uint32_t off = 0;
    while (off + 5 <= len) {
        const uint32_t mlen = (uint32_t)b[off] | ((uint32_t)b[off + 1] << 8) |
                              ((uint32_t)b[off + 2] << 16) | ((uint32_t)b[off + 3] << 24);
        if (mlen == 0 || mlen > len - off - 4) break;
        if (b[off + 4] == kMsgNewTurn) {
            ++g_rec.turns;
            char t[40];
            std::snprintf(t, sizeof(t), "T %u %d", (unsigned)ms, g_rec.turns);
            WriteLine(t);
        }
        off += 4 + mlen;
    }
}

void RecordFieldState(char kind, int player, const uint8_t* buf, uint32_t len) {
    // Nothing before the first message buffer: the file does not exist yet, and
    // a state line ahead of the deal describes an empty board anyway.
    if (!g_rec.f || g_play.active || !buf || len == 0) return;
    if (kind != 'M' && kind != 'S') return;
    const int idx = ((kind == 'S') ? 2 : 0) + (player & 1);
    std::string hex = HexEncode(buf, len);
    if (hex == g_rec.last_state[idx]) return;      // the host re-queries every frame
    char head[40];
    std::snprintf(head, sizeof(head), "Q %u %c%d ", (unsigned)RecMs(), kind, player & 1);
    WriteLine(head + hex);
    g_rec.last_state[idx] = std::move(hex);
}

void NoteResult(int outcome) {
    if (!g_rec.f || g_rec.result_written || g_play.active) return;
    g_rec.result_written = true;
    char b[40];
    std::snprintf(b, sizeof(b), "R %u %d", (unsigned)RecMs(),
                  (outcome > 0) ? 1 : (outcome < 0 ? -1 : 0));
    WriteLine(b);
}

void FinishRecording() {
    g_rec.armed = false;
    if (g_rec.f) {
        std::fclose(g_rec.f);
        g_rec.f = nullptr;
    }
}

void SetOpponentName(const std::string& name) { g_opp_override = name; }

// ── Keeping the duel that was just recorded ──────────────────────────────────

bool AlwaysSave()            { return prefs::GetBool(kPrefAlways, false); }
void SetAlwaysSave(bool on)  { prefs::SetBool(kPrefAlways, on); }
const std::string& LastSavedName() { return g_last_saved; }

const char* LastFileName(Kind kind) { return kLastFiles[(int)kind & 1]; }
bool IsLastFile(const std::string& path) { return IsLastName(fs::path(path)); }
bool HasLast(Kind kind) {
    std::error_code ec;
    return fs::exists(LastPath(kind), ec);
}
bool HasUnsaved()  { return g_unsaved; }
Kind UnsavedKind() { return g_unsaved_kind; }

std::string NextAutoName() {
    std::tm tmv{};
    LocalTime(tmv);
    std::error_code ec;
    char b[48];
    for (int n = 1; n < 100000; ++n) {
        std::snprintf(b, sizeof(b), "replay%02d-%02d-%02d-%d",
                      tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_year % 100, n);
        if (!fs::exists(fs::path(Dir()) / (std::string(b) + ".kdr"), ec)) break;
    }
    return b;
}

bool SaveLastAs(Kind kind, const std::string& name, std::string* err) {
    auto fail = [&](const char* why) { if (err) *err = why; return false; };
    const bool current = g_unsaved && g_unsaved_kind == kind;
    // The copy should be the whole duel. Every line is already flushed, so this
    // is not about losing data: closing just stops the saved replay and the
    // Last* file from differing by whatever is recorded after this moment.
    if (g_rec.f && ((g_rec.info.is_test ? Kind::Test : Kind::Duel) == kind)) FinishRecording();
    std::error_code ec;
    const fs::path from = LastPath(kind);
    if (!fs::exists(from, ec)) return fail("There is no replay to save.");

    std::string base = SafeName(name);
    if (base.empty()) base = NextAutoName();
    std::string final_name = base;
    for (int n = 2; n < 100000; ++n) {
        if (!fs::exists(fs::path(Dir()) / (final_name + ".kdr"), ec)) break;
        final_name = base + "-" + std::to_string(n);
    }
    ec.clear();
    fs::copy_file(from, fs::path(Dir()) / (final_name + ".kdr"), ec);
    if (ec) return fail("The replay could not be saved.");
    if (current) g_unsaved = false;
    g_last_saved = final_name;
    ++g_revision;
    engine::DebugLog("[replay] saved as %s.kdr\n", final_name.c_str());
    Prune();
    return true;
}

void DuelLeft() {
    FinishRecording();
    if (!g_unsaved) return;
    // Kept under an auto name without being asked. Whether or not that works,
    // the Last* file is still there; nothing is deleted on the way out.
    if (AlwaysSave()) SaveLastAs(g_unsaved_kind, std::string(), nullptr);
    g_unsaved = false;
}

// ── The saved replays ────────────────────────────────────────────────────────

const char* Dir() { return "replays"; }

std::vector<Entry> List() {
    std::vector<Entry> out;
    std::error_code ec;
    if (!fs::exists(Dir(), ec)) return out;
    for (auto& de : fs::directory_iterator(Dir(), ec)) {
        if (ec) break;
        if (!de.is_regular_file(ec)) continue;
        if (de.path().extension() != ".kdr") continue;
        Entry e;
        if (ParseFile(de.path().string(), e, nullptr, nullptr)) out.push_back(std::move(e));
    }
    // The two that are always kept first (the duel before the test), then by
    // the date in the header (year first, so the text sorts by age): the file
    // name is the player's own and says nothing about when.
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        if (a.is_last != b.is_last) return a.is_last;
        if (a.is_last && a.is_test != b.is_test) return !a.is_test;
        if (a.date != b.date) return a.date > b.date;
        return a.file > b.file;
    });
    return out;
}

bool Delete(const std::string& path) {
    // Only ever a .kdr inside the replay folder, whatever string arrives here —
    // and never one of the two that are always kept.
    const fs::path p(path);
    if (p.extension() != ".kdr") return false;
    if (IsLastName(p)) return false;
    std::error_code ec;
    const bool ok = fs::remove(fs::path(Dir()) / p.filename(), ec);
    if (ok) ++g_revision;
    return ok;
}

bool Rename(const std::string& path, const std::string& new_name, std::string* err) {
    auto fail = [&](const char* why) { if (err) *err = why; return false; };
    const fs::path src(path);
    if (src.extension() != ".kdr") return fail("That is not a replay.");
    const fs::path from = fs::path(Dir()) / src.filename();
    std::error_code ec;
    if (!fs::exists(from, ec)) return fail("That replay is no longer there.");

    const std::string base = SafeName(new_name);
    if (base.empty()) return fail("Type a name for the replay.");
    const fs::path to = fs::path(Dir()) / (base + ".kdr");
    if (IsLastName(to)) return fail("That name is kept for the latest duel.");
    const bool is_last = IsLastName(from);
    // The same name again (in any case) is not a change.
    if (!is_last && Lower(to.filename().string()) == Lower(from.filename().string())) {
        if (to.filename() == from.filename()) { g_last_saved = base; return true; }
        fs::rename(from, to, ec);           // only the capitals differ
        if (ec) return fail("The replay could not be renamed.");
        ++g_revision;
        g_last_saved = base;
        return true;
    }
    if (fs::exists(to, ec)) return fail("A replay with that name already exists.");
    ec.clear();
    if (is_last) {
        // The latest duel stays where it is; the name goes on a copy. If it is
        // still being written, close it first so the copy is the whole thing.
        if (g_rec.f && Lower(LastPath(g_rec.info.is_test ? Kind::Test : Kind::Duel).filename().string()) ==
                       Lower(from.filename().string()))
            FinishRecording();
        fs::copy_file(from, to, ec);
        if (ec) return fail("The replay could not be saved under that name.");
        ++g_revision;
        g_last_saved = base;
        Prune();
        return true;
    }
    fs::rename(from, to, ec);
    if (ec) return fail("The replay could not be renamed.");
    ++g_revision;
    g_last_saved = base;
    return true;
}

uint32_t Revision() { return g_revision; }

uint64_t FolderStamp() {
    // FNV-1a over every replay's name, size and write time. Nothing is opened:
    // this is what the Replays window polls about once a second to learn that
    // the folder changed under it (a file dropped in, renamed or removed in
    // Explorer), and only then are the headers read again.
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) {
        for (int i = 0; i < 8; ++i) { h ^= (v >> (i * 8)) & 0xFFu; h *= 1099511628211ull; }
    };
    std::error_code ec;
    if (!fs::exists(Dir(), ec)) return h;
    uint64_t count = 0;
    for (auto& de : fs::directory_iterator(Dir(), ec)) {
        if (ec) break;
        std::error_code fec;
        if (!de.is_regular_file(fec)) continue;
        if (de.path().extension() != ".kdr") continue;
        ++count;
        // Summed per file, so the order the directory is walked in is no part
        // of the answer.
        uint64_t fh = 1469598103934665603ull;
        for (char c : de.path().filename().string()) { fh ^= (unsigned char)c; fh *= 1099511628211ull; }
        const auto t = fs::last_write_time(de.path(), fec);
        if (!fec) fh ^= (uint64_t)t.time_since_epoch().count() * 0x9E3779B97F4A7C15ull;
        const auto sz = fs::file_size(de.path(), fec);
        if (!fec) fh += (uint64_t)sz * 0xC2B2AE3D27D4EB4Full;
        h += fh;
    }
    mix(count);
    return h;
}

// ── Playback ─────────────────────────────────────────────────────────────────

bool Playing() { return g_play.active; }

bool StartPlayback(const std::string& path, std::string* err) {
    auto fail = [&](const char* why) { if (err) *err = why; return false; };
    if (!engine::CoreAvailable())
        return fail("This build has no rules core, so it cannot read a replay.");

    Entry e;
    Header h;
    std::vector<Rec> recs;
    if (!ParseFile(path, e, &h, &recs)) return fail("That replay could not be read.");
    if (recs.empty())                   return fail("That replay is empty.");

    if (g_play.active) StopPlayback();
    DuelLeft();                         // nothing is recorded while one is watched

    g_play = Player{};
    g_play.entry = std::move(e);
    g_play.hdr   = std::move(h);
    g_play.recs  = std::move(recs);
    BuildSteps(g_play);
    g_play.prev_host_seat = engine::HostSeat();
    // Set BEFORE the engine is touched: StartGuestDuel's recording hook reads it.
    g_play.active = true;

    if (!StartMirror(g_play)) {
        g_play = Player{};
        return fail("The replay could not be started.");
    }
    engine::DebugLog("[replay] playing %s (%u lines, %u steps, %u ms)\n",
                     g_play.entry.file.c_str(), (unsigned)g_play.recs.size(),
                     (unsigned)g_play.steps.size(), (unsigned)g_play.entry.total_ms);
    return true;
}

void StopPlayback() {
    if (!g_play.active) return;
    const int prev = g_play.prev_host_seat;
    g_play = Player{};                  // Playing() is false from here
    engine::SetNetRole(0);              // also ends tag mode
    engine::SetHostSeat(prev);
}

void Tick(float dt) {
    if (!g_play.active) return;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;           // a hitch must not skip a stretch of duel
    Player& p = g_play;

    // A queued step, seek or change of chair, carried out here — at the top of a
    // frame, before the screen has read anything from the board.
    if (p.req != Req::None) {
        const Req req = p.req;
        p.req = Req::None;
        if (req == Req::StepForward) {
            // The lines of one step, as fast as the engine takes them. Only the
            // recorded WAITS are skipped: the engine still paces what it parses,
            // so the screen plays this step's own animations as it would have.
            // Fed by the loop below (feed_to), so its state lines keep their
            // moments; the clock jumps to the step's end at once.
            if (p.next < p.recs.size()) {
                p.feed_to = StepEnd(p, StepOfLine(p, p.next));
                if (p.feed_to > 0 && p.feed_to <= p.recs.size()) {
                    const double at = (double)p.recs[p.feed_to - 1].ms;
                    if (at > p.clock_ms) p.clock_ms = at;
                }
            }
        } else if (req == Req::StepBack) {
            if (p.next > 0) {
                const int cur = StepOfLine(p, p.next - 1);
                if (cur > 0) RebuildTo(p, StepEnd(p, cur - 1));
            }
        } else if (req == Req::Seek) {
            int st = p.req_step;
            if (st < 0) st = 0;
            if (st >= (int)p.steps.size()) st = (int)p.steps.size() - 1;
            RebuildTo(p, StepEnd(p, st));
        } else if (req == Req::Rebuild) {
            RebuildTo(p, p.next);       // same moment, other chair
        }
    }

    // The clock runs while playing, but never past the next line still to be
    // fed: it shows where the replay IS, and an action held up by the engine's
    // pacing is not yet an action that has happened.
    if (!p.paused) p.gap_left -= dt * (float)p.speed;
    if (!p.paused && p.next < p.recs.size()) {
        p.clock_ms += (double)dt * 1000.0 * (double)p.speed;
        const double cap = (double)p.recs[p.next].ms;
        if (p.clock_ms > cap) p.clock_ms = cap;
    }
    // Lines are fed at the ENGINE's pace, not the recording's (see kStepMs):
    //   * playing: the next line goes in once the engine has parsed everything
    //     before it and let go of its paced hold, and a line that starts a new
    //     action also waits out kBaseGapSec since the last one began. The waits
    //     a player spent thinking or away are simply not there;
    //   * a Step Forward feeds its step's lines (feed_to) as fast as the engine
    //     takes them;
    //   * paused: nothing.
    // A state line always waits until every line before it has been parsed;
    // everything after it waits with it.
    for (int fed = 0; p.next < p.recs.size() && fed < 512; ++fed) {
        const Rec& r = p.recs[p.next];
        const bool stepping = p.next < p.feed_to;
        if (!stepping && p.paused) break;
        if (r.state && !engine::RelayInboxEmpty()) break;
        const bool starts = std::binary_search(p.steps.begin(), p.steps.end(), p.next);
        if (!stepping) {
            if (!engine::RelayInboxEmpty() || engine::PaceActive()) break;
            if (starts && p.gap_left > 0.0f) break;
        }
        if (starts) p.gap_left = kBaseGapSec;
        FeedOne(r);
        ++p.next;
        if ((double)r.ms > p.clock_ms) p.clock_ms = (double)r.ms;
        // Parsed now, so the next line can see whether it raised a hold.
        if (!stepping) engine::Process();
    }
    if (!p.paused) p.played_sec += dt;
    if (p.next >= p.recs.size()) {
        if (p.clock_ms < (double)p.entry.total_ms)
            engine::DebugLog("[replay] reached the end after %.1f s of playing (%d actions)\n",
                             p.played_sec, (int)p.steps.size());
        p.clock_ms = (double)p.entry.total_ms;
    }
    if (p.feed_to && p.next >= p.feed_to) p.feed_to = 0;
    // The engine holds watchable actions for a real-time beat. The screen ticks
    // that at 1x; at 2x and 4x the rest is added here so the holds shrink with
    // the clock instead of the queue backing up behind them.
    if (!p.paused && p.speed > 1) engine::PaceTick(dt * (float)(p.speed - 1));
    engine::Process();
}

bool Paused()              { return g_play.paused; }
void SetPaused(bool paused) { g_play.paused = paused; }
int  Speed()               { return g_play.speed; }
void SetSpeed(int speed)   { g_play.speed = (speed >= 4) ? 4 : (speed >= 2 ? 2 : 1); }

uint32_t ElapsedMs() { return g_play.active ? (uint32_t)g_play.clock_ms : 0u; }
uint32_t TotalMs()   { return g_play.active ? g_play.entry.total_ms : 0u; }
bool     Finished()  { return g_play.active && g_play.next >= g_play.recs.size(); }

const Entry& Current() { return g_play.active ? g_play.entry : g_no_entry; }

// ── Stepping and seeking ─────────────────────────────────────────────────────

int StepCount()   { return g_play.active ? (int)g_play.steps.size() : 0; }
int CurrentStep() {
    if (!g_play.active || g_play.next == 0) return 0;
    return StepOfLine(g_play, g_play.next - 1);
}

void StepForward() {
    if (!g_play.active) return;
    g_play.paused = true;
    g_play.req = Req::StepForward;
}

void StepBack() {
    if (!g_play.active) return;
    g_play.paused = true;
    g_play.req = Req::StepBack;
}

void SeekToStep(int step) {
    if (!g_play.active) return;
    g_play.req = Req::Seek;
    g_play.req_step = step;
}

int StepAtMs(uint32_t ms) {
    if (!g_play.active || g_play.steps.empty()) return 0;
    const Player& p = g_play;
    int best = 0;
    for (size_t i = 0; i < p.steps.size(); ++i) {
        if (p.steps[i] < p.recs.size() && p.recs[p.steps[i]].ms <= ms) best = (int)i;
        else break;
    }
    return best;
}

bool TakeSeekFlag() {
    if (!g_play.active || !g_play.seek_flag) return false;
    g_play.seek_flag = false;
    return true;
}

// ── Which chair ──────────────────────────────────────────────────────────────

bool CanViewOpponent(const char** why) {
    if (why) *why = nullptr;
    if (!g_play.active) return false;
    // A hand test has one player. The second seat owns no cards and never acts.
    if (g_play.entry.is_test && g_play.hdr.main[1].empty()) {
        if (why) *why = "This was a solo hand test: there is no other side to watch from.";
        return false;
    }
    // Recorded as a GUEST is fine too: the host relays each core buffer to its
    // guests verbatim (nothing is filtered per seat), so a guest's file holds
    // the same bytes the host's does.
    return true;
}

void SetViewOpponent(bool on) {
    if (!g_play.active || g_play.view_opp == on) return;
    if (on && !CanViewOpponent(nullptr)) return;
    g_play.view_opp = on;
    g_play.req = Req::Rebuild;
}

bool ViewOpponent() { return g_play.active && g_play.view_opp; }

const std::string& NearName() {
    if (!g_play.active) return g_no_name;
    return g_play.view_opp ? g_play.entry.opponent : g_play.entry.me;
}
const std::string& FarName() {
    if (!g_play.active) return g_no_name;
    return g_play.view_opp ? g_play.entry.me : g_play.entry.opponent;
}

} // namespace kaidan::replay
