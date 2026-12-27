// ─────────────────────────────────────────────────────────────────────────────
// screen_lan.cpp  —  LAN game browser: host / search / join / lobby.
//
// Connectivity only (no duel logic yet). Mirrors EdoPro's LAN flow: a host opens
// a port and is discoverable; others Refresh to find hosts (shown by port),
// select one, and Join. Two connected peers == a lobby.
// ─────────────────────────────────────────────────────────────────────────────

#include "screens/all_screens.hpp"
#include "prefs.hpp"
#include "audio/sfx.hpp"
#include "app.hpp"
#include "ui/theme.hpp"
#include "ui/fonts.hpp"
#include "ui/settings_overlay.hpp"
#include "ui/textures.hpp"
#include "ui/chrome.hpp"
#include "ui/skin.hpp"
#include "ui/fit.hpp"
#include "net/lan.hpp"
#include "net/bot_bridge.hpp"
#include "profile.hpp"
#include "deck_store.hpp"
#include "deck_check.hpp"
#include "card_db.hpp"
#include "duel_engine.hpp"
#include "duel_state.hpp"
#include "dev_net.hpp"
#include "imgui.h"
// SDL_timer.h, NOT SDL.h. On Windows, SDL.h pulls in SDL_main.h, which does
//     #define main SDL_main
// and this file is full of `d.main` / `mine.main` — DeckData's main-deck vector.
// Every one of them became `d.SDL_main` and the MSVC build failed with
// "'SDL_main': is not a member of 'kaidan::DeckData'". It compiled cleanly on the
// container because SDL only defines that macro on platforms where it hijacks
// main(), which Linux is not — the same class of trap as `near`/`far`/`small`
// from minwindef.h and X11's `#define Status int`.
//
// SDL_timer.h has SDL_GetTicks and Uint32 and does not include SDL_main.h.
#include <SDL_timer.h>
#include <filesystem>
#include <cstring>
#include <cmath>      // std::sin — the scanning dot's pulse
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <string>
#include <deque>      // the avatar send queue
#include <utility>

namespace kaidan {

using theme::S;
namespace lan = net::lan;

// ── A WindBot opponent in a Single room (see net/bot_bridge.hpp) ─────────────
// Host only. The bot holds the seat the host is not in; its deck is one of the
// host's own .ydk files, loaded here for the core and handed to WindBot by path.
namespace {
int         g_bot_slot       = -1;     // roster seat the bot holds, -1 = none
std::string g_bot_deck;                // deck name (decks/<name>.ydk)
bool        g_bot_deck_loaded = false;
bool        g_bot_ready_seen  = false;
bool        g_bot_dirty       = false; // roster needs re-broadcasting
std::string g_bot_error;
}

namespace mplobby {
namespace {
ui::host_dialog::Options g_pending;
bool                     g_have_pending = false;
Screen                   g_lobby = Screen::LAN;
}
void SetPendingOptions(const ui::host_dialog::Options& o) {
    g_pending = o; g_have_pending = true;
}
void   SetLobbyScreen(Screen s) { g_lobby = s; }
Screen LobbyScreen()            { return g_lobby; }
bool   IsOnline()               { return g_lobby == Screen::MPLobby; }
Screen BrowserScreen()          { return IsOnline() ? Screen::Multiplayer : Screen::LAN; }

namespace {
MatchInfo g_match;
NextDuel  g_next;
// ── One duel, one win ────────────────────────────────────────────────────────
// The duel_no whose result has already been counted; 0 = none yet.
//
// A finished duel is REPORTED more than once, and not by accident. A guest's
// "FFD" reaches the host alone, so the host relays it onward to everybody else
// — and lan::Broadcast fans out to every live guest, the one that sent it
// included. So the forfeiting guest scores the duel locally when it clicks, and
// then scores it a SECOND time a frame later when its own concession comes back
// around. Only on that one machine: the host counts once, the other guests
// count once. Aimer, after a 1-1 best-of-3: "it said he lost entirely and to
// leave the game ... the host still had option to go to the next duel."
//
// Excluding the sender from the relay would fix that ONE route. The invariant
// is bigger than the route: a duel has exactly one result, whatever says so and
// however often. A clock running out on the same frame a player concedes is the
// same double-count with no echo in it at all, and both of those calls are in
// RenderForfeitConfirm today, one after the other.
//
// So the guard lives here, next to the score it protects, rather than in the
// duel screen. It needs no explicit reset: MatchNextDuel moves duel_no on, which
// reopens it, and the two functions that rewind duel_no clear it by hand.
int g_scored_duel = 0;
int g_scored_side = -1;   // and which side it was given to
}

const MatchInfo& Match() { return g_match; }

void MatchBegin(int best_of, int core0_side) {
    g_match = MatchInfo{};
    g_match.best_of = (best_of >= 3) ? 3 : 1;
    g_match.duel_no = 1;
    g_match.core0   = (core0_side == 1) ? 1 : 0;
    g_match.live    = true;
    // duel_no goes BACK to 1 here, so the guard has to be told. Without this a
    // fresh match's first duel would be silently unscorable whenever the last
    // thing the previous match scored was its own duel 1 — a single-duel match,
    // or a best-of-3 that was abandoned after one.
    g_scored_duel = 0;
    g_scored_side = -1;
}

void MatchNextDuel(int core0_side) {
    if (!g_match.live) return;
    ++g_match.duel_no;
    g_match.core0 = (core0_side == 1) ? 1 : 0;
}

bool MatchRecordWin(int side, bool authoritative) {
    if (!g_match.live || (side != 0 && side != 1)) return false;
    if (g_scored_duel == g_match.duel_no) {
        // Already counted. Normally nothing to do — but an AUTHORITATIVE result
        // that names the other side is the host telling us our provisional answer
        // lost the race, and it outranks ours. Move the win rather than adding
        // one: this duel still produced exactly one.
        if (!authoritative || g_scored_side == side) return false;
        --g_match.wins[g_scored_side];
        ++g_match.wins[side];
        g_scored_side = side;
        return true;
    }
    g_scored_duel = g_match.duel_no;
    g_scored_side = side;
    ++g_match.wins[side];
    return true;
}

bool MatchDuelScored() { return g_match.live && g_scored_duel == g_match.duel_no; }

int MatchNeeded() { return (g_match.best_of >= 3) ? 2 : 1; }

void MatchStartDuel(int best_of, int core0_side) {
    // The handover flag is the whole test — inferring "duel two" from the score
    // would call duel two of a 0-0 best-of-3 a fresh match.
    if (g_next.pending && g_match.live && MatchWinner() < 0) MatchNextDuel(core0_side);
    else                                                     MatchBegin(best_of, core0_side);
    ClearNextDuel();
}

void MatchClinch(int side) {
    if (!g_match.live || (side != 0 && side != 1)) return;
    const int need = MatchNeeded();
    if (g_match.wins[side] < need) g_match.wins[side] = need;
}

int MatchWinner() {
    if (!g_match.live) return -1;
    const int need = MatchNeeded();
    if (g_match.wins[0] >= need) return 0;
    if (g_match.wins[1] >= need) return 1;
    return -1;
}

void MatchClear() { g_match = MatchInfo{}; g_next = NextDuel{}; g_scored_duel = 0; g_scored_side = -1; }

void SetNextDuel(int winner_side, int loser_side, int duel_no) {
    g_next.pending = true;
    g_next.winner  = winner_side;
    g_next.chooser = loser_side;
    g_next.duel_no = duel_no;
}
const NextDuel& PeekNextDuel() { return g_next; }
void ClearNextDuel()           { g_next = NextDuel{}; }
}

// ── Coming back to the room for a REMATCH ────────────────────────────────────
//
// The duel's result screen sends a player here with the connection untouched —
// the same road as the gap between two duels of a best-of-3 — when the MATCH is
// over and they asked to play again. There is no message for that and none is
// needed: a rematch is simply the host pressing START DUEL again, through the
// roll, exactly as it did the first time.
//
// What does need care is the READY flags. They are still standing from before
// the duel, on every machine, so without this the host could press START the
// moment it arrived — at a guest who is still reading the result on the duel
// screen, which drops lobby lines on the floor. So everybody who comes back this
// way stands down and readies again; that second READY is the "yes, again" a
// rematch needs from both sides.
//
// The two players do not arrive together, and whichever is first is talking to
// a duel screen that is not listening. So for as long as this window is open a
// GUEST keeps its RDY in agreement with what the host's ROSTER says about it,
// re-sending the ordinary RDY line (and its deck) when they differ. Nothing new
// goes over the wire: RDY is idempotent and the host already answers it with a
// fresh ROSTER.
namespace {
bool  g_rematch_sync  = false;   // back from a finished match; cleared when the room ends
bool  g_rematch_hello = false;   // one-shot: announce / re-broadcast on the first frame back
float g_rematch_timer = 0.0f;    // seconds our RDY has disagreed with the host's roster

// The tail of a WATCH line: " <deck0> <extra0> <deck1> <extra1>", the SIZES of
// each core seat's Deck and Extra Deck at the start. A spectator is never told
// the decks themselves (that is hidden information), only how big the piles are,
// so its board can draw the right number of card backs instead of empty zones.
// An older spectator reads the first three numbers and ignores the rest.
std::string WatchPileSizes(const std::vector<uint32_t>& m0, const std::vector<uint32_t>& e0,
                           const std::vector<uint32_t>& m1, const std::vector<uint32_t>& e1) {
    return " " + std::to_string(m0.size()) + " " + std::to_string(e0.size()) +
           " " + std::to_string(m1.size()) + " " + std::to_string(e1.size());
}
}

// ═════════════════════════════════════════════════════════════════════════════
//  THE "X" LINES — capability, shared avatars, one-click rematch
// ═════════════════════════════════════════════════════════════════════════════
//
// Client-to-client lines added after the room protocol had shipped, so they are
// built to be invisible to a build that predates them:
//
//   * Every one starts with "X". Both room pumps in this file are if/else
//     chains of exact prefixes with no final else, and the duel screen's pumps
//     act only on CLK / CLKOUT / CHM / FFD / FF* / M / R / Q — so an older
//     client reads an X line, matches nothing, and drops it. (Never name one
//     with a leading "FF": the duel pump treats ANY line starting FF as a
//     forfeit.)
//   * Nothing is sent to a peer until that peer has said it understands it.
//     "XCAP <ver> <bits>" is the hello: a guest sends it with its NAME, a host
//     answers every arrival with its own. Until a peer's XCAP has been seen its
//     capability bits are zero and it is treated exactly as before.
//   * The relay server forwards room lines opaquely (#ALL / #TO / #MSG carry
//     any text), so none of this needed a server change.
//
// The lines themselves are documented in kaidan-server/protocol.md.
//
// Peers are numbered for the avatar store: 0 is the host, 1 + transport slot is
// a guest. A guest only ever talks to the host, so the host passes each guest's
// avatar on to the others and says who sits where ("XSEAT").
namespace mplobby {
namespace {
constexpr int kCapRematch = 1;
constexpr int kCapAvatar  = 2;
constexpr int kMyCaps     = kCapRematch | kCapAvatar;

// Base64 characters per XAV D line. A multiple of four, and small: the LAN
// transport writes each line with one best-effort send, and the relay's limit
// (64 KiB a line) is far above this.
constexpr size_t kAvChunk     = 720;
constexpr int    kAvMaxChunks = 128;
// How fast avatar lines leave, in bytes a second. Far under the relay's
// 64 KiB/s budget, so an avatar in flight can never starve duel traffic or
// trip the server's rate limit; a full-size image still arrives in under two
// seconds.
constexpr float  kAvBytesPerSec = 20000.0f;

struct AvRx {                 // one image arriving, in pieces
    bool        open   = false;
    int         xfer   = 0;
    int         bytes  = 0;   // the size its sender declared
    int         chunks = 0;
    int         next   = 0;   // the piece we expect
    std::string b64;
};

struct XState {
    // ── Capability ───────────────────────────────────────────────────────────
    int host_caps     = 0;                 // guest: what the host understands
    int guest_caps[4] = { 0, 0, 0, 0 };    // host: per transport slot

    // ── Avatars ──────────────────────────────────────────────────────────────
    int      seat_pid[4] = { -1, -1, -1, -1 };   // guest: peer id in each seat
    AvRx     rx[profile::kMaxPeers];
    double   rx_start[4] = { -10.0, -10.0, -10.0, -10.0 };  // host: last avatar begun, per guest
    std::deque<std::pair<int, std::string>> tx;  // (target, line); target -1 = the host
    float    tx_budget = 0.0f;
    uint32_t seen_rev  = 0;       // profile::AvatarRevision() last looked at
    bool     dirty     = false;   // ours changed and has not gone out yet
    bool     sent_any  = false;   // guest: sent once for this connection
    double   change_at = 0.0;
    int      xfer_seq  = 0;

