// ─────────────────────────────────────────────────────────────────────────────
// net/bot_bridge.cpp  —  A WindBot opponent in a LAN room. See bot_bridge.hpp.
//
// The bridge speaks just enough of EdoPro's room protocol for WindBot:
//
//   packet   = u16 length (not counting itself), then a one-byte id + payload
//   CTOS     = what WindBot sends:  PLAYER_INFO, JOIN_GAME, UPDATE_DECK,
//              HS_READY, RESPONSE (plus chat / time-confirm, ignored)
//   STOC     = what we send:        JOIN_GAME (room rules), TYPE_CHANGE (its seat),
//              GAME_MSG (one core message, or a MSG_START / MSG_UPDATE_DATA that
//              an EdoPro server would have built itself)
//
// Core messages need no translation: Kaidan's core is EdoPro's, so the bytes the
// host already relays to a human guest are the bytes WindBot parses. What the
// bridge adds is what an EdoPro server adds — routing (a seat only sees its own
// prompts), hiding (the opponent's hand and face-down cards have no code), and
// board refreshes (WindBot reads ATK/DEF/position from MSG_UPDATE_DATA, which
// the server builds from core queries; the host's relay never carried those).
// ─────────────────────────────────────────────────────────────────────────────
#include "net/bot_bridge.hpp"
#include "net/repo_sync.hpp"
#include "duel_engine.hpp"
#include "card_db.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <windows.h>
  typedef SOCKET sock_t;
  #define BS_INVALID   INVALID_SOCKET
  #define BS_CLOSE(s)  ::closesocket(s)
  static bool bs_would_block() { return WSAGetLastError() == WSAEWOULDBLOCK; }
#else
  #include <sys/socket.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  #include <fcntl.h>
  #include <errno.h>
  typedef int sock_t;
  #define BS_INVALID   (-1)
  #define BS_CLOSE(s)  ::close(s)
  static bool bs_would_block() { return errno == EWOULDBLOCK || errno == EAGAIN; }
#endif

namespace fs = std::filesystem;

