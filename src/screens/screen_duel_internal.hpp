#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// screen_duel_internal.hpp — the shared drawing substrate of the duel screen.
//
// INTERNAL to src/screens/. Not part of the public include/ tree; nothing
// outside the duel screen's own translation units should include it.
//
// WHY THIS FILE EXISTS
//
// screen_duel.cpp grew to sixteen thousand lines for one concrete reason: every
// draw helper in it reads the SAME per-frame perspective state. zoneRect(),
// inside RenderField, projects the zone currently being drawn into g_pv_q /
// g_pv_min / g_pv_max and raises g_pv_on; each helper below then skews whatever
// it would have drawn flat onto that quad. That is what makes cards, rims, gems
// and glows tilt WITH the board in 3D view instead of sitting flat on top of it.
//
// So the file is not a pile of unrelated code that was never tidied — it is one
// module sharing one piece of mutable state through file-static scope. Splitting
// any of its drawing out therefore means NAMING that state rather than
// pretending it is private. Declared here, defined once in screen_duel.cpp
// (which owns the render pass that fills it), helpers inline so every duel
// translation unit behaves identically.
// ─────────────────────────────────────────────────────────────────────────────

#include "imgui.h"

#include "ui/fonts.hpp"             // fonts::* in the gilded toolkit
#include "ui/skin.hpp"              // skin:: primitives it builds on
#include "ui/card_edge.hpp"
#include "ui/theme.hpp"             // theme::U32 in the card helpers
#include "ui/textures.hpp"          // CardBack / DrawCardFit*
#include "ui/foils.hpp"             // foils laid over card faces
#include "ui/settings_overlay.hpp"   // CardBackTexture
#include "duel_state.hpp"           // duel::CardInst / duel::Current in LocalCanSee
#include "duel_engine.hpp"          // engine::LocalSeat in LocalCanSee

#include <cmath>     // std::fabs / std::sqrt in the projection helpers
#include <cstdint>
#include <string>
#include <algorithm>
#include <vector>

namespace kaidan {

// The gilded toolkit below builds on skin:: and sizes everything through S().
namespace skin = ui::skin;
using theme::S;

// ── Duel View (3D perspective) draw state ─────────────────────────────────────
// When the "3D Perspective" duel view is active, zoneRect() (in RenderField) fills
// these with the CURRENT field zone's projected trapezoid: g_pv_q holds its four
// corners (TL,TR,BR,BL) and g_pv_min/max the quad's axis-aligned bounds. The card
// and icon draw helpers below then SKEW whatever they'd have drawn flat inside
// [g_pv_min,g_pv_max] onto that quad via PvMap(), so cards, card-backs and pendulum
// gems tilt WITH the zones instead of staying flat rectangles. g_pv_on is cleared
// for the hand, animations, previews, and the flat "Top Down" view, so ONLY the
// static field zones/piles skew.
extern bool   g_pv_on;
extern ImVec2 g_pv_q[4];
extern ImVec2 g_pv_min, g_pv_max;

inline ImVec2 PvLerp(const ImVec2& a, const ImVec2& b, float t){
    return ImVec2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
}
// Map a flat screen point (inside the zone's bounding box) onto the projected quad
// by bilinear interpolation of its normalized position within that box.
inline ImVec2 PvMap(const ImVec2& p){
    float dx = g_pv_max.x - g_pv_min.x, dy = g_pv_max.y - g_pv_min.y;
    float u = dx > 0.0f ? (p.x - g_pv_min.x) / dx : 0.5f;
    float v = dy > 0.0f ? (p.y - g_pv_min.y) / dy : 0.5f;
    ImVec2 top = PvLerp(g_pv_q[0], g_pv_q[1], u);   // TL -> TR
    ImVec2 bot = PvLerp(g_pv_q[3], g_pv_q[2], u);   // BL -> BR
    return PvLerp(top, bot, v);
}
// Same bilinear map, but taking the quad's OWN (u,v) directly instead of deriving
// them from a point inside the bounding box.
//
// This distinction is not cosmetic. g_pv_min/g_pv_max is the AXIS-ALIGNED BOUNDING
// BOX of the quad. The quad's top and bottom edges are horizontal (see zoneRect's
// leveling), so the bbox HEIGHT equals the quad's height exactly — but because the
// side columns lean, the bbox WIDTH is wider than either horizontal edge by the
// amount of that lean. PvMap therefore carries a hidden anisotropic squeeze: X gets
// multiplied by edge_width / bbox_width, Y by 1. On slot 29 (your rightmost Spell &
// Trap) that factor is 194.3/240.4 = 0.808, and it differs slot by slot because the
// lean does.
//
// An upright card never sees it: it is drawn from the four bbox CORNERS, which map
// onto the four quad corners exactly, so it fills the printed slot however sheared
// the slot is. Anything built inside bbox space that is NOT the whole rect — a card
// turned on its side, above all — gets squashed horizontally by that factor. Working
// in (u,v) sidesteps the whole thing. Values outside [0,1] extrapolate along the
// edges' own lines, which is what lets a sideways card overhang its slot and still
// sit on the mat's plane.
inline ImVec2 PvMapUV(float u, float v){
    ImVec2 top = PvLerp(g_pv_q[0], g_pv_q[1], u);   // TL -> TR
    ImVec2 bot = PvLerp(g_pv_q[3], g_pv_q[2], u);   // BL -> BR
    return PvLerp(top, bot, v);
}
// The zone quad's own on-screen dimensions — mean horizontal edge length and mean
// vertical span. This is the size an UPRIGHT card is drawn at (DrawCardFit's 3D path
// maps the whole rect onto the quad, so a face-up card is exactly quad-sized), which
// makes it the reference a defense monster has to match.
inline void PvQuadSize(float& qw, float& qh){
    float wt = g_pv_q[1].x - g_pv_q[0].x;      // TL -> TR
    float wb = g_pv_q[2].x - g_pv_q[3].x;      // BL -> BR
    qw = (std::fabs(wt) + std::fabs(wb)) * 0.5f;
    float hl = g_pv_q[3].y - g_pv_q[0].y;      // TL -> BL
    float hr = g_pv_q[2].y - g_pv_q[1].y;      // TR -> BR
    qh = (std::fabs(hl) + std::fabs(hr)) * 0.5f;
}
// The on-screen SHORT-axis length of a card lying SIDEWAYS in this zone — i.e. the
// vertical extent of a defense monster, which is the card's own WIDTH turned to run
// up-and-down the mat.
//
// It is derived from the zone's depth (qh, the length the card's HEIGHT occupies
// when the card stands upright here) scaled by the art's true aspect, NOT from the
// zone's width qw. Using qw looks right on paper — a turned card's vertical extent
// "should" equal the upright card's width — but in 3D the upright card is stretched
// to fill the printed slot, whose on-screen proportions are foreshortened (~1.29:1
// where the art is 1.46:1). Feeding qw back in therefore drew the sideways card
// ~12% taller than its own artwork wants, so a defense monster read as vertically
// stretched next to an attack monster. Going through the aspect instead keeps the
// turned card's proportions honest: it is exactly the upright card rotated, with
// its long side spanning the zone's depth.
inline float PvSideShort(float qh, int tw, int th){
    float ar = (tw > 0 && th > 0) ? (float)tw / (float)th : 0.686f;   // card w:h
    return qh * ar;
}

// falling back to a plain rect in Top Down. Signatures mirror AddRect/AddRectFilled.
inline void PvRect(ImDrawList* dl, const ImVec2& a, const ImVec2& b,
                          ImU32 col, float rounding, ImDrawFlags flags, float th){
    if (g_pv_on)
        dl->AddQuad(PvMap(a), PvMap(ImVec2(b.x,a.y)), PvMap(b), PvMap(ImVec2(a.x,b.y)), col, th);
    else
        dl->AddRect(a, b, col, rounding, flags, th);
}
inline void PvRectFilled(ImDrawList* dl, const ImVec2& a, const ImVec2& b,
                                ImU32 col, float rounding = 0.0f){
    if (g_pv_on)
        dl->AddQuadFilled(PvMap(a), PvMap(ImVec2(b.x,a.y)), PvMap(b), PvMap(ImVec2(a.x,b.y)), col);
    else
        dl->AddRectFilled(a, b, col, rounding);
}

// White-hot -> gold flash ramp. Shared by the summon bloom and the ember burst
// (screen_duel_fx.cpp) and by the field's own summon highlight.
// Colour sweep for the summon burst: white → off-white → yellow as p goes 0→1.
inline ImU32 SummonFlashColor(float p, int alpha) {
    p = p < 0.0f ? 0.0f : (p > 1.0f ? 1.0f : p);
    float r, g, b;
    if (p < 0.4f) { float u = p / 0.4f;          r = 255; g = 255 - 7*u;  b = 255 - 30*u;  }  // white→off-white
    else          { float u = (p - 0.4f) / 0.6f; r = 255; g = 248 - 43*u; b = 225 - 145*u; }  // off-white→gold (255,205,80)
    return IM_COL32((int)r, (int)g, (int)b, alpha);
}

// Per-summon-method palette for the bloom and its embers. Shared because the
// field pass picks a style for the live highlight and the FX pass picks the same
// one for the bloom — they must not drift.
struct SummonStyle { float gr, gg, gb;  float pr, pg, pb;  bool warm; bool dark; };
inline SummonStyle StyleForKind(uint8_t k) {
    switch (k) {
        case 1: return { 160, 92,202,  160, 92,202, false, false }; // Fusion  — purple
        case 2: return { 242,244,250,  255,255,255, false, false }; // Synchro — white
        case 3: return {  10, 10, 14,  255,255,255, false, true  }; // Xyz     — black + white sparks
        case 4: return {  92,156,220,   92,156,220, false, false }; // Ritual  — blue
        case 5: return {  40,104,176,   40,104,176, false, false }; // Link    — deeper blue
        default:return {   0,  0,  0,    0,  0,  0,  true,  false }; // Normal  — warm gold
    }
}

// ── Duel particle effects (screen_duel_fx.cpp) ───────────────────────────────
// One fixed pool of sparks, embers, dust and shards shared by every duel effect.
// These only SPAWN (or, for the glint, draw); the pool is advanced and painted
// once per frame from ScreenDuel::UpdateSummonParticles, on top of the board.
// All positions are screen pixels. Presentation only — nothing here reads or
// changes the duel.
namespace dfx {
    // Drop every live particle, ring and the pendulum beam (a replay jump).
    void ClearAll();
    // ── Solid things (screen_duel_props.cpp) ─────────────────────────────────
    // The cards on the chain, piled up at the side of the screen (sw x sh), the newest
    // in front. Returns the code of the card under the mouse, 0 = none.
    uint32_t ChainStack(ImDrawList* dl, float sw, float sh, float dt, bool hover);
    void ChainStackClear();
    // The word RESOLVE over the board, as a chain of two or more starts to resolve.
    // (cx,cy) = the middle of the mat, w = how wide the mat is there.
    void ResolveCall(ImDrawList* dl, float cx, float cy, float w, float dt);
    // Throw coins (1 = heads) or dice over the board; DrawToss plays it, centred there.
    void Toss(bool dice, const std::vector<int>& values, bool mine);
    void DrawToss(ImDrawList* dl, float cx, float cy, float sh, float dt);
    void TossClear();
    bool TossUp();                          // a throw is being shown
    void TossPreload();                     // ahead of time, when a card in the duel can throw
    // A counter token on the card in that zone, r = its radius. Called for every card
    // drawn; DrawCounters then draws them all, and the ones that came off.
    void Counter(int con, int loc, int seq, uint32_t card, uint16_t kind, int n, float x, float y, float r);
    void DrawCounters(ImDrawList* dl);
    void CountersClear();
    // The battle log lights the card its line is about: q is where that card is on
    // screen, k how bright, hit = seconds since the line was clicked.
    void LogLight(const ImVec2 q[4], float k, float hit);
    void DrawLogLights(ImDrawList* dl);
    void DevPendulum(int con);     // staged captures: light that seat's scales
    // Dust (and, for kind 2, sparks) off the edges of a card that just landed.
    // `kind` is LandFx's: 0 = pile (nothing), 1 = light puff, 2 = monster hit.
    // `power` (0..1) is how heavy the monster is, from its Level: more dust,
    // thrown further.
    void LandPuff(float cx, float cy, float w, float h, bool side, int kind, float power = 0.35f);
    // Shards and embers falling away from a card as its crack finishes.
    void CrackShards(float cx, float cy, float w, float h);
    // u, v: where on the card the fracture starts (< 0 = near its middle). push: how hard its
    // pieces are thrown along (ux,uy).
    struct BreakHow { float u = -1.0f, v = -1.0f, ux = 0.0f, uy = 0.0f, push = 0.0f; };
    void BreakCard(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip180, float crack, float part, uint32_t seed, const BreakHow& how = {});
    void BreakChips(const ImVec2 q[4], float c0, float c1, uint32_t seed, const BreakHow& how = {});   // splinters as the fracture jumps
    // Sparks off a hit. (ux,uy) is the unit attack direction; pass 0,0 when it
    // is not known and they fly radially instead. `size` = the splat's half-extent.
    void HitSparks(float cx, float cy, float size, float ux, float uy);
    // Shed from an LP bar: red and falling on damage, green-gold and rising on a gain.
    void LpShed(float cx, float cy, float w, bool heal);
    // A few sparks off a chain ring as it lands (resolve = false) or resolves.
    void ChainSparks(float cx, float cy, float r, bool resolve);
    // Embers off a chain seal: a few drifting up (burst = false, called a
    // little at a time while the link is the newest), or a burst thrown up and
    // out as the link resolves.
    void ChainEmbers(float cx, float cy, float r, int n, bool burst);
    // A chain link arriving: gold motes pulled in onto the ring's line over
    // `pull_t` seconds (the activation's gather), then let go.
    void ChainGather(float cx, float cy, float r, float pull_t);
    // A chain link landing or resolving: the summon's ember burst and streaks,
    // thrown off the ring.
    void ChainBurst(float cx, float cy, float r, bool resolve);
    // A glint sweeping across a card as it opens face-up. u = the flip's 0..1;
    // draws only over its second half. Called from the zone cell, so in 3D view
    // it is laid on the card's own quad (`side` = the card lies sideways).
    void FlipGlint(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float u, bool side);

