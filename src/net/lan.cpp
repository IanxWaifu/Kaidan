// ─────────────────────────────────────────────────────────────────────────────
// net/lan.cpp  —  LAN discovery (UDP broadcast) + TCP connect + lobby.
// ─────────────────────────────────────────────────────────────────────────────
#include "net/lan.hpp"

#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <thread>    // Stop() gives a queued goodbye a few milliseconds to leave
#include <deque>

// ── Platform sockets ─────────────────────────────────────────────────────────
#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  typedef SOCKET sock_t;
  #define KS_INVALID   INVALID_SOCKET
  #define KS_CLOSE(s)  ::closesocket(s)
  static bool ks_would_block() { return WSAGetLastError() == WSAEWOULDBLOCK; }
  static bool ks_in_progress() { int e = WSAGetLastError();
      return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEALREADY; }
#else
  #include <sys/socket.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <netdb.h>          // getaddrinfo — the relay accepts a HOSTNAME
  #include <unistd.h>
  #include <fcntl.h>
  #include <errno.h>
  typedef int sock_t;
  #define KS_INVALID   (-1)
  #define KS_CLOSE(s)  ::close(s)
  static bool ks_would_block() { return errno == EWOULDBLOCK || errno == EAGAIN; }
  static bool ks_in_progress() { return errno == EINPROGRESS || errno == EALREADY
                                     || errno == EWOULDBLOCK; }
#endif

namespace kaidan::net::lan {
namespace {

constexpr uint16_t  kDiscoveryPort = 7920;          // UDP discovery rendezvous
const char* const   kQuery   = "KAIDAN_DISCOVER";   // client -> hosts
const char* const   kReplyHdr= "KAIDAN_HOST";       // host -> client ("KAIDAN_HOST <port>")
// ── Reply v2 ─────────────────────────────────────────────────────────────────
// v1 is "KAIDAN_HOST <port> <name...>", where the name runs to end of line — so
// there is nowhere to append a field without corrupting a name that has spaces
// in it. v2 is a separate header with TAB-separated key=value pairs after the
// port, which gives every field a home and keeps the name safe from spaces:
//
//   KAIDAN_HOST2 <port>\tn=<name>\tm=<0|1>\tb=<TCG|OCG|CUSTOM|NA>\tr=<region>
//                       \tp=<players>\tc=<capacity>\tk=<0|1>\ts=<session>
//
// Hosts send v2 only. The parser still accepts v1, so a build that predates this
// is discoverable by a build that does not — the reverse is not true, and does
// not need to be: both ends of a duel ship together.
const char* const   kReplyHdr2 = "KAIDAN_HOST2";
constexpr double     kSearchSecs = 2.0;             // how long Search() listens

State        g_state   = State::Idle;
std::string  g_status  = "Idle";
sock_t       g_listen  = KS_INVALID;   // hosting: TCP listener
sock_t       g_udp     = KS_INVALID;   // discovery RESPONDER (host side)
// The QUERY socket, separate from the responder above.
//
// These used to be one socket, which is why StartSearch() bailed out whenever
// the client was hosting: searching would have closed the socket the host was
// advertising on. That was invisible on the LAN screen (you host OR you browse)
// and wrong the moment the Multiplayer browser wanted to show your own room
// alongside everyone else's — creating a room emptied the list.
sock_t       g_qudp    = KS_INVALID;
sock_t       g_conn    = KS_INVALID;   // the connected peer socket (lobby)
uint16_t     g_hostPort= 0;
std::string  g_hostName= "Player";
bool         g_isHost  = false;
bool         g_searching = false;
double       g_searchEnd = 0.0;
Advert       g_advert{};
// Identifies THIS host across a search, so a client that is hosting can drop its
// own reply out of its own results. Matching on ip+port instead would also hide
// a genuine second room that happened to pick the same port on another machine —
// rare, but the kind of rare that is impossible to debug from a screenshot.
uint32_t     g_session = 0;
HostInfo     g_peer{};
std::vector<HostInfo> g_found;
std::string  g_rxbuf;                      // partial inbound bytes (lobby)
// Longest line a direct (LAN) peer may send. Duel buffers travel as hex and the
// relay already caps its lines at 256 KB; this is four times that.
constexpr size_t kMaxLineBytes = 1024 * 1024;
// Completed lines waiting to be read. Real duel traffic is a handful a frame;
// a peer that streams short lines faster than the game reads them is flooding,
// and is dropped rather than allowed to grow memory without limit.
constexpr size_t kMaxQueuedLines = 20000;
// Bytes read from one socket per pump call, so a flood cannot stall a frame.
constexpr size_t kMaxBytesPerPump = 4u * 1024u * 1024u;
std::deque<std::string> g_msgq;            // completed inbound lines, FIFO

// ── Multi-peer (tag-duel) host state ─────────────────────────────────────────
// Each guest connection is a slot with its own socket, inbound byte buffer, and
// completed-line queue. g_multi marks that the host is running the multi-peer
// accept loop rather than the single-peer one. The client side does not use any
// of this — a guest still has just one connection (g_conn) to the host.
struct GuestConn {
    sock_t       sock = KS_INVALID;
    std::string  rxbuf;
    HostInfo     info{};
    bool         live = false;
};
bool                    g_multi = false;         // host is in multi-peer mode
bool                    g_lobbyOpen = true;      // host still accepting joins
GuestConn               g_guests[kMaxGuests];
std::deque<std::pair<int,std::string>> g_multiq; // (slot, line) inbound FIFO

// ── Relay transport state ────────────────────────────────────────────────────
//
// Its own socket and buffers rather than borrowing g_conn, so none of the LAN
// paths above change shape. What it DOES borrow, deliberately, are the two
// inbound queues: a decoded "#FROM 2 RDY 1" is pushed into g_multiq exactly as
// the multi-peer accept loop would push it, and a "#MSG ..." into g_msgq exactly
// as a guest's socket read would. That is what lets NextFrom() and NextMsg() —
// and therefore the whole waiting room, roster, deck handshake and duel relay
// above them — work on the relay without a single line of change.
bool         g_relay       = false;      // on the relay transport at all
bool         g_relayReady  = false;      // handshake done, verbs accepted
sock_t       g_relaySock   = KS_INVALID;
std::string  g_relayRx;                  // partial inbound bytes
std::string  g_relayTx;                  // pending outbound bytes (see FlushRelay)
std::string  g_relayNick   = "Player";
std::string  g_relayRoomId;              // our room, while hosting or joined
int          g_relaySlot   = -1;         // our guest slot, or -1 while hosting
std::vector<RelayRoom> g_relayRooms;
uint32_t     g_relayListSerial = 0;
bool         g_relayGuestLive[kMaxGuests] = {};
std::string  g_relayGuestName[kMaxGuests];
bool         g_relayKicked[kMaxGuests] = {};      // kicked, but the server has not said they are gone yet
bool         g_wasKicked   = false;      // a host kicked us, see TakeKicked
constexpr const char* kKickedText = "The host removed you from the room.";

double Now() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Defined far below with the rest of the relay transport. Declared here because
// Stop() has to push whatever is still queued BEFORE it closes the socket — see
// the note there.
void FlushRelay();

bool EnsureWSA() {
#ifdef _WIN32
    static bool done = false;
    if (!done) {
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return false;
        done = true;
    }
#endif
    return true;
}

void SetNonBlocking(sock_t s) {
#ifdef _WIN32
    u_long m = 1; ioctlsocket(s, FIONBIO, &m);
#else
    int f = fcntl(s, F_GETFL, 0); fcntl(s, F_SETFL, f | O_NONBLOCK);
#endif
}

void CloseSock(sock_t& s) { if (s != KS_INVALID) { KS_CLOSE(s); s = KS_INVALID; } }

// A per-host id for this run, used only to recognise our own discovery reply.
// Not a security token and not persisted: it has to survive one search window,
// and two clients drawing the same number would at worst hide one room from one
// browser until the next refresh. Seeded from the clock and a counter so two
// hosts started in the same millisecond on one machine still differ.
uint32_t NewSession() {
    static uint32_t bump = 0;
    const uint64_t t = (uint64_t)(Now() * 1000.0);
    return (uint32_t)(t * 2654435761u) ^ (++bump * 40503u) ^ 0x9E3779B9u;
}

// HostInfo grew fields with defaults, so the three-element aggregate inits this
// file used everywhere started warning about the members they leave out. A named
// builder says what is being set instead of relying on position, and a field
// added later needs no edit at any of these call sites.
HostInfo MakeHost(const std::string& ip, uint16_t port, const std::string& name) {
    HostInfo h; h.ip = ip; h.port = port; h.name = name; return h;
}

void AddFound(const HostInfo& h) {
    // Replace in place on a repeat reply rather than appending: a host answers
    // every query it hears, and a search that broadcast twice would otherwise
    // list the same room twice.
    for (auto& e : g_found)
        if (e.ip == h.ip && e.port == h.port) { e = h; return; }
    g_found.push_back(h);
}

} // anonymous namespace

std::string LocalIP() {
    // Connect a UDP socket toward a public address (no packets are actually sent)
    // and read back the local interface address the OS would route through.
    if (!EnsureWSA()) return "127.0.0.1";
    sock_t s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == KS_INVALID) return "127.0.0.1";
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = htons(53);
    inet_pton(AF_INET, "8.8.8.8", &to.sin_addr);
    std::string ip = "127.0.0.1";
    if (connect(s, (sockaddr*)&to, sizeof(to)) == 0) {
        sockaddr_in local{};
#ifdef _WIN32
        int len = sizeof(local);
#else
        socklen_t len = sizeof(local);
#endif
        if (getsockname(s, (sockaddr*)&local, &len) == 0) {
            char buf[64] = {0};
            inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf));
            ip = buf;
        }
    }
    CloseSock(s);
    return ip;
}