    // ── Rematch ──────────────────────────────────────────────────────────────
    // rm_ok / rm_opp / rm_name are a snapshot the room takes every frame, so
    // they describe the duel that was launched from it. The rest belongs to
    // one result screen and is wiped whenever the room is on screen.
    bool rm_ok   = false;     // 1v1, and the opponent's build understands XRM
    int  rm_opp  = -1;        // host: the opponent's transport slot
    char rm_name[32] = "";
    bool rm_mine = false;     // we asked
    bool rm_peer = false;     // they asked
    bool rm_gone = false;     // they said they are leaving
    bool rm_go   = false;     // both asked; the host has said go
    bool rm_took = false;     // ...and the duel screen has acted on it
    // Tag (Double) rooms: four players, so a vote. The host keeps each guest's
    // answer and tells the room the tally ("XRM 3 <n>"); go is said when all
    // four have asked.
    bool rm_tag  = false;
    bool rm_gin[4]   = { false, false, false, false };   // host: guest slot is in this duel
    bool rm_gvote[4] = { false, false, false, false };   // host: ...and has asked
    int  rm_votes = 0;        // players who have asked, us included
    bool  rm_auto   = false;  // back in the room to start again without clicks
    float rm_auto_t = 0.0f;
    bool  touched   = false;  // anything above may be non-default
};
XState g_x;

void XReset() {
    if (!g_x.touched) return;
    g_x = XState{};
    profile::PeerClearAll();
}

// Drop queued lines for one target that carry one peer's avatar. Used before
// queueing a newer version of the same thing, and when a guest goes.
void XPurge(int target, int pid) {
    char pre[24];
    std::snprintf(pre, sizeof(pre), "XAV %d ", pid);
    for (auto it = g_x.tx.begin(); it != g_x.tx.end(); ) {
        if (it->first == target && (pid < 0 || it->second.rfind(pre, 0) == 0)) it = g_x.tx.erase(it);
        else ++it;
    }
}

// Queue one avatar for one target. kind: 0 none, 1 emblem, 2 image.
void XQueueLines(int target, int pid, int kind, int emblem, const std::string& png) {
    g_x.touched = true;
    XPurge(target, pid);
    char h[64];
    if (kind == 2 && !png.empty() && png.size() <= profile::kAvatarMaxBytes) {
        const std::string b64 = profile::Base64Encode(png);
        const int chunks = (int)((b64.size() + kAvChunk - 1) / kAvChunk);
        const int xfer   = (++g_x.xfer_seq) & 0x7FFF;
        std::snprintf(h, sizeof(h), "XAV %d I %d %d %d", pid, xfer, (int)png.size(), chunks);
        g_x.tx.emplace_back(target, std::string(h));
        for (int i = 0; i < chunks; ++i) {
            std::snprintf(h, sizeof(h), "XAV %d D %d %d ", pid, xfer, i);
            g_x.tx.emplace_back(target, std::string(h) + b64.substr((size_t)i * kAvChunk, kAvChunk));
        }
    } else if (kind == 1) {
        std::snprintf(h, sizeof(h), "XAV %d E %d", pid, emblem);
        g_x.tx.emplace_back(target, std::string(h));
    } else {
        std::snprintf(h, sizeof(h), "XAV %d N", pid);
        g_x.tx.emplace_back(target, std::string(h));
    }
}

// Our own avatar: the image when one is in use, the emblem otherwise.
void XQueueLocal(int target, int pid) {
    std::string png;
    if (profile::EncodedAvatar(png)) XQueueLines(target, pid, 2, 0, png);
    else                             XQueueLines(target, pid, 1, profile::Avatar(), std::string());
}

// Somebody else's, out of the store — the host passing a guest's on.
void XQueuePeer(int target, int pid) {
    XQueueLines(target, pid, profile::PeerKind(pid), profile::PeerEmblem(pid),
                profile::PeerImage(pid));
}

// Host: a guest's avatar changed (or went). Tell every OTHER guest that
// understands avatars.
void XRelayPeer(int from_slot, int pid) {
    for (int g = 0; g < 4; ++g)
        if (g != from_slot && lan::GuestConnected(g) && (g_x.guest_caps[g] & kCapAvatar))
            XQueuePeer(g, pid);
}

// Host: transport slot `slot` changed hands (joined or left). Whatever we knew
// about its previous occupant is gone, and the other guests are told so —
// otherwise the next player to take the slot would wear the last one's face
// until their own arrived.
void XGuestReset(int slot) {
    if (slot < 0 || slot >= 4) return;
    g_x.touched = true;
    const int pid = slot + 1;
    g_x.guest_caps[slot] = 0;
    g_x.rx_start[slot]   = -10.0;
    g_x.rx[pid]          = AvRx{};
    XPurge(slot, -1);
    const bool had = (profile::PeerKind(pid) != 0);
    profile::PeerClear(pid);
    if (had) XRelayPeer(slot, pid);
    if (slot == g_x.rm_opp) { g_x.rm_peer = false; g_x.rm_go = false; }
    if (g_x.rm_tag && g_x.rm_gin[slot]) {
        // One of the four left: there is no rematch for this table any more.
        g_x.rm_gvote[slot] = false;
        g_x.rm_gone = true;
        g_x.rm_go   = false;
        for (int g = 0; g < 4; ++g)
            if (g != slot && g_x.rm_gin[g] && lan::GuestConnected(g)) lan::SendTo(g, "XRM 0");
    }
}

// One "XAV <pid> <op> ..." body (already past "XAV "). from_slot is the guest
// it came from when we are the host, -1 when it came from the host.
//
// Everything here is a stranger's input. Each field is range-checked, an image
// has to arrive as exactly the pieces its header promised, in order, and the
// finished bytes still have to get through profile::PeerSetImage — which
// checks the PNG itself — before anything is drawn. Anything wrong abandons
// the transfer and leaves what was shown before.
void XAvatarLine(int from_slot, const char* body) {
    int pid = -1, n = -1;
    char op = 0;
    if (std::sscanf(body, "%d %c%n", &pid, &op, &n) < 2 || n < 0) return;
    const char* rest = body + n;
    const bool i_host = (from_slot >= 0);
    if (i_host) {
        if (from_slot >= 4) return;
        // A guest speaks for itself and nobody else, whatever id it wrote.
        pid = from_slot + 1;
        if (!lan::IsHost()) return;
    } else {
        if (lan::IsHost()) return;
        if (pid < 0 || pid >= profile::kMaxPeers || pid > 4) return;
    }
    g_x.touched = true;
    AvRx& rx = g_x.rx[pid];

    if (op == 'E' || op == 'I' || op == 'N') {
        // A new avatar begins. The host refuses a guest that starts them faster
        // than a person changes one, since each is relayed to the whole room.
        if (i_host) {
            const double now = ImGui::GetTime();
            if (now - g_x.rx_start[from_slot] < 0.4) { rx = AvRx{}; return; }
            g_x.rx_start[from_slot] = now;
        }
        rx = AvRx{};
        if (op == 'N') {
            profile::PeerClear(pid);
            if (i_host) XRelayPeer(from_slot, pid);
        } else if (op == 'E') {
            const int em = std::atoi(rest);
            if (em < 0 || em >= profile::kAvatarCount) return;
            profile::PeerSetEmblem(pid, em);
            if (i_host) XRelayPeer(from_slot, pid);
        } else {
            int xfer = -1, bytes = 0, chunks = 0;
            if (std::sscanf(rest, "%d %d %d", &xfer, &bytes, &chunks) != 3) return;
            if (xfer < 0 || bytes < 33 || bytes > (int)profile::kAvatarMaxBytes ||
                chunks < 1 || chunks > kAvMaxChunks) return;
            rx.open   = true;
            rx.xfer   = xfer;
            rx.bytes  = bytes;
            rx.chunks = chunks;
            rx.next   = 0;
            rx.b64.reserve((size_t)((bytes + 2) / 3) * 4);
        }
        return;
    }
    if (op != 'D') return;

    int xfer = -1, seq = -1, n2 = -1;
    if (std::sscanf(rest, "%d %d %n", &xfer, &seq, &n2) < 2 || n2 < 0 ||
        !rx.open || xfer != rx.xfer || seq != rx.next) {
        rx = AvRx{};
        return;
    }
    const char*  data = rest + n2;
    const size_t len  = std::strlen(data);
    const size_t want = (size_t)((rx.bytes + 2) / 3) * 4;   // base64 length of `bytes`
    if (len == 0 || len > 1024 || rx.b64.size() + len > want) { rx = AvRx{}; return; }
    rx.b64.append(data, len);
    ++rx.next;
    if (rx.next < rx.chunks) return;

    // The last piece. It is an avatar only if the pieces add up to exactly what
    // was declared and the result is a PNG the store will take.
    std::string raw;
    const bool ok = (rx.b64.size() == want) && profile::Base64Decode(rx.b64, raw) &&
                    (int)raw.size() == rx.bytes && profile::PeerSetImage(pid, raw);
    rx = AvRx{};
    if (ok && i_host) XRelayPeer(from_slot, pid);
}

// Host, tag room: count the asks and tell every guest.
void XRematchTally() {
    int n = g_x.rm_mine ? 1 : 0;
    for (int g = 0; g < 4; ++g) if (g_x.rm_gin[g] && g_x.rm_gvote[g]) ++n;
    g_x.rm_votes = n;
    g_x.rm_peer  = (n - (g_x.rm_mine ? 1 : 0)) > 0;
    char b[24]; std::snprintf(b, sizeof(b), "XRM 3 %d", n);
    for (int g = 0; g < 4; ++g) if (g_x.rm_gin[g] && lan::GuestConnected(g)) lan::SendTo(g, b);
}

// Host: everybody has asked — say go, once.
void XRematchSettle() {
    if (!lan::IsHost() || !g_x.rm_ok || g_x.rm_go) return;
    if (g_x.rm_tag) {
        if (!g_x.rm_mine) return;
        for (int g = 0; g < 4; ++g)
            if (g_x.rm_gin[g] && (!g_x.rm_gvote[g] || !lan::GuestConnected(g))) return;
        for (int g = 0; g < 4; ++g) if (g_x.rm_gin[g]) lan::SendTo(g, "XRM 2");
        g_x.rm_go = true;
        return;
    }
    if (!g_x.rm_mine || !g_x.rm_peer) return;
    if (g_x.rm_opp < 0 || !lan::GuestConnected(g_x.rm_opp)) return;
    lan::SendTo(g_x.rm_opp, "XRM 2");
    g_x.rm_go = true;
}

bool XRematchPeerHere() {
    if (lan::IsHost()) {
        if (g_x.rm_tag) {
            for (int g = 0; g < 4; ++g) if (g_x.rm_gin[g] && !lan::GuestConnected(g)) return false;
            return true;
        }
        return g_x.rm_opp >= 0 && lan::GuestConnected(g_x.rm_opp);
    }
    return lan::GetState() == lan::State::Connected && lan::DuelLinkUp();
}
} // namespace

// Every pump that reads the room link offers each line here first: both of this
// screen's, and the duel screen's four (a result screen is on the duel screen,
// and that is where a rematch is asked for). from_slot is the guest transport
// slot a host read the line from, or -1 for a guest reading its host.
//
// Returns true when the line was one of ours and is finished with. The
// synthetic __JOIN__ / __LEFT__ notices are only OBSERVED here, never consumed.
bool SideLine(int from_slot, const std::string& m) {
    if (from_slot >= 0 && (m == "__JOIN__" || m == "__LEFT__")) {
        XGuestReset(from_slot);
        // Greet an arrival with what this build understands. An older client
        // drops the line; a newer one answers with its avatar.
        if (m == "__JOIN__" && lan::IsHost()) {
            char c[32];
            std::snprintf(c, sizeof(c), "XCAP 1 %d", kMyCaps);
            lan::SendTo(from_slot, c);
        }
        return false;
    }
    if (m.size() < 4 || m[0] != 'X') return false;

    if (m.rfind("XCAP ", 0) == 0) {
        int ver = 0, caps = 0;
        if (std::sscanf(m.c_str() + 5, "%d %d", &ver, &caps) == 2 && ver >= 1) {
            g_x.touched = true;
            caps &= kMyCaps;                    // bits we do not know are not ours to act on
            if (from_slot < 0) {
                if (!lan::IsHost()) g_x.host_caps = caps;
            } else if (from_slot < 4 && lan::IsHost()) {
                // Once per arrival: a guest repeating its hello does not get the
                // room's avatars sent to it again.
                const bool fresh = (g_x.guest_caps[from_slot] == 0);
                g_x.guest_caps[from_slot] = caps;
                if (fresh && (caps & kCapAvatar)) {
                    XQueueLocal(from_slot, 0);
                    for (int g = 0; g < 4; ++g)
                        if (g != from_slot && profile::PeerKind(g + 1) != 0)
                            XQueuePeer(from_slot, g + 1);
                }
            }
        }
        return true;
    }
    if (m.rfind("XAV ", 0) == 0) {
        XAvatarLine(from_slot, m.c_str() + 4);
        return true;
    }
    if (m.rfind("XSEAT ", 0) == 0) {
        // The host's word on who sits where. From a guest it means nothing.
        int p[4] = { -1, -1, -1, -1 };
        if (from_slot < 0 && !lan::IsHost() &&
            std::sscanf(m.c_str() + 6, "%d %d %d %d", &p[0], &p[1], &p[2], &p[3]) == 4) {
            g_x.touched = true;
            for (int i = 0; i < 4; ++i)
                g_x.seat_pid[i] = (p[i] >= 0 && p[i] <= 4) ? p[i] : -1;
        }
        return true;
    }
    if (m.rfind("XRM ", 0) == 0) {
        const int v = std::atoi(m.c_str() + 4);
        if (!g_x.rm_ok) return true;
        if (g_x.rm_tag) {
            if (from_slot >= 0) {
                // A player at this table, and only them.
                if (!lan::IsHost() || from_slot >= 4 || !g_x.rm_gin[from_slot]) return true;
                if (v == 1) {
                    g_x.rm_gvote[from_slot] = true;
                    XRematchTally();
                    XRematchSettle();
                } else if (v == 0) {
                    g_x.rm_gvote[from_slot] = false;
                    g_x.rm_gone = true;
                    for (int g = 0; g < 4; ++g)
                        if (g != from_slot && g_x.rm_gin[g] && lan::GuestConnected(g)) lan::SendTo(g, "XRM 0");
                }
            } else if (!lan::IsHost()) {
                if      (v == 0) { g_x.rm_gone = true; g_x.rm_go = false; }
                else if (v == 2 && g_x.rm_mine) g_x.rm_go = true;
                else if (v == 3) {
                    int n = 0;
                    if (std::sscanf(m.c_str() + 4, "%*d %d", &n) == 1 && n >= 0 && n <= 4) {
                        g_x.rm_votes = n;
                        g_x.rm_peer  = (n - (g_x.rm_mine ? 1 : 0)) > 0;
                    }
                }
            }
            return true;
        }
        if (from_slot >= 0) {
            // Only the opponent's word counts; a spectator cannot ask.
            if (!lan::IsHost() || from_slot != g_x.rm_opp) return true;
            if      (v == 1) g_x.rm_peer = true;
            else if (v == 0) { g_x.rm_peer = false; g_x.rm_gone = true; }
            XRematchSettle();
        } else if (!lan::IsHost()) {
            if      (v == 1) g_x.rm_peer = true;
            else if (v == 0) { g_x.rm_peer = false; g_x.rm_gone = true; }
            // "Go" is the host's to say, and only means anything if we asked.
            else if (v == 2 && g_x.rm_mine) g_x.rm_go = true;
        }
        return true;
    }
    return false;
}

// ── The result screen's side of a rematch ────────────────────────────────────
// 0  not available — the old behaviour (REMATCH returns to the room)
// 1  nobody has asked          2  we asked, waiting for them
// 3  they asked                4  both asked, the next duel is starting
// 5  they left
int RematchState() {
    if (!g_x.rm_ok) return 0;
    if (g_x.rm_go) return 4;
    if (g_x.rm_gone || !XRematchPeerHere()) return 5;
    if (g_x.rm_mine) return 2;
    if (g_x.rm_peer) return 3;
    return 1;
}

const char* RematchPeerName() { return g_x.rm_name[0] ? g_x.rm_name : "Opponent"; }
bool RematchIsTeam()  { return g_x.rm_ok && g_x.rm_tag; }

// ── Who is playing (host side) ───────────────────────────────────────────────
// Snapshotted when the host launches a duel: the guest transport slots that hold
// a SEAT. Everything else connected is a spectator. The duel screen uses it to
// take answers only from players, and to notice an opponent leaving even while
// spectators are still connected.
static uint8_t g_play_slots = 0x0F;
void SetDuelPlayerSlots(uint8_t mask) { g_play_slots = mask; }
bool IsDuelPlayerSlot(int slot) { return slot >= 0 && slot < 4 && (g_play_slots & (1u << slot)); }
bool DuelPlayersConnected() {
    // A bot opponent is not a LAN guest: it is here while its local link is up.
    if (net::bot::Active()) return net::bot::Connected();
    for (int g = 0; g < 4; ++g)
        if ((g_play_slots & (1u << g)) && lan::GuestConnected(g)) return true;
    return false;
}
int  RematchVotes()   { return g_x.rm_votes; }

// REMATCH pressed: ask, or accept if they already have.
void RematchRequest() {
    if (!g_x.rm_ok || g_x.rm_mine || g_x.rm_gone || !XRematchPeerHere()) return;
    g_x.rm_mine = true;
    if (g_x.rm_tag) {
        if (lan::IsHost()) XRematchTally();
        else { lan::SendMsg("XRM 1"); if (g_x.rm_votes < 1) g_x.rm_votes = 1; }
        XRematchSettle();
        return;
    }
    if (lan::IsHost()) lan::SendTo(g_x.rm_opp, "XRM 1");
    else               lan::SendMsg("XRM 1");
    XRematchSettle();
}

// LEAVE pressed: withdraw anything pending and tell them we are going, so their
// screen says so at once instead of waiting for the link to notice.
void RematchCancel() {
    if (!g_x.rm_ok) return;
    if (XRematchPeerHere()) {
        if (g_x.rm_tag && lan::IsHost()) {
            for (int g = 0; g < 4; ++g) if (g_x.rm_gin[g] && lan::GuestConnected(g)) lan::SendTo(g, "XRM 0");
        } else if (lan::IsHost()) lan::SendTo(g_x.rm_opp, "XRM 0");
        else               lan::SendMsg("XRM 0");
    }
    g_x.rm_mine = false;
    g_x.rm_go   = false;
}

// True exactly once, when both have asked: the caller goes back to the room,
// which starts the next duel by itself (see the rematch block in
// ScreenLAN::Render).
bool RematchTakeGo() {
    if (!g_x.rm_go || g_x.rm_took) return false;
    g_x.rm_took   = true;
    g_x.rm_auto   = true;
    g_x.rm_auto_t = 0.0f;
    return true;
}
} // namespace mplobby

void ScreenLAN::OnEnter() {
    // Stamp which lobby is live, so a duel launched from here knows where BACK
    // TO LOBBY goes. Done on ENTRY rather than at each of the four duel-start
    // call sites, because one of those is always the one somebody forgets.
    mplobby::SetLobbyScreen(mp_mode_ ? Screen::MPLobby : Screen::LAN);

    // Rock-paper-scissors draws these on its first frame; loaded there, they held it up for 0.1 s.
    for (const char* n : { settings::CardBackTexture(), "cards/card_rock", "cards/card_paper", "cards/card_scissors" })
        if (n && n[0]) textures::PreloadUIAsync(n);

    // ── No modal sub-state of this room survives a visit to another screen ───
    //
    // Cleared for BOTH modes and before either branch. A guest that left a lobby
    // mid-roll and came back would otherwise re-enter with the overlay still up
    // and nothing left to answer it.
    //
    // ON ENTRY, not at the places that leave — the rule this file already states
    // two lines above for SetLobbyScreen, and for the same reason: "one of those
    // is always the one somebody forgets." The order overlay is the proof. It was
    // closed only through LeaveRoom, which every duel launch deliberately skips,
    // so it rode into the duel and came back still open; the room then never
    // reopened it for the next pick and its own stale launch flag tore the
    // handover down. Two rounds of bugs for a sub-state that was closed in the
    // wrong place.
    //
    // Anything modal added to this screen belongs on this list.
    RpsClose();
    OrderClose();

    // A match that is still marked live with NO handover pending can only have
    // come back from the result screen's REMATCH: a best-of-3 in progress always
    // arrives with its next duel pending, and every way of LEAVING a duel clears
    // the match before it navigates. So this is a finished match, and the room is
    // being asked for another. Let go of the old score — the next START begins a
    // fresh one either way — and stand everyone down. See g_rematch_sync.
    g_rematch_sync  = false;
    g_rematch_hello = false;
    g_rematch_timer = 0.0f;
    if (mplobby::Match().live && !mplobby::PeekNextDuel().pending) {
        mplobby::MatchClear();
        my_ready_ = false;
        // The host's copy is the one START DUEL is gated on; a guest's is only
        // a mirror, cleared so it does not show a ready room until the host says.
        for (int i = 0; i < 4; ++i) roster_[i].ready = false;
        g_rematch_sync  = true;
        g_rematch_hello = true;
    }

    if (mp_mode_) {
        // The multiplayer waiting room is entered with a room ALREADY OPEN (or a
        // connection already in flight). Resetting the fields here — which is
        // what the LAN screen does, because it is entered to start from nothing
        // — would throw away the settings the room was created with and show the
        // lobby a different set of rules than the ones it is running.
        if (mplobby::g_have_pending) {
            host_ = mplobby::g_pending;
            mplobby::g_have_pending = false;
            ForgetRoom();      // these come with a room just made or joined, never with one we return to
        }
        ip_error_       = false;
        selected_host_  = -1;
        show_host_dialog_ = false;

        // A Double room opened from the Multiplayer browser arrives here already
        // hosting on the multi-peer transport — ScreenMultiplayer::CreateRoom
        // called StartHostingMulti — but `tag_hosting_` and the roster live on
        // THIS screen, and nothing had set them. The result was a four-player
        // room rendering a two-player lobby: the transport would seat four and
        // the waiting room could only show two of them.
        //
        // The LAN host path does exactly this inline after StartHostingMulti;
        // the multiplayer path had no equivalent because its hosting happens on
        // another screen entirely.
        // ...but ONLY for a room we are entering fresh. SeedHostRoster resets
        // guest_to_roster_[] to -1 and my_slot_ to 0, and every duel launch sets
        // keep_connection_on_exit_, so BACK TO LOBBY re-enters here with every
        // guest socket still live. Re-seeding there threw away the seat map
        // without telling anyone: the guests' RDY, DECK and NAME lines then hit
        // `rs >= 0` guards that were now false and were dropped in silence, their
        // seats read as unoccupied so neither READY nor SIT HERE was offered, and
        // in a two-seat room there was no other chair to click — a rematch was
        // permanently impossible with nothing on screen saying why.
        //
        // roster_lobby_ is exactly the right question to ask: SeedHostRoster sets
        // it, and it is cleared only when the lobby actually ends (`if (!in_lobby)`
        // in Render). Still true here means the room survived the duel, seats and
        // all. Round 223.
        if (lan::IsHost() && !roster_lobby_) SeedHostRoster();
        return;
    }

    std::memset(ip_buf_,   0, sizeof(ip_buf_));
    std::strcpy(port_buf_, "7911");
    std::strcpy(host_.port, "7911");
    std::strcpy(host_.name, "Player");
    LoadLanConfig();                       // restore saved host options
    // The NAME comes from the shared store, not from lan.cfg's copy of it — one
    // nickname for the player, whichever screen they set it on. lan.cfg still
    // carries the key so an existing install migrates itself (see SavedNickname).
    if (const char* n = ui::host_dialog::SavedNickname(); n && *n) {
        std::strncpy(host_.name, n, sizeof(host_.name) - 1);
        host_.name[sizeof(host_.name) - 1] = '\0';
    }
    if (host_.name[0] == '\0') std::strcpy(host_.name, "Player");
    ip_error_       = false;
    selected_host_  = -1;
    show_host_dialog_ = false;
}

void ScreenLAN::OnExit() {
    // lan.cfg belongs to the LAN screen. The multiplayer instance edits the same
    // Options struct, so saving from here would quietly overwrite the player's
    // LAN nickname, port and house rules with whatever the last online room was
    // set to.
    if (!mp_mode_) SaveLanConfig();        // keep the name (and options) for next time
    // Nothing modal is closed here — OnEnter owns that, for every sub-state at
    // once. See the note beside RpsClose()/OrderClose() there.
    if (!keep_connection_on_exit_) {
        // LeaveRoom, not Stop: on the Multiplayer side this screen is one room
        // inside a live server session, and leaving the room is not leaving the
        // server. On LAN the two are the same act and this still does exactly
        // what it always did.
        LeaveRoom();                       // tear down any host/search/connection
    }
    keep_connection_on_exit_ = false;      // one-shot; reset for the next visit
}

// Back out of the room, whichever transport is carrying it.
//
// On LAN "leave" and "disconnect" are the same act: the room IS the socket. On
// the relay they are not — leaving a room must keep the server connection, or
// the browser you land on has nothing to list and has to reconnect from scratch,
// which is a visible stall on every exit from a lobby. Three call sites wanted
// this (the chrome bar's back button, Escape, and the footer's LEAVE) and a
// fourth will eventually; one function so they cannot drift apart.
void ScreenLAN::LeaveRoom() {
    net::bot::Stop();
    g_bot_slot = -1;
    // The match dies with the room. A score left standing would be waiting for
    // the next room this client walks into.
    OrderClose();
    mplobby::MatchClear();
    if (mp_mode_ && lan::IsRelay()) lan::RelayLeave();
    else                            lan::Stop();
    ForgetRoom();
}

// Everyone who was in the room, their Decks and who was ready. Render lets go of these when it
// draws without a room, but every way out of the Multiplayer lobby, and of a duel, goes straight
// to another screen: the next room opened with the last one's players still in their seats.
void ScreenLAN::ForgetRoom() {
    net::bot::Stop();
    g_bot_slot = -1;
    for (int i = 0; i < 4; ++i) {
        roster_[i]          = TagSlot{};
        guest_to_roster_[i] = -1;
        guest_name_[i][0]   = '\0';
        slot_deck_valid_[i] = false;
        slot_main_[i].clear(); slot_extra_[i].clear(); slot_foil_[i].clear();
    }
    roster_lobby_ = lobby_init_ = deck_loaded_ = my_ready_ = false;
    my_slot_ = spec_count_ = 0;
    peer_name_[0] = '\0';
    peer_deck_valid_ = false; peer_main_.clear(); peer_extra_.clear(); peer_foil_.clear();
    mplobby::XReset();
}

// The room's rules as one protocol line. Three call sites built this by hand
// with the same ten fields in the same order; a rule added to one of them and
// not the others is a room whose guests are playing by different rules than its
// host, which no compiler can catch.
void ScreenLAN::SettingsLine(char* out, size_t cap) const {
    std::snprintf(out, cap, "SET %d %d %d %d %d %d %d %d %d %d",
        host_.forbidden_idx, host_.duel_mode, host_.best_of, host_.time_limit,
        host_.dont_shuffle ? 1 : 0, host_.dont_check_contents ? 1 : 0,
        host_.dont_check_size ? 1 : 0, host_.starting_lp, host_.starting_hand,
        host_.cards_per_draw);
}

// An empty room with us in seat 0. Run on EVERY path that starts hosting — the
// LAN host action does it right after StartHostingMulti, and MPLobby's OnEnter
// does it because the multiplayer path hosts on one screen and lobbies on
// another, so there is no inline site for it to share.
void ScreenLAN::SeedHostRoster() {
    roster_lobby_ = true;
    for (int i = 0; i < 4; ++i) {
        roster_[i]          = TagSlot{};
        guest_to_roster_[i] = -1;
        guest_name_[i][0]   = '\0';
    }
    my_slot_ = 0;
    advert_sig_[0] = '\0';        // a new room advertises itself from scratch
    mplobby::XReset();            // ...and knows nothing about anyone's build or avatar
}

// What a searcher on the subnet learns about this room beyond its name and port.
//
// The LAN screen never called this. The v2 discovery reply has carried mode,
// banlist, region, players, capacity and locked since round 176, and the browser
// rebuilt in round 193 gave every one of them a column — but with nobody filling
// the advert in, every LAN row read "--" forever. The Multiplayer screen has
// always done this from CreateRoom; this is the same job on the other screen.
//
// Called every frame while hosting. The signature makes that free: SetAdvert
// copies four std::strings, and doing that 144 times a second to say nothing new
// is exactly the kind of per-frame churn that has no business in a lobby.
void ScreenLAN::PublishAdvert() {
    if (!lan::IsHost()) return;

    const bool tag = (host_.duel_mode == 1);
    const int  cap = tag ? 4 : 2;
    int seated = 0;
    for (int i = 0; i < cap; ++i) if (roster_[i].occupied) ++seated;
    const char* bl = host_.forbidden_idx == 0 ? "TCG"
                   : host_.forbidden_idx == 1 ? "OCG" : "NA";
    const bool locked = (host_.password[0] != '\0');

    // A LAN has no server region; a Multiplayer room does, and this same class
    // is that room's lobby. Publishing an empty region for it would blank the
    // one the browser's REGION filter reads the moment the first guest sat down.
    const char* rg = mp_mode_ ? ui::host_dialog::RegionName(host_.region_idx) : "";

    char sig[96];
    std::snprintf(sig, sizeof(sig), "%d|%s|%d|%d|%d|%s", tag ? 1 : 0, bl, seated, cap,
                  locked ? 1 : 0, rg);
    if (std::strcmp(sig, advert_sig_) == 0) return;
    std::snprintf(advert_sig_, sizeof(advert_sig_), "%s", sig);

    lan::Advert a;
    a.tag      = tag;
    a.banlist  = bl;
    a.region   = rg;
    a.players  = seated;
    a.capacity = cap;
    a.locked   = locked;
    // Two transports, two places a room advertises itself. On LAN the advert is
    // what the discovery responder says in its replies; on the relay it is a
    // line to the server, which is what every browser in the world then sees.
    // Same struct, same signature check above, so neither is spammed.
    if (lan::IsRelay()) lan::RelayAdvert(a);
    else                lan::SetAdvert(a);
}

namespace {
// Own foils as a DECK line carries them: one key per Main card, then per Extra.
std::vector<std::string> FlatFoils(const DeckData& d) {
    std::vector<std::string> f(d.main.size() + d.extra.size());
    for (size_t i = 0; i < d.main_foil.size() && i < d.main.size(); ++i) f[i] = d.main_foil[i];
    for (size_t i = 0; i < d.extra_foil.size() && i < d.extra.size(); ++i) f[d.main.size() + i] = d.extra_foil[i];
    return f;
}
} // namespace

// Build the DECK line for the deck we have selected. False when there is no
// deck, or it will not load.
bool ScreenLAN::BuildMyDeckLine(std::string& out) {
    if (deck_sel_ < 0 || deck_sel_ >= (int)deck_list_.size()) return false;
    DeckData d;
    if (!deck_store::Load(deck_list_[deck_sel_], d)) return false;
    out = "DECK ";
    out += std::to_string(d.main.size());
    for (uint32_t id : d.main)  { out += ' '; out += std::to_string(id); }
    out += ' '; out += std::to_string(d.extra.size());
    for (uint32_t id : d.extra) { out += ' '; out += std::to_string(id); }
    // Optional tail, ignored by older clients (both DECK parsers stop after the
    // Extra Deck): " FOILS <n> <index>:<key> ...", index into Main then Extra.
    std::string foils;
    int nf = 0;
    auto add = [&](const std::vector<std::string>& f, size_t base) {
        for (size_t i = 0; i < f.size(); ++i)
            if (!f[i].empty() && f[i].find_first_of(" \t:") == std::string::npos) {
                foils += ' '; foils += std::to_string(base + i); foils += ':'; foils += f[i];
                ++nf;
            }
    };
    add(d.main_foil, 0);
    add(d.extra_foil, d.main.size());
    if (nf) { out += " FOILS "; out += std::to_string(nf); out += foils; }
    return true;
}

namespace {
// The FOILS tail of a DECK line (see BuildMyDeckLine): one key per card of Main
// then Extra, "" where there is none. Empty when the line has no tail.
std::vector<std::string> ParseDeckFoils(const std::string& line, size_t cards) {
    std::vector<std::string> out;
    const size_t at = line.find(" FOILS ");
    if (at == std::string::npos || cards == 0 || cards > 1000) return out;
    const char* p = line.c_str() + at + 7;
    char* end = nullptr;
    long n = std::strtol(p, &end, 10);
    if (end == p || n <= 0) return out;
    p = end;
    out.resize(cards);
    for (long i = 0; i < n && i < 1000; ++i) {
        while (*p == ' ') ++p;
        long idx = std::strtol(p, &end, 10);
        if (end == p || *end != ':') break;
        p = end + 1;
        const char* k = p;
        while (*p && *p != ' ') ++p;
        if (idx >= 0 && (size_t)idx < cards && p - k > 0 && p - k < 32)
            out[(size_t)idx].assign(k, (size_t)(p - k));
    }
    return out;
}

// A deck's ids and foil keys laid out the way duel::RegisterDeckFoils takes them.
void RegisterFoils(const std::vector<uint32_t>& m, const std::vector<uint32_t>& e,
                   const std::vector<uint32_t>& s, const std::vector<std::string>& mf,
                   const std::vector<std::string>& ef, const std::vector<std::string>& sf) {
    std::vector<uint32_t> ids; std::vector<std::string> keys;
    auto put = [&](const std::vector<uint32_t>& v, const std::vector<std::string>& f) {
        for (size_t i = 0; i < v.size(); ++i) {
            ids.push_back(v[i]);
            keys.push_back(i < f.size() ? f[i] : std::string());
        }
    };
    put(m, mf); put(e, ef); put(s, sf);
    duel::RegisterDeckFoils(ids, keys);
}

// Split a received Main-then-Extra foil list back into its two halves.
void RegisterReceived(const std::vector<uint32_t>& m, const std::vector<uint32_t>& e,
                      const std::vector<std::string>& f) {
    if (f.empty()) return;
    std::vector<std::string> mf(f.begin(), f.begin() + (std::ptrdiff_t)std::min(f.size(), m.size()));
    std::vector<std::string> ef;
    if (f.size() > m.size()) ef.assign(f.begin() + (std::ptrdiff_t)m.size(), f.end());
    RegisterFoils(m, e, {}, mf, ef, {});
}
} // namespace

void ScreenLAN::RegisterDuelFoils(const DeckData* mine) {
    duel::ClearDeckFoils();
    if (mine) RegisterFoils(mine->main, mine->extra, mine->side,
                            mine->main_foil, mine->extra_foil, mine->side_foil);
    for (int r = 0; r < 4; ++r) {
        if (!slot_deck_valid_[r] || (mine && r == my_slot_)) continue;
        RegisterReceived(slot_main_[r], slot_extra_[r], slot_foil_[r]);
    }
    if (peer_deck_valid_) RegisterReceived(peer_main_, peer_extra_, peer_foil_);
}

void ScreenLAN::SendMyDeck() {
    std::string msg;
    if (!BuildMyDeckLine(msg)) return;
    // HostSend, not SendMsg. A host is multi-peer now, where SendMsg writes to a
    // socket that does not exist — and this is the message a GUEST seeds its
    // mirror board from, so losing it silently means the guest sits at an empty
    // field waiting for a duel that already started.
    lan::HostSend(msg);

    // The host is also a SEATED PLAYER, and its own deck has to be in the roster
    // for the same reason every guest's is: the duel is built out of the seats.
    // Guests send DECK and the host files it by slot; the host has no message to
    // send itself, so it files its own here.
    if (lan::IsHost() && my_slot_ >= 0 && my_slot_ < 4) {
        DeckData d;
        if (deck_store::Load(deck_list_[deck_sel_], d)) {
            slot_main_[my_slot_]       = d.main;
            slot_extra_[my_slot_]      = d.extra;
            slot_deck_valid_[my_slot_] = true;
            slot_foil_[my_slot_] = FlatFoils(d);
        }
    }
}

void ScreenLAN::RefreshDeckCheck() {
    // Only ever does work when the answer could have changed. Everything else on
    // this screen draws from memory every frame; this reads a file and walks
    // every card in it, so it is gated on the two things that can make the
    // verdict stale: which deck, and which rules.
    const bool have = (deck_sel_ >= 0 && deck_sel_ < (int)deck_list_.size());
    const std::string want = have ? deck_list_[(size_t)deck_sel_] : std::string();
    const int key = host_.forbidden_idx * 4
                  + (host_.dont_check_size ? 2 : 0)
                  + (host_.dont_check_contents ? 1 : 0);
    // ...and a third: the card list itself. Switching a repository or one of its
    // databases on or off reloads it, and the same deck can pass or fail on that.
    static uint32_t s_db_gen = 0;
    if (card_db::Generation() != s_db_gen) { s_db_gen = card_db::Generation(); deck_checked_.clear(); }
    if (want == deck_checked_ && key == deck_check_key_) return;
    deck_checked_    = want;
    deck_check_key_  = key;
    deck_valid_      = false;
    deck_reason_.clear();

    if (!have) { deck_reason_ = "No deck selected."; return; }
    DeckData d;
    if (!deck_store::Load(want, d)) {
        deck_reason_ = "This deck could not be loaded.";
        return;
    }
    deck_check::Rules r;
    r.forbidden_idx = host_.forbidden_idx;
    r.skip_size     = host_.dont_check_size;
    r.skip_contents = host_.dont_check_contents;
    const deck_check::Result res = deck_check::Validate(d, r);
    deck_valid_  = res.ok;
    deck_reason_ = res.reason;
}

void ScreenLAN::RefreshDeckList() {
    deck_list_ = deck_store::List();
    std::string last = deck_store::GetLastDeck();
    deck_sel_ = -1;
    for (int i = 0; i < (int)deck_list_.size(); ++i)
        if (deck_list_[i] == last) { deck_sel_ = i; break; }
    if (deck_sel_ < 0 && !deck_list_.empty()) deck_sel_ = 0;
    deck_loaded_ = true;
}

void ScreenLAN::SaveLanConfig() {
    // The name goes to the shared store as well, so setting it here is setting it
    // everywhere. Still written into lan.cfg too: that key is what an install
    // from before player.cfg existed migrates from.
    ui::host_dialog::SaveNickname(host_.name);
    std::ofstream f(prefs::ConfigPath("lan.cfg"), std::ios::out | std::ios::trunc);
    if (!f.is_open()) return;
    f << "nickname="     << host_.name       << "\n";
    f << "host_port="    << host_.port      << "\n";
    f << "forbidden="    << host_.forbidden_idx      << "\n";
    f << "duel_mode="    << host_.duel_mode          << "\n";
    f << "best_of="      << host_.best_of            << "\n";
    f << "time_limit="   << host_.time_limit         << "\n";
    f << "no_shuffle="   << (host_.dont_shuffle ? 1 : 0)         << "\n";
    f << "no_contents="  << (host_.dont_check_contents ? 1 : 0)  << "\n";
    f << "no_size="      << (host_.dont_check_size ? 1 : 0)      << "\n";
    f << "lp="           << host_.starting_lp        << "\n";
    f << "hand="         << host_.starting_hand      << "\n";
    f << "draw="         << host_.cards_per_draw     << "\n";
    f << "auto_refresh=" << (auto_refresh_ ? 1 : 0)        << "\n";
}

void ScreenLAN::LoadLanConfig() {
    std::ifstream f(prefs::ConfigPath("lan.cfg"));
    if (!f.is_open()) return;
    auto clampi = [](int v, int lo, int hi){ return v < lo ? lo : (v > hi ? hi : v); };
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        int val = std::atoi(v.c_str());
        if      (k == "nickname")   { std::strncpy(host_.name, v.c_str(), sizeof(host_.name)-1);
                                      host_.name[sizeof(host_.name)-1] = '\0'; }
        else if (k == "host_port")  { std::strncpy(host_.port, v.c_str(), sizeof(host_.port)-1);
                                      host_.port[sizeof(host_.port)-1] = '\0'; }
        else if (k == "forbidden")  host_.forbidden_idx  = val;
        else if (k == "duel_mode")  host_.duel_mode      = clampi(val, 0, 1);
        else if (k == "best_of")    host_.best_of        = clampi(val, 0, 1);
        else if (k == "time_limit") host_.time_limit     = clampi(val, 100, 999);
        else if (k == "no_shuffle") host_.dont_shuffle   = (val != 0);
        else if (k == "no_contents")host_.dont_check_contents = (val != 0);
        else if (k == "no_size")    host_.dont_check_size= (val != 0);
        else if (k == "lp")         host_.starting_lp    = clampi(val, 1, 99999);
        else if (k == "hand")       host_.starting_hand  = clampi(val, 0, 40);
        else if (k == "draw")       host_.cards_per_draw = clampi(val, 0, 40);
        else if (k == "auto_refresh") auto_refresh_ = (val != 0);
    }
}

namespace {
// Parse a "DECK <mainN> <ids...> <extraN> <ids...>" body (already past "DECK ").
// Returns true and fills main/extra on success.
bool ParseDeckBody(const char* body, std::vector<uint32_t>& main,
                   std::vector<uint32_t>& extra) {
    main.clear(); extra.clear();
    const char* p = body;
    char* end = nullptr;
    long mn = std::strtol(p, &end, 10);
    if (end == p) return false;
    p = end;
    for (long i = 0; i < mn; ++i) {
        long v = std::strtol(p, &end, 10);
        if (end == p) return false;
        main.push_back((uint32_t)v); p = end;
    }
    long en = std::strtol(p, &end, 10);
    if (end == p) return false;
    p = end;
    for (long i = 0; i < en; ++i) {
        long v = std::strtol(p, &end, 10);
        if (end == p) return false;
        extra.push_back((uint32_t)v); p = end;
    }
    return !main.empty();
}

// Scrub any IPv4 address out of a free-form status line when "Hide IP" is on.
//
// The status strings are BUILT inside lan.cpp and cached ("Connecting to
// 192.168.1.5:7911...", "Connected to 192.168.1.5 - in lobby."), so masking them
// at the source would only work for whichever setting was active at the moment
// the string was made — flipping the toggle mid-lobby would leave the already-
// built line on screen. Doing it here, at draw time, means the toggle always
// takes effect on the very next frame and it covers every status message,
// including any added later, without lan.cpp having to know the UI exists.
//
// The match is deliberately literal: four groups of one-to-three digits joined
// by dots. A port number can't match (no dots) and a build number would have to
// be four-part to be caught, which is a harmless false positive on a status line.
std::string ScrubIps(const std::string& s) {
    if (!settings::HideIpEnabled()) return s;
    // MaskIp ignores its argument while hiding, so this IS the mask string. Going
    // through it keeps a single definition of what a hidden address looks like.
    const char* mask = settings::MaskIp("");
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        size_t j = i;
        int    groups = 0;
        bool   ok = true;
        while (groups < 4) {
            size_t d0 = j;
            while (j < s.size() && s[j] >= '0' && s[j] <= '9') ++j;
            if (j == d0 || j - d0 > 3) { ok = false; break; }   // empty or >3 digits
            ++groups;
            if (groups < 4) {
                if (j < s.size() && s[j] == '.') ++j;
                else { ok = false; break; }
            }
        }
        if (ok && groups == 4) { out += mask; i = j; }
        else                   { out += s[i++]; }
    }
    return out;
}

// Three dots breathing in sequence, for every place this screen is waiting on
// somebody else — a search, a connection, a player, the host. Static text reads
// the same whether or not anything is still happening; this only moves while
// something is. `left_mid` is the left edge at the text's vertical centre.
// Returns the width taken, so the status text can sit beside it.
//
// The Multiplayer browser has the same helper; it is ten lines and the two
// screens share no private header to put it in.
float WaitDots(ImDrawList* dl, ImVec2 left_mid, float r, uint32_t hex) {
    const float pitch = r * 3.2f;
    const float t = (float)ImGui::GetTime();
    for (int i = 0; i < 3; ++i) {
        const float ph = 0.5f + 0.5f * std::sin(t * 5.0f - (float)i * 0.9f);
        dl->AddCircleFilled(ImVec2(left_mid.x + r + pitch * (float)i, left_mid.y),
                            r * (0.70f + 0.30f * ph),
                            theme::U32(hex, 0.30f + 0.70f * ph), 12);
    }
    return pitch * 2.0f + r * 2.0f;
}

// The host's X beside a player: its cross in a faint ring, red under the pointer.
void KickCross(ImDrawList* dl, ImVec2 p, float sz, bool hot) {
    const ImVec2 m(p.x + sz * 0.5f, p.y + sz * 0.5f);
    const float  k = sz * 0.19f, w = sz * 0.07f;
    const ImU32  c = theme::U32(hot ? theme::HEX_DP_DANGER : theme::HEX_DP_MUTED, 1.0f);
    if (hot) dl->AddCircleFilled(m, sz * 0.5f, theme::U32(theme::HEX_DP_DANGER, 0.16f), 24);
    dl->AddCircle(m, sz * 0.5f, theme::U32(hot ? theme::HEX_DP_DANGER : theme::HEX_DP_MUTED, hot ? 0.90f : 0.40f), 24, w * 0.7f);
    dl->AddLine(ImVec2(m.x - k, m.y - k), ImVec2(m.x + k, m.y + k), c, w);
    dl->AddLine(ImVec2(m.x + k, m.y - k), ImVec2(m.x - k, m.y + k), c, w);
}
// What the X does, on a small crimson plate above it while the pointer is there.
void KickLabel(ImVec2 p, float sz, float a) {
    if (a <= 0.01f) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* f = fonts::Body ? fonts::Body : ImGui::GetFont();
    const float fs = sz * 0.56f, tr = sz * 0.09f, h = sz * 0.98f;
    const float tw = ui::skin::TrackedTextWidth(f, fs, "KICK", tr), w = tw + sz * 0.90f;
    const float x = std::floor(p.x + (sz - w) * 0.5f), y = std::floor(p.y - h - sz * (0.14f + 0.12f * a));
    const ImVec2 q(x, y), r(x + w, y + h);
    const float rd = sz * 0.12f;
    dl->AddRectFilled(q, r, theme::U32(theme::HEX_DP_MENU, 0.98f * a), rd);
    dl->AddRectFilled(q, r, theme::U32(theme::HEX_DP_RED_T, 0.35f * a), rd);
    dl->AddRect(q, r, theme::U32(theme::HEX_DP_GOLD, 0.75f * a), rd, 0, std::max(1.0f, sz * 0.05f));
    ui::skin::TrackedText(dl, f, fs, ImVec2(x + (w - tw) * 0.5f, y + (h - fs) * 0.5f),
                          theme::U32(theme::HEX_DP_INK, a), "KICK", tr);
}
// The same as a button. Without `dl` it is only pressed here, and drawn later over the seat.
bool KickButton(const char* id, ImVec2 p, float sz, ImDrawList* dl, bool* hot = nullptr) {
    ImGui::SetCursorScreenPos(p);
    const bool hit = ImGui::InvisibleButton(id, ImVec2(sz, sz)), over = ImGui::IsItemHovered();
    if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    KickLabel(p, sz, ui::skin::Anim(ImGui::GetItemID() ^ 0x4B49434Bu, over, 12.0f));
    if (dl) KickCross(dl, p, sz, over);
    if (hot) *hot = over;
    return hit;
}
} // namespace

// ── Starting the duel ────────────────────────────────────────────────────────
//
// Lifted out of the START button's handler VERBATIM in round 189, so the lobby's
// drawing could be rebuilt without the 150 lines that actually launch a duel
// sitting in the middle of it. Nothing about the behaviour changed: the ordering
// inside both branches is load-bearing and is commented where it matters.
//
// ── Rock-paper-scissors plumbing ─────────────────────────────────────────────
// Who throws: the two seats in a 1v1, and each team's A seat in a tag duel. A
// tag B seat watches its partner throw for the team, and the winning team's
// CHOICE is made by that same A seat — one hand and one decision per side, which
// is what makes the roll mean the same thing in both modes.
// Which SIDE a roster slot belongs to. RpsContestantOf answers "does this slot
// speak for its side"; this answers "which side is it on", and in a Double room
// those differ for the two B seats — they have a team but no hand.
int ScreenLAN::RpsSideOf(int roster_slot) const {
    if (roster_slot < 0 || roster_slot > 3) return -1;
    if (host_.duel_mode == 1) return roster_slot / 2;
    return (roster_slot < 2) ? roster_slot : -1;
}

int ScreenLAN::RpsContestantOf(int roster_slot) const {
    if (roster_slot < 0 || roster_slot > 3) return -1;
    if (host_.duel_mode == 1) return (roster_slot % 2 == 0) ? roster_slot / 2 : -1;
    return (roster_slot < 2) ? roster_slot : -1;
}

int ScreenLAN::RpsSlotOf(int contestant) const {
    if (contestant != 0 && contestant != 1) return -1;
    return (host_.duel_mode == 1) ? contestant * 2 : contestant;
}

void ScreenLAN::RpsBroadcast() const {
    lan::Broadcast("RPS " + rps::Encode(rps_));
}

void ScreenLAN::RpsBegin() {
    if (!lan::IsHost()) return;                 // the host owns the machine
    rps_ = rps::Start(SDL_GetTicks());
    rps_open_        = true;
    rps_launching_   = false;
    rps_arrived_ms_  = (uint32_t)(ImGui::GetTime() * 1000.0);
    rps_sent_throw_  = rps::kNone;
    rps_sent_choice_ = -1;
    RpsBroadcast();
}

void ScreenLAN::RpsClose() {
    rps_ = rps::State{};
    rps_open_        = false;
    rps_launching_   = false;
    rps_sent_throw_  = rps::kNone;
    rps_sent_choice_ = -1;
}