    // ── Cards leaving the board ──────────────────────────────────────────────
    // A ghost of the card comes apart where it stood while its real copy, already
    // in the pile, is held back. Fire = destroyed by an effect: burns in from the
    // edges. A card that was only sent there is not destroyed and never burns: it
    // travels whole (MoveAnim::sent) and leaves a Spent mark behind.
    // Banish = goes cold, frays, and is dragged out of shape into a rift over the pile.
    // Ash = discarded: tossed toward the pile, crumbling from behind as it goes.
    enum class Exit : uint8_t { Fire, Banish, Ash };
    // `q` is the card's own TL,TR,BR,BL on screen. (tx,ty) is the pile its ash or
    // motes travel to; (dx,dy) is how far the ghost drifts while it goes (a card
    // leaving the hand is tossed toward the board).
    // Several discarded at once go one after another: returns how long this one waits.
    float CardExit(Exit kind, uint32_t code, bool face_up, bool flip180, const ImVec2 q[4],
                   float tx, float ty, float dx = 0.0f, float dy = 0.0f);
    // Out of banishment: the rift over the pile at (fx,fy) opens and the card is let
    // out of it, unfolding until it lies at `q`. Returns when it does, in seconds.
    float RiftOut(uint32_t code, bool face_up, bool flip180, const ImVec2 q[4], float fx, float fy);
    float RiftOpen(float x, float y, float half, uint32_t seed);     // only the rift; when it is wide enough to come through
    // Out of the Graveyard: pale light wells up from the pile (Well, under the cards in
    // flight) and the card climbs out of it. q = its shape lying on the pile, u = 0..1,
    // up = how far above the pile it ends.
    void WellOpen(const ImVec2 q[4], float climb, float wait, uint32_t seed);     // again while it stands: it stands longer
    void DrawWells(ImDrawList* dl, float dt);
    void RiseUp(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip180, float u, float up, uint32_t seed);
    // A Set card turning face-up: picked up by one side, turned right over, and put
    // down hard, with light spilling out from under it. `q` = where it lies (its own
    // TL,TR,BR,BL), u = 0..1, tilt = how foreshortened the table is (1 = from above).
    // A quiet turn (a card shown and put back, laid out off the Deck, or closed) has no light:
    // `turn` is how far round it is, 0 = its back up, 1 = its face, and `air` its height in widths.
    struct FlipView { ImVec2 q[4]; float u, tilt; uint32_t seed; float turn = -1.0f, air = 0.0f, alpha = 1.0f; bool heavy = false; };     // heavy: a Flip Summon
    float QuadTilt(const ImVec2 q[4]);                                    // tilt, read off the card's own shape on the table (upright)
    bool FlipUnder(ImDrawList* dl, const FlipView& v, ImVec2 out[4]);     // before the card; out = where it is; false = its back shows
    void FlipCard(ImDrawList* dl, ImTextureID tex, const FlipView& v, const ImVec2 out[4], bool front, bool flip180,
                  ImTextureID under = 0, float back_a = 1.0f);         // under: its face, while it still shows through
    static constexpr float kFlipLand = 0.80f;                             // when it hits the table
    // Life points gained: soft light runs from (x,y) into the bar and along it.
    static constexpr float kLifeFly = 0.50f;
    void LifeFlow(float x, float y, ImVec2 bar_mn, ImVec2 bar_mx, float amount);
    void DrawLife(ImDrawList* dl, float dt);
    // How long after CardExit the pile should show the card, in seconds.
    float CardExitHold(Exit kind);
    // A card used as material, wherever it is headed: it melts into a ball of
    // soft light that drifts to (tx,ty), veils trailing off it. What it is made of says
    // what was summoned: gold for a Tribute, blue for a Link, silver for a Synchro,
    // purple for a Fusion, a piece of night sky for an Xyz, and for a Ritual the spirit
    // of what was sacrificed. OrbFor reads that off the move's reason. Several at once
    // leave one after another. Returns when it gets there, in seconds from now.
    enum class Orb : uint8_t { Tribute, Link, Synchro, Xyz, Fusion, Ritual };
    Orb OrbFor(uint32_t reason);
    float MaterialOrb(Orb kind, uint32_t code, bool face_up, bool flip180, const ImVec2 q[4], float tx, float ty);
    float OrbsTime(int n);   // how long n of them together take
    ImU32 OrbRim(Orb kind);  // its colour as a line
    float OrbsLeft();        // until the last of them is in, 0 when there are none
    // ── The Field Spell's art on the mat ─────────────────────────────────────
    // A sheet of it on a fixed grid of points over the mat, which the caller projects.
    // It spreads out from where the card lies, over whatever was there, and burns away
    // from there once nothing takes its place.
    static constexpr int kSheetU = 150, kSheetV = 120, kSheetN = (kSheetU + 1) * (kSheetV + 1);
    static constexpr float kSheetIn = 1.05f, kSheetOut = 1.20f;
    // scene: draws this one itself, a moving scene instead of the still `art`; it asks `seen` how much of it is
    // there at a point of the sheet (0..1 across and down).
    struct Sheet { ImTextureID art; ImVec2 uv0, uv1, from; float in, out; uint32_t seed; void (*scene)(ImDrawList* dl, float (*seen)(float u, float v)) = nullptr; };        // from: the card, across and down the grid (0..1); in, out: 0..1
    void DrawSheets(ImDrawList* dl, const Sheet* s, int n, const ImVec2* at, const float* edge, float strength);     // the lowest first; edge: how strong each point is
    // Advance and draw the ghosts and the tears. Once per frame, over the piles.
    void DrawExits(ImDrawList* dl, float dt);
    uint32_t LastExit();                             // names the card CardExit was last given
    void DelayExit(uint32_t id, float wait);         // it stands there whole that much longer first
    // Where a card stood before it was sent to the Graveyard: its shape stays dark
    // on the zone for a moment while the last light runs in off its border.
    void GlowDot(ImDrawList* dl, float x, float y, float r, ImU32 col);          // r = where it has faded to nothing
    void GlowStreak(ImDrawList* dl, float x, float y, float dx, float dy, float len, float wid, ImU32 col);   // head at (x,y), going (dx,dy)
    void GlowLine(ImDrawList* dl, const ImVec2* p, int n, float hw, ImU32 col, float al);
    void GlowRim(ImDrawList* dl, const ImVec2 q[4], float in, float out, ImU32 col, float al);
    void Reticle(ImDrawList* dl, const ImVec2 q[4], float al);
    enum class Moment : uint8_t;
    void PopUnder(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float t, float a, Moment kind);     // kind: Cast..., what was activated
    void PopOver(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float t, float a, Moment kind);
    ImU32 PopRim(Moment kind);                                            // its border
    void LandLight(ImDrawList* dl, const ImVec2 q[4], float u, int kind);
    void Spent(const ImVec2 q[4]);
    void DrawSpent(ImDrawList* dl, float dt);      // under the cards in flight

    // The pieces of a card broken in battle, carried to its pile.
    void ShardsTo(const ImVec2 q[4], float tx, float ty);

    // A token filling in from a smoke outline. t = 0..1.
    void SmokeForm(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip180, float t, float dt);
    void SmokeGo(uint32_t code, const ImVec2 q[4], bool flip180);            // a Token leaving: back into smoke
    void Updraft(const ImVec2 q[4], float tilt, float toward);               // off its zone, back to the hand: dust lifted after it
    void FoundLight(ImDrawList* dl, const ImVec2 q[4], float w, float k, uint32_t seed);     // searched: the light on a card out of the Deck
    void TuckShade(ImDrawList* dl, const ImVec2& a, const ImVec2& b, const ImVec2& c, const ImVec2& d, float k);     // dark along a-b, gone at c-d
    void SweepShadow(ImDrawList* dl, const ImVec2 q[4], float up);           // ...and what it leaves on the table as it rises
    void Slam(const ImVec2 q[4], float power, float tilt);                    // a heavy card coming down: dust from under it
    void TableMood(ImDrawList* dl, const ImVec2 c[4], const float rgb[3], float k, bool over);      // the light a Field Spell gives the table
    void CounterPulse(float x, float y, float r, float tilt);                 // where the card a Counter Trap answers lies
    int  CounterStruck();                                                     // once: the link a Counter Trap has just come down on, 0 = none
    // The ribbon of light behind a card on its way back to a hand or Deck. Call it
    // before drawing the card; `key` tells one card's ribbon from another's.
    void ReturnTrail(ImDrawList* dl, uint32_t key, float cx, float cy, float w, float dt, int look = 0);     // 0 gold, 1 dusk, 2 pale
    // The light on the row of whoever may act now. o = the row's back edge, i = the
    // edge facing the middle (left, right on screen); w = how lit, 0..1.
    void TurnGlow(ImDrawList* dl, const ImVec2 o[2], const ImVec2 i[2], bool mine, float w, float strength);
    // A soft pool of light on the mat around a card, `q` in screen order.
    void PoolGlow(ImDrawList* dl, const ImVec2 q[4], uint32_t attr, float seed, float k = 1.0f);