namespace {
// Open the TCP listener + UDP discovery responder on `port`. Returns false on
// hard failure (listener couldn't bind/listen). UDP is best-effort.
bool OpenHostSockets(uint16_t port) {
    g_listen = socket(AF_INET, SOCK_STREAM, 0);
    if (g_listen == KS_INVALID) { g_status = "Could not create socket"; return false; }
    int yes = 1;
    setsockopt(g_listen, SOL_SOCKET, SO_REUSEADDR, (char*)&yes, sizeof(yes));
    sockaddr_in addr{}; addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY); addr.sin_port = htons(port);
    if (bind(g_listen, (sockaddr*)&addr, sizeof(addr)) != 0) {
        g_status = "Port " + std::to_string(port) + " is already in use";
        CloseSock(g_listen); return false;
    }
    if (listen(g_listen, 8) != 0) {   // backlog >1 so several guests can join at once
        g_status = "Could not listen on port"; CloseSock(g_listen); return false;
    }
    SetNonBlocking(g_listen);

    g_udp = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_udp != KS_INVALID) {
        setsockopt(g_udp, SOL_SOCKET, SO_REUSEADDR, (char*)&yes, sizeof(yes));
        int bc = 1; setsockopt(g_udp, SOL_SOCKET, SO_BROADCAST, (char*)&bc, sizeof(bc));
        sockaddr_in da{}; da.sin_family = AF_INET;
        da.sin_addr.s_addr = htonl(INADDR_ANY); da.sin_port = htons(kDiscoveryPort);
        bind(g_udp, (sockaddr*)&da, sizeof(da));   // ok if it fails; just no auto-discovery
        SetNonBlocking(g_udp);
    }
    return true;
}

} // anonymous namespace

bool StartHosting(uint16_t port, const std::string& name) {
    Stop();
    g_hostName = name.empty() ? std::string("Player") : name;
    if (!EnsureWSA()) { g_status = "Network init failed"; g_state = State::Error; return false; }

    if (!OpenHostSockets(port)) { g_state = State::Error; return false; }

    g_hostPort = port; g_isHost = true; g_state = State::Hosting;
    g_session  = NewSession();
    g_status = "Hosting on port " + std::to_string(port) + " - waiting for a player...";
    return true;
}

void StartSearch() {
    // Hosting is NO LONGER a reason to refuse. The query has its own socket now,
    // so opening a room and browsing for others are independent; only an active
    // connection is excluded, and that is because a client in a lobby has left
    // the browser behind.
    if (g_state == State::Connected || g_state == State::Connecting) return;
    if (!EnsureWSA()) { g_status = "Network init failed"; g_state = State::Error; return; }

    CloseSock(g_qudp);
    g_found.clear();
    g_qudp = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_qudp == KS_INVALID) { g_status = "Could not create socket"; g_state = State::Error; return; }
    int bc = 1; setsockopt(g_qudp, SOL_SOCKET, SO_BROADCAST, (char*)&bc, sizeof(bc));
    SetNonBlocking(g_qudp);

    sockaddr_in b{}; b.sin_family = AF_INET;
    b.sin_addr.s_addr = htonl(INADDR_BROADCAST); b.sin_port = htons(kDiscoveryPort);
    sendto(g_qudp, kQuery, (int)std::strlen(kQuery), 0, (sockaddr*)&b, sizeof(b));

    g_searching = true; g_searchEnd = Now() + kSearchSecs;
    // Don't overwrite a host's status line with a browser message — it is the
    // line the LAN screen shows to say the room is up and waiting.
    if (g_state != State::Hosting) g_status = "Searching for LAN games...";
}

