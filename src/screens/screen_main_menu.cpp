// ─────────────────────────────────────────────────────────────────────────────
// screen_main_menu.cpp  —  logo + menu + particles + side columns
// All sizes scale with theme::UI_SCALE via the theme::S() helper.
// ─────────────────────────────────────────────────────────────────────────────

#include "version.hpp"
#include "screens/all_screens.hpp"
#include "app.hpp"
#include "ui/card_edge.hpp"
#include "ui/theme.hpp"
#include "ui/skin.hpp"
#include "ui/fonts.hpp"
#include "ui/settings_overlay.hpp"
#include "ui/textures.hpp"
#include "ui/foils.hpp"      // the ace wears its foil
#include "ui/menu_bg.hpp"
#include "ui/cutin_fx.hpp"
#include "ui/editor_window.hpp"   // Card Editor opens in its own window
#include "audio/sfx.hpp"
#include "video/video.hpp"
#include "deck_store.hpp"
#include "deck_ace.hpp"       // the last deck's ace card, shown beside the menu
#include "replay.hpp"         // the Replays browser, and starting one
#include "updater.hpp"        // the "update available" notice
#include "ui/repo_install.hpp"  // standard repositories: prompt, page, download box
#include "net/repo_sync.hpp"     // an update waits for a card sync to finish
#include "util/open_path.hpp" // "Open folder" in the Replays browser

#include "imgui.h"
#include "imgui_internal.h"   // FadeWindowTree walks the window list
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace kaidan {

using theme::S;

// ── Why there is no SB() in this file any more ───────────────────────────────
// Every hand-drawn string on this screen used to be sized with theme::SB(v),
// which is v * 2.0 — a CONSTANT, with no window-size term in it at all. The
// premise was that ImGui's FontGlobalScale would then scale the rendering down
// to v * g_ui_scale. It does not. FontGlobalScale is applied when ImGui picks
// the current font size for widgets and for the DEFAULT ImDrawList::AddText
// overload; the explicit-size overload used throughout this file — AddText(font,
// size, ...) — renders at exactly `size` pixels and ignores it entirely.
//
// So the text here never shrank. On a 1440-tall window that was invisible,
// because there g_ui_scale is 2.0, SB(v) == S(v), and FontGlobalScale == 1.0 —
// the wrong model and the right one agree exactly. Drag the window down to 547
// tall and they diverge by a factor of 2.6: the logo, the rules, the buttons and
// the gaps all halve while every string stays the size it was, which is the
// "collapsing on themselves" in the screenshot — not text growing, but text
// standing still while its container shrank out from under it.
//
// The second half of the same mistake was in MEASUREMENT: widths were taken as
// CalcTextSizeA(size).x * FontGlobalScale, i.e. measured against the size the
// text was believed to render at rather than the size it actually renders at.
// That is what put the left captions' right edge 82px from their hairline
// instead of 215px, ran the right captions off the window, and — because the
// per-character advance in CenterText's letter-spacing loop is that same
// mismeasured width — stacked the footer's letters on top of each other.
//
// Both halves are fixed the same way: size draw-list text with S(v), the real
// on-screen pixel size, and measure it at that same size with no correction
// factor. Measurement and rendering now agree by construction, and because
// S(v) == SB(v) at the reference height, the full-size screen is pixel-identical
// to before — only smaller and larger windows change, which is the point.

// ── Draw a left-accented menu button. Returns true if clicked. ───────────────
static bool MenuButton(const char* label, bool is_quit, float width,
                       bool& out_hovered, float& bx, float& by) {
    ImDrawList* dl  = ImGui::GetWindowDrawList();
    ImVec2      pos = ImGui::GetCursorScreenPos();
    // Every dimension in this function went up 10% together — row height, glyph
    // size, accent bar, insets, arrow. Scaling one of them alone (the text, say)
    // would have made the option bigger only in the sense that it was more
    // crowded; the row has to grow with it or the label just eats its own
    // margins. item_step in the caller grew by the same 10% so the four rows
    // keep the gap they had between them instead of closing up or overlapping.
    //
    // That has now happened TWICE — 48 -> 52.8 -> 58.08 — so every number below
    // is the original times 1.21, and the same is true of item_step and menu_w in
    // the caller. The rule stands: they all move together, or they don't move.
    float       h   = S(58.08f);   // was S(52.8), originally S(48)

    ImGui::PushID(label);
    bool clicked = ImGui::InvisibleButton(label, ImVec2(width, h));
    bool hovered = ImGui::IsItemHovered();
    // Eased hover / press, so a row warms up under the pointer and gives when
    // clicked instead of flipping between two drawings.
    const float ht = ui::skin::Anim(ImGui::GetItemID(), hovered, 5.0f);
    const float pt = ui::skin::Press(ImGui::GetItemID(), false, ImGui::IsItemActive());
    ImGui::PopID();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    // A soft wash that grows in from the accent bar.
    if (ht > 0.0f) {
        const ImU32 w0 = theme::U32(is_quit ? theme::HEX_ASH : theme::HEX_CRIMSON,
                                    (0.16f + 0.10f * pt) * ht);
        const ImU32 w1 = theme::U32(is_quit ? theme::HEX_ASH : theme::HEX_CRIMSON, 0.0f);
        dl->AddRectFilledMultiColor(pos, ImVec2(pos.x + width * (0.35f + 0.45f * ht), pos.y + h),
                                    w0, w1, w1, w0);
    }

    out_hovered = hovered;
    by = pos.y + h * 0.5f;

    // Bottom separator
    ImU32 sep = hovered ? theme::U32(theme::HEX_CRIMSON)
                        : theme::U32(theme::HEX_BORDER);
    if (is_quit && hovered) sep = theme::U32(theme::HEX_ASH);
    dl->AddLine(ImVec2(pos.x, pos.y + h), ImVec2(pos.x + width, pos.y + h), sep, 1.0f);

    // Left accent bar: a slim blade with pointed tips, shaded like metal.
    // Brushed silver at rest; on hover it eases to crimson (Quit to a brighter
    // silver) and casts a soft light into the row.
    float bar_h   = S(33.88f) + (S(43.56f) - S(33.88f)) * ht;  // originally S(36) / S(28)
    float bar_top = std::round(pos.y + (h - bar_h) * 0.5f);
    float bar_bot = std::round(bar_top + bar_h);
    float bar_w   = S(3.63f);                         // originally S(3)
    const float bar_x = std::round(pos.x);
    const float tip   = std::min(S(5.0f), bar_h * 0.18f);
    bx = bar_x + bar_w;                               // where the sparks leave from
    {
        // Three tones per state, top / middle / bottom, blended by the hover ease.
        struct Tone { ImVec4 t, m, b; };
        auto c4 = [](uint32_t hex) {
            return ImVec4(((hex >> 16) & 0xFF) / 255.0f, ((hex >> 8) & 0xFF) / 255.0f,
                          (hex & 0xFF) / 255.0f, 1.0f);
        };
        auto mix = [](const ImVec4& a, const ImVec4& b, float f) {
            return ImVec4(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.z + (b.z - a.z) * f, 1.0f);
        };
        const Tone rest = { c4(0xD9D9E4), c4(0x9A9AAE), c4(0x4E4E60) };
        const Tone lit  = is_quit ? Tone{ c4(0xFFFFFF), c4(0xC4C4D4), c4(0x6A6A80) }
                                  : Tone{ c4(0xFF7A72), c4(0xD0182E), c4(0x560812) };
        const Tone now  = { mix(rest.t, lit.t, ht), mix(rest.m, lit.m, ht), mix(rest.b, lit.b, ht) };

        // The light it casts into the row: strongest against the middle of
        // the blade, fading out to the right AND toward the tips, so it is a
        // soft wedge of light rather than a box.
        if (ht > 0.0f) {
            const uint32_t gl = is_quit ? theme::HEX_MIST : theme::HEX_CRIMSON;
            const ImU32 g0 = theme::U32(gl, 0.34f * ht), g1 = theme::U32(gl, 0.0f);
            const float gx0 = bar_x + bar_w, gx1 = gx0 + S(34.0f);
            const float gym = (bar_top + bar_bot) * 0.5f;
            // Corner order: top-left, top-right, bottom-right, bottom-left.
            dl->AddRectFilledMultiColor(ImVec2(gx0, bar_top), ImVec2(gx1, gym), g1, g1, g1, g0);
            dl->AddRectFilledMultiColor(ImVec2(gx0, gym), ImVec2(gx1, bar_bot), g0, g1, g1, g1);
        }

        // The blade, drawn white and then coloured by height.
        const ImVec2 blade[6] = {
            ImVec2(bar_x,                 bar_top + tip),
            ImVec2(bar_x + bar_w * 0.5f,  bar_top),
            ImVec2(bar_x + bar_w,         bar_top + tip),
            ImVec2(bar_x + bar_w,         bar_bot - tip),
            ImVec2(bar_x + bar_w * 0.5f,  bar_bot),
            ImVec2(bar_x,                 bar_bot - tip),
        };
        const int v0 = dl->VtxBuffer.Size;
        dl->AddConvexPolyFilled(blade, 6, IM_COL32_WHITE);
        const float ym = bar_top + bar_h * 0.40f;
        for (int v = v0; v < dl->VtxBuffer.Size; ++v) {
            ImDrawVert& vx = dl->VtxBuffer[v];
            const bool up = vx.pos.y < ym;
            float f = up ? (vx.pos.y - bar_top) / (ym - bar_top) : (vx.pos.y - ym) / (bar_bot - ym);
            f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
            const ImVec4 c = up ? mix(now.t, now.m, f) : mix(now.m, now.b, f);
            const ImU32 alpha = vx.col & IM_COL32_A_MASK;
            vx.col = (ImGui::ColorConvertFloat4ToU32(c) & ~IM_COL32_A_MASK) | alpha;
        }
        // A hairline of light down its left edge, the metal's lit face.
        dl->AddRectFilled(ImVec2(bar_x, bar_top + tip), ImVec2(bar_x + 1.0f, bar_bot - tip),
                          theme::U32(0xFFFFFF, 0.28f + 0.14f * ht));

    }

    // Label text (Cinzel SemiBold). Lifted tints, not the raw ASH/MIST the lines
    // above use: over a near-black menu those read as grey rather than as white
    // text. Quit stays a step down from the rest, as before — it's just a step
    // down from a legible white now instead of from an already-dim one.
    //
    // The hover step had to be REBUILT, not just retuned. It used to go from
    // HEX_MIST_LIT (0xE4E4F2) to HEX_WHITE (0xF2F2FA) — fourteen points on each
    // channel, over a dark mat, on thin Cinzel strokes. That is below the
    // threshold where an eye reads "this one is highlighted"; the accent bar and
    // the arrow were carrying the whole hover cue by themselves and the words
    // looked static. Two changes fix it from both ends:
    //
    //   1. Resting text is pulled DOWN. There has to be somewhere to brighten
    //      FROM, and the resting state was already sitting a hair off white.
    //      It stays comfortably legible — it is still a light tint at 82%, not
    //      grey — but it now reads as "not the one under the cursor".
    //   2. Hover goes to pure 0xFFFFFF, past HEX_WHITE, which is the theme's
    //      slightly blue-cast paper white rather than a highlight. Nothing else
    //      on this screen uses pure white, so the hovered option is the single
    //      brightest thing on it — which is exactly the job.
    //
    // Together that is roughly a 3.5x wider brightness gap than before, and it
    // lands on the word itself instead of on the furniture around it.
    // REVISED AGAIN. Point 1 above — "pull the resting text down so there is
    // somewhere to brighten from" — was the wrong trade to make. Buying a hover
    // step by dimming the default state means the screen you actually sit looking
    // at, with the cursor nowhere near the menu, is the dim one; four options at
    // 82% of a near-white read as grey against this near-black mat, which is
    // exactly the complaint. Legibility at rest beats a tidy contrast ratio.
    //
    // So the resting states go UP to a true paper white — HEX_WHITE at 0.94 for
    // the four real options, and HEX_MIST_LIT at 0.88 for Quit, which keeps Quit
    // a visible step below its neighbours without leaving it grey. Hover still
    // goes to pure 0xFFFFFF, so the step survives; it is a narrower step in raw
    // brightness than before, and the halo below is widened to make up the
    // difference in WEIGHT instead. Thickening a stroke is a stronger hover cue
    // at this glyph size than another few points of luminance would have been,
    // and unlike luminance it costs the resting state nothing.
    constexpr uint32_t kHoverWhite = 0xFFFFFF;   // brighter than HEX_WHITE
    ImU32 tcol;
    if (is_quit) tcol = hovered ? theme::U32(kHoverWhite, 1.00f)
                                : theme::U32(theme::HEX_MIST_LIT, 0.88f);
    else         tcol = hovered ? theme::U32(kHoverWhite)
                                : theme::U32(theme::HEX_WHITE, 0.94f);

    ImFont* f = fonts::Label ? fonts::Label : ImGui::GetFont();
    float fsz = fonts::Label ? S(24.2f) : ImGui::GetFontSize();   // originally S(20)
    // fsz is now the size the glyphs are actually drawn at, so it is also the
    // right number to centre them vertically against — no correction factor.
    // The label slides a few points toward the pointer's side as the row
    // lights, and settles back a touch while the button is held.
    // Snapped to whole pixels: drawn at a fractional position (which the slide
    // passes through every frame) the thin Cinzel strokes go soft.
    ImVec2 tpos(std::round(pos.x + S(24.2f) + S(7.0f) * ht - S(3.0f) * pt),
                std::round(pos.y + (h - fsz) * 0.5f));            // inset originally S(20)

    // (There used to be a "halo" here: the label drawn four more times, one
    // pixel off each axis, to thicken it on hover. It read as a blurry double
    // image rather than as weight, so it is gone; the hover is the brighter
    // white, the slide, the wash, the accent bar and the arrow.)
    dl->AddText(f, fsz, tpos, tcol, label);

    // Hover arrow
    if (hovered) {
        ImFont* cf = fonts::Body ? fonts::Body : ImGui::GetFont();
        float cs = S(16.94f);                                     // originally S(14)
        dl->AddText(cf, cs, ImVec2(pos.x + width - S(29.04f), pos.y + (h - cs) * 0.5f),
                    theme::U32(theme::HEX_CRIMSON), ">");
    }

    return clicked;
}

// ── Helper: draw centred text in a given font ─────────────────────────────────
// `size` is the real on-screen pixel size — the same number that goes to AddText
// and to CalcTextSizeA, so what gets measured is exactly what gets drawn. The
// letter-spacing path below depends on that more sharply than the plain path
// does: it advances the pen by the measured width of each glyph, so if the
// measurement runs small the letters land on top of each other rather than
// merely off-centre. That is precisely what the footer was doing.
static void CenterText(ImDrawList* dl, ImFont* f, float size, float cx, float y,
                       ImU32 col, const char* txt, float letter_spacing = 0.0f) {
    if (!f) { f = ImGui::GetFont(); size = ImGui::GetFontSize(); }

    if (letter_spacing <= 0.0f) {
        ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0.0f, txt);
        dl->AddText(f, size, ImVec2(cx - sz.x * 0.5f, y), col, txt);
        return;
    }
    // Manual letter spacing
    float total = 0.0f;
    for (const char* c = txt; *c; ++c) {
        char tmp[2] = { *c, 0 };
        total += f->CalcTextSizeA(size, FLT_MAX, 0.0f, tmp).x + letter_spacing;
    }
    total -= letter_spacing;
    float x = cx - total * 0.5f;
    for (const char* c = txt; *c; ++c) {
        char tmp[2] = { *c, 0 };
        dl->AddText(f, size, ImVec2(x, y), col, tmp);
        x += f->CalcTextSizeA(size, FLT_MAX, 0.0f, tmp).x + letter_spacing;
    }
}

