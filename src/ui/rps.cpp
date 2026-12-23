// ─────────────────────────────────────────────────────────────────────────────
// rps.cpp  —  the pre-duel Rock / Paper / Scissors roll (see ui/rps.hpp)
// ─────────────────────────────────────────────────────────────────────────────
#include "ui/rps.hpp"
#include "ui/theme.hpp"
#include "ui/skin.hpp"
#include "ui/fonts.hpp"
#include "ui/textures.hpp"
#include "ui/rps_clash.hpp"
#include "ui/settings_overlay.hpp"
#include "audio/sfx.hpp"
#include "duel_engine.hpp"   // engine::DebugLog

#include "imgui.h"

#include <cstdio>
#include <cstring>
#include <cfloat>    // FLT_MAX — CalcTextSizeA's "no wrap" width
#include <cmath>

namespace kaidan::rps {

using theme::S;

namespace {

// The Clash runs 1.5 s on a tie and 1.6 s on a win (rps_clash.cpp); the host
// holds Reveal a little longer so a guest a few frames behind still sees the
// end pose settle before the winner's choice appears.
constexpr uint32_t kRevealMs = 1800;

// The card art, in throw order. 560x816 like every other card face.
const char* const kArt[3] = {
    "cards/card_rock", "cards/card_paper", "cards/card_scissors"
};
constexpr float kCardAspect = 816.0f / 560.0f;

// DEV ONLY: DevRender's stand-in for the pointer resting on a throw card (the
// window backend overwrites a simulated pointer every frame).
int g_dev_hover = -1;

ImU32 Gold(float a)   { return theme::U32(theme::HEX_DP_GOLD,    a); }
ImU32 GoldHi(float a) { return theme::U32(theme::HEX_DP_GOLD_HI, a); }
ImU32 Ink(float a)    { return theme::U32(theme::HEX_DP_INK,     a); }
ImU32 Muted(float a)  { return theme::U32(theme::HEX_DP_MUTED,   a); }

ImFont* Head() { return fonts::Label ? fonts::Label : ImGui::GetFont(); }
ImFont* Body() { return fonts::Body  ? fonts::Body  : ImGui::GetFont(); }

void CenterText(ImDrawList* dl, ImFont* f, float sz, float cx, float y,
                ImU32 col, const char* text) {
    const float w = f->CalcTextSizeA(sz, FLT_MAX, 0.0f, text).x;
    dl->AddText(f, sz, ImVec2(cx - w * 0.5f, y), col, text);
}

// ── The nameplate ────────────────────────────────────────────────────────────
//
// The throw's name is part of the art now: ROCK / PAPER / SCISSORS are baked
// into the plate across each card's lower third, in the frame's own silver with
// a crimson glow and small gems either side. Drawing it here as well would
// print the word twice, so the card is drawn as it is. The plain name below is
// only for a card whose art has not loaded.

// The Clash's sounds, by cue.
void PlayCue(clash::Sound c) {
    using clash::Sound;
    switch (c) {
        case Sound::CardSlide:   sfx::Play(sfx::Id::RpsCardSlide); break;
        case Sound::CardFlip:    sfx::Play(sfx::Id::RpsCardFlip); break;
        case Sound::RockWin:     sfx::Play(sfx::Id::RpsRockWin); break;
        case Sound::ScissorsWin: sfx::Play(sfx::Id::RpsScissorsWin); break;
        case Sound::PaperWin:    sfx::Play(sfx::Id::RpsPaperWin); break;
        case Sound::RockTie:     sfx::Play(sfx::Id::RpsRockTie); break;
        case Sound::ScissorsTie: sfx::Play(sfx::Id::RpsScissorsTie); break;
        case Sound::PaperTie:    sfx::Play(sfx::Id::RpsPaperTie); break;
    }
}

// One card face, fitted to its true aspect (560x816) and centred inside the box
// it is given, so a box of the wrong shape yields a smaller card rather than a
// stretched one. The caller sizes its boxes from the same aspect, so in practice
// the fit is exact and the hit test matches the picture.
// `lit` runs 0..1 so the gold edge can ease in and out with the hover.
void DrawCard(ImDrawList* dl, int t, ImVec2 a, ImVec2 b, float alpha, float lit) {
    const float bw = b.x - a.x, bh = b.y - a.y;
    float w = bw, h = w * kCardAspect;
    if (h > bh) { h = bh; w = h / kCardAspect; }
    const float cx = (a.x + b.x) * 0.5f, cy = (a.y + b.y) * 0.5f;
    const ImVec2 p(cx - w * 0.5f, cy - h * 0.5f), q(cx + w * 0.5f, cy + h * 0.5f);

    int tw = 0, th = 0;
    ImTextureID tex = (t >= 0 && t < 3) ? textures::GetUICrisp(kArt[t], h, &tw, &th) : 0;
    dl->AddRectFilled(p, q, theme::U32(theme::HEX_BLACK, 0.45f * alpha), S(5.0f));
    if (tex) {
        dl->AddImage(tex, p, q, ImVec2(0, 0), ImVec2(1, 1),
                     IM_COL32(255, 255, 255, (int)(alpha * 255.0f + 0.5f)));
    } else {
        // The art has not landed (or is missing): the name still reads, so a
        // throw is never a blank rectangle you have to guess at.
        CenterText(dl, Head(), S(15.0f), cx, cy - S(8.0f),
                   Muted(alpha), t >= 0 && t < 3 ? ThrowName(t) : "?");
    }
    if (lit > 0.01f) {
        ui::skin::GlowRect(dl, p, q, GoldHi(0.35f * alpha * lit), S(6.0f), S(5.0f));
        dl->AddRect(p, q, GoldHi(alpha * lit), S(5.0f), 0, S(2.0f));
    }
    if (lit < 0.99f) {
        dl->AddRect(p, q, Gold(0.45f * alpha * (1.0f - lit)), S(5.0f), 0, S(1.0f));
    }
}

} // namespace

// ── Rules ────────────────────────────────────────────────────────────────────
int Beats(int a, int b) {
    if (a < 0 || b < 0 || a > 2 || b > 2) return 0;
    if (a == b) return 0;
    return ((a - b + 3) % 3 == 1) ? 1 : -1;
}

const char* ThrowName(int t) {
    switch (t) {
        case kRock:     return "ROCK";
        case kPaper:    return "PAPER";
        case kScissors: return "SCISSORS";
        default:        return "";
    }
}

uint32_t RevealMs() { return kRevealMs; }

// ── Wire ─────────────────────────────────────────────────────────────────────
std::string Encode(const State& s) {
    char b[96];
    std::snprintf(b, sizeof(b), "%d %d %d %d %d %d %d",
                  (int)s.phase, s.round, s.thrown[0], s.thrown[1],
                  s.winner, s.choice, s.first);
    return std::string(b);
}

bool Decode(const char* body, State& out) {
    if (!body) return false;
    int ph = 0, rd = 1, t0 = kNone, t1 = kNone, w = -1, c = -1, f = -1;
    if (std::sscanf(body, "%d %d %d %d %d %d %d", &ph, &rd, &t0, &t1, &w, &c, &f) != 7)
        return false;
    if (ph < 0 || ph > (int)Phase::Done) return false;
    out.phase  = (Phase)ph;
    out.round  = (rd < 1) ? 1 : rd;
    // Clamped rather than trusted: these arrive from another machine and index
    // the art table.
    auto clamp_throw = [](int v) { return (v >= 0 && v <= 2) ? v : kNone; };
    out.thrown[0] = clamp_throw(t0);
    out.thrown[1] = clamp_throw(t1);
    out.winner = (w == 0 || w == 1) ? w : -1;
    out.choice = (c == 0 || c == 1) ? c : -1;
    out.first  = (f == 0 || f == 1) ? f : -1;
    return true;
}

// ── Host-side machine ────────────────────────────────────────────────────────
State Start(uint32_t now_ms) {
    State s;
    s.phase    = Phase::Throwing;
    s.round    = 1;
    s.phase_ms = now_ms;
    return s;
}

bool HostThrow(State& s, int contestant, int t, uint32_t now_ms) {
    if (s.phase != Phase::Throwing) return false;
    if (contestant != 0 && contestant != 1) return false;
    if (t < 0 || t > 2) return false;
    if (s.thrown[contestant] != kNone) return false;   // no changing your mind
    s.thrown[contestant] = t;
    if (s.thrown[0] != kNone && s.thrown[1] != kNone) {
        s.phase    = Phase::Reveal;
        s.phase_ms = now_ms;
    }
    return true;
}

bool HostChoice(State& s, int contestant, int choice, uint32_t now_ms) {
    if (s.phase != Phase::Choosing) return false;
    if (contestant != s.winner) return false;          // only the winner picks
    if (choice != 0 && choice != 1) return false;
    s.choice   = choice;
    // choice 0 = "I go first" → the winner's team takes turn 1.
    s.first    = (choice == 0) ? s.winner : (1 - s.winner);
    s.phase    = Phase::Done;
    s.phase_ms = now_ms;
    return true;
}

bool HostTick(State& s, uint32_t now_ms) {
    if (s.phase != Phase::Reveal) return false;
    if (now_ms - s.phase_ms < kRevealMs) return false;

    const int r = Beats(s.thrown[0], s.thrown[1]);
    if (r == 0) {
        // Stalemate: same round again, both hands cleared. The round counter is
        // what tells the players the screen is not simply stuck.
        ++s.round;
        s.thrown[0] = s.thrown[1] = kNone;
        s.phase     = Phase::Throwing;
    } else {
        s.winner = (r > 0) ? 0 : 1;
        s.phase  = Phase::Choosing;
    }
    s.phase_ms = now_ms;
    return true;
}

// ── UI ───────────────────────────────────────────────────────────────────────
Input Render(const State& s, int me, int my_side, bool tag, uint32_t arrived_ms,
             const char* name_a, const char* name_b, float sw, float sh) {
    Input in;
    if (s.phase == Phase::Idle) return in;

    // Its own window so the items below are real, clickable ImGui items rather
    // than draw-list rectangles the lobby behind can steal clicks from. Modal in
    // effect: it covers the screen and nothing under it is reachable.
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##rps_overlay", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Dim everything behind it.
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(sw, sh), IM_COL32(0, 0, 0, 175));

