#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// rps_clash.hpp  —  "The Clash": the rock-paper-scissors reveal (see rps.cpp)
// ─────────────────────────────────────────────────────────────────────────────
//
// Both thrown cards come in face-down, flip, wind up and collide. A tie locks
// the two in a Deadlock and throws them back face-down; a win drives the loser
// out of the way and finishes it with that throw's own move:
//
//   Rock beats Scissors   Shatter  the struck card cracks into clean shards
//   Scissors beats Paper  Sever    a slash cuts it in two
//   Paper beats Rock      Seal     its rune ring closes on it and it sinks away
//
// Ties have their own small variant: rock grinds out stone dust, scissors ring
// in an X of sparks, paper cards flutter against each other.
//
// EVERYTHING is a pure function of (the two throws, a seed, the time since this
// client saw the reveal). Nothing is simulated frame to frame, so every client
// and spectator draws the same motion from the same message, a late client can
// jump to any moment, and the end pose is exactly the same picture for as long
// as it is held — through the winner's choice and under the curtain.
#include "imgui.h"
#include <cstdint>

namespace kaidan::rps::clash {

// Where the two cards rest: their slot centres and half size.
struct Layout {
    ImVec2 slot[2];        // contestant 0 (left) and 1 (right)
    float  hw = 0, hh = 0; // half width / height of a card
    float  mid_x = 0;      // where the two meet
};

// Seconds the whole reveal takes, from the face-down approach to the end pose.
float Total(int t0, int t1);

// How the verdict line under the cards should look at time `sec`.
struct Verdict {
    bool  show  = false;
    float alpha = 0, scale = 1;
    float crack = 0;       // tie only: the hairline through STALEMATE, 0..1
    float sub   = 0;       // tie only: "THROW AGAIN" fading in, 0..1
    float rule  = 0;       // the gold rules either side of it drawing out, 0..1
};
Verdict VerdictAt(int t0, int t1, float sec);

// The sounds of the reveal and the second each starts, in time order. Kept
// here, beside the timeline, so retiming the motion retimes the sound with it.
enum class Sound { CardSlide, CardFlip, RockWin, ScissorsWin, PaperWin,
                   RockTie, ScissorsTie, PaperTie };
struct Cue { Sound sound; float at; };
int Cues(int t0, int t1, Cue out[4]);

// Draw the reveal at `sec`. `back` is this player's chosen card back (0 while
// it loads), `face[3]` the three throw faces.
void Draw(ImDrawList* dl, const Layout& L, int t0, int t1, uint32_t seed, float sec,
          ImTextureID back, const ImTextureID face[3]);

// A sheen band across an axis-aligned card, for the pick row's hover. `pos`
// runs 0..1 across the card; `alpha` is the band's peak.
void Sheen(ImDrawList* dl, ImVec2 a, ImVec2 b, float pos, float alpha);

} // namespace kaidan::rps::clash