// Only ever called with `can_start` already true — every gate (host, all seats
// filled, everyone ready) is enforced by the caller — and only after the
// rock-paper-scissors roll has produced `first`.
//
// `first` is the LOBBY side that takes turn 1: a roster team (0/1) in tag, a
// roster slot (0/1) in 1v1. Everything below turns that into a CORE seating,
// because the core has no "who goes first" option — turn 1 always belongs to
// core player 0, so the going-first side's decks are the ones loaded there and
// every client is told which core seat it ended up in. See duel_engine.hpp's
// note on SetHostSeat. (Round 214.)
void ScreenLAN::LaunchDuel(App& app, int first) {
    if (first != 0 && first != 1) first = 0;
    // NOT order_open_ = false.
    //
    // Aimer: "changing screens to a new duel in best of 3 flashes back to the
    // lobby screen briefly for a few frames." Dropping the overlay here dropped
    // it on the CLICK frame — before the curtain is anywhere near opaque. The
    // transition below is Heavy: 200 ms of closing, a dozen frames, and for
    // every one of them this screen still renders. With the overlay gone and
    // the handover cleared, the one thing that was covering the lobby was gone
    // and the lobby drew straight through the fade.
    //
    // This is the same shape as the round 236 exits — state torn down on the
    // click frame, uncovered, so the wrong screen renders behind a curtain that
    // has not closed yet. The overlay is opaque black; leaving it standing until
    // the transition actually lands means the player never sees the room again
    // between two duels of a match.
    order_launching_ = true;      // a duel is starting; hold the overlay up
    // ── The match this duel belongs to ───────────────────────────────────────
    //
    // `first` is the LOBBY side taking turn 1, which is by definition the side
    // holding CORE seat 0 — the one fact the match needs in order to convert a
    // duel result back into a score, since the core seats swap whenever the
    // order does. Begin on the first duel; advance on every one after it, which
    // is what keeps a best-of-3's second and third duels inside the same match
    // instead of restarting the score.
    mplobby::MatchStartDuel(host_.best_of ? 3 : 1, first);
    const bool is_tag = (host_.duel_mode == 1);
    if (is_tag) {
        // Launch the 4-player tag duel. Team 0 = roster slots 0,1;
        // Team 1 = slots 2,3. The host runs the authoritative core and
        // relays board messages to every guest; each guest sets up a
        // mirror on receiving START-TAG.
        // Make sure the host's OWN deck is stored in its slot.
        //
        // my_slot_ >= 0 is NOT optional here. kSpectator is -1 and a host who has
        // stood up legitimately holds it (the roster block says so in as many
        // words), while `can_start` only requires i_host plus every SEAT filled
        // and ready — it never requires the host to be in one. So a Double room
        // whose four seats are held by guests, with the host watching, reached
        // this line with my_slot_ == -1 and assigned a std::vector over the bytes
        // in front of slot_main_[0]: heap corruption on pressing START. The 1v1
        // branch below guards (`my_slot_ < 0 || my_slot_ > 1`) and SendMyDeck
        // guards; only this one did not. Round 223.
        if (my_slot_ >= 0 && my_slot_ < 4 &&
            deck_sel_ >= 0 && deck_sel_ < (int)deck_list_.size()) {
            DeckData hd;
            if (deck_store::Load(deck_list_[deck_sel_], hd)) {
                slot_main_[my_slot_]  = hd.main;
                slot_extra_[my_slot_] = hd.extra;
                slot_deck_valid_[my_slot_] = true;
                slot_foil_[my_slot_] = FlatFoils(hd);
            }
        }
        // All four decks present?
        bool all_decks = true;
        for (int i = 0; i < 4; ++i) if (!slot_deck_valid_[i]) all_decks = false;
        if (all_decks && engine::CoreAvailable()) {
          // Deferred one frame behind the black curtain — everything
          // in this lambda, including the START-TAG messages to the
          // guests. Sending those from out here instead would start
          // the guests' own curtains a frame before the host's, and
          // since every side holds for the same fixed 1.2 s the two
          // boards would then come up visibly out of step. The
          // ordering INSIDE the lambda is unchanged and still load-
          // bearing: role → seat → callbacks → START-TAG → StartDuel.
          App* papp = &app;
          const int lobby_first = first;
          app.RequestTransition([this, papp, lobby_first]() {
            // Lobby team `lobby_first` takes turn 1, so it is CORE team 0 — the
            // deck lists below are in core order, which is the only order
            // StartDuel knows. A team's two duelists keep their A/B order within
            // it; only the two teams swap.
            const int f = lobby_first, o = 1 - lobby_first;
            engine::StartOptions eo;
            eo.is_tag        = true;
            // The team going SECOND is loaded B seat first. The core swaps the
            // turn player's team at the start of every turn but turn 1, so that
            // team has already swapped once when its first turn begins — loaded
            // A-first, its B seat played its first turn and the order went
            // A1, B2, B1, A2 instead of A1, A2, B1, B2. ygopro's tag server
            // loads the second team reversed for the same reason.
            eo.main_deck     = slot_main_[f*2];    eo.extra_deck = slot_extra_[f*2];    // core T0 d0 = A seat
            eo.tag0_main     = slot_main_[f*2+1];  eo.tag0_extra = slot_extra_[f*2+1];  // core T0 d1 = B seat
            eo.opp_main      = slot_main_[o*2+1];  eo.opp_extra  = slot_extra_[o*2+1];  // core T1 d0 = B seat
            eo.tag1_main     = slot_main_[o*2];    eo.tag1_extra = slot_extra_[o*2];    // core T1 d1 = A seat
            eo.starting_hand = host_.starting_hand;
            eo.start_lp      = host_.starting_lp;
            eo.no_shuffle    = host_.dont_shuffle;
            eo.no_opponent   = false;
            eo.is_test       = false;
            // The lobby's Time Limit, straight through. It rides in the OPTIONS
            // so a Test Duel gets no clock by simply never asking for one, and
            // the guest gets the same number from the SET line it already adopts.
            eo.turn_seconds  = host_.time_limit;
            // Lobby roster team -> core team.
            auto core_team = [lobby_first](int roster_team) {
                return (roster_team == lobby_first) ? 0 : 1;
            };
            // Roster slot -> the core's duelist index within its team, which is
            // the load order above: reversed on core team 1.
            auto core_duelist = [&core_team](int roster_slot) {
                return (core_team(roster_slot / 2) == 1) ? 1 - (roster_slot % 2) : (roster_slot % 2);
            };
            // Relay: broadcast every core message to all guests; the host
            // feeds guest responses back (routing refined in the next step).
            engine::SetNetRole(1 /* Host */);
            engine::SetTagSeat(core_team(my_slot_ / 2), core_duelist(my_slot_));   // host's own seat
            // Relay: broadcast every core message to all guests; the host
            // feeds guest responses back (routing refined in the next step).
            engine::SetNetSendCallbacks(
                [](const std::string& hex) { lan::Broadcast("M " + hex); },
                [](const std::string&) { /* host answers its own prompts locally */ });
            engine::SetNetStateCallback(
                [](const std::string& s) { lan::Broadcast("Q " + s); });
            // Players and spectators (see SetDuelPlayerSlots).
            {
                uint8_t players = 0;
                for (int g = 0; g < 4; ++g) {
                    if (!lan::GuestConnected(g)) continue;
                    if (guest_to_roster_[g] >= 0) players |= (uint8_t)(1u << g);
                    else lan::SendTo(g, std::string("WATCH 1 ") + std::to_string(eo.start_lp) + " " +
                                        std::to_string(host_.time_limit) +
                                        WatchPileSizes(eo.main_deck, eo.extra_deck,
                                                       eo.opp_main, eo.opp_extra));
                }
                mplobby::SetDuelPlayerSlots(players);
            }
            // Tell each guest their team + slot so they can build a mirror.
            for (int g = 0; g < 4; ++g) {
                int rs = guest_to_roster_[g];
                if (rs >= 0 && rs < 4) {
                    char sm[32];
                    // The team a guest is told is its CORE team, so its mirror
                    // board and its prompt gating are already on the right side
                    // of the going-first decision with no extra message.
                    // ...and its core duelist index, which only the load order
                    // above knows (see core_duelist).
                    std::snprintf(sm, sizeof(sm), "START-TAG %d %d %d", rs, core_team(rs / 2),
                                  core_duelist(rs));
                    lan::SendTo(g, sm);
                }
            }
            RegisterDuelFoils(nullptr);
            if (engine::StartDuel(eo)) {
                duel_start_failed_ = false;
                keep_connection_on_exit_ = true;
                papp->GoTo(Screen::Duel);
            } else {
                // No GoTo, so the screen is unchanged when the action
                // returns and App drops the curtain instantly instead
                // of fading it — the error line below is on screen the
                // same frame, with no black blink in front of it.
                duel_start_failed_ = true;
            }
          });
        } else {
            duel_start_failed_ = true;   // missing a deck
        }
    } else
    // NOTE for anyone tidying: the bare `duel_start_failed_ = true` lines inside
    // LaunchDuel are deliberately NOT AbortDuelStart(). Two of them run inside
    // the transition lambda, where the roll or the pick is the thing COVERING
    // the screen — tearing it down there would uncover the lobby mid-fade, which
    // is round 236 all over again. The Render fallback takes them down once the
    // curtain has come and gone without navigating, which is the only moment it
    // is safe to.

    // Build a REAL 1v1 duel: our own deck + the peer's (received when they
    // readied up) — no AI, no mirror-deck, no Test-Duel auto-pilot. This is
    // the actual "player vs player" duel start, not the Test Duel path.
    // The opponent's deck comes from the ROSTER now. It used to come
    // from peer_main_, filled by the single-peer DECK handler — a
    // path a host no longer runs, because every host is multi-peer so
    // that Single rooms can seat and spectate like Double ones. The
    // decks arrive per SLOT, so the opponent is simply the other seat.
    if (my_slot_ < 0 || my_slot_ > 1) {
        duel_start_failed_ = true;
    } else
    {
    const int opp_slot = 1 - my_slot_;
    if (!slot_deck_valid_[opp_slot] ||
        deck_sel_ < 0 || deck_sel_ >= (int)deck_list_.size()) {
        duel_start_failed_ = true;
    } else {
        DeckData mine;
        if (deck_store::Load(deck_list_[deck_sel_], mine) && engine::CoreAvailable()) {
          // Deferred one frame behind the black curtain. The deck load
          // above stays OUT here on purpose: it is the last thing that
          // can legitimately say "no", and a failure there must not
          // flash the screen black on its way to the error line.
          //
          // `mine` is copied into the lambda — it is a local of this
          // block and would be destroyed long before the action runs.
          App* papp = &app;
          DeckData mydeck = mine;
          const std::vector<uint32_t> opp_m = slot_main_[opp_slot];
          const std::vector<uint32_t> opp_e = slot_extra_[opp_slot];
          // Roster slot `first` takes turn 1, so that side is CORE seat 0.
          const bool host_first = (my_slot_ == first);
          app.RequestTransition([this, papp, mydeck, opp_m, opp_e, host_first]() {
            engine::StartOptions eo;
            // main_deck IS core seat 0, and core seat 0 takes turn 1. When the
            // guest won the roll and chose to go first, their deck goes here and
            // ours becomes the opponent's — the boards are otherwise identical,
            // so the seating is the entire mechanism.
            eo.main_deck     = host_first ? mydeck.main  : opp_m;
            eo.extra_deck    = host_first ? mydeck.extra : opp_e;
            eo.opp_main      = host_first ? opp_m        : mydeck.main;
            eo.opp_extra     = host_first ? opp_e        : mydeck.extra;
            eo.starting_hand = host_.starting_hand;
            eo.start_lp      = host_.starting_lp;
            eo.no_shuffle    = host_.dont_shuffle;
            eo.no_opponent   = false;
            eo.is_test       = false;   // REAL duel: no auto-pilot for either seat
            eo.turn_seconds  = host_.time_limit;   // the lobby's Time Limit
            // Wire up the relay and tell the guest to start BEFORE dealing.
            // StartDuel deals the opening hands inside its first Process(),
            // and only the HOST relays; if the callback (and the guest's
            // readiness) aren't in place first, the host's opening-hand draw
            // is processed un-relayed and the guest never sees that hand.
            // Order matters: role → callback → START (guest sets up its
            // mirror + clears its inbox) → StartDuel (relays the hands into
            // the now-listening guest).
            engine::SetNetRole(1 /* Host */);
            engine::SetHostSeat(host_first ? 0 : 1);
            // HostSend, not SendMsg: a 1v1 host runs the multi-peer
            // transport now, where SendMsg writes to a socket that is
            // not there. One helper picks the right one (net/lan.hpp).
            engine::SetNetSendCallbacks(
                [](const std::string& hex) {
                    lan::HostSend("M " + hex);
                    // A bot opponent reads the same frames a human guest would.
                    if (net::bot::Active()) net::bot::OnHostFrame(hex);
                },
                [](const std::string& hex) { lan::HostSend("R " + hex); });
            engine::SetNetStateCallback(
                [](const std::string& s) { lan::HostSend("Q " + s); });
            // The guest is told its own core seat, so it seeds its mirror in core
            // order (con0 = whoever goes first) and its LocalSeat matches the
            // host's view. A bare "START" is still understood as seat 1, which
            // is what it always meant.
            {
                uint8_t players = 0;
                for (int g = 0; g < 4; ++g) {
                    if (!lan::GuestConnected(g)) continue;
                    if (guest_to_roster_[g] >= 0) players |= (uint8_t)(1u << g);
                    else lan::SendTo(g, std::string("WATCH 0 ") + std::to_string(eo.start_lp) + " " +
                                        std::to_string(host_.time_limit) +
                                        WatchPileSizes(eo.main_deck, eo.extra_deck,
                                                       eo.opp_main, eo.opp_extra));
                }
                mplobby::SetDuelPlayerSlots(players);
            }
            lan::HostSend(host_first ? "START 1" : "START 0");
            // The bot's game start goes out before StartDuel deals, for the same
            // reason the guest's START does: the opening hands are relayed from
            // inside StartDuel, and they must land on a board that exists.
            if (net::bot::Active())
                net::bot::BeginDuel(host_first ? 1 : 0, eo.start_lp,
                                    (int)eo.main_deck.size(), (int)eo.extra_deck.size(),
                                    (int)eo.opp_main.size(),  (int)eo.opp_extra.size());
            RegisterDuelFoils(&mydeck);
            if (engine::StartDuel(eo)) {
                start_recv_ = true;
                duel_start_failed_ = false;
                keep_connection_on_exit_ = true;
                papp->GoTo(Screen::Duel);
            } else {
                // Screen unchanged → App cancels the curtain outright.
                duel_start_failed_ = true;
            }
          });
        } else {
            duel_start_failed_ = true;
        }
    }
    }   // opp_slot scope
}

// DEV ONLY — KAIDAN_DEV_NET (see dev_net.hpp). Does what a player would click,
// through the same calls the buttons make: host or join, take the configured
// seat, pick the configured deck, ready up, and (host) start once every seat is
// filled and ready.
void ScreenLAN::DevNetDrive(App& app) {
    if (!devnet::On()) return;
    const devnet::Config& c = devnet::Get();
    const uint32_t now = SDL_GetTicks();
    if (now < dev_next_ms_ || app.TransitionActive()) return;
    const lan::State st = lan::GetState();
    const bool in_lobby = (st == lan::State::Connected || st == lan::State::Hosting);
    if (dev_stage_ == 0) {
        std::snprintf(host_.name, sizeof(host_.name), "%s", c.nick.c_str());
        if (c.host) {
            host_.duel_mode   = c.mode;
            host_.best_of     = c.bo;
            host_.starting_lp = c.lp > 0 ? c.lp : (c.mode == 1 ? 16000 : 8000);
            if (c.ban >= 0) host_.forbidden_idx = c.ban;
            if (c.tl > 0)   host_.time_limit = c.tl;
            if (c.nocheck) { host_.dont_check_size = true; host_.dont_check_contents = true; }
            std::snprintf(host_.port, sizeof(host_.port), "%d", c.port);
            const bool ok = lan::StartHostingMulti((uint16_t)c.port, host_.name);
            SeedHostRoster();
            PublishAdvert();
            engine::DebugLog("[devnet] hosting on %d: %s mode=%d lp=%d ban=%d\n", c.port,
                             ok ? "ok" : "FAILED", host_.duel_mode, host_.starting_lp,
                             host_.forbidden_idx);
        } else {
            lan::Join(c.ip, (uint16_t)c.port);
            engine::DebugLog("[devnet] joining %s:%d\n", c.ip.c_str(), c.port);
        }
        dev_stage_ = 1;
        dev_next_ms_ = now + 500;
        return;
    }
    if (!in_lobby) {
        // A guest whose connect failed (the host was still starting) tries again.
        if (!c.host && dev_stage_ == 1 && (st == lan::State::Error || st == lan::State::Idle)) {
            dev_stage_ = 0;
            dev_next_ms_ = now + 1000;
        }
        return;
    }
    if (!roster_lobby_ || !deck_loaded_ || dev_stage_ >= 3) return;
    if (deck_sel_ < 0 || deck_sel_ >= (int)deck_list_.size() || deck_list_[deck_sel_] != c.deck) {
        int found = -1;
        for (int i = 0; i < (int)deck_list_.size(); ++i) if (deck_list_[i] == c.deck) found = i;
        if (found < 0) {
            engine::DebugLog("[devnet] !! no deck named %s\n", c.deck.c_str());
            dev_stage_ = 3;
            return;
        }
        deck_sel_ = found;
    }
    if (my_slot_ != c.seat) {
        if (lan::IsHost()) {
            if (c.seat >= 0 && c.seat < 4 && !roster_[c.seat].occupied) {
                if (my_slot_ >= 0 && my_slot_ < 4) {
                    roster_[my_slot_] = TagSlot{};
                    slot_main_[my_slot_].clear(); slot_extra_[my_slot_].clear();
                    slot_deck_valid_[my_slot_] = false;
                }
                my_slot_ = c.seat;
                roster_[c.seat] = TagSlot{};
                roster_[c.seat].occupied = true;
            }
        } else {
            char sm[24]; std::snprintf(sm, sizeof(sm), "SLOT %d", c.seat);
            lan::SendMsg(sm);
        }
        dev_next_ms_ = now + 700;
        return;
    }
    RefreshDeckCheck();
    if (!my_ready_) {
        if (deck_valid_) {
            my_ready_ = true;
            lan::SendMsg("RDY 1");
            SendMyDeck();
            DeckData d;
            deck_store::Load(deck_list_[deck_sel_], d);
            engine::DebugLog("[devnet] ready in seat %d with %s main=%zu extra=%zu hash=%016llx\n",
                             my_slot_, c.deck.c_str(), d.main.size(), d.extra.size(),
                             (unsigned long long)devnet::DeckHash(d.main, d.extra));
        } else if (dev_stage_ != 2) {
            engine::DebugLog("[devnet] deck %s refused by the room: %s\n", c.deck.c_str(),
                             deck_reason_.c_str());
            dev_stage_ = 2;
        }
        dev_next_ms_ = now + 300;
        return;
    }
    if (lan::IsHost() && !rps_open_ && !order_open_ && !rps_launching_) {
        const int seats = (host_.duel_mode == 1) ? 4 : 2;
        bool all = true;
        for (int r = 0; r < seats; ++r)
            if (!roster_[r].occupied || !roster_[r].ready || !slot_deck_valid_[r]) all = false;
        if (!all) {
            dev_all_ready_ms_ = 0;
            // Say which seat is holding the roll up, every 10 s.
            static uint32_t s_why_ms = 0;
            if (now - s_why_ms > 10000) {
                s_why_ms = now;
                for (int r = 0; r < seats; ++r)
                    engine::DebugLog("[devnet] waiting: seat %d occupied=%d ready=%d deck_ok=%d main=%zu\n",
                                     r, (int)roster_[r].occupied, (int)roster_[r].ready,
                                     (int)slot_deck_valid_[r], slot_main_[r].size());
            }
            return;
        }
        if (dev_all_ready_ms_ == 0) { dev_all_ready_ms_ = now; return; }
        if (now - dev_all_ready_ms_ < 1500) return;
        for (int r = 0; r < seats; ++r) {
            int g_of = -1;
            for (int g = 0; g < 4; ++g) if (guest_to_roster_[g] == r) g_of = g;
            engine::DebugLog("[devnet] roster seat %d team %d name=%s guest=%d deck main=%zu "
                             "extra=%zu hash=%016llx\n", r, r / 2, roster_[r].name, g_of,
                             slot_main_[r].size(), slot_extra_[r].size(),
                             (unsigned long long)devnet::DeckHash(slot_main_[r], slot_extra_[r]));
        }
        engine::DebugLog("[devnet] everyone ready: starting the roll\n");
        RpsBegin();
        dev_stage_ = 3;
    }
}