// The two ornament captions live at file scope so the layout can MEASURE them
// before deciding how much room they need. That measurement is the whole fix for
// the flanking text running off the sides: you cannot fit a block to the space
// beside the logo without first knowing how wide the block actually is.
static const char* kOrnLeft[3]  = { "TRADING CARD GAME", "SIMULATOR ENGINE", "v" KAIDAN_VER_STR "  " KAIDAN_STAGE };
static const char* kOrnRight[3] = { "KAIDAN ENGINE", "MODERN TCG PLATFORM", "ALL RIGHTS RESERVED" };

// Widest of a three-line caption block in real on-screen pixels, at fit == 1.
// Measured at S(13) because that is what SideOrnament draws at — the two have to
// be the same number or the fit arithmetic in Render() is solving for a block
// that never existed.
static float OrnTextWidth(const char** lines) {
    ImFont* f = fonts::Caption ? fonts::Caption : ImGui::GetFont();
    float fsz = fonts::Caption ? S(13.0f) : ImGui::GetFontSize();
    float w = 0.0f;
    for (int i = 0; i < 3; ++i) {
        float lw = f->CalcTextSizeA(fsz, FLT_MAX, 0.0f, lines[i]).x;
        if (lw > w) w = lw;
    }
    return w;
}

// Width of a letter-spaced string exactly as CenterText will lay it out. Kept in
// step with the drawing loop below on purpose — a centred string that is measured
// differently from how it is drawn is a centred string that isn't centred.
static float SpacedTextWidth(ImFont* f, float size, const char* txt, float letter_spacing) {
    if (!f) { f = ImGui::GetFont(); size = ImGui::GetFontSize(); }
    float total = 0.0f;
    for (const char* c = txt; *c; ++c) {
        char tmp[2] = { *c, 0 };
        total += f->CalcTextSizeA(size, FLT_MAX, 0.0f, tmp).x + letter_spacing;
    }
    if (total > 0.0f) total -= letter_spacing;
    return total;
}

// ── Side ornament: 3 stacked lines + label text ──────────────────────────────
// `fit` shrinks the whole ornament — rules, text, and the gaps between them — as
// a single piece. The caller works out how much room is genuinely left beside the
// logo and passes the ratio in. Everything in here — rules, type size, and both
// gaps — is written against S() multiplied by that ratio, so the ornament stays
// internally proportioned at any window size rather than having its captions
// outgrow their own hairlines.
static void SideOrnament(ImDrawList* dl, float x, float y, bool right_side, float fit) {
    ImU32 ash     = theme::U32(theme::HEX_ASH);
    ImU32 crimson = theme::U32(theme::HEX_CRIMSON);

    float lens[3]  = { S(160.0f) * fit, S(100.0f) * fit, S(60.0f) * fit };
    ImU32 cols[3]  = { ash, right_side ? ash : crimson, right_side ? crimson : ash };

    for (int i = 0; i < 3; ++i) {
        float ly = y + i * S(7.0f) * fit;
        if (right_side)
            dl->AddLine(ImVec2(x, ly), ImVec2(x + lens[i], ly), cols[i], 1.0f);
        else
            dl->AddLine(ImVec2(x - lens[i], ly), ImVec2(x, ly), cols[i], 1.0f);
    }

    ImFont* f = fonts::Caption ? fonts::Caption : ImGui::GetFont();
    float fsz = (fonts::Caption ? S(13.0f) : ImGui::GetFontSize()) * fit;

    const char** lines = right_side ? kOrnRight : kOrnLeft;

    // Caption text gets a lifted tint; the three rules above keep plain ASH, so
    // the ornament's hairlines stay as subtle as they were and only the words
    // come forward. Lifted a second time, ASH_LIT -> MIST_LIT: these captions are
    // set in 13px Cinzel, which is thin enough that a mid-grey over near-black is
    // legible in a screenshot and a smear in motion.
    ImU32 ash_text = theme::U32(theme::HEX_MIST_LIT);
    float ty = y + S(28.0f) * fit;
    for (int i = 0; i < 3; ++i) {
        // The left block is right-aligned to the same x its hairlines end at, so
        // this subtraction has to be the true drawn width. Measured at fsz, drawn
        // at fsz — the two edges line up because they are the same measurement.
        ImVec2 sz = f->CalcTextSizeA(fsz, FLT_MAX, 0.0f, lines[i]);
        float tx = right_side ? x : (x - sz.x);
        dl->AddText(f, fsz, ImVec2(tx, ty + i * S(20.0f) * fit), ash_text, lines[i]);
    }
}

// ── Per-item hover state for the four menu buttons ───────────────────────────
// This used to be a function-local static inside Render(), which meant it kept
// its value across screen changes: leave the menu with the cursor sitting on
// "Deck Edit", come back, and the entry is already recorded as hovered, so no
// hover EDGE is detected and nothing fires. That was survivable when the only
// consequence was a missing particle burst. It is not survivable now that the
// edge also plays a sound: the option lights up under the cursor with no cue,
// which reads as the audio being broken rather than as a deliberate omission.
// Hoisted to file scope so OnEnter() can clear it, making every entry to the
// menu a clean slate — whatever the cursor is on gets announced once.
// One per menu option. Sized from the item list below rather than by hand — the
// last time an option was added this array was not grown with it, and the entry
// that fell off the end simply stopped playing its hover cue.
constexpr int kMenuItems = 6;
static bool s_was_hov[kMenuItems] = {};      // all false, however many there are

// ── The Replays window ───────────────────────────────────────────────────────
// File-static rather than members, for the reason above and because
// all_screens.hpp is shared.
//
// The list is NOT read every frame — reading it opens every file. It is read
// when the window opens, whenever this game changed the folder itself
// (replay::Revision), and when a once-a-second look at the folder's fingerprint
// (replay::FolderStamp: names, sizes, write times, nothing opened) says someone
// else did. Rows are identified by FILE NAME, not by index, so the selection, a
// rename in progress and a pending delete all survive a refresh that reorders
// the list under them; the scroll position is the child window's own.
static bool                       s_rp_open = false;
static bool                       s_rp_raise = false;     // bring the window to the front once
static std::vector<replay::Entry> s_rp_list;
static std::string                s_rp_sel;               // the selected row's file
static std::string                s_rp_confirm;           // the row whose Delete is being asked about
static std::string                s_rp_rename;            // the row whose name is being typed
static char                       s_rp_rename_buf[80] = "";
static bool                       s_rp_rename_focus = false;
static char                       s_rp_filter[64] = "";
static uint32_t                   s_rp_rev = 0;
static uint64_t                   s_rp_stamp = 0;
static double                     s_rp_next_poll = 0.0;

static void RpRefresh() {
    s_rp_list      = replay::List();
    s_rp_rev       = replay::Revision();
    s_rp_stamp     = replay::FolderStamp();
    s_rp_next_poll = ImGui::GetTime() + 1.0;
    // Anything that pointed at a file that is gone lets go of it.
    auto has = [](const std::string& f) {
        if (f.empty()) return true;
        for (const replay::Entry& e : s_rp_list) if (e.file == f) return true;
        return false;
    };
    if (!has(s_rp_confirm)) s_rp_confirm.clear();
    if (!has(s_rp_rename))  s_rp_rename.clear();
    if (!has(s_rp_sel))     s_rp_sel.clear();
}

static void OpenReplays() {
    s_rp_open  = true;
    s_rp_raise = true;
    s_rp_confirm.clear();
    s_rp_rename.clear();
    s_rp_filter[0] = '\0';
    RpRefresh();
}

// Scale the alpha of everything a window and its child windows drew this frame.
// For fading a window whose contents are mostly drawn straight to draw lists,
// which style Alpha never reaches. Call after its End().
static void FadeWindowTree(const char* name, float a) {
    ImGuiWindow* root = ImGui::FindWindowByName(name);
    if (!root) return;
    if (a < 0.0f) a = 0.0f;
    const unsigned k = (unsigned)(a * 256.0f + 0.5f);
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        if (w->RootWindow != root || !w->Active || !w->DrawList) continue;
        for (ImDrawVert& v : w->DrawList->VtxBuffer) {
            const unsigned al = (v.col >> IM_COL32_A_SHIFT) & 0xFFu;
            v.col = (v.col & ~IM_COL32_A_MASK) | (((al * k) >> 8) << IM_COL32_A_SHIFT);
        }
    }
}

// Does `hay` contain `needle`, ignoring ASCII case? `needle` is already lower.
static bool RpMatch(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    std::string h = hay;
    for (char& c : h) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return h.find(needle) != std::string::npos;
}

