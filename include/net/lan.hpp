#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// net/lan.hpp  —  Minimal LAN session: host discovery + TCP connect + lobby.
//
// No game logic. A host opens a TCP listener and answers UDP discovery queries;
// a client broadcasts a query, lists the hosts that reply (by port), and can
// TCP-connect to one. Two peers connected == a lobby. All sockets are
// non-blocking and pumped from Update() once per frame (no threads), so it never
// blocks the UI and never races with ImGui.
// ─────────────────────────────────────────────────────────────────────────────
#include <string>
#include <vector>
#include <cstdint>
#include <cstddef>   // size_t — PendingMsgCount

namespace kaidan::net::lan {

enum class State { Idle, Hosting, Connecting, Connected, Error };

struct HostInfo {
    std::string ip;          // dotted IPv4 of the host
    uint16_t    port = 0;    // host's TCP game port
    std::string name;        // host's chosen nickname (shown in the list)

    // ── What the host advertises ABOUT the room ──────────────────────────────
    // Empty / zero means "the host did not say", which is what an older reply
    // that carries only ip/port/name leaves them as. A browser showing these
    // must treat unknown as unknown rather than inventing a default that looks
    // like a fact — the LAN screen ignores them entirely and is unaffected.
    bool        tag      = false;   // Double / tag duel
    std::string banlist;            // "TCG" / "OCG" / "CUSTOM" / "NA"
    std::string region;             // free text; see ui/host_dialog Regions()
    int         players  = 0;
    int         capacity = 0;
    bool        locked   = false;   // password required
};

// Host a game on `port` advertising `name`: open a TCP listener and start
// answering LAN discovery queries so searchers can find this machine. Returns
// false on socket failure.
bool StartHosting(uint16_t port, const std::string& name);

// What this client says about the room it is hosting, beyond its name and port.
// The discovery responder reads it on EVERY reply, so changing it is visible to
// the next search without restarting the host — a player count that moves as
// people join needs no reconnection.
//
// Optional. A host that never calls this still advertises normally; the fields
// simply arrive empty and a browser shows them as unknown.
struct Advert {
    bool        tag      = false;
    std::string banlist;            // "TCG" / "OCG" / "CUSTOM" / "NA"
    std::string region;
    int         players  = 1;
    int         capacity = 2;
    bool        locked   = false;
};
void SetAdvert(const Advert& a);

// Broadcast a discovery query and collect host replies for a short window.
// Results accumulate in Discovered(); call again to refresh.
//
// Searching while HOSTING is allowed: the query uses its own socket, separate
// from the responder's, so a player who has opened a room still sees everyone
// else's. Replies from this client's own host are filtered out by session id
// rather than by address, so two rooms that happen to share a port on different
// machines are still both listed.
void StartSearch();
bool IsSearching();
const std::vector<HostInfo>& Discovered();

// Connect to a host (from the list or typed in). Non-blocking; watch State().
bool Join(const std::string& ip, uint16_t port);

// Tear everything down — back to Idle.
void Stop();

// Pump the sockets. MUST be called once per frame while the LAN screen is up.
void Update();

State              GetState();
const std::string& StatusText();   // human-readable status / error line
const HostInfo&    Peer();         // the connected peer (valid when Connected)
uint16_t           HostPort();     // our listening port while hosting
bool               IsHost();       // true if we are the host side of the lobby
std::string        LocalIP();      // best-guess local IPv4, for display

// ── Lobby messaging ──────────────────────────────────────────────────────────
// Framed text transport over the peer connection. The lobby protocol (player
// names, ready flags, kick, start) is built on top of these by the LAN screen.
void SendMsg(const std::string& line);   // send one newline-framed line to the peer
bool NextMsg(std::string& out);          // pop next received line; false if none
void KickPeer();                         // host: drop the guest, resume hosting

// ── Reading the queue without draining it ────────────────────────────────────
//
// For the one caller that has to know what is COMING before it is willing to act
// on it: the duel screen, on a guest, holds the whole opening deal queued behind
// the entry curtain so the player watches it happen rather than arriving at a
// board that dealt itself. That hold is the right behaviour and is staying — but
// it also meant the card ids in those messages did not exist on this machine
// until the curtain was already down, so every card in the opening hand asked
// for its art at the moment it was drawn and showed as a grey plate until the
// decode landed.
//
// Peeking lets the art be warmed from messages that have NOT been consumed yet.
// Index 0 is what the next NextMsg would return; PeekMsg returns nullptr past
// the end. The pointer is valid until the next call into this module, which for
// a caller that reads it inside one frame is always.
size_t      PendingMsgCount();
const char* PeekMsg(size_t i);

// ── Is the duel partner still reachable? ─────────────────────────────────────
//
// One question, asked the same way whichever transport and whichever side. A
// duel needs somebody on the other end of it, and when that somebody vanishes —
// the host quit, the room closed, a cable came out — NOTHING sends a goodbye.
// The link itself is the message, and until this existed the remaining player
// simply sat in a duel that had stopped moving.
//
//   host  : at least one guest is still connected
//   guest : the connection (or the relay) is still up
//
// False while no duel transport is running at all, so callers must only ask it
// once they know they are in a net duel (engine::GetNetRole() != 0).
bool DuelLinkUp();

// ── Multi-peer transport (for 2v2 tag duels) ─────────────────────────────────
// The single-peer API above is a strict 1v1 host↔guest link. Tag duels need the
// host to hold up to 3 guest connections at once (4 players total, or 3 players +
// a non-playing host referee). This parallel API is additive: 1v1 keeps using the
// functions above unchanged; tag mode uses the ones below.
//
// A "slot" is a stable guest index in [0, kMaxGuests). The host assigns it on
// accept and never reuses it for a different live connection during a session.
// The host is NOT a slot here — host↔self needs no socket — so a 2v2 game with a
// playing host uses 3 guest slots, and a referee host uses up to 4.
constexpr int kMaxGuests = 4;

// Host: begin accepting up to kMaxGuests connections (instead of stopping after
// one). Advertising stays on until the host explicitly locks the lobby. Safe to
// call in place of StartHosting when you intend a multi-peer session.
bool StartHostingMulti(uint16_t port, const std::string& name);

// Host: how many guests are currently connected, and whether a given slot is live.
int  GuestCount();
bool GuestConnected(int slot);
const HostInfo& GuestInfo(int slot);     // ip/name for a connected slot

// Host: stop accepting new connections (e.g. once the lobby is full / locked) or
// resume. Advertising follows the same flag.
void SetLobbyOpen(bool open);
bool IsLobbyOpen();

// True when THIS client is a host running the multi-peer transport.
//
// The one predicate every "which API do I use" branch should ask. Callers used
// to test `engine::IsTagDuel() && IsHost()` instead, which happened to mean the
// same thing only while Double was the sole user of the multi transport — the
// moment a Single room hosts on it (so that it can hold spectators), that test
// sends a 1v1 host down the single-peer path and its messages into a socket that
// is not there.
bool IsMultiHost();

// Send to the peer, whichever transport this host is actually running.
//
// A host has ONE outbound "tell the other side" operation and two ways to
// perform it, and every call site that picks between them by hand is a call site
// that can pick wrong. Guests are unaffected — they have exactly one connection
// either way — so this is a no-op wrapper for them.
void HostSend(const std::string& line);

// Host: send to one slot, or to every connected guest.
void SendTo(int slot, const std::string& line);
void Broadcast(const std::string& line);

// Host: pop the next inbound message tagged with its source slot. Guest: use the
// single-peer NextMsg (there's only the host to talk to). Returns false if none.
bool NextFrom(int& slot, std::string& out);

// Host: drop one guest slot (frees it for a new join if the lobby is open).
void KickGuest(int slot);
// Guest: true once after the host has done that to us. By then we have left the room.
bool TakeKicked();

// ── Relay transport (internet play) ──────────────────────────────────────────
//
// A THIRD mode beside the single-peer and multi-peer LAN paths above, and the
// one Multiplayer uses. Everything on this side of the socket is unchanged: a
// relay host still addresses guests by SLOT with SendTo/Broadcast and still
// reads them with NextFrom, a relay guest still uses SendMsg/NextMsg, and the
// synthetic __JOIN__ / __LEFT__ notices arrive exactly as they do on LAN. Only
// the wire underneath is different, which is why screen_lan's waiting room did
// not have to change at all.
//
// WHY A RELAY AND NOT DISCOVERY. UDP broadcast does not leave the subnet, so LAN
// discovery can only ever find rooms on your own network — the Multiplayer
// browser was running on it as a stand-in, and every "room" it listed was a LAN
// room wearing an internet browser's clothes. And a host behind a home router
// cannot accept an inbound connection at all without port forwarding. Both sides
// dialling OUT to one server removes both problems at once.
//
// The server knows no Yu-Gi-Oh: the host still runs the rules core and still
// relays its M / R / Q messages itself. The relay only decides who a line
// reaches.

// One room as the server lists it. `id` is the room's IDENTITY — short, server
// assigned, and stable for the room's life. Rooms no longer have an ip+port a
// client could key on, because every client is dialling the same address.
struct RelayRoom {
    std::string id;
    std::string name;
    std::string host;        // the host's nickname
    std::string banlist;
    std::string region;
    bool        tag      = false;
    bool        locked   = false;   // password required
    int         players  = 0;
    int         capacity = 2;
};

// Dial the relay. Accepts a hostname or an IPv4 literal — use a hostname when
// there is one, so the address the game ships with survives the server moving.
// Non-blocking: watch RelayOnline().
bool RelayConnect(const std::string& host, uint16_t port, const std::string& nick);
bool RelayOnline();                       // handshake finished, ready for verbs
bool IsRelay();                           // this client is on the relay at all
void RelayDisconnect();

// Change the name this client is known by, without dropping the connection.
// The server takes a fresh #HELLO as a rename, so a nickname edited on the
// browser is the name the next room listing shows — no reconnect, no lost room.
void RelaySetNick(const std::string& nick);

// Ask for the listing. Rows land in RelayRooms(); RelayListSerial() changes when
// a fresh one arrives, which is how a browser knows to rebuild without polling
// the vector's contents.
void RelayRequestList();
const std::vector<RelayRoom>& RelayRooms();
uint32_t RelayListSerial();

// Open a room. On success the server answers with its id, IsHost() becomes true
// and GetState() reports Hosting — so the waiting room opens exactly as it does
// for a LAN host. An empty password means an open room.
bool RelayHost(int capacity, bool tag, const std::string& banlist,
               const std::string& region, const std::string& password,
               const std::string& room_name);
const std::string& RelayRoomId();         // our room's id, empty if not hosting

// Update our room's listing entry (player count, rules). Cheap and idempotent —
// the relay only forwards it to browsers.
void RelayAdvert(const Advert& a);

// Join a room by id. Pass the password for a locked room; wrong or missing gets
// an error into StatusText() and no join.
bool RelayJoin(const std::string& room_id, const std::string& password);

// Leave the room but stay connected to the relay (so the browser still lists).
// A HOST leaving closes the room and its guests are told why.
void RelayLeave();

} // namespace kaidan::net::lan