    // ── What happens to a card where it stands ───────────────────────────────
    // Negate: the last of its light goes out and a dark wave rolls off it. Target: a
    // ring of light closes on it and locks (mine = whose effect it is). Stronger and
    // Weaker: its ATK or DEF went up or down; dur = how long the numbers count for.
    // Defend: it was planted in Defense and a shield closes over its front. Strike: it
    // came up into Attack. Taken: it has just arrived under its new owner. For those
    // three mine = whose side it is on.
    // `key` is its zone: controller << 16 | location << 8 | sequence.
    // Set: it has just been laid face-down.
    // Cast...: its effect is activated. Light beats out of it twice: gold for a monster, teal for
    // a Spell, magenta for a Trap.
    enum class Moment : uint8_t { Negate, Target, Stronger, Weaker, Defend, Strike, Taken, Set, Ambush, Manifest, Astral, AstralUnder, CastMonster, CastSpell, CastTrap };
    void StartMoment(Moment kind, uint32_t key, float dur = 0.0f, bool mine = true, uint32_t code = 0);
    bool ArrivalOn();                                // a monster is still making its entrance
    bool MomentsOn();                                // is any running
    void MomentQuad(uint32_t key, const ImVec2 q[4]);  // each frame: where that card is, in screen order
    float MomentAge(Moment kind, uint32_t key);      // seconds in, -1 = not running
    void MomentPose(uint32_t key, float& scale, float& drop);   // the card gives or swells (drop in card heights)
    void DrawMoments(ImDrawList* dl, float dt);
    // The grey of a negated card creeping in off its border. False once it is all in,
    // when the plain wash takes over.
    bool DrainWash(ImDrawList* dl, const ImVec2 q[4], float t, float fade, uint32_t seed);
    // The barrier over a card that cannot be destroyed: gold against battle, violet
    // against card effects (0 no, 1 only sometimes, 2 always). Told every frame where
    // the card stands; it forms when protection arrives and goes when that ends.
    // `flat` = the card is lying still, so its shape says how the table is tilted.
    struct Ward { uint32_t key, code; int battle, effects; bool lying, flat, quiet; };
    void WardSee(const Ward& w, const ImVec2 q[4]);
    bool WardOn(uint32_t key);
    void WardSave(uint32_t key, int kind, bool from_above);     // it takes a blow (1 battle, 2 card effect)
    void WardRide(ImDrawList* dl, uint32_t key, const ImVec2 q[4]);   // drawn on a card in the middle of its swing
    // A blow is still on its way to it: it stays up until then, even if that is its last.
    // One that ends on a blow cracks and falls to pieces; any other just comes away.
    void WardHold(uint32_t key);
    // How else a face-up card stands. Unaffected by effects (0 no, 1 by some, 2 yes): it
    // hovers over a pool of pale light. Kept from attacking or from using its effects:
    // chains wound round it, red and violet. Told every frame, like Ward.
    struct Stand { uint32_t key, code; int unaffected; bool no_attack, no_effects, lying, flat, quiet; float turn = -9.0f; };      // turn: 0 upright .. 1 lying, and q is then the card upright
    void StandSee(const Stand& s, const ImVec2 q[4]);
    bool StandOn(uint32_t key);
    void StandUnder(ImDrawList* dl, uint32_t key, const ImVec2 rest[4], const ImVec2 now[4], float lit);   // before the card: the light it hovers over
    // The card itself where a chain has hold of it: its sides drawn in under the links.
    // False when none does, and it is drawn the plain way. q is in screen order.
    bool DrawPinched(ImDrawList* dl, uint32_t key, ImTextureID tex, const ImVec2 q[4], bool lying, bool flip180, ImU32 tint);
    float HoverRise(uint32_t key);                      // how far up it is, in card heights
    float HoverRest(uint32_t key);                      // the height it breathes about: its numbers stay there, text cannot follow a drift of a pixel smoothly
    void StandRide(ImDrawList* dl, uint32_t key, const ImVec2 q[4]);
    bool PosesOn();                                     // may MomentPose or KnockAt have something for a card
    // A card has been Set at `q`: its shadow closes in and a little smoke comes off its sides.
    void Press(const ImVec2 q[4]);
    void DrawPresses(ImDrawList* dl, float dt);
    // Two monsters meet at (x,y) along (ux,uy). power 0..1 = how far apart they are,
    // won = 1 the attacker, -1 the target, 0 neither. q = where the target lies; attr = whose
    // Attribute lights it (0 = plain gold).
    void Clash(float x, float y, float ux, float uy, float card_h, float power, int won, uint32_t target, const ImVec2* q, uint32_t attr = 0);
    void DrawClashes(ImDrawList* dl, float dt);
    ImVec2 KnockAt(uint32_t key);                       // how far that card is knocked back right now
    // An Xyz Material detached from the monster at `q` (its own TL,TR,BR,BL): drawn out
    // from under it and burned. Returns when its pile should show it, in seconds.
    float SpendMaterial(uint32_t code, bool flip180, const ImVec2 q[4], float tx, float ty);
    void DrawSpends(ImDrawList* dl, float dt);
    // The light of an equip card (kind: 0 Spell, 1 Trap, 2 monster) runs into the monster
    // and wraps round it once. Pending until it has got there.
    void StartEquip(uint32_t from, uint32_t to, int kind);
    bool EquipPending(uint32_t key);
    // The soft shadow of a card held `lift` pixels off the table.
    void DropShadow(ImDrawList* dl, const ImVec2 q[4], float ox, float oy, float g, float al);   // moved by (ox,oy), its edge `g` soft
    void DropShadow(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float ox, float oy, float g, float al);
    void LiftShadow(ImDrawList* dl, const ImVec2 q[4], float lift);
    // A monster changing battle position, u = 0..1 of the turn: how far round it is (1 =
    // Defense), its size, and how far it hangs below its place in card heights.
    struct TurnPose { float turn, scale, drop; };
    TurnPose TurnAt(bool defend, float u);
    static constexpr float kPlantAt = 0.62f, kRiseAt = 0.46f;     // when it hits the table / comes upright
    // A monster changing sides: held in the new owner's light, then drawn over to them.
    // Under is drawn before the card and Over after it. `q` turns with the card and
    // starts out in screen order.
    struct TakeView { ImVec2 q[4], to, wake[12]; float hold, go, t, w, h, lift; bool mine; uint32_t seed; };
    void TakeUnder(ImDrawList* dl, const TakeView& v);
    void TakeOver(ImDrawList* dl, const TakeView& v);
    // ── On the way in ────────────────────────────────────────────────────────
    void AmbushDark(ImDrawList* dl, const ImVec2 q[4], float k, uint32_t seed);      // the shadow it travels in, k = how much
    void MistForm(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], const ImVec2 bank[4], bool flip180, float t, uint32_t seed);    // a card rising out of mist where it lies, t = 0..1
    void AstralGo(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], bool flip180, float u, float dx, float dy, uint32_t seed);   // a card travelling as a window onto the night; (dx,dy) its whole way
    void AstralForm(ImDrawList* dl, ImTextureID tex, const ImVec2 q[4], const ImVec2 bed[4], bool flip180, float t, uint32_t seed);    // the card coming out of it
    void AstralSwap(ImDrawList* dl, ImTextureID was, ImTextureID now, const ImVec2 q[4], const ImVec2 bed[4], bool flip180, float t, uint32_t seed);     // the one on top sinks into it, the one under it comes up out of it
    // One Xyz Monster becoming another: it stands over its materials, light climbs them,
    // and it is forged into the new one. page = what lies under the new one, the top one
    // first; old = which of them is the monster it was. q = the card upright, turn_q = as
    // it lies before it is lifted and once it is down again (null = upright); u = 0..1.
    struct RankView { ImTextureID was, now; const ImTextureID* page; int pages, old; const ImVec2 *q, *turn_q; bool flip180; float u, tilt; uint32_t seed; };
    void RankUp(ImDrawList* dl, const RankView& v);
    // ── Link arrows ──────────────────────────────────────────────────────────
    // A Link Monster's arrows, a bit each: 0 top left, 1 top, 2 top right, 3 left, 4 right,
    // 5 bottom left, 6 bottom, 7 bottom right, as printed. there = it points to a Monster
    // Zone, which lies at z; full = something stands in it.
    struct LinkView { uint32_t key; uint8_t marks, there, full, design; bool flip; ImVec2 z[8][4]; };
    void LinkLit(const LinkView& v, int only = -1, float wait = 0.0f);      // it has landed; or (only) something has at the end of that arrow
    // The arrows it has right now, over the ones printed on it: those it has lost go dark,
    // those it has gained are lit. Each frame, just after its face is drawn. Returns the
    // arrows it has gained since the last frame.
    struct LinkMarks { uint32_t key, code; uint8_t printed, live; int design; bool flip, quiet; };     // design: textures::LinkDesign
    uint8_t MarksSee(ImDrawList* dl, const LinkMarks& v, const ImVec2 q[4]);
    void MarksRide(ImDrawList* dl, uint32_t key, const ImVec2 q[4]);         // the same card, drawn somewhere else (attacking)
    bool LinksOn();
    void LinkSee(uint32_t key, const ImVec2 q[4]);           // each frame: where it lies
    // Two whose arrows point at each other: told every frame while they do. A current runs
    // between those two arrows.
    struct CoEnd { uint32_t key; uint8_t arrow, design; bool flip; };
    void CoLinkSee(const CoEnd& a, const CoEnd& b, bool quiet);
    void DrawLinks(ImDrawList* dl, float dt);
    // ── The strongest monster ────────────────────────────────────────────────
    void BossSee(uint32_t key, uint32_t code, uint32_t attr, float dt);     // each frame: which it is, code 0 = none
    void BossSwell(uint32_t key, float k);                   // it is attacking
    void UnderCard(ImDrawList* dl, uint32_t key, const ImVec2 q[4], float lit, bool flip180);    // just before the card
    // ── A blow in the attacker's Attribute ───────────────────────────────────
    // tilt = how foreshortened the table is; mark = it leaves its mark on the mat.
    void AttrBlow(uint32_t attr, float x, float y, float ux, float uy, float card_h, float power, float tilt, bool mark);
    void DrawBlows(ImDrawList* dl, float dt);
    void Shove(uint32_t key, float dx, float dy);                      // that card is knocked by this much, and settles back
    // The dark that closes in round the last attack: k = how much, all of [mn,mx] but a
    // pocket of light, r wide, along the way from a to b.
    void Dusk(ImDrawList* dl, float k, ImVec2 a, ImVec2 b, float r, float tilt, ImVec2 mn, ImVec2 mx, float soft_left,
              const ImVec4* lit, int nlit);       // lit: spots left in the light (x, y, how far, how much of it 0..1)
    // The Arrow attack style: a forged spearhead on a stream of light, over the table from a
    // to b. tail..tip = how much of that way it lies along (beyond 1 it goes straight on),
    // bow = how far it swings out sideways, hot = 0..1.
    struct SpearView { ImVec2 a, b; float h, tilt, bow, tail, tip, hot, al; };
    void Spear(ImDrawList* dl, const SpearView& v);
    // The blow that ends the duel, landing at (x,y); the view leans in on (x,y) before it.
    void FinalLean(float k, float x, float y);
    void PushIn(float k, float x, float y);                  // a direct attack: the view drawn a little toward (x,y), k = 0..1
    void FinalBlow(float x, float y, float card_h, float tilt, uint32_t attr);
    void FinalStop();
    float FinalAge();                                        // seconds since it landed, < 0 = none
    void DrawFinal(ImDrawList* dl, float dt);
    bool QuakeOn();                                          // the table is being moved, or about to be
    // A picture lying on the table, in pieces small enough for the wave to bend.
    void TableImage(ImDrawList* dl, ImTextureID tex, ImVec2 a, ImVec2 b);
    void Quake(ImVector<ImDrawVert>& v, int from, float left, float soft, int lock0, int lock1);     // moves everything drawn since `from`, but for lock0..lock1
    // ── A card held by someone who does not own it ───────────────────────────
    // Told every frame while it is. owner_up = its owner sits at the top of the screen.
    void TetherSee(uint32_t key, uint32_t code, bool owner_mine, bool owner_up, bool quiet, const ImVec2 q[4]);
    // ── Several destroyed at once ────────────────────────────────────────────
    void WipeStart(float x, float y, float reach, float tilt);     // one wave out from (x,y) over the table
    float WipeReach(float x, float y);                       // when it gets there, in seconds
    // Everything lying on the table: draw it before any zone or card.
    void DrawMat(ImDrawList* dl, float dt);
    // A stopped attack strikes a wall at (x,y), going along the unit vector (ux,uy).
    void WallHit(float x, float y, float ux, float uy, float r);
    void DrawWalls(ImDrawList* dl, float dt);

    // ── Board jolt ───────────────────────────────────────────────────────────
    // A short knock of the whole board: amp in pixels along (dx,dy). A stronger
    // one replaces a weaker one still running.
    void Jolt(float amp, float dx, float dy, bool once = false);     // once: a single knock that eases back, without the rebounds
    ImVec2 JoltOffset(float dt);
}