    // ── The panel ────────────────────────────────────────────────────────────
    const float pw = (sw < S(760.0f)) ? sw - S(40.0f) : S(760.0f);
    const float ph = (sh < S(520.0f)) ? sh - S(30.0f) : S(520.0f);
    const ImVec2 a((sw - pw) * 0.5f, (sh - ph) * 0.5f);
    const ImVec2 b(a.x + pw, a.y + ph);
    ui::skin::DpPanel(dl, a, b);

    const float cx = (a.x + b.x) * 0.5f;
    float y = a.y + S(26.0f);

    // ── Title ────────────────────────────────────────────────────────────────
    {
        const float tsz = S(23.0f);
        const char* t = "WHO GOES FIRST";
        const float tw = ui::skin::TrackedTextWidth(Head(), tsz, t, S(5.0f));
        ui::skin::TrackedText(dl, Head(), tsz, ImVec2(cx - tw * 0.5f, y), Ink(1.0f),
                              t, S(5.0f));
        y += tsz + S(8.0f);
        // No round counter: one throw decides it, and a tie simply throws
        // again — The Clash's Deadlock already says what happened.
        const char* sub = "ROCK PAPER SCISSORS";
        const float ssz = S(12.5f);
        const float subw = ui::skin::TrackedTextWidth(Body(), ssz, sub, S(2.4f));
        ui::skin::TrackedText(dl, Body(), ssz, ImVec2(cx - subw * 0.5f, y),
                              Muted(1.0f), sub, S(2.4f));
        y += ssz + S(16.0f);
        ImGui::SetCursorScreenPos(ImVec2(a.x + S(24.0f), y));
        ui::skin::DpRule(pw - S(48.0f));
        y += S(14.0f);
    }