// The window itself: a large framed panel over the menu. Returns the path of
// the replay the player chose to watch, or "" — starting it needs the App,
// which the caller has.
} namespace kaidan { extern bool g_dev_open_replays; } namespace kaidan {   // dev screenshot harness (app.cpp)
// Set on each visit to the menu: the ace card beside it is looked up again.
static bool g_ace_stale = true;
static std::string ReplaysWindow(float sw, float sh) {
    if (g_dev_open_replays) { g_dev_open_replays = false; OpenReplays(); }
    std::string watch;
    // A fixed id: there is no window current here to derive one from.
    const float t = ui::skin::Anim((ImGuiID)0x52504C57u, s_rp_open, 9.0f);
    if (!s_rp_open && t < 0.03f) return watch;
    // Opening eases out (quick to appear, gentle settle). Closing follows t
    // itself, which already falls fastest at the start: the ease-out curve run
    // backwards held the window near full strength for the first tenth of a
    // second after Close and then dropped it, which read as a lag.
    const float e = s_rp_open ? 1.0f - (1.0f - t) * (1.0f - t) : t;

    if (s_rp_open) {
        const double now = ImGui::GetTime();
        if (replay::Revision() != s_rp_rev) RpRefresh();
        else if (now >= s_rp_next_poll) {
            s_rp_next_poll = now + 1.0;
            if (replay::FolderStamp() != s_rp_stamp) RpRefresh();
        }
    }

    ImGuiIO& io = ImGui::GetIO();
    float pw = sw * 0.70f, ph = sh * 0.72f;
    if (pw < S(620.0f)) pw = S(620.0f);
    if (pw > sw - S(24.0f)) pw = sw - S(24.0f);
    if (ph < S(380.0f)) ph = S(380.0f);
    if (ph > sh - S(24.0f)) ph = sh - S(24.0f);
    const float px = (sw - pw) * 0.5f;
    const float py = (sh - ph) * 0.5f + (1.0f - e) * S(18.0f);   // settles upward as it arrives

    // A full-screen window of its own, so the menu behind it is covered (it can
    // be neither hovered nor clicked) and the dim has somewhere to be drawn.
    // While it eases out it takes no input at all.
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    if (s_rp_raise) { ImGui::SetNextWindowFocus(); s_rp_raise = false; }
    ImGuiWindowFlags wf =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav;
    if (!s_rp_open) wf |= ImGuiWindowFlags_NoInputs;
    // No style Alpha here: it fades only ImGui's own widgets, while the panel,
    // the rows and their text are drawn straight to the draw lists — so on
    // close half the window faded and the rest stayed solid until it vanished.
    // The whole window is faded as one at the end instead (FadeWindowTree).
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##replays_win", nullptr, wf);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(sw, sh), theme::U32(theme::HEX_BLACK, 0.64f));
    ui::skin::DpPanel(dl, ImVec2(px, py), ImVec2(px + pw, py + ph));

    ImFont* lf = fonts::Label   ? fonts::Label   : ImGui::GetFont();
    ImFont* bf = fonts::Body    ? fonts::Body    : ImGui::GetFont();
    ImFont* cf = fonts::Caption ? fonts::Caption : ImGui::GetFont();

    // Which rows the filter lets through.
    std::vector<int> shown;
    {
        std::string needle = s_rp_filter;
        for (char& c : needle) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        shown.reserve(s_rp_list.size());
        for (int i = 0; i < (int)s_rp_list.size(); ++i) {
            const replay::Entry& en = s_rp_list[i];
            if (RpMatch(en.name, needle) || RpMatch(en.opponent, needle) ||
                RpMatch(en.date, needle) || (en.is_test && RpMatch("test duel", needle)))
                shown.push_back(i);
        }
    }

    const float pad = S(20.0f);
    const float ix = px + pad, iw = pw - pad * 2.0f;
    float y = py + S(16.0f);
    bool close_now = false;

    // ── Header: title, count, Close ──────────────────────────────────────────
    {
        const float head_h = S(32.0f);
        const float tw = ui::skin::TrackedText(dl, lf, S(20.0f),
                                               ImVec2(ix, y + (head_h - S(20.0f)) * 0.5f),
                                               theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), "REPLAYS", S(3.0f));
        char cnt[48];
        if (shown.size() == s_rp_list.size())
            std::snprintf(cnt, sizeof(cnt), "%d replay%s", (int)s_rp_list.size(),
                          (s_rp_list.size() == 1) ? "" : "s");
        else
            std::snprintf(cnt, sizeof(cnt), "%d of %d", (int)shown.size(), (int)s_rp_list.size());
        dl->AddText(cf, S(12.0f), ImVec2(ix + tw + S(16.0f), y + (head_h - S(12.0f)) * 0.5f + S(2.0f)),
                    theme::U32(theme::HEX_DP_MUTED, 1.0f), cnt);
        const float w_close = S(84.0f), h_close = S(30.0f);
        ImGui::SetCursorScreenPos(ImVec2(ix + iw - w_close, y + (head_h - h_close) * 0.5f));
        if (ui::skin::DpButton("rpw_close", "Close", w_close, h_close, false)) close_now = true;
        y += head_h + S(8.0f);
        dl->AddLine(ImVec2(ix, y), ImVec2(ix + iw, y), theme::U32(theme::HEX_DP_GOLD, 0.35f), 1.0f);
        y += S(12.0f);
    }

    // ── Tools: search, the standing choice, the folder ───────────────────────
    {
        const float th = S(30.0f), tgap = S(16.0f);
        const float w_open = S(118.0f);
        const float w_ck   = ui::skin::DpCheckWidth("Always save replays");
        float w_search = iw - w_open - w_ck - tgap * 2.0f;
        if (w_search > S(300.0f)) w_search = S(300.0f);
        if (w_search < S(120.0f)) w_search = S(120.0f);
        ImGui::SetCursorScreenPos(ImVec2(ix, y));
        ui::skin::DpTextField("rpw_filter", s_rp_filter, sizeof(s_rp_filter), w_search, th, 0,
                              "Search name, opponent or date");
        // With it on, every duel is also kept under an auto name without being
        // asked. (The latest duel and the latest test are kept regardless.)
        bool always = replay::AlwaysSave();
        ImGui::SetCursorScreenPos(ImVec2(ix + w_search + tgap, y));
        if (ui::skin::DpCheck("rpw_always", "Always save replays", &always, th))
            replay::SetAlwaysSave(always);
        ImGui::SetCursorScreenPos(ImVec2(ix + iw - w_open, y));
        if (ui::skin::DpButton("rpw_folder", "Open folder", w_open, th, false)) {
            // Created first: on a fresh install there is no folder to open yet.
            std::error_code ec;
            std::filesystem::create_directories(replay::Dir(), ec);
            const std::filesystem::path full = std::filesystem::absolute(replay::Dir(), ec);
            platform::OpenWithDefaultApp(ec ? std::string(replay::Dir()) : full.string());
        }
        y += th + S(12.0f);
    }

    // ── The list ─────────────────────────────────────────────────────────────
    // What a row asked for, carried out after the loop: each of them changes
    // the list the loop is walking.
    enum { kNone, kWatch, kDelete, kApplyName } act = kNone;
    std::string act_path, act_file;
    bool act_last = false;

    float list_h = (py + ph - pad) - y;
    if (list_h < S(60.0f)) list_h = S(60.0f);
    ImGui::SetCursorScreenPos(ImVec2(ix, y));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    // The same well the card maker's library and the lobby lists sit in: a
    // darkened inset with a faint gold hairline. (It was inheriting the global
    // theme's child colour, a cool grey that belongs to none of these panels.)
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Col(theme::HEX_BLACK, 0.28f));
    ImGui::PushStyleColor(ImGuiCol_Border,  theme::Col(theme::HEX_DP_GOLD, 0.22f));
    ImGui::BeginChild("##rpw_list", ImVec2(iw, list_h), true);
    ImGui::PopStyleColor(2);
    {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        const float roww = ImGui::GetContentRegionAvail().x;
        if (shown.empty()) {
            // The empty state: say what will fill it, so it does not read as broken.
            const bool none = s_rp_list.empty();
            const char* l1 = none ? "No replays yet" : "Nothing matches that search";
            const char* l2 = none ? "Your latest duel is kept here automatically. Save one from its result screen to keep it for good."
                                  : "Clear the search field to see every replay.";
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 s1 = bf->CalcTextSizeA(S(16.0f), FLT_MAX, 0.0f, l1);
            const float yy = p.y + list_h * 0.5f - S(22.0f);
            cdl->AddText(bf, S(16.0f), ImVec2(p.x + (roww - s1.x) * 0.5f, yy),
                         theme::U32(theme::HEX_DP_INK, 0.92f), l1);
            const float w2 = cf->CalcTextSizeA(S(12.0f), FLT_MAX, 0.0f, l2).x;
            const float fit2 = (w2 > roww - S(20.0f)) ? (roww - S(20.0f)) : w2;
            ui::skin::FitTextOneLine(cdl, cf, S(12.0f), ImVec2(p.x + (roww - fit2) * 0.5f, yy + S(26.0f)),
                                     theme::U32(theme::HEX_DP_MUTED, 1.0f), l2, roww - S(20.0f));
        }
        const float row_h = S(54.0f);
        const float btn_h = S(28.0f), bgap = S(6.0f);
        const float w_a = S(74.0f), w_b = S(82.0f), w_c = S(70.0f);
        const bool  can_watch = engine::CoreAvailable();
        const float pill_w = ui::skin::DpPillWidth("LATEST");
        for (int k = 0; k < (int)shown.size(); ++k) {
            const replay::Entry& en = s_rp_list[shown[k]];
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(roww, row_h));            // the row's place in the scroll
            const ImVec2 next = ImGui::GetCursorScreenPos();
            if (!ImGui::IsRectVisible(p, ImVec2(p.x + roww, p.y + row_h))) continue;

            const bool asking = (s_rp_confirm == en.file);
            const bool naming = (s_rp_rename  == en.file);
            const float bx_c = p.x + roww - S(6.0f) - w_c;   // right slot
            const float bx_b = bx_c - bgap - w_b;            // middle slot
            const float bx_a = bx_b - bgap - w_a;            // left slot
            const float text_x = p.x + S(10.0f);
            const float text_w = bx_a - S(14.0f) - text_x;
            const float by = p.y + (row_h - btn_h) * 0.5f - S(1.0f);

            ImGui::PushID(en.file.c_str());

            // ── The row itself: click selects, double-click watches ──────────
            // Only over the text, so it never sits under the buttons; and not
            // at all while the name is being typed, where it would sit under
            // the field.
            bool row_hot = false, dbl = false;
            if (!naming) {
                ImGui::SetCursorScreenPos(p);
                ImGui::InvisibleButton("row", ImVec2(bx_a - S(8.0f) - p.x, row_h));
                row_hot = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) s_rp_sel = en.file;
                if (row_hot && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) dbl = true;
            }
            const bool selected = (s_rp_sel == en.file);
            const float ht = ui::skin::Anim(ImGui::GetID("hot"), row_hot, 9.0f);
            if (selected || ht > 0.01f)
                cdl->AddRectFilled(p, ImVec2(p.x + roww, p.y + row_h - 1.0f),
                                   theme::U32(theme::HEX_DP_GOLD, ((selected ? 0.10f : 0.0f) + 0.05f * ht)));
            if (selected)
                cdl->AddRectFilled(p, ImVec2(p.x + S(3.0f), p.y + row_h - 1.0f),
                                   theme::U32(theme::HEX_DP_GOLD_HI, 0.90f));

            // ── Line 1: the name (or the field it is typed in), and how it went
            const char*  res  = !en.has_result ? "Cut off"
                              : (en.result > 0) ? "Victory"
                              : (en.result < 0) ? "Defeat" : "Draw";
            const uint32_t rhex = !en.has_result ? theme::HEX_DP_DIM
                                : (en.result > 0) ? theme::HEX_DP_OK
                                : (en.result < 0) ? theme::HEX_DP_DANGER : theme::HEX_DP_MUTED;
            const ImVec2 rs = cf->CalcTextSizeA(S(12.0f), FLT_MAX, 0.0f, res);
            float nx = text_x;
            float name_w = text_w - rs.x - S(14.0f);
            if (en.is_last) {
                // The two that are always kept, marked so it is clear why they
                // sit above everything and cannot be deleted.
                ui::skin::DpPill(cdl, ImVec2(nx, p.y + S(8.0f)), "LATEST",
                                 theme::U32(theme::HEX_DP_GOLD, 0.16f),
                                 theme::U32(theme::HEX_DP_GOLD, 0.70f),
                                 theme::U32(theme::HEX_DP_GOLD_HI, 1.0f));
                nx     += pill_w + S(8.0f);
                name_w -= pill_w + S(8.0f);
            }
            if (name_w < S(40.0f)) name_w = S(40.0f);
            if (naming) {
                float fw = name_w;
                if (fw > S(320.0f)) fw = S(320.0f);
                if (fw < S(120.0f)) fw = S(120.0f);
                ImGui::SetCursorScreenPos(ImVec2(nx, p.y + S(4.0f)));
                if (s_rp_rename_focus) { ImGui::SetKeyboardFocusHere(); s_rp_rename_focus = false; }
                if (ui::skin::DpTextField("rpw_name", s_rp_rename_buf, sizeof(s_rp_rename_buf),
                                          fw, S(26.0f), ImGuiInputTextFlags_EnterReturnsTrue))
                    act = kApplyName;
            } else {
                ui::skin::FitTextOneLine(cdl, bf, S(15.0f), ImVec2(nx, p.y + S(8.0f)),
                                         theme::U32(theme::HEX_DP_INK, 0.96f),
                                         en.name.empty() ? en.file.c_str() : en.name.c_str(), name_w);
            }
            cdl->AddText(cf, S(12.0f), ImVec2(bx_a - S(14.0f) - rs.x, p.y + S(10.0f)),
                         theme::U32(rhex, 1.0f), res);

            // ── Line 2: who, when, how long — or what the row is asking ──────
            char sub[256];
            uint32_t shex = theme::HEX_DP_MUTED;
            if (asking) {
                std::snprintf(sub, sizeof(sub), "Delete this replay? It cannot be undone.");
                shex = theme::HEX_DP_DANGER;
            } else if (naming && en.is_last) {
                std::snprintf(sub, sizeof(sub), "Saves a copy under this name. The latest duel itself stays here.");
            } else if (naming) {
                std::snprintf(sub, sizeof(sub), "Enter to save the new name, Escape to cancel.");
            } else {
                char who[96];
                if (en.is_test) std::snprintf(who, sizeof(who), "Test duel");
                else            std::snprintf(who, sizeof(who), "vs %s", en.opponent.c_str());
                const unsigned secs = (unsigned)(en.total_ms / 1000u);
                std::snprintf(sub, sizeof(sub), "%s   -   %s   -   %d turn%s   -   %u:%02u",
                              who, en.date.c_str(), en.turns, (en.turns == 1) ? "" : "s",
                              secs / 60u, secs % 60u);
            }
            ui::skin::FitTextOneLine(cdl, cf, S(12.0f), ImVec2(text_x, p.y + S(32.0f)),
                                     theme::U32(shex, 1.0f), sub, text_w);
            cdl->AddLine(ImVec2(p.x, p.y + row_h - 1.0f), ImVec2(p.x + roww, p.y + row_h - 1.0f),
                         theme::U32(theme::HEX_DP_GOLD, 0.14f), 1.0f);

            // ── The buttons ──────────────────────────────────────────────────
            // While a row is asking or being named its two answers take the
            // middle and right slots — so Cancel sits where Delete was, and a
            // double-click on Delete lands on Cancel, not on the thing that
            // cannot be undone.
            if (asking) {
                ImGui::SetCursorScreenPos(ImVec2(bx_b, by));
                if (ui::skin::DpButton("rpw_yes", "Confirm", w_b, btn_h, true)) act = kDelete;
                ImGui::SetCursorScreenPos(ImVec2(bx_c, by));
                if (ui::skin::DpButton("rpw_no", "Cancel", w_c, btn_h, false)) s_rp_confirm.clear();
            } else if (naming) {
                ImGui::SetCursorScreenPos(ImVec2(bx_b, by));
                if (ui::skin::DpButton("rpw_nsave", "Save", w_b, btn_h, true)) act = kApplyName;
                ImGui::SetCursorScreenPos(ImVec2(bx_c, by));
                if (ui::skin::DpButton("rpw_ncancel", "Cancel", w_c, btn_h, false)) s_rp_rename.clear();
            } else {
                ImGui::SetCursorScreenPos(ImVec2(bx_a, by));
                if (!can_watch) ImGui::BeginDisabled();
                const bool w_hit = ui::skin::DpButton("rpw_watch", "Watch", w_a, btn_h, can_watch);
                if (!can_watch) ImGui::EndDisabled();
                if ((w_hit || dbl) && can_watch) act = kWatch;

                // For the two latest files this makes a named copy and leaves
                // the original, so it says so.
                ImGui::SetCursorScreenPos(ImVec2(bx_b, by));
                if (ui::skin::DpButton("rpw_ren", en.is_last ? "Save as" : "Rename", w_b, btn_h, false)) {
                    s_rp_rename = en.file;
                    std::snprintf(s_rp_rename_buf, sizeof(s_rp_rename_buf), "%s",
                                  en.is_last ? replay::NextAutoName().c_str() : en.name.c_str());
                    s_rp_rename_focus = true;
                    s_rp_confirm.clear();
                    s_rp_sel = en.file;
                }

                ImGui::SetCursorScreenPos(ImVec2(bx_c, by));
                if (en.is_last) ImGui::BeginDisabled();
                if (ui::skin::DpButton("rpw_del", "Delete", w_c, btn_h, false) && !en.is_last) {
                    s_rp_confirm = en.file;
                    s_rp_rename.clear();
                }
                if (en.is_last) ImGui::EndDisabled();   // the latest duel is always kept
            }
            if (act != kNone && act_file.empty()) {
                act_path = en.path;
                act_file = en.file;
                act_last = en.is_last;
            }
            ImGui::PopID();
            ImGui::SetCursorScreenPos(next);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::End();
    ImGui::PopStyleVar();
    // Open and close as one piece: every vertex this window and its list drew
    // this frame, scaled by the same eased amount.
    if (e < 0.999f) FadeWindowTree("##replays_win", e);

    // ── What a row asked for ─────────────────────────────────────────────────
    if (act == kWatch && !act_path.empty()) {
        // A replay drives the same duel screen a live match scores itself on,
        // so it is not started over one.
        if (mplobby::Match().live)
            ui::skin::Toast("Leave the current match before watching a replay.", true);
        else { watch = act_path; close_now = true; }
    } else if (act == kDelete && !act_path.empty()) {
        replay::Delete(act_path);
        s_rp_confirm.clear();
        RpRefresh();
    } else if (act == kApplyName && !act_path.empty()) {
        std::string err;
        if (replay::Rename(act_path, s_rp_rename_buf, &err)) {
            const std::string now_file = replay::LastSavedName() + ".kdr";
            if (act_last) {
                const std::string msg = "Saved as " + replay::LastSavedName();
                ui::skin::Toast(msg.c_str());
            }
            // The selection follows the name: to the renamed file, or to the
            // copy that was just made.
            if (act_last || s_rp_sel == act_file) s_rp_sel = now_file;
            s_rp_rename.clear();
            RpRefresh();
        } else {
            ui::skin::Toast(err.empty() ? "The replay could not be renamed." : err.c_str(), true);
            s_rp_rename_focus = true;       // back into the field to try another name
        }
    }

    // ── Escape ───────────────────────────────────────────────────────────────
    // One press undoes one thing: the name being typed, then the delete being
    // asked, then the window. Claimed in every case, so the menu behind does
    // not take the same press as "quit?". A press that only took the keyboard
    // out of the search field (WantTextInput is last frame's, so it still reads
    // true here) closes nothing.
    if (s_rp_open && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ui::skin::EscapeClaimed()) {
        ui::skin::ClaimEscape();
        if      (!s_rp_rename.empty())  s_rp_rename.clear();
        else if (!s_rp_confirm.empty()) s_rp_confirm.clear();
        else if (!io.WantTextInput)     close_now = true;
    }
    if (close_now) {
        s_rp_open = false;
        s_rp_rename.clear();
        s_rp_confirm.clear();
    }
    return watch;
}