void SetAdvert(const Advert& a) { g_advert = a; }

bool IsSearching() { return g_searching; }
const std::vector<HostInfo>& Discovered() { return g_found; }

bool Join(const std::string& ip, uint16_t port) {
    Stop();
    if (!EnsureWSA()) { g_status = "Network init failed"; g_state = State::Error; return false; }
    g_conn = socket(AF_INET, SOCK_STREAM, 0);
    if (g_conn == KS_INVALID) { g_status = "Could not create socket"; g_state = State::Error; return false; }
    SetNonBlocking(g_conn);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &a.sin_addr) != 1) {
        g_status = "Invalid IP address"; CloseSock(g_conn); g_state = State::Error; return false;
    }
    int r = connect(g_conn, (sockaddr*)&a, sizeof(a));
    if (r != 0 && !ks_in_progress()) {
        g_status = "Could not reach host"; CloseSock(g_conn); g_state = State::Error; return false;
    }
    g_peer = MakeHost(ip, port, ""); g_isHost = false; g_state = State::Connecting;
    g_status = "Connecting to " + ip + ":" + std::to_string(port) + "...";
    return true;
}

void Stop() {
    CloseSock(g_listen);
    CloseSock(g_udp);
    CloseSock(g_qudp);
    CloseSock(g_conn);
    // Multi-peer (tag) cleanup: close any guest sockets and reset the mode. Done
    // inline (not via FreeGuest, which is defined later) so ordering stays simple.
    for (int i = 0; i < kMaxGuests; ++i) {
        if (g_guests[i].sock != KS_INVALID) CloseSock(g_guests[i].sock);
        g_guests[i].sock = KS_INVALID;
        g_guests[i].rxbuf.clear();
        g_guests[i].info = HostInfo{};
        g_guests[i].live = false;
    }
    // ── Push what is queued before the door shuts ────────────────────────────
    //
    // The relay's outbound is BUFFERED: Broadcast/SendMsg append to g_relayTx and
    // PumpRelay writes it on the next Update(). Stop() ran before that next
    // Update, so anything queued in the same breath as the teardown was closed
    // over and then cleared below — it never left the machine.
    //
    // Which is Aimer's "when the host forfeits the connected players arent booted
    // out of the room". The forfeit path deliberately sends "FF <name>" and THEN
    // tears down (its own comment says "TELL THE ROOM FIRST"), and on a LAN that
    // works, because SendTo writes to each guest socket directly. On the relay
    // the line went into a buffer that Stop() threw away, so the guests were
    // never told anything and sat in a duel nobody was playing.
    //
    // Bounded, and non-blocking throughout: a few passes with a breath between
    // them is enough for a one-line message, and a server that cannot take it in
    // ~30 ms is a server this client is leaving anyway.
    for (int i = 0; i < 6 && !g_relayTx.empty() && g_relaySock != KS_INVALID; ++i) {
        FlushRelay();
        if (g_relayTx.empty()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    // The relay, if we were on it. Closing the socket is what tells the server
    // to shut our room and tell its guests — there is no goodbye verb to miss.
    CloseSock(g_relaySock);
    g_relay = false; g_relayReady = false;
    g_relayRx.clear(); g_relayTx.clear();
    g_relayRoomId.clear(); g_relaySlot = -1;
    g_relayRooms.clear();
    for (int i = 0; i < kMaxGuests; ++i) { g_relayGuestLive[i] = g_relayKicked[i] = false; g_relayGuestName[i].clear(); }

    g_multiq.clear(); g_multi = false; g_lobbyOpen = true;
    g_searching = false; g_isHost = false;
    g_session = 0; g_advert = Advert{};
    g_hostPort = 0; g_peer = HostInfo{};
    g_rxbuf.clear(); g_msgq.clear();
    if (g_state != State::Error) { g_state = State::Idle; g_status = "Idle"; }
}

namespace {

// Host side: answer any discovery queries sitting in the UDP socket.
void PumpDiscoveryResponder() {
    if (g_udp == KS_INVALID) return;
    char buf[256]; sockaddr_in from{};
#ifdef _WIN32
    int fl = sizeof(from);
#else
    socklen_t fl = sizeof(from);
#endif
    for (;;) {
        int n = recvfrom(g_udp, buf, sizeof(buf) - 1, 0, (sockaddr*)&from, &fl);
        if (n <= 0) break;
        buf[n] = 0;
        if (std::strncmp(buf, kQuery, std::strlen(kQuery)) == 0) {
            // Tabs separate the fields, so a name containing spaces stays one
            // field. A name containing a TAB would not — so it is stripped here
            // rather than trusted, because the alternative is a malformed reply
            // that the parser reads as a room with the wrong capacity.
            std::string safe = g_hostName;
            for (char& c : safe) if (c == '\t' || c == '\n' || c == '\r') c = ' ';

            char reply[512];
            std::snprintf(reply, sizeof(reply),
                          "%s %u\tn=%s\tm=%d\tb=%s\tr=%s\tp=%d\tc=%d\tk=%d\ts=%u",
                          kReplyHdr2, (unsigned)g_hostPort, safe.c_str(),
                          g_advert.tag ? 1 : 0,
                          g_advert.banlist.empty() ? "" : g_advert.banlist.c_str(),
                          g_advert.region.empty()  ? "" : g_advert.region.c_str(),
                          g_advert.players, g_advert.capacity,
                          g_advert.locked ? 1 : 0,
                          (unsigned)g_session);
            sendto(g_udp, reply, (int)std::strlen(reply), 0, (sockaddr*)&from, fl);
        }
    }
}

// Client side: drain discovery replies into g_found.
void PumpSearchReplies() {
    if (g_qudp == KS_INVALID) return;
    char buf[512]; sockaddr_in from{};
#ifdef _WIN32
    int fl = sizeof(from);
#else
    socklen_t fl = sizeof(from);
#endif
    for (;;) {
        int n = recvfrom(g_qudp, buf, sizeof(buf) - 1, 0, (sockaddr*)&from, &fl);
        if (n <= 0) break;
        buf[n] = 0;

        char ip[64] = {0};
        inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));

        // v2 FIRST: "KAIDAN_HOST2" starts with "KAIDAN_HOST", so testing v1
        // first would match every v2 reply and parse the whole field list as a
        // host name.
        if (std::strncmp(buf, kReplyHdr2, std::strlen(kReplyHdr2)) == 0) {
            const char* p = buf + std::strlen(kReplyHdr2);
            while (*p == ' ') ++p;
            const unsigned port = (unsigned)std::atoi(p);
            if (port == 0 || port > 65535) continue;

            HostInfo h;
            h.ip = ip; h.port = (uint16_t)port; h.name = "Player";
            uint32_t session = 0;

            const char* t = std::strchr(p, '\t');
            while (t) {
                ++t;                                   // past the tab
                const char* end = std::strchr(t, '\t');
                const std::string field = end ? std::string(t, (size_t)(end - t))
                                              : std::string(t);
                t = end;
                if (field.size() < 2 || field[1] != '=') continue;
                const std::string v = field.substr(2);
                switch (field[0]) {
                    case 'n': if (!v.empty()) h.name = v;        break;
                    case 'm': h.tag      = (std::atoi(v.c_str()) != 0); break;
                    case 'b': h.banlist  = v;                    break;
                    case 'r': h.region   = v;                    break;
                    case 'p': h.players  = std::atoi(v.c_str()); break;
                    case 'c': h.capacity = std::atoi(v.c_str()); break;
                    case 'k': h.locked   = (std::atoi(v.c_str()) != 0); break;
                    case 's': session    = (uint32_t)std::strtoul(v.c_str(), nullptr, 10); break;
                    default: break;                    // unknown key: ignore, not an error
                }
            }
            // Our own room, heard back from our own responder. Dropped by SESSION
            // and not by address, so a different machine hosting on the same port
            // is still listed.
            if (g_isHost && session != 0 && session == g_session) continue;
            AddFound(h);
            continue;
        }

        if (std::strncmp(buf, kReplyHdr, std::strlen(kReplyHdr)) == 0) {
            // v1: "KAIDAN_HOST <port> <name...>" — no room detail, so every
            // advertised field stays at its "the host did not say" default.
            const char* p = buf + std::strlen(kReplyHdr);
            while (*p == ' ') ++p;
            const unsigned port = (unsigned)std::atoi(p);
            while (*p && *p != ' ') ++p;     // skip the port digits
            while (*p == ' ') ++p;           // to the name
            HostInfo h;
            h.ip = ip; h.port = (uint16_t)port;
            h.name = (*p) ? std::string(p) : std::string("Player");
            if (port > 0 && port <= 65535) AddFound(h);
        }
    }
}

// Non-blocking connect completion check.
void PumpConnecting() {
    fd_set wf; FD_ZERO(&wf); FD_SET(g_conn, &wf);
    fd_set ef; FD_ZERO(&ef); FD_SET(g_conn, &ef);
    timeval tv{ 0, 0 };
    int r = select((int)g_conn + 1, nullptr, &wf, &ef, &tv);
    if (r <= 0) return;                       // still pending
    int err = 0;
#ifdef _WIN32
    int len = sizeof(err);
#else
    socklen_t len = sizeof(err);
#endif
    getsockopt(g_conn, SOL_SOCKET, SO_ERROR, (char*)&err, &len);
    if (FD_ISSET(g_conn, &ef) || err != 0) {
        g_status = "Connection failed"; CloseSock(g_conn); g_state = State::Error; return;
    }
    if (FD_ISSET(g_conn, &wf)) {
        g_rxbuf.clear(); g_msgq.clear();
        g_state = State::Connected;
        g_status = "Connected to " + g_peer.ip + " - in lobby.";
    }
}

// Peer dropped (left, kicked, or error). Host returns to waiting (re-opens its
// listener so a new player can join); guest goes back to Idle.
void PeerGone(const char* why) {
    CloseSock(g_conn);
    g_rxbuf.clear(); g_msgq.clear();
    if (g_isHost) {
        g_peer = MakeHost("", g_hostPort, "");
        if (OpenHostSockets(g_hostPort)) {
            g_state = State::Hosting;
            g_status = std::string(why) + " Waiting for a player...";
        } else {
            g_state = State::Error;            // status set by OpenHostSockets
        }
    } else {
        g_peer = HostInfo{};
        g_state = State::Idle;
        g_status = why;
    }
}

// Lobby: drain inbound bytes into newline-framed messages (g_msgq) and detect
// disconnects. The lobby protocol itself (names/ready/kick/start) lives in the
// LAN screen; this layer is just framed transport.
void PumpConnected() {
    char b[1024];
    size_t pumped = 0;
    for (;;) {
        if (pumped > kMaxBytesPerPump) break;   // the rest waits for the next frame
        int n = recv(g_conn, b, sizeof(b), 0);
        if (n > 0) {
            pumped += (size_t)n;
            g_rxbuf.append(b, b + n);
            size_t pos;
            while ((pos = g_rxbuf.find('\n')) != std::string::npos) {
                std::string line = g_rxbuf.substr(0, pos);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                g_rxbuf.erase(0, pos + 1);
                if (line == "KICK" && !g_isHost) { g_wasKicked = true; PeerGone(kKickedText); return; }
                if (!line.empty()) g_msgq.push_back(line);
            }
            // Security: a peer that never sends a newline must not grow this
            // without bound (the relay path has the same guard).
            if (g_rxbuf.size() > kMaxLineBytes) { PeerGone("Peer sent a malformed message."); return; }
            if (g_msgq.size() > kMaxQueuedLines) { PeerGone("Peer sent too many messages."); return; }
            continue;                          // keep draining until would-block
        }
        if (n == 0) { PeerGone("Peer left the lobby."); return; }
        if (ks_would_block()) break;           // nothing more right now
        PeerGone("Connection lost.");
        return;
    }
}

} // anonymous namespace