namespace kaidan::net::bot {
namespace {

// ── Protocol ids (YGOSharp.Network/Enums in WindBot) ─────────────────────────
constexpr uint8_t CTOS_RESPONSE    = 0x01;
constexpr uint8_t CTOS_UPDATE_DECK = 0x02;
constexpr uint8_t CTOS_PLAYER_INFO = 0x10;
constexpr uint8_t CTOS_JOIN_GAME   = 0x12;
constexpr uint8_t CTOS_SURRENDER   = 0x14;
constexpr uint8_t CTOS_HS_READY    = 0x22;
constexpr uint8_t STOC_GAME_MSG    = 0x01;
constexpr uint8_t STOC_JOIN_GAME   = 0x12;
constexpr uint8_t STOC_TYPE_CHANGE = 0x13;
constexpr uint8_t STOC_DUEL_START  = 0x15;
constexpr uint32_t kServerHandshake = 4043399681u;

// Core message ids (ocgapi_constants.h).
constexpr uint8_t MSG_RETRY = 1, MSG_HINT = 2, MSG_START = 4, MSG_UPDATE_DATA = 6;
constexpr uint8_t MSG_SHUFFLE_HAND = 33, MSG_SHUFFLE_EXTRA = 39, MSG_MOVE = 50,
                  MSG_SET = 54, MSG_DRAW = 90;
constexpr uint32_t POS_FACEDOWN = 0x0A;
constexpr uint8_t LOC_DECK = 0x01, LOC_HAND = 0x02, LOC_MZONE = 0x04, LOC_SZONE = 0x08,
                  LOC_GRAVE = 0x10, LOC_REMOVED = 0x20, LOC_EXTRA = 0x40,
                  LOC_OVERLAY = 0x80;
// Exactly the query fields WindBot's ClientCard.Update understands. Anything
// else it skips with BinaryReader.ReadChars, which miscounts binary bytes, so
// asking for more would desync its reader rather than tell it more.
constexpr uint32_t kQueryFlags =
    0x1 | 0x2 | 0x4 | 0x8 | 0x10 | 0x20 | 0x40 | 0x80 |      // code .. race
    0x100 | 0x200 | 0x400 | 0x800 |                          // atk/def, base atk/def
    0x10000 | 0x40000 | 0x80000 |                            // overlay, owner, status
    0x200000 | 0x400000 | 0x800000;                          // scales, link
constexpr uint32_t QUERY_POSITION = 0x2, QUERY_END = 0x80000000u;

// ── State ────────────────────────────────────────────────────────────────────
struct Bridge {
    bool        active = false;
    std::string name, deck_path, error;
    sock_t      listener = BS_INVALID;
    sock_t      conn     = BS_INVALID;
    uint16_t    port     = 0;
    std::vector<uint8_t> in, out;
    bool        joined = false, deck_sent = false, ready = false;
    int         seat = 1;                // the CORE seat the bot plays this duel
    bool        in_duel = false;
    // Every prompt forwarded to WindBot and not yet answered, oldest first.
    // WindBot answers each prompt it is sent exactly once, in order, so its
    // next response always belongs to the FRONT of this queue — not to the
    // latest prompt. The difference matters: the host sometimes settles one of
    // the bot's prompts itself (an empty chain window), and the bot's answer to
    // that one then arrives after the next prompt has gone out. Tagged with the
    // prompt it really answers, it can never be obeyed as the wrong decision.
    //
    // `settled` marks exactly that case, so the answer is discarded here rather
    // than sent on for the host to reject: any prompt of the bot's still waiting
    // when the core asks ANYTHING new was decided without it, because the host
    // cannot move past a bot prompt any other way.
    struct Prompt { uint8_t type; uint16_t serial; bool settled; };
    std::vector<Prompt> pending;
    bool        last_prompt_bot = false;
    std::vector<uint8_t> last_prompt;    // the bot's latest prompt, for MSG_RETRY
    int         retries = 0;
    FILE*       log = nullptr;
#ifdef _WIN32
    HANDLE      proc = nullptr;
    HANDLE      job  = nullptr;
#endif
};
Bridge g;

void Log(const char* fmt, ...) {
    if (!g.log) return;
    va_list ap; va_start(ap, fmt);
    std::vfprintf(g.log, fmt, ap);
    va_end(ap);
    std::fflush(g.log);
}

// ── Little-endian helpers ────────────────────────────────────────────────────
void Put8(std::vector<uint8_t>& v, uint8_t x) { v.push_back(x); }
void Put16(std::vector<uint8_t>& v, uint16_t x) { v.push_back((uint8_t)x); v.push_back((uint8_t)(x >> 8)); }
void Put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back((uint8_t)(x >> (8 * i))); }
uint16_t Rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t Rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
void Wr32(uint8_t* p, uint32_t x) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(x >> (8 * i)); }

std::string Hex(const std::vector<uint8_t>& b) {
    static const char* h = "0123456789ABCDEF";
    std::string s; s.reserve(b.size() * 2);
    for (uint8_t c : b) { s.push_back(h[c >> 4]); s.push_back(h[c & 15]); }
    return s;
}
std::vector<uint8_t> Unhex(const std::string& s) {
    auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    std::vector<uint8_t> b; b.reserve(s.size() / 2);
    for (size_t i = 0; i + 1 < s.size(); i += 2) {
        const int hi = nib(s[i]), lo = nib(s[i + 1]);
        if (hi < 0 || lo < 0) break;
        b.push_back((uint8_t)((hi << 4) | lo));
    }
    return b;
}

// ── Sending ──────────────────────────────────────────────────────────────────
void Flush() {
    while (!g.out.empty() && g.conn != BS_INVALID) {
        const int n = ::send(g.conn, (const char*)g.out.data(), (int)g.out.size(), 0);
        if (n > 0) { g.out.erase(g.out.begin(), g.out.begin() + n); continue; }
        if (n < 0 && bs_would_block()) return;     // the rest goes next frame
        Log("[bridge] send failed; link down\n");
        BS_CLOSE(g.conn); g.conn = BS_INVALID;
        return;
    }
}
void SendPacket(uint8_t id, const std::vector<uint8_t>& payload) {
    const size_t len = payload.size() + 1;
    if (len > 0xFFFF) { Log("[bridge] packet too large (%zu)\n", len); return; }
    Put16(g.out, (uint16_t)len);
    Put8(g.out, id);
    g.out.insert(g.out.end(), payload.begin(), payload.end());
    Flush();
}
void SendGameMsg(const uint8_t* msg, size_t len) {
    std::vector<uint8_t> p(msg, msg + len);
    SendPacket(STOC_GAME_MSG, p);
}