// ─────────────────────────────────────────────────────────────────────────────
void ScreenMainMenu::OnEnter() {
    quit_dialog_ = false;
    g_ace_stale = true;   // look the ace card up again on this visit
    // Queue the wordmark before the first frame asks for it. OnExit gives these
    // back, and without a warm-up the return trip would decode 11MB on the
    // render thread inside GetUI — a visible hitch on the frame the curtain
    // lifts. Queued here it decodes on a worker while the screen is still
    // covered, and a preload for something already resident is a no-op.
    // Urgent: after a duel or a replay the loader can have seconds of card art
    // queued, and behind it the wordmark came up about five seconds late.
    // The glow first: each urgent job goes to the very front, so the wordmark
    // itself, queued second, is decoded first.
    textures::PreloadUIAsync("logo_glow", true);
    textures::PreloadUIAsync("logo", true);
    for (int i = 0; i < kMenuItems; ++i) s_was_hov[i] = false;
    last_time_   = ImGui::GetTime();
    // Background (video or image) is now checked reactively every frame in
    // Render() — see the "Background" block there — so nothing to do here.

    // ── Warm the last-opened deck's card art ─────────────────────────────────
    // Deck Edit reopens the last deck on entry, so its art is 100% predictable
    // from here. Queue it for the background loader (worker-thread decode +
    // a-few-MB-per-frame GPU streaming) while the player is still looking at
    // the menu — by the time they click Deck Edit, the grid draws fully loaded
    // instead of flashing blank cards while art trickles in. Once per launch:
    // after that the textures are cached and this would be a pure no-op anyway.
    static bool warmed = false;
    if (!warmed) {
        warmed = true;
        std::string last = deck_store::GetLastDeck();
        DeckData d;
        if (!last.empty() && deck_store::Load(last, d)) {
            for (uint32_t id : d.main)  textures::PreloadCardAsync(id);
            for (uint32_t id : d.extra) textures::PreloadCardAsync(id);
            for (uint32_t id : d.side)  textures::PreloadCardAsync(id);
        }
    }
}

// Close the background video when the menu is left.
//
// Screens are constructed once and live for the whole process, so without this
// the menu's decoder stayed open behind every duel, every deck-editor session
// and every LAN screen for the rest of the run — a second FFmpeg decode context,
// its thread pool, its reference-frame buffers and its texture, all resident and
// none of it reachable by anything on screen. Two backdrops were being paid for
// at all times and at most one was ever visible.
//
// bg_video_path_ MUST be cleared with the close. RenderBackground only re-opens
// when the wanted path DIFFERS from bg_video_path_, so closing while leaving the
// path set means the menu comes back to a permanently black background.
void ScreenMainMenu::OnExit() {
    bg_video_.Close();
    bg_video_path_.clear();
    // The wordmark and its bloom (5.6MB each) STAY loaded. They used to be given
    // back here and queued again on the way in, but behind a duel's or a
    // replay's card art the return trip showed a menu with no logo for seconds,
    // and even queued first it was still a second: Aimer, "kaidan logo still slow
    // at appearing". The menu is the screen every trip comes back to, so 11MB
    // kept for it is well spent.
}

// Video/Image background, mode-switched by Settings -> Background. Checked every
// frame (cheap: a couple of string compares) so switching mode or picking a
// different clip/image while sitting on the menu updates live, matching how
// ScreenDuel::RenderBackground behaves in duels.
void ScreenMainMenu::RenderBackground(ImDrawList* dl, float sw, float sh, float dt) {
    // Dev: KAIDAN_DEV_CUTIN renders cut-in frames offscreen (see cutin_fx.hpp).
    if (cutin_fx::DevDumpPending()) {
        dl->AddCallback(cutin_fx::DevDumpCallback, nullptr);
        dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
    }
    if (settings::GetBackgroundMode() == settings::BackgroundMode::Image) {
        // Image mode: make sure any open video is released so it stops decoding
        // in the background while it isn't shown.
        if (bg_video_.IsOpen()) { bg_video_.Close(); bg_video_path_.clear(); }

        const char* img_path = settings::BackgroundImagePath();
        if (img_path && img_path[0]) {
            if (ImTextureID tex = textures::GetExternal(img_path))
                dl->AddImage(tex, ImVec2(0, 0), ImVec2(sw, sh));
        }
        // else: the built-in "Black" choice — the window's own black background
        // (set below in Render()) already shows through, nothing to draw.
        return;
    }

    // Video mode. Follow the Settings -> Background choice; with nothing
    // selected the menu shows its own live background.
    std::string_view want = settings::BackgroundPath();
    if (want.empty()) want = menu_bg::kLiveName;
    // The built-in "main_menu" piece is drawn live from its design (ui/menu_bg):
    // sharp at any window size, nothing to decode. It has no video file behind
    // it, so if its GPU setup failed there is simply nothing to draw.
    if (menu_bg::IsLive(want)) {
        if (bg_video_.IsOpen()) bg_video_.Close();
        if (bg_video_path_ != want) bg_video_path_ = want;
        if (menu_bg::Available()) menu_bg::Draw(dl, ImVec2(0, 0), ImVec2(sw, sh));
        return;
    }
    if (want != bg_video_path_) {                      // choice changed (or first use)
        bg_video_path_ = want;
        bg_video_.Close();
        if (!want.empty() && video::VideoPlayer::Supported()) {
            if (!bg_video_.Open(bg_video_path_))
                engine::DebugLog("[video] main menu background failed to open: %s\n", bg_video_path_.c_str());
        }
    }
    if (!bg_video_.IsOpen()) return;
    bg_video_.Update(dt);
    if (ImTextureID vtex = bg_video_.Texture())
        dl->AddImage(vtex, ImVec2(0, 0), ImVec2(sw, sh));
}