    const bool watching = (me != 0 && me != 1);

    if (s.phase == Phase::Throwing) {
        // ── Pick one ─────────────────────────────────────────────────────────
        const float gap = S(18.0f);
        const float band_h = b.y - S(84.0f) - y;
        float cw = (pw - S(60.0f) - gap * 2.0f) / 3.0f;
        if (cw * kCardAspect > band_h) cw = band_h / kCardAspect;
        const float chh = cw * kCardAspect;
        const float row_w = cw * 3.0f + gap * 2.0f;
        const float x0 = cx - row_w * 0.5f;
        const float cy = y + band_h * 0.5f;

        const bool locked = watching || (me >= 0 && s.thrown[me] != kNone);
        // ── Hover and pick feedback ─────────────────────────────────────────
        // UI state, so it eases frame to frame: a hovered card lifts a little
        // and a sheen crosses it once; the picked card presses in, its gold
        // edge comes up, and the other two dim away rather than snap.
        static float  s_hov[3]   = { 0, 0, 0 };
        static float  s_lit[3]   = { 0, 0, 0 };
        static float  s_dim[3]   = { 1, 1, 1 };
        static bool   s_was[3]   = { false, false, false };
        static double s_shine[3] = { -9, -9, -9 };
        static double s_press[3] = { -9, -9, -9 };
        static bool   s_mine[3]  = { false, false, false };
        const double  tnow = ImGui::GetTime();
        const float   dt = ImGui::GetIO().DeltaTime;
        const float   ease = 1.0f - std::exp(-dt * 16.0f);
        for (int t = 0; t < 3; ++t) {
            const ImVec2 ca(x0 + (cw + gap) * (float)t, cy - chh * 0.5f);
            const ImVec2 cb(ca.x + cw, ca.y + chh);
            bool hot = false;
            if (!locked) {
                ImGui::SetCursorScreenPos(ca);
                ImGui::PushID(t);
                if (ImGui::InvisibleButton("##rpsc", ImVec2(cw, chh))) in.thrown = t;
                hot = ImGui::IsItemHovered() || g_dev_hover == t;
                if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ImGui::PopID();
            }
            const bool mine_locked = (me >= 0 && s.thrown[me] == t) || in.thrown == t;
            if (hot && !s_was[t]) s_shine[t] = tnow;
            if (mine_locked && !s_mine[t]) s_press[t] = tnow;
            s_was[t] = hot; s_mine[t] = mine_locked;
            s_hov[t] += ((hot && !mine_locked ? 1.0f : 0.0f) - s_hov[t]) * ease;
            s_lit[t] += ((hot || mine_locked ? 1.0f : 0.0f) - s_lit[t]) * ease;
            s_dim[t] += ((locked && !mine_locked ? 0.42f : 1.0f) - s_dim[t]) * ease;

            // Lift and grow on hover; a quick press when picked.
            const float pu = (float)((tnow - s_press[t]) / 0.22);
            const float press = (pu >= 0.0f && pu < 1.0f) ? -0.04f * std::sin(3.14159265f * pu) : 0.0f;
            const float sc = 1.0f + 0.035f * s_hov[t] + press;
            const float lift = S(7.0f) * s_hov[t];
            const ImVec2 mc((ca.x + cb.x) * 0.5f, (ca.y + cb.y) * 0.5f - lift);
            const ImVec2 hs(cw * 0.5f * sc, chh * 0.5f * sc);
            const ImVec2 da(mc.x - hs.x, mc.y - hs.y), db(mc.x + hs.x, mc.y + hs.y);
            // No caption under the card: the name is ON the card now, in the
            // plate the art carries.
            DrawCard(dl, t, da, db, s_dim[t], s_lit[t]);
            const float su = (float)((tnow - s_shine[t]) / 0.55);
            if (su > 0.0f && su < 1.0f)
                clash::Sheen(dl, da, db, su, 0.26f * std::sin(3.14159265f * su) * s_dim[t]);
            if (mine_locked && pu >= 0.0f && pu < 2.0f)
                clash::Sheen(dl, da, db, pu * 0.5f, 0.30f * std::sin(3.14159265f * pu * 0.5f));
        }

        // Who the machine is still waiting on. Named, because "waiting" with no
        // name is indistinguishable from a hung lobby.
        const char* waiting = nullptr;
        if (s.thrown[0] == kNone && s.thrown[1] == kNone) waiting = "WAITING FOR BOTH DUELISTS";
        else if (s.thrown[0] == kNone)                    waiting = name_a;
        else if (s.thrown[1] == kNone)                    waiting = name_b;
        char line[96];
        if (waiting && (s.thrown[0] == kNone && s.thrown[1] == kNone))
            std::snprintf(line, sizeof(line), "%s", waiting);
        else if (waiting)
            std::snprintf(line, sizeof(line), "WAITING FOR %s", waiting);
        else
            std::snprintf(line, sizeof(line), " ");
        const float lsz = S(13.0f);
        const float lw = ui::skin::TrackedTextWidth(Body(), lsz, line, S(2.2f));
        ui::skin::TrackedText(dl, Body(), lsz, ImVec2(cx - lw * 0.5f, b.y - S(44.0f)),
                              Muted(1.0f), line, S(2.2f));
    }
    else if (s.phase == Phase::Reveal || s.phase == Phase::Choosing ||
             s.phase == Phase::Done) {
        // ── The Clash ────────────────────────────────────────────────────────
        // The reveal's clock. While Reveal is up it is this client's own time
        // since the reveal ARRIVED (the host's phase_ms is its uptime and means
        // nothing here). After it — the winner's choice, Done — the same clock
        // carries on, at 2.5x if this client was still mid-animation when the
        // host moved on, so a slow link finishes the motion quickly instead of
        // having it cut off. A client that never saw the reveal at all (joined
        // late) starts on the end pose. Either way the end pose is then held
        // unchanged until the curtain takes it.
        const int t0 = s.thrown[0], t1 = s.thrown[1];
        const float total = clash::Total(t0, t1);
        const double now = ImGui::GetTime();
        static float  s_sec = -1.0f;
        static double s_at  = 0.0;
        static int    s_key = -1;
        const int key = s.round * 16 + (t0 + 1) * 4 + (t1 + 1);
        float sec;
        if (s.phase == Phase::Reveal)
            sec = (float)((uint32_t)(now * 1000.0) - arrived_ms) / 1000.0f;
        else if (key == s_key && s_sec >= 0.0f)
            sec = s_sec + (float)(now - s_at) * 2.5f;
        else
            sec = total;
        if (sec > total) sec = total;
        if (sec < 0.0f)  sec = 0.0f;
        s_sec = sec; s_at = now; s_key = key;

        // ── The Clash's sounds ──────────────────────────────────────────────
        // Each cue fires once, as this reveal's clock passes it, and only while
        // the reveal is playing in real time. The 2.5x catch-up after the host
        // moves on stays silent (the sounds would be out of step with it), and
        // a cue more than a few frames stale — a hitch, a late arrival — is
        // skipped rather than played behind the picture.
        static int      s_cue_key = -1, s_cue_next = 0;
        static uint32_t s_cue_arrived = 0;
        if (s.phase == Phase::Reveal) {
            if (s_cue_key != key || s_cue_arrived != arrived_ms) {
                s_cue_key = key; s_cue_arrived = arrived_ms; s_cue_next = 0;
            }
            clash::Cue cues[4];
            const int nc = clash::Cues(t0, t1, cues);
            // Fire on the frame BEFORE a cue's moment when the next frame would
            // land past it: the mixer's own buffer adds about a frame of delay,
            // so this puts the blow on the contact rather than a frame behind.
            float lead = ImGui::GetIO().DeltaTime;
            if (lead > 0.05f) lead = 0.05f;
            while (s_cue_next < nc && sec + lead >= cues[s_cue_next].at) {
                const float late = sec - cues[s_cue_next].at;
                if (late < 0.15f) PlayCue(cues[s_cue_next].sound);
                engine::DebugLog("[rps] cue %d at %.3f (%s, %.0f ms late)\n",
                                 (int)cues[s_cue_next].sound, cues[s_cue_next].at,
                                 late < 0.15f ? "played" : "skipped", late * 1000.0f);
                ++s_cue_next;
            }
        }
        const clash::Verdict vd = clash::VerdictAt(t0, t1, sec);
        const int r = Beats(t0, t1);
        const int win = (r > 0) ? 0 : (r < 0 ? 1 : -1);

        // ── The footer is solved BEFORE the cards ────────────────────────────
        //
        // The verdict line and the choice buttons used to be placed from b.y
        // independently — b.y - S(60) for the text, b.y - S(40) - bh/2 for the
        // row — and at DpButtonH() = S(34) those two spans overlap by S(17).
        // "AIMER WINS" was drawn UNDER the buttons and showed through the gap
        // between them as "R WINS", which is the clipping in Aimer's round-218
        // screenshot. They are one stacked footer now, measured from the bottom
        // rim upwards, so they cannot collide however DpButtonH() is retuned.
        const bool choosing = (s.phase == Phase::Choosing);
        const float bh    = ui::skin::DpButtonH();
        const float vsz   = S(19.0f);
        const float rim   = S(22.0f);                 // clear of the panel rim
        const float btn_y = b.y - rim - bh;
        // ONE geometry for all three phases, buttons or no buttons.
        //
        // ver_y used to drop by bh + S(14) the moment the choice row went away,
        // and everything above it is measured DOWN from ver_y — so band_h grew,
        // cw grew with it, and the two thrown hands jumped bigger and lower on
        // the single frame Choosing became Done. Aimer: "the players are prompted
        // who goes first and second, but then RPS images pop up again". They are
        // the same images; they were resizing.
        //
        // The row's height is now reserved whether or not anything is drawn in
        // it, so the reveal is laid out once and nothing below the title moves
        // again until the curtain takes the whole thing away. Reveal -> Choosing
        // had the same jump in reverse, and this is the same line that fixes it.
        const float ver_y = btn_y - S(14.0f) - vsz;

        // What is left is the cards' band, less the room the two captions need:
        // the duelist's NAME sits S(22) above each card and the throw's name
        // S(7) below it, and neither was being reserved — which is why the names
        // were sitting on the rule in the same screenshot.
        const float name_h = S(28.0f);
        // Was S(7) + S(12) + S(6), reserving the throw caption that used to sit
        // under each card. The caption is on the card now, so the whole of that
        // strip goes back to the cards and they are drawn that much larger.
        const float cap_h  = 0.0f;
        const float band_y = y + name_h;
        const float band_h = (ver_y - S(12.0f)) - band_y - cap_h;
        const float gap = S(40.0f);
        float cw = (pw - S(80.0f) - gap) * 0.5f;
        if (cw * kCardAspect > band_h) cw = band_h / kCardAspect;
        // Headroom for the motion: the winner grows and the loser spins
        // aside, and neither may touch the names above or the verdict below.
        cw *= 0.92f;
        const float chh = cw * kCardAspect;
        const float cy = band_y + band_h * 0.5f;
        const float lx = cx - gap * 0.5f - cw, rx = cx + gap * 0.5f;

        clash::Layout L;
        L.slot[0] = ImVec2(lx + cw * 0.5f, cy);
        L.slot[1] = ImVec2(rx + cw * 0.5f, cy);
        L.hw = cw * 0.5f; L.hh = chh * 0.5f;
        L.mid_x = cx;
        ImTextureID faces[3];
        for (int i = 0; i < 3; ++i) faces[i] = textures::GetUICrisp(kArt[i], chh);
        const char* back_name = settings::CardBackTexture();
        ImTextureID back = back_name ? textures::GetUICrisp(back_name, chh) : 0;
        const uint32_t seed = 0x6B41u ^ (uint32_t)(s.round * 977 + t0 * 31 + t1 * 7);
        clash::Draw(dl, L, t0, t1, seed, sec, back, faces);

        // The DUELISTS' names stay put above their slots while the cards move;
        // the winner's turns gold as the verdict lands.
        for (int c = 0; c < 2; ++c) {
            const bool lit = (c == win) && vd.show;
            CenterText(dl, Head(), S(14.0f), L.slot[c].x, cy - chh * 0.5f - S(28.0f),
                       lit ? GoldHi(vd.alpha) : Ink(0.85f), (c == 0) ? name_a : name_b);
            if (lit && vd.alpha < 1.0f)
                CenterText(dl, Head(), S(14.0f), L.slot[c].x, cy - chh * 0.5f - S(28.0f),
                           Ink(0.85f * (1.0f - vd.alpha)), (c == 0) ? name_a : name_b);
        }

        // ── The verdict line ─────────────────────────────────────────────────
        char verdict[96] = "";
        float v_alpha = 1.0f, v_scale = 1.0f, v_rule = 1.0f;
        bool stalemate = false;
        if (s.phase == Phase::Reveal) {
            if (vd.show) {
                v_alpha = vd.alpha; v_scale = vd.scale; v_rule = vd.rule;
                if (r == 0) { std::snprintf(verdict, sizeof(verdict), "STALEMATE"); stalemate = true; }
                else std::snprintf(verdict, sizeof(verdict), "%s WINS", (r > 0) ? name_a : name_b);
            }
        } else if (s.phase == Phase::Choosing) {
            std::snprintf(verdict, sizeof(verdict), "%s WINS",
                          (s.winner == 0) ? name_a : name_b);
        } else if (tag && my_side >= 0) {
            // ── Whose TEAM, from where the player is sitting ─────────────────
            //
            // A name is the wrong unit here and, in a Double room, actively
            // misleading: it is the A seat's name, so the B-seat player on the
            // winning team read someone else's name and had to work out that it
            // meant them. Aimer: "once someone selects go first we need to see it
            // say which team is going first."
            //
            // my_side rather than `me`, and that is the whole reason it is a
            // separate parameter — a tag B seat never throws, so its contestant
            // index is -1, but it is on a team and this line is about its team.
            std::snprintf(verdict, sizeof(verdict), "%s",
                          (s.first == my_side) ? "YOUR TEAM IS GOING FIRST"
                                               : "YOUR TEAM IS GOING SECOND");
        } else if (tag) {
            // A spectator has no team to speak of, so it gets the fact in the
            // third person — and in team language, because that is what the two
            // names mean in this room.
            std::snprintf(verdict, sizeof(verdict), "%s'S TEAM GOES FIRST",
                          (s.first == 0) ? name_a : name_b);
        } else {
            std::snprintf(verdict, sizeof(verdict), "%s GOES FIRST",
                          (s.first == 0) ? name_a : name_b);
        }
        if (verdict[0]) {
            // Lands slightly large and settles; STALEMATE stamps harder.
            const float sz = vsz * v_scale, tr = S(3.0f) * v_scale;
            const float vw = ui::skin::TrackedTextWidth(Head(), sz, verdict, tr);
            const float vy = ver_y - (sz - vsz) * 0.5f;
            ui::skin::TrackedText(dl, Head(), sz, ImVec2(cx - vw * 0.5f, vy),
                                  GoldHi(v_alpha), verdict, tr);
            // A gold rule draws out to either side from a small diamond, so the
            // line reads as a proclamation and not a caption. Measured off the
            // settled width, so the rules do not swim while the word lands.
            if (v_rule > 0.0f) {
                const float rest_w = ui::skin::TrackedTextWidth(Head(), vsz, verdict, S(3.0f));
                const float ry = ver_y + vsz * 0.52f, dm = S(3.2f);
                const ImU32 g1 = GoldHi(0.85f * v_alpha), g0 = g1 & ~IM_COL32_A_MASK;
                // A long name or team line leaves less room: the rules shorten
                // to stay inside the panel, and go entirely if there is none.
                const float room = pw * 0.5f - S(28.0f) - (rest_w * 0.5f + S(16.0f) + dm + S(4.0f));
                const float rule_len = (room < S(84.0f)) ? room : S(84.0f);
                for (int sd = -1; sd <= 1 && rule_len >= S(14.0f); sd += 2) {
                    const float xi = cx + sd * (rest_w * 0.5f + S(16.0f));
                    const float xo = xi + sd * (dm + S(4.0f) + rule_len * v_rule);
                    const float xa = xi + sd * (dm + S(4.0f));
                    dl->AddQuadFilled(ImVec2(xi - dm, ry), ImVec2(xi, ry - dm), ImVec2(xi + dm, ry),
                                      ImVec2(xi, ry + dm), g1);
                    const ImVec2 ra((sd < 0) ? xo : xa, ry - S(0.6f)), rb((sd < 0) ? xa : xo, ry + S(0.6f));
                    dl->AddRectFilledMultiColor(ra, rb, (sd < 0) ? g0 : g1, (sd < 0) ? g1 : g0,
                                                (sd < 0) ? g1 : g0, (sd < 0) ? g0 : g1);
                }
            }
            if (stalemate && vd.crack > 0.0f) {
                // A hairline crack through the word, drawn left to right.
                const float x0 = cx - vw * 0.5f - S(6.0f), x1 = cx + vw * 0.5f + S(6.0f);
                const float pts_x[6] = { 0.0f, 0.18f, 0.37f, 0.55f, 0.76f, 1.0f };
                const float pts_y[6] = { 0.62f, 0.44f, 0.58f, 0.40f, 0.55f, 0.47f };
                ImVec2 pts[6]; int n = 0;
                for (int i = 0; i < 6; ++i) {
                    const float fx = pts_x[i];
                    if (fx > vd.crack) {
                        if (n > 0) {
                            const float f0x = pts_x[i - 1];
                            const float u = (vd.crack - f0x) / (fx - f0x);
                            pts[n++] = ImVec2(x0 + (x1 - x0) * vd.crack,
                                              vy + vsz * (pts_y[i - 1] + (pts_y[i] - pts_y[i - 1]) * u));
                        }
                        break;
                    }
                    pts[n++] = ImVec2(x0 + (x1 - x0) * fx, vy + vsz * pts_y[i]);
                }
                if (n >= 2) {
                    dl->AddPolyline(pts, n, IM_COL32(12, 4, 6, 230), ImDrawFlags_None, S(2.2f));
                    dl->AddPolyline(pts, n, theme::U32(theme::HEX_DP_GOLD_HI, 0.55f),
                                    ImDrawFlags_None, S(0.8f));
                }
            }
            if (stalemate && vd.sub > 0.0f) {
                // Where the choice buttons would sit — the row is reserved and
                // empty during a reveal.
                const char* again = "THROW AGAIN";
                const float asz = S(13.0f);
                const float aw = ui::skin::TrackedTextWidth(Body(), asz, again, S(2.4f));
                ui::skin::TrackedText(dl, Body(), asz,
                                      ImVec2(cx - aw * 0.5f, btn_y + (bh - asz) * 0.5f),
                                      Muted(vd.sub), again, S(2.4f));
            }
        }

        // ── The winner's choice ──────────────────────────────────────────────
        if (choosing) {
            const bool mine = (me >= 0 && me == s.winner);
            const float bw2 = S(160.0f), bgap = S(14.0f);
            const float bx = cx - (bw2 * 2.0f + bgap) * 0.5f;
            const float by = btn_y;
            if (mine) {
                ImGui::SetCursorScreenPos(ImVec2(bx, by));
                if (ui::skin::DpButton("##rps_first", "GO FIRST", bw2, bh, true))
                    in.choice = 0;
                ImGui::SetCursorScreenPos(ImVec2(bx + bw2 + bgap, by));
                if (ui::skin::DpButton("##rps_second", "GO SECOND", bw2, bh, false))
                    in.choice = 1;
            } else {
                char w8[96];
                // Same unit problem as the verdict: in a Double room the roll is
                // won by a TEAM, and the name shown is only its A seat's.
                if (tag && my_side >= 0 && s.winner == my_side)
                    std::snprintf(w8, sizeof(w8), "YOUR TEAM IS CHOOSING");
                else if (tag)
                    std::snprintf(w8, sizeof(w8), "%s'S TEAM IS CHOOSING",
                                  (s.winner == 0) ? name_a : name_b);
                else
                    std::snprintf(w8, sizeof(w8), "%s IS CHOOSING",
                                  (s.winner == 0) ? name_a : name_b);
                const float wsz = S(13.0f);
                const float ww = ui::skin::TrackedTextWidth(Body(), wsz, w8, S(2.2f));
                ui::skin::TrackedText(dl, Body(), wsz,
                                      ImVec2(cx - ww * 0.5f, by + (bh - wsz) * 0.5f),
                                      Muted(1.0f), w8, S(2.2f));
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    return in;
}

void DevRender(const char* arg, float sw, float sh) {
    static double s_t0 = -1.0;
    const double now = ImGui::GetTime();
    if (s_t0 < 0.0) s_t0 = now;
    int a = kRock, b = kScissors;
    if (arg && *arg) std::sscanf(arg, "%d,%d", &a, &b);
    if (a < 0 || a > 2) a = kRock;
    if (b < 0 || b > 2) b = kScissors;
    const uint32_t t0ms = (uint32_t)(s_t0 * 1000.0);
    const float el = (float)(now - s_t0);
    State s;
    s.thrown[0] = a; s.thrown[1] = b;
    uint32_t arrived = t0ms;
    if (el < kRevealMs / 1000.0f) {
        s.phase = Phase::Reveal;
    } else if (Beats(a, b) == 0) {
        s.phase = Phase::Throwing; s.round = 2;
        s.thrown[0] = s.thrown[1] = kNone;
        arrived = t0ms + kRevealMs;
    } else {
        s.phase = Phase::Choosing;
        s.winner = Beats(a, b) > 0 ? 0 : 1;
        arrived = t0ms + kRevealMs;
    }
    // After a tie, drive the pointer: rest on the middle card, then pick it,
    // so the hover lift and the pick press can be captured too.
    static int s_pick = kNone;
    static int s_click = 0;
    if (s.phase == Phase::Throwing) {
        ImGuiIO& io = ImGui::GetIO();
        const float after = el - kRevealMs / 1000.0f;
        g_dev_hover = (after > 0.25f && s_click == 0) ? kPaper : -1;   // the middle card
        if (after > 1.0f) io.AddMousePosEvent(sw * 0.5f, sh * 0.5f + S(20.0f));
        if (after > 1.05f && s_click == 0) { io.AddMouseButtonEvent(0, true);  s_click = 1; }
        else if (s_click == 1)               { io.AddMouseButtonEvent(0, false); s_click = 2; }
        if (s_pick != kNone) s.thrown[0] = s_pick;
    }
    const Input in = Render(s, 0, 0, false, arrived, "DUELIST A", "DUELIST B", sw, sh);
    if (in.thrown != kNone) s_pick = in.thrown;
}

} // namespace kaidan::rps