// The room's rules, in the shape WindBot's OnJoinGame reads. Only the handshake,
// the team sizes and the zone flags matter to it; the rest is read and dropped.
void SendJoinGame() {
    std::vector<uint8_t> p;
    Put32(p, 0);                 // banlist hash
    Put8(p, 0); Put8(p, 0);      // rule, mode
    Put8(p, 5);                  // duel rule (Master Rule 5)
    Put8(p, 0); Put8(p, 0);      // no deck check, no shuffle
    Put8(p, 0); Put8(p, 0); Put8(p, 0);
    Put32(p, 8000);              // start LP (informational)
    Put8(p, 5); Put8(p, 1);      // starting hand, draw per turn
    Put16(p, 0);                 // time limit
    Put32(p, 0);                 // align
    Put32(p, kServerHandshake);
    Put32(p, 0);                 // version (WindBot ignores it)
    Put32(p, 1); Put32(p, 1);    // one duelist per team
    Put32(p, 1);                 // best of
    Put32(p, 0x2000 | 0x4000);   // DUEL_EMZONE | DUEL_FSX_MMZONE: Master Rule 5 zones
    Put32(p, 0); Put32(p, 0);    // forbidden types, extra rules
    SendPacket(STOC_JOIN_GAME, p);
    // Seat 1, not the host. WindBot readies up in reply.
    SendPacket(STOC_TYPE_CHANGE, std::vector<uint8_t>{ 0x01 });
}

// ── Hiding what the bot's seat cannot see ────────────────────────────────────
// One location's query buffer with every record the bot may not read reduced
// to its position alone — what an EdoPro server sends for a face-down card.
std::vector<uint8_t> HideFacedown(const std::vector<uint8_t>& buf) {
    if (buf.size() < 4) return buf;
    std::vector<uint8_t> out(4, 0);
    size_t o = 4;
    while (o + 2 <= buf.size()) {
        const uint16_t first = Rd16(&buf[o]);
        if (first == 0) { Put16(out, 0); o += 2; continue; }     // empty slot
        const size_t start = o;
        uint32_t pos = 0; bool have_pos = false;
        while (o + 6 <= buf.size()) {
            const uint16_t sz = Rd16(&buf[o]);
            const uint32_t flag = Rd32(&buf[o + 2]);
            if (sz < 4 || o + 2 + sz > buf.size()) { o = buf.size(); break; }
            if (flag == QUERY_POSITION && sz >= 8) { pos = Rd32(&buf[o + 6]); have_pos = true; }
            o += 2 + sz;
            if (flag == QUERY_END) break;
        }
        if (have_pos && (pos & POS_FACEDOWN)) {
            Put16(out, 8); Put32(out, QUERY_POSITION); Put32(out, pos);
            Put16(out, 4); Put32(out, QUERY_END);
        } else {
            out.insert(out.end(), buf.begin() + (long)start, buf.begin() + (long)o);
        }
    }
    Wr32(out.data(), (uint32_t)(out.size()));
    return out;
}

// Board data before each of the bot's prompts — what an EdoPro server refreshes
// after every move. Its own hand and Extra Deck in full; the opponent's field,
// GY and banishment with face-down cards hidden; never the opponent's hand.
void SendRefresh() {
    const int me = g.seat, opp = 1 - g.seat;
    struct L { int con; uint8_t loc; bool hide; };
    const L locs[] = {
        { me,  LOC_MZONE, false }, { me,  LOC_SZONE, false }, { me,  LOC_HAND, false },
        { me,  LOC_GRAVE, false }, { me,  LOC_REMOVED, false }, { me,  LOC_EXTRA, false },
        { opp, LOC_MZONE, true  }, { opp, LOC_SZONE, true  },
        { opp, LOC_GRAVE, false }, { opp, LOC_REMOVED, true },
    };
    std::vector<uint8_t> buf;
    for (const L& l : locs) {
        if (!engine::QueryLocationRaw(l.con, l.loc, kQueryFlags, buf)) continue;
        const std::vector<uint8_t> body = l.hide ? HideFacedown(buf) : buf;
        std::vector<uint8_t> m;
        Put8(m, MSG_UPDATE_DATA); Put8(m, (uint8_t)l.con); Put8(m, l.loc);
        m.insert(m.end(), body.begin(), body.end());
        SendGameMsg(m.data(), m.size());
    }
}

