// ─────────────────────────────────────────────────────────────────────────────
// ping.cpp  —  see net/ping.hpp for what this measures and why it is TCP.
// ─────────────────────────────────────────────────────────────────────────────

#include "net/ping.hpp"

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  using sock_t = SOCKET;
  #define KS_INVALID   INVALID_SOCKET
  #define KS_CLOSE(s)  ::closesocket(s)
#else
  #include <sys/socket.h>
  #include <sys/select.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <arpa/inet.h>
  #include <netdb.h>
  #include <unistd.h>
  #include <fcntl.h>
  #include <errno.h>
  using sock_t = int;
  #define KS_INVALID   (-1)
  #define KS_CLOSE(s)  ::close(s)
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace kaidan::net::ping {
namespace {

std::atomic<int>  g_last_ms{-1};
std::atomic<bool> g_online{false};
std::atomic<bool> g_running{false};
std::atomic<bool> g_probe_now{false};

std::thread             g_thread;
std::mutex              g_mtx;
std::condition_variable g_cv;
std::string             g_host;
uint16_t                g_port     = 0;
uint32_t                g_interval = 5000;

bool EnsureSockets() {
#if defined(_WIN32)
    // Refcounted by Winsock, so calling this alongside lan.cpp's own startup is
    // fine — each WSAStartup is matched by the process exiting.
    static bool ok = [] {
        WSADATA w;
        return WSAStartup(MAKEWORD(2, 2), &w) == 0;
    }();
    return ok;
#else
    return true;
#endif
}

void SetNonBlocking(sock_t s) {
#if defined(_WIN32)
    u_long m = 1; ioctlsocket(s, FIONBIO, &m);
#else
    int fl = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, fl | O_NONBLOCK);
#endif
}

// One probe. Returns the round trip in ms, or -1 if it did not complete inside
// `timeout_ms`.
//
// The clock starts AFTER name resolution and socket creation and stops the
// moment the handshake completes: a DNS lookup is not part of a round trip, and
// including it would make the first probe of a session read several times high.
int ProbeOnce(const std::string& host, uint16_t port, int timeout_ms) {
    if (!EnsureSockets() || host.empty()) return -1;

    char portbuf[8];
    std::snprintf(portbuf, sizeof(portbuf), "%u", (unsigned)port);

    addrinfo hints{};
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), portbuf, &hints, &res) != 0 || !res) return -1;

    int result = -1;
    for (addrinfo* ai = res; ai; ai = ai->ai_next) {
        sock_t s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == KS_INVALID) continue;
        SetNonBlocking(s);
        // Nagle would not affect a handshake, but this socket is closed the
        // instant it connects and TCP_NODELAY keeps the teardown prompt.
        int one = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));

        const auto t0 = std::chrono::steady_clock::now();
        int rc = connect(s, ai->ai_addr, (int)ai->ai_addrlen);
        bool pending = false;
#if defined(_WIN32)
        pending = (rc != 0 && WSAGetLastError() == WSAEWOULDBLOCK);
#else
        pending = (rc != 0 && errno == EINPROGRESS);
#endif
        if (rc == 0) {
            // Connected synchronously (loopback, or a cached path). Still a real
            // measurement, just a very small one.
            result = 0;
        } else if (pending) {
            fd_set wr;
            FD_ZERO(&wr);
            FD_SET(s, &wr);
            timeval tv{};
            tv.tv_sec  = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            int n = select((int)s + 1, nullptr, &wr, nullptr, &tv);
            if (n > 0) {
                // select() reporting writable is not proof of success — a
                // refused connection wakes it too. SO_ERROR is what separates
                // "connected" from "rejected", and without this check a firewall
                // saying no would be reported as a very good ping.
                int err = 0;
                socklen_t len = sizeof(err);
                if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &len) == 0 && err == 0) {
                    const auto t1 = std::chrono::steady_clock::now();
                    result = (int)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 t1 - t0).count();
                }
            }
        }
        KS_CLOSE(s);
        if (result >= 0) break;
    }
    freeaddrinfo(res);
    return result;
}

void Worker() {
    while (g_running.load(std::memory_order_relaxed)) {
        std::string host;
        uint16_t    port;
        uint32_t    interval;
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            host = g_host; port = g_port; interval = g_interval;
        }

        const int ms = ProbeOnce(host, port, 2000);
        if (ms >= 0) {
            g_last_ms.store(ms, std::memory_order_relaxed);
            g_online.store(true, std::memory_order_relaxed);
        } else {
            // The reading is left alone rather than zeroed: a single dropped
            // probe should grey the globe, not claim the connection is 0 ms.
            g_online.store(false, std::memory_order_relaxed);
        }

        std::unique_lock<std::mutex> lk(g_mtx);
        g_cv.wait_for(lk, std::chrono::milliseconds(interval), [] {
            return !g_running.load(std::memory_order_relaxed) ||
                    g_probe_now.exchange(false, std::memory_order_relaxed);
        });
    }
}

} // namespace

void Start(const char* host, uint16_t port, uint32_t interval_ms) {
    if (!host || !*host) return;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        const bool same = (g_host == host && g_port == port && g_interval == interval_ms);
        g_host = host; g_port = port; g_interval = interval_ms;
        if (g_running.load(std::memory_order_relaxed)) {
            if (!same) g_probe_now.store(true, std::memory_order_relaxed);
            g_cv.notify_all();
            return;                       // already probing; retargeted above
        }
        g_running.store(true, std::memory_order_relaxed);
    }
    g_thread = std::thread(Worker);
}

void Stop() {
    if (!g_running.exchange(false, std::memory_order_relaxed)) return;
    g_cv.notify_all();
    if (g_thread.joinable()) g_thread.join();
}

int  LastMs()   { return g_last_ms.load(std::memory_order_relaxed); }
bool Online()   { return g_online.load(std::memory_order_relaxed); }

void ProbeNow() {
    g_probe_now.store(true, std::memory_order_relaxed);
    g_cv.notify_all();
}

} // namespace kaidan::net::ping