void ScreenLAN::Render(App& app) {
    // Pump the LAN sockets every frame (discovery replies, accept, connect, etc.)
    lan::Update();
    if (lan::TakeKicked()) ui::skin::Toast("The host removed you from the room.", true);
    DevNetDrive(app);

    lan::State st = lan::GetState();
    bool in_lobby = (st == lan::State::Connected || st == lan::State::Hosting);

    // ── Tag (Double) host: authoritative roster over the multi-peer lobby ─────
    // The host owns roster_[4] (slot 0 = host; guests fill 1..3 in join order or by
    // slot-switch) and broadcasts the whole thing on any change. Teams: {0,1}=A,
    // {2,3}=B. Each guest renders the mirror it receives.
    // Every host, both modes. `tag_hosting_` used to gate this because Double was
    // the only mode with a roster; the roster is now how BOTH modes seat people.
    if (roster_lobby_ && lan::IsHost()) {
        // The host occupies my_slot_ (starts at 0, can move via the slot-switch).
        // Write host identity/ready into THAT slot each frame — hardcoding slot 0
        // stranded the host's name in slot 0 after a move and pinned its ready flag
        // to the wrong slot. The slot-switch handler clears the host's previous slot.
        // A HOST can spectate too — kSpectator is a real value for my_slot_, not
        // an error to be clamped away. Clamping it to 0 (which is what the old
        // range check did) would have put the host back in seat 1 every frame,
        // one frame after they left it.
        if (my_slot_ > 3) my_slot_ = 0;
        if (my_slot_ < 0) my_slot_ = kSpectator;
        // HOST follows the host. Cleared everywhere first, then set on whichever
        // chair they are actually in — and on nobody at all when they are
        // watching, which is a legitimate state: hosting is about owning the
        // room, not about occupying a seat in it.
        for (int i = 0; i < 4; ++i) roster_[i].host = false;
        if (my_slot_ >= 0) {
            roster_[my_slot_].occupied = true;
            roster_[my_slot_].ready = my_ready_;
            roster_[my_slot_].host  = true;
            std::strncpy(roster_[my_slot_].name, host_.name, 31);
            roster_[my_slot_].name[31] = '\0';
        }

        // Our own view of the audience. The guests get this as part of the
        // broadcast below; the host builds it from what it already knows, because
        // an UNSEATED guest has no roster slot for its name to live in.
        spec_count_ = 0;
        if (my_slot_ == kSpectator && spec_count_ < kMaxSpectators) {
            // The host, watching its own room. It keeps the HOST mark it would
            // have had in a seat — Aimer, round 219: "when the host is spectating
            // it should show a host label next to their name." Without it the
            // room shows nobody as host at all the moment the host stands up,
            // which is the one state where knowing who owns the room matters
            // most: a spectator cannot press START, so the player waiting to be
            // started has no idea who they are waiting on.
            spec_host_[spec_count_] = true;
            spec_slot_[spec_count_] = -1;
            std::snprintf(spec_names_[spec_count_++], 32, "%s", host_.name);
        }
        for (int g = 0; g < 4 && spec_count_ < kMaxSpectators; ++g)
            if (lan::GuestConnected(g) && guest_to_roster_[g] == kSpectator) {
                spec_host_[spec_count_] = false;
                spec_slot_[spec_count_] = g;
                std::snprintf(spec_names_[spec_count_++], 32, "%s",
                              guest_name_[g][0] ? guest_name_[g] : "Guest");
            }

        auto rosterLine = [&]() {
            // Seats: for each of the four, occ,ready,HOST,name, separated by
            // '\x1f'. Then '\x1e' and the spectators, each HOST,name terminated
            // by '\x1f'. The host flag is a leading character rather than a
            // separate field, so the name still runs to the separator and cannot
            // be confused with one. The spectators carry it for the same reason
            // the seats do, and since round 219 for a reason that shows: a host
            // who stands up is a spectator, and is still the host.
            std::string s = "ROSTER";
            for (int i = 0; i < 4; ++i) {
                s += '\x1f';
                s += (roster_[i].occupied ? '1' : '0');
                s += (roster_[i].ready ? '1' : '0');
                s += (roster_[i].host ? '1' : '0');
                s += roster_[i].name;
            }
            s += '\x1e';
            for (int i = 0; i < spec_count_; ++i) {
                s += (spec_host_[i] ? '1' : '0');
                s += spec_names_[i];
                s += '\x1f';
            }
            return s;
        };
        auto broadcastRoster = [&]() {
            std::string line = rosterLine();
            lan::Broadcast(line);
        };

        bool changed = false;
        // The bot's seat, kept the way a guest's is: occupied, named, and ready
        // once WindBot has joined and readied up. Its deck is the host's own file.
        if (g_bot_slot >= 0) {
            if (!net::bot::Active()) {
                // WindBot never came up (or went away): give the seat back.
                g_bot_error = net::bot::LastError();
                roster_[g_bot_slot] = TagSlot{};
                slot_main_[g_bot_slot].clear(); slot_extra_[g_bot_slot].clear();
                slot_deck_valid_[g_bot_slot] = false;
                g_bot_slot = -1;
                changed = true;
            } else {
                TagSlot& b = roster_[g_bot_slot];
                b.occupied = true; b.host = false;
                b.ready = net::bot::Ready();
                std::snprintf(b.name, sizeof(b.name), "%s", net::bot::Name().c_str());
                if (!g_bot_deck_loaded) {
                    DeckData d;
                    if (deck_store::Load(g_bot_deck, d)) {
                        slot_main_[g_bot_slot] = d.main; slot_extra_[g_bot_slot] = d.extra;
                        slot_deck_valid_[g_bot_slot] = true;
                    }
                    g_bot_deck_loaded = true;
                }
                if (b.ready != g_bot_ready_seen) { g_bot_ready_seen = b.ready; changed = true; }
            }
        }
        if (g_bot_dirty) { g_bot_dirty = false; changed = true; }
        int slot; std::string m;
        // Stop draining the moment a covered transition is pending. A duel launch
        // is deferred behind the curtain (App::RequestTransition), so this lobby
        // renders for the whole fade-to-black AFTER deciding to leave — and if it
        // kept pulling, the very next bytes it swallowed would be the host's
        // relayed opening-hand messages, which only the Duel screen knows how to
        // feed to the mirror board. Left queued, they are consumed in order by
        // the right screen.
        //
        // The number of frames spent pending is deliberately not relied on here.
        // It was one when the curtain snapped up; it is now a couple of hundred
        // milliseconds' worth since the curtain eases up first, and it would
        // change again if that duration were retuned. The condition is "is a
        // transition pending", not "how long for", so none of that matters.
        while (!app.TransitionActive() && lan::NextFrom(slot, m)) {
            if (slot < 0 || slot >= 4) continue;
            // Capability, avatars, rematch. It also WATCHES the two notices
            // below (to greet an arrival and forget a departure) without
            // consuming them, so this has to come first.
            if (mplobby::SideLine(slot, m)) continue;
            if (m == "__JOIN__") {
                // Lowest free seat, bounded by how many this room HAS. Scanning
                // 1..3 in a two-seat room would hand a joiner seat 3 of a table
                // that only has two — a player nobody could see, and a start gate
                // that would wait for them forever.
                const int nseats = (host_.duel_mode == 1) ? 4 : 2;
                int rs = -1;
                for (int i = 1; i < nseats; ++i) {
                    bool taken = false;
                    for (int g = 0; g < 4; ++g) if (guest_to_roster_[g] == i) taken = true;
                    if (i == g_bot_slot) taken = true;           // a bot is sitting there
                    if (!taken) { rs = i; break; }
                }
                // rs == -1 means every seat was taken, which is no longer a
                // half-connected guest with nowhere to be: it is a SPECTATOR, and
                // kSpectator is that same -1 read as the thing it always meant.
                guest_to_roster_[slot] = rs;
                guest_name_[slot][0] = '\0';
                if (rs >= 0) {
                    roster_[rs].occupied = true;
                    roster_[rs].ready = false;
                    roster_[rs].name[0] = '\0';
                }
                // Greet the joiner: our rules + which roster slot they got.
                char s[192];
                SettingsLine(s, sizeof(s));
                lan::SendTo(slot, s);
                char ys[24]; std::snprintf(ys, sizeof(ys), "YOURSLOT %d", rs);
                lan::SendTo(slot, ys);

                // ...and OUR DECK, if we are already ready. This is round 220's
                // "never entered the duel screen" for the guest, and it is a
                // three-year-old-looking hole the moment you see it:
                //
                // A guest seeds its mirror board from the HOST's deck, and it
                // refuses to act on START until it has one (peer_deck_valid_).
                // The host only ever sent its deck from SendMyDeck(), which runs
                // when the host TOGGLES READY — so a host who readied before
                // anyone joined never sent it to the guest who arrived after.
                // The guest then took every RPS broadcast happily, drew the whole
                // roll, and silently dropped the START that followed: no duel, no
                // error, and an overlay with nothing left to do.
                //
                // There is a re-send that was meant to cover this, in the
                // lobby_init_ block below, but it cannot: that block only runs
                // while the state is Connected, and a multi-peer HOST never
                // leaves State::Hosting. (The comment there already records the
                // same trap catching the host's rules copy.) Serving it from
                // __JOIN__ is the one place that sees the arrival.
                if (my_ready_) {
                    std::string dl;
                    if (BuildMyDeckLine(dl)) lan::SendTo(slot, dl);
                }
                changed = true;
            } else if (m == "__LEFT__") {
                int rs = guest_to_roster_[slot];
                guest_to_roster_[slot] = -1;
                guest_name_[slot][0] = '\0';
                if (rs >= 0 && rs < 4) {
                    roster_[rs] = TagSlot{};   // clear it
                    slot_deck_valid_[rs] = false;
                    slot_main_[rs].clear(); slot_extra_[rs].clear();
                }
                changed = true;
            } else if (m.rfind("NAME ", 0) == 0) {
                // Kept for the guest ITSELF, not only for its seat: a spectator
                // has no roster slot, and without this the audience would be a
                // list of people called "Guest".
                std::snprintf(guest_name_[slot], sizeof(guest_name_[slot]), "%s",
                              m.c_str() + 5);
                int rs = guest_to_roster_[slot];
                if (rs >= 0 && rs < 4) {
                    std::strncpy(roster_[rs].name, m.c_str() + 5, 31);
                    roster_[rs].name[31] = '\0';
                }
                changed = true;
            } else if (m.rfind("RPSTHROW ", 0) == 0 || m.rfind("RPSPICK ", 0) == 0) {
                // A guest's own hand, or the winner's choice. Everything is
                // validated against the roster and the phase inside rps:: — a
                // line naming someone else's contestant, arriving in the wrong
                // phase, or trying to change an answer is simply refused, so a
                // guest cannot drive the machine, only feed it.
                const bool is_throw = (m[3] == 'T');
                const int  v  = std::atoi(m.c_str() + (is_throw ? 9 : 8));
                const int  c  = RpsContestantOf(guest_to_roster_[slot]);
                const bool ok = is_throw ? rps::HostThrow(rps_, c, v, SDL_GetTicks())
                                         : rps::HostChoice(rps_, c, v, SDL_GetTicks());
                // The host's own reveal clock starts here too when a guest's
                // throw is the one that completes the pair — otherwise the host
                // would time The Clash from the start of the throwing phase and
                // open on its last frame.
                if (ok) {
                    rps_arrived_ms_ = (uint32_t)(ImGui::GetTime() * 1000.0);
                    RpsBroadcast();
                }
            } else if (m == "NEXT") {
                // A guest is back in the room for the next duel. Recorded, not
                // acted on: the launch waits for the pick AND for everyone, and
                // OrderFrame is the one place that decides it has both.
                const int rs = guest_to_roster_[slot];
                if (order_open_ && rs >= 0 && rs < 4) order_ready_[rs] = true;
            } else if (m.rfind("ORDER ", 0) == 0) {
                // The previous duel's loser choosing the next one's order. Only
                // believed from the side the match actually named as the chooser
                // — a guest that is not the loser saying "ORDER 0" is a guest
                // trying to pick for somebody else.
                if (order_open_) {
                    const int rs = guest_to_roster_[slot];
                    const int side = (host_.duel_mode == 1) ? (rs / 2)
                                                            : ((rs == 1) ? 1 : 0);
                    const int pick = std::atoi(m.c_str() + 6);
                    // RpsContestantOf: the side's A seat and only it, the same
                    // gate the buttons now use. Believing a B seat here was the
                    // other half of "both members of the losing team can pick" —
                    // the host would take whichever arrived last.
                    if (rs >= 0 && rs < 4 && side == order_chooser_ &&
                        RpsContestantOf(rs) >= 0 && (pick == 0 || pick == 1)) {
                        // STORED, not launched. The chooser is allowed to answer
                        // the moment they arrive, and usually does — the other
                        // player is still reading the score on the duel screen.
                        // Launching here sent them a START they had no screen to
                        // receive it on. OrderFrame launches once the pick and
                        // the room agree.
                        order_ready_[rs] = true;      // they are plainly here
                        order_pick_      = pick;
                    }
                }
            } else if (m.rfind("RDY ", 0) == 0) {
                int rs = guest_to_roster_[slot];
                if (rs >= 0 && rs < 4) { roster_[rs].ready = (std::atoi(m.c_str()+4)!=0); changed = true; }
            } else if (m.rfind("DECK ", 0) == 0) {
                int rs = guest_to_roster_[slot];
                if (rs >= 0 && rs < 4) {
                    std::vector<uint32_t> pm, pe;
                    if (ParseDeckBody(m.c_str() + 5, pm, pe)) {
                        slot_foil_[rs]  = ParseDeckFoils(m, pm.size() + pe.size());
                        slot_main_[rs]  = std::move(pm);
                        slot_extra_[rs] = std::move(pe);
                        slot_deck_valid_[rs] = true;
                    }
                }
            } else if (m.rfind("SLOT ", 0) == 0) {
                // Guest requests a different roster slot; grant it if free.
                int want = std::atoi(m.c_str() + 5);
                int cur = guest_to_roster_[slot];
                if (want == kSpectator && cur != kSpectator) {
                    // Leaving a seat to watch. The seat is cleared outright,
                    // deck included: a spectator's deck is not in the duel, and
                    // leaving it behind in the slot would let the host start with
                    // a deck belonging to somebody who is not playing.
                    if (cur >= 0 && cur < 4) {
                        roster_[cur] = TagSlot{};
                        slot_deck_valid_[cur] = false;
                        slot_main_[cur].clear();
                        slot_extra_[cur].clear();
                    }
                    guest_to_roster_[slot] = kSpectator;
                    char ys[24]; std::snprintf(ys, sizeof(ys), "YOURSLOT %d", kSpectator);
                    lan::SendTo(slot, ys);
                    changed = true;
                } else if (want >= 0 && want < ((host_.duel_mode == 1) ? 4 : 2) &&
                           want != cur) {
                    bool taken = false;
                    for (int g = 0; g < 4; ++g) if (guest_to_roster_[g] == want) taken = true;
                    if (!taken && !roster_[want].occupied) {
                        TagSlot moved = (cur >= 0 && cur < 4) ? roster_[cur] : TagSlot{};
                        if (cur >= 0 && cur < 4) roster_[cur] = TagSlot{};
                        roster_[want] = moved; roster_[want].occupied = true;
                        // The deck this guest sent moves with them. It stayed filed
                        // under the OLD seat: the new seat had no deck until the
                        // guest sent another, and the empty old seat still held one
                        // a later occupant's START could have been dealt.
                        if (cur >= 0 && cur < 4) {
                            slot_main_[want]       = std::move(slot_main_[cur]);
                            slot_extra_[want]      = std::move(slot_extra_[cur]);
                            slot_deck_valid_[want] = slot_deck_valid_[cur];
                            slot_main_[cur].clear(); slot_extra_[cur].clear();
                            slot_deck_valid_[cur]  = false;
                        } else {
                            // From the audience: whatever deck that seat still
                            // holds belongs to someone else (the host may have
                            // moved out of it). This guest's own arrives next.
                            slot_main_[want].clear(); slot_extra_[want].clear();
                            slot_deck_valid_[want] = false;
                        }
                        // Coming from the audience there is no old slot to carry
                        // a name out of, so it comes from the guest itself.
                        if (roster_[want].name[0] == '\0')
                            std::snprintf(roster_[want].name, sizeof(roster_[want].name),
                                          "%s", guest_name_[slot][0] ? guest_name_[slot]
                                                                     : "Guest");
                        guest_to_roster_[slot] = want;
                        char ys[24]; std::snprintf(ys, sizeof(ys), "YOURSLOT %d", want);
                        lan::SendTo(slot, ys);
                        changed = true;
                    }
                }
            }
        }
        // Also re-broadcast if the host's own ready state or slot changed.
        static bool s_lastHostReady = false;
        static int  s_lastHostSlot  = 0;
        if (my_ready_ != s_lastHostReady) { s_lastHostReady = my_ready_; changed = true; }
        if (my_slot_ != s_lastHostSlot)   { s_lastHostSlot  = my_slot_;  changed = true; }
        // Back for a rematch: the ready flags were just stood down, so say so
        // once even though nothing else "changed". A guest already in the room
        // learns it is not ready as far as START DUEL is concerned.
        if (g_rematch_hello) { g_rematch_hello = false; changed = true; }
        if (changed) broadcastRoster();
        // Who sits where, by peer id (0 = us, 1 + transport slot = a guest), so
        // a guest can put each shared avatar on the right seat. Its own line
        // rather than a field of ROSTER: an older guest parses ROSTER by
        // position and must keep reading exactly what it always has.
        if (changed) {
            int p[4];
            for (int rs = 0; rs < 4; ++rs) {
                p[rs] = (rs == my_slot_) ? 0 : -1;
                for (int g = 0; g < 4; ++g)
                    if (guest_to_roster_[g] == rs && lan::GuestConnected(g)) p[rs] = g + 1;
            }
            char xs[48];
            std::snprintf(xs, sizeof(xs), "XSEAT %d %d %d %d", p[0], p[1], p[2], p[3]);
            lan::Broadcast(xs);
        }
    }
    if (!in_lobby) roster_lobby_ = false;   // lobby ended → the roster means nothing
    if (!in_lobby) mplobby::XReset();       // ...and neither does anything learnt over the X lines


    // Refresh the deck list once each time we enter the waiting room.
    if (in_lobby) { if (!deck_loaded_) RefreshDeckList(); }
    else          { deck_loaded_ = false; }

    // ── Lobby protocol: exchange names / ready flags / settings over the link ──
    if (st != lan::State::Connected) {
        lobby_init_ = false;                       // reset for the next connection
    } else {
        if (!lobby_init_) {                        // first frame of THIS connection
            start_recv_ = false;
            peer_deck_valid_ = false; peer_main_.clear(); peer_extra_.clear();
            duel_start_failed_ = false;
            peer_name_[0] = '\0';
            lan::SendMsg(std::string("NAME ") + host_.name);
            // What this build understands beyond the original room protocol. A
            // host that predates the line drops it, never answers with its own,
            // and is therefore treated exactly as before. Nothing learnt from a
            // previous room carries into this one.
            if (!lan::IsHost()) {
                mplobby::XReset();
                char xc[32];
                std::snprintf(xc, sizeof(xc), "XCAP 1 %d", mplobby::kMyCaps);
                lan::SendMsg(xc);
            }
            lan::SendMsg(my_ready_ ? "RDY 1" : "RDY 0");  // keep any ready set while waiting
            // ...and the deck that ready implied. A host can now ready in an
            // empty lobby, where SendMsg is a no-op, so without this the guest
            // arrives to a peer marked READY whose deck it never received — and
            // a guest seeds its mirror board from the host's deck, so it would
            // never start.
            if (my_ready_) SendMyDeck();
            // The host's "share my rules" copy used to sit here too, behind an
            // `if (lan::IsHost())`. It was UNREACHABLE from round 176 onward:
            // every host runs the multi-peer transport, a multi host is handled
            // by lan::UpdateMulti and therefore never leaves State::Hosting, and
            // this whole block only runs while the state is Connected. The live
            // path is the greeting sent on accept, above.
            lobby_init_ = true;
        }
        std::string m;
        // Same guard as the roster pump above: once a transition is pending this
        // lobby is on its way out, and anything it pulls here it would drop.
        while (!app.TransitionActive() && lan::NextMsg(m)) {
            if (mplobby::SideLine(-1, m)) {
                // Capability, avatars, rematch — nothing the room itself acts on.
            } else if (m.rfind("RPS ", 0) == 0) {
                // The host's state, whole, every time it changes. A guest never
                // advances a phase itself: two clients easing the same reveal
                // timer independently is how two boards end up a round apart.
                rps::State ns;
                if (rps::Decode(m.c_str() + 4, ns)) {
                    const bool new_phase = (!rps_open_ || ns.phase != rps_.phase ||
                                            ns.round != rps_.round);
                    rps_ = ns;
                    rps_open_ = (ns.phase != rps::Phase::Idle);
                    if (new_phase) {
                        // Timed from OUR clock: the host's phase_ms is its own
                        // uptime and means nothing on this machine.
                        rps_arrived_ms_  = (uint32_t)(ImGui::GetTime() * 1000.0);
                        rps_sent_throw_  = rps::kNone;
                        rps_sent_choice_ = -1;
                    }
                }
            } else if (m.rfind("NAME ", 0) == 0) {
                std::strncpy(peer_name_, m.c_str() + 5, sizeof(peer_name_) - 1);
                peer_name_[sizeof(peer_name_) - 1] = '\0';
            } else if (m == "NOSTART") {
                // The host gave up on starting the duel. Same abort it ran, so
                // the room, the overlay and the match layer end up in one state
                // on every machine.
                AbortDuelStart();
            } else if (m.rfind("START-TAG ", 0) == 0) {
                order_launching_ = true;    // the next duel is here; hold the overlay up
                // Host launched a tag duel. Payload: "START-TAG <mySlot> <myTeam>".
                // We don't run the core; we mirror the host's relayed board. Seed a
                // minimal mirror (our own deck on our team's side) and enter the duel
                // — the host's "M ..." messages populate the shared field from here.
                int ms = my_slot_, mt = my_slot_ / 2, md = -1;
                // Both fields or neither. A short line used to leave mt at the
                // ROSTER team, which is the wrong side of the board whenever the
                // other team won the roll and went first.
                if (std::sscanf(m.c_str() + 10, "%d %d %d", &ms, &mt, &md) < 2 ||
                    ms < 0 || ms > 3 || mt < 0 || mt > 1) {
                    AbortDuelStart();
                    continue;
                }
                // The third field is our CORE duelist index within the team. The
                // host loads the team going second B seat first (see LaunchDuel),
                // so it is not simply ms % 2. A host that does not send it loads
                // A seat first, where ms % 2 is right.
                if (md != 0 && md != 1) md = ms % 2;
                my_slot_ = ms;
                if (deck_sel_ >= 0 && deck_sel_ < (int)deck_list_.size()) {
                    DeckData mine;
                    if (deck_store::Load(deck_list_[deck_sel_], mine)) {
                        // Team layout on the board: con0 = team 0, con1 = team 1.
                        // Seed our own deck on our team; the other team fills via relay.
                        // ── The match this duel belongs to ──────────────
                        //
                        // This was MISSING, and a Double room's guests therefore
                        // played a best-of-3 with no match layer at all: Match()
                        // .live stayed false, so ScoreFinishedDuel returned "the
                        // match is over" on every duel, their notice read "Leave"
                        // where the host's read "Next Duel", their forfeit prompt
                        // offered two buttons instead of three, and their score
                        // line never appeared. The host does this for both modes
                        // because LaunchDuel's copy sat above the tag branch.
                        //
                        // core0 is the LOBBY side holding core seat 0. My lobby
                        // side is my slot's team (slots 0,1 = side 0; 2,3 = side
                        // 1); my CORE team is mt, which the host already baked
                        // the going-first decision into.
                        {
                            const int myside = ms / 2;
                            const int core0  = (mt == 0) ? myside : (1 - myside);
                            mplobby::MatchStartDuel(host_.best_of ? 3 : 1, core0);
                        }
                        RegisterDuelFoils(&mine);
                        std::vector<uint32_t> t0m, t0e, t1m, t1e;
                        if (mt == 0) { t0m = mine.main; t0e = mine.extra; }
                        else         { t1m = mine.main; t1e = mine.extra; }
                        // Deferred behind the curtain (see App::RequestTransition).
                        // A guest doesn't run the rules core, so it has no shuffle
                        // or Lua compile to hide — but it has the WORSE art problem
                        // of the two: its opponents' cards are entirely cold, and
                        // four seats' worth of them land at once. The covered hold
                        // is what the async decode workers get to run in.
                        App* papp = &app;
                        int slp = host_.starting_lp;
                        // The host's Time Limit, which this client already holds:
                        // the SET line carries it and the guest adopts it into
                        // host_ the moment it arrives. Captured by value like slp,
                        // because the lambda runs a frame later behind the curtain.
                        const int tsec = host_.time_limit;
                        app.RequestTransition([this, papp, t0m, t0e, t1m, t1e, mt, md, slp, tsec]() {
                            engine::StartGuestDuel(t0m, t0e, t1m, t1e, slp, tsec);
                            engine::SetNetRole(2 /* Guest */);
                            engine::SetTagSeat(mt, md);  // core team, core duelist in team
                            engine::SetNetSendCallbacks(
                                [](const std::string& hex) { lan::SendMsg("M " + hex); },
                                [](const std::string& hex) { lan::SendMsg("R " + hex); });
                            keep_connection_on_exit_ = true;
                            start_recv_ = true;
                            papp->GoTo(Screen::Duel);
                        });
                        break;
                    }
                }
                // Fell through: no deck selected, or it would not load. Same
                // treatment its 1v1 twin already had — say so and drop the roll,
                // rather than discarding the line and leaving this client on a
                // finished rock-paper-scissors overlay while the other three
                // machines are already duelling. Round 223.
                AbortDuelStart();
            } else if (m.rfind("WATCH ", 0) == 0) {
                // ── Spectating: the host started a duel we are watching ──────
                // "WATCH <tag> <lp> <seconds>". The same guest mirror a player
                // gets, seeded with no decks (the stream fills them in, as it
                // does for a tag guest's opponents), seen from the first player's
                // chair, and answering nothing (engine::SetSpectator).
                if (lan::IsHost() || my_slot_ >= 0) continue;
                // "<deck0> <extra0> <deck1> <extra1>" follow on a newer host:
                // pile SIZES only, never the cards (see WatchPileSizes).
                int tag = 0, lp = host_.starting_lp, tsec = host_.time_limit;
                int pd0 = 0, pe0 = 0, pd1 = 0, pe1 = 0;
                std::sscanf(m.c_str() + 6, "%d %d %d %d %d %d %d",
                            &tag, &lp, &tsec, &pd0, &pe0, &pd1, &pe1);
                if (lp <= 0 || lp > 1000000) lp = 8000;
                RpsClose(); OrderClose();
                start_recv_ = true;
                App* papp = &app;
                app.RequestTransition([this, papp, tag, lp, tsec, pd0, pe0, pd1, pe1]() {
                    const std::vector<uint32_t> none;
                    engine::StartGuestDuel(none, none, none, none, lp, tsec);
                    duel::EngineSeedHiddenPiles(0, pd0, pe0);
                    duel::EngineSeedHiddenPiles(1, pd1, pe1);
                    engine::SetNetRole(2 /* Guest */);
                    if (tag) engine::SetTagSeat(0, 0);
                    else     engine::SetHostSeat(1);      // watch from core seat 0's side
                    engine::SetSpectator(true);
                    // Nothing to send: a spectator never answers.
                    engine::SetNetSendCallbacks({}, {});
                    keep_connection_on_exit_ = true;
                    papp->GoTo(Screen::Duel);
                });
                break;                       // the duel screen reads the rest, in order
            } else if (m == "START" || m.rfind("START ", 0) == 0) {
                start_recv_ = true;
                order_launching_ = true;    // the next duel is here; hold the overlay up
                // We're the guest: the host is running the real duel. It relays
                // every core message to us (fed through the exact same parsing
                // this client already has), and our own responses relay back.
                //
                // "START <seat>" names OUR core seat, which the lobby's
                // rock-paper-scissors decided; a bare "START" means seat 1,
                // which is what it always meant and what it still means when the
                // host goes first. The mirror is seeded in CORE order — con0 is
                // whichever side takes turn 1, not "the host" — so the board and
                // the prompt gating agree with the machine running the rules.
                const int my_core = (m.size() > 6) ? (std::atoi(m.c_str() + 6) & 1) : 1;
                // A SEAT, not merely "not the host". "START <n>" goes out on
                // HostSend, which on a multi-peer host is a broadcast — and every
                // host is multi-peer now, so a SPECTATOR received it too and ran
                // the whole seated-guest path: the same LocalSeat as the real
                // guest, so PromptIsLocal was true on both and TWO clients
                // answered the same core seat, feeding duplicate responses into
                // the host's authoritative core. Its match layer was wrong too —
                // my_slot_ == -1 falls through the (my_slot_ == 1) test below as
                // side 0. The tag path never had this: START-TAG is sent per
                // guest and skips unseated slots outright.
                const bool i_have_a_seat = (my_slot_ >= 0 && my_slot_ <= 1);
                if (!lan::IsHost() && i_have_a_seat && peer_deck_valid_ &&
                    deck_sel_ >= 0 && deck_sel_ < (int)deck_list_.size()) {
                    DeckData mine;
                    if (deck_store::Load(deck_list_[deck_sel_], mine)) {
                        App* papp = &app;
                        int slp = host_.starting_lp;
                        const int tsec = host_.time_limit;   // from the host's SET line
                        const bool i_go_first = (my_core == 0);
                        // The same match bookkeeping the host does in LaunchDuel,
                        // from the one fact a guest is told: its own core seat.
                        // core seat 0 belongs to whichever lobby side goes first,
                        // so that side is mine when my_core is 0 and the other
                        // when it is 1.
                        {
                            const int myside = (my_slot_ == 1) ? 1 : 0;
                            const int core0  = (my_core == 0) ? myside : (1 - myside);
                            mplobby::MatchStartDuel(host_.best_of ? 3 : 1, core0);
                        }
                        RegisterDuelFoils(&mine);
                        std::vector<uint32_t> c0m = i_go_first ? mine.main   : peer_main_;
                        std::vector<uint32_t> c0e = i_go_first ? mine.extra  : peer_extra_;
                        std::vector<uint32_t> c1m = i_go_first ? peer_main_  : mine.main;
                        std::vector<uint32_t> c1e = i_go_first ? peer_extra_ : mine.extra;
                        app.RequestTransition([this, papp, c0m, c0e, c1m, c1e, slp, tsec, my_core]() {
                            engine::StartGuestDuel(c0m, c0e, c1m, c1e, slp, tsec);
                            engine::SetNetRole(2 /* Guest */);
                            // LocalSeat() is derived from the HOST's seat, so
                            // ours is the other one. This is what puts our own
                            // field at the bottom of our screen and makes us
                            // answer our own prompts rather than the opponent's.
                            engine::SetHostSeat(1 - my_core);
                            engine::SetNetSendCallbacks(
                                [](const std::string& hex) { lan::SendMsg("M " + hex); },
                                [](const std::string& hex) { lan::SendMsg("R " + hex); });
                            keep_connection_on_exit_ = true;
                            papp->GoTo(Screen::Duel);
                        });
                        // Stop draining messages in the lobby: the very next bytes
                        // are the host's relayed opening-hand ("M ...") messages,
                        // which only the Duel screen knows how to feed to the mirror
                        // board. Leaving them queued (instead of pulling+dropping
                        // them here) lets the Duel screen consume them in order.
                        // The while-condition above now also stops this pump on the
                        // one extra lobby frame the deferral costs, so the queue is
                        // still intact when the Duel screen takes over.
                        break;
                    }
                }
                // A spectator is not a failure. It holds no seat, so a duel
                // starting is simply not addressed to it: drop the roll so the
                // room is visible again, and say nothing about decks. (Its own
                // way in is the host's WATCH line, which arrives just before.)
                if (!lan::IsHost() && my_slot_ < 0) { RpsClose(); OrderClose(); continue; }
                // Fell through: we cannot act on this START. Before round 220
                // that was SILENT — the message was dropped and the lobby (or,
                // since the roll, the rock-paper-scissors overlay) sat there
                // forever with the host already in the duel. Say so instead, and
                // drop the roll so the player can read it and leave.
                AbortDuelStart();
            } else if (m.rfind("DECK ", 0) == 0) {
                // "DECK <mainN> <ids...> <extraN> <ids...>" — the peer's deck, sent
                // when they READY UP. Only the HOST actually uses this (to build the
                // real 2-player duel); the guest just keeps it parsed for symmetry.
                std::vector<uint32_t> pm, pe;
                const char* p = m.c_str() + 5;
                char* end = nullptr;
                long mn = std::strtol(p, &end, 10);
                bool ok = (end != p);
                p = end;
                for (long i = 0; ok && i < mn; ++i) {
                    long v = std::strtol(p, &end, 10);
                    if (end == p) { ok = false; break; }
                    pm.push_back((uint32_t)v); p = end;
                }
                long en = ok ? std::strtol(p, &end, 10) : 0;
                ok = ok && (end != p);
                p = end;
                for (long i = 0; ok && i < en; ++i) {
                    long v = std::strtol(p, &end, 10);
                    if (end == p) { ok = false; break; }
                    pe.push_back((uint32_t)v); p = end;
                }
                if (ok && !pm.empty()) {
                    peer_foil_ = ParseDeckFoils(m, pm.size() + pe.size());
                    peer_main_ = std::move(pm);
                    peer_extra_ = std::move(pe);
                    peer_deck_valid_ = true;
                }
            } else if (m.rfind("SET ", 0) == 0) {  // guest adopts host's rules for display
                int f,dm,bo,tl,ns,nc,nz,lp,hd,dr;
                if (std::sscanf(m.c_str() + 4, "%d %d %d %d %d %d %d %d %d %d",
                        &f,&dm,&bo,&tl,&ns,&nc,&nz,&lp,&hd,&dr) == 10) {
                    host_.forbidden_idx = f; host_.duel_mode = dm; host_.best_of = bo; host_.time_limit = tl;
                    host_.dont_shuffle = (ns!=0); host_.dont_check_contents = (nc!=0);
                    host_.dont_check_size = (nz!=0);
                    host_.starting_lp = lp; host_.starting_hand = hd; host_.cards_per_draw = dr;
                    // A guest is in a ROSTER lobby whatever the mode; `dm` only
                    // decides how many seats it draws and whether they are teams.
                    roster_lobby_ = true;
                }
            } else if (m.rfind("YOURSLOT ", 0) == 0) {
                my_slot_ = std::atoi(m.c_str() + 9);
            } else if (m.rfind("ROSTER", 0) == 0) {
                // Unpack: after "ROSTER", each slot is separated by '\x1f' then
                // occ(1) ready(1) name(rest).
                for (int i = 0; i < 4; ++i) roster_[i] = TagSlot{};
                const char* p = m.c_str() + 6;   // skip "ROSTER"
                int idx = 0;
                while (*p == '\x1f' && idx < 4) {
                    ++p;                          // past separator
                    if (!*p) break;
                    roster_[idx].occupied = (*p++ == '1');
                    if (!*p) break;
                    roster_[idx].ready = (*p++ == '1');
                    if (!*p) break;
                    roster_[idx].host = (*p++ == '1');
                    // Name runs to the next separator, the start of the spectator
                    // section, or the end of the line.
                    std::string nm;
                    while (*p && *p != '\x1f' && *p != '\x1e') nm.push_back(*p++);
                    std::strncpy(roster_[idx].name, nm.c_str(), 31);
                    roster_[idx].name[31] = '\0';
                    ++idx;
                }
                // ── The audience ─────────────────────────────────────────────
                // Everything after \x1e is spectator names, each terminated by
                // \x1f. Put after the seats rather than mixed in with them so the
                // seat parser above is untouched by their presence: a build that
                // predates spectators simply stops at \x1e and reads the same
                // four seats it always did.
                spec_count_ = 0;
                if (const char* sp = std::strchr(p, '\x1e')) {
                    ++sp;
                    while (*sp && spec_count_ < kMaxSpectators) {
                        std::string nm;
                        while (*sp && *sp != '\x1f') nm.push_back(*sp++);
                        if (*sp == '\x1f') ++sp;
                        if (nm.empty()) continue;
                        // Leading HOST flag, then the name (round 219). An entry
                        // without one cannot occur — both ends ship together —
                        // but a name is at least one character, so reading the
                        // flag can never eat the whole entry.
                        const bool ish = (nm[0] == '1');
                        spec_host_[spec_count_] = ish;
                        std::snprintf(spec_names_[spec_count_], 32, "%s", nm.c_str() + 1);
                        ++spec_count_;
                    }
                }
            }
        }
    }
    // Reset our ready flag when not in a waiting room at all.
    if (!in_lobby) my_ready_ = false;

    // ── Rematch: keep a guest's READY and the host's roster in agreement ─────
    // See g_rematch_sync. Held while a transition is pending, like the pumps
    // above, so nothing is written into a duel that is about to start.
    if (!in_lobby) {
        g_rematch_sync = false; g_rematch_hello = false; g_rematch_timer = 0.0f;
    } else if (g_rematch_sync && !lan::IsHost() && !app.TransitionActive()) {
        const char* rdy = my_ready_ ? "RDY 1" : "RDY 0";
        if (g_rematch_hello) {
            // "I am back." If the host is already in the room this makes it
            // answer with a current ROSTER; if it is not, it is dropped and the
            // host's own first frame back does the same job.
            g_rematch_hello = false;
            g_rematch_timer = 0.0f;
            lan::SendMsg(rdy);
        } else if (my_slot_ >= 0 && my_slot_ < 4 && roster_[my_slot_].occupied &&
                   roster_[my_slot_].ready != my_ready_) {
            // A beat of patience first: the ordinary click-then-ROSTER round
            // trip disagrees for a frame or two and must not trigger this.
            g_rematch_timer += ImGui::GetIO().DeltaTime;
            if (g_rematch_timer >= 1.0f) {
                g_rematch_timer = 0.0f;
                lan::SendMsg(rdy);
                if (my_ready_) SendMyDeck();
            }
        } else {
            g_rematch_timer = 0.0f;
        }
    }

    // ── The X lines' per-frame work: rematch snapshot, auto-start, avatars ───
    // See the block above ScreenLAN::OnEnter for what these lines are.
    if (in_lobby) {
        mplobby::XState& x = mplobby::g_x;
        x.touched = true;
        const bool i_am_host = lan::IsHost();

        // Is a one-click rematch possible for the duel this room would launch?
        // A 1v1 between two seated players whose builds both understand XRM.
        // Taken every frame, so whatever is true on the frame the duel starts
        // is what the result screen works from. A Double room is left out on
        // purpose: four players would each have to agree and re-seat, and the
        // room already does that well — it keeps the return-to-room rematch.
        x.rm_ok  = false;
        x.rm_opp = -1;
        x.rm_tag = false;
        for (int g = 0; g < 4; ++g) x.rm_gin[g] = false;
        if (host_.duel_mode == 1 && my_slot_ >= 0 && my_slot_ < 4 &&
            roster_[0].occupied && roster_[1].occupied && roster_[2].occupied && roster_[3].occupied) {
            // A full Double table. Everyone's build has to understand XRM; the
            // host is the only one that can see the guests' capabilities.
            bool all = true;
            if (i_am_host) {
                int seated = 0;
                for (int g = 0; g < 4; ++g) {
                    if (guest_to_roster_[g] < 0 || !lan::GuestConnected(g)) continue;
                    ++seated;
                    x.rm_gin[g] = true;
                    if (!(x.guest_caps[g] & mplobby::kCapRematch)) all = false;
                }
                if (seated != 3) all = false;
            } else if (!(x.host_caps & mplobby::kCapRematch)) {
                all = false;
            }
            x.rm_ok  = all;
            x.rm_tag = all;
            std::snprintf(x.rm_name, sizeof(x.rm_name), "%s", "the other players");
        }
        if (host_.duel_mode != 1 && my_slot_ >= 0 && my_slot_ <= 1 &&
            roster_[1 - my_slot_].occupied) {
            const int os = 1 - my_slot_;
            if (i_am_host) {
                for (int g = 0; g < 4; ++g)
                    if (guest_to_roster_[g] == os && lan::GuestConnected(g) &&
                        (x.guest_caps[g] & mplobby::kCapRematch)) {
                        x.rm_ok  = true;
                        x.rm_opp = g;
                    }
            } else if (roster_[os].host && (x.host_caps & mplobby::kCapRematch)) {
                x.rm_ok = true;
            }
            std::snprintf(x.rm_name, sizeof(x.rm_name), "%s",
                          roster_[os].name[0] ? roster_[os].name : "Opponent");
        }
        // Asked / answered / gone belong to ONE result screen. With the room on
        // screen there is none, so a line that arrives late cannot be waiting
        // for the next one.
        x.rm_mine = x.rm_peer = x.rm_gone = x.rm_go = x.rm_took = false;
        x.rm_votes = 0;
        for (int g = 0; g < 4; ++g) x.rm_gvote[g] = false;

        // ── Both players pressed REMATCH ─────────────────────────────────────
        // They arrive here by the ordinary rematch road (OnEnter has already
        // cleared the old score and stood everyone down — g_rematch_sync), and
        // this does for them what they would otherwise click: ready up, under
        // the same deck check the READY pill applies, and on the host press
        // START DUEL — RpsBegin, the very call the button makes, so the roll
        // and LaunchDuel run exactly as they do for any other start.
        //
        // The host waits for the guest's fresh RDY before it starts. That RDY
        // can only have been sent from this screen, so it is also the proof the
        // guest is back in the room and listening for START.
        if (x.rm_auto && !app.TransitionActive()) {
            if (x.rm_auto_t == 0.0f)
                ui::skin::Toast("Rematch accepted. Starting the next duel...");
            x.rm_auto_t += ImGui::GetIO().DeltaTime + 0.0001f;
            if (!x.rm_ok || !g_rematch_sync) {
                x.rm_auto = false;      // not the room we expected; leave it to the player
            } else if (x.rm_auto_t > 12.0f) {
                x.rm_auto = false;
                ui::skin::Toast("The rematch did not start by itself. Ready up and start it from the room.", true);
            } else {
                if (!my_ready_) {
                    RefreshDeckCheck();
                    if (deck_valid_) {
                        my_ready_ = true;
                        lan::SendMsg("RDY 1");
                        SendMyDeck();
                    } else {
                        x.rm_auto = false;
                        ui::skin::Toast("Your deck is not legal in this room. Choose another and ready up.", true);
                    }
                }
                if (x.rm_auto && my_ready_) {
                    if (!i_am_host) {
                        x.rm_auto = false;                  // the host starts it
                    } else if (!rps_open_ && !order_open_) {
                        bool all_ready = true;
                        if (x.rm_tag) {
                            for (int r = 0; r < 4; ++r)
                                if (!roster_[r].occupied || !roster_[r].ready ||
                                    (r != my_slot_ && !slot_deck_valid_[r])) all_ready = false;
                        } else {
                            const int os = 1 - my_slot_;
                            all_ready = roster_[my_slot_].ready && roster_[os].occupied &&
                                        roster_[os].ready && slot_deck_valid_[os];
                        }
                        if (all_ready) {
                            x.rm_auto = false;
                            RpsBegin();
                        }
                    }
                }
            }
        }

        // ── Avatars ──────────────────────────────────────────────────────────
        // Ours goes out once per room and again when it changes — a second
        // after the last change, so stepping through the emblems sends the one
        // the player stopped on rather than every one they passed.
        const uint32_t rev = profile::AvatarRevision();
        const double   now = ImGui::GetTime();
        if (rev != x.seen_rev) { x.seen_rev = rev; x.change_at = now; x.dirty = true; }
        if (!app.TransitionActive()) {
            if (i_am_host) {
                // A guest is sent ours when its XCAP arrives (SideLine); this
                // is only for a change made while guests are already here.
                if (x.dirty && now - x.change_at >= 1.0) {
                    x.dirty = false;
                    for (int g = 0; g < 4; ++g)
                        if (lan::GuestConnected(g) && (x.guest_caps[g] & mplobby::kCapAvatar))
                            mplobby::XQueueLocal(g, 0);
                }
            } else if (x.host_caps & mplobby::kCapAvatar) {
                if (!x.sent_any || (x.dirty && now - x.change_at >= 1.0)) {
                    x.sent_any = true;
                    x.dirty    = false;
                    mplobby::XQueueLocal(-1, 0);
                }
            }
            // Drain the queue at a fixed rate. Held while a duel launch is
            // pending, like the pumps above; what is left waits for the room.
            x.tx_budget += ImGui::GetIO().DeltaTime * mplobby::kAvBytesPerSec;
            if (x.tx_budget > 4000.0f) x.tx_budget = 4000.0f;
            while (!x.tx.empty()) {
                const int          target = x.tx.front().first;
                const std::string& line   = x.tx.front().second;
                const bool live = (target < 0) ? !i_am_host
                                               : (i_am_host && lan::GuestConnected(target));
                if (!live) { x.tx.pop_front(); continue; }
                if (x.tx_budget < (float)line.size()) break;
                x.tx_budget -= (float)line.size();
                if (target < 0) lan::SendMsg(line);
                else            lan::SendTo(target, line);
                x.tx.pop_front();
            }
        }
    }

    ImGuiIO& io = ImGui::GetIO();
    float sw = io.DisplaySize.x, sh = io.DisplaySize.y;
    ui::fit::CaptureBase();   // the un-fitted scale every ui::fit::Scope below works from

    // ── The roll owns the screen ─────────────────────────────────────────────
    //
    // Aimer, round 217: "the RPS should happen while in the duel, but prior to
    // drawing the starting hand."
    //
    // It cannot literally run inside the duel, and it is worth being exact about
    // why: ygopro-core has no "who goes first" option. Turn 1 always belongs to
    // core player 0, so GOING FIRST *IS* THE SEAT ASSIGNMENT -- which deck is
    // loaded into core seat 0 -- and that is fixed the moment the duel is
    // created, in the same call that deals the opening hands. A roll staged
    // after the core duel exists would have nothing left to decide.
    //
    // What it can be, and now is, is its own stage. The lobby is gone the frame
    // START DUEL is pressed: no card, no roster, no chrome bar, just the roll on
    // black. The duel is then created from its result, so nothing has been dealt
    // and no hand drawn until the roll has finished -- which is the ordering Aimer
    // is asking for, and the earliest point the engine will accept the answer.
    //
    // Everything ABOVE this line still runs: the host's message pump (which is
    // what feeds it the guests' throws) and the guest's RPS decode both live in
    // the logic half of Render, before any drawing. Only the DRAWING is skipped.
    // ── A duel of this match just finished ───────────────────────────────────
    // The handover is picked up here rather than in OnEnter because a guest can
    // arrive back before the host has scored, and this is asked every frame.
    if (!order_open_ && mplobby::PeekNextDuel().pending) {
        const mplobby::NextDuel& nd = mplobby::PeekNextDuel();
        order_open_    = true;
        // A fresh pick is not a launch. LaunchDuel sets this for the opening duel
        // too — where order_open_ is false, so nothing ever takes it down again —
        // and a stale true here would make the fallback below close this overlay
        // on its very first frame, since no transition is running by then.
        order_launching_ = false;
        order_winner_  = nd.winner;
        order_chooser_ = nd.chooser;
        order_duel_    = nd.duel_no;
        order_sent_    = -1;
        order_pick_    = -1;
        order_resend_  = 0.0f;        // announce on the very next frame
        for (bool& r : order_ready_) r = false;

        // "I am back in the room." Arriving here IS the Next Duel click — it is
        // the only road that reaches this overlay — so reporting in is done here
        // rather than at the button, where the duel screen would have to know
        // about the room's protocol.
        const int my_rs = (my_slot_ >= 0 && my_slot_ < 4) ? my_slot_ : -1;
        if (my_rs >= 0) order_ready_[my_rs] = true;
    }
    if (order_open_) {
        // The launch was queued and the curtain has come and gone without taking
        // us anywhere — so it failed (no core, a missing deck, StartDuel
        // refusing). Drop the overlay and let the lobby draw, where
        // duel_start_failed_ already has an error line waiting. Exactly the
        // fallback rps_launching_ has, and needed for the same reason: with the
        // overlay now held up THROUGH the transition, a transition that never
        // navigates would leave this screen showing a finished pick for good.
        if (order_launching_ && !app.TransitionActive()) {
            // A HOST that could not start has to say so. Its guests are sitting
            // on this same overlay with their own order_launching_ still false —
            // so this fallback cannot fire for them — resending NEXT/ORDER every
            // 0.4s at a host that has given up, with no way out but Escape, which
            // drops the room. NOSTART puts every client through the same abort,
            // which also keeps the match layer agreeing: all of them drop the
            // handover, so the next start begins a fresh match on every machine
            // rather than the host alone deciding that.
            if (lan::IsHost()) lan::Broadcast("NOSTART");
            AbortDuelStart();
        } else {
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(sw, sh));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Black());
        ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0, 0, 0, 0));
        ImGui::Begin("##lan_bg", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        OrderFrame(app, sw, sh);
        return;
        }
    }

    if (rps_open_) {
        // The launch was queued and the curtain has come and gone without taking
        // us anywhere — so it failed (no core, a missing deck, StartDuel refusing).
        // Drop the roll and let the lobby draw, where duel_start_failed_ already
        // has an error line waiting. Without this the screen would sit on a
        // finished roll for good.
        if (rps_launching_ && !app.TransitionActive()) {
            // Same announcement its between-duels twin makes, and needed more
            // here: this is the OPENING duel of every configuration. A host whose
            // LaunchDuel refuses (no core, a deck that will not load, StartDuel
            // saying no) fails BEFORE it sends START, so its guests never hear
            // anything at all — and rps_launching_ is only ever set inside
            // IsHost() guards, so this fallback cannot fire for them. They sat on
            // a finished roll forever, with Escape as the only way out.
            if (lan::IsHost()) lan::Broadcast("NOSTART");
            AbortDuelStart();
        } else {
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(sw, sh));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Black());
        ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0, 0, 0, 0));
        ImGui::Begin("##lan_bg", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        RpsFrame(app, sw, sh);
        return;
        }
    }

    // Background
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Black());
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0,0,0,0));
    ImGui::Begin("##lan_bg", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    // S(46), the deck editor's figure, not S(56). Aimer asked for these to match,
    // and the ten pixels are not a style choice: everything below the bar is laid
    // out in what is left of the screen, so a shorter bar is ten more pixels of
    // card on every window size.
    float chrome_h = S(46.0f);
    // Two instances of this screen, two identities. The multiplayer one says so
    // and goes BACK to the browser it came from — Aimer's "make sure the
    // multiplayer doesn't transfer into the LAN section when exiting".
    const Screen back_to = mp_mode_ ? Screen::Multiplayer : Screen::MainMenu;
    // ── Back is ONE step, not a shortcut out ─────────────────────────────────
    //
    // On LAN the waiting room and the game browser are the same screen wearing
    // two faces, so "back" out of a room was landing on the MAIN MENU — skipping
    // the browser the player came through. Aimer: "we want if you back arrow in a
    // lan lobby for it to first back to the lan search, then click again to bring
    // to the main menu."
    //
    // In a room, back drops the room and stays put; the screen then draws its
    // browser half. That is a change of CONTENTS with no navigation, which is
    // exactly what RequestTransition's in_place is for — without it App reads
    // "no screen change" as "the action declined" and cuts the curtain instead
    // of fading it.
    //
    // Multiplayer already worked this way and is untouched: its two halves are
    // genuinely two screens, so its back is a real navigation either way.
    const bool lan_in_room = !mp_mode_ &&
        (st == lan::State::Hosting || st == lan::State::Connected);

    if (ui::ChromeBar(mp_mode_ ? "MULTIPLAYER" : "LAN GAMES", sw, chrome_h)) {
        if (lan_in_room) {
            // Behind the curtain, like every other teardown — see below.
            app.RequestTransition([]() { lan::Stop(); },
                                  App::TransSpeed::Quick, /*in_place=*/true);
            ImGui::End();   // bg
            return;
        }
        // NO LeaveRoom() here. OnExit already does it, and OnExit runs INSIDE the
        // curtain — GoTo calls it from the transition's action, at full black.
        //
        // Tearing down out here instead is what Aimer saw: "the multiplayer screen
        // / lan screen flashes back in for a couple frames then fades to the main
        // menu". Dropping the room on the click frame makes lan::GetState() go
        // Idle immediately, and the REST OF THAT FRAME re-renders this screen as
        // the BROWSER — the waiting-room branch has nothing left to draw. So the
        // fade-out that follows is a fade-out of the browser, which the player
        // never asked to see and which was never on screen a moment earlier.
        //
        // Left alone, the lobby keeps drawing itself for the whole close-out and
        // the room is dropped behind the black, which is the order every other
        // exit in the game uses.
        app.GoToFaded(back_to);
    }

    // Re-read because the transport runs on its own clock, NOT because the back
    // button changed it — it no longer does anything but queue a transition, and
    // that is the point of this round's fix.
    st = lan::GetState();

    // (The private entry curtain lived here, for the reason its comment gave:
    // "this screen is entered with a bare GoTo, so its first frame is on the
    // glass". It is entered through App::GoToFaded now, whose curtain is
    // already up when OnEnter runs and stays up through the fit solve — so a
    // second curtain here would only be revealed by the first one lifting.
    // Round 213.)

    // The multiplayer waiting room has no browser half. Its listing lives on the
    // Multiplayer page, so with no room open and nothing connecting there is
    // nothing for this screen to be — go back rather than falling through into
    // the LAN game browser, which is exactly the "transfers into the LAN
    // section" Aimer is asking me to stop.
    if (mp_mode_ && (st == lan::State::Idle || st == lan::State::Error)) {
        app.GoToFaded(Screen::Multiplayer);
        ImGui::End();   // bg
        return;
    }

    // Auto-refresh tick. Only in the browser (there is nothing to discover once
    // you are hosting or connected), and never on top of a search already
    // running — re-broadcasting every 10s regardless of whether the last one
    // finished is how a "refresh" turns into a flood.
    if (auto_refresh_ && st == lan::State::Idle && !lan::IsSearching()) {
        const uint32_t now = SDL_GetTicks();
        if (last_auto_search_ == 0 || now - last_auto_search_ >= kAutoRefreshMs) {
            last_auto_search_ = now;
            lan::StartSearch();
        }
    }

    // ── Centered card ────────────────────────────────────────────────────────
    //
    // The card takes the room that EXISTS and never asks for more. It once had a
    // FLOOR — `if (card_h < S(360)) card_h = S(360);` — which made the card taller
    // than the space it was being placed in on a short window, and the panel then
    // ran off the bottom of the screen, which no amount of internal layout could
    // have saved. Whatever is left after the chrome bar is what there is; the fit
    // factor makes the contents suit it.
    // The waiting room is the design-port layout now (round 189): two seat
    // columns side by side and a rules grid, which wants the same 1000-wide
    // panel the Duel Settings dialog uses. The BROWSER half of this screen is
    // still the old design and keeps its own width until its turn comes.
    const bool in_room = (st == lan::State::Connected || st == lan::State::Hosting);

    // ── Someone came into the room ───────────────────────────────────────────
    // The player-enter cue, whenever the room holds more OTHER people than it
    // did a frame ago: a guest joining (seated or watching), or a bot sitting
    // down. Counted rather than compared seat by seat, so a player changing
    // chairs, or a spectator taking a seat, is not an arrival. Not on the frame
    // the room opens: that is this client arriving, and the room it lands in
    // filling up a moment later is heard once, as this client entering.
    {
        static int  s_others  = 0;
        static bool s_was_in  = false;
        int others = 0;
        if (in_room) {
            for (int i = 0; i < 4; ++i)
                if (roster_[i].occupied && i != my_slot_) ++others;
            others += spec_count_ - (my_slot_ == kSpectator ? 1 : 0);
        }
        if (in_room && s_was_in && others > s_others) sfx::Play(sfx::Id::PlayerEnter);
        s_others = others;
        s_was_in = in_room;
    }

    const float margin = S(22.0f);
    // The WAITING ROOM is a form and has a natural width — two seat columns and
    // a rules grid, the same 1000 the Duel Settings dialog uses. The BROWSER is a
    // table, and a table's job is to use the room it is given, which is what the
    // Multiplayer browser beside it already does. S(1150) was a fixed width from
    // when the whole game was letterboxed into 16:9 and there was no more room to
    // have; now that the menus get the real window (see App::BeginFrame), holding
    // the table at 1150 would leave the reclaimed width as mat either side of it.
    // Capped so a very wide monitor stretches the rows to something absurd.
    float card_w = in_room ? S(1000.0f) : (sw - margin * 2.0f);
    if (!in_room && card_w > S(1720.0f)) card_w = S(1720.0f);
    if (card_w > sw - margin * 2.0f) card_w = sw - margin * 2.0f;
    // The card's BAND is host_dialog::DialogBox — the same rectangle the
    // settings modal lays itself over, and the same one Multiplayer's CREATE
    // ROOM uses from a screen with a full-bleed card of its own. It used to be
    // computed here, which was fine while this card was the only thing that
    // cared; it is now one of three, so the figures live in one place.
    const auto dbox = ui::host_dialog::DialogBox(sh, chrome_h);
    float card_h = dbox.h;
    // The cap and the floor moved INTO DialogBox with the rest of the band. Note
    // that it is ONE figure for both duel modes: it was S(943) for Double and
    // S(874) for Single, which meant the card physically changed height the
    // moment the host toggled the mode — in the settings dialog, while looking at
    // the lobby behind it. That is Aimer's "windows visually expand and detract",
    // and no amount of smoothing fixes a layout that is genuinely two sizes.
    //
    // The split was legacy anyway. It dates from a Double roster stacked four
    // deep; the two team columns put four seats in the height of two, so the real
    // difference between the modes is ONE caption row (~S(13)) — not the S(69)
    // the two caps encoded.
    float card_x = (sw - card_w) * 0.5f;
    float card_y = dbox.y;
    // Published for the settings modal, which lays itself over this exact band.
    card_rect_y_ = card_y;
    card_rect_h_ = card_h;

    // Everything from here to the card's End() lays out at the fitted scale.
    ui::fit::Scope card_fit(fit_);

    ImGui::SetNextWindowPos(ImVec2(card_x, card_y));
    ImGui::SetNextWindowSize(ImVec2(card_w, card_h));
    // ImGui draws no background or border for this window: skin::DpPanel does,
    // in whichever branch below is running. Both halves of this screen are on
    // the design-port look as of round 193, so there is no Form* frame left
    // here at all — one panel shape, two contents.
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(26.0f), S(22.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,  S(2.0f));
    // ── Why the card pushes its own FramePadding ─────────────────────────────
    //
    // theme::Apply() runs ONCE at startup and sets FramePadding in RAW pixels
    // (10, 7). It never scales — not with the window, and not with this card's
    // fit factor. So GetFrameHeight() is `FontSize + 14`, and that 14 is a
    // CONSTANT term inside a height the fit solver assumes is strictly
    // PROPORTIONAL to the factor.
    //
    // That constant is why the card settled by WALKING rather than by landing.
    // ui::fit::Solve computes `natural = used / fit` and treats it as the height
    // at 1.0 — which is true only while `used` is proportional. With a constant
    // in the sum, `natural` MOVES as the factor moves, so every frame produces a
    // slightly different answer and the layout creeps one 2% step at a time
    // toward a fixed point instead of arriving at one. That creep is the
    // shifting and jittering Aimer sees after a setting changes.
    //
    // S(5) / S(3.5) IS the theme's (10, 7) at the reference scale, so a card at
    // factor 1.0 is pixel-identical to before. It simply carries the factor now.
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(5.0f), S(3.5f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,   ImVec2(S(10.0f), S(11.0f)));
    ImGui::Begin("##lan_card", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);
    ui::fit::Font card_font(fit_);   // popped before this window's End(), never after
    // ════════════════════════════════════════════════════════════════════════
    //  HOSTING (waiting) or CONNECTED  →  the waiting room
    // ════════════════════════════════════════════════════════════════════════
    //
    // Rebuilt from the "Multiplayer Lobby" design mockup in round 189.
    // Same rules as the Duel Settings dialog: every number is a mockup pixel
    // through theme::S(), the panel and every control are drawn from ImDrawList
    // with no art, and the screen pushes its OWN font size in S() units rather
    // than inheriting style.FontSizeBase (see round 188 — that is what made the
    // dialog shake at small window sizes, and this screen would have inherited
    // the same fault).
    //
    // EVERY interaction the old waiting room had is still here and still works
    // the same way: click an open seat to take it, click your OWN status pill to
    // ready up, SPECTATE / TAKE A SEAT, the deck picker with its validity
    // verdict, the rules read-out, and a START that only lights when the host
    // has a full table of ready players. What changed is only how it looks.
    if (in_room) {
        const bool i_host = lan::IsHost();
        const bool is_tag = (host_.duel_mode == 1);
        const int  seats  = is_tag ? 4 : 2;

        // The room's own type size and frame metrics. See the note above: this
        // must be S()-based so that everything the fit solver measures is
        // strictly proportional to the factor.
        ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(16.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(13.0f), S(12.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,  ImVec2(0, 0));

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp(card_x, card_y);
        const ImVec2 wq(card_x + card_w, card_y + card_h);

        auto Gold   = [](float a) { return theme::U32(theme::HEX_DP_GOLD,    a); };
        auto GoldHi = [](float a) { return theme::U32(theme::HEX_DP_GOLD_HI, a); };
        auto Ink    = [](float a) { return theme::U32(theme::HEX_DP_INK,     a); };
        auto Muted  = [](float a) { return theme::U32(theme::HEX_DP_MUTED,   a); };
        ImFont* fb = fonts::Body  ? fonts::Body  : ImGui::GetFont();
        ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();

        // ── The panel ────────────────────────────────────────────────────────
        // Drawn at the BASE scale: the rim is chrome, not content.
        {
            ui::fit::Scope base_frame(1.0f);
            ui::skin::DpPanel(dl, wp, wq);
        }

        constexpr float kPad = 30.0f;             // panel side padding
        const float pw = card_w - S(kPad) * 2.0f; // content width
        const float px = wp.x + S(kPad);

        // ── Header ───────────────────────────────────────────────────────────
        float y = wp.y + S(20.0f);
        {
            const float tsz = S(25.0f);
            const char* title = mp_mode_ ? "MULTIPLAYER ROOM" : "LAN ROOM";
            ui::skin::TrackedText(dl, fh, tsz, ImVec2(px, y), Ink(1.0f), title, S(5.5f));

            // SETTINGS, host only — a guest cannot change a room it does not own,
            // and a button that refuses is worse than a button that is not there.
            float right_edge = wp.x + card_w - S(kPad);
            if (i_host) {
                const float bw = S(132.0f), bh = S(34.0f);
                ImGui::SetCursorScreenPos(ImVec2(right_edge - bw, y + (tsz - bh) * 0.5f));
                if (ui::skin::DpButton("lb_set", "Settings", bw, bh, false)) {
                    host_edit_        = host_;   // the dialog edits a COPY
                    editing_settings_ = true;
                    show_host_dialog_ = true;
                }
                right_edge -= bw + S(12.0f);
            }
            // The PORT chip, host only. The IP is deliberately absent: it was
            // masked to a row of asterisks for most people and occupied the best
            // slot on the screen to say nothing (Aimer, round 177).
            if (i_host && lan::HostPort() != 0) {
                char pt[32];
                std::snprintf(pt, sizeof(pt), "PORT  %u", (unsigned)lan::HostPort());
                const float csz = S(13.0f), ch = S(30.0f);
                const float cw  = ui::skin::TrackedTextWidth(fb, csz, pt, S(1.2f)) + S(28.0f);
                const ImVec2 ca(right_edge - cw, y + (tsz - ch) * 0.5f);
                const ImVec2 cb(ca.x + cw, ca.y + ch);
                dl->AddRectFilled(ca, cb, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(3.0f));
                dl->AddRect(ca, cb, Gold(0.22f), S(3.0f), 0, S(1.0f));
                ui::skin::TrackedText(dl, fb, csz,
                                      ImVec2(ca.x + S(14.0f), ca.y + (ch - csz) * 0.5f),
                                      Muted(1.0f), pt, S(1.2f));
            }
            y += tsz + S(18.0f);
            dl->AddLine(ImVec2(wp.x + S(10.0f), y), ImVec2(wq.x - S(10.0f), y),
                        Gold(0.25f), S(1.0f));
            y += S(22.0f);
        }

        // ── Roster bookkeeping (unchanged from the old room) ─────────────────
        //
        // Re-advertise from here, because the two things that move while a room
        // waits — who is seated and what the host just changed in SETTINGS —
        // both land in this branch. PublishAdvert no-ops unless one of them
        // actually moved.
        if (i_host) PublishAdvert();

        int occupied = 0;
        for (int i = 0; i < seats; ++i) if (roster_[i].occupied) ++occupied;

        // Taking a seat, and leaving one. ONE function for both sides of the
        // link, because "sit here" means the same thing to both and only the
        // mechanism differs: a host owns the roster and moves itself, a guest
        // asks and the host arbitrates. Written once so the two can never
        // disagree about what happens to the seat you came from.
        auto take_seat = [&](int rs) {
            if (rs == my_slot_) return;
            if (i_host) {
                if (rs >= 0 && roster_[rs].occupied) return;   // never displace anyone
                if (my_slot_ >= 0 && my_slot_ < 4) {
                    roster_[my_slot_] = TagSlot{};
                    // The host's deck leaves the seat with the host, exactly as a
                    // guest's does — or the next person to sit there was dealt it.
                    slot_main_[my_slot_].clear(); slot_extra_[my_slot_].clear();
                    slot_deck_valid_[my_slot_] = false;
                }
                my_slot_ = rs;
                if (rs >= 0) { roster_[rs] = TagSlot{}; roster_[rs].occupied = true; }
                // Sitting down after watching means the room has to be told about
                // your deck again: the host cleared it when you left the seat.
                if (rs >= 0 && my_ready_) SendMyDeck();
            } else {
                char sm[24]; std::snprintf(sm, sizeof(sm), "SLOT %d", rs);
                lan::SendMsg(sm);
            }
            // Standing up is standing down: a spectator is not ready, has no deck
            // in the duel, and must not leave a stale ready flag behind them.
            if (rs == kSpectator) {
                my_ready_ = false;
                lan::SendMsg("RDY 0");
            }
        };

        // ── PLAYERS ──────────────────────────────────────────────────────────
        {
            char cnt[32];
            std::snprintf(cnt, sizeof(cnt), "%d / %d seated", occupied, seats);
            ImGui::SetCursorScreenPos(ImVec2(px, y));
            ui::skin::DpSectionHead(pw, "Players", cnt);
            y = ImGui::GetCursorScreenPos().y + S(12.0f);
        }

        // ── One seat card ────────────────────────────────────────────────────
        //
        //   [1]  Aimer  (YOU) (HOST)                       [ • NOT READY ]
        //   [2]  OPEN SEAT                                 [   SIT HERE  ]
        //
        // ONE submitted item for the card and ONE for the control inside it, and
        // the control is submitted FIRST so it wins the hover test — ImGui gives
        // overlapping hover to the item submitted last, so a card-wide button
        // submitted first would swallow every click on the pill inside it. Every
        // other mark is drawn to the draw list; a row that repositions the cursor
        // several times and puts it back is what trips ImGui's "used
        // SetCursorPos() to extend boundaries" assert.
        const float seat_h = S(56.0f);
        auto seat_card = [&](int rs, float x0, float w) {
            const TagSlot& e = roster_[rs];
            const bool mine  = (rs == my_slot_);
            // Free, and not already yours. No seat is reserved for anyone — seat 1
            // used to be the host's by definition, which locks an EMPTY chair the
            // moment the host moves or goes to watch.
            const bool can_take  = !e.occupied && !mine;
            // The status pill on YOUR OWN seat is the ready button. Nowhere else:
            // pressing somebody else's readiness is not a thing.
            const bool can_ready = e.occupied && mine && (my_ready_ || deck_valid_);

            const ImVec2 a(x0, y), b(x0 + w, y + seat_h);
            ImGui::PushID(rs);

            // The right-hand control, submitted first (see above).
            const float ctl_h = S(32.0f);
            const float ctl_y = a.y + (seat_h - ctl_h) * 0.5f;
            // The pill shows its STATE. Only its state, ever.
            //
            // It used to swap to the ACTION under the pointer — READY became
            // CANCEL, NOT READY became READY UP — and Aimer asked for that gone
            // (round 194): a control that rewrites itself when the mouse passes
            // over it makes you read the room twice to find out what is actually
            // true, and on a four-seat table the pointer is over SOMETHING most
            // of the time. The label changes when you CLICK it, which is the
            // moment the thing it describes actually changed.
            //
            // Still sized for the wider of the two STATES rather than for the
            // one showing, so readying up cannot resize the pill under the
            // pointer. Same rule that fixed CANCEL running into the status dot
            // in round 190, applied to the two captions that are left.
            const char* pill_state = e.ready ? "READY" : "NOT READY";
            const float psz = S(13.0f);
            float ctl_w;
            if (e.occupied) {
                const float ws = ui::skin::TrackedTextWidth(fb, psz, "READY",     S(2.1f));
                const float wn = ui::skin::TrackedTextWidth(fb, psz, "NOT READY", S(2.1f));
                ctl_w = (ws > wn ? ws : wn) + S(46.0f);
            } else {
                ctl_w = ui::skin::TrackedTextWidth(fb, psz, "SIT HERE", S(2.1f)) + S(32.0f);
            }
            const ImVec2 cp(b.x - S(14.0f) - ctl_w, ctl_y);
            bool ctl_hot = false, ctl_hit = false;
            if (can_ready || can_take) {
                ImGui::SetCursorScreenPos(cp);
                ImGui::InvisibleButton("##ctl", ImVec2(ctl_w, ctl_h));
                ctl_hot = ImGui::IsItemHovered();
                ctl_hit = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                if (ctl_hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }

            // The host's X beside anyone else's seat: out of the room with them. Submitted before
            // the card, like the pill it stands next to.
            int kick_slot = -1;
            if (lan::IsHost() && e.occupied && !mine)
                for (int g = 0; g < 4; ++g)
                    if (guest_to_roster_[g] == rs && lan::GuestConnected(g)) kick_slot = g;
            const float kick_w = kick_slot >= 0 ? S(24.0f) + S(8.0f) : 0.0f;
            bool kick_hot = false;
            if (kick_slot >= 0 && KickButton("##kick", ImVec2(cp.x - kick_w, a.y + (seat_h - S(24.0f)) * 0.5f), S(24.0f), nullptr, &kick_hot) &&
                !app.TransitionActive())
                lan::KickGuest(kick_slot);

            // The medallion, between the seat number and the name. On YOUR seat
            // it is your avatar and it is a control: a click steps to the next
            // emblem. Submitted before the card for the same reason the pill is.
            // Nobody else's is clickable — and nobody else sees yours: the lobby
            // protocol carries a name and nothing more, so this is a local
            // preference and other seats get the neutral medallion.
            const float  av_r = S(15.0f);
            const ImVec2 av_c(a.x + S(14.0f) + S(26.0f) + S(10.0f) + av_r,
                              a.y + seat_h * 0.5f);
            float av_t = 0.0f;
            if (e.occupied && mine) {
                // The "change" badge first, so it wins the hover test over the
                // medallion it sits on: emblem step, Image..., Remove image.
                profile::AvatarBadge("seat_av", av_c, av_r);
                ImGui::SetCursorScreenPos(ImVec2(av_c.x - av_r, av_c.y - av_r));
                ImGui::InvisibleButton("##av", ImVec2(av_r * 2.0f, av_r * 2.0f));
                const bool av_hot = ImGui::IsItemHovered();
                av_t = ui::skin::Anim(ImGui::GetItemID(), av_hot);
                if (av_hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) profile::CycleAvatar();
            }

            // The card.
            ImGui::SetCursorScreenPos(a);
            ImGui::InvisibleButton("##card", ImVec2(w, seat_h));
            const bool card_hot = ImGui::IsItemHovered() && !ctl_hot && !kick_hot;
            const bool card_hit = can_take && !ctl_hit &&
                                  ImGui::IsItemClicked(ImGuiMouseButton_Left);
            if (card_hot && can_take) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const float ct = ui::skin::Anim(ImGui::GetItemID(), card_hot && can_take);
            // Readiness, eased. 0 = not ready, 1 = ready; everything about the
            // seat that says which — the plate's tint, the accent bar, the pill's
            // hue and its tick badge — is drawn from this one value, so a change
            // sweeps across the seat instead of four things snapping at once.
            // Keyed per seat (inside PushID), and Anim starts AT its target the
            // first time it sees an id, so a room you walk into does not play
            // everybody's ready-up at you.
            const float rdy_t = ui::skin::Anim(ImGui::GetID("##rdy"),
                                               e.occupied && e.ready, 7.0f);
            ImGui::PopID();

            if (e.occupied) {
                ui::skin::GradientRect(dl, a, b, theme::U32(theme::HEX_DP_RED_T, 0.35f),
                                       theme::U32(theme::HEX_DP_PANEL_B, 0.55f), S(3.0f));
                // The ready tint: a green wash over the plate and a bar down its
                // leading edge. The rim stays gold — that is what marks the seat
                // as yours, and readiness must not repaint identity.
                if (rdy_t > 0.0f) {
                    dl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_OK, 0.11f * rdy_t), S(3.0f));
                    const float bar_h = (seat_h - S(16.0f)) * rdy_t;
                    const float bar_y = a.y + (seat_h - bar_h) * 0.5f;
                    dl->AddRectFilled(ImVec2(a.x + S(3.0f), bar_y),
                                      ImVec2(a.x + S(6.0f), bar_y + bar_h),
                                      theme::U32(theme::HEX_DP_OK, 0.95f * rdy_t), S(1.5f));
                }
                dl->AddLine(ImVec2(a.x + S(2.0f), a.y + S(1.0f)),
                            ImVec2(b.x - S(2.0f), a.y + S(1.0f)),
                            IM_COL32(255, 255, 255, 18), S(1.0f));
                dl->AddRect(a, b, mine ? Gold(1.0f) : Gold(0.55f), S(3.0f), 0, S(1.0f));
            } else {
                if (ct > 0.0f) dl->AddRectFilled(a, b, Gold(0.06f * ct), S(3.0f));
                ui::skin::DashedRect(dl, a, b,
                                     ui::skin::LerpCol(Muted(0.60f), GoldHi(1.0f), ct),
                                     S(3.0f), S(6.0f), S(5.0f), S(1.0f));
            }

            // Seat number chip.
            const float ns = S(26.0f);
            const ImVec2 na(a.x + S(14.0f), a.y + (seat_h - ns) * 0.5f);
            const ImVec2 nb(na.x + ns, na.y + ns);
            dl->AddRectFilled(na, nb, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(2.0f));
            dl->AddRect(na, nb, Gold(e.occupied ? 0.35f : 0.20f), S(2.0f), 0, S(1.0f));
            { char n[8]; std::snprintf(n, sizeof(n), "%d", rs + 1);
              const float nsz = S(13.0f);
              const float nw  = fb->CalcTextSizeA(nsz, FLT_MAX, 0.0f, n).x;
              dl->AddText(fb, nsz, ImVec2(na.x + (ns - nw) * 0.5f, na.y + (ns - nsz) * 0.5f),
                          e.occupied ? GoldHi(1.0f) : Muted(1.0f), n); }

            // Name, then the tags that qualify it.
            float tx = nb.x + S(12.0f);
            if (e.occupied) {
                const char* nm = e.name[0] ? e.name : "Guest";
                // Whose medallion: yours is your avatar, with a ring that
                // answers the pointer because it is clickable; anyone else's is
                // the neutral one picked from their name.
                if (mine) {
                    profile::DrawAvatar(dl, av_c, av_r, profile::Avatar());
                    if (av_t > 0.0f)
                        dl->AddCircle(av_c, av_r + S(2.5f), GoldHi(0.85f * av_t), 32, S(1.2f));
                    profile::DrawAvatarBadge(dl, av_c, av_r);
                } else {
                    // The avatar they shared, once it has arrived; the neutral
                    // medallion until then, and always for a build that does
                    // not share one. A host knows who is in each seat; a guest
                    // is told by the host's XSEAT line.
                    int pid = -1;
                    if (lan::IsHost()) {
                        for (int g = 0; g < 4; ++g)
                            if (guest_to_roster_[g] == rs && lan::GuestConnected(g)) pid = g + 1;
                    } else if (rs >= 0 && rs < 4) {
                        pid = mplobby::g_x.seat_pid[rs];
                    }
                    profile::DrawPeerAvatar(dl, av_c, av_r, pid, nm);
                }
                tx = av_c.x + av_r + S(10.0f);

                const float nsz = S(18.0f);
                // Your own seat carries your record under your name, so the name
                // rides a little higher to keep the pair centred. Other seats
                // have no record to show — this client was never told one — and
                // stay exactly where they were.
                const float rsz    = S(11.5f);
                (void)rsz;
                const float name_y = a.y + (seat_h - nsz) * 0.5f;
                float avail_name = cp.x - kick_w - tx - S(12.0f)
                                 - (mine   ? ui::skin::DpPillWidth("You")  + S(6.0f) : 0.0f)
                                 - (e.host ? ui::skin::DpPillWidth("Host") + S(6.0f) : 0.0f);
                // Floored: on an absurdly narrow panel the pills can claim more
                // than the row has, and a negative budget is not a budget.
                if (avail_name < S(24.0f)) avail_name = S(24.0f);
                const float used = ui::skin::FitTextOneLine(dl, fb, nsz,
                                       ImVec2(tx, name_y),
                                       GoldHi(1.0f), nm, avail_name);
                tx += used + S(10.0f);
                // Centred on the NAME, which is the line the pills qualify.
                const float py = name_y + (nsz - ui::skin::DpPillHeight()) * 0.5f;
                if (mine) {
                    ui::skin::DpPill(dl, ImVec2(tx, py), "You", 0, GoldHi(0.55f), GoldHi(1.0f));
                    tx += ui::skin::DpPillWidth("You") + S(6.0f);
                }
                if (e.host) {
                    ui::skin::DpPill(dl, ImVec2(tx, py), "Host", Gold(1.0f), 0,
                                     theme::U32(theme::HEX_DP_MENU, 1.0f));
                }
            } else {
                const float nsz = S(16.0f);
                ui::skin::TrackedText(dl, fb, nsz, ImVec2(tx, a.y + (seat_h - nsz) * 0.5f),
                                      Muted(1.0f), "OPEN SEAT", S(1.3f));
            }

            if (kick_slot >= 0) KickCross(dl, ImVec2(cp.x - kick_w, a.y + (seat_h - S(24.0f)) * 0.5f), S(24.0f), kick_hot);

            // The control.
            const ImVec2 cq(cp.x + ctl_w, cp.y + ctl_h);
            if (e.occupied) {
                // Status pill. On your own seat it is also the ready toggle, and
                // it is captioned with what is TRUE — not with what pressing it
                // would do. See the sizing note above.
                //
                // ONE hue, and it is the state's: green for ready, red for not.
                // The pill no longer borrows the colour of the action either —
                // that was the other half of the hover preview, and a green
                // control turning red under the pointer is the same claim as the
                // word changing, made in paint.
                //
                // Hover only LIFTS what is already there: a little more fill and
                // a brighter rim, in the pill's own colour. That says "this is
                // pressable" without saying what pressing it will produce.
                //
                // The hue is EASED between the two (rdy_t), which is not the
                // hover preview coming back: it moves only when the state itself
                // changed, and it lands on the state's own colour.
                const bool hot = can_ready && ctl_hot;
                const char* txt = pill_state;
                const ImU32 hue_c = ui::skin::LerpCol(theme::U32(theme::HEX_DP_DANGER, 1.0f),
                                                      theme::U32(theme::HEX_DP_OK, 1.0f), rdy_t);
                auto Hue = [hue_c](float al) -> ImU32 {
                    return (hue_c & ~IM_COL32_A_MASK) |
                           ((ImU32)(al * 255.0f + 0.5f) << IM_COL32_A_SHIFT);
                };
                dl->AddRectFilled(cp, cq, Hue((hot ? 0.20f : 0.13f) + 0.07f * rdy_t),
                                  ctl_h * 0.5f);
                dl->AddRect(cp, cq, Hue(!can_ready ? 0.45f + 0.30f * rdy_t
                                                   : (hot ? 0.95f : 0.75f)),
                            ctl_h * 0.5f, 0, S(1.0f));
                // The status dot GROWS into a tick badge as the seat readies: a
                // small red dot for "not ready", a larger green disc with a tick
                // cut into it for "ready". Two shapes, not one shape in two
                // colours, so the state survives being seen in grey.
                const ImVec2 dot(cp.x + S(18.0f), (cp.y + cq.y) * 0.5f);
                const float  dr = S(4.5f) + S(3.5f) * rdy_t;
                // A ring thrown off mid-change: zero at both ends, so it is only
                // ever visible while the state is actually moving.
                const float bump = 4.0f * rdy_t * (1.0f - rdy_t);
                if (bump > 0.01f)
                    dl->AddCircle(dot, dr + S(2.0f) + S(5.0f) * bump, Hue(0.55f * bump),
                                  20, S(1.2f));
                dl->AddCircleFilled(dot, dr, Hue(1.0f), 18);
                ui::skin::GlowRect(dl, ImVec2(dot.x - dr, dot.y - dr),
                                   ImVec2(dot.x + dr, dot.y + dr),
                                   Hue(0.55f), S(4.0f), dr);
                if (rdy_t > 0.05f) {
                    const ImU32 tick = theme::U32(theme::HEX_DP_FIELD, rdy_t);
                    const ImVec2 t0(dot.x - dr * 0.50f, dot.y + dr * 0.02f);
                    const ImVec2 t1(dot.x - dr * 0.12f, dot.y + dr * 0.40f);
                    const ImVec2 t2(dot.x + dr * 0.52f, dot.y - dr * 0.34f);
                    dl->AddLine(t0, t1, tick, S(1.8f));
                    dl->AddLine(t1, t2, tick, S(1.8f));
                }
                // Right-aligned, but never past the dot: the box is sized for the
                // wider caption, and this is the floor that makes that guarantee
                // hold even if a caption is ever changed without resizing it.
                const float tw = ui::skin::TrackedTextWidth(fb, psz, txt, S(2.1f));
                float tx_pill = cq.x - S(14.0f) - tw;
                // S(6), so that at the badge's full radius this floor lands
                // exactly where "NOT READY" already sits and the caption does not
                // twitch while the badge shrinks back under it.
                const float tx_min = dot.x + dr + S(6.0f);
                if (tx_pill < tx_min) tx_pill = tx_min;
                ui::skin::TrackedText(dl, fb, psz,
                                      ImVec2(tx_pill, cp.y + (ctl_h - psz) * 0.5f),
                                      Hue(1.0f), txt, S(2.1f));
            } else if (can_take) {
                if (ctl_hot) dl->AddRectFilled(cp, cq, GoldHi(0.10f), S(3.0f));
                dl->AddRect(cp, cq, ctl_hot ? GoldHi(1.0f) : Muted(0.70f), S(3.0f), 0, S(1.0f));
                const float tw = ui::skin::TrackedTextWidth(fb, psz, "SIT HERE", S(2.1f));
                ui::skin::TrackedText(dl, fb, psz,
                                      ImVec2((cp.x + cq.x) * 0.5f - tw * 0.5f,
                                             cp.y + (ctl_h - psz) * 0.5f),
                                      ctl_hot ? GoldHi(1.0f) : Muted(1.0f), "SIT HERE", S(2.1f));
            }

            if (ctl_hit && can_ready) {
                my_ready_ = !my_ready_;
                lan::SendMsg(my_ready_ ? "RDY 1" : "RDY 0");
                // The deck goes with the ready: the host builds the real duel out
                // of what it received.
                if (my_ready_) SendMyDeck();
            } else if ((ctl_hit || card_hit) && can_take) {
                take_seat(rs);
            }
        };

        // Two columns. In Double they are TEAMS and say so; in Single they are
        // just two seats side by side, which keeps the room the same shape in
        // both modes instead of a tall list in one and a wide one in the other.
        {
            const float colgap = S(26.0f);
            const float colw   = (pw - colgap) * 0.5f;
            const float cap_h  = is_tag ? S(24.0f) : 0.0f;
            if (is_tag) {
                auto team_cap = [&](float x0, const char* t, int lo, int hi) {
                    int n = 0;
                    for (int i = lo; i <= hi; ++i) if (roster_[i].occupied) ++n;
                    char rc[16]; std::snprintf(rc, sizeof(rc), "%d / 2", n);
                    const float csz = S(12.0f);
                    ui::skin::TrackedText(dl, fb, csz, ImVec2(x0, y), Gold(0.85f), t, S(2.2f));
                    const float rw = ui::skin::TrackedTextWidth(fb, csz, rc, S(1.2f));
                    ui::skin::TrackedText(dl, fb, csz, ImVec2(x0 + colw - rw, y),
                                          Muted(1.0f), rc, S(1.2f));
                };
                team_cap(px,                  "TEAM A", 0, 1);
                team_cap(px + colw + colgap,  "TEAM B", 2, 3);
                y += cap_h;
            }
            const float rows  = is_tag ? 2.0f : 1.0f;
            const float pitch = seat_h + S(10.0f);
            const float y0    = y;
            for (int i = 0; i < seats; ++i) {
                const int col = is_tag ? (i / 2) : i;
                const int row = is_tag ? (i % 2) : 0;
                y = y0 + row * pitch;
                seat_card(i, px + col * (colw + colgap), colw);
            }
            y = y0 + rows * pitch;
            // A hairline between the columns, so two columns of rows read as a
            // division rather than as one four-column table.
            dl->AddLine(ImVec2(px + colw + colgap * 0.5f, y0 - cap_h + S(2.0f)),
                        ImVec2(px + colw + colgap * 0.5f, y - S(10.0f)),
                        Gold(0.16f), S(1.0f));
        }

        // ── SPECTATORS ───────────────────────────────────────────────────────
        //
        // In the PLAYERS block, under a rule, because who is in the room is ONE
        // question — a separate panel would say they are a different kind of
        // thing to think about, and they are not: they are the same people, not
        // playing.
        {
            y += S(6.0f);
            dl->AddLine(ImVec2(px, y), ImVec2(px + pw, y), Gold(0.15f), S(1.0f));
            y += S(14.0f);

            const bool spectating = (my_slot_ == kSpectator);
            const float csz = S(12.0f);
            ui::skin::TrackedText(dl, fb, csz, ImVec2(px, y + S(8.0f)),
                                  Gold(0.85f), "SPECTATORS", S(2.2f));
            const float cap_w = ui::skin::TrackedTextWidth(fb, csz, "SPECTATORS", S(2.2f))
                              + S(18.0f);

            const float bw = S(150.0f), bh = S(34.0f);
            const float nsz2   = S(15.0f);
            const float avail  = pw - cap_w - bw - S(20.0f);
            float       sx     = px + cap_w;
            const float sy     = y + S(6.0f);

            if (spec_count_ <= 0) {
                ui::skin::FitTextOneLine(dl, fb, nsz2, ImVec2(sx, sy),
                                         Muted(1.0f), "Nobody is watching", avail);
            } else {
                // Drawn NAME BY NAME rather than as one joined string, because a
                // spectating host wears the same "Host" pill their seat would
                // have (round 219). A pill cannot be part of a printf.
                //
                // The width budget is spent left to right and the row simply
                // stops when it runs out — a spectator list is a courtesy line,
                // not something to wrap the panel around.
                const float py2 = sy + (nsz2 - ui::skin::DpPillHeight()) * 0.5f;
                for (int i = 0; i < spec_count_; ++i) {
                    float left = (px + cap_w + avail) - sx;
                    if (left <= S(30.0f)) {
                        ui::skin::TrackedText(dl, fb, nsz2, ImVec2(sx, sy),
                                              Muted(1.0f), "...", S(0.6f));
                        break;
                    }
                    if (i > 0) {
                        ui::skin::TrackedText(dl, fb, nsz2, ImVec2(sx, sy),
                                              Muted(0.8f), ",", S(0.6f));
                        sx += ui::skin::TrackedTextWidth(fb, nsz2, ",", S(0.6f)) + S(8.0f);
                        left = (px + cap_w + avail) - sx;
                    }
                    const bool  can_kick = lan::IsHost() && !spec_host_[i] && spec_slot_[i] >= 0;
                    const float pill_w = spec_host_[i]
                                       ? ui::skin::DpPillWidth("Host") + S(8.0f) : can_kick ? S(24.0f) : 0.0f;
                    const float used = ui::skin::FitTextOneLine(
                        dl, fb, nsz2, ImVec2(sx, sy), Ink(0.95f), spec_names_[i],
                        left - pill_w);
                    sx += used + S(8.0f);
                    if (spec_host_[i]) {
                        ui::skin::DpPill(dl, ImVec2(sx, py2), "Host", Gold(1.0f), 0,
                                         theme::U32(theme::HEX_DP_MENU, 1.0f));
                        sx += ui::skin::DpPillWidth("Host") + S(6.0f);
                    }
                    if (can_kick) {
                        ImGui::PushID(i);
                        if (KickButton("##kickspec", ImVec2(sx - S(5.0f), sy + (nsz2 - S(20.0f)) * 0.5f), S(20.0f), dl) &&
                            !app.TransitionActive())
                            lan::KickGuest(spec_slot_[i]);
                        ImGui::PopID();
                        sx += S(20.0f);
                    }
                }
            }

            // SPECTATE / TAKE A SEAT. Leaving a seat needs no confirmation: the
            // seat is still there and the row above will take you back.
            int free_seat = -1;
            for (int i = 0; i < seats; ++i)
                if (!roster_[i].occupied) { free_seat = i; break; }
            ImGui::SetCursorScreenPos(ImVec2(px + pw - bw, y));
            if (spectating) {
                if (free_seat < 0) ImGui::BeginDisabled();
                if (ui::skin::DpButton("lb_sit", "Take a Seat", bw, bh, false) &&
                    free_seat >= 0)
                    take_seat(free_seat);
                if (free_seat < 0) ImGui::EndDisabled();
            } else {
                if (ui::skin::DpButton("lb_spec", "Spectate", bw, bh, false))
                    take_seat(kSpectator);
            }
            y += bh + S(16.0f);
        }

        // ── YOUR DECK ────────────────────────────────────────────────────────
        //
        // Name and verdict on the left, the picker on the right. The verdict
        // answers the question the old card-count was only evidence for: can I
        // duel with this, in THIS room?
        {
            ImGui::SetCursorScreenPos(ImVec2(px, y));
            ui::skin::DpRule(pw);
            y += S(18.0f);

            const bool have = (deck_sel_ >= 0 && deck_sel_ < (int)deck_list_.size());
            RefreshDeckCheck();     // a no-op unless the deck or the rules changed

            const float rowh = S(58.0f);
            const ImVec2 da(px, y), db(px + pw, y + rowh);
            dl->AddRectFilled(da, db, theme::U32(theme::HEX_BLACK, 0.22f), S(3.0f));
            dl->AddRect(da, db, Gold(0.18f), S(3.0f), 0, S(1.0f));

            const float lsz = S(12.0f);
            ui::skin::TrackedText(dl, fb, lsz, ImVec2(da.x + S(16.0f), da.y + S(10.0f)),
                                  Gold(0.85f), "YOUR DECK", S(2.2f));

            const float nsz = S(19.0f);
            const float nx  = da.x + S(16.0f);
            const float ny  = da.y + S(27.0f);
            const float name_w = ui::skin::FitTextOneLine(dl, fb, nsz, ImVec2(nx, ny),
                                     have ? Ink(1.0f) : Muted(1.0f),
                                     have ? deck_list_[deck_sel_].c_str() : "No deck selected",
                                     pw * 0.45f);

            // The verdict: a drawn tick or cross, then the reason when it is a
            // cross. Drawn rather than typed because no font in the set has a
            // check that stays crisp, and "[X]" reads as a button.
            {
                const float vx = nx + name_w + S(18.0f);
                const float bx = S(17.0f);
                const bool  ok = have && deck_valid_;
                const uint32_t hue = ok ? theme::HEX_DP_OK : theme::HEX_DP_DANGER;
                const ImVec2 ba(vx, ny + (nsz - bx) * 0.5f), bb2(vx + bx, ny + (nsz + bx) * 0.5f);
                if (ok) {
                    dl->AddLine(ImVec2(ba.x + bx * 0.10f, ba.y + bx * 0.52f),
                                ImVec2(ba.x + bx * 0.38f, ba.y + bx * 0.82f),
                                theme::U32(hue, 1.0f), S(2.2f));
                    dl->AddLine(ImVec2(ba.x + bx * 0.38f, ba.y + bx * 0.82f),
                                ImVec2(ba.x + bx * 0.92f, ba.y + bx * 0.16f),
                                theme::U32(hue, 1.0f), S(2.2f));
                } else {
                    dl->AddLine(ImVec2(ba.x + bx * 0.18f, ba.y + bx * 0.18f),
                                ImVec2(bb2.x - bx * 0.18f, bb2.y - bx * 0.18f),
                                theme::U32(hue, 1.0f), S(2.2f));
                    dl->AddLine(ImVec2(bb2.x - bx * 0.18f, ba.y + bx * 0.18f),
                                ImVec2(ba.x + bx * 0.18f, bb2.y - bx * 0.18f),
                                theme::U32(hue, 1.0f), S(2.2f));
                }
                const char* vt = !have ? "Pick a deck to play"
                               : ok    ? "Valid for this room"
                                       : (deck_reason_.empty() ? "Cannot be used here"
                                                               : deck_reason_.c_str());
                ui::skin::FitTextOneLine(dl, fb, S(14.0f),
                                         ImVec2(vx + bx + S(8.0f), ny + (nsz - S(14.0f)) * 0.5f),
                                         theme::U32(have ? hue : theme::HEX_DP_MUTED, 1.0f),
                                         vt, pw * 0.40f);
            }

            // The picker.
            {
                const float bw = S(190.0f), bh = S(36.0f);
                ImGui::SetCursorScreenPos(ImVec2(db.x - S(14.0f) - bw,
                                                 da.y + (rowh - bh) * 0.5f));
                ImGui::PushStyleColor(ImGuiCol_FrameBg,        ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_FrameBgActive,  ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_Text,           ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_Border,         theme::Col(theme::HEX_DP_GOLD, 0.55f));
                ImGui::PushStyleColor(ImGuiCol_PopupBg,        theme::Col(theme::HEX_DP_MENU, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Header,         theme::Col(theme::HEX_DP_GOLD, 0.16f));
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered,  theme::Col(theme::HEX_DP_GOLD, 0.12f));
                ImGui::PushStyleColor(ImGuiCol_HeaderActive,   theme::Col(theme::HEX_DP_GOLD, 0.22f));
                ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,          ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,        ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive,  ImVec4(0, 0, 0, 0));
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,   0.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                                    ImVec2(S(14.0f), (bh - ImGui::GetFontSize()) * 0.5f));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,     ImVec2(0, S(4.0f)));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,  S(1.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,     S(12.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,     S(3.0f));

                const ImVec2 ka = ImGui::GetCursorScreenPos();
                const ImVec2 kb(ka.x + bw, ka.y + bh);
                ImGui::SetNextItemWidth(bw);
                const bool open = ImGui::BeginCombo("##lb_deck", "", ImGuiComboFlags_NoArrowButton);
                const bool khot = ImGui::IsItemHovered();
                const float kt  = ui::skin::Anim(ImGui::GetItemID(), khot || open);
                if (khot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (open) {
                    ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_INK, 1.0f));
                    for (int i = 0; i < (int)deck_list_.size(); ++i) {
                        ImGui::PushID(i);
                        const ImVec2 ip = ImGui::GetCursorScreenPos();
                        if (ImGui::Selectable("##d", i == deck_sel_, 0, ImVec2(0, S(32.0f)))) {
                            deck_sel_ = i;
                            deck_store::SetLastDeck(deck_list_[i]);
                            // Already ready? The room is holding the deck we sent
                            // when we readied, and it is now the wrong one.
                            if (my_ready_) SendMyDeck();
                        }
                        const bool ih = ImGui::IsItemHovered();
                        ImDrawList* pd = ImGui::GetWindowDrawList();
                        ui::skin::FitTextOneLine(pd, fb, S(15.0f),
                            ImVec2(ip.x + S(14.0f), ip.y + (S(32.0f) - S(15.0f)) * 0.5f),
                            ih ? GoldHi(1.0f) : Ink(1.0f), deck_list_[i].c_str(),
                            ImGui::GetItemRectSize().x - S(28.0f));
                        ImGui::PopID();
                    }
                    ImGui::PopStyleColor();
                    ImGui::EndCombo();
                }
                ImGui::PopStyleVar(6);
                ImGui::PopStyleColor(13);

                if (kt > 0.0f) dl->AddRectFilled(ka, kb, GoldHi(0.08f * kt), S(3.0f));
                dl->AddRect(ka, kb, ui::skin::LerpCol(Gold(0.45f), GoldHi(1.0f), kt),
                            S(3.0f), 0, S(1.0f));
                const float ksz = S(13.0f);
                ui::skin::TrackedText(dl, fb, ksz,
                                      ImVec2(ka.x + S(16.0f), ka.y + (bh - ksz) * 0.5f),
                                      Ink(1.0f), "CHANGE DECK", S(2.1f));
                ui::skin::ChevronDown(dl, ImVec2(kb.x - S(16.0f), (ka.y + kb.y) * 0.5f),
                                      S(9.0f), ui::skin::LerpCol(Gold(1.0f), GoldHi(1.0f), kt));
            }
            y += rowh + S(20.0f);
        }

        // ── DUEL RULES ───────────────────────────────────────────────────────
        //
        // Two columns of label + value. The values line up, so the eye reads DOWN
        // the value column and can compare this room to the last one at a glance,
        // which is the entire job of a rules summary.
        float rules_bottom = y;
        {
            ImGui::SetCursorScreenPos(ImVec2(px, y));
            ui::skin::DpSectionHead(pw, "Duel Rules", i_host ? nullptr : "Set by the host");
            y = ImGui::GetCursorScreenPos().y + S(10.0f);

            const char* kForb[] = { "2026.05 TCG", "2026.05 OCG", "No Banlist" };
            const char* fb_name = (host_.forbidden_idx >= 0 && host_.forbidden_idx < 3)
                                ? kForb[host_.forbidden_idx] : "?";
            char v_mode[32], v_len[32], v_time[32], v_lp[32], v_hand[32], v_draw[32], v_chk[64];
            std::snprintf(v_mode, sizeof(v_mode), "%s", is_tag ? "Double (Tag)" : "Single");
            std::snprintf(v_len,  sizeof(v_len),  "%s", host_.best_of ? "Best of 3" : "Single Match");
            std::snprintf(v_time, sizeof(v_time), "%d s", host_.time_limit);
            { char n[16]; std::snprintf(n, sizeof(n), "%d", host_.starting_lp);
              const int ln = (int)std::strlen(n); int o = 0;
              for (int i = 0; i < ln && o + 2 < (int)sizeof(v_lp); ++i) {
                  if (i > 0 && (ln - i) % 3 == 0) v_lp[o++] = ',';
                  v_lp[o++] = n[i]; }
              v_lp[o] = 0; }
            std::snprintf(v_hand, sizeof(v_hand), "%d cards",    host_.starting_hand);
            std::snprintf(v_draw, sizeof(v_draw), "%d per turn", host_.cards_per_draw);
            { int n = 0; v_chk[0] = 0;
              if (host_.dont_shuffle)        n += std::snprintf(v_chk + n, sizeof(v_chk) - (size_t)n, "%sNo shuffle", n ? ", " : "");
              if (host_.dont_check_contents) n += std::snprintf(v_chk + n, sizeof(v_chk) - (size_t)n, "%sAny card", n ? ", " : "");
              if (host_.dont_check_size)     n += std::snprintf(v_chk + n, sizeof(v_chk) - (size_t)n, "%sAny size", n ? ", " : "");
              if (!n) std::snprintf(v_chk, sizeof(v_chk), "Standard"); }

            struct Rule { const char* k; const char* v; bool warn; };
            const Rule rules[8] = {
                { "Forbidden List", fb_name, false }, { "Starting LP",   v_lp,   false },
                { "Duel Mode",      v_mode,  false }, { "Starting Hand", v_hand, false },
                { "Match Length",   v_len,   false }, { "Cards Drawn",   v_draw, false },
                { "Time Limit",     v_time,  false }, { "Deck Checks",   v_chk,
                    (host_.dont_shuffle || host_.dont_check_contents || host_.dont_check_size) },
            };
            const float colgap = S(26.0f);
            const float colw   = (pw - colgap) * 0.5f;
            const float rowh   = S(30.0f);
            const float ksz = S(13.0f), vsz = S(15.0f);
            for (int i = 0; i < 8; ++i) {
                const float rx = px + (i % 2) * (colw + colgap);
                const float ry = y + (i / 2) * rowh;
                char up[40]; ui::skin::UpperCaption(rules[i].k, up, sizeof(up));
                ui::skin::TrackedText(dl, fb, ksz, ImVec2(rx, ry + (rowh - ksz) * 0.5f),
                                      Muted(1.0f), up, S(1.8f));
                const float vw = ui::skin::TrackedTextWidth(fb, vsz, rules[i].v, S(0.6f));
                ui::skin::FitTextOneLine(dl, fb, vsz,
                                         ImVec2(rx + colw - vw, ry + (rowh - vsz) * 0.5f),
                                         rules[i].warn ? theme::U32(theme::HEX_AMBER, 1.0f)
                                                       : Ink(0.96f),
                                         rules[i].v, colw * 0.62f);
                if (i < 6)
                    dl->AddLine(ImVec2(rx, ry + rowh), ImVec2(rx + colw, ry + rowh),
                                Gold(0.10f), S(1.0f));
            }
            y += 4.0f * rowh;
            rules_bottom = y;
        }

        // ── Footer, pinned to the bottom rim ─────────────────────────────────
        //
        //   Host : [ status line ]              [ STOP HOSTING ]  [ START DUEL ]
        //   Guest: [ status line ]              [ LEAVE ]
        //
        // Pinned rather than flowed, for the same reason the dialog's is: the
        // panel is a fixed height and the fit solver quantises, so there is
        // always a little slack. Slack under the rules with the buttons floating
        // in the middle of it looks like a mistake; the same slack under a rule
        // at the bottom edge looks like a footer.
        const float foot_bh = ui::skin::DpFootH();
        const float foot_h  = S(22.0f) + foot_bh + S(24.0f) + S(1.0f);
        const float fy      = wq.y - foot_h;
        dl->AddLine(ImVec2(wp.x + S(10.0f), fy), ImVec2(wq.x - S(10.0f), fy),
                    Gold(0.25f), S(1.0f));

        // START availability: every seat filled, everyone in one ready, and it
        // is your room. ONE rule for both modes, because both modes seat people
        // the same way.
        int seated = 0, seated_ready = 0;
        for (int i = 0; i < seats; ++i)
            if (roster_[i].occupied) { ++seated; if (roster_[i].ready) ++seated_ready; }
        // my_slot_ >= 0 is part of the gate, not a detail. A host who has stood
        // up into the audience is not a player, and nothing below this line is
        // built for one: LaunchDuel's 1v1 branch fails outright on an out-of-seat
        // host, its tag branch indexes slot_main_[my_slot_] with it, SetTagSeat is
        // handed my_slot_ % 2, and the host is then sent to Screen::Duel as a
        // duelist with no field. In a Double room the four seats can be filled by
        // guests alone, so this was reachable: every seat occupied and ready, the
        // host watching, START lit. Round 223. (A spectating host wanting to run
        // the room without playing is a real feature — a dedicated host — but it
        // is a feature, not this line's accident; the why-line below already tells
        // them to take a seat.)
        // A guest's deck can hold a card the HOST has switched off (a whole
        // repository, or one .cdb in it). The host runs the rules core, so it is
        // the host's card list that has to build every card: say so and hold
        // START, rather than starting a duel with a card nobody can play.
        std::string host_block;
        if (i_host) {
            for (int i = 0; i < seats && i < 4 && host_block.empty(); ++i) {
                if (!slot_deck_valid_[i] || i == my_slot_) continue;   // own deck: deck_valid_
                for (const std::vector<uint32_t>* pile : { &slot_main_[i], &slot_extra_[i] }) {
                    for (uint32_t id : *pile) {
                        std::string nm, where;
                        if (!card_db::Find(id) && card_db::SwitchedOffCard(id, &nm, &where)) {
                            host_block = "A deck uses " + nm + " from " + where +
                                         ", which is turned off on your PC.";
                            break;
                        }
                    }
                    if (!host_block.empty()) break;
                }
            }
        }
        const bool can_start = i_host && my_slot_ >= 0 &&
                               seated == seats && seated_ready == seats &&
                               host_block.empty();

        {
            const float by = fy + S(22.0f);
            float rx = wq.x - S(kPad);
            if (i_host) {
                const float sw_b = S(200.0f);
                ImGui::SetCursorScreenPos(ImVec2(rx - sw_b, by));
                if (!can_start) ImGui::BeginDisabled();
                if (ui::skin::DpButton("lb_start", "Start Duel", sw_b, foot_bh, true) &&
                    can_start) {
                    // A bot does not throw rock-paper-scissors: a coin decides
                    // who goes first, and the duel starts straight away.
                    if (g_bot_slot >= 0 && net::bot::Ready())
                        LaunchDuel(app, (SDL_GetTicks() & 1) ? g_bot_slot : my_slot_);
                    else
                        RpsBegin();   // the roll first; LaunchDuel is its last step
                }
                if (!can_start) ImGui::EndDisabled();
                rx -= sw_b + S(12.0f);
            }
            // The way OUT is a ghost, never the brightest plate on the screen.
            // Three crimson buttons of equal weight give a player no idea which
            // one the room wants them to press — a destructive action least of
            // all.
            // ADD BOT: a WindBot opponent for a Single room, in the seat the host
            // is not using. Picks one of the host's decks for it to play.
            if (i_host && !is_tag && my_slot_ >= 0 && my_slot_ <= 1) {
                const int other = 1 - my_slot_;
                const bool bot_here = (g_bot_slot >= 0);
                const bool seat_free = !roster_[other].occupied;
                const float bw2 = S(170.0f);
                ImGui::SetCursorScreenPos(ImVec2(rx - bw2, by));
                if (bot_here) {
                    if (ui::skin::DpButton("lb_bot", "Remove Bot", bw2, foot_bh, false)) {
                        net::bot::Stop();
                        roster_[g_bot_slot] = TagSlot{};
                        slot_main_[g_bot_slot].clear(); slot_extra_[g_bot_slot].clear();
                        slot_deck_valid_[g_bot_slot] = false;
                        g_bot_slot = -1;
                        g_bot_dirty = true;
                    }
                } else {
                    if (!seat_free) ImGui::BeginDisabled();
                    if (ui::skin::DpButton("lb_bot", "Add Bot", bw2, foot_bh, false) && seat_free) {
                        g_bot_error.clear();
                        ImGui::OpenPopup("##bot_deck");
                    }
                    if (!seat_free) ImGui::EndDisabled();
                }
                // The bot's deck list, dressed like the CHANGE DECK menu above:
                // the same menu plate, gold rim, row height and hover. It opens
                // upward from the button, since the button sits on the footer.
                const ImVec2 bot_btn_mn = ImGui::GetItemRectMin();
                const float  bot_menu_w = S(260.0f), bot_row_h = S(32.0f);
                ImGui::SetNextWindowPos(ImVec2(bot_btn_mn.x + bw2 - bot_menu_w, bot_btn_mn.y - S(6.0f)),
                                        ImGuiCond_Always, ImVec2(0.0f, 1.0f));
                ImGui::SetNextWindowSizeConstraints(ImVec2(bot_menu_w, 0.0f),
                                                    ImVec2(bot_menu_w, std::min(S(392.0f), std::max(S(160.0f), bot_btn_mn.y - S(40.0f)))));
                ImGui::PushStyleColor(ImGuiCol_PopupBg,        theme::Col(theme::HEX_DP_MENU, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Border,         theme::Col(theme::HEX_DP_GOLD, 0.55f));
                ImGui::PushStyleColor(ImGuiCol_Header,         theme::Col(theme::HEX_DP_GOLD, 0.16f));
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered,  theme::Col(theme::HEX_DP_GOLD, 0.12f));
                ImGui::PushStyleColor(ImGuiCol_HeaderActive,   theme::Col(theme::HEX_DP_GOLD, 0.22f));
                ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,          ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,        ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive,  ImVec4(0, 0, 0, 0));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    ImVec2(0, S(4.0f)));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, S(1.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize,  S(1.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,    S(12.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,    S(3.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,      ImVec2(0, 0));
                if (ImGui::BeginPopup("##bot_deck")) {
                    ImDrawList* pd = ImGui::GetWindowDrawList();
                    {   // caption + rule, as a section head reads elsewhere
                        const ImVec2 cp = ImGui::GetCursorScreenPos();
                        const float  csz = S(12.0f), ch = S(30.0f);
                        ui::skin::TrackedText(pd, fb, csz, ImVec2(cp.x + S(14.0f), cp.y + (ch - csz) * 0.5f),
                                              Muted(1.0f), "DECK FOR THE BOT", S(2.0f));
                        pd->AddLine(ImVec2(cp.x + S(14.0f), cp.y + ch - S(1.0f)),
                                    ImVec2(cp.x + bot_menu_w - S(14.0f), cp.y + ch - S(1.0f)),
                                    Gold(0.22f), S(1.0f));
                        ImGui::Dummy(ImVec2(bot_menu_w, ch + S(4.0f)));
                    }
                    for (int bi = 0; bi < (int)deck_list_.size(); ++bi) {
                        const std::string& dn = deck_list_[(size_t)bi];
                        ImGui::PushID(bi);
                        const ImVec2 ip = ImGui::GetCursorScreenPos();
                        const bool picked = ImGui::Selectable("##bd", false, 0, ImVec2(0, bot_row_h));
                        const bool ih = ImGui::IsItemHovered();
                        if (ih) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        ui::skin::FitTextOneLine(pd, fb, S(15.0f),
                            ImVec2(ip.x + S(14.0f), ip.y + (bot_row_h - S(15.0f)) * 0.5f),
                            ih ? GoldHi(1.0f) : Ink(1.0f), dn.c_str(),
                            ImGui::GetItemRectSize().x - S(28.0f));
                        ImGui::PopID();
                        if (picked) {
                            std::error_code ec;
                            const std::string path = std::filesystem::absolute(
                                std::filesystem::path(deck_store::Dir()) / (dn + ".ydk"), ec).string();
                            if (net::bot::Launch(path, "WindBot")) {
                                g_bot_slot = other;
                                g_bot_deck = dn;
                                g_bot_deck_loaded = false;
                                g_bot_ready_seen = false;
                                g_bot_dirty = true;
                            } else {
                                g_bot_error = net::bot::LastError();
                            }
                            ImGui::CloseCurrentPopup();
                        }
                    }
                    if (deck_list_.empty()) {
                        const ImVec2 ep = ImGui::GetCursorScreenPos();
                        ui::skin::FitTextOneLine(pd, fb, S(14.0f), ImVec2(ep.x + S(14.0f), ep.y + S(8.0f)),
                                                 Muted(1.0f), "No decks saved yet.", bot_menu_w - S(28.0f));
                        ImGui::Dummy(ImVec2(bot_menu_w, bot_row_h));
                    }
                    ImGui::EndPopup();
                }
                // Popped only now: the row hover colours are read as the rows draw.
                ImGui::PopStyleVar(6);
                ImGui::PopStyleColor(9);
                rx -= bw2 + S(12.0f);
            }
            const float lw = S(190.0f);
            ImGui::SetCursorScreenPos(ImVec2(rx - lw, by));
            if (ui::skin::DpButton("lb_leave", i_host ? "Stop Hosting" : "Leave",
                                   lw, foot_bh, false)) {
                // Faded, for the reason the HOST button above is: the waiting
                // room and the browser are different screens wearing one
                // ScreenLAN, and swapping them in place reads as a glitch.
                // (The Multiplayer lobby leaves through GoToFaded to its own
                // browser instead — mp_mode_'s early-out at the top of Render —
                // so it was already covered and this is the LAN half catching
                // up.) Round 219.
                if (mp_mode_) {
                    // The Multiplayer lobby's exit is a real screen change and
                    // already fades: dropping the room makes the early-out at the
                    // top of Render send it back to the browser with GoToFaded.
                    // Fading here too would be two curtains for one action.
                    //
                    // RelayLeave, NOT Stop: leaving a ROOM must not leave the
                    // SERVER. Stop() closes the socket, and the browser we are
                    // about to land on would then have nothing to list and would
                    // have to reconnect from scratch — a visible stall every time
                    // anyone backs out of a lobby.
                    //
                    // Inside a transition that ALSO navigates, rather than
                    // leaving and letting a later frame's early-out notice the
                    // room is gone: that route skipped the fade OUT entirely —
                    // the lobby simply vanished and the browser faded in on its
                    // own. One curtain, both halves. (The early-out cannot fire
                    // now because the screen has already changed.)
                    // GoToFaded, not a hand-rolled action: OnExit leaves the
                    // room from inside the curtain, so this needs to do nothing
                    // but navigate. Calling LeaveRoom in the action as well sent
                    // a second #LEAVE for the same room.
                    app.GoToFaded(Screen::Multiplayer);
                } else {
                    // in_place: the screen does not change, but what it SHOWS
                    // changes completely — waiting room out, browser in. Without
                    // saying so, App reads "no navigation" as "the action
                    // declined" and cuts the curtain instead of fading it, which
                    // is what made leaving feel abrupt next to every other move
                    // in the menus.
                    app.RequestTransition([]() { lan::Stop(); },
                                          App::TransSpeed::Quick, /*in_place=*/true);
                }
            }

            // ── One line that says what the room is waiting for ──────────────
            //
            // A disabled START tells you that you cannot start. It does not tell
            // you WHY, and "why" is the only thing the player wants at that
            // moment. This answers it in the order the room resolves: you first,
            // then seats, then readiness.
            char why[192];
            // True on the branches where the room is waiting on SOMEBODY ELSE —
            // those get the moving dots. The ones that are waiting on you do
            // not: an animation there would say "hold on" about a thing only
            // you can do.
            bool waiting = false;
            if (i_host && !g_bot_error.empty()) {
                std::snprintf(why, sizeof(why), "%s", g_bot_error.c_str());
            } else if (i_host && g_bot_slot >= 0 && !net::bot::Ready()) {
                std::snprintf(why, sizeof(why), "The bot is joining...");
                waiting = true;
            } else if (my_slot_ == kSpectator) {
                std::snprintf(why, sizeof(why), "You are spectating. Click an open seat to play.");
            } else if (!my_ready_ && deck_sel_ < 0) {
                std::snprintf(why, sizeof(why), "Pick a deck, then ready up.");
            } else if (!my_ready_ && !deck_valid_) {
                // The deck row already says WHAT is wrong; this says what it
                // stops you doing. Repeating the reason would be the same
                // sentence twice on one screen.
                std::snprintf(why, sizeof(why), "Your deck is not valid for this room.");
            } else if (occupied < seats) {
                const int missing = seats - occupied;
                std::snprintf(why, sizeof(why), "Waiting for %d more player%s to join.",
                              missing, missing == 1 ? "" : "s");
                waiting = true;
            } else if (!my_ready_) {
                std::snprintf(why, sizeof(why), "Everyone is here - ready up when you are.");
            } else if (i_host && !host_block.empty()) {
                std::snprintf(why, sizeof(why), "%s", host_block.c_str());
            } else if (!can_start && i_host) {
                std::snprintf(why, sizeof(why), "Waiting for the other player%s to ready up.",
                              seats > 2 ? "s" : "");
                waiting = true;
            } else if (i_host) {
                std::snprintf(why, sizeof(why), "All players ready. Press START DUEL to begin.");
            } else {
                std::snprintf(why, sizeof(why), "Waiting for the host to start the duel.");
                waiting = true;
            }
            // Green only when the answer is "nothing — go". Every other state is
            // a neutral note, not a warning: waiting for a player is normal, and
            // colouring it would cry wolf on the one line that has to stay
            // trustworthy.
            char wu[208]; ui::skin::UpperCaption(why, wu, sizeof(wu));
            const float wsz = S(13.0f);
            float wx = px;
            if (waiting)
                wx += WaitDots(dl, ImVec2(px, by + foot_bh * 0.5f), S(2.4f),
                               theme::HEX_DP_GOLD_HI) + S(10.0f);
            ui::skin::FitTextOneLine(dl, fb, wsz, ImVec2(wx, by + (foot_bh - wsz) * 0.5f),
                                     (i_host && can_start) ? theme::U32(theme::HEX_DP_OK, 1.0f)
                                                           : Muted(1.0f),
                                     wu, (rx - lw) - wx - S(20.0f));

            if (start_recv_ && !i_host)
                ui::skin::FitTextOneLine(dl, fb, wsz,
                    ImVec2(px, by + foot_bh + S(2.0f)),
                    theme::U32(theme::HEX_DP_GOLD_HI, 1.0f),
                    "THE HOST STARTED THE DUEL.", pw);
            else if (duel_start_failed_)
                ui::skin::FitTextOneLine(dl, fb, wsz,
                    ImVec2(px, by + foot_bh + S(2.0f)),
                    theme::U32(theme::HEX_DP_DANGER, 1.0f),
                    // peer_deck_valid_ is a GUEST's flag — a multi-peer host
                    // files decks into slot_deck_valid_[] and leaves it false for
                    // the life of the room, so every host-side failure reported a
                    // missing deck whatever had gone wrong. It is the only
                    // diagnostic a host gets; it should not be a guess.
                    i_host              ? "COULDN'T START: CHECK EVERY SEAT HAS A DECK."
                    : !peer_deck_valid_ ? "COULDN'T START: A PLAYER HAS NOT SENT A DECK YET."
                                        : "COULDN'T START: FAILED TO LOAD A DECK.", pw);
        }

        // ── What the room NEEDS, for the fit solver ──────────────────────────
        //
        // Built, not read off the cursor. Everything above is placed at absolute
        // positions and the footer is PINNED to the bottom rim, so the cursor
        // says nothing about overflow — and a pinned footer makes `used` equal
        // `avail` on every frame, which freezes the fit wherever it happens to
        // be. Same trap as round 180, same answer: measure the content, add the
        // fixed furniture, and never ask the thing that fills the space.
        {
            const float need = (rules_bottom - wp.y) + S(kPad) + foot_h;
            ui::fit::Solve(fit_, need, card_h);
        }

        ImGui::PopStyleVar(2);
        ImGui::PopFont();
        card_font.Release();
        ImGui::End();                        // card
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
        card_fit.Release();                  // the dialog is not part of the card
        RenderHostSettingsPopup(app, sw, sh);     // host may re-open settings from here
        ImGui::End(); // bg
        return;
    }

    // ════════════════════════════════════════════════════════════════════════
    //  IDLE / SEARCHING / CONNECTING  →  the LAN game browser
    // ════════════════════════════════════════════════════════════════════════
    //
    // Rebuilt from the "LAN Browser" design mockup in round 193 — the
    // last screen still wearing the old Form* look, so with this one the whole
    // lobby / LAN / multiplayer path is one design.
    //
    // The rules are the ones the dialog and the waiting room already follow:
    // every number is a MOCKUP PIXEL through theme::S() (S(18) is fonts::Body's
    // native size, so S(1) is one mockup pixel at the 1440p reference), the
    // panel and every control come off the draw list with no art, and the screen
    // pushes its OWN font size and frame metrics in S() units rather than
    // inheriting style.FontSizeBase — which is a fixed atlas figure that carries
    // the fit but NOT g_ui_scale, and mixing the two is what made the dialog
    // shake at small window sizes in round 188.
    //
    // Every interaction the old browser had survives: type a nickname, HOST
    // opens the same dialog and starts a room, the discovered list selects on
    // click and joins on double-click, REFRESH and auto-refresh, the direct
    // address / port / password fields with JOIN, and CANCEL back to the menu.
    // What is NEW is only what the discovery reply already carried and the old
    // list threw away — mode, banlist and player count now have columns.
    {
        ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(16.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(13.0f), S(12.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,  ImVec2(0, 0));

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp(card_x, card_y);
        const ImVec2 wq(card_x + card_w, card_y + card_h);

        auto Gold   = [](float a) { return theme::U32(theme::HEX_DP_GOLD,    a); };
        auto GoldHi = [](float a) { return theme::U32(theme::HEX_DP_GOLD_HI, a); };
        auto Ink    = [](float a) { return theme::U32(theme::HEX_DP_INK,     a); };
        auto Muted  = [](float a) { return theme::U32(theme::HEX_DP_MUTED,   a); };
        auto Dim    = [](float a) { return theme::U32(theme::HEX_DP_DIM,     a); };
        ImFont* fb = fonts::Body  ? fonts::Body  : ImGui::GetFont();
        ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();

        // The panel, at the BASE scale: the rim is chrome, not content.
        {
            ui::fit::Scope base_frame(1.0f);
            ui::skin::DpPanel(dl, wp, wq);
        }

        constexpr float kPad = 28.0f;
        const float pw = card_w - S(kPad) * 2.0f;
        const float px = wp.x + S(kPad);

        // ── Header ───────────────────────────────────────────────────────────
        //
        //   LOCAL AREA NETWORK                    [ • 192.168.0.7 ]  [ SETTINGS ]
        //   GAME BROWSER / SAME SUBNET
        //
        // Round 212: the bands came in to match the Multiplayer browser's
        // round-210 trim — S(22)/S(16)/S(22) around the title and rule are
        // S(18)/S(10)/S(12), the nickname bar's S(16) margins are S(12), the
        // footer's S(18)/S(20) are S(14)/S(14), and the column gap S(20) is
        // S(14). About S(44) handed to the games table.
        float y = wp.y + S(18.0f);
        {
            const float tsz = S(24.0f), ssz = S(13.0f);
            const float head_h = tsz + S(6.0f) + ssz;
            ui::skin::TrackedText(dl, fh, tsz, ImVec2(px, y), Ink(1.0f),
                                  "LOCAL AREA NETWORK", S(4.8f));
            ui::skin::TrackedText(dl, fb, ssz, ImVec2(px, y + tsz + S(6.0f)),
                                  Muted(1.0f), "GAME BROWSER / SAME SUBNET", S(2.3f));

            const float ctl_h = S(34.0f);
            const float ctl_y = y + head_h - ctl_h;   // both controls sit on the baseline
            float right_edge  = wq.x - S(kPad);

            // SETTINGS opens the SAME form HOST does, but as a place to SAVE the
            // rules you prefer rather than to start a room with them. That falls
            // out of the existing accept path for free: with no room open
            // lan::IsHost() is false, so the APPLY branch commits host_edit_,
            // writes lan.cfg and sends nothing. See RenderHostSettingsPopup.
            {
                const float bw = S(132.0f);
                ImGui::SetCursorScreenPos(ImVec2(right_edge - bw, ctl_y));
                if (ui::skin::DpButton("lan_set", "Settings", bw, ctl_h, false)) {
                    host_edit_        = host_;   // the dialog edits a COPY
                    editing_settings_ = true;
                    show_host_dialog_ = true;
                }
                right_edge -= bw + S(12.0f);
            }
            // This machine's own address, so a host can read it out to the person
            // sitting next to them — which is the only reason a LAN screen ever
            // needs to show an IP. It obeys the "Hide IP" setting like every
            // other address on these screens.
            {
                const std::string lip = lan::LocalIP();
                // MaskIp already consults the "Hide IP" setting itself and hands
                // back the address unchanged when it is off — asking twice here
                // is how the two spellings of one rule drift apart.
                const char* shown = lip.empty() ? "no network"
                                                : settings::MaskIp(lip.c_str());
                const float csz = S(13.0f);
                const float cw  = ui::skin::TrackedTextWidth(fb, csz, shown, S(1.2f))
                                + S(24.0f) + S(20.0f);
                const ImVec2 ca(right_edge - cw, ctl_y), cb(right_edge, ctl_y + ctl_h);
                dl->AddRectFilled(ca, cb, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(3.0f));
                dl->AddRect(ca, cb, Gold(0.22f), S(3.0f), 0, S(1.0f));
                // Green when we have an address to give out, amber when we do
                // not: an unreachable machine is the one thing this chip can
                // usefully warn about.
                const ImU32 dot = lip.empty() ? theme::U32(theme::HEX_AMBER, 1.0f)
                                              : theme::U32(theme::HEX_DP_OK, 1.0f);
                const ImVec2 dc(ca.x + S(14.0f), (ca.y + cb.y) * 0.5f);
                dl->AddCircleFilled(dc, S(6.0f), theme::U32(theme::HEX_DP_OK, 0.20f), 14);
                dl->AddCircleFilled(dc, S(4.0f), dot, 12);
                ui::skin::TrackedText(dl, fb, csz,
                                      ImVec2(ca.x + S(24.0f), ca.y + (ctl_h - csz) * 0.5f),
                                      Muted(1.0f), shown, S(1.2f));
            }

            y += head_h + S(10.0f);
            dl->AddLine(ImVec2(wp.x + S(10.0f), y), ImVec2(wq.x - S(10.0f), y),
                        Gold(0.25f), S(1.0f));
            y += S(12.0f);
        }

        // ── Nickname + HOST GAME ─────────────────────────────────────────────
        //
        // One bordered bar, because the two belong together: the name is what
        // the room you are about to host will advertise, and putting the button
        // anywhere else makes that relationship invisible.
        const float field_h = ui::skin::DpFieldH();
        {
            const float lsz  = S(13.0f);
            const float bar_h = S(12.0f) * 2.0f + lsz + S(5.0f) + field_h;
            const ImVec2 a(px, y), b(px + pw, y + bar_h);
            dl->AddRectFilled(a, b, theme::U32(theme::HEX_BLACK, 0.22f), S(3.0f));
            dl->AddRect(a, b, Gold(0.22f), S(3.0f), 0, S(1.0f));

            // ── The player's card: avatar, name, record ──────────────────────
            // The bar already says who you are; the medallion and the record
            // complete it without the bar growing — the medallion takes the
            // height the caption and field already had, and the record goes on
            // the caption's line. Clicking the medallion steps to the next
            // emblem. All of it is local to this machine.
            float av_r = (lsz + S(5.0f) + field_h) * 0.5f;
            if (av_r > S(26.0f)) av_r = S(26.0f);
            const ImVec2 av_c(a.x + S(18.0f) + av_r, a.y + bar_h * 0.5f);
            const float  av_adv = av_r * 2.0f + S(14.0f);
            {
                // The "change" badge first, so it wins the hover test over the
                // medallion it sits on: emblem step, Image..., Remove image.
                profile::AvatarBadge("lan_av", av_c, av_r);
                ImGui::SetCursorScreenPos(ImVec2(av_c.x - av_r, av_c.y - av_r));
                ImGui::InvisibleButton("##lan_avatar", ImVec2(av_r * 2.0f, av_r * 2.0f));
                const bool  av_hot = ImGui::IsItemHovered();
                const float av_t   = ui::skin::Anim(ImGui::GetItemID(), av_hot);
                if (av_hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) profile::CycleAvatar();
                profile::DrawAvatar(dl, av_c, av_r, profile::Avatar());
                if (av_t > 0.0f)
                    dl->AddCircle(av_c, av_r + S(2.5f), GoldHi(0.85f * av_t), 32, S(1.2f));
                profile::DrawAvatarBadge(dl, av_c, av_r);
            }

            ui::skin::TrackedText(dl, fb, lsz, ImVec2(a.x + S(18.0f) + av_adv, a.y + S(12.0f)),
                                  Muted(1.0f), "NICKNAME", S(2.1f));

            // A nameless host advertises a blank row in everyone else's browser,
            // so the button is genuinely unavailable rather than merely rude.
            const bool can_host = (host_.name[0] != '\0');
            const float hw = S(190.0f);
            const float fy = a.y + S(12.0f) + lsz + S(5.0f);
            const float nick_fw = pw - S(36.0f) - hw - S(16.0f) - av_adv;

            ImGui::SetCursorScreenPos(ImVec2(a.x + S(18.0f) + av_adv, fy));
            ui::skin::DpTextField("lan_nick", host_.name, sizeof(host_.name),
                                  nick_fw, field_h, 0,
                                  "Enter a duelist name");

            ImGui::SetCursorScreenPos(ImVec2(b.x - S(18.0f) - hw, fy));
            if (!can_host) ImGui::BeginDisabled();
            if (ui::skin::DpButton("lan_host", "Host Game", hw, field_h, true) && can_host) {
                editing_settings_ = false;      // this dialog will START hosting
                show_host_dialog_ = true;
            }
            if (!can_host) ImGui::EndDisabled();

            y += bar_h + S(12.0f);
        }

        // ── Footer geometry, measured BEFORE the body ────────────────────────
        //
        // The body takes what is left, so the footer's height has to be known
        // first. Pinned to the bottom rim for the same reason the waiting room's
        // is: the panel is a fixed height and the fit solver quantises, so there
        // is always a little slack, and slack under a rule at the bottom edge
        // reads as a footer where slack under floating buttons reads as a bug.
        const float foot_bh = ui::skin::DpFootH();
        const float foot_h  = S(14.0f) + foot_bh + S(14.0f) + S(1.0f);
        const float body_y0 = y;
        float body_h = (wq.y - foot_h) - body_y0 - S(10.0f);
        if (body_h < S(140.0f)) body_h = S(140.0f);

        // ── AVAILABLE GAMES | DIRECT CONNECT ─────────────────────────────────
        const float dgap = S(14.0f);
        // A fraction, not a constant: a fixed width is a sliver beside the table
        // on a wide monitor and half the panel on a narrow one.
        float det_w = pw * 0.30f;
        if (det_w < S(300.0f))     det_w = S(300.0f);
        if (det_w > S(400.0f))     det_w = S(400.0f);
        if (det_w > pw * 0.45f)    det_w = pw * 0.45f;
        const float tbl_w = pw - det_w - dgap;

        const auto& hosts = lan::Discovered();
        const bool  busy  = lan::IsSearching();

        {
            const ImVec2 a(px, body_y0), b(px + tbl_w, body_y0 + body_h);
            dl->AddRectFilled(a, b, theme::U32(theme::HEX_BLACK, 0.28f), S(3.0f));
            dl->AddRect(a, b, Gold(0.22f), S(3.0f), 0, S(1.0f));

            // ── Heading row: title, count, auto-refresh, REFRESH ─────────────
            const float hdr_h = S(50.0f);
            {
                const float hsz = S(16.25f);   // DpSectionHead's size, laid by hand
                const float hy  = a.y + (hdr_h - hsz) * 0.5f;
                ui::skin::TrackedText(dl, fh, hsz, ImVec2(a.x + S(18.0f), hy),
                                      Gold(1.0f), "AVAILABLE GAMES", S(3.1f));
                char cnt[40];
                // The ellipsis is drawn, and moves — see WaitDots.
                if (busy) std::snprintf(cnt, sizeof(cnt), "SCANNING SUBNET");
                else      std::snprintf(cnt, sizeof(cnt), "%d GAME%s FOUND",
                                        (int)hosts.size(), hosts.size() == 1 ? "" : "S");
                const float csz = S(13.0f);
                const float cnt_x = a.x + S(18.0f)
                                  + ui::skin::TrackedTextWidth(fh, hsz, "AVAILABLE GAMES", S(3.1f))
                                  + S(16.0f);
                ui::skin::TrackedText(dl, fb, csz,
                    ImVec2(cnt_x, a.y + (hdr_h - csz) * 0.5f),
                    Muted(1.0f), cnt, S(1.3f));
                if (busy)
                    WaitDots(dl, ImVec2(cnt_x + ui::skin::TrackedTextWidth(fb, csz, cnt, S(1.3f))
                                        + S(6.0f), a.y + hdr_h * 0.5f),
                             S(2.2f), theme::HEX_DP_GOLD_HI);

                // REFRESH, and no swirl glyph on it: an icon that only ever means
                // what the word beside it already says is decoration (round 191).
                const float rb_w = S(150.0f), rb_h = ui::skin::DpButtonH();
                const float rb_y = a.y + (hdr_h - rb_h) * 0.5f;
                ImGui::SetCursorScreenPos(ImVec2(b.x - S(18.0f) - rb_w, rb_y));
                if (busy) ImGui::BeginDisabled();
                if (ui::skin::DpButton("lan_refresh", busy ? "Scanning" : "Refresh",
                                       rb_w, rb_h, true) && !busy) {
                    selected_host_    = -1;
                    last_auto_search_ = SDL_GetTicks();   // restart the clock
                    lan::StartSearch();
                }
                if (busy) ImGui::EndDisabled();

                char lbl[40];
                std::snprintf(lbl, sizeof(lbl), "AUTO-REFRESH (%us)",
                              (unsigned)(kAutoRefreshMs / 1000));
                const float aw = ui::skin::DpCheckWidth(lbl);
                ImGui::SetCursorScreenPos(
                    ImVec2(b.x - S(18.0f) - rb_w - S(16.0f) - aw, rb_y));
                if (ui::skin::DpCheck("lan_auto", lbl, &auto_refresh_, rb_h)) {
                    SaveLanConfig();
                    last_auto_search_ = SDL_GetTicks();   // never fire on the tick itself
                }
                dl->AddLine(ImVec2(a.x + S(10.0f), a.y + hdr_h),
                            ImVec2(b.x - S(10.0f), a.y + hdr_h), Gold(0.22f), S(1.0f));
            }

            // ── Column headers ───────────────────────────────────────────────
            //
            // Not sortable, unlike the Multiplayer browser's: a subnet holds a
            // handful of rooms and a sort control on five of them is furniture.
            struct Col { const char* name; float frac; };
            static const Col kC[5] = {
                { "Host",    0.40f }, { "Mode",    0.13f }, { "Banlist", 0.15f },
                { "Players", 0.12f }, { "Address", 0.20f },
            };
            const float ix  = a.x + S(16.0f);
            const float iw  = tbl_w - S(32.0f);
            const float hh  = S(26.0f);
            const float hsz = S(12.0f);
            float ty = a.y + hdr_h + S(4.0f);
            {
                float cx = ix;
                for (int c = 0; c < 5; ++c) {
                    ui::skin::TrackedText(dl, fb, hsz, ImVec2(cx, ty + (hh - hsz) * 0.5f),
                                          Muted(1.0f), kC[c].name, S(1.8f));
                    cx += iw * kC[c].frac;
                }
                ty += hh;
                dl->AddLine(ImVec2(a.x + S(10.0f), ty), ImVec2(b.x - S(10.0f), ty),
                            Gold(0.18f), S(1.0f));
                ty += S(2.0f);
            }

            // ── The rows ─────────────────────────────────────────────────────
            float list_h = (b.y - S(10.0f)) - ty;
            if (list_h < S(40.0f)) list_h = S(40.0f);
            ImGui::SetCursorScreenPos(ImVec2(a.x + S(1.0f), ty));
            ImGui::PushStyleColor(ImGuiCol_ChildBg,             ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,         ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,       ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered,ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, S(12.0f));
            ImGui::BeginChild("##lan_rows", ImVec2(tbl_w - S(2.0f), list_h), 0,
                              ImGuiWindowFlags_NoBackground);
            ImDrawList* rd = ImGui::GetWindowDrawList();

            if (hosts.empty()) {
                // ONE line, centred, and nothing else — the mockup is right that
                // an empty table wants a label, not a poster. The count is
                // already printed in the heading above and in the footer below;
                // an icon and a second sentence would be the same nothing said
                // four times.
                const char* t1 = busy ? "SEARCHING THE LAN" : "NO GAMES FOUND";
                const float esz = S(15.0f), etr = S(3.0f);
                const float ew  = ui::skin::TrackedTextWidth(fh, esz, t1, etr);
                const float ey  = ImGui::GetCursorScreenPos().y + (list_h - esz) * 0.5f;
                const float ex  = a.x + tbl_w * 0.5f - ew * 0.5f;
                ui::skin::TrackedText(rd, fh, esz, ImVec2(ex, ey), Muted(1.0f), t1, etr);
                if (busy) {
                    // The mockup's pulsing dot, as three in turn. It says the
                    // screen is still working, which a static line cannot.
                    WaitDots(rd, ImVec2(ex + ew + S(8.0f), ey + esz * 0.5f),
                             S(2.6f), theme::HEX_DP_GOLD_HI);
                }
            } else {
                const float row_h = S(44.0f);
                const float rsz   = S(15.0f);

                // Where the list begins — the deselect backdrop goes back here
                // AFTER the rows. See the note where it is submitted.
                const ImVec2 list_top = ImGui::GetCursorScreenPos();

                for (int i = 0; i < (int)hosts.size(); ++i) {
                    const lan::HostInfo& h = hosts[(size_t)i];
                    const ImVec2 p0 = ImGui::GetCursorScreenPos();
                    char id[24]; std::snprintf(id, sizeof(id), "##g%d", i);
                    ImGui::InvisibleButton(id, ImVec2(tbl_w - S(14.0f), row_h));
                    const bool hot = ImGui::IsItemHovered();
                    const bool sel = (selected_host_ == i);
                    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    // Click fills the direct-connect fields, exactly as it always
                    // has — so the address you are about to join is visible
                    // before you commit to it.
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                        selected_host_ = i;
                        ip_error_      = false;
                        std::snprintf(ip_buf_,   sizeof(ip_buf_),   "%s", h.ip.c_str());
                        std::snprintf(port_buf_, sizeof(port_buf_), "%u", (unsigned)h.port);
                    }
                    if (hot && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                        lan::Join(h.ip, h.port);

                    const ImVec2 q0(p0.x + tbl_w - S(14.0f), p0.y + row_h);
                    // Eased, like every other plate in the game: the wash
                    // follows the pointer in and out and the selection plate
                    // fades up instead of snapping. The selection is keyed by
                    // the host's ADDRESS rather than its row — Discovered() is
                    // rebuilt by every sweep, and a row index would hand one
                    // room's half-finished plate to whatever replaced it.
                    const float hov_t = ui::skin::Anim(ImGui::GetItemID(), hot);
                    char sel_key[96];
                    std::snprintf(sel_key, sizeof(sel_key), "%s:%u",
                                  h.ip.c_str(), (unsigned)h.port);
                    ImGui::PushID("lan_sel");
                    const float sel_t = ui::skin::Anim(ImGui::GetID(sel_key), sel, 7.0f);
                    ImGui::PopID();
                    if (sel_t > 0.0f) {
                        ui::skin::GradientRect(rd, p0, q0,
                                               theme::U32(theme::HEX_DP_RED_T, 0.42f * sel_t),
                                               theme::U32(theme::HEX_DP_RED_B, 0.42f * sel_t), S(2.0f));
                        rd->AddRect(p0, q0, Gold(0.75f * sel_t), S(2.0f), 0, S(1.0f));
                    }
                    if (hov_t > 0.0f && sel_t < 1.0f)
                        rd->AddRectFilled(p0, q0, Gold(0.07f * hov_t * (1.0f - sel_t)), S(2.0f));
                    rd->AddLine(ImVec2(p0.x + S(6.0f), q0.y), ImVec2(q0.x - S(6.0f), q0.y),
                                Gold(0.10f), S(1.0f));

                    float cx = p0.x + S(12.0f);
                    const float cy = p0.y + (row_h - rsz) * 0.5f;
                    auto cell = [&](int c, const char* txt, ImU32 col) {
                        const float cwid = iw * kC[c].frac;
                        ui::skin::FitTextOneLine(rd, fb, rsz, ImVec2(cx, cy), col, txt,
                                                 cwid - S(10.0f));
                        cx += cwid;
                    };
                    auto chip = [&](int c, const char* txt) {
                        const float cwid = iw * kC[c].frac;
                        ui::skin::TagChipAt(rd,
                            ImVec2(cx, p0.y + (row_h - ui::skin::TagChipHeight()) * 0.5f),
                            txt, ui::skin::TagHueBanlist(txt));
                        cx += cwid;
                    };
                    // Values are Ink, not Muted: Muted is the colour of the
                    // column HEADINGS above them, and a row dimmer than its own
                    // heading is backwards.
                    cell(0, h.name.empty() ? "Player" : h.name.c_str(), Ink(0.97f));
                    // "did not say" is not "Single". An older reply carries none
                    // of these, and printing a default would make the browser
                    // state a fact the host never sent.
                    cell(1, h.capacity > 0 ? (h.tag ? "Tag" : "Single") : "--", Ink(0.92f));
                    // The banlist as a coloured chip — TCG green, OCG blue,
                    // CUSTOM gold, N/A violet. A chip is a positive statement, so
                    // only a host that actually said gets one.
                    if (h.banlist.empty()) cell(2, "--", Muted(1.0f));
                    else                   chip(2, h.banlist.c_str());
                    { char pc[16];
                      if (h.capacity > 0) std::snprintf(pc, sizeof(pc), "%d / %d",
                                                        h.players, h.capacity);
                      else                std::snprintf(pc, sizeof(pc), "--");
                      cell(3, pc, (h.capacity > 0 && h.players >= h.capacity)
                                  ? theme::U32(theme::HEX_DP_DANGER, 1.0f) : Ink(0.92f)); }
                    { char ad[64];
                      std::snprintf(ad, sizeof(ad), "%s:%u",
                                    settings::MaskIp(h.ip.c_str()), (unsigned)h.port);
                      cell(4, ad, Ink(0.92f)); }

                    if (h.locked) {
                        const float ls = S(11.0f);
                        const ImVec2 la(q0.x - S(20.0f), p0.y + (row_h - ls) * 0.5f);
                        rd->AddRectFilled(ImVec2(la.x, la.y + ls * 0.42f),
                                          ImVec2(la.x + ls, la.y + ls), Gold(0.85f), S(1.0f));
                        rd->AddCircle(ImVec2(la.x + ls * 0.5f, la.y + ls * 0.42f), ls * 0.30f,
                                      Gold(0.85f), 12, S(1.4f));
                    }
                }

                // ── Clicking empty space clears the selection ────────────────
                // AFTER the rows, and this is the whole of the fix Aimer reported
                // in round 216: "the lobby selected doesnt highlight up".
                //
                // ImGui hit-tests overlapping items FIRST-come. ItemHoverable
                // rejects an item when g.HoveredId is already taken by another,
                // so a backdrop covering the whole list and submitted BEFORE the
                // rows claims every click in it and the rows are never hovered
                // and never clicked — no highlight, no selection, and (round 215)
                // a JOIN ROOM button that can never leave its disabled state. The
                // comment that used to sit here said the opposite of how ImGui
                // works, which is why it survived a rims-and-handlers audit.
                //
                // Submitted last it is correct by construction and needs no
                // AllowOverlap flag (which carries its own "requires the previous
                // frame's HoveredId to match" caveat): a row takes the hover
                // wherever there IS a row, and the backdrop only ever gets what
                // is left over.
                {
                    const ImVec2 after = ImGui::GetCursorScreenPos();
                    const float rows_h = row_h * (float)hosts.size();
                    ImGui::SetCursorScreenPos(list_top);
                    ImGui::InvisibleButton("##lan_deselect",
                        ImVec2(tbl_w - S(14.0f), rows_h > list_h ? rows_h : list_h));
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) selected_host_ = -1;
                    ImGui::SetCursorScreenPos(after);   // the rows own the scroll extent
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(5);
        }

        // ── DIRECT CONNECT ───────────────────────────────────────────────────
        {
            const float dx = px + tbl_w + dgap;
            const ImVec2 a(dx, body_y0), b(dx + det_w, body_y0 + body_h);
            dl->AddRectFilled(a, b, theme::U32(theme::HEX_BLACK, 0.28f), S(3.0f));
            dl->AddRect(a, b, Gold(0.22f), S(3.0f), 0, S(1.0f));

            const float cw = det_w - S(36.0f);
            const float cx = a.x + S(18.0f);
            ImGui::SetCursorScreenPos(ImVec2(cx, a.y + S(14.0f)));
            ui::skin::DpSectionHead(cw, "Direct Connect");
            float dy = ImGui::GetCursorScreenPos().y + S(4.0f);
            dl->AddLine(ImVec2(a.x + S(10.0f), dy), ImVec2(b.x - S(10.0f), dy),
                        Gold(0.22f), S(1.0f));
            dy += S(16.0f);

            {
                const float esz = S(14.0f);
                dl->AddText(fb, esz, ImVec2(cx, dy), Dim(1.0f),
                            "Join a host that discovery cannot see by entering its address.",
                            nullptr, cw);
                dy += esz * 2.0f + S(18.0f);
            }

            const float lsz = S(13.0f);
            auto label = [&](float lx, const char* t) {
                ui::skin::TrackedText(dl, fb, lsz, ImVec2(lx, dy), Muted(1.0f), t, S(2.1f));
            };

            // HOST ADDRESS. With "Hide IP" on it renders as dots exactly like the
            // password below — otherwise picking a room from the list above would
            // print the very address you asked to hide. The buffer is untouched,
            // so JOIN still uses the real one.
            label(cx, "HOST ADDRESS");
            dy += lsz + S(7.0f);
            ImGui::SetCursorScreenPos(ImVec2(cx, dy));
            if (ip_error_) ImGui::PushStyleColor(ImGuiCol_Text,
                                                 theme::Col(theme::HEX_DP_DANGER, 1.0f));
            ui::skin::DpTextField("lan_ip", ip_buf_, sizeof(ip_buf_), cw, field_h,
                                  ImGuiInputTextFlags_CharsNoBlank |
                                  (settings::HideIpEnabled() ? ImGuiInputTextFlags_Password : 0),
                                  settings::HideIpEnabled() ? "" : "192.168.0.14");
            if (ip_error_) ImGui::PopStyleColor();
            dy += field_h + S(14.0f);

            // PORT | PASSWORD
            const float hgap = S(12.0f);
            const float halfw = (cw - hgap) * 0.5f;
            label(cx,                 "PORT");
            label(cx + halfw + hgap,  "PASSWORD");
            dy += lsz + S(7.0f);
            ImGui::SetCursorScreenPos(ImVec2(cx, dy));
            ui::skin::DpTextField("lan_port", port_buf_, sizeof(port_buf_), halfw, field_h,
                                  ImGuiInputTextFlags_CharsDecimal);
            ImGui::SetCursorScreenPos(ImVec2(cx + halfw + hgap, dy));
            ui::skin::DpTextField("lan_pw", host_.password, sizeof(host_.password),
                                  halfw, field_h, ImGuiInputTextFlags_Password, "Optional");
            dy += field_h + S(16.0f);

            // JOIN. The mockup locks it until an address is typed AND still
            // answers the click with the reason. A truly disabled button cannot
            // do the second half, so this one dims instead of dying: it reads as
            // unavailable and, pressed, says why.
            {
                const bool connecting = (st == lan::State::Connecting);
                const bool ready      = (std::strlen(ip_buf_) > 0);
                ImGui::SetCursorScreenPos(ImVec2(cx, dy));
                if (connecting) ImGui::BeginDisabled();
                if (ui::skin::DpButton("lan_join", connecting ? "Connecting" : "Join",
                                       cw, field_h, ready) && !connecting) {
                    if (!ready) {
                        ip_error_ = true;
                    } else {
                        ip_error_ = false;
                        const int p = std::atoi(port_buf_);
                        if (p > 0 && p <= 65535) lan::Join(ip_buf_, (uint16_t)p);
                    }
                }
                if (connecting) ImGui::EndDisabled();
                dy += field_h + S(10.0f);
                if (ip_error_ && !ready)
                    dl->AddText(fb, S(13.0f), ImVec2(cx, dy),
                                theme::U32(theme::HEX_DP_DANGER, 1.0f),
                                "Enter a host address to connect.");
            }
        }

        // ── Footer: what the network is doing, and the way out ───────────────
        {
            const float fy = wq.y - foot_h;
            dl->AddLine(ImVec2(wp.x + S(10.0f), fy), ImVec2(wq.x - S(10.0f), fy),
                        Gold(0.25f), S(1.0f));
            const float by = fy + S(14.0f);   // in step with foot_h's top band

            const float bw = S(170.0f);
            ImGui::SetCursorScreenPos(ImVec2(wq.x - S(kPad) - bw, by));
            if (ui::skin::DpButton("lan_cancel", "Cancel", bw, foot_bh, false)) {
                // Same as the chrome bar above: the teardown belongs to OnExit,
                // behind the curtain. Stopping the search out here empties the
                // room list on the click frame, so the last thing seen before the
                // fade is a browser that has just gone blank.
                app.GoToFaded(Screen::MainMenu);
            }

            // ── JOIN ROOM, beside Cancel ─────────────────────────────────────
            // Picking a row has always highlighted it and filled the
            // direct-connect fields, and a DOUBLE-click joined — but a
            // double-click is not a thing a UI can tell you about, so to anyone
            // who did not already know, selecting a room did nothing and the
            // only visible way in was to type the address back in by hand.
            // This is that path made visible. (Round 215.)
            //
            // The selection can go stale between frames: Discovered() is rebuilt
            // by the refresh sweep and a room that stopped advertising simply
            // leaves the list, so the index is bounds-checked here rather than
            // trusted.
            {
                const bool have_sel = (selected_host_ >= 0 &&
                                       selected_host_ < (int)hosts.size());
                const bool connecting = (st == lan::State::Connecting);
                const float jw = S(190.0f);
                ImGui::SetCursorScreenPos(ImVec2(wq.x - S(kPad) - bw - S(12.0f) - jw, by));
                if (!have_sel || connecting) ImGui::BeginDisabled();
                if (ui::skin::DpButton("lan_joinroom",
                                       connecting ? "Connecting" : "Join Room",
                                       jw, foot_bh, true) && have_sel && !connecting) {
                    const lan::HostInfo& hj = hosts[(size_t)selected_host_];
                    ip_error_ = false;
                    lan::Join(hj.ip, hj.port);
                }
                if (!have_sel || connecting) ImGui::EndDisabled();
            }

            // lan::StatusText() is the transport talking; ScrubIps keeps an
            // address out of it when the player asked for that.
            char su[192];
            ui::skin::UpperCaption(ScrubIps(lan::StatusText()).c_str(), su, sizeof(su));
            const float ssz = S(13.0f);
            // Dots in front of the line while the transport is mid-errand — a
            // connection in flight or a sweep of the subnet. The words are still
            // lan::StatusText()'s; this only says they are not final yet.
            float stx = px;
            if (st == lan::State::Connecting || busy)
                stx += WaitDots(dl, ImVec2(px, by + foot_bh * 0.5f), S(2.4f),
                                theme::HEX_DP_GOLD_HI) + S(10.0f);
            ui::skin::FitTextOneLine(dl, fb, ssz,
                ImVec2(stx, by + (foot_bh - ssz) * 0.5f),
                (st == lan::State::Error) ? theme::U32(theme::HEX_DP_DANGER, 1.0f)
                                          : Muted(1.0f),
                // Stops before JOIN ROOM, not before Cancel: the status line
                // shares this band with two buttons now, and a budget measured
                // against the wrong one runs the text under the new plate.
                su, (wq.x - S(kPad) - bw - S(12.0f) - S(190.0f)) - stx - S(20.0f));
        }

        // ── What the page NEEDS, for the fit solver ──────────────────────────
        //
        // The games table is ELASTIC — it swallows every pixel the rest of the
        // page gives up — so its drawn height says nothing about overflow, and
        // the footer is PINNED, which makes `used` equal `avail` every frame and
        // freezes the fit wherever it happens to be (round 180). The requirement
        // is therefore BUILT: everything above the body, the body's FLOOR, and
        // the footer. The floor is the direct-connect column, which is the taller
        // of the two and, unlike the table, cannot give anything up.
        {
            const float body_min = S(340.0f);
            const float need = (body_y0 - wp.y) + body_min + S(20.0f) + foot_h;
            ui::fit::Solve(fit_, need, card_h);
        }

        ImGui::PopStyleVar(2);
        ImGui::PopFont();
    }

    card_font.Release();
    ImGui::End(); // card
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);

    card_fit.Release();                      // the dialog is not part of the card
    RenderHostSettingsPopup(app, sw, sh);

    ImGui::End(); // bg

}