// A prompt in the layout stock EdoPro sends, which is the one WindBot parses.
//
// Kaidan's core appends two bytes to every option of MSG_SELECT_CHAIN (whether
// it is optional, and its trigger/quick/forced shape — see playerop.cpp) for its
// own client. WindBot reads options at the stock 23-byte stride, so from the
// second option on it reads garbage and dereferences a card that is not there.
// Dropped here, the message is byte-for-byte what EdoPro would have sent.
std::vector<uint8_t> StockPrompt(const uint8_t* msg, size_t len) {
    constexpr uint8_t MSG_SELECT_CHAIN = 16;
    std::vector<uint8_t> m(msg, msg + len);
    if (len < 16 || msg[0] != MSG_SELECT_CHAIN) return m;
    // type(1) player(1) spe(1) forced(1) hint(4) hint(4) count(4), then options:
    // code(4) loc_info(10) desc(8) client_mode(1) + Kaidan's optional(1) shape(1).
    const uint32_t n = Rd32(msg + 12);
    constexpr size_t kStock = 23, kKaidan = 25;
    if (len != 16 + (size_t)n * kKaidan) return m;   // not the extended form: leave it
    m.assign(msg, msg + 16);
    for (uint32_t i = 0; i < n; ++i) {
        const uint8_t* e = msg + 16 + (size_t)i * kKaidan;
        m.insert(m.end(), e, e + kStock);
    }
    return m;
}

// Forward one core message to the bot, filtered as an EdoPro server would.
void RouteMessage(const uint8_t* msg, size_t len, uint16_t& serial) {
    if (len == 0) return;
    const uint8_t type = msg[0];
    const bool prompt = (type >= 10 && type <= 26) || (type >= 140 && type <= 143);
    if (prompt) {
        ++serial;   // the same count the host's engine keeps (see Process)
        for (Bridge::Prompt& pp : g.pending) pp.settled = true;   // see Bridge::Prompt
        const int player = len > 1 ? msg[1] : -1;
        g.last_prompt_bot = (player == g.seat);
        if (!g.last_prompt_bot) return;          // someone else's decision
        SendRefresh();
        const std::vector<uint8_t> stock = StockPrompt(msg, len);
        SendGameMsg(stock.data(), stock.size());
        g.pending.push_back(Bridge::Prompt{ type, serial, false });
        g.last_prompt = stock;
        g.retries = 0;
        Log("[bridge] -> prompt type %u #%u (%zu bytes)\n", type, serial, len);
        return;
    }
    std::vector<uint8_t> m(msg, msg + len);
    switch (type) {
    case MSG_RETRY:
        if (!g.last_prompt_bot) return;          // the human's mistake, not ours
        // The core does not repeat the prompt after a rejected answer; an
        // EdoPro server does, so the bot can try again. Same for us: the retry
        // notice, then the prompt once more, owed the same tag as before.
        Log("[bridge] core rejected the bot's answer (MSG_RETRY)\n");
        SendGameMsg(m.data(), m.size());
        if (!g.last_prompt.empty() && ++g.retries <= 5) {
            SendRefresh();
            SendGameMsg(g.last_prompt.data(), g.last_prompt.size());
            const uint16_t last_serial = serial;   // no new prompt has been counted since
            g.pending.push_back(Bridge::Prompt{ g.last_prompt[0], last_serial, false });
        }
        return;
    case MSG_HINT:
        if (len >= 3) {
            const uint8_t ht = m[1], pl = m[2];
            if ((ht == 1 || ht == 2 || ht == 3) && pl != g.seat) return;   // aimed at the other seat
            if (ht == 4 && pl == g.seat) return;                          // our own pick echoed
        }
        break;
    case MSG_DRAW:
        if (len >= 6 && m[1] != g.seat) {
            const uint32_t n = Rd32(&m[2]);
            for (uint32_t i = 0; i < n && 6 + i * 8 + 8 <= len; ++i) {
                uint8_t* c = &m[6 + i * 8];
                if (!(Rd32(c + 4) & 0x5)) Wr32(c, 0);   // face-down draw: no code
            }
        }
        break;
    case MSG_SHUFFLE_HAND:
    case MSG_SHUFFLE_EXTRA:
        if (len >= 6 && m[1] != g.seat) {
            const uint32_t n = Rd32(&m[2]);
            for (uint32_t i = 0; i < n && 6 + i * 4 + 4 <= len; ++i) Wr32(&m[6 + i * 4], 0);
        }
        break;
    case MSG_MOVE:
        // code(4) prev loc_info(10) cur loc_info(10) reason(4)
        if (len >= 25) {
            const uint8_t con = m[15], loc = m[16];
            const uint32_t pos = Rd32(&m[21]);
            if (con != g.seat && !(loc & (LOC_GRAVE | LOC_OVERLAY)) &&
                ((loc & (LOC_DECK | LOC_HAND)) || (pos & POS_FACEDOWN)))
                Wr32(&m[1], 0);
        }
        break;
    case MSG_SET:
        if (len >= 6 && m[5] != g.seat) Wr32(&m[1], 0);
        break;
    default:
        break;
    }
    SendGameMsg(m.data(), m.size());
}