// Defined in screen_duel.cpp, which owns the per-frame zone log.
// The projected quad (TL,TR,BR,BL) of the logged zone nearest (x,y), with its
// bounding-box centre and mean edge sizes. False in Top Down or off any zone.
bool DuelZoneQuadNear(float x, float y, ImVec2 out_q[4], ImVec2* out_centre, ImVec2* out_size);
// Effects preview (dev aid) only: where an LP bar was last drawn, and a way to
// leave a landing rim at a spot.
bool DuelLpBarAnchor(bool mine, float* cx, float* bottom);
void DuelDevLandRim(float x, float y, float w, float h, int kind);


// ── Card presentation shared by the board and the browser overlays ───────────
// Here for the same reason as the Pv* helpers above: the board pass and the
// browser overlays must present a card identically. A thumbnail that scaled
// differently, or a selection rim pulsing a different green from the one on the
// mat, reads as a bug rather than as a second window.

// The card back, pre-filtered for the size it is about to be drawn at.
//
// Every card-back draw site in this file goes through here rather than calling
// GetUI directly, because the card back is the single most heavily minified
// sprite in the game: a 480x700 source landing in a ~157px hand card is a ~4.5x
// reduction, and it is the one sprite drawn ROTATED, on the arced hands. Four
// linear taps out of ~20 covered texels, with which four shifting as the card
// tilts, is exactly the crawling shimmer that has been reported for four rounds.
//
// Passing the drawn height rather than a fixed size is what makes this safe to
// use everywhere: the previewer and the flip-reveal ask for a large card and get
// the untouched full-resolution texture, while the hand and the zones ask for a
// small one and get an image already at that size. Nothing is softened that was
// not being destroyed anyway.
inline ImTextureID CardBack(float draw_h, int* w, int* h) {
    if (g_pv_on) {                       // lying on the mat it is shorter, but no narrower: between the two
        float qw = 0.0f, qh = 0.0f;
        PvQuadSize(qw, qh);
        if (qw * 1.457f > qh && qh > 1.0f) draw_h *= std::sqrt(qw * 1.457f / qh);
    }
    return ui::NoteBack(textures::GetUICrisp(settings::CardBackTexture(), draw_h, w, h));
}

