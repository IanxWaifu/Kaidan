// ─────────────────────────────────────────────────────────────────────────────
// screen_duel_cutins.cpp — the five Extra-Deck summon cut-ins, split out of
// screen_duel.cpp.
//
// All five are drawn live from their designs (ui/cutin_fx), driven only by
// ScreenDuel's own *_cutin_t_ animation timers. If the GPU setup for them
// fails, a cut-in simply does not play; the summon itself is unaffected.
//
// This group was chosen as the first split precisely because it is the part of
// the duel screen that touches nothing else: no duel state, and — unlike the
// summon bloom and activation glow next door — none of the Pv* perspective
// helpers, whose per-frame globals are the real coupling that keeps the rest of
// screen_duel.cpp in one piece. Every method here is already declared on
// ScreenDuel in screens/all_screens.hpp, so no header changed.
// ─────────────────────────────────────────────────────────────────────────────
#include "screens/all_screens.hpp"
#include "ui/theme.hpp"
#include "ui/cutin_fx.hpp"
#include "ui/signature_fx.hpp"
#include "ui/settings_overlay.hpp"

#include "duel_engine.hpp"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace kaidan {

using theme::S;

// ── Live cut-ins (ui/cutin_fx) ────────────────────────────────────────────────
// The cut-ins are drawn from their designs. The design's effect centre (fcx, fcy of its frame) sits on the
// centre of the board as drawn (board_cx_/board_cy_: the BP slot's middle,
// which in the 3D view is well above the flat mat rectangle's centre), and it
// grows in over the first 14%.
//
// Size: at its widest moment each cut-in reaches the mat's side edges on the
// board centre's row (mat_l..mat_r). kReach is how far that is in each
// design, measured from its frames: the half-width of its light (any channel
// 12/255 or brighter) from the effect centre at the widest frame, as a
// fraction of the frame's height. A design whose light already spreads past
// the mat at the old size (the Link's streaks, the Synchro's burst) keeps
// that size (`size`, a multiple of the mat art's height); none shrinks.
// Returns true once the cut-in has finished (or cannot play at all), so the
// caller clears its timer.
static bool DrawLiveCutin(ImDrawList* dl, cutin_fx::Kind kind, float t,
                          float fcx, float fcy, float aspect, float size,
                          float anchor_x, float anchor_y, float art_h,
                          float mat_l, float mat_r) {
    if (!cutin_fx::Available()) return true;
    const float dur = cutin_fx::Duration(kind);
    if (t >= dur) return true;
    // Ritual 270/960 (3D camera; 262/960 straight down in the flat view),
    // Fusion 204/640, Xyz 214/640, Synchro 274/640, Link 254/480.
    static const float kReach[5] = { 0.281f, 0.319f, 0.334f, 0.428f, 0.529f };
    float reach = kReach[(int)kind];
    if (kind == cutin_fx::Kind::Ritual && !settings::Is3DPerspective()) reach = 0.273f;
    float fit_h = art_h * size;
    const float half = std::min(anchor_x - mat_l, mat_r - anchor_x);
    if (half > 0.0f) fit_h = std::max(fit_h, half / reach);
    const float prog   = t / dur;
    const float emerge = prog < 0.14f ? (0.78f + 0.22f * (prog / 0.14f)) : 1.0f;
    const float chh  = fit_h * emerge;
    const float cwid = chh * aspect;
    const ImVec2 pmin(anchor_x - fcx * cwid, anchor_y - fcy * chh);
    // Dev: with a cut-in fired by KAIDAN_DEV_FIRE_CUTIN, log where it lands.
    static const bool s_dev_log = std::getenv("KAIDAN_DEV_FIRE_CUTIN") != nullptr;
    static bool s_logged = false;
    if (s_dev_log && !s_logged && emerge >= 1.0f) {
        s_logged = true;
        engine::DebugLog("[cutin] board centre %.1f,%.1f mat h %.1f edges %.1f..%.1f  frame %.1f,%.1f %.1fx%.1f  display %.0fx%.0f\n",
                         anchor_x, anchor_y, art_h, mat_l, mat_r, pmin.x, pmin.y, cwid, chh,
                         ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
    }
    cutin_fx::Draw(dl, kind, t, pmin, ImVec2(pmin.x + cwid, pmin.y + chh));
    return false;
}

// ── Ritual-summon cut-in ──────────────────────────────────────────────────────
// The magic circle of ritual_final.html, 2.36 s, its 600x960 frame with the
// circle's centre at (0.50, 0.69) on the BP slot; the pillar of light rises
// above it and is gone well inside the window. In the 3D view the circle is
// seen from a lower, closer camera than the mat's, so it lies back on the
// table in depth; in the flat view it is round.
void ScreenDuel::RenderRitualCutin(ImDrawList* dl) {
    if (ritual_cutin_t_ < 0.0f) return;
    if (DrawLiveCutin(dl, cutin_fx::Kind::Ritual, ritual_cutin_t_, 0.50f, 0.69f, 600.0f / 960.0f, 1.15f,
                      board_cx_, board_cy_, matart_h_, board_l_, board_r_))
        ritual_cutin_t_ = -1.0f;
}

// ── Fusion / Synchro / Link / Xyz cut-ins ─────────────────────────────────────
// Each design's frame is centred on its effect (0.50, 0.50), so the effect sits
// on the BP slot. Fusion, Synchro and Xyz use 400x640 frames, Link a square one.
void ScreenDuel::RenderFusionCutin(ImDrawList* dl) {
    if (fusion_cutin_t_ < 0.0f) return;
    if (DrawLiveCutin(dl, cutin_fx::Kind::Fusion, fusion_cutin_t_, 0.50f, 0.50f, 400.0f / 640.0f, 1.60f,
                      board_cx_, board_cy_, matart_h_, board_l_, board_r_))
        fusion_cutin_t_ = -1.0f;
}

void ScreenDuel::RenderSynchroCutin(ImDrawList* dl) {
    if (synchro_cutin_t_ < 0.0f) return;
    if (DrawLiveCutin(dl, cutin_fx::Kind::Synchro, synchro_cutin_t_, 0.50f, 0.50f, 400.0f / 640.0f, 1.60f,
                      board_cx_, board_cy_, matart_h_, board_l_, board_r_))
        synchro_cutin_t_ = -1.0f;
}

void ScreenDuel::RenderLinkCutin(ImDrawList* dl) {
    if (link_cutin_t_ < 0.0f) return;
    if (DrawLiveCutin(dl, cutin_fx::Kind::Link, link_cutin_t_, 0.50f, 0.50f, 1.0f, 1.60f,
                      board_cx_, board_cy_, matart_h_, board_l_, board_r_))
        link_cutin_t_ = -1.0f;
}

// The gravity well of xyz_final.html, 2.6 s.
void ScreenDuel::RenderXyzCutin(ImDrawList* dl) {
    if (xyz_cutin_t_ < 0.0f) return;
    if (DrawLiveCutin(dl, cutin_fx::Kind::Xyz, xyz_cutin_t_, 0.50f, 0.50f, 400.0f / 640.0f, 1.60f,
                      board_cx_, board_cy_, matart_h_, board_l_, board_r_))
        xyz_cutin_t_ = -1.0f;
}

// ── A card's own cut-in ─────────────────────────────────────────────────────
// It starts once its picture is in memory, which it is long before if the card
// was in a Deck seen at the start; one that is still not there after a second
// and a half is let go rather than played over the next move.
void ScreenDuel::RenderOwnCutin(ImDrawList* dl) {
    if (!own_cutin_on_) return;
    const float dt = ImGui::GetIO().DeltaTime;
    const int ready = signature_fx::Ready(own_which_);
    if (own_cutin_t_ < 0.0f || ready == 1) own_cutin_t_ += dt;
    else own_wait_ += dt;
    if (ready < 0 || own_wait_ > 1.5f || own_cutin_t_ >= (own_rises_ ? signature_fx::RiseDuration(own_which_) : signature_fx::Duration(own_which_))) { own_cutin_on_ = false; return; }
    // Above every panel, so the whole duel darkens alike; under the settings if they are open.
    if (!settings::IsOpen()) dl = ImGui::GetForegroundDrawList();
    if (own_rises_) signature_fx::Rise(own_which_, dl, own_cutin_t_, board_cx_, board_cy_);      // it comes up off the mat
    else if (own_cutin_t_ >= 0.0f) signature_fx::Draw(own_which_, dl, own_cutin_t_, board_cx_, board_cy_, !settings::Is3DPerspective());
}

} // namespace kaidan