void UpdateMulti();   // defined below; drives the multi-peer host accept/pump

// Drain and time out the search window. Split out of Update() because the
// tag-duel host path returns early, and leaving the search pump inline meant a
// TAG host never collected a single reply — its browser would sit empty for the
// full two seconds and then report "found 0 games", with the replies arriving
// and being dropped the whole time.
void PumpSearchWindow() {
    if (!g_searching) return;
    PumpSearchReplies();
    if (Now() < g_searchEnd) return;
    g_searching = false;
    CloseSock(g_qudp);                 // the QUERY socket; the responder stays up
    // Don't stamp a browser result over a host's status line — a host that
    // refreshed its browser is still hosting, and that is what its screen says.
    if (g_state != State::Hosting) {
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Found %d game(s) on the LAN.",
                      (int)g_found.size());
        g_status = msg;
    }
}

void PumpRelay();   // defined below, with the rest of the relay

void Update() {
    // The relay is its own world: one socket, no discovery, no accept loop. When
    // it is up nothing else in this file has anything to pump.
    if (g_relay) { PumpRelay(); return; }
    if (g_multi && g_isHost) { UpdateMulti(); PumpSearchWindow(); return; }
    switch (g_state) {
        case State::Hosting: {
            PumpDiscoveryResponder();
            sockaddr_in from{};
#ifdef _WIN32
            int fl = sizeof(from);
#else
            socklen_t fl = sizeof(from);
#endif
            sock_t c = accept(g_listen, (sockaddr*)&from, &fl);
            if (c != KS_INVALID) {
                SetNonBlocking(c);
                char ip[64] = {0};
                inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));
                g_peer = MakeHost(ip, g_hostPort, "Guest");
                g_conn = c;
                g_rxbuf.clear(); g_msgq.clear();
                CloseSock(g_listen);          // one peer only; stop accepting
                CloseSock(g_udp);             // stop advertising
                g_state = State::Connected;
                g_status = "Player joined! In lobby.";
            }
            break;
        }
        case State::Connecting: PumpConnecting(); break;
        case State::Connected:  PumpConnected();  break;
        default: break;
    }

    PumpSearchWindow();
}