// Foil (1-based, 0 = none) laid over the FACE the DrawCardFit* calls draw while
// it is set. A draw site sets it from the card's CardInst::foil around its face
// draw and clears it after, so a card back never gets one; a face-down card
// shown through the peek gets it, under the back layer drawn on top.
inline int g_card_foil = 0;
inline int FoilOf(const duel::CardInst& c) { return c.foil > 0 ? c.foil : 0; }
inline float TintAlpha(ImU32 t) { return (float)((t >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f; }

// ── A card part-way through a quarter turn ───────────────────────────────────
// turn = 0 is exactly DrawCardFit's upright card; turn = 1 is exactly
// DrawCardFitRotated's sideways one; anything between is the card rotated that
// fraction of the way, on the mat's plane.
//
// The two end states are not the same shape on the 3D board — an upright card
// is stretched to fill its printed slot, a sideways one keeps its own aspect
// and overhangs the slot — so a plain rotation of either would not arrive at
// the other. Each card axis therefore carries TWO lengths (what it measures
// when it lies along the slot's width, and when it lies along its depth), and
// a corner's position blends them by how far the card has turned:
//
//     u-offset = x·cos·(width along u)  + y·sin·(height along u)
//     v-offset = −x·sin·(width along v) + y·cos·(height along v)
//
// At 0° only the first terms survive (the upright card), at 90° only the second
// (the sideways card), and in between the scaling changes smoothly with the
// angle — which is what makes the turn land without a pop at either end.
//
// It holds for any angle: below 0 or past 1 the card has swung a little too far, and
// 2 is upside down. `open` closes the card on its own long axis, as a flip does.
inline void CardTurnQuad(int tw, int th, ImVec2 dmin, ImVec2 dmax, float turn, float open, ImVec2 P[4]) {
    if (tw <= 0 || th <= 0) { tw = 813; th = 1185; }                 // its picture is not in yet: a card's own shape
    const float ang = turn * 1.5707963f;
    const float cs = std::cos(ang), sn = std::sin(ang);
    const float bw = dmax.x - dmin.x, bh = dmax.y - dmin.y;
    // Card corners TL, TR, BR, BL as (x, y) in half-extents; y runs down.
    const float kx[4] = { -open, open, open, -open };
    static const float ky[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
    bool built = false;
    if (g_pv_on) {
        float qw = 0.0f, qh = 0.0f;
        PvQuadSize(qw, qh);
        const float aw = g_pv_max.x - g_pv_min.x, ah = g_pv_max.y - g_pv_min.y;
        if (qw > 0.0f && qh > 0.0f && aw > 0.0f && ah > 0.0f) {
            const float cu = ((dmin.x + dmax.x) * 0.5f - g_pv_min.x) / aw;
            const float cv = ((dmin.y + dmax.y) * 0.5f - g_pv_min.y) / ah;
            const float ru = bw / aw, rv = bh / ah;
            const float wu = ru * 0.5f;                                  // card WIDTH along u (upright)
            const float hv = rv * 0.5f;                                  // card HEIGHT along v (upright)
            const float hu = (qh * rv) * 0.5f / qw;                      // card HEIGHT along u (sideways)
            const float wv = PvSideShort(qh, tw, th) * ru * 0.5f / qh;   // card WIDTH along v (sideways)
            for (int k = 0; k < 4; ++k)
                P[k] = PvMapUV(cu + kx[k] * cs * wu + ky[k] * sn * hu,
                               cv - kx[k] * sn * wv + ky[k] * cs * hv);
            built = true;
        }
    }
    if (!built) {
        const float sc = (bw / tw < bh / th) ? bw / tw : bh / th;
        const float hw = tw * sc * 0.5f, hh = th * sc * 0.5f;
        const float cx = dmin.x + bw * 0.5f, cy = dmin.y + bh * 0.5f;
        for (int k = 0; k < 4; ++k)
            P[k] = ImVec2(cx + kx[k] * cs * hw + ky[k] * sn * hh,
                          cy - kx[k] * sn * hw + ky[k] * cs * hh);
    }
}
inline float g_card_open = 1.0f;
inline void DrawCardFitTurn(ImDrawList* dl, ImTextureID tex, int tw, int th,
                            ImVec2 dmin, ImVec2 dmax, ImU32 tint, bool flip180, float turn) {
    if (!tex || tw <= 0 || th <= 0) return;
    ImVec2 P[4];
    CardTurnQuad(tw, th, dmin, dmax, turn, g_card_open, P);
    static const ImVec2 kUp[4] = { ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1) }, kDown[4] = { ImVec2(1, 1), ImVec2(0, 1), ImVec2(0, 0), ImVec2(1, 0) };
    ui::CardFace(dl, tex, P, flip180 ? kDown : kUp, tint);
    if (g_card_foil > 0) {
        if (!flip180)
            foils::DrawQuad(dl, g_card_foil, P[0], P[1], P[2], P[3],
                            ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), TintAlpha(tint));
        else
            foils::DrawQuad(dl, g_card_foil, P[0], P[1], P[2], P[3],
                            ImVec2(1, 1), ImVec2(0, 1), ImVec2(0, 0), ImVec2(1, 0), TintAlpha(tint));
    }
}
// While it is set, every DrawCardFit / DrawCardFitRotated call draws the card at
// this fraction of a quarter turn instead. The zone cell sets it for the one
// card that is mid position-change and clears it when the cell is done, so the
// card's face, back, peek layer and tint all turn together without each of
// those draw sites having to know.
static constexpr float kNoTurn = -9.0f;
inline float g_card_turn = kNoTurn;

// Eased 0..1 openness of the two sidebar plaques (battle log, restrictions).
// The layout in screen_duel.cpp advances them and sizes the plaques from
// them; the HUD pass reads them to turn the fold arrow and to hold the
// panel body back until the plaque has room for it.
inline float g_log_fold_t = 1.0f, g_restrict_fold_t = 1.0f;
inline bool  g_panel_folds_loaded = false;

// Aspect-preserving image fit.
inline void DrawCardFit(ImDrawList* dl, ImTextureID tex, int tw, int th,
                        ImVec2 dmin, ImVec2 dmax, ImU32 tint = IM_COL32_WHITE,
                        bool flip180 = false) {
    if (g_card_turn != kNoTurn && tex && tw > 0 && th > 0) {
        DrawCardFitTurn(dl, tex, tw, th, dmin, dmax, tint, flip180, g_card_turn);
        return;
    }
    float bw = dmax.x - dmin.x, bh = dmax.y - dmin.y;
    if (!tex || tw <= 0 || th <= 0) {
        if (g_pv_on)
            dl->AddQuadFilled(PvMap(dmin), PvMap(ImVec2(dmax.x,dmin.y)),
                              PvMap(dmax), PvMap(ImVec2(dmin.x,dmax.y)),
                              theme::U32(theme::HEX_DEEP));
        else
            dl->AddRectFilled(dmin, dmax, theme::U32(theme::HEX_DEEP));
        return;
    }
    float sc = (bw / tw < bh / th) ? bw / tw : bh / th;
    float w = tw * sc, h = th * sc;
    float ox = dmin.x + (bw - w) * 0.5f, oy = dmin.y + (bh - h) * 0.5f;
    // flip180 turns the card upside-down (opponent's cards face away from you).
    ImVec2 uv0 = flip180 ? ImVec2(1, 1) : ImVec2(0, 0);
    ImVec2 uv1 = flip180 ? ImVec2(0, 0) : ImVec2(1, 1);
    if (g_pv_on) {
        // 3D view: fill the mapped slot quad DIRECTLY from the full rect. The printed
        // slot is already card-shaped, so aspect-fitting in flat space and THEN
        // warping double-distorts — that squeezed the foreshortened side piles thin.
        // Mapping the whole rect makes the card fill its slot cleanly.
        ImVec2 a = PvMap(dmin),  b = PvMap(ImVec2(dmax.x, dmin.y));
        ImVec2 c = PvMap(dmax),  d = PvMap(ImVec2(dmin.x, dmax.y));
        const ImVec2 eq[4] = { a, b, c, d };
        const ImVec2 euv[4] = { uv0, ImVec2(uv1.x, uv0.y), uv1, ImVec2(uv0.x, uv1.y) };
        ui::CardFace(dl, tex, eq, euv, tint);
        if (g_card_foil > 0)
            foils::DrawQuad(dl, g_card_foil, a, b, c, d,
                            uv0, ImVec2(uv1.x, uv0.y), uv1, ImVec2(uv0.x, uv1.y), TintAlpha(tint));
    } else {
        const ImVec2 eq[4] = { ImVec2(ox, oy), ImVec2(ox + w, oy), ImVec2(ox + w, oy + h), ImVec2(ox, oy + h) };
        const ImVec2 euv[4] = { uv0, ImVec2(uv1.x, uv0.y), uv1, ImVec2(uv0.x, uv1.y) };
        ui::CardEdge(dl, tex, euv, eq, tint);
        dl->AddImage(tex, ImVec2(ox, oy), ImVec2(ox + w, oy + h), uv0, uv1, tint);
        if (g_card_foil > 0)
            foils::DrawRect(dl, g_card_foil, ImVec2(ox, oy), ImVec2(ox + w, oy + h),
                            TintAlpha(tint), flip180);
    }
}

// Draw a card rotated 90° (sideways, for defense / face-down-defense position).
// The card keeps the SAME on-screen size it would have face-up in Attack position
// in this same zone — the rectangle it would occupy is simply turned a quarter turn
// about its centre. It is meant to overhang the slot left and right; that is what a
// sideways card does on a real table. It is NOT meant to be narrowed to fit.
inline void DrawCardFitRotated(ImDrawList* dl, ImTextureID tex, int tw, int th,
                               ImVec2 dmin, ImVec2 dmax, ImU32 tint = IM_COL32_WHITE,
                               bool flip180 = false) {
    if (g_card_turn != kNoTurn && tex && tw > 0 && th > 0) {
        DrawCardFitTurn(dl, tex, tw, th, dmin, dmax, tint, flip180, g_card_turn);
        return;
    }
    float bw = dmax.x - dmin.x, bh = dmax.y - dmin.y;
    if (!tex || tw <= 0 || th <= 0) {
        dl->AddRectFilled(dmin, dmax, theme::U32(theme::HEX_DEEP));
        return;
    }
    ImVec2 p1, p2, p3, p4;
    bool built = false;
    if (g_pv_on) {
        // 3D Perspective. The card must end up at EXACTLY the size an Attack-position
        // card gets in this same slot, only turned — so the reference is the quad
        // itself (an upright card is drawn quad-sized), never the quad's bounding box.
        //
        // Building the rotated rect in bbox space and pushing it through PvMap — what
        // this used to do — silently ran it through PvMap's shear-dependent horizontal
        // squeeze (see PvMapUV): the card came out compressed to ~81% on a strongly
        // leaning slot and ~95% on a shallow one, so every defense monster looked
        // squashed and no two zones looked squashed alike.
        //
        // Instead: take the quad's own width and height, express the passed rect's
        // centre and size as fractions of the bounding box (so the equip/attack lift,
        // the shake, and the confirm-flip squash all still land), and lay the turned
        // card out in the quad's (u,v). The card's own height becomes the on-screen
        // horizontal extent and vice-versa. hu comes out > 0.5, i.e. the card hangs
        // past the slot's left and right edges — that is correct for a defense monster
        // and matches what Top Down already does.
        float qw = 0.0f, qh = 0.0f;
        PvQuadSize(qw, qh);
        float aw = g_pv_max.x - g_pv_min.x, ah = g_pv_max.y - g_pv_min.y;
        if (qw > 0.0f && qh > 0.0f && aw > 0.0f && ah > 0.0f) {
            float cu = ((dmin.x + dmax.x) * 0.5f - g_pv_min.x) / aw;
            float cv = ((dmin.y + dmax.y) * 0.5f - g_pv_min.y) / ah;
            float ru = bw / aw, rv = bh / ah;      // rect size, relative to the bbox
            float hu = (qh * rv) * 0.5f / qw;      // half of the card's HEIGHT, in u
            // Half of the card's WIDTH, in v. Taken from the zone depth × the art's
            // aspect (see PvSideShort) rather than from qw, so the turned card keeps
            // its own proportions instead of inheriting the slot's foreshortening.
            float hv = PvSideShort(qh, tw, th) * ru * 0.5f / qh;
            p1 = PvMapUV(cu + hu, cv - hv);
            p2 = PvMapUV(cu + hu, cv + hv);
            p3 = PvMapUV(cu - hu, cv + hv);
            p4 = PvMapUV(cu - hu, cv - hv);
            built = true;
        }
    }
    if (!built) {
        // Top Down (and the degenerate-quad guard). Use the UPRIGHT fit scale — the
        // same size DrawCardFit gives a face-up card in this box — then rotate that
        // rectangle 90° about its centre. The horizontal extent (= the card's height)
        // exceeds the zone width, which the zones are already widened for.
        float sc = (bw / tw < bh / th) ? bw / tw : bh / th;
        float w = tw * sc, h = th * sc;       // upright card size
        float cx = dmin.x + bw * 0.5f, cy = dmin.y + bh * 0.5f;
        float hw = w * 0.5f, hh = h * 0.5f;
        p1 = ImVec2(cx + hh, cy - hw);
        p2 = ImVec2(cx + hh, cy + hw);
        p3 = ImVec2(cx - hh, cy + hw);
        p4 = ImVec2(cx - hh, cy - hw);
    }
    // Your defense monsters turn one way; the opponent's (flip180) turn the other,
    // i.e. an extra 180° so their cards face away from you across the table.
    static const ImVec2 kMine[4] = { ImVec2(1, 1), ImVec2(0, 1), ImVec2(0, 0), ImVec2(1, 0) }, kTheirs[4] = { ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1) };
    const ImVec2 eq[4] = { p1, p2, p3, p4 };
    ui::CardFace(dl, tex, eq, flip180 ? kTheirs : kMine, tint);
    if (g_card_foil > 0) {
        if (!flip180)
            foils::DrawQuad(dl, g_card_foil, p1, p2, p3, p4,
                            ImVec2(1,1), ImVec2(0,1), ImVec2(0,0), ImVec2(1,0), TintAlpha(tint));
        else
            foils::DrawQuad(dl, g_card_foil, p1, p2, p3, p4,
                            ImVec2(0,0), ImVec2(1,0), ImVec2(1,1), ImVec2(0,1), TintAlpha(tint));
    }
}

// Return an ImU32 RGBA color that cycles through a narrow band of HSV over time,
// used for the "this card is a valid selection" rim glow. The hue sweeps a small
// arc so the colour reads as one colour at all times but visibly shimmers, and
// the value is pulsed in step so the brightness throbs with it.
//
// `enemy` picks the band: GREEN (~108°..170°, lime → teal) for cards the local
// seat controls, RED (~348°..12°, crimson → scarlet) for the opponent's.
//
// The split is round 251, and the reason is legibility on a full board: "when
// lots of cards are on the field and we want to target/affect a card, when we
// are in the selection process it is difficult to tell whose cards are whose."
// Every valid target used to wear the same green, so on a board with monsters in
// both Extra Monster Zones and a grouped candidate list that mixes zones, the one
// thing you most need to know — is this mine or theirs — was the one thing the
// rim did not say.
//
// ONE function rather than a HueShiftingRed beside the green one, deliberately:
// saturation, the value pulse and both sweep rates are shared by construction, so
// the two bands can never drift into looking like different systems. Only the hue
// centre and its arc differ.
//
// Red's arc straddles the 0/1 wrap, so it is computed unwrapped and folded back —
// ColorConvertHSVtoRGB does not wrap for you, and a negative hue comes out black.
// A soft light in the middle of a card that has been CHOSEN during a selection
// (materials, tributes, targets) — so a picked card reads as picked from across
// the board, not only by its rim getting thicker. A radial fan: bright at the
// centre, fading to nothing at the ellipse's edge, with a tight white core over
// a wider warm one. It breathes slowly; no sweep, no lines.
//   c        the card's centre on screen
//   rx, ry   the glow's half-extents (about the card's own half-size)
// ── A picked card's beam of light ────────────────────────────────────────────
// A card already chosen in a selection gets a coloured rim, and a summon material
// or tribute a column of light rising from its centre, in the colour its Summon's
// orbs have (dfx::Orb), so what has been picked, and for what, reads at a glance. On the 3D field the column stands up off the
// tilted board: it leans the way upright things do in that perspective (away
// from the board's centre line, more towards the sides) and is sized by the
// zone, so far zones get a shorter beam. In the 2D view and in the hand it
// simply rises up the screen. The pool at its foot is squashed onto the board.
constexpr ImU32 kSelectedCyan = IM_COL32(64, 214, 255, 255);

struct SelectBeam {
    ImVec2 base;      // the card's centre
    ImVec2 up;        // base -> top of the beam, on screen
    float  w;         // beam width at its foot
    float  prx, pry;  // the pool of light on the card
    ImVec2 q[4];      // the card itself
    dfx::Orb kind;    // which Summon it is for: the light is made of what the orb will be
    uint32_t key;     // which card, so its light can grow in and die away
};
// The colour of a picked card's rim: its Summon's for a material, cyan otherwise.
ImU32 PickedRim();
// Lights whose card is no longer picked, dying away. Once a frame, after them all.
void DrawSelectFades(ImDrawList* dl);
// Field beams are queued and drawn once every field card is down, so a zone
// drawn later cannot cover the beam of the one in front of it.
inline std::vector<SelectBeam>& SelectBeams() { static std::vector<SelectBeam> v; return v; }