// ── Receiving ────────────────────────────────────────────────────────────────
void HandlePacket(uint8_t id, const uint8_t* p, size_t n) {
    switch (id) {
    case CTOS_PLAYER_INFO: break;
    case CTOS_JOIN_GAME:
        Log("[bridge] bot joined; sending room\n");
        g.joined = true;
        SendJoinGame();
        break;
    case CTOS_UPDATE_DECK:
        g.deck_sent = true;
        Log("[bridge] bot sent its deck (%zu bytes)\n", n);
        break;
    case CTOS_HS_READY:
        g.ready = true;
        Log("[bridge] bot is ready\n");
        break;
    case CTOS_RESPONSE: {
        if (!g.in_duel || g.pending.empty()) { Log("[bridge] response with no prompt open; dropped\n"); break; }
        const Bridge::Prompt pr = g.pending.front();
        g.pending.erase(g.pending.begin());
        if (pr.settled) {
            Log("[bridge] late answer to type %u #%u; the host settled it already\n", pr.type, pr.serial);
            break;
        }
        // The relayed-response tag the host checks: 'K','B' (a bot), type, serial.
        std::vector<uint8_t> r = { 'K', 'B', pr.type,
                                   (uint8_t)(pr.serial & 0xFF), (uint8_t)(pr.serial >> 8) };
        r.insert(r.end(), p, p + n);
        {
            char hx[96] = ""; size_t k = 0;
            for (size_t i = 0; i < n && k + 4 < sizeof(hx); ++i)
                k += (size_t)std::snprintf(hx + k, sizeof(hx) - k, "%02X ", p[i]);
            Log("[bridge] answer to type %u #%u (%zu bytes): %s\n", pr.type, pr.serial, n, hx);
        }
        engine::FeedRelayedLine(Hex(r), true);
        break;
    }
    case CTOS_SURRENDER:
        Log("[bridge] bot surrendered (not handled yet)\n");
        break;
    default:
        break;
    }
}

void ReadSocket() {
    if (g.conn == BS_INVALID) return;
    uint8_t tmp[8192];
    for (int guard = 0; guard < 64; ++guard) {
        const int n = ::recv(g.conn, (char*)tmp, (int)sizeof(tmp), 0);
        if (n > 0) { g.in.insert(g.in.end(), tmp, tmp + n); continue; }
        if (n < 0 && bs_would_block()) break;
        Log("[bridge] bot disconnected\n");
        BS_CLOSE(g.conn); g.conn = BS_INVALID;
        break;
    }
    size_t o = 0;
    while (g.in.size() - o >= 3) {
        const uint16_t len = Rd16(&g.in[o]);
        if (len == 0) { o += 2; continue; }
        if (g.in.size() - o - 2 < len) break;
        HandlePacket(g.in[o + 2], &g.in[o + 3], (size_t)len - 1);
        o += 2 + len;
    }
    g.in.erase(g.in.begin(), g.in.begin() + (long)o);
}