// ── Host options dialog ──────────────────────────────────────────────────────
//
// The FORM lives in ui/host_dialog.cpp now, shared with Multiplayer's CREATE
// ROOM — see ui/host_dialog.hpp for why it is shared rather than copied. What
// stays here is the part that was never shareable: what OK MEANS on this screen.
//
// Opened from the browser HOST button (starts hosting) or from the in-lobby
// SETTINGS button, where the same form applies its changes live instead.
void ScreenLAN::RenderHostSettingsPopup(App& app, float sw, float sh) {
    // Three ways in, and they are not the same errand:
    //   HOST (browser)     — fill the form, then start a room with it.
    //   SETTINGS (browser) — no room exists; SAVE the rules you prefer, so the
    //                        next room you host starts with them. The accept
    //                        path needs nothing special for this: with no room
    //                        open lan::IsHost() is false, so it commits the
    //                        scratch copy, writes lan.cfg and sends nothing.
    //   SETTINGS (in room) — APPLY the change live, and push it to the guests.
    const bool live = (lan::GetState() == lan::State::Connected ||
                       lan::GetState() == lan::State::Hosting);

    ui::host_dialog::Config cfg;
    cfg.popup_id   = "##lan_host_dlg";
    cfg.title      = editing_settings_ ? "DUEL SETTINGS" : "HOST GAME";
    cfg.name_label = "Host Name";
    cfg.ok_label   = editing_settings_ ? (live ? "APPLY" : "SAVE") : "OK  /  HOST";
    // No plate for APPLY — there is no art with that caption, and FormButton
    // draws its procedural plaque when the art is null rather than showing a
    // button that reads HOST while doing something else.
    cfg.show_region = false;                 // a LAN has no server region
    cfg.show_port   = true;
    cfg.lock_port   = editing_settings_ && live;   // cannot rebind mid-session
    // HOST leaves through a curtain, so the form stays up until that curtain is
    // opaque and is taken down from behind it — see the RequestTransition below.
    // SETTINGS goes nowhere: APPLY is done the instant it is pressed, and a form
    // held open with nothing to close it would simply be stuck.
    cfg.hold_on_accept = !editing_settings_;
    cfg.busy           = cfg.hold_on_accept && app.TransitionActive();
    // Top rim to bottom rim with the card behind it. The dialog fits its own
    // contents DOWN into that height; it never stretches to reach it.
    cfg.anchor_y    = card_rect_y_;
    cfg.anchor_h    = card_rect_h_;

    // In-lobby settings edit the scratch copy; the browser's HOST dialog edits
    // the real thing. See host_edit_ in all_screens.hpp.
    ui::host_dialog::Options& opts = editing_settings_ ? host_edit_ : host_;

    const auto r = ui::host_dialog::Render(cfg, opts, sw, sh,
                                           fit_dlg_, show_host_dialog_);

    if (r == ui::host_dialog::Result::Cancelled) {
        editing_settings_ = false;
        return;
    }
    if (r != ui::host_dialog::Result::Accepted) return;

    // APPLY is the commit. Everything downstream — the config file, the SET line
    // to the guest, the lobby's own layout — reads host_, so nothing may run
    // before this line.
    if (editing_settings_) host_ = host_edit_;

    if (!mp_mode_) SaveLanConfig();        // persist name + options — LAN's, not MP's

    if (editing_settings_) {
        // Push the new rules to the room.
        //
        // This was `if (GetState() == Connected)` sending with `SendMsg`, and
        // BOTH halves were wrong from round 176 onward. Every host runs the
        // multi-peer transport now; lan::Update short-circuits to UpdateMulti
        // for one, so a host NEVER leaves State::Hosting — the guard was false
        // on every frame a host could possibly be in, and applying a rules
        // change reached nobody. `IsHost()` is the right question and
        // `HostSend` picks the transport that is actually open.
        if (lan::IsHost()) {
            char s[192];
            SettingsLine(s, sizeof(s));
            lan::HostSend(s);
        }
        editing_settings_ = false;
        return;
    }

    const int p = std::atoi(host_.port);
    if (p > 0 && p <= 65535) {
        // Double (tag) mode needs up to 4 players, so it uses the multi-peer
        // transport that keeps accepting guests; Single stays on the strict 1v1
        // host<->guest path.
        // EVERY room hosts on the multi-peer transport now, Single included.
        //
        // A Single room used to open the strict 1v1 socket, which accepts exactly
        // ONE connection — so a 1v1 room could never hold a spectator, and its
        // two players could not trade seats because it had no seats, only a host
        // and a guest. Both of those are things Aimer asked for, and both are
        // properties of the transport rather than of the UI.
        //
        // The lobby, the roster, the ready flags and the deck handshake are now
        // one code path for both modes; only the SEAT COUNT differs.
        // Behind a curtain, not in place. Pressing OK swaps the whole screen —
        // the browser goes, the waiting room arrives — and until round 219 that
        // swap happened on one frame with nothing covering it, so the page
        // simply jumped. Aimer: "we need fade-ins when clicking ok/host and when
        // exiting game rooms."
        //
        // RequestTransition runs the action BETWEEN frames with the curtain
        // opaque, which is what the duel launch and every GoToFaded already do.
        // Quick, not Heavy: this is navigation, not a duel starting, and the
        // room has nothing to preload behind the black.
        const uint16_t port = (uint16_t)p;
        app.RequestTransition([this, port]() {
            // The form comes down HERE, not at the click. This runs with the
            // curtain already at full black, so the browser is never seen
            // un-covered in the gap the fade had not reached yet.
            show_host_dialog_ = false;
            lan::StartHostingMulti(port, host_.name);
            SeedHostRoster();
            PublishAdvert();    // so the very first reply already says what this room is
        }, App::TransSpeed::Quick, /*in_place=*/true);   // browser out, waiting room in
    } else {
        // A port the form should not have let through. No transition was asked
        // for, so nothing behind a curtain will ever close the form: do it here
        // or it stays up with its OK already spent.
        show_host_dialog_ = false;
    }
}