void DrawSelectBeam(ImDrawList* dl, const SelectBeam& b);

inline ImU32 HueShiftingSelect(bool enemy, float alpha) {
    float t = (float)ImGui::GetTime();
    float h;
    if (enemy) {
        // 0.967..1.033 → ~348°..12°. The arc is deliberately narrower than the
        // green one: the reds either side of pure red run to orange on one edge
        // and magenta on the other, and both of those stop reading as "danger".
        h = 0.967f + 0.033f + 0.033f * std::sin(t * 2.6f);
        if (h >= 1.0f) h -= 1.0f;
    } else {
        // Hue: 0..1 maps to 0..360°. 0.30..0.47 covers ~108°..170° (lime → teal).
        h = 0.30f + 0.085f + 0.085f * std::sin(t * 2.6f);
    }
    float s = 0.78f;
    float v = 0.85f + 0.15f * std::sin(t * 3.4f);
    // The red band is run a little hotter. At the same S/V a mid red reads as
    // muddy brown against this board's near-black felt, where the green does not.
    if (enemy) { s = 0.88f; v = 0.90f + 0.10f * std::sin(t * 3.4f); }
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB(h, s, v, r, g, b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, alpha));
}

// The original name, kept as the "mine" case so nothing that only ever draws the
// local seat's own cards has to grow an argument it would always pass false.
inline ImU32 HueShiftingGreen(float alpha) { return HueShiftingSelect(false, alpha); }

// ── Who is allowed to see what ───────────────────────────────────────────────
// Whether the LOCAL player is allowed to see this card's identity, i.e. whether
// it is public knowledge to us. Face-up cards are public to everyone; our own
// cards we always know — except the Deck, whose order is hidden even from its
// owner. A face-down card we don't own (or any face-down deck card) stays hidden,
// so the preview never leaks the opponent's Set cards or anyone's deck order.
//
// Moved here from screen_duel.cpp in round 251 (shared with the browsers). It was
// file-static, which is exactly how the selection browser came to draw the
// opponent's Set cards face-up while the board three inches away drew their
// backs: the rule existed, and the other file could not reach it.
// What EVERYONE at the table may see — the spectator's whole rule. Nobody's
// private knowledge counts: a hand card only once it is public, the Deck and
// Extra Deck only their face-up cards (a face-up Pendulum), and anything else when it is
// face-up or was seen face-up (Set after being face-up, a revealed Set card).
inline bool PublicCanSee(const duel::CardInst& c, uint8_t location) {
    if (c.id == 0) return false;
    const uint8_t loc = (uint8_t)(location & 0x7F);
    if (loc == 0x02) return c.pub;               // hand
    if (loc == 0x01) return c.face_up;           // deck: only a face-up card
    if (loc == 0x40) return c.face_up;           // extra deck: face-up pendulums only
    return c.face_up || c.known;
}

inline bool LocalCanSee(const duel::CardInst& c, int controller, uint8_t location) {
    // A spectator owns no seat, so nothing is "your own" — only public cards.
    if (engine::IsSpectator()) return PublicCanSee(c, location);
    if (c.id == 0) return false;
    if (c.face_up) return true;                 // face-up = public knowledge
    if (location == 0x01 /* deck */) return false;
    // Already seen it? Then it stays seen. A monster Set face-down by an effect
    // (Book of Moon and friends) was public a moment ago — both players watched it
    // happen — so hiding it again reads as the client forgetting. `known` latches
    // on when a card is face-up and dies with the instance, so a card that leaves
    // the field and returns is correctly unknown again. (See CardInst::known.)
    if (c.known) return true;
    return controller == engine::LocalSeat();   // your own private (set / hand / etc.)
}

// The board cell a (controller, location, sequence) triple names, or nullptr when
// the triple does not name a FIELD zone. Only the zones a card can be Set in are
// resolved — monster zones (including the two Extra Monster Zones at sequence
// 5/6) and the spell & trap row (including the Field zone at 5 and the two
// Pendulum zones at 6/7). Hand, Deck, GY, Banished and Extra deliberately return
// nullptr; see CandidateIdentityHidden for why.
inline const duel::CardInst* FieldCellAt(int controller, uint8_t location,
                                         uint32_t sequence) {
    if (controller < 0 || controller > 1) return nullptr;
    const duel::Board& b = duel::Current().players[controller];
    if (location == 0x04) {                       // monster zones
        if (sequence < 5) return &b.monster[sequence];
        if (sequence < 7) return &b.extra_mon[sequence - 5];
        return nullptr;
    }
    if (location == 0x08) {                       // spell & trap zones
        if (sequence < 5) return &b.spell[sequence];
        if (sequence == 5) return &b.field;
        if (sequence < 8) return &b.pzone[sequence - 6];
        return nullptr;
    }
    return nullptr;
}

// Foil of the copy at (controller, location, sequence) when it is still card
// `id` — the previewer's hovered instance. 0 when the slot names no single copy.
inline int FoilAt(int controller, uint8_t location, uint32_t sequence, uint32_t id) {
    if (controller < 0 || controller > 1 || id == 0) return 0;
    const duel::CardInst* c = FieldCellAt(controller, location, sequence);
    const duel::Board& b = duel::Current().players[controller];
    const std::vector<duel::CardInst>* pile =
        location == 0x02 ? &b.hand  : location == 0x10 ? &b.grave :
        location == 0x20 ? &b.banish : location == 0x40 ? &b.extra : nullptr;
    // A pile destination with no index (0xFFFF) means the card that just landed
    // on top of it.
    if (!c && pile && !pile->empty())
        c = sequence < pile->size() ? &(*pile)[sequence]
          : sequence == 0xFFFFu    ? &pile->back() : nullptr;
    return (c && c->id == id) ? duel::FoilFor(controller, *c) : 0;
}

// Should a SELECTION CANDIDATE be drawn as a card back rather than its art?
//
// Round 251: "my friend was setting his cards facedown, and i had no public
// knowledge on those cards and what they were. but when i went to target cards on
// the field, it showed what the cards were instead of their back covers."
//
// The rules core sends the real passcode for every candidate it offers, including
// a face-down card on the field, because it has to identify the card somehow. The
// board pass already knew not to draw it — the browsers did not, and showed the
// front of every candidate. Targeting an opponent's Set card is supposed to be a
// blind choice, so that is a straight information leak.
//
// PER LOCATION, and the per-location reasoning is the whole subtlety. It is
// tempting to run every candidate through LocalCanSee and be done, and that is
// wrong: for a Deck or an opposing Hand candidate, the act of being OFFERED is
// itself the reveal, and hiding those turns a search into a row of anonymous backs
// or makes a reveal-and-pick prompt unanswerable. The locations where the core can
// legitimately offer a card whose identity you are still not entitled to are the
// field zones and the banish pile — a Set monster and a face-down banish. The
// body below takes each location in turn and says why it does or does not gate.
// Should a card SITTING IN A PILE be drawn as a back rather than its art?
//
// The pile viewers stand on the CardInst itself, so unlike a selection candidate
// there is nothing to resolve — this is just LocalCanSee with the one location
// that needs it named. Scoped to banished (0x20): the Deck and Extra Deck viewers
// have their own rules about what they show, and the GY is public to both players.
//
// Two viewers were carrying an identical copy of this pair of lines; one helper
// beside the other visibility rules means all three live in one file.
inline bool PileCardIdentityHidden(const duel::CardInst& c, int owner, uint8_t location) {
    // A spectator gets the public rule in EVERY pile, the Deck and Extra Deck
    // included; a player keeps the per-pile rules those viewers already have.
    if (engine::IsSpectator()) return !PublicCanSee(c, location);
    return (location & 0x7F) == 0x20 && !LocalCanSee(c, owner, 0x20);
}

// A pile browser's title. A spectator owns neither side, so "Your Deck" would be
// a lie: it is named by where it sits on their screen instead.
inline const char* PileTitle(const char* player, const char* spectator) {
    return engine::IsSpectator() ? spectator : player;
}

inline bool CandidateIdentityHidden(uint8_t location, uint32_t sequence,
                                    uint8_t controller, uint32_t code) {
    // The overlay bit rides along on a location byte (0x84 is "Xyz material on a
    // monster"), so mask it the way ActivationBlockedAt does. The one caller today
    // filters those out before asking, but this is shared, and a future caller
    // passing 0x84 should not silently get "not hidden".
    const uint8_t loc = (uint8_t)(location & 0x7F);

    if (loc == 0x04 || loc == 0x08) {             // monster / spell-trap zones
        const duel::CardInst* c = FieldCellAt((int)controller, loc, sequence);
        if (!c || c->id == 0) return false;       // empty or desynced cell
        return !LocalCanSee(*c, (int)controller, loc);
    }

    if (loc == 0x20) {                            // banished
        // Face-down banishment is real hidden information — it is the entire point
        // of the mechanic — and the core offers face-down banished cards as
        // targets (Burial from a Different Dimension and friends), so this is the
        // same leak as the field one wearing a different location byte.
        //
        // Resolved by CODE, not by sequence, and that is not a shortcut: the pile
        // vectors are not sequence-aligned. EngineRemoveAt pulls the FIRST entry
        // matching a code out of the pile (duel_state.cpp, rm_first), so every
        // removal shifts everything after it and the core's sequence stops naming
        // an index almost immediately.
        //
        // So ask the question that needs no index: is ANY copy of this code in
        // that player's banish pile one we are allowed to see? If so, hiding this
        // one buys nothing — an identical card is already public on the board. If
        // every copy is face-down and not ours, hide it.
        const duel::Board& b = duel::Current().players[controller & 1];
        bool found = false;
        for (const duel::CardInst& c : b.banish) {
            if (c.id != code) continue;
            found = true;
            if (LocalCanSee(c, (int)controller, loc)) return false;
        }
        return found;                             // not in our mirror → show it
    }

    // ── Everything else shows, and each exclusion is load-bearing ─────────────
    // Deck (0x01): LocalCanSee refuses a deck card even to its OWNER, because a
    //   deck's order is secret. Gating searches on it would turn every "add 1
    //   monster from your Deck to your hand" into a row of anonymous backs.
    // Hand (0x02): an opposing hand card is only ever offered to you because an
    //   effect revealed it. Hiding it makes the prompt unanswerable.
    // GY (0x10): public to both players by construction — nothing to hide.
    // Extra Deck (0x40): deliberately left showing, and this one is a JUDGEMENT,
    //   not an oversight. The mirror does mark every Extra Deck card
    //   face-down/not-known (duel_state.cpp), so LocalCanSee would hide the
    //   opponent's — but the effects that make you pick out of an opponent's Extra
    //   Deck reveal it as part of resolving, and MSG_CONFIRM_CARDS does NOT latch
    //   `known` on a pile card (duel_engine.cpp routes Deck/Extra reveals to the
    //   "Revealed Cards" strip instead). So hiding it would break those prompts
    //   with no reveal path left to rescue them — a certain functional regression
    //   traded against a leak nobody has hit. Revisit with a real card in hand: if
    //   one turns up, the fix is to latch `known` on the reveal and then add 0x40
    //   here, in that order.
    return false;
}