void SetNonBlocking(sock_t s) {
#ifdef _WIN32
    u_long nb = 1; ::ioctlsocket(s, FIONBIO, &nb);
#else
    ::fcntl(s, F_SETFL, ::fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
}

// ── Finding and starting WindBot ─────────────────────────────────────────────
std::string FindWindBot() {
    const char* cands[] = { "bin/windbot/WindBot.exe", "windbot/WindBot.exe",
                            "third_party/windbot/bin/Release/WindBot.exe" };
    std::error_code ec;
    for (const char* c : cands)
        if (fs::exists(c, ec)) return fs::absolute(c, ec).string();
    return {};
}

// Every .cdb Kaidan reads cards from, so WindBot knows the custom cards too.
// Passed as WindBot's DbPaths: a base64 JSON array of absolute paths.
std::string DbPathsArg() {
    std::vector<std::string> paths;
    std::error_code ec;
    for (const char* root : { card_db::ExpansionsDir(), "repositories" }) {
        if (!fs::exists(root, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(root, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file(ec) || it->path().extension() != ".cdb") continue;
            // Text-highlight overlays carry no card rows; WindBot cannot load them.
            if (it->path().filename().string().find("Highlight") != std::string::npos) continue;
            if (net::repo_sync::PathInDisabledRepo(it->path().string())) continue;
            paths.push_back(fs::absolute(it->path(), ec).string());
        }
    }
    std::string json = "[";
    for (size_t i = 0; i < paths.size(); ++i) {
        if (i) json += ",";
        json += "\"";
        for (char c : paths[i]) { if (c == '\\' || c == '"') json += '\\'; json += c; }
        json += "\"";
    }
    json += "]";
    static const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < json.size(); i += 3) {
        const uint32_t v = ((uint8_t)json[i] << 16) | ((uint8_t)json[i + 1] << 8) | (uint8_t)json[i + 2];
        out += b64[(v >> 18) & 63]; out += b64[(v >> 12) & 63]; out += b64[(v >> 6) & 63]; out += b64[v & 63];
    }
    if (i < json.size()) {
        uint32_t v = (uint8_t)json[i] << 16;
        if (i + 1 < json.size()) v |= (uint8_t)json[i + 1] << 8;
        out += b64[(v >> 18) & 63]; out += b64[(v >> 12) & 63];
        out += (i + 1 < json.size()) ? b64[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

bool StartProcess(const std::string& exe) {
#ifdef _WIN32
    const fs::path dir = fs::path(exe).parent_path();
    // "Lucky" is WindBot's general-purpose AI: it plays whatever deck it is
    // given, summoning and activating what it legally can. Decks of our own
    // have no hand-written executor yet.
    std::string cmd = "\"" + exe + "\"";
    cmd += " \"Name=" + g.name + "\"";
    cmd += " Deck=Lucky";
    cmd += " \"DeckFile=" + g.deck_path + "\"";
    cmd += " Host=127.0.0.1 Port=" + std::to_string(g.port);
    cmd += " Chat=false Hand=0";
    cmd += " DbPaths=" + DbPathsArg();

    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    const std::string logpath = (dir / "windbot_log.txt").string();
    HANDLE out = CreateFileA(logpath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOA si{}; si.cb = sizeof(si);
    if (out != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = out; si.hStdError = out; si.hStdInput = nullptr;
    }
    PROCESS_INFORMATION pi{};
    std::vector<char> line(cmd.begin(), cmd.end()); line.push_back('\0');
    const std::string wd = dir.string();
    const BOOL ok = CreateProcessA(nullptr, line.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr, wd.c_str(), &si, &pi);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    if (!ok) { g.error = "WindBot could not be started."; return false; }
    // Tie the bot to this process: if Kaidan closes or crashes, Windows ends it.
    g.job = CreateJobObjectA(nullptr, nullptr);
    if (g.job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g.job, JobObjectExtendedLimitInformation, &li, sizeof(li));
        AssignProcessToJobObject(g.job, pi.hProcess);
    }
    CloseHandle(pi.hThread);
    g.proc = pi.hProcess;
    Log("[bridge] started WindBot (pid %lu) on port %u\n", (unsigned long)pi.dwProcessId, g.port);
    return true;
#else
    (void)exe;
    g.error = "Bots are only available on Windows.";
    return false;
#endif
}

} // namespace

bool Launch(const std::string& ydk_path, const std::string& name) {
    Stop();
    g = Bridge{};
    g.name = name; g.deck_path = ydk_path;
    const std::string exe = FindWindBot();
    if (exe.empty()) { g.error = "WindBot.exe was not found (expected in bin/windbot)."; return false; }
    g.log = std::fopen((fs::path(exe).parent_path() / "bridge_log.txt").string().c_str(), "w");

#ifdef _WIN32
    WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    g.listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g.listener == BS_INVALID) { g.error = "Could not open a local socket for the bot."; return false; }
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = 0;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);              // this machine only
    if (::bind(g.listener, (sockaddr*)&a, sizeof(a)) != 0 || ::listen(g.listener, 1) != 0) {
        BS_CLOSE(g.listener); g.listener = BS_INVALID;
        g.error = "Could not open a local socket for the bot."; return false;
    }
    socklen_t al = sizeof(a);
    ::getsockname(g.listener, (sockaddr*)&a, &al);
    g.port = ntohs(a.sin_port);
    SetNonBlocking(g.listener);
    if (!StartProcess(exe)) { BS_CLOSE(g.listener); g.listener = BS_INVALID; return false; }
    g.active = true;
    return true;
}

void Stop() {
    if (g.conn != BS_INVALID)     { BS_CLOSE(g.conn); g.conn = BS_INVALID; }
    if (g.listener != BS_INVALID) { BS_CLOSE(g.listener); g.listener = BS_INVALID; }
#ifdef _WIN32
    if (g.proc) { TerminateProcess(g.proc, 0); CloseHandle(g.proc); g.proc = nullptr; }
    if (g.job)  { CloseHandle(g.job); g.job = nullptr; }
#endif
    if (g.log) { std::fclose(g.log); g.log = nullptr; }
    const std::string keep_err = g.error;
    g = Bridge{};
    g.error = keep_err;
}

bool Active()    { return g.active; }
bool Ready()     { return g.active && g.ready && g.conn != BS_INVALID; }
bool Connected() { return g.active && g.conn != BS_INVALID; }
const std::string& Name()      { return g.name; }
const std::string& DeckPath()  { return g.deck_path; }
const std::string& LastError() { return g.error; }

void BeginDuel(int bot_seat, int start_lp, int main0, int extra0, int main1, int extra1) {
    if (!g.active) return;
    g.seat = bot_seat & 1;
    g.in_duel = true;
    g.pending.clear();
    g.last_prompt_bot = false;
    SendPacket(STOC_DUEL_START, {});
    // MSG_START as an EdoPro server builds it: whether this seat goes first,
    // both life totals, and each core seat's Main and Extra Deck sizes.
    std::vector<uint8_t> m;
    Put8(m, MSG_START);
    Put8(m, (uint8_t)(g.seat == 0 ? 0 : 1));
    Put32(m, (uint32_t)start_lp); Put32(m, (uint32_t)start_lp);
    Put16(m, (uint16_t)main0); Put16(m, (uint16_t)extra0);
    Put16(m, (uint16_t)main1); Put16(m, (uint16_t)extra1);
    SendGameMsg(m.data(), m.size());
    Log("[bridge] duel start: bot is core seat %d\n", g.seat);
}

void OnHostFrame(const std::string& hex) {
    if (!g.active || !g.in_duel || g.conn == BS_INVALID) return;
    const std::vector<uint8_t> b = Unhex(hex);
    if (b.size() < 2) return;
    uint16_t serial = Rd16(b.data());
    size_t o = 2;
    while (o + 4 <= b.size()) {
        const uint32_t len = Rd32(&b[o]); o += 4;
        if (len == 0 || o + len > b.size()) break;
        RouteMessage(&b[o], len, serial);
        o += len;
    }
}

void Pump() {
    if (!g.active) return;
    if (g.conn == BS_INVALID && g.listener != BS_INVALID && !g.joined) {
        const sock_t s = ::accept(g.listener, nullptr, nullptr);
        if (s != BS_INVALID) {
            g.conn = s;
            SetNonBlocking(g.conn);
            BS_CLOSE(g.listener); g.listener = BS_INVALID;   // one bot per bridge
            Log("[bridge] WindBot connected\n");
        }
    }
    ReadSocket();
    Flush();
#ifdef _WIN32
    if (g.proc && WaitForSingleObject(g.proc, 0) == WAIT_OBJECT_0 && g.conn == BS_INVALID) {
        DWORD code = 0; GetExitCodeProcess(g.proc, &code);
        Log("[bridge] WindBot exited (code %lu)\n", (unsigned long)code);
        if (!g.ready) g.error = "WindBot stopped before joining (see bin/windbot/windbot_log.txt).";
        CloseHandle(g.proc); g.proc = nullptr;
    }
#endif
}

} // namespace kaidan::net::bot