// Escape, with nothing above the screen (App::RouteEscape). The Duel Settings
// form handles its own Escape as Cancel and claims it, so by the time this runs
// there is no window left: Escape is the chrome bar's back button — the same
// teardown, the same destination (the menu for LAN, the browser for the
// Multiplayer lobby).
bool ScreenLAN::OnEscape(App& app) {
    // The same ONE step the chrome bar takes, because it is the same action: on
    // LAN, Escape inside a room drops the room and lands on the browser, and only
    // a second press leaves for the menu. Two ways to go back that go to
    // different places is worse than either of them alone.
    const lan::State st = lan::GetState();
    if (!mp_mode_ && (st == lan::State::Hosting || st == lan::State::Connected)) {
        app.RequestTransition([]() { lan::Stop(); },
                              App::TransSpeed::Quick, /*in_place=*/true);
        return true;
    }
    // No teardown out here — see the chrome bar. OnExit does it at full black.
    app.GoToFaded(mp_mode_ ? Screen::Multiplayer : Screen::MainMenu);
    return true;
}


// ─────────────────────────────────────────────────────────────────────────────
// OrderFrame — between the duels of a match.
//
// Two things, in order: who took the duel that just finished, and then the LOSER
// of it choosing whether to go first or second in the next one. Aimer's rule, and
// the tournament one — which is also why there is no second rock-paper-scissors
// roll: after duel one there is nothing left to decide by chance.
//
// The host is the only side that launches. A guest's pick travels as "ORDER <n>"
// and the host acts on it, exactly as RPSPICK already does — one authority, so
// two machines cannot start two different duels.
// ─────────────────────────────────────────────────────────────────────────────
// Closes the OVERLAY. It does not touch the handover, and that separation is
// the point.
//
// This used to call mplobby::ClearNextDuel() as well, which made it unsafe to
// call from the one place a modal sub-state should always be closed — entry —
// because the handover is exactly what entry needs to survive in order to open
// the pick. Two lifetimes in one function: the overlay belongs to this visit to
// the room, the handover belongs to the match. Every call site had to know the
// difference (round 237's "NOT OrderClose() first" comment is that flaw showing,
// and round 242's lost duel-three pick is it costing a bug).
//
// Split, this is safe to call anywhere, so it can follow the rule RpsClose
// already follows: closed on ENTRY, not at each of the places that leave.
// Whoever genuinely wants the handover gone says so — LeaveRoom, through
// MatchClear, because the match is what it belongs to.
// ── A duel start that did not happen ────────────────────────────────────────
//
// One function, because it is one EVENT: a START that cannot be acted on, a
// LaunchDuel that refused, a deck that will not load. Every one of them leaves
// the same three things needing to be true — no roll on screen, no pick on
// screen, and no handover waiting to open another one — and the error line is
// the only thing the player should be looking at.
//
// It exists because those three used to be written out by hand at nine sites,
// and one of them going stale is not hypothetical: `OrderClose` dropping the
// handover was load-bearing for the guest's failed-START path, so the moment
// that responsibility moved (correctly) out of OrderClose, a guest whose deck
// would not load reopened the pick on the very next frame from the handover
// nobody had cleared, and sat on a black overlay for good — resending ORDER to
// a host that was already in a duel.
void ScreenLAN::AbortDuelStart() {
    RpsClose();
    OrderClose();
    mplobby::ClearNextDuel();   // there is no next duel to hand over to
    // The guest's START handler raises this BEFORE it checks whether it can
    // actually act on the line, and the footer is an if/else chain in which it
    // outranks the error — so a player whose deck would not load was told "THE
    // HOST STARTED THE DUEL" and never saw why nothing happened. It is reset
    // only on a fresh connection, so it sat there for the life of the room.
    start_recv_ = false;
    duel_start_failed_ = true;
}

