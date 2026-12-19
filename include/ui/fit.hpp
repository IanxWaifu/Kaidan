#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// ui/fit.hpp  —  The fit solver, once.
//
// A screen that must not scroll and must not clip lays its content out at a
// FACTOR, and solves that factor from what the content actually cost. Three
// files were carrying their own copy of the mechanism — screen_lan,
// screen_multiplayer and ui/host_dialog — and copies of a thing that has to
// behave identically everywhere are copies that eventually do not:
//
//   • host_dialog's base capture read `theme::g_ui_scale` as it stood when it
//     was called, which was the CALLING SCREEN'S fitted scale, so the dialog
//     came out at base x card_fit x dlg_fit. Multiplayer's CREATE ROOM ran at
//     two thirds of its intended size for nine rounds and nobody could see why.
//   • screen_lan's font half pushed only for a SHRINK (`k < 0.999f`); the other
//     two pushed in both directions. The layout could grow where the text could
//     not.
//
// Both are gone by construction now: there is one base, one scope, one font
// push and one solve, and a fix to any of them is a fix everywhere.
//
// Header-only (C++17 inline variable), so it costs no build entry.
// ─────────────────────────────────────────────────────────────────────────────
#include "ui/theme.hpp"
#include "imgui.h"

#include <cmath>

namespace kaidan::ui::fit {

// ── The base ─────────────────────────────────────────────────────────────────
//
// The game's global scale as it stands at the TOP of a screen's frame, before
// anything fitted has touched it. Every Scope below multiplies THIS, never
// whatever happens to be current — which is what keeps a modal drawn inside a
// card's scope from being scaled by the card as well as by itself.
//
// One value for the whole frame: a modal is always opened from inside the Render
// of the screen that captured it, so the last capture is always the right base.
inline float g_base = 1.0f;

inline void  CaptureBase() { g_base = theme::g_ui_scale; }
inline float Base()        { return g_base; }

// ── The layout half ──────────────────────────────────────────────────────────
//
// theme::S() drives every layout number in the screens and in the skin's form
// helpers. This moves it for the life of the scope and puts it back afterwards.
//
// LAYOUT ONLY. An earlier version moved io.FontGlobalScale too, and that leaked
// out of the screen: ImGui recomputes its live font size at PushFont, not on the
// next line, so the last push inside a card left the whole frame's text
// shrunken — the KAI/DAN SETTINGS tab, drawn afterwards on the foreground list,
// came out smaller than on every other screen. Text is scaled per WINDOW by
// Font below, which cannot outlive the window it is pushed in.
//
// Scope and Font are always used as a PAIR. Scaling the boxes and not the text
// is how a frame ends up shorter than the words inside it.
struct Scope {
    float prev_;
    bool  live_ = true;

    explicit Scope(float k) {
        prev_ = theme::g_ui_scale;
        theme::g_ui_scale = g_base * k;
    }

    // Ends the scope EARLY, for something drawn during the screen's Render that
    // is not part of the card — a modal over the whole screen. See the note on
    // g_base: a dialog opened with the card's scope still open inherits the
    // card's factor and moves whenever the card re-solves.
    void Release() { if (live_) { theme::g_ui_scale = prev_; live_ = false; } }
    ~Scope() { Release(); }

    Scope(const Scope&)            = delete;
    Scope& operator=(const Scope&) = delete;
};

// ── The text half ────────────────────────────────────────────────────────────
//
// Pushed INSIDE a window and popped before its End() — ImGui asserts if the font
// stack moves across a window boundary. The stack is shared with child windows,
// so one push covers a panel and everything nested in it, and nothing outside
// can see it.
//
// style.FontSizeBase is the UNSCALED size; imgui.h is explicit that
// GetFontSize() must not be fed back into PushFont, because it already has the
// global factors in it.
//
// Pushes for k above 1 as well as below. Bailing out unless the factor was a
// shrink was fine while the only job was making an overflowing page fit — but a
// page that asks to be BIGGER then gets bigger boxes around the same size text,
// which reads as padding rather than as scale.
struct Font {
    bool pushed_ = false;

    explicit Font(float k) {
        if (k < 0.999f || k > 1.001f) {
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * k);
            pushed_ = true;
        }
    }

    void Release() { if (pushed_) { ImGui::PopFont(); pushed_ = false; } }
    ~Font() { Release(); }

    Font(const Font&)            = delete;
    Font& operator=(const Font&) = delete;
};

// ── The solve ────────────────────────────────────────────────────────────────
//
// `used` is what the content just cost at the CURRENT factor; `avail` is the
// height it has. A DIRECT solve, and that is the whole fix for the jitter this
// replaced.
//
// The first version ratcheted: shrink by avail/used at once, then creep back
// toward 1.0 whenever there was slack. But `fit *= avail/used` targets
// used == avail — it wants to FILL the panel, not merely fit inside it — so the
// moment any slack appeared it grew until the content overflowed, shrank, found
// slack again, and the whole screen breathed. A feedback loop chasing a target
// it overshoots by construction.
//
// Content height is very nearly linear in the factor, so `used / fit` is the
// height the content wants at 1.0 and does NOT move as the factor does. Solve
// against that and the answer is the same every frame: it settles in one and
// then holds. Quantised to 2% steps with a deadband, so the pixel of measurement
// noise that survives the non-linearities (minimum heights, integer rounding)
// cannot flip it back and forth.
//
// THE STANDING TRAP, hit four times on these screens: never feed this a `used`
// that GROWS as the answer shrinks. Leftover space, a child of fixed height, a
// panel that stretches to fill, a footer pinned to the bottom padding — all of
// them make used track avail, and the solve then has no fixed point. Solve
// against the fixed furniture plus the real content.
// ── Anti-hunting ─────────────────────────────────────────────────────────────
//
// The rule above assumes `used` is proportional to the factor. When something
// slips a CONSTANT into it — ImGui's unscaled FramePadding, a font size that
// carries one scale but not the other — `natural` moves as the factor moves and
// the solve has no fixed point. It then oscillates, and a 2% step every frame at
// 60Hz is not a wobble, it is a violent shake.
//
// Those constants get fixed where they are found. This is the guard that means
// the next one is a slightly wrong size instead of an unusable screen, and it
// costs nothing when the input is well behaved:
//
//   SHRINK immediately, by any amount. An overflow must never be presented, and
//   there is no argument for waiting a frame to hide clipped text.
//
//   GROW only against a two-step margin, and only one step per frame. This is
//   what makes hunting impossible rather than merely slower. A 2-cycle needs the
//   answer to reverse every frame; here, growing one step and finding it does
//   not fit gives back one step of slack, which is less than the two steps
//   growing requires — so the cycle stops itself after one bounce instead of
//   running forever.
//
// A real change still settles fast: shrinking is instant, and growing covers 10%
// in five frames.
inline void Solve(float& fit, float used, float avail) {
    if (used <= 1.0f || avail <= 1.0f || fit <= 0.05f) return;
    const float natural = used / fit;            // scale-invariant content height
    float want = avail / natural;
    if (want > 1.0f)  want = 1.0f;
    if (want < 0.55f) want = 0.55f;              // past this, text is a smear
    want = std::floor(want * 50.0f) / 50.0f;     // 2% steps

    if (want < fit - 0.005f) {
        fit = want;                              // overflow: correct it now
    } else if (want > fit + 0.045f) {            // slack, and more than a bounce
        fit += 0.02f;                            // one step, never a leap
        if (fit > want) fit = want;
    }
}

} // namespace kaidan::ui::fit