State              GetState()  { return g_state; }
const std::string& StatusText(){ return g_status; }
const HostInfo&    Peer()      { return g_peer; }
uint16_t           HostPort()  { return g_hostPort; }
bool               IsHost()    { return g_isHost; }

// ── Lobby messaging (framed text over the peer connection) ───────────────────
void RelayQueue(const std::string& line);   // defined with the relay, below

void SendMsg(const std::string& line) {
    // A relay GUEST's one outbound road. #MSG is the only verb it may use to
    // reach the host, and the server stamps our slot on the way — a guest cannot
    // address another guest or claim to be one.
    if (g_relay) { if (!g_isHost) RelayQueue("#MSG " + line); return; }
    if (g_conn == KS_INVALID || g_state != State::Connected) return;
    std::string out = line; out.push_back('\n');
    ::send(g_conn, out.data(), (int)out.size(), 0);   // best-effort; tiny payloads
}

bool NextMsg(std::string& out) {
    if (g_msgq.empty()) return false;
    out = std::move(g_msgq.front());
    g_msgq.pop_front();
    return true;
}

size_t PendingMsgCount() { return g_msgq.size(); }

bool DuelLinkUp() {
    if (g_relay) {
        // On the relay the socket is to the SERVER, so "still connected" is not
        // the question — the server keeps talking after the room is gone. What
        // matters is whether anybody is still IN the room with us.
        if (!g_relayReady) return false;
        if (g_isHost) return GuestCount() > 0;
        return !g_relayRoomId.empty();
    }
    if (g_isHost) {
        if (g_multi) return GuestCount() > 0;
        return g_conn != KS_INVALID;
    }
    return g_conn != KS_INVALID && g_state == State::Connected;
}

const char* PeekMsg(size_t i) {
    return (i < g_msgq.size()) ? g_msgq[i].c_str() : nullptr;
}

// Host only: boot the connected guest and go back to waiting for a player.
void KickPeer() {
    if (!g_isHost || g_state != State::Connected) return;
    SendMsg("KICK");
    PeerGone("Player kicked.");
}

// ── Multi-peer transport implementation (tag duels) ──────────────────────────
namespace {

// Pull completed '\n'-framed lines out of one guest's byte buffer into g_multiq,
// tagged with the slot. Returns false if the socket died (caller frees the slot).
bool PumpGuest(int slot) {
    GuestConn& g = g_guests[slot];
    if (!g.live || g.sock == KS_INVALID) return true;
    char b[1024];
    size_t pumped = 0;
    for (;;) {
        if (pumped > kMaxBytesPerPump) break;   // the rest waits for the next frame
        int n = recv(g.sock, b, sizeof(b), 0);
        if (n > 0) {
            pumped += (size_t)n;
            g.rxbuf.append(b, b + n);
            size_t pos;
            while ((pos = g.rxbuf.find('\n')) != std::string::npos) {
                std::string line = g.rxbuf.substr(0, pos);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                g.rxbuf.erase(0, pos + 1);
                if (!line.empty()) g_multiq.emplace_back(slot, std::move(line));
            }
            if (g.rxbuf.size() > kMaxLineBytes) return false;   // malformed: drop this guest
            if (g_multiq.size() > kMaxQueuedLines) return false; // flooding: drop this guest
        } else if (n == 0) {
            return false;                       // clean close
        } else {
            if (ks_would_block()) break;        // no more data this frame
            return false;                       // real error
        }
    }
    return true;
}

void FreeGuest(int slot) {
    GuestConn& g = g_guests[slot];
    if (g.sock != KS_INVALID) CloseSock(g.sock);
    g.sock = KS_INVALID;
    g.rxbuf.clear();
    g.info = HostInfo{};
    g.live = false;
}

} // anonymous namespace

// Host: accept up to kMaxGuests connections. This drives the multi-peer accept +
// per-guest pumping from Update() while g_multi is set.
void UpdateMulti() {
    if (!g_multi || !g_isHost) return;

    // Keep answering LAN discovery so searchers can find this tag lobby — without
    // this, no guest (not even the first) can discover a multi-peer host. Stops
    // once the lobby is locked (SetLobbyOpen(false) closes the UDP socket).
    if (g_lobbyOpen) PumpDiscoveryResponder();

    // Accept new guests while the lobby is open and there's a free slot.
    if (g_lobbyOpen && g_listen != KS_INVALID) {
        for (;;) {
            sockaddr_in from{};
#ifdef _WIN32
            int fl = sizeof(from);
#else
            socklen_t fl = sizeof(from);
#endif
            sock_t c = accept(g_listen, (sockaddr*)&from, &fl);
            if (c == KS_INVALID) break;         // nothing pending
            int slot = -1;
            for (int i = 0; i < kMaxGuests; ++i) if (!g_guests[i].live) { slot = i; break; }
            if (slot < 0) { CloseSock(c); continue; }   // full; drop
            SetNonBlocking(c);
            char ip[64] = {0};
            inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));
            GuestConn& g = g_guests[slot];
            g.sock = c;
            g.rxbuf.clear();
            g.info = MakeHost(ip, g_hostPort, "Guest");
            g.live = true;
            g_multiq.emplace_back(slot, std::string("__JOIN__"));   // synthetic notice
        }
    }

    // Pump each live guest; free any that dropped and post a synthetic notice.
    for (int i = 0; i < kMaxGuests; ++i) {
        if (!g_guests[i].live) continue;
        if (!PumpGuest(i)) {
            FreeGuest(i);
            g_multiq.emplace_back(i, std::string("__LEFT__"));
        }
    }
}