void ScreenLAN::OrderClose() {
    order_open_      = false;
    order_launching_ = false;
    order_winner_  = -1;
    order_chooser_ = -1;
    order_duel_    = 0;
    order_sent_    = -1;
    order_pick_    = -1;
    order_resend_  = 0.0f;
    for (bool& r : order_ready_) r = false;
}

// Every seat that is actually occupied has reported back into the room. A
// spectator's slot is not occupied and is not waited on; a seat whose player
// walked away holds the match, which is correct — the alternative is starting a
// duel one of the duelists is not in, which is the bug this exists to close.
bool ScreenLAN::OrderAllHere() const {
    for (int i = 0; i < 4; ++i)
        if (roster_[i].occupied && !order_ready_[i]) return false;
    return true;
}

void ScreenLAN::OrderFrame(App& app, float sw, float sh) {
    if (!order_open_) return;

    // ── Its OWN window, exactly as rps::Render opens one ─────────────────────
    //
    // This drew to the foreground list and submitted its buttons with NO window
    // current. ImGui does not drop items in that state: it opens its implicit
    // fallback "Debug" window and puts them there — which is the panel Aimer saw in
    // the top-left corner — and that window is small and at the origin, so two
    // buttons placed at real screen coordinates landed outside its clip rect and
    // were never drawn or hoverable. Both of his symptoms, one cause: "a debug
    // thing pops up in the top left, also the ... Go First or Go Second option
    // buttons not popping up."
    //
    // RenderForfeitConfirm's comment describes the identical trap, and the fix is
    // the identical one: a full-screen transparent window, so every item is
    // inside a clip rect that covers the screen and nothing underneath can take
    // a click meant for this.
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##order_overlay", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();
    ImFont* fb = fonts::Body  ? fonts::Body  : ImGui::GetFont();
    auto GoldHi = [](float a) { return theme::U32(theme::HEX_DP_GOLD_HI, a); };
    auto Ink    = [](float a) { return theme::U32(theme::HEX_DP_INK,     a); };
    auto Muted  = [](float a) { return theme::U32(theme::HEX_DP_MUTED,   a); };

    dl->AddRectFilled(ImVec2(0, 0), ImVec2(sw, sh), IM_COL32(0, 0, 0, 175));

    const float pw = (sw < S(680.0f)) ? sw - S(40.0f) : S(680.0f);
    const float ph = (sh < S(330.0f)) ? sh - S(30.0f) : S(330.0f);
    const ImVec2 a((sw - pw) * 0.5f, (sh - ph) * 0.5f), b(a.x + pw, a.y + ph);
    ui::skin::DpPanel(dl, a, b);

    const float cx = (a.x + b.x) * 0.5f;
    float y = a.y + S(30.0f);

    // Names come from the roster, which is the only place either side is called
    // anything. A side with no name yet still gets a sentence.
    auto side_name = [&](int side) -> const char* {
        const int slot = (host_.duel_mode == 1) ? side * 2 : side;
        if (slot >= 0 && slot < 4 && roster_[slot].name[0]) return roster_[slot].name;
        return side == 0 ? "DUELIST 1" : "DUELIST 2";
    };

    // Which side this client is, needed by the title as well as the buttons.
    const int me_side = (host_.duel_mode == 1) ? (my_slot_ / 2)
                                               : ((my_slot_ == 1) ? 1 : 0);

    // ── Who took it ──────────────────────────────────────────────────────────
    {
        char t[96];
        // "DUEL 1 TO YOU" when it was this client. Names are not reliably
        // distinct — Aimer's screenshot reads "Aimer 0 - 1 Aimer", because both
        // seats were the same nickname — and a line naming the winner is useless
        // if you cannot tell which of the two it means.
        if (my_slot_ >= 0 && me_side == order_winner_)
            std::snprintf(t, sizeof(t), "DUEL %d TO YOU", order_duel_);
        else
            std::snprintf(t, sizeof(t), "DUEL %d TO %s", order_duel_,
                          side_name(order_winner_));
        const float tsz = S(22.0f);
        const float tw  = ui::skin::TrackedTextWidth(fh, tsz, t, S(4.0f));
        ui::skin::TrackedText(dl, fh, tsz, ImVec2(cx - tw * 0.5f, y), Ink(1.0f), t, S(4.0f));
        y += tsz + S(10.0f);

        // The score reads from THIS client outwards, always, for the same reason:
        // two identical nicknames make a name-on-both-ends score unreadable, and
        // this is the one line in the match a player checks at a glance. It also
        // matches the duel notice's own wording ("you 1, opponent 0").
        const mplobby::MatchInfo& m = mplobby::Match();
        const int opp_side = 1 - me_side;
        char sc[80];
        std::snprintf(sc, sizeof(sc), "YOU %d  -  %d OPPONENT",
                      m.wins[me_side], m.wins[opp_side]);
        const float ssz = S(13.0f);
        const float sw2 = ui::skin::TrackedTextWidth(fb, ssz, sc, S(2.4f));
        ui::skin::TrackedText(dl, fb, ssz, ImVec2(cx - sw2 * 0.5f, y), GoldHi(1.0f), sc, S(2.4f));
        y += ssz + S(18.0f);

        ImGui::SetCursorScreenPos(ImVec2(a.x + S(28.0f), y));
        ui::skin::DpRule(pw - S(56.0f));
        y += S(20.0f);
    }

    // ── The loser chooses ────────────────────────────────────────────────────
    // ONE decision per side, and the A seat makes it — exactly the rule the
    // roll already follows (RpsContestantOf returns -1 for a side's B seat, with
    // the comment "one hand and one decision per side").
    //
    // Without it BOTH members of a losing tag team got live GO FIRST / GO SECOND
    // buttons, because order_chooser_ is a SIDE. Whichever pick reached the host
    // last before every seat had reported in silently overwrote the other, so
    // which order duel two used depended on message timing. It also made the
    // status line wrong for the teammate who had not clicked: they went on being
    // asked to choose something that was already decided.
    //
    // RpsContestantOf answers "is this slot the one that speaks for its side" in
    // both modes at once, so the two decisions in this room cannot disagree about
    // who is speaking.
    const bool mine = (my_slot_ >= 0 && me_side == order_chooser_ &&
                       RpsContestantOf(my_slot_) >= 0);

    // ── A bot in the room ────────────────────────────────────────────────────
    // WindBot never comes back to the room on its own: it has no Next Duel
    // button and speaks none of the room's NEXT / ORDER lines, so the match sat
    // on "waiting for the other duelist" for ever after every duel. The host
    // answers for it: the bot is always back at once (while its link is up), and
    // when it lost and so chooses the order, it takes GO FIRST.
    if (lan::IsHost() && g_bot_slot >= 0 && g_bot_slot < 4 && net::bot::Active()) {
        if (net::bot::Connected()) order_ready_[g_bot_slot] = true;
        const int bot_side = (host_.duel_mode == 1) ? (g_bot_slot / 2)
                                                    : ((g_bot_slot == 1) ? 1 : 0);
        if (order_chooser_ == bot_side && order_pick_ < 0) order_pick_ = 0;
    }

    // Has the chooser answered? On the host that is order_pick_ (its own or a
    // guest's); on a guest it is the latch on its own send.
    const bool answered = lan::IsHost() ? (order_pick_ >= 0) : (order_sent_ >= 0);
    const bool all_here = OrderAllHere();

    {
        char line[128];
        // Launching outranks everything: this overlay is now just the thing
        // covering the room while the curtain closes, and on a guest that was
        // not the chooser the pick-status lines would otherwise still be asking
        // a question that has been answered.
        if (order_launching_)
            std::snprintf(line, sizeof(line), "STARTING THE NEXT DUEL...");
        // "waiting for the other duelist" is a HOST statement. order_ready_[] is
        // written only by the host's pump and by a client marking its own slot,
        // so a guest never hears another guest report in and OrderAllHere() is
        // structurally false for it forever. It was therefore telling the chooser
        // it was still waiting long after the host had everything it needed.
        else if (lan::IsHost() && answered && !all_here)
            std::snprintf(line, sizeof(line), "WAITING FOR THE OTHER DUELIST");
        else if (mine && !answered)
            std::snprintf(line, sizeof(line), "YOU LOST THE DUEL - CHOOSE THE ORDER");
        else if (answered)
            std::snprintf(line, sizeof(line), "STARTING THE NEXT DUEL...");
        else
            std::snprintf(line, sizeof(line), "%s IS CHOOSING THE ORDER",
                          side_name(order_chooser_));
        const float lsz = S(13.0f);
        const float lw  = ui::skin::TrackedTextWidth(fb, lsz, line, S(2.2f));
        ui::skin::TrackedText(dl, fb, lsz, ImVec2(cx - lw * 0.5f, y), Muted(1.0f), line, S(2.2f));
        // Moving dots after the line whenever this client is waiting on someone
        // else — the other duelist, or the chooser. Not while it is OUR choice,
        // and not once the duel is starting (that line carries its own).
        if (!order_launching_ && !(mine && !answered) &&
            !(answered && !(lan::IsHost() && !all_here)))
            WaitDots(dl, ImVec2(cx + lw * 0.5f + S(8.0f), y + lsz * 0.5f), S(2.4f),
                     theme::HEX_DP_GOLD_HI);
        y += lsz + S(20.0f);
    }

    int pick = -1;                       // 0 = go first, 1 = go second
    // The buttons stay up until they are answered, and go once they are — the
    // chooser may answer the instant they arrive and simply wait, which is what
    // Aimer asked for: "loser can still click first/second and wait for them".
    if (mine && !answered) {
        const float bw = S(180.0f), bh = ui::skin::DpButtonH(), gap = S(16.0f);
        const float bx = cx - (bw * 2.0f + gap) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(bx, y));
        if (ui::skin::DpButton("##ord_first", "GO FIRST", bw, bh, true))  pick = 0;
        ImGui::SetCursorScreenPos(ImVec2(bx + bw + gap, y));
        if (ui::skin::DpButton("##ord_second", "GO SECOND", bw, bh, false)) pick = 1;
    }

    // The window has to be closed on every road out of this function, launch
    // included: LaunchDuel below does not return here, and an unbalanced Begin is
    // an assert on the next frame.
    auto close_win = [&]() {
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    };

    if (pick >= 0) {
        if (lan::IsHost()) order_pick_ = pick;   // recorded; the launch decides when
        else               { order_sent_ = pick; order_resend_ = 0.0f; }
    }

    // ── A guest keeps saying it, until the duel starts ───────────────────────
    //
    // See order_resend_: the host is usually still on the duel screen when a
    // guest gets here, and that screen drops anything it does not recognise. So
    // this is repeated rather than announced once. The host takes both lines
    // idempotently, and the repeat stops the moment START arrives and closes
    // this overlay.
    if (!lan::IsHost() && !order_launching_) {
        order_resend_ -= ImGui::GetIO().DeltaTime;
        if (order_resend_ <= 0.0f) {
            order_resend_ = 0.4f;
            lan::SendMsg("NEXT");
            if (order_sent_ >= 0) {
                char m2[24]; std::snprintf(m2, sizeof(m2), "ORDER %d", order_sent_);
                lan::SendMsg(m2);
            }
        }
    }

    // ── The launch, and the only place it happens ────────────────────────────
    //
    // Two conditions, and BOTH are required: the chooser has answered, and every
    // occupied seat is back in the room. Before this the pick alone launched, so
    // a chooser who answered while the other player was still reading the score
    // sent them a START on a screen with no START handler — and they were left
    // in a duel that had already ended.
    //
    // Host only. One authority for starting a duel, as everywhere else.
    // !order_launching_ is load-bearing, not tidiness. The overlay now stays up
    // for the whole of the launch transition, and this function keeps running
    // every one of those frames with order_pick_ still set and every seat still
    // here — so without this gate it would call LaunchDuel again on each of
    // them, and LaunchDuel advances the match. A dozen frames of fade would have
    // walked duel 2 of a best-of-3 up to duel 14.
    if (lan::IsHost() && !order_launching_ && order_pick_ >= 0 && OrderAllHere()) {
        // The overlay is left standing on purpose: LaunchDuel raises
        // order_launching_ and the curtain closes over a screen that still shows
        // the pick, so the room never flashes back between two duels of a match
        // (round 240). OnEnter takes it down on the way back in.
        //
        // This used to say "NOT OrderClose() first, that clears the handover" —
        // true then, and the reason the handover was lost twice. OrderClose no
        // longer touches it; LaunchDuel reads it and clears it itself, which is
        // the only place that should.
        const int first = (order_pick_ == 0) ? order_chooser_ : (1 - order_chooser_);
        close_win();
        LaunchDuel(app, first);
        return;
    }

    // A guest leaves this overlay when the host's START arrives, which the
    // message pump above handles exactly as it does for the opening duel.
    close_win();
}