// ── The gilded UI toolkit ────────────────────────────────────────────────────
// The palette and the procedural frame/plaque/rule recipes from
// UI_Engine_Spec.txt, drawn rather than stretched from images so they scale to
// any size. Shared because the board, the HUD panels and the overlays all wear
// the same chrome — a panel drawn with a different gold ramp in one of them
// reads as a rendering fault, not as a different window.
namespace duelui {
    // Core palette (RGB hex; pair with theme::U32(hex, alpha)).
    constexpr uint32_t GOLD_HI   = 0xFBF0C4;  // pale gold highlight
    constexpr uint32_t GOLD      = 0xE7C873;  // gold
    constexpr uint32_t GOLD_MID  = 0xCAA252;  // gold (mid)
    constexpr uint32_t GOLD_DEEP = 0x9C742F;  // deep gold
    constexpr uint32_t GOLD_BRNZ = 0xB9893B;  // bronze-gold
    constexpr uint32_t ENGRAVE   = 0x241608;  // engrave outline
    constexpr uint32_t ENGRAVE2  = 0x33220E;  // engrave (lighter)
    constexpr uint32_t GOLD_BRT  = 0xEFD79A;  // bright inner ring
    constexpr uint32_t GOLD_INR  = 0x6B461B;  // dark inner ring
    constexpr uint32_t MAROON_HI = 0x2A1014;  // maroon panel top
    constexpr uint32_t MAROON_LO = 0x160A0C;  // maroon panel bottom
    constexpr uint32_t PANEL_BLK = 0x0E0709;  // panel black
    constexpr uint32_t CRIMSON   = 0xD2242C;  // crimson accent
    // Card text in the previewer. Brightened from the old parchment 0xE9DCC0
    // (luminance 221) to 0xF6F2E8 (242) — near-white, but keeping a trace of warmth
    // so it still sits with the gold/crimson UI instead of glaring against it.
    // Effect text is the thing you read most in a duel; it should be legible first
    // and thematic second.
    constexpr uint32_t PARCH     = 0xF6F2E8;  // parchment text (bright)
    constexpr uint32_t PARCH_DIM = 0xDCD5C6;  // parchment dim  (brightened to match)
    constexpr uint32_t YOU_BLUE  = 0x4A78C8;  // player accent
    constexpr uint32_t T_MON     = 0xD2242C;  // monster red
    constexpr uint32_t T_SPL     = 0x1F9A52;  // spell green
    constexpr uint32_t T_TRP     = 0x8A2BB0;  // trap purple