bool StartHostingMulti(uint16_t port, const std::string& name) {
    Stop();
    g_hostName = name.empty() ? std::string("Player") : name;
    if (!EnsureWSA()) { g_status = "Network init failed"; g_state = State::Error; return false; }
    if (!OpenHostSockets(port)) { g_state = State::Error; return false; }
    g_hostPort = port; g_isHost = true; g_state = State::Hosting;
    g_session  = NewSession();
    g_multi = true; g_lobbyOpen = true;
    for (int i = 0; i < kMaxGuests; ++i) FreeGuest(i);
    g_multiq.clear();
    g_status = "Hosting (tag) on port " + std::to_string(port) + " - waiting for players...";
    return true;
}

// "A host that addresses its guests by SLOT" — true of the multi-peer LAN host
// and of a relay host alike, which is what lets every call site that branches on
// it stay written once.
bool IsMultiHost() { return (g_multi || g_relay) && g_isHost; }

void HostSend(const std::string& line) {
    if (IsMultiHost()) Broadcast(line);
    else               SendMsg(line);
}

int GuestCount() {
    int n = 0;
    for (int i = 0; i < kMaxGuests; ++i)
        if (g_relay ? g_relayGuestLive[i] : g_guests[i].live) ++n;
    return n;
}
bool GuestConnected(int slot) {
    if (slot < 0 || slot >= kMaxGuests) return false;
    return g_relay ? g_relayGuestLive[slot] : g_guests[slot].live;
}
const HostInfo& GuestInfo(int slot) {
    static HostInfo none{};
    if (slot < 0 || slot >= kMaxGuests) return none;
    if (g_relay) {
        // On the relay a guest has no address we can show, and would not want it
        // shown — only the name it gave. Rebuilt each call into a static so the
        // reference stays valid, which is the contract this getter already had.
        static HostInfo rg{};
        rg = HostInfo{};
        rg.name = g_relayGuestName[slot];
        return rg;
    }
    return g_guests[slot].info;
}

void SetLobbyOpen(bool open) {
    g_lobbyOpen = open;
    if (!open) { CloseSock(g_udp); }            // stop advertising when locked
}
bool IsLobbyOpen() { return g_lobbyOpen; }

void SendTo(int slot, const std::string& line) {
    if (slot < 0 || slot >= kMaxGuests) return;
    if (g_relay) {
        if (g_isHost) RelayQueue("#TO " + std::to_string(slot) + " " + line);
        return;
    }
    GuestConn& g = g_guests[slot];
    if (!g.live || g.sock == KS_INVALID) return;
    std::string out = line; out.push_back('\n');
    ::send(g.sock, out.data(), (int)out.size(), 0);
}
void Broadcast(const std::string& line) {
    // One line to the server, fanned out there — not one send per guest. That
    // matters for the duel relay, where every core message goes to everybody.
    if (g_relay) {
        if (!g_isHost) return;
        // Someone kicked whose game does not know the word yet is still in the room for the
        // server: until it goes, the others are written to one by one.
        bool kicked = false;
        for (bool k : g_relayKicked) kicked |= k;
        if (!kicked) { RelayQueue("#ALL " + line); return; }
        for (int i = 0; i < kMaxGuests; ++i) if (g_relayGuestLive[i]) SendTo(i, line);
        return;
    }
    for (int i = 0; i < kMaxGuests; ++i) if (g_guests[i].live) SendTo(i, line);
}
bool NextFrom(int& slot, std::string& out) {
    if (g_multiq.empty()) return false;
    slot = g_multiq.front().first;
    out  = std::move(g_multiq.front().second);
    g_multiq.pop_front();
    return true;
}
void KickGuest(int slot) {
    if (!g_isHost || !GuestConnected(slot)) return;
    SendTo(slot, "KICK");
    if (g_relay) {
        // The server has no word for this: their game leaves on ours, and nothing it says before
        // that is heard.
        g_relayGuestLive[slot] = false;
        g_relayGuestName[slot].clear();
        g_relayKicked[slot] = true;
    } else {
        // Closed gently: with anything of theirs unread, a plain close would throw our line away.
        const sock_t s = g_guests[slot].sock;
        char b[1024];
        ::shutdown(s, 1 /* no more from us */);
        for (int i = 0; i < 64 && recv(s, b, sizeof(b), 0) > 0; ++i) {}
        FreeGuest(slot);
    }
    g_multiq.emplace_back(slot, std::string("__LEFT__"));       // the notice anyone's leaving gives
}
bool TakeKicked() { const bool k = g_wasKicked; g_wasKicked = false; return k; }

// ═════════════════════════════════════════════════════════════════════════════
//  RELAY TRANSPORT
// ═════════════════════════════════════════════════════════════════════════════
//
// Newline-framed ASCII to one server, control lines prefixed '#'. No game verb
// starts with one, which is what keeps the relay's vocabulary and the lobby's
// from ever colliding on the same socket.
//
// The decode is the whole trick: an arriving "#FROM 2 <line>" is pushed into
// g_multiq as (2, line) — precisely what the multi-peer accept loop pushes when
// a guest's socket delivers a line — and "#MSG <line>" into g_msgq, precisely
// what a guest's own socket read pushes. So NextFrom() and NextMsg() never learn
// there is a relay, and neither does anything above them.

