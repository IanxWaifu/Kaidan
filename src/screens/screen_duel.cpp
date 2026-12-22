// ─────────────────────────────────────────────────────────────────────────────
// Duel / Hand-Test field — EdoPro / Project Ignis style, your side on the bottom.
// Subtle perspective: rows further away (opponent) are slightly narrower, giving
// a faint 3D tabletop feel without a true projection.
// ─────────────────────────────────────────────────────────────────────────────
#include "screens/all_screens.hpp"
#include "screen_duel_internal.hpp"
#include "screen_duel_zonefx.hpp"
#include "app.hpp"
#include "ui/theme.hpp"
#include "ui/fonts.hpp"
#include "ui/textures.hpp"
#include "ui/gold_glyph.hpp"
#include "ui/menu_bg.hpp"
#include "ui/cutin_fx.hpp"
#include "ui/skin.hpp"
#include "ui/host_dialog.hpp"
#include "ui/settings_overlay.hpp"
#include "prefs.hpp"
#include "card.hpp"
#include "card_db.hpp"
#include "duel_state.hpp"
#include "duel_engine.hpp"
#include "net/lan.hpp"
#include "net/bot_bridge.hpp"
#include "profile.hpp"      // the win / loss / draw record, written by the result screen
#include "replay.hpp"       // replay mode: the control bar, and what it switches off
#include "strings.hpp"
#include "audio/sfx.hpp"
#include "util/open_path.hpp"

#include "imgui.h"
#include "imgui_internal.h"
#include "dev_net.hpp"

#include <random>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <functional>
#include <filesystem>
#include <system_error>
#include <unordered_map>
#include <cctype>       // FuzzySentenceSpan's tokenizer
#include <cstring>      // std::strlen — relied on transitively before; MSVC
                        // happens to provide it, other toolchains do not.

namespace kaidan {
extern bool g_dev_fx_rec;               // staged-effect capture (app.cpp)
extern bool g_dev_force_hand_shuffle;   // dev screenshot harness (app.cpp)

// The shared skin primitives live in kaidan::ui::skin. Aliased here so the
// skin:: calls below resolve from inside kaidan, matching the deck editor.
namespace skin = ui::skin;

using theme::S;
// theme::SB is deliberately NOT pulled in here. It has no window-size term, so
// draw-list text sized with it never scales; see the note on SB() in theme.hpp.
// Everything hand-drawn in this file uses S().
using duel::CardInst;
using duel::Board;

// System-string desc the core attaches to the Pendulum scale-placement ACTIVATE
// effect (proc_pendulum e2). Used to relabel its menu row "Place as Scale".
static constexpr uint32_t kPendScaleDesc = 1160;

// Longest str_N text a hand-card's activate-option menu row will show verbatim
// (see the hand-click menu builder below). A card's str_N is its FULL effect
// sentence, not a short label — fine for the previewer spotlight, but this menu
// row is a fixed ~170px-wide button (RenderCardMenu's mw) with no wrapping, so
// anything longer than a short phrase spills off the card and over the board.
static constexpr size_t kMenuLabelMaxLen = 26;

// ── Duel View (3D perspective) draw state ─────────────────────────────────────
// Declared in screen_duel_internal.hpp (which explains what these mean and who
// writes them). DEFINED here, once, because this file owns RenderField — the
// pass that actually fills them.
bool   g_pv_on = false;
ImVec2 g_pv_q[4];
ImVec2 g_pv_min, g_pv_max;
// The top card of each Deck [0] and Extra Deck [1] pile as drawn this frame,
// per seat (TL, TR, BR, BL): the lifted tower top in 3D, the zone rect in Top
// Down. A card revealed from the pile (excavate / confirm) is flipped on exactly
// this quad, so it lies on the mat at the pile's own size in either view.
static ImVec2 g_pile_top_q[2][2][4];
static bool   g_pile_top_ok[2][2] = { { false, false }, { false, false } };
static void NotePileTop(int kind, int seat, bool persp, const ImVec2& mn, const ImVec2& mx) {
    ImVec2* q = g_pile_top_q[kind][seat & 1];
    if (persp && g_pv_on) { for (int i = 0; i < 4; ++i) q[i] = g_pv_q[i]; }
    else { q[0] = mn; q[1] = ImVec2(mx.x, mn.y); q[2] = mx; q[3] = ImVec2(mn.x, mx.y); }
    g_pile_top_ok[kind][seat & 1] = true;
}
// Per-frame log of every drawn zone/pile's on-screen CENTRE and axis-aligned SIZE (3D
// view). A card in flight (draw_one_move) matches its destination centre against these
// to size itself to the exact zone it's landing in — front-row zones are much larger
// than back rows in perspective, so a single nominal size looked shrunk on the near row.
static ImVec2 g_zc[160], g_zs[160];
static ImVec2 g_zq[160][4];   // each logged zone's four projected corners (TL,TR,BR,BL)
static int    g_zn = 0;
// LAST frame's copy of the same three, taken just before the log is reset.
//
// The log is filled as zones are drawn, but one of the two passes that paints a
// flying card runs BEFORE any zone or pile has been drawn: the UNDER pass, for
// cards tucking into the bottom of the deck. At that point g_zn is 0, so the
// destination search found nothing and a deck-bound card flew at a nominal size,
// perfectly upright, and snapped into the pile's shape on landing — "the fly back
// to the deck is sort of obscure ... they dont fly and step-by-step become the
// proper shape" (round 254).
//
// Zones are static, so last frame's geometry is this frame's geometry. The file
// already leans on exactly that for the pile CENTRES a flight aims at; this is
// the same argument applied to their shapes.
static ImVec2 g_zc_prev[160], g_zs_prev[160];
static ImVec2 g_zq_prev[160][4];
static int    g_zn_prev = 0;

// The logged zone quad nearest to (x,y), for the effects file (declared in
// screen_duel_internal.hpp), so anything anchored to a zone can be laid out on
// the zone's projected shape exactly as the landing rim is. Both tables are
// searched: early in a frame this frame's log is empty or only part-filled and
// last frame's holds the same static geometry. Same reach as the landing rim —
// 35% of the zone's width — so a point that is not really on a zone finds none.
// False in Top Down, where nothing is projected (and where a stale table from
// before a view switch must not be believed).
bool DuelZoneQuadNear(float x, float y, ImVec2 out_q[4], ImVec2* out_centre, ImVec2* out_size) {
    if (!settings::Is3DPerspective()) return false;
    const ImVec2 (*bq)[4] = nullptr;
    ImVec2 bc, bs;
    float best = 1e30f;
    for (int pass = 0; pass < 2; ++pass) {
        const ImVec2*       ZC     = pass == 0 ? g_zc : g_zc_prev;
        const ImVec2*       ZS     = pass == 0 ? g_zs : g_zs_prev;
        const ImVec2      (*ZQ)[4] = pass == 0 ? g_zq : g_zq_prev;
        const int           ZN     = pass == 0 ? g_zn : g_zn_prev;
        for (int k = 0; k < ZN; ++k) {
            const float ddx = ZC[k].x - x, ddy = ZC[k].y - y;
            const float d2 = ddx * ddx + ddy * ddy;
            if (d2 < best) { best = d2; bq = &ZQ[k]; bc = ZC[k]; bs = ZS[k]; }
        }
    }
    if (!bq) return false;
    // Half a zone width: a zone's logged centre is its bounding box's, and on
    // the strongly leaning outer columns the card's own centre can sit a good
    // third of a width away from it. 35% missed those and the effect fell back
    // to a flat shape.
    const float tol = bs.x * 0.5f;
    if (best > tol * tol) return false;
    for (int k = 0; k < 4; ++k) out_q[k] = (*bq)[k];
    if (out_centre) *out_centre = bc;
    if (out_size)   *out_size   = bs;
    return true;
}
// Per-frame queue of field close-up arts to draw. `cell` cannot draw them inline:
// a close-up rises ABOVE its card, so the very next zone's card would paint over
// it. Instead each qualifying monster records its own card quad here, and the
// whole set is flushed in one overlay pass once every zone has been drawn. 16
// slots covers the 14 monsters a field can hold with room to spare; same
// file-static per-frame-scratch idiom as g_zc/g_zs/g_zq above.
struct CloseupDraw { ImVec2 q[4]; uint32_t code; float bob; };
static CloseupDraw g_cud[16];
static int         g_cudn = 0;

// ── Card readouts that must stay ABOVE the close-up arts ─────────────────────
// The status marks a card wears — the "can attack" sword, the negated stamp, the
// live ATK/DEF readout and the Level/Rank/Link badge — are drawn by `cell`
// mid-zone, so once close-ups were flushed as a later overlay pass they landed on
// top and hid them. All of them are simple axis-aligned primitives, so `cell`
// RECORDS them here instead of drawing them and the queue is flushed immediately
// after the close-up pass: identical pixels, identical order among themselves,
// just on top. Everything drawn after that pass (chain rings, attack arrow,
// targeting and equip links, the swing) is already above the close-ups by order.
//
// Sizing, counted rather than guessed. Worst case for ONE monster is 16 entries:
// negated stamp (1) + ATK/DEF plate (1) + up to 3 stat texts + Level/Rank/Link
// badge (3) + attack sword shadow and icon (2) + a material-count badge (3) +
// an astralay-count badge (3). The board is 12 monster cells (5 + 5 + 2 EMZ)
// plus 12 non-monster cells that can each queue a negated stamp, so the true
// ceiling is 12*16 + 12 = 204 — which the old 192 could not hold.
//
// That mattered more than a dropped decoration would suggest: AcuPush drops the
// TAIL, and your own row is drawn last, so the entries that vanished would have
// been your own cards' ATK/DEF and negate stamps — precisely the readouts this
// queue exists to keep on top. 256 restores real headroom.
struct AboveCuDraw {
    int         kind;        // 0 image, 1 filled rect, 2 rect outline, 3 text
    ImTextureID tex;         // kind 0
    ImVec2      mn, mx;      // corners; mn doubles as the text position
    ImU32       col;
    float       rounding;    // kinds 1, 2
    float       thick;       // kind 2
    ImFont*     font;        // kind 3 (fonts outlive the frame, so a pointer is fine)
    float       fsize;       // kind 3
    char        text[20];    // kind 3 — "12000", "?", "LK8" all fit comfortably
};
static AboveCuDraw g_acu[256];
static int         g_acun = 0;
static AboveCuDraw* AcuPush(int kind) {
    if (g_acun >= (int)(sizeof(g_acu) / sizeof(g_acu[0]))) return nullptr;
    AboveCuDraw& d = g_acu[g_acun++];
    d.kind = kind;
    d.tex  = (ImTextureID)0;
    d.mn = d.mx = ImVec2(0, 0);
    d.col = 0;
    d.rounding = d.thick = d.fsize = 0.0f;
    d.font = nullptr;
    d.text[0] = '\0';
    return &d;
}
static void QueueAboveCloseup(ImTextureID tex, ImVec2 mn, ImVec2 mx,
                              ImU32 col = IM_COL32_WHITE) {
    if (!tex) return;
    if (AboveCuDraw* d = AcuPush(0)) { d->tex = tex; d->mn = mn; d->mx = mx; d->col = col; }
}
static void QueueAboveCloseupRectFilled(ImVec2 mn, ImVec2 mx, ImU32 col, float rounding) {
    if (AboveCuDraw* d = AcuPush(1)) { d->mn = mn; d->mx = mx; d->col = col; d->rounding = rounding; }
}
static void QueueAboveCloseupRect(ImVec2 mn, ImVec2 mx, ImU32 col, float rounding, float thick) {
    if (AboveCuDraw* d = AcuPush(2)) {
        d->mn = mn; d->mx = mx; d->col = col; d->rounding = rounding; d->thick = thick;
    }
}
static void QueueAboveCloseupText(ImFont* font, float size, ImVec2 pos, ImU32 col,
                                  const char* s) {
    if (!font || !s) return;
    if (AboveCuDraw* d = AcuPush(3)) {
        d->font = font; d->fsize = size; d->mn = pos; d->col = col;
        std::snprintf(d->text, sizeof(d->text), "%s", s);
    }
}
// ── Pendulum Scale gem ───────────────────────────────────────────────────────
// The gem printed on the Pendulum Zone, set on the card's own corner with the
// scale in it. Sized from the card and lying in its plane, so it keeps its
// proportions at any window size and in both views. `q` is the card (TL, TR, BR,
// BL as its owner sees it); `turned` is a card facing away from you.
struct ScaleGem { ImVec2 q[4]; bool right, turned; char text[6]; };
static ScaleGem g_scale_gem[4];
static int      g_scale_gems = 0;
static void DrawScaleGem(ImDrawList* dl, const ScaleGem& p) {
    // Card space: x in card widths from the left edge, y in card widths down.
    const float card_h = 1185.0f / 813.0f;
    auto at = [&](float x, float y) {
        const float v = y / card_h;
        const ImVec2 a(p.q[0].x + (p.q[1].x - p.q[0].x) * x, p.q[0].y + (p.q[1].y - p.q[0].y) * x);
        const ImVec2 b(p.q[3].x + (p.q[2].x - p.q[3].x) * x, p.q[3].y + (p.q[2].y - p.q[3].y) * x);
        return ImVec2(a.x + (b.x - a.x) * v, a.y + (b.y - a.y) * v);
    };
    const float hw = 0.196f, hh = hw * 362.0f / 464.0f;      // the diamond itself, half size
    const float side = hw * 512.0f / 464.0f;                 // half of the square picture
    const float cx = p.right ? 1.0f - (hw - 0.025f) : hw - 0.025f, cy = hh - 0.020f;
    const float cw = std::sqrt((p.q[1].x - p.q[0].x) * (p.q[1].x - p.q[0].x) + (p.q[1].y - p.q[0].y) * (p.q[1].y - p.q[0].y));
    // A copy filtered down to about this size: straight from the 512 px picture
    // the thin gold rim breaks up into dots.
    const ImTextureID tex = textures::GetUIScaled(p.right ? "field/pendulum_zone_red" : "field/pendulum_zone_blue",
                                                  (int)(side * 2.0f * cw + 0.5f));
    if (!tex) return;
    // A soft-edged diamond, `k` times the gem's size: dark in the middle, clear at its rim.
    auto dark = [&](float k, float dy, int alpha) {
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        const ImU32 in = IM_COL32(0, 0, 0, alpha), out = IM_COL32(0, 0, 0, 0);
        const ImVec2 r[4] = { at(cx, cy - hh * k + dy), at(cx + hw * k, cy + dy), at(cx, cy + hh * k + dy), at(cx - hw * k, cy + dy) };
        dl->PrimReserve(12, 5);
        const unsigned int b = dl->_VtxCurrentIdx;
        dl->PrimWriteVtx(at(cx, cy + dy), uv, in);
        for (int i = 0; i < 4; ++i) dl->PrimWriteVtx(r[i], uv, out);
        for (int i = 0; i < 4; ++i) {
            dl->PrimWriteIdx((ImDrawIdx)b); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(b + 1 + (i + 1) % 4));
        }
    };
    dark(1.45f, 0.025f, 150);                                // its shadow on the card
    // The picture stays the right way up even on a card facing the other way.
    const ImVec2 u0 = p.turned ? ImVec2(1, 1) : ImVec2(0, 0), u1 = p.turned ? ImVec2(0, 0) : ImVec2(1, 1);
    dl->AddImageQuad(tex, at(cx - side, cy - side), at(cx + side, cy - side), at(cx + side, cy + side), at(cx - side, cy + side),
                     u0, ImVec2(u1.x, u0.y), u1, ImVec2(u0.x, u1.y), IM_COL32(255, 255, 255, 218));
    dark(0.80f, 0.0f, 120);                                  // the bright middle, for the number
    // The number, upright for you whichever way the card faces.
    ImFont* f = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
    const ImVec2 ta = at(cx, cy - hh), tb = at(cx, cy + hh), c = at(cx, cy);
    const float  gh = std::sqrt((tb.x - ta.x) * (tb.x - ta.x) + (tb.y - ta.y) * (tb.y - ta.y));
    const float  fs = gh * 0.66f;
    const ImVec2 sz = f->CalcTextSizeA(fs, 9999.0f, 0.0f, p.text);
    const ImVec2 tp(c.x - sz.x * 0.5f, c.y - sz.y * 0.5f);
    const float  e = std::max(1.0f, cw * 0.012f);
    for (int k = 0; k < 8; ++k) {
        const float a = 0.7853982f * (float)k;
        dl->AddText(f, fs, ImVec2(tp.x + std::cos(a) * e, tp.y + std::sin(a) * e), IM_COL32(8, 4, 8, 200), p.text);
    }
    dl->AddText(f, fs, tp, IM_COL32(255, 252, 244, 255), p.text);
}
// ── Attached-pile count badge (Xyz materials / Astralay) ─────────────────────
// A small disc with a digit, tucked DIRECTLY under the Level/Rank/Link badge in
// the card's top-left corner.
//
// ORDER: the Level/Rank/Link badge comes FIRST and the count hangs off it.
// Rank is the card's identity and the thing a player scans first; the count is a
// property OF that rank ("Rank 4, two materials"), so it reads as the
// subordinate line after it rather than a separate mark floating over it. It
// also matches the disc already being 15% smaller.
//
// "First" is in the CARD's frame, not the screen's, and that distinction is the
// whole of `stack_up`. An opponent's card is drawn rotated 180 degrees, so its
// own top-left corner lands at the screen's bottom-left — which is why the badge
// moves to the bottom corner for them in the first place. Growing the pair
// downward in screen space there would run it back across the card toward the
// far edge and, more to the point, read as the opposite order to yours: the
// count would appear to come first. Growing it toward the screen top instead
// keeps both sides reading rank-then-count outward from the card's own top edge,
// which is what makes the two fields look like mirror images rather than two
// different layouts.
//
// It used to sit in the bottom-left, where it overlapped the ATK/DEF plate's
// corner and cost the card a second occupied corner for what is one number. Both
// readouts a player scans on an Xyz monster — "what Rank" and "how many
// materials" — now stack in one column, with a one-pixel gap, so the artwork
// keeps the whole rest of the card.
//
// Queued through the above-close-up list rather than drawn straight to `dl`, and
// that is not optional: the top-left corner is squarely inside where a close-up
// hovers (the Rank badge above it is queued for exactly this reason), so drawing
// immediately would bury the count under the close-up art on any monster that
// has one.
//
// The disc is a rounded RECT with rounding = its radius, which renders as a
// circle. The queue carries rects and text but not circles, and a square with
// half-side rounding is the same shape without needing a new draw kind.
//
// `rank_top` / `rank_h` / `rank_font` / `rank_fs` are the Level/Rank/Link badge's
// own metrics. Everything below is derived from them, so the two are locked to
// one basis and cannot drift apart at a different window size. `stack_up` is the
// mirroring described above: false puts the disc under the badge (your cards,
// badge in the top corner), true puts it over the badge (the opponent's, badge
// in the bottom corner). Either way it grows INBOARD, onto the card's own
// artwork, so no room has to be reserved and it can never overhang — which
// matters because nothing in the above-close-up queue clips, so an overhanging
// disc would paint straight onto the neighbouring row.
static void MaterialBadge(ImVec2 mn, float rank_top, float rank_h,
                          ImFont* rank_font, float rank_fs, int count,
                          uint32_t fill_hex, uint32_t ring_hex, uint32_t text_hex,
                          bool stack_up) {
    // No Rank badge on this card yet → draw NOTHING.
    //
    // This is a hold, not a missing fallback. During an Xyz Summon the materials
    // attach a beat before the monster's live stats resolve, so for those frames
    // the card genuinely has overlays but no Rank badge. The previous fallback
    // parked the count in the bare top-left corner for exactly that long and then
    // dropped it down a row once the Rank arrived — a visible two-step on every
    // Xyz Summon. Waiting means the pair simply appears together.
    //
    // It also removes the last route by which these two could be sized from
    // different bases: with no fallback there is one path, anchored throughout.
    if (rank_h <= 0.0f || rank_font == nullptr) return;

    // 15% smaller than the Rank badge, so that stays the card's primary readout
    // and the material count reads as subordinate to it.
    constexpr float kShrink = 0.85f;
    const float br  = rank_h * 0.5f * kShrink;
    const float bfs = rank_fs * kShrink;
    ImFont* font    = rank_font;
    // Left edges aligned with the Rank badge's own S(3) inset, so the two read as
    // one stacked column rather than two independently-placed marks. S(1) of gap:
    // as close as they can sit without the strokes touching.
    const float bx = mn.x + S(3.f);
    const float by = stack_up ? (rank_top - S(1.f) - br * 2.0f)
                              : (rank_top + rank_h + S(1.f));
    const ImVec2 p0(bx, by), p1(bx + br * 2.0f, by + br * 2.0f);
    QueueAboveCloseupRectFilled(p0, p1, theme::U32(fill_hex, 0.95f), br);
    // Stroke proportional to the disc, NOT S()-based. It is the last thing here
    // that could have been sized from a different basis than the badge it rings,
    // which is the exact way the disc and the Rank badge came apart before.
    QueueAboveCloseupRect(p0, p1, theme::U32(ring_hex), br, br * 0.19f);
    char mb[8]; std::snprintf(mb, sizeof(mb), "%d", count);
    // Measured at the SIZE IT WILL BE DRAWN AT, not scaled from a measurement
    // taken at another size — the digit's font size no longer necessarily comes
    // from the current ImGui font, so the old "scale the measurement" shortcut
    // would have centred it against the wrong metrics.
    const ImVec2 ts = font->CalcTextSizeA(bfs, FLT_MAX, 0.0f, mb);
    QueueAboveCloseupText(font, bfs,
                          ImVec2(bx + br - ts.x * 0.5f, by + br - ts.y * 0.5f),
                          theme::U32(text_hex), mb);
}

// The Pv* projection helpers moved to screen_duel_internal.hpp so the duel
// screen's other translation units can skew onto the same quad.
// ── Animated ATK/DEF counting ────────────────────────────────────────────────
// A monster's on-field ATK/DEF no longer SNAPS to a new value. When the core
// reports a change, the printed number rolls to it over the length of the cue
// that plays alongside — up for a boost, down for a reduction.
//
// The whole thing lives here, in the drawing layer, on purpose. Live stats reach
// the UI through exactly one funnel (duel_engine's RefreshFieldStats → the
// ApplyMZoneBuffer writes, which is also what a guest replays from a relayed
// state line), and that funnel is a full REWRITE of the zone, not a diff. So the
// cheapest correct place to notice "this went from 1800 to 2600" is where the
// number is about to be drawn: compare what we're printing now against what the
// core says, and start rolling. That also keeps the animation purely cosmetic —
// nothing downstream of the engine ever sees the in-between values, so damage
// calculation, targeting and AI all still read the true stat.
namespace {

// One stat mid-roll. `t < 0` means at rest, showing `shown`.
struct StatRoll {
    int   from = 0, to = 0, shown = 0;
    float t = -1.0f;      // seconds elapsed into the roll
    float dur = 0.0f;     // total seconds (= the cue's audible length)
};

// Per-zone roll state, keyed by controller/location/sequence.
struct ZoneStats {
    StatRoll atk, def;
    uint32_t card  = 0;       // occupant: a different card SNAPS, never rolls
    bool     live  = false;   // have core-supplied values ever landed here?
    int      frame = -1;      // last frame advanced (a zone can be drawn twice)
};

// Bounded by construction — only face-up Monster/Extra-Monster zones ever get an
// entry, so this tops out around fourteen. No eviction needed.
std::unordered_map<uint32_t, ZoneStats> g_stat_rolls;

// Pace used when the cue is missing from the install or the mixer never came up.
// The roll is a VISUAL feature; it must not disappear along with the sound.
// Set to roughly what the shipped cues measure so a broken install still feels
// like the real thing rather than noticeably faster or slower.
constexpr float kStatRollFallbackDur = 1.05f;

// The roll lasts exactly as long as its cue is audible, so the two always finish
// together no matter which .wav is dropped in.
float StatRollDur(bool up) {
    float d = sfx::Duration(up ? sfx::Id::BuffStat : sfx::Id::DebuffStat);
    return d > 0.05f ? d : kStatRollFallbackDur;
}

// A field-wide buff changes five monsters in the same frame, and five copies of
// the same cue stacked on top of each other is just noise. One per direction per
// burst; the window is long enough to swallow a simultaneous group, short enough
// that two genuinely separate effects still each get a sound.
float g_stat_cue_cd[2] = { 0.0f, 0.0f };   // [0] = buff, [1] = debuff
int   g_stat_cue_frame = -1;

void StatCueTick() {
    int f = ImGui::GetFrameCount();
    if (f == g_stat_cue_frame) return;     // once per frame, however many zones
    g_stat_cue_frame = f;
    float dt = ImGui::GetIO().DeltaTime;
    for (int i = 0; i < 2; ++i) {
        g_stat_cue_cd[i] -= dt;
        if (g_stat_cue_cd[i] < 0.0f) g_stat_cue_cd[i] = 0.0f;
    }
}

void PlayStatCue(bool up) {
    int i = up ? 0 : 1;
    if (g_stat_cue_cd[i] > 0.0f) return;
    g_stat_cue_cd[i] = 0.12f;
    sfx::Play(up ? sfx::Id::BuffStat : sfx::Id::DebuffStat);
}

// LINEAR. This was an ease-out cubic first and that was a mistake: an ease-out
// puts 87.5% of the range in the first half of the run and then creeps through
// the last eighth, so even at a correct total duration the count reads as
// "still going" long after the number stopped visibly moving — the roll felt
// far slower than the cue no matter what duration it was handed.
//
// A constant rate is also what "matches the sfx length" actually has to mean
// here: the digits tick at one speed, and the last tick lands with the last of
// the sound. Nothing to sync but the endpoint.
inline float StatEase(float x) { return x; }

void StatRollAdvance(StatRoll& r, float dt) {
    if (r.t < 0.0f) return;
    r.t += dt;
    if (r.dur <= 0.0f || r.t >= r.dur) { r.shown = r.to; r.t = -1.0f; return; }
    float k = StatEase(r.t / r.dur);
    r.shown = r.from + (int)std::lround((double)(r.to - r.from) * (double)k);
}

// Feed a zone's LIVE stats in, get the values to actually PRINT back out.
// `have_live` is false while we're still falling back to the printed card data —
// the jump from printed to first-queried is knowledge arriving, not a stat
// changing, so it must not roll and must not play a sound.
void StatDisplay(uint32_t key, uint32_t card, bool have_live,
                 int live_atk, int live_def, int& out_atk, int& out_def) {
    StatCueTick();

    ZoneStats& z = g_stat_rolls[key];
    int  frame = ImGui::GetFrameCount();
    bool fresh = (z.frame != frame);
    z.frame = frame;

    if (z.card != card || !z.live) {
        // First sighting, a new occupant, or values that aren't from the core
        // yet: adopt them silently. Nothing changed — we just know more.
        z.card = card;
        z.live = have_live;
        z.atk  = StatRoll{ live_atk, live_atk, live_atk, -1.0f, 0.0f };
        z.def  = StatRoll{ live_def, live_def, live_def, -1.0f, 0.0f };
        out_atk = live_atk; out_def = live_def;
        return;
    }

    // Compare against where each stat is HEADED, not where it currently reads,
    // so a roll already under way isn't restarted every frame.
    int want_a = (z.atk.t >= 0.0f) ? z.atk.to : z.atk.shown;
    int want_d = (z.def.t >= 0.0f) ? z.def.to : z.def.shown;
    bool up = false, down = false;
    if (live_atk != want_a) {
        bool u = live_atk > want_a;
        z.atk.from = z.atk.shown; z.atk.to = live_atk;
        z.atk.t = 0.0f; z.atk.dur = StatRollDur(u);
        if (u) up = true; else down = true;
    }
    if (live_def != want_d) {
        bool u = live_def > want_d;
        z.def.from = z.def.shown; z.def.to = live_def;
        z.def.t = 0.0f; z.def.dur = StatRollDur(u);
        if (u) up = true; else down = true;
    }
    // ATK and DEF usually move together and usually the same way. When one goes
    // up and the other down, the boost wins the cue — a gain is the louder read.
    if (up)        PlayStatCue(true);
    else if (down) PlayStatCue(false);

    if (fresh) {
        float dt = ImGui::GetIO().DeltaTime;
        if (dt > 0.25f) dt = 0.25f;   // a hitch shouldn't teleport the count
        StatRollAdvance(z.atk, dt);
        StatRollAdvance(z.def, dt);
    }
    out_atk = z.atk.shown;
    out_def = z.def.shown;
}

// ── Animated life-point counting ─────────────────────────────────────────────
// The same treatment a monster's ATK/DEF gets, applied to the life totals: the
// number no longer snaps to its new value, it COUNTS to it, at a constant rate,
// over exactly as long as the cue that plays alongside is audible.
//
// The pacing goes through sfx::LpCueDuration rather than a constant for the same
// reason the stat roll does — swap the .wav and the count re-times itself, with
// nothing to keep in sync by hand. It matters more here than it did there,
// because these three files are padded: measured to their last non-silent sample
// the recovery cue runs 2.54 s, of which the last 1.01 s is nothing at all, and
// a count stretched over that is still visibly ticking long after the room has
// gone quiet. sfx::Duration measures the AUDIBLE span (to -20 dB of the file's
// own peak), so the padding is discounted before it can ever reach the count:
// attack damage 1.07 s of 1.57, effect damage 1.08 s of 1.73, recovery 1.53 s
// of 2.54.
//
// Which cue is playing depends on why the life total moved, and only the engine
// knows that (engine::LastLpChange). With MDuel SFX off, all three kinds resolve
// back to the vanilla damage/gain chunks and the count paces off THOSE — the
// animation is not gated on the toggle, only the sounds are.
struct LpRoll {
    int   from = 0, to = 0, shown = 0;
    float t = -1.0f;    // seconds into the roll; < 0 means at rest
    float dur = 0.0f;   // total seconds (= the driving cue's audible length)
};

// Used when the driving cue is missing, unmeasurable, or unknown (an LP change
// with no message behind it — a relayed state line on a network guest, say).
// Roughly what the shipped cues measure, so a broken install still counts at a
// believable pace instead of snapping or crawling.
constexpr float kLpRollFallbackDur = 1.10f;

float LpRollDur(engine::LpChange why) {
    float d = 0.0f;
    switch (why) {
        case engine::LpChange::AttackDamage: d = sfx::LpCueDuration(sfx::LpCue::AttackDamage); break;
        case engine::LpChange::EffectDamage: d = sfx::LpCueDuration(sfx::LpCue::EffectDamage); break;
        case engine::LpChange::Recover:      d = sfx::LpCueDuration(sfx::LpCue::Recover);      break;
        case engine::LpChange::None:
        default:                             d = 0.0f; break;
    }
    return d > 0.05f ? d : kLpRollFallbackDur;
}

void LpRollAdvance(LpRoll& r, float dt) {
    if (r.t < 0.0f) return;
    r.t += dt;
    if (r.dur <= 0.0f || r.t >= r.dur) { r.shown = r.to; r.t = -1.0f; return; }
    // StatEase — linear, for the reason spelled out at its definition: an eased
    // count reads as "still going" long after it has stopped visibly moving, and
    // "matches the sfx length" has to mean one rate whose last tick lands with
    // the last of the sound.
    float k = StatEase(r.t / r.dur);
    r.shown = r.from + (int)std::lround((double)(r.to - r.from) * (double)k);
}

// One per seat. File-scope rather than a member because LpRoll can't be named in
// all_screens.hpp (StatRoll and friends live in this anonymous namespace on
// purpose — the roll is a drawing-layer concern and nothing outside this file
// has any business reading a half-counted life total). Re-seeded from the real
// totals whenever lp_init_ goes false, which is every duel start and every
// re-sync, so nothing carries across.
LpRoll g_lp_roll[2];

// Per-seat "is it this player's turn" weight, eased 0→1 rather than switched, so
// the LP bar's saturation and glow swell into the turn and ebb out of it instead
// of popping. Same reason it lives here as g_lp_roll above: it is purely a
// drawing-layer smoothing of engine state (duel::Current().active) and nothing
// outside this file should be reading a half-faded turn.
float g_lp_turn_w[2] = { 0.0f, 0.0f };

// Per-seat "this side owns the action window" weight for the mat turn glow,
// eased on the same 3.2/s curve as g_lp_turn_w above so the two indicators for
// the same fact move together, though this one eases faster — see the draw site.
// Separate from g_lp_turn_w because the TARGET is different: the LP crest follows
// whose TURN it is, while this follows who the core is currently PROMPTING, and
// those two part company constantly (every chain window on your own turn).
float g_mat_glow_w[2] = { 0.0f, 0.0f };

// The seat the mat glow is currently pointed at, held across the gaps between
// prompts (see the draw site). -1 = nobody, which is also what it resets to when
// no duel is running, so a glow never survives back to the menu.
int g_mat_glow_seat = -1;

// ── Duel entry hold ──────────────────────────────────────────────────────────
// True on any frame the transition curtain is still up, i.e. any frame the
// player cannot fully see. Set by LEVEL from App::TransitionActive() at the top
// of Render, once per frame — same stuck-proof discipline as SetChainHold, and
// it matters more here, because a stranded `true` would leave the board frozen
// forever with no way back.
//
// The curtain was always a lid rather than a pause: the duel rendered, animated
// and sounded at full rate underneath it, so the opening deal happened during
// the black and the player arrived to a duel that had already started without
// them. What this flag buys is FREEZING the visible layer — animation clocks and
// paced message drain — while leaving the loading it was built for (Lua compile,
// texture preload, the deal itself) to run behind the black exactly as before.
// So the board is fully built and fully warm when the curtain lifts, and only
// then does anything move.
//
// A file static rather than a ScreenDuel member because it is read from
// RenderField, which is a different function on the same object; the member
// would work equally well and this just avoids a header edit for one bool.
bool g_entry_hold = false;
// Which duel's opening cue has already been spent, so it plays once per duel
// rather than once per curtain. 0 = none yet; engine::DuelEpoch() never returns
// 0 for a started duel.
uint64_t g_entry_cue_epoch = 0;

// ── The restriction reader ate this frame's click ───────────────────────────
//
// Aimer: "if this restriction window is open your click always closes it before
// anything" — and named the case that makes it matter, which is that closing it
// must not also decline a chain or pass a chain link. A click that dismisses a
// note and simultaneously throws away your one window to respond is worse than
// no feature.
//
// So the board asks BoardMouseClicked instead of ImGui::IsMouseClicked. The
// board's click handling is raw mouse tests rather than ImGui items — it has to
// be, because a hold-left over a zone must still count — so an invisible blocker
// submitted over the mat would not stop any of it. One flag, asked at each of
// the board-level sites, does.
//
// This is NOT used for ImGui widgets. A restriction row, a phase button, the
// sidebar: those are items, they are not the board, and a click that lands on
// one should do what it always does. Clicking a DIFFERENT restriction while a
// note is up therefore closes this note and opens that one, which is the right
// answer and comes out for free.
bool g_note_ate_click = false;
inline bool BoardMouseClicked(ImGuiMouseButton b) {
    return !g_note_ate_click && ImGui::IsMouseClicked(b);
}

// ── Warming a GUEST's opening hand while the curtain is still down ───────────
//
// PreloadDuelAssets warms both opening hands from duel::Current(), and its own
// comment says why that works: OnEnter runs AFTER engine::StartDuel, so the
// state is already dealt. That holds for a host and for a solo duel. It does
// NOT hold for a guest. StartGuestDuel seeds a MIRROR — both decks, empty hands
// — and the deal arrives afterwards as relayed messages whose consumption is
// deliberately held until the curtain lifts (see the g_entry_hold guard in the
// network pump), so the player watches the deal instead of arriving at a board
// that has already dealt itself.
//
// The result Aimer reported: the non-host's opening hand came up as grey plates
// for a good many frames. Every one of those cards first EXISTED on this machine
// after the screen was fully visible, so every one of them asked for its art at
// the moment it was drawn, and each is ~1.7 MB to decode and upload.
//
// The ids are not unknown, though — they are sitting in the message queue,
// unconsumed. This reads them there. Nothing is drained and nothing is fed to
// the engine; the deal still plays out exactly when and how it did before. Only
// the art is early.
//
// HOW the ids are found matters, because the alternative was worse. A relayed
// "M" line is the hex of a core message, and writing a second parser for that
// format out here is a copy that drifts the first time the core changes. So the
// payload is scanned as BYTES for 32-bit little-endian values at any offset, and
// a value is only believed if it is a card that is actually in this duel — the
// mirror's own two deck piles, which StartGuestDuel seeded with exactly the ids
// that can legally appear. A length field or a coordinate that happens to
// collide with one of eighty ids is possible but vanishingly unlikely, and the
// cost of being wrong is one texture nobody looks at.
constexpr size_t kPrewarmMaxCards = 24;   // a deal is ~10; the cap is for safety
size_t   g_prewarm_scanned = 0;           // queue entries already examined
size_t   g_prewarm_warmed  = 0;
uint64_t g_prewarm_epoch   = 0;           // which duel this state belongs to

void PrewarmQueuedDeal() {
    // Guest only. A host dealt its own hand before this screen was ever entered,
    // and a solo duel has no queue at all.
    if (engine::GetNetRole() != 2) return;

    const uint64_t ep = engine::DuelEpoch();
    if (ep != g_prewarm_epoch) {         // new duel: forget the last one's progress
        g_prewarm_epoch = ep;
        g_prewarm_scanned = 0;
        g_prewarm_warmed  = 0;
    }
    if (g_prewarm_warmed >= kPrewarmMaxCards) return;

    // The ids that can legally turn up. Both piles, both seats: the opponent's
    // hand is face down, but MSG_START and the deal name cards on both sides and
    // a revealed opponent card must not be the one that pops.
    const duel::State& cs = duel::Current();
    auto known = [&cs](uint32_t v) {
        if (!v) return false;
        for (int p = 0; p < 2; ++p) {
            for (const auto& c : cs.players[p].deck)  if (c.id == v) return true;
            for (const auto& c : cs.players[p].extra) if (c.id == v) return true;
        }
        return false;
    };

    auto nyb = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    const size_t n = net::lan::PendingMsgCount();
    // Nothing is popped while the curtain is up, so an index that was examined
    // stays examined and the scan is done once per message rather than once per
    // message per frame.
    for (; g_prewarm_scanned < n; ++g_prewarm_scanned) {
        const char* line = net::lan::PeekMsg(g_prewarm_scanned);
        if (!line || line[0] != 'M' || line[1] != ' ') continue;

        std::vector<unsigned char> bytes;
        for (const char* h = line + 2; h[0] && h[1]; h += 2) {
            const int hi = nyb(h[0]), lo = nyb(h[1]);
            if (hi < 0 || lo < 0) break;
            bytes.push_back((unsigned char)((hi << 4) | lo));
        }
        if (bytes.size() < 4) continue;

        for (size_t i = 0; i + 4 <= bytes.size(); ++i) {
            const uint32_t v = (uint32_t)bytes[i]
                             | ((uint32_t)bytes[i + 1] << 8)
                             | ((uint32_t)bytes[i + 2] << 16)
                             | ((uint32_t)bytes[i + 3] << 24);
            if (!known(v)) continue;
            textures::PreloadCardAsync(v);
            if (++g_prewarm_warmed >= kPrewarmMaxCards) return;
        }
    }
}

// ── Hand cards as a click blocker ────────────────────────────────────────────
// The screen rects the hand cards occupied, so the ZONES behind them can decline
// a hover the hand already owns.
//
// The hand is drawn on top of the board and reads its own hover from an
// InvisibleButton, which is correct — but ImGui's own occlusion cannot help the
// zones here, because the zones are submitted FIRST and so win the item stack.
// The result is a card in hand and the Spell/Trap zone behind it lighting up
// together, and a click landing on the zone.
//
// Hence a raw-rect blocker, the same shape as PointerInInfoPanel and
// PointerInCardMenu, which already exist for exactly this problem with the
// previewer and the card menu.
//
// It reads LAST frame's rects, because the zones are hit-tested before the hand
// is laid out and this frame's rects do not exist yet. That is not a compromise
// invented here — hand_hover_slot_ is already sized from the previous frame's
// hover for the same reason, and a one-frame lag on a pointer that moves in
// screen-pixels-per-frame is not observable.
std::vector<ImVec4> g_hand_rects;        // being filled this frame
std::vector<ImVec4> g_hand_rects_prev;   // what the zone tests read

// ── The System (test actions) overlay's screen rects ─────────────────────────
// The bottom-right System button, the panel it opens upward, and the "Summon to
// Field" browser it launches all sit ON TOP of the board and the hand — but the
// board and the hand hit-test themselves from raw mouse position, not from
// ImGui's hover stack, so without being told they cheerfully answer a pointer
// that is plainly aiming at a button drawn over them. That is very easy to hit:
// a test duel's hand can grow until it runs the width of the screen and slides
// straight under the corner button.
//
// Recorded by the render pass that owns each rect and read by everything else,
// one frame later, exactly like g_hand_rects above. The button's rect is fixed
// geometry so the lag never shows there; a panel is only late by the single
// frame between the click that opens it and its first draw, during which the
// button underneath is already blocking.
ImVec4 g_sys_btn_rect     = ImVec4(0, 0, 0, 0);
ImVec4 g_sys_panel_rect   = ImVec4(0, 0, 0, 0);
ImVec4 g_sys_browser_rect = ImVec4(0, 0, 0, 0);
// True while the System menu (or the browser it opens) is OPEN, regardless of
// where the pointer currently is.
//
// The rects above answer "is the pointer on the overlay right now", which is the
// right question for the board but the wrong one for the hand. The panel is
// narrow and the cards beneath it are wide, so travelling from the corner button
// up to "Summon to Field" crosses card that is not under the panel — and that
// card lifted, which is both distracting and a live click target on the way to
// the option you actually meant. Once the menu is open the hand is simply out of
// play until it closes: there is no gesture that legitimately starts on a hand
// card while a menu is up over it.
bool g_sys_ui_open = false;

inline bool PointInRect4(const ImVec2& p, const ImVec4& r) {
    return r.z > r.x && r.w > r.y &&
           p.x >= r.x && p.x <= r.z && p.y >= r.y && p.y <= r.w;
}

// True while the pointer is over any part of the System overlay. Everything
// beneath it — zones, piles, and the cards in your hand — declines the hover,
// and therefore the click.
bool PointerInSystemUi() {
    const ImVec2 mp = ImGui::GetIO().MousePos;
    return PointInRect4(mp, g_sys_btn_rect) ||
           PointInRect4(mp, g_sys_panel_rect) ||
           PointInRect4(mp, g_sys_browser_rect);
}

// Called on the frames where the overlay isn't drawn at all (a non-test duel),
// so a stale rect from an earlier test duel can't keep blocking a corner of the
// board for the rest of the session.
bool SystemUiOpen() { return g_sys_ui_open; }

void ClearSystemUiRects() {
    g_sys_btn_rect = g_sys_panel_rect = g_sys_browser_rect = ImVec4(0, 0, 0, 0);
    g_sys_ui_open = false;
}

// True while the pointer is over a card in your hand. Everything on the board
// behind it should decline the hover, and therefore the click.
bool PointerOverHandCard() {
    const ImVec2 mp = ImGui::GetIO().MousePos;
    for (const ImVec4& r : g_hand_rects_prev)
        if (mp.x >= r.x && mp.x <= r.z && mp.y >= r.y && mp.y <= r.w)
            return true;
    return false;
}

} // namespace

// CardBack moved to screen_duel_internal.hpp (shared with the browsers).

// A card's ART, pre-filtered for the size it is about to be drawn at. Same deal
// as CardBack above and for the same reason — a 512x745 illustration in a ~157px
// hand card is a ~4.7x reduction, and with MD Hands those cards are drawn tilted
// along the arc, so the handful of texels a linear fetch reads keeps shifting as
// the fan moves. Large draws (the previewer, a close-up) pass a large height and
// get the untouched original, so nothing that was sharp becomes soft.
//
// The MEASUREMENT sites go through here too, not just the draw sites. Several
// places re-ask for a card's dimensions to rebuild the exact footprint the draw
// used — the sideways-card overlay quad, the negate wash — and their comments
// say "same dims the draw used". That only stays true if they ask the same
// question with the same height.
static inline ImTextureID CardArt(float draw_h, uint32_t id, int* w, int* h) {
    return textures::GetScaled(id, (int)draw_h, w, h);
}

// Rim / fill helpers that skew an axis-aligned rect onto the current zone quad in
// 3D view (so hover-gold, selectable-green, target, chain rims hug the tilted card),
// PvRect / PvRectFilled moved to screen_duel_internal.hpp.

// ── Close-up art ────────────────────────────────────────────────────────────
// Optional transparent artwork that hovers above a monster while it sits in a
// Monster Zone or the Extra Monster Zone. It is anchored to the CARD's own quad,
// which is what makes it inherit every transform the card already has — the 3D
// plane warp, the equip/attack-pick lift, and the attack swing's roll and travel
// — with no animation of its own to keep in sync.
//
// The quad is built from the card's averaged edge vectors rather than by warping
// a rect through PvMap: that keeps it a RIGID parallelogram lying on the card's
// plane, so it can never stretch or trapezoid on its own (the same rule the
// activation ring follows). MOTION transforms are inherited; FACING ones are
// deliberately not — no 180° flip for the opponent's copy and no 90° defense
// turn — so the art always reads upright while still riding the card.
//
//   q      the card's four screen corners, TL,TR,BR,BL
//   code   card passcode; GetCloseup resolves it (no close-up → nothing drawn)
//   bob    extra rise in card-heights for the idle hover (0 during the swing)
//   alpha  overall opacity
static void DrawCloseupOnQuad(ImDrawList* dl, const ImVec2* q, uint32_t code,
                              float bob, float alpha) {
    if (!dl || code == 0 || alpha <= 0.004f) return;
    int cuw = 0, cuh = 0;
    ImTextureID tex = textures::GetCloseup(code, &cuw, &cuh);
    if (!tex || cuw <= 0 || cuh <= 0) return;   // most cards have no close-up

    // The card's own axes, each averaged across both opposite edges so a
    // perspective quad still yields one honest "right" and one honest "down".
    ImVec2 ex(((q[1].x - q[0].x) + (q[2].x - q[3].x)) * 0.5f,
              ((q[1].y - q[0].y) + (q[2].y - q[3].y)) * 0.5f);
    ImVec2 ey(((q[3].x - q[0].x) + (q[2].x - q[1].x)) * 0.5f,
              ((q[3].y - q[0].y) + (q[2].y - q[1].y)) * 0.5f);
    float exl = std::sqrt(ex.x*ex.x + ex.y*ex.y);
    float eyl = std::sqrt(ey.x*ey.x + ey.y*ey.y);
    if (exl < 1.0f || eyl < 1.0f) return;

    // Size in CARD units. Height is a shade over the card's; width comes from the
    // image's OWN aspect (close-ups range from square-ish to tall, so card
    // proportions can't be assumed), then a width cap rescales the height to
    // match — never one axis alone, which would squash the art.
    float hU = 1.10f;
    float wU = hU * ((float)cuw / (float)cuh) * (eyl / exl);
    if (wU > 1.60f) { hU *= 1.60f / wU; wU = 1.60f; }

    // Top-Down reads much larger than 3D Perspective at the same card-unit size:
    // the flat view gives every zone its full un-foreshortened footprint, so art
    // sized to look right on a tilted board overpowers a flat one. Trim it 15%
    // there and leave 3D exactly as-is. Uniform on both axes (applied AFTER the
    // width cap) so this is a pure shrink and never changes the aspect.
    // NOTE: g_pv_on is already cleared by the time the close-up passes run, so
    // the view has to come from the setting itself, not that per-frame flag.
    if (!settings::Is3DPerspective()) { hU *= 0.85f; wU *= 0.85f; }

    // Raised so the art straddles the card's top edge and stands above it, plus
    // whatever idle bob the caller asked for. 0.27 rather than the original 0.42:
    // the art was sitting too high, so the anchor moved down 0.15 card-heights.
    const float cyU = -(0.27f + bob);

    ImVec2 cc((q[0].x + q[1].x + q[2].x + q[3].x) * 0.25f,
              (q[0].y + q[1].y + q[2].y + q[3].y) * 0.25f);
    ImVec2 C(cc.x + ey.x * cyU, cc.y + ey.y * cyU);
    ImVec2 hx(ex.x * wU * 0.5f, ex.y * wU * 0.5f);
    ImVec2 hy(ey.x * hU * 0.5f, ey.y * hU * 0.5f);

    int A8 = (int)(alpha * 255.0f);
    if (A8 > 255) A8 = 255;
    dl->AddImageQuad(tex,
                     ImVec2(C.x - hx.x - hy.x, C.y - hx.y - hy.y),
                     ImVec2(C.x + hx.x - hy.x, C.y + hx.y - hy.y),
                     ImVec2(C.x + hx.x + hy.x, C.y + hx.y + hy.y),
                     ImVec2(C.x - hx.x + hy.x, C.y - hx.y + hy.y),
                     ImVec2(0,0), ImVec2(1,0), ImVec2(1,1), ImVec2(0,1),
                     IM_COL32(255, 255, 255, A8));
}

// ── Card sheen sweep ────────────────────────────────────────────────────────
// A soft white light band that travels once across a card's ART along its own
// top-left → bottom-right diagonal, pauses, then repeats — paired with the
// pulsing white "quick effect" rim (see the chainable hand-card highlight in
// RenderField) so the whole card reads as live, not just its border. Clipped
// to [mn,mx] so the glow never bleeds past the card's own edges. `t` is a
// free-running clock (ImGui::GetTime()); the sweep loops on its own period.
//
// It is laid out in the card's OWN plane and mapped onto the card's four screen
// corners, so on a field zone in the 3D view (a leaning Field Spell or Extra
// Monster Zone, a defense card turned sideways) the band runs across the card
// as printed instead of across a flat screen box around it.
static inline ImVec2 CardQuadPt(const ImVec2 q[4], float u, float v) {
    const ImVec2 top(q[0].x + (q[1].x - q[0].x) * u, q[0].y + (q[1].y - q[0].y) * u);
    const ImVec2 bot(q[3].x + (q[2].x - q[3].x) * u, q[3].y + (q[2].y - q[3].y) * u);
    return ImVec2(top.x + (bot.x - top.x) * v, top.y + (bot.y - top.y) * v);
}

// A convex polygon cut down to the rectangle [0,w]x[0,h] (Sutherland-Hodgman).
static int ClipPolyToRect(const ImVec2* in, int n, float w, float h, ImVec2* out, int cap) {
    ImVec2 buf[2][24];
    int cnt = n < 24 ? n : 24;
    for (int i = 0; i < cnt; ++i) buf[0][i] = in[i];
    int cur = 0;
    for (int edge = 0; edge < 4 && cnt > 0; ++edge) {
        auto inside = [&](const ImVec2& p) {
            switch (edge) { case 0: return p.x >= 0.0f; case 1: return p.x <= w;
                            case 2: return p.y >= 0.0f; default: return p.y <= h; }
        };
        auto cut = [&](const ImVec2& p, const ImVec2& q) {
            float t = 0.0f;
            switch (edge) {
                case 0: t = (0.0f - p.x) / (q.x - p.x); break;
                case 1: t = (w - p.x) / (q.x - p.x); break;
                case 2: t = (0.0f - p.y) / (q.y - p.y); break;
                default: t = (h - p.y) / (q.y - p.y); break;
            }
            return ImVec2(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t);
        };
        int m = 0;
        const ImVec2* src = buf[cur];
        ImVec2* dst = buf[cur ^ 1];
        for (int i = 0; i < cnt && m < 22; ++i) {
            const ImVec2& p = src[i];
            const ImVec2& q = src[(i + 1) % cnt];
            const bool pi = inside(p), qi = inside(q);
            if (pi) dst[m++] = p;
            if (pi != qi) dst[m++] = cut(p, q);
        }
        cnt = m; cur ^= 1;
    }
    if (cnt > cap) cnt = cap;
    for (int i = 0; i < cnt; ++i) out[i] = buf[cur][i];
    return cnt;
}

// q: the card's corners in screen order (top-left, top-right, bottom-right,
// bottom-left).
static void DrawCardSheenSweepQ(ImDrawList* dl, const ImVec2 q[4], float t) {
    auto len = [](const ImVec2& a, const ImVec2& b) {
        return std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
    };
    const float cw = 0.5f * (len(q[0], q[1]) + len(q[3], q[2]));
    const float ch = 0.5f * (len(q[0], q[3]) + len(q[1], q[2]));
    if (cw <= 1.0f || ch <= 1.0f) return;
    const float diag = std::sqrt(cw*cw + ch*ch);
    const ImVec2 dir(cw / diag, ch / diag);     // TL -> BR travel direction
    const ImVec2 perp(-dir.y, dir.x);           // across the diagonal (band's long axis)

    const float SWEEP = 1.3f, PAUSE = 0.9f, PERIOD = SWEEP + PAUSE;
    float lt = std::fmod(t, PERIOD);
    if (lt < 0.0f) lt += PERIOD;
    if (lt > SWEEP) return;               // resting between sweeps
    const float ph = lt / SWEEP;          // 0..1 across the sweep
    const float ease = ph * ph * (3.0f - 2.0f * ph);   // smoothstep so it doesn't snap at corners

    // Travel a bit beyond both corners so the soft band fully enters/exits the
    // card instead of popping in already at full width.
    const float pad = diag * 0.20f;
    const float travel = -pad + ease * (diag + 2.0f * pad);
    const ImVec2 center(dir.x * travel, dir.y * travel);
    const ImVec2 along(perp.x * diag, perp.y * diag);

    // One band strip, cut to the card in its own plane and mapped onto the
    // corners. Each edge is split so the mapped strip bends with a perspective
    // quad rather than cutting straight across it.
    auto strip = [&](float half_w, ImU32 col) {
        const ImVec2 o(dir.x * half_w, dir.y * half_w);
        const ImVec2 poly[4] = {
            ImVec2(center.x - along.x - o.x, center.y - along.y - o.y),
            ImVec2(center.x - along.x + o.x, center.y - along.y + o.y),
            ImVec2(center.x + along.x + o.x, center.y + along.y + o.y),
            ImVec2(center.x + along.x - o.x, center.y + along.y - o.y) };
        ImVec2 cl[16];
        const int n = ClipPolyToRect(poly, 4, cw, ch, cl, 16);
        if (n < 3) return;
        constexpr int kSplit = 6;
        ImVec2 pts[16 * kSplit];
        int m = 0;
        for (int i = 0; i < n; ++i) {
            const ImVec2& p0 = cl[i];
            const ImVec2& p1 = cl[(i + 1) % n];
            for (int k = 0; k < kSplit; ++k) {
                const float f = (float)k / (float)kSplit;
                pts[m++] = CardQuadPt(q, (p0.x + (p1.x - p0.x) * f) / cw,
                                         (p0.y + (p1.y - p0.y) * f) / ch);
            }
        }
        dl->AddConvexPolyFilled(pts, m, col);
    };
    // Soft layered band: wide/faint outer glow tapering into a bright core edge,
    // the same additive-white language as the activation glow / summon bloom.
    const int   LAYERS = 5;
    const float BAND_W = (cw < ch ? cw : ch) * 0.16f;
    for (int i = LAYERS; i >= 1; --i) {
        const float w  = BAND_W * ((float)i / LAYERS);
        const int   al = (int)(60 * (1.0f - (float)(i - 1) / LAYERS));
        strip(w, IM_COL32(255, 255, 255, al));
    }
    // Bright, thin core line for the leading "edge" of the glow.
    strip(S(1.6f), IM_COL32(255, 255, 255, 175));
}

// ── The "you can act on this" pulse ─────────────────────────────────────────
// One clock and one curve for every rim in the game that means "this card is
// live right now", so a hand card, a field monster and a set trap all breathe
// together instead of each drifting on its own sine. 6/s is the rate the
// quick-effect hand rim already used and the one the look is recognised by.
static inline float QuickPulse(float t) { return 0.5f + 0.5f * std::sin(t * 6.0f); }

// The same clock, breathing 80% less. For cards that CAN be acted on but are not
// the urgent thing on the board: an activatable hand card, a monster that can
// Special Summon itself. Sharing QuickPulse's rate rather than slowing it down
// is the point — every rim still rises and falls together, so the softer ones
// read as a quieter member of one family instead of a second, competing rhythm.
// Amplitude is scaled about the midpoint, so the mean brightness is unchanged
// and only the swing shrinks.
static inline float SoftPulse(float t) { return 0.5f + (QuickPulse(t) - 0.5f) * 0.2f; }

// ── Shuffle animation timing ─────────────────────────────────────────────────
// Hand: gather to the middle, hold for a beat, spread back into the order the
// engine already put them in. No rattle — the gather and the spread carry the
// idea on their own, and a stack of cards vibrating in place read as a glitch
// rather than as shuffling. The hold is short deliberately: long enough for the
// grouping to register as a distinct moment, short enough that it is a beat and
// not a stall. The whole thing stays brief because the core fires a hand shuffle
// on every hand REVEAL too, and a long animation there would be maddening.
constexpr float kHandGatherDur = 0.16f;
constexpr float kHandHoldDur   = 0.10f;
constexpr float kHandSpreadDur = 0.22f;
constexpr float kHandShufDur   = kHandGatherDur + kHandHoldDur + kHandSpreadDur;
// Deck: a short burst of riffling — there is no gather phase because the cards
// are already a single stack. Trimmed from a full second, which dragged past the
// point the idea had landed.
constexpr float kDeckShufDur   = 0.70f;

// Ease used by both: slow at the ends, quick through the middle, so cards leave
// and arrive without a visible jerk.
static inline float ShufEase(float f) {
    if (f <= 0.0f) return 0.0f;
    if (f >= 1.0f) return 1.0f;
    return f * f * (3.0f - 2.0f * f);
}

// How gathered the hand is right now: 0 laid out, 1 stacked in the middle.
// Returns 0 when no shuffle is running, so every caller can multiply by it
// unconditionally.
static inline float HandGather(float t) {
    if (t < 0.0f) return 0.0f;
    if (t < kHandGatherDur) return ShufEase(t / kHandGatherDur);
    if (t < kHandGatherDur + kHandHoldDur) return 1.0f;
    return 1.0f - ShufEase((t - kHandGatherDur - kHandHoldDur) / kHandSpreadDur);
}

// Where one riffling deck card sits along the stack's own X axis this instant,
// as a signed fraction of the pile's width.
//
// A smooth sine per card rather than a stepped hash. The stepped version snapped
// between positions, which is right for a hand being squared up but reads as a
// glitch on a deck — cards being riffled SLIDE. Each card gets its own rate and
// phase so the four never travel as one block, and because it is continuous the
// motion is identical at 60Hz and 144Hz without needing a time bucket.
static inline float DeckRiffleX(int k, float t) {
    const float w  = 9.5f + 2.4f * (float)k;   // rad/s — distinct per card
    const float ph = 1.7f * (float)k;
    const float slide = std::sin(t * w + ph);

    // A whisper of jitter on top of the slide. Pure sine motion read as too
    // clean — cards being handled catch and skip, they do not glide on rails —
    // but the jitter has to stay small enough to be texture rather than
    // vibration, so it is a fraction of the slide's own amplitude.
    //
    // Bucketed at 30Hz for the same reason the original stepped version was:
    // sampling the hash per FRAME would make the jitter finer on a 144Hz monitor
    // than on a 60Hz one, so the same code would look like a different effect on
    // different machines. Stateless hash of (card, bucket) — nothing to store.
    const uint32_t bucket = (uint32_t)(t * 30.0f);
    uint32_t h = ((uint32_t)k * 0x9E3779B9u) ^ (bucket * 0x85EBCA6Bu);
    h ^= h >> 15; h *= 0x2545F491u; h ^= h >> 13;
    const float jit = (float)(h & 0xFFFFu) / 65535.0f - 0.5f;   // [-0.5, +0.5]
    return slide + jit * 0.16f;
}

// ── Card-back motes ─────────────────────────────────────────────────────────
// Transparent white specks drifting up off a face-down card, for a set
// Spell/Trap that can be activated right now.
//
// The face-up version of this cue is DrawCardSheenSweep: a light band travelling
// across the artwork. That reads because there is artwork for it to travel
// across. A card back is one flat repeating pattern, and a band crossing it just
// looks like a rendering fault — nothing about the back changes, so the eye has
// nothing to attach the motion to. Particles rising off the whole face say the
// same thing ("something is alive under here") without needing the surface to
// carry the effect.
//
// Stateless, like RimEmbersQuad further down: every mote is a pure function of
// (seed, index, time), so there is no buffer to own, nothing to reset between
// duels, and no cost at all on the frames when nothing is activatable. `seed`
// should differ per card — the zone key works — or every set card on the board
// emits the identical pattern in lockstep.
// q: the card's corners in screen order, so in the 3D view the motes rise off
// the card itself and never off the empty corners of its bounding box.
static void DrawCardBackMotes(ImDrawList* dl, const ImVec2 q[4],
                              float t, uint32_t seed) {
    auto len = [](const ImVec2& a, const ImVec2& b) {
        return std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
    };
    const float w = 0.5f * (len(q[0], q[1]) + len(q[3], q[2]));
    const float h = 0.5f * (len(q[0], q[3]) + len(q[1], q[2]));
    if (w <= 2.0f || h <= 2.0f) return;

    const int NM = 14;
    for (int i = 0; i < NM; ++i) {
        auto rnd = [&](int slot) {
            uint32_t x = seed + (uint32_t)i * 2246822519u + (uint32_t)slot * 3266489917u;
            x ^= x >> 15; x *= 2246822519u;
            x ^= x >> 13; x *= 3266489917u;
            x ^= x >> 16;
            return (float)(x & 0xFFFFu) * (1.0f / 65535.0f);
        };
        // Each mote runs its own loop at its own rate, so the group never
        // pulses as one — which is what would make it read as a flashing card
        // rather than as something smouldering.
        const float life = 1.30f + rnd(1) * 1.20f;
        float ph = t / life + rnd(2);
        ph -= std::floor(ph);

        // Born anywhere on the face, rising and drifting slightly sideways. The
        // rise is a fraction of the card's own height so it behaves the same on
        // a hand card and on a far-row zone in perspective.
        const float bu = 0.08f + 0.84f * rnd(3);
        const float bv = 0.10f + 0.85f * rnd(4);
        const float mu = bu + 0.10f * (rnd(5) - 0.5f) * ph;
        const float mv = bv - (0.16f + 0.20f * rnd(6)) * ph;
        const ImVec2 mp = CardQuadPt(q, mu, mv);
        const float px = mp.x, py = mp.y;

        // Fade in fast, out slow — a speck that appears at full brightness reads
        // as a dead pixel.
        float al = (ph < 0.16f) ? (ph / 0.16f) : (1.0f - (ph - 0.16f) / 0.84f);
        al *= 0.45f + 0.55f * rnd(7);
        if (al <= 0.02f) continue;

        const float r = S(0.75f) * (0.55f + 0.95f * rnd(8));
        dl->AddCircleFilled(ImVec2(px, py), r * 2.6f,
                            IM_COL32(255, 255, 255, (int)(al * 34.0f)), 8);
        dl->AddCircleFilled(ImVec2(px, py), r,
                            IM_COL32(255, 255, 255, (int)(al * 150.0f)), 7);
    }
}

// ── Text sheen sweep ────────────────────────────────────────────────────────
// The same travelling light as DrawCardSheenSweep above, but riding a line of
// TEXT instead of a card face.
//
// The card version paints a translucent white band over the art. Doing that to
// a banner would light up the whole box, which is the opposite of what's wanted
// here — the shimmer has to belong to the words. So this version re-draws the
// GLYPHS inside a narrow vertical window that walks from one end of the string
// to the other: within that window the text is stamped several times at small
// offsets, which blooms the strokes and reads as a highlight travelling through
// the letters. Nothing is drawn outside the window, so the panel behind the
// text never brightens.
//
// Note the base text must already be opaque white when this is called, so the
// stamps land as a HALO around each stroke rather than on it — white on white
// adds nothing, white beside white is the glow. That is why the offsets matter
// more here than the alpha does.
//
// Timing is deliberately identical to the card sweep (1.3s travel, 0.9s rest)
// so a banner and the quick-effect cards it is talking about shimmer in step
// instead of beating against each other.
//
// `pos` is the same top-left the caller hands to AddText and `ts` the size it
// measured; `t` is a free-running clock (ImGui::GetTime()).
static void DrawTextSheenSweep(ImDrawList* dl, ImFont* f, float sz,
                               const ImVec2& pos, const ImVec2& ts,
                               const char* txt, float t) {
    if (!f || !txt || ts.x <= 1.0f || sz <= 0.0f) return;

    const float SWEEP = 1.3f, PAUSE = 0.9f, PERIOD = SWEEP + PAUSE;
    float lt = std::fmod(t, PERIOD);
    if (lt < 0.0f) lt += PERIOD;
    if (lt > SWEEP) return;                        // resting between sweeps
    float ph   = lt / SWEEP;
    float ease = ph * ph * (3.0f - 2.0f * ph);     // smoothstep, same as the card

    // Half-width of the lit window. Part of it scales with the string so a long
    // banner doesn't take forever to light up, part with the font so a short one
    // still gets a window wider than a single letter.
    float half = ts.x * 0.22f + sz * 0.35f;
    // Start fully off the left end and finish fully off the right, so the sweep
    // enters and leaves at zero rather than popping in mid-word.
    float cx   = pos.x - half + ease * (ts.x + 2.0f * half);

    // Sliced into vertical strips because ImGui's clip rects are axis-aligned:
    // one rect would drag two hard edges across the letters. Each strip carries
    // its own alpha from a squared-cosine falloff, giving the window soft
    // shoulders that fade in and out of the glyphs instead of scraping over them.
    // Three slices, down from eight. Every slice re-draws the whole string EIGHT
    // times (four outer offsets, four inner) inside its own clip rect, so this
    // loop alone was 64 text draws — for a sweep that crosses the chain window's
    // label in under half a second and whose only job is a soft-edged highlight.
    // The squared-cosine falloff is broad relative to the window, so three
    // samples of it still read as a gradient rather than as bands.
    const int SLICES = 3;
    float top = pos.y - sz * 0.45f, bot = pos.y + ts.y + sz * 0.45f;
    for (int i = 0; i < SLICES; ++i) {
        float u0 = (float)i / SLICES, u1 = (float)(i + 1) / SLICES;
        float x0 = cx - half + 2.0f * half * u0;
        float x1 = cx - half + 2.0f * half * u1;
        float u  = (u0 + u1) - 1.0f;               // -1 .. +1 across the window
        float w  = std::cos(u * 1.5707963f);
        w *= w;
        int a_in  = (int)(96.0f * w);              // tight ring — the bright core
        int a_out = (int)(52.0f * w);              // wide ring  — the soft spread
        if (a_in <= 1) continue;
        dl->PushClipRect(ImVec2(x0, top), ImVec2(x1, bot), true);
        const float r1 = sz * 0.055f, r2 = sz * 0.125f;
        ImU32 c1 = IM_COL32(255, 255, 255, a_in);
        ImU32 c2 = IM_COL32(255, 255, 255, a_out);
        dl->AddText(f, sz, ImVec2(pos.x - r2, pos.y), c2, txt);
        dl->AddText(f, sz, ImVec2(pos.x + r2, pos.y), c2, txt);
        dl->AddText(f, sz, ImVec2(pos.x, pos.y - r2), c2, txt);
        dl->AddText(f, sz, ImVec2(pos.x, pos.y + r2), c2, txt);
        dl->AddText(f, sz, ImVec2(pos.x - r1, pos.y), c1, txt);
        dl->AddText(f, sz, ImVec2(pos.x + r1, pos.y), c1, txt);
        dl->AddText(f, sz, ImVec2(pos.x, pos.y - r1), c1, txt);
        dl->AddText(f, sz, ImVec2(pos.x, pos.y + r1), c1, txt);
        dl->PopClipRect();
    }
}

// ── Spotlit card text ───────────────────────────────────────────────────────
// Draws `text` word-wrapped at the current cursor, mirroring ImGui's own wrap
// algorithm (same technique the deck editor's DrawCardTextSelectable uses:
// walk CalcWordWrapPosition to build line byte-ranges, then AddText each line
// off the raw draw list) so wrapping matches what ImGui::TextWrapped would
// have produced. The difference: an optional byte range [hl_a, hl_b) renders
// as a pulsing bright-white glow instead of flat `normal_col` — used to
// spotlight whichever effect on a card just activated. hl_a < 0 (or
// hl_b <= hl_a) means "no highlight", which falls back to one flat color for
// the whole block — the same look the previewer always had.
//
// Must be called with the font/scale already pushed (matches the caller's
// existing PushFont/SetWindowFontScale around the old plain TextColored call)
// and advances the ImGui layout cursor by the wrapped block's height via
// Dummy(), since it draws through the raw draw list rather than ImGui's own
// text widgets.
// scroll_into_view: when true AND a highlight is present, scrolls the ENCLOSING
// child window (this must be called between BeginChild/EndChild) so the start of
// the highlighted span is visible instead of possibly sitting below the fold on
// a long card. The caller is responsible for only passing true on the one frame
// it wants this to happen (see EffectSpotlight::scrolled) — called every frame,
// this would fight the player's own manual scrolling.
// One wrapped line, as a byte range into the source string.
// struct WrapLine moved to screen_duel_internal.hpp with the wrap memo.

// The spotlight text-wrap memo moved to screen_duel_internal.hpp with
// DrawSpotlitCardText, which is its only user.

// DrawSpotlitCardText moved to screen_duel_internal.hpp.

// DrawCardFit moved to screen_duel_internal.hpp — the board and the browser
// overlays must scale a card the same way.

// DrawCardFitRotated moved to screen_duel_internal.hpp.

// ─────────────────────────────────────────────────────────────────────────────
//  MD Hands — arbitrary-angle card drawing
//
//  DrawCardFitRotated above turns a card exactly 90°, which it can do by simply
//  swapping width for height. A fanned hand needs a few degrees, which it can't.
//  These four helpers do the general case: build the four corners of a rect
//  rotated by an arbitrary angle about an arbitrary pivot, and draw through
//  AddImageQuad / AddQuad instead of AddImage / AddRect.
//
//  The angle arrives PRE-DECOMPOSED as (cs, sn) = (cos θ, sin θ). One trig pair
//  is computed per card in draw_hand and then reused by every draw that card
//  makes — art, rim, selection glow — instead of each helper recomputing it.
//
//  Rounded corners are the one casualty: ImDrawList can round an axis-aligned
//  AddRect but not a free quad. At the tilt angles a hand fan uses (under 10°)
//  a square corner on a card whose art already has its own rounded border is not
//  something you can see, so this is a fair trade for not hand-rolling a rounded
//  polygon builder.
//
//  None of these consult g_pv_on. They are only ever called from the hand, and
//  the hand draws with the 3D-perspective state already cleared — see the
//  `g_pv_on = false;` immediately before the draw_hand calls.
// ─────────────────────────────────────────────────────────────────────────────
static inline ImVec2 TiltPt(const ImVec2& p, const ImVec2& pivot, float cs, float sn) {
    const float dx = p.x - pivot.x, dy = p.y - pivot.y;
    return ImVec2(pivot.x + dx * cs - dy * sn,
                  pivot.y + dx * sn + dy * cs);
}

// Corners in AddImageQuad's expected order: top-left, top-right, bottom-right,
// bottom-left — i.e. clockwise on screen, matching UV (0,0),(1,0),(1,1),(0,1).
static inline void TiltRect(const ImVec2& mn, const ImVec2& mx, const ImVec2& pivot,
                            float cs, float sn, ImVec2 out[4]) {
    out[0] = TiltPt(ImVec2(mn.x, mn.y), pivot, cs, sn);
    out[1] = TiltPt(ImVec2(mx.x, mn.y), pivot, cs, sn);
    out[2] = TiltPt(ImVec2(mx.x, mx.y), pivot, cs, sn);
    out[3] = TiltPt(ImVec2(mn.x, mx.y), pivot, cs, sn);
}

// The axis-aligned bounding box of that tilted rect. This is what a tilted card
// hands to ImGui as its clickable area: ImGui's hit-testing is rect-based, and
// true polygon hit-testing across a fan of overlapping tilted cards would need
// its own front-to-back resolution pass to stay unambiguous. A bounding box over
// a <10° tilt overshoots by a few pixels at the corners, which is invisible next
// to the bug this whole round is fixing.
static inline void TiltRectAABB(const ImVec2& mn, const ImVec2& mx, const ImVec2& pivot,
                                float cs, float sn, ImVec2& out_mn, ImVec2& out_mx) {
    ImVec2 q[4];
    TiltRect(mn, mx, pivot, cs, sn, q);
    out_mn = out_mx = q[0];
    for (int k = 1; k < 4; ++k) {
        if (q[k].x < out_mn.x) out_mn.x = q[k].x;
        if (q[k].y < out_mn.y) out_mn.y = q[k].y;
        if (q[k].x > out_mx.x) out_mx.x = q[k].x;
        if (q[k].y > out_mx.y) out_mx.y = q[k].y;
    }
}

// DrawCardFit's flat path, then rotated: aspect-fit the texture inside the box
// exactly as DrawCardFit does (so a tilted card is the same SIZE as an untilted
// one — only turned), then spin the fitted rect's corners about the pivot.
static void DrawCardFitTilted(ImDrawList* dl, ImTextureID tex, int tw, int th,
                              ImVec2 dmin, ImVec2 dmax,
                              const ImVec2& pivot, float cs, float sn,
                              ImU32 tint = IM_COL32_WHITE) {
    const float bw = dmax.x - dmin.x, bh = dmax.y - dmin.y;
    ImVec2 q[4];
    if (!tex || tw <= 0 || th <= 0) {
        TiltRect(dmin, dmax, pivot, cs, sn, q);
        dl->AddQuadFilled(q[0], q[1], q[2], q[3], theme::U32(theme::HEX_DEEP));
        return;
    }
    const float sc = (bw / tw < bh / th) ? bw / tw : bh / th;
    const float w  = tw * sc, h = th * sc;
    const float ox = dmin.x + (bw - w) * 0.5f, oy = dmin.y + (bh - h) * 0.5f;
    TiltRect(ImVec2(ox, oy), ImVec2(ox + w, oy + h), pivot, cs, sn, q);
    dl->AddImageQuad(tex, q[0], q[1], q[2], q[3],
                     ImVec2(0,0), ImVec2(1,0), ImVec2(1,1), ImVec2(0,1), tint);
    if (g_card_foil > 0)
        foils::DrawQuad(dl, g_card_foil, q[0], q[1], q[2], q[3],
                        ImVec2(0,0), ImVec2(1,0), ImVec2(1,1), ImVec2(0,1), TintAlpha(tint), h);
}

// AddRect / AddRectFilled for a tilted rect. There is no `rounding` parameter:
// unlike the axis-aligned originals these cannot round a corner at all (see the
// header comment), so rather than accept an argument that would silently do
// nothing, it is dropped entirely. The asymmetry with the untilted calls is
// absorbed by the rimRect / fillRect shim lambdas in draw_hand, which pass
// rounding on one branch and not the other.
static inline void AddRectTilted(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx,
                                 const ImVec2& pivot, float cs, float sn,
                                 ImU32 col, float thickness) {
    ImVec2 q[4];
    TiltRect(mn, mx, pivot, cs, sn, q);
    dl->AddQuad(q[0], q[1], q[2], q[3], col, thickness);
}

static inline void AddRectFilledTilted(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx,
                                       const ImVec2& pivot, float cs, float sn, ImU32 col) {
    ImVec2 q[4];
    TiltRect(mn, mx, pivot, cs, sn, q);
    dl->AddQuadFilled(q[0], q[1], q[2], q[3], col);
}

// A continuously-spinning icon (EdoPro-style "activation ring") centred on an
// arbitrary screen point — used to mark a PILE (Deck/GY/Banished/Extra) that
// currently has something activatable in it (ignition effect, optional chain
// trigger, or a special-summon procedure). `angle_rad` is the current spin
// angle; `ex_axis`/`ey_axis` are the on-screen vectors the icon's LOCAL +X and
// +Y unit-square corners map to — i.e. "where does local (1,0) end up" and
// "where does local (0,1) end up". Top-Down callers pass a plain perpendicular
// pair (radius,0)/(0,radius) for an upright circle; 3D-Perspective callers pass
// a pair of the SAME length, just rotated to match the zone's own tilt — so the
// icon turns to visually align with the mat's plane WITHOUT being squashed into
// an ellipse (equal-length axes keep it a true circle no matter the rotation).
//
// The spin rotation is applied FIRST, in pure local (u,v) space, and
// ex_axis/ey_axis are applied SECOND as one fixed linear map for the whole
// icon — i.e. a single affine transform, not four independently-positioned
// corners the way PvMap()/AddQuad's per-corner bilinear mapping works. Equal-
// length, perpendicular axes keep the result a true circle (just rotated);
// unequal lengths would stretch it into an ellipse and non-perpendicular axes
// would shear it — callers should avoid both unless an ellipse/shear is
// actually wanted. Either way this is one affine map, never the kind of
// independently-warped-corners trapezoid a raw four-corner PvMap() quad would
// produce — that's not what a spinning ring should ever look like.
//
// uv0/uv1 select a sub-rectangle of the texture, so a SPRITE-SHEET frame can go
// through this same oriented-quad path instead of a plain axis-aligned AddImage.
// That is what lets the gold spiral sheet and the white ring share one geometry:
// two markers on the same pile have to agree about where the centre is and which
// way the mat plane runs, or they read as two unrelated things that happen to
// overlap. An angle of 0 is normal for a sheet — it animates its own rotation.
static void DrawSpinningIcon(ImDrawList* dl, ImTextureID tex, ImVec2 center,
                             ImVec2 ex_axis, ImVec2 ey_axis, float angle_rad,
                             ImU32 tint = IM_COL32_WHITE,
                             ImVec2 uv0 = ImVec2(0.0f, 0.0f),
                             ImVec2 uv1 = ImVec2(1.0f, 1.0f)) {
    if (!tex) return;
    float c = std::cos(angle_rad), s = std::sin(angle_rad);
    // Unit-square corners (-1,-1)..(-1,1), spun by angle_rad in LOCAL space
    // first, THEN mapped through the (ex_axis, ey_axis) basis.
    static const float lu[4] = {-1.0f,  1.0f, 1.0f, -1.0f};
    static const float lv[4] = {-1.0f, -1.0f, 1.0f,  1.0f};
    ImVec2 p[4];
    for (int i = 0; i < 4; ++i) {
        float ru = lu[i]*c - lv[i]*s, rv = lu[i]*s + lv[i]*c;
        p[i] = ImVec2(center.x + ru*ex_axis.x + rv*ey_axis.x,
                      center.y + ru*ex_axis.y + rv*ey_axis.y);
    }
    dl->AddImageQuad(tex, p[0], p[1], p[2], p[3],
                     ImVec2(uv0.x, uv0.y), ImVec2(uv1.x, uv0.y),
                     ImVec2(uv1.x, uv1.y), ImVec2(uv0.x, uv1.y), tint);
}

// ── Combat FX sheets ─────────────────────────────────────────────────────────
// Two sprite sheets carry the game's damage feedback. Both use a
// column-major-into-rows cell walk with one wrinkle: their first cell is EMPTY — the exporter
// wrote frame 0 as a fully transparent plate — so playback starts at cell 1 and
// the frame windows below are stated explicitly rather than derived from
// cols*rows. Playing the blank cell would have opened every hit with a dropped
// frame.
//
//   fx/hit_splat_spritesheet   2400×1600, 6×4 grid of 400×400 cells, art in 1..15
//
// (Battle destruction had a sheet too. It is drawn live now: dfx::BreakCard.)

// How long the whole hit burst lasts. Longer than the 0.25s procedural flare it
// replaced because the sheet has a real dissipation at the end that the flare
// (which just shrank to nothing) didn't.
static const float kHitSplatDur  = 0.45f;
// The crack. "Quick" is the point — the card should read as breaking, not as
// slowly disintegrating. The core's battle-destruction pace hold (38/60s, see
// duel_engine.cpp's MSG_MOVE handler) covers it until the pieces are loose.
static const float kCardCrackDur = 0.78f;

// ── One flight clock for every card move ─────────────────────────────────────
// Field arrivals, pile arrivals, material attaches and hand flights each used to
// carry their own hard-coded duration (0.68 / 0.80 / 0.62 / 0.55 …), so the same
// card covered similar distances at visibly different speeds depending on which
// code path happened to spawn it. They all ask here now: a short base plus a
// little extra for distance (as a fraction of the field's height), so a hop to
// the next zone is brisk and a cross-board trip still reads as travel.
//
// Tuned against the cues: set.wav's snap peaks ~50ms in and the whole sample is
// ~0.6s, so a typical hand→zone flight (~0.45s) now lands inside its own sound
// instead of gliding on after it has finished. Divided by the Settings → Card
// Speed scale so the whole family speeds up or relaxes together.
static float CardFlightDur(float sx, float sy, float ex, float ey, float field_h) {
    const float dx = ex - sx, dy = ey - sy;
    const float d  = std::sqrt(dx * dx + dy * dy) / std::max(1.0f, field_h);
    float t = 0.36f + 0.20f * d;
    if (t < 0.38f) t = 0.38f;
    if (t > 0.54f) t = 0.54f;
    return t / settings::CardSpeedScale();
}
// Shared easing for every card flight (board and hand alike): ease-out cubic —
// a decisive launch and a soft settle.
static inline float CardFlightEase(float u) {
    const float k = 1.0f - u;
    return 1.0f - k * k * k;
}
// A brief rim pulse where a card has just touched down, so every landing — any
// origin, any destination — gets the same small confirmation.
// kind: 0 = a pile arrival (quiet rim), 1 = a spell / trap / set card placed in
// a zone (rim + a second ring), 2 = a monster arriving face-up (the full hit:
// flash, two rings and a burst of streaks).
struct LandFx { float x, y, w, h, t; bool side; int kind; };
static std::vector<LandFx> g_land_fx;
static const float kLandFxDur = 0.24f;
// The Deck's jostle when a card is put back into it; -1 = still.
static float g_deck_bump[2] = { -1.0f, -1.0f };
static const float kDeckBumpDur = 0.36f;
// The Field Spell art on the mat. The newest face-up Field Spell owns the whole
// mat; when it leaves, one that is still face-up comes back. Kept as a short pile
// of layers so that one picture fades straight into the next.
struct FieldLayer { uint32_t code; int owner; float a; };
static std::vector<FieldLayer> g_field_layers;
static uint32_t g_field_up[2]    = { 0, 0 };   // the Field Spell each side has face-up
static int      g_field_order[2] = { 0, 0 };   // the higher one was played later
static int      g_field_count    = 0;
// Is the pick on screen one of summon materials or tributes? Latched, because the
// core asks for the next material without repeating the hint. The beam of light
// and the shine sound are for those picks only: choosing what to Pendulum Summon,
// a target or a cost keeps just the coloured rim.
// Which Summon it is for (engine::SelectSummonKind), -1 when it is neither.
static int g_material_pick = -1;
static inline int  MaterialKind()     { return engine::SelectHintDesc() != 0 ? engine::SelectSummonKind() : g_material_pick; }
static inline bool PickingMaterials() { return MaterialKind() >= 0; }
ImU32 PickedRim() { const int k = MaterialKind(); return k >= 0 ? dfx::OrbRim((dfx::Orb)k) : kSelectedCyan; }
static const float kFieldArt = 0.70f;          // how strongly it shows at 100% visibility
// Pile heights as drawn: they ease to the real count instead of stepping.
static float g_pile_n[2][4] = { { -1, -1, -1, -1 }, { -1, -1, -1, -1 } };
static inline float LandFxDur(int kind) { return kind == 2 ? 0.42f : (kind == 1 ? 0.32f : kLandFxDur); }
// DEV AID (effects preview only): leave a landing rim at a spot, so the preview
// shows the rim and its dust on the same quad. Nothing in a real duel calls this.
void DuelDevLandRim(float x, float y, float w, float h, int kind) {
    g_land_fx.push_back(LandFx{ x, y, w, h, 0.0f, false, kind });
}

// ── Face-down → face-up flips ────────────────────────────────────────────────
// A Set card that is activated (or a monster that is Flip Summoned) used to
// change from back to front in a single frame. Each zone now remembers what it
// was showing last frame; when the SAME card goes from face-down to face-up it
// is turned over in place — the back squashes to its edge, the front opens out
// from it — with a flash on the turn.
struct ZoneFace { uint32_t id = 0; bool face_up = true; int frame = -10; bool defense = false; };
struct FaceFlip { uint32_t key = 0; float t = 0.0f; };
static std::unordered_map<uint32_t, ZoneFace> g_zone_face;
static std::vector<FaceFlip> g_face_flips;
static const float kFaceFlipDur = 0.30f;
// ── ATK <-> DEF turns ────────────────────────────────────────────────────────
// A monster changing battle position used to snap a quarter turn in one frame.
// The only card draws that exist for the board are upright and exactly sideways
// (DrawCardFit / DrawCardFitRotated, both of which also carry the 3D projection),
// so the turn is not faked with an in-between angle: the card lands in its new
// position slightly squashed and settles out to full size with a soft rim. Same
// bookkeeping as the flips above — keyed by zone, found through ZoneFace.
static std::vector<FaceFlip> g_pos_turns;
static const float kPosTurnDur = 0.30f;

// ── Hand slide ───────────────────────────────────────────────────────────────
// When a hand's size changes, the cards that stay ease from where they were
// drawn to their new slots instead of jumping. Only the flat-layout X is
// remembered: the MD Hands arc is sampled from a card's screen X, so the lift and
// the tilt follow the slide for free. `from` is each card's offset from its new
// slot at the moment the hand changed; one clock per player runs it down to 0.
struct HandSlide {
    int      n = -1;              // hand size last frame (-1 = never drawn)
    float    t = -1.0f;           // seconds into the slide; < 0 = at rest
    float    px[64]   = {0};      // slot-centre X each card was drawn at last frame
    uint32_t id[64]   = {0};      // ...and which card that was
    float    from[64] = {0};      // offset still to travel, at t = 0
};
static HandSlide g_hand_slide[2];
static const float kHandSlideDur = 0.18f;

// ── Turn banner ──────────────────────────────────────────────────────────────
// Rides on the phase slide (RenderPhaseSlide draws both). File statics because
// it is drawing-layer state only: which turn was last announced, and the clock.
struct TurnBanner {
    uint64_t epoch  = 0;      // duel this state belongs to
    int      turn   = -1;     // last turn number seen (-1 = nothing latched yet)
    int      active = -1;     // ...and whose it was
    bool     first  = false;  // the duel's opening turn is still owed a banner
    float    t      = -1.0f;  // seconds into the sweep; < 0 = idle
    int      show_turn = 0;   // what the sweep on screen says
    bool     show_mine = true;
};
static TurnBanner g_turn_banner;
static const float kTurnBannerIn = 0.16f, kTurnBannerHold = 0.50f, kTurnBannerOut = 0.24f;
// Where the two LP bars were drawn this frame ([0] = yours, [1] = the
// opponent's), so the turn tag can hang under the right one.
static float g_lpbar_cx[2] = { 0.0f, 0.0f };
static float g_lpbar_bottom = 0.0f;
// Read-only view of the above for the effects preview. False until a bar has
// been drawn.
bool DuelLpBarAnchor(bool mine, float* cx, float* bottom) {
    if (g_lpbar_bottom <= 0.0f) return false;
    *cx = g_lpbar_cx[mine ? 0 : 1];
    *bottom = g_lpbar_bottom;
    return true;
}

// A replay was just rebuilt to another moment (a step back, a seek, a change of
// chair). Set in Render where the seek is noticed, consumed by the field pass,
// which snaps every animation tracker to the board instead of flying the whole
// duel's worth of cards across it.
static bool g_rp_seek_snap = false;
// Frame number until which a negated card is taken as already-negated rather
// than freshly negated: a seek rebuilds the board, the snap forgets every
// zone's previous negation, and without this every negated card on the new
// board played the Negate sound and shake again.
static int g_neg_quiet_until = -1;
// One negation, one zap. A card can be told it was negated twice over for the
// same event: the chain link's MSG_CHAIN_DISABLED / NEGATED pulse and its own
// STATUS_DISABLED turning on (a targeted negate on a monster whose effect is on
// the chain does both, a moment apart). Each used to play the sound and start
// the shake, so the card was visibly zapped twice. Keyed per zone; a second
// report inside the window only extends the grey, it does not zap again.
static std::unordered_map<uint32_t, float> g_neg_zap_at;
static bool NegZapFresh(uint32_t zkey, float now) {
    auto it = g_neg_zap_at.find(zkey);
    if (it != g_neg_zap_at.end() && now - it->second < 1.5f) return false;
    g_neg_zap_at[zkey] = now;
    return true;
}
// A spectator switched sides: handled exactly like a replay jump (below).
static bool g_spec_switch = false;

// ── LP edge vignette ─────────────────────────────────────────────────────────
// A brief colour wash along the screen edge of the player whose life just moved
// (bottom = local player, top = opponent). One per seat; a second hit restarts it.
struct LpVignette { float t = -1.0f; float strength = 0.0f; bool heal = false; };
static LpVignette g_lp_vig[2];
// How low each seat's life is, eased 0..1 (see the low-life cues).
static float g_lp_low[2] = { 0.0f, 0.0f };
static float LpLowGoal(int life, int start) {
    const int line = start > 4000 ? 2000 : start / 4;
    return (life > 0 && life < line) ? 1.0f : 0.0f;
}
// The last strike that landed: where, who swung, and when (ImGui time). A damage
// number starts from the card that was hit.
struct LastStrike { float hx = 0, hy = 0, ax = 0, ay = 0; int con = -1; double t = -100.0; };
static LastStrike g_strike;

// ── The finishing blow ───────────────────────────────────────────────────────
// When life points end the duel, the board is held for a beat before the result:
// time slows, the colour drains, and then the word lands. Presentation only —
// the duel is already decided and scored when this starts. Any other ending
// (a forfeit, a clock, a lost link, an empty Deck) goes straight to the result.
static float g_fin_t    = -1.0f;    // seconds into the hold; < 0 = none
static bool  g_fin_slam = false;    // this result came out of a finishing blow
static float g_fin_wash = 0.0f;     // the drained look, 0..1
static float g_fin_lag  = 0.0f;     // how far the attack swing's clock has fallen behind
static const float kFinHold = 1.25f;
static float FinTimeScale() {
    if (g_fin_t < 0.0f) return 1.0f;
    const float u = g_fin_t / kFinHold;
    return u < 0.55f ? 0.16f : 0.16f + 0.44f * (u - 0.55f) / 0.45f;
}
static void FinReset() { g_fin_t = -1.0f; g_fin_slam = false; g_fin_wash = 0.0f; g_fin_lag = 0.0f; }
static const float kLpVigDur = 0.60f;

// ── Chain link pop / collapse ────────────────────────────────────────────────
// Per link number (unique across a chain): how long its ring has been up, and how
// long since it left. ChainRingFx only carries a fade, which is too short and too
// plain to hang an overshoot or a resolve flash on.
static const int   kChainFxMax    = 32;
static float g_chain_in[kChainFxMax];              // seconds since the ring appeared
static float g_chain_out[kChainFxMax];             // seconds since it left; < 0 = still up
static bool  g_chain_live[kChainFxMax];            // ring exists (set on first sight)
static const float kChainInDur  = 0.30f;
static const float kChainOutDur = 0.24f;
static const float kChainOutGrace = 0.035f;        // unseen this long before it counts as gone
// Set by a replay seek: the rings on the rebuilt board are already standing, so
// the next ring pass adopts them fully grown, without the pop or its sparks.
static bool  g_chain_quiet     = false;
// How hot each link's seal burns, eased: 1 = the newest link (the one that
// resolves next), falling off for the links under it.
static float g_chain_heat[kChainFxMax];
// The rattle as a ring lands on its card: the highest link that has had its own, and the
// one still to come with how long it has waited (0 = none).
static int   g_chain_heard = 0, g_chain_due = 0;
static float g_chain_due_t = 0.0f;

// ── Chain seal ───────────────────────────────────────────────────────────────
// The link marker, drawn live: a dark crimson disc in a gilded rim, a notch on
// the rim for every link, and the link number large in the middle. Heat runs a
// white-hot ramp — old gold, pale gold, near white — so the newest link is the
// brightest thing on the board, and it never turns red against the red mat.
static ImVec4 ChainRamp(float h) {
    h = h < 0.0f ? 0.0f : (h > 1.0f ? 1.0f : h);
    const ImVec4 a(184.0f, 145.0f, 63.0f, 0.0f), b(240.0f, 213.0f, 138.0f, 0.0f),
                 c(255.0f, 248.0f, 232.0f, 0.0f);
    const ImVec4& lo = h < 0.5f ? a : b;
    const ImVec4& hi = h < 0.5f ? b : c;
    const float u = h < 0.5f ? h * 2.0f : (h - 0.5f) * 2.0f;
    return ImVec4(lo.x + (hi.x - lo.x) * u, lo.y + (hi.y - lo.y) * u, lo.z + (hi.z - lo.z) * u, 0.0f);
}
static inline ImU32 ChainCol(const ImVec4& c, float a) {
    a = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
    return IM_COL32((int)c.x, (int)c.y, (int)c.z, (int)(a * 255.0f));
}
// A soft round glow: `a_in` at r_in fading to nothing at r_out, and solid
// inside r_in when `fill`.
static void ChainGlow(ImDrawList* dl, ImVec2 c, float r_in, float r_out,
                      const ImVec4& col, float a_in, bool fill) {
    if (a_in <= 0.004f || r_out <= r_in) return;
    const int N = 40;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const ImU32 ci = ChainCol(col, a_in), co = ChainCol(col, 0.0f);
    dl->PrimReserve(N * 6 + (fill ? N * 3 : 0), N * 2 + (fill ? 1 : 0));
    const unsigned base = dl->_VtxCurrentIdx;
    for (int i = 0; i < N; ++i) {
        const float ang = (float)i * (6.2831853f / (float)N);
        const float ca = std::cos(ang), sa = std::sin(ang);
        dl->PrimWriteVtx(ImVec2(c.x + ca * r_in,  c.y + sa * r_in),  uv, ci);
        dl->PrimWriteVtx(ImVec2(c.x + ca * r_out, c.y + sa * r_out), uv, co);
    }
    if (fill) dl->PrimWriteVtx(c, uv, ci);
    for (int i = 0; i < N; ++i) {
        const unsigned j = (unsigned)((i + 1) % N);
        const unsigned i2 = base + 2u * (unsigned)i, j2 = base + 2u * j;
        dl->PrimWriteIdx((ImDrawIdx)i2); dl->PrimWriteIdx((ImDrawIdx)(i2 + 1)); dl->PrimWriteIdx((ImDrawIdx)(j2 + 1));
        dl->PrimWriteIdx((ImDrawIdx)i2); dl->PrimWriteIdx((ImDrawIdx)(j2 + 1)); dl->PrimWriteIdx((ImDrawIdx)j2);
        if (fill) {
            dl->PrimWriteIdx((ImDrawIdx)(base + 2u * N)); dl->PrimWriteIdx((ImDrawIdx)i2); dl->PrimWriteIdx((ImDrawIdx)j2);
        }
    }
}
// One seal. h = heat (0..1), a = opacity, t = clock, land = 0..1 through the
// landing shockwave (>= 1 once it has passed), num = the number's own pop
// (0 = not landed yet).
static void DrawChainSeal(ImDrawList* dl, float cx, float cy, float r, int n,
                          float h, float a, float t, float land, float num) {
    if (a <= 0.004f || r < 1.0f) return;
    const ImVec2 c(cx, cy);
    const ImVec4 rc  = ChainRamp(h);
    const ImVec4 hot_col = ChainRamp(1.0f);
    const float  hot = h * h;
    const float  pulse = 0.5f - 0.5f * std::cos(t * 2.2f);      // a slow breath, ~2.9 s
    const float  PI2 = 6.2831853f;

    // Halo: wide and breathing on the newest link, a faint warmth on the rest.
    // Warmer than the rim (a step down the ramp), so it reads as gold light
    // on the mat rather than a milky haze.
    ChainGlow(dl, c, r * 0.92f, r * (1.30f + 0.50f * hot + 0.14f * hot * pulse), ChainRamp(h * 0.55f),
              a * (0.08f + 0.30f * hot * (0.70f + 0.30f * pulse)), false);
    // Seated on the card: a soft shadow, then the disc with a little depth.
    dl->AddCircleFilled(ImVec2(cx, cy + r * 0.09f), r * 1.05f, IM_COL32(0, 0, 0, (int)(a * 120.0f)), 40);
    dl->AddCircleFilled(c, r, IM_COL32(26, 8, 12, (int)(a * 245.0f)), 48);
    ChainGlow(dl, c, r * 0.05f, r * 0.96f, ImVec4(96.0f, 30.0f, 34.0f, 0.0f), a * 0.60f, true);
    ChainGlow(dl, c, r * 0.05f, r * 0.90f, rc, a * 0.22f * hot, true);

    // Notches: one per link, the first at the top, so the count reads even
    // when the number is too small to.
    const int nn = n > 12 ? 12 : (n < 1 ? 1 : n);
    for (int i = 0; i < nn; ++i) {
        const float ang = -1.5707963f + (float)i * (PI2 / (float)nn);
        const ImVec2 d(std::cos(ang), std::sin(ang));
        const float r0 = r * 1.00f, r1 = r * (1.17f + 0.04f * h);
        dl->AddLine(ImVec2(cx + d.x * r0, cy + d.y * r0), ImVec2(cx + d.x * r1, cy + d.y * r1),
                    IM_COL32(60, 34, 14, (int)(a * 255.0f)), r * 0.13f);
        dl->AddLine(ImVec2(cx + d.x * r0, cy + d.y * r0), ImVec2(cx + d.x * (r1 - r * 0.015f), cy + d.y * (r1 - r * 0.015f)),
                    ChainCol(rc, a), r * 0.075f);
    }
    // The gilded rim: a dark bed under a ramp-coloured band, and a fine inner line.
    const float rimw = r * (0.10f + 0.05f * h);
    dl->AddCircle(c, r - rimw * 0.5f, IM_COL32(60, 34, 14, (int)(a * 255.0f)), 56, rimw + S(1.6f));
    dl->AddCircle(c, r - rimw * 0.5f, ChainCol(rc, a), 56, rimw);
    dl->AddCircle(c, r * 0.80f, ChainCol(rc, a * 0.50f), 48, (std::max)(1.0f, r * 0.025f));

    if (hot > 0.04f) {
        // The newest link turns: a ring of fine ticks wheeling slowly outside
        // the notches, and a white-hot spark running round the rim with a tail.
        const float ta = a * 0.40f * hot;
        for (int k = 0; k < 24; ++k) {
            const float ang = t * 0.35f + (float)k * (PI2 / 24.0f);
            const ImVec2 d(std::cos(ang), std::sin(ang));
            const float r0 = r * 1.27f, r1 = r * ((k % 6) == 0 ? 1.38f : 1.32f);
            dl->AddLine(ImVec2(cx + d.x * r0, cy + d.y * r0), ImVec2(cx + d.x * r1, cy + d.y * r1),
                        ChainCol(rc, ta), (std::max)(1.0f, r * 0.03f));
        }
        const float head = t * 2.4f, rr = r - rimw * 0.5f;
        for (int s = 15; s >= 0; --s) {
            const float u = 1.0f - (float)s / 16.0f;
            const float ang = head - (float)s * 0.065f;
            dl->AddCircleFilled(ImVec2(cx + std::cos(ang) * rr, cy + std::sin(ang) * rr),
                                rimw * (0.30f + 0.45f * u), ChainCol(ImVec4(255, 253, 244, 0), a * hot * u * u), 10);
        }
    }

    if (land < 1.0f) {
        // Landing: a white flash in the disc and a shock ring running out.
        const float u = land < 0.0f ? 0.0f : land, k = 1.0f - u;
        dl->AddCircle(c, r * (1.0f + 1.15f * u), ChainCol(hot_col, a * k * k * 0.95f), 56, S(1.0f) + S(2.6f) * k);
        if (u < 0.30f)
            dl->AddCircleFilled(c, r * 0.94f, ChainCol(hot_col, a * 0.60f * (1.0f - u / 0.30f)), 40);
    }

    if (num > 0.0f) {
        char ln[8]; std::snprintf(ln, sizeof(ln), "%d", n);
        ImFont* f = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
        const float fs = r * (n >= 10 ? 1.02f : 1.26f) * num;
        const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, ln);
        const ImVec2 p(cx - ts.x * 0.5f, cy - ts.y * 0.5f - fs * 0.04f);
        // A dark drop under it, a soft bloom in the ramp colour round it, and
        // the face itself paler than the rim, white on the newest link.
        dl->AddText(f, fs, ImVec2(p.x, p.y + fs * 0.06f), IM_COL32(8, 2, 4, (int)(a * 210.0f)), ln);
        const ImU32 bc = ChainCol(rc, a * (0.14f + 0.22f * hot));
        const float o = (std::max)(1.0f, fs * 0.028f);
        for (int k = 0; k < 8; ++k) {
            const float ang = (float)k * (PI2 / 8.0f);
            dl->AddText(f, fs, ImVec2(p.x + std::cos(ang) * o, p.y + std::sin(ang) * o), bc, ln);
        }
        const float wm = 0.30f + 0.45f * hot;
        const ImVec4 fc(rc.x + (255.0f - rc.x) * wm, rc.y + (252.0f - rc.y) * wm, rc.z + (244.0f - rc.z) * wm, 0.0f);
        dl->AddText(f, fs, p, ChainCol(fc, a), ln);
    }
}

// ── Chain link (the gold chain ring) ─────────────────────────────────────────
// The link marker proper: a ring of gold chain (chain_link_gold, baked from the
// chain mask by tools/art/bake_chain_link.py) around the link number.
//
// It arrives in the game's own FX language. Gold motes are drawn in onto the
// ring's line, the way an activation gathers onto a card's border
// (dfx::ChainGather, spawned where the link first shows); then the chain lands
// at once — over-scaled, a twist settling out of it — burning white-hot and
// sweeping to gold like a summon's rim, while the summon's embers and streaks
// come off it (dfx::ChainBurst). The number lands a beat after. No halos, no
// rings: the chain and the particles carry it.
// Standing, it turns slowly, each link from its own starting angle.
static const float kChainGather = 0.30f;          // motes in → the ring lands
static const float kChainLand   = 0.60f;          // the landing's spring
static const float kChainSpin   = 0.30f;          // rad/s, about 21 s a turn
// Bloom: a soft band of light along a circle, clear at both edges and at
// `a` on the line itself, so the light hugs the chain instead of being a
// blurred copy of it.
static void ChainBloomBand(ImDrawList* dl, ImVec2 c, float r_mid, float w_in, float w_out,
                           ImVec4 col, float a) {
    if (a <= 0.004f) return;
    const int N = 64;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const ImU32 cm = ChainCol(col, a), c0 = ChainCol(col, 0.0f);
    const float r0 = (std::max)(0.0f, r_mid - w_in), r2 = r_mid + w_out;
    dl->PrimReserve(N * 12, N * 3);
    const unsigned base = dl->_VtxCurrentIdx;
    for (int i = 0; i < N; ++i) {
        const float ang = (float)i * (6.2831853f / (float)N);
        const float ca = std::cos(ang), sa = std::sin(ang);
        dl->PrimWriteVtx(ImVec2(c.x + ca * r0, c.y + sa * r0), uv, c0);
        dl->PrimWriteVtx(ImVec2(c.x + ca * r_mid, c.y + sa * r_mid), uv, cm);
        dl->PrimWriteVtx(ImVec2(c.x + ca * r2, c.y + sa * r2), uv, c0);
    }
    for (int i = 0; i < N; ++i) {
        const unsigned a0 = base + 3u * (unsigned)i, b0 = base + 3u * (unsigned)((i + 1) % N);
        for (unsigned s = 0; s < 2; ++s) {
            dl->PrimWriteIdx((ImDrawIdx)(a0 + s)); dl->PrimWriteIdx((ImDrawIdx)(a0 + s + 1)); dl->PrimWriteIdx((ImDrawIdx)(b0 + s + 1));
            dl->PrimWriteIdx((ImDrawIdx)(a0 + s)); dl->PrimWriteIdx((ImDrawIdx)(b0 + s + 1)); dl->PrimWriteIdx((ImDrawIdx)(b0 + s));
        }
    }
}
static void ChainImageRot(ImDrawList* dl, ImTextureID tex, ImVec2 c, float hs, float rot, ImU32 col) {
    const float cs = std::cos(rot) * hs, sn = std::sin(rot) * hs;
    // Corners TL, TR, BR, BL of the square turned by rot.
    dl->AddImageQuad(tex,
                     ImVec2(c.x - cs + sn, c.y - sn - cs), ImVec2(c.x + cs + sn, c.y + sn - cs),
                     ImVec2(c.x + cs - sn, c.y + sn + cs), ImVec2(c.x - cs - sn, c.y - sn + cs),
                     ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), col);
}
// Returns false when the sprites are not loaded yet (the caller falls back to
// the drawn seal). in_t = seconds since the link appeared (large when it was
// adopted standing); flash = the resolve flash, 0..1.
static bool DrawChainLink(ImDrawList* dl, float cx, float cy, float r, int n, float h,
                          float a, float t, float in_t, float flash) {
    const int want = (int)(r * 2.0f + 0.5f);
    ImTextureID gold = textures::GetUIScaled("chain_link_gold", want);
    ImTextureID mask = textures::GetUIScaled("chain_link_mask", want);
    if (!gold || !mask) return false;
    if (a <= 0.004f || r < 1.0f) return true;
    if (in_t < kChainGather) return true;                     // the motes are still coming in
    const ImVec2 c(cx, cy);
    const float hot = h * h;

    // Landing: a damped spring from small — it punches out past full size
    // (~1.2x), dips back under, and settles — with a twist springing out too.
    const float lu = (in_t - kChainGather) / kChainLand;      // 0 → 1
    float scale = 1.0f, twist = 0.0f, burn = 0.0f;
    if (lu < 1.0f) {
        const float u = lu < 0.0f ? 0.0f : lu;
        const float tt = u * kChainLand;                       // seconds into the landing
        const float env = std::exp(-tt * 7.5f);
        scale = 1.0f - 0.80f * env * std::cos(tt * 16.5f);
        twist = -0.9f * env * std::cos(tt * 9.0f);
        burn = (1.0f - u) * (1.0f - u);
    }
    const float spin = t * kChainSpin + (float)n * 1.1f;
    twist += spin;
    const float hs = r * scale;
    // How white-hot the chain burns: the landing's, or the resolve flash.
    const float wh = (std::max)(burn, flash);
    // A quick fade in over the first frames of the landing.
    const float la = a * (lu < 0.06f ? (lu < 0.0f ? 0.0f : lu / 0.06f) : 1.0f);

    // No backing disc: the card art shows through the ring, and the number
    // carries its own dark outline (below) to read on any art.

    // Bloom along the chain's line, under it: lifts as the chain lands
    // white-hot, then settles to a gentle breath on the newest link and a
    // faint warmth on older ones.
    {
        const float pulse = 0.5f - 0.5f * std::cos(t * 2.2f);
        const float ba = la * (0.10f + 0.20f * hot * (0.70f + 0.30f * pulse) + 0.45f * wh);
        zonefx::Additive(dl, true);
        ChainBloomBand(dl, c, hs * 0.90f, hs * 0.22f, hs * (0.34f + 0.20f * wh),
                       ImVec4(255.0f, 196.0f, 96.0f, 0.0f), (std::min)(1.0f, ba));
        zonefx::Additive(dl, false);
    }
    // The chain. Older links are a shade darker so the newest leads.
    const float lit = 0.84f + 0.16f * h;
    ChainImageRot(dl, gold, c, hs, twist,
                  IM_COL32((int)(255 * lit), (int)(255 * lit), (int)(255 * lit), (int)(la * 255.0f)));
    // White-hot, sweeping to gold: the summon rim's colour run, laid on the chain.
    if (wh > 0.01f) {
        const float sw = 1.0f - wh;                              // 0 = white, 1 = gold
        const ImU32 bc = IM_COL32(255, (int)(255.0f - 41.0f * sw), (int)(255.0f - 135.0f * sw),
                                  (int)(la * (std::min)(1.0f, wh * 1.15f) * 255.0f));
        zonefx::Additive(dl, true);
        ChainImageRot(dl, mask, c, hs, twist, bc);
        zonefx::Additive(dl, false);
    }

    // The number: lands a beat after the ring, pops once. Drawn from
    // chain_numerals (tools/art/bake_chain_numerals.py): finished gold
    // numerals with their stroke and shadow baked in, so each is one clean
    // sprite. Older links' numbers are a shade darker, like their chain.
    const float nu = (in_t - kChainGather - 0.14f) / 0.30f;
    if (nu > 0.0f && n >= 1) {
        const float num = nu < 1.0f ? 1.0f + 0.40f * std::sin(nu * 3.14159265f) * (1.0f - nu * 0.5f) : 1.0f;
        const float na = a * (nu < 0.25f ? nu / 0.25f : 1.0f);
        const float D = r * 1.40f * num;                        // one cell, drawn
        ImTextureID nums = textures::GetUIScaled("chain_numerals", (int)(D * 4.0f + 0.5f));
        if (nums && n <= 16) {
            const int ci = (n - 1) % 4, ri = (n - 1) / 4;
            const float nl2 = 0.86f + 0.14f * h;
            dl->AddImage(nums, ImVec2(cx - D * 0.5f, cy - D * 0.5f), ImVec2(cx + D * 0.5f, cy + D * 0.5f),
                         ImVec2(ci * 0.25f, ri * 0.25f), ImVec2((ci + 1) * 0.25f, (ri + 1) * 0.25f),
                         IM_COL32((int)(255 * nl2), (int)(255 * nl2), (int)(255 * nl2), (int)(na * 255.0f)));
        } else {
            // Past 16 (or the sheet still loading): plain text, once, no stacking.
            char ln[8]; std::snprintf(ln, sizeof(ln), "%d", n);
            ImFont* f = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
            const float fs = r * 0.78f * num;
            const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, ln);
            dl->AddText(f, fs, ImVec2(cx - ts.x * 0.5f, cy - ts.y * 0.5f), IM_COL32(250, 228, 170, (int)(na * 255.0f)), ln);
        }
    }
    return true;
}
static inline uint32_t ZoneKey(uint8_t con, uint32_t loc, uint32_t seq) {
    return ((uint32_t)(con & 1) << 24) | ((loc & 0xFFu) << 16) | (seq & 0xFFFFu);
}

// The impact flare that marks damage: the hit_splat sheet plus a few thrown
// sparks. `size` is the burst's HALF-extent, so it covers a 2*size box centred on
// (cx,cy) — the sheet's burst is centred in its own cell. `t` is seconds since
// the hit; callers cull at kHitSplatDur.
//
// The sparks are the surviving piece of the procedural ring-and-spokes flare this
// replaced. On its own the sheet reads as a decal stamped flat on the screen; the
// sparks fly OUT past its edge and die at staggered times, which puts motion back
// around it. They're derived from `seed` and the frame's own clock, so they cost
// no state, and two hits landing at once don't fire the same pattern.
static void DrawHitSplat(ImDrawList* dl, float cx, float cy, float size,
                         float t, uint32_t seed) {
    if (t < 0.0f || t >= kHitSplatDur) return;
    float u = t / kHitSplatDur;                       // 0 → 1 across the burst

    int shw = 0, shh = 0;
    ImTextureID sheet = textures::GetUI("fx/hit_splat_spritesheet", &shw, &shh);
    if (sheet) {
        const int kCols = 6, kRows = 4, kFirst = 1, kCount = 15;
        int fi = kFirst + (int)(u * (float)kCount);
        if (fi > kFirst + kCount - 1) fi = kFirst + kCount - 1;
        int cc = fi % kCols, cr = fi / kCols;
        ImVec2 uv0((float)cc / kCols,       (float)cr / kRows);
        ImVec2 uv1((float)(cc + 1) / kCols, (float)(cr + 1) / kRows);
        // A short grow-in so the burst arrives with force instead of appearing at
        // full size, and a short tail fade so the last cell dissolves rather than
        // being cut off mid-wisp.
        float grow = (u < 0.22f) ? (0.84f + 0.16f * (u / 0.22f)) : 1.0f;
        float fade = (u > 0.80f) ? (1.0f - (u - 0.80f) / 0.20f) : 1.0f;
        float hx = size * grow;
        dl->AddImage(sheet, ImVec2(cx - hx, cy - hx), ImVec2(cx + hx, cy + hx),
                     uv0, uv1, IM_COL32(255, 255, 255, (int)(fade * 255.0f)));
    }

    // Garnish sparks. Fixed count, fixed rays, each with its own launch lag and
    // reach hashed off `seed`; a spark is a short crimson streak with a white
    // head, shrinking and fading as it flies.
    for (int i = 0; i < 7; ++i) {
        uint32_t h = seed * 2654435761u + (uint32_t)i * 2246822519u;
        h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
        float ang = ((float)(h & 0xFFFFu) / 65535.0f) * 6.2831853f;
        float rch = 0.75f + ((float)((h >> 16) & 0xFFu) / 255.0f) * 0.75f;
        float lag = ((float)((h >> 24) & 0x3Fu) / 63.0f) * 0.16f;   // ≤ 0.16s
        float st  = t - lag;
        if (st <= 0.0f) continue;
        float su = st / (kHitSplatDur - lag);        // lag < dur, so never /0
        if (su >= 1.0f) continue;
        float e   = 1.0f - (1.0f - su) * (1.0f - su);          // ease-out quad
        float d   = size * (0.30f + (0.75f + 0.55f * rch) * e);
        float ca  = std::cos(ang), sa = std::sin(ang);
        float len = size * 0.22f * (1.0f - su);
        float av  = (1.0f - su) * (1.0f - su);
        ImVec2 tip(cx + ca * d, cy + sa * d);
        dl->AddLine(ImVec2(tip.x - ca * len, tip.y - sa * len), tip,
                    theme::U32(theme::HEX_CRIMSON_GLOW, 0.85f * av),
                    S(2.0f) * (0.40f + 0.60f * av));
        dl->AddCircleFilled(tip, S(1.7f) * (0.35f + 0.90f * av),
                            theme::U32(theme::HEX_WHITE, 0.80f * av), 8);
    }
}

// Corner order (TL, TR, BR, BL) of the space a CARD actually occupies inside the
// box `mn..mx`, so an overlay can be laid over the card rather than over the zone.
// An upright card fills the box, but a DEFENSE monster is that same rectangle
// turned a quarter turn (see DrawCardFitRotated) — wider than the box and shorter
// — and laying a card-shaped overlay on the box instead would leave its ends
// bare. In 3D Perspective the corners go through PvMap, so the overlay picks up
// the zone's tilt exactly the way the card under it does.
static void CardOverlayQuad(ImVec2 mn, ImVec2 mx, int tw, int th, bool sideways,
                            ImVec2 out[4]) {
    float bw = mx.x - mn.x, bh = mx.y - mn.y;
    float cx = mn.x + bw * 0.5f, cy = mn.y + bh * 0.5f;
    if (g_pv_on) {
        // Mirror DrawCardFitRotated's 3D geometry exactly, in the quad's own (u,v).
        // Both cases are quad-relative: an upright card fills the quad (DrawCardFit's
        // 3D path maps the whole rect onto it — the printed slot is already
        // card-shaped, so it doesn't aspect-fit first), and a sideways card is that
        // same quad-sized rectangle turned a quarter turn. Going through the bounding
        // box instead would re-introduce PvMap's horizontal squeeze on the sideways
        // case and slide the overlay off the card it belongs to.
        float qw = 0.0f, qh = 0.0f;
        PvQuadSize(qw, qh);
        float aw = g_pv_max.x - g_pv_min.x, ah = g_pv_max.y - g_pv_min.y;
        if (qw > 0.0f && qh > 0.0f && aw > 0.0f && ah > 0.0f) {
            float cu = (cx - g_pv_min.x) / aw, cv = (cy - g_pv_min.y) / ah;
            float ru = bw / aw, rv = bh / ah;
            float hu = sideways ? (qh * rv) * 0.5f / qw : ru * 0.5f;
            float hv = sideways ? PvSideShort(qh, tw, th) * ru * 0.5f / qh : rv * 0.5f;
            if (sideways) {
                // Quarter turn: the card's own top edge now runs down the left side.
                out[0] = PvMapUV(cu - hu, cv + hv);
                out[1] = PvMapUV(cu - hu, cv - hv);
                out[2] = PvMapUV(cu + hu, cv - hv);
                out[3] = PvMapUV(cu + hu, cv + hv);
            } else {
                out[0] = PvMapUV(cu - hu, cv - hv);
                out[1] = PvMapUV(cu + hu, cv - hv);
                out[2] = PvMapUV(cu + hu, cv + hv);
                out[3] = PvMapUV(cu - hu, cv + hv);
            }
            return;
        }
    }
    float w = bw, h = bh;
    if (tw > 0 && th > 0) {
        float sc = (bw / tw < bh / th) ? bw / tw : bh / th;
        w = tw * sc; h = th * sc;
    }
    float hw = w * 0.5f, hh = h * 0.5f;
    if (sideways) {
        // Quarter turn: the card's own top edge now runs down the left side.
        out[0] = ImVec2(cx - hh, cy + hw);
        out[1] = ImVec2(cx - hh, cy - hw);
        out[2] = ImVec2(cx + hh, cy - hw);
        out[3] = ImVec2(cx + hh, cy + hw);
    } else {
        out[0] = ImVec2(cx - hw, cy - hh);
        out[1] = ImVec2(cx + hw, cy - hh);
        out[2] = ImVec2(cx + hw, cy + hh);
        out[3] = ImVec2(cx - hw, cy + hh);
    }
    if (g_pv_on) for (int i = 0; i < 4; ++i) out[i] = PvMap(out[i]);
}

// Is `p` inside the convex quad `q`? Corner order and winding are both free — only
// convexity is assumed, which every quad here has (a zone quad is a projected
// rectangle; a card quad is a rectangle turned a quarter turn inside one).
//
// This exists because a DEFENSE monster is not its zone. DrawCardFitRotated lays it
// on its side, so it pokes out past the zone's left and right edges and leaves bare
// strips above and below — a rect test on the zone therefore misses the card's ends
// and claims mat that has no card on it. Hover, attack, effect targeting and
// selection all hang off that test, so getting it wrong is not just cosmetic: it
// hands clicks to a monster you are not pointing at.
//
// The test itself: walk the four edges and cross each against (p - corner). An
// interior point sits on the same side of all four, so it produces one sign; a point
// outside produces both. Both signs are accepted as "inside" rather than one fixed
// winding, because in 3D Perspective a far-side quad can come back wound the other
// way and a signed test would then report every point outside.
// A saved copy of the zone projection (g_pv_q / g_pv_min / g_pv_max), so a caller can
// point that projection at something OTHER than the current zone for the length of one
// call and then put it back. See the cell lambda's pvAimCard: the activation glow and
// the summon bloom take a RECT and run it through PvRect themselves, so the only way
// to make them hug a sideways card instead of its zone is to hand PvRect the card's
// quad for the duration. `on` records whether anything was actually overridden — in
// Top Down there is no projection to aim, so nothing is saved and nothing is restored.
struct PvAimSave { bool on; ImVec2 q[4], mn, mx; };

// Banner text colour. The palette's HEX_WHITE is 0xF2F2FA — a deliberately
// softened off-white that sits well in panels and menus but goes muddy on the
// two banners that float over the duel mat, where the background is lit card
// art rather than a flat dark surface. These two get true 255/255/255 so they
// stay legible no matter what is underneath them.
static const ImU32 kBannerTextBright = IM_COL32(255, 255, 255, 255);

static bool PointInQuad(ImVec2 p, const ImVec2 q[4]) {
    bool neg = false, pos = false;
    for (int i = 0; i < 4; ++i) {
        const ImVec2& a = q[i];
        const ImVec2& b = q[(i + 1) & 3];
        float cr = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
        if      (cr < 0.0f) neg = true;
        else if (cr > 0.0f) pos = true;
        if (neg && pos) return false;    // straddles an edge → outside
    }
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Gilded-UI toolkit — the palette + recipes from UI_Engine_Spec.txt, drawn
//  procedurally so they scale to any size (no stretched frame images).
// ─────────────────────────────────────────────────────────────────────────────
// The duelui gilded-UI toolkit moved to screen_duel_internal.hpp — the board,
// the HUD panels and the overlays must all wear the same chrome.

// HueShiftingGreen moved to screen_duel_internal.hpp (shared with the browsers).

// Per-summon-type bloom palette, keyed to each monster template's colour. glow
// (gr,gg,gb) = the border bloom tint; (pr,pg,pb) = the ember tint; dark = Xyz (a
// dark aura with white sparks instead of a bright bloom); warm = the default gold
// bloom (uses SummonFlashColor for an exact match with the effect-activation pop-
// up). Kinds come from engine::SummonFlashType(): 1 fusion, 2 synchro, 3 xyz,
// 4 ritual, 5 link, 0 everything else.
// SummonStyle / StyleForKind moved to screen_duel_internal.hpp — the field pass
// and the FX pass must pick the same palette.

// ─────────────────────────────────────────────────────────────────────────────
// Background (video or image) — the layer behind the (transparent) v3 mat.
// Mode-switched by Settings -> Background.
//
// Video: re-opens the clip only when the Settings choice actually changes, so
// switching backgrounds is instant but a steady choice costs one Update() per
// frame. The path is compared as a string because settings resolve it from a
// file scan.
// Image: textures::GetExternal() already caches by path, so nothing to track —
// just look it up and draw it (or nothing, for the built-in "Black", which
// leaves the transparent mat showing whatever the window itself renders behind
// it — effectively black).
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderBackground(ImDrawList* dl, float sw, float sh, float dt) {
    if (settings::GetBackgroundMode() == settings::BackgroundMode::Image) {
        // Not currently showing video — release it so it stops decoding.
        if (bg_video_.IsOpen()) { bg_video_.Close(); bg_video_path_.clear(); }

        const char* img_path = settings::BackgroundImagePath();
        if (img_path && img_path[0]) {
            if (ImTextureID tex = textures::GetExternal(img_path))
                dl->AddImage(tex, ImVec2(0, 0), ImVec2(sw, sh));
        }
        return;                                        // Black / missing → nothing to draw
    }

    const char* want = settings::BackgroundPath();     // "" when None
    std::string_view want_s = want ? want : "";

    // The built-in "main_menu" piece is drawn live (ui/menu_bg), as on the
    // menu. It has no video file behind it to fall back to.
    if (menu_bg::IsLive(want_s)) {
        if (bg_video_.IsOpen()) bg_video_.Close();
        if (bg_video_path_ != want_s) bg_video_path_ = want_s;
        if (menu_bg::Available()) menu_bg::Draw(dl, ImVec2(0, 0), ImVec2(sw, sh));
        return;
    }

    if (want_s != bg_video_path_) {                    // choice changed (or first use)
        bg_video_path_ = want_s;
        bg_video_.Close();
        if (!want_s.empty() && video::VideoPlayer::Supported()) {
            if (!bg_video_.Open(bg_video_path_))
                engine::DebugLog("[video] duel background failed to open: %s\n",
                                 bg_video_path_.c_str());
        }
    }
    if (!bg_video_.IsOpen()) return;                   // None / unsupported / failed

    bg_video_.Update(dt);
    if (ImTextureID vtex = bg_video_.Texture())
        dl->AddImage(vtex, ImVec2(0, 0), ImVec2(sw, sh));
}

void ScreenDuel::OnEnter() {
    // Start every duel with the momentary chain-off clear, whatever the mouse was
    // doing on the way in. Render() re-asserts it from the live button state on
    // the first frame anyway, so this is belt-and-braces rather than load-bearing
    // — but it means the flag is never observably true before a duel is running.
    engine::SetChainHold(false);
    engine::SetChainStopHold(false);
    // Last duel's result, and the latch that showed it. StartDuel/StartGuestDuel
    // clear the engine side too, but a Test Duel does not go through either of
    // them — and a stale "you lose the duel" on the opening frame of the next
    // board is the worst possible way to find that out.
    //
    // This is the ONLY caller. A duel is the only scope in which either half
    // means anything, so a duel beginning is the only moment it is safe to drop
    // them; every exit deliberately leaves both standing.
    // The engine's result and our latch for it, together — see ForgetDuelResult.
    ForgetDuelResult();
    // The whole verdict group, and the inbox with it — the same teardown the two
    // exits run, from the same list.
    //
    // ON ENTRY as well as on the way out, and both are wanted. The exits stop a
    // message still in flight from following the player; entry is the backstop
    // that makes a duel physically unable to open wearing the last one's prompt,
    // whatever left it standing. "The setter always clears up" is an invariant
    // that holds until it doesn't, and it has now failed three times.
    EndOfDuelTeardown();
    chm_send_ = 0.0f; chm_last_ = -1;   // re-announce our chain mode to this host
    chm_relay_latch_ = false;
    hover_card_ = 0; next_hover_ = 0; preview_lock_until_ = -1.0;
    hover_loc_ = next_hover_loc_ = kHoverLocUnknown;
    effect_spotlights_.clear();
    forced_order_.clear();
    forced_queue_.clear();
    forced_dispatch_active_ = false;
    // Reset draw-animation tracking so the opening hand deals in fresh each time.
    seen_hand_[0] = seen_hand_[1] = 0;
    draw_anims_.clear();
    move_anims_.clear();
    // Shuffle animations: cancel anything running, and ADOPT the engine's current
    // counters rather than zeroing our own. Starting a duel runs a deck shuffle
    // and a deal inside StartDuel, before this screen has drawn a frame — zeroing
    // would leave us one behind and open the duel mid-riffle. Adopting means the
    // first shuffle we animate is the first one that happens while we are looking.
    for (int p = 0; p < 2; ++p) {
        hand_shuf_t_[p]   = -1.0f;
        deck_shuf_t_[p]   = -1.0f;
        hand_shuf_gen_[p] = engine::HandShuffleGen(p);
        deck_shuf_gen_[p] = engine::DeckShuffleGen(p);
    }
    // Whose side the mat glow is lit on. Reset with the rest of the per-duel
    // trackers rather than tested against duel::Current().active_test every
    // frame — that flag is is_test, so it is FALSE in a real LAN duel, and
    // gating on it would have meant no glow at all in exactly the mode where
    // knowing whose response window is open matters most.
    g_mat_glow_seat = -1;
    // Combat FX from the previous duel: a crack ghost or a splat left standing
    // would be drawn over the new board at a zone that no longer means anything.
    card_cracks_.clear();
    hit_splats_.clear();
    seen_grave_[0] = seen_grave_[1] = 0;
    seen_banish_[0] = seen_banish_[1] = 0;
    seen_deck_[0] = seen_deck_[1] = 0;
    seen_extra_[0] = seen_extra_[1] = 0;
    for (int p = 0; p < 2; ++p)
        for (int k = 0; k < 4; ++k) pile_prev_ids_[p][k].clear();
    overlay_prev_.clear();   // forget Xyz-material snapshots from any prior duel
    astralay_prev_.clear();
    // (The battle log was cleared with the rest of the teardown at the top.)
    // Re-snap the life bars to the real starting totals next frame.
    lp_init_ = false;
    // Reset the phase-display latch.
    phase_queue_.clear();
    shown_phase_ = 0;
    last_eng_phase_ = -1;
    phase_timer_ = 0.0f;
    phase_slide_shown_ = 0; phase_slide_code_ = 0; phase_slide_t_ = -1.0f;
    // Close any pile-browser overlay.
    browse_active_ = false;
    browse_select_ = false;
    browse_explicit_.clear();
    browse_extra_summon_ = false;
    browse_activate_ = false;
    browse_chain_ = false;
    browse_activate_sel_ = -1;
    browse_had_rows_ = false;
    cardsel_serial_seen_ = -1;   // force the next card-select prompt to re-sync
    select_grouped_ = false;
    neg_prev_.clear();           // forget per-zone negation/shake from any prior duel
    neg_shake_.clear();
    neg_pulse_.clear();
    for (int p = 0; p < 2; ++p) {
        g_deck_bump[p] = -1.0f;
        g_field_up[p] = 0; g_field_order[p] = 0;
        for (int k = 0; k < 4; ++k) g_pile_n[p][k] = -1.0f;
        g_chain_heard = g_chain_due = 0;
    }
    g_field_layers.clear();
    g_field_count = 0;
    dfx::ClearAll();             // a Pendulum beam still lit at the last duel's end
    // Reset field-arrival animation tracking.
    zones_primed_ = false;
    for (int p=0;p<2;++p){ prev_field_[p]=0; for(int i=0;i<5;++i){ prev_mon_[p][i]=0; prev_spell_[p][i]=0; } }
    for (int p=0;p<2;++p){ for(int i=0;i<2;++i){ prev_pzone_[p][i]=0; prev_emz_[p][i]=0; } }
    for (int p=0;p<2;++p) for(int i=0;i<kMaxHandSlots;++i){ hand_slot_x_[p][i]=0.0f; hand_slot_y_[p][i]=0.0f; }
    // Drop the hand-hover latch too. Entering a duel with a stale index would
    // give one card an oversized hitbox for a single frame before the first
    // draw_hand pass corrects it — invisible, but the screen is reused across
    // duels and "starts clean" is cheaper to guarantee than to reason about.
    hand_hover_slot_[0] = hand_hover_slot_[1] = -1;
    hand_hover_slot_new_[0] = hand_hover_slot_new_[1] = -1;
    // Reset effect/chain prompt.
    effect_prompt_ = false;
    effect_prompt_chain_ = false;
    effect_choosing_ = false;
    lmb_hold_ = 0.0f;
    lmb_release_required_ = false;
    effchoice_open_ = false;
    effchoice_x0_ = effchoice_y0_ = effchoice_x1_ = effchoice_y1_ = 0.0f;
    menu_open_ = false;
    menu_items_.clear();

    PreloadDuelAssets();
}

// ─────────────────────────────────────────────────────────────────────────────
// Warm the duel's art before the first frame of it is drawn.
//
// This is called from OnEnter, which — now that duel entry runs behind
// App::RequestTransition's curtain — happens on a frame the player is looking at
// a black screen, with ~1.2 s of covered time still to come. That window is the
// whole point: textures::PreloadCardAsync/PreloadUIAsync hand the decode to a
// worker thread and stream the result to the GPU a few MB per frame, so the work
// needs frames to land in. Before the curtain existed there were none to give it
// — the duel's first frame WAS the first frame — which is exactly why the board
// used to fade its art in over the first second of play.
//
// It is not a "load everything" pass, deliberately. Card textures are ~1 MB of
// VRAM each and both players' decks together run to 150 cards; requesting all of
// them would trade a one-second hitch for 150 MB of permanently resident art,
// most of it for cards that will never be drawn this duel. What gets warmed here
// is what is on screen at t=0 and what stays on screen forever after:
//
//   · the chrome — mat, zones, phase buttons, log and status icons, LP bars.
//     Perhaps 60 small sprites, all of them permanent for the duel's lifetime,
//     and every one of them a candidate to pop in mid-play otherwise, because
//     lazy loading only creates eight new textures per frame.
//   · the opening hands. Nothing else is face-up on turn one.
//
// Everything past that stays lazy, which is correct: eight uploads a frame is
// plenty to keep up with cards arriving one at a time during play, and the
// summon cut-in and combat FX sheets have their own targeted preloads in
// Render() that also now run covered.
void ScreenDuel::PreloadDuelAssets() {
    // ── Static chrome ────────────────────────────────────────────────────────
    // Both mats are requested rather than just the one the current perspective
    // setting wants, because the 2D/3D toggle is live in the settings overlay
    // mid-duel and flipping it would otherwise stall on a cold sheet.
    static const char* const kDuelUI[] = {
        "field/duel_field_blank",
        "field/3D_duel_field_blank",
        "field/pendulum_zone_blue",
        "field/pendulum_zone_red",
        "cards/unknown",
        "buttons/phase_draw_normal",    "buttons/phase_draw_pressed",
        "buttons/phase_standby_normal", "buttons/phase_standby_pressed",
        "buttons/phase_main1_normal",   "buttons/phase_main1_pressed",
        "buttons/phase_bp_normal",      "buttons/phase_bp_pressed",
        "buttons/phase_main2_normal",   "buttons/phase_main2_pressed",
        "buttons/phase_end_normal",     "buttons/phase_end_pressed",
        "icons/attack_sword",
        "icons/log_atlas",
        "icons/level_star", "icons/rank_star",
        "icons/attr_earth", "icons/attr_water", "icons/attr_fire",
        "icons/attr_wind",  "icons/attr_light", "icons/attr_dark",
        "icons/attr_divine",
        "status_negated", "act", "target", "equip",
        "chain_link_gold", "chain_link_mask", "chain_numerals",
        "number_sheet", "turn_crest",
        "lp_bar_frame", "lp_bar_you", "lp_bar_opponent",
        "effects/spiral_ring_gold",
    };
    for (const char* n : kDuelUI) textures::PreloadUIAsync(n);

    // The player's chosen card back is whatever settings says it is right now,
    // so it can't go in the static list above. It is the single most-drawn
    // sprite in the game — every face-down card, both decks, both hands from the
    // opponent's side — so it is the one that must not be missing.
    if (const char* back = settings::CardBackTexture())
        if (back[0]) textures::PreloadUIAsync(back);

    // ── The opening hands ────────────────────────────────────────────────────
    // OnEnter runs AFTER engine::StartDuel (the GoTo that brings us here is the
    // last thing the start path does), so the state is already dealt and these
    // piles are populated. Both seats are warmed: the opponent's hand is face
    // down, but any effect that reveals it — or a tag partner's hand, which is
    // face up to you — needs the art the instant it is asked for.
    const duel::State& cs = duel::Current();
    for (int p = 0; p < 2; ++p)
        for (const auto& ci : cs.players[p].hand)
            if (ci.id) textures::PreloadCardAsync(ci.id);
}

// ─────────────────────────────────────────────────────────────────────────────
// Leaving the duel: give the big sprite sheets back.
//
// The two combat FX sheets and the live cut-ins' offscreen target are only ever
// drawn by this screen, so once the duel is over they are pure resident cost:
// the deck editor and the menu would otherwise sit on memory that nothing in
// either screen could ever reference.
//
// Releasing here is safe and cheap to undo. Render() re-queues whatever the next
// duel needs through PreloadUIAsync, which decodes off-thread and streams to the
// GPU a few megabytes per frame, so a second duel warms them again with no hitch
// exactly as the first one did. A sheet still mid-preload is skipped by
// ReleaseUI rather than torn out from under the worker.
//
// Note this runs on EVERY exit from the duel screen, including going back to the
// deck editor between test hands — which is precisely the case that used to keep
// the memory pinned for the rest of the session.
void ScreenDuel::OnExit() {
    sfx::StopLoop(sfx::Id::SelectShineLoop);   // a material pick left mid-way
    cutin_fx::Idle(true);          // the live cut-ins' offscreen target
    textures::ReleaseUI("fx/hit_splat_spritesheet");
    // And the background video, for the same reason and with the same caveat as
    // the menu's: this screen object outlives the duel, so an unclosed decoder
    // keeps its threads and reference frames resident for the rest of the
    // session. Clearing the path is what allows RenderBackground to re-open it
    // on the next duel — it only acts when the wanted path differs from this.
    bg_video_.Close();
    bg_video_path_.clear();
    // The field mats: 16.3MB and 12.4MB, and BOTH are resident because the skin
    // setting chooses one at draw time while the other was loaded once and never
    // given back. Nothing outside a duel draws either. Released by family rather
    // than by name so a new mat dropped into assets/ui/field/ is covered without
    // anyone remembering to add it here; OnEnter's kDuelUI list re-queues them.
    textures::ReleaseUIPrefix("field/");
    // Re-arm both preload gates so the next duel queues whatever it needs again.
    cutin_preloaded_    = false;
    fx_sheets_preloaded_ = false;
    cutin_hold_t_        = 0.0f;   // next duel holds them off its entry too
    // Nothing may still be pointing at a sheet that no longer exists: stop any
    // cut-in or combat FX that happens to be mid-animation at the moment of exit.
    ritual_cutin_t_ = fusion_cutin_t_ = synchro_cutin_t_ = link_cutin_t_ = -1.0f;
    xyz_cutin_t_ = -1.0f;
    card_cracks_.clear();
    hit_splats_.clear();
    // (The background video player IS closed now — see bg_video_.Close() above.
    // The old note here argued that an idle decoder costs nothing because it only
    // decodes from inside Render(), which is true of CPU and wrong about memory:
    // a held-open VP9 context keeps its thread pool and reference frames resident,
    // and with the menu doing the same thing two full decoders were live at all
    // times. Re-opening costs a decoder init and a seek at duel entry, which is
    // measurable in milliseconds and invisible behind the transition curtain.)
}

// Snap every fly-in / animation tracker to the CURRENT board so a restart resets
// instantly — no cards animating from the previous duel. Unlike OnEnter (which
// zeroes the "seen" counts so the opening hand deals in), this syncs the counts to
// the live state, so the very next frame detects no change and spawns nothing.
void ScreenDuel::SnapToCurrentDuel() {
    duel::State& st = duel::Current();
    // Drop anything currently in flight.
    move_anims_.clear();
    draw_anims_.clear();
    card_cracks_.clear();
    hit_splats_.clear();
    // Close any open pile viewer: it points at the OLD duel's board vectors, so
    // after a reset it would linger showing the new (empty) location as "location
    // empty" until manually dismissed. A fresh duel starts with no viewer open.
    browse_active_ = false;
    browse_explicit_.clear();
    // Same for the test-duel "Summon to Field" browser — a stale one would point
    // at the previous duel's cards.
    sys_summon_browse_  = false;
    reveal_t_ = -1.0f; reveal_codes_.clear(); reveal_seen_id_ = engine::RevealSerial();
    confirm_flips_.clear(); confirm_seen_id_ = engine::ConfirmRevealSerial();
    ritual_cutin_t_ = -1.0f; ritual_seen_id_ = engine::RitualCutinId();
    fusion_cutin_t_ = -1.0f; fusion_seen_id_ = engine::FusionCutinId();
    synchro_cutin_t_ = -1.0f; synchro_seen_id_ = engine::SynchroCutinId();
    link_cutin_t_ = -1.0f; link_seen_id_ = engine::LinkCutinId();
    xyz_cutin_t_ = -1.0f; xyz_seen_id_ = engine::XyzCutinId();
    cutin_preloaded_ = false;   // warm the live cut-ins again for this duel
    cutin_hold_t_    = 0.0f;    // ...but not on the entry frames — see the gate
    phase_slide_t_  = -1.0f;
    neg_prev_.clear(); neg_shake_.clear(); neg_pulse_.clear();
    // Card-swing attack animation: fully idle, and the remembered attack id goes
    // back to the sentinel. A restart also resets the engine's attack counter, so a
    // retained id from the previous duel would collide with the new duel's first
    // attack and suppress its swing entirely (see atk_swing_done_).
    atk_swing_id_   = 0xFFFFFFFFu;
    atk_swing_done_ = true;
    atk_swing_on_   = false;
    atk_swing_cx_   = -1.0f;
    atk_swing_t1_   = -1.0f;
    atk_swing_con_  = 0xFF;
    atk_lift_con_   = 0xFF;
    // Sync pile / hand "seen" counts and the field snapshot to the live board so
    // the spawn pass this frame sees no new cards anywhere.
    for (int p = 0; p < 2; ++p) {
        const Board& b = st.players[p];
        // Let the opening hand DEAL IN from the deck (both players) — start its "seen"
        // count at 0 so the spawn pass this frame flies each card in. The field/piles
        // are still synced below, so only the hand animates; the board stays instant.
        seen_hand_[p]   = 0;
        seen_deck_[p]   = (int)b.deck.size();
        seen_grave_[p]  = (int)b.grave.size();
        seen_banish_[p] = (int)b.banish.size();
        seen_extra_[p]  = (int)b.extra.size();
        // Prime the content snapshots the same way, so the multiset diff sees no
        // newcomers on the first frame after a restart.
        auto prime = [](std::vector<uint32_t>& dst, const std::vector<CardInst>& src){
            dst.resize(src.size());
            for (size_t i = 0; i < src.size(); ++i) dst[i] = src[i].id;
        };
        prime(pile_prev_ids_[p][0], b.grave);
        prime(pile_prev_ids_[p][1], b.banish);
        prime(pile_prev_ids_[p][2], b.deck);
        prime(pile_prev_ids_[p][3], b.extra);
        prev_field_[p]  = b.field.id;
        for (int i = 0; i < 5; ++i) { prev_mon_[p][i] = b.monster[i].id;
                                      prev_spell_[p][i] = b.spell[i].id; }
        for (int i = 0; i < 2; ++i) { prev_pzone_[p][i] = b.pzone[i].id;
                                      prev_emz_[p][i]   = b.extra_mon[i].id; }
    }
    // Prime the Xyz-material snapshots from the live board too, so materials
    // already attached don't fly in after a restart. (Zone key scheme matches the
    // cell render: controller<<16 | loc<<8 | seq; monsters loc 0x04, EMZ seq 5+s.)
    overlay_prev_.clear();
    for (int p = 0; p < 2; ++p) {
        const Board& b = st.players[p];
        auto keep = [&](uint8_t loc, uint32_t seq, const std::vector<uint32_t>& ov){
            if (ov.empty()) return;
            uint32_t key = ((uint32_t)p << 16) | (((uint32_t)loc & 0xFF) << 8) | (seq & 0xFFu);
            overlay_prev_[key] = ov;
        };
        for (int i = 0; i < 5; ++i) keep(0x04, (uint32_t)i, b.monster[i].overlays);
        for (int s = 0; s < 2; ++s) keep(0x04, (uint32_t)(5 + s), b.extra_mon[s].overlays);
    }
    astralay_prev_.clear();
    for (int p = 0; p < 2; ++p) {
        const Board& b = st.players[p];
        auto keepa = [&](uint8_t loc, uint32_t seq, const std::vector<uint32_t>& ov){
            if (ov.empty()) return;
            uint32_t key = ((uint32_t)p << 16) | (((uint32_t)loc & 0xFF) << 8) | (seq & 0xFFu);
            astralay_prev_[key] = ov;
        };
        for (int i = 0; i < 5; ++i) keepa(0x04, (uint32_t)i, b.monster[i].astralay);
        for (int s = 0; s < 2; ++s) keepa(0x04, (uint32_t)(5 + s), b.extra_mon[s].astralay);
    }
    // Shuffle trackers, adopted rather than zeroed for the same reason OnEnter
    // adopts them: a Restart runs a deck shuffle and a deal inside the engine
    // before this resync, and zeroing would leave us one behind and open the
    // fresh duel mid-riffle. This function's contract is "resync every animation
    // tracker, animate nothing", and these two are trackers.
    for (int p = 0; p < 2; ++p) {
        hand_shuf_t_[p]   = -1.0f;
        deck_shuf_t_[p]   = -1.0f;
        hand_shuf_gen_[p] = engine::HandShuffleGen(p);
        deck_shuf_gen_[p] = engine::DeckShuffleGen(p);
    }
    zones_primed_ = true;                 // already in sync — don't re-prime/animate
    // Phase: adopt the fresh duel's phase silently (no slide banner on the reset).
    phase_queue_.clear();
    shown_phase_       = st.phase;
    last_eng_phase_    = st.phase;
    phase_slide_shown_ = st.phase;
    phase_timer_       = 0.0f;
    lp_init_ = false;                     // re-snap the life bars to the new totals
}

// Whether the LOCAL player (seat 0) is allowed to see this card's identity, i.e.
// whether it's public knowledge to us. Face-up cards are public to everyone; our
// own cards we always know — except the Deck, whose order is hidden even from its
// owner. A face-down card we don't own (or any face-down deck card) stays hidden,
// so the preview never leaks the opponent's set cards or anyone's deck order.
// Sentinel hover id: "something is there, but you're not allowed to know what."
// Hovering an opponent's Set card or a deck card used to set NO hover at all, so
// kHoverCardBack moved to screen_duel_internal.hpp.

// LocalCanSee moved to screen_duel_internal.hpp (shared with the browsers).
//
// It had to move for round 251. While it was file-static here, the selection
// browser in screen_duel_browsers.cpp had no way to ask the question, so it drew
// the FRONT of every candidate the core offered — including an opponent's Set
// card, whose identity this file was three inches away correctly hiding. A rule
// about who may see what is worth exactly nothing if only one of the two places
// that draw cards can reach it.

// ── Face-Down Shown: the peek ────────────────────────────────────────────────
// Should this face-down card draw its front underneath its back?
//
// The gate is LocalCanSee — the SAME predicate the hover preview uses — and that
// is the whole security argument. This feature adds no new judgement about what a
// seat may look at; it re-renders what the previewer would already show if the
// player hovered the card. If LocalCanSee is ever wrong, the preview leaks first
// and this leaks identically, so there is exactly one place to fix. Deliberately
// NOT written as "controller == me || c.known": that would be a second, drifting
// copy of the rule that silently misses the Deck exclusion.
static inline bool FaceDownPeek(const CardInst& c, int controller, uint8_t location) {
    return settings::FaceDownShown() && !c.face_up && c.id != 0 &&
           LocalCanSee(c, controller, location);
}

// How opaque the card BACK is drawn over a revealed front.
//
// Never reaches 1.0 and never reaches 0: at the top of the breath the art is a
// ghost under the back, at the bottom the back is still plainly there. A card
// that went fully transparent would just be a face-up card that flickers, and
// would lose the one thing the back is carrying — that this card is SET, which
// is a rules fact the player still has to read off the board.
//
// Its own slow clock rather than QuickPulse's 6/s. Every pulsing rim in the game
// means "act on this now"; a study aid that breathed at the same rate would join
// that conversation and start reading as urgency. At ~0.3 Hz it is background.
//
// The excursion is 0.24 * 0.8 * 0.9 = 0.1728, kept as that product rather than a
// flat literal so the two tuning passes stay legible: 0.8 is the breathing cut
// (a 20% quieter pulse), 0.9 pulls BOTH extremes 10% back toward the midpoint,
// so the back neither goes as see-through at the bottom of the breath nor as
// solid at the top. Range 0.86/0.38 -> 0.79/0.45.
//
// The 0.62 midpoint is deliberately untouched by either pass. Both are scalings
// about the centre, so the AVERAGE opacity is exactly what it always was and
// only the size of the swing changes — retuning the motion cannot quietly make
// every Set card on the board darker or lighter on average.
static inline float FaceDownPeekBackAlpha(float t) {
    return 0.62f + (0.24f * 0.8f * 0.9f) * std::sin(t * 1.9f);   // 0.45 .. 0.79
}

// Scale an ImU32's alpha, leaving RGB alone. Used to dim the card-back layer
// without disturbing whatever tint the card already carries (the target-blink
// fade, say), so the peek composes with the other passes instead of overriding
// them.
static inline ImU32 WithAlphaScaled(ImU32 col, float k) {
    float a = (float)((col >> IM_COL32_A_SHIFT) & 0xFFu) * k;
    if (a <   0.0f) a =   0.0f;
    if (a > 255.0f) a = 255.0f;
    return (col & ~IM_COL32_A_MASK) | ((ImU32)(a + 0.5f) << IM_COL32_A_SHIFT);
}

// ── Cursor-anchored metadata panel (field cards AND hand cards) ───────────────
// Hovering a face-up card shows a panel anchored by its bottom-right corner to the
// cursor: line 1 the live name, line 2 ATK/DEF (or scale/type), line 3 the level
// (★) + type + attribute. Field cards carry LIVE values from the core (cur_*); hand
// cards fall back to the printed card data. `loc8` is the card's LOCATION_* byte so
// the panel can tell a Pendulum scale (in the S/T zone) from a monster on the field.
void ScreenDuel::DrawHoverMeta(const CardInst& c, uint8_t loc8) {
    const Card* pc = card_db::Find(c.id);                 // printed card
    uint32_t lcode = c.cur_code ? c.cur_code : c.id;
    const Card* nc = card_db::Find(lcode);                // live-name card
    if (!pc && !nc) return;

    const char* nm = (nc && !nc->name.empty()) ? nc->name.c_str()
                   : (pc && !pc->name.empty()) ? pc->name.c_str() : "Unknown";

    // Resolve LIVE type / attribute / race / level / stats / link (printed fallback).
    uint32_t ltype  = c.cur_type ? c.cur_type : (pc ? pc->type_raw : 0);
    uint32_t lattr  = c.cur_attr ? c.cur_attr : (pc ? pc->attr_raw : 0);
    uint32_t lrace  = c.cur_race ? c.cur_race : (pc ? pc->race_raw : 0);
    int      llevel = c.cur_level >= 0 ? c.cur_level : (pc ? pc->level : 0);
    int      satk   = c.cur_atk   >= 0 ? c.cur_atk   : (pc ? pc->atk : 0);
    int      sdef   = c.cur_def   >= 0 ? c.cur_def   : (pc ? pc->def : 0);
    bool is_link = (ltype & TYPE_LINK) != 0;
    int  llink = c.cur_link;
    if (llink < 0 && pc) { llink = 0; uint32_t m = pc->link_markers;
                           while (m) { llink += (int)(m & 1u); m >>= 1; } }

    // Drive the display off the card's CURRENT state, not its printed category:
    //  • a monster (incl. a Trap Monster in the Monster Zone) shows monster data;
    //  • a Pendulum card in the S/T zone is a scale — the core reports such a card
    //    as TYPE_PENDULUM|TYPE_SPELL (no TYPE_MONSTER) once the placing effect
    //    resolves, so detect the scale by the PENDULUM bit, not the MONSTER bit.
    bool live_mon   = (ltype & TYPE_MONSTER)  != 0;
    bool pend_scale = (ltype & TYPE_PENDULUM) != 0 && loc8 == 0x08;
    bool mon = live_mon && !pend_scale;
    // Uniform separators: collapse " / " to "/" so the whole type line reads e.g.
    // "Fiend/Pendulum/Effect/DARK".
    auto despace = [](std::string s) {
        for (size_t q = s.find(" / "); q != std::string::npos; q = s.find(" / "))
            s.replace(q, 3, "/");
        return s;
    };

    // Line 1 = name; line 2 = ATK/DEF; line 3 = ★level + type + attr; line 4 = scale.
    char line2[64] = {0}, line3[160] = {0}, line4[40] = {0};
    int nlines = 1;
    if (pend_scale) {
        int ls = c.cur_lscale >= 0 ? c.cur_lscale : (pc ? pc->scale  : 0);
        // ->rscale, not ->scale: the RIGHT printed scale. Falling back to the left
        // one showed a symmetric pair for every card whose two printed scales
        // differ — which several custom cards deliberately do.
        int rs = c.cur_rscale >= 0 ? c.cur_rscale : (pc ? pc->rscale : 0);
        std::snprintf(line2, sizeof(line2), "Pendulum");
        std::snprintf(line3, sizeof(line3), "Scale %d/%d", ls, rs);
        nlines = 3;
    } else if (mon) {
        if (is_link) std::snprintf(line2, sizeof(line2), "ATK %s", StatStr(satk).c_str());
        else         std::snprintf(line2, sizeof(line2), "%s/%s", StatStr(satk).c_str(), StatStr(sdef).c_str());
        Card lv; if (pc) lv = *pc; else if (nc) lv = *nc;
        lv.type_raw = ltype; lv.attr_raw = lattr; lv.race_raw = lrace; lv.level = llevel;
        std::string sub = despace(card_decode::SubtypeString(lv));
        // Both are masks and both can carry more than one bit once an effect has
        // granted a type or an attribute — see card_decode::AttributeAll.
        std::string race = card_decode::RaceAll(lrace);
        std::string attr = card_decode::AttributeAll(lattr);
        std::string types = race.empty() ? std::string("?") : race;
        if (!sub.empty())  types += "/" + sub;
        if (!attr.empty()) types += "/" + attr;
        if (is_link) std::snprintf(line3, sizeof(line3), "LINK-%d %s", llink, types.c_str());
        else         std::snprintf(line3, sizeof(line3), "%d %s", llevel, types.c_str());
        nlines = 3;
        // Pendulum monsters carry scales as part of their identity. Show them on a
        // 4th line (under the level/type/attribute) wherever the card is a normal
        // monster-faced card — e.g. in the hand — but NOT in the Monster Zone,
        // where it's acting purely as a monster and the scales are inert.
        if ((ltype & TYPE_PENDULUM) && loc8 != 0x04) {
            int ls = c.cur_lscale >= 0 ? c.cur_lscale : (pc ? pc->scale  : 0);
            int rs = c.cur_rscale >= 0 ? c.cur_rscale : (pc ? pc->rscale : 0);   // right scale
            std::snprintf(line4, sizeof(line4), "Scale %d/%d", ls, rs);
            nlines = 4;
        }
    } else if (pc || nc) {
        // Spell/Trap: live name (nm) + "/"-joined type line.
        Card lv; if (nc) lv = *nc; else lv = *pc;
        lv.type_raw = ltype;
        std::snprintf(line2, sizeof(line2), "%s",
                      despace(card_decode::SubtypeString(lv)).c_str());
        nlines = 2;
    }

    // Font 20% smaller; window expands to fit the widest line.
    //
    // S(13), not nf->LegacySize — the same fixed-size trap as the on-card ATK/DEF
    // readout, found in the same sweep. Everything that lays this panel out is on
    // S(): the padding, the line gap, the star, and hintWrap, the fixed column the
    // effect text wraps into. Only the text was pinned at 20.8px, so at a small
    // window a 230-unit wrap column shrank to 230 REAL px around text that had not
    // moved, and the panel went from comfortable to wall-of-words without anything
    // in it changing.
    ImFont* nf = fonts::Caption ? fonts::Caption : ImGui::GetFont();
    float fs = S(13.f) * 0.80f;
    float w1 = nf->CalcTextSizeA(fs, 99999.f, 0, nm).x;
    float w2 = line2[0] ? nf->CalcTextSizeA(fs, 99999.f, 0, line2).x : 0.f;
    float lineH = nf->CalcTextSizeA(fs, 99999.f, 0, "Ag").y;
    bool hasStar = mon && !is_link && line3[0];
    float starW = hasStar ? (lineH * 0.95f + S(3.f)) : 0.f;   // star + gap
    float w3 = line3[0] ? (starW + nf->CalcTextSizeA(fs, 99999.f, 0, line3).x) : 0.f;
    float w4 = line4[0] ? nf->CalcTextSizeA(fs, 99999.f, 0, line4).x : 0.f;
    float maxw = w1; if (w2 > maxw) maxw = w2; if (w3 > maxw) maxw = w3; if (w4 > maxw) maxw = w4;
    float pad = S(8.f), gap = S(3.f);

    // Client-hint strings (EFFECT_FLAG_CLIENT_HINT / additive aux descriptions) are
    // listed under the stats, wrapped to a fixed column so long effect text fits.
    std::vector<std::string> hints;
    for (const auto& k : c.counters) {
        // A card script may tag a counter's number with a permission bit (0x1000).
        std::string s = strings::GetCounter(k.first);
        if (s.empty()) s = strings::GetCounter(k.first & 0xFFFu);
        if (s.empty()) s = "Counter";
        hints.push_back(s + "  x" + std::to_string(k.second));
    }
    for (uint64_t d : c.hint_descs) {
        std::string s = strings::GetDesc(d);
        if (!s.empty()) hints.push_back(std::move(s));
    }
    float hintWrap = S(230.f);
    float hintsH = 0.f;
    if (!hints.empty()) {
        if (hintWrap > maxw) maxw = hintWrap;
        hintsH += S(6.f);                                   // separator gap
        for (auto& s : hints)
            hintsH += nf->CalcTextSizeA(fs, 99999.f, hintWrap, s.c_str()).y + gap;
    }

    float tw = maxw + pad * 2.f;
    float th = lineH * nlines + gap * (nlines - 1) + pad * 2.f + hintsH;

    ImVec2 mp = ImGui::GetMousePos();
    ImVec2 p1(mp.x - S(3.f), mp.y - S(3.f));   // bottom-right at cursor
    ImVec2 p0(p1.x - tw, p1.y - th);
    if (p0.x < S(2.f)) { p0.x = S(2.f); p1.x = p0.x + tw; }
    if (p0.y < S(2.f)) { p0.y = S(2.f); p1.y = p0.y + th; }

    ImDrawList* fg = ImGui::GetForegroundDrawList();
    fg->AddRectFilled(p0, p1, theme::U32(0x120C1A, 0.94f), S(5.f));
    fg->AddRect(p0, p1, theme::U32(theme::HEX_GOLD, 0.55f), S(5.f), 0, S(1.4f));

    float cyt = p0.y + pad;
    fg->AddText(nf, fs, ImVec2(p0.x + pad, cyt), theme::U32(theme::HEX_GOLD), nm);
    cyt += lineH + gap;
    if (line2[0]) {
        fg->AddText(nf, fs, ImVec2(p0.x + pad, cyt), theme::U32(theme::HEX_WHITE), line2);
        cyt += lineH + gap;
    }
    if (line3[0]) {
        float lx = p0.x + pad;
        if (hasStar) {
            float sr = lineH * 0.46f;
            ImVec2 sc(lx + sr, cyt + lineH * 0.5f);
            ImVec2 sp[10];
            for (int si = 0; si < 10; ++si) {
                float ang = -1.5707963f + si * 0.62831853f;
                float rr = (si % 2 == 0) ? sr : sr * 0.45f;
                sp[si] = ImVec2(sc.x + std::cos(ang) * rr, sc.y + std::sin(ang) * rr);
            }
            for (int si = 0; si < 10; ++si)
                fg->AddTriangleFilled(sc, sp[si], sp[(si + 1) % 10],
                                      theme::U32(theme::HEX_GOLD));
            lx += lineH * 0.95f + S(3.f);
        }
        fg->AddText(nf, fs, ImVec2(lx, cyt), theme::U32(theme::HEX_WHITE, 0.92f), line3);
        cyt += lineH + gap;
    }
    if (line4[0]) {
        fg->AddText(nf, fs, ImVec2(p0.x + pad, cyt), theme::U32(theme::HEX_GOLD, 0.92f), line4);
        cyt += lineH + gap;
    }
    if (!hints.empty()) {
        fg->AddLine(ImVec2(p0.x + pad, cyt + S(1.f)), ImVec2(p1.x - pad, cyt + S(1.f)),
                    theme::U32(theme::HEX_GOLD, 0.22f), 1.0f);
        cyt += S(6.f);
        for (auto& s : hints) {
            fg->AddText(nf, fs, ImVec2(p0.x + pad, cyt), theme::U32(0xCDB7E8, 0.95f),
                        s.c_str(), nullptr, hintWrap);
            cyt += nf->CalcTextSizeA(fs, 99999.f, hintWrap, s.c_str()).y + gap;
        }
    }
}

// ── Field: compact card-sized zones, centered, with subtle perspective ────────
// True while one of the "Use Effect" / selection windows is on screen. Those are
// drawn with their own (foreground / manually hit-tested) controls that don't
// occlude the board's raw click tests, so we gate every board click on this to
// stop clicks falling through the window onto the cards behind it.
bool ScreenDuel::InputModalUp() const {
    return menu_open_ || effect_prompt_ || effchoice_open_ ||
           select_grouped_ || browse_active_ || engine::ChainForced() ||
           sys_summon_browse_ || forfeit_ask_ || forfeit_notice_;
}
// Same as InputModalUp(), but IGNORING the cell effect menu. The first click on a
// monster that has options opens that menu, which made InputModalUp() true and so
// swallowed the SECOND click of a double-click — meaning a pile (Xyz overlay /
// Astralay) could never be opened on a card that had an effect or a position
// change available. The pile double-click handlers close the menu themselves, so
// its being open must not block them.
bool ScreenDuel::InputModalUpNoMenu() const {
    return effect_prompt_ || effchoice_open_ ||
           select_grouped_ || browse_active_ || engine::ChainForced();
}

// InputModalUp(), but with the CARD-SELECTION windows excused.
//
// Those two windows — the grouped selector and the pile browser — are the one
// modal you should be able to reach past. When an effect draws its candidates
// from several places at once (a Fusion taking material from hand AND field is
// the everyday case) the window lists them all, and the natural thing to do
// with a monster you can see on the board is click the monster, not hunt for
// its thumbnail in a list. Treating the window as input-modal made the board
// inert for the whole prompt and forced every pick through the list.
//
// Everything else stays modal. A cell menu, an effect prompt, the position
// chooser, a forced chain window and the system summon browser are all asking a
// question that the board cannot answer, so a stray board click during one of
// those is a misclick, not an intent.
//
// This does not need the two paths to agree about anything: the board click and
// the window click both end at engine::SelectCardAt(location, sequence,
// controller), so the engine's selection set is the single source of truth and
// the window's own highlight follows a board pick for free.
bool ScreenDuel::SelectClickThrough() const {
    return engine::AwaitingCardSelect() &&
           !menu_open_ && !effect_prompt_ && !effchoice_open_ &&
           !sys_summon_browse_ && !engine::ChainForced();
}

// ── Card-swing attack animation: one timeline, resolved once per frame ───────
// Beat durations in SECONDS (not fractions of a single ramp) because the beats
// are pinned to battle progression, not to a fixed total length:
//
//   LOAD  starts when the attack is DECLARED (engine stage 0 / MSG_ATTACK). The
//         card floats up and drags BACK out of its zone, then HOLDS there —
//         breathing slightly — for however long the core needs to finish the
//         declaration and any chain window. There is no fixed end to the hold.
//   LUNGE starts when the battle STEPS FORWARD (engine stage ≥ 1). The card
//         snaps forward and buries itself in the defender.
//   HOLD  is the beat at full extension, timed so contact lands in the DAMAGE
//         step (which the engine now paces — see PaceSeconds) and the impact
//         has a moment of its own.
//   HOME  is the recoil and settle back into the zone.
//
// Tuning note: the load is deliberately the longest beat and the lunge the
// shortest — that ratio is what makes a motion read as a *strike* rather than a
// slide. Shortening LOAD or lengthening LUNGE both kill the snap. These are the
// original values slowed by 15%.
static constexpr float kSwLoad  = 0.266f;   // wind back out of the zone
static constexpr float kSwLunge = 0.126f;   // strike forward
static constexpr float kSwHold  = 0.078f;   // buried in the target
static constexpr float kSwHome  = 0.313f;   // recoil and settle
// Total of the strike half, used to normalise atk_swing_st_ into 0..1.
static constexpr float kSwStrike = kSwLunge + kSwHold + kSwHome;
// Phase boundaries as fractions of the strike half, so the renderer can keep
// reading one 0..1 parameter.
static constexpr float kSwHitU  = kSwLunge / kSwStrike;
static constexpr float kSwHoldU = (kSwLunge + kSwHold) / kSwStrike;
// NOTE: there is deliberately NO wall-clock limit on the wind-back. The card
// holds wound back and breathing for as long as the core reports the attack as
// live, however long that takes — a declaration is allowed to sit through any
// number of chain windows while a player reads them. Two earlier revisions had a
// timer here (first firing a strike, then an unwind) and both were bugs: the card
// either lunged at thin air or dropped out of its pose mid-declaration. The only
// things that end the hold are the battle genuinely stepping forward (strike) and
// the engine retiring the attack (unwind) — see the gate in UpdateAttackSwing.

// ── Rim embers ───────────────────────────────────────────────────────────────
// Crimson sparks streaming off the four edges of a raised card. Used on the
// attack-pick lift and again while the swing holds wound back, so a card that is
// "charged for a strike" looks the same at both moments.
//
// Deliberately STATELESS: every ember's life, birth offset, edge position, size
// and drift are derived from a hash of (its index, the caller's seed), and its
// progress is just fmod(time / life + birth_offset). That means no per-zone
// particle pools to allocate, age out, or leak when a card leaves the field —
// and two cells drawing at once can never fight over the same buffer. The seed
// is the zone key, so two lifted cards don't emit in lockstep.
//
// `q` is the card's four corners in TL,TR,BR,BL order, which lets the same code
// serve a flat rect and a perspective-warped quad; `k` scales the whole effect
// (0 = nothing) so it can fade in and out with the lift.
static void RimEmbersQuad(ImDrawList* dl, const ImVec2* q, float now,
                          uint32_t seed, float k) {
    if (k <= 0.01f) return;
    if (k > 1.0f) k = 1.0f;
    float cx = (q[0].x + q[1].x + q[2].x + q[3].x) * 0.25f;
    float cy = (q[0].y + q[1].y + q[2].y + q[3].y) * 0.25f;
    // Reference scale for ember size / travel: the shorter edge pair, so the
    // effect stays proportional on a small zone and in 3D perspective alike.
    float refl = 0.0f;
    for (int e = 0; e < 4; ++e) {
        float ex = q[(e+1)&3].x - q[e].x, ey = q[(e+1)&3].y - q[e].y;
        float el = std::sqrt(ex*ex + ey*ey);
        if (el > refl) refl = el;
    }
    if (refl < 4.0f) return;

    const int kN = 26;
    for (int i = 0; i < kN; ++i) {
        // Cheap deterministic hash — same input, same ember, every frame.
        auto rnd = [&](int slot) {
            uint32_t x = seed * 2654435761u + (uint32_t)i * 2246822519u
                       + (uint32_t)slot * 3266489917u;
            x ^= x >> 15; x *= 2246822519u;
            x ^= x >> 13; x *= 3266489917u;
            x ^= x >> 16;
            return (float)(x & 0xFFFFu) * (1.0f / 65535.0f);
        };
        float life = 0.42f + rnd(1) * 0.46f;         // 0.42 → 0.88 s
        float ph   = now / life + rnd(2);
        ph -= std::floor(ph);                        // 0..1 through this life
        // Position on the perimeter: which edge, and how far along it.
        int   ed = (int)(rnd(3) * 4.0f) & 3;
        float et = rnd(4);
        ImVec2 p0 = q[ed], p1 = q[(ed + 1) & 3];
        float bx = p0.x + (p1.x - p0.x) * et;
        float by = p0.y + (p1.y - p0.y) * et;
        // Outward normal: straight out from the card's centre through the birth
        // point. Using the centre (rather than the edge normal) keeps corners
        // spraying diagonally instead of two edges fighting over them.
        float nx = bx - cx, ny = by - cy;
        float nl = std::sqrt(nx*nx + ny*ny);
        if (nl < 0.001f) continue;
        nx /= nl; ny /= nl;
        // Travel: mostly outward, always a little upward (embers rise), eased so
        // they burst off the rim and then coast.
        float e   = 1.0f - (1.0f - ph) * (1.0f - ph);
        float out = refl * (0.03f + 0.085f * rnd(5)) * e * k;
        float up  = refl * (0.05f + 0.075f * rnd(6)) * e * k;
        float px  = bx + nx * out;
        float py  = by + ny * out - up;
        // Fade: bright flash at birth, long tail out. Squared so the tail is
        // sparse rather than a uniform haze.
        float al = (1.0f - ph); al *= al;
        al *= (0.55f + 0.45f * rnd(7)) * k;
        if (al <= 0.02f) continue;
        float r = refl * (0.010f + 0.016f * rnd(8)) * (1.0f - 0.55f * ph);
        if (r < 0.6f) r = 0.6f;
        // Two-tone: a hot glow halo with a crimson core, so they read as embers
        // and not as flat dots.
        dl->AddCircleFilled(ImVec2(px, py), r * 2.1f,
                            theme::U32(theme::HEX_CRIMSON, al * 0.30f), 8);
        dl->AddCircleFilled(ImVec2(px, py), r,
                            theme::U32(theme::HEX_CRIMSON_GLOW, al * 0.95f), 8);
    }
    // A crimson breath on the rim itself, so the edge the embers come off is lit
    // rather than the sparks appearing out of nothing.
    float pulse = 0.5f + 0.5f * std::sin(now * 6.2f + (float)(seed & 15));
    dl->AddQuad(q[0], q[1], q[2], q[3],
                theme::U32(theme::HEX_CRIMSON_GLOW, (0.24f + 0.20f * pulse) * k),
                S(2.2f));
}

// Flat-rect convenience wrapper.
static void RimEmbers(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float now,
                      uint32_t seed, float k) {
    ImVec2 q[4] = { mn, ImVec2(mx.x, mn.y), mx, ImVec2(mn.x, mx.y) };
    RimEmbersQuad(dl, q, now, seed, k);
}

// Field-cell wrapper. A cell hands us the AXIS-ALIGNED rect it drew the card
// into, but in 3D Perspective that rect is only the draw DOMAIN — the card
// itself is warped onto the current zone's projected quad (see g_pv_on/PvMap).
// Feeding the raw rect to RimEmbers there painted a flat top-down rectangle
// (and its crimson breath) straight over a tilted card. Mapping the rect's four
// corners through PvMap first puts the rim on the same plane as the card, which
// is exactly what every other in-cell rim does via PvRect — so the embers now
// leave the real edges of the card in both views. Corners that fall OUTSIDE the
// zone box (a raised card overhangs it) extrapolate linearly, same as PvRect.
static void RimEmbersCell(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float now,
                          uint32_t seed, float k) {
    if (g_pv_on) {
        ImVec2 q[4] = { PvMap(mn), PvMap(ImVec2(mx.x, mn.y)),
                        PvMap(mx), PvMap(ImVec2(mn.x, mx.y)) };
        RimEmbersQuad(dl, q, now, seed, k);
    } else {
        RimEmbers(dl, mn, mx, now, seed, k);
    }
}

void ScreenDuel::UpdateAttackSwing() {
    // Default to "no swing this frame" and only turn it on below, so every early
    // return leaves both consumers (the zone cell and the overlay) agreeing that
    // there is nothing to hide and nothing to paint. Note that ONLY this flag is
    // cleared here — atk_swing_con_/loc_/seq_ and the target fields are the
    // snapshot of the running attack and must survive from the frame the attack
    // was declared until the frame the card gets home, so they are written once
    // (below, on a new attack id) and never per-frame.
    atk_swing_on_ = false;

    float t = (float)ImGui::GetTime() - g_fin_lag;

    // Arrow mode: leave the id sentinel cleared so that switching to Swing
    // mid-duel starts a FRESH timeline on the next attack rather than resuming
    // one whose t0 is minutes stale.
    if (!settings::AttackSwingEnabled()) {
        atk_swing_id_   = 0xFFFFFFFFu;
        atk_swing_con_  = 0xFF;
        atk_swing_cx_   = -1.0f;
        atk_swing_done_ = true;
        atk_lift_con_   = 0xFF;
        return;
    }

    engine::AttackAnim aa{};
    bool     live = engine::CurrentAttack(aa);
    uint32_t id   = engine::AttackAnimId();

    // A new attack — snapshot it and start the wind-back. The snapshot matters
    // because the core can retire the attack in the same message buffer that
    // opened the damage step, and the strike still has to play out.
    if (live && id != atk_swing_id_) {
        atk_swing_id_   = id;
        atk_swing_t0_   = t;
        atk_swing_t1_   = -1.0f;
        atk_swing_cx_   = -1.0f;
        atk_swing_cl_   = 0.0f;
        atk_swing_done_ = false;
        atk_swing_con_  = aa.a_controller;
        atk_swing_loc_  = aa.a_location;
        atk_swing_seq_  = aa.a_sequence;
        atk_swing_dir_  = aa.direct;
        atk_swing_tcon_ = aa.t_controller;
        atk_swing_tloc_ = aa.t_location;
        atk_swing_tseq_ = aa.t_sequence;
        // Seamless hand-off: if THIS is the card you were holding up when you
        // picked the attack, the swing must not re-rise from flat — it starts
        // already lifted (see the rise floor in poseAt).
        atk_swing_pre_ = (atk_lift_con_ != 0xFF &&
                          atk_lift_con_ == aa.a_controller &&
                          (uint8_t)(atk_lift_loc_ & 0x7F) == (uint8_t)(aa.a_location & 0x7F) &&
                          atk_lift_seq_ == aa.a_sequence);
    }

    // Idle: nothing running, or this attack's swing has already played out (see
    // atk_swing_done_ — a finished swing must NOT re-arm off the still-live attack
    // it just animated).
    //
    // The pick-lift is also released here — but on ENGINE STATE, never on a timer.
    // It used to time out after 2.5s, which meant sitting at the "select attack
    // target" prompt for a few seconds dropped the card back onto the mat while the
    // declaration was still very much in flight. You may take as long as you like
    // over that prompt now.
    //
    // The release condition is the core handing a decision back to US with no
    // attack in flight: a fresh battle-command prompt (the declaration was
    // declined at target select, or the whole attack has finished) or a main-phase
    // idle prompt (we left the battle phase). Both are dispatched by the engine as
    // MSG_SELECT_BATTLECMD / MSG_SELECT_IDLECMD, and MSG_SELECT_BATTLECMD is also
    // where the engine clears its own attack flag — so this can never fire while a
    // declaration is pending. The short grace covers the frame the lift is armed
    // on: DeclareAttack() clears g_awaiting_battle synchronously, but the arm
    // happens later in the same frame than this function runs, so without it the
    // very next tick could still see the stale prompt.
    if (atk_swing_done_ || atk_swing_id_ == 0xFFFFFFFFu) {
        if (atk_lift_con_ != 0xFF && (t - atk_lift_t_) > 0.20f &&
            (engine::AwaitingBattle() || engine::AwaitingIdle()))
            atk_lift_con_ = 0xFF;
        return;
    }

    // ── Strike / unwind gate ────────────────────────────────────────────────
    // The battle actually STEPPING FORWARD is the one and only thing that fires
    // the lunge. Nothing else may: a wall-clock failsafe used to, and that is
    // exactly what made the card swing forward at thin air while the attack was
    // still merely declared. Wound back and waiting is the correct pose for a
    // declaration, for as long as the declaration lasts.
    //
    // `stepped` deliberately does NOT require the attack to still be live. The
    // core can retire the attack (MSG_DAMAGE_STEP_END) in the same message buffer
    // that opened the damage step, so by the time we look, `live` may already be
    // false on a battle that very much did happen. AttackStage() only resets on
    // the next MSG_ATTACK, so pairing it with an id match tells us whether THIS
    // attack reached its battle step regardless of whether it has since finished.
    // A negation is distinguishable: MSG_ATTACK_DISABLED puts the stage back to 0.
    //
    // The one non-strike outcome UNWINDS instead — the card slides back down into
    // its zone with no lunge, because no hit ever happened: the attack vanished
    // while still at stage 0 (negated by MSG_ATTACK_DISABLED, retired at the next
    // MSG_SELECT_BATTLECMD, or carried off by a new turn).
    //
    // There is NO time limit on the hold. `live` staying true is the whole
    // condition, and the engine keeps it true right through every chain window on
    // a declared attack, so a player can deliberate as long as they want and the
    // card stays wound back and breathing the entire time. A previous revision
    // unwound after 25 seconds and that was simply wrong — a hold with no player
    // input still pending is not a leak, it is the pose.
    if (atk_swing_t1_ < 0.0f) {
        bool stepped = (id == atk_swing_id_) && engine::AttackStage() >= 1;
        if (stepped) {
            atk_swing_t1_ = t;
            atk_swing_cx_ = -1.0f;   // a real hit overrules an unwind in progress
        } else if (atk_swing_cx_ < 0.0f && !live) {
            atk_swing_cx_  = t;
            atk_swing_cl_  = atk_swing_ld_;
            // Land flat on the mat rather than at the attack-pick's hover: the
            // pick is over, there is nothing left to be charged for. (At a full
            // load this is a no-op — rise reaches 1 either way — so cancelling
            // out of the hold doesn't pop.)
            atk_swing_pre_ = false;
        }
    }

    if (atk_swing_cx_ >= 0.0f) {
        // Unwinding: the load curve played backwards, so the card settles home.
        float u = (t - atk_swing_cx_) / kSwHome;
        if (u >= 1.0f) {
            // Settled. Keep the id (see atk_swing_done_) so an attack that is still
            // live but never stepped can't immediately wind back up again.
            atk_swing_done_ = true;
            atk_swing_con_  = 0xFF;
            atk_swing_cx_   = -1.0f;
            atk_lift_con_   = 0xFF;
            return;
        }
        atk_swing_ld_ = atk_swing_cl_ * (1.0f - u);
        atk_swing_st_ = -1.0f;
    } else if (atk_swing_t1_ < 0.0f) {
        // Still winding back / holding loaded.
        float ld = (t - atk_swing_t0_) / kSwLoad;
        atk_swing_ld_ = (ld < 0.0f) ? 0.0f : (ld > 1.0f ? 1.0f : ld);
        atk_swing_st_ = -1.0f;
    } else {
        float su = (t - atk_swing_t1_) / kSwStrike;
        // Past the end the card is home again — the zone must go back to drawing its
        // own copy. The id is KEPT and marked done instead of being cleared, so this
        // attack (which the core may still report as live for a while yet) cannot be
        // mistaken for a new one and swung a second time. A real next attack carries
        // a new AttackAnimId and starts a fresh timeline.
        if (su >= 1.0f) {
            atk_swing_done_ = true;
            atk_swing_con_  = 0xFF;
            atk_lift_con_   = 0xFF;
            return;
        }
        atk_swing_ld_ = 1.0f;
        atk_swing_st_ = (su < 0.0f) ? 0.0f : su;
    }

    atk_swing_on_ = true;

    // The swing owns the card now, so the pick-lift's job is done — leaving it
    // armed would keep a suppressed zone "lifted" and could out-live the swing.
    if (atk_lift_con_ != 0xFF &&
        atk_lift_con_ == atk_swing_con_ &&
        (uint8_t)(atk_lift_loc_ & 0x7F) == (uint8_t)(atk_swing_loc_ & 0x7F) &&
        atk_lift_seq_ == atk_swing_seq_)
        atk_lift_con_ = 0xFF;
}

// One place that registers a chain ring — see the declaration in all_screens.hpp
// for why there is only one now.
//
// `key` names the SLOT (a field cell, or a whole pile). Rings that share a slot
// fan out right-and-up per extra link, so a card that chains twice — or a pile
// several links come out of — shows a readable cascade instead of one blob. The
// caller passes the anchor UNFANNED; the step is applied here.
//
// Rings are found by link number alone, which is safe because a link number is
// unique across the whole chain: link 2 is one effect, wherever it came from.
void ScreenDuel::RegisterChainRing(uint32_t key, int linkno, float cx0, float cy0, float r) {
    int fan = 0;
    for (auto& cr : chain_rings_)
        if (cr.key == key && cr.linkno < linkno) ++fan;
    if (fan > 10) fan = 10;
    const float cx = cx0 + (float)fan * S(5.0f);
    const float cy = cy0 - (float)fan * S(5.0f);
    for (auto& cr : chain_rings_)
        if (cr.linkno == linkno) {
            cr.cx = cx; cr.cy = cy; cr.r = r; cr.key = key; cr.seen = true;
            return;
        }
    chain_rings_.push_back({ cx, cy, r, linkno, 0.0f, true, key });
}

// ── DEV ONLY: staged board changes ───────────────────────────────────────────
// KAIDAN_DEV_FXLIVE="t op a b c;..." changes the client's picture of the board t
// seconds in, so the real effect paths can be captured without playing up to
// them. The rules core knows nothing about it.
//   m p seq code pos   monster (pos: 1 attack, 4 defence)      f p code   Field Spell
//   s p seq code       Spell/Trap                              h p code   to the hand
//   mv p loc seq to why   move a card (locations as the core numbers them)
//   lp p life why      life total (why: 1 attack, 2 effect, 3 recover)
//   atk p seq target   attack (target -1 = direct)   hit       it connects
//   deck p n           n cards left in the Deck      win p     life points end it
//   pend p             light that seat's scales      glow p    light that seat's row
//   pos p loc seq pos  the core's position change (5 = plain face-up)
//   scale p seq l r    live left and right Pendulum Scales
//   pick p hint loc seq  a pick prompt with that card already chosen
//   xyz p seq code m1 m2  an Xyz Summon off the monsters in zones m1 and m2
//   rec                start the capture
static int g_dev_glow = -1;      // the "glow" op: whose row is lit
static void DevFxLive(duel::State& st) {
    static const char* env = std::getenv("KAIDAN_DEV_FXLIVE");
    if (!env || g_entry_hold) return;
    static const char* at = env;
    static double t0 = ImGui::GetTime();
    while (*at) {
        double when = 0.0; char op[8] = ""; int a = 0, b = 0, c = 0, d = 0, e = 0;
        std::sscanf(at, "%lf %7[^; ] %d %d %d %d %d", &when, op, &a, &b, &c, &d, &e);
        if (ImGui::GetTime() - t0 < when) return;
        const std::string o = op;
        Board& bd = st.players[a & 1];
        auto card = [&](int id, bool def) { CardInst ci; ci.id = (uint32_t)id; ci.face_up = true; ci.defense = def; return ci; };
        if (o == "m") {                          // pos: 1 attack, 4 defense, 8 set
            CardInst mc = card(c, d == 4 || d == 8); mc.face_up = (d != 8);
            if (b < 5) bd.monster[b] = mc; else bd.extra_mon[b - 5] = mc;
        }
        else if (o == "f") bd.field = card(b, false);
        else if (o == "s") bd.spell[b] = card(c, false);
        else if (o == "h") bd.hand.push_back(card(b, false));
        else if (o == "mv") {
            CardInst ci;
            auto from = [&](std::vector<CardInst>& v) {
                const size_t k = c < 0 ? v.size() - 1 : (size_t)c;
                if (k < v.size()) { ci = v[k]; v.erase(v.begin() + (long)k); }
            };
            if (b == 0x04)      { ci = bd.monster[c]; bd.monster[c] = CardInst{}; }
            else if (b == 0x08) { if (c == 5) { ci = bd.field; bd.field = CardInst{}; } else { ci = bd.spell[c]; bd.spell[c] = CardInst{}; } }
            else if (b == 0x02) from(bd.hand);
            else if (b == 0x10) from(bd.grave);
            else if (b == 0x20) from(bd.banish);
            else if (b == 0x01) from(bd.deck);
            engine::MoveRecord mr;
            mr.code = ci.id; mr.from_con = mr.to_con = (uint8_t)a; mr.from_loc = (uint8_t)b; mr.from_seq = (uint32_t)std::max(0, c);
            mr.to_loc = (uint8_t)d; mr.to_seq = 1; mr.reason = (uint32_t)e; mr.from_pos = !ci.face_up ? 8u : (ci.defense ? 4u : 1u);
            ci.defense = false; ci.face_up = true;
            if (d == 0x10)      bd.grave.push_back(ci);
            else if (d == 0x20) bd.banish.push_back(ci);
            else if (d == 0x02) bd.hand.push_back(ci);
            else if (d == 0x01) { ci.face_up = false; bd.deck.push_back(ci); }
            else if (d == 0x40) bd.extra.push_back(ci);
            engine::DevFxMove(mr);
        }
        else if (o == "xyz") {
            CardInst host = card(c, false);
            auto note = [&](uint32_t code, uint8_t fl, int fs, uint8_t fp, uint8_t tl, uint32_t why) {
                engine::MoveRecord mr;
                mr.code = code; mr.from_con = mr.to_con = (uint8_t)a; mr.from_loc = fl; mr.from_seq = (uint32_t)fs;
                mr.to_loc = tl; mr.to_seq = tl == 0x04 ? (uint32_t)b : 0u; mr.reason = why; mr.from_pos = fp;
                engine::DevFxMove(mr);
            };
            for (int m : { d, e }) {
                CardInst& mc = bd.monster[m];
                note(mc.id, 0x04, m, !mc.face_up ? 8 : (mc.defense ? 4 : 1), 0xC0, 0x200008u);
                host.overlays.push_back(mc.id);
                mc = CardInst{};
            }
            bd.monster[b] = host;
            note((uint32_t)c, 0x40, 0, 1, 0x04, 0x800u);
        }
        else if (o == "lp")   { st.players[a & 1].life = b; engine::DevFxLp(a, (engine::LpChange)c); }
        else if (o == "atk")  engine::DevFxAttack(a, b, c);
        else if (o == "hit")  engine::DevFxAttackStep();
        else if (o == "deck") bd.deck.resize(std::min(bd.deck.size(), (size_t)b));
        else if (o == "pick") {                  // pick p hint loc seq
            const uint32_t id = c == 0x02 ? (d < (int)bd.hand.size() ? bd.hand[d].id : 0) : bd.monster[d].id;
            engine::DevFxPick((uint64_t)b, id, (uint8_t)a, (uint8_t)c, (uint32_t)d);
        }
        else if (o == "win")  { st.active_test = false; engine::DevFxWin(a); }
        else if (o == "pend") dfx::DevPendulum(a);
        else if (o == "glow") g_dev_glow = a;
        else if (o == "scale") duel::EngineSetSpellLive(a, b, 0, TYPE_PENDULUM | 0x2, c, d);
        else if (o == "pos")  duel::EngineSetPosition(a, b, c, d);
        else if (o == "chain") engine::DevFxChain(a, (uint32_t)b, c, d);
        else if (o == "negate" || o == "solving" || o == "solved") engine::DevFxSolve(a, o == "negate" ? 0 : (o == "solving" ? 1 : 2));
        else if (o == "coin" || o == "dice") {   // coin p n bits / dice p n digits
            std::vector<int> v;
            for (int i = 0, k = c; i < b; ++i, k /= 10) v.push_back(k % 10);
            engine::DevFxToss(o == "dice", a, v);
        }
        else if (o == "core") engine::DevFxScript(std::getenv("KAIDAN_DEV_LUA"));
        else if (o == "ctr")  {                  // ctr p loc seq kind n
            std::vector<std::pair<uint16_t, uint16_t>> v;
            if (const CardInst* k = duel::FieldCard(a, b, c)) v = k->counters;
            v.erase(std::remove_if(v.begin(), v.end(), [&](const auto& x) { return x.first == (uint16_t)d; }), v.end());
            if (e > 0) v.emplace_back((uint16_t)d, (uint16_t)e);
            duel::EngineSetCounters(a, b, c, v);
        }
        else if (o == "rec")  g_dev_fx_rec = true;
        engine::DebugLog("[dev] fxlive %.2f %s %d %d %d %d %d\n", when, op, a, b, c, d, e);
        const char* semi = std::strchr(at, ';');
        if (!semi) { at += std::strlen(at); return; }
        at = semi + 1;
    }
}

void ScreenDuel::RenderField(App& app, float fx, float fy, float fw, float fh) {    (void)app;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // Resolve the swing timeline BEFORE any zone is drawn — `cell` reads it to
    // blank the attacker's zone and the overlay pass reads it to paint the
    // moving card, and they must see the same frame.
    DevFxLive(duel::Current());
    UpdateAttackSwing();
    // Roll the hand-card blocker: this frame starts collecting, and every zone
    // hit test below reads what the hand covered LAST frame. Done at the very top
    // of the field pass so no zone can consult a half-filled list.
    g_hand_rects_prev.swap(g_hand_rects);
    g_hand_rects.clear();

    duel::State& st = duel::Current();
    // Viewer-relative seats: THIS client's player is always drawn on the BOTTOM
    // with its hand face-up; the remote player sits on top. For Solo/Host,
    // LocalSeat()==0 so me/foe are 0/1 and everything below is byte-identical to
    // the original seat-0-on-bottom layout. A LAN Guest (LocalSeat()==1) flips,
    // so it finally sees ITS OWN side, hand, and interactable cards.
    const int me  = engine::LocalSeat();
    // Roll the equipped-pair hover: this frame reads LAST frame's zone, and the
    // cells write next frame's as they discover they're hovered.
    eq_hov_con_ = eq_hov_con_n_; eq_hov_loc_ = eq_hov_loc_n_; eq_hov_seq_ = eq_hov_seq_n_;
    eq_hov_con_n_ = 0xFF;
    const int foe = 1 - me;
    auto& you = st.players[me];
    auto& opp = st.players[foe];

    // A restart bumps the engine's duel epoch. Detect it HERE — before any fly-in
    // spawns this frame — and snap all animation trackers to the fresh board, so a
    // Test-Duel reset is instantaneous instead of flying every card in from the
    // previous duel's positions.
    {
        uint64_t ep = engine::DuelEpoch();
        if (ep != render_epoch_) {
            render_epoch_ = ep;
            SnapToCurrentDuel();
            // A NEW duel (not a replay rebuilding the same one): the read-only
            // pile peek pointed at the old board, and a chain ring still fading
            // from the last chain was matched by link number to the new duel's
            // link 1 and robbed it of its "pop". Neither carries over.
            // A replay SEEK (or a spectator's Switch Side) is the same duel at
            // another moment and raises g_rp_seek_snap before this runs; a newly
            // started replay is not, and is treated like any new duel.
            if (!g_rp_seek_snap) {
                pv_active_ = false;
                chain_rings_.clear();
            }
        }
    }
    // A replay seek rebuilt the board mid-duel. The snap above deals the hand in
    // on purpose (a restart opens on a fresh deal); after a seek the hand is as
    // much a part of the standing board as the field is, so it is synced too.
    if (g_rp_seek_snap) {
        g_rp_seek_snap = false;
        g_neg_quiet_until = ImGui::GetFrameCount() + 1;
        SnapToCurrentDuel();
        for (int p = 0; p < 2; ++p) seen_hand_[p] = (int)st.players[p].hand.size();
        // SnapToCurrentDuel resets the attack id to "none seen" (right for a NEW
        // duel). After a seek that undid the seek block's own adoption of the
        // standing attack, and the attacker wound up and swung again on the
        // next frame. An attack already on the board is part of that board.
        atk_swing_id_   = engine::AttackAnimId();
        atk_swing_done_ = true;
    }

    // ── Activation-negate flashes ─────────────────────────────────────────────
    // The engine reports each freshly-negated activation (MSG_CHAIN_NEGATED /
    // MSG_CHAIN_DISABLED) as a one-shot pulse. Unlike a lingering STATUS_DISABLED
    // these don't persist, so we light the card briefly: shake + negate stamp +
    // spark, keyed by zone so the matching cell picks it up below.
    {
        std::vector<engine::NegatePulse> pulses;
        engine::TakeNegatePulses(pulses);
        float now = (float)ImGui::GetTime();
        for (auto& np : pulses) {
            uint32_t zkey = ((uint32_t)np.controller << 16) |
                            (((uint32_t)np.location & 0xFF) << 8) |
                            (np.sequence & 0xFF);
            neg_pulse_[zkey] = now + 0.70f;    // stamp/gray window
            if (NegZapFresh(zkey, now)) {
                neg_shake_[zkey] = now + 0.40f;    // shake window
                sfx::Play(sfx::Id::Negate);
            }
        }
    }

    // ── Card-selection from a non-hand location → open the pile browser ───────
    // When a card script asks you to pick a card from the Deck / GY / Banish
    // (e.g. a search effect), the core sends MSG_SELECT_CARD with those cards.
    // The hand picker can't show them, so we open the scrollable pile browser in
    // selection mode pointed at that location. EXCEPTION: targets ON THE FIELD
    // (monster zone 0x04, spell/trap zone 0x08) are clicked directly on the
    // board, NOT in a browser — opening a pile browser for a field location shows
    // an empty box (the browser only knows piles: deck/GY/banish/extra).
    if (engine::AwaitingCardSelect()) {
        // A new SELECT_CARD prompt (different serial) means the previous prompt's
        // pile is stale — e.g. Revelatia Orbitus reveals from the Extra Deck, then
        // immediately asks you to send a card from the MAIN Deck. Both prompts
        // resolve inside one Process() with no idle frame, so AwaitingCardSelect()
        // never dips false to auto-close the first browser. Drop it here so the
        // open logic below rebuilds for the new location/candidates (otherwise the
        // first prompt's "Select from Extra Deck" box lingers — empty — over the
        // second prompt's real Deck candidates).
        int serial = engine::CardSelectSerial();
        if (serial != cardsel_serial_seen_) {
            cardsel_serial_seen_ = serial;
            if (browse_active_ && browse_select_) {
                browse_active_   = false;
                browse_select_   = false;
                browse_explicit_.clear();
            }
        }
        int loc = engine::CardSelectLocation();
        bool is_overlay = (loc & 0x80) != 0;
        // On-field = monster zone or spell/trap zone. Overlay materials get their
        // OWN viewer (a filtered list of the attachable candidates) rather than a
        // board click, so you can see and pick from the material group.
        bool on_field = (loc == 0x04 || loc == 0x08);
        bool is_hand  = (loc == 0x02);
        if (is_overlay && !browse_active_) {
            // Build a viewer from the overlay-material candidates.
            browse_explicit_ = engine::CardSelectOverlayCodes();
            browse_active_ = true;
            browse_player_ = 0;
            browse_loc_    = 0x80;
            browse_title_  = "Select Material";
            browse_select_ = true;
            browse_extra_summon_ = false;
            browse_activate_ = false;
            browse_chain_ = false;
            browse_activate_sel_ = -1;
            browse_had_rows_ = false;   // new viewer: it has shown nothing yet
        } else if (!is_overlay) {
            // Open the grouped window when the candidates involve a hidden pile
            // (Deck / GY / Banish / Extra) OR span more than one location — e.g.
            // Fusion materials that sit on the FIELD and in the GRAVEYARD at once.
            // A single on-field or hand-only selection keeps its in-place clicking.
            (void)on_field; (void)is_hand;
            uint32_t locmask = 0;
            for (const auto& c : engine::CardChoices()) {
                uint8_t l = c.location;
                if (l & 0x80) continue;          // overlay handled separately
                locmask |= l;
            }
            bool has_pile = (locmask & (0x01 | 0x10 | 0x20 | 0x40)) != 0;
            int distinct = 0;
            for (uint32_t m = locmask; m; m &= (m - 1)) distinct++;
            select_grouped_ = has_pile || distinct >= 2;
        }
    } else {
        select_grouped_ = false;
        if (browse_active_ && browse_select_) {
            // Selection finished (or cancelled) → close the picker.
            browse_active_ = false;
            browse_select_ = false;
            browse_explicit_.clear();
        }
    }

    ImU32 you_line = theme::U32(theme::HEX_CRIMSON);
    ImU32 opp_line = theme::U32(0x6A4BCF);
    ImU32 emz_line = theme::U32(theme::HEX_GOLD);
    ImU32 divider  = theme::U32(theme::HEX_BORDER_LIT, 0.5f);

    // ── One card size for the whole screen ────────────────────────────────────
    // A zone on the mat and a card in hand are the SAME pixel size, so nothing
    // rescales between the hand, the field and the piles.
    //
    // The HAND CARD is the reference: the band keeps its original height and the
    // mat is scaled up until a zone matches it (see the mat block below). That
    // makes the mat taller than the gap between the bands, but only its decorative
    // outer margin overflows — it tucks BEHIND the hands. The zone rows themselves
    // still clear the hand cards (a few px at 720p, more as the window grows),
    // because the mat reserves ~7.4% of its height above the first row.
    const float MAT_W_ = 2000.0f, MAT_H_ = 1620.0f;   // v3 mat artwork size
    const float ZNW_ = 158.0f / MAT_W_, ZNH_ = 234.0f / MAT_H_;   // one zone
    const float FILL_ = 0.95f;                        // hand card / band height
    const float gap_  = S(6.0f);

    // Reserve hand bands top/bottom.
    float hand_h    = fh * 0.14f;
    float board_top = fy + hand_h + gap_;
    float board_bot = fy + fh - hand_h - gap_;
    board_top_ = board_top; board_bot_ = board_bot;   // for hold-to-pause gating
    float board_h   = board_bot - board_top;
    float row_h = board_h / 5.0f;
    float ch = row_h * 0.94f;
    float card_w = ch * (59.0f / 86.0f);     // true portrait card width (for ref)
    float cw = card_w * 1.2f;                // zone width (room for a rotated card)
    (void)card_w;

    // Snapshot last frame's card positions, then start a fresh list for this
    // frame. Cells append their card centers as they draw; grave/field anims read
    // the PREVIOUS frame's snapshot to source from a card's true last position.
    card_pos_prev_ = card_pos_;
    card_pos_.clear();
    auto LastCardPos = [&](uint32_t id, ImVec2& out)->bool{
        for (auto& e : card_pos_prev_) if (e.id == id) { out = ImVec2(e.x, e.y); return true; }
        return false;
    };

    // Resolve a card's TRUE on-screen source from the engine's reported "from"
    // zone (controller + location + sequence). Using the exact zone the engine
    // names avoids the passcode-based LastCardPos lookup, which returned whichever
    // copy of a same-named card rendered first — so a fly-out animated from the
    // WRONG copy's position (e.g. summoning the 3rd "Foo" in hand made it leave
    // from the 1st). Returns false if that zone's center isn't known yet.
    // Locations: 0x02 hand, 0x04 monster (5,6 = EMZ), 0x08 spell (5 = field
    // spell, 6/7 = pendulum zones rendered in S/T slots 0/4), 0x10 GY, 0x20
    // banish, 0x01 deck, 0x40 Extra Deck.
    auto zone_src = [&](uint8_t con, uint8_t loc, uint32_t seq, float& ox, float& oy)->bool{
        con &= 1;
        switch (loc & 0x7F) {
            case 0x02:
                if (seq < (uint32_t)kMaxHandSlots && hand_slot_x_[con][seq] != 0.0f) {
                    ox = hand_slot_x_[con][seq]; oy = hand_slot_y_[con][seq]; return true;
                }
                return false;
            case 0x04:
                if (seq < 5 && mon_cx_[con][seq] != 0.0f) { ox = mon_cx_[con][seq]; oy = mon_cy_[con][seq]; return true; }
                if (seq == 5 || seq == 6) {
                    // The two EMZ are shared/mirrored: emz_cx_ is stored in physical
                    // order, but the opponent's own seq s sits at physical slot 1-s.
                    int phys = (con == me) ? (int)(seq - 5) : (1 - (int)(seq - 5));
                    if (emz_cx_[0][phys] != 0.0f) { ox = emz_cx_[0][phys]; oy = emz_cy_[0][phys]; return true; }
                }
                return false;
            case 0x08:
                if (seq < 5 && spell_cx_[con][seq] != 0.0f) { ox = spell_cx_[con][seq]; oy = spell_cy_[con][seq]; return true; }
                if (seq == 5 && field_cx_[con] != 0.0f)     { ox = field_cx_[con];     oy = field_cy_[con];     return true; }
                if (seq == 6 && spell_cx_[con][0] != 0.0f)  { ox = spell_cx_[con][0];  oy = spell_cy_[con][0];  return true; }  // pzone left = S/T 0
                if (seq == 7 && spell_cx_[con][4] != 0.0f)  { ox = spell_cx_[con][4];  oy = spell_cy_[con][4];  return true; }  // pzone right = S/T 4
                return false;
            case 0x10: if (gy_pile_x_[con]     != 0.0f) { ox = gy_pile_x_[con];     oy = gy_pile_y_[con];     return true; } return false;
            case 0x20: if (banish_pile_x_[con] != 0.0f) { ox = banish_pile_x_[con]; oy = banish_pile_y_[con]; return true; } return false;
            case 0x01: if (deck_pile_x_[con]   != 0.0f) { ox = deck_pile_x_[con];   oy = deck_pile_y_[con];   return true; } return false;
            case 0x40: if (extra_pile_x_[con]  != 0.0f) { ox = extra_pile_x_[con];  oy = extra_pile_y_[con];  return true; } return false;
            default: return false;
        }
    };

    // The corners a card had where it stood, through the same maths that drew it.
    // on_mat = it lay on the board (or a pile), so in 3D it takes that zone's tilt.
    auto standing_quad = [&](float sx, float sy, float gw, float gh, bool on_mat, uint32_t code,
                             bool fdown, bool side, ImVec2 q[4]) {
        ImVec2 zq[4];
        const bool tilted = on_mat && DuelZoneQuadNear(sx, sy, zq, nullptr, nullptr);
        const bool   pv_was = g_pv_on;
        const ImVec2 pv_mn = g_pv_min, pv_mx = g_pv_max;
        ImVec2 pv_q[4];
        for (int k = 0; k < 4; ++k) pv_q[k] = g_pv_q[k];
        ImVec2 bmn(sx - gw * 0.5f, sy - gh * 0.5f), bmx(sx + gw * 0.5f, sy + gh * 0.5f);
        g_pv_on = tilted;
        if (tilted) {
            bmn = bmx = zq[0];
            for (int k = 0; k < 4; ++k) {
                g_pv_q[k] = zq[k];
                bmn.x = std::min(bmn.x, zq[k].x); bmn.y = std::min(bmn.y, zq[k].y);
                bmx.x = std::max(bmx.x, zq[k].x); bmx.y = std::max(bmx.y, zq[k].y);
            }
            g_pv_min = bmn; g_pv_max = bmx;
        }
        int gtw = 0, gth = 0;
        if (fdown) CardBack(bmx.y - bmn.y, &gtw, &gth);
        else       CardArt(bmx.y - bmn.y, code, &gtw, &gth);
        CardOverlayQuad(bmn, bmx, gtw, gth, side, q);
        g_pv_on = pv_was; g_pv_min = pv_mn; g_pv_max = pv_mx;
        for (int k = 0; k < 4; ++k) g_pv_q[k] = pv_q[k];
    };

    // ── Field-arrival detection (BEFORE drawing any zone) ─────────────────────
    // Detect cards that newly appeared in a board zone since last frame and spawn
    // a fly-in animation. Running this BEFORE the cells are drawn means the cell's
    // in-flight check suppresses the static card on the SAME frame it arrives —
    // no one-frame "pop" before the animation. Zone centers are from last frame's
    // render (stored as members); zones are static so they're still valid.
    {
        float your_hand_cy = fy + fh * 0.92f;
        float opp_hand_cy  = fy + fh * 0.06f;
        float hand_cx      = fx + fw * 0.5f;
        // How long the materials of an Xyz summon get to fly to the zone and
        // stack before the host leaves the Extra Deck (EdoPro plays ~10+10
        // frames; ours is paced a touch slower to match the club's cinematic
        // animation timing).
        const float kXyzMatLead = 0.30f / settings::CardSpeedScale();
        auto spawn_field_arrival = [&](int pl, uint32_t newid, uint32_t oldid,
                                       float ex, float ey, bool face_up, bool defense,
                                       uint8_t dst_loc, uint32_t dst_seq) {
            if (!zones_primed_) return;
            if (newid == 0 || newid == oldid) return;
            if (ex == 0 && ey == 0) return;
            // A NEW host landing in a monster zone/EMZ starts a fresh material
            // stack: drop the zone's overlay snapshot so its materials are seen
            // as new and fly in — even if one shares a passcode with a material
            // an earlier host held in this same zone.
            if (dst_loc == 0x04) {
                uint32_t ozkey = ((uint32_t)pl << 16) |
                                 (((uint32_t)dst_loc & 0xFF) << 8) |
                                 (dst_seq & 0xFFu);
                overlay_prev_.erase(ozkey);
            }
            MoveAnim m;
            m.id = newid;
            // Default start: the hand center. If the engine tells us where this
            // card came from, source from that EXACT zone (the specific hand slot,
            // board zone, or pile) via zone_src — keyed on the move's from_seq, so
            // a duplicate-named card no longer flies in from the wrong copy. Query
            // the move by the DESTINATION location (dst_loc) so spell/pendulum
            // arrivals (loc 0x08) resolve too, not just monsters.
            float sx = hand_cx, sy = (pl == me) ? your_hand_cy : opp_hand_cy;
            engine::MoveRecord mr;
            bool got_mr = engine::FindRecentMove(newid, dst_loc, mr) && mr.to_con == pl;
            if (got_mr) {
                float zx, zy;
                if (zone_src(mr.from_con, mr.from_loc, mr.from_seq, zx, zy)) { sx = zx; sy = zy; }
            }
            // ── Tokens materialise in the zone ────────────────────────────
            // A token is CREATED in the zone, not moved into it: the engine has
            // no move record for it, so zone_src resolves nothing and `sx/sy`
            // are still sitting at the hand-centre default above — which is why
            // tokens used to fly out of a hand they were never in.
            //
            // The live type is read from the zone that just received it, because
            // most token passcodes are not in the local card DB at all; the DB
            // lookup is the fallback for the ones that are. Both are consulted
            // because on the very first frame the core's field query may not have
            // refreshed cur_type yet.
            bool is_token = false;
            if (dst_loc == 0x04) {
                const Board& tb = st.players[pl];
                const CardInst* occ = nullptr;
                if      (dst_seq < 5)                    occ = &tb.monster[dst_seq];
                else if (dst_seq == 5 || dst_seq == 6)   occ = &tb.extra_mon[dst_seq - 5];
                uint32_t ttype = (occ && occ->cur_type) ? occ->cur_type : 0u;
                if (!ttype) { const Card* tcd = card_db::Find(newid); if (tcd) ttype = tcd->type_raw; }
                is_token = (ttype & TYPE_TOKEN) != 0;
            }
            if (is_token) {
                sx = ex; sy = ey;       // born here; no travel
                m.pop = true;
            }

            m.sx = sx; m.sy = sy;
            m.ex = ex; m.ey = ey;
            m.w = cw; m.h = ch;
            // ── Flight time onto the field ────────────────────────────────
            // Every card that lands in a zone uses this: normal summons, special
            // summons, sets, and spell/trap placement all arrive through
            // spawn_field_arrival.
            //
            // Down from 0.78s. The cue fires when the move is announced and the
            // card was still gliding when the sound had finished, so the landing
            // read as lagging behind its own effect — most obvious on a set,
            // where the sound is a short snap with nothing to cover a long
            // travel. 100ms off closes the gap without making the motion feel
            // hurried; the ease-out still does most of its slowing in the last
            // third, so the card settles rather than stopping dead.
            m.t = 0.0f; m.dur = CardFlightDur(m.sx, m.sy, m.ex, m.ey, fh);
            // A Set's cue is a short snap with no tail to cover a long glide, so
            // face-down placements run a touch quicker still.
            if (!face_up) m.dur *= 0.90f;
            // The pop covers no distance, so it wants roughly half the time — long
            // enough to read as an arrival, short enough that it doesn't hold the
            // zone empty while nothing appears to be happening.
            if (m.pop) {
                m.dur = 0.62f / settings::CardSpeedScale();   // smoke, then the card fills in
                sfx::Play(sfx::Id::TokenSummon);
            }
            // ── Xyz summon sequencing (EdoPro order) ──────────────────────────
            // A host arriving FROM the Extra Deck with materials already attached
            // waits while those materials fly to the zone and stack; only then
            // does it leave the Extra Deck and land on top of the stack. The
            // negative start time delays it (draw + advance both respect t < 0),
            // and the zone suppression treats a delayed anim as in-flight, so the
            // zone stays clear while the stack builds beneath it.
            if (dst_loc == 0x04 && got_mr && (mr.from_loc & 0x7F) == 0x40) {
                const std::vector<uint32_t>* ov = nullptr;
                const Board& hb = st.players[pl];
                if (dst_seq < 5)                          ov = &hb.monster[dst_seq].overlays;
                else if (dst_seq == 5 || dst_seq == 6)    ov = &hb.extra_mon[dst_seq - 5].overlays;
                if (ov && !ov->empty())
                    m.t = -(settings::CardAnimOn(settings::CardAnim::Material) ? dfx::OrbsTime((int)ov->size()) : kXyzMatLead);
            }
            // Summoned with materials: it waits for the last of their orbs to land.
            if (dst_loc == 0x04 && !m.pop)
                m.t = std::min(m.t, -std::min(dfx::OrbsLeft(), 0.60f / settings::CardSpeedScale()));
            m.face_up = face_up;
            m.defense = defense;
            m.flip180 = (pl != me);  // opponent's cards animate facing away
            m.dst_loc = dst_loc; m.dst_seq = dst_seq; m.dst_con = (uint8_t)pl;
            move_anims_.push_back(m);
        };
        // ── A Set-card shuffle is a RE-LABEL, not an arrival ─────────────────
        // MSG_SHUFFLE_SET_CARD permutes WHICH face-down zone holds which Set card,
        // so the core can't be read for "this one was Set first". Nothing moves.
        // But arrivals below are detected by diffing each zone's passcode against
        // last frame's, and a permutation changes those passcodes — so every
        // re-labelled zone read as "a new card appeared here" and spawned a fly-in.
        // spawn_field_arrival sources that flight from FindRecentMove, and for
        // cards Set out of the Deck the most recent move IS the deck: "i set 3
        // cards due to an effect ... the cards visually teleport to the deck and
        // back to their field positions for a frame or 2."
        //
        // The fix cannot be "suppress every arrival on a shuffle frame", because
        // the shuffle lands in the SAME engine batch as the moves that Set the
        // cards, so the genuinely-new cards are arriving on this frame too and
        // they SHOULD fly in. What distinguishes them is simple: a re-labelled
        // card was already somewhere in this row a frame ago; a newly-Set one was
        // not. So walk the row and, for each zone whose current card can be
        // matched against an unconsumed entry of the PREVIOUS row, adopt it into
        // prev_ — which makes the diff below see no change for that zone and skip
        // it. Zones holding a card that was not in the row keep their old prev and
        // animate exactly as before.
        //
        // Matching CONSUMES the entry (the `used` flags), so two Set copies of one
        // card are handled correctly: the first zone claims the old copy and goes
        // quiet, the second finds nothing left to claim and flies in properly.
        for (int pl = 0; pl < 2; ++pl) {
            const uint32_t sg = engine::SetShuffleGen(pl);
            if (sg == set_shuf_gen_[pl]) continue;
            set_shuf_gen_[pl] = sg;
            if (!zones_primed_) continue;      // nothing to compare against yet
            const auto& bp = st.players[pl];
            auto relabel = [](uint32_t* prev, const CardInst* now) {
                uint32_t old_ids[5];
                for (int k = 0; k < 5; ++k) old_ids[k] = prev[k];
                bool used[5] = { false, false, false, false, false };
                for (int i = 0; i < 5; ++i) {
                    const uint32_t id = now[i].id;
                    if (id == 0) continue;
                    bool matched = false;
                    for (int k = 0; k < 5; ++k) {
                        if (used[k] || old_ids[k] != id) continue;
                        used[k] = true;
                        prev[i]  = id;         // already on the field — no arrival
                        matched  = true;
                        break;
                    }
                    // No unconsumed copy left: this card was NOT in the row a frame
                    // ago, so it genuinely arrived and must fly in. Say so
                    // explicitly rather than leaving prev[i] alone, because leaving
                    // it alone is only safe while prev[i] happens to differ from
                    // the new passcode — and with two copies of a card already Set
                    // it does not. Set two copies of a trap, then Set a third:
                    //
                    //   prev {0,A,A,0,0} -> now {A,A,A,0,0}
                    //
                    // zone 0 claims old[1], zone 1 claims old[2], zone 2 finds
                    // nothing left — and its stale prev is ALREADY A, so the diff
                    // below saw no change and the third copy never animated at all.
                    // Zeroing makes "did not match" mean what it says.
                    if (!matched) prev[i] = 0;
                }
            };
            // Both rows, because the message can name either and the screen is not
            // told which. Running it over a row that did not shuffle is harmless:
            // every zone matches itself in place and prev_ is rewritten to the
            // value it already held.
            relabel(prev_spell_[pl], bp.spell);
            relabel(prev_mon_[pl],   bp.monster);
        }

        for (int pl = 0; pl < 2; ++pl) {
            auto& bp = st.players[pl];
            for (int i = 0; i < 5; ++i) {
                bool mon_def = bp.monster[i].defense;
                spawn_field_arrival(pl, bp.monster[i].id, prev_mon_[pl][i],
                                    mon_cx_[pl][i], mon_cy_[pl][i],
                                    bp.monster[i].face_up, mon_def, 0x04, (uint32_t)i);
                prev_mon_[pl][i] = bp.monster[i].id;
                spawn_field_arrival(pl, bp.spell[i].id, prev_spell_[pl][i],
                                    spell_cx_[pl][i], spell_cy_[pl][i],
                                    bp.spell[i].face_up, false, 0x08, (uint32_t)i);
                prev_spell_[pl][i] = bp.spell[i].id;
            }
            spawn_field_arrival(pl, bp.field.id, prev_field_[pl],
                                field_cx_[pl], field_cy_[pl], bp.field.face_up, false, 0x08, 5u);
            prev_field_[pl] = bp.field.id;

            // Pendulum zones (seq 6 = left, seq 7 = right) render in S/T slots 0/4,
            // so they fly in to those slot centers. A scale placed from the hand
            // animates like any other set.
            spawn_field_arrival(pl, bp.pzone[0].id, prev_pzone_[pl][0],
                                spell_cx_[pl][0], spell_cy_[pl][0], bp.pzone[0].face_up, false, 0x08, 6u);
            prev_pzone_[pl][0] = bp.pzone[0].id;
            spawn_field_arrival(pl, bp.pzone[1].id, prev_pzone_[pl][1],
                                spell_cx_[pl][4], spell_cy_[pl][4], bp.pzone[1].face_up, false, 0x08, 7u);
            prev_pzone_[pl][1] = bp.pzone[1].id;

            // Extra Monster Zones (seq 5/6). The two EMZ are shared: your slot s
            // sits at physical EMZ position s, but the opponent's slot s is mirrored
            // to physical position 1-s (matching emzCell's render). dst_seq stays
            // the controller's own 5+s so it matches the cell's suppression key.
            for (int s = 0; s < 2; ++s) {
                int phys = (pl == me) ? s : (1 - s);
                spawn_field_arrival(pl, bp.extra_mon[s].id, prev_emz_[pl][s],
                                    emz_cx_[0][phys], emz_cy_[0][phys],
                                    bp.extra_mon[s].face_up, bp.extra_mon[s].defense,
                                    0x04, (uint32_t)(5 + s));
                prev_emz_[pl][s] = bp.extra_mon[s].id;
            }
        }

        // ── Cards arriving in the GRAVEYARD → fly-to-GY animation ─────────────
        // Spawned HERE, before any pile is drawn, so the pile's in-flight check
        // suppresses the static top on the SAME frame the card arrives. (When this
        // ran after the pile render, the pile drew the card for one frame first —
        // the visible "copy" that then got re-flown in.) Sources and pile centres
        // are last-frame members; zones are static so they're still valid.
        // Generic for every pile (GY / banished / deck / Extra Deck): a card that
        // newly appears in the pile flies in from where it left (its last on-screen
        // spot, else the field zone the engine reports, else the hand).
        auto spawn_pile_moves = [&](int player, int kind, const std::vector<CardInst>& pile,
                                    int& seen, float px, float py, uint8_t dest_loc,
                                    bool face_up, float from_cx, float from_cy) {
            int n = (int)pile.size();
            auto spawn_one = [&](int idx, bool force_under) {
                if (!zones_primed_ || px == 0) return;       // pile centre not known yet
                if (idx < 0 || idx >= n) return;
                MoveAnim m;
                m.id = pile[idx].id;
                float sx = from_cx, sy = from_cy;   // fallback: hand center
                // Prefer the engine's exact "from" zone (controller+location+seq).
                // This is what fixes the duplicate-name bug: LastCardPos matched by
                // passcode and handed back whichever copy rendered first, so a card
                // sent to a pile flew out of the WRONG copy. zone_src uses the move
                // record's from_seq to pin the real origin (incl. the exact hand slot).
                bool got = false;
                bool from_zone = false;   // the source above is a real board zone
                engine::MoveRecord mr;
                if (engine::FindRecentMove(pile[idx].id, dest_loc, mr) && mr.to_con == player) {
                    float zx, zy;
                    if (zone_src(mr.from_con, mr.from_loc, mr.from_seq, zx, zy)) {
                        sx = zx; sy = zy; from_zone = true;
                        // A detached Xyz/overlay material was drawn peeking out
                        // from under its host, not at the zone's centre. Launch
                        // it from where it was actually sitting (when that spot
                        // is plausibly this stack) so it doesn't hop to the
                        // centre on the first frame of the flight.
                        if (mr.from_loc & 0x80) {
                            ImVec2 lp;
                            if (LastCardPos(pile[idx].id, lp) &&
                                std::fabs(lp.x - zx) < cw * 0.9f &&
                                std::fabs(lp.y - zy) < ch * 0.9f) { sx = lp.x; sy = lp.y; }
                        }
                    }
                    got = true;
                }
                // For the DECK, only animate cards the engine confirms moved there: a
                // bottom insert shifts every index up, and we must NOT fly cards that
                // merely shifted. Other piles still fall back to a last-known spot.
                if (dest_loc == 0x01 && !got) return;
                if (!got) {
                    ImVec2 lp;
                    if (LastCardPos(pile[idx].id, lp)) { sx = lp.x; sy = lp.y; }
                }
                m.sx = sx; m.sy = sy;
                m.ex = px; m.ey = py;
                m.w = cw; m.h = ch;
                m.t = 0.0f; m.dur = CardFlightDur(sx, sy, px, py, fh);
                // ── Destroyed by battle: crack it in place first ──────────────
                // A monster that just lost a battle shouldn't blink out of its
                // zone. Leave a ghost of it standing there to grey out and
                // shatter, and hold this card's flight to the graveyard until
                // that's done. A NEGATIVE start time is the existing "launch
                // later" idiom (see the Xyz-material lead above) and every
                // consumer already understands it: draw_one_move skips the card
                // while t < 0, the destination pile keeps suppressing the static
                // copy for the whole wait (its test is t < dur, which a negative
                // t satisfies), and the zone-arrival path even reads the wait
                // back out as host_wait.
                //
                // Gated on the GRAVEYARD specifically. A battle-destroyed monster
                // lands there unless something redirects it — banish-instead
                // effects, a Fusion recalled to the Extra Deck — and in those
                // cases the same reason bits ride along to a pile whose own
                // arrival animation is better left alone. Gated on a MONSTER ZONE
                // source too, since REASON_BATTLE is also set on damage-step
                // destructions of things that were never sitting on the board.
                // A destroyed Pendulum Monster goes to the Extra Deck instead, and
                // breaks or burns on the way there like any other.
                const bool to_grave = dest_loc == 0x10 || (dest_loc == 0x40 && (mr.reason & 0x1u));
                if (to_grave && from_zone &&
                    (mr.reason & 0x1u) && (mr.reason & 0x20u) &&
                    (mr.from_loc & 0x7F) == 0x04) {
                    if (settings::CardAnimOn(settings::CardAnim::BattleBreak)) {
                    CardCrack ck;
                    ck.code = pile[idx].id;
                    ck.cx = sx; ck.cy = sy;
                    ck.w = cw;  ck.h = ch;
                    ck.t = 0.0f;
                    // How it was sitting a frame ago, straight off the move record
                    // — the zone itself is already empty, so there's nothing left
                    // on the board to read it from. 0x4/0x8 are the two DEFENSE
                    // positions, 0x2/0x8 the two FACE-DOWN ones.
                    ck.defense = (mr.from_pos & 0x0Cu) != 0;
                    ck.face_up = (mr.from_pos & 0x0Au) == 0;
                    ck.flip180 = (player != me);
                    ck.tx = px; ck.ty = py;
                    card_cracks_.push_back(ck);
                    // It broke: its pieces travel, not the whole card again.
                    m.ghost = true;
                    m.t   = -(kCardCrackDur * 0.62f + 0.42f / settings::CardSpeedScale());
                    m.dur = 0.001f;
                    }
                }
                // ── Every other way off the board ─────────────────────────────
                // Destroyed, the card burns away and its ash drifts to the pile;
                // banished, it scatters into the tear; only sent there (a resolved
                // Spell, a cost, a material), it dims and is carried over whole. Cards that were never in plain sight (milled or
                // banished off a Deck, detached materials) keep the plain flight.
                // Used as material, it goes as an orb, to whichever pile that is.
                else if ((to_grave || dest_loc == 0x20 || (mr.reason & 0x9u) == 0x8u) && from_zone &&
                         !(mr.from_loc & 0x80)) {
                    const uint8_t fl = (uint8_t)(mr.from_loc & 0x7F);
                    const bool on_board = (fl == 0x04 || fl == 0x08);
                    const bool in_hand  = (fl == 0x02);
                    const bool mat  = (mr.reason & 0x9u) == 0x8u;      // MATERIAL, and not destroyed
                    const bool sent = !mat && dest_loc != 0x20 && !((on_board || in_hand) && (mr.reason & 0x1u));
                    const dfx::Exit how = (dest_loc == 0x20) ? dfx::Exit::Banish : dfx::Exit::Fire;
                    const bool plays = settings::CardAnimOn(mat                        ? settings::CardAnim::Material
                                                          : sent                       ? settings::CardAnim::ToGrave
                                                          : how == dfx::Exit::Banish ? settings::CardAnim::Banish
                                                                                     : settings::CardAnim::EffectBurn);
                    if (plays && (on_board || in_hand || mat || ((fl == 0x10 || fl == 0x20) && fl != dest_loc))) {
                        const bool fdown = (on_board && (mr.from_pos & 0x0Au) != 0) ||
                                           (dest_loc == 0x20 && !pile[idx].face_up);
                        const bool side  = (fl == 0x04) && (mr.from_pos & 0x0Cu) != 0;
                        const bool mine  = ((mr.from_con & 1) == me);
                        const bool p3    = settings::Is3DPerspective();
                        float gw = cw, gh = ch, gdy = 0.0f;
                        if (in_hand) {
                            if (p3) { gw *= mine ? 1.3794f : 0.935f; gh *= mine ? 1.3794f : 0.935f; }
                            gdy = (mine ? -0.42f : 0.42f) * gh;      // tossed toward the board
                        }
                        ImVec2 q[4];
                        standing_quad(sx, sy, gw, gh, !in_hand, pile[idx].id, fdown, side, q);

                        if (mat) {
                            m.ghost = true;
                            m.t   = -dfx::MaterialOrb(dfx::OrbFor(mr.reason), pile[idx].id, !fdown, !mine, q, px, py);
                            m.dur = 0.001f;
                        } else if (sent) {
                            m.sent = true; m.from_side = side; m.from_back = fdown;
                            if (on_board) {
                                dfx::Spent(q);
                                m.hold_at_src = true;
                                m.wait = 0.13f / settings::CardSpeedScale();
                                m.t = -m.wait;
                            }
                        } else {
                            dfx::CardExit(how, pile[idx].id, !fdown, !mine, q, px, py, 0.0f, gdy);
                            m.ghost = true;
                            m.t   = -dfx::CardExitHold(how);
                            m.dur = 0.001f;
                        }
                    }
                }
                m.face_up = face_up;   // GY/banish show art in flight; deck/extra show the back
                // A card banished FACE-DOWN lands as a back, so it must travel as
                // one: flying it face-up showed art for the whole trip and then
                // an anonymous back — a flight/landing mismatch that also leaked
                // the opponent's face-down banishes.
                if (dest_loc == 0x20 && !pile[idx].face_up) m.face_up = false;
                m.flip180 = (player != me);  // opponent's cards animate facing away
                m.dst_loc = dest_loc; m.dst_seq = 0xFFFFu; m.dst_con = (uint8_t)player;
                // Deck BOTTOM (movetodeckbottom / sortdeckbottom) tucks under the
                // stack — the core reports the bottom of the deck as sequence 0 (the
                // drawable top is the BACK of the pile). Everything else lands on top.
                m.under = force_under || (dest_loc == 0x01 && got && mr.to_seq == 0);
                // Heard as a return: not a Pendulum destroyed or used up into the Extra Deck.
                m.returned = got && !m.ghost && (dest_loc == 0x01 || (dest_loc == 0x40 && (mr.reason & 0x9u) == 0));
                move_anims_.push_back(m);
            };
            // Detect NEWCOMERS by content: multiset-diff this frame's IDs against
            // last frame's snapshot. A pure count (the old scheme) missed any burst
            // that removed one card and added another in the same frame — the
            // newcomer teleported in with no animation, and a reorder/shuffle could
            // even fly cards that never moved. Scanned from the TOP (back) so a
            // duplicated passcode biases to the newest copy.
            auto& prev_ids = pile_prev_ids_[player][kind];
            if (zones_primed_) {
                std::unordered_map<uint32_t,int> have;
                for (uint32_t id : prev_ids) ++have[id];
                for (int i = n - 1; i >= 0; --i) {
                    auto it = have.find(pile[i].id);
                    if (it != have.end() && it->second > 0) { --it->second; continue; }
                    spawn_one(i, false);   // not accounted for last frame → it's new
                }
            }
            prev_ids.resize((size_t)n);
            for (int i = 0; i < n; ++i) prev_ids[(size_t)i] = pile[i].id;
            seen = n;
        };
        for (int pl = 0; pl < 2; ++pl) {
            if (pl == foe && st.no_opponent) break;
            Board&  bd  = st.players[pl];
            float   hcy = (pl == me) ? your_hand_cy : opp_hand_cy;
            // dest-location codes: GY 0x10, banished 0x20, deck 0x01, Extra 0x40.
            spawn_pile_moves(pl, 0, bd.grave,  seen_grave_[pl],  gy_pile_x_[pl],     gy_pile_y_[pl],     0x10, true,  hand_cx, hcy);
            spawn_pile_moves(pl, 1, bd.banish, seen_banish_[pl], banish_pile_x_[pl], banish_pile_y_[pl], 0x20, true,  hand_cx, hcy);
            spawn_pile_moves(pl, 2, bd.deck,   seen_deck_[pl],   deck_pile_x_[pl],   deck_pile_y_[pl],   0x01, false, hand_cx, hcy);
            spawn_pile_moves(pl, 3, bd.extra,  seen_extra_[pl],  extra_pile_x_[pl],  extra_pile_y_[pl],  0x40, true,  hand_cx, hcy);   // face-up so you see what returns
        }

        zones_primed_ = true;
    }

    // Advance & retire the fly-in animations BEFORE any static card is drawn. The
    // per-cell and per-pile suppression below checks `t < dur` to hide the card a
    // fly-in is carrying. Previously the advance/erase ran AFTER all the static
    // draws, so on the exact frame an animation crossed its duration the cell
    // suppressed the card (its old t was still < dur), the anim was then erased,
    // and the fly-in render skipped it — leaving that card invisible for one frame
    // (a visible blink at the end of every landing). Advancing first means the
    // suppression sees the finished animation gone and lets the static card render
    // with no gap. (Uses its own clamped dt; the shared `dt` lower down is defined
    // after the static draws and still drives draws_anims_ and the chain rings.)
    {
        float adt = ImGui::GetIO().DeltaTime;
        if (adt > 0.1f) adt = 0.1f;   // clamp big hitches (e.g. first frame)
        if (g_entry_hold) adt = 0.0f; // covered: hold every fly-in at its start
        static float s_pile_cue[3] = { 9.0f, 9.0f, 9.0f };   // since the Graveyard's, the banished pile's, the Deck's
        for (float& q : s_pile_cue) q += adt;
        for (auto& m : move_anims_) {
            const bool was_flying = m.t < m.dur;
            m.t += adt;
            // The Graveyard, the banished pile and the Deck are heard taking cards in. Cards that go
            // together share one: anything due within half a second of the last is its group.
            const int   cue   = m.dst_loc == 0x10 ? 0 : m.dst_loc == 0x20 ? 1 : m.returned ? 2 : -1;
            const float swell = cue == 0 ? sfx::kGraveCueSwell : cue == 1 ? sfx::kBanishCueSwell : sfx::kReturnCueSwell;
            if (cue >= 0 && !m.heard && adt > 0.0f && m.dur - m.t <= swell) {
                m.heard = true;
                float& since = s_pile_cue[cue];
                if (since >= 0.5f) {
                    since = 0.0f;
                    if (cue == 2) sfx::PlayReturnCue();
                    else          sfx::PlayPileCue(cue == 1);
                }
            }
            // Touched down this frame → leave a landing pulse. Tokens have their
            // own pop, deck-bottom tucks land out of sight, and materials land
            // underneath a host, so those three stay quiet.
            if (was_flying && m.t >= m.dur && !m.pop && !m.under && !(m.dst_loc & 0x80)) {
                const uint8_t dl7 = (uint8_t)(m.dst_loc & 0x7F);
                int kind = 0;
                if (dl7 == 0x04)      kind = m.face_up ? 2 : 1;
                else if (dl7 == 0x08) kind = 1;
                g_land_fx.push_back(LandFx{ m.ex, m.ey, m.w, m.h, 0.0f, m.defense, kind });
                // ── Weight ───────────────────────────────────────────────────
                // A Level 1 settles, a Level 12 hits. Rank counts as Level, a
                // Link Rating as twice that. Level 8 and up also knocks the board.
                float power = 0.35f;
                const bool heavy_on = settings::CardAnimOn(settings::CardAnim::Landing);
                if (kind == 2 && heavy_on) {
                    int lv = 4;
                    if (const Card* lc = card_db::Find(m.id)) {
                        lv = (int)(lc->level & 0xFF);
                        if (lc->type_raw & TYPE_LINK) lv *= 2;
                    }
                    power = std::clamp((float)(lv - 1) / 10.0f, 0.0f, 1.0f);
                    if (lv >= 8)
                        dfx::Jolt(S(2.4f) + S(0.75f) * (float)std::min(lv - 8, 4), 0.12f, 1.0f);
                }
                dfx::LandPuff(m.ex, m.ey, m.w, m.h, m.defense, heavy_on ? kind : std::min(kind, 1), power);   // dust / sparks off its edges
                // A card put back in the Deck nudges the stack it lands on.
                if (dl7 == 0x01 && settings::CardAnimOn(settings::CardAnim::ReturnHome)) g_deck_bump[m.dst_con & 1] = 0.0f;
            }
        }
        // A landing is seen, not heard. The synthesised tap (set cards, spells,
        // traps) and thump (a monster landing face-up) are both gone: Aimer, "it
        // is horrible and i want it gone", then "i need it gone from the game".
        // The summon / set cues the engine's messages play are the only sound.
        // Advance / retire the in-zone flips on the same clock.
        for (auto& ff : g_face_flips) ff.t += adt;
        g_face_flips.erase(std::remove_if(g_face_flips.begin(), g_face_flips.end(),
            [](const FaceFlip& ff){ return ff.t >= kFaceFlipDur; }), g_face_flips.end());
        // ...and the position turns.
        for (auto& ptn : g_pos_turns) ptn.t += adt;
        g_pos_turns.erase(std::remove_if(g_pos_turns.begin(), g_pos_turns.end(),
            [](const FaceFlip& ptn){ return ptn.t >= kPosTurnDur; }), g_pos_turns.end());
        move_anims_.erase(std::remove_if(move_anims_.begin(), move_anims_.end(),
            [](const MoveAnim& m){ return m.t >= m.dur; }), move_anims_.end());
    }
    // ── Mat-based field ───────────────────────────────────────────────────────
    // The mat is scaled so a ZONE equals a HAND CARD — NOT letterboxed into the
    // board area. It therefore comes out TALLER than the gap between the hand
    // bands, and that's deliberate: the mat reserves ~7.4% of its height above the
    // first zone row, so only that decorative margin slides behind the hands while
    // the rows themselves still clear the hand cards. Every zone on the v3 mat is
    // 158×234, which is what lets cards be one standard size everywhere.
    // ── Duel View: choose the mat art + its projection ────────────────────────
    // "3D Perspective" swaps in a PRE-WARPED field PNG (the tilt is baked into the
    // pixels) and maps every flat zone position through a homography fitted to that
    // art's printed slots — so cards, piles, gems, borders, hovers and clicks all
    // land on the slots. "Top Down" is the untouched flat field. projPt is the ONE
    // place that knows which mode we're in; zoneRect and the draw helpers just call
    // it.
    const bool persp3d = settings::Is3DPerspective();
    // Keep the completed log before clearing it — see g_zc_prev.
    if (g_zn > 0) {
        std::memcpy(g_zc_prev, g_zc, sizeof(ImVec2) * (size_t)g_zn);
        std::memcpy(g_zs_prev, g_zs, sizeof(ImVec2) * (size_t)g_zn);
        std::memcpy(g_zq_prev, g_zq, sizeof(ImVec2) * 4 * (size_t)g_zn);
        g_zn_prev = g_zn;
    }
    g_zn = 0;   // reset this frame's zone-size log (filled as each zone is drawn)
    g_cudn = 0; // and this frame's close-up queue (filled by `cell`, flushed later)
    g_scale_gems = 0;
    g_acun = 0; // …and the icons that must be re-laid on top of those close-ups

    // ── Shuffle animations: start / advance ──────────────────────────────────
    // Both clocks are driven off an engine counter rather than a one-shot event,
    // so a frame that never rendered (mid-transition, window hidden) resyncs
    // silently on its next pass instead of firing a stale animation minutes late.
    //
    // NOTHING is reordered here. By the time the counter moves, the engine has
    // already rebuilt hand[] / the deck in the core's new order — these clocks
    // only change where cards are DRAWN, so the sequence numbers the engine
    // addresses cards by are untouched. That is the whole safety argument for
    // animating a shuffle at all.
    {
        // Clamped, and frozen behind the entry curtain — the same two rules every
        // other animation clock here follows. Unclamped, a single frame hitch
        // longer than the animation (texture streaming on the first frames of a
        // duel will do it) advances the clock from 0 straight past the end in one
        // step: the sound fires and the picture never appears. Frozen, because a
        // shuffle that happens while the screen is still black would otherwise
        // burn down unseen and arrive as silence.
        float sdt = ImGui::GetIO().DeltaTime;
        if (sdt > 0.1f) sdt = 0.1f;
        if (g_entry_hold) sdt = 0.0f;

        // At most one shuffle cue per frame, and none at all if a DECK shuffle
        // also landed this frame — the engine already cues that one itself
        // (MSG_SHUFFLE_DECK), and a search fires deck-then-hand within a frame of
        // each other, which stacked two copies of the same chunk at double volume.
        bool deck_started = false, want_hand_sfx = false;
        for (int p = 0; p < 2; ++p) {
            const uint32_t dg = engine::DeckShuffleGen(p);
            if (dg != deck_shuf_gen_[p]) {
                deck_shuf_gen_[p] = dg;
                if (!g_entry_hold) { deck_shuf_t_[p] = 0.0f; deck_started = true; }
            }
            const uint32_t hg = engine::HandShuffleGen(p);
            if (hg != hand_shuf_gen_[p]) {
                // Latched OUTSIDE the curtain test on purpose: a shuffle that
                // happened while hidden is swallowed, not deferred to whenever the
                // screen next draws.
                hand_shuf_gen_[p] = hg;
                if (!g_entry_hold) { hand_shuf_t_[p] = 0.0f; want_hand_sfx = true; }
            }
            if (p == 0 && g_dev_force_hand_shuffle) { g_dev_force_hand_shuffle = false; hand_shuf_t_[0] = 0.0f; hand_shuf_t_[1] = 0.0f; }   // dev screenshot harness
            if (hand_shuf_t_[p] >= 0.0f) {
                hand_shuf_t_[p] += sdt;
                if (hand_shuf_t_[p] > kHandShufDur) hand_shuf_t_[p] = -1.0f;
            }
            if (deck_shuf_t_[p] >= 0.0f) {
                deck_shuf_t_[p] += sdt;
                if (deck_shuf_t_[p] > kDeckShufDur) deck_shuf_t_[p] = -1.0f;
            }
        }
        // The sound belongs with the picture: the engine deliberately stays silent
        // on MSG_SHUFFLE_HAND, but now that there IS a visible shuffle a silent one
        // reads as a glitch. See the note in duel_engine.cpp — this same message
        // also fires on every hand REVEAL, so this cue is not purely deliberate
        // shuffles, and that is a known trade rather than an oversight.
        if (want_hand_sfx && !deck_started) sfx::Play(sfx::Id::Shuffle);
    }

    const float MAT_W = MAT_W_, MAT_H = MAT_H_;
    float avail_w = fw, avail_h = board_bot - board_top;
    float mat_w, mat_h;
    if (persp3d) {
        // The 3D field art is wider (its perspective spreads the near edge), so it
        // carries its OWN aspect ratio — fit the whole image into the board area.
        const float ar3d = 2766.0f / 1543.0f;   // 3D_duel_field_blank.png
        mat_w = avail_w; mat_h = mat_w / ar3d;
        if (mat_h > avail_h) { mat_h = avail_h; mat_w = mat_h * ar3d; }
        mat_w *= 1.38f; mat_h *= 1.38f;   // grow from center (20% then a further 15%)
        // Cap growth so the side piles stay on-screen. The pile slots sit at image-
        // normalized x ~0.10..0.90, so the mat can run a little past the field width
        // before a pile reaches the edge; 1.20x the field width keeps them clear
        // while still letting the +15% take effect.
        float wcap = avail_w * 1.20f;
        if (mat_w > wcap) { float k = wcap / mat_w; mat_w *= k; mat_h *= k; }
    } else {
        const float mat_ar = MAT_W / MAT_H;
        mat_h = FILL_ * hand_h / ZNH_;           // zone height == hand card height
        mat_w = mat_h * mat_ar;
        // Very narrow windows: never let the mat exceed the board width.
        if (mat_w > avail_w) { mat_w = avail_w; mat_h = mat_w / mat_ar; }
    }
    float mat_x = fx + (avail_w - mat_w) * 0.5f;
    float mat_y = board_top + (avail_h - mat_h) * 0.5f;
    if (persp3d) mat_y += S(5.0f);   // nudge the whole 3D mat (zones, piles, phase row) down 5px; hands unaffected

    // ── Keep the zone rows clear of the hand bands ────────────────────────────
    // The hand bands and the mat are sized by two INDEPENDENT rules — the bands
    // by a pure fraction of the field (hand_h = fh * 0.14) plus an S()-scaled
    // offset, the mat by "grow until a zone matches a hand card" (flat) or "fit
    // the art, then scale it 1.38x" (3D). Nothing ever compared the two, so the
    // clearance between the opponent's Spell/Trap row and the underside of their
    // hand was whatever those two rules happened to produce. That is fine at the
    // aspect ratio the layout was tuned at and degrades as the window gets
    // shorter, because the fraction-based term shrinks with the window while the
    // S() term shrinks with the UI scale and the 3D width cap (avail_w * 1.20)
    // stops binding once the field gets relatively taller. At 1920x1002 in 3D the
    // mat is no longer capped, so it stays proportionally taller, centring pushes
    // the opponent's rows UP, and the hand ends up sitting ON the zones.
    //
    // So make the mat a consumer of the bands instead of a parallel computation:
    // work out where the hand cards actually end, and if the outermost zone rows
    // would cross them, scale the mat down (about the board centre) until they
    // don't, then slide it into the allowed window. Both steps are no-ops
    // whenever the existing clearance is already sufficient, so a window that
    // never had this problem renders byte-identically to before.
    {
        // Normalized top edge of the opponent's Spell/Trap row and bottom edge of
        // yours — the outermost rows that hold cards. Taken from the printed slot
        // table (kSlots) in 3D and from the flat row constants in top-down. The
        // side PILE columns sit slightly further out still, but they are also far
        // enough left/right that only a very wide hand reaches them, and clamping
        // to them would shrink the mat on windows where nothing is actually wrong.
        const float n_top = persp3d ? 0.07840f : 0.1099f;
        const float n_bot = persp3d ? 0.84381f : (0.7444f + ZNH_);

        // Where the hand cards really are. draw_hand centres a card of height
        // ch*hscale inside its band, and in 3D your own hand is scaled UP past the
        // band height, so its cards stick out above the band — hence the explicit
        // per-side scale rather than just using hand_h.
        const float opp_hs = persp3d ? 0.935f  : 1.0f;
        const float you_hs = persp3d ? 1.3794f : 1.0f;
        const float opp_bot = (fy - S(4.0f)) + (hand_h + ch * opp_hs) * 0.5f;
        const float you_top = (fy + fh - hand_h - S(3.0f)) + (hand_h - ch * you_hs) * 0.5f;

        const float clear = S(5.0f);          // breathing room, both sides
        const float lo = opp_bot + clear;     // lowest y the top row may start at
        const float hi = you_top - clear;     // highest y the bottom row may end at

        const float span = (n_bot - n_top) * mat_h;
        if (span > 0.0f && hi > lo) {
            if (span > hi - lo) {             // too tall to fit: shrink about centre
                float k = (hi - lo) / span;
                mat_w *= k; mat_h *= k;
                mat_x = fx + (avail_w - mat_w) * 0.5f;
                mat_y = board_top + (avail_h - mat_h) * 0.5f;
                if (persp3d) mat_y += S(5.0f);
            }
            // Now it fits; slide it so both rows land inside [lo, hi]. At most one
            // of these can be true once the shrink above has run.
            if (mat_y + n_top * mat_h < lo)      mat_y = lo - n_top * mat_h;
            else if (mat_y + n_bot * mat_h > hi) mat_y = hi - n_bot * mat_h;
        }
    }

    matart_x_ = mat_x; matart_y_ = mat_y; matart_w_ = mat_w; matart_h_ = mat_h;

    // Homography: flat mat-normalized (nx,ny) -> 3D-field-image normalized (ax,ay),
    // fitted to the printed slots of 3D_duel_field_blank.png (row-major 3x3; RMS ~7px
    // over a 2766px-wide mat). Only used when persp3d.
    static const float kH[9] = {
        // Fitted to the CORNERS of the printed slots (not just centers), so the zone
        // quads match the artwork's slot size — the earlier center-only fit left them
        // ~50px too tall, so the hover rim ran past the slot edges.
        0.68205023f, -0.15279680f,  0.15780871f,
        0.00124839f,  0.70334064f, -0.00789193f,
       -0.00339811f, -0.30660211f,  1.00000000f
    };
    auto projPt = [&](float nx, float ny) -> ImVec2 {
        if (!persp3d) return ImVec2(mat_x + nx*mat_w, mat_y + ny*mat_h);
        float x = kH[0]*nx + kH[1]*ny + kH[2];
        float y = kH[3]*nx + kH[4]*ny + kH[5];
        float w = kH[6]*nx + kH[7]*ny + kH[8];
        float ax = (w != 0.0f) ? x / w : 0.0f;
        float ay = (w != 0.0f) ? y / w : 0.0f;
        return ImVec2(mat_x + ax*mat_w, mat_y + ay*mat_h);
    };
    {
        // 3D uses the pre-warped field art drawn FLAT (its tilt is already in the
        // pixels); Top Down uses the original blank mat.
        const char* mat_tex = persp3d ? "field/3D_duel_field_blank"
                                       : "field/duel_field_blank";
        // A copy box-filtered to the size it is drawn at, not the 2766x1543
        // original. Below ~1.6x reduction it is the original anyway (see
        // GetUIScaled); past that — a 1080p or 720p window — sampling the
        // full sheet cost 14-22% more GPU time per frame and drew the mat's
        // diagonal gold rails visibly stair-stepped, where the filtered copy
        // draws them as clean lines.
        int mw=0, mh=0;
        const int want_h = (int)(mat_h + 0.5f);
        ImTextureID mat = textures::GetUIScaled(mat_tex, want_h, &mw, &mh);
        // Copies are kept per 64px height step until the duel ends, so a
        // window dragged through several sizes would otherwise keep every
        // step's copy (3-5 MB each). Let go of the ones that can no longer be
        // drawn: GetUIScaled reuses a copy up to two steps LARGER than the one
        // asked for (and never a smaller one), so anything outside
        // [bucket, bucket + 128] is dead. Keeping that window rather than only
        // the newest step means a one-step shrink keeps drawing the reused copy
        // instead of dropping to the full sheet while a new one is built.
        {
            static std::vector<int> s_buckets[2];
            const int bucket = ((want_h + 63) / 64) * 64;
            std::vector<int>& seen = s_buckets[persp3d ? 1 : 0];
            if (std::find(seen.begin(), seen.end(), bucket) == seen.end()) seen.push_back(bucket);
            for (auto it = seen.begin(); it != seen.end(); ) {
                if (*it < bucket || *it > bucket + 128) {
                    textures::ReleaseUI((std::string(mat_tex) + "@" + std::to_string(*it)).c_str());
                    it = seen.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (mat)
            dl->AddImage(mat, ImVec2(mat_x, mat_y), ImVec2(mat_x+mat_w, mat_y+mat_h));
        else
            dl->AddRectFilled(ImVec2(mat_x,mat_y), ImVec2(mat_x+mat_w,mat_y+mat_h),
                              theme::U32(theme::HEX_DEEP), S(8.0f));
    }

    // ── The Field Spell's art over the mat ────────────────────────────────────
    // The artwork alone (textures::GetFieldArt), across the whole mat. The Field
    // Spell played last wins, whoever played it. Added as light, so the zone
    // frames printed on the mat stay readable through it, and drawn straight on
    // the mat, so everything played covers it.
    {
        const float wdt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
        const bool  mine_only = settings::FieldArtMineOnly();
        const float strength  = kFieldArt * (float)settings::FieldArtStrength() / 100.0f;
        bool landing = false;
        for (int k = 0; k < 2; ++k) {
            const int p = (k == 0) ? 1 - me : me;
            const CardInst& fc = st.players[p].field;
            uint32_t up = (fc.id != 0 && fc.face_up) ? fc.id : 0;
            for (const auto& mv : move_anims_)         // not before it has landed
                if (mv.dst_loc == 0x08 && mv.dst_seq == 5u && mv.dst_con == p && mv.t < mv.dur) {
                    up = 0;
                    if (!(mine_only && p != me)) landing = true;
                }
            if (up != g_field_up[p]) { g_field_up[p] = up; if (up) g_field_order[p] = ++g_field_count; }
        }
        int owner = -1;
        if (settings::CardAnimOn(settings::CardAnim::FieldArt))
            for (int p = 0; p < 2; ++p)
                if (g_field_up[p] && !(mine_only && p != me) && (owner < 0 || g_field_order[p] > g_field_order[owner])) owner = p;
        auto& fl = g_field_layers;
        int top = -1;
        if (landing && !fl.empty()) {
            top = (int)fl.size() - 1;      // hold what is up until the new one is down
        } else if (owner >= 0) {
            for (int i = 0; i < (int)fl.size(); ++i)
                if (fl[i].code == g_field_up[owner] && fl[i].owner == owner) top = i;
            if (top < 0) { fl.push_back(FieldLayer{ g_field_up[owner], owner, 0.0f }); top = (int)fl.size() - 1; }
        }
        for (int i = 0; i < (int)fl.size(); ++i) {
            if (i == top)                fl[i].a = std::min(1.0f, fl[i].a + wdt / 0.70f);
            else if (top < 0 || i > top) fl[i].a -= wdt / 0.45f;
        }
        if (top > 0 && fl[top].a >= 1.0f) fl.erase(fl.begin(), fl.begin() + top);
        fl.erase(std::remove_if(fl.begin(), fl.end(), [](const FieldLayer& l) { return l.a <= 0.0f; }), fl.end());
        auto ease = [](float a, float b, float x) {
            x = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
            return x * x * (3.0f - 2.0f * x);
        };
        // Light adds up, so a layer gives way by as much as the one over it shows.
        for (size_t li = 0; li < fl.size(); ++li) {
            int aw = 0, ah = 0; ImVec2 uv0, uv1;
            const ImTextureID art = textures::GetFieldArt(fl[li].code, &aw, &ah, &uv0, &uv1);
            if (!art || aw <= 0 || ah <= 0) { if ((int)li == top) fl[li].a = 0.001f; continue; }
            float show = fl[li].a * fl[li].a * (3.0f - 2.0f * fl[li].a);
            for (size_t k = li + 1; k < fl.size(); ++k) show *= 1.0f - fl[k].a * fl[k].a * (3.0f - 2.0f * fl[k].a);
            if (show <= 0.0f) continue;
            // Cover the flat mat's own shape with it, cut about its centre.
            const float pw = (uv1.x - uv0.x) * (float)aw, ph = (uv1.y - uv0.y) * (float)ah;
            const float mat_ar = 2000.0f / 1620.0f, ar = pw / ph;
            if (ar < mat_ar) { const float c = (uv1.y - uv0.y) * (1.0f - ar / mat_ar) * 0.5f; uv0.y += c; uv1.y -= c; }
            else             { const float c = (uv1.x - uv0.x) * (1.0f - mat_ar / ar) * 0.5f; uv0.x += c; uv1.x -= c; }
            const int NX = 30, NY = 26;
            // How strong each point is, fading out just inside the mat's own border:
            // fixed by the grid, so worked out once.
            static float wedge[(NX + 1) * (NY + 1)];
            static bool  wmade = false;
            if (!wmade) {
                wmade = true;
                for (int j = 0; j <= NY; ++j)
                    for (int i = 0; i <= NX; ++i) {
                        const float nx = 0.05f + 0.90f * (float)i / NX, ny = 0.045f + 0.91f * (float)j / NY;
                        wedge[j * (NX + 1) + i] = ease(0.05f, 0.13f, nx) * ease(0.05f, 0.13f, 1.0f - nx) *
                                                  ease(0.045f, 0.12f, ny) * ease(0.045f, 0.12f, 1.0f - ny);
                    }
            }
            zonefx::Additive(dl, true);
            dl->PushTexture(art);
            dl->PrimReserve(NX * NY * 6, (NX + 1) * (NY + 1));
            const unsigned int base = dl->_VtxCurrentIdx;
            for (int j = 0; j <= NY; ++j)
                for (int i = 0; i <= NX; ++i) {
                    const float nx = 0.05f + 0.90f * (float)i / NX, ny = 0.045f + 0.91f * (float)j / NY;
                    const float a = strength * show * wedge[j * (NX + 1) + i];
                    dl->PrimWriteVtx(projPt(nx, ny),
                                     ImVec2(uv0.x + (uv1.x - uv0.x) * (float)i / NX, uv0.y + (uv1.y - uv0.y) * (float)j / NY),
                                     IM_COL32(255, 255, 255, (int)(255.0f * a)));
                }
            for (int j = 0; j < NY; ++j)
                for (int i = 0; i < NX; ++i) {
                    const unsigned int k = base + (unsigned)(j * (NX + 1) + i);
                    dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + 1)); dl->PrimWriteIdx((ImDrawIdx)(k + NX + 2));
                    dl->PrimWriteIdx((ImDrawIdx)k); dl->PrimWriteIdx((ImDrawIdx)(k + NX + 2)); dl->PrimWriteIdx((ImDrawIdx)(k + NX + 1));
                }
            dl->PopTexture();
            zonefx::Additive(dl, false);
        }
    }

    // Zone size normalized to the mat (defined with the hand solve above), and a
    // helper that turns a mat-normalized (left,top) edge into a screen rect.
    const float ZNW = ZNW_, ZNH = ZNH_;
    // Duel View: with "3D Perspective" on, each FIELD zone becomes the trapezoid its
    // flat rect projects to (projPt of the four corners) — the zone frame and the
    // card inside it skew to fill that quad (see PvMap + DrawCardFit), so cards,
    // card-backs and pendulum gems tilt WITH the mat rather than staying flat. For
    // hit-testing and the card fit math this lambda still hands back an AXIS-ALIGNED
    // rect: the bounding box of that quad, so the existing InvisibleButton click
    // regions keep lining up with what's drawn without touching any input code. The
    // hand cards and the phase buttons build their own geometry and never call
    // zoneRect, so they stay flat. "Top Down" is the untouched flat path.
    // Per-slot corner table — the EXACT four printed corners of every zone/pile as
    // detected from the 3D field art (assets/ui/field/3D_duel_field_blank.png),
    // stored image-normalized (0..1 over the mat). Keyed by the zone's flat
    // top-left (nx,ny) so zoneRect can look each one up. This replaces the
    // homography projection for the field zones: the art is a hand-made warp, not a
    // perfect projective transform, so fitting corners directly removes the residual
    // that left the hover rims a few px off. Corner order is TL,TR,BR,BL (8 floats).
    //
    // MEASURED BY EDGE-FIT, not by contour tracing. The first version of this table
    // came from thresholding each slot and running approxPolyDP over the contour,
    // which is a corner-finder: it lands wherever the polygon simplification decides
    // to cut, and rounded corners plus the decorative corner brackets pull that cut
    // inward by a pixel or three — differently at each corner, so the error had no
    // single sign to compensate for. These numbers come from the opposite approach.
    // For each of a slot's four printed borders, sample the middle 60% of the edge
    // (the corner brackets are excluded on purpose), walk the border's normal at each
    // sample and parabola-fit the brightness peak to get a sub-pixel point on the
    // stroke's CENTRELINE, total-least-squares a line through those points, then
    // intersect adjacent lines to get the corner. Corners are inferred from the long
    // straight runs instead of measured where the art is roundest and busiest.
    //
    // What that fixed: the contour table sheared every slot about 2px too far left at
    // the bottom (tops sat ~1.1px right of the print, bottoms ~1.0px left of it) and
    // ran ~2.6px short vertically. Since a card is drawn straight onto this quad, that
    // shear was the card's shear — the bottom edge of every card on the field and in
    // every pile hung left of its slot, on both sides of the board. Verification: the
    // mean brightness under the new edges is at a local maximum, falling off if the
    // quads are inflated or deflated by as little as 0.5px, and the per-edge means
    // agree within a few percent around each slot instead of scattering.
    struct SlotQuad { float nx, ny; float q[8]; };
    static const SlotQuad kSlots[32] = {
        { 0.0850f, 0.0741f, { 0.21225f,0.05245f,0.26693f,0.05245f,0.25519f,0.16010f,0.19794f,0.16010f } },
        { 0.8350f, 0.0741f, { 0.73269f,0.05242f,0.78739f,0.05242f,0.80184f,0.16058f,0.74444f,0.16058f } },
        { 0.2100f, 0.1099f, { 0.29660f,0.07840f,0.35194f,0.07840f,0.34442f,0.18861f,0.28626f,0.18861f } },
        { 0.3350f, 0.1099f, { 0.38442f,0.07840f,0.43972f,0.07840f,0.43655f,0.18861f,0.37846f,0.18861f } },
        { 0.4600f, 0.1099f, { 0.47218f,0.07840f,0.52746f,0.07840f,0.52880f,0.18861f,0.47084f,0.18861f } },
        { 0.5850f, 0.1099f, { 0.55992f,0.07840f,0.61522f,0.07840f,0.62118f,0.18861f,0.56308f,0.18861f } },
        { 0.7100f, 0.1099f, { 0.64770f,0.07840f,0.70303f,0.07840f,0.71338f,0.18861f,0.65522f,0.18861f } },
        { 0.0850f, 0.2247f, { 0.19725f,0.16525f,0.25464f,0.16525f,0.24179f,0.28444f,0.18123f,0.28444f } },
        { 0.8350f, 0.2247f, { 0.74494f,0.16524f,0.80241f,0.16524f,0.81845f,0.28459f,0.75783f,0.28459f } },
        { 0.2100f, 0.2728f, { 0.28495f,0.20353f,0.34336f,0.20353f,0.33492f,0.32721f,0.27338f,0.32721f } },
        { 0.3350f, 0.2728f, { 0.37778f,0.20353f,0.43610f,0.20353f,0.43278f,0.32722f,0.37118f,0.32722f } },
        { 0.4600f, 0.2728f, { 0.47050f,0.20353f,0.52913f,0.20353f,0.53064f,0.32721f,0.46900f,0.32721f } },
        { 0.5850f, 0.2728f, { 0.56354f,0.20353f,0.62186f,0.20353f,0.62845f,0.32722f,0.56686f,0.32722f } },
        { 0.7100f, 0.2728f, { 0.65628f,0.20353f,0.71469f,0.20353f,0.72626f,0.32721f,0.66472f,0.32721f } },
        { 0.0850f, 0.3753f, { 0.18056f,0.28976f,0.24118f,0.28976f,0.22674f,0.42326f,0.16269f,0.42326f } },
        { 0.3350f, 0.4272f, { 0.37072f,0.33619f,0.43245f,0.33619f,0.42876f,0.47508f,0.36332f,0.47508f } },
        { 0.5850f, 0.4272f, { 0.56719f,0.33621f,0.62891f,0.33621f,0.63631f,0.47508f,0.57088f,0.47508f } },
        { 0.8350f, 0.4790f, { 0.76866f,0.38435f,0.83173f,0.38435f,0.85102f,0.52884f,0.78436f,0.52884f } },
        { 0.2100f, 0.5815f, { 0.25863f,0.48542f,0.32420f,0.48542f,0.31352f,0.64222f,0.24398f,0.64222f } },
        { 0.3350f, 0.5815f, { 0.36284f,0.48542f,0.42836f,0.48542f,0.42411f,0.64222f,0.35456f,0.64222f } },
        { 0.4600f, 0.5815f, { 0.46691f,0.48542f,0.53273f,0.48542f,0.53454f,0.64222f,0.46510f,0.64222f } },
        { 0.5850f, 0.5815f, { 0.57128f,0.48542f,0.63680f,0.48542f,0.64508f,0.64222f,0.57553f,0.64222f } },
        { 0.7100f, 0.5815f, { 0.67544f,0.48542f,0.74101f,0.48542f,0.75566f,0.64222f,0.68612f,0.64222f } },
        { 0.0850f, 0.6296f, { 0.14766f,0.53588f,0.21455f,0.53588f,0.19692f,0.69868f,0.12588f,0.69868f } },
        { 0.8350f, 0.6296f, { 0.78512f,0.53590f,0.85197f,0.53590f,0.87371f,0.69867f,0.80276f,0.69867f } },
        { 0.2100f, 0.7444f, { 0.24190f,0.66372f,0.31215f,0.66372f,0.29977f,0.84381f,0.22522f,0.84381f } },
        { 0.3350f, 0.7444f, { 0.35336f,0.66372f,0.42356f,0.66372f,0.41842f,0.84381f,0.34383f,0.84381f } },
        { 0.4600f, 0.7444f, { 0.46482f,0.66372f,0.53482f,0.66372f,0.53726f,0.84381f,0.46238f,0.84381f } },
        { 0.5850f, 0.7444f, { 0.57608f,0.66372f,0.64628f,0.66372f,0.65581f,0.84381f,0.58122f,0.84381f } },
        { 0.7100f, 0.7444f, { 0.68749f,0.66372f,0.75774f,0.66372f,0.77442f,0.84381f,0.69986f,0.84381f } },
        { 0.0850f, 0.7802f, { 0.12484f,0.70645f,0.19604f,0.70645f,0.17601f,0.89185f,0.10010f,0.89185f } },
        { 0.8350f, 0.7802f, { 0.80363f,0.70647f,0.87473f,0.70647f,0.89955f,0.89186f,0.82366f,0.89186f } },
    };
    auto zoneRect = [&](float nx, float ny, ImVec2& zmn, ImVec2& zmx){
        if (!persp3d) {
            g_pv_on = false;
            zmn = ImVec2(mat_x + nx*mat_w, mat_y + ny*mat_h);
            zmx = ImVec2(zmn.x + ZNW*mat_w, zmn.y + ZNH*mat_h);
            return;
        }
        // Prefer the exact detected corners for this slot; fall back to the
        // homography projection only if a zone isn't in the table.
        const float* qc = nullptr;
        for (int i = 0; i < 32; ++i) {
            if (std::fabs(kSlots[i].nx - nx) < 0.002f && std::fabs(kSlots[i].ny - ny) < 0.002f) {
                qc = kSlots[i].q; break;
            }
        }
        ImVec2 q0, q1, q2, q3;
        if (qc) {
            q0 = ImVec2(mat_x + qc[0]*mat_w, mat_y + qc[1]*mat_h);  // TL
            q1 = ImVec2(mat_x + qc[2]*mat_w, mat_y + qc[3]*mat_h);  // TR
            q2 = ImVec2(mat_x + qc[4]*mat_w, mat_y + qc[5]*mat_h);  // BR
            q3 = ImVec2(mat_x + qc[6]*mat_w, mat_y + qc[7]*mat_h);  // BL
        } else {
            q0 = projPt(nx,       ny);       // TL
            q1 = projPt(nx + ZNW, ny);       // TR
            q2 = projPt(nx + ZNW, ny + ZNH); // BR
            q3 = projPt(nx,       ny + ZNH); // BL
        }
        // The mat is a tabletop TILT, so every zone's top and bottom edges should read
        // HORIZONTAL — only depth foreshortens the rows and the side columns' vertical
        // edges lean. Level each edge to its mean Y, keeping all X (so position, width,
        // and the side-column perspective lean are untouched).
        //
        // This is now a NO-OP and is kept only as a guard. It used to do real work,
        // because the old contour-traced corner table carried up to ~4px of vertical
        // tilt on edges that are actually flat. Re-measuring the art by fitting a line
        // down each printed border and intersecting the pairs showed every slot's top
        // and bottom edge is horizontal to better than 0.15px out of a 150-200px span,
        // so kSlots now stores one shared Y per edge and there is nothing left to
        // average. Leaving the averaging in costs four floats and keeps the invariant
        // enforced in code rather than only in the table.
        {
            float ty = (q0.y + q1.y) * 0.5f;   // top edge → horizontal
            float by = (q2.y + q3.y) * 0.5f;   // bottom edge → horizontal
            q0.y = ty; q1.y = ty; q2.y = by; q3.y = by;
        }
        g_pv_q[0] = q0; g_pv_q[1] = q1; g_pv_q[2] = q2; g_pv_q[3] = q3;
        float minx = q0.x, maxx = q0.x, miny = q0.y, maxy = q0.y;
        auto acc = [&](const ImVec2& q){
            if (q.x < minx) minx = q.x;
            if (q.x > maxx) maxx = q.x;
            if (q.y < miny) miny = q.y;
            if (q.y > maxy) maxy = q.y;
        };
        acc(q1); acc(q2); acc(q3);
        g_pv_min = ImVec2(minx, miny); g_pv_max = ImVec2(maxx, maxy);
        g_pv_on = true;
        zmn = g_pv_min; zmx = g_pv_max;
        // Log this zone's centre + card size so a flying card can size itself to the
        // exact zone it's landing in (perspective makes near rows much bigger than far
        // rows). Use the quad EDGE lengths, not the bbox, so an axis-aligned flight card
        // matches the actual card dimensions rather than the larger tilted bounds.
        if (g_zn < 160) {
            float wtop = std::sqrt((q1.x-q0.x)*(q1.x-q0.x) + (q1.y-q0.y)*(q1.y-q0.y));
            float wbot = std::sqrt((q2.x-q3.x)*(q2.x-q3.x) + (q2.y-q3.y)*(q2.y-q3.y));
            float hlft = std::sqrt((q3.x-q0.x)*(q3.x-q0.x) + (q3.y-q0.y)*(q3.y-q0.y));
            float hrgt = std::sqrt((q2.x-q1.x)*(q2.x-q1.x) + (q2.y-q1.y)*(q2.y-q1.y));
            g_zc[g_zn] = ImVec2((minx+maxx)*0.5f, (miny+maxy)*0.5f);
            g_zs[g_zn] = ImVec2((wtop+wbot)*0.5f, (hlft+hrgt)*0.5f);
            g_zq[g_zn][0]=q0; g_zq[g_zn][1]=q1; g_zq[g_zn][2]=q2; g_zq[g_zn][3]=q3;
            ++g_zn;
        }
    };
    // Drive animation sizing from the on-mat zone size.
    // Flat (Top-Down) mat size — a zone == a hand card. Hand cards, fly animations,
    // AND the phase buttons size off THIS (never the 3D display mat), so they keep
    // their normal Top-Down size in 3D instead of being perspective-scaled.
    float flat_mat_h = FILL_ * hand_h / ZNH_;
    float flat_mat_w = flat_mat_h * (MAT_W / MAT_H);
    if (flat_mat_w > avail_w) { flat_mat_w = avail_w; flat_mat_h = flat_mat_w / (MAT_W / MAT_H); }
    cw = ZNW * flat_mat_w; ch = ZNH * flat_mat_h;

    // One place that paints a flying card, reused by two passes: the UNDER pass
    // (here, before any pile is drawn — for cards tucking into the deck bottom)
    // and the ON-TOP pass (after every pile — the default for all other moves, so
    // a card in flight is never clipped by a pile stack). Uses last frame's pile
    // centres (members) for destinations, which are valid since zones are static.
    auto draw_one_move = [&](const MoveAnim& m) {
        // A negative t is a card WAITING to launch. By default it is drawn
        // nowhere — correct for something still inside the Extra Deck. A card
        // that is standing on the field while it waits sets hold_at_src and is
        // drawn at its source instead: u clamps to 0 just below, so it gets the
        // source centre, the source zone's size and the source zone's tilt, i.e.
        // exactly what the zone it is standing in was drawing a frame ago.
        if (m.ghost) return;
        if (m.t < 0.0f && !m.hold_at_src) {
            // Its picture loads while it waits, so it never lifts off blank.
            int pw = 0, ph = 0;
            if (m.face_up) CardArt(m.h, m.id, &pw, &ph);
            return;
        }
        // Going home (back into a Deck or the Extra Deck): a higher, softer path
        // with a faint trail behind it.
        const bool going_home = (m.dst_loc == 0x01 || m.dst_loc == 0x40) &&
                                settings::CardAnimOn(settings::CardAnim::ReturnHome);
        float u = m.t / m.dur; if (u < 0) u = 0; if (u > 1) u = 1;
        float e = CardFlightEase(u);                // shared with the hand flights
        float cx = m.sx + (m.ex - m.sx) * e;
        float cy = m.sy + (m.ey - m.sy) * e;
        // ── A shallow arc ────────────────────────────────────────────────────
        // Every flight rises a little off the table at mid-trip and comes back
        // down onto its destination, instead of sliding along a ruler. The
        // height scales with the distance (a hop to the next zone barely
        // lifts; a cross-board trip clearly does) and is the same rule for
        // every origin and destination. Tokens (which do not travel) and
        // deck-bottom tucks (which slide UNDER the stack) stay flat.
        float arc = 0.0f;
        if (!m.pop && !m.under && m.t >= 0.0f) {
            const float adx = m.ex - m.sx, ady = m.ey - m.sy;
            const float dist = std::sqrt(adx * adx + ady * ady);
            arc = (going_home ? std::min(S(46.0f), dist * 0.16f) : std::min(S(20.0f), dist * 0.085f))
                * std::sin(u * 3.14159265f);
            cy -= arc;
        }
        // Constant card size in flight (EdoPro). The old 18% landing shrink made
        // every travelling card — Xyz materials especially — look like it was
        // deflating on the way in.
        float w = m.w, h = m.h;
        // 3D: find the DESTINATION zone (logged this frame) whose centre is nearest the
        // card's landing point, so the travelling card can both (a) size to that exact
        // zone — near rows are far bigger than far rows — and (b) fly at that zone's
        // ANGLE the whole way in, rather than staying vertical and snapping on landing.
        int bi = -1;
        int si = -1;    // the zone the card LAUNCHES from, when it launches from one
        // This frame's zone log if it has been filled yet, otherwise last frame's.
        // The UNDER pass runs before a single zone or pile has been drawn, so
        // without the fallback every deck-bound card searched an empty table. See
        // g_zc_prev.
        const ImVec2*       ZC    = (g_zn > 0) ? g_zc : g_zc_prev;
        const ImVec2*       ZS    = (g_zn > 0) ? g_zs : g_zs_prev;
        const ImVec2      (*ZQ)[4] = (g_zn > 0) ? g_zq : g_zq_prev;
        const int           ZN    = (g_zn > 0) ? g_zn : g_zn_prev;
        if (persp3d) {
            float best = 1e30f;
            for (int zi = 0; zi < ZN; ++zi) {
                float ddx = ZC[zi].x - m.ex, ddy = ZC[zi].y - m.ey;
                float d2 = ddx*ddx + ddy*ddy;
                if (d2 < best) { best = d2; bi = zi; }
            }
            // ── Source zone: leave at the size/tilt you were STANDING in ──────
            // Sizing the whole flight to the destination made a card snap to the
            // destination's perspective the instant it launched — while it was
            // still sitting in its own zone. Xyz materials showed this worst: they
            // attach under a host in the Extra Monster Zone, which is a row further
            // away and therefore smaller, so every material visibly shrank and went
            // flat in the monster zone before it moved a pixel. Morphing size AND
            // tilt from the source zone to the destination zone over the flight
            // means the card leaves at exactly the size it was drawn at and only
            // changes as it actually travels.
            //
            // Only field zones qualify: a card flying out of the hand, the deck or
            // a pile has no source quad, and those must keep the old
            // destination-only behaviour. The launch point for a zone-to-zone move
            // is the zone's logged centre EXACTLY (zone_src returns mon_cx_/emz_cx_,
            // which are those same midpoints), so a tight tolerance cleanly
            // separates the two cases.
            // Only when it will actually be read: every use of `si` below sits in
            // an `else` of `if (m.has_src_geom)`, which carries better information
            // than this positional guess. Skipping it spares a full ZN-wide
            // nearest-zone scan per in-flight card on exactly the moves it was
            // added for (Xyz materials, zone-to-zone).
            float sbest = 1e30f;
            if (!m.has_src_geom) for (int zj = 0; zj < ZN; ++zj) {
                float sdx = ZC[zj].x - m.sx, sdy = ZC[zj].y - m.sy;
                float sd2 = sdx*sdx + sdy*sdy;
                if (sd2 < sbest) { sbest = sd2; si = zj; }
            }
            if (si >= 0) {
                float stol = ZS[si].x * 0.35f;          // ~1/3 of a card width
                if (sbest > stol * stol) si = -1;       // not launching from a zone
            }
            // Morph toward the destination size rather than adopting it outright.
            //
            // This branch is the one a card takes when it launches from somewhere
            // with no zone geometry of its own — the hand, or a pile. It used to
            // assign the DESTINATION's size flat, for the whole flight, so the
            // card jumped to its landing size on the first frame and then merely
            // travelled: "it shouldnt be abrupt but happen during the fly process"
            // (round 254). m.w/m.h is the size the card was actually drawn at
            // where it left, so interpolating from it means the change is spread
            // across the trip. The two branches below still win when a real source
            // zone is known, which is strictly better information.
            if (bi >= 0) { w = m.w + (ZS[bi].x - m.w) * e;
                           h = m.h + (ZS[bi].y - m.h) * e; }
            else         { w = ZNW * mat_w; h = ZNH * mat_h; }
            // An explicit source beats the positional search, and is used even
            // when the DESTINATION lookup failed — in that case the card simply
            // keeps its source size for the whole flight, which is still far
            // better than the un-projected nominal size the fallback would give.
            if (m.has_src_geom) {
                const float dw = (bi >= 0) ? ZS[bi].x : m.src_size.x;
                const float dh = (bi >= 0) ? ZS[bi].y : m.src_size.y;
                w = m.src_size.x + (dw - m.src_size.x) * e;
                h = m.src_size.y + (dh - m.src_size.y) * e;
            }
            else if (si >= 0 && bi >= 0) {
                w = ZS[si].x + (ZS[bi].x - ZS[si].x) * e;
                h = ZS[si].y + (ZS[bi].y - ZS[si].y) * e;
            }
        }
        ImVec2 mn(cx - w*0.5f, cy - h*0.5f), mx(cx + w*0.5f, cy + h*0.5f);
        bool side = m.defense;                      // defense monster → sideways

        // Skew to the destination zone's tilt: recentre that zone's projected quad on
        // the current flight point and hand it to the g_pv card-fit path (same skew the
        // static field cards use), so the card is already at the zone's angle in flight
        // and lands with no snap. Restored afterwards so nothing else skews.
        bool prev_pv = g_pv_on; g_pv_on = false;
        // has_src_geom alone is enough to tilt: a card that knows the shape of
        // the zone it left can lie on that shape even if the destination lookup
        // failed. Requiring bi >= 0 here is what dropped a material to a flat
        // upright rectangle whenever the destination search missed.
        if (persp3d && (bi >= 0 || m.has_src_geom)) {
            for (int k = 0; k < 4; ++k) {
                // Source corner, as an offset from its own zone's centre.
                float qsx = 0.0f, qsy = 0.0f;
                bool  have_src = false;
                if (m.has_src_geom) {
                    qsx = m.src_off[k].x; qsy = m.src_off[k].y; have_src = true;
                } else if (si >= 0) {
                    qsx = ZQ[si][k].x - ZC[si].x;
                    qsy = ZQ[si][k].y - ZC[si].y;
                    have_src = true;
                } else {
                    // No source zone at all — the card came out of a hand or a
                    // pile. Use its own launch RECTANGLE as the source shape:
                    // upright, at the size it was drawn there. Without this
                    // have_src stayed false, the interpolation below was skipped,
                    // and the card wore the destination zone's tilt from the very
                    // first frame of the flight — the abrupt change round 254 is
                    // about, just at the launch end instead of the landing end.
                    //
                    // The corner order matches the quads this is interpolating
                    // against, which zoneRect builds as TL, TR, BR, BL.
                    const float hw = m.w * 0.5f, hh = m.h * 0.5f;
                    switch (k) {
                        case 0: qsx = -hw; qsy = -hh; break;   // TL
                        case 1: qsx =  hw; qsy = -hh; break;   // TR
                        case 2: qsx =  hw; qsy =  hh; break;   // BR
                        default: qsx = -hw; qsy =  hh; break;  // BL
                    }
                    have_src = true;
                }
                // Destination corner, likewise. With no destination the card
                // simply holds the source shape all the way in.
                float qdx = qsx, qdy = qsy;
                if (bi >= 0) {
                    qdx = ZQ[bi][k].x - ZC[bi].x;
                    qdy = ZQ[bi][k].y - ZC[bi].y;
                }
                if (have_src) {
                    qdx = qsx + (qdx - qsx) * e;
                    qdy = qsy + (qdy - qsy) * e;
                }
                g_pv_q[k] = ImVec2(qdx + cx, qdy + cy);
            }
            float mnx=g_pv_q[0].x, mxx=g_pv_q[0].x, mny=g_pv_q[0].y, mxy=g_pv_q[0].y;
            for (int k = 1; k < 4; ++k) {
                mnx = std::min(mnx, g_pv_q[k].x); mxx = std::max(mxx, g_pv_q[k].x);
                mny = std::min(mny, g_pv_q[k].y); mxy = std::max(mxy, g_pv_q[k].y);
            }
            g_pv_min = ImVec2(mnx, mny); g_pv_max = ImVec2(mxx, mxy);
            mn = g_pv_min; mx = g_pv_max;   // draw domain = quad bbox; PvMap fills the quad
            g_pv_on = true;
        }
        if (going_home && m.t >= 0.0f && u < 0.92f)
            dfx::ReturnTrail(dl, m.id * 31u + (uint32_t)m.sx, cx, cy, w, std::min(ImGui::GetIO().DeltaTime, 0.05f));
        if (m.sent && m.t >= 0.0f && u < 0.92f)
            dfx::ReturnTrail(dl, m.id * 31u + (uint32_t)m.sx, cx, cy, w, std::min(ImGui::GetIO().DeltaTime, 0.05f), true);
        // Its light goes out where it stands and comes back as it settles.
        ImU32 tint = IM_COL32_WHITE;
        if (m.sent) {
            float d = m.t < 0.0f ? 1.0f + m.t / std::max(0.001f, m.wait)
                                 : (m.wait > 0.0f ? 1.0f : std::min(1.0f, u * 5.0f)) * (1.0f - u * u);
            d = d < 0.0f ? 0.0f : d;
            tint = IM_COL32((int)(255.0f - 112.0f * d), (int)(255.0f - 126.0f * d), (int)(255.0f - 120.0f * d), 255);
        }
        // ── A token takes shape ──────────────────────────────────────────────
        // It covers no ground (sx == ex): a smoke outline of the card stands in
        // the zone and the art fills in behind it.
        if (m.pop) {
            int tw = 0, th = 0; ImTextureID tex = CardArt(mx.y - mn.y, m.id, &tw, &th);
            ImVec2 q[4];
            CardOverlayQuad(mn, mx, tw, th, side, q);
            if (!settings::CardAnimOn(settings::CardAnim::Token)) {          // the plain way: it swells and fades up
                const float k = 0.62f + 0.38f * e;
                for (ImVec2& c4 : q) c4 = ImVec2(cx + (c4.x - cx) * k, cy + (c4.y - cy) * k);
                if (tex)
                    dl->AddImageQuad(tex, q[0], q[1], q[2], q[3],
                                     m.flip180 ? ImVec2(1,1) : ImVec2(0,0), m.flip180 ? ImVec2(0,1) : ImVec2(1,0),
                                     m.flip180 ? ImVec2(0,0) : ImVec2(1,1), m.flip180 ? ImVec2(1,0) : ImVec2(0,1),
                                     WithAlphaScaled(IM_COL32_WHITE, e));
                g_pv_on = prev_pv;
                return;
            }
            dfx::SmokeForm(dl, tex, q, m.flip180, u, std::min(ImGui::GetIO().DeltaTime, 0.05f));
            g_pv_on = prev_pv;
            return;
        }
        // ── Lift shadow ──────────────────────────────────────────────────────
        // A card in the air casts a soft shadow that separates from it at mid
        // flight and closes back up as it lands — the cue that it has been picked
        // up off the table rather than slid across it. Two stacked layers fake a
        // penumbra. Same for every origin/destination, so all flights share it.
        if (!m.pop && !m.under && m.t >= 0.0f && u < 1.0f) {
            const float lift = std::sin(u * 3.14159265f);
            if (lift > 0.03f) {
                // The shadow stays on the table: it trails the card by exactly
                // the height the arc has lifted it, plus a little.
                const float off = S(3.0f) * lift + arc;
                for (int layer = 0; layer < 2; ++layer) {
                    const float g = S(layer == 0 ? 1.5f : 4.5f) * lift;
                    const ImU32 sc = IM_COL32(0, 0, 0, (int)((layer == 0 ? 78.0f : 38.0f) * lift));
                    if (g_pv_on) {
                        if (side) break;    // sideways card: quad isn't its outline
                        ImVec2 q[4];
                        for (int k = 0; k < 4; ++k) {
                            const float ox = (g_pv_q[k].x < cx) ? -g : g;
                            const float oy = (g_pv_q[k].y < cy) ? -g : g;
                            q[k] = ImVec2(g_pv_q[k].x + ox, g_pv_q[k].y + oy + off);
                        }
                        dl->AddQuadFilled(q[0], q[1], q[2], q[3], sc);
                    } else {
                        // A sideways (defense) card fills the box's WIDTH and is
                        // only w*w/h tall.
                        const float hw = w * 0.5f;
                        const float hh = side ? (w * w / std::max(1.0f, h)) * 0.5f : h * 0.5f;
                        dl->AddRectFilled(ImVec2(cx - hw - g, cy - hh - g + off),
                                          ImVec2(cx + hw + g, cy + hh + g + off), sc, S(4.0f));
                    }
                }
            }
        }
        // The board already holds the moved copy at its destination, so its
        // foil can fly with it instead of appearing only once it lands.
        const int mfoil = FoilAt(m.dst_con, (uint8_t)(m.dst_loc & 0x7F), m.dst_seq, m.id);
        if (m.sent && (m.from_side || m.from_back) && u < 0.86f) {
            // Sent from Defense Position it turns upright on the way; sent
            // face-down it opens.
            const float g = u / 0.86f, tr = m.from_side ? 1.0f - g * g * (3.0f - 2.0f * g) : 0.0f;
            const float op = m.from_back ? std::cos(std::min(1.0f, g) * 3.14159265f) : -1.0f;   // 1 = its back, -1 = its face
            int tw = 0, th = 0;
            ImTextureID tex = op > 0.0f ? CardBack(mx.y - mn.y, &tw, &th) : CardArt(mx.y - mn.y, m.id, &tw, &th);
            ImVec2 qa[4], qb[4], q[4];
            CardOverlayQuad(mn, mx, tw, th, false, qa);
            CardOverlayQuad(mn, mx, tw, th, true, qb);
            const float norm = 1.0f / std::sqrt(tr * tr + (1.0f - tr) * (1.0f - tr));
            ImVec2 c(0, 0);
            for (int k = 0; k < 4; ++k) {
                q[k] = ImVec2(qa[k].x + (qb[k].x - qa[k].x) * tr, qa[k].y + (qb[k].y - qa[k].y) * tr);
                c.x += q[k].x * 0.25f; c.y += q[k].y * 0.25f;
            }
            for (ImVec2& p : q) p = ImVec2(c.x + (p.x - c.x) * norm, c.y + (p.y - c.y) * norm);
            const float sq = std::max(0.02f, std::fabs(op));
            for (int k = 0; k < 4; k += 2) {                       // each edge closes on its own middle
                ImVec2 &a = q[k], &b = q[k + 1];
                const ImVec2 mid((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
                a = ImVec2(mid.x + (a.x - mid.x) * sq, mid.y + (a.y - mid.y) * sq);
                b = ImVec2(mid.x + (b.x - mid.x) * sq, mid.y + (b.y - mid.y) * sq);
            }
            if (tex)
                dl->AddImageQuad(tex, q[0], q[1], q[2], q[3],
                                 m.flip180 ? ImVec2(1,1) : ImVec2(0,0), m.flip180 ? ImVec2(0,1) : ImVec2(1,0),
                                 m.flip180 ? ImVec2(0,0) : ImVec2(1,1), m.flip180 ? ImVec2(1,0) : ImVec2(0,1), tint);
        }
        else if (m.face_up) {
            int tw=0, th=0; ImTextureID tex = CardArt(mx.y - mn.y, m.id, &tw, &th);
            if (tex) {
                g_card_foil = mfoil;
                if (side) DrawCardFitRotated(dl, tex, tw, th, mn, mx, tint, m.flip180);
                else      DrawCardFit(dl, tex, tw, th, mn, mx, tint, m.flip180);
                g_card_foil = 0;
            }
            else { dl->AddRectFilled(mn, mx, theme::U32(0x241830), S(3.0f));
                   dl->AddRect(mn, mx, theme::U32(theme::HEX_CRIMSON), S(3.0f), 0, S(2.0f)); }
        } else {
            // Face-down in flight. The peek applies here too, or a card you are
            // Setting would fly in as an opaque back and pop to revealed the
            // instant it lands.
            //
            // Restricted to cards arriving on YOUR OWN side, which is stricter
            // than the settled card's LocalCanSee test. A MoveAnim carries no
            // `known` history — only a passcode — so the "opponent's face-down
            // card that was public a moment ago" case cannot be resolved here,
            // and guessing it from the passcode alone would reveal every Set card
            // the opponent plays. Those cards pick the peek up when they settle
            // into their zone, where the full CardInst is available.
            //
            // The deck is excluded, matching LocalCanSee: a deck's order is hidden
            // from its OWNER too, so a card returning to your own deck must not
            // flash its front on the way in. Without this the flight and the
            // landing disagree — art for 0.8s, then an anonymous back.
            float peek_a = 1.0f;
            // Never for a spectator: their "own" seat is a player's, and a Set
            // card's identity is not public (LocalCanSee says the same once the
            // card has landed).
            if (settings::FaceDownShown() && m.id != 0 && !engine::IsSpectator() &&
                (m.dst_loc & 0x7F) != 0x01 &&
                m.dst_con == (uint8_t)engine::LocalSeat()) {
                int tw=0, th=0; ImTextureID tex = CardArt(mx.y - mn.y, m.id, &tw, &th);
                if (tex) {
                    g_card_foil = mfoil;
                    if (side) DrawCardFitRotated(dl, tex, tw, th, mn, mx, IM_COL32_WHITE, m.flip180);
                    else      DrawCardFit(dl, tex, tw, th, mn, mx, IM_COL32_WHITE, m.flip180);
                    g_card_foil = 0;
                    peek_a = FaceDownPeekBackAlpha((float)ImGui::GetTime());
                }
            }
            const ImU32 back_tint = (peek_a >= 1.0f)
                                  ? IM_COL32_WHITE : WithAlphaScaled(IM_COL32_WHITE, peek_a);
            int bw=0, bh=0; ImTextureID back = CardBack(mx.y - mn.y, &bw, &bh);
            if (back) {
                if (side) DrawCardFitRotated(dl, back, bw, bh, mn, mx, back_tint);
                else      DrawCardFit(dl, back, bw, bh, mn, mx, back_tint);
            }
            else { dl->AddRectFilled(mn, mx, theme::U32(0x1A1226, peek_a), S(3.0f));
                   dl->AddRect(mn, mx, theme::U32(theme::HEX_CRIMSON), S(3.0f), 0, S(2.0f)); }
        }
        g_pv_on = prev_pv;
    };
    // UNDER pass: deck-bottom slides render beneath the deck stack (drawn next).
    for (auto& m : move_anims_) if (m.under) draw_one_move(m);

    int sid = 0;

    // ── v3 mat layout (2000×1620, every zone 158×234) ─────────────────────────
    // Mat-normalized left/top edges, measured from the artwork. Columns 0..4 are
    // your monster/spell zones left→right; the opponent's side is a true 180°
    // mirror (mat_h - y - zone_h maps each of yours onto theirs), so their rows
    // reuse the same constants via COLM[4-i].
    const float COLM[5]  = {0.2100f, 0.3350f, 0.4600f, 0.5850f, 0.7100f};
    const float EMZX[2]  = {0.3350f, 0.5850f};
    const float EMZ_Y    = 0.4272f;
    const float YOU_MON_Y= 0.5815f, YOU_ST_Y = 0.7444f;
    const float OPP_MON_Y= 0.2728f, OPP_ST_Y = 0.1099f;

    // Side zones. On the v3 mat these NO LONGER share the monster/S/T rows — each
    // sits on its own vertical rhythm in the far-left / far-right column, so every
    // one needs an explicit (x,y) rather than borrowing a row constant.
    //   yours:  left  column = Field Spell (top) then Extra Deck (bottom)
    //           right column = Banished (top), Graveyard, Deck (bottom)
    //   theirs: the 180° mirror of that.
    // Mat-normalised (x, y) for a zone named by IDENTITY, so anything that needs
    // a zone's real geometry can ask zoneRect for it instead of guessing from a
    // screen position. Mirrors zone_src's mapping — including the EMZ's shared
    // slots, where the opponent's own seq s sits at physical slot 1-s — and
    // covers only the rows that have a fixed column: monster and Spell/Trap.
    auto zone_mat_xy = [&](uint8_t con, uint8_t loc, uint32_t seq,
                           float& nx, float& ny) -> bool {
        const bool mine = ((con & 1) == me);
        switch (loc & 0x7F) {
            case 0x04:
                if (seq < 5) {
                    nx = mine ? COLM[seq] : COLM[4 - seq];
                    ny = mine ? YOU_MON_Y : OPP_MON_Y;
                    return true;
                }
                if (seq == 5 || seq == 6) {
                    const int phys = mine ? (int)(seq - 5) : (1 - (int)(seq - 5));
                    nx = EMZX[phys]; ny = EMZ_Y;
                    return true;
                }
                return false;
            case 0x08:
                if (seq < 5) {
                    nx = mine ? COLM[seq] : COLM[4 - seq];
                    ny = mine ? YOU_ST_Y : OPP_ST_Y;
                    return true;
                }
                return false;
            default: return false;
        }
    };

    const float SIDE_L_X = 0.0850f;   // far-left column  (x=170px)
    const float SIDE_R_X = 0.8350f;   // far-right column (x=1670px)

    const float YOU_FIELD_X = SIDE_L_X, YOU_FIELD_Y = 0.6296f;
    const float YOU_EXTRA_X = SIDE_L_X, YOU_EXTRA_Y = 0.7802f;
    const float YOU_BAN_X   = SIDE_R_X, YOU_BAN_Y   = 0.4790f;
    const float YOU_GY_X    = SIDE_R_X, YOU_GY_Y    = 0.6296f;
    const float YOU_DECK_X  = SIDE_R_X, YOU_DECK_Y  = 0.7802f;

    const float OPP_EXTRA_X = SIDE_R_X, OPP_EXTRA_Y = 0.0741f;
    const float OPP_FIELD_X = SIDE_R_X, OPP_FIELD_Y = 0.2247f;
    const float OPP_DECK_X  = SIDE_L_X, OPP_DECK_Y  = 0.0741f;
    const float OPP_GY_X    = SIDE_L_X, OPP_GY_Y    = 0.2247f;
    const float OPP_BAN_X   = SIDE_L_X, OPP_BAN_Y   = 0.3753f;
    const int LOC_BANISH = 0x20;

    // ── Phase bar slots ───────────────────────────────────────────────────────
    // The two EMZ zones (mat x 670-828 and 1170-1328) split the EMZ band into
    // three empty gaps — 420-670, 828-1170, 1328-1578 — which is exactly where the
    // three phase slots go. All three are one uniform size at the art's native
    // 320:112 ratio (250x87.5 mat px), centred in their gap, and vertically
    // centred in the band.
    // Each slot is CENTRED ON THE ZONE COLUMN it sits above/below — col0, col2 and
    // col4 — so the bar lines up with the grid rather than with the gaps between
    // the EMZ zones. (The middle already landed on col2; left/right were flush to
    // their gap's edge, which read as off-centre against the columns.) All three
    // stay clear of the EMZ zones and of the mat's side columns.
    const float PHASE_W  = 0.1250f, PHASE_H = 0.0540f;   // 250 x 87.5 mat px
    const float PHASE_Y  = 0.4724f;                      // centred in the EMZ band
    const float PHASE_LX = 0.1870f;   // centred on col0 (x 374-624)  Draw/Standby/Main1
    const float PHASE_MX = 0.4370f;   // centred on col2 (x 874-1124) Battle -> Main2
    const float PHASE_RX = 0.6870f;   // centred on col4 (x 1374-1624) End

    // The centre of the board as drawn: the middle of the BP slot, half-way
    // between the two Extra Monster Zones and between the two fields. In the 3D
    // view it goes through the same homography as the zones — the flat mat's
    // centre lands ~9% of the mat height below the board's real middle there.
    // The summon cut-ins are anchored on it (see screen_duel_cutins.cpp).
    {
        const ImVec2 bc = projPt(PHASE_MX + PHASE_W * 0.5f, PHASE_Y + PHASE_H * 0.5f);
        board_cx_ = bc.x; board_cy_ = bc.y;
        // The mat's gold rim on this row, ~4.6% of the mat in from each side
        // (measured on the 3D field at 2446x1376: x 905 and 2323).
        const float ny = PHASE_Y + PHASE_H * 0.5f, rim = 0.046f;
        board_l_ = projPt(rim, ny).x;
        board_r_ = projPt(1.0f - rim, ny).x;
    }

    // Draw one cell with hover/interaction.
    auto cell = [&](ImVec2 mn, ImVec2 mx, const CardInst& c, ImU32 line,
                    const char* glyph, bool connected_left,
                    uint32_t eff_loc = 0, uint32_t eff_seq = 0,
                    uint8_t controller = 0) {
        (void)connected_left; (void)divider;
        // Whatever this cell sets for a mid-turn card must not leak into the
        // next cell, the hand or a flight: cleared on every way out.
        struct CardTurnReset { ~CardTurnReset() { g_card_turn = -1.0f; } } card_turn_reset_;
        if (c.id == 88000001u) return;   // hidden admin token — never drawn
        // The Level/Rank/Link badge's own metrics, so the material-count badge can
        // tuck directly under it AND match its size.
        //
        // Carrying the FONT and HEIGHT, not just the bottom edge, is the point.
        // The disc has to be sized from the badge it hangs off, never from a
        // second basis of its own. That used to be the difference between
        // sf->LegacySize (the font's fixed rasterisation size) and S() (which
        // tracks the window): sizing the disc with S() while anchoring it to a
        // badge sized in LegacySize looked correct at the reference height, where
        // the two agree, and came apart on every other window — at a small stage
        // the disc halved while the badge above it did not, and the pair drifted
        // down onto the ATK/DEF plate.
        //
        // The badge itself is on S() now (round 239 — it was the reason the whole
        // readout refused to scale down), so today the two bases are the same one.
        // Deriving everything below from these numbers is what keeps it that way:
        // there is no second place to change, and nothing here to keep in step by
        // hand the next time the basis moves.
        //
        // .h == 0 means this card never drew one (no live stats — a face-down
        // monster, a Spell/Trap). MaterialBadge then draws NOTHING rather than
        // falling back to a bare corner — see the hold it documents, which is
        // what stops an Xyz Summon showing the count for a few frames before the
        // Rank arrives and then visibly re-seating it.
        struct { float top = 0.0f, h = 0.0f, fs = 0.0f; ImFont* font = nullptr;
                 bool flip = false; } rank_badge;
        // The mat already prints each zone's outline, so the per-cell frame stays
        // light: a thin side-tint border only when the zone holds a card, keeping
        // empty zones clean so the mat aesthetic reads through.
        if (c.id != 0) {
            if (g_pv_on)   // 3D view: hug the skewed zone quad, not a flat rect
                dl->AddQuad(g_pv_q[0], g_pv_q[1], g_pv_q[2], g_pv_q[3], line, S(1.4f));
            else
                dl->AddRect(mn, mx, line, S(3.0f), 0, S(1.4f));
        }
        // Where the card was actually DRAWN — normally its zone, but a hovered equip
        // pair RAISES and then the card overhangs its zone.
        //
        // Every rim BELOW the card draw (hover gold, selectable green, chain gold,
        // target cyan, placement glow, ...) means "outline THIS CARD", so they all
        // use this rather than mn/mx: at the zone they'd paint straight across the
        // face of a raised card instead of around it. Identical to mn/mx unless
        // raised, so nothing changes for a normal card.
        //
        // The rims drawn BEFORE the card still use mn/mx — they sit underneath it.
        ImVec2 draw_mn = mn, draw_mx = mx;

        // ── The card's REAL footprint, for a monster lying in defense ────────
        // A defense monster is drawn by DrawCardFitRotated: the same rectangle an
        // attack-position card gets in this zone, turned a quarter turn. So it is
        // WIDER than its zone (its ends overhang left and right) and SHORTER
        // (bare mat above and below). Every rim below was drawn on the zone,
        // which meant hovering a sideways monster lit a tall upright box that
        // agreed with nothing you could see — and, worse, the click that went
        // with it fired from mat the card wasn't on.
        //
        //   card_q      the card's four true screen corners, in SCREEN order
        //               (top-left, top-right, bottom-right, bottom-left), tracking
        //               draw_mn/draw_mx so it follows a hover/attack raise.
        //   hit_q       the same shape built from the UNRAISED zone. Kept separate
        //               so the hit area can't grow when a hover raise enlarges the
        //               card, which would let the card hold its own hover open.
        //   hit_mn/mx   zone ∪ card, the rect the InvisibleButton actually covers.
        //
        // All three stay unset for an upright card, and every consumer falls back
        // to the old zone path — attack position behaves exactly as it did.
        ImVec2 card_q[4];    bool card_q_ok = false;
        ImVec2 hit_q[4];     bool hit_q_ok  = false;
        ImVec2 card_bb_mn = mn, card_bb_mx = mx;   // axis-aligned bounds of card_q
        ImVec2 hit_mn     = mn, hit_mx     = mx;

        // Trace a rim around the CARD. Upright: the zone rect through PvRect, byte
        // for byte what every one of these sites did before. Sideways: the turned
        // card's own quad, so the highlight finally outlines the thing you are
        // pointing at.
        auto cardRim = [&](ImU32 col, float thick) {
            if (card_q_ok)
                dl->AddQuad(card_q[0], card_q[1], card_q[2], card_q[3], col, thick);
            else
                PvRect(dl, draw_mn, draw_mx, col, S(3.0f), 0, thick);
        };
        auto cardRimFilled = [&](ImU32 col) {
            if (card_q_ok)
                dl->AddQuadFilled(card_q[0], card_q[1], card_q[2], card_q[3], col);
            else
                PvRectFilled(dl, draw_mn, draw_mx, col, S(3.0f));
        };

        // Two effects (the activation glow and the summon bloom) take a RECT and
        // route it through PvRect themselves, so they can't be handed a quad. Aim
        // the projection at the CARD for the length of the call instead: with
        // g_pv_q set to the card's corners and the bounding box set to the rect
        // being passed, PvRect's bilinear map lands that rect on the card exactly,
        // and the outward-expanded glow rings extrapolate along the card's own
        // edges rather than the zone's. Everything is saved and put back, so no
        // later zone sees a disturbed projection.
        // Returns true when the CARD's box should be handed to the effect instead
        // of the zone's. In 3D it also aims the projection at the card, which
        // pvRestore undoes. In Top Down there is nothing to aim: a quarter turn
        // stays axis-aligned, so card_bb_mn/mx already IS the card exactly, and
        // leaving g_pv_on alone keeps PvRect on its AddRect path and preserves
        // these effects' rounded corners.
        auto pvAimCard = [&](PvAimSave& s) -> bool {
            s.on = false;                     // "nothing overridden yet"
            if (!card_q_ok) return false;
            if (g_pv_on) {
                s.on = true;
                s.mn = g_pv_min; s.mx = g_pv_max;
                for (int i = 0; i < 4; ++i) { s.q[i] = g_pv_q[i]; g_pv_q[i] = card_q[i]; }
                g_pv_min = card_bb_mn; g_pv_max = card_bb_mx;
            }
            return true;
        };
        auto pvRestore = [&](const PvAimSave& s) {
            if (!s.on) return;
            g_pv_min = s.mn; g_pv_max = s.mx;
            for (int i = 0; i < 4; ++i) g_pv_q[i] = s.q[i];
        };

        if (c.id != 0) {
            // Card fills the WHOLE zone rect — no inset. Cards in hand draw into
            // their full slot, so insetting here by S(2) made every field/pile
            // card a few px smaller than a hand card: the deck's backs, a set
            // S/T's back and the opponent's hand backs all came out different
            // sizes. One rect everywhere = one card size everywhere.
            ImVec2 a = mn, z = mx;

            // ── Equipped-pair raise ──────────────────────────────────────────
            // If the cursor is on either half of an equip link, lift BOTH halves:
            // grow slightly (toward the viewer) and rise off the mat. That says
            // "these two are one thing" only while you're asking, instead of a
            // permanent line across the board.
            bool card_raised = false;   // true once something has lifted a/z off the mat
            if (eq_hov_con_ != 0xFF && eff_loc != 0) {
                uint8_t l8 = (uint8_t)(eff_loc & 0xFF);
                bool raise = false;
                for (const auto& ep : engine::EquipLinks()) {
                    bool hov_is_a = (ep.c1 == eq_hov_con_ && ep.l1 == eq_hov_loc_ &&
                                     ep.s1 == eq_hov_seq_);
                    bool hov_is_b = (ep.c2 == eq_hov_con_ && ep.l2 == eq_hov_loc_ &&
                                     ep.s2 == eq_hov_seq_);
                    if (!hov_is_a && !hov_is_b) continue;      // not this link
                    bool me_a = (ep.c1 == controller && ep.l1 == l8 && ep.s1 == eff_seq);
                    bool me_b = (ep.c2 == controller && ep.l2 == l8 && ep.s2 == eff_seq);
                    if (me_a || me_b) { raise = true; break; } // I'm in it
                }
                if (raise) {
                    float w = z.x - a.x, h = z.y - a.y;
                    float g = 0.06f;                 // 6% bigger = nearer the viewer
                    float lift = h * 0.05f;          // and up off the zone
                    a.x -= w * g * 0.5f; z.x += w * g * 0.5f;
                    a.y -= h * g * 0.5f + lift; z.y += h * g * 0.5f - lift;
                    // A shadow under it sells the lift; without one it just looks
                    // like the card grew.
                    dl->AddRectFilled(ImVec2(a.x + S(3.0f), a.y + lift + S(4.0f)),
                                      ImVec2(z.x + S(3.0f), z.y + lift + S(4.0f)),
                                      theme::U32(theme::HEX_BLACK, 0.38f), S(4.0f));
                    draw_mn = a; draw_mx = z;      // the rim must follow the card
                    card_raised = true;
                }
            }

            // ── Attack-pick raise ────────────────────────────────────────────
            // This monster is the one you're attacking with: float the card off
            // the board, using EXACTLY the equip-pair lift above (same 6% grow,
            // same 5% rise, same drop shadow) so "picked up" reads the same
            // everywhere on the field, and stream crimson embers off its rim so
            // the raised card reads as *charged* rather than merely selected.
            // This is beat one of the swing — the card is already in the air, and
            // burning, before it winds back.
            //
            // TWO things can hold it up, and it needs both:
            //   • the action menu being open on it with an "Attack" row — matched
            //     against the live menu_items_ rather than a remembered zone key,
            //     since the menu is rebuilt from scratch on every open, so there
            //     is no stale window where the wrong card hangs in the air;
            //   • the sticky pick (atk_lift_*), armed the instant you actually
            //     click Attack. Clicking tears the menu down, so the menu match
            //     alone dropped the card flat for the whole round trip while the
            //     core chewed on the declaration — the hover visibly broke and
            //     then the swing started from the mat. The sticky pick carries the
            //     lift across that gap and UpdateAttackSwing() releases it at the
            //     exact frame the swing takes the card over.
            if (!card_raised && eff_loc != 0 && settings::AttackSwingEnabled()) {
                uint8_t la = (uint8_t)(eff_loc & 0x7F);
                bool picked = (atk_lift_con_ != 0xFF &&
                               atk_lift_con_ == controller &&
                               (uint8_t)(atk_lift_loc_ & 0x7F) == la &&
                               atk_lift_seq_ == eff_seq);
                if (!picked && menu_open_)
                    for (const auto& m : menu_items_)
                        if (m.kind == MenuKind::Attack &&
                            m.battle.controller == controller &&
                            (uint8_t)(m.battle.location & 0x7F) == la &&
                            m.battle.sequence == eff_seq) { picked = true; break; }
                if (picked) {
                    float w = z.x - a.x, h = z.y - a.y;
                    float g = 0.06f;                 // 6% bigger = nearer the viewer
                    float lift = h * 0.05f;          // and up off the zone
                    a.x -= w * g * 0.5f; z.x += w * g * 0.5f;
                    a.y -= h * g * 0.5f + lift; z.y += h * g * 0.5f - lift;
                    // Shadow and embers both go through the Pv helpers so they sit
                    // on the card's plane in 3D instead of drawing a flat top-down
                    // rect across a tilted card.
                    PvRectFilled(dl, ImVec2(a.x + S(3.0f), a.y + lift + S(4.0f)),
                                 ImVec2(z.x + S(3.0f), z.y + lift + S(4.0f)),
                                 theme::U32(theme::HEX_BLACK, 0.38f), S(4.0f));
                    RimEmbersCell(dl, a, z, (float)ImGui::GetTime(),
                                  ((uint32_t)controller << 20) ^ ((uint32_t)la << 12) ^ eff_seq,
                                  1.0f);
                    draw_mn = a; draw_mx = z;      // the rim must follow the card
                    card_raised = true;
                }
            }

            // ── Attack-TARGET raise ──────────────────────────────────────────
            // The monster on the receiving end of the current battle pops up off
            // the board too, with the same crimson embers on its rim, so the two
            // cards actually fighting read as a pair: attacker lifted and burning
            // on one side, defender lifted and burning on the other. The link-up
            // tether drawn in the overlay pass joins them.
            //
            // Unlike the attacker, this zone is NOT suppressed — the defender is
            // standing its ground, so the cell keeps drawing its own card and only
            // the rect it draws into moves. It also keeps whatever position and
            // rotation it already had (a set or defence-position monster stays
            // sideways), because only a/z change here.
            //
            // Keyed on the swing's target SNAPSHOT rather than a live query, for
            // the same reason the attacker is: the core can retire the attack in
            // the buffer that opens the damage step, and the defender must not
            // drop flat a frame before the strike reaches it. Direct attacks have
            // no target monster, hence the atk_swing_dir_ guard.
            if (!card_raised && eff_loc != 0 && settings::AttackSwingEnabled() &&
                atk_swing_on_ && !atk_swing_dir_ &&
                controller == atk_swing_tcon_ &&
                (uint8_t)(eff_loc & 0x7F) == (uint8_t)(atk_swing_tloc_ & 0x7F) &&
                eff_seq == atk_swing_tseq_) {
                float w = z.x - a.x, h = z.y - a.y;
                float g = 0.06f;
                float lift = h * 0.05f;
                a.x -= w * g * 0.5f; z.x += w * g * 0.5f;
                a.y -= h * g * 0.5f + lift; z.y += h * g * 0.5f - lift;
                PvRectFilled(dl, ImVec2(a.x + S(3.0f), a.y + lift + S(4.0f)),
                             ImVec2(z.x + S(3.0f), z.y + lift + S(4.0f)),
                             theme::U32(theme::HEX_BLACK, 0.38f), S(4.0f));
                // Seeded off the TARGET key (and stirred, so a defender never ends
                // up in lockstep with the attacker across from it) and scaled by
                // the attacker's wind-back, so both rims ignite together.
                float emk = (atk_swing_st_ >= 0.0f) ? 1.0f : atk_swing_ld_;
                RimEmbersCell(dl, a, z, (float)ImGui::GetTime(),
                              0x9E3779B9u ^ ((uint32_t)controller << 20) ^
                              ((uint32_t)(eff_loc & 0x7F) << 12) ^ eff_seq, emk);
                draw_mn = a; draw_mx = z;
                card_raised = true;
            }
            (void)card_raised;

            // ── Negated-card feedback ────────────────────────────────────────
            // Two sources light a card as negated: a lingering STATUS_DISABLED
            // (c.negated, steady) and a one-shot activation-negate pulse
            // (neg_pulse_, transient). Either one greys + stamps the card (drawn
            // below); a fresh transition also sparks + shakes it. Keyed per zone.
            bool neg_show = c.negated;
            if (eff_loc != 0) {
                uint32_t zkey = ((uint32_t)controller << 16) |
                                (((uint32_t)eff_loc & 0xFF) << 8) |
                                ((uint32_t)eff_seq & 0xFF);
                bool was_neg = (neg_prev_.count(zkey) && neg_prev_[zkey]);
                if (c.negated && !was_neg &&                 // false → true
                    ImGui::GetFrameCount() > g_neg_quiet_until &&
                    NegZapFresh(zkey, (float)ImGui::GetTime())) {
                    sfx::Play(sfx::Id::Negate);
                    neg_shake_[zkey] = (float)ImGui::GetTime() + 0.40f;
                }
                neg_prev_[zkey] = c.negated ? 1 : 0;
                float now = (float)ImGui::GetTime();
                // Transient activation-negate stamp still showing?
                auto pit = neg_pulse_.find(zkey);
                if (pit != neg_pulse_.end()) {
                    if (now < pit->second) neg_show = true;
                    else                   neg_pulse_.erase(pit);
                }
                auto sit = neg_shake_.find(zkey);
                if (sit != neg_shake_.end()) {
                    float rem = sit->second - now;           // seconds left
                    if (rem > 0.0f) {
                        // Decaying sine: ~5px swing, fading over the 0.40s window.
                        float amp = S(5.0f) * (rem / 0.40f);
                        float dx  = sinf(now * 52.0f) * amp;
                        a.x += dx; z.x += dx;
                    } else {
                        neg_shake_.erase(sit);
                    }
                }
            }
            // Remember this card's on-screen center so animations can source from
            // its true position even after it leaves its zone.
            card_pos_.push_back({ c.id, (mn.x+mx.x)*0.5f, (mn.y+mx.y)*0.5f });
            // If a fly-in animation is carrying a card INTO this exact zone, don't
            // draw the static card — the animation lands it. Match the animation's
            // DESTINATION ZONE (location + sequence + controller), NOT the passcode.
            // Passcode matching hid every other copy of a same-named card (a copy
            // sitting in the GY/field would blink out whenever you summoned one);
            // zone matching pins the suppression to the single card actually landing.
            bool  in_flight   = false;
            float host_remain = 0.0f;     // time until the inbound card lands
            float host_wait   = 0.0f;     // time until a DELAYED inbound card even launches
            for (auto& mv : move_anims_) {
                if (mv.dst_loc == (uint8_t)eff_loc && mv.dst_seq == eff_seq &&
                    mv.dst_con == controller && mv.t < mv.dur) {
                    in_flight   = true;
                    host_remain = mv.dur - mv.t;
                    host_wait   = (mv.t < 0.0f) ? -mv.t : 0.0f;
                    break;
                }
            }
            // ── Xyz materials (overlay units) ────────────────────────────────
            // Processed OUTSIDE the in-flight gate on purpose: during an Xyz
            // Summon the host is still flying in from the Extra Deck when the
            // state already shows the materials attached. Gating this block on
            // the host's landing made every material VANISH from its zone for
            // the whole flight and only fly under the host afterwards. Now the
            // materials spawn their fly-ins immediately — timed to land exactly
            // when the host lands — so the whole summon animates as one motion.
            // (Only the STATIC sliver draw waits for the host; see below.)
            // Zone key matches the neg_prev_ scheme.
            uint32_t ozkey = ((uint32_t)controller << 16) |
                             (((uint32_t)eff_loc & 0xFF) << 8) |
                             ((uint32_t)eff_seq & 0xFF);
            if (!c.overlays.empty()) {
                int n = (int)c.overlays.size();
                float hw = z.x - a.x;                  // host width
                float hh = z.y - a.y;                  // host height
                float matw = hw;                       // FULL card size (EdoPro) —
                float math = hh;                       // materials match the host
                float cxm = (a.x + z.x) * 0.5f;        // host horizontal center
                float matx = cxm - matw * 0.5f;
                // Deepest poke below the host. Halved from 0.13 — the stack was
                // spilling too far down off the bottom of the Xyz monster, so each
                // material now tapers down by half the distance it used to. stepY
                // is peek/n, so halving peek halves both the per-card increment and
                // the total overhang in one number.
                float peek = hh * 0.065f;
                float stepY = peek / (float)n;         // per-card increment
                // Which materials are genuinely NEW this frame (should fly in)
                // versus already-attached statics.
                auto& prevOv = overlay_prev_[ozkey];
                uint8_t mat_dst_loc = (uint8_t)(0x80 | (eff_loc & 0x7F));
                for (int k = n - 1; k >= 0; --k) {
                    uint32_t mid = c.overlays[k];
                    int tw=0, th=0; ImTextureID mtex = textures::Get(mid, &tw, &th);
                    float offY = stepY * (float)(k + 1);
                    ImVec2 mmn(matx, a.y + offY);
                    ImVec2 mmx(matx + matw, a.y + offY + math);
                    // Record this material's on-screen center so that when it
                    // later detaches (e.g. to the GY), its fly-out animation can
                    // start from where it actually sat under the host — not the
                    // hand. Keyed by passcode like every other card_pos_ entry.
                    card_pos_.push_back({ mid, (mmn.x+mmx.x)*0.5f, (mmn.y+mmx.y)*0.5f });

                    // Newly attached this frame? Spawn a fly-in from wherever it
                    // actually came from — a field monster becoming material (Xyz
                    // Summon, materials fly from their own zones to stack under
                    // the new host) or a card being attached to an existing Xyz
                    // (e.g. Utopia-style "attach a monster" effects). MOVE already
                    // logs the source for both: direct-to-host attaches record
                    // to_loc=0x84-style (overlay bit | host base loc); materials
                    // gathered while the host itself is still landing record
                    // to_loc=0xC0 (overlay bit | EXTRA, a group key) — try both.
                    bool is_new = zones_primed_ &&
                        std::find(prevOv.begin(), prevOv.end(), mid) == prevOv.end();
                    if (is_new) {
                        engine::MoveRecord mr;
                        bool found = engine::FindRecentMove(mid, mat_dst_loc, mr) ||
                                    engine::FindRecentMove(mid, 0xC0, mr);
                        // Fallback source (matches spawn_field_arrival's default
                        // above): the hand center for whichever side this is —
                        // those exact locals are scoped to the arrival-detection
                        // block above, so recompute them here from fx/fy/fw/fh.
                        float sx = fx + fw * 0.5f;
                        float sy = (controller == me) ? (fy + fh * 0.92f) : (fy + fh * 0.06f);
                        if (found) {
                            float zx, zy;
                            if (zone_src(mr.from_con, mr.from_loc, mr.from_seq, zx, zy))
                                { sx = zx; sy = zy; }
                        }
                        MoveAnim ma;
                        ma.id = mid; ma.sx = sx; ma.sy = sy;
                        ma.ex = (mmn.x + mmx.x) * 0.5f; ma.ey = (mmn.y + mmx.y) * 0.5f;
                        ma.w = mmx.x - mmn.x; ma.h = mmx.y - mmn.y;
                        // ── EdoPro landing order ──────────────────────────────
                        // If the host is still WAITING to launch (its anim has a
                        // negative start — an Xyz summon), the material lands
                        // exactly when the host lifts off: the stack builds at the
                        // zone first, then the host arrives on top of it. If the
                        // host is already mid-flight (unusual flows), land with
                        // it; if the host is parked (attach effects), a standard
                        // short hop.
                        // ── Stay put until it is actually time to move ────────
                        // The material used to start travelling the instant the
                        // engine reported it attached, stretched across the whole
                        // host_wait — which on an Xyz Summon is most of a second.
                        // For all of it the card was mid-flight: drifting out of
                        // its own zone, and in 3D morphing toward the host zone's
                        // size and tilt, which for a host in the Extra Monster
                        // Zone is a row further away and therefore smaller. So a
                        // monster you had just selected as material visibly shrank
                        // and slid off its square while nothing had happened yet.
                        //
                        // It now HOLDS at its source for all but the last third of
                        // a second and then flies, landing on the same frame as
                        // before. The summon still reads as one motion — the stack
                        // still builds before the host descends onto it — but each
                        // material keeps its size, position and perspective right
                        // up until the moment it leaves.
                        ma.hold_at_src = true;

                        // Hand the flight its source zone outright. See
                        // MoveAnim::has_src_geom — the positional search this
                        // replaces is looking for a zone that, by this point,
                        // nothing is standing in.
                        if (found) {
                            float snx = 0.0f, sny = 0.0f;
                            if (zone_mat_xy(mr.from_con, mr.from_loc,
                                            mr.from_seq, snx, sny)) {
                                // zoneRect writes the shared g_pv_* projection
                                // state, and we are in the middle of the HOST's
                                // cell, which is still reading it. Save, ask,
                                // restore — anything less corrupts the host's
                                // own draw for the rest of this cell.
                                const bool   pv_was = g_pv_on;
                                const ImVec2 pv_mn  = g_pv_min, pv_mx = g_pv_max;
                                ImVec2 pv_q[4];
                                for (int qi = 0; qi < 4; ++qi) pv_q[qi] = g_pv_q[qi];

                                ImVec2 szmn, szmx;
                                zoneRect(snx, sny, szmn, szmx);
                                if (g_pv_on) {
                                    const ImVec2 sc((szmn.x + szmx.x) * 0.5f,
                                                    (szmn.y + szmx.y) * 0.5f);
                                    for (int qi = 0; qi < 4; ++qi)
                                        ma.src_off[qi] = ImVec2(g_pv_q[qi].x - sc.x,
                                                                g_pv_q[qi].y - sc.y);
                                    // Edge lengths, not the bbox — the same
                                    // measure g_zs uses, so a card sized from
                                    // here matches one sized from the zone log.
                                    auto len = [](const ImVec2& p, const ImVec2& q) {
                                        const float dx = q.x - p.x, dy = q.y - p.y;
                                        return std::sqrt(dx * dx + dy * dy);
                                    };
                                    ma.src_size = ImVec2(
                                        (len(g_pv_q[0], g_pv_q[1]) + len(g_pv_q[3], g_pv_q[2])) * 0.5f,
                                        (len(g_pv_q[0], g_pv_q[3]) + len(g_pv_q[1], g_pv_q[2])) * 0.5f);
                                } else {
                                    const float sw2 = (szmx.x - szmn.x) * 0.5f;
                                    const float sh2 = (szmx.y - szmn.y) * 0.5f;
                                    ma.src_off[0] = ImVec2(-sw2, -sh2);
                                    ma.src_off[1] = ImVec2( sw2, -sh2);
                                    ma.src_off[2] = ImVec2( sw2,  sh2);
                                    ma.src_off[3] = ImVec2(-sw2,  sh2);
                                    ma.src_size   = ImVec2(sw2 * 2.0f, sh2 * 2.0f);
                                }
                                ma.has_src_geom = true;
                                // Launch from that zone's own centre too, so the
                                // held card sits exactly where it was standing.
                                ma.sx = (szmn.x + szmx.x) * 0.5f;
                                ma.sy = (szmn.y + szmx.y) * 0.5f;

                                g_pv_on  = pv_was;
                                g_pv_min = pv_mn; g_pv_max = pv_mx;
                                for (int qi = 0; qi < 4; ++qi) g_pv_q[qi] = pv_q[qi];
                            }
                        }

                        const float kMatFlight = 0.28f / settings::CardSpeedScale();
                        ma.t = 0.0f;
                        if (host_wait > kMatFlight) {
                            ma.dur = kMatFlight;
                            ma.t   = -(host_wait - kMatFlight);
                        }
                        else if (host_wait > 0.0f) ma.dur = std::max(0.20f, host_wait);
                        else if (in_flight)        ma.dur = std::max(0.28f, host_remain);
                        else                       ma.dur = CardFlightDur(ma.sx, ma.sy, ma.ex, ma.ey, fh);
                        ma.face_up = true; ma.defense = false;
                        ma.flip180 = (controller != me);
                        ma.dst_loc = mat_dst_loc; ma.dst_seq = eff_seq; ma.dst_con = controller;
                        // Summoned with it, it goes as a piece of night sky, and the host
                        // waits for the last one (see OrbsTime above). What was already
                        // under a material travels inside that material's.
                        if (host_wait > 0.0f && found && settings::CardAnimOn(settings::CardAnim::Material)) {
                            const uint8_t fl = (uint8_t)(mr.from_loc & 0x7F);
                            ma.ghost = true; ma.hold_at_src = false; ma.dur = 0.001f;
                            if (mr.from_loc & 0x80) ma.t = -host_wait;
                            else {
                                const bool board = fl == 0x04 || fl == 0x08;
                                ImVec2 q[4];
                                standing_quad(ma.sx, ma.sy, cw, ch, fl != 0x02, mid, board && (mr.from_pos & 0x0Au) != 0,
                                              fl == 0x04 && (mr.from_pos & 0x0Cu) != 0, q);
                                ma.t = -std::min(host_wait, dfx::MaterialOrb(dfx::Orb::Xyz, mid, !(board && (mr.from_pos & 0x0Au) != 0),
                                                                             (mr.from_con & 1) != me, q, ma.ex, ma.ey));
                            }
                        }
                        move_anims_.push_back(ma);
                    }
                    // While this material's own fly-in is still in progress, leave
                    // its spot empty — the animation lands it. Once LANDED it draws
                    // even if the host is still arriving: that's the visible stack
                    // the host descends onto (EdoPro order). Matched by passcode
                    // AND destination zone since several materials can share the
                    // same host at once.
                    bool flying = false;
                    for (auto& mv : move_anims_)
                        if (mv.id == mid && mv.dst_loc == mat_dst_loc &&
                            mv.dst_seq == eff_seq && mv.dst_con == controller &&
                            mv.t < mv.dur) { flying = true; break; }
                    if (flying) continue;

                    // Pv* throughout: the material ART already goes through the
                    // 3D-aware DrawCardFit, so drawing its drop shadow and gold rim
                    // with raw AddRect/AddRectFilled left the highlight standing
                    // upright while the card it belongs to lay on the tilted mat.
                    PvRectFilled(dl, ImVec2(mmn.x+S(1.5f),mmn.y+S(2.0f)),
                                     ImVec2(mmx.x+S(1.5f),mmx.y+S(2.0f)),
                                 theme::U32(theme::HEX_BLACK,0.55f), S(2.0f));
                    if (mtex) DrawCardFit(dl, mtex, tw, th, mmn, mmx);
                    else      PvRectFilled(dl, mmn, mmx, theme::U32(0x241830), S(2.0f));
                    PvRect(dl, mmn, mmx, theme::U32(theme::HEX_GOLD, 0.8f), S(2.0f), 0, S(1.3f));
                }
                prevOv = c.overlays;   // snapshot for next frame's comparison
            } else {
                // No materials on this card → drop any stale snapshot for the
                // zone, so the next Xyz host that lands here re-animates its
                // materials even if one shares a passcode with an old material.
                overlay_prev_.erase(ozkey);
            }
            // ── Astralay pile (dormant Astral monsters) ──────────────────────
            // A separate pile from Xyz overlay: same stacked poke-out, tinted
            // astral-violet. Newly scooped-up (a slide crossing) or freshly-rotated
            // (a swap) materials fly in from their source zone, mirroring the Xyz
            // material fly-in. A card holds either an overlay or an Astralay pile.
            if (!c.astralay.empty()) {
                int n = (int)c.astralay.size();
                float hw = z.x - a.x, hh = z.y - a.y;
                float matw = hw, math = hh;
                float cxm = (a.x + z.x) * 0.5f;
                float matx = cxm - matw * 0.5f;
                float peek = hh * 0.10f;      // was 0.14 — poke out below a bit less
                float stepY = peek / (float)n;
                float lift = hh * 0.06f;       // raise the whole pile so it clears the S/T zone
                auto& prevAs = astralay_prev_[ozkey];
                uint8_t mat_dst_loc = (uint8_t)(0x80 | (eff_loc & 0x7F));
                for (int k = n - 1; k >= 0; --k) {
                    uint32_t mid = c.astralay[k];
                    int tw = 0, th = 0; ImTextureID mtex = textures::Get(mid, &tw, &th);
                    float offY = stepY * (float)(k + 1);
                    ImVec2 mmn(matx, a.y + offY - lift);
                    ImVec2 mmx(matx + matw, a.y + offY + math - lift);
                    card_pos_.push_back({ mid, (mmn.x + mmx.x) * 0.5f, (mmn.y + mmx.y) * 0.5f });
                    // A scoop-up (slide) or a swap files a new card into the pile —
                    // fly it in from wherever the MOVE says it came (its field zone
                    // for a scooped monster, the old top's zone for a rotation).
                    bool is_new = zones_primed_ &&
                        std::find(prevAs.begin(), prevAs.end(), mid) == prevAs.end();
                    if (is_new) {
                        engine::MoveRecord mr;
                        float sx = fx + fw * 0.5f;
                        float sy = (controller == me) ? (fy + fh * 0.92f) : (fy + fh * 0.06f);
                        if (engine::FindRecentMove(mid, mat_dst_loc, mr)) {
                            float zx, zy;
                            if (zone_src(mr.from_con, mr.from_loc, mr.from_seq, zx, zy)) { sx = zx; sy = zy; }
                        }
                        MoveAnim ma;
                        ma.id = mid; ma.sx = sx; ma.sy = sy;
                        ma.ex = (mmn.x + mmx.x) * 0.5f; ma.ey = (mmn.y + mmx.y) * 0.5f;
                        ma.w = mmx.x - mmn.x; ma.h = mmx.y - mmn.y;
                        ma.t = 0.0f; ma.dur = CardFlightDur(ma.sx, ma.sy, ma.ex, ma.ey, fh);
                        ma.face_up = true; ma.defense = false;
                        ma.flip180 = (controller != me);
                        ma.dst_loc = mat_dst_loc; ma.dst_seq = eff_seq; ma.dst_con = controller;
                        move_anims_.push_back(ma);
                    }
                    bool flying = false;
                    for (auto& mv : move_anims_)
                        if (mv.id == mid && mv.dst_loc == mat_dst_loc &&
                            mv.dst_seq == eff_seq && mv.dst_con == controller &&
                            mv.t < mv.dur) { flying = true; break; }
                    if (flying) continue;
                    // Same Pv* treatment as the Xyz stack above — the violet glow,
                    // the shadow and the rim all ride the zone's 3D plane instead of
                    // floating flat over a tilted card.
                    PvRect(dl, ImVec2(mmn.x - S(1.5f), mmn.y - S(1.5f)),
                               ImVec2(mmx.x + S(1.5f), mmx.y + S(1.5f)),
                           theme::U32(0x9A6BFF, 0.35f), S(3.0f), 0, S(3.0f));
                    PvRectFilled(dl, ImVec2(mmn.x + S(1.5f), mmn.y + S(2.0f)),
                                     ImVec2(mmx.x + S(1.5f), mmx.y + S(2.0f)),
                                 theme::U32(theme::HEX_BLACK, 0.55f), S(2.0f));
                    if (mtex) DrawCardFit(dl, mtex, tw, th, mmn, mmx);
                    else      PvRectFilled(dl, mmn, mmx, theme::U32(0x1A1030), S(2.0f));
                    PvRect(dl, mmn, mmx, theme::U32(0x9A6BFF, 0.9f), S(2.0f), 0, S(1.5f));
                }
                prevAs = c.astralay;
            } else {
                astralay_prev_.erase(ozkey);
            }
            // ── Swing attack: this zone's card is the one doing the swinging ──
            // The overlay pass paints the attacker as a moving card, so its zone
            // has to go empty for the duration — otherwise a second, static copy
            // sits in the zone the whole time and the swing reads as a ghost
            // peeling off it. Same rule (and the same gate below) as a card that
            // is mid-flight into a zone. Kept as its own flag rather than folded
            // into in_flight, which also drives the Xyz-material fly-in timing.
            bool swing_hidden = (atk_swing_on_ && eff_loc != 0 &&
                                 controller == atk_swing_con_ &&
                                 (uint8_t)(eff_loc & 0x7F) == (uint8_t)(atk_swing_loc_ & 0x7F) &&
                                 eff_seq == atk_swing_seq_);
            if (in_flight || swing_hidden) {
                // Card is in-flight; leave the zone visually empty until it lands
                // (its materials — handled above — are flying with it).
            } else {
                // Only MONSTERS go sideways (defense / face-down-defense). Spells
                // and traps are always upright, face-up or set.
                const Card* cd = card_db::Find(c.id);
                uint32_t live_type0 = c.cur_type ? c.cur_type : (cd ? cd->type_raw : 0);
                // Use the LIVE type so a Trap Monster (a Trap acting as a monster in
                // the Monster Zone) gets the full monster treatment, and so a card's
                // current state drives the badge / stat / orientation decisions.
                bool is_monster = (live_type0 & TYPE_MONSTER) != 0;
                // ORIENTATION must not wait on the live type. c.defense is forced
                // false by EnginePlaceCard for every location other than the Monster
                // Zone, so a card sitting in an MZONE with c.defense set is a monster
                // by definition — including a Trap Monster, whose static DB type
                // carries no TYPE_MONSTER bit and whose live type only arrives with
                // the next RefreshFieldStats(). That refresh runs at the END of
                // engine::Process(), and a paced action pause returns before reaching
                // it, so the gap is a full pace (~0.4 s), not one frame. Gating the
                // turn on the type made a special-summoned Trap Monster fly in
                // sideways (spawn_field_arrival passes c.defense straight through,
                // ungated), land UPRIGHT for that gap, then snap sideways — the
                // attack-then-defense hiccup. Everything else here still keys off the
                // live type, so the badges/stats appear only once they are real.
                bool in_mzone = (uint8_t)(eff_loc & 0x7F) == 0x04;
                bool sideways = (is_monster || in_mzone) && c.defense;

                // ── Where the card really lands ──────────────────────────────
                // Only a sideways card needs this. An upright one fills its box,
                // so the zone rect already IS its footprint and leaving card_q
                // unset keeps the original code path untouched.
                if (sideways) {
                    // Same dimensions the draw below will use — a cache hit, and
                    // it has to be the CARD BACK for a set monster, whose art has
                    // a different aspect from the face.
                    int qtw = 0, qth = 0;
                    if (c.face_up) CardArt(z.y - a.y, c.id, &qtw, &qth);
                    else           CardBack(z.y - a.y, &qtw, &qth);

                    // CardOverlayQuad returns the CARD's own corners, and a quarter
                    // turn puts the card's top-left at the screen's bottom-left.
                    // Rotate into screen order. A rim outline wouldn't care — a
                    // closed quad is the same shape whichever corner you start
                    // from — but pvAimCard's bilinear map does: fed the card's own
                    // frame it would expand the glow rings along the wrong axis.
                    ImVec2 cq[4];
                    CardOverlayQuad(draw_mn, draw_mx, qtw, qth, true, cq);
                    for (int i = 0; i < 4; ++i) card_q[i] = cq[(i + 1) & 3];
                    card_q_ok = true;
                    card_bb_mn = card_bb_mx = card_q[0];
                    for (int i = 1; i < 4; ++i) {
                        if (card_q[i].x < card_bb_mn.x) card_bb_mn.x = card_q[i].x;
                        if (card_q[i].y < card_bb_mn.y) card_bb_mn.y = card_q[i].y;
                        if (card_q[i].x > card_bb_mx.x) card_bb_mx.x = card_q[i].x;
                        if (card_q[i].y > card_bb_mx.y) card_bb_mx.y = card_q[i].y;
                    }

                    // The hit shape comes off mn/mx, NOT draw_mn/draw_mx: a raise
                    // is itself a reaction to hover, so sizing the hit area to a
                    // raised card would let the card hold its own hover open.
                    CardOverlayQuad(mn, mx, qtw, qth, true, hit_q);
                    hit_q_ok = true;
                    // The button has to reach the card's overhanging ends. UNION
                    // with the zone rather than replace it — the strips above and
                    // below still belong to the zone, and they are what the dim
                    // zone-tier outline responds to. (Checked against the printed
                    // slot table first: in every row, in both view modes, the
                    // overhang stops well short of the neighbouring zone rect, so
                    // widening here cannot steal a neighbour's hover. Where two
                    // hit areas did overlap, ImGui gives the hover to the LAST
                    // item submitted, which is the zone drawn on top.)
                    for (int i = 0; i < 4; ++i) {
                        if (hit_q[i].x < hit_mn.x) hit_mn.x = hit_q[i].x;
                        if (hit_q[i].y < hit_mn.y) hit_mn.y = hit_q[i].y;
                        if (hit_q[i].x > hit_mx.x) hit_mx.x = hit_q[i].x;
                        if (hit_q[i].y > hit_mx.y) hit_mx.y = hit_q[i].y;
                    }
                }

                // ── A pool of its Attribute's light on the mat ───────────────
                // Under the card, so only the light around it shows.
                if (in_mzone && c.face_up && settings::CardAnimOn(settings::CardAnim::AttributeGlow)) {
                    const uint32_t at = c.cur_attr ? c.cur_attr : (cd ? cd->attr_raw : 0u);
                    ImVec2 gq[4] = { draw_mn, ImVec2(draw_mx.x, draw_mn.y), draw_mx, ImVec2(draw_mn.x, draw_mx.y) };
                    for (int i = 0; i < 4; ++i)
                        if (card_q_ok)    gq[i] = card_q[i];
                        else if (g_pv_on) gq[i] = PvMap(gq[i]);
                    dfx::PoolGlow(dl, gq, at, (float)eff_seq * 1.7f + (float)controller * 0.9f);
                }

                // ── Become-target blink: an effect just targeted this card → fade
                // it out/in 3× (EdoPro FadeCard) and ring it cyan (is_highlighting).
                ImU32 card_tint = IM_COL32_WHITE;
                bool  targeted  = false;
                if (target_t_ >= 0.0f && eff_loc != 0) {
                    uint8_t loc8 = (uint8_t)(eff_loc & 0xFF);
                    for (auto& t : target_cards_)
                        if (t.controller == controller && t.location == loc8 &&
                            t.sequence == eff_seq) { targeted = true; break; }
                }
                if (targeted) {
                    const float PER = 0.66f / 3.0f;             // three blinks
                    float ph  = fmodf(target_t_, PER) / PER;    // 0..1 within a blink
                    float dim = ph < 0.5f ? ph * 2.0f : 2.0f - ph * 2.0f;  // 0→1→0
                    int   av  = (int)(255.0f - dim * 205.0f);   // 255 → ~50 alpha
                    card_tint = IM_COL32(255, 255, 255, av);
                }

                // Confirm-reveal flip: when this face-down card was just made public,
                // briefly flip it up (showing its front) then set it back down. We
                // squash horizontally around the card centre and swap front/back at the
                // edge-on midpoint, so it reads as a real flip in the zone.
                // ── Turned face-up this frame? ───────────────────────────────
                // Compare with what this zone was showing on the previous frame.
                // Only the SAME card going from back to front counts: a card that
                // has just arrived has no record from last frame, so arrivals
                // (which have their own flight) never trigger this.
                float up_sx = 1.0f; bool up_front = true; float up_u = 1.0f; bool flipping_up = false;
                float pos_turn_u = -1.0f;   // 0..1 while this card is settling from an ATK<->DEF turn
                if (eff_loc != 0) {
                    const uint32_t zk = ZoneKey(controller, eff_loc, eff_seq);
                    const int fc = ImGui::GetFrameCount();
                    ZoneFace& zf = g_zone_face[zk];
                    if (zf.frame == fc - 1 && zf.id == c.id && !zf.face_up && c.face_up) {
                        bool have = false;
                        for (auto& ff : g_face_flips) if (ff.key == zk) { ff.t = 0.0f; have = true; }
                        if (!have) g_face_flips.push_back(FaceFlip{ zk, 0.0f });
                    }
                    // Same card, same face, different battle position → it turned.
                    // (A flip that also changes position is left to the flip above;
                    // two animations on one card would only muddy both.)
                    if (zf.frame == fc - 1 && zf.id == c.id && zf.face_up == c.face_up &&
                        zf.defense != sideways) {
                        bool ptn_have = false;
                        for (auto& ptn : g_pos_turns) if (ptn.key == zk) { ptn.t = 0.0f; ptn_have = true; }
                        if (!ptn_have) g_pos_turns.push_back(FaceFlip{ zk, 0.0f });
                    }
                    zf.id = c.id; zf.face_up = c.face_up; zf.frame = fc; zf.defense = sideways;
                    // Squash-and-settle: the card arrives in its new position at
                    // ~88% and eases out to full size with a slight overshoot.
                    // Scaled about the centre of a/z, which both card draws (and
                    // their 3D paths) already honour — the confirm flip and the
                    // negate shake move the same rect.
                    for (const auto& ptn : g_pos_turns) {
                        if (ptn.key != zk) continue;
                        float ptn_u = ptn.t / kPosTurnDur;
                        if (ptn_u < 0.0f) ptn_u = 0.0f;
                        if (ptn_u < 1.0f) {
                            pos_turn_u = ptn_u;
                            // A REAL quarter turn now, on the mat's plane (see
                            // DrawCardFitTurn): eased, and heading whichever way
                            // the card is going — toward sideways when it just
                            // went to Defense, back upright when it went to Attack.
                            {
                                const float ptn_e = ptn_u * ptn_u * (3.0f - 2.0f * ptn_u);
                                g_card_turn = sideways ? ptn_e : 1.0f - ptn_e;
                            }
                            // It lifts a hair off the table mid-turn.
                            const float ptn_sc = 1.0f + 0.05f * std::sin(ptn_u * 3.14159265f);
                            const float ptn_cx = (a.x + z.x) * 0.5f, ptn_cy = (a.y + z.y) * 0.5f;
                            const float ptn_hw = (z.x - a.x) * 0.5f * ptn_sc;
                            const float ptn_hh = (z.y - a.y) * 0.5f * ptn_sc;
                            a = ImVec2(ptn_cx - ptn_hw, ptn_cy - ptn_hh);
                            z = ImVec2(ptn_cx + ptn_hw, ptn_cy + ptn_hh);
                        }
                        break;
                    }
                    if (c.face_up) {
                        for (const auto& ff : g_face_flips) {
                            if (ff.key != zk) continue;
                            up_u = ff.t / kFaceFlipDur;
                            if (up_u < 0.0f) up_u = 0.0f;
                            if (up_u < 1.0f) {
                                flipping_up = true;
                                // Ease the turn: quick through the edge-on point.
                                const float h = up_u * up_u * (3.0f - 2.0f * up_u);
                                if (h < 0.5f) { up_sx = 1.0f - h * 2.0f; up_front = false; }
                                else          { up_sx = (h - 0.5f) * 2.0f; up_front = true; }
                            }
                            break;
                        }
                    }
                }
                uint32_t flip_code = 0; float flip_sx = 1.0f; bool flip_front = false;
                bool flipping = !c.face_up &&
                                ConfirmFlipAt(controller, (uint8_t)(eff_loc & 0xFF),
                                              eff_seq, flip_code, flip_sx, flip_front);
                if (flipping_up) {
                    // The card lifts a touch as it turns, and the turn throws
                    // light: a bright edge at the midpoint, a fading glow after.
                    const float lift = std::sin(up_u * 3.14159265f);
                    const float grow = 1.0f + 0.07f * lift;
                    const float cxm = (a.x + z.x) * 0.5f, cym = (a.y + z.y) * 0.5f;
                    const float hw = (z.x - a.x) * 0.5f * up_sx * grow;
                    const float hh = (z.y - a.y) * 0.5f * grow;
                    ImVec2 a2(cxm - std::max(0.5f, hw), cym - hh), z2(cxm + std::max(0.5f, hw), cym + hh);
                    if (up_front) {
                        int tw=0, th=0; ImTextureID tex = CardArt(z2.y - a2.y, c.id, &tw, &th);
                        if (tex) {
                            g_card_foil = duel::FoilFor(controller, c);
                            if (sideways) DrawCardFitRotated(dl, tex, tw, th, a2, z2, card_tint, controller != me);
                            else          DrawCardFit(dl, tex, tw, th, a2, z2, card_tint, controller != me);
                            g_card_foil = 0;
                        }
                    } else {
                        int bw=0, bh=0; ImTextureID back = CardBack(z2.y - a2.y, &bw, &bh);
                        if (back) { if (sideways) DrawCardFitRotated(dl, back, bw, bh, a2, z2, card_tint);
                                    else          DrawCardFit(dl, back, bw, bh, a2, z2, card_tint); }
                    }
                    const float edge = 1.0f - std::fabs(up_u - 0.5f) * 2.0f;      // peaks edge-on
                    // Through PvRect / PvRectFilled so the turn's light lies on the
                    // zone's projected quad in 3D like the card under it; in Top
                    // Down those are the same AddRect calls as before.
                    if (edge > 0.0f)
                        PvRectFilled(dl, ImVec2(cxm - S(1.5f) - hw * 0.15f, a2.y), ImVec2(cxm + S(1.5f) + hw * 0.15f, z2.y),
                                     IM_COL32(255, 244, 214, (int)(200.0f * edge * edge)), S(2.0f));
                    if (up_front) {
                        const float gl = 1.0f - (up_u - 0.5f) * 2.0f;             // 1 → 0 over the 2nd half
                        PvRectFilled(dl, a2, z2, IM_COL32(255, 240, 205, (int)(110.0f * gl * gl)), S(3.0f));
                        PvRect(dl, ImVec2(a2.x - S(2.0f), a2.y - S(2.0f)), ImVec2(z2.x + S(2.0f), z2.y + S(2.0f)),
                               IM_COL32(255, 220, 150, (int)(200.0f * gl)), S(4.0f), 0, S(1.5f));
                        dfx::FlipGlint(dl, a2, z2, up_u, sideways);   // a glint runs across the opening face
                    }
                } else if (flipping) {
                    float cxm = (a.x + z.x) * 0.5f, hw = (z.x - a.x) * 0.5f * flip_sx;
                    ImVec2 a2(cxm - hw, a.y), z2(cxm + hw, z.y);
                    if (flip_front) {
                        uint32_t fid = c.id ? c.id : flip_code;
                        int tw=0, th=0; ImTextureID tex = CardArt(z2.y - a2.y, fid, &tw, &th);
                        g_card_foil = duel::FoilFor(controller, c);
                        if (sideways) DrawCardFitRotated(dl, tex, tw, th, a2, z2, card_tint, controller != me);
                        else          DrawCardFit(dl, tex, tw, th, a2, z2, card_tint, controller != me);
                        g_card_foil = 0;
                    } else {
                        // The back half of the flip peeks too. Without this a card
                        // already showing its art through the peek blinked to a
                        // plain back for the first half of every Book-of-Moon flip
                        // and back again — the one moment the card is being made
                        // public is not the moment to hide it harder.
                        float fpeek_a = 1.0f;
                        if (FaceDownPeek(c, controller, (uint8_t)(eff_loc & 0xFF))) {
                            uint32_t pid = c.id ? c.id : flip_code;
                            int tw=0, th=0; ImTextureID tex = CardArt(z2.y - a2.y, pid, &tw, &th);
                            if (tex) {
                                g_card_foil = duel::FoilFor(controller, c);
                                if (sideways) DrawCardFitRotated(dl, tex, tw, th, a2, z2, card_tint, controller != me);
                                else          DrawCardFit(dl, tex, tw, th, a2, z2, card_tint, controller != me);
                                g_card_foil = 0;
                                fpeek_a = FaceDownPeekBackAlpha((float)ImGui::GetTime());
                            }
                        }
                        const ImU32 ftint = (fpeek_a >= 1.0f)
                                          ? card_tint : WithAlphaScaled(card_tint, fpeek_a);
                        int bw=0, bh=0; ImTextureID back = CardBack(z2.y - a2.y, &bw, &bh);
                        if (back) { if (sideways) DrawCardFitRotated(dl, back, bw, bh, a2, z2, ftint);
                                    else          DrawCardFit(dl, back, bw, bh, a2, z2, ftint); }
                        else dl->AddRectFilled(a2, z2, theme::U32(0x1A1226, fpeek_a), S(2.0f));
                    }
                } else if (!c.face_up) {
                    // Face-down: draw the card-back sprite (rotated if a monster in
                    // defense). Fall back to a darkened panel if the sprite missing.
                    //
                    // With Face-Down Shown on and this card's identity already ours,
                    // the FRONT is laid down first and the back drawn over it at a
                    // breathing opacity, so the art reads through without the card
                    // ever stopping being a Set card. peek_a carries the back layer's
                    // opacity to BOTH the sprite path and the missing-sprite fallback
                    // — the fallback paints two opaque rects, which would otherwise
                    // bury the front we just drew.
                    float peek_a = 1.0f;
                    if (FaceDownPeek(c, controller, (uint8_t)(eff_loc & 0xFF))) {
                        int tw=0, th=0; ImTextureID tex = CardArt(z.y - a.y, c.id, &tw, &th);
                        if (tex) {
                            // Exactly the geometry this card would have face-up —
                            // same rect, same sideways rotation for a defense
                            // monster, same 180° for the opponent's side — so the
                            // peek is a window onto the real card rather than a
                            // differently-posed copy of it.
                            g_card_foil = duel::FoilFor(controller, c);
                            if (sideways) DrawCardFitRotated(dl, tex, tw, th, a, z, card_tint, controller != me);
                            else          DrawCardFit(dl, tex, tw, th, a, z, card_tint, controller != me);
                            g_card_foil = 0;
                            peek_a = FaceDownPeekBackAlpha((float)ImGui::GetTime());
                        }
                    }
                    const ImU32 back_tint = (peek_a >= 1.0f)
                                          ? card_tint : WithAlphaScaled(card_tint, peek_a);
                    int bw=0, bh=0; ImTextureID back = CardBack(z.y - a.y, &bw, &bh);
                    if (back) {
                        if (sideways) DrawCardFitRotated(dl, back, bw, bh, a, z, back_tint);
                        else          DrawCardFit(dl, back, bw, bh, a, z, back_tint);
                    } else {
                        dl->AddRectFilled(a, z, theme::U32(0x1A1226, peek_a), S(2.0f));
                        dl->AddRectFilled(a, z, theme::U32(theme::HEX_BLACK, 0.45f * peek_a), S(2.0f));
                    }
                } else {
                    int tw=0, th=0; ImTextureID tex = CardArt(z.y - a.y, c.id, &tw, &th);
                    g_card_foil = duel::FoilFor(controller, c);
                    if (sideways) DrawCardFitRotated(dl, tex, tw, th, a, z, card_tint, controller != me);
                    else          DrawCardFit(dl, tex, tw, th, a, z, card_tint, controller != me);
                    g_card_foil = 0;

                    // ── Close-up art (queued here, drawn in the overlay pass) ──
                    // Monster Zones + the Extra Monster Zone only (both are
                    // LOCATION_MZONE, the EMZ being sequences 5-6), and only on a
                    // face-up card — a set monster must not leak its artwork.
                    // Anchored to `a`/`z`, which already carry this frame's raise
                    // (equip pair, attack pick, attack target) and, in 3D, get
                    // warped onto the zone's real plane below — so the close-up
                    // follows the card rather than tracking the zone. Queued
                    // instead of drawn because it extends upward past the card and
                    // the next zone's card would paint straight over it.
                    if (is_monster && c.id != 0 && g_cudn < 16 &&
                        (uint8_t)(eff_loc & 0x7F) == 0x04 &&
                        settings::CloseupArtsEnabled()) {
                        CloseupDraw& cu = g_cud[g_cudn];
                        if (g_pv_on) {
                            cu.q[0] = PvMap(a);
                            cu.q[1] = PvMap(ImVec2(z.x, a.y));
                            cu.q[2] = PvMap(z);
                            cu.q[3] = PvMap(ImVec2(a.x, z.y));
                        } else {
                            cu.q[0] = a;
                            cu.q[1] = ImVec2(z.x, a.y);
                            cu.q[2] = z;
                            cu.q[3] = ImVec2(a.x, z.y);
                        }
                        cu.code = c.id;
                        // Idle hover: a small bob, phase-offset per zone so a full
                        // field doesn't breathe in lockstep.
                        float cph = (float)(((uint32_t)controller * 7u + eff_seq * 3u) % 13u) * 0.48f;
                        cu.bob = 0.015f * std::sin((float)ImGui::GetTime() * 1.6f + cph);
                        ++g_cudn;
                    }
                }
                // Soft warm rim on a card that has just turned, fading as it
                // settles. cardRim, so a defender gets it on its own sideways quad.
                if (pos_turn_u >= 0.0f) {
                    const float ptn_f = (1.0f - pos_turn_u) * (1.0f - pos_turn_u);
                    cardRim(IM_COL32(255, 232, 190, (int)(170.0f * ptn_f)), S(1.0f) + S(2.0f) * ptn_f);
                }
                if (targeted)   // cyan target ring over the blinking card
                    // cardRim, like every other rim below the card draw: this is
                    // the ring the pendulum procedure paints on each scale, and as
                    // a raw AddRect on the ZONE rect it stayed a flat upright
                    // rectangle while the scale itself lay on the tilted mat — and
                    // on a defense monster it framed the zone instead of the card.
                    cardRim(IM_COL32(90, 230, 255, 235), S(2.6f));

                // ── Negated overlay: desaturating grey wash + the red "no" stamp,
                // sized to the card and centred. Drawn over the art (shaken a/z),
                // so the symbol rides along with the shake. Shown for as long as
                // the core reports the card disabled.
                if (neg_show && c.face_up) {
                    // Match the card's ACTUAL drawn rect. A defense monster is turned
                    // 90° by DrawCardFitRotated, which keeps the upright fit size and
                    // rotates it — so the drawn card's half-extents SWAP. Washing a/z
                    // straight left the grey standing upright while the card lay
                    // sideways, overhanging it above and below and falling short at
                    // the ends. (A 90° turn stays axis-aligned, so this is still a
                    // rect — no quad needed.)
                    ImVec2 wa = a, wz = z;
                    if (sideways) {
                        // The card's UPRIGHT drawn size, whichever mode we're in —
                        // then swap the extents, because the turn is what makes the
                        // card wide and short.
                        float nuw = 0.0f, nuh = 0.0f;
                        int ntw = 0, nth = 0;
                        CardArt(z.y - a.y, c.id, &ntw, &nth);   // same dims the draw used
                        if (g_pv_on) {
                            // 3D: an upright card is quad-sized, so that (scaled by
                            // how much of the bbox a/z spans) is the reference. Do NOT
                            // aspect-fit here and do NOT measure in bbox space — both
                            // would disagree with what DrawCardFitRotated just drew.
                            float nqw = 0.0f, nqh = 0.0f;
                            PvQuadSize(nqw, nqh);
                            float naw = g_pv_max.x - g_pv_min.x;
                            float nah = g_pv_max.y - g_pv_min.y;
                            if (nqw > 0.0f && nqh > 0.0f && naw > 0.0f && nah > 0.0f) {
                                // Short axis from the zone depth × the art aspect,
                                // exactly as DrawCardFitRotated's hv does — using nqw
                                // here would leave the wash taller than the card.
                                nuw = PvSideShort(nqh, ntw, nth) * ((z.x - a.x) / naw);
                                nuh = nqh * ((z.y - a.y) / nah);
                            }
                        }
                        if (nuw <= 0.0f || nuh <= 0.0f) {
                            if (ntw > 0 && nth > 0) {
                                float nbw = z.x - a.x, nbh = z.y - a.y;
                                float nsc = (nbw / ntw < nbh / nth) ? nbw / ntw
                                                                    : nbh / nth;  // upright fit
                                nuw = ntw * nsc; nuh = nth * nsc;
                            }
                        }
                        if (nuw > 0.0f && nuh > 0.0f) {
                            float ncx = (a.x + z.x) * 0.5f, ncy = (a.y + z.y) * 0.5f;
                            wa = ImVec2(ncx - nuh * 0.5f, ncy - nuw * 0.5f);  // ← swapped
                            wz = ImVec2(ncx + nuh * 0.5f, ncy + nuw * 0.5f);
                        }
                    }
                    // The card's ACTUAL four screen corners, TL,TR,BR,BL. The wash
                    // used to be a plain AddRectFilled(wa, wz): in Top Down that IS
                    // the card, but in 3D Perspective the card is a warped quad and an
                    // axis-aligned rect is only its BOUNDING BOX. On your own (near)
                    // side the slot barely leans, so the two nearly coincide and it
                    // read as fine; on the opponent's (far) side the lean is at its
                    // strongest and the grey stood up as a flat top-down rectangle
                    // over a tilted card — overhanging it on the wide side, falling
                    // short on the narrow one. Every other rim in this block (the cyan
                    // target ring immediately above, the hover/chain rims below) has
                    // gone through PvRect for exactly this reason; the wash never did.
                    ImVec2 wqd[4]; bool wq_ok = false;
                    if (g_pv_on) {
                        if (!sideways) {
                            // Upright: DrawCardFit's 3D path maps the WHOLE rect onto
                            // the quad, so these same four bbox corners pushed through
                            // PvMap are the card's own corners exactly — no squeeze,
                            // because the full rect is the one case where PvMap's
                            // horizontal factor cancels.
                            wqd[0] = PvMap(a);
                            wqd[1] = PvMap(ImVec2(z.x, a.y));
                            wqd[2] = PvMap(z);
                            wqd[3] = PvMap(ImVec2(a.x, z.y));
                            wq_ok = true;
                        } else {
                            // Sideways: must NOT go through PvMap. That map carries a
                            // shear-dependent horizontal squeeze which only cancels for
                            // the full rect (see PvMapUV's note), so a TURNED rect
                            // pushed through it comes out ~81% wide on a strongly
                            // leaning slot — the very defect DrawCardFitRotated was
                            // rewritten to avoid. Rebuild the quad in the zone's own
                            // (u,v) from the same numbers that draw used, so the wash
                            // IS that geometry instead of an approximation of it.
                            int wgtw = 0, wgth = 0;
                            CardArt(z.y - a.y, c.id, &wgtw, &wgth);   // same dims
                            float wgq_w = 0.0f, wgq_h = 0.0f;
                            PvQuadSize(wgq_w, wgq_h);
                            float wgb_w = g_pv_max.x - g_pv_min.x;
                            float wgb_h = g_pv_max.y - g_pv_min.y;
                            if (wgq_w > 0.0f && wgq_h > 0.0f &&
                                wgb_w > 0.0f && wgb_h > 0.0f) {
                                float wgcu = ((a.x + z.x) * 0.5f - g_pv_min.x) / wgb_w;
                                float wgcv = ((a.y + z.y) * 0.5f - g_pv_min.y) / wgb_h;
                                float wgru = (z.x - a.x) / wgb_w;   // rect size, rel. bbox
                                float wgrv = (z.y - a.y) / wgb_h;
                                float wghu = (wgq_h * wgrv) * 0.5f / wgq_w;
                                float wghv = PvSideShort(wgq_h, wgtw, wgth)
                                             * wgru * 0.5f / wgq_h;
                                wqd[0] = PvMapUV(wgcu - wghu, wgcv - wghv);
                                wqd[1] = PvMapUV(wgcu + wghu, wgcv - wghv);
                                wqd[2] = PvMapUV(wgcu + wghu, wgcv + wghv);
                                wqd[3] = PvMapUV(wgcu - wghu, wgcv + wghv);
                                wq_ok = true;
                            }
                        }
                    }
                    // The dim wash stays inline (the ATK/DEF badges below are meant
                    // to sit ON TOP of it) — only the stamp is deferred past the
                    // close-up pass, which is what actually reads as "negated".
                    if (wq_ok)
                        dl->AddQuadFilled(wqd[0], wqd[1], wqd[2], wqd[3],
                                          IM_COL32(36, 38, 46, 150));
                    else
                        dl->AddRectFilled(wa, wz, IM_COL32(36, 38, 46, 150), S(2.0f));
                    int nw = 0, nh = 0;
                    ImTextureID sym = textures::GetUI("status_negated", &nw, &nh);
                    if (sym) {
                        // Size off the SHORT side so the stamp is the same size
                        // whichever way the card lies (the long side would blow it up
                        // on a defense monster).
                        ImVec2 scc((wa.x + wz.x) * 0.5f, (wa.y + wz.y) * 0.5f);
                        float shortest = std::min(wz.x - wa.x, wz.y - wa.y);
                        if (wq_ok) {
                            // Centre and size on the CARD, not on its bounding box.
                            // Left on the bbox the stamp drifts off-centre and swells
                            // on the far side — the same error the wash had, and it
                            // would now visibly disagree with the corrected wash. The
                            // stamp itself stays an upright SQUARE: it is a symbol
                            // stamped on the card, and warping it onto the plane would
                            // trapezoid the circle (the rule the activation ring
                            // already follows). It also has to be baked here, because
                            // g_pv_on is long cleared by the time the deferred
                            // above-close-up pass actually draws it.
                            scc = ImVec2((wqd[0].x + wqd[1].x + wqd[2].x + wqd[3].x) * 0.25f,
                                         (wqd[0].y + wqd[1].y + wqd[2].y + wqd[3].y) * 0.25f);
                            float e0x = wqd[1].x - wqd[0].x, e0y = wqd[1].y - wqd[0].y;
                            float e1x = wqd[2].x - wqd[3].x, e1y = wqd[2].y - wqd[3].y;
                            float e2x = wqd[3].x - wqd[0].x, e2y = wqd[3].y - wqd[0].y;
                            float e3x = wqd[2].x - wqd[1].x, e3y = wqd[2].y - wqd[1].y;
                            float wgmw = (std::sqrt(e0x*e0x + e0y*e0y) +
                                          std::sqrt(e1x*e1x + e1y*e1y)) * 0.5f;
                            float wgmh = (std::sqrt(e2x*e2x + e2y*e2y) +
                                          std::sqrt(e3x*e3x + e3y*e3y)) * 0.5f;
                            if (wgmw > 0.0f && wgmh > 0.0f)
                                shortest = std::min(wgmw, wgmh);
                        }
                        float side = shortest * 0.62f;       // symbol ~62% of the card
                        QueueAboveCloseup(sym,
                                          ImVec2(scc.x - side * 0.5f, scc.y - side * 0.5f),
                                          ImVec2(scc.x + side * 0.5f, scc.y + side * 0.5f));
                    }
                }

                // ── Live ATK/DEF + Level/Rank/Link badge (face-up monsters) ──
                // ATK/DEF ALWAYS show: live values from the core when available,
                // else the printed values. WHITE = unchanged, YELLOW = boosted
                // above the printed value, RED = reduced below it. Links show ATK
                // only. A small badge in the top-left gives Level / Rank / Link #.
                if (is_monster && cd && c.face_up && (eff_loc & 0xFF) == 0x04) {
                    // Prefer LIVE values from the core; fall back to printed only
                    // when a live query hasn't populated yet.
                    uint32_t ltype = c.cur_type ? c.cur_type : cd->type_raw;
                    bool is_link = (ltype & TYPE_LINK) != 0;
                    bool is_xyz  = (ltype & TYPE_XYZ)  != 0;
                    int  llevel  = c.cur_level >= 0 ? c.cur_level : cd->level;
                    int  llink   = c.cur_link;
                    if (llink < 0) { llink = 0; uint32_t m = cd->link_markers;
                                     while (m) { llink += (int)(m & 1u); m >>= 1; } }
                    int  liveA = c.cur_atk  >= 0 ? c.cur_atk  : cd->atk;
                    int  liveD = c.cur_def  >= 0 ? c.cur_def  : cd->def;
                    int  baseA = c.base_atk >= 0 ? c.base_atk : cd->atk;
                    int  baseD = c.base_def >= 0 ? c.base_def : cd->def;
                    // Roll the printed numbers toward the live ones (and fire the
                    // buff/debuff cue) instead of snapping. curA/curD are DISPLAY
                    // values only — every rules decision still uses c.cur_*.
                    int  curA = liveA, curD = liveD;
                    StatDisplay(((uint32_t)controller   << 24)
                                | ((uint32_t)(eff_loc & 0xFFu) << 16)
                                | (eff_seq & 0xFFFFu),
                                c.id, c.cur_atk >= 0, liveA, liveD, curA, curD);
                    auto statCol = [](int cur, int base) -> ImU32 {
                        if (cur == base) return theme::U32(theme::HEX_WHITE);
                        return cur > base ? theme::U32(theme::HEX_GOLD)   // boosted → gold/yellow
                                          : theme::U32(0xE0322E);         // reduced → red
                    };
                    char atkbuf[16], defbuf[16];
                    std::snprintf(atkbuf, sizeof(atkbuf), "%s", StatStr(curA).c_str());
                    std::snprintf(defbuf, sizeof(defbuf), "%s", StatStr(curD).c_str());

                    ImFont* sf = fonts::Caption ? fonts::Caption : ImGui::GetFont();
                    // S(13), NOT sf->LegacySize. This is the trap theme.hpp's note
                    // on SB() describes, and it had every symptom that note lists.
                    //
                    // fonts::Caption is rasterised at 13 * theme::UI_SCALE == 26px,
                    // and LegacySize reports that rasterisation size. The explicit
                    // -size AddText overload draws at exactly the size it is given
                    // and never consults io.FontGlobalScale, so `fs` was 23.92px at
                    // EVERY window size — while the card cell it sits on is a pure
                    // fraction of the window height. Measured: the cell goes from
                    // 186px wide at 2160p to 41px at the 0.75 scale floor, and the
                    // ATK/DEF plate stayed within 8% of one width the whole way.
                    //
                    // It hid at 1440p, where g_ui_scale == 2.0 and S(13) == 26
                    // exactly — the one height at which the two bases agree, and
                    // the height this was written at. Aimer: "atk/def on monsters and
                    // the badges ... need to properly scale down with screen size."
                    //
                    // Everything else here was already on S(): the plate's padding,
                    // the badge's inset, its corner radius, its ring. That is what
                    // made it visibly WRONG rather than merely large — the plate's
                    // margins shrank around text that did not, so the numbers grew
                    // out through their own box.
                    //
                    // This one line carries the whole readout: the ATK and DEF
                    // numerals, the separator, the Level/Rank/Link badge's text and
                    // therefore its height — and, through rank_badge below, the Xyz
                    // material and Astralay count discs, which are derived from the
                    // badge precisely so they cannot be sized from a second basis.
                    float fs = S(13.f) * 0.92f;
                    const char* sep = " / ";
                    ImVec2 aSz = sf->CalcTextSizeA(fs, 99999.f, 0, atkbuf);
                    ImVec2 sSz = is_link ? ImVec2(0,0) : sf->CalcTextSizeA(fs, 99999.f, 0, sep);
                    ImVec2 dSz = is_link ? ImVec2(0,0) : sf->CalcTextSizeA(fs, 99999.f, 0, defbuf);
                    float total = aSz.x + sSz.x + dSz.x;
                    // Mirror the whole readout for the opponent, the way the board
                    // itself is mirrored: their stats sit along the edge of the card
                    // NEAREST you and their Level badge in the far corner, so from
                    // your seat you read ATK/DEF at the top of their card and the
                    // Level at its bottom-left. Yours is unchanged — stats along the
                    // bottom, Level top-left. Without the controller term both sides
                    // hugged the same corners, which put their numbers on the far
                    // side of the mat and read as a mistake rather than a mirror.
                    const bool meta_flip = ((int)(controller & 1) != me);
                    float bx = (mn.x + mx.x) * 0.5f - total * 0.5f;
                    float by = meta_flip ? (mn.y + S(3.f))
                                         : (mx.y - aSz.y - S(3.f));
                    // Queued past the close-up pass (plate first, then the numbers, so
                    // their order among themselves is unchanged): a tall close-up can
                    // reach the bottom of the card, and the live ATK/DEF must never be
                    // the thing it covers.
                    QueueAboveCloseupRectFilled(ImVec2(bx - S(5.f), by - S(1.5f)),
                                                ImVec2(bx + total + S(5.f), by + aSz.y + S(1.5f)),
                                                theme::U32(theme::HEX_BLACK, 0.62f), S(3.f));
                    float cxp = bx;
                    // Colour off the LIVE value, not the rolling one, so the tint
                    // states the OUTCOME the moment the roll starts (gold on the
                    // way up, red on the way down) instead of flipping partway
                    // through as the count crosses the printed stat.
                    QueueAboveCloseupText(sf, fs, ImVec2(cxp, by), statCol(liveA, baseA), atkbuf);
                    cxp += aSz.x;
                    if (!is_link) {
                        QueueAboveCloseupText(sf, fs, ImVec2(cxp, by), theme::U32(theme::HEX_WHITE), sep);
                        cxp += sSz.x;
                        QueueAboveCloseupText(sf, fs, ImVec2(cxp, by), statCol(liveD, baseD), defbuf);
                    }

                    // Level / Rank / Link badge, top-left corner (LIVE data).
                    char lvbuf[12];
                    if (is_xyz)       std::snprintf(lvbuf, sizeof(lvbuf), "R%d", llevel);
                    else if (is_link) std::snprintf(lvbuf, sizeof(lvbuf), "LK%d", llink);
                    else              std::snprintf(lvbuf, sizeof(lvbuf), "L%d", llevel);
                    ImVec2 lvs = sf->CalcTextSizeA(fs, 99999.f, 0, lvbuf);
                    const float lvh = lvs.y + S(4.f);
                    // This badge takes the card's own top-left corner outright,
                    // in both mirrorings, and the material/astralay count hangs
                    // INBOARD off it (see MaterialBadge's stack_up). Nothing has
                    // to be reserved for the count any more: growing inboard, it
                    // lands on the card's artwork rather than off the edge, and
                    // the earlier version's gap — which shifted one side's badge
                    // to make room at the corner — is what made the two fields
                    // read in opposite orders.
                    ImVec2 q0(mn.x + S(3.f),
                              meta_flip ? (mx.y - S(3.f) - lvh)
                                        : (mn.y + S(3.f)));
                    ImVec2 q1(q0.x + lvs.x + S(8.f), q0.y + lvh);
                    // Same treatment as the ATK/DEF plate — this badge sits in a
                    // corner, which is squarely inside where a close-up hovers.
                    QueueAboveCloseupRectFilled(q0, q1, theme::U32(0x140E1C, 0.86f), S(3.f));
                    QueueAboveCloseupRect(q0, q1, theme::U32(theme::HEX_GOLD, 0.8f), S(3.f), S(1.2f));
                    QueueAboveCloseupText(sf, fs, ImVec2(q0.x + S(4.f), q0.y + S(2.f)),
                                          theme::U32(theme::HEX_GOLD), lvbuf);
                    // Hand the material-count badge this badge's own metrics so it
                    // can sit below it and match its size at every UI scale.
                    rank_badge.top    = q0.y;
                    rank_badge.h      = q1.y - q0.y;
                    rank_badge.fs     = fs;
                    rank_badge.font   = sf;
                    // Which way the count hangs. Carried here rather than
                    // recomputed at the draw site because meta_flip is scoped to
                    // this block and the badge is drawn some hundreds of lines
                    // later — two independent derivations of the same mirroring
                    // is exactly how the pair would come apart again.
                    rank_badge.flip   = meta_flip;
                }

                // The battle log is pointing at this card.
                if (const float lk = c.log_tag ? LogLitFor(c.log_tag) : 0.0f; lk > 0.0f) {
                    ImVec2 lq[4];
                    CardOverlayQuad(mn, mx, 813, 1185, sideways, lq);
                    dfx::LogLight(lq, lk, c.log_tag == log_pin_tag_ ? (float)ImGui::GetTime() - log_pin_t_ : 9.0f);
                }

                // ── Counters: tokens down the card's right side ──────────────
                if (!c.counters.empty() && ((eff_loc & 0xFF) == 0x04 || (eff_loc & 0xFF) == 0x08)) {
                    ImVec2 cq[4];
                    CardOverlayQuad(mn, mx, 813, 1185, sideways, cq);
                    float top = cq[0].y, bot = cq[0].y, lo = cq[0].x, hi = cq[0].x;
                    for (const ImVec2& p : cq) { top = std::min(top, p.y); bot = std::max(bot, p.y); lo = std::min(lo, p.x); hi = std::max(hi, p.x); }
                    const float r = std::min(bot - top, hi - lo) * 0.215f;
                    const int   n = (int)c.counters.size();
                    const float step = std::min(r * 1.75f, (bot - top - 2.0f * r) / (float)std::max(1, n - 1));
                    for (int i = 0; i < n; ++i) {
                        const float y = (top + bot) * 0.5f + ((float)i - (float)(n - 1) * 0.5f) * step;
                        float x = lo;                        // where the card's right edge is at that height
                        for (int k = 0; k < 4; ++k) {
                            const ImVec2 &a0 = cq[k], &b0 = cq[(k + 1) & 3];
                            if ((a0.y - y) * (b0.y - y) <= 0.0f && std::fabs(b0.y - a0.y) > 0.01f)
                                x = std::max(x, a0.x + (b0.x - a0.x) * (y - a0.y) / (b0.y - a0.y));
                        }
                        dfx::Counter((int)(controller & 1), (int)(eff_loc & 0xFF), (int)eff_seq, c.id, c.counters[i].first, c.counters[i].second, x - r * 0.72f, y, r);
                    }
                }

                // ── Pendulum scale badge (a card sitting in a Pendulum Zone) ──
                // The scale actually IN FORCE in this zone, not "the card's scale":
                // a card's two printed scales need not match — several custom cards
                // deliberately differ — so the ZONE picks which one to read. Live
                // values from the core outrank the printed ones, since a scale can
                // be changed mid-duel.
                //
                // WHICH SEQUENCES. Under this build's rule set (DUEL_MODE_MR5, with
                // no DUEL_SEPARATE_PZONE) the core does NOT report a separate
                // Pendulum Zone: field::get_pzone_index returns seq*4, so a scaled
                // card arrives as an ordinary LOCATION_SZONE at sequence 0 (left) or
                // 4 (right) and never reaches stCell's pzone[] path at all. Keying
                // on 6/7 alone would have made this block dead code — the badge
                // would never once have drawn. 6/7 are still accepted so a
                // separate-pzone rule set needs no second edit here.
                //
                // Because 0 and 4 are also ordinary Spell/Trap zones, the PENDULUM
                // type bit is what says this is a scale rather than a Set trap. Live
                // type first: the core re-types a scaled Pendulum card as
                // TYPE_PENDULUM|TYPE_SPELL once the placement resolves.
                //
                // The zone's own gem sits on the scale's side of the card: the left
                // scale top-left in blue, the right scale top-right in red. The opponent's cards face
                // them, so theirs turns round with the card.
                const uint32_t pz_type = c.cur_type ? c.cur_type
                                                    : (cd ? (uint32_t)cd->type_raw : 0u);
                const bool pz_left  = (eff_seq == 0 || eff_seq == 6);
                const bool pz_right = (eff_seq == 4 || eff_seq == 7);
                if (cd && c.face_up && (eff_loc & 0xFF) == 0x08 &&
                    (pz_left || pz_right) && (pz_type & TYPE_PENDULUM)) {
                    const bool pscale_right = pz_right;
                    int pscale = pscale_right
                               ? (c.cur_rscale >= 0 ? c.cur_rscale : cd->rscale)
                               : (c.cur_lscale >= 0 ? c.cur_lscale : cd->scale);
                    if (pscale >= 0 && g_scale_gems < (int)IM_ARRAYSIZE(g_scale_gem)) {
                        ScaleGem& sp = g_scale_gem[g_scale_gems++];
                        ImVec2 cq[4];
                        CardOverlayQuad(mn, mx, 813, 1185, false, cq);
                        const int turn = ((int)(controller & 1) != me) ? 2 : 0;
                        for (int i = 0; i < 4; ++i) sp.q[i] = cq[(i + turn) & 3];
                        sp.right = pscale_right; sp.turned = turn != 0;
                        std::snprintf(sp.text, sizeof(sp.text), "%d", pscale);
                    }
                }
            }
        } else if (glyph) {
            // The mat already labels each empty zone, so we skip the glyph overlay
            // to keep the field art clean. (Piles still draw their own glyph/count.)
            (void)glyph;
        }
        // Does the card here have an activatable effect right now? (Only your
        // own cards — controller 0 — can be activated by you.) Try the exact
        // loc+seq match first, then fall back to matching by passcode+location so
        // a sequence-numbering mismatch can't hide the effect.
        // NOTE: not gated on controller==me. Some effects (EFFECT_FLAG_BOTH_SIDE —
        // e.g. a field spell either player may use) let you activate a card on the
        // OPPONENT'S side. The core lists those in your idle set with the card's
        // real controller, so we match by this cell's controller: your own cards
        // find your options, the opponent's field spell finds its BOTH_SIDE option.
        const engine::IdleAction* eff = nullptr;
        bool eff_is_material = false;
        if (c.id != 0 && eff_loc != 0) {
            eff = engine::ActivatableAt(eff_loc, eff_seq, controller);
            if (!eff) eff = engine::ActivatableByCodeAt(c.id, eff_loc, controller);
            // Last: an ignition effect of an Xyz material this monster hosts (your
            // own monsters only — materials aren't a both-side concept).
            if (!eff && controller == me) {
                eff = engine::ActivatableMaterialOn(eff_loc, eff_seq);
                if (eff) eff_is_material = true;
            }
        }
        if (eff) {
            // Effect usable → the same breathing white every other "act on this"
            // cue now wears. Green is gone from the activation language entirely:
            // it was doing this job, the chain job and the battle-phase job, all
            // in the same hue, so three different offers looked identical.
            const float et = (float)ImGui::GetTime();
            const float ep = QuickPulse(et);
            cardRim(theme::U32(theme::HEX_WHITE, 0.50f + 0.45f * ep),
                    S(2.0f) + S(1.4f) * ep);
        }

        // Can this monster change battle position right now (ATK↔DEF or flip-
        // summon a face-down)? Only your own monsters, in the Monster Zone.
        const engine::IdleAction* repo = nullptr;
        if (c.id != 0 && controller == me && (uint8_t)(eff_loc & 0xFF) == 0x04) {
            repo = engine::RepositionableAt(eff_loc, eff_seq);
            if (!repo) repo = engine::RepositionableByCodeAt(c.id, eff_loc);
        }
        // A repositionable monster with no pending effect gets a faint steel rim so
        // it reads as interactive without competing with the green effect glow.
        if (repo && !eff)
            cardRim(theme::U32(0x5B7DB0, 0.85f), S(2.0f));

        // Gemini re-summon: a face-up Gemini monster already on the field can be
        // Normal Summoned AGAIN to gain its effects. The core lists it in the idle
        // summonable set at its Monster-Zone location, so look it up by zone and, if
        // present, offer a "Summon" command on the monster (gold pulse, like any
        // summon cue). Only your own Monster-Zone cards.
        const engine::IdleAction* gsum = nullptr;
        if (c.id != 0 && controller == me && (uint8_t)(eff_loc & 0xFF) == 0x04) {
            gsum = engine::SummonableAt(eff_loc, eff_seq);
            if (!gsum) gsum = engine::SummonableByCodeAt(c.id, eff_loc);
        }
        if (gsum && !eff) {
            float t = (float)ImGui::GetTime();
            float pulse = 0.5f + 0.5f * std::sin(t * 4.0f);
            cardRim(theme::U32(theme::HEX_GOLD, 0.6f + 0.4f*pulse), S(2.6f));
        }

        // Field-anchored special summon: a face-up scale in the S/T zone enables a
        // Pendulum Summon; a monster in the Monster Zone may anchor another special
        // summon. Surface it with a violet glow + a menu command.
        const engine::IdleAction* pendsum = nullptr;
        uint8_t loc8c = (uint8_t)(eff_loc & 0xFF);
        if (c.id != 0 && controller == me && (loc8c == 0x08 || loc8c == 0x04)) {
            pendsum = engine::SpSummonableAt(eff_loc, eff_seq);
            if (!pendsum) pendsum = engine::SpSummonableByCodeAt(c.id, eff_loc);
        }
        if (pendsum)
            cardRim(theme::U32(0x9A5BE0), S(2.8f));

        // ── Battle Phase: attack / quick-effect on your monsters ─────────────
        // During the Battle Phase the core offers an attack (and sometimes a
        // quick effect) per monster. Your attackable monsters get a pulsing
        // crimson rim; clicking declares the attack (or opens a small menu if the
        // monster can also activate an effect). Opponent targeting afterwards
        // flows through the normal card-selection path.
        const engine::BattleAction* atk   = nullptr;
        const engine::BattleAction* bpeff = nullptr;
        if (c.id != 0 && eff_loc != 0 && controller == me) {
            uint8_t l8 = (uint8_t)(eff_loc & 0xFF);
            atk = engine::AttackableAt(l8, eff_seq, controller);
            // No by-code fallback here: with duplicate passcodes on the field a
            // by-code match resolves to the FIRST copy with that code regardless
            // of zone, so a non-attackable copy (already attacked, set, in defense)
            // would wrongly show the sword and, on click, declare the OTHER copy's
            // attack. The exact (location, sequence, controller) triple is the only
            // correct identity for "this specific monster may attack".
            bpeff = engine::BattleActivatableAt(l8, eff_seq, controller);
            if (!bpeff) bpeff = engine::BattleActivatableByCodeAt(c.id, l8);
        }
        if (bpeff && !atk) {   // BP quick effect only → same white as everywhere
            const float bt = (float)ImGui::GetTime();
            const float bp = QuickPulse(bt);
            cardRim(theme::U32(theme::HEX_WHITE, 0.50f + 0.45f * bp),
                    S(2.0f) + S(1.4f) * bp);
        }
        if (atk) {           // attackable → pulsing crimson rim
            float t = (float)ImGui::GetTime();
            float pulse = 0.5f + 0.5f * std::sin(t * 5.0f);
            cardRim(theme::U32(theme::HEX_CRIMSON_GLOW, 0.6f + 0.4f*pulse), S(2.8f));
            // EdoPro-style "can attack" sword: bobs up and down over the card.
            int sw = 0, sh = 0;
            ImTextureID sword = textures::GetUI("icons/attack_sword", &sw, &sh);
            if (!sword) sword = textures::GetUI("attack_sword", &sw, &sh);
            float cardw = mx.x - mn.x, cardh = mx.y - mn.y;
            float ccx = mn.x + cardw * 0.5f, ccy = mn.y + cardh * 0.5f;
            float bob = std::sin(t * 3.2f) * (cardh * 0.06f);   // gentle vertical bob
            if (sword && sw > 0 && sh > 0) {
                float ih = cardh * 0.52f;             // ~half the card height tall
                float iw = ih * (float)sw / (float)sh;
                ImVec2 imn(ccx - iw * 0.5f, ccy - ih * 0.5f + bob);
                ImVec2 imx(ccx + iw * 0.5f, ccy + ih * 0.5f + bob);
                // Queued rather than drawn here so the close-up pass can't bury it —
                // "this monster may attack" is the single most important thing on the
                // card. Shadow first, then the sword, so the order is preserved.
                QueueAboveCloseup(sword, ImVec2(imn.x+S(2.f), imn.y+S(2.f)),
                                  ImVec2(imx.x+S(2.f), imx.y+S(2.f)), IM_COL32(0,0,0,120));
                QueueAboveCloseup(sword, imn, imx);
            } else {
                // Fallback if the sprite is missing: a small bobbing chevron. Drawn
                // inline (it isn't a textured quad); only reachable with no sprite.
                float s = cardh * 0.10f;
                ImU32 gc = theme::U32(theme::HEX_GOLD, 0.95f);
                dl->AddTriangleFilled(ImVec2(ccx, ccy - s + bob),
                                      ImVec2(ccx - s*0.7f, ccy + bob),
                                      ImVec2(ccx + s*0.7f, ccy + bob), gc);
            }
        }

        // ── Chain window: activate a field effect ────────────────────────────
        // When the core opens a response (chain) window, your field cards with an
        // activatable effect glow green and can be clicked to activate — the same
        // affordance hand cards already have. Without this, a chain window whose
        // only options are on the field was invisible (nothing glowed) and the
        // board looked idle, so the player couldn't tell they had to pass it to
        // reach the next step (e.g. declaring attacks).
        // Match the chain window to the EXACT physical card: this card's own
        // effect, or a chainable Xyz material it is hosting — never a same-named
        // copy elsewhere (a hand/GY/other-zone copy used to hijack the click).
        const engine::ChainOption* chopt = nullptr;
        if (c.id != 0 && controller == me && engine::AwaitingChain()) {
            uint8_t l8c = (uint8_t)(eff_loc & 0xFF);
            chopt = engine::ChainOptionAt(l8c, eff_seq, controller);
            if (!chopt) chopt = engine::ChainOptionMaterialOn(l8c, eff_seq, controller);
        }
        // Only OPTIONAL chain options glow/click here — a MANDATORY one is handled
        // exclusively by the dedicated Forced Effect Browser (RenderForcedEffectBrowser),
        // which groups every mandatory pick from every location into one order-then-
        // Confirm window rather than scattering it across board clicks.
        bool chn = (chopt != nullptr && chopt->optional);

        // Can this card be activated RIGHT NOW? Two ways: a response window is
        // open and it has an option in it (chn), or the core is at an idle prompt
        // and it appears in the activate list. The second is what a set Spell on
        // your own Main Phase goes through, and without it the set card would sit
        // dimmed at the exact moment it is most usable.
        bool act_now = chn;
        if (!act_now && c.id != 0 && controller == me && eff_loc != 0 &&
            engine::AwaitingIdle()) {
            const uint8_t l8a = (uint8_t)(eff_loc & 0x7F);
            for (const auto& a : engine::IdleActions())
                if (a.kind == engine::IdleKind::Activate &&
                    (a.location & 0x7F) == l8a && a.sequence == eff_seq)
                    { act_now = true; break; }
        }

        if (act_now) {
            // ── The live-card treatment ──────────────────────────────────────
            // Promoted from the flat green rim this used to draw to the same
            // pulsing white the quick-effect hand cards wear. Green said "legal
            // target" in a game where green already says several things; white
            // that breathes says "act on this", and reusing one language across
            // hand and field means a player learns it once.
            //
            // Green survives as a thin outer halo, which is what keeps the two
            // readable at a glance: the pulse says LIVE, the colour still says
            // which system it belongs to.
            const float t     = (float)ImGui::GetTime();
            const float pulse = QuickPulse(t);
            const ImU32 wc    = theme::U32(theme::HEX_WHITE, 0.55f + 0.45f * pulse);
            const float aw    = S(2.2f) + S(2.2f) * pulse;

            // The card's own corners: the turned quad for a defense card, the
            // zone's perspective quad in the 3D view, else its flat rect.
            ImVec2 sq[4];
            if (card_q_ok) {
                for (int k = 0; k < 4; ++k) sq[k] = card_q[k];
            } else if (g_pv_on) {
                sq[0] = PvMap(draw_mn);
                sq[1] = PvMap(ImVec2(draw_mx.x, draw_mn.y));
                sq[2] = PvMap(draw_mx);
                sq[3] = PvMap(ImVec2(draw_mn.x, draw_mx.y));
            } else {
                sq[0] = draw_mn; sq[1] = ImVec2(draw_mx.x, draw_mn.y);
                sq[2] = draw_mx; sq[3] = ImVec2(draw_mn.x, draw_mx.y);
            }
            if (c.face_up) {
                // Face up: a light band travels across the artwork.
                DrawCardSheenSweepQ(dl, sq, t);
            } else {
                // Face down: motes off the card back, PLUS a gentle breathing
                // wash over the whole face. The motes alone sit on top of the
                // back without changing it, so from across the board a set card
                // could still read as inert; the wash makes the card itself
                // brighten and dim, which is what carries at a glance. Kept very
                // low — this is a sheen on a surface, not a highlight, and at any
                // more it starts to look like the card is being targeted.
                const uint32_t mseed = ((uint32_t)controller << 24) ^
                                       ((uint32_t)(eff_loc & 0xFF) << 16) ^
                                       ((uint32_t)eff_seq << 8) ^ 0x2545F491u;
                cardRimFilled(theme::U32(theme::HEX_WHITE, 0.045f + 0.075f * pulse));
                DrawCardBackMotes(dl, sq, t, mseed);
            }
            cardRim(wc, aw);
        }
        // ── Face down and asleep ─────────────────────────────────────────────
        // The wash means "this card is barred from acting", and the ONLY source
        // for that is now the rules core, via QUERY_KAIDAN_ACT. Two earlier
        // versions guessed and both got it wrong — one keyed off the live action
        // list and so blinked at every phase change, the other reimplemented the
        // timing rules here and dimmed cards that were perfectly legal to play
        // (a Set Normal Spell can be activated the turn you Set it; a Trap whose
        // own text says it can be used immediately obviously can too). Asking
        // the core costs nothing, never flickers, and cannot disagree with what
        // the game will actually let you do.
        //
        // Your own cards only. The opponent's Set cards are never activatable by
        // you, so dimming those would leave their whole row permanently grey and
        // the cue would stop distinguishing anything.
        else if (c.id != 0 && !c.face_up && controller == me && !engine::IsSpectator() &&
                 engine::ActivationBlockedAt((uint8_t)(eff_loc & 0xFF),
                                             (uint32_t)eff_seq,
                                             (uint8_t)controller)) {
            cardRimFilled(theme::U32(theme::HEX_BLACK, 0.34f));
            cardRimFilled(theme::U32(0x2A3550, 0.16f));   // cold cast, not just dark
            // A slow smog rolling over the face, so "dead" reads as something
            // settled on the card rather than as the card simply being drawn
            // darker. Two very faint bands crossing at different rates and in
            // opposite directions: neither is visible on its own, and where they
            // overlap the density drifts, which is what sells it as fog instead
            // of as a gradient. Deliberately slower than every other cue on the
            // board — this one is meant to be noticed only when looked for.
            {
                const float ft = (float)ImGui::GetTime();
                const float f1 = 0.5f + 0.5f * std::sin(ft * 0.55f +
                                     (float)(eff_seq * 1.7f));
                const float f2 = 0.5f + 0.5f * std::sin(ft * 0.37f + 2.1f -
                                     (float)(eff_seq * 0.9f));
                cardRimFilled(theme::U32(0x1A2033, 0.05f + 0.07f * f1));
                cardRimFilled(theme::U32(0x0E1220, 0.04f + 0.06f * f2));
            }
        }

        // ── Chain link overlay ───────────────────────────────────────────────
        // If this card is on the chain, RECORD its ring for the animated post-pass
        // at the end of RenderField (so it can fade in when the link forms and fade
        // out when it resolves). We don't draw here.
        if (c.id != 0 && eff_loc != 0) {
            // EVERY link this card holds, not just its first.
            //
            // This used to ask ChainLinkAt(), which returns the FIRST link whose
            // source matches the zone — so a card that chained twice registered a
            // ring for link 1 and nothing at all for link 2. Round 254, from a
            // guest's log: a monster Normal Summoned, used its effect, then chained
            // its own second quick effect —
            //
            //     CHAINING: code=999757 link=1 loc=04 seq=0 con=1
            //     CHAINING: code=999757 link=2 loc=04 seq=0 con=1
            //
            // same code, same zone, same controller. "the chain link 2 icon never
            // appear (it may have been underneath or something?)" — it was never
            // built. The fan below could not spread what was never registered.
            //
            // The pile registration further down already walks ChainLinks() and
            // registers one ring per link at a single spot, which is exactly the
            // behaviour asked for here ("replicating how piles do extra chain
            // links"), so this is now the same loop against a cell instead of a
            // pile. Links arrive in ascending order (they are push_back'd as the
            // core announces them), so each one counts the rings already placed at
            // this slot and steps off them.
            const uint8_t cell_loc = (uint8_t)(eff_loc & 0xFF);
            // Slot key identifies THIS card's cell. Rings that share a slot (see
            // the pile registration below, where a whole pile is one slot) fan
            // out right+up per extra link so a multi-link cascade from the same
            // spot stays readable instead of one overlapping blob.
            const uint32_t key = ((uint32_t)controller << 16) |
                                 ((uint32_t)cell_loc << 8) | (uint32_t)(eff_seq & 0xFF);
            const float ccx0 = (mn.x+mx.x)*0.5f, ccy0 = (mn.y+mx.y)*0.5f;
            const float rr   = (mx.x-mn.x) * 0.42f;
            for (const auto& cl : engine::ChainLinks()) {
                if ((cl.location & 0x7F) != (uint8_t)(cell_loc & 0x7F)) continue;
                if (cl.sequence != eff_seq) continue;
                if (cl.controller != (uint8_t)controller) continue;
                RegisterChainRing(key, cl.link, ccx0, ccy0, rr);
            }
        }

        // ── Activation highlight (EdoPro is_highlighting) ─────────────────────
        // When THIS field card's effect just activated, give it a brief cyan
        // glowing outline (in step with the activate SFX / chain pacing).
        if (hl_t_ >= 0.0f && c.id != 0 && eff_loc != 0 &&
            controller == hl_controller_ &&
            (uint8_t)(eff_loc & 0xFF) == hl_location_ && eff_seq == hl_sequence_) {
            PvAimSave gsv{}; bool gaim = pvAimCard(gsv);
            DrawCardActivationGlow(dl, gaim ? card_bb_mn : draw_mn,
                                       gaim ? card_bb_mx : draw_mx, hl_t_);
            if (gaim) pvRestore(gsv);
        }

        // ── Summon bloom (particle + glow on the actual summoned card) ────────
        // A pending summon flash ignites the moment its card has LANDED in this
        // zone (no fly-in carrying it in), so the bloom + ember burst play on the
        // visible card rather than an empty cell.
        if (c.id != 0 && eff_loc != 0 &&
            controller == summon_bloom_con_ &&
            (uint8_t)(eff_loc & 0xFF) == summon_bloom_loc_ && eff_seq == summon_bloom_seq_) {
            if (summon_bloom_pending_) {
                bool landing = true;
                for (auto& mv : move_anims_)
                    if (mv.dst_loc == (uint8_t)eff_loc && mv.dst_seq == eff_seq &&
                        mv.dst_con == controller && mv.t < mv.dur) { landing = false; break; }
                if (landing) {
                    summon_bloom_pending_ = false;
                    summon_bloom_t_       = 0.0f;
                    SummonStyle sst = StyleForKind(summon_bloom_kind_);
                    SpawnSummonBurstAt((mn.x+mx.x)*0.5f, (mn.y+mx.y)*0.5f,
                                       mx.x-mn.x, mx.y-mn.y,
                                       sst.pr, sst.pg, sst.pb, sst.warm);
                }
            }
            if (summon_bloom_t_ >= 0.0f) {
                PvAimSave bsv{}; bool baim = pvAimCard(bsv);
                DrawSummonBloom(dl, baim ? card_bb_mn : draw_mn,
                                    baim ? card_bb_mx : draw_mx,
                                summon_bloom_t_, summon_bloom_kind_);
                if (baim) pvRestore(bsv);
            }
        }

        ImGui::PushID(sid++);
        ImGui::SetCursorScreenPos(hit_mn);
        ImGui::InvisibleButton("##c", ImVec2(hit_mx.x-hit_mn.x, hit_mx.y-hit_mn.y));
        // ── Two hover tiers ──────────────────────────────────────────────────
        // zone_hov is the old cell hover: anywhere over the zone, plus the ends
        // of a sideways card that hang past it. card_hov narrows that to the
        // card's real footprint. For an upright card hit_q_ok is false and the
        // two are the same value, so every consumer behaves exactly as before;
        // only a defense monster gains the distinction, where the bare strips
        // above and below the turned card now read as "the zone", not "the card".
        // ...and not through a card in your own hand. The hand is drawn over the
        // board but submitted to ImGui after it, so IsItemHovered() on a zone is
        // perfectly happy to report a hover that the player can plainly see is
        // covered by a card they are holding — and card_clicked below is derived
        // from this flag, so the stray click came with it. Same treatment the
        // previewer and the card menu already get.
        bool zone_hov = ImGui::IsItemHovered() && !PointerInInfoPanel() &&
                        !PointerOverHandCard() && !PointerInSystemUi();
        bool card_hov = zone_hov &&
                        (!hit_q_ok || PointInQuad(ImGui::GetIO().MousePos, hit_q));
        // Clicks follow the highlight — what lights up is what answers. Without
        // this, declaring an attack or picking an effect target would still fire
        // from the empty strip above a sideways monster, which is the half of the
        // bug you can't see. Every click site below goes through this one flag.
        bool card_clicked = card_hov && ImGui::IsItemClicked(ImGuiMouseButton_Left);
        if (card_hov && eff_loc != 0 && c.id != 0) {          // for next frame's raise
            eq_hov_con_n_ = controller;
            eq_hov_loc_n_ = (uint8_t)(eff_loc & 0xFF);
            eq_hov_seq_n_ = eff_seq;
        }

        // ── Manual zone placement ────────────────────────────────────────────
        // While the engine is waiting for you to choose a zone, the open zones
        // glow; clicking one places the card there.
        bool placeable = engine::AwaitingPlace() && eff_loc != 0 &&
                         engine::IsPlaceableZone((uint8_t)(eff_loc & 0xFF), eff_seq, controller);
        if (placeable) {
            float t = (float)ImGui::GetTime();
            float pulse = 0.5f + 0.5f * std::sin(t * 5.0f);
            cardRimFilled(theme::U32(theme::HEX_GREEN_LIT, 0.12f + 0.12f*pulse));
            cardRim(theme::U32(theme::HEX_GREEN_LIT, 0.6f + 0.4f*pulse), S(2.6f));
            if (card_hov)
                cardRim(theme::U32(theme::HEX_WHITE), S(3.0f));
            if (card_clicked)
                engine::ChoosePlacement((uint8_t)(eff_loc & 0xFF), eff_seq, controller);
        }

        // ── Zone tier ────────────────────────────────────────────────────────
        // The cursor is over the zone but not over the card lying sideways in it
        // — one of the bare strips above or below. Trace the ZONE, thin and dim,
        // and stop there: no gold card rim, no info panel, nothing that would
        // claim you are pointing at the card. Move onto the card and the full
        // treatment below takes over. Skipped while a placement is pending,
        // where the zone is already the thing being offered and has its own glow.
        if (zone_hov && !card_hov && !placeable)
            PvRect(dl, mn, mx, theme::U32(theme::HEX_GOLD, 0.30f), S(3.0f), 0, S(1.4f));

        if (card_hov) {
            if (LocalCanSee(c, controller, (uint8_t)(eff_loc & 0xFF))) {
                next_hover_ = c.id;
                // Exact instance, for effect-spotlight matching (see hover_loc_'s
                // comment) — not set on the kHoverCardBack branch below, since
                // there's no real card identity to spotlight there anyway.
                next_hover_loc_ = (uint8_t)(eff_loc & 0x7F);
                next_hover_seq_ = eff_seq;
                next_hover_ctl_ = controller;
            }
            else if (c.id != 0) next_hover_ = kHoverCardBack;   // show the back, not stale info
            if (!eff && !placeable)
                cardRim(theme::U32(theme::HEX_GOLD), S(2.0f));

            // Hovering a face-up card shows a cursor-anchored metadata panel
            // (live name / stats / type). Gated by public knowledge.
            if (LocalCanSee(c, controller, (uint8_t)(eff_loc & 0xFF)))
                DrawHoverMeta(c, (uint8_t)(eff_loc & 0xFF));
        }

        // ── Xyz materials (overlay) badge + double-click viewer ──────────────
        // A monster with attached materials shows a small gold count badge under
        // its Level/Rank badge. Double-left-click opens a viewer of the attached
        // cards. This
        // works even when the monster has an activatable effect: a genuine
        // double-click opens the materials and suppresses the effect menu.
        bool opened_materials = false;
        if (c.id != 0 && !c.overlays.empty()) {
            int nmat = (int)c.overlays.size();
            // Size, stroke and digit all come from the Rank badge's own metrics
            // inside MaterialBadge, so there is nothing to scale from here.
            MaterialBadge(mn, rank_badge.top, rank_badge.h,
                          rank_badge.font, rank_badge.fs, nmat,
                          0x1A1020, theme::HEX_GOLD, theme::HEX_GOLD, rank_badge.flip);
            if (card_hov && !InputModalUpNoMenu() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                browse_explicit_ = c.overlays;
                browse_active_   = true;
                browse_player_   = controller;
                browse_loc_      = 0x80;             // overlay marker
                browse_title_    = "Xyz Materials";
                browse_select_   = false;
                browse_extra_summon_ = false;
                // Cancel any effect menu the first click may have opened.
                menu_open_ = false;
                menu_items_.clear();
                opened_materials = true;
            }
        }
        // ── Astralay pile badge + double-click viewer ────────────────────────
        // A top Astral shows a violet count badge; double-click browses the pile.
        if (c.id != 0 && !c.astralay.empty()) {
            int nmat = (int)c.astralay.size();
            // Matched to the Xyz badge above (same anchor under the Rank badge,
            // same sizing rule). The two never share a card, but they DO share a
            // board, and leaving one of them in the old corner would read as a bug
            // rather than a variant — which is exactly why the original comment
            // here insisted they stay matched.
            MaterialBadge(mn, rank_badge.top, rank_badge.h,
                          rank_badge.font, rank_badge.fs, nmat,
                          0x120A20, 0x9A6BFF, 0xC9B0FF, rank_badge.flip);
            if (card_hov && !InputModalUpNoMenu() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                browse_explicit_ = c.astralay;
                browse_active_   = true;
                browse_player_   = controller;
                browse_loc_      = 0x80;
                browse_title_    = "Astralay Pile";
                browse_select_   = false;
                browse_extra_summon_ = false;
                menu_open_ = false;
                menu_items_.clear();
                opened_materials = true;
            }
        }

        // ── On-field card selection (effect targets, e.g. "select an Xyz you
        // control") ──────────────────────────────────────────────────────────
        // When the engine wants you to pick a card and the candidates are ON THE
        // FIELD, you click the monster/spell directly here (no pile browser).
        // The rim cycles through a hue band so valid targets clearly read as
        // selectable, with a thicker stroke once selected.
        //
        // GREEN for your own cards, RED for the opponent's (round 251). On a board
        // with both Extra Monster Zones filled and a prompt that spans both sides,
        // one colour for everything meant the rim answered "can I pick this?" and
        // left "whose is it?" to be worked out from the geometry — which is the
        // harder question at a glance, and the one that decides whether the click
        // is the one you meant. See HueShiftingSelect.
        bool fld_select = engine::AwaitingCardSelect() && c.id != 0 &&
                          engine::IsSelectableAt((uint8_t)(eff_loc & 0xFF), eff_seq, controller, c.id);
        // Dev only: KAIDAN_DEV_BEAM shows every face-up monster as picked, to
        // look at the picked-card beam without setting up a summon.
        static const bool s_dev_beam = std::getenv("KAIDAN_DEV_BEAM") != nullptr;
        const bool dev_beam = s_dev_beam && c.id != 0 && c.face_up && (eff_loc & 0xFF) == 0x04;
        // A chosen material in the moment after the pick was answered, before
        // it leaves the field (engine::MaterialHoldActive): still drawn picked.
        const bool mat_held = c.id != 0 &&
                              engine::MaterialHoldAt((uint8_t)(eff_loc & 0xFF), eff_seq, controller);
        if (fld_select || dev_beam || mat_held) {
            bool sel = dev_beam || mat_held ||
                       engine::IsSelectedAt((uint8_t)(eff_loc & 0xFF), eff_seq, controller);
            // Picked: a rim in its Summon's colour (cyan when it is not a
            // material), the same weight as the green one (the colour
            // and the beam say it is picked, not a heavier line).
            ImU32 gc = sel ? PickedRim() : HueShiftingSelect(controller != me, 0.92f);
            cardRim(gc, S(2.8f));
            if (sel && (dev_beam || mat_held || PickingMaterials())) {
                ImVec2 gc0;
                if (card_q_ok) {
                    gc0 = ImVec2((card_q[0].x + card_q[1].x + card_q[2].x + card_q[3].x) * 0.25f,
                                 (card_q[0].y + card_q[1].y + card_q[2].y + card_q[3].y) * 0.25f);
                } else {
                    const ImVec2 fc((draw_mn.x + draw_mx.x) * 0.5f, (draw_mn.y + draw_mx.y) * 0.5f);
                    gc0 = g_pv_on ? PvMap(fc) : fc;
                }
                SelectBeam bm;
                bm.base = gc0;
                if (g_pv_on) {
                    // The zone's width on screen sizes everything, so a far
                    // zone's beam is smaller, as it would be.
                    const float zw = 0.5f * ((g_pv_q[1].x - g_pv_q[0].x) + (g_pv_q[2].x - g_pv_q[3].x));
                    const float zh = 0.5f * ((g_pv_q[3].y - g_pv_q[0].y) + (g_pv_q[2].y - g_pv_q[1].y));
                    // Upright lines lean away from where the board's side edges
                    // meet (its vanishing point), more the further out they are:
                    // aim from a point far below that one through the card.
                    ImVec2 dir(0.0f, -1.0f);
                    {
                        const ImVec2 a0 = g_pv_q[0], a1 = g_pv_q[3], b0 = g_pv_q[1], b1 = g_pv_q[2];
                        const float d1x = a1.x - a0.x, d1y = a1.y - a0.y, d2x = b1.x - b0.x, d2y = b1.y - b0.y;
                        const float den = d1x * d2y - d1y * d2x;
                        if (std::fabs(den) > 1e-3f) {
                            const float s = ((b0.x - a0.x) * d2y - (b0.y - a0.y) * d2x) / den;
                            const ImVec2 vp(a0.x + d1x * s, a0.y + d1y * s);
                            if (vp.y < gc0.y) {
                                const ImVec2 nadir(vp.x, gc0.y + (gc0.y - vp.y) * 1.8f);
                                const float dx = gc0.x - nadir.x, dy = gc0.y - nadir.y;
                                const float dl2 = std::sqrt(dx * dx + dy * dy);
                                if (dl2 > 1.0f) dir = ImVec2(dx / dl2, dy / dl2);
                            }
                        }
                    }
                    const float H = zw * 2.1f;
                    bm.up = ImVec2(dir.x * H, dir.y * H);
                    bm.w = zw * 0.62f;
                    bm.prx = zw * 0.44f;
                    const float fs = std::clamp(zh / std::max(1.0f, zw * 1.46f), 0.30f, 1.0f);
                    bm.pry = bm.prx * fs;
                } else {
                    const float zw = std::min(draw_mx.x - draw_mn.x, draw_mx.y - draw_mn.y);
                    bm.up = ImVec2(0.0f, -zw * 1.9f);
                    bm.w = zw * 0.62f;
                    bm.prx = bm.pry = zw * 0.44f;
                }
                if (card_q_ok) for (int i = 0; i < 4; ++i) bm.q[i] = card_q[i];
                else if (g_pv_on) for (int i = 0; i < 4; ++i) bm.q[i] = g_pv_q[i];
                else { bm.q[0] = draw_mn; bm.q[1] = ImVec2(draw_mx.x, draw_mn.y); bm.q[2] = draw_mx; bm.q[3] = ImVec2(draw_mn.x, draw_mx.y); }
                bm.kind = (dfx::Orb)(dev_beam ? std::clamp(std::atoi(std::getenv("KAIDAN_DEV_BEAM")), 0, 5) : std::max(0, MaterialKind()));
                bm.key = ((uint32_t)controller << 24) | ((uint32_t)(eff_loc & 0xFF) << 16) | ((uint32_t)eff_seq & 0xFFFF);
                SelectBeams().push_back(bm);
            }
            // Reachable even with the selection window open — see
            // SelectClickThrough(). The window is showing this very card in a
            // list; clicking the card itself is the same answer.
            if (fld_select && card_clicked && (!InputModalUp() || SelectClickThrough()))
                engine::SelectCardAt((uint8_t)(eff_loc & 0xFF), eff_seq, controller);
            // SELECT_COUNTER: show how many counters are marked for removal on this
            // card as a gold badge in the corner (each click bumps it).
            if (fld_select && engine::CardSelectIsCounter()) {
                int marks = engine::CardSelectCounterMarkAt(
                                (uint8_t)(eff_loc & 0xFF), eff_seq, controller);
                if (marks > 0) {
                    float r = S(9.f);
                    ImVec2 ctr(mx.x - r - S(2.f), mn.y + r + S(2.f));
                    dl->AddCircleFilled(ctr, r, theme::U32(theme::HEX_CRIMSON, 0.92f));
                    dl->AddCircle(ctr, r, theme::U32(theme::HEX_GOLD), 0, S(1.5f));
                    char mb[8]; std::snprintf(mb, sizeof(mb), "%d", marks);
                    ImVec2 tsz = ImGui::CalcTextSize(mb);
                    dl->AddText(ImVec2(ctr.x - tsz.x*0.5f, ctr.y - tsz.y*0.5f),
                                theme::U32(theme::HEX_WHITE), mb);
                }
            }
        }
        if (card_clicked && !InputModalUp() && c.id != 0 && controller == me) {
            engine::DebugLog("[ui] field click loc=%02X seq=%u id=%u eff=%d awaiting_idle=%d",
                             (unsigned)(eff_loc & 0xFF), eff_seq, c.id, eff?1:0,
                             engine::AwaitingIdle()?1:0);
            // Dump every activate option the engine is currently offering, so we
            // can see if the effect exists but at a different loc/seq than the
            // zone we clicked.
            for (auto& a : engine::IdleActions())
                if (a.kind == engine::IdleKind::Activate)
                    engine::DebugLog("        offered ACTIVATE: code=%u loc=%02X seq=%u",
                                     a.code, (unsigned)a.location, a.sequence);
        }
        if ((eff || repo || pendsum || gsum) && !opened_materials && card_clicked) {
            const Card* cd = card_db::Find(c.id);
            bool is_st = cd && (cd->isSpell() || cd->isTrap());
            menu_items_.clear();
            if (eff)
                menu_items_.push_back({ eff_is_material ? "Use Material Effect"
                                        : (is_st ? "Activate" : "Use Effect"), *eff });
            if (gsum) {
                // Gemini re-summon: Normal Summon this face-up monster again to gain
                // its effects. Sent as idle command 0 (Summon), same as summoning
                // from hand — the core knows the card is already in the Monster Zone.
                MenuItem mi; mi.label = "Summon"; mi.action = *gsum; mi.kind = MenuKind::Idle;
                menu_items_.push_back(std::move(mi));
            }
            if (pendsum) {
                MenuItem mi;
                mi.label = (loc8c == 0x08) ? "Pendulum Summon" : "Special Summon";
                mi.action = *pendsum;
                mi.kind = MenuKind::Idle;
                menu_items_.push_back(std::move(mi));
            }
            if (repo) {
                // Label by the monster's CURRENT position: a face-down set monster
                // flip-summons; a face-up monster toggles ATK↔DEF.
                const char* rlabel = !c.face_up ? "Flip Summon"
                                   :  c.defense ? "To Attack"
                                                : "To Defense";
                MenuItem mi; mi.label = rlabel; mi.action = *repo; mi.kind = MenuKind::Idle;
                menu_items_.push_back(std::move(mi));
            }
            menu_open_ = true;
            menu_hand_slot_ = -1;   // field menu: no hand card to hold up
            menu_opened_t_ = ImGui::GetTime();
            menu_x_ = mn.x;
            menu_y_ = mn.y - S(6.f);
        }
        // ── Battle-Phase click: open the action menu (Attack / Use Effect) ───
        // Clicking an attackable monster opens the same little popup used for
        // effects, with an "Attack" row (and an effect row if it also has a quick
        // effect). Selecting "Attack" declares it; the core then asks which
        // opponent monster to hit, or resolves a direct attack if they have none.
        if ((atk || bpeff) && !opened_materials && card_clicked) {
            menu_items_.clear();
            if (atk) {
                MenuItem mi; mi.label = "Attack";
                mi.battle = *atk; mi.kind = MenuKind::Attack;
                menu_items_.push_back(std::move(mi));
            }
            if (bpeff) {
                const Card* cd = card_db::Find(c.id);
                bool is_st = cd && (cd->isSpell() || cd->isTrap());
                MenuItem mi; mi.label = is_st ? "Activate" : "Use Effect";
                mi.battle = *bpeff; mi.kind = MenuKind::BattleActivate;
                menu_items_.push_back(std::move(mi));
            }
            menu_open_ = true;
            menu_hand_slot_ = -1;   // field menu: no hand card to hold up
            menu_opened_t_ = ImGui::GetTime();
            menu_x_ = mn.x;
            menu_y_ = mn.y - S(6.f);
        }
        // ── Chain-window click: confirm activating this field effect ─────────
        if (chn && chopt && !opened_materials && !atk && !bpeff && card_clicked) {
            const Card* cd = card_db::Find(c.id);
            bool is_st = cd && (cd->isSpell() || cd->isTrap());
            bool is_material = (chopt->location & 0x80) != 0;
            menu_items_.clear();
            MenuItem mi;
            mi.label = is_material ? "Use Material Effect"
                     : is_st       ? "Activate"
                                   : "Use Effect";
            mi.kind  = MenuKind::Chain;
            mi.code  = chopt->code;        // legacy field, kept for logging
            mi.chain_index = chopt->index; // exact option to send
            mi.desc  = chopt->desc;
            mi.location = chopt->location;
            mi.sequence = chopt->sequence;
            mi.controller = chopt->controller;
            menu_items_.push_back(std::move(mi));
            menu_open_ = true;
            menu_hand_slot_ = -1;   // field menu: no hand card to hold up
            menu_opened_t_ = ImGui::GetTime();
            menu_x_ = mn.x;
            menu_y_ = mn.y - S(6.f);
        }
        ImGui::PopID();
    };

    auto pileBox = [&](ImVec2 mn, ImVec2 mx, const std::vector<CardInst>& v,
                       ImU32 line, const char* glyph,
                       int browse_player = -1, int browse_loc = 0,
                       const char* browse_title = nullptr) {
        int count = (int)v.size();
        bool is_grave  = (browse_loc == 0x10);
        bool is_banish = (browse_loc == 0x20);
        bool face_up_pile = is_grave || is_banish;   // (kept for reference)
        (void)face_up_pile;

        // ── Stack illusion: a few thin layers stepping straight back so the pile
        // gains apparent height like EdoPro — WITHOUT spilling off to one side.
        //
        // The layers are drawn BENEATH the top card (offset toward the owner's own
        // edge), so the top card sits at the PEAK and the pile reads as a tower
        // rising off the mat. Offsetting them the other way put the top card at the
        // bottom of its own stack, which looked like the pile was tipping backwards
        // rather than standing up.
        //
        // The opponent's is the mirror: their layers step the opposite way, so both
        // towers rise out of the mat toward their own player rather than one of them
        // hanging upside-down. Tight spacing keeps the stack compact rather than
        // smeared across the mat.
        // The height follows the cards that have actually arrived, and eases there:
        // a draw takes a sliver off the Deck, a mill visibly drops it.
        float pn = (float)count;
        const bool ease = settings::CardAnimOn(settings::CardAnim::Piles);
        float jx = 0.0f;                 // the Deck's jostle (a card put back in)
        if (browse_player >= 0) {
            int flying = 0;
            for (auto& mv : move_anims_)
                if (mv.dst_loc == (uint8_t)browse_loc && mv.dst_con == (uint8_t)browse_player && mv.t < mv.dur) ++flying;
            const int pk = (browse_loc == 0x10) ? 0 : (browse_loc == 0x20) ? 1 : (browse_loc == 0x01) ? 2 : 3;
            float& shown = g_pile_n[browse_player & 1][pk];
            const float goal = (float)std::max(0, count - flying);
            const float pdt  = std::min(ImGui::GetIO().DeltaTime, 0.1f);
            if (shown < 0.0f) shown = goal;
            shown += (goal - shown) * (1.0f - std::exp(-pdt * 8.0f));
            if (!ease || std::fabs(goal - shown) < 0.02f) shown = goal;
            pn = shown;
            float& bump = g_deck_bump[browse_player & 1];
            if (browse_loc == 0x01 && bump >= 0.0f) {
                const float bu = bump / kDeckBumpDur;
                bump += pdt;
                if (bu >= 1.0f) bump = -1.0f;
                else jx = (mx.x - mn.x) * 0.055f * std::sin(bu * 15.0f) * (1.0f - bu) * (1.0f - bu);
            }
        }
        // Nothing stands on the zone until the first card has landed there.
        const bool stands = count > 0 && pn >= 0.5f;
        if (stands && !g_pv_on) {   // Top-Down: subtle offset layers.
            int layers = 1 + (int)(pn / 6.0f);
            if (layers > 9) layers = 9;
            float step = S(0.9f);
            float vdir = (browse_player == foe) ? -1.0f : 1.0f;   // you: layers below → tower up
            for (int L = layers; L >= 1; --L) {
                float off = step * (float)L;
                const float ljx = jx * (1.0f - (float)L / (float)(layers + 1));
                ImVec2 lmn(mn.x + ljx, mn.y + vdir*off), lmx(mx.x + ljx, mx.y + vdir*off);
                dl->AddRectFilled(ImVec2(lmn.x+S(2),lmn.y+S(2)),
                                  ImVec2(lmx.x-S(2),lmx.y-S(2)),
                                  theme::U32(0x16101F), S(2.0f));
                dl->AddRect(lmn, lmx, theme::U32(theme::HEX_BORDER_LIT, 0.6f),
                            S(2.0f), 0, S(1.2f));
            }
        } else if (stands && g_pv_on) {
            // 3D: the pile rises off the mat as a TOWER — taller with more cards, like
            // EdoPro's deck/extra. Draw card-back-coloured slabs stepping UP from the
            // mat to the peak, then lift the zone quad so the TOP card / background /
            // rim (drawn below) sit at the peak. The next zone's zoneRect resets
            // g_pv_q, so no restore is needed here.
            float zh   = g_pv_q[3].y - g_pv_q[0].y;                 // card height at this depth
            // To 60, the biggest Deck there is: capped at 40, a large Deck did not
            // start to thin until a third of it had gone.
            float frac = std::min(pn, 60.0f) / 60.0f;              // 0..1 by pile size
            // 0.275 * 0.8 — each card in the stack is 20% thinner, so a full pile
            // tops out at ~22% of a card's height instead of ~27.5%. Kept as the
            // product so the tuning pass stays legible. Only the 3D tower changes;
            // Top-Down's offset layers above are a different illusion and are
            // already subtle enough.
            //
            // This one number is the whole tower: the slab spacing is derived from
            // it (t * lift below), and so is the outward lean (lift * 0.30), so the
            // pile gets shorter without the lean or the slab spacing needing their
            // own adjustment to stay in proportion.
            float lift = zh * 0.31f * frac;     // 40 cards stand as tall as they did
            // Lean the tower outward from the mat's centerline: piles left of center
            // rise up-and-left, piles right of center up-and-right (a tiny fraction).
            float pcx  = (mn.x + mx.x) * 0.5f;
            float mcx  = mat_x + mat_w * 0.5f;
            float leanx = (pcx < mcx ? -1.0f : 1.0f) * lift * 0.30f;
            // One slab per two and a half cards, so the layers can be counted down.
            int   slabs = std::clamp((int)std::ceil(pn / 2.5f), 1, 24);
            for (int L = 1; L <= slabs; ++L) {
                float t  = (float)L / (float)(slabs + 1);
                float f  = lift * t, gx = (leanx + jx) * t;
                ImVec2 q0(g_pv_q[0].x+gx, g_pv_q[0].y-f), q1(g_pv_q[1].x+gx, g_pv_q[1].y-f),
                       q2(g_pv_q[2].x+gx, g_pv_q[2].y-f), q3(g_pv_q[3].x+gx, g_pv_q[3].y-f);
                dl->AddQuadFilled(q0, q1, q2, q3, theme::U32(0x16101F));
                dl->AddQuad(q0, q1, q2, q3, theme::U32(theme::HEX_BORDER_LIT, 0.6f), S(1.2f));
            }
            for (int i = 0; i < 4; ++i) { g_pv_q[i].x += leanx + jx; g_pv_q[i].y -= lift; }  // peak
        }

        // ── Top of the pile (the interactive face) ───────────────────────────
        // No rim. The Extra Deck / Deck / Graveyard / Banished zones used to carry a
        // permanent coloured outline here (gold for the Extra Deck, crimson for the
        // rest) drawn EVERY frame whether the pile was empty or not. The v3 mat
        // prints each zone's own border, so that rim just double-framed the artwork.
        // `line` is now unused by this lambda — kept in the signature only so the
        // call sites still read which side a pile belongs to.
        (void)line;
        // 3D: draw NO separate dark background. An EMPTY pile then shows the mat's
        // printed slot (edges and all, exactly like every other empty zone), and a
        // FILLED pile's card fills the slot quad. This fixes the GY / Banished "left
        // edge not showing" — the old full-quad fill painted over the printed outline.
        // Top-Down keeps its inset fill.
        if (!g_pv_on)
            dl->AddRectFilled(ImVec2(mn.x+S(2),mn.y+S(2)), ImVec2(mx.x-S(2),mx.y-S(2)),
                              theme::U32(theme::HEX_DEEP), S(2.0f));
        // Cards still FLYING into this pile are already counted in v (the state
        // updates the instant the engine moves them), so while they're airborne
        // the visible top must be the card UNDERNEATH them — not a blank face.
        // (Blanking the whole face made every card already in the pile "flicker
        // away" the moment anything new was sent there, until the flight landed.)
        int inbound = 0;
        for (auto& mv : move_anims_)
            if (!mv.under &&                      // deck-bottom tucks don't land on top
                mv.dst_loc == (uint8_t)browse_loc &&
                mv.dst_con == (uint8_t)browse_player && mv.t < mv.dur)
                ++inbound;
        int top_idx = count - 1 - inbound;        // top card that has actually landed
        if (count > 0 && top_idx >= 0) {
            // Card fills the WHOLE zone rect — no inset. Cards in hand draw into
            // their full slot, so insetting here by S(2) made every field/pile
            // card a few px smaller than a hand card: the deck's backs, a set
            // S/T's back and the opponent's hand backs all came out different
            // sizes. One rect everywhere = one card size everywhere.
            ImVec2 a = mn, z = mx;
            const CardInst& top = v[(size_t)top_idx];
            if (top.face_up && top.id != 0) {
                int tw=0,th=0; ImTextureID tex = CardArt(z.y - a.y, top.id, &tw, &th);
                g_card_foil = duel::FoilFor(browse_player, top);
                if (tex) DrawCardFit(dl, tex, tw, th, a, z, IM_COL32_WHITE, browse_player == foe);
                g_card_foil = 0;
            } else {
                // Deck / Extra, or a face-DOWN card in any pile → card back.
                // Exception: if the core has publicly revealed this Deck's top card
                // (MSG_DECK_TOP / reversed deck), show that card face-up instead.
                uint32_t reveal = (browse_loc == 0x01)
                                ? engine::DeckTopReveal(browse_player) : 0;
                if (reveal) {
                    int tw=0,th=0; ImTextureID tex = CardArt(z.y - a.y, reveal, &tw, &th);
                    if (tex) DrawCardFit(dl, tex, tw, th, a, z, IM_COL32_WHITE, browse_player == foe);
                    else     dl->AddRectFilled(a, z, theme::U32(0x1A1226), S(2.0f));
                } else {
                    int bw=0,bh=0; ImTextureID back = CardBack(z.y - a.y, &bw, &bh);
                    if (back) DrawCardFit(dl, back, bw, bh, a, z);
                    else      dl->AddRectFilled(a, z, theme::U32(0x1A1226), S(2.0f));
                }
            }
        }
        // ── Deck shuffle: the pile riffles ───────────────────────────────────
        // A handful of extra card backs skidding around over the stack for about a
        // second. Only the main Deck (0x01) — that is what MSG_SHUFFLE_DECK
        // reports, and it is the pile a search or an add-to-hand actually
        // disturbs.
        //
        // Drawn as loose backs ON TOP of the resting pile rather than by moving
        // the pile itself: the stack has to stay where it is (its count, glyph and
        // hit box all anchor to it), and cards sliding over a stationary stack is
        // what riffling actually looks like anyway.
        if (browse_loc == 0x01 && browse_player >= 0 && count > 0 &&
            deck_shuf_t_[browse_player & 1] >= 0.0f) {
            const float dst = deck_shuf_t_[browse_player & 1];
            int dbw = 0, dbh = 0;
            ImTextureID dback = CardBack(mx.y - mn.y, &dbw, &dbh);
            if (dback) {
                // Envelope: rise, hold, fall. Without it the flurry would pop into
                // existence and vanish mid-slide, which reads as a dropped frame.
                const float kIn = 0.10f, kOut = 0.18f;
                float env = 1.0f;
                if (dst < kIn)                     env = ShufEase(dst / kIn);
                else if (dst > kDeckShufDur - kOut) env = ShufEase((kDeckShufDur - dst) / kOut);
                const float sw = mx.x - mn.x;
                for (int k = 0; k < 4; ++k) {
                    // Horizontal ONLY. A vertical component made the stack look
                    // like it was bouncing on the mat rather than being riffled,
                    // and in 3D it also pushed cards off the pile's own plane.
                    // Phase-shifted per player so two decks shuffling at once do
                    // not travel in lockstep.
                    // 0.315 = 0.42 * 0.75 — a quarter less throw. Kept as the
                    // product so the tuning pass stays visible: the cards were
                    // spreading wider than the pile's own footprint, which read as
                    // them leaving the deck rather than being worked within it.
                    // Scaling here rather than inside DeckRiffleX keeps the slide
                    // and its jitter in proportion, since both ride this factor.
                    const float ox = DeckRiffleX(k, dst + (float)(browse_player & 1) * 0.37f)
                                   * sw * (0.42f * 0.75f) * env;
                    const ImVec2 a2(mn.x + ox, mn.y);
                    const ImVec2 z2(mx.x + ox, mx.y);
                    DrawCardFit(dl, dback, dbw, dbh, a2, z2,
                                IM_COL32(255, 255, 255, (int)(215.0f * env)));
                }
            }
        }

        bool show_art = count > 0 && top_idx >= 0 && v[(size_t)top_idx].face_up;
        ImVec2 g = ImGui::CalcTextSize(glyph);
        // Zone glyph (D / E / GY / B). Top-Down: centre of the flat slot rect. 3D: the
        // card back is drawn on the LIFTED tower quad (g_pv_q), so centre the glyph on
        // that quad's centroid — anchoring to the flat bbox left the letter riding low
        // and off-centre on the card back.
        ImVec2 gpos;
        if (g_pv_on) {
            float ccx = (g_pv_q[0].x+g_pv_q[1].x+g_pv_q[2].x+g_pv_q[3].x)*0.25f;
            float ccy = (g_pv_q[0].y+g_pv_q[1].y+g_pv_q[2].y+g_pv_q[3].y)*0.25f;
            gpos = ImVec2(ccx - g.x*0.5f, ccy - g.y*0.5f);
        } else {
            gpos = ImVec2(mn.x+((mx.x-mn.x)-g.x)*0.5f, mn.y+((mx.y-mn.y)-g.y)*0.5f);
        }
        dl->AddText(gpos, theme::U32(theme::HEX_MIST, show_art ? 0.35f : 0.7f), glyph);
        char n[8]; std::snprintf(n,sizeof(n),"%d",count);
        ImVec2 ns = ImGui::CalcTextSize(n);
        // Count badge. Top-Down: bottom-right of the flat slot rect. 3D: the pile has
        // been lifted into a tower (g_pv_q now holds the PEAK top-card quad) while
        // mn/mx still describe the flat base — so anchoring to mx dropped the number
        // far below the visible pile. Ride the number on the tilted top card's
        // bottom-right corner instead so it sits on the pile it counts.
        // Count badge placement.
        //
        // YOUR piles put the number in a TOP corner; the opponent's keep the
        // bottom one they always had. The reason is that your three right-hand
        // piles are stacked in one column with the Deck at the bottom, and in 3D
        // each pile is lifted into a tower — so a number in a BOTTOM corner hangs
        // off the bottom of its own slot and lands on the card art of the pile
        // below it. The Graveyard's count sitting on top of the Deck's artwork is
        // exactly that. A top corner puts the number on its own pile's top card,
        // which is the one surface guaranteed to be underneath it.
        //
        // Which top corner: the one AWAY from the middle of the mat, so the digit
        // sits on the outer edge of the board rather than over the play area.
        // Left-hand piles (your Extra Deck) go top-RIGHT, right-hand piles
        // (Banished / Graveyard / Deck) go top-LEFT.
        //
        // The opponent's side is deliberately untouched: their column runs the
        // other way and the bottom corner already reads correctly there.
        ImVec2 npos;
        {
            const float pcx = (mn.x + mx.x) * 0.5f;
            const float mcx = mat_x + mat_w * 0.5f;
            const bool  left_side = (pcx < mcx);
            const bool  mine      = (browse_player == me);
            if (g_pv_on) {
                const ImVec2& tl = g_pv_q[0];   // top-left  of the (lifted) top card
                const ImVec2& tr = g_pv_q[1];   // top-right of the (lifted) top card
                const ImVec2& br = g_pv_q[2];   // bottom-right
                const ImVec2& bl = g_pv_q[3];   // bottom-left
                if (mine) {
                    // Nudge along the TOP edge, matching how the old code nudged
                    // along the bottom one — the edge is tilted, so a plain x
                    // offset would drift off the card as the perspective steepens.
                    const float exn = (tr.x - tl.x) * 0.06f;
                    if (left_side) npos = ImVec2(tr.x - ns.x - S(2) - exn, tr.y + S(3));
                    else           npos = ImVec2(tl.x + S(2) + exn,        tl.y + S(3));
                } else {
                    const float ex = (br.x - bl.x) * 0.06f;
                    if (left_side)   // LEFT-side pile → bottom-RIGHT corner
                        npos = ImVec2(br.x - ns.x - S(2) - ex, br.y - ns.y - S(3));
                    else             // RIGHT-side pile → bottom-LEFT corner
                        npos = ImVec2(bl.x + S(2) + ex, bl.y - ns.y - S(3));
                }
            } else {
                if (mine)
                    npos = left_side ? ImVec2(mx.x - ns.x - S(3), mn.y + S(2))
                                     : ImVec2(mn.x + S(3),        mn.y + S(2));
                else
                    npos = ImVec2(mx.x - ns.x - S(3), mx.y - ns.y - S(2));
            }
        }
        // The count itself is drawn LAST, at the very end of this lambda — see
        // there. It is the one readout on a pile that has to stay legible no
        // matter what else is happening, and the spiral ring sweeps straight
        // through this corner: drawn here it spent a third of every rotation
        // behind the sheet. Only the position is computed now, while the geometry
        // that defines it is still in hand.

        // Interactive: DOUBLE-LEFT-CLICK opens the pile browser. (Single left
        // clicks are reserved for gameplay / hold-to-pause; right-click declines
        // chains.) We hover-highlight the pile to show it's interactive.
        if (browse_player >= 0) {
            // The InvisibleButton can lose hover to a later overlapping item, so
            // we also do a direct rect hit-test. Either path counts as a click.
            ImGui::PushID(sid++);
            ImGui::SetCursorScreenPos(mn);
            bool btn_click = ImGui::InvisibleButton("##pile", ImVec2(mx.x-mn.x, mx.y-mn.y));
            bool btn_hov   = ImGui::IsItemHovered();
            ImGui::PopID();

            ImGuiIO& gio = ImGui::GetIO();
            ImVec2 mp = gio.MousePos;
            bool rect_hov = (mp.x >= mn.x && mp.x <= mx.x && mp.y >= mn.y && mp.y <= mx.y);
            // Don't let clicks meant for the open Settings overlay (top-right), the
            // card previewer, or the "Special Summon"/"Use Effect" category menu
            // fall through to the board behind them. The menu check matters here
            // specifically because rect_hov is a raw mouse-position test — unlike
            // btn_hov (ImGui::IsItemHovered()), it has no idea the menu window is
            // sitting on top, so without this a pile glow/hover kept showing right
            // through the menu whenever the two overlapped (e.g. the menu opened
            // over a neighbouring pile like Banished).
            bool hov = (btn_hov || rect_hov) && !settings::PointerInPanel() &&
                      !PointerInInfoPanel() && !PointerInCardMenu() &&
                      !PointerOverHandCard() && !PointerInSystemUi();
            // Single click (press) for the Extra-Deck summon picker; a real DOUBLE
            // click (ImGui-detected) for opening a pile viewer. Using ImGui's own
            // double-click avoids the false-positive we got from counting both the
            // button's release event and the raw press event as two clicks.
            bool single_click = hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            bool double_click = hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            (void)btn_click;

            // Special-summon cue: if this is YOUR pile and the engine is offering a
            // special summon FROM it (Extra Deck, GY, Banishment, even the Deck),
            // glow it gold so you know a summon is available there.
            bool sp_glow = (browse_player == me &&
                            engine::SpSummonsAvailableFrom((uint8_t)browse_loc));
            // Ignition-effect cue: a card sitting in this pile (most commonly the GY
            // or Banishment) can have a plain ignition effect activatable straight
            // from there (e.g. "banish this card; add 1 ... from your GY to your
            // hand"). The core already offers these in the idle activate list keyed
            // by (location, sequence) — we just weren't surfacing a click for them,
            // since this pile only ever wired up double-click-to-browse and the
            // special-summon picker. Glow + a small "Activate" menu fixes that.
            bool ign_glow = false;
            if (browse_player == me && engine::AwaitingIdle()) {
                uint8_t bl = (uint8_t)browse_loc;
                for (auto& a : engine::IdleActions())
                    if (a.kind == engine::IdleKind::Activate && (a.location & 0x7F) == bl)
                        { ign_glow = true; break; }
            }
            // Chain-window cue: during a response (chain) window, an effect you may
            // activate can live in THIS pile — most often two GY triggers landing at
            // once (e.g. cards used as material). Field/hand options glow on the board
            // already; pile options had nowhere to click, so a multi-option GY window
            // was uncloseable except by passing. Glow the pile and open a picker.
            bool chain_glow = false;
            if (browse_player == me && engine::AwaitingChain()) {
                uint8_t bl = (uint8_t)browse_loc;
                // Only OPTIONAL options glow/open this browser — a MANDATORY one is
                // handled exclusively by the dedicated Forced Effect Browser, which
                // groups every mandatory pick (from every location, piles included)
                // into one order-then-Confirm window.
                for (auto& o : engine::ChainOptions())
                    if (o.controller == engine::LocalSeat() && o.optional && (o.location & 0x7F) == bl)
                        { chain_glow = true; break; }
            }
            // ── Chain links activating FROM this pile ────────────────────────
            // A card activating out of the Graveyard or Banishment forms a chain
            // link like any other, but a pile has no per-card cell to hang the ring
            // on, so a GY/banish trigger used to build a link that was completely
            // invisible: the chain advanced with nothing on screen to show where it
            // came from. Register a ring at the PILE for every link whose source
            // card sits in here, through the same registrar the field cells use.
            //
            // The key and the anchor are computed ONCE, above the loop. They were
            // inside it — recomputing the pile's centroid and radius per link — and
            // nothing in either depends on which link is being placed.
            //
            // Pile slot key: no per-card seq, because the whole pile is one stack on
            // screen. The low byte 0xFF can never collide with a real field cell's
            // sequence, so pile links never fan against a field card's key.
            if (browse_player >= 0) {
                const uint32_t pkey = ((uint32_t)(browse_player & 0xFF) << 16) |
                                      ((uint32_t)(browse_loc & 0x7F) << 8) | 0xFFu;
                // Centre on the TOP CARD, not the flat base rect.
                //
                // In 3D the pile is lifted into a tower: g_pv_q holds the PEAK
                // top-card quad while mn/mx still describe the flat base it was
                // lifted from. Anchoring the ring to mn/mx hung it low and off to
                // the side of the card it belongs to — the same mismatch that had
                // to be fixed for this pile's zone glyph and count badge. The
                // radius comes from the top card's own width too, averaged across
                // its two horizontal edges, so the ring stays inscribed in the
                // foreshortened quad instead of being sized from the wider base.
                float pcx, pcy, prr;
                if (g_pv_on) {
                    pcx = (g_pv_q[0].x + g_pv_q[1].x + g_pv_q[2].x + g_pv_q[3].x) * 0.25f;
                    pcy = (g_pv_q[0].y + g_pv_q[1].y + g_pv_q[2].y + g_pv_q[3].y) * 0.25f;
                    const float top_w = 0.5f * ((g_pv_q[1].x - g_pv_q[0].x) +
                                                (g_pv_q[2].x - g_pv_q[3].x));
                    prr = top_w * 0.42f;
                } else {
                    pcx = (mn.x + mx.x) * 0.5f;
                    pcy = (mn.y + mx.y) * 0.5f;
                    prr = (mx.x - mn.x) * 0.42f;
                }
                for (const auto& cl : engine::ChainLinks()) {
                    if ((cl.location & 0x7F) != (uint8_t)(browse_loc & 0x7F)) continue;
                    if (cl.controller != (uint8_t)(browse_player & 1)) continue;
                    RegisterChainRing(pkey, cl.link, pcx, pcy, prr);
                }
            }

            // ── One geometry for every spinning marker on this pile ─────────
            // The gold spiral and the white ring are two marks on the SAME pile,
            // so they have to agree about where its centre is and which way the
            // mat plane runs. They used not to: the white ring rode the lifted
            // 3D tower quad (g_pv_q) while the spiral was a plain axis-aligned
            // AddImage on the flat slot rect, drawn from a different block
            // entirely. In Top-Down that put them at slightly different centres;
            // in 3D Perspective the tower is lifted well clear of the flat rect,
            // so they separated visibly and the ring stayed upright while the
            // spiral did not follow the mat at all.
            //
            // Computing the basis ONCE here and scaling it per marker is what
            // makes them concentric by construction rather than by two constants
            // that have to be kept in step by hand.
            //
            // icon_u is the unit "row" direction — in 3D taken from the averaged
            // top/bottom edge of the tower quad, in Top-Down just horizontal.
            // icon_v is icon_u turned 90°, SAME length, which is what keeps every
            // marker a true circle: using the quad's raw edge vectors would
            // inherit the slot's portrait aspect and squash them into ovals.
            // icon_ref is the pile's on-screen WIDTH in that basis, so markers
            // shrink correctly with perspective depth.
            ImVec2 icon_c, icon_u, icon_v;
            float  icon_ref;
            // 3D only: the tower top's width and depth vectors (the averaged top/
            // bottom and left/right edges). A marker is a circle lying IN the
            // pile's plane: width along icon_w, depth along icon_d scaled by the
            // card's own aspect (w/h), so the depth is foreshortened exactly as
            // the mat is and the ring lies flat on the pile instead of standing
            // up as a disc facing the camera. (Using the depth edge without the
            // aspect is what once made it an oval; leaving depth out entirely
            // made it a disc that ignored the tilt.) In Top-Down this is the same
            // true circle as before.
            ImVec2 icon_w(0.0f, 0.0f), icon_d(0.0f, 0.0f);
            bool   icon_plane = false;
            {
                if (g_pv_on) {
                    icon_c = ImVec2((g_pv_q[0].x+g_pv_q[1].x+g_pv_q[2].x+g_pv_q[3].x)*0.25f,
                                    (g_pv_q[0].y+g_pv_q[1].y+g_pv_q[2].y+g_pv_q[3].y)*0.25f);
                    ImVec2 exraw(((g_pv_q[1].x-g_pv_q[0].x) + (g_pv_q[2].x-g_pv_q[3].x)) * 0.5f,
                                 ((g_pv_q[1].y-g_pv_q[0].y) + (g_pv_q[2].y-g_pv_q[3].y)) * 0.5f);
                    float exlen = std::hypot(exraw.x, exraw.y);
                    if (exlen < 0.001f) {          // degenerate quad — arbitrary fallback
                        icon_u = ImVec2(1.0f, 0.0f);
                        icon_v = ImVec2(0.0f, 1.0f);
                        icon_ref = S(60.0f);
                    } else {
                        icon_u = ImVec2(exraw.x / exlen, exraw.y / exlen);
                        icon_v = ImVec2(-icon_u.y, icon_u.x);
                        icon_ref = exlen;
                        const ImVec2 eyraw(((g_pv_q[3].x-g_pv_q[0].x) + (g_pv_q[2].x-g_pv_q[1].x)) * 0.5f,
                                           ((g_pv_q[3].y-g_pv_q[0].y) + (g_pv_q[2].y-g_pv_q[1].y)) * 0.5f);
                        const float kCardWH = 560.0f / 816.0f;
                        icon_w = ImVec2(exraw.x / exlen, exraw.y / exlen);
                        icon_d = ImVec2(eyraw.x / exlen * kCardWH, eyraw.y / exlen * kCardWH);
                        icon_plane = std::hypot(icon_d.x, icon_d.y) > 0.001f;
                    }
                } else {
                    icon_c = ImVec2((mn.x+mx.x)*0.5f, (mn.y+mx.y)*0.5f);
                    icon_u = ImVec2(1.0f, 0.0f);
                    icon_v = ImVec2(0.0f, 1.0f);
                    icon_ref = mx.x - mn.x;
                }
            }
            // Turn a radius into the (ex, ey) axis pair DrawSpinningIcon wants.
            auto icon_axes = [&](float radius, ImVec2& ex, ImVec2& ey) {
                if (icon_plane) {   // lying in the pile's plane (3D)
                    ex = ImVec2(icon_w.x * radius, icon_w.y * radius);
                    ey = ImVec2(icon_d.x * radius, icon_d.y * radius);
                    return;
                }
                ex = ImVec2(icon_u.x * radius, icon_u.y * radius);
                ey = ImVec2(icon_v.x * radius, icon_v.y * radius);
            };

            // ── Location borders, drawn FIRST so they sit UNDER the markers ──
            // Submission order is z-order on this draw list, so the pulsing
            // "something is available here" border and the hover border both go
            // down before the spiral and the ring. They describe the SLOT; the
            // spiral and ring describe what you can do with it, and an outline
            // painted over a spinning marker cuts a hard line across it.
            const float pile_t = (float)ImGui::GetTime();
            if (sp_glow || ign_glow || chain_glow) {
                float pulse = 0.5f + 0.5f * std::sin(pile_t * 4.0f);
                PvRect(dl, mn, mx, theme::U32(theme::HEX_GOLD, 0.6f + 0.4f*pulse),
                       S(3.0f), 0, S(3.0f));
            }
            if (hov)
                PvRect(dl, mn, mx, theme::U32(theme::HEX_GOLD), S(3.0f), 0, S(2.2f));

            // ── Gold spiral: "you can Special Summon out of this pile" ───────
            // Moved here from a one-off block that only ever drew on YOUR Extra
            // Deck. The cue means "a summon is available from this pile", which
            // is equally true of the Deck, the Graveyard and Banishment — the
            // engine already answers that for any location — so it now rides the
            // same pile path they all go through, with the same geometry as the
            // white ring on top of it.
            //
            // The Extra Deck keeps its extra condition: ExtraDeckSummonsAvailable
            // also covers a QPROC card-select window, which is not an idle-menu
            // summon and so is invisible to SpSummonsAvailableFrom. Dropping that
            // would have silently removed the spiral from the case it was
            // originally written for.
            const bool swirl_on =
                browse_player == me && !v.empty() &&
                (sp_glow || (browse_loc == 0x40 && engine::ExtraDeckSummonsAvailable()));
            if (swirl_on) {
                int spw = 0, sph = 0;
                ImTextureID swirl = textures::GetUI("effects/spiral_ring_gold", &spw, &sph);
                if (swirl) {
                    // Sized from the slot's aspect so Top-Down is pixel-identical to
                    // the old `(mx.y - mn.y) * 0.68f`: icon_ref is the WIDTH there,
                    // and width * (h/w) is the height. Expressing it against the
                    // shared reference is what makes it shrink with depth in 3D
                    // instead of staying a fixed screen size on a receding pile.
                    //
                    // The ratio is only read from mn/mx in Top-Down, where those ARE
                    // the flat slot rect. In 3D they are the projected quad's
                    // axis-aligned bounding box, whose ratio is a perspective
                    // artefact — folding that into a radius derived from the quad's
                    // EDGE length would mix two unrelated bases and make the spiral
                    // grow and shrink with the mat's tilt rather than with its
                    // distance. A card slot is a fixed shape, so the printed card
                    // aspect is the honest constant to use there.
                    const float kSlotAspect = 816.0f / 560.0f;   // card h/w
                    const float slot_w = mx.x - mn.x;
                    const float slot_h = mx.y - mn.y;
                    const float aspect = (!g_pv_on && slot_w > 0.001f)
                                       ? (slot_h / slot_w) : kSlotAspect;
                    const float R = icon_ref * 0.68f * aspect;
                    const int frame = (int)(ImGui::GetTime() * 24.0) % 36;   // 6x6 sheet, ~24fps
                    const int fc = frame % 6, fr = frame / 6;
                    ImVec2 uv0((float)fc / 6.0f, (float)fr / 6.0f);
                    ImVec2 uv1((float)(fc + 1) / 6.0f, (float)(fr + 1) / 6.0f);
                    ImVec2 ex, ey; icon_axes(R, ex, ey);
                    // Angle 0: the sheet animates its own rotation, so spinning the
                    // quad as well would double the motion.
                    DrawSpinningIcon(dl, swirl, icon_c, ex, ey, 0.0f,
                                     IM_COL32(255, 255, 255, 240), uv0, uv1);
                }
            }

            if (sp_glow || ign_glow || chain_glow) {
                // EdoPro-style spinning "activation ring" hovering over the whole
                // pile — same trigger as the pulsing border above (a special
                // summon, ignition effect, or optional chain trigger is available
                // from this pile right now). A middling spin speed, matching
                // EdoPro's own (roughly one full turn every ~3.7s).
                //
                // Top-Down: centred on the pile's flat slot rect, upright (its
                // local X/Y axes are just a plain horizontal/vertical radius).
                //
                // 3D Perspective: centred on the SAME lifted-tower quad (g_pv_q)
                // the zone glyph and count badge already anchor to above, so it
                // rides the tower's peak instead of the flat mat behind it. It
                // ROTATES to match that quad's tilt (taking its angle from the
                // averaged top/bottom edge — the zone's "row" direction) but stays
                // a perfectly round circle: both local axes get the SAME radius
                // (derived from the zone's on-screen WIDTH only), not the quad's
                // own raw edge lengths. Using the raw edge vectors directly was
                // the earlier bug — a card slot is portrait (taller than wide) by
                // design, so that inherited the SLOT's own aspect ratio into the
                // ring and stretched it into an oval even before any perspective
                // tilt was involved. This is a pure rotate-plus-uniform-scale
                // (never a shear), so the ring can never become an ellipse or a
                // trapezoid — only spin and (correctly) resize with depth. See
                // DrawSpinningIcon's comment for the general local-basis mapping.
                int rgw = 0, rgh = 0;
                ImTextureID ring = textures::GetUI("act", &rgw, &rgh);
                if (ring) {
                    // Radius as a fraction of the pile's own on-screen width —
                    // 0.594 = 0.54 * 1.10, i.e. 10% bigger than the original size.
                    // Centre and axes come from the shared basis computed above,
                    // which is the whole point: this ring and the gold spiral are
                    // now concentric and identically oriented in both projections,
                    // instead of each deriving its own idea of the pile's centre.
                    const float kRingScale = 0.594f;
                    ImVec2 ex_axis, ey_axis;
                    icon_axes(icon_ref * kRingScale, ex_axis, ey_axis);
                    const float kSpinSpeed = 1.7f;   // rad/s
                    const float kTwoPi = 6.283185307179586f;
                    float angle = std::fmod(pile_t * kSpinSpeed, kTwoPi);
                    DrawSpinningIcon(dl, ring, icon_c, ex_axis, ey_axis, angle,
                                     theme::U32(theme::HEX_WHITE, 0.88f));
                }
            }

            // (The hover border is drawn with the other location borders above,
            // so it sits UNDER the spiral and the ring rather than cutting across
            // them.)
            // Feed the left-window previewer with a FACE-UP top card (GY / Banished,
            // or a revealed top-of-Deck). Face-up = public knowledge; face-down tops
            // (normal Deck / Extra) reveal nothing, so they never preview.
            if (hov && count > 0) {
                const CardInst& top = v.back();
                // A face-DOWN top (the Deck, a face-down banished card) is a back:
                // show the back, don't leave the panel on a stale card.
                if (top.id != 0)
                    next_hover_ = top.face_up ? top.id : kHoverCardBack;
            }

            // Double click ALWAYS opens the plain read-only preview — whether or not
            // the pile is glowing, and whether or not the action browser (Special
            // Summon / Use Effect) is ALREADY open on this same pile. It's a fully
            // separate overlay (pv_*), so you can keep an ordered chain pick going in
            // the action browser and still pop this open just to look. Checked FIRST
            // because ImGui's own double-click detection fires on the same event as a
            // plain single click (the second click of the pair satisfies both), so
            // single-click handling below would otherwise win and the preview could
            // never open on a glowing pile.
            if (double_click) {
                OpenPilePreview(browse_player, browse_loc,
                                browse_title ? browse_title : glyph);
            } else if ((sp_glow || ign_glow || chain_glow) && single_click) {
                // A single click NEVER opens a browser directly any more — it opens
                // the same small dropdown a field card's click uses, with one row
                // per category this pile currently offers: "Special Summon" and/or
                // "Use Effect" (ignition and chain triggers both surface as "Use
                // Effect" — the core never has an idle window and a chain window
                // open at once, so at most one of them is ever actually live).
                // Picking a row is what opens the pile browser, and — per
                // RenderCardMenu's PileBrowse dispatch — scopes it to just that
                // category's cards instead of the whole pile.
                menu_items_.clear();
                if (sp_glow) {
                    MenuItem mi; mi.label = "Special Summon";
                    mi.kind = MenuKind::PileBrowse; mi.pile_loc = browse_loc; mi.pile_mode = 1;
                    menu_items_.push_back(std::move(mi));
                }
                if (ign_glow || chain_glow) {
                    MenuItem mi; mi.label = "Use Effect";
                    mi.kind = MenuKind::PileBrowse; mi.pile_loc = browse_loc; mi.pile_mode = 2;
                    menu_items_.push_back(std::move(mi));
                }
                menu_open_ = true;
                menu_hand_slot_ = -1;   // field menu: no hand card to hold up
                menu_opened_t_ = ImGui::GetTime();
                menu_x_ = mn.x;
                menu_y_ = mn.y - S(6.f);
            }
        }

        // ── Pile count, above every pile's markers ───────────────────────────
        // Queued into the above-close-up pass rather than drawn here, and the
        // reason is neighbours. Drawing it last WITHIN this pile was not enough:
        // the gold spiral's diameter is about twice a pile's width, and your
        // piles sit in adjacent columns (Banished / Graveyard / Deck stacked, the
        // Extra Deck under the Field Spell), so a glowing pile's spiral spills
        // well over the piles either side of it. Those neighbours drew their
        // counts earlier in the frame, so the spiral covered them — which is
        // exactly the "numeral still under the animation" that per-pile ordering
        // could never fix.
        //
        // The queue is flushed once, after every zone and pile in RenderField, so
        // one late pass puts every count above every spiral and ring on the board
        // no matter which pile is glowing or what order the piles were drawn in.
        QueueAboveCloseupText(ImGui::GetFont(), ImGui::GetFontSize(), npos,
                              theme::U32(theme::HEX_GOLD), n);
        // The battle log is pointing at a card that lies in this pile.
        if (!log_lit_.empty())
            for (const CardInst& pc : v) {
                const float lk = pc.log_tag ? LogLitFor(pc.log_tag) : 0.0f;
                if (lk <= 0.0f) continue;
                const ImVec2 flat[4] = { mn, ImVec2(mx.x, mn.y), mx, ImVec2(mn.x, mx.y) };
                dfx::LogLight(g_pv_on ? g_pv_q : flat, lk, pc.log_tag == log_pin_tag_ ? (float)ImGui::GetTime() - log_pin_t_ : 9.0f);
                break;
            }
    };

    // ELOC values for the clickable board piles. (Banishment / LOCATION_REMOVED
    // 0x20 has no fixed board zone in this layout; the pile browser still views
    // it via the selection auto-open path, which uses the literal 0x20.)
    const int LOC_DECK = 0x01, LOC_GRAVE = 0x10, LOC_EXTRA = 0x40;

    // Pendulum overlay: in master rule the leftmost (seq 0) and rightmost (seq 4)
    // S/T zones double as pendulum zones. When that S/T slot is empty but a card
    // sits in the matching pendulum zone (pzone[0] = left/seq 6, pzone[1] =
    // right/seq 7), draw it in that cell with the SZONE seq the core expects.
    auto stCell = [](const Board& bd, int i, uint32_t& outSeq) -> const CardInst& {
        if (i == 0 && bd.spell[0].id == 0 && bd.pzone[0].id != 0) { outSeq = 6; return bd.pzone[0]; }
        if (i == 4 && bd.spell[4].id == 0 && bd.pzone[1].id != 0) { outSeq = 7; return bd.pzone[1]; }
        outSeq = (uint32_t)i; return bd.spell[i];
    };

    // ── Turn glow: whose action window is open ───────────────────────────────
    // A wash of light that rises off a player's BACK edge — the outer border of
    // their Spell/Trap row, the side nearest their hand — and spills forward over
    // that row: blue on your side, red on theirs. Same read as the LP bar's turn
    // crest, moved onto the mat where the player is already looking.
    //
    // Drawn HERE, with the pendulum gems and the zone FX: after the mat image and
    // before the first cell(), so a card standing in a Spell/Trap zone sits ON TOP
    // of the glow instead of being washed over by it. It is decoration; anything
    // holding information outranks it.
    //
    // Geometry comes from zoneRect on the row's two END columns rather than from
    // the mat-normalized constants directly, because in 3D Perspective the row is
    // a TRAPEZOID — it splays toward the viewer — and a straight rectangle laid
    // over it would hang off the near corners and cut the far ones. Reading the
    // real quads back out of g_pv_q gives the band the row's exact footprint in
    // both projections, and everything else is bilinear inside it.
    const float gstr = (float)settings::TurnGlowStrength() * 0.01f;
    if (settings::TurnGlowEnabled() && gstr > 0.0f) {
        // Which seat currently owns the RESPONSE WINDOW. This is a priority
        // question, not a turn question, and the two are different often enough
        // that following the turn player was simply the wrong light: the whole
        // point of the cue is "the core is waiting on THIS side right now", and
        // during your turn it waits on your opponent constantly — every chain
        // window, every quick-effect opening. So all three prompt seats are
        // consulted and the turn player is NOT a fallback. Expect it to flip
        // sides frequently; that flipping IS the information.
        //
        // ChainPromptSeat is in the chain deliberately: a chain window is the
        // single most common moment where priority sits with the player whose
        // turn it is not, and leaving it out would have left the glow stuck on
        // the turn player through exactly the case it exists to show.
        int lit = engine::IdlePromptSeat();
        if (lit < 0) lit = engine::BattlePromptSeat();
        if (lit < 0) lit = engine::ChainPromptSeat();

        // Between prompts every seat reads -1 — while a summon animates, while a
        // chain resolves, while the core is simply thinking. Holding the LAST
        // prompted seat across those gaps is what separates "flips when priority
        // moves" from "strobes off and on between every pair of prompts". The
        // held value only ever changes on a real prompt, so the glow still says
        // nothing but the truth; it just doesn't blink while saying it.
        if (g_dev_glow >= 0) lit = g_dev_glow;
        if (lit >= 0) g_mat_glow_seat = lit;

        {
            float gdt = ImGui::GetIO().DeltaTime;
            if (gdt > 0.1f) gdt = 0.1f;           // first frame / hitch
            // Faster than the LP crest's 3.2 now that this can change hands
            // several times in one chain: at 3.2 a quick pass-back would still be
            // crossfading when the next prompt arrived, and both sides would sit
            // half-lit — which reads as neither.
            float gk = gdt * 6.5f;                // ~1/6 s to swap sides
            if (gk > 1.0f) gk = 1.0f;
            for (int p = 0; p < 2; ++p) {
                float target = (g_mat_glow_seat == p) ? 1.0f : 0.0f;
                g_mat_glow_w[p] += (target - g_mat_glow_w[p]) * gk;
                if (g_mat_glow_w[p] < 0.0f) g_mat_glow_w[p] = 0.0f;
                if (g_mat_glow_w[p] > 1.0f) g_mat_glow_w[p] = 1.0f;
            }
        }

        auto glow_side = [&](bool mine) {
            const float gw = g_mat_glow_w[mine ? me : foe];
            if (gw * gstr <= 0.006f) return;

            // The row's two END columns. COLM[0] is the screen-left slot and
            // COLM[4] the screen-right one on BOTH sides: the opponent's loop
            // walks COLM[4-i], which covers the same five mat columns in the
            // opposite ORDER, so the extremes themselves never move.
            const float grow = mine ? YOU_ST_Y : OPP_ST_Y;
            ImVec2 zmn, zmx, qL[4], qR[4];
            auto grab = [&](float colx, ImVec2* out) {
                zoneRect(colx, grow, zmn, zmx);
                if (g_pv_on) {
                    out[0] = g_pv_q[0]; out[1] = g_pv_q[1];
                    out[2] = g_pv_q[2]; out[3] = g_pv_q[3];
                } else {
                    out[0] = zmn;                 out[1] = ImVec2(zmx.x, zmn.y);
                    out[2] = zmx;                 out[3] = ImVec2(zmn.x, zmx.y);
                }
            };
            grab(COLM[0], qL);
            grab(COLM[4], qR);

            // Outer edge faces that player's back; inner edge faces the middle of
            // the field. Your row is the LOWER one on screen, so its outer edge is
            // its bottom; the opponent's is the mirror.
            const ImVec2 back[2]  = { mine ? qL[3] : qL[0], mine ? qR[2] : qR[1] };
            const ImVec2 front[2] = { mine ? qL[0] : qL[3], mine ? qR[1] : qR[2] };
            dfx::TurnGlow(dl, back, front, mine, gw, gstr);
        };
        glow_side(false);   // opponent first, so your side layers over the seam
        glow_side(true);
    }

    // Geometry for a band: scaled cell size + centered block origin + row y.
    // ── Pendulum zone overlays ───────────────────────────────────────────────
    // A gem in the centre of each Pendulum Zone (S/T seq 0 and 4): BLUE on the
    // player's left, RED on their right. The opponent's are the mirror — which
    // comes free, because their columns already map through COLM[4-seq], so "their
    // seq 0" lands on our right of its own accord.
    //
    // Drawn HERE: after the mat, BEFORE the zone FX and before any card. So a card
    // in the scale covers its gem, and a negate wash paints over it — both of which
    // are things you need to see, and the gem is only decoration.
    //
    // The art is SQUARE (512x512) but a zone is 158x234, so it's fitted to the
    // zone's WIDTH and centred vertically. Fitting the rect would stretch it into
    // an oval.
    {
        const char* pz_blue = "field/pendulum_zone_blue";
        const char* pz_red  = "field/pendulum_zone_red";
        // Always a copy filtered down to about the gem's size on screen: straight from the
        // 512 px picture the thin gold rim breaks up into dots.
        // 75% opaque, then knocked back another 30% -> 0.75 * 0.70 = 52.5% (134).
        const ImU32 pz_tint = IM_COL32(255, 255, 255, 134);
        auto pend_gem = [&](bool mine, int seq, const char* name) {
            float col = COLM[mine ? seq : (4 - seq)];
            float row = mine ? YOU_ST_Y : OPP_ST_Y;
            ImVec2 zmn, zmx;
            zoneRect(col, row, zmn, zmx);
            if (g_pv_on) {
                // 3D: a skewed HORIZONTAL gem centred in the zone, lying on the tilted
                // mat like the cards. Build it INSIDE the zone's exact quad (g_pv_q from
                // the per-slot table) via bilinear interpolation — projPt carried the
                // homography residual, so the gem drifted off-centre of the printed slot.
                // u spans 88% of the zone width; v is centred and sized so gh==gw in
                // flat mat units (→ a wide, horizontal diamond on the tilted mat).
                auto Q = [&](float u, float v){
                    ImVec2 top = ImLerp(g_pv_q[0], g_pv_q[1], u);
                    ImVec2 bot = ImLerp(g_pv_q[3], g_pv_q[2], u);
                    return ImLerp(top, bot, v);
                };
                const float uw = 0.88f, vh = 0.88f * (ZNW / ZNH);   // equal flat size
                float u0 = 0.5f - uw*0.5f, u1 = 0.5f + uw*0.5f;
                float v0 = 0.5f - vh*0.5f, v1 = 0.5f + vh*0.5f;
                const ImVec2 top = Q(0.5f,v0), bot = Q(0.5f,v1);
                // Lying on the mat it is much shorter than it is wide, and the short way is
                // where the rim breaks up, so that is the one to filter for.
                const ImTextureID tex = textures::GetUIScaled(name, (int)(bot.y - top.y));
                if (tex)
                    dl->AddImageQuad(tex, Q(u0,v0), Q(u1,v0), Q(u1,v1), Q(u0,v1),
                                     ImVec2(0,0), ImVec2(1,0), ImVec2(1,1), ImVec2(0,1), pz_tint);
            } else {
                float side = (zmx.x - zmn.x) * 0.70f;
                float ccx  = (zmn.x + zmx.x) * 0.5f, ccy = (zmn.y + zmx.y) * 0.5f;
                const ImTextureID tex = textures::GetUIScaled(name, (int)side);
                if (tex)
                    dl->AddImage(tex, ImVec2(ccx-side*0.5f, ccy-side*0.5f),
                                      ImVec2(ccx+side*0.5f, ccy+side*0.5f),
                                 ImVec2(0,0), ImVec2(1,1), pz_tint);
            }
        };
        pend_gem(true,  0, pz_blue);    // your left  scale
        pend_gem(true,  4, pz_red);     // your right scale
        pend_gem(false, 0, pz_blue);    // theirs — mirrored by COLM[4-seq]
        pend_gem(false, 4, pz_red);
    }

    // ── Zone FX (live, cosmetic) ─────────────────────────────────────────────
    // Drawn in three layers. The WASH goes down here — after the mat, before any
    // card — because it belongs on the mat under whatever stands in the zone. The
    // column STRIKES and the crackling ARCS are collected here and painted in the
    // overlay pass after every card and pile (see "Column strikes and arcs"): a
    // lightning strike sliding under the zone rims and the cards is what made the
    // old film look like it was happening inside the mat rather than across it.
    //
    // Sources, all merged per zone so two of them never stack on one slot:
    //   • scripted HINT_ZONE ZoneFX (optional flavour, see constant.lua)
    //   • engine::AutoWashMask — cards the core negated together (column / area)
    //   • engine::DisabledFieldMask — zones the core switched off (drawn sealed)
    // The state-driven ones need no script and clear themselves when the core
    // does — see the Zone FX block in duel_engine.hpp.
    engine::UpdateZoneFX(ImGui::GetIO().DeltaTime);
    // One zone's quad, in either view. `pl` is the zone's controller; EMZ seqs
    // 5/6 are shared slots and the opponent's run mirrored, like their columns.
    auto zone_quad = [&](int pl, bool monster, int seq, ImVec2 q[4]) -> bool {
        const bool mine = (pl == me);
        ImVec2 zmn, zmx;
        if (monster && (seq == 5 || seq == 6)) {
            const int ph = mine ? (seq - 5) : (1 - (seq - 5));
            zoneRect(EMZX[ph], EMZ_Y, zmn, zmx);
        } else if (seq >= 0 && seq <= 4) {
            const float row = monster ? (mine ? YOU_MON_Y : OPP_MON_Y)
                                      : (mine ? YOU_ST_Y  : OPP_ST_Y);
            zoneRect(COLM[mine ? seq : (4 - seq)], row, zmn, zmx);
        } else {
            return false;
        }
        if (persp3d && g_pv_on) { for (int i = 0; i < 4; ++i) q[i] = g_pv_q[i]; }
        else { q[0] = zmn; q[1] = ImVec2(zmx.x, zmn.y); q[2] = zmx; q[3] = ImVec2(zmn.x, zmx.y); }
        return true;
    };
    struct ZapDraw { ImVec2 q[4]; float t; uint32_t seed; };
    struct ArcDraw { ImVec2 q[4]; float a; uint32_t seed; bool sealed; };
    std::vector<ZapDraw> zap_draws;
    std::vector<ArcDraw> arc_draws;
    {
        // Per-zone presence this frame, by kind (0 wash, 1 sealed), indexed by the
        // zone's PHYSICAL slot: [seat-relative side][bit] with EMZ folded onto
        // side 0 so a shared Extra Monster Zone is one slot, not two.
        uint16_t want[2][2] = { { 0, 0 }, { 0, 0 } };
        auto slot_of = [&](int pl, int bit, int& side, int& sbit) {
            side = (pl == me) ? 0 : 1; sbit = bit;
            if (bit == 5 || bit == 6) { if (side == 1) sbit = (bit == 5) ? 6 : 5; side = 0; }
        };
        auto mark = [&](int kind, int pl, uint16_t mask) {
            for (int bit = 0; bit < 13; ++bit) {
                if (!(mask & (1u << bit)) || bit == 7) continue;
                int side, sbit; slot_of(pl, bit, side, sbit);
                want[kind][side] |= (uint16_t)(1u << sbit);
            }
        };
        for (const engine::ZoneFX& zfx : engine::ZoneFXList())
            if (zfx.kind == engine::ZoneFXKind::Negated)
                mark(0, zfx.player, (uint16_t)((zfx.mzone & 0x7F) | ((zfx.szone & 0x1F) << 8)));
        for (int pl = 0; pl < 2; ++pl) mark(0, pl, engine::AutoWashMask(pl));
        const uint32_t dis = engine::DisabledFieldMask();
        for (int pl = 0; pl < 2; ++pl) mark(1, pl, (uint16_t)((dis >> (16 * pl)) & 0x1F7F));

        // Fade each slot in and out rather than popping. Reset with the duel.
        static float    s_fade[2][2][16];
        static uint64_t s_fade_epoch = ~0ull;
        if (s_fade_epoch != engine::DuelEpoch()) {
            s_fade_epoch = engine::DuelEpoch();
            for (auto& k : s_fade) for (auto& sd : k) for (float& f : sd) f = 0.0f;
        }
        const float dt = ImGui::GetIO().DeltaTime;
        for (int kind = 0; kind < 2; ++kind)
            for (int side = 0; side < 2; ++side)
                for (int bit = 0; bit < 13; ++bit) {
                    float& f = s_fade[kind][side][bit];
                    const bool on = (want[kind][side] & (1u << bit)) != 0;
                    f += (on ? dt / 0.30f : -dt / 0.25f);
                    f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
                    if (f <= 0.0f) continue;
                    // Sealed wins where both apply: an unusable zone says more.
                    if (kind == 0 && s_fade[1][side][bit] >= f) continue;
                    const int pl = (side == 0) ? me : (1 - me);
                    const bool monster = bit < 8;
                    const int seq = monster ? bit : bit - 8;
                    ArcDraw ad;
                    if (!zone_quad(pl, monster, seq, ad.q)) continue;
                    const float ease = f * f * (3.0f - 2.0f * f);
                    zonefx::Wash(dl, ad.q, ease, kind == 1);
                    ad.a = ease; ad.sealed = (kind == 1);
                    ad.seed = (uint32_t)(kind * 977 + side * 131 + bit * 31 + 7);
                    arc_draws.push_back(ad);
                }
    }
    // Column strikes. Each engine entry strikes one player's HALF of a column;
    // they are gathered per physical mat column first, because a column struck
    // on both halves at once is ONE strike and must be drawn as one continuous
    // bolt end to end — two half-bolts meeting in the centre band read as a
    // strike that stops and starts again halfway down the mat.
    {
        struct Half { bool on = false; float t = 0.0f; uint32_t seed = 0; bool emz = false; };
        Half halves[5][2];                      // [screen column][0 = your half, 1 = theirs]
        for (const engine::ZoneFX& zfx : engine::ZoneFXList()) {
            if (zfx.kind != engine::ZoneFXKind::ColumnZap) continue;
            const bool mine = ((int)zfx.player == me);
            // Columns by the player's own sequence; an EMZ bit (mzone 5 / 6)
            // names the column it sits in (their seq 1 / 3) and carries the
            // strike on through it.
            uint16_t cols = (uint16_t)((zfx.mzone | zfx.szone) & 0x1F);
            if (zfx.mzone & 0x20) cols |= 0x02;
            if (zfx.mzone & 0x40) cols |= 0x08;
            for (int seq = 0; seq < 5; ++seq) {
                if (!(cols & (1u << seq))) continue;
                Half& h = halves[mine ? seq : (4 - seq)][mine ? 0 : 1];
                const bool emz = (seq == 1 && (zfx.mzone & 0x20)) || (seq == 3 && (zfx.mzone & 0x40));
                if (!h.on || zfx.t < h.t) {
                    h.t = zfx.t;
                    h.seed = zfx.seed ^ (uint32_t)(seq * 0x9E3779B1u) ^ (uint32_t)(zfx.player * 0x85EBCA6Bu);
                }
                h.on = true;
                h.emz = h.emz || emz;
            }
        }
        // One edge of a zone, left point then right, in either view.
        auto edge = [&](float nx, float ny, bool top, ImVec2& l, ImVec2& r) {
            ImVec2 zmn, zmx;
            zoneRect(nx, ny, zmn, zmx);
            if (persp3d) { l = top ? g_pv_q[0] : g_pv_q[3]; r = top ? g_pv_q[1] : g_pv_q[2]; }
            else { const float y = top ? zmn.y : zmx.y; l = ImVec2(zmn.x, y); r = ImVec2(zmx.x, y); }
        };
        // Push an end along the column's own axis, as a fraction of the span so
        // it holds at any mat size and in both views.
        auto push = [](ImVec2 from, ImVec2 to, float k) {
            return ImVec2(to.x + (to.x - from.x) * k, to.y + (to.y - from.y) * k);
        };
        auto lerp2 = [](ImVec2 a, ImVec2 b, float k) {
            return ImVec2(a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k);
        };
        // A touch wider than the slot at both ends so the strike overhangs the
        // zone frames, flared about each end's own centre so the 3D taper holds.
        auto emit = [&](ImVec2 tal_l, ImVec2 tal_r, ImVec2 tip_l, ImVec2 tip_r, float t, uint32_t seed) {
            const float kFlare = 0.14f;
            auto flare = [&](ImVec2& l, ImVec2& r) {
                const float cx = (l.x + r.x) * 0.5f;
                l.x = cx + (l.x - cx) * (1.0f + kFlare);
                r.x = cx + (r.x - cx) * (1.0f + kFlare);
            };
            flare(tal_l, tal_r);
            flare(tip_l, tip_r);
            ZapDraw zd;
            zd.q[0] = tal_l; zd.q[1] = tal_r; zd.q[2] = tip_r; zd.q[3] = tip_l;
            zd.t = t; zd.seed = seed;
            zap_draws.push_back(zd);
        };
        for (int c = 0; c < 5; ++c) {
            const Half& hy = halves[c][0];
            const Half& ho = halves[c][1];
            if (!hy.on && !ho.on) continue;
            const float col = COLM[c];
            const bool has_emz = (c == 1 || c == 3);
            const float emz_x = EMZX[c == 1 ? 0 : 1];
            // The column's landmarks: each half's back edge (outer) and the edge
            // of its monster row facing the centre (inner).
            ImVec2 yo_l, yo_r, yi_l, yi_r, oo_l, oo_r, oi_l, oi_r;
            edge(col, YOU_ST_Y,  false, yo_l, yo_r);   // your outer: bottom of your S/T row
            edge(col, YOU_MON_Y, true,  yi_l, yi_r);   // your inner: top of your monster row
            edge(col, OPP_ST_Y,  true,  oo_l, oo_r);   // their outer: top of their S/T row
            edge(col, OPP_MON_Y, false, oi_l, oi_r);   // their inner: bottom of their monster row

            // ── Both halves at once: one bolt, back row to back row ──
            // Only when the two started together (one hit); two unrelated
            // strikes that merely overlap keep their own bolts.
            if (hy.on && ho.on && std::fabs(hy.t - ho.t) < 0.25f) {
                const float kOut = 0.05f;              // half the per-half overshoot: twice the span
                emit(push(oo_l, yo_l, kOut), push(oo_r, yo_r, kOut),
                     push(yo_l, oo_l, kOut), push(yo_r, oo_r, kOut),
                     hy.t > ho.t ? hy.t : ho.t, hy.seed ^ (ho.seed * 0x27D4EB2Du));
                continue;
            }
            // ── One half: from that player's back row toward the centre ──
            // It does not cross to the other side: the strike is addressed to one
            // player's zones. Where the column has an Extra Monster Zone the end
            // is decided by it — run THROUGH it when it was hit, stop just short
            // of it when it was not, rather than fizzling out halfway across it.
            for (int side = 0; side < 2; ++side) {
                const Half& h = side == 0 ? hy : ho;
                if (!h.on) continue;
                const ImVec2 out_l = side == 0 ? yo_l : oo_l, out_r = side == 0 ? yo_r : oo_r;
                const ImVec2 in_l  = side == 0 ? yi_l : oi_l, in_r  = side == 0 ? yi_r : oi_r;
                ImVec2 tip_l, tip_r;
                if (has_emz) {
                    ImVec2 near_l, near_r, far_l, far_r;
                    edge(emz_x, EMZ_Y, side != 0, near_l, near_r);   // EMZ edge facing this half
                    edge(emz_x, EMZ_Y, side == 0, far_l, far_r);     // and the edge beyond it
                    if (h.emz) {
                        tip_l = push(near_l, far_l, 0.35f);
                        tip_r = push(near_r, far_r, 0.35f);
                    } else {
                        tip_l = lerp2(in_l, near_l, 0.80f);
                        tip_r = lerp2(in_r, near_r, 0.80f);
                    }
                } else {
                    // 0.22 inward reaches into the centre band without touching
                    // the other player's rows.
                    tip_l = push(out_l, in_l, 0.22f);
                    tip_r = push(out_r, in_r, 0.22f);
                }
                emit(push(in_l, out_l, 0.10f), push(in_r, out_r, 0.10f), tip_l, tip_r, h.t, h.seed);
            }
        }
    }

    // ── Opponent (top) — a 180° mirror of your side, placed on the mat ────────
    if (!st.no_opponent) {
        ImVec2 mn,mx;
        // spell/trap row (columns mirrored: opp seq i sits opposite your seq i)
        for (int i=0;i<5;++i) {
            zoneRect(COLM[4-i], OPP_ST_Y, mn, mx);
            uint32_t sseq; const CardInst& sc = stCell(opp, i, sseq);
            cell(mn,mx,sc,opp_line,"ST", false, 0x08, sseq, (uint8_t)foe);
            spell_cx_[foe][i]=(mn.x+mx.x)*0.5f; spell_cy_[foe][i]=(mn.y+mx.y)*0.5f;
        }
        // monster row
        for (int i=0;i<5;++i) {
            zoneRect(COLM[4-i], OPP_MON_Y, mn, mx);
            cell(mn,mx,opp.monster[i],opp_line,"M", false, 0x04, (uint32_t)i, (uint8_t)foe);
            mon_cx_[foe][i]=(mn.x+mx.x)*0.5f; mon_cy_[foe][i]=(mn.y+mx.y)*0.5f;
        }
        // field spell (far-right column, lower — mirrors your far-left upper)
        zoneRect(OPP_FIELD_X, OPP_FIELD_Y, mn, mx);
        cell(mn,mx,opp.field,opp_line,"F",false, 0x08, 5, (uint8_t)foe);
        // Store the centre like every other zone — this was the ONLY zone without
        // it, so anything arriving at the OPPONENT'S Field Zone (Sylvestrie field
        // swaps, "place in either player's Field Zone" effects) hit the ex==0
        // bail-out in spawn_field_arrival and teleported in with no animation;
        // fly-outs FROM it also couldn't resolve their source.
        field_cx_[foe]=(mn.x+mx.x)*0.5f; field_cy_[foe]=(mn.y+mx.y)*0.5f;
        // Piles — far-left column, mirroring yours: Deck (top), Graveyard,
        // Banished (bottom).
        zoneRect(OPP_DECK_X, OPP_DECK_Y, mn, mx);
        pileBox(mn,mx,opp.deck,opp_line,"D",foe,LOC_DECK,PileTitle("Opponent's Deck", "Top Player's Deck"));
        NotePileTop(0, foe, persp3d, mn, mx);
        // Draw flights source from HERE. In 3D take the lifted deck tower's centre
        // (g_pv_q, set by pileBox) so cards lift off the perspective deck instead of
        // flying out of the flat 2D base — which read as "vertical, from the 2D mat".
        if (persp3d && g_pv_on) {
            deck_pile_x_[foe]=(g_pv_q[0].x+g_pv_q[1].x+g_pv_q[2].x+g_pv_q[3].x)*0.25f;
            deck_pile_y_[foe]=(g_pv_q[0].y+g_pv_q[1].y+g_pv_q[2].y+g_pv_q[3].y)*0.25f;
        } else {
            deck_pile_x_[foe]=(mn.x+mx.x)*0.5f; deck_pile_y_[foe]=(mn.y+mx.y)*0.5f;
        }
        zoneRect(OPP_GY_X, OPP_GY_Y, mn, mx);
        pileBox(mn,mx,opp.grave,opp_line,"GY",foe,LOC_GRAVE,PileTitle("Opponent's Graveyard", "Top Player's Graveyard"));
        gy_pile_x_[foe]=(mn.x+mx.x)*0.5f; gy_pile_y_[foe]=(mn.y+mx.y)*0.5f;
        zoneRect(OPP_BAN_X, OPP_BAN_Y, mn, mx);
        pileBox(mn,mx,opp.banish,opp_line,"B",foe,LOC_BANISH,PileTitle("Opponent's Banished", "Top Player's Banished"));
        banish_pile_x_[foe]=(mn.x+mx.x)*0.5f; banish_pile_y_[foe]=(mn.y+mx.y)*0.5f;
        // extra deck (far-right column, upper — mirrors your far-left lower)
        zoneRect(OPP_EXTRA_X, OPP_EXTRA_Y, mn, mx);
        pileBox(mn,mx,opp.extra,emz_line,"E",foe,LOC_EXTRA,PileTitle("Opponent's Extra Deck", "Top Player's Extra Deck"));
        NotePileTop(1, foe, persp3d, mn, mx);
        extra_pile_x_[foe]=(mn.x+mx.x)*0.5f; extra_pile_y_[foe]=(mn.y+mx.y)*0.5f;
    }
    // ── Band 2: center — EMZ (cols 1,3) + phase buttons in the dead-center gap ──
    {
        ImVec2 e1mn,e1mx,e2mn,e2mx;
        zoneRect(EMZX[0], EMZ_Y, e1mn, e1mx);
        zoneRect(EMZX[1], EMZ_Y, e2mn, e2mx);
        // The two Extra Monster Zones are SHARED and central. Each may be controlled
        // by either player; show whichever side occupies it with that side's
        // controller (so face-down EMZ monsters are gated by public knowledge, and
        // an opponent's EMZ monster renders flipped). The opponent is mirrored, so
        // your left EMZ (screen-left, slot 0) is the opponent's right (their seq 6).
        auto emzCell = [&](int slot, uint8_t& con, uint32_t& seq) -> const CardInst& {
            if (you.extra_mon[slot].id != 0) { con = (uint8_t)me; seq = (uint32_t)(5 + slot); return you.extra_mon[slot]; }
            int os = 1 - slot;   // opponent mirrored
            if (opp.extra_mon[os].id != 0) { con = (uint8_t)foe; seq = (uint32_t)(5 + os); return opp.extra_mon[os]; }
            con = (uint8_t)me; seq = (uint32_t)(5 + slot); return you.extra_mon[slot];
        };
        uint8_t ec1, ec2; uint32_t es1, es2;
        const CardInst& em1 = emzCell(0, ec1, es1);
        const CardInst& em2 = emzCell(1, ec2, es2);
        // Re-set the perspective quad (g_pv_q) for EACH zone immediately before its
        // cell. The two upfront zoneRect calls both ran, leaving g_pv_q on the RIGHT
        // EMZ — so the LEFT EMZ's card, border and hover rim were drawn on the wrong
        // (right) quad, badly offset. Redo per-zone so each draws on its own quad.
        zoneRect(EMZX[0], EMZ_Y, e1mn, e1mx);
        cell(e1mn,e1mx,em1,emz_line,"EMZ", false, 0x04, es1, ec1);
        zoneRect(EMZX[1], EMZ_Y, e2mn, e2mx);
        cell(e2mn,e2mx,em2,emz_line,"EMZ", false, 0x04, es2, ec2);
        // Record EMZ centers (seq 5,6) so a monster/material leaving an Extra
        // Monster Zone can be sourced from where it sat, not the hand. The two EMZ
        // are SHARED central zones, so mirror the centres to both player indices —
        // a card leaving an EMZ sources correctly whoever controls it.
        emz_cx_[0][0] = (e1mn.x+e1mx.x)*0.5f; emz_cy_[0][0] = (e1mn.y+e1mx.y)*0.5f;
        emz_cx_[0][1] = (e2mn.x+e2mx.x)*0.5f; emz_cy_[0][1] = (e2mn.y+e2mx.y)*0.5f;
        emz_cx_[1][0] = emz_cx_[0][0]; emz_cy_[1][0] = emz_cy_[0][0];
        emz_cx_[1][1] = emz_cx_[0][1]; emz_cy_[1][1] = emz_cy_[0][1];

        // ── Phase indicator: a box just LEFT of the left EMZ showing the current
        // game phase (DRAW / STANDBY / MAIN1 / BATTLE / MAIN2 / END). Because the
        // core races through DRAW/STANDBY in a single instant, we latch each phase
        // the engine passes through and show it for a brief minimum time, so the
        // sequence is actually readable.
        {
            // Enqueue any new engine phase we haven't queued yet.
            if (st.phase != last_eng_phase_) {
                phase_queue_.push_back(st.phase);
                last_eng_phase_ = st.phase;
                if (phase_queue_.size() > 16) // safety cap
                    phase_queue_.erase(phase_queue_.begin());
            }
            // Advance the shown phase, holding each for a minimum time.
            const float kMinShow = 0.75f;   // seconds each phase stays up
            phase_timer_ += ImGui::GetIO().DeltaTime;
            if (!phase_queue_.empty()) {
                if (shown_phase_ == 0) {     // nothing shown yet → take first
                    shown_phase_ = phase_queue_.front();
                    phase_queue_.erase(phase_queue_.begin());
                    phase_timer_ = 0.0f;
                } else if (phase_timer_ >= kMinShow) {
                    shown_phase_ = phase_queue_.front();
                    phase_queue_.erase(phase_queue_.begin());
                    phase_timer_ = 0.0f;
                }
            }
            // Launch the big slide-in banner whenever the shown phase changes.
            if (shown_phase_ != phase_slide_shown_) {
                phase_slide_shown_ = shown_phase_;
                if (shown_phase_ != 0) { phase_slide_code_ = shown_phase_; phase_slide_t_ = 0.0f; }
            }

            // (The old crimson phase-name plate used to draw here, at
            // e1mn.x - phw - gap — which is exactly where the LEFT phase slot now
            // sits, so it read as a red box around Draw/Standby/Main1. The textured
            // phase bar below states the phase far better, and the big slide-in
            // banner still announces each change, so the plate is gone. The phase
            // tracking above (shown_phase_ / phase_timer_) stays: the bar uses both
            // to pick its art and to flash the newly-entered phase.)
        }

        // ── Phase bar: three slots in the EMZ band's three gaps ───────────────
        // The mat's two EMZ zones split that band into exactly three empty
        // regions, which is where the bar lives:
        //
        //   LEFT   where you ARE. Draw → Standby → Main1 replace each other in
        //          place as the turn advances. Never clickable, so always drawn
        //          DARK — you can't go back to a phase you're already past/in.
        //   MIDDLE where you can GO. "Battle" until you enter it, then it becomes
        //          "Main2".
        //   RIGHT  "End", always present.
        //
        // Highlight == available: the lit art means "you can click this", the dark
        // (_pressed) art means unavailable or mid-switch. So Main1 sits dark while
        // you're in Main1, and Battle/Main2/End light up exactly when enterable.
        bool in_battle = engine::AwaitingBattle();
        bool can_bp = engine::AwaitingIdle() && engine::CanEnterBattle();
        bool can_m2 = in_battle && engine::CanGoMain2();
        bool can_ep = (engine::AwaitingIdle() && engine::CanEnterEndPhase()) ||
                      (in_battle && engine::CanEndFromBattle());

        // Left slot follows the turn: whichever of Draw/Standby/Main1 we last saw.
        // Past Main1 (battle/main2/end) it holds on Main1 — the last one it owns.
        // shown_phase_ is 0 until the first phase actually arrives, and the slot
        // stays BLANK for it — defaulting to Main1 there meant a duel opened
        // showing "Main1" before any phase had begun.
        const char* left_base = nullptr;
        if      (shown_phase_ == 0x01) left_base = "phase_draw";
        else if (shown_phase_ == 0x02) left_base = "phase_standby";
        else if (shown_phase_ != 0)    left_base = "phase_main1";

        // ── Entry flash ───────────────────────────────────────────────────────
        // A slot lights up for a moment as its phase begins, then settles back to
        // whatever its availability says. phase_timer_ already resets to 0 on every
        // phase change (it drove the old plate's blink), so it's exactly the clock
        // we need. Slots that are lit anyway (an enterable Battle/End) simply stay
        // lit — the flash can only ever ADD light, never take it away.
        const float kFlash = 0.55f;
        bool flashing = (phase_timer_ < kFlash);
        auto entering = [&](bool mine) { return flashing && mine; };
        // Which slot owns the phase we just entered?
        bool flash_left = entering(shown_phase_ == 0x01 || shown_phase_ == 0x02 ||
                                   shown_phase_ == 0x04);
        bool flash_mid  = entering(in_battle ? (shown_phase_ == 0x100)
                                             : (shown_phase_ >= 0x08 && shown_phase_ <= 0x80));
        bool flash_right = entering(shown_phase_ == 0x200);

        auto phase_slot = [&](float nx, const char* base, bool lit, bool clickable,
                              const char* id) -> bool {
            if (!base) return false;      // blank slot (no phase yet) — draw nothing
            ImVec2 bmn, bmx;
            if (persp3d) {
                // IDENTICAL to Top-Down: same flat rectangle at the same Top-Down SIZE
                // (flat_mat_*, never perspective-scaled) — only the CENTER is relocated
                // to the projected Extra-Monster-Zone row so it sits on that line.
                ImVec2 c = projPt(nx + PHASE_W * 0.5f, PHASE_Y + PHASE_H * 0.5f);
                float bw = PHASE_W * flat_mat_w, bh = PHASE_H * flat_mat_h;
                bmn = ImVec2(c.x - bw * 0.5f, c.y - bh * 0.5f);
                bmx = ImVec2(c.x + bw * 0.5f, c.y + bh * 0.5f);
            } else {
                bmn=ImVec2(mat_x + nx * mat_w, mat_y + PHASE_Y * mat_h);
                bmx=ImVec2(bmn.x + PHASE_W * mat_w, bmn.y + PHASE_H * mat_h);
            }
            char tex_name[64];
            std::snprintf(tex_name, sizeof(tex_name), "buttons/%s_%s",
                          base, lit ? "normal" : "pressed");
            int tw = 0, th = 0;
            ImTextureID tex = textures::GetUI(tex_name, &tw, &th);
            bool pressed = false;
            if (clickable) {
                ImGui::SetCursorScreenPos(bmn);
                ImGui::InvisibleButton(id, ImVec2(bmx.x - bmn.x, bmx.y - bmn.y));
                pressed = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                // No hover art ships for phase buttons, so lift the lit variant
                // slightly instead of swapping textures. The button ART is inset
                // ~10px inside its 320×112 texture (that margin used to hold a baked
                // glow, now stripped), so hug the rim to the ART bounds rather than
                // the full cell — otherwise the gold rim floats out past the button
                // edge where the glow padding used to be.
                if (ImGui::IsItemHovered() && tex) {
                    dl->AddImage(tex, bmn, bmx, ImVec2(0,0), ImVec2(1,1),
                                 IM_COL32(255,255,255,255));
                    float insx = (bmx.x - bmn.x) * (10.0f / 320.0f);
                    float insy = (bmx.y - bmn.y) * (10.0f / 112.0f);
                    ImVec2 rmn(bmn.x + insx, bmn.y + insy);
                    ImVec2 rmx(bmx.x - insx, bmx.y - insy);
                    dl->AddRect(rmn, rmx, theme::U32(theme::HEX_GOLD, 0.55f), S(3.0f),
                                0, S(1.5f));
                    return pressed;
                }
            }
            if (tex) dl->AddImage(tex, bmn, bmx);
            return pressed;
        };

        // LEFT — indicator only: never clickable. Lit ONLY for the entry flash.
        phase_slot(PHASE_LX, left_base, flash_left, false, "##ph_left");
        // MIDDLE — Battle, or Main2 once the Battle Phase is entered.
        if (phase_slot(PHASE_MX, in_battle ? "phase_main2" : "phase_bp",
                       (in_battle ? can_m2 : can_bp) || flash_mid,
                       in_battle ? can_m2 : can_bp, "##ph_mid")) {
            if (in_battle) engine::ChooseMain2();
            else           engine::ChooseBattlePhase();
        }
        // RIGHT — End Phase.
        if (phase_slot(PHASE_RX, "phase_end", can_ep || flash_right, can_ep, "##ph_end")) {
            if (in_battle) engine::ChooseEndPhaseFromBattle();
            else           engine::ChooseEndPhase();
        }
    }
    // ── Your (bottom) side, placed on the mat ─────────────────────────────────
    {
        ImVec2 mn,mx;
        // monster row
        for (int i=0;i<5;++i) {
            zoneRect(COLM[i], YOU_MON_Y, mn, mx);
            cell(mn,mx,you.monster[i],you_line,"M", false, 0x04, (uint32_t)i, (uint8_t)me);
            mon_cx_[me][i]=(mn.x+mx.x)*0.5f; mon_cy_[me][i]=(mn.y+mx.y)*0.5f;
        }
        // spell/trap row
        for (int i=0;i<5;++i) {
            zoneRect(COLM[i], YOU_ST_Y, mn, mx);
            uint32_t sseq; const CardInst& sc = stCell(you, i, sseq);
            cell(mn,mx,sc,you_line,"ST", false, 0x08, sseq, (uint8_t)me);
            spell_cx_[me][i]=(mn.x+mx.x)*0.5f; spell_cy_[me][i]=(mn.y+mx.y)*0.5f;
        }
        // field spell (far-left column, upper)
        zoneRect(YOU_FIELD_X, YOU_FIELD_Y, mn, mx);
        cell(mn,mx,you.field,you_line,"F",false, 0x08, 5, (uint8_t)me);
        field_cx_[me]=(mn.x+mx.x)*0.5f; field_cy_[me]=(mn.y+mx.y)*0.5f;
        // extra deck (far-left column, lower — beneath the Field Spell)
        zoneRect(YOU_EXTRA_X, YOU_EXTRA_Y, mn, mx);
        pileBox(mn,mx,you.extra,emz_line,"E",me,LOC_EXTRA,PileTitle("Your Extra Deck", "Bottom Player's Extra Deck"));
        NotePileTop(1, me, persp3d, mn, mx);
        extra_pile_x_[me]=(mn.x+mx.x)*0.5f; extra_pile_y_[me]=(mn.y+mx.y)*0.5f;
        // (The gold spiral-ring that marks "a Special Summon is available from
        // this pile" now lives inside pileBox itself, drawn on the same centre
        // and axes as the white activation ring — see the shared icon basis
        // there. It used to be drawn here, only for the Extra Deck, from the flat
        // slot rect, which is why it never agreed with the ring in 3D.)
        // Piles — far-right column, all one column: Banished (top), Graveyard,
        // Deck (bottom). Banished moved here from the old monster-row slot.
        zoneRect(YOU_BAN_X, YOU_BAN_Y, mn, mx);
        pileBox(mn,mx,you.banish,you_line,"B",me,LOC_BANISH,PileTitle("Your Banished", "Bottom Player's Banished"));
        banish_pile_x_[me]=(mn.x+mx.x)*0.5f; banish_pile_y_[me]=(mn.y+mx.y)*0.5f;
        zoneRect(YOU_GY_X, YOU_GY_Y, mn, mx);
        pileBox(mn,mx,you.grave,you_line,"GY",me,LOC_GRAVE,PileTitle("Your Graveyard", "Bottom Player's Graveyard"));
        gy_pile_x_[me]=(mn.x+mx.x)*0.5f; gy_pile_y_[me]=(mn.y+mx.y)*0.5f;
        zoneRect(YOU_DECK_X, YOU_DECK_Y, mn, mx);
        pileBox(mn,mx,you.deck,you_line,"D",me,LOC_DECK,PileTitle("Your Deck", "Bottom Player's Deck"));
        NotePileTop(0, me, persp3d, mn, mx);
        // Source draw flights from the lifted 3D deck tower centre (see foe deck above).
        if (persp3d && g_pv_on) {
            deck_pile_x_[me]=(g_pv_q[0].x+g_pv_q[1].x+g_pv_q[2].x+g_pv_q[3].x)*0.25f;
            deck_pile_y_[me]=(g_pv_q[0].y+g_pv_q[1].y+g_pv_q[2].y+g_pv_q[3].y)*0.25f;
        } else {
            deck_pile_x_[me]=(mn.x+mx.x)*0.5f; deck_pile_y_[me]=(mn.y+mx.y)*0.5f;
        }
    }

    // ── Field close-up arts (flush) ───────────────────────────────────────────
    // Each qualifying monster queued its own card quad during the zone passes
    // above (see the CloseupDraw queue in `cell`). Painting the whole set here,
    // once the last zone is down, is what lets a close-up rise above its card and
    // over the row in front of it without a later cell drawing on top of it.
    //
    // This sits as early as it possibly can — right after the final zone, before
    // the hands — so that everything drawn later is above the close-ups for free:
    // chain rings, the attack arrow, targeting arrows, equip links, flying cards
    // and the attack swing. (The swinging card's own zone was skipped by `cell`
    // via swing_hidden, so its close-up is drawn once, on the moving copy, in the
    // swing block further down.)
    for (int cui = 0; cui < g_cudn; ++cui)
        DrawCloseupOnQuad(dl, g_cud[cui].q, g_cud[cui].code, g_cud[cui].bob, 1.0f);

    // …and immediately re-lay everything `cell` deferred — the attack sword, the
    // negated stamp, the ATK/DEF plate and the Level/Rank/Link badge — so a card's
    // own readouts always win over the artwork hovering in front of them.
    for (int i = 0; i < g_scale_gems; ++i) DrawScaleGem(dl, g_scale_gem[i]);
    for (int aci = 0; aci < g_acun; ++aci) {
        const AboveCuDraw& ad = g_acu[aci];
        switch (ad.kind) {
        case 0: dl->AddImage(ad.tex, ad.mn, ad.mx, ImVec2(0,0), ImVec2(1,1), ad.col); break;
        case 1: dl->AddRectFilled(ad.mn, ad.mx, ad.col, ad.rounding); break;
        case 2: dl->AddRect(ad.mn, ad.mx, ad.col, ad.rounding, 0, ad.thick); break;
        default: dl->AddText(ad.font, ad.fsize, ad.mn, ad.col, ad.text); break;
        }
    }
    dfx::DrawLogLights(dl);
    dfx::DrawCounters(dl);

    // The beams of picked field cards, over every field card (see SelectBeam).
    for (const SelectBeam& bm : SelectBeams()) DrawSelectBeam(dl, bm);
    SelectBeams().clear();

    // ── Hands (with draw animation) ──────────────────────────────────────────
    // Detect new draws: if a hand grew since last frame, spawn a fly-in anim for
    // each newly added card. Animating cards fly from the deck pile to their slot.
    float dt = ImGui::GetIO().DeltaTime;
    if (dt > 0.1f) dt = 0.1f;   // clamp big hitches (e.g. first frame)
    // Behind the curtain the deal is SPAWNED but not ADVANCED. That distinction
    // is the whole trick: the anims are created on the first covered frame, so
    // every card is already accounted for and none is drawn sitting statically in
    // hand; but each one stays at the t it was born with — the first at 0.0, the
    // rest at their negative stagger offsets — which renders as a single card
    // back resting on the deck pile, i.e. as nothing at all. The moment the
    // curtain clears, dt comes back and the whole hand deals out in front of the
    // player, from the deck, in order, with its sounds.
    if (g_entry_hold) dt = 0.0f;

    auto spawn_new_draws = [&](int player, const std::vector<CardInst>& hand) {
        int n = (int)hand.size();
        if (n > seen_hand_[player]) {
            for (int i = seen_hand_[player]; i < n; ++i) {
                DrawAnim a;
                a.player = player; a.hand_index = i; a.id = hand[i].id;
                // Same family as the board flights (see CardFlightDur): a deal
                // crosses roughly half the field.
                a.dur = 0.48f / settings::CardSpeedScale();
                // Stagger multiple simultaneous draws so they deal one-by-one, but
                // tightly (EdoPro deals ~1 card / 5 frames) so the draw sounds read
                // as a quick sequence rather than a slow drip.
                a.t = -(float)(i - seen_hand_[player]) * (0.12f / settings::CardSpeedScale());
                a.played_sfx = false;   // draw.wav fires when this card launches
                // If this card entered the hand from somewhere OTHER than the deck
                // (bounced off the field, returned from GY/banish, etc.), fly it
                // from that real origin instead of the deck. Normal draws (from the
                // deck, loc 0x01) keep the default deck-pile start.
                {
                    engine::MoveRecord mr;
                    if (engine::FindRecentMove(hand[i].id, 0x02, mr) && mr.to_con == player &&
                        (mr.from_loc & 0x7F) != 0x01) {
                        float zx, zy;
                        if (zone_src(mr.from_con, mr.from_loc, mr.from_seq, zx, zy)) {
                            a.src_x = zx; a.src_y = zy;
                            if ((mr.reason & 0x9u) == 0x8u && !(mr.from_loc & 0x80) &&
                                settings::CardAnimOn(settings::CardAnim::Material)) {
                                const bool on_board = (mr.from_loc & 0x0C) != 0;
                                ImVec2 q[4];
                                standing_quad(zx, zy, cw, ch, true, a.id, on_board && (mr.from_pos & 0x0Au) != 0,
                                              (mr.from_loc & 0x7F) == 0x04 && (mr.from_pos & 0x0Cu) != 0, q);
                                a.orb = true;
                                a.t   = -dfx::MaterialOrb(dfx::OrbFor(mr.reason), a.id, true, (mr.from_con & 1) != me, q, fx + fw * 0.5f,
                                                          fy + fh * (player == me ? 0.92f : 0.06f));
                                a.dur = 0.001f;
                            }
                        }
                    }
                }
                draw_anims_.push_back(a);
            }
            seen_hand_[player] = n;
        } else if (n < seen_hand_[player]) {
            seen_hand_[player] = n;   // hand shrank (played a card) — resync
        }
    };
    spawn_new_draws(me, you.hand);
    if (!st.no_opponent) spawn_new_draws(foe, opp.hand);

    // (Graveyard-arrival detection now runs at the TOP of RenderField, in the
    // same early block as field arrivals, so the pile suppresses the static card
    // on the frame it lands — no one-frame duplicate.)
    // (move_anims_ are advanced & retired at the TOP of RenderField now — before
    // any static card is drawn — so a finishing fly-in hands off to the static
    // card with no one-frame gap. See the early block right after zones_primed_.)

    // (Field-arrival detection runs at the TOP of RenderField, before any cell
    // is drawn, so the static card is suppressed on the same frame it arrives.)

    // Advance animation clocks.
    for (auto& a : draw_anims_) {
        a.t += dt;
        // Each card plays the draw sound the moment it starts flying (t crosses 0).
        // Skipped outright while covered, not merely muted: sfx::Play is already
        // suspended across the curtain, but played_sfx would still latch true and
        // the first card of the opening hand would then deal in silence once the
        // curtain lifted. The cue has to still be owed when the card finally moves.
        if (!g_entry_hold && !a.played_sfx && a.t >= 0.0f) {
            a.played_sfx = true;
            sfx::Play(sfx::Id::Draw);
        }
    }
    // An animation is "active" (still flying) if 0<=t<dur. Cards with t<0 are
    // waiting their turn in the stagger; cards with t>=dur are done.
    auto anim_for = [&](int player, int hand_index) -> DrawAnim* {
        for (auto& a : draw_anims_)
            if (a.player==player && a.hand_index==hand_index && a.t < a.dur)
                return &a;
        return nullptr;
    };

    auto draw_hand = [&](int player, const std::vector<CardInst>& hand,
                         float band_y, float band_h,
                         bool face_up_all, bool interactive, int id_base,
                         bool mirrored = false) {
        int n = (int)hand.size();
        if (n == 0) { g_hand_slide[player & 1].n = 0; g_hand_slide[player & 1].t = -1.0f; return; }
        // A hand card is EXACTLY a zone — one card size everywhere on screen. (This
        // used to be band_h*0.95 at the 59:86 card ratio, which made hand cards a
        // different size to field cards and forced every fly-in to rescale.)
        // In 3D view, tune the two hands independently: the opponent's read smaller
        // (they're the far side) and ours a touch larger for readability.
        float hscale = 1.0f;
        if (persp3d) hscale = (player == me) ? 1.3794f : 0.935f; // you: +20%,+10%,+10%,-5%; opp: -15% then +10%
        float hch = ch * hscale, hcw = cw * hscale;
        float spacing = hcw + S(6.0f);
        float total = (n - 1) * spacing + hcw;
        if (total > fw) { spacing = (fw - hcw) / (n - 1); total = fw; }
        float hx = fx + (fw - total) * 0.5f;
        float hy = band_y + (band_h - hch) * 0.5f;

        // ── MD Hands: the master arc ─────────────────────────────────────────────
        // One curve, fixed in the band, the same for every hand size. It is defined
        // over the WHOLE available hand width — not over the width this particular
        // hand happens to occupy — which is the entire trick. `u` is a card's
        // position along that fixed span, -1 at the far left edge, 0 dead centre,
        // +1 at the far right. Nothing about the curve depends on n.
        //
        // Two cards therefore sit in the flat middle and read as a straight row;
        // fifteen spread out to the flanks where the curve is steep, and the fan
        // becomes obvious. That is what makes the arc "always exactly the same" and
        // "get bigger with more cards" at once — and because a parabola's rise goes
        // with u SQUARED, the last few cards added to an already-wide hand bend it
        // far more than the first few did.
        //
        //   y offset = depth * (u² - bias)
        //
        // The bias term slides the whole parabola up so the apex sits ABOVE the flat
        // layout line and the edges below it, rather than the curve only ever
        // hanging downward. Without it a wide hand would push its outer cards past
        // the bottom of the band; with it the excursion is split either way and the
        // band absorbs it. bias is a constant, so this does not make the curve
        // depend on hand size — it just chooses where the fixed curve is anchored.
        //
        // The tilt is the curve's actual TANGENT, dy/dx = 2·depth·u / r, so a card
        // lies along the arc rather than merely being lowered onto it. Clamped, so
        // a pathological aspect ratio can't produce a windmill.
        //
        // The opponent's hand is NOT vertically mirrored, and that is deliberate.
        // It used to be: their band sits at the top of the screen, so flipping the
        // curve seemed like the symmetric thing to do — their fan would bow toward
        // the field just as ours bows toward it from below. On screen that came out
        // as a ∪ with the middle card sunk between its neighbours, which reads as a
        // sag rather than as a fan, and next to our ∩ the two hands looked like two
        // different effects. An arch is an arch from either side of the table, so
        // both hands now use the identical screen-space curve: middle card highest,
        // cards falling away and tilting outward toward both edges.
        //
        // `mirrored` therefore no longer touches the arc at all. It still reverses
        // SLOT ORDER below, which is a separate concern (see the note in the loop).
        const bool  md_hands  = settings::MdHandsEnabled();
        const float arc_cx    = fx + fw * 0.5f;
        const float arc_r     = fw * 0.5f;
        const float arc_invr  = (arc_r > 1.0f) ? (1.0f / arc_r) : 0.0f;
        const float arc_depth = hch * 0.26f;    // apex-to-edge excursion, ~1/4 card
        const float arc_bias  = 0.34f;          // how much of it goes UP vs down
        const float arc_maxt  = 0.1745f;        // 10°, in radians

        // ── Hand slide: start / advance ──────────────────────────────────────
        // The hand changed size since it was last drawn, so every slot has moved
        // (the row is centred). Work out, for each card still here, how far its
        // new slot is from where it was drawn last frame, and let it travel that
        // distance instead of jumping it.
        //
        // Cards are matched old → new in order by passcode. hand[] only ever loses
        // entries or gains them at the end between two frames, so walking both
        // lists forward pairs every survivor with its old self: the cards right
        // of a removed one pick up the slot to their right, i.e. they shift left
        // by one. Identical copies can pair "wrongly" and nobody can tell.
        //
        // Three things it keeps out of the way of:
        //   - draw flights: a card still arriving via DrawAnim gets no offset, so
        //     it lands exactly where its flight was aimed;
        //   - the shuffle: nothing starts while the gather clock is running (a
        //     shuffle reorders hand[], which would make the pairing meaningless),
        //     and the gather below is applied AFTER this, untouched;
        //   - the entry curtain: `dt` is zero behind it, like every other clock.
        HandSlide& hsl = g_hand_slide[player & 1];
        const int  hs_n = (n < 64) ? n : 64;
        if (hsl.n > 0 && hsl.n != hs_n && hand_shuf_t_[player & 1] < 0.0f && !g_entry_hold) {
            float hsl_new[64];
            int   hsl_cur = 0;
            bool  hsl_any = false;
            for (int hi = 0; hi < hs_n; ++hi) {
                const int   hsl_slot = mirrored ? (n - 1 - hi) : hi;
                const float hsl_tx   = hx + hsl_slot * spacing + hcw * 0.5f;
                float hsl_off = 0.0f;
                int   hsl_j   = hsl_cur;
                while (hsl_j < hsl.n && hsl.id[hsl_j] != hand[hi].id) ++hsl_j;
                if (hsl_j < hsl.n) { hsl_off = hsl.px[hsl_j] - hsl_tx; hsl_cur = hsl_j + 1; }
                if (anim_for(player, hi)) hsl_off = 0.0f;
                hsl_new[hi] = hsl_off;
                if (hsl_off > 0.5f || hsl_off < -0.5f) hsl_any = true;
            }
            for (int hi = 0; hi < hs_n; ++hi) hsl.from[hi] = hsl_new[hi];
            hsl.t = hsl_any ? 0.0f : -1.0f;
        }
        hsl.n = hs_n;
        float hs_left = 0.0f;   // fraction of each card's offset still to go
        if (hsl.t >= 0.0f) {
            hsl.t += dt;
            const float hsl_dur = kHandSlideDur / settings::CardSpeedScale();
            const float hsl_u   = hsl.t / hsl_dur;
            if (hsl_u >= 1.0f) hsl.t = -1.0f;
            else               hs_left = 1.0f - CardFlightEase(hsl_u);
        }

        for (int i = 0; i < n; ++i) {
            // Per card: a whole hand is shown or hidden, except that a spectator
            // sees the cards in either hand that are public (see PublicCanSee).
            const bool face_up = face_up_all || (engine::IsSpectator() && hand[i].pub);
            // The opponent's side of the board is mirrored, so their hand must read
            // right-to-left from OUR view: index 0 sits rightmost and each new card
            // (the highest index) arrives on the LEFT — the mirror of where ours
            // appears. Laying both hands out left-to-right made their draws fly to
            // the wrong end. Only the POSITION flips; hand_slot_x_[player][i] still
            // keys on the card's real hand index, so fly-outs that source a card by
            // from_seq keep pointing at the right card.
            int slot = mirrored ? (n - 1 - i) : i;
            ImVec2 slot_mn(hx + slot * spacing, hy), slot_mx(slot_mn.x + hcw, hy + hch);

            // Hand slide (see above): still some way short of the new slot.
            // Applied to the slot rect, like the shuffle below, so the arc, the
            // hit box and the cached fly-out point all follow the card.
            if (i < 64) {
                if (hs_left > 0.0f) {
                    const float hsl_shift = hsl.from[i] * hs_left;
                    slot_mn.x += hsl_shift; slot_mx.x += hsl_shift;
                }
                hsl.px[i] = (slot_mn.x + slot_mx.x) * 0.5f;
                hsl.id[i] = hand[i].id;
            }

            // ── Shuffle: gather → rattle → spread ────────────────────────────
            // Applied to the SLOT rect, before the arc is sampled, so everything
            // downstream — the fan angle, the cached slot centre a fly-out sources
            // from, the hover box — follows the card to where it is actually
            // drawn, with no second code path to keep in step.
            //
            // The spread half needs no special handling at all, and that is the
            // point: hand[] was reordered by the engine before this animation
            // started, so simply easing back to the normal layout IS the new
            // order arriving. Nothing here reorders, swaps or indexes around a
            // card — `i` remains the card's real hand sequence throughout.
            const float hs_g = HandGather(hand_shuf_t_[player & 1]);
            if (hs_g > 0.0f) {
                const float ccx = fx + fw * 0.5f;              // hand's own centre
                const float ccy = hy + hch * 0.5f;
                const float cw2 = hcw * 0.5f, ch2 = hch * 0.5f;
                float cx = (slot_mn.x + slot_mx.x) * 0.5f;
                float cy = (slot_mn.y + slot_mx.y) * 0.5f;
                cx += (ccx - cx) * hs_g;
                cy += (ccy - cy) * hs_g;
                slot_mn = ImVec2(cx - cw2, cy - ch2);
                slot_mx = ImVec2(cx + cw2, cy + ch2);
            }

            // ── Sample the master arc for this card ──────────────────────────────
            // Deliberately keyed on the card's SCREEN X, not on its index. That's
            // what makes `mirrored` free: the opponent's slot order is reversed, but
            // a card two slots left of centre is two slots left of centre either way,
            // so it lands at the same point on the same curve without a special case.
            //
            // The pivot is the card's BOTTOM edge, for both hands. Cards splay
            // outward from a common base the way a real hand does, instead of each
            // one pinwheeling about its own middle. The opponent used to pivot on
            // its top edge to go with the flipped curve; with the curve no longer
            // flipped, the bottom edge is right for both — and a shared pivot rule
            // is one less thing that can disagree between the two hands.
            float  arc_cs = 1.0f, arc_sn = 0.0f;
            ImVec2 arc_pivot(0.0f, 0.0f);
            bool   arced = false;
            if (md_hands && arc_invr > 0.0f) {
                const float u  = ((slot_mn.x + slot_mx.x) * 0.5f - arc_cx) * arc_invr;
                const float dy = arc_depth * (u * u - arc_bias) * (1.0f - hs_g);
                slot_mn.y += dy;
                slot_mx.y += dy;
                float ang = std::atan2(2.0f * arc_depth * u, arc_r);
                if (ang >  arc_maxt) ang =  arc_maxt;
                if (ang < -arc_maxt) ang = -arc_maxt;
                // Flatten the fan as the hand gathers. Cards stacked on one point
                // that kept their splay would fan out from a single pivot like a
                // peacock; a squared-up stack is what a hand being shuffled looks
                // like. Comes back on its own as the cards spread.
                ang *= (1.0f - hs_g);
                arc_cs = std::cos(ang);
                arc_sn = std::sin(ang);
                arc_pivot = ImVec2((slot_mn.x + slot_mx.x) * 0.5f, slot_mx.y);
                arced = true;
            }

            // Cache this slot's center so a fly-out next frame can source from the
            // EXACT card the engine names (by from_seq), not a passcode guess. The
            // cached point is the card's centre AFTER the arc has moved and turned
            // it, so a card sent from a fanned hand leaves from where it is actually
            // drawn rather than from where the flat layout would have put it.
            if (i < kMaxHandSlots) {
                ImVec2 cpt((slot_mn.x + slot_mx.x) * 0.5f,
                           (slot_mn.y + slot_mx.y) * 0.5f);
                if (arced) cpt = TiltPt(cpt, arc_pivot, arc_cs, arc_sn);
                hand_slot_x_[player][i] = cpt.x;
                hand_slot_y_[player][i] = cpt.y;
            }

            // If this card is mid-draw, compute a flying position instead.
            DrawAnim* a = anim_for(player, i);
            ImVec2 mn = slot_mn, mx = slot_mx;
            // While it is still on its way, have the art filtered for the size it
            // will rest at (the face-up draw below asks for hch * 1.12), so that
            // copy is ready when it lands. Asked for only on landing, it arrived a
            // few frames later and replaced the unfiltered art in place: the
            // hand's one-off settle on a session's first duel (later duels found
            // the copies cached).
            if (a && hand[i].id) textures::PreloadScaledCard(hand[i].id, (int)(hch * 1.12f));
            float alpha = 1.0f;
            if (a) {
                if (a->t < 0.0f) {
                    // Still waiting its turn in the stagger: keep it hidden in deck.
                    continue;   // drawn later, on top, by the flying-cards pass
                }
                continue;       // active flight is rendered in the flying pass
            }

            // ── MD Hands draw shims ──────────────────────────────────────────────
            // Every hand draw goes through one of these three instead of calling
            // ImDrawList (or DrawCardFit) directly, so the tilted and untilted paths
            // stay a single expression at each call site rather than a branch.
            //
            // A hovered card KEEPS its tilt. The first cut straightened it on the
            // theory that the pop exists so you can read the art — but a card that
            // snaps upright the instant the cursor touches it breaks the fan every
            // time you move along the hand, and the row visibly unzips and rezips
            // as the hover walks it. Holding the angle means the only thing hover
            // changes is size and elevation, which is the whole vocabulary of the
            // effect. So `tilt_on` is just `arced` and nothing clears it.
            //
            // The lift falls out of this for free and correctly. The popped rect is
            // built in UNROTATED slot space — grown, then raised in y — and then
            // rotated about the resting card's base. Translating up and then turning
            // about the base is the same as moving along the card's own up-axis, so
            // a card leaning 8° to the right pops up-and-to-the-right, along its own
            // length, instead of sliding vertically out of its slot.
            bool tilt_on = arced;
            auto blitCard = [&](ImTextureID tx, int txw, int txh,
                                const ImVec2& a0, const ImVec2& b0) {
                if (tilt_on) DrawCardFitTilted(dl, tx, txw, txh, a0, b0,
                                               arc_pivot, arc_cs, arc_sn);
                else         DrawCardFit(dl, tx, txw, txh, a0, b0);
            };
            auto rimRect = [&](const ImVec2& a0, const ImVec2& b0, ImU32 col, float thick) {
                if (tilt_on) AddRectTilted(dl, a0, b0, arc_pivot, arc_cs, arc_sn, col, thick);
                else         dl->AddRect(a0, b0, col, S(3.0f), 0, thick);
            };
            auto fillRect = [&](const ImVec2& a0, const ImVec2& b0, ImU32 col) {
                if (tilt_on) AddRectFilledTilted(dl, a0, b0, arc_pivot, arc_cs, arc_sn, col);
                else         dl->AddRectFilled(a0, b0, col, S(3.0f));
            };

            if (face_up) {
                // hch is the flat hand-card height; a hovered card grows 11%, and
                // the 64px bucketing swallows the rest of the difference.
                // Resting in the hand: the finished copy only, never a stand-in
                // that would be swapped in front of the player a few frames on.
                int tw=0, th=0; ImTextureID tex = textures::GetScaledFinal(hand[i].id, (int)(hch * 1.12f), &tw, &th);
                bool hovered = false;
                // ── Hover protrusion geometry ────────────────────────────────
                // A hovered card grows 11% and lifts 10% of its height toward the
                // player. Computed BEFORE the hit test, because the hit test now
                // needs to know where the card will be.
                const float gw   = hcw * 0.11f;
                const float gh   = hch * 0.11f;
                const float lift = hch * 0.10f;
                const ImVec2 pop_mn(slot_mn.x - gw * 0.5f, slot_mn.y - gh - lift);
                const ImVec2 pop_mx(slot_mx.x + gw * 0.5f, slot_mx.y - lift);

                if (interactive) {
                    // ── The hit rect ─────────────────────────────────────────
                    // Used to be the flat slot rect, always — so once a card
                    // popped up, its top 11% + 10% lift stuck out of its own
                    // clickable area and clicks up there fell through to
                    // whatever was behind (usually nothing, so the click was
                    // just eaten). Worse, the lift moved the card's BOTTOM edge
                    // up by `lift` while the hitbox stayed put, so the strip you
                    // were most likely to approach the card from was live but
                    // no longer over any part of the card.
                    //
                    // The rect a hovered card gets is the UNION of its flat slot
                    // and its popped position, not the popped position alone.
                    // That distinction is what keeps this stable: the union is a
                    // strict superset of the flat rect, so a cursor that just
                    // triggered the hover can never be outside the rect the
                    // hover then produces. Handing the popped rect over on its
                    // own would drop the cursor in that bottom `lift` strip —
                    // hover on, card jumps up, hover off, card drops back, at
                    // screen refresh rate.
                    //
                    // Sizing it from LAST frame's hover (hand_hover_slot_) is
                    // unavoidable — the hitbox is what decides hover, so it
                    // cannot also be a function of this frame's hover — and it
                    // is harmless, because both rects contain every point that
                    // can start a hover. The lag only affects how quickly the
                    // area GROWS after you arrive, by one frame.
                    //
                    // With MD Hands on the same argument extends one step further:
                    // BOTH rects are taken as the tilted card's bounding box, because
                    // a leaning card swings its corners outside the upright slot and
                    // those corners have to be live too. The popped rect is tilted as
                    // well now that a hovered card holds its angle — take its AABB
                    // before the union, or the union would be against an upright box
                    // the card no longer occupies. The superset property survives
                    // either way: a bounding box only ever contains more than the
                    // rect it came from, so the union still contains the resting one.
                    const bool was_hovered = (hand_hover_slot_[player & 1] == i) ||
                                             (menu_open_ &&
                                              menu_hand_player_ == (player & 1) &&
                                              menu_hand_slot_ == i);
                    ImVec2 hit_mn = slot_mn, hit_mx = slot_mx;
                    if (arced)
                        TiltRectAABB(slot_mn, slot_mx, arc_pivot, arc_cs, arc_sn,
                                     hit_mn, hit_mx);
                    if (was_hovered) {
                        ImVec2 pmn = pop_mn, pmx = pop_mx;
                        if (arced)
                            TiltRectAABB(pop_mn, pop_mx, arc_pivot, arc_cs, arc_sn,
                                         pmn, pmx);
                        hit_mn = ImVec2(std::min(hit_mn.x, pmn.x),
                                        std::min(hit_mn.y, pmn.y));
                        hit_mx = ImVec2(std::max(hit_mx.x, pmx.x),
                                        std::max(hit_mx.y, pmx.y));
                    }
                    // Hand this exact rect to the zones as a blocker. The SAME
                    // rect the button below uses, deliberately: "if the hand
                    // claims this pixel, the board behind it does not" is only
                    // coherent if both are asking about the same area. Recording
                    // the untilted draw rect instead would leave the corners a
                    // leaning card swings out into unblocked — which with MD
                    // Hands is a dozen pixels down each side of the fan, and
                    // exactly where the stray zone clicks come from.
                    g_hand_rects.push_back(ImVec4(hit_mn.x, hit_mn.y,
                                                  hit_mx.x, hit_mx.y));
                    ImGui::PushID(id_base + i);
                    // While the hand is gathered for a shuffle, every card's hit
                    // rect is stacked on the same point — and ImGui awards an
                    // overlap to whichever item was submitted FIRST, which is hand
                    // slot 0, while the card the player can actually see on top of
                    // the stack is the LAST one drawn. Left alone, a click in those
                    // few tenths of a second selects sequence 0 no matter which
                    // card you were looking at. Not a desync — the sequence sent is
                    // real — but a wrong-target commit, and reachable exactly when
                    // it hurts: the core shuffles the hand on a reveal, and a
                    // card-select prompt often follows immediately.
                    //
                    // The button is parked far offscreen for the duration instead
                    // of being skipped. Skipping it would leave PushID/PopID
                    // unbalanced and every IsItemClicked below reading whatever
                    // item happened to precede it; parking keeps the id stack and
                    // the item stack exactly as they always are, and makes hover
                    // AND all three click paths go quiet together — rather than
                    // relying on a list of interaction sites staying complete.
                    //
                    // Refusing input here is the honest answer anyway: the cards
                    // are mid-shuffle and genuinely indistinguishable, so there is
                    // no card the player could have meant.
                    const bool shuf_lock = (hs_g > 0.0f);
                    // Same treatment for the System overlay in the bottom-right
                    // corner. A test duel's hand can grow until it reaches the
                    // corner button, and a card sitting under it would otherwise
                    // hover, pop up and take the click meant for the button —
                    // the hand is drawn first but submitted to ImGui last, so it
                    // wins every overlap it is allowed to contest.
                    //
                    // Parking rather than skipping, for the reason spelled out
                    // above: it keeps the ID stack and the item stack intact and
                    // makes hover and all three click paths go quiet together,
                    // instead of depending on a list of interaction sites staying
                    // complete.
                    // Either the pointer is on the overlay right now, or a
                    // System menu is open somewhere above the hand — see
                    // g_sys_ui_open for why the second condition is not
                    // redundant with the first.
                    const bool sys_lock = PointerInSystemUi() || SystemUiOpen();
                    ImGui::SetCursorScreenPos((shuf_lock || sys_lock)
                                                        ? ImVec2(-20000.f, -20000.f)
                                                        : hit_mn);
                    ImGui::InvisibleButton("##h", ImVec2(hit_mx.x - hit_mn.x,
                                                        hit_mx.y - hit_mn.y));
                    hovered = ImGui::IsItemHovered();
                    // ── Menu latch ───────────────────────────────────────────
                    // A card whose action menu is open counts as hovered until
                    // that menu closes, however far the pointer has travelled to
                    // reach it. Applied HERE, before hand_hover_slot_new_ is
                    // recorded, so the latch also keeps next frame's hit rect at
                    // the popped size — otherwise the card would stay lifted while
                    // its clickable area quietly shrank back to the flat slot.
                    if (menu_open_ && menu_hand_player_ == (player & 1) &&
                        menu_hand_slot_ == i)
                        hovered = true;
                    // NOTE: PushID stays active through the action handling below
                    // and is popped at the end of this interactive block, so the
                    // button's ID is stable for click detection.
                }
                if (hovered && i < kMaxHandSlots)
                    hand_hover_slot_new_[player & 1] = i;
                // The hovered card lifts toward the player and grows ~11% so you
                // can see which card you're on. Others sit flat.
                ImVec2 dmn = mn, dmx = mx;
                if (hovered) {
                    dmn = pop_mn;
                    dmx = pop_mx;
                    // The opponent's hand is drawn as BACKS (face_up == false).
                    // Feed the previewer the back rather than the card: over LAN
                    // their ids are 0 anyway, so this used to set no hover at all
                    // and the panel just kept showing your last card.
                    //
                    // A TEST duel is exempt — you pilot both seats there, so seeing
                    // the dummy's hand is the point, not a leak.
                    bool real_id = (face_up || duel::Current().active_test);
                    next_hover_ = real_id ? hand[i].id : kHoverCardBack;
                    if (real_id) {
                        // Exact instance, for effect-spotlight matching (see
                        // hover_loc_'s comment). 0x02 = ELOC_HAND.
                        next_hover_loc_ = 0x02;
                        next_hover_seq_ = (uint32_t)i;
                        next_hover_ctl_ = (uint8_t)player;
                    }
                }
                g_card_foil = duel::FoilFor(player, hand[i]);
                blitCard(tex, tw, th, dmn, dmx);
                g_card_foil = 0;
                // Same cursor-anchored metadata panel EdoPro shows on hand cards.
                // Only your own (face-up) hand reveals card data; loc8 = 0x02 (HAND)
                // so a Pendulum monster in hand reads as a monster, not a scale.
                if (hovered && face_up && hand[i].id != 0)
                    DrawHoverMeta(hand[i], 0x02);
                if (interactive) {
                    // Collect the DISTINCT action kinds available for this card.
                    // (Duplicate copies in hand share a passcode and each produce
                    // their own action; we only want one menu entry per kind, and
                    // we use the first matching action's index for the response.)
                    const engine::IdleAction* first_of[6] = { nullptr,nullptr,nullptr,
                                                              nullptr,nullptr,nullptr };
                    // EVERY activate option for this card, not just the first. A card
                    // can offer SEVERAL distinct activations at once — a Pendulum
                    // monster in hand has its scale placement (proc_pendulum e2) AND
                    // any other activate effect it owns. Keeping only the first hid
                    // the others entirely, and since the kept one's INDEX was used for
                    // the response, clicking it could activate a different effect than
                    // its label claimed — which resolved to nothing.
                    std::vector<const engine::IdleAction*> acts;
                    bool actionable = false;
                    bool summonable = false;   // normal summon / monster set only
                    bool self_sp    = false;   // Special Summons itself from hand
                    if (engine::AwaitingIdle()) {
                        for (auto& act : engine::IdleActions()) {
                            // Only actions for THIS hand card: same passcode AND
                            // located in the hand (loc 0x02). Without the location
                            // check, a hand card wrongly picks up a field card's
                            // actions (e.g. "Change Position" on a field monster
                            // that shares this card's passcode).
                            if (act.code != hand[i].id) continue;
                            if (act.location != 0x02 && act.location != 0) continue;
                            // Match THIS COPY, not just this passcode. Every copy of a
                            // card in hand has its own actions, all sharing the same
                            // code and location — so without the sequence check each
                            // copy collected EVERY copy's actions and a hand holding
                            // 3 of a card showed 3 identical "Activate" rows on each
                            // of them. (location 0 is the no-location fallback, where
                            // sequence means nothing, so it's exempt.)
                            if (act.location == 0x02 && act.sequence != (uint32_t)i) continue;
                            int k = (int)act.kind;
                            if (k >= 0 && k < 6 && !first_of[k]) first_of[k] = &act;
                            if (act.kind == engine::IdleKind::Activate) acts.push_back(&act);
                            // The gold pulse is for the NORMAL SUMMON specifically
                            // — a tribute/normal summon or a monster set, which is
                            // the once-per-turn decision a player scans the hand
                            // for. Special summons, activations and spell sets are
                            // all still available from the card's menu; they just
                            // don't shout.
                            if (act.kind == engine::IdleKind::Summon ||
                                act.kind == engine::IdleKind::MonsterSet)
                                summonable = true;
                            // A monster that can Special Summon ITSELF out of the
                            // hand by its own printed procedure. Same family of
                            // statement as a normal summon — "you can put this on
                            // the board right now" — so it gets the same gold,
                            // just quieter, because unlike the normal summon it
                            // is not the once-per-turn decision.
                            if (act.kind == engine::IdleKind::SpSummon)
                                self_sp = true;
                            actionable = true;
                        }
                    }
                    // Is this card activatable in a chain window right now? Match
                    // the chain option to a HAND card of this passcode, owned by
                    // THIS hand's controller — never a same-named copy on the field,
                    // as an Xyz material (those carry a different location), or in
                    // the OTHER player's hand (e.g. a test duel where both seats
                    // drew the same card and both have it independently chainable —
                    // matching by code+location alone could silently hand back the
                    // opponent's copy for a click on your own hand card).
                    const engine::ChainOption* h_chopt =
                        engine::AwaitingChain()
                            ? engine::ChainOptionInLocation(hand[i].id, 0x02, (uint8_t)(player & 1))
                            : nullptr;
                    // MANDATORY options are excluded here — those are handled
                    // exclusively by the dedicated Forced Effect Browser (see
                    // RenderForcedEffectBrowser), which groups every mandatory pick
                    // from every location into one order-then-Confirm window. A hand
                    // card in a forced window also stays non-clickable in place: the
                    // engine already treats any ChainForced() window as an input-modal
                    // (InputModalUp()), so in-place clicks wouldn't register anyway.
                    bool chainable = (h_chopt != nullptr && h_chopt->optional);
                    // Is the game waiting on a card selection (effect target,
                    // A card selection pending? A HAND card is only selectable if
                    // the engine's candidate list has an entry for THIS code IN THE
                    // HAND (loc 0x02). Matching by code alone wrongly lit up hand
                    // copies of a card whose real candidate was elsewhere (e.g. an
                    // Xyz material to detach), and clicking them detached that
                    // material. Restrict to hand candidates.
                    bool must_select  = engine::AwaitingCardSelect();
                    bool selectable   = must_select &&
                                        engine::IsCardSelectableAt(hand[i].id, 0x02, (uint32_t)i, (uint8_t)player);
                    // (or the pick was answered a moment ago and it is about to go)
                    const bool sel_held = hand[i].id != 0 && engine::MaterialHoldAt(0x02, (uint32_t)i, (uint8_t)player);
                    bool is_selected  = sel_held || (must_select &&
                                        engine::IsCardSelectedAt(hand[i].id, 0x02, (uint32_t)i, (uint8_t)player));

                    // Rim highlight, in priority order. Two colours carry all of
                    // it — white means "an effect can be activated", gold means
                    // "this can go to the board" — and the pulse says how urgent:
                    //   HUE-SHIFTING GREEN → a card selection is pending. Green
                    //                        survives only here, where it means
                    //                        "valid target", never "activatable".
                    //   WHITE, hard pulse + sheen → a chain window is open and
                    //                        this card can answer it.
                    //   GOLD,  hard pulse → can be Normal Summoned or Set: the
                    //                        once-a-turn decision the hand is
                    //                        scanned for.
                    //   GOLD,  soft pulse → Special Summons itself from the hand.
                    //   WHITE, soft pulse → an effect can be activated from the
                    //                        hand at this idle.
                    //   GOLD,  static     → hover, and nothing better to say.
                    // hl is default-initialized to gold: the only branch that
                    // doesn't write to it is the must_select/selectable case,
                    // which sets sel_glow=true so the hl-using branch below is
                    // never reached. The default just silences MSVC's C4701.
                    ImU32 hl = theme::U32(theme::HEX_GOLD);
                    bool show_rim = false;
                    float rim_w = S(2.5f);
                    bool sel_glow = false;   // true → use HueShiftingGreen instead of hl
                    // A card you can actually summon or set gets the same
                    // breathing the quick-effect rim has, in gold. Static gold
                    // has to serve as both "you can play this" and "your cursor
                    // is here", and the two are not the same statement — a hover
                    // is the player's doing, an action is the game's offer. The
                    // pulse separates them without adding a colour.
                    bool gold_pulse = false;
                    // The quieter tier: a card you CAN act on, but not the one
                    // decision the hand is scanned for. Same two colours and the
                    // same clock as the loud cues — white for "an effect can be
                    // activated", gold for "this can go to the board" — pulsing
                    // 80% less and with no sheen sweep. The sweep is what makes
                    // the quick-effect rim grab the eye, so withholding it is
                    // what keeps these legible as secondary.
                    bool soft_pulse = false;
                    bool soft_gold  = false;
                    if ((must_select && selectable) || sel_held) {
                        sel_glow = true;
                        show_rim = true;
                        // Chosen: its Summon's colour, same weight (see the field rim).
                    } else if (chainable) {
                        // hl is unused on this branch — the chainable draw below
                        // paints its own pulsing white — but it has to be set to
                        // something, and white is the honest value now that green
                        // has left the activation language.
                        hl = theme::U32(theme::HEX_WHITE);
                        show_rim = true;
                    } else if (summonable) {
                        hl = theme::U32(theme::HEX_GOLD);
                        show_rim = true;
                        gold_pulse = true;
                    } else if (self_sp) {
                        // Below the normal summon on purpose: a monster that can
                        // do both should shout about the summon it only gets once
                        // a turn, not the one it can take at any time.
                        hl = theme::U32(theme::HEX_GOLD);
                        show_rim   = true;
                        soft_pulse = true;
                        soft_gold  = true;
                    } else if (!acts.empty()) {
                        // An effect can be activated from the hand at this idle —
                        // a hand Trap, a Quick-Play, a monster with a hand effect.
                        // White, because that is what "activate" means everywhere
                        // else on this board now, and soft, because an idle-timing
                        // activation is an option rather than a window closing.
                        hl = theme::U32(theme::HEX_WHITE);
                        show_rim   = true;
                        soft_pulse = true;
                    } else if (hovered) {
                        // Hover with nothing else to say. This sits BELOW the
                        // action tiers, not above them: hover used to win, so
                        // moving the cursor onto an activatable card repainted its
                        // white rim static gold — inverting the one distinction
                        // the colours carry (white = activate, gold = put it on
                        // the board) at the exact moment the player was about to
                        // click it. A card with an action keeps saying what the
                        // action is; hover is only the fallback for cards that
                        // have nothing else to report.
                        //
                        // A card with SOME action available still does not rim
                        // itself gold just for having one — nearly every card in
                        // an opening hand can be discarded, set or activated
                        // somehow, so "has an action" lit the entire hand and the
                        // cue stopped selecting anything.
                        hl = theme::U32(theme::HEX_GOLD);
                        show_rim = true;
                    } else {
                        hl = theme::U32(theme::HEX_GOLD);
                    }
                    if (show_rim) {
                        if (chainable && !(must_select && selectable)) {
                            float t = (float)ImGui::GetTime();
                            float pulse = QuickPulse(t);
                            float aw = S(2.2f) + S(2.2f) * pulse;
                            ImU32 wc = theme::U32(theme::HEX_WHITE, 0.55f + 0.45f*pulse);
                            // Soft white glow sweeping the card's own art, corner to
                            // corner (top-left -> bottom-right), under the pulsing rim,
                            // turned with the card when the hand fans out.
                            ImVec2 hq[4];
                            if (tilt_on) TiltRect(dmn, dmx, arc_pivot, arc_cs, arc_sn, hq);
                            else { hq[0] = dmn; hq[1] = ImVec2(dmx.x, dmn.y);
                                   hq[2] = dmx; hq[3] = ImVec2(dmn.x, dmx.y); }
                            DrawCardSheenSweepQ(dl, hq, t);
                            rimRect(dmn, dmx, wc, aw);
                        } else if (sel_glow) {
                            // Keyed on whose HAND this is, for the same reason the
                            // field rim is keyed on the controller: a prompt that
                            // offers cards from both hands (a reveal-and-pick) would
                            // otherwise paint both rows the same green.
                            ImU32 gc = is_selected ? PickedRim()
                                                   : HueShiftingSelect(player != me, 0.92f);
                            rimRect(dmn, dmx, gc, rim_w);
                            if (is_selected && PickingMaterials()) {
                                const float zw = dmx.x - dmn.x;
                                SelectBeam bm;
                                bm.base = ImVec2((dmn.x + dmx.x) * 0.5f, (dmn.y + dmx.y) * 0.5f);
                                bm.up = ImVec2(0.0f, -zw * 1.9f);
                                bm.w = zw * 0.62f;
                                bm.prx = bm.pry = zw * 0.44f;
                                if (tilt_on) TiltRect(dmn, dmx, arc_pivot, arc_cs, arc_sn, bm.q);
                                else { bm.q[0] = dmn; bm.q[1] = ImVec2(dmx.x, dmn.y); bm.q[2] = dmx; bm.q[3] = ImVec2(dmn.x, dmx.y); }
                                bm.kind = (dfx::Orb)MaterialKind();
                                bm.key = ((uint32_t)player << 24) | (0x02u << 16) | (uint32_t)i;
                                DrawSelectBeam(dl, bm);
                            }
                        } else if (gold_pulse) {
                            const float t  = (float)ImGui::GetTime();
                            const float p  = QuickPulse(t);
                            rimRect(dmn, dmx,
                                    theme::U32(theme::HEX_GOLD, 0.55f + 0.45f * p),
                                    S(2.0f) + S(1.6f) * p);
                        } else if (soft_pulse) {
                            // Deliberately the SAME expressions as the loud rims
                            // above — only the pulse term is damped — so the two
                            // tiers can never drift apart in colour or weight if
                            // one of them is ever retuned.
                            const float t = (float)ImGui::GetTime();
                            const float p = SoftPulse(t);
                            if (soft_gold)
                                rimRect(dmn, dmx,
                                        theme::U32(theme::HEX_GOLD, 0.55f + 0.45f * p),
                                        S(2.0f) + S(1.6f) * p);
                            else
                                rimRect(dmn, dmx,
                                        theme::U32(theme::HEX_WHITE, 0.55f + 0.45f * p),
                                        S(2.2f) + S(2.2f) * p);
                        } else {
                            rimRect(dmn, dmx, hl, rim_w);
                        }
                    }
                    // Card selection: click a selectable card to choose it. The
                    // engine sends the response once enough cards are chosen.
                    if (selectable && (!InputModalUp() || SelectClickThrough()) &&
                        ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                        // Select by unique (location,sequence,controller), not code:
                        // with multiple identical copies in hand, code alone can't
                        // tell the core WHICH physical copy was clicked. `i` is the
                        // hand sequence; `player` is the OWNER of the hand being
                        // rendered -- NOT LocalSeat(), which is always 0 and, in a
                        // test duel where you pilot BOTH hands, made a click on the
                        // dummy's (player 1) hand resolve as seat 0 -> the engine
                        // couldn't match the candidate -> the selection never sent
                        // and the duel froze on an open prompt.
                        engine::SelectCardAt(0x02, (uint32_t)i, (uint8_t)player);
                        // Resync only downward (a played/sent card shrank the hand);
                        // never raise the baseline, or we'd skip a draw animation.
                        for (int pl = 0; pl < 2; ++pl) {
                            int hs = (int)duel::Current().players[pl].hand.size();
                            if (hs < seen_hand_[pl]) seen_hand_[pl] = hs;
                        }
                    }

                    // Unique popup id per hand slot (avoids ImGui ID conflicts).
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
                        engine::DebugLog("[ui] hand click slot=%d id=%u actionable=%d chainable=%d must_select=%d",
                                         i, hand[i].id, actionable?1:0, chainable?1:0, must_select?1:0);
                    // On click, build our custom action menu (more reliable than
                    // ImGui popups inside this manually-laid-out window).
                    if (!must_select && actionable && !InputModalUp() &&
                        ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                        menu_items_.clear();
                        const Card* cd = card_db::Find(hand[i].id);
                        bool is_st = cd && (cd->isSpell() || cd->isTrap());
                        auto add = [&](int k, const char* label){
                            if (first_of[k]) menu_items_.push_back({ label, *first_of[k] });
                        };
                        // One row PER activate option, each carrying its own action so
                        // the response index always matches the row that was clicked.
                        //   • a Spell/Trap's own activation ALWAYS reads "Activate" —
                        //     unconditionally, without even checking the CDB desc text.
                        //     EdoPro-style UI never varies this label by script string,
                        //     and a card whose str[idx] happens to be blank or long
                        //     shouldn't be a special case; the full effect text still
                        //     shows via the previewer's effect spotlight once activated.
                        //   • the Pendulum scale placement (system desc 1160) is
                        //     relabelled "Place as Scale" instead of "Use Effect";
                        //   • any other (monster) effect uses its own description text
                        //     when the core supplied one, so two activations on the same
                        //     card are told apart rather than both reading "Use Effect".
                        // (named `ia`, not `a`: an outer DrawAnim* a is in scope here)
                        for (const engine::IdleAction* ia : acts) {
                            std::string label;
                            if (is_st) {
                                label = "Activate";
                            } else if (ia->manifest) {
                                // EFFECT_FLAG2_MANIFEST: the card says THIS option is
                                // its card activation, whatever kind the card is.
                                // Lets a monster/Continuous-Spell hybrid show
                                // "Activate" for the spell half while its monster
                                // effects stay "Use Effect".
                                label = "Activate";
                            } else if (ia->desc == kPendScaleDesc) {
                                label = "Place as Scale";
                            } else {
                                // GetDescRaw (not GetDesc): a plain GetDesc() falls back
                                // to the card's NAME when the str[idx] slot is blank,
                                // which would either show the card's own name on its own
                                // activation button (confusing — you're already looking
                                // at that card) or, if the name is ALSO unset for this
                                // entry, render as a genuinely blank button. GetDescRaw
                                // skips that fallback so an unauthored string is detected
                                // as empty here and always resolves to a real label below.
                                if (ia->desc) label = strings::GetDescRaw(ia->desc);
                                // Fall back to the generic label whenever the resolved
                                // text is empty OR too long to read as a button (see
                                // kMenuLabelMaxLen) — the full text still shows via the
                                // effect spotlight in the previewer once activated.
                                if (label.empty() || label.size() > kMenuLabelMaxLen)
                                    label = "Use Effect";
                            }
                            menu_items_.push_back({ label, *ia });
                        }
                        add((int)engine::IdleKind::Summon,     "Normal Summon");
                        add((int)engine::IdleKind::SpSummon,   "Special Summon");
                        add((int)engine::IdleKind::MonsterSet, "Set (Monster)");
                        add((int)engine::IdleKind::SpellSet,   "Set (Spell/Trap)");
                        add((int)engine::IdleKind::Reposition, "Change Position");
                        if (!menu_items_.empty()) {
                            menu_open_ = true;
                            menu_opened_t_ = ImGui::GetTime();
                            menu_x_ = dmn.x;
                            menu_y_ = dmn.y - S(6.f);   // just above the card
                            // Hold this card up until the menu goes away.
                            menu_hand_player_ = (player & 1);
                            menu_hand_slot_   = i;
                        }
                    } else if (!must_select && chainable && !actionable && !InputModalUp() &&
                               ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                        // Chainable in a response window — show the same dropdown
                        // as a Main-Phase activation so the player can confirm.
                        // Previously this auto-activated on first click, which
                        // caught players who mis-clicked while a chain window was
                        // open (e.g. when forming chain link 2). The menu lists
                        // a single Activate / Use Effect row; selecting it routes
                        // to engine::ActivateChainByCode at click time.
                        const Card* cd = card_db::Find(hand[i].id);
                        bool is_st = cd && (cd->isSpell() || cd->isTrap());
                        menu_items_.clear();
                        MenuItem mi;
                        mi.label = is_st ? "Activate" : "Use Effect";
                        mi.kind  = MenuKind::Chain;
                        mi.code  = hand[i].id;                        // legacy/logging
                        mi.chain_index = h_chopt ? h_chopt->index : -1; // exact option
                        if (h_chopt) {
                            mi.desc = h_chopt->desc;
                            mi.location = h_chopt->location;
                            mi.sequence = h_chopt->sequence;
                            mi.controller = h_chopt->controller;
                        }
                        menu_items_.push_back(std::move(mi));
                        menu_open_     = true;
                        menu_opened_t_ = ImGui::GetTime();
                        menu_x_        = dmn.x;
                        menu_y_        = dmn.y - S(6.f);   // just above the card
                        menu_hand_player_ = (player & 1);
                        menu_hand_slot_   = i;
                    }
                    ImGui::PopID();
                }
            } else {
                // Opponent's hand: show the card-back cover (fall back to a tinted
                // panel only if the sprite is missing).
                int bw=0, bh=0; ImTextureID back = CardBack(mx.y - mn.y, &bw, &bh);
                if (back) {
                    blitCard(back, bw, bh, mn, mx);
                } else {
                    fillRect(mn, mx, theme::U32(0x241830));
                    rimRect(mn, mx, theme::U32(0x6A4BCF), S(2.0f));
                }
            }
            (void)alpha;
        }
    };

    // Field zones are done — the hand cards and everything after (animations,
    // previews) draw FLAT, so clear the 3D-perspective skew state here.
    g_pv_on = false;
    // The hover latch is a one-frame memory: draw_hand sizes a card's clickable
    // rect from whether it was hovered LAST frame (it has to — the hitbox is what
    // produces the hover, so this frame's answer doesn't exist yet), and records
    // this frame's answer into the _new_ array. Clear _new_ before the two passes
    // and commit it after, so a hand that stops being hovered — or a hand that
    // isn't drawn at all this frame — correctly latches back to -1.
    hand_hover_slot_new_[0] = -1;
    hand_hover_slot_new_[1] = -1;
    if (!st.no_opponent)
        draw_hand(foe, opp.hand, fy - S(4.0f), hand_h, false, false, 2000, /*mirrored=*/true);
    draw_hand(me, you.hand, fy + fh - hand_h - S(3.0f), hand_h,
              !engine::IsSpectator(), !engine::IsSpectator(), 3000);
    hand_hover_slot_[0] = hand_hover_slot_new_[0];
    hand_hover_slot_[1] = hand_hover_slot_new_[1];

    // ── Flying cards pass: render in-flight draws on top of everything ────────
    // Recompute each animating card's slot the same way draw_hand does, then
    // interpolate from the deck pile to that slot with an ease-out + scale/fade.
    auto render_flight = [&](int player, const std::vector<CardInst>& hand,
                             float band_y, float band_h, bool face_up,
                             bool mirrored = false) {
        int n = (int)hand.size();
        if (n == 0) return;
        // Match draw_hand EXACTLY — including the 3D per-hand scale — so a card is the
        // same size in flight as it is once it lands. Without this the flight used the
        // base zone size while the hand was scaled up (~1.38x for us), so a freshly
        // drawn card looked tiny until it popped to full size on landing.
        float hscale = 1.0f;
        if (persp3d) hscale = (player == me) ? 1.3794f : 0.935f;
        float hch = ch * hscale, hcw = cw * hscale;
        float spacing = hcw + S(6.0f);
        float total = (n - 1) * spacing + hcw;
        if (total > fw) { spacing = (fw - hcw) / (n - 1); total = fw; }
        float hx = fx + (fw - total) * 0.5f;
        float hy = band_y + (band_h - hch) * 0.5f;

        // MD Hands: the SAME curve draw_hand uses, re-derived from the same inputs.
        // A dealt card has to land where draw_hand is about to redraw it — otherwise
        // it settles on the old flat row and then jumps onto the arc on the very next
        // frame, which is exactly the kind of one-frame pop the flight animation
        // exists to avoid. Duplicated rather than shared because the two lambdas each
        // own their own copy of the layout math already (see the note above about
        // matching draw_hand EXACTLY); the constants below must be kept in step with
        // draw_hand's, and that is the whole reason they read identically.
        const bool  md_hands  = settings::MdHandsEnabled();
        const float arc_cx    = fx + fw * 0.5f;
        const float arc_r     = fw * 0.5f;
        const float arc_invr  = (arc_r > 1.0f) ? (1.0f / arc_r) : 0.0f;
        const float arc_depth = hch * 0.26f;
        const float arc_bias  = 0.34f;
        const float arc_maxt  = 0.1745f;
        // No arc_dir: the curve is identical for both hands in screen space, so
        // `mirrored` is not consulted here either. See draw_hand's note.

        // 3D: the deck is a TILTED card on the mat, so a drawn card should peel off at
        // the deck's angle and flatten as it reaches the (flat) hand — not pop straight
        // up as a vertical rectangle. Grab the deck zone's exact quad (per-slot table),
        // scale it about its centre to hand size, and re-centre it on the visible
        // (lifted) deck pile: that is the flight's SOURCE shape. (Reset g_pv_on after,
        // so the later pile-flight cards stay axis-aligned.)
        bool haveDeckQ = false; ImVec2 srcQ[4];
        if (persp3d) {
            float dX = (player == me) ? YOU_DECK_X : OPP_DECK_X;
            float dY = (player == me) ? YOU_DECK_Y : OPP_DECK_Y;
            ImVec2 qmn, qmx; zoneRect(dX, dY, qmn, qmx);
            if (g_pv_on) {
                ImVec2 dq[4] = { g_pv_q[0], g_pv_q[1], g_pv_q[2], g_pv_q[3] };
                float cx = (dq[0].x+dq[1].x+dq[2].x+dq[3].x)*0.25f;
                float cy = (dq[0].y+dq[1].y+dq[2].y+dq[3].y)*0.25f;
                float ex = dq[1].x-dq[0].x, ey = dq[1].y-dq[0].y;
                float dw = std::sqrt(ex*ex + ey*ey);            // deck top-edge length
                float s  = (dw > 1.0f) ? (hcw / dw) : 1.0f;     // scale deck size → hand size
                float tx = deck_pile_x_[player], ty = deck_pile_y_[player];
                for (int k = 0; k < 4; ++k)
                    srcQ[k] = ImVec2(tx + (dq[k].x - cx)*s, ty + (dq[k].y - cy)*s);
                haveDeckQ = true;
            }
            g_pv_on = false;
        }

        // How gathered the hand is this frame. Read once, outside the loop —
        // every card in a hand shares one shuffle clock.
        const float fl_g = HandGather(hand_shuf_t_[player & 1]);

        for (int i = 0; i < n; ++i) {
            DrawAnim* a = anim_for(player, i);
            if (!a || a->orb) continue;
            // Must mirror EXACTLY like draw_hand, or the card flies to one slot and
            // then pops to another when the animation ends.
            int slot = mirrored ? (n - 1 - i) : i;
            float dst_x = hx + slot * spacing;
            float dst_y = hy;

            // Sample the arc at the DESTINATION x — the point the card is flying to,
            // which is the only x at which the two layouts have to agree.
            bool  fl_arc = false;
            float fl_ang = 0.0f;
            if (md_hands && arc_invr > 0.0f) {
                const float u = (dst_x + hcw * 0.5f - arc_cx) * arc_invr;
                dst_y += arc_depth * (u * u - arc_bias) * (1.0f - fl_g);
                fl_ang = std::atan2(2.0f * arc_depth * u, arc_r);
                if (fl_ang >  arc_maxt) fl_ang =  arc_maxt;
                if (fl_ang < -arc_maxt) fl_ang = -arc_maxt;
                fl_ang *= (1.0f - fl_g);
                fl_arc = true;
            }
            // …and follow the shuffle gather, for the same reason this whole
            // block mirrors draw_hand's maths in the first place: a card must
            // land where draw_hand is about to redraw it. This overlap is the
            // COMMON case, not a corner — a search adds a card to the hand and the
            // core's post-reveal shuffle check fires immediately after, so the
            // fly-in and the gather run together. Without this the incoming card
            // flies to its flat slot and hovers there alone while every other card
            // is stacked in the middle, then snaps across the instant the flight
            // retires.
            if (fl_g > 0.0f) {
                const float gcx = arc_cx - hcw * 0.5f;   // dst_* are TOP-LEFT corners
                const float gcy = hy;
                dst_x += (gcx - dst_x) * fl_g;
                dst_y += (gcy - dst_y) * fl_g;
            }

            float p = a->t / a->dur;            // 0..1 (t<0 handled below)
            if (p < 0.0f) {
                // Waiting in stagger: sit on the deck pile, face-down-ish.
                p = 0.0f;
            }
            // Ease-out cubic for a snappy deal.
            float e = CardFlightEase(p);

            // Card size is CONSTANT in flight and equals the HAND size (hcw/hch,
            // scaled per hand in 3D) — a drawn card leaves the deck already the size
            // it lands at, so it never appears shrunk at the start of the deal.
            float w = hcw, h = hch;

            // Start centered on the deck pile by default; a bounce/return-to-hand
            // overrides this with its true origin so it doesn't fly out of the deck.
            float src_cx = (a->src_x >= 0.0f) ? a->src_x : deck_pile_x_[player];
            float src_cy = (a->src_y >= 0.0f) ? a->src_y : deck_pile_y_[player];
            float dst_cx = dst_x + hcw * 0.5f;
            float dst_cy = dst_y + hch * 0.5f;
            float ccx = src_cx + (dst_cx - src_cx) * e;
            float ccy = src_cy + (dst_cy - src_cy) * e;
            // Returned to the hand rather than drawn: an arc, with a faint trail.
            if (a->src_x >= 0.0f && a->t >= 0.0f && settings::CardAnimOn(settings::CardAnim::ReturnHome)) {
                const float rdx = dst_cx - src_cx, rdy = dst_cy - src_cy;
                ccy -= std::min(S(46.0f), std::sqrt(rdx * rdx + rdy * rdy) * 0.16f) *
                       std::sin(p * 3.14159265f);
                if (p < 0.92f) dfx::ReturnTrail(dl, 7u + (uint32_t)a->src_x * 31u + (uint32_t)a->src_y, ccx, ccy, w, dt);
            }
            ImVec2 mn(ccx - w*0.5f, ccy - h*0.5f);
            ImVec2 mx(mn.x + w, mn.y + h);

            // 3D: fly as a QUAD that starts at the deck's tilt (srcQ) and flattens into
            // the axis-aligned hand card (dstQ) as it travels. A bounce/return-to-hand
            // (src_x set) has no deck origin, so it keeps the straight rectangular path.
            bool useQ = haveDeckQ && a->src_x < 0.0f;
            ImVec2 Q[4];
            if (useQ) {
                ImVec2 dstQ[4] = { ImVec2(dst_x,dst_y), ImVec2(dst_x+w,dst_y),
                                   ImVec2(dst_x+w,dst_y+h), ImVec2(dst_x,dst_y+h) };
                // The destination quad is the FANNED card when MD Hands is on, so the
                // existing corner-lerp from the deck's tilt eases the fan angle in for
                // free — no separate rotation blend needed on this path.
                if (fl_arc) {
                    const ImVec2 pv((dst_x + dst_x + w) * 0.5f, dst_y + h);
                    const float  cs = std::cos(fl_ang), sn = std::sin(fl_ang);
                    for (int k = 0; k < 4; ++k) dstQ[k] = TiltPt(dstQ[k], pv, cs, sn);
                }
                for (int k = 0; k < 4; ++k)
                    Q[k] = ImVec2(srcQ[k].x + (dstQ[k].x - srcQ[k].x)*e,
                                  srcQ[k].y + (dstQ[k].y - srcQ[k].y)*e);
            }
            auto blitQ = [&](ImTextureID tex){
                dl->AddImageQuad(tex, Q[0],Q[1],Q[2],Q[3],
                    ImVec2(0,0),ImVec2(1,0),ImVec2(1,1),ImVec2(0,1), IM_COL32_WHITE);
            };
            // The flat (non-quad) path has no such blend built in, so the tilt is
            // eased by `e` explicitly: the card leaves the deck upright and turns
            // into its place in the fan as it arrives, instead of snapping to its
            // final angle on the frame the animation ends and draw_hand takes over.
            float fl_cs = 1.0f, fl_sn = 0.0f;
            if (fl_arc) {
                const float ea = fl_ang * e;
                fl_cs = std::cos(ea); fl_sn = std::sin(ea);
            }
            const ImVec2 fl_pivot((mn.x + mx.x) * 0.5f, mx.y);   // bottom edge, both hands
            auto blitFlat = [&](ImTextureID tex, int txw, int txh){
                if (fl_arc) DrawCardFitTilted(dl, tex, txw, txh, mn, mx,
                                              fl_pivot, fl_cs, fl_sn);
                else        DrawCardFit(dl, tex, txw, txh, mn, mx);
            };

            // A spectator's bottom seat is somebody else's hand: a card arriving in
            // it shows its face only if it is public (taken from the GY, a face-up
            // zone, revealed). Every draw used to fly face-up for about half a
            // second, which showed the spectator the card being drawn.
            bool fly_face = face_up;
            if (fly_face && engine::IsSpectator())
                fly_face = a->hand_index >= 0 && a->hand_index < n && hand[a->hand_index].pub;
            if (fly_face) {
                // ── Your own card shows its FACE from the moment it moves ────
                //
                // This was `e < 0.55f`: the back for the first 55% of the flight,
                // then a swap to the art halfway across. Aimer: "you can see the
                // backside of the card for a few frames instead of only the front
                // image ... we dont want to see the back cover and for it to
                // instantly showcase the front one."
                //
                // The guard was protecting one real thing, which is kept: a card
                // still WAITING its turn in the stagger is parked on the deck
                // pile, and a face sitting on top of the deck for the several
                // frames before it launches is worse than the flash this removes.
                // A waiting card is drawn as a back — which is what the deck
                // underneath it already looks like, so it reads as nothing at all
                // — and the face appears on the frame the card starts to move.
                //
                // `a->t < 0` is exactly "waiting", and it is the same test the
                // stagger itself is built on, so the two cannot drift apart.
                // Cards added from somewhere other than the deck (a search, a
                // bounce) have no stagger and no deck to sit on, so they are
                // face-up for their whole flight, which is what they should be.
                bool show_back = (a->t < 0.0f);
                if (show_back) {
                    int bw=0, bh=0; ImTextureID back = CardBack(mx.y - mn.y, &bw, &bh);
                    if (back)      { if (useQ) blitQ(back); else blitFlat(back, bw, bh); }
                    else if (useQ) { dl->AddQuadFilled(Q[0],Q[1],Q[2],Q[3], theme::U32(0x1A1226));
                                     dl->AddQuad(Q[0],Q[1],Q[2],Q[3], theme::U32(theme::HEX_CRIMSON), S(2.0f)); }
                    else           { dl->AddRectFilled(mn, mx, theme::U32(0x1A1226), S(3.0f));
                                     dl->AddRect(mn, mx, theme::U32(theme::HEX_CRIMSON), S(3.0f), 0, S(2.0f)); }
                } else {
                    int tw=0, th=0; ImTextureID tex = CardArt(mx.y - mn.y, a->id, &tw, &th);
                    // Art not in yet? Fall back to the BACK, not to DrawCardFit's
                    // blank plate. This is rare — the opening hand is prewarmed and
                    // a mid-duel draw is one card against an eight-a-frame uploader
                    // — but it is exactly the moment a dark slab would appear, and
                    // a slab reads as a fault where a card back reads as a card.
                    // It is also what this flight looked like before the front was
                    // brought forward, so the worst case is no worse than it was.
                    // The copy's foil rides in with it, so it does not appear
                    // only once the card has landed. Never on the back fallback.
                    int dfoil = 0;
                    if (tex && a->hand_index >= 0 && a->hand_index < n &&
                        hand[a->hand_index].id == a->id)
                        dfoil = duel::FoilFor(a->player, hand[a->hand_index]);
                    if (!tex) tex = CardBack(mx.y - mn.y, &tw, &th);
                    if (useQ) {
                        if (tex) {
                            blitQ(tex);
                            foils::DrawQuad(dl, dfoil, Q[0], Q[1], Q[2], Q[3],
                                            ImVec2(0,0), ImVec2(1,0), ImVec2(1,1), ImVec2(0,1));
                        }
                        else     dl->AddQuadFilled(Q[0],Q[1],Q[2],Q[3], theme::U32(0x1A1226));
                    } else {
                        g_card_foil = dfoil;
                        blitFlat(tex, tw, th);   // handles a null texture itself
                        g_card_foil = 0;
                    }
                }
            } else {
                int bw=0, bh=0; ImTextureID back = CardBack(mx.y - mn.y, &bw, &bh);
                if (back)      { if (useQ) blitQ(back); else blitFlat(back, bw, bh); }
                else if (useQ) { dl->AddQuadFilled(Q[0],Q[1],Q[2],Q[3], theme::U32(0x241830));
                                 dl->AddQuad(Q[0],Q[1],Q[2],Q[3], theme::U32(0x6A4BCF), S(2.0f)); }
                else           { dl->AddRectFilled(mn, mx, theme::U32(0x241830), S(3.0f));
                                 dl->AddRect(mn, mx, theme::U32(0x6A4BCF), S(3.0f), 0, S(2.0f)); }
            }
        }
    };
    if (!st.no_opponent)
        render_flight(foe, opp.hand, fy - S(4.0f), hand_h, false, /*mirrored=*/true);
    render_flight(me, you.hand, fy + fh - hand_h - S(3.0f), hand_h, true);

    // ── Cards flying to a pile (e.g. hand → graveyard) ───────────────────────
    // ON-TOP pass: every move that ISN'T a deck-bottom tuck draws here, after all
    // piles, so a card in flight is never clipped under a pile stack. (Deck-bottom
    // slides were already drawn under the deck, up near the mat.)
    // ── Pending Xyz materials: frozen at their zones (EdoPro behaviour) ────────
    // Between "material leaves its zone" and "the Xyz host lands", the materials
    // live in the engine's pending overlay group and occupy NO zone — and the
    // window is real time thanks to action pacing, so they used to simply VANISH
    // for it. EdoPro leaves each material's card frozen at its old spot until the
    // host's move plays; we do the same: a full-size static ghost at the origin
    // zone (from the material's 0xC0 move record), as long as that zone is still
    // empty. The instant the host lands, the pool flushes into its overlays and
    // the fly-to-stack animations take over from these exact positions.
    {
        std::vector<std::pair<int, uint32_t>> pend;
        duel::GetPendingMaterials(pend);
        for (auto& pe : pend) {
            int      ppl   = pe.first;
            uint32_t pcode = pe.second;
            engine::MoveRecord mr;
            if (!engine::FindRecentMove(pcode, 0xC0, mr)) continue;
            uint8_t bl = mr.from_loc & 0x7F;
            if (bl != 0x04 && bl != 0x08) continue;   // only field origins freeze
            // Skip if the origin zone has been refilled by another card.
            const Board& fb = st.players[mr.from_con & 1];
            const CardInst* occ = nullptr;
            if (bl == 0x04) {
                if (mr.from_seq < 5)                            occ = &fb.monster[mr.from_seq];
                else if (mr.from_seq == 5 || mr.from_seq == 6)  occ = &fb.extra_mon[mr.from_seq - 5];
            } else {
                if (mr.from_seq < 5)                            occ = &fb.spell[mr.from_seq];
            }
            if (occ && occ->id != 0) continue;
            // Ask the ORIGIN ZONE for its own rectangle, rather than building one
            // from cw/ch around the zone's centre.
            //
            // cw/ch are the FLAT card size — deliberately so, since hand cards and
            // most animations are sized off the Top-Down mat and must not be
            // perspective-scaled. For a ghost standing in a field zone that is the
            // wrong measure twice over: in 3D Perspective a zone is a trapezoid
            // whose size depends on how far up the board it sits, so the ghost came
            // out at the generic flat size AND perfectly upright, a small vertical
            // rectangle floating inside a slanted slot. That is the holding state
            // the player sees for the whole confirm-to-summon window, and it was
            // the one place still doing this by hand.
            //
            // zoneRect answers with the exact rect the zone was drawn at, and in 3D
            // also fills the g_pv_* quad that DrawCardFit maps onto — the same path
            // every static field card takes. The card ends up indistinguishable
            // from the one that was standing there a frame ago, which is the whole
            // point of a ghost.
            const bool  pv_was = g_pv_on;
            const ImVec2 pv_mn = g_pv_min, pv_mx = g_pv_max;
            ImVec2 pv_q[4];
            for (int qi = 0; qi < 4; ++qi) pv_q[qi] = g_pv_q[qi];

            ImVec2 gmn, gmx;
            bool   have_rect = false;
            float  gnx = 0.0f, gny = 0.0f;
            if (zone_mat_xy(mr.from_con, mr.from_loc, mr.from_seq, gnx, gny)) {
                zoneRect(gnx, gny, gmn, gmx);
                have_rect = true;
            } else {
                // Not a zone with a fixed column (should not happen — the bl test
                // above already restricts this to monster and S/T origins) — fall
                // back to the old centre-plus-flat-size box.
                float gx = 0, gy = 0;
                if (zone_src(mr.from_con, mr.from_loc, mr.from_seq, gx, gy)) {
                    gmn = ImVec2(gx - cw * 0.5f, gy - ch * 0.5f);
                    gmx = ImVec2(gx + cw * 0.5f, gy + ch * 0.5f);
                    g_pv_on = false;
                    have_rect = true;
                }
            }
            if (have_rect) {
                int tw = 0, th = 0;
                ImTextureID gt = CardArt(gmx.y - gmn.y, pcode, &tw, &th);
                if (gt) DrawCardFit(dl, gt, tw, th, gmn, gmx, IM_COL32_WHITE,
                                    (mr.from_con & 1) == foe);
                else    PvRectFilled(dl, gmn, gmx, theme::U32(0x241830), S(3.0f));
            }

            g_pv_on  = pv_was;
            g_pv_min = pv_mn; g_pv_max = pv_mx;
            for (int qi = 0; qi < 4; ++qi) g_pv_q[qi] = pv_q[qi];
            (void)ppl;
        }
    }

    // ON-TOP pass, split in two: Xyz materials in flight (overlay destinations,
    // 0x80 bit) draw FIRST so a host flying in at the same time renders over its
    // own materials — the summon reads as the host arriving with its materials
    // tucking underneath, not materials pasted over the host's art.
    dfx::DrawSpent(dl, std::min(ImGui::GetIO().DeltaTime, 0.05f));
    for (auto& m : move_anims_) if (!m.under &&  (m.dst_loc & 0x80)) draw_one_move(m);
    for (auto& m : move_anims_) if (!m.under && !(m.dst_loc & 0x80)) draw_one_move(m);

    // ── Landing pulses ───────────────────────────────────────────────────────
    // A thin warm rim that blooms slightly outward from the card and fades, on
    // the frame a flight touches down. In 3D it follows the landing zone's
    // projected quad so it lies on the table like the card does.
    if (!g_land_fx.empty()) {
        float ldt = ImGui::GetIO().DeltaTime;
        if (ldt > 0.1f) ldt = 0.1f;
        for (auto& lf : g_land_fx) {
            const float ldur = LandFxDur(lf.kind);
            const float lu = lf.t / ldur;
            lf.t += ldt;
            if (lu >= 1.0f) continue;
            const float fade = (1.0f - lu) * (1.0f - lu);
            const float eo   = 1.0f - (1.0f - lu) * (1.0f - lu);
            const float grow = 1.0f + (lf.kind == 2 ? 0.16f : (lf.kind == 1 ? 0.10f : 0.07f)) * eo;
            const ImU32 rim  = IM_COL32(255, 232, 190, (int)((lf.kind == 2 ? 215.0f : 150.0f) * fade));
            // The hit itself: a monster's landing flashes the whole card for
            // the first few frames, then falls away fast.
            const float flash = (lf.kind == 2) ? (1.0f - lu) * (1.0f - lu) * (1.0f - lu) * (1.0f - lu) : 0.0f;
            const ImU32 wash = IM_COL32(255, 240, 210,
                                        (int)((lf.kind == 2 ? 30.0f : 34.0f) * fade + 120.0f * flash));
            const float th   = S(1.0f) + S(lf.kind == 2 ? 2.6f : 1.6f) * fade;
            // ── Where the card lies ──────────────────────────────────────────
            // Resolved FIRST, and used for every piece below. The ripple ring
            // and the streaks used to be drawn as plain screen rectangles from
            // the flight's flat size, so in 3D they sat square over a slanted
            // zone — a gold rectangle that did not belong to the table. Now the
            // rim, the wash, the ripple and the streaks are all placed through
            // one mapping onto the landing zone's projected quad.
            int zi = -1;
            if (persp3d) {
                float best = 1e30f;
                for (int k = 0; k < g_zn; ++k) {
                    const float ddx = g_zc[k].x - lf.x, ddy = g_zc[k].y - lf.y;
                    const float d2 = ddx * ddx + ddy * ddy;
                    if (d2 < best) { best = d2; zi = k; }
                }
                if (zi >= 0) {
                    const float tol = g_zs[zi].x * 0.5f;
                    if (best > tol * tol) zi = -1;
                }
            }
            // 3D with no zone under the landing point: draw nothing rather than
            // a flat rectangle over a tilted board.
            if (persp3d && zi < 0) continue;
            const float bw = (zi >= 0) ? g_zs[zi].x : lf.w;
            const float bh = (zi >= 0) ? g_zs[zi].y : lf.h;
            // A sideways (defense) card keeps the slot's width and is only
            // (w/h)² as deep.
            const float yk = lf.side ? (bw * bw) / std::max(1.0f, bh * bh) : 1.0f;
            // (sx, sy) in card half-extents: (-1,-1) is the card's top-left
            // corner, (1,1) its bottom-right; values past 1 lie outside it.
            auto P = [&](float sx, float sy) -> ImVec2 {
                sy *= yk;
                if (zi >= 0) {
                    const float u = (sx + 1.0f) * 0.5f, v = (sy + 1.0f) * 0.5f;
                    const ImVec2* q = g_zq[zi];
                    const ImVec2 top(q[0].x + (q[1].x - q[0].x) * u, q[0].y + (q[1].y - q[0].y) * u);
                    const ImVec2 bot(q[3].x + (q[2].x - q[3].x) * u, q[3].y + (q[2].y - q[3].y) * u);
                    return ImVec2(top.x + (bot.x - top.x) * v, top.y + (bot.y - top.y) * v);
                }
                return ImVec2(lf.x + sx * bw * 0.5f, lf.y + sy * bh * 0.5f);
            };
            auto ring = [&](float k, ImU32 col, float thick) {
                dl->AddQuad(P(-k, -k), P(k, -k), P(k, k), P(-k, k), col, thick);
            };
            if (lf.kind >= 1) {
                // Second, wider ring that runs ahead of the first — a ripple.
                const float g2 = 1.0f + (lf.kind == 2 ? 0.34f : 0.20f) * eo;
                ring(g2, IM_COL32(255, 214, 150, (int)(90.0f * fade)), S(1.0f));
            }
            if (lf.kind == 2) {
                // Streaks thrown outward from the card's edge, along the table.
                for (int sk = 0; sk < 12; ++sk) {
                    const float ang = (float)sk * 0.5235988f + 0.26f;
                    const float cs = std::cos(ang), sn = std::sin(ang);
                    const float r0 = 1.02f + 0.30f * eo, r1 = r0 + 0.16f * (1.0f - lu);
                    dl->AddLine(P(cs * r0, sn * r0), P(cs * r1, sn * r1),
                                IM_COL32(255, 226, 170, (int)(190.0f * fade)), S(1.4f));
                }
            }
            dl->AddQuadFilled(P(-grow, -grow), P(grow, -grow), P(grow, grow), P(-grow, grow), wash);
            ring(grow, rim, th);
        }
        g_land_fx.erase(std::remove_if(g_land_fx.begin(), g_land_fx.end(),
            [](const LandFx& lf){ return lf.t >= LandFxDur(lf.kind); }), g_land_fx.end());
    }

    // ── Column strikes and arcs, collected up with the zone FX ────────────────
    // Painted HERE, after the mat, the zone rims, every card and every pile: a
    // wash tinting a zone belongs underneath what stands in it, but a strike or a
    // spark is light over the board, and light adds.
    if (!zap_draws.empty() || !arc_draws.empty()) {
        zonefx::Additive(dl, true);
        const float now = (float)ImGui::GetTime();
        for (const ArcDraw& ad : arc_draws)
            zonefx::Arcs(dl, ad.q, now, ad.a * (ad.sealed ? 0.55f : 0.75f), ad.seed, ad.sealed);
        for (const ZapDraw& zd : zap_draws)
            zonefx::ColumnBolt(dl, zd.q, zd.t, engine::ColumnZapLength(), zd.seed);
        zonefx::Additive(dl, false);
    }

    // ── Battle destruction: the card breaking apart in its zone ───────────────
    // Each entry is a ghost of a monster that just lost a battle. As far as the
    // game state is concerned that card is already in the graveyard — its zone is
    // empty and its arrival there is simply being held back (see the negative
    // MoveAnim::t set in spawn_pile_moves) — so the ghost is drawn from scratch
    // here rather than by leaving the real card up.
    //
    // Drawn after the flying cards so an unrelated card passing over the zone
    // goes UNDER the shatter rather than through the middle of it, and before the
    // chain rings / icons below so those still read on top.
    for (auto ckit = card_cracks_.begin(); ckit != card_cracks_.end(); ) {
        CardCrack& ck = *ckit;
        ck.t += dt;
        if (ck.t >= kCardCrackDur) { ckit = card_cracks_.erase(ckit); continue; }

        // Rebuild the box the card occupied. In 3D Perspective a zone is a
        // trapezoid whose size depends on its depth, so borrow the nearest logged
        // zone's projected quad and recentre it on the ghost — the same trick
        // draw_one_move uses for a card in flight, which is what keeps the ghost
        // at the tilt and scale of the card that stood there a frame ago.
        float gw = ck.w, gh = ck.h;
        int gbi = -1;
        if (persp3d) {
            float gbest = 1e30f;
            for (int zi = 0; zi < g_zn; ++zi) {
                float ddx = g_zc[zi].x - ck.cx, ddy = g_zc[zi].y - ck.cy;
                float d2 = ddx*ddx + ddy*ddy;
                if (d2 < gbest) { gbest = d2; gbi = zi; }
            }
            if (gbi >= 0) { gw = g_zs[gbi].x; gh = g_zs[gbi].y; }
        }
        // As the crack finishes, the card lets go: shards and embers fall away
        // from where it stood. Fired once, on the frame the clock crosses 62%.
        const bool ck_break = (ck.t - dt < kCardCrackDur * 0.62f && ck.t >= kCardCrackDur * 0.62f);
        if (ck_break)
            dfx::CrackShards(ck.cx, ck.cy, ck.defense ? gh : gw, ck.defense ? gw : gh);
        ImVec2 gmn2(ck.cx - gw*0.5f, ck.cy - gh*0.5f);
        ImVec2 gmx2(ck.cx + gw*0.5f, ck.cy + gh*0.5f);
        bool ck_prev_pv = g_pv_on; g_pv_on = false;
        if (persp3d && gbi >= 0) {
            for (int k = 0; k < 4; ++k)
                g_pv_q[k] = ImVec2(g_zq[gbi][k].x - g_zc[gbi].x + ck.cx,
                                   g_zq[gbi][k].y - g_zc[gbi].y + ck.cy);
            float mnx = g_pv_q[0].x, mxx = g_pv_q[0].x;
            float mny = g_pv_q[0].y, mxy = g_pv_q[0].y;
            for (int k = 1; k < 4; ++k) {
                mnx = std::min(mnx, g_pv_q[k].x); mxx = std::max(mxx, g_pv_q[k].x);
                mny = std::min(mny, g_pv_q[k].y); mxy = std::max(mxy, g_pv_q[k].y);
            }
            g_pv_min = ImVec2(mnx, mny); g_pv_max = ImVec2(mxx, mxy);
            gmn2 = g_pv_min; gmx2 = g_pv_max;   // PvMap fills the quad from its bbox
            g_pv_on = true;
        }

        // The card itself, breaking: fractures run across its own picture, then it
        // comes apart along them. The pieces ride the CARD's quad, not the zone's,
        // so a sideways defender breaks across its full width.
        int ckw = 0, ckh = 0;
        ImTextureID cktex = ck.face_up
            ? CardArt(gmx2.y - gmn2.y, ck.code, &ckw, &ckh)
            : CardBack(gmx2.y - gmn2.y, &ckw, &ckh);
        ImVec2 ckq[4];
        CardOverlayQuad(gmn2, gmx2, ckw, ckh, ck.defense, ckq);
        if (ck_break && ck.tx != 0.0f) dfx::ShardsTo(ckq, ck.tx, ck.ty);
        const float cku = ck.t / kCardCrackDur;
        const uint32_t ckseed = ck.code * 31u + (uint32_t)ck.cx;
        dfx::BreakChips(ckq, (ck.t - dt) / (kCardCrackDur * 0.56f), cku / 0.56f, ckseed);
        dfx::BreakCard(dl, cktex, ckq, ck.flip180, std::min(1.0f, cku / 0.56f),
                       std::max(0.0f, (cku - 0.62f) / 0.38f), ckseed);
        g_pv_on = ck_prev_pv;
        ++ckit;
    }

    // ── Cards burning away or scattering ─────────────────────────────────────
    // Over the piles and the flying cards, like the cracks above.
    DrawSelectFades(dl);
    dfx::DrawExits(dl, dt);

    // Drop finished animations.
    draw_anims_.erase(
        std::remove_if(draw_anims_.begin(), draw_anims_.end(),
                       [](const DrawAnim& a){ return a.t >= a.dur; }),
        draw_anims_.end());

    // ── Animated chain rings ─────────────────────────────────────────────────
    // Drawn on top of the cards. Each ring quick-fades IN when its link forms and
    // fades OUT when the link leaves the chain (resolves). The ring uses the
    // "chain_ring" sprite, with the link
    // number drawn from the gold 8×2 digit sheet (number_sheet, digits 1–16).
    {
        // Reuses the clamped per-frame `dt` from the top of RenderField (avoids a
        // C4456 shadow and smooths the fade across frame hitches).
        const float FADE = 0.13f;   // quick fade in/out
        const float seal_t = (float)ImGui::GetTime();
        // Dev only (KAIDAN_DEV_CHAIN=1): stage a four-link chain across the
        // board through the real path — links land one by one, stand, then
        // resolve from the top — so the seals can be shot without a live chain.
        static const bool s_dev_chain = std::getenv("KAIDAN_DEV_CHAIN") != nullptr;
        if (s_dev_chain) {
            static double s_dev_t0 = -1.0;
            if (s_dev_t0 < 0.0) s_dev_t0 = ImGui::GetTime();
            const float ct = (float)std::fmod(ImGui::GetTime() - s_dev_t0, 9.0);
            for (int i = 0; i < 4; ++i) {
                const float on = 0.8f * (float)i, off = 5.6f + 0.9f * (float)(3 - i);
                if (ct >= on && ct < off)
                    RegisterChainRing(0xFF000000u + (uint32_t)i, i + 1,
                                      fx + fw * (0.30f + 0.13f * (float)i), fy + fh * 0.60f, fw * 0.042f);
            }
        }
        // Draw in ascending link-number order regardless of the (essentially
        // arbitrary, zone-scan-order-dependent) order each ring was first
        // registered in — so within a fanned-out pile stack the NEWEST link
        // always paints last / on top, matching its fan offset being furthest
        // out toward the viewer.
        std::sort(chain_rings_.begin(), chain_rings_.end(),
                  [](const ChainRingFx& a, const ChainRingFx& b){ return a.linkno < b.linkno; });
        // No rings at all → no link is up. Said outright rather than left to the
        // erase below, because a duel reset empties chain_rings_ without passing
        // through it, and a stale "live" would rob the next chain of its pop.
        if (chain_rings_.empty())
            for (int cfk = 0; cfk < kChainFxMax; ++cfk) g_chain_live[cfk] = false;
        const bool chain_quiet_pass = g_chain_quiet;
        g_chain_quiet = false;                   // one pass only
        // The newest link still in the chain is the hottest; heat falls off
        // two steps under it. Leaving links keep what they had.
        int chain_top = 0;
        for (const auto& cr : chain_rings_)
            if (cr.seen && cr.linkno > chain_top) chain_top = cr.linkno;
        auto heat_for = [chain_top](int n) {
            const int d = chain_top - n;
            if (d <= 0) return 1.0f;
            const float v = 0.62f - 0.24f * (float)(d - 1);
            return v < 0.0f ? 0.0f : v;
        };
        const float heat_k = 1.0f - std::exp(-dt * 6.0f);
        static float s_ember_acc = 0.0f;
        for (auto it = chain_rings_.begin(); it != chain_rings_.end(); ) {
            ChainRingFx& cr = *it;
            // Per-link clocks (see g_chain_in). A ring that drops out for a frame
            // and returns keeps its age, so it does not pop a second time.
            const int cfi = (cr.linkno >= 0 && cr.linkno < kChainFxMax) ? cr.linkno : kChainFxMax - 1;
            if (cr.seen) {
                if (!g_chain_live[cfi]) {
                    g_chain_live[cfi] = true;
                    g_chain_heat[cfi] = heat_for(cr.linkno);
                    if (chain_quiet_pass) {
                        g_chain_in[cfi] = 1.0f;                     // already up: no pop
                    } else {
                        g_chain_in[cfi] = 0.0f;
                        dfx::ChainGather(cr.cx, cr.cy, cr.r, kChainGather);   // motes in
                    }
                }
                {
                    // Sparks fly the moment the ring lands, after its motes gather.
                    const float was = g_chain_in[cfi];
                    g_chain_in[cfi] += dt;
                    if (was < kChainGather && g_chain_in[cfi] >= kChainGather && !chain_quiet_pass)
                        dfx::ChainBurst(cr.cx, cr.cy, cr.r, false);           // it lands
                }
                g_chain_out[cfi] = -1.0f;
            } else {
                if (g_chain_out[cfi] < 0.0f) g_chain_out[cfi] = 0.0f;
                const float chain_out_was = g_chain_out[cfi];
                g_chain_out[cfi] += dt;
                // Sparks with the resolve flash: on the frame the grace runs out,
                // and only for a ring that had really appeared (same tests as the
                // flash below, so the two can never disagree).
                if (chain_out_was < kChainOutGrace && g_chain_out[cfi] >= kChainOutGrace &&
                    g_chain_in[cfi] >= 0.06f) {
                    dfx::ChainBurst(cr.cx, cr.cy, cr.r, true);
                }
            }
            cr.fade += (cr.seen ? dt : -dt) / FADE;
            cr.fade = cr.fade < 0.0f ? 0.0f : (cr.fade > 1.0f ? 1.0f : cr.fade);
            // Held a little past the plain fade so the resolve flash has time to
            // play; the ring's own opacity below still follows the collapse.
            if (!cr.seen && g_chain_out[cfi] >= kChainOutGrace + kChainOutDur) {
                g_chain_live[cfi] = false;
                it = chain_rings_.erase(it);
                continue;
            }

            // In: the ring scales up past full size and settles (an ease-out
            // with overshoot), fading in over the first third. Out: it flashes, then
            // collapses toward its centre.
            const bool  leaving = !cr.seen;
            float a, scale, badge = 1.0f, flash = 0.0f;
            if (!leaving) {
                float in_u = g_chain_in[cfi] / kChainInDur;
                if (in_u > 1.0f) in_u = 1.0f;
                const float bk1 = 2.2f, bk3 = bk1 + 1.0f, bim = in_u - 1.0f;
                const float eob = 1.0f + bk3 * bim * bim * bim + bk1 * bim * bim;   // 0 → ~1.13 → 1
                scale = 0.45f + 0.55f * eob;
                a = in_u / 0.33f; if (a > 1.0f) a = 1.0f;
                // The number lands a beat after its ring and pops once.
                float bd_u = (g_chain_in[cfi] - 0.07f) / 0.26f;
                if (bd_u < 0.0f) { badge = 0.0f; }
                else if (bd_u < 1.0f) { badge = 1.0f + 0.42f * std::sin(bd_u * 3.14159265f) * (1.0f - bd_u * 0.5f); }
            } else if (g_chain_out[cfi] < kChainOutGrace) {
                // Unregistered for only a frame or two (its card is mid-flight,
                // say): hold it as it was. Flashing here would strobe a ring
                // that is about to be registered again.
                a = 1.0f; scale = 1.0f;
            } else {
                float out_u = (g_chain_out[cfi] - kChainOutGrace) / kChainOutDur;
                if (out_u > 1.0f) out_u = 1.0f;
                flash = (out_u < 0.35f) ? (1.0f - out_u / 0.35f) : 0.0f;
                scale = (out_u < 0.25f) ? (1.0f + 0.14f * (out_u / 0.25f))
                                     : (1.14f * (1.0f - (out_u - 0.25f) / 0.75f) * (1.0f - (out_u - 0.25f) / 0.75f));
                a = 1.0f - out_u * out_u;
                badge = 1.0f;
                // A ring that never finished appearing has nothing to collapse.
                if (g_chain_in[cfi] < 0.06f) { a = 0.0f; flash = 0.0f; }
            }
            if (a < 0.0f) a = 0.0f;
            float r = cr.r * scale;
            if (r < 0.5f) r = 0.5f;
            // Resolve flash: the chain itself burns white-hot (DrawChainLink),
            // with the summon's embers thrown off it (dfx::ChainBurst above).
            if (cr.seen) g_chain_heat[cfi] += (heat_for(cr.linkno) - g_chain_heat[cfi]) * heat_k;
            const float heat = g_chain_heat[cfi];
            // Older links sit back a little, so the eye goes to the hot one.
            const float seal_a = a * (0.62f + 0.38f * heat);
            // The gold chain ring does its own landing (scale, flash, number);
            // leaving, it takes the collapse and the resolve flash from above.
            const float link_in = leaving ? 10.0f : g_chain_in[cfi];
            const float link_r  = leaving ? r : cr.r;
            const float link_a  = leaving ? seal_a : (0.62f + 0.38f * heat);
            if (!DrawChainLink(dl, cr.cx, cr.cy, link_r, cr.linkno, heat, link_a, seal_t, link_in, flash)) {
                const float land = (!leaving && !chain_quiet_pass) ? g_chain_in[cfi] / 0.45f : 1.0f;
                DrawChainSeal(dl, cr.cx, cr.cy, r, cr.linkno, heat, seal_a, seal_t, land, badge);
            }
            // The newest link sheds a slow drift of embers once it has landed.
            if (!leaving && heat > 0.95f && g_chain_in[cfi] > kChainGather + kChainLand) {
                s_ember_acc += dt * 7.0f;
                while (s_ember_acc >= 1.0f) {
                    dfx::ChainEmbers(cr.cx, cr.cy, r, 1, false);
                    s_ember_acc -= 1.0f;
                }
            }
            cr.seen = false;   // the cell loop re-sets this next frame if still chained
            ++it;
        }
        // The rattle, with the landing. A link whose card shows no ring (an effect used
        // from the hand, say) has its own at about the same moment, and one that is gone
        // before its ring could land has it as it goes: every link sounds, once.
        {
            const auto& links = engine::ChainLinks();
            int newest = 0;
            for (const auto& cl : links) newest = std::max(newest, cl.link);
            if (chain_quiet_pass) { g_chain_heard = newest; g_chain_due = 0; }
            auto rattle = [] { sfx::PlayChainCue(g_chain_due); g_chain_due = 0; };
            if (g_chain_due != 0 && newest != g_chain_due) rattle();
            if (links.empty()) g_chain_heard = 0;
            if (newest > g_chain_heard) { g_chain_heard = g_chain_due = newest; g_chain_due_t = 0.0f; }
            if (g_chain_due != 0) {
                const int di = std::min(g_chain_due, kChainFxMax - 1);
                g_chain_due_t += dt;
                if (g_chain_live[di] ? g_chain_in[di] >= kChainGather : g_chain_due_t >= 0.45f) rattle();
            }
        }
    }

    // ── Attack arrow ─────────────────────────────────────────────────────────
    // While the core is resolving a declared attack (MSG_ATTACK → damage step),
    // draw a curved bolt from the attacker to the CENTRE of the mat (the point
    // between the two rows) — for both monster battles and direct attacks. The
    // curve's sweep depends on the attacker's zone. Zone centres were cached
    // above during the cell passes, so they're valid for both sides this frame.
    // Only in Arrow mode — the Card Swing animation below replaces this entirely
    // rather than layering on top of it (an arrow AND a lunging card reads as two
    // competing attacks). Settings switches between them live.
    {
        engine::AttackAnim aa{};
        if (engine::CurrentAttack(aa) && !settings::AttackSwingEnabled()) {
            auto zoneCenter = [&](uint8_t con, uint8_t loc, uint32_t seq,
                                  float& ox, float& oy) -> bool {
                int p = con & 1;
                if ((loc & 0x7F) == 0x04) {               // monster zone
                    if (seq < 5)       { ox = mon_cx_[p][seq];     oy = mon_cy_[p][seq]; }
                    // Shared EMZ: physical order, opponent mirrored (see zone_src).
                    else if (seq <= 6) { int ph = (p == me) ? (int)(seq - 5) : (1 - (int)(seq - 5));
                                         ox = emz_cx_[0][ph]; oy = emz_cy_[0][ph]; }
                    else return false;
                    return true;
                }
                return false;
            };
            float ax = 0, ay = 0;
            bool have_a = zoneCenter(aa.a_controller, aa.a_location, aa.a_sequence, ax, ay);

            // Endpoint B: for a monster battle, aim at the ACTUAL target monster,
            // resolved from the attack's target zone (t_controller/location/sequence).
            // Only a DIRECT attack (or an unresolved target) falls back to the centre
            // column just inside the defender's edge. Previously B was hardcoded to
            // that centre point, so every attack — even a targeted one — looked like
            // a direct swing at the opponent regardless of which monster was hit.
            // Whose attack is this, FROM THIS CLIENT'S VIEW? It must compare against
            // LocalSeat(), not a hardcoded 0.
            //
            // The host is seat 0 and the guest seat 1, so `== 0` meant "the attacker
            // is me" was true on the host and ALSO true on the guest whenever the
            // HOST attacked. On the guest's screen the host sits at the TOP, so the
            // bolt curved toward 0.135 — the host's own edge — and the host appeared
            // to be attacking themselves. Guest-only symptom, classic seat-mapping.
            //
            // Only the DIRECT-attack endpoint below uses this; a targeted battle
            // resolves the real zone via zoneCenter(), which is already keyed by the
            // absolute controller and was never wrong.
            bool you_attacking = ((int)(aa.a_controller & 1) == me);
            float cx, cy;
            float tx = 0.0f, ty = 0.0f;
            bool have_t = !aa.direct &&
                          zoneCenter(aa.t_controller, aa.t_location, aa.t_sequence, tx, ty);
            if (have_t) {
                cx = tx; cy = ty;                         // strike the defending monster
            } else {
                cx = mat_x_ + mat_w_ * 0.5f;              // direct attack → opponent's side
                cy = you_attacking ? (mat_y_ + mat_h_ * 0.135f)
                                   : (mat_y_ + mat_h_ * 0.865f);
            }

            if (have_a) {
                float t = (float)ImGui::GetTime();
                float pulse = 0.5f + 0.5f * std::sin(t * 6.0f);
                ImVec2 A(ax, ay), B(cx, cy);

                // Cubic curve: leave the attacker (nearly) straight toward the
                // opponent, then sweep in to the centre column — outer zones curve
                // in, central ones run almost straight.
                float vy = cy - A.y;
                ImVec2 P0 = A;
                ImVec2 P1(A.x, A.y + vy * 0.42f);
                ImVec2 P2(cx,  A.y + vy * 0.80f);
                ImVec2 P3 = B;
                auto bez = [&](float u) {
                    float v = 1.0f - u;
                    float b0 = v*v*v, b1 = 3*v*v*u, b2 = 3*v*u*u, b3 = u*u*u;
                    return ImVec2(b0*P0.x + b1*P1.x + b2*P2.x + b3*P3.x,
                                  b0*P0.y + b1*P1.y + b2*P2.y + b3*P3.y);
                };

                const int NSEG = 32;
                ImVec2 pts[NSEG + 1];
                for (int i = 0; i <= NSEG; ++i) pts[i] = bez((float)i / NSEG);

                // Progressive growth: the bolt extends from the attacker to the
                // target over ~0.32s each time a new attack is announced (the
                // engine bumps AttackAnimId per attack). We draw only up to the
                // growing tip; the head leads the way.
                static uint32_t s_anim_id = 0xFFFFFFFFu;
                static float    s_anim_t0 = 0.0f;
                uint32_t cur_id = engine::AttackAnimId();
                if (cur_id != s_anim_id) { s_anim_id = cur_id; s_anim_t0 = t; }
                float prog = (t - s_anim_t0) / 0.32f;
                if (prog < 0.0f) prog = 0.0f;
                if (prog > 1.0f) prog = 1.0f;
                int k = (int)std::lround(prog * NSEG);
                if (k < 1) k = 1;

                // Compute the tip and head direction (from the shaft's final
                // segment) FIRST, so we can stop the shaft at the triangle's BASE.
                // Ending the thick line at the base — not the tip — hides its square
                // end-cap behind the head (no harsh rectangular edge) and keeps the
                // line centred on the triangle's base edge.
                ImVec2 realTip = pts[k];
                float hl = S(27.0f), hw = S(15.0f);
                // The head BASE is the point ON the curve roughly `hl` behind the
                // tip. Using an on-curve point (rather than a straight projection)
                // means the shaft flows smoothly into the triangle with no jagged
                // spike where they meet.
                int j = k;
                while (j > 0) {
                    float ddx = realTip.x - pts[j].x, ddy = realTip.y - pts[j].y;
                    if (ddx*ddx + ddy*ddy >= hl*hl) break;
                    --j;
                }
                ImVec2 baseC = pts[j];                    // on the curve
                int np = j + 1;                           // shaft = pts[0..j], ends at baseC
                // Head direction = the chord from base to tip (matches the shaft's
                // approach, so the triangle sits flush on the line).
                float hdx = realTip.x - baseC.x, hdy = realTip.y - baseC.y;
                float hlen = std::sqrt(hdx*hdx + hdy*hdy);
                if (hlen < 0.001f) { hdx = 0; hdy = (vy < 0 ? -1.f : 1.f); hlen = 1.f; }
                hdx /= hlen; hdy /= hlen;

                // Layered stroke up to the head base.
                dl->AddPolyline(pts, np, theme::U32(theme::HEX_CRIMSON,      0.12f), 0, S(15.0f));
                dl->AddPolyline(pts, np, theme::U32(theme::HEX_CRIMSON_GLOW, 0.24f), 0, S(9.5f));
                dl->AddPolyline(pts, np, theme::U32(theme::HEX_CRIMSON_GLOW, 0.55f + 0.20f*pulse), 0, S(5.0f));
                dl->AddPolyline(pts, np, theme::U32(theme::HEX_GOLD,         0.92f), 0, S(2.2f));

                // Travelling orb — only once the bolt is fully grown. It runs from
                // the attacker up to the head BASE and no further (so it never
                // overshoots the arrow); as it reaches the top it fades out and the
                // triangle blinks with its white-hot glow. Then it repeats.
                auto smoothstep = [](float a, float b, float x){
                    float u = (x - a) / (b - a);
                    if (u < 0) u = 0;
                    if (u > 1) u = 1;
                    return u * u * (3.0f - 2.0f * u);
                };
                float blink = 0.0f;
                if (prog >= 1.0f) {
                    float op = std::fmod(t * 1.0f, 1.0f);    // orb cycle (~1s)
                    blink = smoothstep(0.82f, 1.0f, op);     // peaks as the orb arrives
                    int lastIdx = j;                         // index of baseC (on curve)
                    int oi = (int)std::lround(op * lastIdx);
                    if (oi < 0) oi = 0;
                    if (oi > lastIdx) oi = lastIdx;          // pts[j] == baseC → capped
                    ImVec2 OP = pts[oi];
                    float ofade = 1.0f - blink;              // orb dissolves into the head
                    dl->AddCircleFilled(OP, S(7.0f), theme::U32(theme::HEX_CRIMSON_GLOW, 0.45f*ofade), 18);
                    dl->AddCircleFilled(OP, S(3.4f), theme::U32(theme::HEX_WHITE, 0.95f*ofade), 14);
                }

                // Arrowhead — no circular bloom. The white-hot inner tip flashes as
                // the orb merges into the triangle.
                {
                    float qx = -hdy, qy = hdx;
                    ImVec2 L(baseC.x + qx*hw, baseC.y + qy*hw);
                    ImVec2 R(baseC.x - qx*hw, baseC.y - qy*hw);
                    dl->AddTriangleFilled(realTip, L, R, theme::U32(theme::HEX_CRIMSON_GLOW, 0.95f));
                    dl->AddTriangle(realTip, L, R, theme::U32(theme::HEX_GOLD, 0.90f), S(2.0f));
                    float wht = 0.42f + 0.58f * blink;       // white core flashes on arrival
                    ImVec2 b2((realTip.x + baseC.x) * 0.5f, (realTip.y + baseC.y) * 0.5f);
                    ImVec2 L2(b2.x + qx*hw*0.45f, b2.y + qy*hw*0.45f);
                    ImVec2 R2(b2.x - qx*hw*0.45f, b2.y - qy*hw*0.45f);
                    dl->AddTriangleFilled(realTip, L2, R2, theme::U32(theme::HEX_WHITE, wht));
                    if (blink > 0.02f)                       // brief bright outline flash
                        dl->AddTriangle(realTip, L, R, theme::U32(theme::HEX_WHITE, 0.85f*blink), S(2.6f));
                }

                // Origin burst on the attacker.
                float er = S(8.0f) + pulse * S(5.0f);
                dl->AddCircle(A, er, theme::U32(theme::HEX_CRIMSON_GLOW, 0.20f + 0.30f*(1.0f-pulse)), 24, S(2.0f));
                dl->AddCircleFilled(A, S(6.0f), theme::U32(theme::HEX_CRIMSON_GLOW, 0.80f), 20);
                dl->AddCircleFilled(A, S(3.0f), theme::U32(theme::HEX_GOLD, 0.95f), 16);
            }
        }
    }

    // ── Attack swing (settings::AttackAnimation::Swing) ───────────────────────
    // The attacking CARD performs the attack instead of an arrow being drawn: it
    // winds back out of its zone (loading the strike), whips forward and buries
    // itself in the defender, holds a beat on the impact, then drifts home. The
    // card's own zone was left empty by `cell` (see swing_hidden) for exactly this
    // window, so what you see here is the only copy of it on screen.
    //
    // UpdateAttackSwing() already resolved the phase for this frame; atk_swing_on_
    // is false whenever the animation is finished, disabled, or no attack is live,
    // so this whole block is one branch away in Arrow mode. Everything below reads
    // that function's SNAPSHOT of the attack rather than engine::CurrentAttack(),
    // because the core can retire the attack in the same message buffer that opens
    // the damage step — the strike still has to land and the card still has to get
    // home, and re-querying would cut it off mid-air.
    if (atk_swing_on_) {
        engine::AttackAnim aa{};
        aa.a_controller = atk_swing_con_;
        aa.a_location   = atk_swing_loc_;
        aa.a_sequence   = atk_swing_seq_;
        aa.direct       = atk_swing_dir_;
        aa.t_controller = atk_swing_tcon_;
        aa.t_location   = atk_swing_tloc_;
        aa.t_sequence   = atk_swing_tseq_;
        {
            // Same zone-centre table the arrow uses; centres were cached during
            // this frame's cell passes, so both sides are valid here.
            auto swingCenter = [&](uint8_t con, uint8_t loc, uint32_t seq,
                                   float& ox, float& oy) -> bool {
                int p = con & 1;
                if ((loc & 0x7F) != 0x04) return false;      // monster zones only
                if (seq < 5)       { ox = mon_cx_[p][seq];     oy = mon_cy_[p][seq]; }
                // Shared EMZ, stored in PHYSICAL (screen) order — and the [1] row is
                // a straight copy of [0], so indexing it by controller is inert. The
                // opponent's own seq s sits at physical slot 1-s, the same rule
                // zone_src and the EMZ cells themselves use. Without it an opponent's
                // EMZ attacker resolved to the zone on the OTHER side of the screen
                // from where it stands — which mis-positioned the swinging card and,
                // now that the swing takes its side from screen X, cocked it the
                // wrong way as well.
                else if (seq <= 6) { int ph = (p == me) ? (int)(seq - 5) : (1 - (int)(seq - 5));
                                     ox = emz_cx_[0][ph]; oy = emz_cy_[0][ph]; }
                else return false;
                return true;
            };

            float ax = 0.0f, ay = 0.0f;
            if (swingCenter(aa.a_controller, aa.a_location, aa.a_sequence, ax, ay)) {
                // Where the strike lands. A targeted battle aims at the real
                // defending monster; a direct attack (or an unresolved target)
                // drives at the opponent's own edge of the mat. `me` is the local
                // seat, so the direct-attack edge is correct for host AND guest.
                bool  you_attacking = ((int)(aa.a_controller & 1) == me);
                float tx = 0.0f, ty = 0.0f;
                bool  have_t = !aa.direct &&
                               swingCenter(aa.t_controller, aa.t_location, aa.t_sequence, tx, ty);
                float bx, by;
                if (have_t) { bx = tx; by = ty; }
                else {
                    bx = mat_x_ + mat_w_ * 0.5f;
                    by = you_attacking ? (mat_y_ + mat_h_ * 0.135f)
                                       : (mat_y_ + mat_h_ * 0.865f);
                }

                // The attacker's art, read from the zone it is (still) logically in.
                const auto& apl = st.players[aa.a_controller & 1];
                uint32_t acode = 0;
                if      (aa.a_sequence < 5)  acode = apl.monster[aa.a_sequence].id;
                else if (aa.a_sequence <= 6) acode = apl.extra_mon[aa.a_sequence - 5].id;

                // Card size + shape. In 3D the zone is a perspective-warped quad,
                // so grab the attacker's OWN logged corners (nearest logged zone to
                // its centre — the same lookup the flying-card pass uses) and swing
                // that exact shape. The swing is then a rigid rotate + translate of
                // an already-warped quad, never a second warp: it cannot shear or
                // trapezoid differently than the zone the card came out of.
                float aw = cw, ah = ch;
                ImVec2 aq[4]; bool have_q = false;
                if (persp3d && g_zn > 0) {
                    int bi = -1; float best = 1e30f;
                    for (int zi = 0; zi < g_zn; ++zi) {
                        float ddx = g_zc[zi].x - ax, ddy = g_zc[zi].y - ay;
                        float d2 = ddx*ddx + ddy*ddy;
                        if (d2 < best) { best = d2; bi = zi; }
                    }
                    if (bi >= 0) {
                        aw = g_zs[bi].x; ah = g_zs[bi].y;
                        for (int k = 0; k < 4; ++k) aq[k] = g_zq[bi][k];
                        have_q = true;
                    }
                }

                // ── Which side the strike swings from ───────────────────────
                // Read off the attacker's own zone rather than being fixed, so a
                // monster winds up from the side of the board it is standing on:
                // the two right-hand zones (and the right Extra Monster Zone) keep
                // the original right-handed swing, the two left-hand zones mirror
                // it, and the centre zone drives straight back-to-front with no
                // lateral cock at all.
                //
                // Decided by SCREEN X against the mat's centre line, not by zone
                // sequence. Sequence would need the seq→column mapping and its
                // mirroring for the far side of the board to be reproduced here and
                // kept in step with the layout forever; screen position is what the
                // player actually sees, is already computed, and stays right in 3D
                // Perspective (which foreshortens vertically and leaves the
                // horizontal symmetry about the centre alone). It also means the
                // opponent's attacks read consistently: a card on the left of the
                // screen swings left whoever owns it.
                //
                // The dead band is a third of a card, which the centre zone sits
                // well inside and its neighbours well outside.
                const float mat_cx  = mat_x_ + mat_w_ * 0.5f;
                const float side_dx = ax - mat_cx;
                const float swing_side = (side_dx >  aw * 0.35f) ?  1.0f
                                       : (side_dx < -aw * 0.35f) ? -1.0f
                                                                 :  0.0f;

                // Strike axis: unit vector from the attacker to the impact point,
                // plus its perpendicular (which the sway rides on).
                float dx = bx - ax, dy = by - ay;
                float dist = std::sqrt(dx*dx + dy*dy);
                if (dist < 1.0f) { dx = 0.0f; dy = -1.0f; dist = 1.0f; }
                float ux = dx / dist, uy = dy / dist;
                float qx = -uy,       qy = ux;          // perpendicular
                // Which way the card cocks. Attacking "up" the screen and "down"
                // the screen mirror each other, so the motion looks the same from
                // either seat instead of one side swinging backhanded.
                float rs = (uy < 0.0f) ? 1.0f : -1.0f;

                // How far it winds BACK (a fraction of a card height — "slightly
                // out of the zone", independent of how far the target is) and how
                // far it drives IN (a fraction of the actual gap, so it buries
                // itself in the defender without overshooting past them).
                const float kBackPx  = 0.34f;   // × card height
                // (A direct attack has no body to stop it: it goes all the way in.)
                const float kReach   = (have_t || !settings::CardAnimOn(settings::CardAnim::DirectAttack)) ? 0.62f : 0.88f;   // × distance to target
                const float kRollBk  = 0.20f;   // rad, leaning back while loading
                const float kRollFw  = 0.32f;   // rad, at full extension
                const float kSwayBk  = 0.24f;   // × card width, cocked to one side
                const float kSwayFw  = -0.07f;  // × card width, follow-through

                // The pose at any point on the timeline, factored out so the motion
                // smear below can sample it a few frames in the past without
                // duplicating (and drifting from) the timing.
                //
                // Two clocks, because the beats are pinned to the battle and not to
                // one ramp: `lk` is 0..1 through the wind-back (which then HOLDS at
                // 1 for as long as the core takes), and `sk` is <0 until the battle
                // steps forward, then 0..1 through strike → hold → home. The smear
                // only ever samples the strike clock, so `lk` is passed straight
                // through from the live value.
                //
                // The names are `lk`/`sk` rather than the obvious `ld`/`st` because
                // `st` is the enclosing duel::State reference in RenderField, and
                // shadowing it here is an MSVC C4456 warning.
                //
                // The rise FLOOR matters: when this card was already floating from
                // the attack pick, the swing must not re-rise it from flat — 0.5
                // reproduces the pick-lift's 6% grow exactly (see the scale below),
                // so the hand-off is invisible. An opponent's attack has no prior
                // lift and rises from 0 as before.
                float rise0 = atk_swing_pre_ ? 0.5f : 0.0f;
                // poseAt writes the UNSIDED pose; the two handed terms — the
                // lateral sway and the in-plane roll — are scaled by swing_side on
                // the way out. Both, because between them they are what makes a
                // strike read as coming from a side: sway is the lateral
                // displacement, roll is the twist that goes with it. At
                // swing_side == 0 the card winds straight back along the strike
                // axis and drives straight down it, which is the centre zone's
                // "straight back to front".
                auto poseAt = [&](float lk, float sk, float& off, float& roll,
                                  float& sway, float& rise) {
                    if (lk < 0.0f) lk = 0.0f;
                    if (lk > 1.0f) lk = 1.0f;
                    if (sk > 1.0f) sk = 1.0f;
                    auto eOut = [](float x){ return 1.0f - (1.0f - x) * (1.0f - x); };
                    auto eIn  = [](float x){ return x * x * x; };
                    float back = -kBackPx * ah, reach = kReach * dist;
                    if (sk < 0.0f) {                            // load, then hold
                        float e = eOut(lk);
                        // Once fully wound the card doesn't freeze dead — it
                        // breathes a hair in and out, so a long chain window on a
                        // declared attack looks poised rather than paused.
                        float br = (lk >= 1.0f)
                                 ? 0.045f * std::sin((float)ImGui::GetTime() * 3.4f)
                                 : 0.0f;
                        off  = back * (e + br);
                        roll = -kRollBk * (e + br * 0.6f);
                        sway = kSwayBk * aw * e;
                        rise = rise0 + (1.0f - rise0) * e;
                    } else if (sk < kSwHitU) {                   // strike
                        float e = eIn(sk / kSwHitU);
                        off  = back + (reach - back) * e;
                        roll = -kRollBk + (kRollFw + kRollBk) * e;
                        sway = (kSwayBk + (kSwayFw - kSwayBk) * e) * aw;
                        rise = 1.0f;
                    } else if (sk < kSwHoldU) {                  // buried in target
                        off  = reach;
                        roll = kRollFw;
                        sway = kSwayFw * aw;
                        rise = 1.0f;
                    } else {                                     // recoil home
                        float e = eOut((sk - kSwHoldU) / (1.0f - kSwHoldU));
                        off  = reach * (1.0f - e);
                        roll = kRollFw * (1.0f - e);
                        sway = kSwayFw * aw * (1.0f - e);
                        rise = 1.0f - e;
                    }
                    roll *= swing_side;
                    sway *= swing_side;
                };

                // Build the card's four screen corners for a given pose.
                auto quadOf = [&](float off, float roll, float sway, float rise,
                                  ImVec2* out) {
                    float sc = 1.0f + 0.12f * rise;       // rises toward the viewer
                    ImVec2 lp[4];
                    if (have_q) {
                        float cx0 = (aq[0].x+aq[1].x+aq[2].x+aq[3].x) * 0.25f;
                        float cy0 = (aq[0].y+aq[1].y+aq[2].y+aq[3].y) * 0.25f;
                        for (int k = 0; k < 4; ++k)
                            lp[k] = ImVec2((aq[k].x - cx0) * sc, (aq[k].y - cy0) * sc);
                    } else {
                        float hw = aw * 0.5f * sc, hh = ah * 0.5f * sc;
                        lp[0] = ImVec2(-hw, -hh); lp[1] = ImVec2( hw, -hh);
                        lp[2] = ImVec2( hw,  hh); lp[3] = ImVec2(-hw,  hh);
                    }
                    float r = roll * rs;
                    float cr = std::cos(r), sr = std::sin(r);
                    float cx1 = ax + ux * off + qx * sway * rs;
                    float cy1 = ay + uy * off + qy * sway * rs;
                    for (int k = 0; k < 4; ++k)
                        out[k] = ImVec2(cx1 + lp[k].x * cr - lp[k].y * sr,
                                        cy1 + lp[k].x * sr + lp[k].y * cr);
                };

                int tw = 0, th = 0;
                ImTextureID atex = acode ? textures::Get(acode, &tw, &th) : (ImTextureID)0;
                bool flip = (aa.a_controller != (uint8_t)me);   // opponent's cards face away
                auto emitCard = [&](const ImVec2* p, float alpha) {
                    if (alpha <= 0.004f) return;
                    int A8 = (int)(alpha * 255.0f);
                    if (A8 > 255) A8 = 255;
                    if (!atex) {
                        dl->AddQuadFilled(p[0], p[1], p[2], p[3],
                                          theme::U32(theme::HEX_DEEP, alpha));
                        return;
                    }
                    ImVec2 u0(0,0), u1(1,0), u2(1,1), u3(0,1);
                    if (flip) { u0 = ImVec2(1,1); u1 = ImVec2(0,1);
                                u2 = ImVec2(0,0); u3 = ImVec2(1,0); }
                    dl->AddImageQuad(atex, p[0], p[1], p[2], p[3], u0, u1, u2, u3,
                                     IM_COL32(255, 255, 255, A8));
                };

                // Named swld/swst, not ld/st: `st` is RenderField's duel::State
                // reference and shadowing it is an MSVC C4456 warning.
                float swld = atk_swing_ld_, swst = atk_swing_st_;
                float off, roll, sway, rise;
                poseAt(swld, swst, off, roll, sway, rise);

                // The attacker's four screen corners for this frame. Computed here,
                // above the link-up block, so everything below it draws in the
                // right order: reticle first, then the motion smear, then the card
                // itself on top.
                ImVec2 p[4]; quadOf(off, roll, sway, rise, p);

                // ── Link-up indicator ────────────────────────────────────────
                // Which monster is being attacked: the defender wears a breathing
                // bracketed reticle, so while the attack sits declared and wound
                // back it is unmistakable WHO is being swung at — something a lone
                // lifted card never said on its own. Its matching pop-up and rim
                // embers are added by `cell`.
                //
                // There is deliberately NO tether line between the two cards. An
                // earlier revision drew one (crimson, with dashes marching toward
                // the defender) and it was removed by request — the reticle plus
                // the two burning rims already pair them without a line cutting
                // across the middle of the board.
                //
                // Only for a TARGETED battle: a direct attack has no monster to
                // link to (have_t is already false in that case), which is exactly
                // the "if a monster is being attacked" condition.
                if (have_t) {
                    // Fades IN with the wind-back and OUT as the lunge crosses the
                    // gap — once the card is physically arriving, the pointer has
                    // done its job and would only clutter the impact.
                    float lnk = (swst < 0.0f) ? swld
                                              : 1.0f - (swst / kSwHitU);
                    if (lnk > 1.0f) lnk = 1.0f;
                    if (lnk > 0.01f) {
                        float now = (float)ImGui::GetTime();

                        // The defender's own shape, so the reticle sits on the 3D
                        // plane instead of being a flat rect over a tilted card.
                        // Same nearest-logged-zone lookup the attacker uses.
                        float bw = cw, bh = ch;
                        ImVec2 bq[4];
                        bool have_bq = false;
                        if (persp3d && g_zn > 0) {
                            int bi = -1; float best = 1e30f;
                            for (int zi = 0; zi < g_zn; ++zi) {
                                float ddx = g_zc[zi].x - bx, ddy = g_zc[zi].y - by;
                                float d2 = ddx*ddx + ddy*ddy;
                                if (d2 < best) { best = d2; bi = zi; }
                            }
                            if (bi >= 0) {
                                bw = g_zs[bi].x; bh = g_zs[bi].y;
                                for (int k = 0; k < 4; ++k) bq[k] = g_zq[bi][k];
                                have_bq = true;
                            }
                        }
                        if (!have_bq) {
                            bq[0] = ImVec2(bx - bw*0.5f, by - bh*0.5f);
                            bq[1] = ImVec2(bx + bw*0.5f, by - bh*0.5f);
                            bq[2] = ImVec2(bx + bw*0.5f, by + bh*0.5f);
                            bq[3] = ImVec2(bx - bw*0.5f, by + bh*0.5f);
                        }
                        // Match the pop-up `cell` gives the defender (6% grow, 5%
                        // rise) and then some, so the reticle frames the raised
                        // card instead of cutting across its face.
                        ImVec2 rq[4];
                        {
                            float rcx = (bq[0].x + bq[1].x + bq[2].x + bq[3].x) * 0.25f;
                            float rcy = (bq[0].y + bq[1].y + bq[2].y + bq[3].y) * 0.25f;
                            float ncy = rcy - bh * 0.05f;
                            for (int k = 0; k < 4; ++k)
                                rq[k] = ImVec2(rcx + (bq[k].x - rcx) * 1.16f,
                                               ncy + (bq[k].y - rcy) * 1.16f);
                        }

                        // Reticle on the defender: a breathing full outline plus
                        // four corner brackets, both drawn along the card's real
                        // edges so they tilt with it in 3D.
                        float rp = 0.5f + 0.5f * std::sin(now * 5.4f);
                        dl->AddQuad(rq[0], rq[1], rq[2], rq[3],
                                    theme::U32(theme::HEX_CRIMSON_GLOW,
                                               (0.20f + 0.18f * rp) * lnk),
                                    S(1.8f));
                        for (int k = 0; k < 4; ++k) {
                            const ImVec2& C = rq[k];
                            const ImVec2& N = rq[(k + 1) & 3];
                            const ImVec2& P = rq[(k + 3) & 3];
                            float bl = 0.30f;
                            dl->AddLine(C, ImVec2(C.x + (N.x - C.x)*bl,
                                                  C.y + (N.y - C.y)*bl),
                                        theme::U32(theme::HEX_CRIMSON_GLOW,
                                                   (0.70f + 0.30f * rp) * lnk),
                                        S(3.0f));
                            dl->AddLine(C, ImVec2(C.x + (P.x - C.x)*bl,
                                                  C.y + (P.y - C.y)*bl),
                                        theme::U32(theme::HEX_CRIMSON_GLOW,
                                                   (0.70f + 0.30f * rp) * lnk),
                                        S(3.0f));
                        }
                    }
                }

                // Motion smear — two faded copies trailing the strike, only while
                // the card is actually moving fast (the lunge and the first part of
                // the recoil). This is what sells it as a swing rather than a slide.
                // Sampled in STRIKE-clock units: 0.030s at the old total worked out
                // to ~0.044 of the strike half, which is what's used here so the
                // trail spacing survived the retime unchanged.
                if (swst >= 0.0f && swst < kSwHoldU + 0.20f) {
                    for (int sI = 1; sI <= 2; ++sI) {
                        float lu = swst - 0.044f * (float)sI;
                        if (lu <= 0.0f) continue;
                        float lo, lr, ls, lz;
                        poseAt(1.0f, lu, lo, lr, ls, lz);
                        ImVec2 sp[4]; quadOf(lo, lr, ls, lz, sp);
                        emitCard(sp, 0.30f / (float)sI);
                    }
                }

                // Drop shadow, then the card itself (`p` was built above, before the
                // link-up indicator, so the indicator could anchor to it). The
                // shadow offset grows with the rise so the card reads as genuinely
                // lifted off the mat.
                {
                    float sx = S(4.0f) * (0.4f + rise), sy = S(6.0f) * (0.4f + rise);
                    ImVec2 sh[4];
                    for (int k = 0; k < 4; ++k) sh[k] = ImVec2(p[k].x + sx, p[k].y + sy);
                    dl->AddQuadFilled(sh[0], sh[1], sh[2], sh[3],
                                      theme::U32(theme::HEX_BLACK, 0.34f));
                }
                emitCard(p, 1.0f);
                // Thin gold rim so the card stays legible against a busy mat.
                dl->AddQuad(p[0], p[1], p[2], p[3],
                            theme::U32(theme::HEX_GOLD, 0.30f + 0.45f * rise), S(1.8f));

                // Close-up art rides the swing. `p` is the exact quad the card was
                // just drawn on, so anchoring to it makes the art follow the whole
                // path as one piece — the wind-back, the loaded breathing hold, the
                // roll, the lunge and the recoil. No idle bob: the swing IS the
                // motion. The smear copies are deliberately skipped, so the trail
                // stays a card trail and not a doubled artwork.
                if (settings::CloseupArtsEnabled())
                    DrawCloseupOnQuad(dl, p, acode, 0.0f, 1.0f);

                // While it's wound back waiting on the battle to step, keep the
                // crimson embers from the attack pick burning on the rim — the lift
                // and the loaded hold are the same charged state, so they look the
                // same, and the card visibly stays "live" through a long chain
                // window instead of just hanging there. They cut out the instant
                // the strike begins; the motion smear takes over from there.
                if (swst < 0.0f)
                    RimEmbersQuad(dl, p, (float)ImGui::GetTime(),
                                  ((uint32_t)aa.a_controller << 20) ^
                                  ((uint32_t)(aa.a_location & 0x7F) << 12) ^ aa.a_sequence,
                                  atk_swing_ld_);

                // Impact burst at the strike point — fires the instant the lunge
                // lands. In strike-clock units, because the whole point of the
                // retime is that this lands in the DAMAGE step (see AttackStage /
                // the MSG_DAMAGE_STEP_START pace).
                //
                // This was a procedural ring-and-spokes flare (a white core, a
                // crimson bloom, an expanding gold ring and eight gold spokes)
                // drawn straight from the clock. It's now the hit_splat sheet,
                // which has real smear and dissipation the primitives couldn't
                // fake — DrawHitSplat keeps a handful of thrown sparks so the
                // burst still has motion flying out past its edge.
                //
                // `size` is the burst's HALF-extent: ah*0.70 puts it at ~1.4× the
                // attacker's card height across, a touch wider than the old
                // ring's full expansion, which the sheet's softer edges need to
                // land with the same weight.
                if (swst >= kSwHitU) {
                    // Sparks carried on through the target along the strike
                    // axis, once per strike: the splat's clock only runs
                    // forward within a strike, so a smaller value than last
                    // frame's means a new one has landed.
                    {
                        static float fx_hit_last_t = 1e9f;
                        const float fx_hit_t = (swst - kSwHitU) * kSwStrike;
                        if (fx_hit_t < fx_hit_last_t && fx_hit_t < kHitSplatDur) {
                            dfx::HitSparks(bx, by, ah * 0.70f, ux, uy);
                            g_strike = LastStrike{ bx, by, ax, ay, (int)(aa.a_controller & 1), ImGui::GetTime() };
                            // Straight into the player: the board takes it, harder
                            // for a stronger attacker (4000 and up is the most).
                            if (!have_t && settings::CardAnimOn(settings::CardAnim::DirectAttack)) {
                                const CardInst* ac = aa.a_sequence < 5  ? &apl.monster[aa.a_sequence]
                                                   : aa.a_sequence <= 6 ? &apl.extra_mon[aa.a_sequence - 5] : nullptr;
                                const float atk = ac && ac->cur_atk > 0 ? (float)ac->cur_atk : 1000.0f;
                                dfx::Jolt(S(2.5f) + S(8.5f) * std::min(1.0f, atk / 4000.0f), ux, uy);
                            }
                        }
                        fx_hit_last_t = fx_hit_t;
                    }
                    DrawHitSplat(dl, bx, by, ah * 0.70f,
                                 (swst - kSwHitU) * kSwStrike,
                                 ((uint32_t)aa.a_controller << 20) ^
                                 ((uint32_t)(aa.a_location & 0x7F) << 12) ^ aa.a_sequence);
                }
            }
        }
    }

    // (Disabled field zones — MSG_FIELD_DISABLED — are drawn sealed with the
    // rest of the zone FX in RenderField, lying in the zone's own plane.)

    // ── Persistent targeting arrows (MSG_CARD_TARGET) ────────────────────────
    // A pulsing gold arrow from each source card to the card it targets, kept up
    // until MSG_CANCEL_TARGET clears the pair.
    {
        const auto& tgs = engine::CardTargets();
        if (!tgs.empty()) {
            auto zc = [&](uint8_t con, uint8_t loc, uint32_t seq,
                          float& ox, float& oy) -> bool {
                int p = con & 1;
                if ((loc & 0x7F) == 0x04) {
                    if (seq < 5)       { ox = mon_cx_[p][seq];   oy = mon_cy_[p][seq]; }
                    // Shared EMZ: physical order, opponent mirrored (see zone_src).
                    else if (seq <= 6) { int ph = (p == me) ? (int)(seq - 5) : (1 - (int)(seq - 5));
                                         ox = emz_cx_[0][ph]; oy = emz_cy_[0][ph]; }
                    else return false;
                } else if ((loc & 0x7F) == 0x08) {
                    if (seq < 5) { ox = spell_cx_[p][seq]; oy = spell_cy_[p][seq]; }
                    else return false;
                } else return false;
                return ox != 0.0f || oy != 0.0f;
            };
            float t = (float)ImGui::GetTime();
            float pulse = 0.5f + 0.5f * std::sin(t * 3.0f);
            for (const auto& tp : tgs) {
                float ax, ay, bx, by;
                if (!zc(tp.c1, tp.l1, tp.s1, ax, ay)) continue;
                if (!zc(tp.c2, tp.l2, tp.s2, bx, by)) continue;
                ImU32 col = theme::U32(theme::HEX_GOLD, 0.55f + 0.35f*pulse);
                dl->AddLine(ImVec2(ax,ay), ImVec2(bx,by), theme::U32(theme::HEX_BLACK,0.45f), S(4.5f));
                dl->AddLine(ImVec2(ax,ay), ImVec2(bx,by), col, S(2.2f));
                float dx = bx-ax, dy = by-ay; float L = std::sqrt(dx*dx+dy*dy);
                if (L > 1.0f) {
                    dx/=L; dy/=L;
                    float hl = S(12.f), hw = S(6.5f);
                    ImVec2 base(bx - dx*hl, by - dy*hl);
                    ImVec2 pL(base.x - dy*hw, base.y + dx*hw);
                    ImVec2 pR(base.x + dy*hw, base.y - dx*hw);
                    dl->AddTriangleFilled(ImVec2(bx,by), pL, pR, col);
                }
                // Gold marker at the SOURCE. Uses the target.png disc when present
                // (EdoPro's marker art) and falls back to a plain dot, so a missing
                // asset degrades rather than leaving the line's origin unmarked.
                int iw = 0, ih = 0;
                ImTextureID tic = textures::GetUI("target", &iw, &ih);
                float ir = S(9.0f);
                if (tic) dl->AddImage(tic, ImVec2(ax-ir, ay-ir), ImVec2(ax+ir, ay+ir),
                                      ImVec2(0,0), ImVec2(1,1),
                                      IM_COL32(255,255,255,(int)(180 + 60*pulse)));
                else     dl->AddCircleFilled(ImVec2(ax,ay), S(3.5f), col, 12);
            }
        }
    }

    // ── Equip links ──────────────────────────────────────────────────────────
    // A line from each equip card to the monster it's attached to. The core has
    // always announced these (MSG_EQUIP) but nothing drew them, so an Equip Spell
    // or a Call of the Haunted sat in its zone with no visible tie to the monster
    // it was holding — the one relationship on the board you most need to see,
    // because destroying the spell kills the monster.
    //
    // Deliberately distinct from the gold TARGET arrow above: a steady (non-pulsing)
    // line with the equip.png disc at BOTH ends and no arrowhead. An equip is a
    // standing attachment, not an act of targeting, and it should not read as one.
    {
        const auto& eqs = engine::EquipLinks();
        if (!eqs.empty()) {
            auto zc = [&](uint8_t con, uint8_t loc, uint32_t seq,
                          float& ox, float& oy) -> bool {
                int p = con & 1;
                if ((loc & 0x7F) == 0x04) {
                    if (seq < 5)       { ox = mon_cx_[p][seq];   oy = mon_cy_[p][seq]; }
                    // Shared EMZ: physical order, opponent mirrored (see zone_src).
                    else if (seq <= 6) { int ph = (p == me) ? (int)(seq - 5) : (1 - (int)(seq - 5));
                                         ox = emz_cx_[0][ph]; oy = emz_cy_[0][ph]; }
                    else return false;
                } else if ((loc & 0x7F) == 0x08) {
                    if (seq < 5) { ox = spell_cx_[p][seq]; oy = spell_cy_[p][seq]; }
                    else return false;
                } else return false;
                return ox != 0.0f || oy != 0.0f;
            };
            int iw = 0, ih = 0;
            ImTextureID eic = textures::GetUI("equip", &iw, &ih);
            float ir = S(9.0f);
            for (const auto& ep : eqs) {
                float ax, ay, bx, by;
                if (!zc(ep.c1, ep.l1, ep.s1, ax, ay)) continue;   // equip card
                if (!zc(ep.c2, ep.l2, ep.s2, bx, by)) continue;   // the monster
                // NO connecting line. A badge on each card says "these two are
                // linked" quietly; a beam across the board shouts it, and with
                // several equips out the field turns into a cat's cradle. The
                // relationship is shown on demand instead: hovering either card
                // RAISES both (see eq_raise_ in cell()).
                ImU32 col = theme::U32(0x8FD8FF, 0.85f);
                // 30% more transparent than full.
                const ImU32 icon_tint = IM_COL32(255, 255, 255, 178);
                if (eic) {
                    dl->AddImage(eic, ImVec2(ax-ir, ay-ir), ImVec2(ax+ir, ay+ir),
                                 ImVec2(0,0), ImVec2(1,1), icon_tint);
                    dl->AddImage(eic, ImVec2(bx-ir, by-ir), ImVec2(bx+ir, by+ir),
                                 ImVec2(0,0), ImVec2(1,1), icon_tint);
                } else {
                    dl->AddCircleFilled(ImVec2(ax,ay), S(3.5f), col, 12);
                    dl->AddCircleFilled(ImVec2(bx,by), S(3.5f), col, 12);
                }
            }
        }
    }
}

// The battle log, player-restriction hints, chain toggles and the card info
// panel (with its effect-spotlight tracking and fuzzy text search) all moved
// to screen_duel_hud.cpp.

// ── Out-of-band duel control lines ───────────────────────────────────────────
//
// The relay carries board traffic ("M", "R", "Q"). This is for the lines that
// are ABOUT the duel rather than in it — today just "FF <name>", a forfeit.
//
// A file-static pending flag rather than a member, because the SAME line has to
// be handled by four pumps and one of them (PumpLanWhileHidden) is a free
// function with no screen and no App to navigate with. Leaving is a decision for
// the frame that can draw, so the pumps only record it.

// ── The room's "X" lines, while the duel screen holds the link ──────────────
//
// Capability, shared avatars and the one-click rematch travel as lines starting
// "X" (see the block above ScreenLAN::OnEnter in screen_lan.cpp, where these
// are defined). The duel screen is the one reading the link from START to the
// result screen, so its pumps hand every line to SideLine first — otherwise a
// rematch request, or the tail of an avatar still in flight when the duel
// began, would be read here and dropped.
//
// Declared here rather than in all_screens.hpp only to keep that shared header
// out of a change two helpers were making at once; they belong beside the
// other mplobby declarations there.
namespace mplobby {
bool        SideLine(int from_slot, const std::string& line);
int         RematchState();       // 0 legacy, 1 idle, 2 waiting, 3 asked of us, 4 go, 5 peer left
const char* RematchPeerName();
bool        RematchIsTeam();      // a four-player (tag) rematch vote
bool        IsDuelPlayerSlot(int slot);   // host: this guest slot holds a seat
bool        DuelPlayersConnected();       // host: any seated guest still here
int         RematchVotes();       // ...how many have asked, us included
void        RematchRequest();
void        RematchCancel();
bool        RematchTakeGo();
}

namespace {
// ── The duel's inbox ────────────────────────────────────────────────────────
//
// ONE struct, and that is the whole point of it being one.
//
// These nine values were nine separate file-statics, and every path that ends a
// duel had to sweep them by hand. Three paths did, with three different lists:
// LeaveDuelNow was missing `remote_ffd_seat` outright, so a concession arriving
// on the frame a player quit would have followed them into the next duel. That
// is the same class of bug as rounds 236, 241 and 242 — state cleaned up by
// whichever action happens to be leaving, lists that drift, and a new exit path
// inheriting whatever its author remembered.
//
// Clear() is `*this = Inbox{}` deliberately. Not a list of assignments that
// could fall behind the fields, but a whole-object reset: a tenth value added
// here is swept by every existing caller the moment it is declared, with no
// maintenance anywhere. The only thing a future reader has to get right is
// putting the field IN here.
//
// Written by four pumps, one of which (PumpLanWhileHidden) is a free function
// with no screen and no App to navigate with. Leaving is a decision for the
// frame that can draw, so the pumps only ever record; RenderForfeitConfirm is
// the single place that drains this into a verdict.
struct Inbox {
    // "FF <name>" — the whole match, from whoever sent it.
    bool remote_ff      = false;
    char remote_ff_who[40] = "";
    // "FFT <team> <name>" — a forfeit in a TAG duel. The team says which side
    // just lost, which a name alone cannot (it may be our own partner's).
    int  remote_ff_team = -1;
    // "FFD <core_seat> <name>" — this DUEL only, best-of-3. The seat matters
    // because a score is kept per side and two names cannot tell sides apart,
    // which is also why the name itself is parsed and dropped rather than stored.
    int  remote_ffd_seat = -1;
    // The turn clock, host->guest only. The host runs the only rules core, so it
    // is the only side that can say whose prompt is genuinely pending; a guest
    // counts down locally for smoothness and is corrected by CLK a few times a
    // second.
    bool  clk_have    = false;          // a CLK arrived since the last frame
    float clk_left[2] = { 0.0f, 0.0f }; // seconds, by CORE seat
    int   timeout_seat = -1;            // a seat ran out; -1 = nobody
    // The transport stopped answering. Held for a beat before it is believed —
    // see the note at the liveness check.
    bool  link_lost = false;
    float link_down = 0.0f;

    void Clear() { *this = Inbox{}; }
};
Inbox g_in;

// ── A duel that ended WITHOUT the core saying so ────────────────────────────
//
// A forfeit, a concession or a clock running out ends the duel on the table,
// but the core knows nothing about it: engine::DuelEnd() stays clear, and a
// host that kept calling Process() would keep running the rules and relaying
// prompts to a player who has already left the board for the result screen.
// So the moment one of those lines is sent or read, this duel (by epoch) is
// marked, and every pump stops feeding and driving the engine for it. The room
// lines (X...) and the control lines themselves still go through — a rematch is
// asked for on the result screen. Keyed on the epoch so the next duel, a
// rematch and a Restart are all untouched without anyone having to clear it.
uint64_t g_stop_epoch = ~0ull;
bool DuelStopped()      { return g_stop_epoch == engine::DuelEpoch(); }
void StopDrivingDuel()  { g_stop_epoch = engine::DuelEpoch(); }

// ── Scoring a finished duel ─────────────────────────────────────────────────
//
// `loser_core` is the CORE seat that lost. Everything the match keeps is by
// LOBBY side, and the two numberings differ whenever the going-first side
// changes — which in a best-of-3 is exactly what the order pick between duels
// does. mplobby::Match().core0 is the bridge, recorded at launch.
//
// Returns true when the MATCH is over too (or was never a match at all), so the
// caller knows whether to hand over to the next duel or to end here.
// `authoritative` says whether this result is the HOST's word or our own guess.
// A client's own concession is a guess until the host confirms it — see
// mplobby::MatchRecordWin for the race that makes the distinction matter.
bool ScoreFinishedDuel(int loser_core, bool authoritative) {
    const mplobby::MatchInfo& m = mplobby::Match();
    if (!m.live) return true;                         // no match layer: this is the end
    const int loser_side  = (loser_core == 0) ? m.core0 : (1 - m.core0);
    const int winner_side = 1 - loser_side;
    // MatchRecordWin says whether it actually counted. It refuses a duel it has
    // already scored, which is what stops the SAME duel being reported twice on
    // one machine — the echoed concession, or a clock expiring on the frame a
    // player concedes (the two calls above are consecutive `if`s and both can
    // fire in one frame). See the guard's note in screen_lan.cpp.
    //
    // A refused call still has to ANSWER, and the answer has to be the one the
    // first call gave, or the player is told something different the second time
    // — which is exactly the bug: the score had not moved, but the verdict had.
    // Nothing about the match has changed since, so re-reading MatchWinner()
    // reproduces it exactly, and the handover below is already set.
    if (!mplobby::MatchRecordWin(winner_side, authoritative))
        return mplobby::MatchWinner() >= 0;
    if (mplobby::MatchWinner() >= 0) return true;     // somebody clinched it
    // Still live. Aimer: "goes to duel 2 after saying duel 1 to the winner, then
    // the loser gets to pick if they want to go first or second". The waiting
    // room runs both of those; all this has to do is say who and hand over.
    mplobby::SetNextDuel(winner_side, loser_side, m.duel_no);
    return false;
}

// ── The link simply went ────────────────────────────────────────────────────
//
// Held for a beat before it is believed. A duel is not ended on one frame of a
// transport looking unhappy — a room roster can be mid-update, a relay can be
// between packets — but a link that has been down for a second and a half is
// down. Seconds, not frames, so it reads the same at 30 Hz and at 240.
//
// The two values themselves live on Inbox above, with everything else a pump
// records for the drawing frame to act on.

// Returns true when the line was a control line and must not reach the core.
//
// `from_guest` is the host's case: a guest's forfeit arrives at the host alone,
// because that is the only connection it has. Every OTHER guest and the host's
// own screen still need to hear about it, so the host relays it onward. Without
// that, a four-player room loses one player and the other two keep dueling
// against a seat that is gone.
bool HandleDuelControlLine(const std::string& line, bool from_guest) {
    // ── CLK <seat0_seconds> <seat1_seconds> ─────────────────────────────────
    // The host's clock, whole, a few times a second. NOT relayed onward when it
    // arrives from a guest: guests are pure consumers of the clock and a guest
    // that somehow sent one has no authority to be believed, let alone repeated.
    if (line.rfind("CLK ", 0) == 0) {
        if (!from_guest) {
            float a = 0.0f, b = 0.0f;
            if (std::sscanf(line.c_str() + 4, "%f %f", &a, &b) == 2) {
                g_in.clk_left[0] = (a > 0.0f) ? a : 0.0f;
                g_in.clk_left[1] = (b > 0.0f) ? b : 0.0f;
                g_in.clk_have    = true;
            }
        }
        return true;
    }
    // ── CLKOUT <seat> ───────────────────────────────────────────────────────
    // That seat's clock reached zero and the duel is over. The HOST decides this
    // and nobody else, for the same reason it owns the countdown — two clients
    // deciding independently is two clients that can disagree about who lost.
    if (line.rfind("CLKOUT ", 0) == 0) {
        if (!from_guest) {
            const int seat = std::atoi(line.c_str() + 7);
            g_in.timeout_seat = (seat == 0 || seat == 1) ? seat : 0;
            StopDrivingDuel();
        }
        return true;
    }
    // ── CHM <core_seat> <mode> ──────────────────────────────────────────────
    // "This is the chain mode I am on." A guest's line, and the host is the only
    // reader — it decides from this whether to stop on that seat's empty chain
    // windows instead of answering them itself. See engine::SetPeerChainMode for
    // why being a second out of date is harmless in both directions.
    //
    // Deliberately NOT relayed onward. No other client has a use for it: only
    // the machine running the core chooses what to do with a window.
    //
    // Two players share a core seat in a tag duel, which is why the line carries
    // the duelist index: the host keeps both answers and reads the one belonging
    // to whoever is currently IN PLAY for that seat. The benched partner's
    // setting is stored and ignored until a tag swap makes them the active
    // duelist, at which point it takes over with no new message needed.
    if (line.rfind("CHM ", 0) == 0) {
        int seat = -1, mode = -1, duelist = 0;
        // Two fields or three. A peer that predates the duelist index still
        // parses as duelist 0, which is what every 1v1 client is anyway.
        if (std::sscanf(line.c_str() + 4, "%d %d %d", &seat, &mode, &duelist) >= 2)
            engine::SetPeerChainMode(seat, duelist, mode);
        return true;
    }
    // ── FFD <core_seat> <name> ──────────────────────────────────────────────
    // "I concede this DUEL." The match carries on if it is still live, which is
    // the whole difference from FF — and why it needs a seat where FF only ever
    // needed a name: a score is kept per side, and two names do not tell the
    // engine which side is which.
    //
    // Tested BEFORE "FF", because rfind("FF", 0) would never match it but the
    // next reader should not have to work that out.
    if (line.rfind("FFD ", 0) == 0) {
        int seat = -1; char who[40] = {0};
        if (std::sscanf(line.c_str() + 4, "%d %39[^\n]", &seat, who) >= 1 &&
            (seat == 0 || seat == 1)) {
            // The NAME is parsed and thrown away, on purpose. The concession
            // notice says "You conceded the duel" / "Opponent conceded the duel"
            // — deliberately, because two players in a room routinely share a
            // nickname (round 235's "Aimer 0 - 1 Aimer") and a name is the one
            // thing that cannot tell them apart. It stays in the WIRE format so
            // an older or newer peer still parses, and it stops here.
            (void)who;
            // ONE result per duel leaves this room, and it is the HOST's.
            //
            // Both players can concede inside a round trip. The host acts on the
            // first one it sees and relays exactly that; a second would otherwise
            // go out behind it and flip everyone back. `from_guest` is precisely
            // "we are the multi-host reading a guest's line" — the pump passes it
            // true only there — so it is also the test for which side of this
            // decision we are on.
            //
            // A GUEST takes the line unconditionally, and that is the half that
            // must not be gated: by the time the host's answer arrives the guest
            // has usually scored its own concession provisionally, so a
            // "we already have one" check here would drop the very message that
            // exists to correct it.
            if (from_guest) {
                const bool already = (g_in.remote_ffd_seat >= 0) ||
                                     mplobby::MatchDuelScored();
                if (!already) {
                    g_in.remote_ffd_seat = seat;
                    if (net::lan::IsMultiHost()) net::lan::Broadcast(line);
                }
            } else {
                g_in.remote_ffd_seat = seat;
            }
            StopDrivingDuel();              // conceded: nothing more is played
        }
        return true;
    }
    // ── FFT <team> <name> ───────────────────────────────────────────────────
    // A tag-duel forfeit. Tested before "FF", which it also starts with.
    if (line.rfind("FFT ", 0) == 0) {
        int team = -1; char who[40] = {0};
        if (std::sscanf(line.c_str() + 4, "%d %39[^\n]", &team, who) >= 1 && (team == 0 || team == 1)) {
            std::snprintf(g_in.remote_ff_who, sizeof(g_in.remote_ff_who), "%s",
                          who[0] ? who : "A player");
            g_in.remote_ff_team = team;
            g_in.remote_ff = true;
            StopDrivingDuel();
            if (from_guest && net::lan::IsMultiHost()) net::lan::Broadcast(line);
        }
        return true;
    }
    if (line.rfind("FF", 0) != 0) return false;
    const char* who = (line.size() > 3) ? line.c_str() + 3 : "";
    std::snprintf(g_in.remote_ff_who, sizeof(g_in.remote_ff_who), "%s",
                  (who && *who) ? who : "Your opponent");
    g_in.remote_ff = true;
    // Here, in the pump, not on the frame that draws the result: a minimised
    // host reads this line too, and must stop running the rules for a player
    // who is gone without waiting to be restored.
    StopDrivingDuel();
    if (from_guest && net::lan::IsMultiHost()) net::lan::Broadcast(line);
    return true;
}
} // namespace

// ── Tearing the duel down and leaving ────────────────────────────────────────
// Extracted so the Test Duel's immediate Exit and the real duel's confirmed
// Forfeit cannot drift apart. The LAN teardown is the part that matters: leaving
// a net duel without dropping the role and stopping the socket leaves the client
// believing it is still in a duel, and the next screen inherits it.
void ScreenDuel::LeaveDuel(App& app, bool announce) {
    // Through App::RequestTransition, NOT a synchronous GoTo. This is called
    // from RenderSidebar and RenderForfeitConfirm — a third of the way through
    // Render() — and GoTo runs OnExit() in place. The rest of that same frame
    // then ran against a screen that had just been torn down: OnExit had reset
    // cutin_preloaded_ and fx_sheets_preloaded_, the engine was idle, and the
    // preload block near the bottom of Render() re-queued the sheets the dead
    // board still needed. They decoded on the worker threads AFTER the duel was
    // gone, left resident under the deck editor and the menu, and never freed —
    // the OnExit that frees them had already run. The same decodes also crowded
    // the queue the deck editor's card art and the menu's logo were waiting in,
    // which is the "? for a couple of seconds" Aimer saw.
    //
    // The curtain's action runs from UpdateTransition, between frames, so no
    // duel code can run after OnExit. The forfeit paths already fold their
    // flags into this; a second click while the curtain is closing is dropped
    // by RequestTransition, as on every other screen. (Round 211.)
    // BOTH flags. The comment above says "do not draw it under the curtain", and
    // clearing only forfeit_ask_ did not achieve that for the notice: when the
    // OPPONENT forfeits, it is forfeit_notice_ that is up, its Leave button calls
    // this, and RenderForfeitConfirm's `!forfeit_ask_ && !forfeit_notice_` test
    // then kept re-drawing "<name> forfeited" over the closing screen — with
    // InputModalUp() still blocking the board — for every frame of the fade.
    // Round 223.
    // Lower the prompt so it is not drawn under the closing curtain. Deliberately
    // NOT the full teardown — that belongs to LeaveDuelNow, which this queues —
    // but named rather than written out, so there is no bare pair of assignments
    // here to drift from ClearEndNotice.
    HideEndNotice();
    App* papp = &app;
    app.RequestTransition([this, papp, announce] { LeaveDuelNow(*papp, announce); });
}

// ── The end-of-duel verdict, reset ──────────────────────────────────────────
//
// The ONE place this group is cleared. See its banner in all_screens.hpp for why
// there is only one: it was three lists in three functions, they drifted, and a
// flag one of them did not know about put a phantom "<name> forfeited" in front
// of both players at the start of duel two.
// The engine's result and our consume-latch for it are one fact, so they are let
// go of in one place. See duel_end_shown_ in all_screens.hpp.
void ScreenDuel::ForgetDuelResult() {
    engine::ClearDuelEnd();
    duel_end_shown_ = false;
}

// Take the prompt off the screen, keeping what it said. The one thing a caller
// is allowed to do to this group without resetting it.
void ScreenDuel::HideEndNotice() {
    FinReset();
    forfeit_ask_    = false;
    forfeit_notice_ = false;
}

void ScreenDuel::ClearEndNotice() {
    HideEndNotice();
    verdict_.Clear();
}

// ── Everything a duel lets go of, however it ends ───────────────────────────
//
// There are exactly two ways out of a duel — ToNextDuel and LeaveDuelNow — and
// they differ only in where they go and what they tell the room. Everything they
// DROP is identical, so it lives here rather than being written out twice and
// drifting a third time.
//
// The inbox goes with it, and that is not optional: a concession or a clock
// expiry that lands on the same frame the player leaves must not be waiting for
// them in the next duel. LeaveDuelNow already swept most of it by hand and was
// missing remote_ffd_seat; ToNextDuel had no sweep at all until round 239.
//
// NOT engine::ClearDuelEnd(). That latch is what keeps Process() off a core that
// has already named a winner, and this core does not stop on its own — clearing
// it here would have the finished duel pick its battle step back up and relay
// it (round 241). OnEnter owns that one, because a new duel is the only moment
// it is safe to let go of.
void ScreenDuel::EndOfDuelTeardown() {
    ClearEndNotice();
    g_in.Clear();
    ResetBattleLog();
}

// ── The duel ended, the match did not ───────────────────────────────────────
//
// Back to the waiting room with the connection UNTOUCHED — no FF, no
// SetNetRole(0), no lan::Stop(). This is not leaving; it is the gap between
// duel one and duel two, and everything the next duel needs (the roster, the
// decks, the ready flags, the socket) has to survive it.
//
// Behind a curtain for the same reason LeaveDuel is: this is called from the
// overlay pass, a third of the way through Render, and GoTo runs OnExit in
// place. See LeaveDuel's note.
void ScreenDuel::ToNextDuel(App& app) {
    // Everything a duel drops, dropped once. The list itself is in
    // EndOfDuelTeardown, shared with LeaveDuelNow so the two cannot disagree
    // about it — which they did, in three different ways, for three rounds.
    EndOfDuelTeardown();
    // This duel's recording is closed here. It stays on disk as LastDuel until
    // the next duel begins; with Always save on (and unless it was already
    // saved from the result screen) it is also copied under an auto name.
    replay::DuelLeft();
    engine::SetLanGuestPlaceholder(false);
    App* papp = &app;
    app.RequestTransition([papp] { papp->GoTo(mplobby::LobbyScreen()); });
}

void ScreenDuel::LeaveDuelNow(App& app, bool announce) {
    duel::State& st = duel::Current();
    // The same teardown ToNextDuel runs, from the same list.
    //
    // This used to be written out here by hand, and the copy had gone stale:
    // verdict_.ffd_seat, verdict_.match_continues and the inbox's remote_ffd_seat were all
    // missing from it, so a concession landing on the frame a player quit would
    // have followed them into whatever they played next. That is not a bug this
    // needed to have — it is one list, and now there is one list.
    EndOfDuelTeardown();
    // Whatever was being recorded ends here: the file is closed and stays on
    // disk as LastDuel / LastTestHand until the next duel of its kind. With
    // Always save on it is also copied under an auto name — which is what
    // covers a duel left mid-way, with no result screen to save from.
    replay::DuelLeft();
    // A replay was a guest mirror with no room behind it: hand the engine back
    // and return to the menu the browser was opened from. Nothing below applies
    // — there is no match to clear, nobody to tell and no socket to close.
    if (replay::Playing()) {
        replay::StopPlayback();
        st.active_test = false;
        app.GoTo(Screen::MainMenu);
        return;
    }
    mplobby::MatchClear();                         // and the match it belonged to
    const bool was_net = (engine::GetNetRole() != 0);   // Host or Guest = LAN duel
    st.active_test = false;
    // The core goes with the duel. engine::DuelActive() is read as "a duel is
    // on" — Settings locks the repository and database switches and Delete on
    // it while the duel's cards are in use — and nothing else ever freed it on
    // the way out: after the first Test Hand or duel of a session every one of
    // those controls stayed disabled in the menus, silently. Aimer: "i cant toggle
    // off the repos/cdbs, and cant click the x button". The recording above is
    // already closed; nothing below touches the core (a replay never had one).
    engine::EndDuel();
    if (was_net) {
        // TELL THE ROOM FIRST, then tear down.
        //
        // Order is the whole trick. lan::Stop() closes the sockets, so a "FF"
        // written after it goes into a socket that is already gone and the other
        // players sit in a duel nobody is playing until their connection times
        // out — which is the "forfeit doesn't work" half of what Aimer saw.
        //
        // HostSend broadcasts from a host and writes to the host from a guest,
        // so one call is correct on both sides (net/lan.hpp). A guest's line
        // reaches only the host; relaying it onward to the other guests is the
        // host's job, and it does that where the line is received.
        if (announce) {
            std::string ff = "FF ";
            ff += ui::host_dialog::SavedNickname();
            net::lan::HostSend(ff);
        }
        engine::SetNetRole(0);
        // Leave the ROOM, not the SERVER.
        //
        // Stop() closes the relay socket outright, so a player whose match had
        // just ended arrived at the browser with no connection to the Kaidan
        // server at all and a room that had died by disconnect rather than by
        // leaving. Aimer: "after a game ends from the match over, the room should
        // close and players should go back to the multiplayer server."
        //
        // RelayLeave is the call that means exactly that: it says #LEAVE (so a
        // HOST's room is closed properly and its guests are told why, instead of
        // timing out), keeps the server connection, and asks for a fresh listing
        // — which is the browser we are about to show. This is the same choice
        // ScreenLAN::LeaveRoom already makes; the two had drifted, and this side
        // was the one still closing the whole connection.
        //
        // LAN, and a direct multiplayer room with no relay, still Stop(): there
        // the room and the connection are the same thing.
        if (mplobby::IsOnline() && net::lan::IsRelay()) net::lan::RelayLeave();
        else                                            net::lan::Stop();
        // Back to the BROWSER for the mode this duel came from: the Kaidan server
        // list online, the LAN search page on a local network.
        //
        // The LAN half used to be Screen::MainMenu, on the reasoning that "a LAN
        // duel has no browser to go back to". It has: the LAN screen shows its
        // search half whenever no room is live, and the lan::Stop() two lines up
        // is precisely what makes that true. So the player was being walked back
        // past the page they wanted, every time. Aimer: "it should exit to the LAN
        // search page if you dueled in lan."
        //
        // The mapping itself lives in mplobby::BrowserScreen(), next to the
        // record of which room the duel came from, rather than as a ternary here
        // that a third mode would have to remember to come and edit.
        app.GoTo(mplobby::BrowserScreen());
    } else {
        app.GoTo(Screen::DeckEditor);
    }
}

// ── "Forfeit the Duel?" / "<name> forfeited" ────────────────────────────────
//
// A real duel's Exit is a concession, so it asks. PAINTED on the foreground list
// because it has to sit above every overlay the board may already have open — a
// card menu, a pile browser, a chain prompt — and InputModalUp() already reports
// it so none of those can be clicked through it.
//
// THE ITEMS, HOWEVER, NEED A WINDOW, and that is the bug this fixes.
//
// This function is called from the overlay pass AFTER the board's last End(),
// so there was no window current when it submitted its InvisibleButtons. ImGui
// does not drop those: it opens its implicit fallback "Debug" window and puts
// them there — which is the debug panel Aimer saw in the top-left corner. That
// window is small and at the origin, so every button placed at real screen
// coordinates landed outside its clip rect and was never hoverable. Yes and No
// were drawn perfectly and could not be clicked, because as far as ImGui was
// concerned they were off the edge of a tiny window nobody asked for.
//
// A full-screen, transparent, focused window fixes both symptoms at once: the
// Debug window is never opened, and every item is inside a clip rect that covers
// the screen. The painting still goes to the foreground list, so the layering is
// exactly as it was.

// ── The result screen's own clock, and the record's guard ───────────────────
//
// File-static rather than members: nothing outside RenderForfeitConfirm reads
// them, and all_screens.hpp is shared.
//
// g_res_t is how long the result has been on screen. It drives the title's
// ease-in AND gates the buttons: the mouse press or Escape that ended the duel
// (a last attack, a chain answer) is still in the air on the frame the result
// appears, and a result that could be dismissed by it would be a result nobody
// read. Nothing is clickable until the title has landed.
//
// g_rec_epoch is "this duel has already been written to the profile". A duel is
// REPORTED more than once — the echoed concession, a clock expiring on the frame
// a player concedes; see g_scored_duel in screen_lan.cpp for the full story —
// and the verdict can be replaced after the fact (an FF over an FFD). The record
// has no undo, so it is keyed on the duel's identity and written exactly once.
// engine::DuelEpoch() bumps in StartDuel and StartGuestDuel alike, so duel two of
// a best-of-3 and a rematch are each their own duel here.
static const float kResultEase = 0.60f;        // seconds; the title's ease-in
static float    g_res_t     = 0.0f;
static uint64_t g_res_epoch = ~0ull;
static uint64_t g_rec_epoch = ~0ull;
// The outcome as it stood when the buttons went live, held from then on. The
// verdict underneath can still be rewritten after that (a clock that runs out
// on a board that is already decided, a late line from the room), and a word
// that flips from VICTORY to DEFEAT under the player's cursor — after the
// record has already been written the first way — is worse than either answer.
static bool g_res_latched = false;
static int  g_res_outcome = 2;

// ── The result screen's SAVE REPLAY row ─────────────────────────────────────
// Keyed on the duel like the clock above. The name is offered once (the auto
// name) and is the player's to edit from then on; once saved the row only says
// what it was saved as.
static uint64_t g_rsave_epoch = ~0ull;
static char     g_rsave_name[80] = "";
static bool     g_rsave_done = false;
static char     g_rsave_as[96] = "";

// ── "I forfeited", for the result screen ────────────────────────────────────
// The player who confirms a forfeit used to leave on the spot and never saw a
// result. Now the forfeit is announced at once and the result screen goes up;
// this remembers that the duel on screen (by epoch) ended by OUR OWN forfeit, so
// the screen says DEFEAT whatever arrives afterwards — the room echoing our FF
// back, the opponent leaving, a clock running out on a board nobody is playing.
static uint64_t g_self_ff_epoch = ~0ull;
// The team that forfeited a TAG duel (FFT), or -1. Kept beside the verdict's
// name because the verdict struct is shared with every other ending.
static int g_ff_team = -1;
static bool     g_self_ff_match = false;   // out of a live best-of-3, not a single duel

// +1 win, -1 loss, 0 draw. Real network duels only: a hand test and a solo test
// duel have no opponent to have beaten, and the role is the test for that — it
// is 0 for both and non-zero for a host or a guest.
static void RecordDuelResultOnce(int result) {
    // The recording's own result line. Before the role test, so a test duel's
    // replay carries one too; a no-op when nothing is being recorded, and while
    // a replay is PLAYED the role below reads 0, so the profile is never touched.
    replay::NoteResult(result);
    if (engine::GetNetRole() == 0) return;
    if (engine::IsSpectator()) return;           // a watched duel is nobody's record
    const uint64_t ep = engine::DuelEpoch();
    if (g_rec_epoch == ep) return;
    g_rec_epoch = ep;
    profile::RecordResult(result);
}

// One centred line on the result screen. Returns nothing; the caller owns the
// layout, this only saves writing the measure-and-centre pair six times.
static void ResultLine(ImDrawList* dl, ImFont* f, float sz, float cx, float y,
                       ImU32 col, const char* text, float track) {
    const float w = ui::skin::TrackedTextWidth(f, sz, text, track);
    ui::skin::TrackedText(dl, f, sz, ImVec2(cx - w * 0.5f, y), col, text, track);
}

void ScreenDuel::RenderForfeitConfirm(App& app) {
    // The other side conceded while this frame was being built (or while the
    // window was minimised — see PumpLanWhileHidden, which cannot navigate and
    // only records). Turn that into the notice here, where there IS an App.
    if (g_in.remote_ff) {
        g_in.remote_ff = false;
        // Not once we have forfeited this duel ourselves: a host relays an FF to
        // the whole room, and our own line coming back would put our name on a
        // "<name> forfeited" victory.
        if (engine::GetNetRole() != 0 && g_self_ff_epoch != engine::DuelEpoch()) {
            // REPLACE the verdict, do not patch it.
            //
            // This used to clear verdict_.timeout_seat by hand and nothing else,
            // which is the "a list that knows about some of the fields" shape
            // this file has now twice been bitten by — and it cleared the one
            // field the title chain already outranks. An FF landing after an FFD
            // or a link loss still read "Opponent conceded the duel" or
            // "Connection lost", because those sit ABOVE the timeout in the
            // precedence and nobody had cleared them.
            //
            // "I forfeit the match" is the strongest thing either side can say
            // and it arrived last, so it wins outright. Clear() gives it a blank
            // verdict to write on, with no field left behind to outrank it.
            verdict_.Clear();
            std::snprintf(verdict_.who, sizeof(verdict_.who), "%s", g_in.remote_ff_who);
            g_ff_team = g_in.remote_ff_team;
            g_in.remote_ff_team = -1;
            forfeit_notice_ = true;
            forfeit_ask_    = false;
        }
    }
    // A clock ran out — decided by the host, and delivered to everyone else as
    // CLKOUT. Same notice, different sentence: being returned to the menu with no
    // explanation is indistinguishable from a crash, and "you forfeited" would be
    // the wrong explanation.
    // ...but not over a forfeit. A whole-match forfeit (theirs, already on screen
    // by name, or our own) is final; a CLKOUT that arrives behind it — an older
    // host's clock running out on the abandoned board — is dropped, or it would
    // rewrite the sentence under a VICTORY that has already been recorded.
    if (g_in.timeout_seat >= 0 && forfeit_notice_ &&
        (verdict_.who[0] != '\0' || g_self_ff_epoch == engine::DuelEpoch()))
        g_in.timeout_seat = -1;
    if (g_in.timeout_seat >= 0) {
        verdict_.timeout_seat    = g_in.timeout_seat;
        g_in.timeout_seat   = -1;
        // The clock is the host's alone (CLKOUT), so this is its word.
        verdict_.match_continues = !ScoreFinishedDuel(verdict_.timeout_seat, true);
        forfeit_notice_  = true;
        forfeit_ask_     = false;
    }
    // Somebody conceded this duel. Same shape as a timeout — a duel has a loser
    // either way, and the match does not care how it got one.
    if (g_in.remote_ffd_seat >= 0) {
        verdict_.ffd_seat        = g_in.remote_ffd_seat;
        g_in.remote_ffd_seat = -1;
        // Relayed: the host chose this one and told the room.
        verdict_.match_continues = !ScoreFinishedDuel(verdict_.ffd_seat, true);
        forfeit_notice_  = true;
        forfeit_ask_     = false;
    }
    // ── The CORE ended the duel ──────────────────────────────────────────────
    // Life points to zero, or a draw from an empty Deck. Both are the core's own
    // rules; all this does is notice that it said so, score it, and put the same
    // notice up that a concession or a timeout gets. The result reaches the guest
    // in the relayed message stream rather than as a verb of its own, so the two
    // machines cannot reach different answers about who won.
    //
    // A LATCH, not a consume. The other three verdicts above clear their global
    // as they read it; engine::DuelEnd() has to STAY set, because it is also what
    // keeps the engine from pumping a board that is already decided.
    {
        const engine::DuelEndInfo& de = engine::DuelEnd();
        if (de.over && !duel_end_shown_) {
            duel_end_shown_  = true;
            verdict_.reason = de.reason;
            verdict_.draw   = (de.winner < 0);
            verdict_.loser  = verdict_.draw ? -1 : (1 - de.winner);
            verdict_.kill   = de.match_kill;
            // A draw scores nothing and ends the match with it. Two players
            // reaching zero on the same effect is rare enough that inventing a
            // replay rule for it would be inventing rules; ending honestly and
            // saying so is the smaller lie. Noted as a simplification.
            // Both sides read this off the same relayed core bytes, so it is
            // as authoritative here as it is on the host.
            verdict_.match_continues = (verdict_.loser >= 0) &&
                                       !ScoreFinishedDuel(verdict_.loser, true);
            // A card that takes the MATCH. The duel it was played in is still
            // scored first — the score line in the notice has to make sense, and
            // the card won that duel too — and then the match is handed over
            // whole, so there is no next duel however the count stood.
            //
            // Both machines run this from the same relayed bytes, so no
            // announcement is needed here either.
            if (verdict_.kill && !verdict_.draw && mplobby::Match().live) {
                const mplobby::MatchInfo& mk = mplobby::Match();
                const int win_side = (de.winner == 0) ? mk.core0 : (1 - mk.core0);
                mplobby::MatchClinch(win_side);
                mplobby::ClearNextDuel();   // no order pick for a match that is over
                verdict_.match_continues = false;
            }
            forfeit_ask_     = false;
            // Life points to zero is a finishing blow and gets its beat; an empty
            // Deck does not. Already behind another notice: no beat either.
            if (de.reason == engine::DuelEndInfo::LifePoints && !forfeit_notice_ && !g_entry_hold &&
                settings::CardAnimOn(settings::CardAnim::FinishingBlow)) {
                g_fin_t = 0.0f; g_fin_lag = 0.0f;
            } else {
                forfeit_notice_ = true;
            }
        }
    }
    if (g_fin_t >= 0.0f) {
        g_fin_t += std::min(ImGui::GetIO().DeltaTime, 0.1f);
        forfeit_ask_ = false;                     // decided: nothing left to concede
        if (forfeit_notice_)            g_fin_t = -1.0f;      // something else ended it first
        else if (g_fin_t >= kFinHold) { g_fin_t = -1.0f; g_fin_slam = true; forfeit_notice_ = true; }
    }
    // The other side is gone and said nothing on the way out.
    if (g_in.link_lost) {
        g_in.link_lost     = false;
        if (engine::GetNetRole() != 0) {
            verdict_.link_notice    = true;
            forfeit_notice_ = true;
            forfeit_ask_    = false;
        }
    }
    // No result on screen: its clock goes back to zero, so the next one eases in
    // from the start and its buttons are held again. This is also what resets it
    // across a Restart or a rematch, which never leave this screen.
    if (!forfeit_notice_) { g_res_t = 0.0f; g_res_latched = false; g_fin_slam = false; }
    if (!forfeit_ask_ && !forfeit_notice_) return;

    // This duel ended by our own forfeit (see g_self_ff_epoch). Nothing that
    // landed above may turn that into a next duel: the match was left.
    const bool self_ff = forfeit_notice_ && !replay::Playing() &&
                         g_self_ff_epoch == engine::DuelEpoch();
    if (self_ff) verdict_.match_continues = false;

    // ── The prompt itself is ui::skin::DpPrompt now ──────────────────────────
    //
    // Everything that used to be drawn by hand here — the dim, the focused
    // full-screen window, the plaque, the gilded title, the button row and the
    // hit-blocker — moved into skin in round 219 so the quit prompt and the deck
    // editor's unsaved-changes prompt could wear it too ("this ui window is
    // better than the current ones"). Two bugs were fixed on the way across and
    // are documented at DpPrompt: the blocker now goes in LAST (round 218's dead
    // YES/NO), and the plaque is sized from its content and centred instead of
    // being a fixed box with the text pinned to its top rim (round 219's "isnt
    // centered").
    //
    // What stays here is the part that was never shareable: what the buttons
    // MEAN. The notice is one button, not two — there is nothing to decide.
    // Is this a live best-of-3 that a conceded duel would NOT end? That is the
    // only case with a third option in it.
    const mplobby::MatchInfo& mi = mplobby::Match();
    const bool match_mode = mi.live && mi.best_of >= 3 && mplobby::MatchWinner() < 0;

    char title[96];
    // A finished MATCH outranks whatever ended its last duel: "opponent conceded
    // the duel" is true and beside the point when that concession took the set.
    const int match_won = (forfeit_notice_ && !verdict_.match_continues && mi.live &&
                           mi.best_of >= 3) ? mplobby::MatchWinner() : -1;
    // ...unless a CARD took it. verdict_.kill's own wording already says "the match";
    // what it adds is WHY, and "Opponent wins the match" with the reason dropped
    // is the least informative true sentence available for the rarest ending in
    // the game.
    if (engine::IsSpectator()) {
        // Watched, not played: name who won from the board's point of view.
        int lost = verdict_.loser >= 0 ? verdict_.loser
                 : verdict_.timeout_seat >= 0 ? verdict_.timeout_seat : verdict_.ffd_seat;
        if (verdict_.who[0] != '\0')
            std::snprintf(title, sizeof(title), "%s forfeited the duel", verdict_.who);
        else if (verdict_.draw)
            std::snprintf(title, sizeof(title), "The duel is a draw");
        else if (lost >= 0)
            std::snprintf(title, sizeof(title), "%s",
                          (lost == engine::LocalSeat()) ? "The top player wins the duel"
                                                        : "The bottom player wins the duel");
        else if (verdict_.link_notice)
            std::snprintf(title, sizeof(title), "The host left the room");
        else
            std::snprintf(title, sizeof(title), "The duel has ended");
    }
    else if (self_ff)
        // Our own forfeit outranks everything: it is what ended the duel here.
        std::snprintf(title, sizeof(title), "%s",
                      g_self_ff_match ? "You forfeited the match" : "You forfeited the duel");
    else if (match_won >= 0 && !verdict_.kill) {
        const int me_side = (engine::LocalSeat() == 0) ? mi.core0 : (1 - mi.core0);
        std::snprintf(title, sizeof(title), "%s",
                      (match_won == me_side) ? "You win the match"
                                             : "Opponent wins the match");
    }
    // The other player forfeited outright (FF). In a 1v1 the name can only be
    // theirs, and nothing that lands afterwards — their link going when they
    // press Leave, a late line from the room — changes what ended the duel, so
    // it is named ahead of every branch below. "The match" when one was being
    // played, "the duel" otherwise. (A tag duel keeps the old wording further
    // down: there the name may be our own partner's.)
    else if (forfeit_notice_ && verdict_.who[0] != '\0' && !engine::IsTagDuel())
        std::snprintf(title, sizeof(title), "%s forfeited the %s", verdict_.who,
                      (mi.live && mi.best_of >= 3) ? "match" : "duel");
    // A tag forfeit names the outcome for OUR team: the player who left may be
    // our partner (we lose) or an opponent (we win).
    else if (forfeit_notice_ && verdict_.who[0] != '\0' && engine::IsTagDuel() && g_ff_team >= 0)
        std::snprintf(title, sizeof(title),
                      (g_ff_team == engine::TagTeam()) ? "Your partner %s forfeited - your team loses"
                                                       : "%s forfeited - your team wins",
                      verdict_.who);
    else if (verdict_.ffd_seat >= 0)
        std::snprintf(title, sizeof(title), "%s",
                      (verdict_.ffd_seat == engine::LocalSeat())
                          ? "You conceded the duel"
                          : "Opponent conceded the duel");
    // Only when nothing else decided the duel. The player who leaves a finished
    // duel first drops the link on the way out, and a second and a half later
    // that used to replace "Opponent at zero life points - you win the duel" — or
    // "<name> forfeited" — with "Connection lost" in front of whoever was still
    // reading it. A link that went AFTER the result is a footnote to it (the
    // result screen prints one), not a new result.
    else if (verdict_.link_notice && verdict_.timeout_seat < 0 && !verdict_.draw &&
             verdict_.loser < 0 && verdict_.who[0] == '\0')
        std::snprintf(title, sizeof(title), "Connection lost");
    else if (verdict_.timeout_seat >= 0)
        // Name the OUTCOME, not just the cause. "You ran out of time" leaves the
        // player to work out what that cost them; Aimer's rule is plain — whoever
        // runs out loses the duel and the other player wins it — so the notice
        // says so in the same breath.
        std::snprintf(title, sizeof(title), "%s",
                      (verdict_.timeout_seat == engine::LocalSeat())
                          ? "Out of time - you lose the duel"
                          : "Opponent out of time - you win the duel");
    else if (verdict_.draw)
        std::snprintf(title, sizeof(title), "The duel is a draw");
    else if (verdict_.loser >= 0) {
        // Named the way the timeout notice is: the CAUSE and what it cost, in one
        // sentence, because "your life points hit zero" leaves the player to work
        // out the rest and they have earned the plain version.
        const bool lost = (verdict_.loser == engine::LocalSeat());
        const char* t;
        // A card that took the MATCH says so first. "You win the duel" is true
        // and useless when the card just won the set.
        if (verdict_.kill)
            t = lost ? "A card effect - you lose the match"
                     : "A card effect - you win the match";
        else if (verdict_.reason == engine::DuelEndInfo::LifePoints)
            t = lost ? "Life points to zero - you lose the duel"
                     : "Opponent at zero life points - you win the duel";
        else if (verdict_.reason == engine::DuelEndInfo::DeckOut)
            t = lost ? "Out of cards - you lose the duel"
                     : "Opponent out of cards - you win the duel";
        else if (verdict_.reason == engine::DuelEndInfo::Effect)
            t = lost ? "A card effect - you lose the duel"
                     : "A card effect - you win the duel";
        else
            t = lost ? "You lose the duel" : "You win the duel";
        std::snprintf(title, sizeof(title), "%s", t);
    }
    else if (forfeit_notice_) std::snprintf(title, sizeof(title), "%s forfeited", verdict_.who);
    else                      std::snprintf(title, sizeof(title), "Forfeit the Duel?");

    // The notice says WHY the duel is over. Being returned to the main menu with
    // no explanation is indistinguishable from a crash, and the player who did
    // not concede is the one owed the sentence.
    // The body carries the SCORE once there is one to carry. A "duel one to
    // Aimer" with no running total is half a sentence in a best-of-3.
    char body_buf[96];
    const char* body = nullptr;
    if (forfeit_notice_) {
        if (mi.live && mi.best_of >= 3) {
            const int me_side  = (engine::LocalSeat() == 0) ? mi.core0 : (1 - mi.core0);
            std::snprintf(body_buf, sizeof(body_buf), "Duel %d  -  you %d, opponent %d",
                          mi.duel_no, mi.wins[me_side], mi.wins[1 - me_side]);
            body = body_buf;
        } else if (verdict_.link_notice) {
            body = "The other player is no longer connected.";
        } else {
            body = "The duel has ended.";
        }
    }

    const char* two[2]   = { "Yes", "No" };
    // Three, in a live best-of-3. Aimer: "if a player clicks forfeit in a best of 3
    // an additional option pops up ... for forfeiting the duel, or the match."
    const char* three[3] = { "Forfeit Duel", "Forfeit Match", "Cancel" };
    // Centred on the MAT, not the window. Every other panel in the duel is placed
    // from mat_x_ + mat_w_ * 0.5f, and the board sits right of the log/restriction
    // column — so the window centre, which this used, is two pixels off the exact
    // middle of the screen and a good 300 off the middle of the thing the player
    // is looking at. Round 220.
    const float r_cx = (mat_w_ > 0.0f) ? (mat_x_ + mat_w_ * 0.5f) : -1.0f;
    const char* const* labels = two;
    int nlabels = 2;
    if (match_mode)           { labels = three;                         nlabels = 3; }

    // ── The NOTICE is the RESULT SCREEN ──────────────────────────────────────
    //
    // It used to be the same small plaque as the ask, with one button: a duel
    // that had just been won read exactly like a confirmation box. Everything it
    // said is still here — the sentence that was its title is the reason line,
    // the best-of-3 score that was its body is the score line — under a verdict
    // the player can read from across the room.
    //
    // Nothing about WHEN the notice goes up has changed, and nothing here touches
    // engine::DuelEnd(): that latch stays set for as long as this is on screen,
    // which is what keeps Process() off the decided core. This block only reads.
    //
    // ── ...except in a TEST duel ─────────────────────────────────────────────
    // A test from the deck editor has no opponent to have beaten and nothing to
    // rematch: it gets the small plain notice the game had before the result
    // screen existed, with the one button it always had. The sidebar's Restart
    // is how a test is played again. (A replay is not a test duel here — the
    // mirror never sets active_test — so a watched replay keeps its result.)
    if (forfeit_notice_ && duel::Current().active_test && !replay::Playing()) {
        // The recording still wants to know how it ended, for the case where
        // Always save keeps it. Ignored once written.
        if (verdict_.draw)
            replay::NoteResult(0);
        else if (verdict_.loser >= 0)
            replay::NoteResult((verdict_.loser == engine::LocalSeat()) ? -1 : 1);
        // Two answers: Close puts the notice away so the board can still be
        // looked over and the sidebar's Restart reached (with only Leave, an
        // ended test could not be restarted at all); Leave goes back to the
        // deck editor.
        static const char* const test_labels[2] = { "Close", "Leave" };
        const int tr = ui::skin::DpPrompt("##forfeit_layer", "The duel has ended", nullptr,
                                          test_labels, 2, /*danger=*/-1, r_cx);
        // The notice has no "no", so Escape answers nothing — but it is claimed,
        // or the same press would reach the screen behind it.
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ui::skin::ClaimEscape();
        if (tr == 0) { forfeit_notice_ = false; return; }
        if (tr == 1) LeaveDuel(app, /*announce=*/false);
        return;                          // `this` may be mid-transition now
    }
    if (forfeit_notice_) {
        ImGuiIO& io = ImGui::GetIO();
        duel::State& st = duel::Current();
        const int  me     = engine::LocalSeat();
        const bool is_net = (engine::GetNetRole() != 0);

        // ── Its clock ────────────────────────────────────────────────────────
        // Keyed on the duel as well as on the notice being up, so a result that
        // is somehow still standing when a new duel begins starts over.
        const uint64_t ep = engine::DuelEpoch();
        if (g_res_epoch != ep) { g_res_epoch = ep; g_res_t = 0.0f; g_res_latched = false; }
        float rdt = io.DeltaTime;
        if (rdt > 0.1f) rdt = 0.1f;            // a hitch must not skip the hold
        g_res_t += rdt;
        const bool  live = (g_res_t >= kResultEase);
        float u = g_res_t / kResultEase;
        if (u > 1.0f) u = 1.0f;
        const float e = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);   // ease-out
        float e2 = (g_res_t - 0.22f) / 0.38f;  // the lines under the title, a beat later
        if (e2 < 0.0f) e2 = 0.0f;
        if (e2 > 1.0f) e2 = 1.0f;

        // ── Who won, from THIS client's chair ────────────────────────────────
        // +1 / -1 / 0, or 2 for "nobody can say": a link that simply went, with
        // nothing decided before it. The order is the title chain's own, so the
        // big word and the sentence under it cannot disagree.
        //
        // A whole-match forfeit carries a NAME and no seat. In a 1v1 the name can
        // only be the opponent's; in a tag duel it may be our own partner's, and
        // a name cannot say which — so there it stays unknown rather than being
        // called a victory for the team that just lost a player.
        int outcome = 2;
        if      (self_ff)                    outcome = -1;   // we walked out: a loss
        // Their forfeit, in a 1v1: always our win, ahead of anything that may
        // have been written onto the verdict after it.
        else if (verdict_.who[0] != '\0' && !engine::IsTagDuel()) outcome = 1;
        else if (verdict_.who[0] != '\0' && g_ff_team >= 0)
            outcome = (g_ff_team == engine::TagTeam()) ? -1 : 1;
        else if (verdict_.ffd_seat >= 0)     outcome = (verdict_.ffd_seat == me) ? -1 : 1;
        else if (verdict_.timeout_seat >= 0) outcome = (verdict_.timeout_seat == me) ? -1 : 1;
        else if (verdict_.draw)              outcome = 0;
        else if (verdict_.loser >= 0)        outcome = (verdict_.loser == me) ? -1 : 1;
        else if (verdict_.who[0] != '\0' && !engine::IsTagDuel())
            outcome = 1;
        // Free to change until the buttons are live — that is the window in which
        // the host's relayed line corrects a guest's provisional concession — and
        // fixed after it. See g_res_latched.
        if (engine::IsSpectator()) outcome = 2;     // watched, not played: no win or loss
        if (g_res_latched)             outcome = g_res_outcome;
        else if (live && outcome != 2) { g_res_outcome = outcome; g_res_latched = true; }
        // DEV ONLY (KAIDAN_DEV_NET): what this result notice says, once.
        if (live)
            devnet::NoteResultScreen(outcome, (outcome == 1)  ? "VICTORY"
                                            : (outcome == -1) ? "DEFEAT"
                                            : (outcome == 0)  ? "DRAW"
                                            : (verdict_.link_notice ? "DISCONNECTED" : "DUEL ENDED"));

        // ── The record ───────────────────────────────────────────────────────
        // Written when the buttons go live rather than on the frame the verdict
        // lands. A guest's own concession is provisional until the host's relayed
        // line confirms or overrules it (see MatchRecordWin), and that answer is
        // a round trip away; the record cannot be taken back, so it waits the
        // same beat the player does. RecordDuelResultOnce refuses solo duels and
        // a duel it has already written.
        if (live && is_net && outcome != 2) RecordDuelResultOnce(outcome);
        // A test duel never reaches the line above; its recording still wants to
        // know how it ended. Ignored once written, and while a replay is played.
        if (live && outcome != 2) replay::NoteResult(outcome);

        // ── Where REMATCH can go ─────────────────────────────────────────────
        // A network rematch is not a message. It is the room: both players go
        // back to it (ToNextDuel — connection untouched), ready up, and the host
        // presses START DUEL, exactly as it did for the duel that just ended.
        // That needs a room to go back to. A host still has one even with its
        // guest gone; a guest has one only while the link to the host is up.
        const net::lan::State lst = net::lan::GetState();
        const bool room_ok = is_net &&
            (lst == net::lan::State::Hosting ||
             (lst == net::lan::State::Connected && net::lan::DuelLinkUp()));
        // A test duel's rematch is the sidebar's Restart, which needs a core.
        const bool can_restart = !is_net && engine::DuelActive();
        const bool next_duel   = verdict_.match_continues;   // best-of-3, still live

        // ── Keeping the replay ───────────────────────────────────────────────
        // Network duels only. The row exists while there is a recording to keep
        // or once this duel's has been kept.
        if (g_rsave_epoch != ep) {
            g_rsave_epoch = ep;
            g_rsave_done  = false;
            g_rsave_as[0] = '\0';
            std::snprintf(g_rsave_name, sizeof(g_rsave_name), "%s",
                          replay::NextAutoName().c_str());
        }
        // "A recording to keep" is THIS session's latest duel, still unsaved — not
        // merely a LastDuel file on disk, which may be an older duel's.
        const bool save_row = is_net &&
            (g_rsave_done || (replay::HasUnsaved() && replay::UnsavedKind() == replay::Kind::Duel));
        // Always save: kept without being asked, under the name in the field —
        // which is the auto name unless the player has typed over it. Waits for
        // `live` like the record does, so the recording's result line (written
        // just above, on the same beat) is in the file before it is closed.
        if (live && save_row && !g_rsave_done && replay::AlwaysSave()) {
            std::string serr;
            if (replay::SaveLastAs(replay::Kind::Duel, g_rsave_name, &serr)) {
                g_rsave_done = true;
                std::snprintf(g_rsave_as, sizeof(g_rsave_as), "%s",
                              replay::LastSavedName().c_str());
            }
        }

        // ── The window ───────────────────────────────────────────────────────
        // Full-screen, transparent and focused, for the reason given at the top
        // of this function: items submitted with no window current land in
        // ImGui's fallback "Debug" window and cannot be clicked. Painted on this
        // window's own list rather than the foreground one, because DpButton
        // draws there and a foreground dim would cover the buttons.
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::SetNextWindowFocus();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##duel_result_layer", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
            ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        const float W  = io.DisplaySize.x, H = io.DisplaySize.y;
        const float cx = (r_cx > 0.0f) ? r_cx : W * 0.5f;      // the MAT's centre
        const float cy = H * 0.5f;
        // The band spans the mat, so it reads as laid across the board rather
        // than across the log column beside it.
        const float bx0 = (mat_w_ > 0.0f) ? mat_x_ : 0.0f;
        const float bx1 = (mat_w_ > 0.0f) ? (mat_x_ + mat_w_) : W;
        // (A little deeper when the SAVE REPLAY row is part of the layout.)
        const float by0 = cy - S(190.0f), by1 = cy + S(190.0f) + (save_row ? S(34.0f) : 0.0f);

        // The dim over the whole board, then a darker band behind the text that
        // fades out toward both ends.
        dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, theme::U32(theme::HEX_BLACK, 0.66f * e));
        {
            const ImU32 mid  = theme::U32(0x0A0406, 0.90f * e);
            const ImU32 edge = theme::U32(0x0A0406, 0.0f);
            dl->AddRectFilledMultiColor(ImVec2(bx0, by0), ImVec2(cx, by1), edge, mid, mid, edge);
            dl->AddRectFilledMultiColor(ImVec2(cx, by0), ImVec2(bx1, by1), mid, edge, edge, mid);
            const ImU32 gm = theme::U32(theme::HEX_DP_GOLD, 0.70f * e);
            const ImU32 ge = theme::U32(theme::HEX_DP_GOLD, 0.0f);
            const float hl = S(1.0f);
            dl->AddRectFilledMultiColor(ImVec2(bx0, by0), ImVec2(cx, by0 + hl), ge, gm, gm, ge);
            dl->AddRectFilledMultiColor(ImVec2(cx, by0), ImVec2(bx1, by0 + hl), gm, ge, ge, gm);
            dl->AddRectFilledMultiColor(ImVec2(bx0, by1 - hl), ImVec2(cx, by1), ge, gm, gm, ge);
            dl->AddRectFilledMultiColor(ImVec2(cx, by1 - hl), ImVec2(bx1, by1), gm, ge, ge, gm);
        }

        ImFont* base_f = ImGui::GetFont();
        ImFont* tf = fonts::Display ? fonts::Display : (fonts::Label ? fonts::Label : base_f);
        ImFont* lf = fonts::Label   ? fonts::Label   : base_f;
        ImFont* cf = fonts::Caption ? fonts::Caption : base_f;

        float y = cy - S(164.0f);

        // ── The verdict ──────────────────────────────────────────────────────
        // Gold for a win, crimson for a loss. It arrives a little large and
        // settles to size as it fades in; the layout below is placed from the
        // SETTLED size, so nothing under it moves while it does.
        {
            const char* big = (outcome == 1)  ? "VICTORY"
                            : (outcome == -1) ? "DEFEAT"
                            : (outcome == 0)  ? "DRAW"
                            : (verdict_.link_notice ? "DISCONNECTED" : "DUEL ENDED");
            const uint32_t hex = (outcome == 1)  ? theme::HEX_DP_GOLD_HI
                               : (outcome == -1) ? theme::HEX_CRIMSON
                               : (outcome == 0)  ? theme::HEX_DP_INK
                                                 : theme::HEX_DP_MUTED;
            float base = S(72.0f);
            const float trk0 = S(10.0f);
            // Never wider than the band it sits on (a narrow window, a long word).
            const float maxw = (bx1 - bx0) * 0.86f;
            const float w0   = ui::skin::TrackedTextWidth(tf, base, big, trk0);
            if (w0 > maxw && w0 > 0.0f) base *= maxw / w0;
            // After a finishing blow the word drops in from close up and lands
            // hard; any other ending eases in as before.
            float k = 1.0f + 0.22f * (1.0f - e), ta = e, tdx = 0.0f, tdy = 0.0f;
            if (g_fin_slam) {
                const float kSlam = 0.17f;
                const float su = std::min(1.0f, g_res_t / kSlam);
                k  = 1.0f + 1.5f * (1.0f - su * su * su);
                ta = std::min(1.0f, su * 1.3f);
                if (g_res_t - rdt < kSlam && g_res_t >= kSlam) dfx::Jolt(S(9.0f), 0.1f, 1.0f);
                if (su >= 1.0f) {
                    const float q = (g_res_t - kSlam) / 0.30f;        // its own small shudder
                    if (q < 1.0f) {
                        tdy = S(5.0f) * std::cos(q * 19.0f) * (1.0f - q) * (1.0f - q);
                        tdx = S(1.5f) * std::sin(q * 27.0f) * (1.0f - q) * (1.0f - q);
                        // The impact: a flat flare along the line it landed on.
                        const float fl = (1.0f - q) * (1.0f - q) * (1.0f - q);
                        const float fy = y + base * 0.5f, fh = base * (0.35f + 0.55f * q);
                        const ImU32 fm = theme::U32(hex, 0.34f * fl), fe = theme::U32(hex, 0.0f);
                        dl->AddRectFilledMultiColor(ImVec2(bx0, fy - fh), ImVec2(cx, fy), fe, fe, fm, fe);
                        dl->AddRectFilledMultiColor(ImVec2(cx, fy - fh), ImVec2(bx1, fy), fe, fe, fe, fm);
                        dl->AddRectFilledMultiColor(ImVec2(bx0, fy), ImVec2(cx, fy + fh), fe, fm, fe, fe);
                        dl->AddRectFilledMultiColor(ImVec2(cx, fy), ImVec2(bx1, fy + fh), fm, fe, fe, fe);
                    }
                }
            }
            const float tsz  = base * k;
            const float trk  = trk0 * (base / S(72.0f)) * k;
            const float ty   = y + (base - tsz) * 0.5f + tdy;  // grow about its centre
            const float tw   = ui::skin::TrackedTextWidth(tf, tsz, big, trk) - 2.0f * tdx;
            // The under-shadow is what gives the word its weight on a dim board;
            // crimson on near-black needs it more than gold does.
            ui::skin::TrackedText(dl, tf, tsz, ImVec2(cx - tw * 0.5f + S(3.0f), ty + S(3.0f)),
                                  theme::U32(0x000000, 0.85f * ta), big, trk);
            if (outcome == -1)
                ui::skin::TrackedText(dl, tf, tsz, ImVec2(cx - tw * 0.5f - S(1.0f), ty - S(1.0f)),
                                      theme::U32(theme::HEX_DP_GOLD, 0.35f * ta), big, trk);
            ui::skin::TrackedText(dl, tf, tsz, ImVec2(cx - tw * 0.5f, ty),
                                  theme::U32(hex, ta), big, trk);
            y += base + S(12.0f);
            const float rw = S(150.0f) * e;
            const ImU32 rm = theme::U32(theme::HEX_DP_GOLD, 0.85f * e);
            const ImU32 re = theme::U32(theme::HEX_DP_GOLD, 0.0f);
            dl->AddRectFilledMultiColor(ImVec2(cx - rw, y), ImVec2(cx, y + S(1.0f)), re, rm, rm, re);
            dl->AddRectFilledMultiColor(ImVec2(cx, y), ImVec2(cx + rw, y + S(1.0f)), rm, re, re, rm);
            y += S(16.0f);
        }

        // ── Why ──────────────────────────────────────────────────────────────
        // The sentence the old notice used as its title, word for word.
        ResultLine(dl, lf, S(17.0f), cx, y, theme::U32(theme::HEX_DP_INK, 0.94f * e2), title, S(0.6f));
        y += S(17.0f) + S(8.0f);
        // The link going is a footnote when something else already decided the
        // duel, and the whole story when nothing did.
        if (verdict_.link_notice) {
            ResultLine(dl, cf, S(13.0f), cx, y, theme::U32(theme::HEX_DP_MUTED, e2),
                       (outcome == 2) ? "The other player is no longer connected."
                                      : "The other player has left.", S(0.4f));
            y += S(13.0f) + S(8.0f);
        }
        y += S(14.0f);

        // ── Turn, and both life totals ───────────────────────────────────────
        // The true totals, not the rolled ones the bars print: the count is over.
        {
            int lp_me  = st.players[me & 1].life;
            int lp_foe = st.players[(1 - me) & 1].life;
            if (lp_me  < 0) lp_me  = 0;
            if (lp_foe < 0) lp_foe = 0;
            char v0[24], v1[24], v2[24];
            std::snprintf(v0, sizeof(v0), "%d", st.turn);
            std::snprintf(v1, sizeof(v1), "%d", lp_me);
            std::snprintf(v2, sizeof(v2), "%d", lp_foe);
            const char* caps[3] = { "TURN", "YOUR LP", "OPPONENT LP" };
            const char* vals[3] = { v0, v1, v2 };
            const float colw = S(170.0f);
            for (int i = 0; i < 3; ++i) {
                const float ccx = cx + ((float)i - 1.0f) * colw;
                ResultLine(dl, cf, S(11.0f), ccx, y,
                           theme::U32(theme::HEX_DP_MUTED, e2), caps[i], S(2.0f));
                ResultLine(dl, lf, S(24.0f), ccx, y + S(11.0f) + S(6.0f),
                           theme::U32(i == 0 ? theme::HEX_DP_INK : theme::HEX_DP_GOLD_HI, e2),
                           vals[i], S(1.0f));
            }
            y += S(11.0f) + S(6.0f) + S(24.0f) + S(16.0f);
        }

        // ── The match score, where there is a match ──────────────────────────
        // Read from this client outwards, as the old notice's body did, because
        // two players in a room routinely share a nickname.
        if (is_net && mi.live && mi.best_of >= 3) {
            const int me_side = (me == 0) ? mi.core0 : (1 - mi.core0);
            char sc[96];
            std::snprintf(sc, sizeof(sc), "DUEL %d    MATCH   YOU %d  -  %d OPPONENT",
                          mi.duel_no, mi.wins[me_side], mi.wins[1 - me_side]);
            ResultLine(dl, cf, S(13.0f), cx, y, theme::U32(theme::HEX_DP_GOLD, e2), sc, S(2.0f));
            y += S(13.0f) + S(16.0f);
        }

        // ── The buttons ──────────────────────────────────────────────────────
        // Not submitted at all until the title has landed — an item that does not
        // exist cannot be clicked by a press carried over from the duel. 1 = next
        // duel, 2 = rematch, 3 = leave; acted on after End(), because two of the
        // three start a transition.
        int act = 0;
        const char* hint = nullptr;
        char rm_hint[112] = "";          // the rematch states name the other player
        if (live) {
            float ba = (g_res_t - kResultEase) / 0.25f;
            if (ba > 1.0f) ba = 1.0f;
            if (ba < 0.05f) ba = 0.05f;
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * ba);
            // ── SAVE REPLAY ──────────────────────────────────────────────────
            // A name, Save, and the standing choice. Once saved it is a line of
            // text; the tick box stays so the choice can be taken back here.
            if (save_row) {
                const float rh   = S(28.0f), rgap = S(10.0f);
                const float w_ck = ui::skin::DpCheckWidth("Always save");
                bool always = replay::AlwaysSave();
                if (!g_rsave_done) {
                    const float w_cap = ui::skin::TrackedTextWidth(cf, S(11.0f), "SAVE REPLAY", S(2.0f));
                    const float w_fld = S(230.0f), w_btn = S(76.0f);
                    const float roww  = w_cap + rgap + w_fld + rgap + w_btn + rgap * 1.6f + w_ck;
                    float rx = cx - roww * 0.5f;
                    ui::skin::TrackedText(dl, cf, S(11.0f), ImVec2(rx, y + (rh - S(11.0f)) * 0.5f),
                                          theme::U32(theme::HEX_DP_MUTED, ba), "SAVE REPLAY", S(2.0f));
                    rx += w_cap + rgap;
                    ImGui::SetCursorScreenPos(ImVec2(rx, y));
                    bool do_save = ui::skin::DpTextField("res_rname", g_rsave_name, sizeof(g_rsave_name),
                                                         w_fld, rh, ImGuiInputTextFlags_EnterReturnsTrue);
                    rx += w_fld + rgap;
                    ImGui::SetCursorScreenPos(ImVec2(rx, y - S(2.0f)));
                    if (ui::skin::DpButton("res_rsave", "Save", w_btn, rh, false)) do_save = true;
                    rx += w_btn + rgap * 1.6f;
                    ImGui::SetCursorScreenPos(ImVec2(rx, y));
                    if (ui::skin::DpCheck("res_ralways", "Always save", &always, rh))
                        replay::SetAlwaysSave(always);
                    if (do_save) {
                        std::string serr;
                        if (replay::SaveLastAs(replay::Kind::Duel, g_rsave_name, &serr)) {
                            g_rsave_done = true;
                            std::snprintf(g_rsave_as, sizeof(g_rsave_as), "%s",
                                          replay::LastSavedName().c_str());
                        } else {
                            ui::skin::Toast(serr.empty() ? "The replay could not be saved."
                                                         : serr.c_str(), true);
                        }
                    }
                } else {
                    char sline[160];
                    std::snprintf(sline, sizeof(sline), "Saved as %s", g_rsave_as);
                    const float w_txt = lf->CalcTextSizeA(S(14.0f), FLT_MAX, 0.0f, sline).x;
                    const float roww  = w_txt + rgap * 1.6f + w_ck;
                    float rx = cx - roww * 0.5f;
                    dl->AddText(lf, S(14.0f), ImVec2(rx, y + (rh - S(14.0f)) * 0.5f),
                                theme::U32(theme::HEX_DP_OK, ba), sline);
                    rx += w_txt + rgap * 1.6f;
                    ImGui::SetCursorScreenPos(ImVec2(rx, y));
                    if (ui::skin::DpCheck("res_ralways", "Always save", &always, rh))
                        replay::SetAlwaysSave(always);
                }
                y += rh + S(14.0f);
            }
            const float bw = S(190.0f), bh = S(44.0f), bgap = S(18.0f);
            if (next_duel) {
                // A live best-of-3 has no rematch and no way out that is not a
                // concession — exactly the one button the notice always had.
                ImGui::SetCursorScreenPos(ImVec2(cx - bw * 0.5f, y));
                if (ui::skin::DpButton("res_next", "Next Duel", bw, bh, true)) act = 1;
                hint = "The loser of this duel chooses who goes first in the next.";
            } else {
                const bool can_re = engine::IsSpectator() ? false : (is_net ? room_ok : can_restart);
                // ── One-click rematch ────────────────────────────────────────
                // Where both builds understand it (a 1v1 room; see RematchState
                // in screen_lan.cpp) REMATCH is a request: it tells the other
                // player, their REMATCH becomes the accept, and once both have
                // pressed the room starts the next duel by itself. Everywhere
                // else `rm` is 0 and every line below behaves as it always did.
                //   1 nobody asked   2 we asked   3 they asked   4 starting
                //   5 they left — a host still has a room to return to, so its
                //     button falls back to the old return-to-room rematch.
                const int  rm    = is_net ? mplobby::RematchState() : 0;
                const bool rm_rq = (rm == 1 || rm == 3);      // pressing sends the request
                // A watched replay has nothing to rematch, but it does have a
                // way back: the button steps to the moment before the end, which
                // takes this screen down and puts the replay bar back.
                const bool rp_back = replay::Playing();
                // The player who forfeited has no rematch to ask for; Leave is
                // what the forfeit used to do straight away.
                const bool re_on = rp_back ? (replay::CurrentStep() > 0)
                                 : ((rm == 2 || rm == 4 || self_ff) ? false : can_re);
                // The other player forfeited or walked out: there is nobody to
                // play again, so the result offers Leave alone.
                const bool foe_gone = is_net && !rp_back && !self_ff &&
                    ((verdict_.who[0] != '\0' && !engine::IsTagDuel()) ||
                     rm == 5 || verdict_.link_notice);
                if (foe_gone) {
                    ImGui::SetCursorScreenPos(ImVec2(cx - bw * 0.5f, y));
                    if (ui::skin::DpButton("res_leave", "Leave", bw, bh, true)) act = 3;
                } else {
                const float rowx = cx - (bw * 2.0f + bgap) * 0.5f;
                ImGui::SetCursorScreenPos(ImVec2(rowx, y));
                if (!re_on) ImGui::BeginDisabled();
                if (ui::skin::DpButton("res_rematch", rp_back ? "Step Back" : "Rematch",
                                       bw, bh, re_on) && re_on) {
                    if (rp_back)    act = 5;
                    else if (rm_rq) mplobby::RematchRequest();
                    else            act = 2;
                }
                if (!re_on) ImGui::EndDisabled();
                ImGui::SetCursorScreenPos(ImVec2(rowx + bw + bgap, y));
                // With no rematch to recommend, leaving is the recommended action.
                if (ui::skin::DpButton("res_leave", "Leave", bw, bh, !re_on)) act = 3;
                }
                // Both have asked: back to the room, which starts the duel.
                if (rm == 4 && act == 0 && mplobby::RematchTakeGo()) act = 4;
                if (foe_gone) {
                    hint = nullptr;      // the line above already says who left
                } else if (self_ff) {
                    // No rematch line: there is nothing here to wait for.
                } else if (is_net && rm != 0) {
                    const char* pn = mplobby::RematchPeerName();
                    const bool team = mplobby::RematchIsTeam();
                    const int  nv   = mplobby::RematchVotes();
                    if (team && (rm == 2 || rm == 3))
                        std::snprintf(rm_hint, sizeof(rm_hint), "%d of 4 players want a rematch%s",
                                      nv, rm == 2 ? ". Waiting for the others..." : ".");
                    else if (rm == 2) std::snprintf(rm_hint, sizeof(rm_hint), "Waiting for %s...", pn);
                    else if (rm == 3) std::snprintf(rm_hint, sizeof(rm_hint), "%s wants a rematch.", pn);
                    else if (rm == 4) std::snprintf(rm_hint, sizeof(rm_hint), "Rematch accepted. Starting the next duel...");
                    else if (rm == 5 && team) std::snprintf(rm_hint, sizeof(rm_hint), "%s",
                                                    can_re ? "A player left. Rematch returns you to the room."
                                                           : "A player left.");
                    else if (rm == 5) std::snprintf(rm_hint, sizeof(rm_hint),
                                                    can_re ? "%s left. Rematch returns you to the room."
                                                           : "%s left.", pn);
                    else if (can_re)  std::snprintf(rm_hint, sizeof(rm_hint), "Rematch asks %s to play again.", pn);
                    else              std::snprintf(rm_hint, sizeof(rm_hint), "The room is no longer available.");
                    hint = rm_hint;
                } else if (is_net)
                    hint = can_re ? "Rematch returns you to the room. Ready up there and the host starts the next duel."
                                  : "The room is no longer available.";
                else if (rp_back)
                    hint = "The replay has ended.";
                else if (!can_re)
                    hint = "This test has no duel to restart.";
            }
            y += bh + S(14.0f);
            if (hint)
                ResultLine(dl, cf, S(12.0f), cx, y, theme::U32(theme::HEX_DP_MUTED, ba), hint, S(0.3f));
            ImGui::PopStyleVar();
        }

        // The hit-blocker, LAST — ImGui hit-tests overlapping items first-come,
        // so here it can only catch what the buttons did not (see DpPrompt).
        ImGui::SetCursorScreenPos(ImVec2(0, 0));
        ImGui::PushID(0x7711);
        ImGui::InvisibleButton("##res_block", io.DisplaySize);
        ImGui::PopID();

        ImGui::End();
        ImGui::PopStyleVar();

        // Escape is LEAVE, once LEAVE exists and is live. Claimed either way, so
        // the press never falls through to the screen behind the result.
        // Not while the replay's name is being typed: there Escape belongs to
        // the text field (WantTextInput is last frame's, so it still reads true
        // on the frame the field lets go of the key).
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ui::skin::ClaimEscape();
            if (live && !next_duel && act == 0 && !io.WantTextInput) act = 3;
        }

        if (act == 5) {
            // Queued; the next replay tick rebuilds the board one step earlier
            // and Render takes this notice down when it sees that happen.
            replay::StepBack();
        } else if (act == 1) {
            // The match is still live: this was a duel, not the end of anything.
            ToNextDuel(app);
        } else if ((act == 2 || act == 4) && is_net) {
            // (4 is the one-click rematch both players agreed to. It takes the
            // same road; the room then readies and starts by itself.)
            // Back to the room with the connection untouched — the same road the
            // gap between two duels of a best-of-3 takes, because it is the only
            // one that keeps the roster, the seats and the socket. The match that
            // just ended rides along still marked live; the room reads that on
            // entry as "this is a rematch", clears it and stands everyone's ready
            // flag down (ScreenLAN::OnEnter).
            //
            // Any handover left pending is dropped first. An FF that landed over
            // a conceded duel leaves one behind, and the room would open its
            // go-first pick for a match the other side has already walked out of.
            mplobby::ClearNextDuel();
            ToNextDuel(app);
        } else if (act == 2) {
            // A test duel: the sidebar's Restart, step for step — see the note
            // there for why both halves of the result are let go of BEFORE the
            // core is rebuilt, and why that is safe only on this path.
            ForgetDuelResult();
            ClearEndNotice();
            engine::RestartDuel();
            seen_hand_[0] = seen_hand_[1] = 0;
            draw_anims_.clear();
            ResetBattleLog();
        } else if (act == 3) {
            // Nothing to announce — whatever ended this duel has already told the
            // room (CLKOUT, FF, FFD), and a room that is gone is not listening.
            //
            // The one thing the other player may still be waiting on is a
            // rematch: withdraw ours if we asked, and say we are going, so
            // their result screen reads "<name> left" at once. A no-op unless
            // both builds have the one-click rematch.
            if (is_net) mplobby::RematchCancel();
            LeaveDuel(app, /*announce=*/false);
        }
        return;                          // `this` may be mid-transition now
    }

    const int r = ui::skin::DpPrompt("##forfeit_layer", title, body, labels, nlabels,
                                     /*danger=*/0, r_cx);

    // ── The ASK ──────────────────────────────────────────────────────────────
    // Walking out — of the match, or of a single duel — is a loss, written
    // here because this is the frame that knows it (solo duels and an
    // already-recorded duel are refused inside; the recording gets its
    // result line from the same call). The room is told NOW, with the same
    // line LeaveDuelNow used to send on the way out, and the forfeiting
    // player then gets the result screen like everyone else: DEFEAT, the
    // SAVE REPLAY row, and a Leave that does what the forfeit used to do
    // at once (LeaveDuel with nothing left to announce).
    auto forfeit_to_result = [&](bool whole_match) {
        RecordDuelResultOnce(-1);
        // No room to tell and no opponent to have lost to: leave as before.
        if (engine::GetNetRole() == 0) { LeaveDuel(app, /*announce=*/true); return; }
        std::string ff;
        if (engine::IsTagDuel()) {
            ff = "FFT " + std::to_string(engine::TagTeam()) + " ";
        } else {
            ff = "FF ";
        }
        ff += ui::host_dialog::SavedNickname();
        net::lan::HostSend(ff);
        g_self_ff_epoch = engine::DuelEpoch();
        g_self_ff_match = whole_match;
        // We stay on this screen now, so the core must not be run any further
        // from here: a forfeiting HOST would otherwise go on playing the duel
        // out and relaying it to the player who has just won.
        StopDrivingDuel();
        verdict_.Clear();
        forfeit_ask_    = false;
        forfeit_notice_ = true;
    };
    if (match_mode) {
        if (r == 0) {
            // Concede the DUEL. Tell the room which SEAT went down — a name
            // cannot be converted into a score — then treat it exactly like a
            // conceded duel arriving from the other side, so both machines run
            // the same code and cannot reach different scores.
            const int me_core = engine::LocalSeat();
            char line[64];
            std::snprintf(line, sizeof(line), "FFD %d %s", me_core,
                          ui::host_dialog::SavedNickname());
            net::lan::HostSend(line);
            StopDrivingDuel();               // conceded: this duel is played no further
            forfeit_ask_     = false;
            verdict_.ffd_seat        = me_core;
            // OUR OWN click, which is provisional on a guest: the other player
            // may have conceded in the same round trip and the host may have
            // taken theirs. The relayed result corrects us if so. On a host this
            // IS the host's word, so it is authoritative there.
            verdict_.match_continues =
                !ScoreFinishedDuel(me_core, engine::GetNetRole() != 2);
            forfeit_notice_  = true;
            return;
        }
        if (r == 1) { forfeit_to_result(true); return; }   // the whole match
        if (r == 2) { forfeit_ask_ = false; return; }
    } else {
        if (r == 0) { forfeit_to_result(false); return; }
        if (r == 1) { forfeit_ask_ = false; return; }
    }

    // Escape is Cancel — and does nothing on the notice, which has no "no". No
    // Enter-is-Yes either: this is destructive, and a player mashing Enter
    // through a prompt should not lose the duel to it.
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        forfeit_ask_ = false;
        ui::skin::ClaimEscape();   // this press answered the prompt; nothing else acts on it
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// RenderTurnClock — a chess clock for the duel, in the strip between the chain
// toggles and the life bars.
//
// ── What it measures ─────────────────────────────────────────────────────────
// Each player gets the lobby's Time Limit in SECONDS, PER TURN, and the clock
// that runs is the one belonging to whoever the CORE is waiting on. That is the
// whole rule, and it gives Aimer both halves of what he asked for: an opponent who
// sits on a chain window during your turn burns THEIR time, and you lose none of
// yours while they think ("players dont lose time during their opponent's idle
// and opponents actions").
//
// Three prompts name a seat — chain, battle, idle — and those are the ones the
// clock charges. The rest (card select, placement, effect yes/no...) are armed
// only for the client that can answer them, so the engine has no seat to report
// for them; the clock simply does not run during those. That errs toward not
// charging, which is the right direction for a rule that ends duels.
//
// ── Who owns it ──────────────────────────────────────────────────────────────
// The HOST, because it runs the only rules core and is therefore the only side
// that can say whose prompt is genuinely pending. It broadcasts CLK four times a
// second; a guest counts down locally so the display is smooth and snaps to the
// host's numbers as they arrive. Zero is called by the host alone (CLKOUT), so
// two clients can never disagree about who lost.
//
// A Test Duel has no clock at all — engine::TurnClockSeconds() is 0, because a
// test duel's options never asked for one.
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderTurnClock(ImDrawList* dl, float x0, float x1, float y, float h) {
    const int limit = engine::TurnClockSeconds();
    if (limit <= 0) return;                    // no clock in this duel
    if (x1 - x0 < S(60.0f)) return;            // no room to say anything honest

    duel::State& st = duel::Current();
    const int role  = engine::GetNetRole();    // 0 solo, 1 host, 2 guest
    const int me    = engine::LocalSeat();
    const int foe   = 1 - me;

    // ── Reset ────────────────────────────────────────────────────────────────
    // A new duel, or a new turn. Both sides go back to full on a turn change:
    // the limit is per TURN, so the player who just spent three minutes thinking
    // through yours starts their own with the whole allowance. Aimer: "after end
    // phasing and it shifting to next person's turn the timer resets."
    const uint64_t ep = engine::DuelEpoch();
    if (ep != clock_epoch_ || st.turn != clock_turn_) {
        clock_epoch_ = ep;
        clock_turn_  = st.turn;
        clock_[0] = clock_[1] = (float)limit;
        clock_send_ = 0.0f;
    }

    // ── Whose clock is running ───────────────────────────────────────────────
    // The seat-bearing prompts, most specific first: a chain window opened during
    // someone else's battle step belongs to whoever must answer it, not to the
    // turn player.
    int charged = engine::ChainPromptSeat();
    if (charged < 0) charged = engine::BattlePromptSeat();
    if (charged < 0) charged = engine::IdlePromptSeat();
    // Nothing is being waited on: the core is resolving, or the screen is pacing
    // a chain for the eye, or the entry curtain is still down. Charge nobody.
    if (engine::PaceActive()) charged = -1;
    // The duel is over (a result is up, or a forfeit has stopped it): nobody's
    // clock runs on a finished board, and it must never call time on one — a
    // CLKOUT sent now would land on the other player's VICTORY screen.
    // (duel_end_shown_: decided, but the result may still be a beat away — see g_fin_t.)
    const bool clock_done = forfeit_notice_ || duel_end_shown_ || DuelStopped();
    if (clock_done) charged = -1;

    // ── Tick ─────────────────────────────────────────────────────────────────
    float dt = ImGui::GetIO().DeltaTime;
    if (dt > 0.25f) dt = 0.25f;                // a hitch must not eat a turn
    if (charged == 0 || charged == 1) {
        clock_[charged] -= dt;
        if (clock_[charged] < 0.0f) clock_[charged] = 0.0f;
    }

    if (role == 2) {
        // Guest: the local countdown above is only for smoothness between
        // packets. The host's numbers are the truth and overwrite it.
        if (g_in.clk_have) {
            g_in.clk_have = false;
            clock_[0] = g_in.clk_left[0];
            clock_[1] = g_in.clk_left[1];
        }
    } else if (role == 1) {
        // Host: publish, and call zero.
        clock_send_ -= dt;
        if (clock_send_ <= 0.0f) {
            clock_send_ = 0.25f;
            char b[64];
            std::snprintf(b, sizeof(b), "CLK %.2f %.2f", clock_[0], clock_[1]);
            net::lan::HostSend(b);
        }
        if (g_in.timeout_seat < 0 && !clock_done) {
            for (int p = 0; p < 2; ++p) {
                if (clock_[p] > 0.0f) continue;
                char b[32];
                std::snprintf(b, sizeof(b), "CLKOUT %d", p);
                net::lan::HostSend(b);       // tell the room before acting on it
                g_in.timeout_seat = p;          // and the notice picks it up here
                StopDrivingDuel();              // the core is not told; stop running it
                break;
            }
        }
    }

    // ── Draw ─────────────────────────────────────────────────────────────────
    // One line, blue then red, meeting at a centre point. Each half drains from
    // its OUTER edge inward, so a full clock reaches the ends of the widget and
    // an empty one has nothing left at the middle. Blue is the local player and
    // sits on the left, matching the life bar it is next to.
    const float w  = x1 - x0;
    const float cx = (x0 + x1) * 0.5f;

    const float f_me  = (clock_[me]  > 0.0f) ? clock_[me]  / (float)limit : 0.0f;
    const float f_foe = (clock_[foe] > 0.0f) ? clock_[foe] / (float)limit : 0.0f;

    // The numerals, in the life bars' own face — Aimer asked for the same
    // characters, and these sit directly beside those.
    ImFont* nf = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
    auto secs = [](float v) { int n = (int)(v + 0.999f); return n < 0 ? 0 : n; };

    // ── Vertical layout, built UP from the life bars' bottom edge ────────────
    //
    // Not centred on the band: the band is the bars' own height and the three
    // stacked pieces here are taller than it, so centring pushed the caption up
    // into the window's padding. Aligning the LINE with the bottom of the bars
    // instead is what makes the clock read as part of that strip rather than as
    // a widget parked beside it — the one edge the eye actually pairs them on.
    // The numerals then sit above the line, in the bars' own vertical span, and
    // the caption goes UNDER the whole thing, into the clear space between the
    // strip and the mat.
    const float half   = w * 0.5f;
    const float csz    = S(9.0f);        // caption
    const float nsz    = S(15.0f);       // numerals
    const float line_h = S(7.0f);
    const float line_y = y + h - line_h;
    const float num_y  = line_y - S(4.0f) - nsz;
    const float cap_y  = line_y + line_h + S(3.0f);
    const float pinch  = S(3.0f);        // the two halves stop short of each other

    // The track both halves drain along: always drawn, so an empty clock reads as
    // spent rather than as a widget that vanished.
    dl->AddRectFilled(ImVec2(x0, line_y), ImVec2(x1, line_y + line_h),
                      theme::U32(theme::HEX_BLACK, 0.55f), line_h * 0.5f);

    // Low-time breath. Only on the half that is actually running, and only under
    // ten seconds: a clock that pulses while nobody's clock is moving is noise.
    const float pulse = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 6.0f);
    auto alpha_for = [&](int seat) {
        if (seat != charged)              return 0.55f;          // idle side, dimmed
        if (clock_[seat] <= 10.0f)        return 0.55f + 0.45f * pulse;
        return 0.92f;
    };

    // Blue, left half, draining right-to-left toward the centre... which is to
    // say its REMAINING length is anchored AT the centre and its outer end is
    // what recedes. That is the direction Aimer described ("dissipated from the
    // outer edge and towards the center point").
    if (f_me > 0.001f) {
        const float len = (half - pinch) * f_me;
        dl->AddRectFilled(ImVec2(cx - pinch - len, line_y),
                          ImVec2(cx - pinch,       line_y + line_h),
                          theme::U32(0x4A9EFF, alpha_for(me)), line_h * 0.5f);
    }
    if (f_foe > 0.001f) {
        const float len = (half - pinch) * f_foe;
        dl->AddRectFilled(ImVec2(cx + pinch,       line_y),
                          ImVec2(cx + pinch + len, line_y + line_h),
                          theme::U32(0xFF3A4A, alpha_for(foe)), line_h * 0.5f);
    }

    // The numbers, over their own halves.
    auto numeral = [&](float ncx, int seat) {
        char nb[16]; std::snprintf(nb, sizeof(nb), "%d", secs(clock_[seat]));
        ImVec2 ts = nf->CalcTextSizeA(nsz, FLT_MAX, 0.0f, nb);
        const bool live = (seat == charged);
        const bool low  = live && clock_[seat] <= 10.0f;
        // The same engrave the LP counters use (0.30 / 0.36), for the same
        // reason they use it: at this size the default rim is a black halo
        // rather than an engraved edge.
        duelui::GoldText(dl, nf, nsz, ImVec2(ncx - ts.x * 0.5f, num_y), nb,
                         live ? duelui::GOLD_HI : duelui::GOLD_MID,
                         low  ? duelui::CRIMSON : (live ? duelui::GOLD : duelui::GOLD_DEEP),
                         true, 0.30f, 0.36f);
    };
    numeral(x0 + half * 0.5f, me);
    numeral(x1 - half * 0.5f, foe);

    // The caption, small and once. Without it a pair of numbers side by side
    // reads as a score.
    {
        ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();
        const char* cap = "TURN TIME";
        const float cw2 = ui::skin::TrackedTextWidth(lf, csz, cap, S(2.0f));
        ui::skin::TrackedText(dl, lf, csz, ImVec2(cx - cw2 * 0.5f, cap_y),
                              theme::U32(duelui::GOLD_MID, 0.75f), cap, S(2.0f));
    }
}

// ── Control buttons row (sits on top of the info panel) ───────────────────────
void ScreenDuel::RenderSidebar(App& app, float x, float y, float w, float h) {
    duel::State& st = duel::Current();
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    // Transparent: the plaques are the row. A row with fewer buttons than slots
    // (a replay shows only Exit) must not show the child's own fill beside them.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##duel_ctrl", ImVec2(w, h), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // ── Row layout: pack the buttons that actually EXIST ────────────────────
    // Restart and Draw are Test-Duel only, and the row used to place every button
    // at a fixed 1-of-4 slot — so a real duel drew Exit, a hole, a hole, and
    // Shuffle, with the gap reading as two icons that failed to load rather than
    // as two features that do not apply.
    //
    // Counting first and dividing by the count fills the row in both modes. The
    // icon inside each plaque is sized from the row HEIGHT, so it does not grow
    // with the wider face — the plaque just gets more room around it, and past a
    // threshold that room is spent on a label. A two-button row with "Forfeit"
    // and "Shuffle Hand" spelled out is a better use of the space than four
    // buttons' worth of margin.
    const int  n_btn = st.active_test ? 4 : 2;
    const float gap  = S(5.0f);
    float bw = (w - gap * (float)(n_btn - 1)) / (float)n_btn;
    float bh = h;
    int   slot_next = 0;   // packed position, assigned in draw order

    // One gilded icon plaque. Returns true on click. Hover → crimson glow + tip.
    // `idx` is now only an ImGui ID — position comes from the packing counter, so
    // a hidden button costs no space instead of leaving a hole.
    auto iconBtn = [&](int idx, ui::glyph::Glyph icon, const char* tip,
                       uint32_t accent) -> bool {
        float bx = x + (float)(slot_next++) * (bw + gap);
        ImVec2 mn(bx, y), mx(bx + bw, y + bh);
        ImGui::SetCursorScreenPos(mn);
        ImGui::PushID(idx);
        bool clicked = ImGui::InvisibleButton("##b", ImVec2(bw, bh));
        bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        duelui::Plaque(dl, mn, mx, hov ? duelui::CRIMSON : accent, S(6.0f));
        if (hov) dl->AddRect(mn, mx, theme::U32(duelui::GOLD_HI, 0.65f), S(6.0f), 0, S(1.6f));
        float isz = bh * 0.60f;
        float icx = (mn.x+mx.x)*0.5f, icy = (mn.y+mx.y)*0.5f;
        // Wide plaque (the packed two-button row) → icon and label side by side,
        // measured so the PAIR is centred rather than the icon alone. Narrow
        // plaque (the four-button test row) → icon only, exactly as before; the
        // tooltip still names it either way.
        ImFont* lblf = fonts::Caption ? fonts::Caption : ImGui::GetFont();
        const float lblsz = S(10.0f);
        const bool  wide  = (bw > isz * 2.6f);
        if (wide) {
            const float pad = S(6.0f);
            ImVec2 lts = lblf->CalcTextSizeA(lblsz, FLT_MAX, 0.0f, tip);
            const float total = isz + pad + lts.x;
            const float lx = icx - total * 0.5f;
            ui::glyph::Draw(dl, icon, ImVec2(lx, icy - isz*0.5f), isz);
            duelui::GoldText(dl, lblf, lblsz,
                             ImVec2(lx + isz + pad, icy - lts.y*0.5f),
                             tip, duelui::GOLD_HI, duelui::GOLD_BRNZ, false);
        } else {
            ui::glyph::Draw(dl, icon, ImVec2(icx-isz*0.5f, icy-isz*0.5f), isz);
        }
        return clicked;
    };

    // Exit, or Forfeit. In a REAL duel leaving IS conceding — the game does not
    // continue without you — so it asks first. A Test Duel is a sandbox you can
    // walk out of at any time, and asking there would be nagging, so it keeps the
    // old one-click behaviour and the old label.
    // A replay is nobody's duel to concede either: it leaves at once, like a test.
    const bool exit_plain = st.active_test || replay::Playing() || engine::IsSpectator();
    if (iconBtn(0, ui::glyph::Glyph::Exit, exit_plain ? "Exit" : "Forfeit",
                duelui::CRIMSON)) {
        if (exit_plain) LeaveDuel(app);
        else            forfeit_ask_ = true;
    }
    // Spectating: swap to the other player's side of the table. Only the view
    // changes — the board is re-seated under the other chair and every tracker
    // snaps to it (the same quiet re-sync a replay jump uses), and the public-only
    // rule is the same from either side.
    if (engine::IsSpectator() &&
        iconBtn(1, ui::glyph::Glyph::Shuffle, "Switch Side", duelui::GOLD_DEEP)) {
        if (engine::IsTagDuel()) engine::SetTagSeat(1 - engine::TagTeam(), 0);
        else                     engine::SetHostSeat(engine::LocalSeat());
        g_spec_switch = true;
    }
    // Restart / Draw are TEST-DUEL ONLY. In a live duel they would be cheating —
    // "Draw" hands you a free card, "Restart" wipes an opponent's game — and over
    // LAN neither is even coherent, since the other client never hears about it.
    // Shuffle Hand stays: it only reorders cards you already hold.
    if (st.active_test)
    if (iconBtn(1, ui::glyph::Glyph::Restart, "Restart", duelui::GOLD_DEEP)) {
        if (engine::DuelActive()) {
            // A restart does not run OnEnter — it rebuilds the core in place —
            // so the one place that lets go of the duel's result has to be
            // called here too. RestartDuel clears the ENGINE's half on its way
            // through StartDuel; without this the consume-latch stayed true and
            // the restarted duel's own ending would have been swallowed by it.
            //
            // Exactly the split all_screens.hpp promises cannot happen, found by
            // review rather than by a bug report. Both halves, one call.
            ForgetDuelResult();
            ClearEndNotice();
            engine::RestartDuel();
        } else {
            Board& you = st.players[0];
            int handn = (int)you.hand.size();
            for (auto& c : you.hand) you.deck.push_back(c);
            you.hand.clear();
            duel::Shuffle(0);
            duel::Draw(0, handn > 0 ? handn : 5);
        }
        seen_hand_[0] = seen_hand_[1] = 0;
        draw_anims_.clear();
        ResetBattleLog();   // restarting a duel clears the log too
    }
    // Draw: when the core is live, draw via the core (idle cmd 9) so the card is
    // fully registered and activatable. A client-only hand push was a phantom the
    // core never saw — rendered but unusable. Only fires at your idle Main Phase
    // (guarded engine-side); the pure-client hand test still uses the local draw.
    if (st.active_test)
    if (iconBtn(2, ui::glyph::Glyph::Draw, "Draw", duelui::GOLD_DEEP)) {
        if (engine::DuelActive()) engine::DrawCardIdle();
        else                      duel::Draw(0, 1);
    }
    // Shuffle Hand: when the core is live it MUST shuffle core-side (idle cmd 8),
    // so the core re-numbers its hand sequences and the client mirrors them via
    // MSG_SHUFFLE_HAND. A client-only std::shuffle here desynced the sequences the
    // core keys activate options to, making hand-card effects land on the wrong
    // card or vanish. The pure-client hand test (no core running) still uses the
    // local reorder, where there are no core sequences to desync from.
    //
    // Not shown in a replay: its hand is the recording's (a local reorder would
    // move cards out from under the sequences the stream uses), so the button
    // could only ever do nothing. Exit keeps its usual size and place.
    if (!engine::IsSpectator() && !replay::Playing() &&
        iconBtn(3, ui::glyph::Glyph::Shuffle, "Shuffle", duelui::GOLD_DEEP)) {
        if (engine::DuelActive()) engine::ShuffleHandIdle();
        else                      duel::ShuffleHand(0);
    }

    ImGui::EndChild();
}

// ── System (test-duel cheat) button + upward-expanding action panel ───────────
// Parked in the lower-right, between the player's hand and the screen edge. The
// panel grows UPWARD from the button so it never clips off the bottom. Actions
// are placeholders for now (logged + menu closes on click); real cheat hooks
// (spawn to hand/field, force effect, draw) get wired in later.

// Enumerate every MONSTER on your side that can be test-summoned, across all the
// zones it might sit in (hand, deck, extra, GY, banished). Each candidate carries
// the (controller, LOCATION_*, sequence) the core needs to resolve it. For pile
// vectors the core sequence equals the vector index (index 0 = bottom = seq 0);
// hand is kept in core-sequence order too (see the shuffle-sync handler), so the
// index is the sequence there as well.
void ScreenDuel::BuildSysSummonList(std::vector<SysSummonCand>& out) {
    out.clear();
    duel::State& st = duel::Current();
    duel::Board& b = st.players[0];   // your side only
    auto add_pile = [&](const std::vector<duel::CardInst>& pile, uint16_t loc) {
        for (int i = 0; i < (int)pile.size(); ++i) {
            const Card* c = card_db::Find(pile[i].id);
            if (!c || !c->isMonster()) continue;
            out.push_back(SysSummonCand{ 0, loc, (uint16_t)i, pile[i].id });
        }
    };
    add_pile(b.hand,   0x02);   // HAND
    add_pile(b.deck,   0x01);   // DECK
    add_pile(b.extra,  0x40);   // EXTRA
    add_pile(b.grave,  0x10);   // GRAVE
    add_pile(b.banish, 0x20);   // REMOVED (banished)
}

// The combined all-zones monster picker. A scrollable grid of every candidate from
// BuildSysSummonList; clicking one arms placement mode (then you click an empty
// monster zone on the mat to summon it there).
void ScreenDuel::RenderSysSummonBrowser(App& app, float sw, float sh) {
    (void)app;
    if (!sys_summon_browse_) { g_sys_browser_rect = ImVec4(0, 0, 0, 0); return; }
    g_sys_ui_open = true;       // never lowers it; RenderSystemMenu set the base

    std::vector<SysSummonCand> cands;
    BuildSysSummonList(cands);

    const float cw = S(74.0f), ch = cw * 86.0f / 59.0f;
    const float gap = S(10.0f), tag_h = S(14.0f);
    const float cell_w = cw + gap;
    const float innerpad = S(12.0f), head_h = S(30.0f);

    float box_w = std::min(sw * 0.86f, S(760.0f));
    float box_h = std::min(sh * 0.82f, S(560.0f));
    float px = (sw - box_w) * 0.5f;
    float py = (sh - box_h) * 0.5f;

    // A real ImGui window (like the pile browser): this gives it its own input
    // layer above the board — so clicks land on the window, not the cards behind —
    // and ImGui handles dragging it around. NoSavedSettings keeps it from persisting
    // across runs; it re-centers each time it opens (Appearing).
    ImGui::SetNextWindowPos(ImVec2(px, py), ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(ImVec2(box_w, box_h), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(innerpad, innerpad));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(8.f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::U32(0x161214, 0.98f));
    ImGui::PushStyleColor(ImGuiCol_Border,  theme::U32(theme::HEX_GOLD, 0.55f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, S(2.0f));

    bool open = true;
    ImGui::Begin("Summon to Field##syssum", &open,
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoSavedSettings);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    ImVec2 ws = ImGui::GetWindowSize();
    // Published for the board/hand hit tests. ImGui already keeps clicks off the
    // cards behind a real window, but the zones and piles hit-test from raw mouse
    // position and would otherwise glow and answer straight through it.
    g_sys_browser_rect = ImVec4(wp.x, wp.y, wp.x + ws.x, wp.y + ws.y);
    ImGuiIO& io = ImGui::GetIO();

    // Header.
    ImFont* hf = fonts::Serif ? fonts::Serif : ImGui::GetFont();
    dl->AddText(hf, S(15.0f), ImVec2(wp.x + innerpad, wp.y + S(7.0f)),
                theme::U32(theme::HEX_GOLD), "Pick a monster to summon");

    // Scroll strip for the grid.
    ImGui::SetCursorPos(ImVec2(innerpad, head_h + S(4.0f)));
    ImGui::BeginChild("##syssum_scroll",
                      ImVec2(ws.x - innerpad * 2.0f, ws.y - head_h - innerpad * 2.0f),
                      false, ImGuiWindowFlags_None);

    ImDrawList* cdl = ImGui::GetWindowDrawList();
    float avail_w = ImGui::GetContentRegionAvail().x;
    int cols = std::max(1, (int)(avail_w / cell_w));

    auto zone_tag = [](uint16_t loc) -> const char* {
        switch (loc) { case 0x02: return "Hand"; case 0x01: return "Deck";
                       case 0x40: return "Extra"; case 0x10: return "GY";
                       case 0x20: return "Banish"; default: return "?"; }
    };

    if (cands.empty()) {
        ImGui::SetCursorPos(ImVec2(S(6.f), S(20.f)));
        ImGui::TextColored(ImVec4(0.7f,0.7f,0.78f,1.0f), "No monsters available to summon.");
    } else {
        // Explicit per-cell placement. The old SameLine/Dummy flow let ImGui's item
        // rectangles drift from where the cards were drawn, so a click could register
        // on a NEIGHBOUR's button even though the hover-preview showed the card under
        // the cursor — you'd summon the wrong (nearby) monster. Positioning every cell
        // with SetCursorPos guarantees each button's hit-rect is exactly the drawn card.
        const float row_pitch = ch + tag_h + gap;
        const float col0 = ImGui::GetCursorPosX();   // content-space origin (scroll-aware)
        const float row0 = ImGui::GetCursorPosY();
        for (int i = 0; i < (int)cands.size(); ++i) {
            int cix = i % cols, ciy = i / cols;
            ImGui::SetCursorPos(ImVec2(col0 + cix * cell_w, row0 + ciy * row_pitch));
            ImVec2 cur = ImGui::GetCursorScreenPos();

            ImGui::PushID(9000 + i);
            bool clk = ImGui::InvisibleButton("##sc", ImVec2(cw, ch));
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();

            int tw=0, th=0; ImTextureID tex = textures::Get(cands[i].code, &tw, &th);
            ImVec2 cmx(cur.x + cw, cur.y + ch);
            if (tex) DrawCardFit(cdl, tex, tw, th, cur, cmx);
            else     cdl->AddRectFilled(cur, cmx, theme::U32(0x241830), S(4.f));
            if (hov) { cdl->AddRect(cur, cmx, theme::U32(duelui::GOLD_HI, 0.9f), S(3.f), 0, S(2.f));
                       next_hover_ = cands[i].code; }

            ImFont* tf = fonts::Caption ? fonts::Caption : ImGui::GetFont();
            const char* zt = zone_tag(cands[i].loc);
            ImVec2 ts = tf->CalcTextSizeA(S(9.0f), FLT_MAX, 0.0f, zt);
            cdl->AddText(tf, S(9.0f), ImVec2(cur.x + (cw - ts.x) * 0.5f, cmx.y + S(1.0f)),
                         theme::U32(duelui::PARCH_DIM), zt);

            if (clk) {
                // Summon with a position MASK, not a single position: when more than
                // one bit is set the core runs its OWN standard battle-position prompt
                // (MSG_SELECT_POSITION) — the same one every normal summon uses. Link
                // monsters can only be face-up attack, so they get just that bit (no
                // prompt). Non-Link get face-up ATK / face-up DEF / face-down DEF.
                const Card* pc = card_db::Find(cands[i].code);
                bool is_link = pc && (pc->type_raw & TYPE_LINK);
                uint8_t posmask = is_link ? 0x1              // POS_FACEUP_ATTACK
                                          : (0x1 | 0x4 | 0x8); // +FACEUP_DEF +FACEDOWN_DEF
                // Summon BY CODE: the board's pile vectors are tracked by id, so their
                // index no longer equals the core's live sequence after draws (and
                // duplicates), which made the seq-based call summon a neighbouring card.
                // Resolving the code to the core's real sequence fixes that; the board
                // index is passed only as a fallback.
                engine::SummonToFieldIdleByCode(cands[i].con, cands[i].loc, cands[i].code,
                                                posmask, /*zone=*/0xff, cands[i].seq);
                sys_summon_browse_ = false;
            }
        }
        // Commit the full grid height so the child scrolls to the last row.
        int rows = ((int)cands.size() + cols - 1) / cols;
        ImGui::SetCursorPos(ImVec2(col0, row0 + rows * row_pitch));
        ImGui::Dummy(ImVec2(cell_w, tag_h));
    }
    (void)io;
    ImGui::EndChild();

    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);

    // Close via the window's [x] (open==false) or after a pick.
    if (!open) sys_summon_browse_ = false;
}


void ScreenDuel::RenderSystemMenu(App& app, float sw, float sh) {
    (void)app;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Whole pixels, side and corner alike: on fractional ones the gold border
    // fell differently on each edge and the square looked a little off true.
    const float bsz = std::round(S(46.0f));
    // Tucked into the bottom-right corner so it's out of the way of the hand and
    // phase controls (it used to sit further in, over the plaque border).
    float bx = std::floor(sw - bsz - S(16.0f));
    float by = std::floor(sh - bsz - S(16.0f));
    ImVec2 bmn(bx, by), bmx(bx + bsz, by + bsz);
    // Publish the button's rect for the board and hand hit tests (see
    // PointerInSystemUi). The panel's rect is published below when it is open,
    // and cleared here so closing the menu releases the area on the next frame.
    g_sys_btn_rect   = ImVec4(bmn.x, bmn.y, bmx.x, bmx.y);
    g_sys_panel_rect = ImVec4(0, 0, 0, 0);
    // Base value for the frame. The browser pass below may raise it again; it
    // runs after this one, so the order is right.
    g_sys_ui_open    = sys_menu_open_;

    bool anyHover = false;

    // The button itself — same gilded plaque idiom as the top-left sidebar.
    ImGui::SetCursorScreenPos(bmn);
    ImGui::PushID("sysbtn");
    bool btnClick = ImGui::InvisibleButton("##sys", ImVec2(bsz, bsz));
    bool btnHov   = ImGui::IsItemHovered();
    ImGui::PopID();
    anyHover |= btnHov;
    duelui::Plaque(dl, bmn, bmx,
                   (btnHov || sys_menu_open_) ? duelui::CRIMSON : duelui::GOLD_DEEP, S(6.0f));
    if (btnHov || sys_menu_open_)
        dl->AddRect(bmn, bmx, theme::U32(duelui::GOLD_HI, 0.65f), S(6.0f), 0, S(1.6f));
    {
        // Drawn, like the Exit/Restart/Draw/Shuffle symbols: no picture file.
        // The semibold cut, a touch smaller and spaced out: Cinzel's capitals
        // are tall and narrow, and close-set at this size SYS read as a word
        // stretched upward rather than a mark sitting square in its box.
        ImFont* cf = fonts::Label ? fonts::Label : (fonts::Caption ? fonts::Caption : ImGui::GetFont());
        ui::glyph::Label(dl, cf, bsz * 0.27f,
                         ImVec2((bmn.x+bmx.x)*0.5f, (bmn.y+bmx.y)*0.5f), "SYS", 1.0f, 0.10f);
    }
    if (btnClick) sys_menu_open_ = !sys_menu_open_;

    // Action panel.
    if (sys_menu_open_) {
        // Stage 1: only the working action is shown. More get added as they're wired.
        static const char* kActions[] = {
            "Summon to Field", "Roll 2 Dice", "Toss a Coin",
        };
        const int N = (int)(sizeof(kActions) / sizeof(kActions[0]));
        // +20% on the option rows / header / padding (they read too small).
        const float row_h = S(20.4f), gap = S(2.4f), pad = S(4.8f), head = S(16.8f);
        float box_w  = S(124.8f);
        float box_h  = head + pad + N * row_h + (N - 1) * gap + pad;
        // Button is in the bottom-right corner, so the panel opens UP and to the
        // LEFT (its bottom-RIGHT corner sits just above the button) — otherwise it
        // would clip off the right/bottom screen edges.
        float box_x1 = bx + bsz;
        float box_x0 = box_x1 - box_w;
        float box_y1 = by - S(6.0f);
        float box_y0 = box_y1 - box_h;
        ImVec2 mn(box_x0, box_y0), mx(box_x1, box_y1);
        g_sys_panel_rect = ImVec4(mn.x, mn.y, mx.x, mx.y);

        // Solid dark window so the options read clearly (was mostly transparent).
        dl->AddRectFilled(mn, mx, IM_COL32(24, 24, 28, 240), S(5.0f));
        dl->AddRect(mn, mx, theme::U32(duelui::GOLD_HI, 0.55f), S(5.0f), 0, S(1.2f));

        ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();
        duelui::GoldText(dl, lf, S(9.6f), ImVec2(mn.x + pad + S(1), mn.y + S(3)), "SYSTEM");

        // The panel lies over the board, whose zones and piles were submitted first and
        // so take the press from any button here. Its rows are tested directly instead.
        static int pressed = -1;
        const ImVec2 mp = ImGui::GetIO().MousePos;
        const bool reach = !settings::PointerInPanel() &&
                           ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        anyHover |= reach && PointInRect4(mp, g_sys_panel_rect);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) pressed = -1;

        float ry = mn.y + head + pad;
        for (int i = 0; i < N; ++i) {
            ImVec2 rmn(mn.x + pad, ry), rmx(mx.x - pad, ry + row_h);
            const bool rh = reach && PointInRect4(mp, ImVec4(rmn.x, rmn.y, rmx.x, rmx.y));
            if (rh && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) pressed = i;
            const bool rc = rh && pressed == i && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
            if (rc) pressed = -1;
            // Opaque-ish gray button, separated by a thin gold line.
            dl->AddRectFilled(rmn, rmx,
                rh ? IM_COL32(70, 70, 82, 235) : IM_COL32(48, 48, 58, 205), S(3.0f));
            dl->AddRect(rmn, rmx, theme::U32(duelui::GOLD_HI, rh ? 0.85f : 0.60f),
                        S(3.0f), 0, S(1.0f));
            ImFont* cf = fonts::Serif ? fonts::Serif : ImGui::GetFont();
            float fsz = S(9.6f);
            ImVec2 ts = cf->CalcTextSizeA(fsz, FLT_MAX, 0.0f, kActions[i]);
            dl->AddText(cf, fsz, ImVec2(rmn.x + S(5), (rmn.y + rmx.y) * 0.5f - ts.y * 0.5f),
                        theme::U32(rh ? duelui::PARCH : duelui::PARCH_DIM), kActions[i]);
            if (rc) {
                // Open the combined all-zones monster picker. Picking a card there
                // summons it and the core runs its normal zone-select prompt.
                if (i == 0) {
                    sys_summon_browse_ = true;
                } else {
                    // Only for show: thrown over the board with a result of its own,
                    // so neither the duel nor its random numbers know about it.
                    static std::mt19937 luck{ std::random_device{}() };
                    auto pick = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(luck); };
                    if (i == 1) dfx::Toss(true,  { pick(1, 6), pick(1, 6) }, true);
                    else        dfx::Toss(false, { pick(0, 1) }, true);
                }
                sys_menu_open_ = false;
            }
            ry += row_h + gap;
        }
    }

    // A click anywhere outside the button or its panel dismisses the menu.
    if (sys_menu_open_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !anyHover)
        sys_menu_open_ = false;
}

// ── Card-activation pop-up ("show card") ──────────────────────────────────────
// SummonFlashColor moved to screen_duel_internal.hpp (shared with the FX pass).

// The ember burst, its particle update, the card activation glow and the summon
// bloom now live in screen_duel_fx.cpp. SummonFlashColor and StyleForKind stayed
// shared and moved to screen_duel_internal.hpp.

// The five Extra-Deck summon cut-ins (Ritual/Fusion/Synchro/Link/Xyz) live in
// screen_duel_cutins.cpp.

// Report whether the board cell at (con, loc, seq) is mid confirm-reveal flip. If so,
// returns the code to show, the horizontal squash (1 = full width, 0 = edge-on), and
// whether the FRONT (true) or the card back (false) is showing at this instant.
// Timeline: flip up (back→front), hold face-up, flip back down (front→back).
bool ScreenDuel::ConfirmFlipAt(uint8_t con, uint8_t loc, uint32_t seq,
                               uint32_t& out_code, float& out_scaleX,
                               bool& out_show_front) const {
    const float UP = 0.18f, HOLD_END = 0.98f, DOWN = 1.16f;
    for (const auto& f : confirm_flips_) {
        if (f.con != con || f.loc != loc || f.seq != seq) continue;
        float t = f.t, sx = 1.0f; bool front = false;
        if (t < UP) {                                  // flipping up
            float h = t / UP;
            if (h < 0.5f) { sx = 1.0f - h * 2.0f;       front = false; }  // back shrinks
            else          { sx = (h - 0.5f) * 2.0f;     front = true;  }  // front grows
        } else if (t < HOLD_END) {                     // held face-up
            sx = 1.0f; front = true;
        } else if (t < DOWN) {                         // flipping back down
            float h = (t - HOLD_END) / (DOWN - HOLD_END);
            if (h < 0.5f) { sx = 1.0f - h * 2.0f;       front = true;  }  // front shrinks
            else          { sx = (h - 0.5f) * 2.0f;     front = false; }  // back grows
        } else {
            return false;                              // finished this frame
        }
        out_code = f.code; out_scaleX = sx; out_show_front = front;
        return true;
    }
    return false;
}

void ScreenDuel::RenderCardReveal(ImDrawList* /*bg*/) {
    if (reveal_t_ < 0.0f || reveal_codes_.empty()) return;
    // Draw on the foreground list so the reveal sits above the whole board.
    ImDrawList* dl = ImGui::GetForegroundDrawList();

    int n = (int)reveal_codes_.size();
    if (n > 12) n = 12;

    // Excavate ONE card at a time, all at the SAME spot on top of the deck: the top
    // card flips face-up, holds a beat, sets back down; then the next; and so on.
    // Each card owns a time SLOT; only the current one is ever on screen.
    const float SLOT = 0.52f;                 // seconds per card
    int i = (int)(reveal_t_ / SLOT);          // which card is flipping now
    if (i >= n) { reveal_t_ = -1.0f; return; }
    float u = (reveal_t_ - (float)i * SLOT) / SLOT;   // 0..1 within this card's slot

    // Flip timeline within the slot: up (back→front), hold face-up, down (front→back).
    float sx; bool front;
    if (u < 0.30f) {                          // flipping up
        float h = u / 0.30f;
        if (h < 0.5f) { sx = 1.0f - h * 2.0f; front = false; }  // back shrinks to edge-on
        else          { sx = (h - 0.5f) * 2.0f; front = true; } // front opens up
    } else if (u < 0.70f) {                   // held face-up
        sx = 1.0f; front = true;
    } else {                                  // flipping back down
        float h = (u - 0.70f) / 0.30f;
        if (h < 0.5f) { sx = 1.0f - h * 2.0f; front = true;  }  // front shrinks
        else          { sx = (h - 0.5f) * 2.0f; front = false; } // back closes
    }

    // Anchor exactly on the deck pile — the card never moves, it only flips in place.
    uint8_t con = engine::RevealController() & 1;
    uint8_t loc = engine::RevealLocation();
    float dx = (loc == 0x40) ? extra_pile_x_[con] : deck_pile_x_[con];
    float dy = (loc == 0x40) ? extra_pile_y_[con] : deck_pile_y_[con];
    if (loc == 0x02) {
        // A card revealed from a HAND (shown to spectators only): at the middle
        // of its owner's edge of the board, beside the hand it came from.
        const bool bottom = ((int)con == engine::LocalSeat());
        dx = mat_x_ + mat_w_ * 0.5f;
        dy = mat_y_ + mat_h_ * (bottom ? 0.80f : 0.20f);
    }
    if (dx == 0.0f && dy == 0.0f) return;     // pile not laid out yet → skip this frame

    // From the Deck or the Extra Deck: flip it on the pile's own top card — its
    // projected quad in 3D, its zone rect in Top Down — so it lies on the mat in
    // the board's perspective at exactly the pile's size. The turn is about the
    // card's own vertical centre line: each edge of the quad closes toward the
    // middle of that edge. (It used to be a flat upright rectangle of a fixed
    // fraction of the mat, the wrong shape in 3D and the wrong size in either.)
    const int pk = (loc == 0x40) ? 1 : (loc == 0x01 ? 0 : -1);
    if (pk >= 0 && g_pile_top_ok[pk][con]) {
        const ImVec2* q0 = g_pile_top_q[pk][con];
        auto squash = [&](const ImVec2& l, const ImVec2& r, ImVec2& lo, ImVec2& ro) {
            const ImVec2 m((l.x + r.x) * 0.5f, (l.y + r.y) * 0.5f);
            lo = ImVec2(m.x + (l.x - m.x) * sx, m.y + (l.y - m.y) * sx);
            ro = ImVec2(m.x + (r.x - m.x) * sx, m.y + (r.y - m.y) * sx);
        };
        ImVec2 q[4];
        squash(q0[0], q0[1], q[0], q[1]);    // top edge
        squash(q0[3], q0[2], q[3], q[2]);    // bottom edge
        const float qh = std::fabs(((q0[3].y + q0[2].y) - (q0[0].y + q0[1].y)) * 0.5f);
        // Soft shadow under it while it's up.
        if (sx > 0.15f) {
            const ImVec2 o(0.0f, S(3.0f));
            dl->AddQuadFilled(ImVec2(q[0].x + o.x, q[0].y + o.y), ImVec2(q[1].x + o.x, q[1].y + o.y),
                              ImVec2(q[2].x + o.x, q[2].y + o.y), ImVec2(q[3].x + o.x, q[3].y + o.y),
                              theme::U32(theme::HEX_BLACK, 0.45f));
        }
        // The opponent's cards face them: turned half a turn, as on the board.
        const bool turned = (con != engine::LocalSeat());
        const ImVec2 u0 = turned ? ImVec2(1, 1) : ImVec2(0, 0), u1 = turned ? ImVec2(0, 1) : ImVec2(1, 0);
        const ImVec2 u2 = turned ? ImVec2(0, 0) : ImVec2(1, 1), u3 = turned ? ImVec2(1, 0) : ImVec2(0, 1);
        ImTextureID tex = 0;
        if (front) { int tw = 0, th = 0; tex = textures::Get(reveal_codes_[i], &tw, &th); }
        else       { int bw2 = 0, bh2 = 0; tex = CardBack(qh, &bw2, &bh2); }
        if (tex) dl->AddImageQuad(tex, q[0], q[1], q[2], q[3], u0, u1, u2, u3, IM_COL32_WHITE);
        else     dl->AddQuadFilled(q[0], q[1], q[2], q[3], theme::U32(front ? 0x241830 : 0x1A1226));
        dl->AddQuad(q[0], q[1], q[2], q[3], theme::U32(theme::HEX_GOLD, 0.7f), S(1.4f));
        return;
    }

    // From a hand (spectators): size to match the deck card (lifted a hair so it reads as sitting on top).
    float chh  = mat_h_ * 0.155f;
    float cwid = chh * (59.0f / 86.0f);
    float diry = (dy < mat_y_ + mat_h_ * 0.5f) ? 1.0f : -1.0f;
    float cy   = dy + diry * (chh * 0.10f);
    float hw = cwid * 0.5f * sx, hh = chh * 0.5f;
    ImVec2 pmn(dx - hw, cy - hh), pmx(dx + hw, cy + hh);

    // Soft shadow under it while it's up.
    if (sx > 0.15f)
        dl->AddRectFilled(ImVec2(pmn.x - S(2), pmn.y + S(3)), ImVec2(pmx.x + S(2), pmx.y + S(5)),
                          theme::U32(theme::HEX_BLACK, 0.45f), S(3.f));
    if (front) {                              // opened: the real face
        int tw=0, th=0; ImTextureID tex = textures::Get(reveal_codes_[i], &tw, &th);
        if (tex) DrawCardFit(dl, tex, tw, th, pmn, pmx, IM_COL32_WHITE, con != engine::LocalSeat());
        else { dl->AddRectFilled(pmn, pmx, theme::U32(0x241830), S(3.f));
               dl->AddRect(pmn, pmx, theme::U32(theme::HEX_GOLD), S(3.f), 0, S(1.2f)); }
    } else {                                  // edge-on / closing: card back
        int bw2=0, bh2=0; ImTextureID back = CardBack(pmx.y - pmn.y, &bw2, &bh2);
        if (back) DrawCardFit(dl, back, bw2, bh2, pmn, pmx, IM_COL32_WHITE);
        else dl->AddRectFilled(pmn, pmx, theme::U32(0x1A1226), S(3.f));
    }
    dl->AddRect(pmn, pmx, theme::U32(theme::HEX_GOLD, 0.7f), S(3.f), 0, S(1.4f));
}

void ScreenDuel::RenderPhaseSlide(ImDrawList* /*bg*/) {
    // ── Turn banner ──────────────────────────────────────────────────────────
    // "YOUR TURN" / "OPPONENT'S TURN" with the turn number, on the same recipe
    // as the phase slide below (deep band, gold frame, accent rule, true-white
    // lettering on fonts::Label) so the two read as one system. It sits one band
    // ABOVE the phase slide's line rather than on it: a new turn and its Draw
    // Phase are announced within a frame of each other, and stacked they read as
    // a heading and its first line instead of fighting for the same spot.
    //
    // Yours sweeps in from the left and the opponent's from the right — the
    // direction says whose it is before the words do. Pure drawing on the
    // foreground list: no item is submitted, so it cannot take a click, and it is
    // never drawn while the entry curtain is up (its clock is held there too).
    if (g_turn_banner.t >= 0.0f && !g_entry_hold && g_lpbar_bottom > 0.0f) {
        // ── A tag under the turn player's LP bar ─────────────────────────────
        // This was a large band across the middle of the mat, stacked above
        // the phase slide and outlasting it. Aimer: "very distracting and in a
        // bad spot ... should only show up right after the turn shift." It is
        // now a small tag that drops out from under the LP bar of whoever's
        // turn it is — the bar already lights for the turn player, so the eye
        // is led to the right side of the screen — and it is gone in under a
        // second, off the board entirely. Positions come from the LP bars as
        // drawn this frame, so it follows any window size.
        ImDrawList* tdl = ImGui::GetForegroundDrawList();
        const float tt = g_turn_banner.t;
        float ba = 1.0f, drop = 1.0f;
        if (tt < kTurnBannerIn) {
            const float f = tt / kTurnBannerIn;
            drop = 1.0f - (1.0f - f) * (1.0f - f);  ba = f;
        } else if (tt >= kTurnBannerIn + kTurnBannerHold) {
            const float f = (tt - kTurnBannerIn - kTurnBannerHold) / kTurnBannerOut;
            ba = 1.0f - f;  drop = 1.0f;
        }
        if (ba < 0.0f) ba = 0.0f; else if (ba > 1.0f) ba = 1.0f;

        const bool mine = g_turn_banner.show_mine;
        char tmain[40];
        std::snprintf(tmain, sizeof(tmain), mine ? "YOUR TURN  -  %d" : "OPPONENT'S TURN  -  %d",
                      g_turn_banner.show_turn);
        ImFont* tf = fonts::Label ? fonts::Label : ImGui::GetFont();
        const float tsz = S(12.5f), trk = S(2.2f);
        const float tw = skin::TrackedTextWidth(tf, tsz, tmain, trk);
        const float bw = tw + S(30.f), bh = tsz + S(11.f);
        const float cx = g_lpbar_cx[mine ? 0 : 1];
        const float y0 = g_lpbar_bottom + S(5.f) - S(9.f) * (1.0f - drop);
        const ImVec2 a(cx - bw * 0.5f, y0), b(cx + bw * 0.5f, y0 + bh);
        const uint32_t tone = mine ? theme::HEX_GOLD : theme::HEX_CRIMSON;
        tdl->AddRectFilled(ImVec2(a.x + S(1.f), a.y + S(2.f)), ImVec2(b.x + S(1.f), b.y + S(2.f)),
                           theme::U32(theme::HEX_BLACK, 0.45f * ba), S(4.f));
        tdl->AddRectFilled(a, b, theme::U32(theme::HEX_DEEP, 0.88f * ba), S(4.f));
        tdl->AddRect(a, b, theme::U32(tone, 0.85f * ba), S(4.f), 0, S(1.2f));
        // A hairline that runs out from the centre as the tag lands.
        tdl->AddLine(ImVec2(cx - bw * 0.42f * drop, b.y - S(3.f)), ImVec2(cx + bw * 0.42f * drop, b.y - S(3.f)),
                     theme::U32(tone, 0.55f * ba), S(1.f));
        skin::TrackedText(tdl, tf, tsz, ImVec2(cx - tw * 0.5f, a.y + (bh - tsz) * 0.5f - S(1.f)),
                          mine ? theme::U32(theme::HEX_GOLD, ba) : IM_COL32(255, 255, 255, (int)(235.0f * ba)),
                          tmain, trk);
    }

    if (phase_slide_t_ < 0.0f) return;
    // Foreground list so the banner floats above the whole board.
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float IN = 0.16f, HOLD = 0.26f, OUT = 0.30f;   // fits inside kMinShow
    float t = phase_slide_t_;
    if (t >= IN + HOLD + OUT) { phase_slide_t_ = -1.0f; return; }

    const char* pname = "";
    switch (phase_slide_code_) {
        case 0x01:  pname = "Draw Phase";    break;
        case 0x02:  pname = "Standby Phase"; break;
        case 0x04:  pname = "Main Phase 1";  break;
        case 0x08: case 0x10: case 0x20:
        case 0x40: case 0x80: pname = "Battle Phase"; break;
        case 0x100: pname = "Main Phase 2";  break;
        case 0x200: pname = "End Phase";     break;
        default: phase_slide_t_ = -1.0f; return;
    }

    // Left → centre → right travel, with a matching fade in / out.
    float cx     = mat_x_ + mat_w_ * 0.5f;
    float cy     = mat_y_ + mat_h_ * 0.40f;
    float leftX  = mat_x_ + mat_w_ * 0.16f;
    float rightX = mat_x_ + mat_w_ * 0.84f;
    float x, alpha;
    if (t < IN) {
        float f = t / IN;
        float e = 1.0f - (1.0f - f) * (1.0f - f);   // ease-out entry
        x = leftX + (cx - leftX) * e;  alpha = f;
    } else if (t < IN + HOLD) {
        x = cx;  alpha = 1.0f;
    } else {
        float f = (t - IN - HOLD) / OUT;
        float e = f * f;                            // ease-in exit
        x = cx + (rightX - cx) * e;  alpha = 1.0f - f;
    }
    if (alpha < 0.0f) alpha = 0.0f; else if (alpha > 1.0f) alpha = 1.0f;

    // fonts::Label, deliberately — not Display. The chain here used to be
    // Display -> Serif -> Label, and for the whole life of this banner the
    // first two were NULL (the Bold Cinzel Decorative and EB Garamond files were
    // never on disk), so every size and offset below was tuned against Label.
    // Round 210 made Display load, and this banner tripled overnight — Aimer:
    // "you increased the sizing of that slide by over double". Pinned to the
    // font it was designed on. (Round 211.)
    ImFont* fnt = fonts::Label;
    if (fnt) ImGui::PushFont(fnt);
    const float scale = 1.55f;                        // big, prominent
    ImVec2 base = ImGui::CalcTextSize(pname);
    float fsz = ImGui::GetFontSize() * scale;
    ImVec2 ts(base.x * scale, base.y * scale);
    ImVec2 tp(x - ts.x * 0.5f, cy - ts.y * 0.5f);

    // Translucent backing band that slides with the text (keeps it legible over
    // the mat) inside a gold frame, in the Kaidan palette.
    float padx = S(30.f), pady = S(9.f);
    ImVec2 bmn(tp.x - padx, tp.y - pady), bmx(tp.x + ts.x + padx, tp.y + ts.y + pady);
    dl->AddRectFilled(bmn, bmx, theme::U32(theme::HEX_DEEP, 0.44f * alpha), S(6.f));
    // The frame used to be gold at 0.28 alpha and a single scaled pixel thick,
    // which over a lit mat amounted to no frame at all — the band read as a
    // shapeless smudge behind the words. Matched to the duel's two banners
    // instead: gold at 0.6 and S(1.5) thick, still multiplied by the slide's own
    // alpha so it fades in and out with everything else.
    dl->AddRect(bmn, bmx, theme::U32(theme::HEX_GOLD, 0.6f * alpha), S(6.f), 0, S(1.5f));
    // Crimson accent underline sweeping the width of the text.
    float uy = bmx.y - S(4.f);
    dl->AddLine(ImVec2(tp.x, uy), ImVec2(tp.x + ts.x, uy),
                theme::U32(theme::HEX_CRIMSON, 0.85f * alpha), S(2.2f));

    // Phase names now use the duel banners' true white instead of the card
    // previewer's parchment (duelui::PARCH). Parchment is a warm off-white tuned
    // for a paper-coloured panel; thrown across a lit mat at 40% height it went
    // grey, and the biggest piece of text in the duel was also the hardest to
    // read. kBannerTextBright is the 255/255/255 the Effect Window uses, scaled
    // here by the slide's alpha so the fade in and out is unchanged. The drop
    // shadow is darkened a little to hold the now-brighter letters apart from
    // whatever art is behind them.
    ImU32 shadow = theme::U32(theme::HEX_BLACK, 0.70f * alpha);
    ImU32 txt    = IM_COL32(255, 255, 255, (int)(255.0f * alpha));
    ImFont* gf = ImGui::GetFont();
    dl->AddText(gf, fsz, ImVec2(tp.x + S(2.f), tp.y + S(2.f)), shadow, pname);
    dl->AddText(gf, fsz, tp, txt, pname);
    if (fnt) ImGui::PopFont();
}

void ScreenDuel::RenderActivationPopup(ImDrawList* dl) {
    if (announce_t_ < 0.0f || announce_code_ == 0) return;
    const float FIN = 0.16f, HOLD = 0.42f, OUT = 0.26f;
    float t = announce_t_, a, scale;
    if (t < FIN)               { float p = t / FIN;            a = p;        scale = 0.84f + 0.16f * p; }
    else if (t < FIN + HOLD)   {                               a = 1.0f;     scale = 1.0f; }
    else                       { float p = (t - FIN - HOLD)/OUT; a = 1.0f-p; scale = 1.0f + 0.05f * p; }
    a = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);

    int tw=0, th=0; ImTextureID tex = textures::Get(announce_code_, &tw, &th);
    float chh  = mat_h_ * 0.46f * scale;
    float cwid = chh * (560.0f / 816.0f);
    float cx = mat_x_ + mat_w_ * 0.5f, cy = mat_y_ + mat_h_ * 0.42f;
    ImVec2 pmin(cx - cwid*0.5f, cy - chh*0.5f), pmax(cx + cwid*0.5f, cy + chh*0.5f);

    // Soft, diffuse gold glow behind the card — layered from large/faint to
    // small/bright so it falls off gradually instead of as one hard-edged bloom.
    for (int g = 4; g >= 0; --g) {
        float gs = S(3.0f) + g * S(4.0f);
        int   ga = (int)(a * 16.0f * (1.0f - g / 5.5f));
        if (ga <= 0) continue;
        dl->AddRectFilled(ImVec2(pmin.x-gs, pmin.y-gs), ImVec2(pmax.x+gs, pmax.y+gs),
                          IM_COL32(216, 184, 92, ga), S(6.0f) + gs);
    }

    // ── 3D edge burst (drawn BEHIND the card) ────────────────────────────────
    // Light rays fan up-and-OUTWARD from the card's outline, so the burst reads as
    // light shooting into 3D space from the edges rather than a flat 2D column.
    // Warm sweep (white → off-white → yellow) on the way up; the card's own
    // scale/hold/fade timing (FIN/HOLD/OUT) is unchanged.
    const float FW = 0.20f;
    if (t < FW) {
        float p  = t / FW;                       // colour progress
        float bi = 1.0f - p; bi *= bi;           // intensity, eased out
        float grow = 0.45f + 0.55f * p;          // rays extend as they rise
        ImU32 cout = SummonFlashColor(p, (int)(bi * 60));    // faint long ray
        ImU32 cin  = SummonFlashColor(p, (int)(bi * 105));   // bright short core
        // Top edge: a fan that spreads outward with height (perspective).
        const int NR = 9;
        for (int i = 0; i < NR; ++i) {
            float fx  = (float)i / (NR - 1);
            float ox  = pmin.x + fx * cwid, oy = pmin.y;   // base exactly at the top edge
            float dxc = ox - cx;                 // signed offset from centre
            float wb  = S(2.6f);
            dl->AddTriangleFilled(ImVec2(ox-wb, oy), ImVec2(ox+wb, oy),
                                  ImVec2(ox + dxc*0.5f, oy - chh*0.62f*grow), cout);
            dl->AddTriangleFilled(ImVec2(ox-wb*0.55f, oy), ImVec2(ox+wb*0.55f, oy),
                                  ImVec2(ox + dxc*0.22f, oy - chh*0.32f*grow), cin);
        }
        // Left & right edges: rays angle up-and-out for a fuller, 3D burst.
        const int NS = 3;
        for (int side = 0; side < 2; ++side) {
            float ex = (side == 0) ? pmin.x : pmax.x;
            float dir = (side == 0) ? -1.0f : 1.0f;
            for (int j = 0; j < NS; ++j) {
                float fy = 0.12f + 0.30f * (NS > 1 ? (float)j/(NS-1) : 0.0f);
                float oy = pmin.y + fy * chh, ox = ex, wb = S(2.4f);
                dl->AddTriangleFilled(ImVec2(ox, oy-wb), ImVec2(ox, oy+wb),
                                      ImVec2(ox + dir*cwid*0.28f, oy - chh*0.40f*grow), cout);
            }
        }
        // (Origin glow is drawn ON TOP of the card below, so it fuses the rays to
        // the top edge with no seam — no hard rectangle band above the card.)
    }

    ImU32 col = IM_COL32(255, 255, 255, (int)(a * 255));
    if (tex) dl->AddImage(tex, pmin, pmax, ImVec2(0,0), ImVec2(1,1), col);
    else     dl->AddRectFilled(pmin, pmax, IM_COL32(20, 18, 26, (int)(a * 255)), S(4.0f));
    dl->AddRect(pmin, pmax, IM_COL32(216, 184, 92, (int)(a * 210)), S(4.0f), 0, S(2.0f));

    // Soft glow where the rays leave the card's top edge — drawn OVER the card as
    // overlapping blobs (not a rectangle) so it spills a little onto the card top
    // and blends into the rays above, leaving no gap or hard edge at the seam.
    if (t < FW) {
        float p  = t / FW;
        float bi = 1.0f - p; bi *= bi;
        const int NB = 8;
        for (int i = 0; i < NB; ++i) {
            float gx = pmin.x + cwid * ((float)i / (NB - 1));
            for (int k = 2; k >= 0; --k) {
                float rad = S(4.0f) + k * S(4.5f);
                int   al  = (int)(bi * 34 * (1.0f - k / 3.0f));
                if (al <= 0) continue;
                dl->AddCircleFilled(ImVec2(gx, pmin.y), rad, SummonFlashColor(p, al), 16);
            }
        }
    }

    // ── White climax ─────────────────────────────────────────────────────────
    // The summon peaks in a soft WHITE bloom as the card finishes revealing, then
    // dissipates — the apex of the animation. Drawn over the card.
    {
        const float tC = 0.15f, tEnd = 0.40f;
        float env = (t < tC)   ? (t / tC)
                  : (t < tEnd) ? (1.0f - (t - tC) / (tEnd - tC))
                               : 0.0f;
        if (env > 0.0f) {
            env *= env;
            for (int k = 5; k >= 0; --k) {
                float rad = chh * (0.18f + k * 0.13f);
                int   al  = (int)(env * 52 * (1.0f - k / 6.5f));
                if (al <= 0) continue;
                dl->AddCircleFilled(ImVec2(cx, cy), rad, IM_COL32(255, 255, 255, al), 30);
            }
        }
    }
    // Colour-swept rim flash hugging the card's BORDER edge (on top of the art):
    // white → off-white → yellow, in step with the burst.
    if (t < FW) {
        float p  = t / FW;
        float bi = 1.0f - p; bi *= bi;
        dl->AddRect(pmin, pmax, SummonFlashColor(p, (int)(bi * 235)),
                    S(4.0f), 0, S(3.5f));
        dl->AddRect(ImVec2(pmin.x-S(2.0f), pmin.y-S(2.0f)),
                    ImVec2(pmax.x+S(2.0f), pmax.y+S(2.0f)),
                    SummonFlashColor(p, (int)(bi * 110)), S(5.0f), 0, S(1.5f));
    }
}

// ── The replay control bar ───────────────────────────────────────────────────
//
// Bottom centre of the mat, where the hand is, and only while a replay is
// playing. Two rows on one panel: what is being watched, the chair it is watched
// from and the minimise arrow on top; Play/Pause, the two step buttons, the
// speed, the progress track and Exit beneath.
//
// It sits on the hand, so it can be put away: the arrow in its top-right corner
// eases it down off the bottom edge and leaves a slim tab there (the arrow and
// the clock), and the same arrow brings it back. Remembered between sessions.
//
// In windows of their own because DpButton needs one to submit its item into
// (see the note on RenderForfeitConfirm about items with no window current).
// File-static: it reads nothing from the screen but where the mat is, which the
// caller passes. Returns true when Exit was pressed; the caller owns leaving.
static bool g_rp_min        = false;
static bool g_rp_min_loaded = false;
static float g_rp_drag_frac = -1.0f;     // where on the track a seek drag is, or < 0
static int   g_rp_drag_step = -1;        // the step the drag last asked for, or -1
static bool  g_rp_drag_was_paused = false;   // playback state to give back on release

// A chevron that points DOWN at t = 0 ("put the bar away") and UP at t = 1
// ("bring it back"), turning between the two. skin::FoldChevron's own geometry,
// which stops at a quarter turn.
static void RpChevron(ImDrawList* dl, ImVec2 c, float size, ImU32 col, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    const float ang = 1.5707963f + 3.1415927f * t;
    const float cs = std::cos(ang), sn = std::sin(ang);
    const float d = size * 0.5f;
    const ImVec2 pts[3] = { ImVec2(-d * 0.5f, -d), ImVec2(d * 0.5f, 0.0f), ImVec2(-d * 0.5f, d) };
    ImVec2 r[3];
    for (int i = 0; i < 3; ++i)
        r[i] = ImVec2(c.x + pts[i].x * cs - pts[i].y * sn, c.y + pts[i].x * sn + pts[i].y * cs);
    dl->AddPolyline(r, 3, col, 0, S(1.5f));
}

// The arrow's own little well. Fires on mouse down, like the plates beside it.
static bool RpArrowButton(const char* id, ImVec2 p, float sz, float t, ImDrawList* dl = nullptr) {
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton(id, ImVec2(sz, sz));
    const bool hot = ImGui::IsItemHovered();
    const bool hit = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float ht = ui::skin::Anim(ImGui::GetItemID(), hot);
    if (!dl) dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + sz, p.y + sz);
    dl->AddRectFilled(p, q, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(3.0f));
    dl->AddRect(p, q, theme::U32(theme::HEX_DP_GOLD, 0.40f + 0.50f * ht), S(3.0f));
    RpChevron(dl, ImVec2(p.x + sz * 0.5f, p.y + sz * 0.5f), sz * 0.52f,
              theme::U32(theme::HEX_DP_GOLD_HI, 0.80f + 0.20f * ht), t);
    return hit;
}

// The step glyph, drawn over an unlabelled plate: a triangle pointing the way
// the step goes, against a bar. Shapes, because the fonts carry no arrows.
//
// Centred on the glyph's own extent (triangle + gap + bar), on the face the
// button actually drew (DpLastButtonFace), so it sits where a label would and
// rises and sinks with the plate.
//
// The triangle's corners are always given CLOCKWISE on screen. ImGui's
// antialiasing of a filled shape assumes that order; the forward glyph used
// to be the back one mirrored, which reverses it, so its slanted edges lost
// their smoothing and drew stair-stepped.
static void RpStepGlyph(ImDrawList* dl, ImVec2 c, float h, int dir, ImU32 col) {
    const float d   = h * 0.22f;                 // half the glyph's height
    const float tw  = d * 1.40f;                 // triangle width
    const float gap = d * 0.40f;
    const float bw  = std::max(S(2.0f), 2.0f);   // the bar
    const float W   = tw + gap + bw;
    const float L   = std::floor(c.x - W * 0.5f + 0.5f);   // whole pixels: a crisp bar
    const float cy  = c.y;
    float tri_l, tri_r, bar_l;
    if (dir > 0) { tri_l = L;            tri_r = L + tw; bar_l = L + tw + gap; }
    else         { bar_l = L;            tri_l = L + bw + gap; tri_r = L + W; }
    if (dir > 0)   // base on the left, tip right: top-left, tip, bottom-left
        dl->AddTriangleFilled(ImVec2(tri_l, cy - d), ImVec2(tri_r, cy), ImVec2(tri_l, cy + d), col);
    else           // base on the right, tip left: top-right, bottom-right, tip
        dl->AddTriangleFilled(ImVec2(tri_r, cy - d), ImVec2(tri_r, cy + d), ImVec2(tri_l, cy), col);
    dl->AddRectFilled(ImVec2(bar_l, cy - d), ImVec2(bar_l + bw, cy + d), col);
}

static bool RenderReplayBar(float cx) {
    ImGuiIO& io = ImGui::GetIO();
    if (!g_rp_min_loaded) {
        g_rp_min_loaded = true;
        g_rp_min = prefs::GetBool("replay_bar_min", false);
    }
    // 0 = open, 1 = put away. A fixed id: the value has to exist before either
    // window does, since it decides where they are placed.
    const float t = ui::skin::Anim((ImGuiID)0x52504D31u, g_rp_min, 7.0f);

    const float sw = io.DisplaySize.x, sh = io.DisplaySize.y;
    const float pad = S(10.0f), gap = S(6.0f);
    const float bh  = S(30.0f);                    // the control row
    const float th  = S(22.0f);                    // the caption row
    const float w_play = S(74.0f), w_step = S(38.0f), w_spd = S(38.0f), w_exit = S(60.0f);
    float W = S(720.0f);
    if (W > sw - S(16.0f)) W = sw - S(16.0f);
    const float H  = pad + th + gap + bh + pad + S(4.0f);     // + the plates' own lip
    float x0 = cx - W * 0.5f;
    if (x0 < S(8.0f)) x0 = S(8.0f);
    if (x0 + W > sw - S(8.0f)) x0 = sw - S(8.0f) - W;
    const float y_open = sh - H - S(8.0f);
    const float y0 = y_open + (sh + S(4.0f) - y_open) * t;    // slides off the bottom edge

    bool exit_pressed = false, toggle = false;
    const bool ended = replay::Finished();
    const uint32_t el = replay::ElapsedMs(), tot = replay::TotalMs();
    char tb[40];
    std::snprintf(tb, sizeof(tb), "%u:%02u / %u:%02u",
                  (unsigned)(el / 60000u), (unsigned)((el / 1000u) % 60u),
                  (unsigned)(tot / 60000u), (unsigned)((tot / 1000u) % 60u));
    ImFont* cf = fonts::Caption ? fonts::Caption : ImGui::GetFont();

    const ImGuiWindowFlags wflags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoFocusOnAppearing;

    // ── The bar itself ───────────────────────────────────────────────────────
    if (t < 0.999f) {
        ImGui::SetNextWindowPos(ImVec2(x0, y0));
        ImGui::SetNextWindowSize(ImVec2(W, H));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##replay_bar", nullptr, wflags);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ui::skin::DpPanel(dl, ImVec2(x0, y0), ImVec2(x0 + W, y0 + H));

        // ── Top row: caption, chair, arrow ───────────────────────────────────
        const float ty = y0 + pad;
        const float asz = th;
        const float arrow_x = x0 + W - pad - asz;
        if (RpArrowButton("##rp_min", ImVec2(arrow_x, ty), asz, t)) toggle = true;

        // Which chair. Disabled, with the reason, when the replay has only one.
        static const char* const kViews[2] = { "My view", "Opponent's view" };
        float seg_w = ui::skin::DpSegWidth(kViews, 2, th);
        const float seg_max = W * 0.42f;
        if (seg_w > seg_max) seg_w = seg_max;
        const float seg_x = arrow_x - gap - seg_w;
        {
            const char* why = nullptr;
            const bool can = replay::CanViewOpponent(&why);
            int v = replay::ViewOpponent() ? 1 : 0;
            ImGui::SetCursorScreenPos(ImVec2(seg_x, ty));
            if (!can) ImGui::BeginDisabled();
            if (ui::skin::DpSeg("rp_view", kViews, 2, &v, th, seg_max) && can)
                replay::SetViewOpponent(v == 1);
            if (!can) ImGui::EndDisabled();
        }

        // What is being watched. The names follow the chair: the player at the
        // bottom of the board is named first. When the stream ran out without
        // the core naming a winner — a concession, a lost link, a crash — there
        // is no result screen to say how it ended, so the recorded result (if
        // the file has one) is said here instead, by name, since "a win" would
        // mean opposite things from the two chairs.
        {
            const replay::Entry& re = replay::Current();
            char cap[240];
            if (ended && !engine::DuelEnd().over) {
                if (!re.has_result)
                    // Cut off: a crash, or the game was closed mid-duel. The
                    // file just stops, and saying "end" would imply a result.
                    std::snprintf(cap, sizeof(cap), "RECORDING ENDS HERE  -  the duel was cut off before it finished");
                else if (re.result == 0)
                    std::snprintf(cap, sizeof(cap), "END OF REPLAY  -  recorded as a draw");
                else
                    std::snprintf(cap, sizeof(cap), "END OF REPLAY  -  %s %s", re.me.c_str(),
                                  (re.result > 0) ? "won" : "lost");
            } else {
                std::snprintf(cap, sizeof(cap), "REPLAY  -  %s vs %s  -  %s",
                              replay::NearName().c_str(), replay::FarName().c_str(),
                              re.date.c_str());
            }
            const float csz = S(12.0f);
            const float cap_w = seg_x - gap * 2.0f - (x0 + pad);
            if (cap_w > S(40.0f))
                ui::skin::FitTextOneLine(dl, cf, csz, ImVec2(x0 + pad, ty + (th - csz) * 0.5f),
                                         theme::U32(theme::HEX_DP_GOLD_HI, 0.95f), cap, cap_w);
        }

        // ── Control row ──────────────────────────────────────────────────────
        float x = x0 + pad;
        const float y = ty + th + gap;
        const float mid = y + S(2.0f) + bh * 0.5f;      // the plates rest 2 lower

        // Play / Pause. Once every line has been fed there is nothing left to
        // play, so the button says so and stops being one.
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        if (ended) ImGui::BeginDisabled();
        if (ui::skin::DpButton("rp_play", ended ? "Ended" : (replay::Paused() ? "Play" : "Pause"),
                               w_play, bh, !ended && replay::Paused()) && !ended)
            replay::SetPaused(!replay::Paused());
        if (ended) ImGui::EndDisabled();
        x += w_play + gap;

        // Step back / step forward: one action at a time. Either one pauses
        // first (replay::StepBack / StepForward do it), so pressing them while
        // the replay runs is how it is stopped on a move.
        {
            const int  step = replay::CurrentStep();
            const bool can_back = (step > 0);
            const bool can_fwd  = !ended;
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            if (!can_back) ImGui::BeginDisabled();
            if (ui::skin::DpButton("rp_sback", "", w_step, bh, false) && can_back)
                replay::StepBack();
            if (!can_back) ImGui::EndDisabled();
            {
                ImVec2 fp, fq;
                ui::skin::DpLastButtonFace(&fp, &fq);
                RpStepGlyph(dl, ImVec2((fp.x + fq.x) * 0.5f, (fp.y + fq.y) * 0.5f), bh, -1,
                            theme::U32(theme::HEX_DP_INK, can_back ? 0.92f : 0.30f));
            }
            x += w_step + S(3.0f);

            ImGui::SetCursorScreenPos(ImVec2(x, y));
            if (!can_fwd) ImGui::BeginDisabled();
            if (ui::skin::DpButton("rp_sfwd", "", w_step, bh, false) && can_fwd)
                replay::StepForward();
            if (!can_fwd) ImGui::EndDisabled();
            {
                ImVec2 fp, fq;
                ui::skin::DpLastButtonFace(&fp, &fq);
                RpStepGlyph(dl, ImVec2((fp.x + fq.x) * 0.5f, (fp.y + fq.y) * 0.5f), bh, +1,
                            theme::U32(theme::HEX_DP_INK, can_fwd ? 0.92f : 0.30f));
            }
            x += w_step + gap;
        }

        static const int         kSpeeds[3]      = { 1, 2, 4 };
        static const char* const kSpeedLabels[3] = { "1x", "2x", "4x" };
        static const char* const kSpeedIds[3]    = { "rp_s1", "rp_s2", "rp_s4" };
        for (int i = 0; i < 3; ++i) {
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            if (ui::skin::DpButton(kSpeedIds[i], kSpeedLabels[i], w_spd, bh,
                                   replay::Speed() == kSpeeds[i]))
                replay::SetSpeed(kSpeeds[i]);
            x += w_spd + (i < 2 ? S(3.0f) : gap);
        }

        // Exit sits at the far end; the progress track takes what is left between.
        const float exit_x = x0 + W - pad - w_exit;
        ImGui::SetCursorScreenPos(ImVec2(exit_x, y));
        if (ui::skin::DpButton("rp_exit", "Exit", w_exit, bh, false)) exit_pressed = true;

        // ── Progress: a track that can be clicked or dragged, then the clock ─
        {
            const float tsz = S(12.0f);
            const ImVec2 ts = cf->CalcTextSizeA(tsz, FLT_MAX, 0.0f, tb);
            const float tx1 = exit_x - gap;                 // right edge of this group
            const float bar0 = x + S(4.0f);
            const float bar1 = tx1 - ts.x - S(10.0f);
            if (bar1 - bar0 > S(30.0f)) {
                const float trk = S(5.0f);
                const ImVec2 a(bar0, mid - trk * 0.5f), b(bar1, mid + trk * 0.5f);
                // The hit area is the row's full height: a 5-pixel track is not
                // a thing anyone can be asked to click. The drag SCRUBS: the
                // board follows the pointer, both ways. A seek rebuilds the duel
                // from its first line, which was measured at a fraction of a
                // frame, and it is asked for only when the pointer has moved
                // onto a different step — the request is carried out by the
                // next replay tick, so never more than one rebuild a frame.
                // Playback is held while the track is, and picks up again from
                // wherever it is let go.
                // A drag that scrubbed onto the duel's last move put the result
                // screen up and took this bar (and its release) away with it.
                if (g_rp_drag_frac >= 0.0f && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    g_rp_drag_frac = -1.0f;
                    g_rp_drag_step = -1;
                }
                ImGui::SetCursorScreenPos(ImVec2(bar0, y + S(2.0f)));
                ImGui::InvisibleButton("##rp_seek", ImVec2(bar1 - bar0, bh));
                const bool s_hot = ImGui::IsItemHovered();
                const bool s_act = ImGui::IsItemActive();
                if (s_hot || s_act) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsItemActivated()) {
                    g_rp_drag_was_paused = replay::Paused();
                    g_rp_drag_step = -1;
                    replay::SetPaused(true);
                }
                if (s_act) {
                    float fr = (io.MousePos.x - bar0) / (bar1 - bar0);
                    if (fr < 0.0f) fr = 0.0f;
                    if (fr > 1.0f) fr = 1.0f;
                    g_rp_drag_frac = fr;
                    if (tot > 0u) {
                        const int want = replay::StepAtMs((uint32_t)((double)fr * (double)tot));
                        if (want != g_rp_drag_step) {
                            g_rp_drag_step = want;
                            replay::SeekToStep(want);
                        }
                    }
                }
                if (ImGui::IsItemDeactivated()) {
                    replay::SetPaused(g_rp_drag_was_paused);
                    g_rp_drag_frac = -1.0f;
                    g_rp_drag_step = -1;
                }
                dl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_FIELD, 1.0f), trk * 0.5f);
                dl->AddRect(a, b, theme::U32(theme::HEX_DP_GOLD, s_hot ? 0.70f : 0.35f), trk * 0.5f);
                float f = (tot > 0u) ? (float)el / (float)tot : 1.0f;
                if (ended || f > 1.0f) f = 1.0f;
                if (f > 0.0f)
                    dl->AddRectFilled(a, ImVec2(bar0 + (bar1 - bar0) * f, b.y),
                                      theme::U32(theme::HEX_DP_GOLD, 0.95f), trk * 0.5f);
                // Where the drag will land.
                if (s_act && g_rp_drag_frac >= 0.0f) {
                    const float mx = bar0 + (bar1 - bar0) * g_rp_drag_frac;
                    dl->AddLine(ImVec2(mx, mid - S(8.0f)), ImVec2(mx, mid + S(8.0f)),
                                theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), S(2.0f));
                }
                dl->AddText(cf, tsz, ImVec2(tx1 - ts.x, mid - ts.y * 0.5f),
                            theme::U32(theme::HEX_DP_INK, 0.92f), tb);
            }
        }

        ImGui::End();
        ImGui::PopStyleVar();
    }

    // ── Put away: a tab on the bottom edge ───────────────────────────────────
    // Just the arrow and the clock, so the whole hand is in view. It rises as
    // the bar sinks.
    if (t > 0.001f) {
        char mb[64];
        std::snprintf(mb, sizeof(mb), "REPLAY  %s", tb);
        const float msz = S(12.0f);
        const ImVec2 ms = cf->CalcTextSizeA(msz, FLT_MAX, 0.0f, mb);
        const float asz = S(20.0f);
        const float mh  = S(28.0f);
        const float mw  = S(10.0f) + ms.x + S(10.0f) + asz + S(6.0f);
        float mx0 = cx - mw * 0.5f;
        if (mx0 < S(8.0f)) mx0 = S(8.0f);
        if (mx0 + mw > sw - S(8.0f)) mx0 = sw - S(8.0f) - mw;
        const float my0 = sh - mh * t;
        ImGui::SetNextWindowPos(ImVec2(mx0, my0));
        ImGui::SetNextWindowSize(ImVec2(mw, mh));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##replay_bar_min", nullptr, wflags);
        // Drawn on the FOREGROUND list, the window kept only for the click. In
        // its own window the tab was overdrawn by the hand area's gold glow (a
        // tan wash with blotched corners), and its outline sat exactly on the
        // window's edge, so the window's clip shaved half of it away. Aimer: "looks
        // buggy and bad".
        // ...but only while nothing is meant to cover it. With Settings or any
        // popup up, it goes back to its own window's list, so the panel covers
        // it as it covers everything else at the bottom of the duel.
        const bool covered = settings::IsOpen() ||
                             ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        ImDrawList* dl = covered ? ImGui::GetWindowDrawList() : ImGui::GetForegroundDrawList();
        // A dark backing of its own: the tab sits over the bottom of the hand.
        // Whole pixels, and the outline half a pixel inside, so it is crisp.
        const float ax0 = std::floor(mx0) + 0.5f, ax1 = std::floor(mx0 + mw) - 0.5f;
        const float ay0 = std::floor(my0) + 0.5f, ay1 = sh + S(6.0f);
        const ImVec2 a(ax0, ay0), b(ax1, ay1);
        dl->AddRectFilled(ImVec2(a.x - 0.5f, a.y - 0.5f), ImVec2(b.x + 0.5f, b.y),
                          theme::U32(0x0A0406, 0.96f), S(5.0f), ImDrawFlags_RoundCornersTop);
        dl->AddRect(a, b, theme::U32(theme::HEX_DP_GOLD, 0.70f), S(5.0f), ImDrawFlags_RoundCornersTop,
                    S(1.0f));
        dl->AddText(cf, msz, ImVec2(std::floor(mx0 + S(10.0f)), std::floor(my0 + (mh - ms.y) * 0.5f)),
                    theme::U32(theme::HEX_DP_GOLD_HI, 0.95f), mb);
        if (RpArrowButton("##rp_restore",
                          ImVec2(std::floor(mx0 + mw - S(6.0f) - asz), std::floor(my0 + (mh - asz) * 0.5f)),
                          asz, t, dl))
            toggle = true;
        ImGui::End();
        ImGui::PopStyleVar();
    }

    if (toggle) {
        g_rp_min = !g_rp_min;
        prefs::SetBool("replay_bar_min", g_rp_min);
    }
    return exit_pressed;
}

// ── LAN pump for frames the app never renders ───────────────────────────────
// Same three steps ScreenDuel::Render() performs below — socket read, drain the
// relayed lines into the engine's inboxes, tick the chain pacing and run
// Process() — but callable from App::Run's skipped-frame path.
//
// It has to exist because ALL of that machinery lives inside Render(), and a
// minimized window skips the frame entirely. A minimized client therefore stops
// reading its socket, stops feeding the peer's relayed answers to its core, and
// (since PaceTick never runs) could not resume a paced chain even if it did. The
// observed symptom is brutally quiet: the guest clicks Set, its options clear
// because the answer was sent, and the minimized host never reads it — no error,
// no retry, no log line on either side, just a duel that stops.
//
// Consumption is NOT held here the way it is behind the entry curtain. The hold
// exists so the opening deal is watchable; with the window minimized there is
// nothing to watch, and honouring it would reintroduce the same stall (the
// curtain is advanced by UpdateTransition, which the skipped frame also skips).
void PumpLanWhileHidden(float dt) {
    if (engine::GetNetRole() == 0) return;          // solo — nothing to pump
    // Release the hold-right-mouse-to-not-chain override. Render asserts it by
    // LEVEL every frame precisely so a swallowed release can't strand it — but a
    // hidden frame is one that never arrives, and the engine is no longer frozen
    // behind it. Left latched, EVERY optional chain window during the whole
    // minimize auto-passes: hand traps silently gone, no prompt, no record.
    engine::SetChainHold(false);
    engine::SetChainStopHold(false);
    net::lan::Update();                             // socket read
    std::string netmsg;
    // lan::IsMultiHost(), not "is this a tag duel". Single rooms host on the
        // multi-peer transport now too (so they can hold spectators), and a 1v1
        // host asking NextMsg would be reading g_conn — a socket a multi host
        // does not have. The question here was always "which transport am I
        // running", and now it is asked that way.
        if (net::lan::IsMultiHost()) {
        int slot;
        while (net::lan::NextFrom(slot, netmsg)) {
            if (mplobby::SideLine(slot, netmsg)) continue;   // the room's X lines
            // A spectator is connected like a guest but has no say in the duel:
            // not its answers, and not its control lines either — a spectator's
            // FF/FFT ended the duel for a player, and its CHM overwrote the chain
            // mode of the seat it was watching. Checked BEFORE the control lines.
            if (!mplobby::IsDuelPlayerSlot(slot)) continue;
            if (HandleDuelControlLine(netmsg, /*from_guest=*/true)) continue;
            if (DuelStopped()) continue;                     // forfeited / timed out: see g_stop_epoch
            if (netmsg.rfind("R ", 0) == 0)      engine::FeedRelayedLine(netmsg.substr(2), true);
            else if (netmsg.rfind("M ", 0) == 0) engine::FeedRelayedLine(netmsg.substr(2), false);
        }
    } else {
        while (net::lan::NextMsg(netmsg)) {
            if (mplobby::SideLine(-1, netmsg)) continue;     // the room's X lines
            if (HandleDuelControlLine(netmsg, /*from_guest=*/false)) continue;
            if (DuelStopped()) continue;
            if (netmsg.rfind("M ", 0) == 0)      engine::FeedRelayedLine(netmsg.substr(2), false);
            else if (netmsg.rfind("R ", 0) == 0) engine::FeedRelayedLine(netmsg.substr(2), true);
            else if (netmsg.rfind("Q ", 0) == 0) engine::ApplyFieldStateLine(netmsg.substr(2));
        }
    }
    // Clamped for the same reason Render's clock is: a long hidden stretch must
    // not hand the pacing timer one enormous delta.
    // Not for a duel a forfeit or the clock has already ended (g_stop_epoch):
    // PaceTick re-enters Process, and Process is what relays the next prompt.
    if (!DuelStopped()) {
        engine::PaceTick(dt > 0.1f ? 0.1f : dt);
        engine::Process();
    }
    // Negate pulses are one-shots keyed by ZONE, and only the renderer drains
    // them. Left to pile up they all land in a single frame on restore and stamp
    // whatever cards now occupy those zones — a wrong animation, not a late one,
    // plus a stack of Negate cues at once. Discard them: nobody was watching.
    { std::vector<engine::NegatePulse> discard; engine::TakeNegatePulses(discard); }
}

void ScreenDuel::Render(App& app) {
    // Foils hold still in the duel (the preview panel turns them back on for
    // its own card): see foils::SetMotion.
    foils::MotionScope foil_still(false);
    // LAN guest placeholder: the host started a real duel, but there's no live
    // message relay between machines yet, so this client has no actual duel
    // state (only the host runs the rules core). Show that plainly instead of
    // rendering an empty, uninitialized board that would look silently broken.
    if (engine::LanGuestPlaceholder()) {
        ImGuiIO& pio = ImGui::GetIO();
        float psw = pio.DisplaySize.x, psh = pio.DisplaySize.y;
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(psw, psh));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::U32(theme::HEX_BLACK, 1.0f));
        ImGui::Begin("##lan_guest_placeholder", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        const char* title = "Duel Started";
        const char* line1 = "The host has started the duel, but live match sync between";
        const char* line2 = "machines isn't implemented yet — there's nothing to show here yet.";
        ImFont* tf = fonts::Label ? fonts::Label : ImGui::GetFont();
        ImFont* bf = fonts::Body  ? fonts::Body  : ImGui::GetFont();
        ImGui::PushFont(tf);
        ImVec2 ts = ImGui::CalcTextSize(title);
        ImGui::SetCursorPos(ImVec2((psw - ts.x) * 0.5f, psh * 0.42f));
        ImGui::TextColored(theme::Gold(), "%s", title);
        ImGui::PopFont();
        ImGui::PushFont(bf);
        ImVec2 l1s = ImGui::CalcTextSize(line1), l2s = ImGui::CalcTextSize(line2);
        ImGui::SetCursorPos(ImVec2((psw - l1s.x) * 0.5f, psh * 0.42f + ts.y + S(14.f)));
        ImGui::TextColored(theme::Mist(), "%s", line1);
        ImGui::SetCursorPos(ImVec2((psw - l2s.x) * 0.5f, psh * 0.42f + ts.y + l1s.y + S(20.f)));
        ImGui::TextColored(theme::Mist(), "%s", line2);
        ImGui::PopFont();
        float bw = S(160.f), bh = S(40.f);
        ImGui::SetCursorPos(ImVec2((psw - bw) * 0.5f, psh * 0.42f + ts.y + l1s.y + l2s.y + S(44.f)));
        ImGui::PushStyleColor(ImGuiCol_Button, theme::Border());
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::Col(theme::HEX_BORDER_LIT));
        if (kaidan::ui::skin::Button("BACK TO LOBBY", ImVec2(bw, bh))) {
            engine::SetLanGuestPlaceholder(false);
            // Whichever waiting room launched this duel — the LAN screen, or
            // Multiplayer's own. Naming Screen::LAN outright sent an online
            // player into the LAN section on the way out of their own match.
            app.GoTo(mplobby::LobbyScreen());
        }
        ImGui::PopStyleColor(2);
        ImGui::End();
        ImGui::PopStyleColor();
        return;
    }

    // ── Hold RIGHT MOUSE to stop chaining ────────────────────────────────────
    // While the button is down every optional window of ours auto-passes, so you
    // can idle through a stretch of the turn without being interrupted, and the
    // moment you let go the chain behaviour is back to whatever the toggles say.
    //
    // Set by LEVEL, every frame, with no press/release edges anywhere: the flag
    // is simply "is the button down right now". That is what makes it impossible
    // to strand — a release swallowed by a lost focus, a dialog, or a screen
    // change would leave an edge-driven version stuck permanently unable to
    // chain, whereas this one corrects itself on the very next frame.
    //
    // POSITION MATTERS. This has to run before the LAN pump directly below and
    // before all the input handling further down, because both of those can feed
    // the core and land on a SELECT_CHAIN inside this same frame. Set the flag
    // afterwards and the first window of a hold would slip through unpassed.
    //
    // The press EDGE is untouched and still does what it always did: one
    // right-click declines an open optional chain (further down this function),
    // which is the same intent, so pressing to start a hold naturally clears the
    // window that is already up before the flag takes over the ones that follow.
    // A HOLD, not a click. The two have to be told apart, and this is where.
    //
    // The flag is read by EffectiveChainMode(), which returns Ignore while it is
    // set — every optional chain window auto-passes with no prompt. That is
    // exactly right for "hold right to skip a stretch of the turn", and exactly
    // wrong for the single right-click that declines ONE window, because the
    // core opens the NEXT window synchronously inside the very same response —
    // same Process call, same frame, button still physically down. So the click
    // that passed link 1's window silently passed your own link 2 window too,
    // and a hand trap could never be chained onto anything: it showed as an
    // option, you declined the opponent's window, and yours auto-passed before
    // it could ever be drawn. The engine log shows the pair back to back —
    // "chain: DECLINE (pass)" immediately followed by
    // "SELECT_CHAIN: player=0 count=3 -> pass (auto)".
    //
    // Requiring the button to have been down a moment first separates them
    // cleanly. A click is over long before the threshold, so it declines one
    // window and nothing else; a deliberate hold crosses it and behaves as
    // before. MouseDownDuration is seconds-held, or negative when the button is
    // up, so the comparison covers both states without a separate test.
    //
    // Still asserted by LEVEL every frame, with no press/release edges anywhere:
    // a release swallowed by a lost focus or a screen change corrects itself on
    // the very next frame instead of stranding the game unable to chain.
    // ── The restriction reader takes the next click, whole ───────────────────
    //
    // Before anything else in the frame reads the mouse. Left or right: the note
    // is a thing you dismiss, and a player reaching to close it should not have
    // to remember which button is safe.
    //
    // The left-hold timer is reset and re-armed at the same time. Without that,
    // the press that closed the note is still DOWN, keeps counting, and opens the
    // Pause Viewer behind it half a second later — the same bleed the hold-left
    // block below already guards against for the Yes/No prompt.
    g_note_ate_click = false;
    if (restrict_note_open_ &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
         ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        restrict_note_open_   = false;
        g_note_ate_click      = true;
        lmb_hold_             = 0.0f;
        lmb_release_required_ = true;
    }

    // ── The Battle Log's right-click menu ────────────────────────────────────
    // The click that opens it, and any click while it is up, are its own. Both are read
    // from the frame before and cleared here, so nothing lingers if the log isn't drawn.
    {
        const ImVec2 at = ImGui::GetIO().MousePos;
        const bool on_title = at.x >= log_title_.x && at.x < log_title_.z && at.y >= log_title_.y && at.y < log_title_.w;
        const bool was_open = log_menu_open_;
        log_menu_open_ = false; log_title_ = ImVec4(0, 0, 0, 0);
        const bool rmb = ImGui::IsMouseClicked(ImGuiMouseButton_Right), lmb = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        if (rmb) log_ate_rmb_ = on_title || was_open;
        else if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) log_ate_rmb_ = false;
        if ((rmb && log_ate_rmb_) || (lmb && was_open)) {
            g_note_ate_click      = true;
            lmb_hold_             = 0.0f;
            lmb_release_required_ = true;
        }
    }

    constexpr float kChainHoldArm = 0.20f;   // seconds before a press means "hold"
    engine::SetChainHold(!log_ate_rmb_ &&
        ImGui::GetIO().MouseDownDuration[ImGuiMouseButton_Right] >= kChainHoldArm);

    // ── Hold LEFT on the board: stop at my next chain window ──────────────────
    //
    // The mirror of the hold above. While the left button is held on the board,
    // every window of ours stops as Always Pause would — EMPTY ones included —
    // so a player with nothing to chain can still stop the duel at their window
    // and take their time: look through piles, read the opponent's cards, think.
    // Once it has stopped the window simply stays open after the button comes up,
    // until they pass it (right-click) or act.
    //
    // Only a press that STARTED on the board counts — the mat and both hands —
    // so dragging a sidebar scrollbar or holding a control at the top never
    // pauses the duel. Held past the same threshold as the right-hold, so an
    // ordinary click on a card is over long before it. Not while a modal owns the
    // pointer, and never for a spectator, who has no windows of their own.
    {
        const ImGuiIO& lio = ImGui::GetIO();
        const ImVec2 at = lio.MouseClickedPos[ImGuiMouseButton_Left];
        const bool on_board = mat_w_ > 0.0f && mat_h_ > 0.0f &&
                              at.x >= mat_x_ && at.x <= mat_x_ + mat_w_ &&
                              at.y >= mat_y_ && at.y <= mat_y_ + mat_h_;
        const bool modal = effect_prompt_ || effect_choosing_ || browse_active_ || menu_open_;
        engine::SetChainStopHold(!engine::IsSpectator() && on_board && !modal &&
                                 lio.MouseDownDuration[ImGuiMouseButton_Left] >= kChainHoldArm);
    }

    // ── A guest tells the host which chain mode it is on ─────────────────────
    //
    // The host resolves a guest's EMPTY chain windows itself rather than paying a
    // relay round trip per action, which is right for every mode except Always
    // Pause — where stopping at every window, empty ones included, is the entire
    // feature. The host cannot see the guest's toggles, so the guest says so.
    //
    // Sent on CHANGE and then once a second. The repeat is what makes this
    // robust without an acknowledgement: a line lost on the way, a host that
    // started the duel a beat later, a mode set before the room was connected —
    // all of them heal within a second, and until they do the behaviour is the
    // one this had before, which is the safe one. The engine drops a repeat that
    // says nothing new, so the steady state costs one short line per second.
    //
    // NOT the effective mode. The right-mouse hold is a momentary override on
    // windows we would otherwise stop at, and it can only make us pass MORE —
    // announcing it would have the host stop waiting for us at the exact moment
    // we are not stopping either, which is the same answer by a worse road.
    // GetChainMode() is the setting the player chose, which is what the host
    // needs to know about.
    // Never from a spectator: it holds no seat, and the seat it is WATCHING is
    // somebody else's (the host ignores spectator lines anyway).
    if (engine::GetNetRole() == 2 && !engine::IsSpectator()) {
        // The left-hold IS announced, unlike the right one: it asks the host to
        // hold our empty windows open, which only the host can do. It goes out
        // the moment it starts (a change), so a hold begun before the opponent
        // acts reaches the host in time to stop at the window that follows.
        const int mode = (engine::ChainStopHeld() && !engine::ChainHeld())
                       ? (int)engine::ChainMode::Always
                       : (int)engine::GetChainMode();
        chm_send_ -= ImGui::GetIO().DeltaTime;
        if (mode != chm_last_ || chm_send_ <= 0.0f) {
            chm_last_ = mode;
            chm_send_ = 1.0f;
            // "CHM <core_seat> <mode> <duelist>". The duelist index is what
            // makes this usable in a tag duel, where a seat is two clients and
            // only the one in play may govern that seat's windows — appended
            // rather than inserted so the first two fields still read the same.
            char b[40];
            std::snprintf(b, sizeof(b), "CHM %d %d %d", engine::LocalSeat(), mode,
                          engine::IsTagDuel() ? engine::TagDuelist() : 0);
            net::lan::HostSend(b);
        }
        // Once this duel has ever asked for Always Pause, keep answering our own
        // empty windows for the rest of it.
        //
        // While the host believes we are on Always it holds those windows open
        // waiting for us, so we have to be answering them — see
        // engine::SetChainRelayAll. The question is how long after the player
        // leaves the mode we must keep it up, and the honest answer is "until we
        // know the host has heard", which without an acknowledgement we never do.
        //
        // This was a three-second timer, on the reasoning that three announcements
        // cannot all be lost on an ordered reliable transport. True, but they can
        // all be IN FLIGHT: a relay that is merely slow rather than down — head-of
        // -line blocking, a stalled uplink — delivers them late without tripping
        // the 1.5s link-lost check, and the timer expires against a host still
        // acting on the old answer. That is a hung window, and a hung window is
        // not worth trading for bandwidth.
        //
        // So it latches for the duel instead, cleared with everything else in
        // OnEnter. The cost falls only on a session that actually turned the mode
        // on — a handful of short lines a turn — and a player who never touches it
        // pays nothing, which was the whole point of narrowing this in round 241.
        if (mode == (int)engine::ChainMode::Always) chm_relay_latch_ = true;
        engine::SetChainRelayAll(chm_relay_latch_);
    }

    // ── Hold the duel until the curtain is off it ────────────────────────────
    // Level-driven from the app, before anything below can advance a clock or
    // drain a message. TransitionActive() stays true through the whole fade-out,
    // not just the opaque part, so the first frame this reads false is the first
    // frame at zero curtain alpha — the duel opens on a screen that is already
    // fully visible rather than half of one.
    g_entry_hold = app.TransitionActive();

    // The "match begins" cue: the first frame of a NEW duel that the player can
    // actually see. It used to fire from inside StartDuel, which by construction
    // runs behind a fully black curtain, so it was spent on nothing.
    //
    // The rule is deliberately "new epoch AND not covered" rather than "the frame
    // the curtain lifted". Those are the same thing for the five entry points
    // that go through a transition, but NOT for the in-duel Restart button, which
    // calls RestartDuel() straight from this screen with no curtain at all —
    // there is no curtain edge to hang the cue on, and an edge-based version
    // would have left Restart silent. Keyed on the epoch instead, both paths fire
    // exactly once, whenever the duel first becomes visible. The epoch bumps in
    // StartDuel and StartGuestDuel alike, so solo, host and guest all read right.
    if (!g_entry_hold) {
        uint64_t ep = engine::DuelEpoch();
        if (ep != g_entry_cue_epoch) {
            g_entry_cue_epoch = ep;
            sfx::Play(sfx::Id::PlayerEnter);
        }
    }

    // ── The shine while summon materials are being picked ────────────────────
    // Each new material starts the loop again from the top; it runs until the
    // selection is over (the summon begins, or it is cancelled). Only for the
    // core's material and tribute prompts: picking a target or a cost is not a
    // summon. The material flag is latched from the prompt that carried the
    // hint, because an incremental pick (Synchro, Link) is re-asked after every
    // card without one; and a short gap is held through, because between those
    // re-asks there can be a frame or two with no prompt waiting.
    {
        static bool  s_on = false, s_was_held = false;
        static int   s_picked = 0;
        static float s_gap = 0.0f;
        const bool held = engine::MaterialHoldActive();   // the last pick, still lit
        if (engine::AwaitingCardSelect() || held) {
            s_gap = 0.0f;
            s_was_held = held;
            // By the hint's number, not its caption: the Link material hint
            // (533) has no line in strings.conf, so its caption is empty.
            g_material_pick = MaterialKind();
            const int picked = held ? engine::MaterialHoldPicked() : engine::CardPickedCount();
            if (g_material_pick >= 0 && picked > s_picked) { sfx::RestartLoop(sfx::Id::SelectShineLoop); s_on = true; }
            // Every material clicked off again: the shine goes with the last
            // one. Taking back one of several leaves it running.
            if (s_on && picked == 0 && s_picked > 0) { sfx::StopLoop(sfx::Id::SelectShineLoop); s_on = false; }
            s_picked = picked;
        } else if (s_was_held) {
            // Straight out of the material hold with no new prompt: the summon
            // is under way and the materials are setting off for where they go
            // (Graveyard, banished, under the Xyz). The shine dies away over
            // their trip instead of being cut: about the lead-in plus the
            // flight, at the player's card speed. (The engine is resumed
            // before this runs each frame, so a re-ask for another material
            // would already be showing and would have kept us above.)
            if (s_on) {
                const int ms = (int)(750.0f / settings::CardSpeedScale());
                sfx::StopLoop(sfx::Id::SelectShineLoop, ms);
            }
            s_on = false; g_material_pick = -1; s_picked = 0; s_was_held = false;
        } else {
            s_gap += ImGui::GetIO().DeltaTime;
            if (s_gap > 0.25f) {
                if (s_on) sfx::StopLoop(sfx::Id::SelectShineLoop, 250);   // cancelled
                s_on = false; g_material_pick = -1; s_picked = 0;
            }
        }
    }

    // Real LAN duel (Host or Guest): pump the network link every frame so
    // relayed messages/responses actually move. This has to live somewhere
    // that runs continuously once the duel starts — the LAN lobby screen isn't
    // on screen anymore, so nothing else calls lan::Update()/drains its queue.
    if (engine::GetNetRole() != 0 /* not Solo */) {
        // lan::Update() runs even while covered: it is the socket read, and NOT
        // running it would leave bytes piling up in the kernel buffer and push
        // back on the peer for the length of the curtain. What is held below is
        // only the CONSUMPTION of the resulting queue — the part that changes the
        // board and fires cues. Those messages keep until the curtain lifts,
        // which for a Guest is the difference between watching the opening deal
        // and arriving to a board that has already dealt itself.
        net::lan::Update();
        // Covered: read what is queued for the ART it is about to need, and put
        // nothing else through. The deal itself still waits for the lift — this
        // only means the cards have faces when it gets there. See
        // PrewarmQueuedDeal for why a guest needs this and a host does not.
        if (g_entry_hold) PrewarmQueuedDeal();
        std::string netmsg;
        if (!g_entry_hold) {
            // lan::IsMultiHost(), not "is this a tag duel". Single rooms host on the
        // multi-peer transport now too (so they can hold spectators), and a 1v1
        // host asking NextMsg would be reading g_conn — a socket a multi host
        // does not have. The question here was always "which transport am I
        // running", and now it is asked that way.
        if (net::lan::IsMultiHost()) {
                // Tag host: guests are multi-peer connections. Drain per-slot messages;
                // a guest's "R ..." is its relayed response — feed it to the core. Board
                // "M" lines only flow host->guests in tag, so we don't expect them here.
                int slot;
                while (net::lan::NextFrom(slot, netmsg)) {
                    if (mplobby::SideLine(slot, netmsg)) continue;   // the room's X lines
                    // Only a seated player's line reaches the duel: a spectator
                    // is connected like a guest but must never answer a prompt,
                    // forfeit for a player, or set a seat's chain mode.
                    if (!mplobby::IsDuelPlayerSlot(slot)) continue;
                    if (HandleDuelControlLine(netmsg, /*from_guest=*/true)) continue;
                    if (DuelStopped()) continue;             // forfeited / timed out: see g_stop_epoch
                    if (netmsg.rfind("R ", 0) == 0)
                        engine::FeedRelayedLine(netmsg.substr(2), true);
                    else if (netmsg.rfind("M ", 0) == 0)
                        engine::FeedRelayedLine(netmsg.substr(2), false);
                }
            } else {
                while (net::lan::NextMsg(netmsg)) {
                    if (mplobby::SideLine(-1, netmsg)) continue;     // the room's X lines
                    if (HandleDuelControlLine(netmsg, /*from_guest=*/false)) continue;
                    if (DuelStopped()) continue;
                    if (netmsg.rfind("M ", 0) == 0)
                        engine::FeedRelayedLine(netmsg.substr(2), false);
                    else if (netmsg.rfind("R ", 0) == 0)
                        engine::FeedRelayedLine(netmsg.substr(2), true);
                    else if (netmsg.rfind("Q ", 0) == 0)
                        engine::ApplyFieldStateLine(netmsg.substr(2));   // live ATK/DEF sync
                }
            }
            // ── Is anybody still there? ─────────────────────────────────────
            //
            // Aimer: "when the host forfeits out of a game/exits it the connected
            // players arent booted out of the room". The direct cause was the
            // relay dropping the queued "FF" at teardown (fixed in lan::Stop),
            // but a goodbye that has to arrive is a goodbye that can be missed —
            // a crash or an unplug never sends one at all. So the LINK is asked
            // as well, and the duel ends either way.
            // A bot opponent is on a local link of its own, not the LAN one.
            const bool players_here = net::bot::Active()        ? net::bot::Connected()
                                    : net::lan::IsMultiHost()   ? mplobby::DuelPlayersConnected()
                                                                : net::lan::DuelLinkUp();
            if (!players_here) {
                g_in.link_down += ImGui::GetIO().DeltaTime;
                if (g_in.link_down > 1.5f && !g_in.remote_ff && g_in.timeout_seat < 0)
                    g_in.link_lost = true;
            } else {
                g_in.link_down = 0.0f;
            }

            // Neither side has anything else driving Process() on its own once the
            // OTHER seat's turn is in progress: the Guest has no local core at all,
            // and the Host would otherwise only re-enter on a LOCAL response. Both
            // need a steady pump so a freshly relayed message/response actually
            // gets consumed instead of sitting queued until something else happens
            // to call Process(). Safe to call every frame — it's a fast no-op when
            // there's genuinely nothing new to do.
            //
            // Not once a forfeit, a concession or the clock has ended this duel:
            // the core does not know, and would go on relaying prompts to a
            // player who is looking at a result screen (see g_stop_epoch).
            if (!DuelStopped()) engine::Process();
        }   // !g_entry_hold
    }

    {
        // next_hover_ was collected during the LAST frame, so a left click on
        // that frame is the one that went to the card under it: ImGui stamps
        // the click with that frame's time, which sits between the previous
        // promotion and now.
        const double now = ImGui::GetTime();
        const double click_t = ImGui::GetIO().MouseClickedTime[ImGuiMouseButton_Left];
        // Only the second click of a quick pair locks: one click on its own is how
        // cards are picked and played, and must leave the previewer alone.
        const bool clicked = next_hover_ != 0 && click_t >= hover_promote_t_ && click_t < now &&
                             hover_promote_t_ >= 0.0 && ImGui::GetIO().MouseClickedLastCount[ImGuiMouseButton_Left] == 2;
        if (clicked) preview_lock_until_ = now + 3.0;
        if (next_hover_ != 0 && (clicked || now >= preview_lock_until_)) {
            if (clicked || next_hover_ != hover_card_ || next_hover_loc_ != hover_loc_ ||
                next_hover_seq_ != hover_seq_ || next_hover_ctl_ != hover_ctl_)
                hover_changed_t_ = (float)now;
            hover_card_ = next_hover_;
            hover_loc_ = next_hover_loc_; hover_seq_ = next_hover_seq_; hover_ctl_ = next_hover_ctl_;
        }
        hover_promote_t_ = now;
    }
    next_hover_ = 0;
    next_hover_loc_ = kHoverLocUnknown;   // sites that don't set it default to "unknown" again
    ImGuiIO& io = ImGui::GetIO();
    float sw = io.DisplaySize.x, sh = io.DisplaySize.y;

    // Advance chain-resolution pacing so held chain steps resume over time.
    // Zero while the curtain is up: PaceTick is what releases g_pace_paused and
    // re-enters Process(), so letting it run behind the black would drain the
    // opening message queue — shuffle, deal, first turn, first phase — into a
    // screen nobody is looking at. Frozen, the queue simply waits.
    // Nor for a duel a forfeit or the clock has ended: releasing a hold re-enters
    // Process(), which is exactly what must stop (see g_stop_epoch).
    if (!g_entry_hold && !DuelStopped()) engine::PaceTick(io.DeltaTime);

    // Replay: the recorded stream stands in for the LAN pump above — feed what
    // has come due and run Process(). Held behind the curtain for the same
    // reason the pump's consumption is: the opening deal should be watched.
    //
    // The keys first, so a press is carried out by this frame's tick: Left and
    // Right step one action back / forward (held, they repeat), Space is play /
    // pause. Not while a text field has the keyboard.
    // Not while Settings or a popup (pile browser, a confirm) is up: the keys
    // belong to that, and a stray Left there rebuilt the whole replay.
    if (!g_entry_hold && replay::Playing() && !io.WantTextInput && !forfeit_notice_ &&
        !settings::IsOpen() &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true) && replay::CurrentStep() > 0)
            replay::StepBack();
        else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true) && !replay::Finished())
            replay::StepForward();
        else if (ImGui::IsKeyPressed(ImGuiKey_Space, false) && !replay::Finished())
            replay::SetPaused(!replay::Paused());
    }
    if (!g_entry_hold && replay::Playing()) replay::Tick(io.DeltaTime);
    // The tick may have rebuilt the mirror at another moment. The result that
    // was on screen (if any) belonged to the old position: the notice comes down
    // and our consume-latch with it. NOT engine::ClearDuelEnd() — the engine's
    // own flag now describes the rebuilt board, and if that board is the final
    // one the result goes straight back up from it. The battle log clears by
    // itself (the rebuild is a new duel epoch).
    const bool spec_switched = g_spec_switch;
    g_spec_switch = false;
    if (spec_switched || (replay::Playing() && replay::TakeSeekFlag())) {
        duel_end_shown_ = false;
        ClearEndNotice();
        FinReset();
        g_rp_seek_snap = true;
        // ── One-shot effects belong to the moment they fired ─────────────────
        // A jump lands on a standing board. Nothing that was mid-play at the old
        // position may carry on, and nothing the catch-up feed "announced" may
        // play now: every trigger the screen watches is adopted as already seen.
        {
            const duel::State& sst = duel::Current();
            g_land_fx.clear();
            g_face_flips.clear();
            g_pos_turns.clear();
            for (int sp = 0; sp < 2; ++sp) {
                g_hand_slide[sp] = HandSlide{};
                g_lp_vig[sp].t = -1.0f;
                const int life = sst.players[sp].life;
                g_lp_roll[sp] = LpRoll{ life, life, life, -1.0f, 0.0f };
                disp_lp_[sp] = (float)life;
                prev_real_lp_[sp] = -1;
            }
            lp_floats_.clear();
            g_turn_banner.t = -1.0f;
            // Chain rings: those still up are adopted as standing (see g_chain_quiet).
            for (int cfk = 0; cfk < kChainFxMax; ++cfk) { g_chain_live[cfk] = false; g_chain_out[cfk] = -1.0f; }
            g_chain_quiet = true;
            // Activation pop-up, highlight, target blink, attack swing, summon bloom.
            announce_t_ = -1.0f;
            hl_t_ = -1.0f;
            announce_top_link_ = 0;
            for (const auto& cl : engine::ChainLinks())
                if (cl.link > announce_top_link_) announce_top_link_ = cl.link;
            target_seen_id_ = engine::TargetAnimId();
            atk_swing_id_   = engine::AttackAnimId();
            atk_swing_done_ = true;
            atk_swing_on_   = false;
            summon_flash_seen_id_  = engine::SummonFlashId();
            summon_bloom_pending_  = false;
            summon_bloom_t_        = -1.0f;
            summon_particles_.clear();
            ritual_seen_id_  = engine::RitualCutinId();
            fusion_seen_id_  = engine::FusionCutinId();
            synchro_seen_id_ = engine::SynchroCutinId();
            link_seen_id_    = engine::LinkCutinId();
            xyz_seen_id_     = engine::XyzCutinId();
            // A coin / dice result from before the jump: the rebuild counts the
            // tosses again from zero, so the box would pop up with an old result.
            toss_last_gen_ = engine::TossGeneration();
            dfx::ChainStackClear();
            { std::vector<engine::NegatePulse> discard; engine::TakeNegatePulses(discard); }
            for (int sp = 0; sp < 2; ++sp) {
                g_deck_bump[sp] = -1.0f;
                for (int k = 0; k < 4; ++k) g_pile_n[sp][k] = -1.0f;
            }
            dfx::ClearAll();   // sparks, rings, the pendulum beam
        }
        // The rebuild is a new epoch but not a new duel: adopt it, or the
        // "match begins" cue above would sound on every step back.
        g_entry_cue_epoch = engine::DuelEpoch();
    }

    // Clear the effect spotlight once its activation has actually finished
    // (or the safety-net timeout elapses) — see EffectSpotlight's doc comment.
    UpdateEffectSpotlight();

    // ── Chain / activation input ──────────────────────────────────────────────
    // When the engine is waiting on a chain window that's ours (you hold a card
    // that COULD respond):
    //   • RIGHT-click (or hold right) → decline / pass — suppresses the prompt and
    //     proceeds. Holding keeps passing each new window, so you can "hold right
    //     to stop all activation prompts" and not get pulled in.
    //   • HOLD LEFT (~0.3s) → opens the "Activate a card or effect? Yes/No" prompt.
    //       Yes → pick a glowing card to activate;  No → pass.
    // When NO chain window is open, hold-left opens a plain Pause Viewer.
    bool chain_open = engine::AwaitingChain();

    // If the open effect prompt's LOCKED mode no longer matches reality, close
    // it so it can't linger showing the wrong content. Two cases:
    //   • A Pause Viewer (chain-mode false) is up but a chain window opened — the
    //     chain prompt should take over, so dismiss the stale viewer.
    //   • A chain Activate prompt (chain-mode true) is up but the chain window is
    //     gone (resolved/declined) — dismiss it.
    if (effect_prompt_ && effect_prompt_chain_ != chain_open) {
        effect_prompt_   = false;
        effect_choosing_ = false;
    }

    if (chain_open && !effect_prompt_) {
        // A single right-click declines an OPTIONAL chain (pass). We deliberately
        // do NOT pass on mouse-DOWN/held: holding right would rapid-fire a pass on
        // every window the moment it opens and silently skip your own optional
        // effects (e.g. an end-phase "send to GY" trigger). Forced windows can't
        // be passed at all — resolve them from the left Effect Terminal.
        if (!engine::ChainForced() &&
            BoardMouseClicked(ImGuiMouseButton_Right)) {
            engine::DeclineChain();
            effect_choosing_ = false;
            lmb_hold_ = 0.0f;
        }
    }

    // Right-click confirms an incremental card selection (Pendulum Summon, material
    // selection) once you've picked what you want — or cancels the whole procedure
    // if you haven't picked anything yet. The core decides confirm vs cancel from
    // what's currently selected; we just send the -1 response.
    if (engine::AwaitingCardSelect() && engine::CardSelectFinishable() &&
        BoardMouseClicked(ImGuiMouseButton_Right)) {
        engine::FinishCardSelection();
        if (!engine::AwaitingCardSelect()) {
            browse_active_ = false;     // close the pile picker if it was open
            browse_select_ = false;
        }
    }

    // Hold-LEFT timer → open the prompt / pause overlay. We do NOT gate this on
    // "is an item active" because pressing over a board zone makes that zone's
    // button active, which would wrongly block the hold. Instead we just require
    // the button to be held down; clicking a card still works because a click is
    // released well before the 0.3s hold threshold.
    //
    // Bleed guard: when something blocks us (a prompt or viewer is up), reset
    // the timer AND require the left button to be released before counting can
    // resume. Without this, clicking Yes/No on the Activate Effect prompt closes
    // it but leaves the button down — the same press would then keep ticking and
    // immediately open the Pause Viewer behind it.
    {
        // "Blocked" = a modal that owns the pointer is up, so hold-left must NOT
        // start the Pause Viewer. effect_prompt_ (the chain Activate prompt / the
        // Pause Viewer itself), effect_choosing_ (chain card-pick), browse_active_
        // (pile/material browser), and menu_open_ (card action menu) are fully
        // modal, so they block everywhere.
        bool blocked = effect_prompt_ || effect_choosing_ || browse_active_ ||
                       menu_open_;
        // A spectator has no game to pause: the box would say "Game paused"
        // while the duel carries on without them.
        if (engine::IsSpectator()) blocked = true;
        // The "Activate this effect?" (EffectYN / option) prompt is NOT fully
        // modal — it floats over the board. Suppress the Pause Viewer only while
        // the cursor is INSIDE its box, so clicking Yes/No can't leak into a
        // pause, but you can still hold-left elsewhere on the mat to pause.
        if (!blocked && effchoice_open_) {
            ImVec2 mp = io.MousePos;
            if (mp.x >= effchoice_x0_ && mp.x <= effchoice_x1_ &&
                mp.y >= effchoice_y0_ && mp.y <= effchoice_y1_)
                blocked = true;
        }
        bool lmb_down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        // The Pause Viewer only opens on a hold over the OUTER BLACK AREA around the
        // mat — inside the field column, between the two hand strips, but NOT on the
        // mat art itself. That keeps it off cards, zones, the hands, the sidebar and
        // any UI; only the empty black margin qualifies.
        ImVec2 mp = io.MousePos;
        // Instead of defining the black area, DISABLE the hold over everything that is
        // content, and let whatever's left be the black area:
        //   • the mat art rectangle  → all zones + field cards + the mat itself
        //   • the two hand bands     → hand cards
        //   • the left sidebar       → card previewer + battle log panels
        //   • the top strip          → life bars / control buttons
        //   • any hovered ImGui item → SYS / settings / tabs and other buttons
        // Everything else is the outer black region.
        float hb = mat_h_ * 0.14f;                       // hand band height
        bool over_mat  = mp.x >= matart_x_ && mp.x <= matart_x_ + matart_w_ &&
                         mp.y >= matart_y_ && mp.y <= matart_y_ + matart_h_;
        bool over_left = mp.x < mat_x_;                   // sidebar column
        bool over_top  = mp.y < mat_y_;                   // life bars / controls
        bool over_hand = mp.x >= mat_x_ && mp.x <= mat_x_ + mat_w_ &&
                         (mp.y < mat_y_ + hb || mp.y > mat_y_ + mat_h_ - hb);
        bool in_black  = mat_w_ > 0.0f && mat_h_ > 0.0f &&
                         !over_mat && !over_left && !over_top && !over_hand &&
                         !ImGui::IsAnyItemHovered();
        if (blocked) {
            lmb_hold_ = 0.0f;
            if (lmb_down) lmb_release_required_ = true;
        } else if (lmb_release_required_) {
            lmb_hold_ = 0.0f;
            if (!lmb_down) lmb_release_required_ = false;
        } else if (lmb_down && in_black) {
            lmb_hold_ += io.DeltaTime;
            if (lmb_hold_ >= 0.5f) {          // hold 0.5 s on the black margin to pause
                if (!chain_open) {
                    effect_prompt_ = true;
                    effect_prompt_chain_ = false;
                }
                lmb_hold_ = 0.0f;
                lmb_release_required_ = true;
            }
        } else {
            lmb_hold_ = 0.0f;   // released, or the cursor left the black margin
        }
    }
    if (!chain_open) effect_choosing_ = false;

    ImGui::SetNextWindowPos(ImVec2(0,0));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0,0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Black());
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0,0,0,0));
    ImGui::Begin("##duel_bg", nullptr,
        (menu_bg::CoversWindow() ? ImGuiWindowFlags_NoBackground : 0) |
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    ImDrawList* dl = ImGui::GetWindowDrawList();

    // ── Background video (bottom layer, behind everything) ────────────────────
    // The v3 mat is transparent, so this is what shows through it. Drawn first,
    // straight after the window's flat black fill, so the mat, cards and every
    // overlay land on top. No-op when the choice is "None", the build has no
    // decoder, or the clip fails to open — the black fill just stays.
    RenderBackground(dl, sw, sh, ImGui::GetIO().DeltaTime);

    float pad      = S(12.0f);
    float info_w   = S(215.0f);          // card previewer column (left)
    float info_x   = pad;
    float log_w    = S(172.0f);          // battle log column (between previewer & mat)
    float log_x    = info_x + info_w + pad;
    float field_x  = log_x + log_w + pad;
    float field_w  = sw - field_x - pad;
    float top_h    = S(48.0f);           // life bars + turn crest strip (taller for the crest)
    float field_y  = pad + top_h + S(6.0f);
    float field_h  = sh - field_y - pad;
    // Snapshot the mat rectangle so popups (Activate Effect?, Pause Viewer, the
    // selection banner, the pile browser) can center on it rather than the whole
    // window. The window-center sits left of the mat because of the sidebar.
    mat_x_ = field_x; mat_y_ = field_y; mat_w_ = field_w; mat_h_ = field_h;

    duel::State& st = duel::Current();

    // Control buttons row across the TOP of the previewer column.
    float ctrl_h = S(38.0f);
    RenderSidebar(app, info_x, pad, info_w, ctrl_h);
    // The card previewer now fills the whole left column below the buttons.
    float side_top = pad + ctrl_h + S(8.0f);
    float side_h   = sh - side_top - pad;
    RenderInfoPanel(info_x, side_top, info_w, side_h);
    // The battle log sits to the right of the previewer, matched to the card frame's
    // height. The frame hugs the card image (trim + art, art at true card aspect), so
    // compute the same height here: (width - 2*trim) * cardAspect + 2*trim.
    float trim   = S(5.0f);
    float card_h = (info_w - 2.0f * trim) * (816.0f / 560.0f) + 2.0f * trim;
    if (card_h > side_h) card_h = side_h;
    // Folded, the log is its title row and nothing else. This is the height the
    // restrictions plaque is positioned from a few lines down, so the fold moves
    // BOTH panels — which is the point: a folded log that left a card-height hole
    // behind it would just be a missing log.
    // The two sidebar plaques remember whether they were folded (per player,
    // across duels and launches), and open and shut with an ease instead of a
    // jump: the plaque's height follows g_*_fold_t.
    if (!g_panel_folds_loaded) {
        g_panel_folds_loaded = true;
        log_open_      = prefs::GetBool("duel_log_open", true);
        restrict_open_ = prefs::GetBool("duel_restrict_open", true);
        g_log_fold_t      = log_open_ ? 1.0f : 0.0f;
        g_restrict_fold_t = restrict_open_ ? 1.0f : 0.0f;
    }
    {
        static bool s_log_saved = true, s_res_saved = true, s_init = false;
        if (!s_init) { s_init = true; s_log_saved = log_open_; s_res_saved = restrict_open_; }
        if (s_log_saved != log_open_)      { s_log_saved = log_open_;      prefs::SetBool("duel_log_open", log_open_); }
        if (s_res_saved != restrict_open_) { s_res_saved = restrict_open_; prefs::SetBool("duel_restrict_open", restrict_open_); }
        float fdt = ImGui::GetIO().DeltaTime;
        if (fdt > 0.1f) fdt = 0.1f;
        float k = fdt * 11.0f; if (k > 1.0f) k = 1.0f;
        g_log_fold_t      += ((log_open_ ? 1.0f : 0.0f) - g_log_fold_t) * k;
        g_restrict_fold_t += ((restrict_open_ ? 1.0f : 0.0f) - g_restrict_fold_t) * k;
        if (g_log_fold_t > 0.995f) g_log_fold_t = 1.0f;
        if (g_log_fold_t < 0.005f) g_log_fold_t = 0.0f;
        if (g_restrict_fold_t > 0.995f) g_restrict_fold_t = 1.0f;
        if (g_restrict_fold_t < 0.005f) g_restrict_fold_t = 0.0f;
    }
    float log_h = S(kPanelFoldedH) + (card_h - S(kPanelFoldedH)) * g_log_fold_t;
    UpdateBattleLog();
    RenderBattleLog(log_x, side_top, log_w, log_h);
    UpdateLogLights(std::min(ImGui::GetIO().DeltaTime, 0.1f));
    // The chain-auto toggles share the TOP control strip with the sidebar's icon
    // buttons: same y and height as that row, starting at the log column's left
    // edge — which is the first free pixel right of Shuffle — and ending exactly
    // at log_x + log_w, flush with the battle log beneath them. Drawn on THIS
    // window's draw list (inside ##duel_bg) like the log itself.
    // Not in a replay: nobody is chaining, the recording already holds every
    // answer, so the three modes would be switches wired to nothing.
    if (!replay::Playing())
        RenderChainToggles(log_x, pad, log_w, ctrl_h);
    // Everything the toggles used to occupy below the log now belongs to the
    // Player Restrictions panel, which takes the rest of the column down to the
    // bottom padding. Geometry is settled HERE with the rest of the sidebar, but
    // the panel is DRAWN after RenderField (below) — it runs the full height of
    // the window, and the board is painted onto this same draw list afterwards,
    // so anything the mat overhangs at the bottom would be laid on top of it.
    // Drawing it last is what keeps the plaque opaque against the board.
    // Skipped entirely if the window is too short to hold a readable panel,
    // rather than drawing a squashed unusable one.
    // Snug under the log — off log_h, never off card_h, so the gap between the
    // two plaques is the same handful of pixels whether the log is open or shut.
    // Tightened from S(10) to S(6): with the fold arrows making the pair read as
    // one stacked control, the old gap looked like a gap rather than a seam.
    float pr_y   = side_top + log_h + S(6.0f);
    float pr_max = (sh - pad) - pr_y;                     // room down to the padding
    // Open height is the panel's NATURAL size — what it measures with the log
    // open — and not "whatever is left". Folding the log frees a card's worth of
    // column, and letting the restrictions plaque swallow all of it stretched a
    // panel that holds a handful of short lines into a mostly-empty slab running
    // to the bottom of the screen. It moves UP with the log; it doesn't grow.
    // The leftover below it stays empty, which is the correct look: folding the
    // log is a request for less sidebar, not for a bigger second panel.
    float pr_nat = (sh - pad) - (side_top + card_h + S(6.0f));
    // Eased between the folded title row and the open height (see g_restrict_fold_t).
    float pr_h   = S(kPanelFoldedH) +
                   ((pr_nat < pr_max ? pr_nat : pr_max) - S(kPanelFoldedH)) * g_restrict_fold_t;
    if (pr_h < 0.0f) pr_h = 0.0f;
    // Open, the panel still needs enough room to be worth drawing at all; folded,
    // it only needs its title row, so a window too short for the full panel can
    // still show the header and its arrow rather than dropping the whole thing.
    const bool draw_restrictions = restrict_open_ ? (pr_h > S(64.0f))
                                                  : (pr_max > S(kPanelFoldedH));
    // ── Life bars + turn (centered on the field, clear of the settings tab) ────
    // EdoPro-style: a crimson fill that depletes proportionally to LP lost from
    // the starting total. The fill eases toward the true value so damage visibly
    // drains the bar. Left = you, Right = opponent.
    float field_cx = field_x + field_w * 0.5f;
    float lp_total = field_w * 0.62f;
    float lp_gap   = S(80.0f);
    float lp_w     = (lp_total - lp_gap) * 0.5f;
    float lp_left  = field_cx - lp_total * 0.5f;

    // Track the starting LP as the "full bar" reference (first time we see it).
    // Viewer-relative: the LEFT bar is the local player, the RIGHT the opponent.
    const int me  = engine::LocalSeat();
    const int foe = 1 - me;
    if (!lp_init_) {
        disp_lp_[0] = (float)st.players[0].life;
        disp_lp_[1] = (float)st.players[1].life;
        for (int p = 0; p < 2; ++p)
            g_lp_roll[p] = LpRoll{ st.players[p].life, st.players[p].life,
                                   st.players[p].life, -1.0f, 0.0f };
        start_lp_   = st.players[0].life > 0 ? st.players[0].life : 8000;
        lp_init_    = true;
        // A new duel's totals are not a change. The drop detector below never
        // minded (a reset only ever goes UP), but it now reports gains as well,
        // and 2400 → 8000 across a restart would have read as a recovery.
        prev_real_lp_[0] = prev_real_lp_[1] = -1;
        g_lp_vig[0].t = g_lp_vig[1].t = -1.0f;
        g_lp_low[0] = g_lp_low[1] = 0.0f;
        g_strike = LastStrike{};
        FinReset();
    }
    // ── Count each life total to its new value ────────────────────────────────
    // The BAR used to ease on an exponential of its own (d × dt × 6) while the
    // NUMBER snapped. Both now come off the same roll, which is most of the
    // point of the change: a bar that finishes draining half a second before the
    // digits stop ticking reads as two animations disagreeing, not as one event.
    // The exponential also never actually LANDED — it approached the target and
    // was cut off by the < 1.0 epsilon — whereas the roll ends on its last frame
    // by construction, exactly as the cue stops sounding.
    //
    // Detection compares against where the roll is HEADED rather than against a
    // stored previous value, so a second hit landing mid-count retargets from
    // wherever the digits have got to instead of snapping back and restarting.
    float lp_dt = ImGui::GetIO().DeltaTime;
    for (int p = 0; p < 2; ++p) {
        int cur  = st.players[p].life;
        int want = (g_lp_roll[p].t >= 0.0f) ? g_lp_roll[p].to : g_lp_roll[p].shown;
        if (cur != want) {
            g_lp_roll[p].from = g_lp_roll[p].shown;
            g_lp_roll[p].to   = cur;
            g_lp_roll[p].t    = 0.0f;
            g_lp_roll[p].dur  = LpRollDur(engine::LastLpChange(p));
        }
        float lp_step = lp_dt;
        if (lp_step > 0.25f) lp_step = 0.25f;   // a hitch shouldn't teleport it
        LpRollAdvance(g_lp_roll[p], lp_step);
        // The bar fill reads disp_lp_ and now follows the count exactly.
        disp_lp_[p] = (float)g_lp_roll[p].shown;
    }

    // Draw an integer from the gold digit sheet (0–16 across 9 cols × 2 rows). For
    // LP we use per-digit slots 0–9. Centered on (cx,cy) at glyph height dh.
    int nsw=0, nsh=0; ImTextureID numsheet = textures::GetUI("number_sheet", &nsw, &nsh);
    auto draw_sheet_number = [&](float cx, float cy, int value, float dh, ImU32 col) {
        char nb[16]; std::snprintf(nb, sizeof(nb), "%d", value < 0 ? 0 : value);
        int nd = (int)std::strlen(nb);
        float dw  = dh * (110.0f / 200.0f);     // per-glyph cell aspect
        float adv = dw * 0.82f;                 // tighten (glyphs are padded in-cell)
        float total = adv * (nd - 1) + dw;
        float x = cx - total * 0.5f, y = cy - dh * 0.5f;
        if (!numsheet) {                        // fallback: gilded font numeral
            ImFont* nf = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
            ImVec2 ts = nf->CalcTextSizeA(dh, FLT_MAX, 0.0f, nb);
            duelui::GoldText(dl, nf, dh, ImVec2(cx - ts.x*0.5f, cy - ts.y*0.5f), nb);
            return;
        }
        for (int i = 0; i < nd; ++i) {
            int d = nb[i] - '0';                // 0..9
            int ci = d % 9, ri = d / 9;         // 0..8 → row0; 9 → row1 col0
            ImVec2 uv0((float)ci / 9.0f, (float)ri / 2.0f);
            ImVec2 uv1((float)(ci+1) / 9.0f, (float)(ri+1) / 2.0f);
            dl->AddImage(numsheet, ImVec2(x, y), ImVec2(x + dw, y + dh), uv0, uv1, col);
            x += adv;
        }
    };

    // `real_lp` is the true total and what the fill shows: a hit takes its whole
    // chunk at once. `disp_lp` is the counting total, and the span between the two
    // is what was lost, left as a dark ghost that shrinks as the digits run down.
    // `low` (0..1) is the low-life warning.
    auto lp_bar = [&](ImVec2 mn, ImVec2 mx, int show_lp, float disp_lp, bool is_you,
                      float tw, float real_lp, float low) {
        // GetUIScaled, not GetUI. Aimer: "the gold rim around the lifepoint bars
        // doesn't always fully show when the game is resized down."
        //
        // The assets are 1040x124 and the bar is drawn at its native aspect, so
        // a window resized down draws that 124px-tall art at 40px or less — past
        // 3x minification. GL_LINEAR reads four texels no matter how far a
        // texture is being shrunk, so a rim that is about four source rows out of
        // 124 is decided by whichever four texels happen to fall under each
        // pixel. That is why it comes and goes rather than simply getting
        // thinner: it is aliasing, and WHICH texels get sampled changes with the
        // window size. GetUIScaled hands back a copy box-filtered to roughly the
        // drawn height once, at load time, so every source row is accounted for
        // in what the sampler reads. (See its header comment — this is the same
        // failure the arced hands had.)
        const int want_h = (int)(mx.y - mn.y + 0.5f);
        ImTextureID frame = textures::GetUIScaled("lp_bar_frame", want_h);
        ImTextureID fill  = textures::GetUIScaled(is_you ? "lp_bar_you"
                                                         : "lp_bar_opponent", want_h);
        const ImU32 white = IM_COL32_WHITE;
        // Going up, the fill follows the count; going down, it is already there.
        float frac  = start_lp_ > 0 ? std::min(disp_lp, real_lp) / (float)start_lp_ : 0.0f;
        float gfrac = start_lp_ > 0 ? disp_lp / (float)start_lp_ : 0.0f;
        frac  = std::clamp(frac,  0.0f, 1.0f);
        gfrac = std::clamp(gfrac, 0.0f, 1.0f);

        // `tw` is this seat's eased turn weight (0 = waiting, 1 = it's their turn).
        // One slow breath drives both cues below, so the glow and the fill pulse
        // as one thing rather than two effects that happen to be on the same bar.
        float pulse = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 2.1f);

        // ── Turn glow, outer half ────────────────────────────────────────────
        // Concentric strokes stepping outward from the frame, each fainter than
        // the last, drawn BEFORE the bar so the halo sits behind the ornate
        // border and spills outward instead of washing over the artwork. The
        // whole thing is scaled by tw, so the inactive player's bar has no glow
        // at all and the active one's is unmistakable from across the screen.
        //
        // This used to be the ENTIRE effect, and it was the wrong place to put
        // it. Three fat S(4.8) strokes reaching S(13.2) out at alpha 74 is not a
        // glow, it is a coloured border drawn around a coloured border: far
        // enough out to read as its own shape, thick enough that each stroke was
        // individually visible as a band, and bright enough at the outermost
        // ring — where a glow should already be gone — to have a hard edge
        // against the background. All three of those are what "harsh" means.
        //
        // The rewrite moves the LIGHT inside the bar (see the inner glow below)
        // and leaves out here only the small amount of spill that sells the bar
        // as a source rather than a surface. Five thin strokes instead of three
        // fat ones, over less than half the distance, with the stroke width
        // (S(1.7)) EXCEEDING the step (S(1.15)) so consecutive strokes overlap
        // and the banding fills itself in. Peak alpha drops 74 → 38 and the
        // falloff goes from k² to k³, so the outermost ring lands at ~0.3/255
        // and is skipped outright — the halo ends by fading to nothing rather
        // than by running out of rings.
        if (tw > 0.004f) {
            float amp = tw * (0.66f + 0.34f * pulse);
            const int RINGS = 5;
            for (int i = RINGS; i >= 1; --i) {
                float ex = S(1.15f) * (float)i;
                float k  = 1.0f - (float)(i - 1) / (float)RINGS;   // 1 at the rim
                int a = (int)(38.0f * amp * k * k * k);
                if (a <= 1) continue;
                ImU32 gc = is_you ? IM_COL32( 78, 158, 255, a)
                                  : IM_COL32(255,  58,  74, a);
                dl->AddRect(ImVec2(mn.x - ex, mn.y - ex), ImVec2(mx.x + ex, mx.y + ex),
                            gc, S(7.0f) + ex, 0, S(1.7f));
            }
        }

        if (frame && fill) {
            // Empty ornate frame as the base, then the tinted fill clipped from the
            // left to the current LP fraction so damage visibly drains it. Both
            // assets share the same gold border, so the depleted (right) side of the
            // bar stays seamless as the fill recedes.
            dl->AddImage(frame, mn, mx, ImVec2(0,0), ImVec2(1,1), white);
            if (gfrac > frac + 0.001f) {
                const float gx0 = mn.x + (mx.x - mn.x) * frac, gx1 = mn.x + (mx.x - mn.x) * gfrac;
                const float gm  = mn.y + (mx.y - mn.y) * 0.45f;
                dl->AddImage(fill, ImVec2(gx0, mn.y), ImVec2(gx1, mx.y), ImVec2(frac, 0.0f), ImVec2(gfrac, 1.0f),
                             IM_COL32(190, 170, 170, 255));
                const ImU32 gp = IM_COL32(120, 16, 22, 190), gz = IM_COL32(120, 16, 22, 0);
                dl->AddRectFilledMultiColor(ImVec2(gx0, mn.y), ImVec2(gx1, gm), gz, gz, gp, gp);
                dl->AddRectFilledMultiColor(ImVec2(gx0, gm), ImVec2(gx1, mx.y), gp, gp, gz, gz);
            }
            if (frac > 0.001f) {
                ImVec2 fmx(mn.x + (mx.x - mn.x) * frac, mx.y);
                dl->AddImage(fill, mn, fmx, ImVec2(0.0f, 0.0f), ImVec2(frac, 1.0f), white);
                // ── Brighten the FILLED portion ──────────────────────────────
                // The fill assets are very dark (mean luminance ~27 red / ~32 blue),
                // so the bar barely reads and the drain least of all. A TINT can't
                // help — it multiplies, so it only ever darkens — which means the
                // lift has to be a wash ON TOP.
                //
                // The wash must FADE OUT at every edge. Any hard boundary is visible
                // as a streak, because the assets carry their own gold trim baked in
                // (bright columns 1-5 and 1033-1037; bright rows ~10-14 and ~118-122)
                // and an inset wash stops in the middle of the art rather than lining
                // up with anything. The old version inset x by ins*0.5 and y by 0.14H
                // — leaving unwashed strips down the right and along the bottom, and
                // the right-hand one is the streak you could see.
                //
                // So: span the drawn fill EXACTLY (mn.x..fmx.x, full height) and let
                // alpha do the work — 0 at the top and bottom edges, peaking just
                // above centre. Two stacked gradients, because AddRectFilledMultiColor
                // only takes four CORNER colours: one rect can fade one way only and
                // would still leave a hard edge where it begins.
                //
                // The wash colour and its strength both RAMP WITH THE TURN. Two
                // separate things are moving, and they have to move together to
                // read as one signal: the tint slides from a softer, milkier
                // blue/red toward a pure one (dropping the off-channels is what
                // saturation IS in this space), while the peak alpha climbs so
                // more of that purer colour actually lands. The old fixed values
                // sat near the low end of both ramps, which is why the bars read
                // dull — they were permanently parked at "not your turn".
                float mid = mn.y + (mx.y - mn.y) * 0.42f;
                auto mixi = [](int a, int b, float t) {
                    return (int)(a + (b - a) * t + 0.5f);
                };
                int pr, pg, pb, pa;
                if (is_you) {          // blue: pull green/red down as it saturates
                    pr = mixi(112,  56, tw);
                    pg = mixi(178, 148, tw);
                    pb = 255;
                    pa = mixi(126, 188, tw);
                } else {               // red: pull green/blue down as it saturates
                    pr = 255;
                    pg = mixi( 98,  44, tw);
                    pb = mixi(114,  58, tw);
                    pa = mixi(158, 214, tw);
                }
                // The breath only exists on the active bar (tw scales it away),
                // and it dips rather than spikes so the peak stays the peak.
                pa = (int)(pa * (1.0f - 0.10f * tw * (1.0f - pulse)));
                // Low life: the bar sinks to a deep crimson and back, slowly.
                if (low > 0.004f) {
                    const float lk = low * (0.42f + 0.50f * (0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 3.4f)));
                    pr = mixi(pr, 176, lk); pg = mixi(pg, 6, lk); pb = mixi(pb, 18, lk);
                    pa = mixi(pa, 232, lk);
                }
                if (pa > 255) pa = 255;
                ImU32 pk = IM_COL32(pr, pg, pb, pa);
                ImU32 zz = IM_COL32(pr, pg, pb, 0);
                dl->AddRectFilledMultiColor(ImVec2(mn.x, mn.y), ImVec2(fmx.x, mid),
                                            zz, zz, pk, pk);
                dl->AddRectFilledMultiColor(ImVec2(mn.x, mid), ImVec2(fmx.x, mx.y),
                                            pk, pk, zz, zz);

                // ── Turn glow, inner half ────────────────────────────────────
                // Where the light actually lives now. Strokes stepping INWARD
                // from the filled span rather than outward from the frame, so
                // the colour pools against the inside of the gold trim and the
                // bar reads as lit from within instead of as an object with a
                // lamp parked behind it.
                //
                // Containment is structural, not a tuning choice: every stroke
                // is inset from a rect that is itself inside the frame, so no
                // amount of brightness can put light where the bar isn't. That
                // is precisely what buys the extra intensity — peak alpha here
                // is 96 against the outer halo's 38, and it still reads as
                // quieter, because bright light inside a defined shape looks
                // like the shape glowing while faint light outside one looks
                // like a smudge.
                //
                // Drawn AFTER the fill and its wash so it sits on top of the
                // artwork, and clipped to fmx.x so a bar drained to a sliver
                // glows only along that sliver — the glow tracks the LP, which
                // is the one place the old outer halo was actively misleading
                // (it ringed the full frame no matter how empty the bar was).
                {
                    float iamp = tw * (0.70f + 0.30f * pulse);
                    const int IN_RINGS = 5;
                    for (int i = 1; i <= IN_RINGS; ++i) {
                        float ins = S(1.15f) * (float)(i - 1);
                        float k   = 1.0f - (float)(i - 1) / (float)IN_RINGS;
                        int a = (int)(96.0f * iamp * k * k);
                        if (a <= 1) continue;
                        ImVec2 imn(mn.x + ins,  mn.y + ins);
                        ImVec2 imx(fmx.x - ins, mx.y - ins);
                        // A nearly-drained bar runs out of room to inset into
                        // before it runs out of rings. Stop rather than draw an
                        // inverted rect.
                        if (imx.x - imn.x < S(2.0f) || imx.y - imn.y < S(2.0f))
                            break;
                        ImU32 gc = is_you ? IM_COL32(126, 190, 255, a)
                                          : IM_COL32(255, 116, 128, a);
                        dl->AddRect(imn, imx, gc, S(4.0f), 0, S(1.7f));
                    }
                }
            }
        } else {
            // Fallback: the previous hand-drawn bar if the assets are missing.
            float r = S(7.0f);
            dl->AddRectFilled(mn, mx, theme::U32(duelui::PANEL_BLK), r);
            float inset = S(2.5f);
            ImVec2 fmn(mn.x+inset, mn.y+inset), fend(mx.x-inset, mx.y-inset);
            float ri = r - inset; if (ri < S(1.0f)) ri = S(1.0f);
            float fill_w = (fend.x - fmn.x) * frac;
            if (fill_w > 1.0f)
                dl->AddRectFilled(fmn, ImVec2(fmn.x+fill_w, fend.y), theme::U32(0xC81C30), ri);
            dl->AddRect(mn, mx, theme::U32(duelui::ENGRAVE2), r, 0, S(1.0f));
            dl->AddRect(ImVec2(mn.x+S(1.0f), mn.y+S(1.0f)), ImVec2(mx.x-S(1.0f), mx.y-S(1.0f)),
                        theme::U32(duelui::GOLD_MID), r > S(1.0f) ? r-S(1.0f) : 0.0f, 0, S(2.0f));
        }
        // LP number — the previewer's gilded Cinzel numerals, NOT the digit
        // sheet. The sheet's glyphs are a fixed bitmap: they can't take GoldText's
        // gradient or its engraved edge, and sat next to a card's ATK/DEF they
        // read as a different typeface on the same screen. Same font, same
        // treatment, one look. (The TURN counter keeps the sheet — those digits
        // sit inside the crest artwork and belong to it.)
        //
        // Three constants, all empirical and all here to be turned. The first two
        // were originally guessed from how the digit SHEET was padded, and both
        // guesses were wrong in a way you could measure off a screenshot: the
        // comment claimed a digit's ink runs 0.70×dh tall and sits centred 0.59×dh
        // below the top of the line box. Measured against this font at the size
        // the bars actually use, the ink runs 0.524×dh and its centre is 0.458×dh
        // down. Two consequences, and they're exactly the two complaints: the
        // number came out ~34% larger than intended, and it sat about an eighth of
        // a bar height HIGH, because the placement subtracted a centre offset that
        // was too big.
        //
        // kLpDigitScale is now back-solved rather than guessed — ink height lands
        // at 0.524 × 0.88 ≈ 0.46 of the bar, which leaves real air above and below
        // the digits inside the frame's ~0.85 inner span.
        // Reduced a further 10% (0.88 → 0.792), which lands the ink at about
        // 0.524 × 0.792 ≈ 0.415 of the bar height.
        //
        // No recentring constant had to change with it, and that is worth saying
        // plainly because it looks like an oversight otherwise: BOTH placement
        // terms below are expressed in units of dh, so they rescale with the
        // glyphs automatically. Horizontally the run is measured at the new dh
        // and halved; vertically the ink centre is a FRACTION of dh subtracted
        // from the bar's centre line, so the ink centre lands on the bar centre
        // for any dh at all. Turning kLpDigitScale is therefore safe on its own —
        // the number stays centred in both axes at whatever size you pick.
        constexpr float kLpDigitScale = 0.792f;  // ink ≈ 0.524 × this × bar height
        constexpr float kLpInkCentre  = 0.458f;  // ink centre as a fraction of dh
        // Engrave trim. The offset here already floors at 1 px (0.06 × dh × 0.30
        // is under a pixel at these sizes), so the only lever left for thinning
        // the outline further is its darkness — and it needed thinning, because
        // GoldText stamps the dark eight times in a ring and the four diagonals
        // pile onto the four cardinals at every corner. At 0.70 those overlaps
        // compounded to near-solid black and the digits read as outlined rather
        // than engraved. 0.36 keeps a definite edge on the strokes while letting
        // the gold underneath stay the thing you actually see.
        constexpr float kLpEngraveScale = 0.30f;
        constexpr float kLpEngraveAlpha = 0.36f;
        {
            ImFont* lnf = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
            char lpb[16];
            std::snprintf(lpb, sizeof(lpb), "%d", show_lp < 0 ? 0 : show_lp);
            float dh = (mx.y - mn.y) * kLpDigitScale;
            ImVec2 lts = lnf->CalcTextSizeA(dh, FLT_MAX, 0.0f, lpb);
            // Brighter gilding. The gradient used to run GOLD_HI → GOLD_BRNZ, and
            // bronze (0xB9893B, luminance ~145) is dark enough that the bottom
            // half of every digit fell away against the bar behind it — the digits
            // looked dull from the waist down. It now runs GOLD_HI → GOLD
            // (0xE7C873, ~200), so the gradient still reads as a gradient and the
            // whole numeral stays bright end to end.
            duelui::GoldText(dl, lnf, dh,
                             ImVec2((mn.x + mx.x) * 0.5f - lts.x * 0.5f,
                                    (mn.y + mx.y) * 0.5f - dh * kLpInkCentre), lpb,
                             duelui::GOLD_HI, duelui::GOLD, true,
                             kLpEngraveScale, kLpEngraveAlpha);
        }
    };

    // Draw each bar at the asset's native aspect (1040×124), near the top of the
    // strip (the crest hangs below in the centre gap), so the ornate frame isn't
    // stretched. Falls back to filling the strip if it's shorter than the aspect.
    float bar_h = lp_w * (124.0f / 1040.0f);
    if (bar_h > top_h) bar_h = top_h;
    float bar_y = pad + S(3.0f);

    // ── Ease each seat's turn weight ──────────────────────────────────────────
    // st.active is a CORE seat, the same index g_lp_roll and st.players use, so it
    // compares directly against me/foe with no viewer-relative flip. A duel that
    // hasn't started (no active_test) leaves both weights falling to zero, so the
    // bars sit neutral on a dead board rather than one of them glowing at nothing.
    // The rate is deliberately slower than a phase change: roughly a third of a
    // second to swell, which reads as the turn passing rather than as a light
    // being switched.
    {
        float k = lp_dt * 3.2f;
        if (k > 1.0f) k = 1.0f;
        for (int p = 0; p < 2; ++p) {
            float target = (st.active_test && st.active == p) ? 1.0f : 0.0f;
            g_lp_turn_w[p] += (target - g_lp_turn_w[p]) * k;
            if (g_lp_turn_w[p] < 0.0f) g_lp_turn_w[p] = 0.0f;
            if (g_lp_turn_w[p] > 1.0f) g_lp_turn_w[p] = 1.0f;
        }
    }

    for (int p = 0; p < 2; ++p)
        g_lp_low[p] += ((settings::CardAnimOn(settings::CardAnim::LowLife) ? LpLowGoal(st.players[p].life, start_lp_) : 0.0f) - g_lp_low[p]) *
                       (1.0f - std::exp(-std::min(lp_dt, 0.1f) * 3.0f));

    ImVec2 lp1(lp_left, bar_y), lp1e(lp_left + lp_w, bar_y + bar_h);
    // Both bars print the ROLLED total, not the true one: the count is the whole
    // feature, and printing st.players[..].life here would show the final number
    // the instant the damage landed with the bar still draining beneath it.
    lp_bar(lp1, lp1e, g_lp_roll[me].shown, disp_lp_[me], true,
           g_lp_turn_w[me], (float)st.players[me].life, g_lp_low[me]);                                       // you (local) — blue fill

    ImVec2 lp2(lp_left + lp_w + lp_gap, bar_y), lp2e(lp_left + lp_total, bar_y + bar_h);
    g_lpbar_cx[0] = (lp1.x + lp1e.x) * 0.5f;
    g_lpbar_cx[1] = (lp2.x + lp2e.x) * 0.5f;
    g_lpbar_bottom = lp1e.y;
    lp_bar(lp2, lp2e, g_lp_roll[foe].shown, disp_lp_[foe], false,
           g_lp_turn_w[foe], (float)st.players[foe].life, g_lp_low[foe]);                                      // opponent — red fill

    // Where the restriction reader will sit, if one is open. Taken from the bars
    // themselves rather than recomputed at the draw site: the note is meant to
    // land ON this strip, and two copies of "where the strip is" is two places
    // for that to stop being true.
    restrict_note_x_ = lp_left;
    restrict_note_w_ = lp_total;
    restrict_note_y_ = bar_y;

    // ── The turn clock ───────────────────────────────────────────────────────
    // In the empty span between the chain toggles and the blue life bar, which
    // is where Aimer asked for it and is the only free ground on this strip. The
    // toggles end flush with the log column; the bar starts at lp_left. Drawn
    // AFTER the bars so nothing of theirs (the outer turn glow reaches S(6) past
    // the rim) lands on top of it.
    {
        const float cl_x0 = log_x + log_w + S(10.0f);
        const float cl_x1 = lp_left - S(14.0f);
        RenderTurnClock(dl, cl_x0, cl_x1, bar_y, bar_h);
    }

    // Detect LP drops → spawn a floating "-NNNN" under the bar that took it.
    //
    // This used to spawn at `pad` — the very TOP of the strip — and then RISE
    // (f.y - k*26), so the number climbed straight off the top of the screen and
    // you only ever caught a clipped sliver of it. It now starts just under its
    // bar and falls INTO the field, where there's room for it.
    //
    // Placed here, after the bars, because bar_y/bar_h don't exist further up.
    for (int p = 0; p < 2; ++p) {
        int cur = st.players[p].life;
        if (prev_real_lp_[p] >= 0 && cur < prev_real_lp_[p]) {
            float bx = (p == me) ? (lp_left + lp_w * 0.5f)
                                 : (lp_left + lp_w + lp_gap + lp_w * 0.5f);
            // ── The number flies from what was hit to the bar it came off ─────
            // From the struck card when a blow has just landed (the attacker's
            // own card when it is the attacker who takes the damage), otherwise
            // from that player's side of the field. Its sparks and splat at the
            // bar go off when it gets there.
            LpFloat f;
            f.x = matart_x_ + matart_w_ * 0.5f;
            f.y = matart_y_ + matart_h_ * (p == me ? 0.74f : 0.24f);
            if (engine::LastLpChange(p) == engine::LpChange::AttackDamage &&
                ImGui::GetTime() - g_strike.t < 2.5) {
                const bool own = (g_strike.con == p);
                f.x = own ? g_strike.ax : g_strike.hx;
                f.y = own ? g_strike.ay : g_strike.hy;
            }
            f.tx = bx; f.ty = bar_y + bar_h * 0.5f;
            f.t = 0.0f; f.dur = 0.92f;
            f.fly = true; f.seat = p;
            if (!settings::CardAnimOn(settings::CardAnim::DamageNumber)) {
                // The plain way: from under the bar out toward a corner, right when
                // the opponent was hit and left when you were.
                f.fly = false; f.dur = 1.6f;
                f.x = bx; f.y = bar_y + bar_h + S(2.0f);
                f.tx = f.x + ((p != me ? sw - S(60.0f) : S(60.0f)) - f.x) * 0.75f;
                f.ty = f.y + (S(28.0f) - f.y) * 0.75f;
                HitSplat hs;
                hs.cx = bx; hs.cy = bar_y + bar_h * 0.5f; hs.r = bar_h * 1.35f; hs.t = 0.0f;
                hs.seed = (uint32_t)(p * 7919 + (prev_real_lp_[p] - cur));
                hit_splats_.push_back(hs);
                dfx::HitSparks(hs.cx, hs.cy, hs.r, 0.0f, 0.0f);
            }
            f.amount = prev_real_lp_[p] - cur; f.col = theme::U32(0xFF6A6A);
            lp_floats_.push_back(f);
            dfx::LpShed(bx, bar_y + bar_h * 0.5f, lp_w, false);     // the bar itself sheds red motes

            // ...and the edge of the screen on that player's side flushes red,
            // harder for a bigger hit (4000 or more is the full wash).
            float vig_s = 0.40f + 0.60f * std::sqrt((float)(prev_real_lp_[p] - cur) / 4000.0f);
            g_lp_vig[p].t = 0.0f;
            g_lp_vig[p].strength = vig_s > 1.0f ? 1.0f : vig_s;
            g_lp_vig[p].heal = false;
        } else if (prev_real_lp_[p] >= 0 && cur > prev_real_lp_[p] && st.phase != 0) {
            // (st.phase != 0: before the first phase the core may still be
            // setting the starting totals, and a raised starting LP is not a gain.)
            //
            // Recovery: the same float, quieter. It carries a NEGATIVE amount —
            // LpFloat has no sign field and the draw below prints "+N" for one —
            // in green-gold, and it travels only a short way up from the bar
            // rather than being thrown at a corner: a gain is not a blow.
            float bx = (p == me) ? (lp_left + lp_w * 0.5f)
                                 : (lp_left + lp_w + lp_gap + lp_w * 0.5f);
            LpFloat f; f.x = bx; f.y = bar_y + bar_h + S(26.0f);
            f.tx = f.x; f.ty = bar_y + bar_h + S(4.0f);
            f.t = 0.0f; f.dur = 1.2f;
            f.amount = -(cur - prev_real_lp_[p]); f.col = theme::U32(0xC8E678);
            lp_floats_.push_back(f);
            dfx::LpShed(bx, bar_y + bar_h, lp_w, true);   // green-gold motes rising with the "+N"

            float vig_s = 0.40f + 0.60f * std::sqrt((float)(cur - prev_real_lp_[p]) / 4000.0f);
            g_lp_vig[p].t = 0.0f;
            g_lp_vig[p].strength = vig_s > 1.0f ? 1.0f : vig_s;
            g_lp_vig[p].heal = true;
        }
        prev_real_lp_[p] = cur;
    }

    // Hit splats (advance + draw + cull). After the floating numbers, so the
    // burst sits OVER the digits for its brief life rather than being covered by
    // them — the number lingers 1.6s and the splat is gone in 0.45s, so the one
    // that's still on screen at the end is the one that should be readable.
    for (auto& hs : hit_splats_) {
        hs.t += lp_dt;
        DrawHitSplat(dl, hs.cx, hs.cy, hs.r, hs.t, hs.seed);
    }
    hit_splats_.erase(std::remove_if(hit_splats_.begin(), hit_splats_.end(),
        [](const HitSplat& h){ return h.t >= kHitSplatDur; }), hit_splats_.end());

    // Turn counter — a "TURN" label with the ornate diamond crest beneath it, the
    // turn number set inside the crest from the gold digit sheet. Kept within the
    // top strip (above the mat) so it never covers the opponent's centre monster
    // zone, which sits at the top-centre of the field.
    {
        ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();
        float tsz = S(11.0f);
        const char* tlab = "TURN";
        ImVec2 tts = lf->CalcTextSizeA(tsz, FLT_MAX, 0.0f, tlab);
        duelui::GoldText(dl, lf, tsz, ImVec2(field_cx - tts.x*0.5f, pad + S(1.0f)), tlab);

        float dsz = S(39.0f);                          // crest size (~50% larger)
        float dcy = pad + S(1.0f) + tts.y + S(1.0f) + dsz*0.5f;
        // GetUIScaled, for the reason the life-bar frame uses it. Aimer: the gold
        // rim "also isnt fully rendering on the turn counter diamond too".
        //
        // Measured: turn_crest.png is 240x240 and this draws it at S(39) — 58px
        // at 1080p, 29px at the smallest UI scale. That is 4.1x minification,
        // rising to 8.2x. GL_LINEAR reads four texels however far a texture is
        // shrunk, so a rim two or three source rows thick is decided by whichever
        // four happen to land under each pixel, and it flickers in and out with
        // the window size rather than simply getting thinner.
        //
        // Deliberately NOT applied to number_sheet below it: that is a SHEET
        // addressed by sub-rect UVs, and box-filtering one bleeds neighbouring
        // digits into each other at the cell edges.
        int cw=0, ch=0;
        ImTextureID crest = textures::GetUIScaled("turn_crest", (int)(dsz + 0.5f), &cw, &ch);
        // The bloom: a soft warm-gold glow just outside the diamond's rim, drawn
        // here instead of shipped as a second copy of the crest picture. Stacked
        // diamonds, largest first, each faint, so the light builds toward the rim;
        // the crest's own opaque face then covers the middle. The rim's corners
        // sit at 0.42 of the crest's size from its centre.
        //
        // Only on your own turn, and then breathing slowly (about four seconds a
        // breath); on the opponent's turn the crest has no glow at all. It fades
        // in and out over a moment when the turn changes rather than snapping.
        static float s_turn_glow = 0.0f;
        {
            const float want = (st.active == 0) ? 1.0f : 0.0f;
            const float k = 1.0f - std::exp(-ImGui::GetIO().DeltaTime * 4.0f);
            s_turn_glow += (want - s_turn_glow) * k;
        }
        if (crest && s_turn_glow > 0.01f) {
            const float breath = 0.5f - 0.5f * std::cos((float)ImGui::GetTime() * 1.57f);
            const float a = s_turn_glow * (0.25f + 0.75f * breath);
            const float r0 = dsz * 0.42f, reach = dsz * (0.10f + 0.06f * breath);
            const int   n  = 10;
            for (int i = n; i >= 1; --i) {
                const float r = r0 + reach * (float)i / (float)n;
                const ImVec2 q[4] = { ImVec2(field_cx, dcy - r), ImVec2(field_cx + r, dcy),
                                      ImVec2(field_cx, dcy + r), ImVec2(field_cx - r, dcy) };
                dl->AddConvexPolyFilled(q, 4, IM_COL32(215, 148, 54, (int)(14.0f * a + 0.5f)));
            }
        }
        if (crest)
            dl->AddImage(crest, ImVec2(field_cx - dsz*0.5f, dcy - dsz*0.5f),
                         ImVec2(field_cx + dsz*0.5f, dcy + dsz*0.5f),
                         ImVec2(0,0), ImVec2(1,1), IM_COL32_WHITE);
        // Turn number inside the crest (digit sheet), sized to sit within the diamond.
        draw_sheet_number(field_cx, dcy, st.turn, dsz * 0.44f, IM_COL32_WHITE);
    }

    // ── Summon flash → arm the per-card bloom ────────────────────────────────
    // When the engine reports a Normal/Special Summon, arm a pending bloom for the
    // summoned card's zone. RenderField (next) ignites it the frame the card lands.
    {
        uint32_t sfid = engine::SummonFlashId();
        if (sfid != summon_flash_seen_id_) {
            summon_flash_seen_id_ = sfid;
            uint8_t sloc = engine::SummonFlashLocation();
            if (sfid != 0 && sloc != 0) {
                summon_bloom_con_     = engine::SummonFlashController();
                summon_bloom_loc_     = sloc;
                summon_bloom_seq_     = engine::SummonFlashSequence();
                summon_bloom_kind_    = engine::SummonFlashType();
                summon_bloom_pending_ = true;
                summon_bloom_pending_t_ = 0.0f;
                summon_bloom_t_       = -1.0f;   // (re)start clean on the new summon
            }
        }
    }

    // During a finishing blow the board's own clocks run slow; the bars, the
    // numbers and the result keep real time.
    const float fin_dt = io.DeltaTime;
    if (g_fin_t >= 0.0f) {
        io.DeltaTime = fin_dt * FinTimeScale();
        g_fin_lag   += fin_dt - io.DeltaTime;
    }
    const int field_v0 = dl->VtxBuffer.Size;
    RenderField(app, field_x, field_y, field_w, field_h);
    // A jolt moves what was just drawn, not where anything is: clicks and hovers
    // still use the board's real position.
    {
        const ImVec2 jo = dfx::JoltOffset(fin_dt);
        if (jo.x != 0.0f || jo.y != 0.0f)
            for (int vi = field_v0; vi < dl->VtxBuffer.Size; ++vi) {
                dl->VtxBuffer[vi].pos.x += jo.x;
                dl->VtxBuffer[vi].pos.y += jo.y;
            }
    }

    // Player Restrictions, drawn AFTER the board on purpose (its geometry was
    // computed up with the rest of the sidebar). The panel runs to the bottom of
    // the window, which is exactly where the mat is widest, so drawing it with the
    // other sidebar widgets left the board painted over its lower half. Last wins.
    if (draw_restrictions)
        RenderPlayerRestrictions(log_x, pr_y, log_w, pr_h);

    // Lower-right test-duel "System" button + upward-expanding cheat menu, drawn
    // last so it sits on top of the hand. TEST DUELS ONLY — its actions summon/spawn
    // cards, which would be cheating in a live or LAN game, so it's gated on the
    // test-duel flag and never shown otherwise.
    if (duel::Current().active_test)
        RenderSystemMenu(app, sw, sh);
    else
        ClearSystemUiRects();       // no overlay this duel — release the corner
    if (duel::Current().active_test)
        RenderSysSummonBrowser(app, sw, sh);

    // ── Card-activation pop-up ───────────────────────────────────────────────
    // A new chain link forming = a card effect activating. Pop that card up at
    // the mat centre (the engine pauses here for pacing, so it stays readable).
    {
        const auto& links = engine::ChainLinks();
        const engine::ChainLink* top = nullptr;
        for (const auto& cl : links)
            if (!top || cl.link > top->link) top = &cl;
        if (top && top->link > announce_top_link_ && top->code != 0) {
            announce_top_link_ = top->link;
            announce_code_     = top->code;
            announce_t_        = 0.0f;          // (re)start the pop-up
            SpawnSummonBurst();                 // upward ember burst
            hl_controller_ = top->controller;   // and highlight the activating field card
            hl_location_   = top->location;
            hl_sequence_   = top->sequence;
            hl_t_          = 0.0f;
        }
        if (links.empty()) announce_top_link_ = 0;   // chain done → ready for the next

        // ── Auto-spotlight engine-driven chain links ─────────────────────────
        // Mandatory/auto triggers (e.g. "If this card is Normal or Special
        // Summoned: ...") are put on the chain by the CORE itself — no player
        // click ever runs, so none of the UI activation sites arm a spotlight
        // and the previewer showed no highlight for them. Every ChainLink now
        // carries the activation's desc (MSG_CHAINING), so sweep the live chain
        // each frame: any link with no spotlight entry yet gets one here, and a
        // click-created entry that missed its link number (dispatched before
        // the core assigned it) adopts it, upgrading it to chain-lifetime
        // persistence. Entries this sweep creates are identical to click-created
        // ones, so matching/scroll/expiry all behave the same.
        for (const auto& cl : links) {
            if (cl.code == 0) continue;
            uint8_t bl = (uint8_t)(cl.location & 0x7F);
            EffectSpotlight* have = nullptr;
            for (auto& e : effect_spotlights_)
                if (e.location == bl && e.sequence == cl.sequence &&
                    e.controller == cl.controller) { have = &e; break; }
            if (have) {
                if (have->link < 0) have->link = cl.link;   // adopt the core's number
                if (have->desc == 0) have->desc = cl.desc;  // and its effect text id
                // ...and its activation-shape flags. Unconditional rather than
                // "only if still 0": a click-created entry ALWAYS has 0 here
                // (nothing on the click path knows these), and a zero from the
                // core is a legitimate value we want to keep re-asserting rather
                // than a placeholder to preserve.
                have->act_flags = cl.act_flags;
            } else {
                EffectSpotlight nsp{
                    cl.code, cl.desc, bl, cl.sequence, cl.controller,
                    cl.link, (float)ImGui::GetTime(), false };
                nsp.act_flags = cl.act_flags;
                effect_spotlights_.push_back(nsp);
            }
        }
    }
    if (hl_t_ >= 0.0f) { hl_t_ += io.DeltaTime; if (hl_t_ > 0.5f) hl_t_ = -1.0f; }

    // ── Become-target blink ─────────────────────────────────────────────────────
    {
        uint32_t tid = engine::TargetAnimId();
        if (tid != target_seen_id_) {
            target_seen_id_ = tid;
            target_cards_   = engine::TargetedCards();   // snapshot this set
            target_t_       = 0.0f;
        }
    }
    if (target_t_ >= 0.0f) { target_t_ += io.DeltaTime; if (target_t_ > 0.66f) target_t_ = -1.0f; }
    if (announce_t_ >= 0.0f) {
        announce_t_ += io.DeltaTime;
        if (announce_t_ > (0.16f + 0.42f + 0.26f)) announce_t_ = -1.0f;
        else RenderActivationPopup(dl);
    }
    {
        const bool hover = !InputModalUp() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        dfx::ResolveCall(dl, mat_x_ + mat_w_ * 0.5f, mat_y_ + mat_h_ * (settings::Is3DPerspective() ? 0.425f : 0.495f), mat_w_ * 0.56f, std::min(io.DeltaTime, 0.1f));
        const uint32_t over = dfx::ChainStack(dl, io.DisplaySize.x, io.DisplaySize.y, std::min(io.DeltaTime, 0.1f), hover);
        if (over) { next_hover_ = over; next_hover_loc_ = kHoverLocUnknown; }
    }
    // Advance the summon bloom; drop a pending bloom that never found its card
    // (e.g. the summon resolved off-field) so it can't get stuck armed.
    if (summon_bloom_t_ >= 0.0f) {
        summon_bloom_t_ += io.DeltaTime;
        if (summon_bloom_t_ > (0.12f + 0.22f + 0.30f)) summon_bloom_t_ = -1.0f;
    }
    if (summon_bloom_pending_) {
        summon_bloom_pending_t_ += io.DeltaTime;
        if (summon_bloom_pending_t_ > 1.4f) summon_bloom_pending_ = false;
    }
    // Held at 0 behind the entry curtain, like every other visible clock.
    UpdateSummonParticles(dl, g_entry_hold ? 0.0f : io.DeltaTime);   // embers + the shared FX pool (drawn on top)
    io.DeltaTime = fin_dt;

    // ── Life-point numbers, over the board ───────────────────────────────────
    // Damage punches in where the blow landed, hangs long enough to be read, then
    // is pulled into the bar. A recovery ("+N", carried as a negative amount)
    // rises a little under its bar and fades.
    for (auto& f : lp_floats_) {
        f.t += lp_dt;
        const float k = std::min(1.0f, f.t / f.dur);
        const bool lp_gain = (f.amount < 0);
        const int  lp_mag  = lp_gain ? -f.amount : f.amount;
        char db[16]; std::snprintf(db, sizeof(db), lp_gain ? "+%d" : "-%d", lp_mag);
        ImFont* nf = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
        // Sized by the amount: 500 runs small, 4000 and up is the largest.
        float amt_k = std::min(1.40f, 0.82f + 0.58f * std::sqrt((float)lp_mag / 4000.0f));
        float cxp, cyp, dsz, av;
        if (f.fly) {
            const float in  = std::min(1.0f, k / 0.13f);
            const float go  = std::clamp((k - 0.46f) / 0.54f, 0.0f, 1.0f);
            const float e   = go * go * (1.7f - 0.7f * go);            // let go of slowly, then taken
            const float dx  = f.tx - f.x, dy = f.ty - f.y;
            const float bow = std::sin(e * 3.14159265f) * 0.10f;
            cxp = f.x + dx * e - dy * bow;
            cyp = f.y + dy * e + dx * bow - S(10.0f) * in * (1.0f - go);
            dsz = S(46.0f) * amt_k * (1.0f + 0.55f * (1.0f - in) * (1.0f - in)) * (1.0f - 0.45f * e);
            av  = in * (go > 0.88f ? 1.0f - (go - 0.88f) / 0.12f * 0.6f : 1.0f);
            if (k >= 1.0f && !f.hit) {
                f.hit = true;
                HitSplat hs;
                hs.cx = f.tx; hs.cy = f.ty; hs.r = bar_h * 1.35f; hs.t = 0.0f;
                hs.seed = (uint32_t)(f.seat * 7919 + lp_mag);
                hit_splats_.push_back(hs);
                dfx::HitSparks(hs.cx, hs.cy, hs.r, 0.0f, 0.0f);
            }
        } else {
            const float pop = (k < 0.2f) ? (1.20f - 0.20f * (k / 0.2f)) : 1.0f;
            const float e   = 1.0f - (1.0f - k) * (1.0f - k);
            cxp = f.x + (f.tx - f.x) * e;
            cyp = f.y + (f.ty - f.y) * e;
            dsz = S(34.0f) * pop * amt_k * (lp_gain ? 0.82f : 1.0f);
            av  = 1.0f - k;
        }
        const ImVec2 ds = nf->CalcTextSizeA(dsz, FLT_MAX, 0.0f, db);
        const ImVec2 dp(cxp - ds.x * 0.5f, cyp - ds.y * 0.5f);
        const ImU32 acol = (f.col & 0x00FFFFFF) | ((ImU32)(av * 255.0f) << 24);
        // A dark edge all round keeps it legible over card art.
        const float so = std::max(1.0f, dsz * 0.045f);
        const ImU32 sc = theme::U32(0x120206, 0.62f * av);
        dl->AddText(nf, dsz, ImVec2(dp.x - so, dp.y), sc, db);
        dl->AddText(nf, dsz, ImVec2(dp.x + so, dp.y), sc, db);
        dl->AddText(nf, dsz, ImVec2(dp.x, dp.y - so), sc, db);
        dl->AddText(nf, dsz, ImVec2(dp.x + so * 0.6f, dp.y + so * 1.4f), sc, db);
        dl->AddText(nf, dsz, dp, acol, db);
    }
    lp_floats_.erase(std::remove_if(lp_floats_.begin(), lp_floats_.end(),
        [](const LpFloat& f){ return f.t >= f.dur; }), lp_floats_.end());

    // ── Low life: the edges of the screen close in a little ──────────────────
    // For the player at this screen only.
    if (!engine::IsSpectator() && !replay::Playing() && g_lp_low[me] > 0.01f) {
        const float br = 0.80f + 0.20f * std::sin((float)ImGui::GetTime() * 1.7f);
        const ImU32 lc = IM_COL32(14, 0, 3, (int)(128.0f * g_lp_low[me] * br)), l0 = lc & ~IM_COL32_A_MASK;
        const float ld = sh * 0.17f, ls = sw * 0.11f;
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(sw, ld), lc, lc, l0, l0);
        dl->AddRectFilledMultiColor(ImVec2(0, sh - ld), ImVec2(sw, sh), l0, l0, lc, lc);
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(ls, sh), lc, l0, l0, lc);
        dl->AddRectFilledMultiColor(ImVec2(sw - ls, 0), ImVec2(sw, sh), l0, lc, lc, l0);
    }
    // ── Finishing blow: the colour goes out of the board ─────────────────────
    // Up during the hold, and it stays under the result it led to.
    {
        const float goal = (g_fin_t >= 0.0f || g_fin_slam) ? 1.0f : 0.0f;
        if (goal > 0.0f) g_fin_wash = std::min(1.0f, g_fin_wash + io.DeltaTime / 0.45f);
        else             g_fin_wash = 0.0f;
        if (g_fin_wash > 0.0f) {
            const float w = g_fin_wash * g_fin_wash * (3.0f - 2.0f * g_fin_wash);
            dl->AddRectFilled(ImVec2(0, 0), ImVec2(sw, sh), IM_COL32(24, 23, 30, (int)(158.0f * w)));
            dl->AddRectFilled(ImVec2(0, 0), ImVec2(sw, sh), IM_COL32(4, 3, 6, (int)(36.0f * w)));
        }
    }

    // ── Summon cut-ins (Ritual / Fusion / Synchro / Link / Xyz) ────────────────
    // When the engine reports the matching Special Summon, play the live cut-in
    // over the board centre (drawn last so it sits on top). Each has its own switch
    // under Settings > Card Animations: we still CONSUME each counter (so a
    // summon that fires while disabled can't queue up and suddenly replay if the
    // player re-enables mid-duel), but only arm the timer when that one is on.
    using CA = settings::CardAnim;
    const bool cut_ritual = settings::CardAnimOn(CA::Ritual),   cut_fusion = settings::CardAnimOn(CA::Fusion),
               cut_synchro = settings::CardAnimOn(CA::Synchro), cut_xyz = settings::CardAnimOn(CA::Xyz),
               cut_link = settings::CardAnimOn(CA::Link);
    // One switched off mid-duel stops there and then, if it was playing.
    if (!cut_ritual)  ritual_cutin_t_  = -1.0f;
    if (!cut_fusion)  fusion_cutin_t_  = -1.0f;
    if (!cut_synchro) synchro_cutin_t_ = -1.0f;
    if (!cut_xyz)     xyz_cutin_t_     = -1.0f;
    if (!cut_link)    link_cutin_t_    = -1.0f;
    // Warm the live cut-ins (compile their shaders) once per duel, before the
    // first summon can need them, so that summon's frame does not pay for it.
    // Only when this duel can actually show one: a Fusion/Synchro/Link/Xyz
    // monster can only be summoned from an Extra Deck, and a Ritual monster only
    // from a pile scanned here, so a duel with none of them never compiles them.
    // The trigger sites below call Warm() again anyway, so a wrong guess only
    // moves the compile to the first summon.
    //
    // ── Held off the entry frames ────────────────────────────────────────────
    // Duel entry already has the core starting, Lua loading, twelve card faces
    // decoding and two field mats uploading. The heavy preloads (this and the
    // combat FX sheets below) wait for whichever comes first:
    //   • a second and a quarter of board time, which is well before any Special
    //     Summon can resolve, or
    //   • the first idle prompt — the player is now reading their hand and the
    //     machine has nothing else to do.
    cutin_hold_t_ += io.DeltaTime;
    const bool heavy_preload_ok = (cutin_hold_t_ > 1.25f) || engine::AwaitingIdle();

    if (heavy_preload_ok && !cutin_preloaded_) {
        cutin_preloaded_ = true;

        bool want_ritual = false, want_fusion = false;
        bool want_synchro = false, want_link = false, want_xyz = false;
        {
            const duel::State& cs = duel::Current();
            auto note = [&](uint32_t id) {
                if (!id) return;
                const Card* c = card_db::Find(id);
                if (!c) return;
                const uint32_t t = c->type_raw;
                if (t & TYPE_RITUAL)  want_ritual  = true;
                if (t & TYPE_FUSION)  want_fusion  = true;
                if (t & TYPE_SYNCHRO) want_synchro = true;
                if (t & TYPE_LINK)    want_link    = true;
                if (t & TYPE_XYZ)     want_xyz     = true;
            };
            auto note_pile = [&](const std::vector<CardInst>& v) {
                for (const auto& ci : v) note(ci.id);
            };
            for (int p = 0; p < 2; ++p) {
                const Board& b = cs.players[p];
                note_pile(b.hand);   note_pile(b.deck);   note_pile(b.extra);
                note_pile(b.grave);  note_pile(b.banish);
                for (int i = 0; i < Board::kMonsterZones; ++i) note(b.monster[i].id);
                for (int i = 0; i < Board::kSpellZones;   ++i) note(b.spell[i].id);
                for (int i = 0; i < Board::kExtraMonster; ++i) note(b.extra_mon[i].id);
                note(b.field.id);
                note(b.pzone[0].id); note(b.pzone[1].id);
            }
        }

        if ((want_ritual && cut_ritual) || (want_fusion && cut_fusion) || (want_synchro && cut_synchro) ||
            (want_link && cut_link) || (want_xyz && cut_xyz))
            cutin_fx::Warm();
    }
    // The combat FX sheets get the same treatment, for the same reason — the
    // crack sheet is 1800×2185 and decoding it on the render thread at the first
    // battle would hitch exactly when the board is busiest. Deliberately NOT
    // gated on the summon switches: these are damage/destruction feedback, not summon
    // flourishes, so they play whatever the summon-animation setting says.
    // Same gate, same reason: the first damage step is many seconds away at the
    // earliest, and this sheet is about 15MB of decode.
    if (heavy_preload_ok && !fx_sheets_preloaded_) {
        fx_sheets_preloaded_ = true;
        textures::PreloadUIAsync("fx/hit_splat_spritesheet");
    }
    // Start a cut-in the frame its summon is reported. Warm() is a no-op once
    // the shaders are compiled, so it only does work if the scan above did not
    // anticipate this kind.
    {
        uint32_t rid = engine::RitualCutinId();
        if (rid != ritual_seen_id_) {
            ritual_seen_id_ = rid;
            if (rid != 0 && cut_ritual) {
                cutin_fx::Warm();
                ritual_cutin_t_ = 0.0f;   // (re)start the cut-in
            }
        }
    }
    // Dev: KAIDAN_DEV_FIRE_CUTIN="kind,seconds" starts that cut-in (ritual,
    // fusion, synchro, link, xyz) once, at that many seconds of app time.
    {
        static const char* s_fire = std::getenv("KAIDAN_DEV_FIRE_CUTIN");
        static bool s_fired = false;
        static int nextEffect = 0;
        if (s_fire && !s_fired) {
            const char* comma = std::strchr(s_fire, ',');
            if (ImGui::GetTime() >= (comma ? std::atof(comma + 1) : 0.0) + nextEffect * 3.25) {
                std::string k(s_fire, comma ? (size_t)(comma - s_fire) : std::strlen(s_fire));
                if (k == "all") {
                    static const char* sequence[] = {"fusion", "ritual", "xyz", "synchro", "link"};
                    k = sequence[nextEffect++];
                    s_fired = nextEffect == 5;
                } else s_fired = true;
                cutin_fx::Warm();
                if (k == "ritual")  ritual_cutin_t_ = 0.0f;
                if (k == "fusion")  fusion_cutin_t_ = 0.0f;
                if (k == "xyz")     xyz_cutin_t_ = 0.0f;
                if (k == "synchro") synchro_cutin_t_ = 0.0f;
                if (k == "link")    link_cutin_t_ = 0.0f;
            }
        }
    }
    // The live cut-ins have nothing to wait for: their clocks just run.
    if (ritual_cutin_t_ >= 0.0f) {
        ritual_cutin_t_ += io.DeltaTime;
        RenderRitualCutin(dl);
    }

    {
        uint32_t fid = engine::FusionCutinId();
        if (fid != fusion_seen_id_) { fusion_seen_id_ = fid;
            if (fid != 0 && cut_fusion) { cutin_fx::Warm(); fusion_cutin_t_ = 0.0f; } }
        uint32_t sid = engine::SynchroCutinId();
        if (sid != synchro_seen_id_) { synchro_seen_id_ = sid;
            if (sid != 0 && cut_synchro) { cutin_fx::Warm(); synchro_cutin_t_ = 0.0f; } }
        uint32_t lid = engine::LinkCutinId();
        if (lid != link_seen_id_) { link_seen_id_ = lid;
            if (lid != 0 && cut_link) { cutin_fx::Warm(); link_cutin_t_    = 0.0f; } }
        uint32_t xid = engine::XyzCutinId();
        if (xid != xyz_seen_id_) { xyz_seen_id_ = xid;
            if (xid != 0 && cut_xyz) { cutin_fx::Warm(); xyz_cutin_t_ = 0.0f; } }
    }
    auto tick_cutin = [&](float& t, void (ScreenDuel::*draw)(ImDrawList*)) {
        if (t < 0.0f) return;
        t += io.DeltaTime;
        (this->*draw)(dl);
    };
    tick_cutin(fusion_cutin_t_,  &ScreenDuel::RenderFusionCutin);
    tick_cutin(synchro_cutin_t_, &ScreenDuel::RenderSynchroCutin);
    tick_cutin(link_cutin_t_,    &ScreenDuel::RenderLinkCutin);
    tick_cutin(xyz_cutin_t_,     &ScreenDuel::RenderXyzCutin);
    // Free the live cut-ins' offscreen target a second after the last one.
    if (ritual_cutin_t_ < 0.0f && fusion_cutin_t_ < 0.0f && synchro_cutin_t_ < 0.0f && link_cutin_t_ < 0.0f && xyz_cutin_t_ < 0.0f)
        cutin_fx::Idle();

    // Card reveals (CONFIRM_DECKTOP / EXTRATOP / CARDS): capture the batch when the
    // serial changes and show it for a few seconds (or until clicked).
    {
        uint32_t vid = engine::RevealSerial();
        if (vid != reveal_seen_id_) {
            reveal_seen_id_ = vid;
            if (vid != 0) {
                reveal_codes_ = engine::RevealedCodes();
                reveal_title_ = engine::RevealTitle();
                reveal_t_ = 0.0f;
            }
        }
    }
    if (reveal_t_ >= 0.0f) {
        reveal_t_ += io.DeltaTime;
        RenderCardReveal(dl);
    }

    // Confirm-reveal flips: when a batch of field cards is made public, start a flip
    // on each; advance and retire them. The flip itself is drawn in the cell loop.
    {
        uint32_t cid = engine::ConfirmRevealSerial();
        if (cid != confirm_seen_id_) {
            confirm_seen_id_ = cid;
            for (const auto& r : engine::ConfirmReveals())
                confirm_flips_.push_back({ r.controller, r.location, r.sequence, r.code, 0.0f });
        }
    }
    for (auto it = confirm_flips_.begin(); it != confirm_flips_.end(); ) {
        it->t += io.DeltaTime;
        if (it->t > 1.16f) it = confirm_flips_.erase(it);   // matches DOWN in ConfirmFlipAt
        else ++it;
    }

    // Big phase announcement slide (Draw Phase, Battle Phase, …) — advanced and
    // drawn last so it reads on top of the board.
    //
    // The turn banner shares the slide (RenderPhaseSlide draws both). A turn is
    // announced when the turn number or the turn player changes. The opening
    // turn can't be caught that way — a fresh duel's state already reads "turn 1,
    // seat 0" before the core has said anything — so it is announced when the
    // first phase arrives instead (EngineReset leaves the phase at 0 until then).
    // A duel first seen with a phase already set (a re-sync into a running duel)
    // gets no opening banner: nothing just started.
    {
        TurnBanner& tb = g_turn_banner;
        const uint64_t tb_ep = engine::DuelEpoch();
        if (tb_ep != tb.epoch || tb.turn < 0) {
            tb.epoch = tb_ep; tb.turn = st.turn; tb.active = st.active;
            tb.first = (st.phase == 0);
            tb.t = -1.0f;
        }
        const bool tb_changed = (st.turn != tb.turn || st.active != tb.active);
        if (tb_changed || (tb.first && st.phase != 0)) {
            tb.turn = st.turn; tb.active = st.active; tb.first = false;
            tb.show_turn = st.turn;
            tb.show_mine = (st.active == engine::LocalSeat());
            tb.t = 0.0f;
        }
        if (tb.t >= 0.0f && !g_entry_hold) {
            float tb_dt = io.DeltaTime;
            if (tb_dt > 0.1f) tb_dt = 0.1f;   // a hitch must not swallow the sweep
            tb.t += tb_dt;
            if (tb.t >= kTurnBannerIn + kTurnBannerHold + kTurnBannerOut) tb.t = -1.0f;
        }
    }
    if (phase_slide_t_ >= 0.0f) phase_slide_t_ += io.DeltaTime;
    if (phase_slide_t_ >= 0.0f || g_turn_banner.t >= 0.0f) RenderPhaseSlide(dl);

    // ── LP edge vignette ─────────────────────────────────────────────────────
    // Armed by the same LP-change detection that spawns the floating number (see
    // the life bars above); drawn here, after the field, because the mat would
    // otherwise cover it. Bottom edge for the local player, top for the opponent:
    // a band along that edge plus two short returns up the sides, all fading to
    // nothing toward the middle of the screen. Red for damage; recovery is a
    // paler green-gold at about half the strength.
    for (int vig_seat = 0; vig_seat < 2; ++vig_seat) {
        LpVignette& vig = g_lp_vig[vig_seat];
        if (vig.t < 0.0f) continue;
        float vig_dt = io.DeltaTime;
        if (vig_dt > 0.1f) vig_dt = 0.1f;
        const float vig_u = vig.t / kLpVigDur;
        vig.t += vig_dt;
        if (vig_u >= 1.0f) { vig.t = -1.0f; continue; }
        // Up in the first tenth, then a long ease away.
        const float vig_env = (vig_u < 0.10f) ? (vig_u / 0.10f)
                                       : (1.0f - (vig_u - 0.10f) / 0.90f) * (1.0f - (vig_u - 0.10f) / 0.90f);
        const int   vig_a  = (int)((vig.heal ? 78.0f : 150.0f) * vig.strength * vig_env);
        if (vig_a <= 0) continue;
        const ImU32 vig_c = vig.heal ? IM_COL32(196, 226, 112, vig_a) : IM_COL32(214, 28, 40, vig_a);
        const ImU32 vig_0 = vig_c & ~IM_COL32_A_MASK;
        const bool  vig_bottom = (vig_seat == engine::LocalSeat());
        const float vig_depth = sh * 0.20f, vig_side = sw * 0.065f;
        if (vig_bottom) {
            dl->AddRectFilledMultiColor(ImVec2(0.0f, sh - vig_depth), ImVec2(sw, sh), vig_0, vig_0, vig_c, vig_c);
            dl->AddRectFilledMultiColor(ImVec2(0.0f, sh * 0.5f), ImVec2(vig_side, sh), vig_0, vig_0, vig_0, vig_c);
            dl->AddRectFilledMultiColor(ImVec2(sw - vig_side, sh * 0.5f), ImVec2(sw, sh), vig_0, vig_0, vig_c, vig_0);
        } else {
            dl->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(sw, vig_depth), vig_c, vig_c, vig_0, vig_0);
            dl->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(vig_side, sh * 0.5f), vig_c, vig_0, vig_0, vig_0);
            dl->AddRectFilledMultiColor(ImVec2(sw - vig_side, 0.0f), ImVec2(sw, sh * 0.5f), vig_0, vig_c, vig_0, vig_0);
        }
    }

    // Real duel, other seat's turn: there's a genuine pending prompt (idle,
    // battle, or chain) for the opponent, but no live network relay to their own
    // screen exists yet — so this screen must NOT let the local player answer on
    // their behalf. A calm banner over the mat makes that state legible instead
    // of the board just sitting there looking unresponsive/broken.
    // Not in a replay: there every prompt is "somebody else's", so the banner
    // would sit over the whole duel, the local player's own turns included.
    if (!replay::Playing() &&
        (engine::AwaitingOpponentIdle() || engine::AwaitingOpponentBattle() ||
         engine::AwaitingOpponentChain())) {
        const char* msg = "Waiting for opponent...";
        ImFont* wf = fonts::Label ? fonts::Label : ImGui::GetFont();
        float wsz = S(20.0f);
        ImVec2 ts = wf->CalcTextSizeA(wsz, FLT_MAX, 0.0f, msg);
        float bx = mat_x_ + mat_w_ * 0.5f, by = mat_y_ + S(28.0f);
        // The extra S(7) on the bottom edge is room for the crimson underline —
        // without it the rule would sit in the corner rounding.
        ImVec2 pmn(bx - ts.x*0.5f - S(16), by - S(8)),
               pmx(bx + ts.x*0.5f + S(16), by + ts.y + S(8) + S(7));
        dl->AddRectFilled(pmn, pmx, theme::U32(theme::HEX_BLACK, 0.72f), S(8.f));
        dl->AddRect(pmn, pmx, theme::U32(theme::HEX_GOLD, 0.6f), S(8.f), 0, S(1.5f));
        // Pure white rather than the palette's HEX_WHITE (0xF2F2FA) or the gold
        // this used to be: over a lit mat the banner has to read at a glance, and
        // an off-white loses that fight. The one-pixel black underlay keeps the
        // glyph edges from dissolving into whatever art is behind them.
        {
            ImVec2 tp(bx - ts.x*0.5f, by);
            dl->AddText(wf, wsz, ImVec2(tp.x + S(1.0f), tp.y + S(1.0f)),
                        theme::U32(theme::HEX_BLACK, 0.55f), msg);
            dl->AddText(wf, wsz, tp, kBannerTextBright, msg);
            // Crimson rule under the words, the same accent the phase slide uses:
            // a soft wide pass for the bloom, then the crisp line on top of it.
            float uy = tp.y + ts.y + S(5.0f);
            dl->AddLine(ImVec2(tp.x, uy), ImVec2(tp.x + ts.x, uy),
                        theme::U32(theme::HEX_CRIMSON_GLOW, 0.22f), S(4.5f));
            dl->AddLine(ImVec2(tp.x, uy), ImVec2(tp.x + ts.x, uy),
                        theme::U32(theme::HEX_CRIMSON, 0.9f), S(2.2f));
        }
    }

    ImGui::End();   // end ##duel_bg before drawing overlays as separate windows

    // Pile browser overlay (Deck / Extra / GY / Banish viewer) — a separate
    // top-level window so it draws ON TOP of the board, not behind it.
    RenderPileBrowser(app);
    // Plain read-only preview (double-click) — independent window, can be up at
    // the same time as the action browser above.
    RenderPilePreview(app);
    RenderSelectGrouped(app);
    // Dedicated grouped browser for mandatory (forced-trigger) chain windows —
    // same family as RenderSelectGrouped just above, auto-opens/closes with the
    // engine's chain state rather than needing an explicit Open call.
    RenderForcedEffectBrowser(app);

    // ── Selection prompt banner (EdoPro-style) ────────────────────────────────
    // While the core is awaiting a card selection, show a dark caption bar near
    // the top of the duel mat: the hint text from MSG_HINT (e.g. "Select the
    // card(s) to discard") plus the (min-max) count. Centered to the MAT (not
    // the window) so the sidebar doesn't pull it off-center, and rendered in the
    // Caption font with tight padding so it sits unobtrusively at the top edge
    // of the field — roughly 60% of the previous size.
    if (engine::AwaitingCardSelect()) {
        std::string cap = engine::SelectHintText();
        if (cap.empty()) cap = "Select card(s)";
        int mn = engine::CardSelectMin();
        int mx = engine::CardSelectMax();
        char counts[64] = {0};
        int sumT = engine::CardSelectSumTarget();
        if (engine::CardSelectIsCounter())
            std::snprintf(counts, sizeof(counts), " (remove %d — marked %d)",
                          engine::CardSelectCounterGoal(), engine::CardSelectCounterMarked());
        else if (sumT >= 0) std::snprintf(counts, sizeof(counts), " (sum to %d)", sumT);
        else if (mx > 0)    std::snprintf(counts, sizeof(counts), " (%d-%d)", mn, mx);
        std::string full = cap + counts;

        // (io is already in scope from the outer Render frame — reusing it avoids
        // the C4456 shadow warning that flagged a duplicate ImGuiIO& declaration.)
        ImDrawList* fdl = ImGui::GetForegroundDrawList();
        // Caption font (~13px) vs the previous Label (~20px) is a 35% font-size
        // reduction; combined with the narrower padding below, the banner total
        // shrinks by roughly 40%.
        ImFont* banner_font = fonts::Caption ? fonts::Caption : fonts::Label;
        if (banner_font) ImGui::PushFont(banner_font);
        ImVec2 ts = ImGui::CalcTextSize(full.c_str());
        if (banner_font) ImGui::PopFont();
        float padx = S(13.f), pady = S(5.f);
        float bw = ts.x + padx * 2.0f, bh = ts.y + pady * 2.0f;
        // Center to the mat (mat_cx) instead of the whole window.
        float bx = mat_x_ + mat_w_ * 0.5f - bw * 0.5f;
        float by = io.DisplaySize.y * 0.11f;
        fdl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh),
                           theme::U32(theme::HEX_BLACK, 0.82f), S(4.f));
        fdl->AddRect(ImVec2(bx, by), ImVec2(bx + bw, by + bh),
                     theme::U32(theme::HEX_GOLD, 0.85f), S(4.f), 0, S(1.2f));
        if (banner_font) ImGui::PushFont(banner_font);
        fdl->AddText(ImVec2(bx + padx, by + pady),
                     theme::U32(theme::HEX_WHITE), full.c_str());
        if (banner_font) ImGui::PopFont();

        // Right-click confirms the picks you've made (or cancels the procedure if
        // you haven't picked any yet). A small hint sits under the banner while an
        // incremental selection is live.
        if (engine::CardSelectFinishable()) {
            const char* rh = engine::CardSelectAnyPicked()
                           ? "Right-click to confirm"
                           : "Right-click to cancel";
            if (banner_font) ImGui::PushFont(banner_font);
            ImVec2 rts = ImGui::CalcTextSize(rh);
            if (banner_font) ImGui::PopFont();
            float rx = bx + bw * 0.5f - rts.x * 0.5f;
            float ry = by + bh + S(5.f);
            if (banner_font) ImGui::PushFont(banner_font);
            fdl->AddText(ImVec2(rx, ry), theme::U32(theme::HEX_GOLD, 0.85f), rh);
            if (banner_font) ImGui::PopFont();
        }
    }

    // ── Chain-window hint banner ──────────────────────────────────────────────
    // When the core opens a response (chain) window for you, show a banner so the
    // window is never invisible — e.g. at the start of the Battle Phase, before
    // you can declare attacks. Without this, a window whose only options are on
    // the field left the board looking idle and players didn't know they had to
    // pass it. Suppressed while the hold-left Activate prompt is up (it says the
    // same thing). Crimson-tinted to distinguish it from the gold select banner.
    if (engine::AwaitingChain() && !effect_prompt_ && !effchoice_open_) {
        // Text is deliberately terse. The old line spelled out the whole
        // interaction ("click a glowing card to activate, or right-click to
        // pass"), which made the banner a paragraph you had to read instead of
        // a state you could recognise — and the glowing cards already say the
        // first half of it far better than words do. What is left is the part
        // the board cannot show you: the way OUT of the window.
        const char* hint = engine::ChainForced()
            ? "Mandatory Effect — Set the Order Below"
            : "Effect Window — Right-Click to Pass";

        // Built to the same recipe as the "Waiting for opponent..." banner
        // above: Label font at S(20) sized straight into the draw list, S(16)/
        // S(8) padding, S(8) corner rounding, black at 0.72 behind a gold rim at
        // 0.6 and S(1.5) thick. These two are the duel's pair of "the board is
        // holding, here is why" notices, so they should look like siblings
        // rather than the small crimson caption this used to be. Only the
        // position differs — this one keeps its slot at 11% down the screen,
        // clear of the opponent's row, while the waiting banner hangs off the
        // top edge of the mat.
        ImDrawList* fdl = ImGui::GetForegroundDrawList();
        ImFont* wf = fonts::Label ? fonts::Label : ImGui::GetFont();
        float wsz = S(20.0f);
        ImVec2 ts = wf->CalcTextSizeA(wsz, FLT_MAX, 0.0f, hint);
        float padx = S(16.f), pady = S(8.f);
        // Same S(7) of extra depth as the waiting banner, for the crimson rule.
        float bw = ts.x + padx * 2.0f, bh = ts.y + pady * 2.0f + S(7.f);
        float bx = mat_x_ + mat_w_ * 0.5f - bw * 0.5f;
        float by = io.DisplaySize.y * 0.11f;
        fdl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh),
                           theme::U32(theme::HEX_BLACK, 0.72f), S(8.f));
        fdl->AddRect(ImVec2(bx, by), ImVec2(bx + bw, by + bh),
                     theme::U32(theme::HEX_GOLD, 0.6f), S(8.f), 0, S(1.5f));
        ImVec2 tp(bx + padx, by + pady);
        fdl->AddText(wf, wsz, ImVec2(tp.x + S(1.0f), tp.y + S(1.0f)),
                     theme::U32(theme::HEX_BLACK, 0.55f), hint);
        fdl->AddText(wf, wsz, tp, kBannerTextBright, hint);

        // The light that travels across a quick-effect card, borrowed for this
        // banner's lettering — same sweep, same 1.3s/0.9s cadence, so the words
        // and the cards they refer to pulse together. It rides the GLYPHS only:
        // the panel, the rim and the rule underneath all stay put, which is what
        // makes it read as "you have a response available" rather than as the
        // box itself flashing. Nothing else in the duel animates while a chain
        // window is open and you are deciding, so this is the one moving thing
        // on screen — which is the whole point of putting it here.
        DrawTextSheenSweep(fdl, wf, wsz, tp, ts, hint, (float)ImGui::GetTime());

        float uy = tp.y + ts.y + S(5.0f);
        fdl->AddLine(ImVec2(tp.x, uy), ImVec2(tp.x + ts.x, uy),
                     theme::U32(theme::HEX_CRIMSON_GLOW, 0.22f), S(4.5f));
        fdl->AddLine(ImVec2(tp.x, uy), ImVec2(tp.x + ts.x, uy),
                     theme::U32(theme::HEX_CRIMSON, 0.9f), S(2.2f));
    }

    // Effect/chain Yes/No prompt + pause overlay.
    RenderEffectPrompt(app);

    // Left-side terminal that lists activatable chain effects (end-phase triggers,
    // lingering/optional effects) for click-to-resolve.
    RenderEffectTerminal(app);

    // Effect-confirm (Yes/No) and multi-option overlays.
    RenderEffectChoices(app);
    RenderAnnounce(app);

    // Custom card action menu (summon/set/activate), drawn on top of all.
    RenderCardMenu(app);

    // The restriction reader, on the FOREGROUND list and after every overlay
    // above. It first sat at the tail of ##duel_bg, which put it over the life
    // bars and the phase slide but under everything drawn as its own window
    // afterwards — the selection banner, "Waiting for opponent...", the effect
    // prompts. Aimer: "the text needs to render above other things, like 'select'
    // and the 'waiting for opponent'". A note you opened to read, with a banner
    // printed through it, is worse than no note.
    //
    // Deliberately still BELOW the forfeit confirmation. That one ends the duel
    // and its own comment says nothing may be reachable past it; a reader that
    // covered the Yes/No would be exactly that.
    RenderRestrictionNote();

    // …and above even that: forfeiting is the one action that ends the duel, so
    // its confirmation must not be reachable-past by anything still open behind
    // it. Drawn last, on the foreground list, and reported by InputModalUp().
    //
    // The replay bar goes in just under it, so a replay that ends on the core's
    // own result has that result drawn over the bar like everything else. Not
    // while the curtain is up, and not once leaving has begun (forfeit_notice_
    // owns the screen then, and its Leave is the way out).
    if (replay::Playing() && !g_entry_hold && !forfeit_notice_) {
        const float rcx = (mat_w_ > 0.0f) ? (mat_x_ + mat_w_ * 0.5f)
                                          : ImGui::GetIO().DisplaySize.x * 0.5f;
        if (RenderReplayBar(rcx)) LeaveDuel(app, /*announce=*/false);
    }
    RenderForfeitConfirm(app);
}

// The pile browser, pile preview, grouped-select, forced-effect browser and the
// effect prompts all moved to screen_duel_browsers.cpp.

// ─────────────────────────────────────────────────────────────────────────────
// ANNOUNCE_* prompts (number/level, attribute, race, declare-a-card) and the
// coin/dice toss result display. Styled to match the effect-choice windows:
// dark panel, crimson border, gold header, centred on the duel mat, compact so
// nothing spills outside the frame.
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderAnnounce(App& app) {
    (void)app;
    ImGuiIO& io = ImGui::GetIO();
    auto popc = [](uint64_t x){ int c = 0; while (x) { c += (int)(x & 1ull); x >>= 1; } return c; };

    // ── Coins and dice, thrown over the board ────────────────────────────────
    {
        const int gen = engine::TossGeneration();
        if (gen != toss_last_gen_) {
            toss_last_gen_ = gen;
            if (gen > 0 && !engine::TossValues().empty())
                dfx::Toss(engine::TossIsDice(), engine::TossValues(), (engine::TossPlayer() & 1) == (engine::LocalSeat() & 1));
        }
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("##toss", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
        dfx::DrawToss(ImGui::GetWindowDrawList(), mat_x_ + mat_w_ * 0.5f, mat_y_ + mat_h_ * 0.42f, io.DisplaySize.y, std::min(io.DeltaTime, 0.1f));
        ImGui::End();
    }

    bool num = engine::AwaitingNumber();
    bool att = engine::AwaitingAttribute();
    bool rac = engine::AwaitingRace();
    bool dec = engine::AwaitingDeclare();
    // Hold the "set the card order" chooser back until the excavation reveal finishes
    // playing (reveal_t_ >= 0 means cards are still flipping up at the deck), so the
    // selection appears only after you've seen what was excavated.
    bool srt = engine::AwaitingSort() && reveal_t_ < 0.0f;
    if (!num && !att && !rac && !dec && !srt) { announce_active_ = false; return; }

    // On a fresh prompt, reset the running selection / search / order.
    if (!announce_active_) {
        announce_active_ = true;
        announce_sel_mask_ = 0;
        declare_search_[0] = '\0';
        sort_assign_.assign((size_t)engine::SortCount(), -1);
    }

    // Shared window scaffolding (matches the effect-choice windows).
    auto beginWin = [&](const char* id, float winW, float winH) {
        float px = mat_x_ + mat_w_ * 0.5f - winW * 0.5f;
        float py = mat_y_ + mat_h_ * 0.5f - winH * 0.5f;
        effchoice_open_ = true;
        effchoice_x0_ = px; effchoice_y0_ = py;
        effchoice_x1_ = px + winW; effchoice_y1_ = py + winH;
        ImGui::SetNextWindowPos(ImVec2(px, py), ImGuiCond_Appearing);
        ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Appearing);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16.f), S(12.f)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(6.f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::U32(0x140E1C, 0.98f));
        ImGui::PushStyleColor(ImGuiCol_Border, theme::Crimson());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, S(2.0f));
        ImGui::Begin(id, nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoSavedSettings);
    };
    auto endWin = [&]() { ImGui::End(); ImGui::PopStyleVar(3); ImGui::PopStyleColor(2); };
    auto header = [&](const char* t) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wp = ImGui::GetWindowPos();
        if (fonts::Label) ImGui::PushFont(fonts::Label);
        dl->AddText(ImVec2(wp.x + S(16.f), wp.y + S(11.f)), theme::U32(theme::HEX_GOLD), t);
        if (fonts::Label) ImGui::PopFont();
    };
    auto pushBtn = [&](bool selected){
        ImGui::PushStyleColor(ImGuiCol_Button, selected ? theme::U32(theme::HEX_CRIMSON) : theme::U32(0x241626));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::U32(theme::HEX_CRIMSON_GLOW, 0.85f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::U32(0x8C0E1E));
        ImGui::PushStyleColor(ImGuiCol_Text, theme::White());
    };
    auto popBtn = [&](){ ImGui::PopStyleColor(4); };

    // ── Announce a number (e.g. declare a Level) ────────────────────────────
    if (num) {
        int n = engine::NumberCount();
        int cols = n < 6 ? n : 6; if (cols < 1) cols = 1;
        int rows = (n + cols - 1) / cols;
        float btn = S(46.f), gap = S(8.f), headerH = S(40.f);
        float winW = cols * btn + (cols - 1) * gap + S(32.f);
        if (winW < S(220.f)) winW = S(220.f);
        float winH = headerH + rows * (btn + gap) + S(14.f);
        beginWin("##announcenumber", winW, winH);
        header("Declare a number");
        ImGui::SetCursorPos(ImVec2(S(16.f), headerH));
        pushBtn(false);
        for (int i = 0; i < n; ++i) {
            if (i % cols != 0) ImGui::SameLine(0.0f, gap);
            char lbl[24];
            std::snprintf(lbl, sizeof(lbl), "%llu", (unsigned long long)engine::NumberOption(i));
            ImGui::PushID(i);
            if (kaidan::ui::skin::Button(lbl, ImVec2(btn, btn))) engine::ChooseNumber(i);
            ImGui::PopID();
        }
        popBtn();
        endWin();
        return;
    }

    // ── Announce attribute(s) / race(s): toggle bits, then confirm ──────────
    if (att || rac) {
        int      count = att ? engine::AttributeCount() : engine::RaceCount();
        uint64_t avail = att ? (uint64_t)engine::AttributeAvailable() : engine::RaceAvailable();
        struct Item { int bit; const char* name; };
        std::vector<Item> items;
        if (att) {
            static const char* AN[7] = {"EARTH","WATER","FIRE","WIND","LIGHT","DARK","DIVINE"};
            for (int b = 0; b < 7; ++b) if (avail & (1ull << b)) items.push_back({ b, AN[b] });
        } else {
            for (int b = 0; b < 32; ++b) if (avail & (1ull << b)) {
                const char* nm = card_decode::Race(1u << b);
                if (nm && nm[0]) items.push_back({ b, nm });
            }
        }
        int n = (int)items.size();
        if (n == 0) { announce_active_ = false; return; }   // nothing available (no window opened yet)
        int cols = att ? (n < 4 ? n : 4) : (n < 3 ? n : 3);
        if (cols < 1) cols = 1;
        int rows = (n + cols - 1) / cols;
        int visRows = rows > 6 ? 6 : rows;     // scroll beyond 6 rows
        float bw = att ? S(86.f) : S(122.f), bh = S(30.f), gap = S(7.f), headerH = S(40.f);
        float listH = visRows * (bh + gap);
        float winW = cols * bw + (cols - 1) * gap + S(32.f);
        if (winW < S(230.f)) winW = S(230.f);
        float winH = headerH + listH + S(54.f);
        beginWin("##announcebits", winW, winH);
        char title[48];
        std::snprintf(title, sizeof(title), att ? "Declare an Attribute%s" : "Declare a Type%s",
                      count > 1 ? "s" : "");
        header(title);
        ImGui::SetCursorPos(ImVec2(S(16.f), headerH));
        ImGui::BeginChild("##bitslist", ImVec2(winW - S(32.f), listH), false);
        for (int i = 0; i < n; ++i) {
            bool sel = (announce_sel_mask_ & (1ull << items[i].bit)) != 0;
            if (i % cols != 0) ImGui::SameLine(0.0f, gap);
            pushBtn(sel);
            ImGui::PushID(i);
            if (kaidan::ui::skin::Button(items[i].name, ImVec2(bw, bh))) {
                if (sel) announce_sel_mask_ &= ~(1ull << items[i].bit);
                else if (popc(announce_sel_mask_) < count)
                    announce_sel_mask_ |= (1ull << items[i].bit);
            }
            ImGui::PopID();
            popBtn();
        }
        ImGui::EndChild();

        int  have  = popc(announce_sel_mask_);
        bool ready = (have == count);
        ImGui::SetCursorPos(ImVec2(S(16.f), headerH + listH + S(8.f)));
        char cf[40]; std::snprintf(cf, sizeof(cf), "Confirm  (%d / %d)", have, count);
        if (!ready) ImGui::BeginDisabled();
        ImGui::PushStyleColor(ImGuiCol_Button, theme::Crimson());
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::U32(theme::HEX_CRIMSON_GLOW));
        ImGui::PushStyleColor(ImGuiCol_Text, theme::White());
        if (kaidan::ui::skin::Button(cf, ImVec2(winW - S(32.f), S(32.f))) && ready) {
            if (att) engine::AnnounceAttribute((uint32_t)announce_sel_mask_);
            else     engine::AnnounceRace(announce_sel_mask_);
            announce_sel_mask_ = 0;
        }
        ImGui::PopStyleColor(3);
        if (!ready) ImGui::EndDisabled();
        endWin();
        return;
    }

    // ── Declare a card (name search) ────────────────────────────────────────
    if (dec) {
        float winW = std::min(io.DisplaySize.x * 0.42f, S(460.f));
        if (winW < S(300.f)) winW = S(300.f);
        float winH = S(326.f);
        beginWin("##declarecard", winW, winH);
        header("Declare a card");
        ImGui::SetCursorPos(ImVec2(S(16.f), S(40.f)));
        ImGui::SetNextItemWidth(winW - S(32.f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::U32(0x241626));
        ImGui::PushStyleColor(ImGuiCol_Text, theme::White());
        ImGui::InputTextWithHint("##declsearch", "Type a card name...",
                                 declare_search_, sizeof(declare_search_));
        ImGui::PopStyleColor(2);

        ImGui::SetCursorPos(ImVec2(S(16.f), S(78.f)));
        ImGui::BeginChild("##decllist", ImVec2(winW - S(32.f), winH - S(94.f)), true);
        if (declare_search_[0] && declare_search_[1]) {   // at least 2 characters
            // Searched once per change of the text (or of the card list), not
            // every frame: a full search lower-cases the name — and, on a miss,
            // the whole text — of every card, which at ~13k cards was several
            // milliseconds of every frame this window stayed open.
            //
            // Cards whose NAME matches come first: this is "declare a card
            // name", and the old first-80-in-file-order cut could fill the list
            // with cards that merely mention the name in their text while the
            // card actually being typed sat past the cut.
            static std::string           s_q;
            static uint32_t              s_gen = 0;
            static std::vector<uint32_t> s_ids;
            if (s_q != declare_search_ || s_gen != card_db::Generation()) {
                s_q = declare_search_;
                s_gen = card_db::Generation();
                s_ids.clear();
                SearchFilter f; f.name = declare_search_;
                std::vector<const Card*> all = card_db::Search(f, 1 << 30);
                std::string needle = s_q;
                for (auto& ch : needle) ch = (char)std::tolower((unsigned char)ch);
                auto name_hit = [&](const Card* c) {
                    std::string n = c->name;
                    for (auto& ch : n) ch = (char)std::tolower((unsigned char)ch);
                    return n.find(needle) != std::string::npos;
                };
                for (int pass = 0; pass < 2 && s_ids.size() < 80; ++pass)
                    for (const Card* c : all) {
                        if (!c || name_hit(c) != (pass == 0)) continue;
                        s_ids.push_back(c->id);
                        if (s_ids.size() >= 80) break;
                    }
            }
            if (s_ids.empty()) ImGui::TextDisabled("No matching cards.");
            for (uint32_t cid : s_ids) {
                const Card* c = card_db::Find(cid);
                if (!c) continue;
                ImGui::PushID((int)c->id);
                if (ImGui::Selectable(c->name.c_str(), false, 0, ImVec2(0, S(24.f))))
                    engine::DeclareCard(c->id);
                ImGui::PopID();
            }
        } else {
            ImGui::TextDisabled("Type at least 2 letters to search.");
        }
        ImGui::EndChild();
        endWin();
        return;
    }

    // ── Set the card order (MSG_SORT_CARD) ──────────────────────────────────
    if (srt) {
        int n = engine::SortCount();
        if (n <= 0) { announce_active_ = false; return; }
        if ((int)sort_assign_.size() != n) sort_assign_.assign((size_t)n, -1);

        float cw = S(64.f), chh = cw * (86.f / 59.f), gap = S(10.f), headerH = S(40.f);
        int cols = n < 7 ? n : 7; if (cols < 1) cols = 1;
        int rows = (n + cols - 1) / cols;
        float gridH = rows * chh + (rows - 1) * gap;
        float winW = cols * cw + (cols - 1) * gap + S(32.f);
        if (winW < S(320.f)) winW = S(320.f);
        float winH = headerH + gridH + S(86.f);   // grid + two button rows
        beginWin("##sortcards", winW, winH);
        header("Set the card order");

        ImDrawList* wdl = ImGui::GetWindowDrawList();
        ImVec2 wp = ImGui::GetWindowPos();
        int assigned = 0; for (int v : sort_assign_) if (v >= 0) ++assigned;
        float ox = wp.x + (winW - (cols * cw + (cols - 1) * gap)) * 0.5f;
        float oy = wp.y + headerH;
        for (int i = 0; i < n; ++i) {
            int r = i / cols, cc = i % cols;
            ImVec2 m0(ox + cc * (cw + gap), oy + r * (chh + gap));
            ImVec2 m1(m0.x + cw, m0.y + chh);
            ImGui::SetCursorScreenPos(m0);
            ImGui::PushID(i);
            bool clicked = ImGui::InvisibleButton("##sc", ImVec2(cw, chh));
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            int tw=0, th=0; ImTextureID tex = textures::Get(engine::SortCardCode(i), &tw, &th);
            if (tex) DrawCardFit(wdl, tex, tw, th, m0, m1);
            else     wdl->AddRectFilled(m0, m1, theme::U32(0x241626), S(4.f));
            bool a = sort_assign_[i] >= 0;
            wdl->AddRect(m0, m1, theme::U32(a ? theme::HEX_CRIMSON
                                             : (hov ? theme::HEX_CRIMSON_GLOW : theme::HEX_GOLD),
                                           (a || hov) ? 1.0f : 0.8f), S(4.f), 0, S(a ? 2.6f : 2.0f));
            if (a) {
                float br = S(11.f);
                ImVec2 bc(m1.x - br - S(3.f), m0.y + br + S(3.f));
                wdl->AddCircleFilled(bc, br, theme::U32(theme::HEX_CRIMSON), 18);
                wdl->AddCircle(bc, br, theme::U32(theme::HEX_GOLD), 18, S(1.4f));
                char nb[8]; std::snprintf(nb, sizeof(nb), "%d", sort_assign_[i] + 1);
                ImVec2 ns = ImGui::CalcTextSize(nb);
                wdl->AddText(ImVec2(bc.x - ns.x * 0.5f, bc.y - ns.y * 0.5f),
                             theme::U32(theme::HEX_WHITE), nb);
            }
            if (clicked && !a) { sort_assign_[i] = assigned; ++assigned; }
        }

        // Row 1: Reset / Keep order.
        float r1y = headerH + gridH + S(10.f);
        ImGui::SetCursorPos(ImVec2(S(16.f), r1y));
        pushBtn(false);
        if (kaidan::ui::skin::Button("Reset", ImVec2(S(96.f), S(28.f)))) sort_assign_.assign((size_t)n, -1);
        ImGui::SameLine(0.f, S(8.f));
        if (kaidan::ui::skin::Button("Keep current order", ImVec2(winW - S(32.f) - S(96.f) - S(8.f), S(28.f)))) {
            engine::ChooseSortOrder({});
            announce_active_ = false;
        }
        popBtn();
        // Row 2: Confirm (enabled once every card has a rank).
        bool ready = (assigned == n);
        ImGui::SetCursorPos(ImVec2(S(16.f), r1y + S(34.f)));
        if (!ready) ImGui::BeginDisabled();
        ImGui::PushStyleColor(ImGuiCol_Button, theme::Crimson());
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::U32(theme::HEX_CRIMSON_GLOW));
        ImGui::PushStyleColor(ImGuiCol_Text, theme::White());
        char cf[28]; std::snprintf(cf, sizeof(cf), "Confirm  (%d / %d)", assigned, n);
        if (kaidan::ui::skin::Button(cf, ImVec2(winW - S(32.f), S(30.f))) && ready) {
            engine::ChooseSortOrder(sort_assign_);
            announce_active_ = false;
        }
        ImGui::PopStyleColor(3);
        if (!ready) ImGui::EndDisabled();
        endWin();
        return;
    }
}

// Mirrors RenderCardMenu's own geometry formula exactly (see there) so a
// raw-position hit test elsewhere in the frame — before RenderCardMenu has
// actually run — still knows to exclude the menu's rect. Keep these two in
// sync if the menu's sizing/placement ever changes.
bool ScreenDuel::PointerInCardMenu() const {
    if (!menu_open_ || menu_items_.empty()) return false;
    ImGuiIO& io = ImGui::GetIO();
    float sw = io.DisplaySize.x, sh = io.DisplaySize.y;
    float rowh = S(30.f);
    float mw   = S(170.f);
    float mh   = rowh * (float)menu_items_.size() + S(8.f);
    float mx = menu_x_, my = menu_y_ - mh;
    if (my < S(8.f)) my = menu_y_ + S(30.f);
    if (my + mh > sh - S(8.f)) my = sh - mh - S(8.f);
    if (mx + mw > sw - S(8.f)) mx = sw - mw - S(8.f);
    if (mx < S(8.f)) mx = S(8.f);
    if (my < S(8.f)) my = S(8.f);
    ImVec2 mp = io.MousePos;
    return mp.x >= mx && mp.x <= mx + mw && mp.y >= my && mp.y <= my + mh;
}

// ─────────────────────────────────────────────────────────────────────────────
// Custom card action menu (summon / set / activate)
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderCardMenu(App& app) {
    (void)app;
    if (!menu_open_ || menu_items_.empty()) return;

    ImGuiIO& io = ImGui::GetIO();
    float sw = io.DisplaySize.x, sh = io.DisplaySize.y;

    // ── Menu geometry, SNAPPED TO WHOLE PIXELS ───────────────────────────────
    // This has to be integers, and the reason is the whole fix for the rim that
    // always looked cut off along the bottom.
    //
    // We paint this panel ourselves on the window's draw list, at mx/my/mw/mh.
    // ImGui does NOT keep those coordinates: SetWindowPos does `Pos = ImTrunc(pos)`
    // and SetWindowSize does `SizeFull = IM_TRUNC(size)`, and then Begin() clips
    // the window's draw list to InnerClipRect, which is built from those already
    // truncated values. So the rectangle we draw and the rectangle we're allowed
    // to draw inside are two different rectangles whenever the coordinates have a
    // fractional part — and they disagree ASYMMETRICALLY, because truncation only
    // ever moves the top-left UP and LEFT. Writing a = frac(my) and d = frac(mh),
    // the clip rect runs [my - a, my + mh - a - d]: the top edge sits `a` px
    // *inside* the clip (slack, nothing lost) while the bottom edge sits `a + d`
    // px *outside* it and is shaved off. AddRect compounds it by another half
    // thickness, since it strokes centred on the path it's given.
    //
    // Fractional coordinates aren't an edge case here, they're the norm:
    // g_ui_scale is (win_h / 1440) * 2, so S() returns a whole number only at the
    // exact 1440 reference height. That's the "it ALWAYS looks cut off" — on
    // average the bottom was losing ~1.5px of a 2px stroke while the top lost
    // none, which reads exactly as a thin, clipped bottom rim under a full one.
    //
    // Snapping every term before it reaches ImGui makes the painted rect and the
    // clip rect the same rectangle by construction, at any window size. rowh and
    // pady are snapped too so that mh stays whole and the padding above the first
    // row and below the last are equal to the pixel rather than to the float.
    float rowh = ImMax(1.0f, ImFloor(S(30.f)));
    float padx = S(14.f);
    float pady = ImMax(1.0f, ImFloor(S(4.f)));   // equal above first / below last row
    float mw   = ImMax(1.0f, ImFloor(S(170.f)));
    float mh   = rowh * (float)menu_items_.size() + pady * 2.0f;
    // Keep on-screen.
    float mx = menu_x_, my = menu_y_ - mh;   // open upward from the card
    if (my < S(8.f)) my = menu_y_ + S(30.f); // flip below if no room above
    if (my + mh > sh - S(8.f)) my = sh - mh - S(8.f);
    if (mx + mw > sw - S(8.f)) mx = sw - mw - S(8.f);
    if (mx < S(8.f)) mx = S(8.f);
    if (my < S(8.f)) my = S(8.f);
    // After the clamps, not before — every clamp above can reintroduce a fraction
    // (sh, sw and S(8.f) are all free to be fractional themselves).
    mx = ImFloor(mx);
    my = ImFloor(my);

    // A REAL ImGui window, not a foreground-draw-list overlay with hand-rolled hit
    // testing. As an overlay, ImGui had no idea the menu existed: the board cells
    // underneath still took hover (lighting up through the menu) and could take the
    // click meant for a menu row. A window participates in ImGui's hover/click
    // routing, so it sits ON TOP and swallows input over its own rect.
    ImGui::SetNextWindowPos(ImVec2(mx, my));
    ImGui::SetNextWindowSize(ImVec2(mw, mh));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));   // we paint it ourselves
    ImGui::Begin("##cardmenu", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                 ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                 ImGuiWindowFlags_NoDecoration);

    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Background panel.
    const float bt  = ImMax(1.0f, ImFloor(S(2.0f)));   // rim thickness, whole px
    const float rad = S(6.f);
    dl->AddRectFilled(ImVec2(mx, my), ImVec2(mx+mw, my+mh),
                      theme::U32(0x140E1C, 0.98f), rad);
    // Inset by HALF the thickness. AddRect strokes centred on the path it's handed
    // (PathRect(a + 0.5, b - 0.5)), so passing the panel rect straight in throws
    // half the rim outside the panel — and therefore outside the clip rect — on
    // every side. Half a stroke is exactly what the top edge was quietly losing
    // even after the snapping above; the bottom was losing that PLUS the fraction.
    // Insetting puts the entire stroke inside, so all four sides now render at the
    // full `bt`. The radius drops by the same amount to keep the rim's corners
    // concentric with the fill's instead of pinching tighter than them.
    const float in = bt * 0.5f;
    dl->AddRect(ImVec2(mx+in, my+in), ImVec2(mx+mw-in, my+mh-in),
                theme::U32(theme::HEX_CRIMSON), ImMax(0.0f, rad - in), 0, bt);

    bool over_menu = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    int chosen = -1;

    if (fonts::Body) ImGui::PushFont(fonts::Body);
    for (size_t k = 0; k < menu_items_.size(); ++k) {
        // pady, not a second literal S(4.f): the row strip and the panel height are
        // now derived from the same snapped value, so the gap under the last row is
        // the same whole number of pixels as the gap over the first one.
        float ry = my + pady + rowh * (float)k;
        // A real item per row: ImGui owns the hover/click, so the cell beneath can't
        // also claim it.
        ImGui::PushID((int)k);
        ImGui::SetCursorPos(ImVec2(0.0f, pady + rowh * (float)k));
        ImGui::InvisibleButton("##row", ImVec2(mw, rowh));
        bool row_hov = ImGui::IsItemHovered();
        if (row_hov)
            dl->AddRectFilled(ImVec2(mx+S(3), ry), ImVec2(mx+mw-S(3), ry+rowh),
                              theme::U32(theme::HEX_CRIMSON, 0.55f), S(3.f));
        dl->AddText(ImVec2(mx+padx, ry + (rowh - ImGui::GetTextLineHeight())*0.5f),
                    theme::U32(theme::HEX_WHITE), menu_items_[k].label.c_str());
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !settings::PointerInPanel())
            chosen = (int)k;
        ImGui::PopID();
    }
    if (fonts::Body) ImGui::PopFont();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    // The click that OPENED the menu is still "down" this frame and lands on the
    // card (outside the menu rect), which would instantly dismiss it. Ignore
    // dismiss input for a short grace period right after opening.
    bool fresh = (ImGui::GetTime() - menu_opened_t_) < 0.12;

    if (chosen >= 0) {
        const MenuItem& mi = menu_items_[chosen];
        if (mi.kind == MenuKind::Chain) {
            // mi is a copy held in menu_items_ (not aliasing the engine's live
            // ChainOptions() vector), so — unlike the pile-browser/effect-terminal
            // call sites — reading its fields after the engine dispatch is safe;
            // menu_items_ isn't cleared until after this whole if/else chain.
            if (mi.chain_index >= 0) engine::ActivateChainByIndex(mi.chain_index);
            else                     engine::ActivateChainByCode(mi.code);  // legacy fallback
            SpotlightChainActivation(mi.code, mi.desc, mi.location, mi.sequence, mi.controller);
        } else if (mi.kind == MenuKind::Attack) {
            // Hold this card in the air from the moment you commit. Clicking here
            // closes the menu, so without the sticky pick the lift would end on
            // this very frame and the card would sit flat on the mat for the whole
            // round trip to the core — then the swing would start from nothing.
            // UpdateAttackSwing() releases it the frame the swing takes over, or —
            // if the declaration never becomes an attack — the frame the core hands
            // a battle/idle prompt back to us. Never on a timer: the "select attack
            // target" prompt can be sat on indefinitely and the card must stay up.
            atk_lift_con_ = mi.battle.controller;
            atk_lift_loc_ = mi.battle.location;
            atk_lift_seq_ = mi.battle.sequence;
            atk_lift_t_   = (float)ImGui::GetTime();
            engine::DeclareAttack(mi.battle);
        } else if (mi.kind == MenuKind::BattleActivate) {
            // Battle-Phase quick effect: no chain link of its own to watch for
            // (it resolves like a plain activation), so this is idle-style —
            // same as the ignition/idle branch below.
            SpotlightIdleActivation(mi.battle.code, mi.battle.desc, mi.battle.location,
                                    mi.battle.sequence, mi.battle.controller);
            engine::ActivateBattle(mi.battle);
        } else if (mi.kind == MenuKind::PileBrowse) {
            // Open the pile browser scoped to just this category — "Special
            // Summon" shows only the summonable cards, "Use Effect" only the
            // ignition/chain-activatable ones — instead of the whole pile.
            const char* ptitle = mi.pile_mode == 1 ? "Special Summon" : "Use Effect";
            // `me` isn't in scope here (it's a RenderField-local) — this pile-category
            // menu only ever lists YOUR OWN piles' options (see the sp_glow/ign_glow/
            // chain_glow gate in RenderField's pileBox), so the local seat is correct.
            OpenPileBrowser(engine::LocalSeat(), mi.pile_loc, ptitle);
            browse_extra_summon_ = (mi.pile_mode == 1);
            // "Use Effect" covers both a plain ignition effect (AwaitingIdle) and a
            // live chain window (AwaitingChain) — the core never has both open at
            // once, so which ONE is actually live has to be checked HERE, at open
            // time, rather than just turning both flags on. RenderPileBrowser's
            // top-of-function guard auto-closes as soon as browse_chain_ is set but
            // AwaitingChain() reads false (correctly — nothing left to pick) with no
            // pacing hold running either; for a plain ignition pile that's ALWAYS
            // true (there never was a chain window to await), so setting
            // browse_chain_ unconditionally closed the browser again the instant it
            // opened — clicking "Use Effect" on a Graveyard ignition effect looked
            // like nothing happened at all.
            bool is_chain_window = (mi.pile_mode == 2) && engine::AwaitingChain();
            browse_activate_ = (mi.pile_mode == 2) && !is_chain_window;
            browse_chain_    = is_chain_window;
        } else {
            SpotlightIdleActivation(mi.action.code, mi.action.desc, mi.action.location,
                                    mi.action.sequence, mi.action.controller);
            engine::ChooseIdleAction(mi.action);
        }
        for (int pl = 0; pl < 2; ++pl) {
            int hs = (int)duel::Current().players[pl].hand.size();
            if (hs < seen_hand_[pl]) seen_hand_[pl] = hs;
        }
        menu_open_ = false;
        menu_items_.clear();
    } else if (!fresh && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !over_menu) {
        // Click outside → dismiss.
        menu_open_ = false;
        menu_items_.clear();
    } else if (!fresh && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        menu_open_ = false;
        menu_items_.clear();
    }
}

// ── Escape ───────────────────────────────────────────────────────────────────
// Topmost window first. The board's own overlays close in the order a player
// would expect — the thing they opened last — and an ENGINE prompt (an effect
// choice, a grouped selection, a forced chain) is never dismissed from here: it
// has no "cancel", the core is waiting on an answer, and Escape while it is up
// must not fall through to a forfeit. With nothing open, Escape is the sidebar's
// Exit button: a test duel is a sandbox and leaves at once, a real one asks.
bool ScreenDuel::OnEscape(App& app) {
    duel::State& st = duel::Current();

    // The result screen answers Escape itself (it is LEAVE, once its buttons are
    // live) and claims the press; this only stops it reaching anything below.
    if (forfeit_notice_)        return true;
    if (forfeit_ask_)           { forfeit_ask_ = false;         return true; }
    if (menu_open_)             { menu_open_ = false;           return true; }
    if (sys_menu_open_)         { sys_menu_open_ = false;       return true; }
    if (pv_active_)             { pv_active_ = false;           return true; }
    if (sys_summon_browse_)     { sys_summon_browse_ = false;   return true; }
    if (browse_active_)         { browse_active_ = false;       return true; }
    // A replay asks nothing, so there is no engine prompt for Escape to respect.
    // Escape is Exit, back to where the replay was opened from.
    if (replay::Playing())      { LeaveDuel(app, /*announce=*/false); return true; }
    // A spectator has nothing to forfeit: Escape leaves, as their Exit does.
    if (engine::IsSpectator())  { LeaveDuel(app, /*announce=*/false); return true; }
    if (effect_prompt_ || effchoice_open_ || select_grouped_ || engine::ChainForced())
        return true;                            // consumed; the engine is asking

    if (st.active_test) LeaveDuel(app);
    else                forfeit_ask_ = true;
    return true;
}

} // namespace kaidan