    // Engraved gilded text: a dark engrave outline + a vertical gold gradient on
    // the glyphs (true gradient via vertex shading). Falls back gracefully.
    //
    // engrave_scale / engrave_alpha thin the dark rim without touching the glyph.
    // Both default to today's behaviour, so every existing caller is bit-for-bit
    // unchanged; they exist because the engrave is proportional to `size`, and at
    // the sizes the LP counters use, 0.06 × size is a 3 px black halo that reads
    // as a heavy outline rather than as an engraved edge. Scaling the offset down
    // (it floors at 1 px, so it can't vanish) and lightening the dark makes the
    // same treatment read as depth instead of as a border.
    inline void GoldText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                         const char* text, uint32_t top = GOLD_HI,
                         uint32_t bot = GOLD_BRNZ, bool engrave = true,
                         float engrave_scale = 1.0f, float engrave_alpha = 1.0f) {
        // One implementation, in skin. This was a byte-for-byte second copy of
        // skin's own GoldText — same 8-way engrave, same per-vertex gradient,
        // same palette constants — which meant the duel's numerals and the deck
        // editor's card-info panel could drift apart despite being required to
        // match. Kept as a named forwarder so duelui's eighteen call sites and
        // its local palette defaults read exactly as before.
        skin::GildedText(dl, font, size, pos, text, top, bot,
                         engrave, engrave_scale, engrave_alpha);
    }

    // Colour of a plaque's top sheen at height `y`, given the ramp's own top and
    // bottom. Exactly the ramp AddRectFilledMultiColor used to produce on its own —
    // MAROON_HI to MAROON_LO with alpha falling 1→0 — pulled out as a function so
    // the sheen can be drawn in pieces without any piece drifting in colour.
    inline ImU32 SheenAt(float y, float top, float bottom) {
        float t = (bottom > top) ? (y - top) / (bottom - top) : 1.0f;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        auto ch = [t](int shift) -> uint32_t {
            float a = (float)((MAROON_HI >> shift) & 0xFFu);
            float b = (float)((MAROON_LO >> shift) & 0xFFu);
            return (uint32_t)(a + (b - a) * t + 0.5f);
        };
        return theme::U32((ch(16) << 16) | (ch(8) << 8) | ch(0), 1.0f - t);
    }

    // Plaque (LP bar / button / medallion): maroon vertical gradient, gold border
    // (1px dark outer + 2px gold), inner accent glow, rounded.
    inline void Plaque(ImDrawList* dl, ImVec2 mn, ImVec2 mx,
                       uint32_t accent_rgb, float rounding) {
        dl->AddRectFilled(mn, mx, theme::U32(MAROON_LO), rounding);
        // Top sheen (upper half lighter maroon, fading down).
        //
        // This used to be ONE rect inset horizontally by the corner radius, because
        // AddRectFilledMultiColor can't round its corners and a full-width sheen
        // would poke sharp corners past the rounded gold border. The cost of that
        // shortcut was a dark vertical strip running the full height of the lit
        // half, down BOTH sides of every plaque — the previewer, the battle log and
        // Player Restrictions all wear it, and against the lit centre it reads as a
        // grey stripe rather than as part of the panel.
        //
        // Fixed by splitting it at the corner radius. Below the radius the plaque is
        // already full width, so the sheen is one plain edge-to-edge rect. WITHIN
        // the radius it's stepped: a short stack of slices whose horizontal inset
        // follows the corner ARC, so the sheen hugs the rounded border instead of
        // stopping short of it in a straight line. A single inset rect left a dark
        // square in each top corner — that's the leftover the user saw after the
        // first pass at this.
        //
        // SheenAt reproduces the old AddRectFilledMultiColor ramp exactly (colour
        // MAROON_HI→MAROON_LO, alpha 1→0, linear over mn.y→mid.y), so slicing it
        // changes where the sheen reaches, never how it looks along the way.
        ImVec2 mid(mx.x, (mn.y + mx.y) * 0.5f);
        float band = rounding;
        if (band > mid.y - mn.y) band = mid.y - mn.y;
        if (band < 0.0f)         band = 0.0f;

        if (band > 0.0f) {
            // ~2px per step is under the eye's threshold against a 2px gold border
            // drawn over the outer edge afterwards; clamped so tiny plaques (icon
            // buttons) don't pay for slices they can't show.
            // Capped at 5, down from 10. The slices exist to keep the sheen from
            // overhanging the rounded corner, and the inset they follow is a
            // circular arc — over a band only `rounding` pixels tall, five steps
            // already track that arc to well under a pixel of error. The upper
            // five were paying four extra AddRectFilledMultiColor calls per
            // plaque for a difference nothing can resolve, and plaques are drawn
            // by the dozen: every LP bar, every icon button, the previewer, the
            // battle log and Player Restrictions all route through here.
            int slices = (int)(band / 2.0f);
            if (slices < 3) slices = 3;
            if (slices > 5) slices = 5;
            for (int i = 0; i < slices; ++i) {
                float y0 = mn.y + band * (float)i       / (float)slices;
                float y1 = mn.y + band * (float)(i + 1) / (float)slices;
                // Inset measured at the slice's TOP edge — its widest point on the
                // arc — so a slice can never overhang the curve.
                float dy = y0 - mn.y;
                float rr = rounding * rounding - (rounding - dy) * (rounding - dy);
                float k  = rounding - std::sqrt(rr > 0.0f ? rr : 0.0f);
                ImU32 c0 = SheenAt(y0, mn.y, mid.y);
                ImU32 c1 = SheenAt(y1, mn.y, mid.y);
                dl->AddRectFilledMultiColor(ImVec2(mn.x + k, y0), ImVec2(mx.x - k, y1),
                                            c0, c0, c1, c1);
            }
        }
        if (mid.y > mn.y + band) {
            ImU32 c0 = SheenAt(mn.y + band, mn.y, mid.y);
            ImU32 c1 = SheenAt(mid.y,       mn.y, mid.y);
            dl->AddRectFilledMultiColor(ImVec2(mn.x, mn.y + band), ImVec2(mx.x, mid.y),
                                        c0, c0, c1, c1);
        }
        // inner accent glow
        float ri = rounding > S(2.0f) ? rounding - S(2.0f) : 0.0f;
        dl->AddRect(ImVec2(mn.x+S(2),mn.y+S(2)), ImVec2(mx.x-S(2),mx.y-S(2)),
                    theme::U32(accent_rgb, 0.20f), ri, 0, S(3.0f));
        // gold border: 1px dark outer + 2px gold
        dl->AddRect(mn, mx, theme::U32(ENGRAVE2), rounding, 0, S(1.0f));
        float rg = rounding > S(1.0f) ? rounding - S(1.0f) : 0.0f;
        dl->AddRect(ImVec2(mn.x+S(1),mn.y+S(1)), ImVec2(mx.x-S(1),mx.y-S(1)),
                    theme::U32(GOLD_MID), rg, 0, S(2.0f));
    }

    // ── Gold scrollbar, for every list that sits on a plaque ─────────────────
    // ImGui's stock scrollbar is a flat GREY grab riding a translucent near-black
    // track. On a maroon plaque that reads as two things that don't belong: a grey
    // stripe welded to the panel's right edge, and a grey wash under it where the
    // track dims the plaque. There is no app-level ImGui scrollbar theme in this
    // codebase (the deck editor rolls its own locally), so every duel panel got the
    // stock look by default.
    //
    // The track goes fully TRANSPARENT rather than being recoloured: the plaque is
    // already the right colour, and painting a flat fill over it would mismatch
    // wherever the sheen above is brighter than the body below. Nothing to match if
    // there's nothing drawn. The grab picks up the same gold the previewer's card
    // name uses, and the bar is slimmed from ImGui's default 14px so it stops
    // eating a visible column of the list.
    //
    // Push BEFORE BeginChild and pop AFTER EndChild — the scrollbar is drawn during
    // EndChild, so a pop in between would take the stock colours right back.
    inline void PushScroll() {
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,          theme::Col(theme::HEX_BLACK, 0.28f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,        theme::Col(theme::HEX_DP_GOLD, 0.42f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, theme::Col(theme::HEX_DP_GOLD, 0.72f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive,  theme::Col(theme::HEX_DP_GOLD_HI, 0.95f));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,     S(12.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, S(5.0f));
    }
    inline void PopScroll() {
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(4);
    }

    // Ornate 4-ring gold border.
    //
    // The `flourishes` parameter is kept so the dozens of call sites that pass it
    // still compile, but it no longer does anything: the corner sprite it used to
    // gate has been removed from the game. Deleting the parameter would have
    // meant touching every call for no gain, and leaving it named honestly is
    // better than leaving a dead sprite lookup running four times per panel.
    inline void GoldBorder(ImDrawList* dl, ImVec2 mn, ImVec2 mx, bool flourishes = true) {
        (void)flourishes;
        auto inset = [&](float p, uint32_t c, float th){
            dl->AddRect(ImVec2(mn.x+S(p),mn.y+S(p)), ImVec2(mx.x-S(p),mx.y-S(p)),
                        theme::U32(c), S(2.0f), 0, S(th));
        };
        inset(0.0f, ENGRAVE2, 1.0f);
        inset(1.0f, GOLD_DEEP, 2.0f);
        inset(3.0f, GOLD_BRT,  1.0f);
        inset(4.0f, GOLD_INR,  1.0f);
    }
} // namespace duelui

// the previewer just kept showing whatever you looked at last — which reads as the
// hover being broken. With this it shows the CARD BACK and blank details, i.e. it
// tells you honestly that there IS a card and you can't see it.
constexpr uint32_t kHoverCardBack = 0xFFFFFFFFu;

// ─────────────────────────────────────────────────────────────────────────────
// Folded height of either sidebar plaque — the title row and nothing else. The
// title sits at +S(6) and stands S(17) tall, so this is that plus the plaque's
// own lower bevel; it deliberately does NOT include the ornament underline,
// which belongs to the body and folds away with it.
//
// UNSCALED, because it's fed through S() at each use like every other geometry
// constant in this file. Both plaques and the layout that positions them read
// it, which is the whole reason it isn't three separate magic numbers: the
// restrictions panel is placed from the log's height, so a folded log that
// measured differently to where the log actually stopped would leave a seam.
// ─────────────────────────────────────────────────────────────────────────────
constexpr float kPanelFoldedH = 30.0f;

struct WrapLine { int b, e; };

// ── Wrap memo ────────────────────────────────────────────────────────────────
// Word-wrapping is not cheap: CalcWordWrapPosition walks the string glyph by
// glyph, looking each one up in the font and accumulating advances, and it is
// called once per resulting LINE. A card's effect text is commonly 400-900 bytes
// and wraps to a dozen or more lines, so the previewer was doing a few thousand
// glyph lookups every single frame — for a block of text that had not changed in
// any way since the previous frame. With a card hovered (and for 2.5 s after any
// effect activation) that ran at the display's full refresh rate.
//
// The wrap depends on exactly four things: the string, the font, the size, and
// the wrap width. Remember them alongside the result and the whole computation
// collapses to one comparison on all but the frame the hovered card, the window
// width, or the UI scale actually changes. The string compare is a memcmp of a
// few hundred bytes against a warm buffer — orders of magnitude below what it
// replaces.
//
// One slot is enough: this is a previewer, and it draws ONE card's text per
// frame. The deck editor keeps its own separate memo for its own previewer.
inline std::vector<WrapLine> g_spot_lines;
inline std::string           g_spot_text;
inline const ImFont*         g_spot_font   = nullptr;
inline float                 g_spot_fsz    = -1.0f;
inline float                 g_spot_wrap_w = -1.0f;

// Card text with one sentence lit and the rest dimmed — the effect-spotlight
// readout. Shared by the info panel and the board's own hover text.
inline void DrawSpotlitCardText(const std::string& text, int hl_a, int hl_b,
                                ImU32 normal_col, float t, bool scroll_into_view = false) {
    ImFont* font   = ImGui::GetFont();
    float   fsz    = ImGui::GetFontSize();
    float   lh     = ImGui::GetTextLineHeight();
    ImVec2  origin = ImGui::GetCursorScreenPos();
    // Content-space Y (unaffected by the child window's current scroll offset) of
    // this text block's top — the coordinate space ImGui::SetScrollY() expects.
    float   content_top = ImGui::GetCursorPos().y;
    float   wrap_w = ImGui::GetContentRegionAvail().x;
    if (wrap_w < 8.0f) wrap_w = 8.0f;

    const char* base = text.c_str();
    const char* end  = base + text.size();

    // Re-wrap only when something the wrap actually depends on has changed.
    if (g_spot_font != font || g_spot_fsz != fsz || g_spot_wrap_w != wrap_w ||
        g_spot_text != text) {
        g_spot_font   = font;
        g_spot_fsz    = fsz;
        g_spot_wrap_w = wrap_w;
        g_spot_text   = text;

        g_spot_lines.clear();
        const char* p = base;
        if (p == end) g_spot_lines.push_back({0, 0});
        while (p < end) {
            const char* wrap = font->CalcWordWrapPosition(fsz, p, end, wrap_w);
            if (wrap <= p) wrap = p + 1;                 // guarantee forward progress
            g_spot_lines.push_back({ (int)(p - base), (int)(wrap - base) });
            p = wrap;
            while (p < end && *p == ' ') ++p;            // swallow spaces at the break
            if (p < end && *p == '\n') ++p;              // and a hard newline
        }
    }
    // Named `lines` so the drawing code below is untouched. The memo holds byte
    // OFFSETS, never pointers, so it stays valid against this frame's `base`.
    const std::vector<WrapLine>& lines = g_spot_lines;
    int nlines = (int)lines.size();

    auto measure = [&](int b, int e) -> float {
        if (e <= b) return 0.0f;
        return font->CalcTextSizeA(fsz, FLT_MAX, 0.0f, base + b, base + e).x;
    };

    // Reserve the vertical space this block will occupy — raw AddText calls
    // don't move ImGui's own layout cursor, so later content (the OK button,
    // whatever comes after) would otherwise land right on top of this text.
    float total_h = (float)nlines * lh;
    ImGui::Dummy(ImVec2(wrap_w, total_h > 1.0f ? total_h : 1.0f));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool has_hl = (hl_a >= 0 && hl_b > hl_a);
    if (has_hl && scroll_into_view) {
        // Which wrapped line does the highlight START on? A long card's effect
        // text can run well past the visible box, so jump the scroll there
        // instead of leaving the player to hunt for it below the fold.
        int hl_line = nlines > 0 ? nlines - 1 : 0;
        for (int li = 0; li < nlines; ++li)
            if (hl_a >= lines[li].b && hl_a < lines[li].e) { hl_line = li; break; }
        float target = content_top + (float)hl_line * lh - lh;   // ~1 line of context above
        if (target < 0.0f) target = 0.0f;
        ImGui::SetScrollY(target);
    }
    if (!has_hl) {
        for (int li = 0; li < nlines; ++li) {
            ImVec2 p(origin.x, origin.y + (float)li * lh);
            dl->AddText(font, fsz, p, normal_col, base + lines[li].b, base + lines[li].e);
        }
        return;
    }

    float pulse    = 0.5f + 0.5f * std::sin(t * 3.2f);
    ImU32 glow_out = theme::U32(theme::HEX_WHITE, 0.05f + 0.08f * pulse);
    ImU32 glow_in  = theme::U32(theme::HEX_WHITE, 0.12f + 0.16f * pulse);
    ImU32 hi_txt   = theme::U32(theme::HEX_WHITE, 0.72f + 0.28f * pulse);

    // Soft layered glow BEHIND the matched lines (two padded passes fake a
    // blur — ImGui has no blur primitive) — drawn before any text.
    for (int li = 0; li < nlines; ++li) {
        int lb = lines[li].b, le = lines[li].e;
        int s = std::max(hl_a, lb), e2 = std::min(hl_b, le);
        if (s >= e2) continue;
        float x0 = origin.x + measure(lb, s);
        float x1 = origin.x + measure(lb, e2);
        float y  = origin.y + (float)li * lh;
        dl->AddRectFilled(ImVec2(x0 - S(5.f), y - S(2.f)), ImVec2(x1 + S(5.f), y + lh + S(2.f)),
                          glow_out, S(4.f));
        dl->AddRectFilled(ImVec2(x0 - S(2.f), y),          ImVec2(x1 + S(2.f), y + lh),
                          glow_in,  S(3.f));
    }
    // Text on top: each line split into up to 3 runs (before / highlighted /
    // after) so a span that starts or ends mid-line still reads correctly.
    for (int li = 0; li < nlines; ++li) {
        int lb = lines[li].b, le = lines[li].e;
        ImVec2 p(origin.x, origin.y + (float)li * lh);
        int s = std::max(hl_a, lb), e2 = std::min(hl_b, le);
        if (s >= e2) {
            dl->AddText(font, fsz, p, normal_col, base + lb, base + le);
            continue;
        }
        if (lb < s) dl->AddText(font, fsz, p, normal_col, base + lb, base + s);
        ImVec2 pm(origin.x + measure(lb, s), p.y);
        dl->AddText(font, fsz, pm, hi_txt, base + s, base + e2);
        if (e2 < le) {
            ImVec2 pe(origin.x + measure(lb, e2), p.y);
            dl->AddText(font, fsz, pe, normal_col, base + e2, base + le);
        }
    }
}

// The look every duel prompt shares (screen_duel_prompts.cpp).
namespace prompt {
    ImFont* Body();
    ImFont* Label();
    ImU32   Mix(uint32_t a, uint32_t b, float t, float al = 1.0f);
    // The alpha of everything drawn into `dl` from vertex `from` on, times k.
    void FadeFrom(ImDrawList* dl, int from, float k);
    // A key to press: dark, lit in its own colour under the pointer and while it is on.
    // Returns its box in a, b.
    bool Tile(const char* id, float w, float h, uint32_t hex, bool on, ImVec2& a, ImVec2& b);
    // The picture of a card at height h, or a quiet plate while it loads.
    void Thumb(ImDrawList* dl, uint32_t code, const ImVec2& p, float w, float h);

    inline float kPad() { return theme::S(20.0f); }
    // The window: a heading, the card that asks and a line under the heading (each may be
    // left out), and `top`, where its own content starts. title null = no heading at all.
    struct Win { ImDrawList* dl = nullptr; ImVec2 p; float W = 0, H = 0, top = 0, fade = 1; int v0 = 0, fv0 = 0; bool fresh = false, anew = false, on_card = false; };
    float HeadH(uint32_t card, const char* sub);
    void  Begin(Win& w, const char* id, float W, float H, ImVec2 centre, const char* title, const char* right, uint32_t card, const char* sub);
    void  End(Win& w);

    // Cards in one row, from left to right in their order, in named groups. `across` of
    // them are shown and the rest scroll. `at` holds a place for each card, `heads` one for
    // the name of each group.
    struct Flow { std::vector<ImVec2> at, heads; float step = 0, w = 0, shown = 0, h = 0, view = 0; bool more = false; };
    Flow   Lay(const std::vector<int>& groups, float cw, float ch, float gap, float between, float label, int across);
    float  FlowW(const Flow& f);                              // the width of the window for it
    ImVec2 BeginFlow(Win& w, const Flow& f, const char* id);  // returns where its corner is on the screen
    void   EndFlow(Win& w, const Flow& f, ImVec2 o);
    void   GroupHead(const char* text, ImVec2 p, float w);

    // One or two buttons along the bottom, `first` the one that goes ahead. 1 or 2 when pressed.
    int   Foot(Win& w, const char* first, const char* second, bool first_ready);
    float FootH();
    // How much of the card selection being asked for is picked, for its window or banner.
    std::string PickCount();
    // A count on a plate, its corner at p. Text that starts with the number: "2 / 3".
    inline float CountH() { return theme::S(30.0f); }
    float CountW(const char* text);
    void  Count(ImDrawList* dl, const char* id, const char* text, ImVec2 p);
} // namespace prompt

} // namespace kaidan