namespace {

constexpr int kRelayProto = 1;

// Outbound is BUFFERED, unlike the LAN paths' best-effort sends. A LAN send is
// one short lobby line to a peer on the same switch; the relay carries the whole
// duel, including hex-encoded core messages, down one non-blocking socket that
// can and will accept a partial write. Dropping the tail of a relayed board
// message desyncs the duel silently, which is the worst failure this file could
// have.
void RelayQueueImpl(const std::string& line) {
    if (!g_relay) return;
    g_relayTx += line;
    g_relayTx.push_back('\n');
}

void FlushRelay() {
    if (g_relaySock == KS_INVALID || g_relayTx.empty()) return;
    for (;;) {
        int n = ::send(g_relaySock, g_relayTx.data(), (int)g_relayTx.size(), 0);
        if (n > 0) {
            g_relayTx.erase(0, (size_t)n);
            if (g_relayTx.empty()) return;
            continue;                       // partial write; keep going
        }
        if (n < 0 && ks_would_block()) return;   // socket full, try next frame
        // A real error: let the read side notice the drop and report it once.
        return;
    }
}

// Split a line into its first token and the rest.
void RelayCut(const std::string& in, std::string& verb, std::string& rest) {
    const size_t sp = in.find(' ');
    if (sp == std::string::npos) { verb = in; rest.clear(); }
    else                         { verb = in.substr(0, sp); rest = in.substr(sp + 1); }
}

// "-" is the protocol's "the client did not say", so it comes back as empty
// rather than as a literal dash in the middle of a room listing.
std::string RelayField(const std::string& v) { return (v == "-") ? std::string() : v; }

void RelayDropped(const char* why) {
    CloseSock(g_relaySock);
    g_relay = false; g_relayReady = false;
    g_relayRx.clear(); g_relayTx.clear();
    g_relayRoomId.clear(); g_relaySlot = -1;
    g_isHost = false;
    for (int i = 0; i < kMaxGuests; ++i) { g_relayGuestLive[i] = g_relayKicked[i] = false; g_relayGuestName[i].clear(); }
    g_state  = State::Error;
    g_status = why;
}

void RelayHandle(const std::string& line) {
    if (line.empty() || line[0] != '#') return;   // not ours; ignore rather than guess
    std::string verb, rest;
    RelayCut(line, verb, rest);

    if (verb == "#WELCOME") {
        g_relayReady = true;
        g_status = "Connected to the Kaidan server.";

    } else if (verb == "#ROOMS") {
        // Header of a fresh listing. The rows follow; clearing here is what makes
        // a room that has CLOSED disappear rather than linger until it is
        // overwritten by a later one in the same slot.
        g_relayRooms.clear();

    } else if (verb == "#ROOM+") {
        // <id> <players> <cap> <tag> <locked> <banlist> <region> <host> <name...>
        std::string f[9];
        size_t p = 0;
        for (int i = 0; i < 8 && p != std::string::npos; ++i) {
            const size_t sp = rest.find(' ', p);
            if (sp == std::string::npos) { f[i] = rest.substr(p); p = std::string::npos; }
            else                         { f[i] = rest.substr(p, sp - p); p = sp + 1; }
        }
        if (p != std::string::npos) f[8] = rest.substr(p);    // the name, spaces and all
        if (f[0].empty()) return;
        RelayRoom r;
        r.id       = f[0];
        r.players  = std::atoi(f[1].c_str());
        r.capacity = std::atoi(f[2].c_str());
        r.tag      = (f[3] == "1");
        r.locked   = (f[4] == "1");
        r.banlist  = RelayField(f[5]);
        r.region   = RelayField(f[6]);
        r.host     = RelayField(f[7]);
        r.name     = f[8].empty() ? r.host + "'s room" : f[8];
        if (r.capacity < 2) r.capacity = 2;
        if (r.players  < 0) r.players  = 0;
        g_relayRooms.push_back(std::move(r));
        ++g_relayListSerial;

    } else if (verb == "#ROOM") {
        // Our room is open. Hosting, from here on, in exactly the sense the
        // waiting room already understands.
        g_relayRoomId = rest;
        g_isHost  = true;
        g_relaySlot = -1;
        for (int i = 0; i < kMaxGuests; ++i) { g_relayGuestLive[i] = g_relayKicked[i] = false; g_relayGuestName[i].clear(); }
        g_multiq.clear(); g_msgq.clear();
        g_state  = State::Hosting;
        g_status = "Room " + g_relayRoomId + " open - waiting for players...";

    } else if (verb == "#JOINED") {
        std::string id, slot;
        RelayCut(rest, id, slot);
        g_relayRoomId = id;
        g_relaySlot   = std::atoi(slot.c_str());
        if (g_relaySlot < 0 || g_relaySlot >= kMaxGuests) g_relaySlot = 0;
        g_isHost = false;
        g_multiq.clear(); g_msgq.clear();
        g_state  = State::Connected;
        g_status = "Joined room " + id + " - in lobby.";

    } else if (verb == "#GUEST+") {
        std::string slot, nick;
        RelayCut(rest, slot, nick);
        const int sl = std::atoi(slot.c_str());
        if (sl < 0 || sl >= kMaxGuests) return;
        g_relayGuestLive[sl] = true;
        g_relayKicked[sl] = false;
        g_relayGuestName[sl] = RelayField(nick);
        // The same synthetic notice the LAN accept loop posts, so the roster
        // code that seats a joiner cannot tell the two transports apart.
        g_multiq.emplace_back(sl, std::string("__JOIN__"));

    } else if (verb == "#GUEST-") {
        const int sl = std::atoi(rest.c_str());
        if (sl < 0 || sl >= kMaxGuests) return;
        if (g_relayKicked[sl]) { g_relayKicked[sl] = false; return; }     // said when they were kicked
        g_relayGuestLive[sl] = false;
        g_relayGuestName[sl].clear();
        g_multiq.emplace_back(sl, std::string("__LEFT__"));

    } else if (verb == "#FROM") {
        std::string slot, body;
        RelayCut(rest, slot, body);
        const int sl = std::atoi(slot.c_str());
        if (sl < 0 || sl >= kMaxGuests || g_relayKicked[sl]) return;
        g_multiq.emplace_back(sl, body);

    } else if (verb == "#MSG") {
        if (rest == "KICK" && !g_isHost) {
            RelayLeave();
            g_wasKicked = true;
            g_status = kKickedText;
            return;
        }
        g_msgq.push_back(rest);

    } else if (verb == "#ERR") {
        // A refused request. The connection stays up, so this is a status line
        // rather than a teardown — a wrong room password must not cost you the
        // browser you were looking at.
        g_status = rest.empty() ? std::string("The server refused that.") : rest;

    } else if (verb == "#BYE") {
        RelayDropped(rest.empty() ? "Server closed the connection." : rest.c_str());
    }
    // #PONG and anything unrecognised: ignored on purpose, so a newer server can
    // add verbs without this build treating them as errors.
}

void PumpRelayConnecting() {
    fd_set wf; FD_ZERO(&wf); FD_SET(g_relaySock, &wf);
    fd_set ef; FD_ZERO(&ef); FD_SET(g_relaySock, &ef);
    timeval tv{ 0, 0 };
    if (select((int)g_relaySock + 1, nullptr, &wf, &ef, &tv) <= 0) return;
    int err = 0;
#ifdef _WIN32
    int len = sizeof(err);
#else
    socklen_t len = sizeof(err);
#endif
    getsockopt(g_relaySock, SOL_SOCKET, SO_ERROR, (char*)&err, &len);
    if (FD_ISSET(g_relaySock, &ef) || err != 0) {
        RelayDropped("Could not reach the Kaidan server.");
        return;
    }
    if (!FD_ISSET(g_relaySock, &wf)) return;
    g_state  = State::Idle;                       // connected, but in no room yet
    g_status = "Connected to the Kaidan server.";
    RelayQueueImpl("#HELLO " + std::to_string(kRelayProto) + " " + g_relayNick);
    RelayQueueImpl("#LIST");
}

} // namespace