void ScreenMainMenu::Render(App& app) {
    ImGuiIO& io = ImGui::GetIO();
    float sw = io.DisplaySize.x;
    float sh = io.DisplaySize.y;

    // ── Background window ─────────────────────────────────────────────────────
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Black());
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0,0,0,0));
    ImGui::Begin("##main_bg", nullptr,
        (menu_bg::CoversWindow() ? ImGuiWindowFlags_NoBackground : 0) |
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    float center_x = sw * 0.5f;

    // ── Particles ─────────────────────────────────────────────────────────────
    double now = ImGui::GetTime();
    float  dt  = (float)(now - last_time_);
    last_time_ = now;

    // ── Background: video or image, mode-switched in Settings (drawn first →
    //    bottom layer). When nothing is shown (Black, or video unsupported/
    //    missing), the window's static black background shows through and the
    //    rest of the menu renders as before.
    RenderBackground(dl, sw, sh, dt);

    // Dev screenshots only: the background alone, to compare it with its
    // design page (menu_bg_2x.html) pixel for pixel.
    static const bool s_bg_only = std::getenv("KAIDAN_DEV_BG_ONLY") != nullptr;
    if (s_bg_only) { ImGui::End(); return; }

    particles_.Update(dt, center_x, sh * 0.5f);
    particles_.Draw(dl);

    // ── Ace card ─────────────────────────────────────────────────────────────
    // The last deck's ace stands to the right of the menu: a little life on a
    // screen that was otherwise all type. It fades up once its art is ready,
    // drifts a few points, and can be switched off in Settings > General.
    // Looked up once per visit, and again only when something could have
    // changed it: a deck saved, deleted or switched (deck_store::Revision) or
    // the Settings switch flipped. ForLastDeck reads two files, and this used to
    // re-read them every 2 seconds for as long as the menu was up.
    {
        static uint32_t s_ace = 0;
        static int      s_ace_foil = 0;
        static uint64_t s_ace_key = ~0ull;
        const bool shown = settings::AceCardShown();
        const uint64_t key = ((uint64_t)deck_store::Revision() << 1) | (shown ? 1u : 0u);
        if (g_ace_stale || key != s_ace_key) {
            g_ace_stale = false;
            s_ace_key = key;
            std::string foil_key;
            s_ace = shown ? deck_ace::ForLastDeck(&foil_key) : 0;
            s_ace_foil = foils::Find(foil_key);
            if (const char* devf = std::getenv("KAIDAN_DEV_ACE_FOIL")) s_ace_foil = foils::Find(devf);
            // Dev: KAIDAN_DEV_ACE=<passcode> shows that card for this run, without
            // touching anyone's saved ace (screenshot runs of the card).
            if (const char* dev = std::getenv("KAIDAN_DEV_ACE")) s_ace = (uint32_t)std::strtoul(dev, nullptr, 10);
        }
        const float show = ui::skin::Anim(ImGui::GetID("##menu_ace"),
                                          s_ace != 0 && settings::AceCardShown(), 1.6f);
        if (s_ace != 0 && show > 0.01f) {
            // The sleeve its back shows when it is spun: decoded off the render
            // thread now, so the first spin never waits on a file (GetUI would
            // load it synchronously, inside the frame). A no-op once it is in.
            textures::PreloadUIAsync(settings::CardBackTexture());
            const float ch = sh * 0.50f, cw = ch * (813.0f / 1185.0f);
            int tw = 0, th = 0;
            ImTextureID tex = textures::GetScaled(s_ace, (int)ch, &tw, &th);
            if (tex && tw > 0 && th > 0) {
                const float t = (float)ImGui::GetTime();
                const float a = show * textures::ArtFade(s_ace);
                const float bob = std::sin(t * 0.7f) * S(5.0f);
                const float cx = sw * 0.80f, cy = sh * 0.60f + bob;
                // ── A card turning in space ──────────────────────────────────
                // It turns about its vertical axis and leans toward the pointer
                // a little. The face is drawn as a row of thin vertical strips,
                // each placed with a true perspective divide: one big quad would
                // be mapped as two flat triangles and the art would crease along
                // the diagonal as it turned.
                const ImVec2 mp = ImGui::GetIO().MousePos;
                const bool mp_ok = ImGui::IsMousePosValid(&mp);
                float lean = mp_ok ? (mp.x - cx) / (sw * 0.5f) : 0.0f;
                if (lean < -1.0f) lean = -1.0f; else if (lean > 1.0f) lean = 1.0f;
                static float s_lean = 0.0f;
                s_lean += (lean - s_lean) * (dt * 3.0f > 1.0f ? 1.0f : dt * 3.0f);
                // Where it rests: the slow sway it always had, leaning toward
                // the pointer.
                const float rest = std::sin(t * 0.55f) * 0.46f + s_lean * 0.16f;   // radians
                const float tilt = std::sin(t * 0.41f + 1.3f) * 0.05f;             // slight nod
                const float hw = cw * 0.5f, hh = ch * 0.5f;
                const float dist = cw * 3.4f;                 // eye distance: sets how strong the perspective is
                auto projAt = [&](float c, float s, float lx, float ly) {
                    const float z = lx * s + ly * tilt * 0.6f;
                    const float k = dist / (dist + z);
                    return ImVec2(cx + lx * c * k, cy + ly * k);
                };

                // ── Turning it by hand ───────────────────────────────────────
                // s_th is the card's turn (radians, not wrapped while it moves)
                // and s_om its rate. Left alone, a pull that repeats every full
                // turn, -kPull * sin(th - rest), holds it on the swaying rest
                // angle: the idle drift, now with a little give. Grab it and drag
                // sideways to turn it — a card's width of travel is half a turn
                // — and let go while it is moving to fling it: it keeps spinning,
                // fast enough at first to carry over the pull's humps, slowed by
                // a little air, until it no longer clears them and settles with a
                // soft wobble into the nearest turn that faces you. Past a
                // quarter turn its back shows.
                constexpr float kTau = 6.2831853f, kPull = 56.0f, kFlingMax = 45.0f;
                static float s_th = 0.0f, s_om = 0.0f;
                static bool  s_live = false, s_drag = false;
                static float s_grab_mx = 0.0f, s_grab_th = 0.0f;
                constexpr int kHist = 16;                     // the last moments of a drag, for the fling
                static double s_hist_t[kHist];
                static float  s_hist_th[kHist];
                static int    s_hist_n = 0;
                if (!s_live) { s_th = rest; s_om = 0.0f; s_live = true; }
                {
                    // The hit box: this frame's card before it moves, never so
                    // narrow edge-on that it cannot be caught.
                    const float c0 = std::cos(s_th), s0 = std::sin(s_th);
                    ImVec2 lo(FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX);
                    for (int k = 0; k < 4; ++k) {
                        const ImVec2 p = projAt(c0, s0, (k & 1) ? hw : -hw, (k & 2) ? hh : -hh);
                        lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
                        hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
                    }
                    const float minw = S(48.0f);
                    if (hi.x - lo.x < minw) { const float m = (lo.x + hi.x) * 0.5f; lo.x = m - minw * 0.5f; hi.x = m + minw * 0.5f; }
                    const ImVec2 keep = ImGui::GetCursorScreenPos();
                    ImGui::SetCursorScreenPos(lo);
                    ImGui::InvisibleButton("##ace_grab", ImVec2(hi.x - lo.x, hi.y - lo.y));
                    const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
                    if (ImGui::IsItemActivated() && mp_ok) {
                        s_drag = true; s_grab_mx = mp.x; s_grab_th = s_th; s_om = 0.0f; s_hist_n = 0;
                    }
                    if (s_drag && !held) {
                        // Let go: the rate over the last tenth of a second of
                        // the drag (a hand that stopped before letting go
                        // flings nothing).
                        s_drag = false;
                        float om = 0.0f;
                        if (s_hist_n >= 2) {
                            const int last = (s_hist_n - 1) % kHist;
                            int first = last;
                            for (int back = 1; back < std::min(s_hist_n, kHist); ++back) {
                                const int i = (s_hist_n - 1 - back) % kHist;
                                if (s_hist_t[last] - s_hist_t[i] > 0.1) break;
                                first = i;
                            }
                            const double span = s_hist_t[last] - s_hist_t[first];
                            if (span > 0.012) om = (float)((s_hist_th[last] - s_hist_th[first]) / span);
                        }
                        s_om = std::max(-kFlingMax, std::min(kFlingMax, om));
                    }
                    if (hot || held) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::SetCursorScreenPos(keep);
                }
                if (s_drag) {
                    if (mp_ok) s_th = s_grab_th + (mp.x - s_grab_mx) * (3.14159265f / cw);
                    const int i = s_hist_n % kHist;
                    s_hist_t[i] = ImGui::GetTime(); s_hist_th[i] = s_th; ++s_hist_n;
                } else {
                    // Small fixed steps: a fast spin and a stiff pull are both
                    // fine at 240 Hz, and the motion is the same at any frame rate.
                    float rem = dt > 0.1f ? 0.1f : dt;
                    while (rem > 1e-6f) {
                        const float h = rem > (1.0f / 240.0f) ? (1.0f / 240.0f) : rem;
                        rem -= h;
                        const float w = std::fabs(s_om);
                        float fast = (w - 4.0f) / 10.0f;      // 0 when slow .. 1 when spinning
                        fast = fast < 0.0f ? 0.0f : (fast > 1.0f ? 1.0f : fast);
                        fast = fast * fast * (3.0f - 2.0f * fast);
                        const float drag = 0.8f + 3.6f * (1.0f - fast);   // light while it spins, firm as it settles
                        const float acc = -kPull * std::sin(s_th - rest) - drag * s_om - 0.012f * s_om * w;
                        s_om += acc * h;
                        s_th += s_om * h;
                    }
                    // Whole turns are invisible (everything uses sin/cos), so
                    // keep the number small.
                    s_th -= kTau * std::floor((s_th - rest) / kTau + 0.5f);
                }
                const float cs = std::cos(s_th), sn = std::sin(s_th);
                const float ang = std::atan2(sn, cs);        // -pi..pi: 0 is facing you
                const bool  back = cs < 0.0f;
                // It has a thickness: turning, its side comes round; and its foot always shows a little.
                const float thick = cw * 0.0165f, away = -thick * sn * (back ? -1.0f : 1.0f);
                auto proj = [&](float lx, float ly) { ImVec2 p = projAt(cs, sn, lx, ly); p.x -= away * 0.5f; return p; };
                // Everything soft below is one shared-vertex mesh with a colour
                // per vertex, so the GPU blends smoothly between them. Separate
                // filled shapes (stacked rectangles, a grid of little quads)
                // show their own edges: hard steps in a glow, and a visible
                // checkerboard where each cell's antialiased rim overlaps the
                // next.
                auto gridMesh = [&](const float* xs, int nx, const float* ys, int ny,
                                    auto&& pos, auto&& col) {
                    const ImVec2 uvw = ImGui::GetFontTexUvWhitePixel();
                    dl->PrimReserve((nx - 1) * (ny - 1) * 6, nx * ny);
                    const unsigned int vb = dl->_VtxCurrentIdx;   // after PrimReserve (see the duel's aura mesh)
                    for (int j = 0; j < ny; ++j)
                        for (int i = 0; i < nx; ++i)
                            dl->PrimWriteVtx(pos(xs[i], ys[j]), uvw, col(xs[i], ys[j]));
                    for (int j = 0; j < ny - 1; ++j)
                        for (int i = 0; i < nx - 1; ++i) {
                            const unsigned int p = vb + (unsigned int)(j * nx + i);
                            const unsigned int q = p + 1u, r = p + (unsigned int)nx + 1u, s = p + (unsigned int)nx;
                            dl->PrimWriteIdx((ImDrawIdx)p); dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)r);
                            dl->PrimWriteIdx((ImDrawIdx)p); dl->PrimWriteIdx((ImDrawIdx)r); dl->PrimWriteIdx((ImDrawIdx)s);
                        }
                };
                // Grid lines for a rectangle of half-size `half` with a soft
                // margin `feather` around it: fine steps through the margin,
                // where the colour changes, and coarse ones across the middle.
                constexpr int kFeatherSteps = 10, kInnerSteps = 4;
                constexpr int kAxisPts = 2 * kFeatherSteps + kInnerSteps + 1;
                auto softAxis = [&](float half, float feather, float* out) {
                    int n = 0;
                    for (int i = 0; i < kFeatherSteps; ++i)
                        out[n++] = -half - feather + feather * (float)i / (float)kFeatherSteps;
                    for (int i = 0; i < kInnerSteps; ++i)
                        out[n++] = -half + 2.0f * half * (float)i / (float)kInnerSteps;
                    for (int i = 0; i <= kFeatherSteps; ++i)
                        out[n++] = half + feather * (float)i / (float)kFeatherSteps;
                };
                // 1 inside the rectangle, easing to 0 at the edge of the margin
                // (rounded at the corners, since it is a distance).
                auto softFall = [](float x, float y, float half_x, float half_y, float feather) {
                    const float dx = std::fabs(x) - half_x > 0.0f ? std::fabs(x) - half_x : 0.0f;
                    const float dy = std::fabs(y) - half_y > 0.0f ? std::fabs(y) - half_y : 0.0f;
                    float f = 1.0f - std::sqrt(dx * dx + dy * dy) / feather;
                    if (f <= 0.0f) return 0.0f;
                    return f * f * (3.0f - 2.0f * f);
                };
                // Light pool behind it, laid out in the card's own plane and
                // projected with it, so it turns, narrows and leans exactly as
                // the card does. It used to be a flat screen rectangle that only
                // narrowed with the turn: the card's far edge (smaller, in
                // perspective) drew in past it and left a plain panel of light
                // standing behind the card. Only its soft margin ever shows (the
                // card covers the middle), wide and faint, falling off as a
                // cube, so it reads as warmth around the card rather than a rim.
                {
                    const float gf = S(88.0f);
                    float xs[kAxisPts], ys[kAxisPts];
                    softAxis(hw, gf, xs);
                    softAxis(hh, gf, ys);
                    gridMesh(xs, kAxisPts, ys, kAxisPts,
                             [&](float x, float y) { return proj(x, y); },
                             [&](float x, float y) {
                                 const float f = softFall(x, y, hw, hh, gf);
                                 return theme::U32(theme::HEX_CRIMSON, 0.075f * a * f * f * f);
                             });
                }
                // A soft shadow that narrows as it turns.
                {
                    const ImVec2 o(S(7.0f) + sn * S(10.0f), S(11.0f));
                    const float sf = S(16.0f), shx = hw - sf * 0.35f, shy = hh - sf * 0.35f;
                    float xs[kAxisPts], ys[kAxisPts];
                    softAxis(shx, sf, xs);
                    softAxis(shy, sf, ys);
                    gridMesh(xs, kAxisPts, ys, kAxisPts,
                             [&](float x, float y) { const ImVec2 p = proj(x, y); return ImVec2(p.x + o.x, p.y + o.y); },
                             [&](float x, float y) {
                                 return IM_COL32(0, 0, 0, (int)(120.0f * a * softFall(x, y, shx, shy, sf)));
                             });
                }
                {
                    const ImVec2 q[4] = { proj(-hw, -hh), proj(hw, -hh), proj(hw, hh), proj(-hw, hh) };
                    const int sv = (int)(255.0f * (1.0f - 0.10f * std::fabs(sn)));
                    ui::CardEdge(dl, q, ImVec2(away, thick * 0.36f), IM_COL32(sv, sv, sv, (int)(245 * a)));
                }
                // The face — or, past a quarter turn, the sleeve the duel uses
                // for card backs (read left to right from behind, so its u runs
                // the other way). The side turning away darkens slightly.
                ImTextureID side = tex;
                if (back) {
                    int bw = 0, bh = 0;
                    const ImTextureID bt = textures::GetUICrisp(settings::CardBackTexture(), ch, &bw, &bh);
                    if (bt && bw > 0 && bh > 0) side = bt;
                }
                auto su = [&](float u) { return back ? 1.0f - u : u; };
                const int   kStrips = 28;
                const float shade = 1.0f - 0.22f * std::fabs(sn);
                const int   sv = (int)(255.0f * shade * ((back && side == tex) ? 0.35f : 1.0f));
                const ImU32 face = IM_COL32(sv, sv, sv, (int)(245 * a));
                for (int si = 0; si < kStrips; ++si) {
                    const float u0 = (float)si / (float)kStrips, u1 = (float)(si + 1) / (float)kStrips;
                    const float x0 = -hw + cw * u0, x1 = -hw + cw * u1;
                    dl->AddImageQuad(side, proj(x0, -hh), proj(x1, -hh), proj(x1, hh), proj(x0, hh),
                                     ImVec2(su(u0), 0.0f), ImVec2(su(u1), 0.0f), ImVec2(su(u1), 1.0f), ImVec2(su(u0), 1.0f), face);
                }
                // The foil the deck gave this copy, on the face only, laid strip
                // for strip over it so it turns with the card.
                if (s_ace_foil > 0 && !back) {
                    for (int si = 0; si < kStrips; ++si) {
                        const float u0 = (float)si / (float)kStrips, u1 = (float)(si + 1) / (float)kStrips;
                        const float x0 = -hw + cw * u0, x1 = -hw + cw * u1;
                        foils::DrawQuad(dl, s_ace_foil, proj(x0, -hh), proj(x1, -hh), proj(x1, hh), proj(x0, hh),
                                        ImVec2(u0, 0.0f), ImVec2(u1, 0.0f), ImVec2(u1, 1.0f), ImVec2(u0, 1.0f),
                                        a, ch);
                    }
                }
                // ── Smooth edge ──────────────────────────────────────────────
                // Image quads have no antialiasing, so a turned card's outline
                // is a pixel staircase. A thin rim of the card's own edge pixels
                // around it, fading to nothing over about a pixel, smooths it
                // the way ImGui smooths its filled shapes.
                {
                    constexpr int kRim = 2 * (kStrips + 1);
                    ImVec2 rp[kRim], ruv[kRim];
                    for (int i = 0; i <= kStrips; ++i) {        // along the top, then back along the bottom
                        const float u = (float)i / (float)kStrips;
                        rp[i] = proj(-hw + cw * u, -hh);
                        ruv[i] = ImVec2(su(u), 0.0f);
                        rp[kRim - 1 - i] = proj(-hw + cw * u, hh);
                        ruv[kRim - 1 - i] = ImVec2(su(u), 1.0f);
                    }
                    const ImVec2 c0 = proj(0.0f, 0.0f);
                    ImVec2 sn_[kRim];                               // each side's outward normal
                    for (int i = 0; i < kRim; ++i) {
                        const ImVec2 p = rp[i], q = rp[(i + 1) % kRim];
                        float nx = q.y - p.y, ny = p.x - q.x;
                        const float l = std::sqrt(nx * nx + ny * ny);
                        if (l > 1e-5f) { nx /= l; ny /= l; } else { nx = 0.0f; ny = 0.0f; }
                        if (nx * ((p.x + q.x) * 0.5f - c0.x) + ny * ((p.y + q.y) * 0.5f - c0.y) < 0.0f) { nx = -nx; ny = -ny; }
                        sn_[i] = ImVec2(nx, ny);
                    }
                    const float rimw = 1.25f;                       // real pixels, not scaled: it is antialiasing
                    const ImU32 clear = face & ~IM_COL32_A_MASK;
                    dl->PushTexture(side);
                    dl->PrimReserve(kRim * 6, kRim * 2);
                    const unsigned int vb = dl->_VtxCurrentIdx;
                    for (int i = 0; i < kRim; ++i) {
                        const ImVec2 n0 = sn_[(i + kRim - 1) % kRim], n1 = sn_[i];
                        float mx = (n0.x + n1.x) * 0.5f, my = (n0.y + n1.y) * 0.5f;
                        const float d2 = mx * mx + my * my;
                        if (d2 > 1e-6f) { float k = 1.0f / d2; if (k > 4.0f) k = 4.0f; mx *= k; my *= k; }
                        dl->PrimWriteVtx(rp[i], ruv[i], face);
                        dl->PrimWriteVtx(ImVec2(rp[i].x + mx * rimw, rp[i].y + my * rimw), ruv[i], clear);
                    }
                    for (int i = 0; i < kRim; ++i) {
                        const unsigned int a0 = vb + (unsigned int)(i * 2), a1 = vb + (unsigned int)(((i + 1) % kRim) * 2);
                        dl->PrimWriteIdx((ImDrawIdx)a0); dl->PrimWriteIdx((ImDrawIdx)a1); dl->PrimWriteIdx((ImDrawIdx)(a1 + 1));
                        dl->PrimWriteIdx((ImDrawIdx)a0); dl->PrimWriteIdx((ImDrawIdx)(a1 + 1)); dl->PrimWriteIdx((ImDrawIdx)(a0 + 1));
                    }
                    dl->PopTexture();
                }
                // ── Foil ─────────────────────────────────────────────────────
                // Two layers laid over the face on a fine mesh that follows the
                // same projection: a faint rainbow whose hue runs diagonally and
                // shifts as the card turns (the holographic film), and a narrow
                // bright glint that sweeps across at the moment the face passes
                // square-on to the light. Both are driven by the ANGLE, so the
                // shine belongs to the motion rather than playing on a timer.
                // Colours are worked out per vertex and blended between them,
                // so neither has any edges of its own. The face's only: it
                // fades out as the card comes edge-on, before the back shows.
                const float foil = cs <= 0.0f ? 0.0f : (cs >= 0.3f ? 1.0f : cs / 0.3f);
                if (foil > 0.0f) {
                    constexpr int kU = 40, kV = 56;
                    float us[kU + 1], vs[kV + 1];
                    for (int i = 0; i <= kU; ++i) us[i] = (float)i / (float)kU;
                    for (int i = 0; i <= kV; ++i) vs[i] = (float)i / (float)kV;
                    const float glint_c = 0.5f - ang * 1.55f;            // glint position along the diagonal
                    auto clamp01 = [](float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); };
                    gridMesh(us, kU + 1, vs, kV + 1,
                             [&](float u, float v) { return proj(-hw + cw * u, -hh + ch * v); },
                             [&](float u, float v) {
                                 const float d = u * 0.72f + v * 0.42f;      // diagonal coordinate
                                 // rainbow film: soft bands, stronger toward the turning edge
                                 const float band = 0.5f + 0.5f * std::sin((d * 2.6f + ang * 2.2f + t * 0.05f) * 6.2831853f);
                                 const float film = 0.085f * band * band * (0.55f + 0.45f * std::fabs(sn) * 2.0f);
                                 // glint: a soft gaussian across the diagonal
                                 const float gd = (d - glint_c) / 0.085f;
                                 const float gl = std::exp(-gd * gd) * 0.44f;
                                 float h = d * 1.4f + ang * 0.8f;
                                 h -= std::floor(h);
                                 const float hr = 155.0f + 100.0f * clamp01(std::fabs(h * 6.0f - 3.0f) - 1.0f);
                                 const float hg = 155.0f + 100.0f * clamp01(2.0f - std::fabs(h * 6.0f - 2.0f));
                                 const float hb = 155.0f + 100.0f * clamp01(2.0f - std::fabs(h * 6.0f - 4.0f));
                                 const float w = gl / (film + gl + 1e-6f);   // how much of the light is the glint
                                 float al = (film + gl) * a * foil;
                                 if (al > 0.6f) al = 0.6f;
                                 return IM_COL32((int)(hr + (255.0f - hr) * w), (int)(hg + (250.0f - hg) * w),
                                                 (int)(hb + (236.0f - hb) * w), (int)(255.0f * al));
                             });
                }
                // A hair of light along the edge that is nearest the viewer,
                // whichever side is showing.
                {
                    const float ex = (sn < 0.0f) ? hw : -hw;
                    dl->AddLine(proj(ex, -hh), proj(ex, hh),
                                IM_COL32(255, 244, 220, (int)(150.0f * std::fabs(sn) * a)), S(1.5f));
                }
            }
        }
    }

    // ── Corner marks ──────────────────────────────────────────────────────────
    float cm = S(20.0f), cs = S(20.0f);
    ImU32 cc = theme::U32(theme::HEX_ASH);
    dl->AddLine(ImVec2(cm, cm), ImVec2(cm+cs, cm), cc, 1.0f);
    dl->AddLine(ImVec2(cm, cm), ImVec2(cm, cm+cs), cc, 1.0f);
    dl->AddLine(ImVec2(sw-cm, cm), ImVec2(sw-cm-cs, cm), cc, 1.0f);
    dl->AddLine(ImVec2(sw-cm, cm), ImVec2(sw-cm, cm+cs), cc, 1.0f);
    dl->AddLine(ImVec2(cm, sh-cm), ImVec2(cm+cs, sh-cm), cc, 1.0f);
    dl->AddLine(ImVec2(cm, sh-cm), ImVec2(cm, sh-cm-cs), cc, 1.0f);
    dl->AddLine(ImVec2(sw-cm, sh-cm), ImVec2(sw-cm-cs, sh-cm), cc, 1.0f);
    dl->AddLine(ImVec2(sw-cm, sh-cm), ImVec2(sw-cm, sh-cm-cs), cc, 1.0f);

    // ── Vertical layout anchored on the window's vertical centre ──────────────
    // We build the logo+menu as one block and centre it around sh*0.5.
    // Font sizes are real on-screen pixels, scaled with the window like every
    // other dimension on this screen. They double as the block's line heights
    // below, which they can only do honestly now that they are the size the text
    // is genuinely drawn at.
    float disp_sz = fonts::Display ? S(64.0f) : ImGui::GetFontSize();
    float cap_sz  = fonts::Caption ? S(13.0f) : ImGui::GetFontSize();

    // ── Logo artwork ─────────────────────────────────────────────────────────
    // assets/ui/logo.png carries PROJECT, KAIDAN and the crimson divider as a
    // single wordmark, so it stands in for the entire text logo that used to be
    // drawn here. The art is deliberately padded with transparent margin on all
    // four sides to give its bloom somewhere to fall off without clipping, which
    // means the TEXTURE is noticeably larger than the mark you actually see.
    // These two fractions are how much of it the ink covers (measured off the
    // asset, symmetric on both axes) and they're what lets the layout size
    // itself to the visible wordmark instead of to the invisible padding.
    constexpr float kLogoInkW = 0.87939f;
    constexpr float kLogoInkH = 0.65309f;

    // The mark is NOT symmetric about the middle of its own texture. The crimson
    // divider is what the eye reads as its centre — and it's what PROJECT is
    // aligned to — but DAN is a wider word than KAI, so the divider sits left of
    // the artwork's bounding box centre. Centring the texture is therefore
    // centred to a ruler and visibly off-centre to a person, which is exactly how
    // it looked. So the logo hangs off this axis instead: the fraction of the
    // texture width where the divider lands, measured off the asset.
    constexpr float kLogoAxisX   = 0.45801f;
    // Widest half of the mark measured from that axis, as a fraction of the ink
    // width (the DAN side). Once we're centring on the axis rather than the box,
    // this half — not the full width — is what decides whether the logo fits, so
    // it's what the fit clamps below are written against.
    constexpr float kLogoHalfMax = 0.54747f;

    int lgw = 0, lgh = 0;
    ImTextureID logo_tex  = textures::GetUI("logo", &lgw, &lgh);
    ImTextureID logo_glow = 0;
    if (logo_tex) logo_glow = textures::GetUI("logo_glow");

    // Aspect of the visible wordmark. Derived from the texture rather than
    // hard-coded so a re-export at a different resolution still lays out right;
    // the constant is only the fallback for the frame-zero / missing-file case.
    // Latched, not just measured. The aspect drives ink_h, which drives the whole
    // page's height and vertical centring — so if it changes between the frame
    // the layout reserves the logo's space and the frame the texture arrives,
    // everything below moves. That is exactly what a return to this screen does
    // now that OnExit releases the wordmark: two or three frames with lgw/lgh at
    // zero, then the real numbers. Remembering the measured value across the gap
    // makes the reserved space and the drawn space the same size. File-static
    // because there is one menu and one logo for the life of the process.
    static float s_ink_aspect = 3.8762f;          // fallback until first measured
    if (lgw > 0 && lgh > 0)
        s_ink_aspect = ((float)lgw * kLogoInkW) / ((float)lgh * kLogoInkH);
    float ink_aspect = s_ink_aspect;

    // Nominal size, then two independent fit clamps.
    //
    // Down 10% this round. Note that BOTH clamps below moved by the same 10% as
    // well, and that is not decoration: on a wide-and-short window the height
    // clamp is what actually decides the size, and on a narrow one the width
    // clamp is. Trimming only the nominal value would have shrunk the mark on a
    // full-screen 16:9 monitor and left it exactly as large as before on every
    // window shape where a clamp was binding. All three move together so the
    // logo is 10% smaller at every window size, not just the common one.
    //
    // Centring is unaffected and needs no adjustment: the mark hangs off its
    // crimson divider via kLogoAxisX below, which is a FRACTION of the width, so
    // the divider stays on the screen's centre line at any size.
    float ink_w = S(345.6f);                     // was S(384)
    // Both clamps earn their place, and neither is redundant with S(). S() is
    // derived from window HEIGHT alone (1440px reference, floored at 0.75x and
    // capped at 2.2x), which means two things: dragging a window NARROWER without
    // changing its height doesn't shrink the mark at all, and once the window is
    // short enough to hit the 0.75 floor the mark stops shrinking while the window
    // keeps going. The width clamp covers the first case, the height clamp covers
    // the second. Between the two, the mark now tracks the window on both axes
    // instead of only one. Note the width clamp is written against the axis half
    // rather than the full width: with the logo hung off its divider, the DAN side
    // is the edge that runs out of room first. The 0.26 keeps the same effective
    // headroom the old full-width 0.48 clamp gave (0.48 x 0.547 ~= 0.26).
    float half_room = sw * 0.234f;               // was 0.26 — the same -10%
    if (ink_w * kLogoHalfMax > half_room) ink_w = half_room / kLogoHalfMax;
    float ink_h = ink_w / ink_aspect;
    if (ink_h > sh * 0.198f) { ink_h = sh * 0.198f; ink_w = ink_h * ink_aspect; }  // was 0.22

    // How far the whole block rides above dead centre once the artwork is in.
    // Shrinking the logo shortens the block, and a centred block that gets
    // shorter actually settles DOWNWARD — so without this, a smaller logo would
    // sit lower than the big one did. Concretely: this round takes ~50px (at the
    // reference scale) off the artwork's height, half of which pushes the block
    // down, so the first ~25px of this value is spent just holding station and
    // only the rest is an actual lift. Sized to cover both, then lift a little
    // further. The menu's spacing relative to the mark is untouched either way.
    //
    // Left alone this round even though the logo shrank again, because the two
    // changes very nearly cancel: the mark lost ~10 units of height (which would
    // settle the block ~5 down) while the menu gained ~21 (which lifts it ~10).
    // Net is about 5 units of lift at the reference scale — a couple of pixels
    // in practice, and in the direction the screen has been moving anyway. Not
    // worth spending a constant on.
    // 54, down from 68.
    //
    // The block is centred on the screen and then LIFTED by this much, so its
    // height and this constant are a pair. Adding "Card Editor" grew the menu by
    // one row — half of which (about S(31)) came straight off the top, because a
    // taller block centred on the same line starts higher. The lift is trimmed by
    // S(14) to give back roughly half of that: enough to sit right again without
    // undoing the deliberate lift that keeps the wordmark clear of centre.
    //
    // Kept as one constant rather than as a fudge added to block_top below, so
    // there remains exactly one number that decides how high this page rides.
    //
    // "Replays" made it six rows, and the same half-a-row came off the top
    // again, so the lift gives back another S(14): 54 -> 40. In S() units the
    // window is 720 tall and the block is now about 550, which leaves it
    // starting ~45 down and ending ~595 — clear of the footer line at 680.
    const float kLogoRise = S(40.0f);

    // Block metrics (all scaled). _h values are on-screen heights.
    float eyebrow_h  = cap_sz;
    float gap1       = S(20.0f);
    float title_h    = disp_sz;
    float gap2       = S(16.0f);
    float sub_h      = cap_sz;
    float gap3       = S(26.0f);            // to gold rule
    float rule_gap   = S(28.0f);            // rule to first menu item
    // Row pitch, grown in lockstep with the button height inside MenuButton
    // (S(48) -> S(52.8) -> S(58.08)). These two numbers are a pair: the difference
    // between them IS the gap between options, so moving one without the other
    // either opens a gutter or, worse, lets a taller button run under the
    // separator of the row below it. Both are now the original x1.21.
    float item_step  = S(62.92f);           // originally S(52)
    float menu_h     = item_step * (float)kMenuItems;

    // Head of the block: the artwork's visible height when we have it, otherwise
    // the old PROJECT + gap + KAIDAN stack. Everything below (subtitle, rule,
    // menu) keys off this, so the whole page re-centres itself either way and a
    // missing logo.png degrades to exactly the previous screen.
    // LAYOUT asks a different question from DRAWING. Drawing asks "do I have the
    // texture" (logo_tex); layout asks "is this page the image layout or the text
    // layout", and while the wordmark is warming up after a return to this screen
    // the answer is still the image one. Keying the geometry off logo_tex alone
    // meant the two or three pending frames laid the page out for the TEXT stack
    // — a different height, and without kLogoRise — so everything below jumped by
    // ~100px on the frame the texture landed. The draw site below reserves the
    // image's space for exactly this reason; these terms have to agree with it.
    const bool logo_space = (logo_tex != 0) || textures::UiLoading("logo");

    float head_h = logo_space ? ink_h : (eyebrow_h + gap1 + title_h);

    float block_h = head_h + gap2 + sub_h + gap3 + rule_gap + menu_h;
    float block_top = (sh - block_h) * 0.5f - (logo_space ? kLogoRise : 0.0f);
    // S() stops shrinking below a 540-tall window while the window keeps going,
    // and six rows are a taller block than five: never let the lift push the
    // wordmark off the top edge there.
    if (block_top < S(8.0f)) block_top = S(8.0f);

    // ── Side ornaments (vertically centred on the logo) ───────────────────────
    // These are flanking decoration, and flanking decoration only works if there
    // is a flank to put it in. Every dimension here comes from S(), which tracks
    // window HEIGHT only — so dragging a window narrower used to shrink the space
    // beside the logo without shrinking anything placed in it, and the captions
    // walked into the wordmark and then off the screen. So the room is measured
    // and the ornament is fitted to it, in three stages.
    //
    // Stage 1: where the ornament may start. It has to clear the logo, and the
    // logo is asymmetric about its own axis, so the WIDER half sets the clearance
    // for both sides — the pair stays symmetric, which is the point of a pair.
    float logo_half_r = logo_space ? ink_w * kLogoHalfMax          : S(150.0f);
    float logo_half_l = logo_space ? ink_w * (1.0f - kLogoHalfMax) : S(150.0f);
    float logo_half   = (logo_half_r > logo_half_l) ? logo_half_r : logo_half_l;
    float min_offset  = logo_half + S(34.0f);

    // Stage 2: how much width the ornament needs — the longest caption or the
    // longest hairline, whichever actually reaches further.
    float orn_txt_l = OrnTextWidth(kOrnLeft);
    float orn_txt_r = OrnTextWidth(kOrnRight);
    float orn_need  = (orn_txt_l > orn_txt_r) ? orn_txt_l : orn_txt_r;
    if (orn_need < S(160.0f)) orn_need = S(160.0f);

    // Stage 3: reconcile the two against the half-window that exists. The
    // discretionary part of the offset is spent first — sliding the ornament in
    // toward the logo costs nothing while there is still slack — and only once
    // it is down to the minimum clearance does the ornament itself shrink.
    float room        = sw * 0.5f - S(24.0f);
    float side_offset = S(300.0f);
    if (side_offset < min_offset) side_offset = min_offset;
    float orn_fit = 1.0f;
    if (side_offset + orn_need > room) {
        side_offset = room - orn_need;
        if (side_offset < min_offset) side_offset = min_offset;
        if (side_offset + orn_need > room)
            orn_fit = (room - side_offset) / orn_need;
    }

    float side_y = block_top + (logo_space ? ink_h * 0.60f
                                           : eyebrow_h + gap1 + title_h * 0.4f);
    // Below roughly two-thirds the ornament is unreadable filigree competing with
    // the logo for a space neither can have. Dropping it is the honest outcome —
    // a window that narrow has no flank, and squeezing illegible text into one is
    // worse than the clean, uncluttered mark you get without it.
    if (orn_fit >= 0.62f) {
        SideOrnament(dl, center_x - side_offset, side_y, false, orn_fit);
        SideOrnament(dl, center_x + side_offset, side_y, true,  orn_fit);
    }

    // ── Logo ──────────────────────────────────────────────────────────────────
    float y = block_top;

    if (logo_tex) {
        // Padded texture rect back-derived from the ink rect, so the wordmark
        // lands exactly where the layout budgeted for it and the bloom margin
        // spills outside without pushing anything around. Horizontally the rect
        // is placed by its ink AXIS, not its middle, which is what puts the
        // crimson divider — and the PROJECT above it — on the screen's centre
        // line, in step with the subtitle, the gold rule and the menu below.
        // Vertically the padding IS symmetric, so a plain half-difference works.
        float tex_w = ink_w / kLogoInkW;
        float tex_h = ink_h / kLogoInkH;
        ImVec2 tmin(center_x - tex_w * kLogoAxisX, y - (tex_h - ink_h) * 0.5f);
        ImVec2 tmax(tmin.x + tex_w, tmin.y + tex_h);

        // Drawn from a copy shrunk ONCE to about this size, not from the
        // 2048px file. Textures here have no mip chain, so the GPU shrinking
        // the full image 2-4x itself reads only four source texels per screen
        // pixel and skips the rest: that is what left the wordmark's diagonals
        // and curves stair-stepped. GetUICrisp weighs every source texel
        // into the copy (one for each size, built off the render thread) and
        // hands back the full image until it is ready, or when the logo is
        // drawn near full size and no copy is needed.
        if (ImTextureID t = textures::GetUICrisp("logo", tex_h)) logo_tex = t;
        if (logo_glow)
            if (ImTextureID t = textures::GetUICrisp("logo_glow", tex_h)) logo_glow = t;

        if (logo_glow) {
            // The bloom is split in two on purpose. The art bakes in only a
            // restrained halo — enough that a missing glow file still looks lit
            // rather than bare — and the rest arrives here, where it can be
            // retuned without re-exporting anything.
            //
            // There used to be a second, wider pass here (the same glow blown up
            // 12% and run faint) meant to extend the falloff. Between that and
            // the very wide gaussians the glow texture used to carry, the haze
            // reached far enough past the letters that it stopped reading as
            // light coming off them and started reading as a cast shadow behind
            // them — a soft rectangle, because that's the shape a big enough blur
            // makes of any wordmark. Both are gone: the reach now lives entirely
            // in the texture's own falloff, which is tight enough to stay
            // attached to the glyphs.
            float pulse = 0.55f + 0.10f * (float)std::sin(now * 1.4);
            dl->AddImage(logo_glow, tmin, tmax, ImVec2(0, 0), ImVec2(1, 1),
                         theme::U32(theme::HEX_WHITE, pulse));
        }
        dl->AddImage(logo_tex, tmin, tmax);
        y += ink_h;
    } else if (logo_space) {
        // Warm-up, not a missing file. OnExit gives the wordmark back and
        // OnEnter queues it again, so there are a couple of frames on every
        // return to this screen where GetUI has nothing to hand over yet.
        // Falling through to the text logo here would flash it — and shift
        // everything below, because the two layouts are different heights.
        // Reserve the image's space and draw nothing for those frames.
        y += ink_h;
    } else {
        // ── Fallback: the original text-drawn logo ───────────────────────────
        // "PROJECT"
        CenterText(dl, fonts::Caption, cap_sz, center_x, y,
                   theme::U32(theme::HEX_CRIMSON), "PROJECT", S(4.0f));
        y += eyebrow_h + gap1;

        // "KAIDAN"
        ImFont* disp = fonts::Display ? fonts::Display : ImGui::GetFont();
        CenterText(dl, disp, disp_sz, center_x + S(1), y + S(1),
                   theme::U32(theme::HEX_CRIMSON, 0.15f), "KAIDAN", S(6.0f));
        CenterText(dl, disp, disp_sz, center_x, y,
                   theme::U32(theme::HEX_WHITE), "KAIDAN", S(6.0f));

        // crimson slash
        dl->AddLine(ImVec2(center_x, y - S(6)),
                    ImVec2(center_x, y + title_h + S(6)),
                    theme::U32(theme::HEX_CRIMSON), S(2.0f));
        y += title_h;
    }
    y += gap2;

    // subtitle
    // "Simulator" earns its place: this is a client for playing the game, not the
    // game itself, and the longer line says so on the title screen instead of
    // leaving it to be inferred. CenterText measures the string it is given, so
    // the extra word re-centres itself; the only thing to watch is width on a very
    // narrow window, which cap_sz already tracks because it is height-derived.
    CenterText(dl, fonts::Caption, cap_sz, center_x, y,
               theme::U32(theme::HEX_GOLD), "Trading Card Game Simulator", S(6.0f));
    y += sub_h + gap3;

    // gold rule — capped so it can't outgrow the window on a tall, narrow one,
    // where S() keeps handing out height-derived width that isn't there.
    float rule_hw = S(120.0f);
    if (rule_hw > sw * 0.42f) rule_hw = sw * 0.42f;
    dl->AddLine(ImVec2(center_x - rule_hw, y), ImVec2(center_x + rule_hw, y),
                theme::U32(theme::HEX_GOLD, 0.5f), 1.0f);
    y += rule_gap;

    // ── Menu buttons ──────────────────────────────────────────────────────────
    // Same height-only-scaling trap as the rule above: capped against the window
    // width so the buttons stay on screen when it's dragged narrow.
    float menu_w = S(387.2f);               // originally S(320) — the same x1.21, sideways
    if (menu_w > sw * 0.86f) menu_w = sw * 0.86f;
    float menu_x = center_x - menu_w * 0.5f;
    float menu_top = y;

    // `editor` marks the one option that does not navigate anywhere: the Card
    // Editor opens in its own OS window and the menu stays where it is. Modelled
    // as a third kind rather than as a Screen, because it is not a screen — there
    // is nothing for GoTo to switch to.
    // `replays` is the other one that stays on this screen: it opens the Replays
    // window over the menu.
    struct Item { const char* label; bool quit; bool editor; bool replays; Screen target; };
    Item items[kMenuItems] = {
        { "Multiplayer", false, false, false, Screen::Multiplayer },
        { "LAN",         false, false, false, Screen::LAN },
        { "Deck Edit",   false, false, false, Screen::DeckEditor },
        { "Card Editor", false, true,  false, Screen::MainMenu },
        { "Replays",     false, false, true,  Screen::MainMenu },
        { "Quit Game",   true,  false, false, Screen::MainMenu },
    };

    for (int i = 0; i < kMenuItems; ++i) {
        ImGui::SetCursorScreenPos(ImVec2(menu_x, menu_top + i * item_step));
        bool hov; float bx, by;
        bool clicked = MenuButton(items[i].label, items[i].quit, menu_w, hov, bx, by);

        // Hover ENTER edge only — the frame the cursor first lands on an option.
        // Deliberately not "while hovered": that would retrigger the swipe every
        // frame at 60+ Hz, which SDL_mixer would happily oblige by stacking one
        // 58ms chunk on top of another across all 16 channels. The edge is also
        // exactly what the particle burst already keys off, so the sound and the
        // spark are the same event by construction and can never drift apart.
        if (hov && !s_was_hov[i]) {
            particles_.Sparks(bx, by, S(43.56f) * 0.5f, S(1.0f));
            sfx::Play(sfx::Id::UiHover);
        }
        s_was_hov[i] = hov;

        if (clicked) {
            // Played before the branch, so Quit (which only opens a dialog) and
            // the three navigating options all sound identical on press. The
            // click chunk carries a ~1.5s reverb tail; SDL_mixer keeps playing it
            // on its own channel after we leave the screen, so it rides over the
            // transition into Deck Edit rather than being cut off by it.
            sfx::Play(sfx::Id::UiClick);
            if (items[i].quit)        quit_dialog_ = true;
            else if (items[i].editor)  editor_window::Toggle();   // same as F4
            else if (items[i].replays) OpenReplays();
            else                      app.GoToFaded(items[i].target);
        }
    }

    // ── Version tag ───────────────────────────────────────────────────────────
    // One long letter-spaced line sized purely off window height, so on a narrow
    // window it was the first thing to run off BOTH edges at once. Measured, and
    // scaled down only if it doesn't fit. CalcTextSizeA advances scale linearly
    // with the requested size, so scaling the size and the letter spacing by the
    // same ratio lands the result exactly on the available width rather than
    // merely near it — no iteration, no guessing.
    const char* vtxt  = "KAIDAN ENGINE   |   v" KAIDAN_VER_STR "   |   " KAIDAN_STAGE;
    float       v_sz  = cap_sz;
    float       v_sp  = S(2.0f);
    float       v_room = sw - S(48.0f);
    float       v_w   = SpacedTextWidth(fonts::Caption, v_sz, vtxt, v_sp);
    if (v_w > v_room && v_w > 0.0f) {
        float k = v_room / v_w;
        v_sz *= k;
        v_sp *= k;
    }
    // Footer, lifted to match the side ornaments: same thin caption face, same
    // near-black behind it, same reason.
    CenterText(dl, fonts::Caption, v_sz, center_x, sh - S(40.0f),
               theme::U32(theme::HEX_MIST_LIT), vtxt, v_sp);

    // ── Update notice ─────────────────────────────────────────────────────────
    // Bottom-right, only when there is something to do: an update to download,
    // one downloading, one ready to apply, or one too far ahead to patch.
    {
        const updater::Status us = updater::State();
        const bool show = us.phase == updater::Phase::Available ||
                          us.phase == updater::Phase::Downloading ||
                          us.phase == updater::Phase::Ready ||
                          us.phase == updater::Phase::NeedsInstaller;
        if (show) {
            const float pw = S(300.0f), ph = S(92.0f);
            const ImVec2 p0(sw - pw - S(24.0f), sh - ph - S(64.0f));
            const ImVec2 p1(p0.x + pw, p0.y + ph);
            dl->AddRectFilled(p0, p1, theme::U32(theme::HEX_BLACK, 0.72f), S(6.0f));
            dl->AddRect(p0, p1, theme::U32(theme::HEX_DP_GOLD, 0.55f), S(6.0f), 0, S(1.2f));
            // A card sync still running holds the update back: the restart
            // would cut the sync off half-written, and the download would
            // share its bandwidth. The panel says so, and its button waits.
            const bool syncing = net::repo_sync::IsBusy();
            char l1[96], l2[96] = "";
            if (us.phase == updater::Phase::Ready)
                std::snprintf(l1, sizeof(l1), "Update v%s is ready", us.latest.c_str());
            else if (us.phase == updater::Phase::Downloading)
                std::snprintf(l1, sizeof(l1), "Updating to v%s", us.latest.c_str());
            else if (us.phase == updater::Phase::NeedsInstaller)
                std::snprintf(l1, sizeof(l1), "Version %s is out", us.latest.c_str());
            else
                std::snprintf(l1, sizeof(l1), "Update v%s available", us.latest.c_str());
            if (us.phase == updater::Phase::Downloading && us.bytes_total > 0)
                std::snprintf(l2, sizeof(l2), "Downloading... %d%%",
                              (int)(100.0 * (double)us.bytes_done / (double)us.bytes_total));
            else if (us.phase == updater::Phase::Available && us.bytes_total > 0)
                std::snprintf(l2, sizeof(l2), "%.1f MB download", (double)us.bytes_total / (1024.0 * 1024.0));
            else if (us.phase == updater::Phase::NeedsInstaller)
                std::snprintf(l2, sizeof(l2), "Too big a jump to patch - get the new installer");
            else if (us.phase == updater::Phase::Ready && updater::AutoCheck() &&
                     !updater::AutoRestartAllowed())
                // Downloaded after the player had gone into a duel or lobby:
                // no restart sprung on them now, it goes in at the next launch.
                std::snprintf(l2, sizeof(l2), "Installs the next time you open Kaidan");
            else if (us.phase == updater::Phase::Ready)
                std::snprintf(l2, sizeof(l2), "Kaidan will close and reopen on v%s", us.latest.c_str());
            else if (!us.notes.empty())
                std::snprintf(l2, sizeof(l2), "%.60s", us.notes.c_str());
            if (syncing && (us.phase == updater::Phase::Available || us.phase == updater::Phase::Ready))
                std::snprintf(l2, sizeof(l2), "Waiting for the card sync to finish");
            ImFont* ff = fonts::Body ? fonts::Body : ImGui::GetFont();
            dl->AddText(ff, S(16.0f), ImVec2(p0.x + S(14.0f), p0.y + S(10.0f)),
                        theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), l1);
            if (l2[0])
                dl->AddText(ff, S(13.0f), ImVec2(p0.x + S(14.0f), p0.y + S(32.0f)),
                            theme::U32(theme::HEX_DP_MUTED, 1.0f), l2);
            const float bw = pw - S(28.0f), bh = S(28.0f);
            const ImVec2 bp(p0.x + S(14.0f), p1.y - bh - S(10.0f));
            if (us.phase == updater::Phase::Downloading) {
                const float k = us.bytes_total > 0 ? (float)((double)us.bytes_done / (double)us.bytes_total) : 0.0f;
                dl->AddRectFilled(bp, ImVec2(bp.x + bw, bp.y + S(8.0f)), theme::U32(theme::HEX_DP_GOLD, 0.15f), S(4.0f));
                dl->AddRectFilled(bp, ImVec2(bp.x + bw * (k < 0 ? 0 : (k > 1 ? 1 : k)), bp.y + S(8.0f)),
                                  theme::U32(theme::HEX_DP_GOLD_HI, 0.9f), S(4.0f));
            } else {
                ImGui::SetCursorScreenPos(bp);
                const char* label = us.phase == updater::Phase::Ready ? "Restart to Update"
                                  : us.phase == updater::Phase::NeedsInstaller ? "Open Download Page"
                                  : "Download Update";
                const bool hold = syncing && us.phase != updater::Phase::NeedsInstaller;
                if (hold) ImGui::BeginDisabled();
                const bool clicked = ui::skin::DpButton("upd_btn", label, bw, bh, true);
                if (hold) ImGui::EndDisabled();
                if (clicked && !hold) {
                    if (us.phase == updater::Phase::Available) updater::StartDownload();
                    else if (us.phase == updater::Phase::Ready) {
                        if (updater::RestartToApply()) app.RequestQuit();
                    } else {
                        platform::OpenWithDefaultApp("https://github.com/IanxWaifu/kaidan-releases/releases/latest");
                    }
                }
            }
        }
    }

    // ── Card downloads ───────────────────────────────────────────────────────
    // Top-left, only while a repository is bringing files down: one bar each.
    ui::repo_install::DrawProgressBox(dl);

    ImGui::End();

    // ── The Replays window ────────────────────────────────────────────────────
    // Opened by the menu's own "Replays" row. Watching goes through the same covered transition every other road into a
    // duel takes. If the file turns out to be unreadable the action leaves the
    // screen where it is, and the curtain cancels itself (see RequestTransition).
    {
        const std::string watch = ReplaysWindow(sw, sh);
        if (!watch.empty()) {
            App* papp = &app;
            app.RequestTransition([papp, watch]() {
                std::string err;
                if (replay::StartPlayback(watch, &err)) papp->GoTo(Screen::Duel);
                else ui::skin::Toast(err.c_str(), true);
            });
        }
    }

    // ── Quit confirmation ─────────────────────────────────────────────────────
    // The shared design-port modal (round 212). It was a plain ImGui window with
    // stock buttons in the old palette — the only dialog in the game still
    // wearing it, and now the one Escape opens on this screen, so it is the
    // first thing a player pressing Escape from the menu would ever see.
    // The plaque prompt, shared with the duel's forfeit and the deck editor's
    // unsaved-changes question (round 219: "this ui window is better than the
    // current ones"). It was the design-port DpModal before that.
    if (quit_dialog_) {
        const char* btns[2] = { "Quit Game", "Cancel" };
        const int r = ui::skin::DpPrompt("##quit_dlg", "Quit Kaidan TCG?",
                                         "All unsaved progress will be lost.",
                                         btns, 2, /*danger=*/0);
        if (r == 0) app.RequestQuit();
        else if (r == 1) quit_dialog_ = false;
        // Escape closes it. It is the same key that OPENED it, so the press that
        // opens must not also close: RouteEscape claims that one, and this reads
        // only a press nothing else has taken.
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                 !ui::skin::EscapeClaimed()) {
            quit_dialog_ = false;
            ui::skin::ClaimEscape();
        }
    }

    // ── Standard card repositories ────────────────────────────────────────────
    // The once-per-launch "install the common repositories?" prompt and the
    // install page it opens. Held back while another dialog is up.
    ui::repo_install::Frame(sw, sh, quit_dialog_ || s_rp_open);
}

// Escape on the menu asks to quit (App::RouteEscape). The prompt closes itself
// on a second Escape and claims it, so this only ever sees the first.
bool ScreenMainMenu::OnEscape(App& app) {
    (void)app;
    quit_dialog_ = true;
    return true;
}

} // namespace kaidan