// ── The rock-paper-scissors roll ───────────────────────────────────────────────
//
// This is the whole of round 217's "the start game button isnt working".
//
// It used to be an inline block at the TAIL of Render — which the WAITING ROOM
// never reaches, because that branch ends with its own `ImGui::End(); return;`
// six hundred lines earlier. Only the browser fell through to it. So in the
// lobby, START DUEL did fire: it set rps_open_, broadcast the opening state, and
// then drew nothing whatsoever. The button looked dead, no roll ever appeared,
// and the duel could never launch because the Done phase was waiting on throws
// nobody was being offered. Both symptoms Aimer reported — a dead START and an RPS
// you cannot click — are that one missing call.
//
// ONE call site now, and it is the early-out at the top of Render: while a roll
// is running the lobby is not drawn at all, so there is no second exit for this
// to be forgotten at. It opens a full-screen window of its own after the
// background window has been closed, so it is the front-most window. The
// Settings panel is drawn later still (App::RenderCurrentScreen), so it stays
// reachable — a player mid-roll may still want the volume down.
void ScreenLAN::RpsFrame(App& app, float sw, float sh) {
    if (!rps_open_) return;

    // The host is the only clock. HostTick resolves Reveal into either a
    // winner or another round; nothing else advances a phase.
    if (lan::IsHost() && rps::HostTick(rps_, SDL_GetTicks())) {
        rps_arrived_ms_ = (uint32_t)(ImGui::GetTime() * 1000.0);
        RpsBroadcast();
    }

    const int me   = RpsContestantOf(my_slot_);
    // The SIDE, which is a different question in a Double room: a tag B seat
    // does not throw (no contestant index) but is still on a team, and the
    // verdict at the end of the roll is about its team.
    const int side = RpsSideOf(my_slot_);
    const int sa   = RpsSlotOf(0), sb = RpsSlotOf(1);
    const char* na = (sa >= 0 && roster_[sa].name[0]) ? roster_[sa].name : "DUELIST 1";
    const char* nb = (sb >= 0 && roster_[sb].name[0]) ? roster_[sb].name : "DUELIST 2";

    rps::Input in = rps::Render(rps_, me, side, host_.duel_mode == 1,
                                rps_arrived_ms_, na, nb, sw, sh);
    // DEV ONLY (KAIDAN_DEV_NET): throw, and pick going first on a win.
    if (devnet::On() && me >= 0 && me < 2 &&
        (uint32_t)(ImGui::GetTime() * 1000.0) - rps_arrived_ms_ > 600u) {
        if (rps_.phase == rps::Phase::Throwing && rps_.thrown[me] == rps::kNone &&
            rps_sent_throw_ == rps::kNone)
            in.thrown = (int)((SDL_GetTicks() / 13u + (uint32_t)my_slot_ * 5u + (uint32_t)rps_.round) % 3u);
        if (rps_.phase == rps::Phase::Choosing && rps_.winner == me && rps_sent_choice_ < 0)
            in.choice = 0;
    }

    // A throw or a choice takes the same road on both sides: the host feeds
    // its own straight into the machine, a guest sends it and waits to be
    // told.
    //
    // The rps_sent_* latches are GUEST-ONLY, and deliberately so. They stop a
    // second line going down the socket before the first broadcast comes
    // back, and they are cleared when a new phase arrives. The host has no
    // such window — HostThrow/HostChoice refuse anything out of phase or
    // already answered — and latching it there was in fact a bug: on a
    // stalemate the phase returns to Throwing, and a host latch cleared only
    // by an arriving broadcast is never cleared on the machine that SENDS
    // them, so the host could not throw again in round 2.
    if (in.thrown != rps::kNone && me >= 0) {
        if (lan::IsHost()) {
            if (rps::HostThrow(rps_, me, in.thrown, SDL_GetTicks())) {
                rps_arrived_ms_ = (uint32_t)(ImGui::GetTime() * 1000.0);
                RpsBroadcast();
            }
        } else if (rps_sent_throw_ == rps::kNone) {
            rps_sent_throw_ = in.thrown;
            char b[32]; std::snprintf(b, sizeof(b), "RPSTHROW %d", in.thrown);
            lan::SendMsg(b);
        }
    }
    if (in.choice >= 0 && me >= 0) {
        if (lan::IsHost()) {
            if (rps::HostChoice(rps_, me, in.choice, SDL_GetTicks())) {
                rps_arrived_ms_ = (uint32_t)(ImGui::GetTime() * 1000.0);
                RpsBroadcast();
            }
        } else if (rps_sent_choice_ < 0) {
            rps_sent_choice_ = in.choice;
            char b[32]; std::snprintf(b, sizeof(b), "RPSPICK %d", in.choice);
            lan::SendMsg(b);
        }
    }

    // Done: the verdict is on screen for a beat, then the host starts the
    // duel with it. The guests are not waiting on a message here — the duel
    // start is its own (START / START-TAG), and it arrives while their own
    // overlay is still showing who goes first.
    // 1200 ms was long enough to read as a second act: the verdict landed, then
    // the roll simply SAT there, and Aimer read the wait as the roll coming back
    // ("it should start up the duel, not show RPS again for a few frames"). The
    // curtain adds its own 200 ms over the same picture, so 800 here is still
    // very nearly a second of "X GOES FIRST" on screen — and the remote player,
    // who sees the verdict a round trip late, still gets most of it.
    if (rps_.phase == rps::Phase::Done && lan::IsHost() && !rps_launching_ &&
        SDL_GetTicks() - rps_.phase_ms > 800u) {
        // NOT RpsClose() first. Closing here dropped the roll on the same frame
        // the launch was queued, and the launch runs behind a curtain that takes
        // another 120-200 ms to come DOWN — so for those frames the lobby snapped
        // back into view between the verdict and the black. That is Aimer's
        // round-219 "the RPS goes away and instantly pops back up for some
        // frames": it is the LOBBY popping back, in the gap the curtain has not
        // closed yet.
        //
        // The roll stays on screen and the curtain closes over it. Whoever takes
        // the screen next tears it down: a successful launch leaves for the duel
        // and ScreenLAN::OnEnter calls RpsClose() on the way back in; a FAILED one
        // lifts the curtain onto this same screen, which the early-out at the top
        // of Render catches.
        rps_launching_ = true;
        LaunchDuel(app, rps_.first);
    }
}

} // namespace kaidan
