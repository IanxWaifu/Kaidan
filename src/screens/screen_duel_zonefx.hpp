#pragma once

// screen_duel_zonefx.hpp — live zone effects (see screen_duel_zonefx.cpp).
// INTERNAL to the duel screen. Every function takes the zone (or column) as a
// screen-space quad, so the caller decides whether it is flat or projected.

#include "imgui.h"
#include <cstdint>

namespace kaidan::zonefx {

// Switch the draw list to additive blending (on) or back to normal (off). The
// strike and the arcs are light, and light adds.
void Additive(ImDrawList* dl, bool on);
void BlendAdd(const ImDrawList*, const ImDrawCmd*);
// Multiply until the next reset: draw with colour (a,a,a,a) for strength a.
void BlendMul(const ImDrawList*, const ImDrawCmd*);
void Multiply(ImDrawList* dl, bool on);

// One column strike at time t of a strike lasting len seconds. q runs
// (outer-left, outer-right, inner-right, inner-left).
void ColumnBolt(ImDrawList* dl, const ImVec2 q[4], float t, float len, uint32_t seed);

// The lingering wash under a zone (TL,TR,BR,BL), at opacity a. sealed = the zone
// is switched off (darker, crimson X) rather than its card negated.
void Wash(ImDrawList* dl, const ImVec2 q[4], float a, bool sealed);

// Crackling arcs over a zone; now is a running clock in seconds.
void Arcs(ImDrawList* dl, const ImVec2 q[4], float now, float a, uint32_t seed, bool sealed);

} // namespace kaidan::zonefx
