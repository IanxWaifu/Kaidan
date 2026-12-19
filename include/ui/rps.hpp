#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// rps.hpp  —  Rock / Paper / Scissors, the pre-duel roll for who goes first
// ─────────────────────────────────────────────────────────────────────────────
//
// REAL duels only. A Test Duel has one human and nothing to decide.
//
// ── Why this decides SEATS and not a "first turn" flag ───────────────────────
// ygopro-core always gives turn 1 to core player 0 (field::infos.turn_player is
// 0 at creation and nothing sets it). There is no "start with player 1" option.
// So "who goes first" is not a setting the duel is given — it IS the seat
// assignment, and the whole job of this module is to produce one number:
//
//     first  = the roster team (1v1: the roster slot) that takes turn 1
//
// The host then loads that side's deck into core slot 0 and tells every client
// which core seat it holds (engine::SetHostSeat / SetTagSeat). See
// ScreenLAN::LaunchDuel.
//
// ── Who throws ───────────────────────────────────────────────────────────────
// Two contestants, indexed 0 and 1.
//   1v1  contestant c  ==  roster slot c
//   Tag  contestant c  ==  roster slot c*2 — the "A" seat of team c. The B seats
//        watch; their team's A seat throws for them, and the winner's CHOICE is
//        made by that A seat too.
//
// ── Authority ────────────────────────────────────────────────────────────────
// The host owns the state machine and broadcasts it; guests render what they are
// told and send only their own throw and (if they won) their own choice. A guest
// never advances a phase — two clients easing the same reveal timer independently
// is how the two boards end up a round apart.

#include <string>
#include <cstdint>

namespace kaidan::rps {

// A throw. -1 (None) means "not yet".
enum : int { kNone = -1, kRock = 0, kPaper = 1, kScissors = 2 };

enum class Phase : int {
    Idle = 0,     // not running
    Throwing,     // both contestants are picking
    Reveal,       // both are in; showing them, then tie-or-winner
    Choosing,     // the winner picks FIRST or SECOND
    Done          // `first` is decided; the host may start the duel
};

// Everything both sides need, and exactly what travels on the wire.
struct State {
    Phase    phase    = Phase::Idle;
    int      round    = 1;
    int      thrown[2] = { kNone, kNone };
    int      winner   = -1;      // contestant index once Reveal resolves
    int      choice   = -1;      // 0 = go first, 1 = go second
    int      first    = -1;      // the contestant/team that takes turn 1 (Done)
    // Host clock only: when the current phase began. Not sent — a guest easing
    // against the host's SDL_GetTicks would be easing against another machine's
    // uptime. Guests time their own animation from when the phase ARRIVED.
    uint32_t phase_ms = 0;
};

// ── Rules ────────────────────────────────────────────────────────────────────
// 1 = a wins, -1 = b wins, 0 = tie. Rock beats scissors, paper beats rock,
// scissors beats paper: a beats b exactly when (a - b + 3) % 3 == 1.
int Beats(int a, int b);
const char* ThrowName(int t);

// ── Wire ─────────────────────────────────────────────────────────────────────
// "RPS <phase> <round> <t0> <t1> <winner> <choice> <first>" — the host's
// broadcast. Decode takes the body AFTER "RPS ".
std::string Encode(const State& s);
bool        Decode(const char* body, State& out);

// ── Host-side machine ────────────────────────────────────────────────────────
// Begin (or restart) a roll. Returns the opening state.
State Start(uint32_t now_ms);
// Record a contestant's throw / the winner's choice. Return true when the state
// changed and should be rebroadcast. Both reject anything out of phase or out of
// turn, so a malformed or malicious line from a guest cannot drive the machine.
bool HostThrow(State& s, int contestant, int t, uint32_t now_ms);
bool HostChoice(State& s, int contestant, int choice, uint32_t now_ms);
// Advance timed phases. Call every frame on the host. Returns true on a change.
bool HostTick(State& s, uint32_t now_ms);

// How long Reveal holds before it resolves. Shared so the guest's own animation
// runs at the same speed as the host's timer even though the clocks differ.
uint32_t RevealMs();

// ── UI ───────────────────────────────────────────────────────────────────────
// The overlay, drawn over the waiting room. `me` is this client's contestant
// index, or -1 for a spectator or a tag B seat (they watch).
//
// `my_side` is which SIDE this client is on, which is NOT the same question in a
// Double room: a tag B seat has no contestant index — it does not throw — but it
// is very much on a team, and the verdict at the end is about its team. -1 for a
// spectator. `tag` says to word that verdict in teams rather than in names.
//
// `arrived_ms` is when THIS client first saw the current phase — the reveal
// animation eases from it, so host and guest see the same motion length.
// `name_a` / `name_b` label the two contestants.
struct Input {
    int thrown = kNone;   // a throw picked this frame
    int choice = -1;      // 0 first / 1 second, picked this frame
};
Input Render(const State& s, int me, int my_side, bool tag, uint32_t arrived_ms,
             const char* name_a, const char* name_b, float sw, float sh);

// DEV ONLY (KAIDAN_DEV_SHOT scene "rps", arg "t0,t1" e.g. "0,2"): play one forced
// reveal from the first call, then the choice (or the next throw on a tie), so
// The Clash can be captured frame by frame without a lobby.
void DevRender(const char* arg, float sw, float sh);

} // namespace kaidan::rps
