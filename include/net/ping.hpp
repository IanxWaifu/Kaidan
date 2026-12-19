#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// ping.hpp  —  a real round-trip measurement for the connection readout.
//
// The Multiplayer footer showed a hard-coded "32 ms" beside its globe, which is
// worse than showing nothing: a number that never changes still reads as a
// measurement. This measures one.
//
// WHAT IT MEASURES, precisely, so nobody has to reverse-engineer it later: the
// time from issuing a TCP connect() to the connection completing — one SYN and
// one SYN-ACK across the network. That is a genuine round trip, and it is what
// every game launcher means by "ping". It is NOT ICMP: raw sockets need elevated
// privileges on Windows and are blocked outright on many networks, so an ICMP
// ping would fail for a large share of users and report "offline" for a machine
// that is perfectly online.
//
// It runs on its own thread and never blocks a frame. The render loop only ever
// reads two atomics.
//
// The default target is an anycast DNS resolver on 443 — reachable, close to
// everyone, and answers a TCP handshake without being asked to do anything else.
// It stands in for the matchmaking server, which does not exist yet; when it
// does, point Start() at it and every reading becomes latency to the thing the
// player actually cares about, with no other change.
// ─────────────────────────────────────────────────────────────────────────────

#include <cstdint>

namespace kaidan::net::ping {

// Begin probing `host`:`port` every `interval_ms`. Safe to call repeatedly —
// a second call with the same target is a no-op, and with a different one it
// retargets. Starts the worker on the first call.
void Start(const char* host = "1.1.1.1", uint16_t port = 443,
           uint32_t interval_ms = 5000);

// Stop the worker and join it. Called from App shutdown; safe if never started.
void Stop();

// Most recent round trip in milliseconds, or -1 when no probe has succeeded yet
// (still starting up, or the network is down). Never blocks.
int LastMs();

// True once a probe has succeeded and the most recent one did not fail. This is
// what the globe icon swaps on — it means "we reached something", not "a cable
// is plugged in", which is the distinction a player actually cares about.
bool Online();

// Force the next probe to happen immediately instead of waiting out the
// interval — for a REFRESH button, which should refresh the readout too.
void ProbeNow();

} // namespace kaidan::net::ping