void PumpRelay() {
    if (!g_relay || g_relaySock == KS_INVALID) return;

    if (!g_relayReady && g_state == State::Connecting) { PumpRelayConnecting(); FlushRelay(); return; }

    char b[4096];
    for (;;) {
        int n = recv(g_relaySock, b, sizeof(b), 0);
        if (n > 0) {
            g_relayRx.append(b, b + n);
            size_t pos;
            while ((pos = g_relayRx.find('\n')) != std::string::npos) {
                std::string line = g_relayRx.substr(0, pos);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                g_relayRx.erase(0, pos + 1);
                if (!line.empty()) RelayHandle(line);
                if (!g_relay) return;                 // a #BYE tore us down
            }
            // A peer that never sends a newline must not grow this without
            // bound. The server caps its own lines far below this.
            if (g_relayRx.size() > 256 * 1024) { RelayDropped("Server sent a malformed line."); return; }
        } else if (n == 0) {
            RelayDropped("Lost connection to the Kaidan server.");
            return;
        } else {
            if (ks_would_block()) break;
            RelayDropped("Lost connection to the Kaidan server.");
            return;
        }
    }
    FlushRelay();
}

void RelayQueue(const std::string& line) { RelayQueueImpl(line); }

bool RelayConnect(const std::string& host, uint16_t port, const std::string& nick) {
    Stop();
    if (!EnsureWSA()) { g_status = "Network init failed"; g_state = State::Error; return false; }
    if (host.empty()) { g_status = "No server address set."; g_state = State::Error; return false; }

    // getaddrinfo, not inet_pton: the address in settings may be a HOSTNAME, and
    // it should be — an IP baked into a build stops working the day the server
    // moves, and every player then needs a new build.
    addrinfo hints{};
    hints.ai_family   = AF_INET;          // the relay listens on v4; v6 is a later job
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const std::string pstr = std::to_string(port);
    if (getaddrinfo(host.c_str(), pstr.c_str(), &hints, &res) != 0 || !res) {
        if (res) freeaddrinfo(res);
        g_status = "Could not look up " + host;
        g_state  = State::Error;
        return false;
    }

    g_relaySock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (g_relaySock == KS_INVALID) {
        freeaddrinfo(res);
        g_status = "Could not create socket"; g_state = State::Error; return false;
    }
    SetNonBlocking(g_relaySock);
    const int r = connect(g_relaySock, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);
    if (r != 0 && !ks_in_progress()) {
        CloseSock(g_relaySock);
        g_status = "Could not reach " + host; g_state = State::Error; return false;
    }

    g_relay      = true;
    g_relayReady = false;
    g_relayNick  = nick.empty() ? std::string("Player") : nick;
    g_relayRx.clear(); g_relayTx.clear();
    g_relayRooms.clear();
    g_relayRoomId.clear(); g_relaySlot = -1;
    g_isHost = false;
    g_state  = State::Connecting;
    g_status = "Connecting to " + host + ":" + pstr + "...";
    return true;
}

bool RelayOnline() { return g_relay && g_relayReady; }
bool IsRelay()     { return g_relay; }

void RelayDisconnect() {
    if (!g_relay) return;
    Stop();
}

void RelayRequestList() { if (RelayOnline()) RelayQueueImpl("#LIST"); }

void RelaySetNick(const std::string& nick) {
    const std::string n = nick.empty() ? std::string("Player") : nick;
    if (n == g_relayNick) return;              // nothing changed; say nothing
    g_relayNick = n;
    // A second #HELLO is a RENAME to the server, not a second handshake — it
    // only ever updates the name on this connection. Cheaper and far less
    // disruptive than reconnecting, which would close any room we are hosting.
    if (RelayOnline()) RelayQueueImpl("#HELLO " + std::to_string(kRelayProto) + " " + n);
}

const std::vector<RelayRoom>& RelayRooms() { return g_relayRooms; }
uint32_t RelayListSerial() { return g_relayListSerial; }

namespace {
// One field of a protocol line: no spaces, never empty. The server sanitises
// again on arrival — this is so a nickname with a space in it cannot shift every
// column of the line it is sitting in before it ever leaves.
std::string RelayTok(const std::string& in, const char* fallback = "-") {
    std::string o;
    for (char c : in) {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        if ((unsigned char)c < 0x20) continue;
        o.push_back(c);
    }
    return o.empty() ? std::string(fallback) : o;
}
// The trailing free-text field: spaces are fine (nothing is parsed after it),
// newlines are not.
std::string RelayText(const std::string& in) {
    std::string o;
    for (char c : in) {
        if (c == '\n' || c == '\r' || c == '\t') { o.push_back(' '); continue; }
        if ((unsigned char)c < 0x20) continue;
        o.push_back(c);
    }
    return o;
}
} // namespace

bool RelayHost(int capacity, bool tag, const std::string& banlist,
               const std::string& region, const std::string& password,
               const std::string& room_name) {
    if (!RelayOnline()) { g_status = "Not connected to the server."; return false; }
    if (capacity < 2) capacity = 2;
    if (capacity > kMaxGuests + 1) capacity = kMaxGuests + 1;
    RelayQueueImpl("#HOST " + std::to_string(capacity) + " " + (tag ? "1" : "0") + " " +
                   RelayTok(banlist) + " " + RelayTok(region) + " " +
                   RelayTok(password) + " " + RelayText(room_name));
    g_status = "Opening room...";
    return true;
}

const std::string& RelayRoomId() { return g_relayRoomId; }

void RelayAdvert(const Advert& a) {
    if (!RelayOnline() || !g_isHost) return;
    g_advert = a;
    RelayQueueImpl("#ADVERT " + std::to_string(a.players) + " " +
                   std::to_string(a.capacity) + " " + (a.tag ? "1" : "0") + " " +
                   RelayTok(a.banlist) + " " + RelayTok(a.region) + " " +
                   (a.locked ? "1" : "0"));
}

bool RelayJoin(const std::string& room_id, const std::string& password) {
    if (!RelayOnline()) { g_status = "Not connected to the server."; return false; }
    if (room_id.empty()) { g_status = "No room selected."; return false; }
    std::string l = "#JOIN " + RelayTok(room_id);
    if (!password.empty()) l += " " + RelayTok(password);
    RelayQueueImpl(l);
    g_status = "Joining room " + room_id + "...";
    return true;
}

void RelayLeave() {
    if (!g_relay) return;
    RelayQueueImpl("#LEAVE");
    FlushRelay();                        // say it before the state goes
    g_relayRoomId.clear();
    g_relaySlot = -1;
    g_isHost = false;
    for (int i = 0; i < kMaxGuests; ++i) { g_relayGuestLive[i] = g_relayKicked[i] = false; g_relayGuestName[i].clear(); }
    g_multiq.clear(); g_msgq.clear();
    if (g_relayReady) { g_state = State::Idle; g_status = "Connected to the Kaidan server."; }
    RelayQueueImpl("#LIST");             // the browser wants a fresh listing
}

} // namespace kaidan::net::lan
