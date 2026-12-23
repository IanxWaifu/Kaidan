#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// skin.hpp  —  Textured "skin" UI primitives drawn from assets/skin/*.
//
// These helpers wrap the themed PNG assets (9-slice frames, textured buttons,
// tabs, ornaments, backgrounds) into drop-in calls for the screens. Every helper
// degrades gracefully when a texture hasn't loaded yet (or is missing): it falls
// back to a flat themed rectangle so the UI is always usable.
//
// Coordinates are SCREEN-space (same space as ImDrawList). Button()/Tab() create
// an ImGui InvisibleButton at the current cursor and return whether it was
// clicked, so they slot in wherever ImGui::Button was used.
// ─────────────────────────────────────────────────────────────────────────────

#include "imgui.h"

#include <cstddef>

#include <cstdint>   // uint32_t — GildedText's gradient-endpoint arguments

namespace kaidan::ui::skin {

// ── Backgrounds ──────────────────────────────────────────────────────────────
// Stretch the main background texture (textures/bg_main) across a rect.
void Background(ImDrawList* dl, const ImVec2& pmin, const ImVec2& pmax);


// Lighter double-line frame (frames/frame_section) — for deck sections.

// Sunken inset frame (frames/frame_inset) — for input fields / result lists.

// ── Ornaments ────────────────────────────────────────────────────────────────
//
// THE line-and-diamond motif. There used to be three or four of these scattered
// around: the duel card previewer drew assets/ui/ornaments/divider.png (a gold
// rule with a CRIMSON diamond, gold-rimmed), the duel's battle log and Player
// Restrictions panels drew ornaments/title_underline.png (the same rule with a
// flat GOLD diamond), and the deck editor drew two more by hand in code — a
// horizontal one under its section titles and a vertical one beside the deck
// buttons. Four ornaments that all wanted to be the same ornament.
//
// DiamondRule is now the single source of that motif, and everything else in
// this header routes through it, so the look can never drift apart again by
// somebody touching one of four copies. It draws ornaments/divider (looked up in
// assets/ui first, then assets/skin) and falls back to a procedural copy of the
// same artwork — tapered gold rule, crimson gold-rimmed diamond — if neither
// texture is present, so a missing asset costs the texture, never the layout.
//
//   left, y            DiamondRule: the LEFT edge and the TOP edge of the band.
//                      y is the top rather than the centre so the return value
//                      can be handed straight to Dummy() to step past it.
//   x, top             DiamondRuleV: the CENTRE LINE and the top of the span.
//                      A vertical rule is placed by the centre of the gap it
//                      sits in, and the caller can't know the thickness before
//                      the call, so a leading-edge x would be unusable there.
//   alpha              multiplies the whole ornament (for fades).
//   thickness_max      caps how tall (resp. wide) the art may grow. The art
//                      keeps the PNG's aspect until it hits this, which is what
//                      stops a wide panel from getting an absurdly deep rule.
//                      Pass 0 for the default.
//
// Both return the thickness actually drawn, so a caller that needs to advance
// the ImGui cursor past the ornament can feed it straight to ImGui::Dummy()
// instead of recomputing the aspect maths and drifting out of step.
float DiamondRule (ImDrawList* dl, float left, float y, float width,
                   float alpha = 1.0f, float thickness_max = 0.0f);


// Draws TitleUnderline just beneath the most recently submitted ImGui item
// (use right after ImGui::Text/TextColored for a section title).

// ── Gilded text ──────────────────────────────────────────────────────────────
// Engraved gold text: 8-way dark outline + a vertical gold gradient across the
// glyphs (the duel field's ATK/DEF / numeral look). Draws to `dl` at screen-space
// `pos` (top-left) and does NOT move the ImGui cursor. Exposed so screens outside
// skin.cpp (e.g. the deck editor card-info panel) can match the duel exactly.
// top/bot pick the gradient ends (0 = the default gold ramp). engrave_scale and
// engrave_alpha thin the dark rim for small type without touching the glyph.
// Every argument is optional and defaults to the original look, so existing
// callers are unchanged.
void GildedText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                const char* text, uint32_t top = 0, uint32_t bot = 0,
                bool engrave = true, float engrave_scale = 1.0f,
                float engrave_alpha = 1.0f);

// ── One-line text that shrinks instead of wrapping ───────────────────────────
//
// Draws `text` on exactly ONE line inside `max_w`, shrinking the type by the
// smallest amount that makes it fit. Used for the card previewers' archetype
// tail: a card with four setcodes produced a string long enough to wrap, and a
// wrapped tail pushed the ornament and the rules box down and reflowed the whole
// metadata block. The previous behaviour was ImGui::PushTextWrapPos, which is
// the opposite of what is wanted here — this line should stay a line.
//
//   pos        TOP-LEFT of the FULL-SIZE line. The shrunk text is nudged down
//              inside that line so it sits on roughly the same baseline as the
//              full-size text beside it; the caller never has to know the final
//              size to position it, which is the point of doing the fitting in
//              here rather than at the call site.
//   size       the size the text would draw at if it fit — the ceiling, never
//              exceeded, so short strings are completely unaffected.
//   max_w      the horizontal room available, in pixels.
//   min_scale  the floor on shrinking, as a fraction of `size`. Past this the
//              text stops shrinking and is truncated with an ellipsis instead:
//              an unreadable smear of 3pt type is worse than an honest "…", and
//              a pathological string should not be able to drive the size to
//              zero. Default 0.55.
//
// Returns the width actually drawn (<= max_w), so a caller can place something
// after it. Draws nothing and returns 0 for an empty string or max_w < 1.
float FitTextOneLine(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                     ImU32 col, const char* text, float max_w,
                     float min_scale = 0.55f);

// ─────────────────────────────────────────────────────────────────────────────
//  FORM PRIMITIVES  —  the LAN / dialog visual language
// ─────────────────────────────────────────────────────────────────────────────
//
// The look Aimer's mockups pin down, factored so every panel in the game can wear
// it and none of them can drift: near-black card on a gold hairline, a tracked
// serif title over a full-width rule, gold small-caps labels in a fixed gutter
// with their control in the column to the right, and crimson-on-gold for the
// one thing in a group that is selected.
//
// Deliberately NOT textured. Aimer is drawing button art (active / inactive, for
// SINGLE, DOUBLE, REFRESH, CANCEL and the rest) separately; these draw the same
// shapes procedurally so the layout is finished and correct now, and swapping a
// PNG in later is a change inside one of these functions rather than a re-layout
// of three screens.


// Text with extra space between letters, which is most of what makes the titles
// and labels in the mockup read as engraved rather than typed. ImGui has no
// tracking, and a font feature is not reachable from here, so the glyphs are
// placed one at a time. `track` is the EXTRA advance per glyph in pixels.
// Returns the total width drawn, so a caller can right-align or underline it.
float TrackedText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos,
                  ImU32 col, const char* text, float track);
// Width TrackedText would draw, without drawing it.
float TrackedTextWidth(ImFont* font, float size, const char* text, float track);

// Upper-case a caption into a fixed buffer, stopping at ImGui's "##" id marker.
//
// Public because it is the ONLY correct copy. Round 182 found two hand-rolled
// duplicates inside this file alone, both missing the "##" rule, so a caption
// carrying an id suffix would have printed the id. Call this rather than
// writing the loop a fourth time.
void UpperCaption(const char* in, char* out, size_t cap);


// ── Aspect fitting ───────────────────────────────────────────────────────────
// The largest rect of the given aspect that fits inside `box`; never grows it.
// Public because it is not only a plate's problem: the Multiplayer footer's
// globe is a square box around art that is not square, and stretching an icon
// into its box is the distortion that gets reported as "the icon looks wrong".
// It had a second copy on that screen before this was exposed.
ImVec2 FitAspect(const ImVec2& box, float aspect);


// ── Room-browser vocabulary (the Multiplayer page) ───────────────────────────


// The same chip drawn straight to a draw list at a screen position, touching
// neither the ImGui cursor nor the item stack.
//
// Inside a table row this is the ONLY safe form. The cursor version moves the
// cursor to place itself, and a row that repositions the cursor several times and
// then puts it back trips ImGui's "code uses SetCursorPos()/SetCursorScreenPos()
// to extend window/parent boundaries, please submit an item e.g. Dummy()
// afterwards" assert — which is exactly the dialog that appeared over the
// Multiplayer page. A row should submit ONE item (the InvisibleButton that makes
// it clickable) and draw everything else itself.
float TagChipAt(ImDrawList* dl, ImVec2 pos, const char* text, uint32_t hue,
                float min_w = 0.0f);
float TagChipHeight();

// Named hues for the chips, so a colour cannot drift between the table and the
// details panel that repeats it.
// (TagHueMode, for SINGLE / TAG, went with round 223's dead-code sweep: the room
// browsers colour the MODE chip from their own hue and nothing ever called it.)
uint32_t TagHueBanlist(const char* list);   // TCG / OCG / CUSTOM / N/A

// The four-bar signal meter beside a ping figure. `bars` 0..4 are lit; the rest
// are drawn as dim stubs so the widget keeps its width and the column stays
// aligned whatever the connection is doing.
void PingBars(ImDrawList* dl, ImVec2 pos, float h, int bars, ImU32 col);

// Bars (0..4) and colour for a round-trip time in milliseconds, so the table and
// anything else showing a ping agree on what "good" looks like.
int      PingBarCount(int ms);
uint32_t PingHue(int ms);

// ═════════════════════════════════════════════════════════════════════════════
//  DESIGN-PORT PRIMITIVES  (round 185)
// ═════════════════════════════════════════════════════════════════════════════
//
// Added for the "Duel Settings" design look. Everything here is ADDITIVE:
// no existing function changed, so reverting the dialog puts the old screens
// back exactly and these simply go unused.
//
// All of it is drawn with ImDrawList and sized through theme::S(), so it scales
// with the window and the fit factor like the rest of the skin. No textures.

// ── Eased hover ──────────────────────────────────────────────────────────────
//
// ImGui has no CSS transitions, so a hover is either on or off and every plate
// in the game snaps. Anim() keeps a 0..1 value per widget id and eases it toward
// `target` at `speed` (roughly 1/seconds), which reproduces the mockups' 0.18s
// fades. Feed the result to LerpCol or straight into an alpha.
//
// Kept in an ImGuiStorage rather than a std::unordered_map: a sorted vector with
// no per-frame allocation, and it is the container ImGui itself uses for exactly
// this.
float Anim(ImGuiID id, bool target, float speed = 5.5f);

// Press pulse, 0..1: snaps to 1 on the click, holds while the control is held,
// then releases over ~160ms. Drives the sink / darken / flash on pressed plates.
float Press(ImGuiID id, bool clicked, bool held);
// True on the frame the pointer arrives on a control; plays the hover tick.
bool  HoverEdge(ImGuiID id, bool hot);
// The UI click tick, for hand-rolled controls that should sound like the rest.
void  ClickSound();
// The navigation click — main menu <-> screen only.
void  NavSound();

// ── Eased folds ──────────────────────────────────────────────────────────────
// A collapsible block whose height animates open and shut instead of snapping.
//
//     if (skin::FoldBegin("##filters", open)) {
//         ... any widgets; use ImGui::GetWindowDrawList() INSIDE, not a draw
//             list captured outside (the fold is its own clipped child) ...
//         skin::FoldEnd();
//     }
//
// FoldBegin returns false when the block is fully shut (draw nothing, and do
// NOT call FoldEnd). While it opens or closes the content is clipped to the
// eased height and faded with it. FoldT gives the same 0..1 value for drawing a
// chevron that turns with the fold.
// `keep` = true keeps laying the content out (clipped to nothing, invisible)
// even when fully shut and always returns true, for callers that cannot easily
// skip the block's code; they must then always call FoldEnd.
// `height` > 0 gives the block's full height outright, for content whose
// height the caller already knows (a fixed-height box): the fold then eases
// from exactly that, instead of from a height measured on an earlier frame.
bool  FoldBegin(const char* id, bool open, bool keep = false, float height = 0.0f);
void  FoldEnd();
float FoldT(const char* id, bool open);
// A chevron that points right when shut (t = 0) and down when open (t = 1).
void  FoldChevron(ImDrawList* dl, ImVec2 c, float size, ImU32 col, float t);

// ── Toasts ───────────────────────────────────────────────────────────────────
// One shared notification pill for the whole game: "Deck saved", "Sync
// finished", errors. Call Toast() from anywhere; the app draws the stack once a
// frame with RenderToasts() (bottom centre, newest lowest, ~3.5s each).
void  Toast(const char* msg, bool error = false);
void  RenderToasts();

// ── Scrollbars ───────────────────────────────────────────────────────────────
// Repaints every visible ImGui scrollbar in the current context in the game's
// own style: an inset groove with a gold hairline and a gilded, gripped thumb
// that brightens under the pointer. ImGui still owns all the behaviour (drag,
// click-to-page, wheel); this only replaces how it looks. Call once per frame,
// after every window has ended and before ImGui::Render().
void  DrawScrollbars();

// ── Middle-click autoscroll ─────────────────────────────────────────────────
// Windows' gesture, both halves of it: press the wheel and the window scrolls
// at a rate set by how far the cursor has drifted from where you pressed, with
// a marker left at the anchor. A quick CLICK latches it on until the next click
// (any button, or the wheel); press-drag-release ends on the release. Call
// FIRST inside the scrolling window, before any item is submitted: it scrolls
// the current window, and starts only while the pointer is over it (nested
// children included) and there is something to scroll.
struct Autoscroll {
    bool  on    = false;
    bool  moved = false;   // left the dead zone while held
    bool  held  = false;   // wheel button still down
    float ax = 0.0f, ay = 0.0f;   // anchor, screen coords
};
void  MiddleAutoscroll(Autoscroll& st);
// Drop-in replacement for ImGui::Button (same sizing, layout and style colours)
// with the skin's eased hover, press feedback and click sound.
bool  Button(const char* label, const ImVec2& size = ImVec2(0, 0));

ImU32 LerpCol(ImU32 a, ImU32 b, float t);

// ── Drawing ──────────────────────────────────────────────────────────────────
// Vertical gradient WITH rounded corners. AddRectFilledMultiColor cannot round,
// so this lays a rounded base under an inset gradient band.
void GradientRect(ImDrawList* dl, const ImVec2& a, const ImVec2& b,
                  ImU32 top, ImU32 bot, float rounding);
// Outer glow, as concentric fading rings. `spread` in pixels.
void GlowRect(ImDrawList* dl, const ImVec2& a, const ImVec2& b, ImU32 c,
              float spread, float rounding);
// Dashed border — the mockup's empty/optional state.
void DashedRect(ImDrawList* dl, const ImVec2& a, const ImVec2& b, ImU32 c,
                float rounding = 0.0f, float dash = 6.0f, float gap = 5.0f,
                float thickness = 1.0f);
// A downward chevron as geometry, so no icon font is needed.
void ChevronDown(ImDrawList* dl, const ImVec2& center, float size, ImU32 c);

// ── Controls ─────────────────────────────────────────────────────────────────
// Each returns true on the frame the value changed.

// [ − ] value [ + ] — a bounded integer in a field-styled well.
//
// Replaces InputInt for LP / hand / draw / time. A text box invites typing a
// number the rules will only clamp away; a stepper states the range by being
// unable to leave it, and it is one click rather than select-all-and-retype.
// `thousands` groups the value (16,000), `suffix` is appended (" s").
// `height` is LAST and defaults to 0 = ImGui::GetFrameHeight(), so the existing
// positional callers are untouched. It exists because a caller that wanted a
// taller box had no way to say so and quietly passed its height into
// `thousands` instead — which drew the control at frame height AND turned on
// digit grouping, on a Level.
bool Stepper(const char* id, int* v, int step, int lo, int hi, float width,
             bool thousands = false, const char* suffix = nullptr,
             float height = 0.0f);

// A sliding on/off switch with a travelling knob.
//
// Reads as a SETTING you flip, where a checkbox reads as an item you tick — and
// these three are settings ("skip deck shuffle"), not a list.
bool Switch(const char* id, bool* v);
float SwitchWidth();
float SwitchHeight();

// ── Design-port form vocabulary (rounds 185+) ────────────────────────────────
//
// Shared by the Duel Settings dialog and the waiting room. They live here rather
// than file-local in each because they ARE the same shapes — a second copy is
// how the four bordered wells ended up at three different golds (round 186).
//
// The "Dp" prefix is deliberate and greppable: it marks what belongs to the
// design-port look while that experiment is still revertible, and says at a
// glance that these are not the older Form* family.

// The design-port PANEL: three-stop vertical gradient body under ONE prominent
// gold rim (round 201 — it was five concentric lines, which read as a stack of
// borders and clipped the content near the corners). This is the outer frame the
// Duel Settings
// dialog, the waiting room, the Multiplayer browser and the LAN browser all
// wear, and it was written out longhand in every one of them — four copies of
// forty lines, which is exactly how the bordered well ended up at three
// different golds (round 186). One copy, four callers.
//
// The rim is stroked with the clip rect WIDENED past a..b, because a rect drawn
// at exactly a window's boundary is halved or dropped by ImGui's own clip
// (rounds 177 and 186). The caller decides the scale: the two screens wrap this
// in ui::fit::Scope(1.0f) so the chrome does not shrink with a cramped layout,
// the dialog draws it at its own scale.
void DpPanel(ImDrawList* dl, const ImVec2& a, const ImVec2& b);

// ── Escape ownership ─────────────────────────────────────────────────────────
// One Escape press, one action. Any code that acts on this frame's Escape — a
// modal closing, a prompt dismissing, a row cancelling — calls ClaimEscape(),
// and App's end-of-frame router (App::RouteEscape) then leaves the press alone.
// Without the claim, the modal closes AND the screen behind it exits on the
// same key. Reset by App at the top of every frame.
void ClaimEscape();
bool EscapeClaimed();
void ResetEscapeClaim();

// ── The design-port modal ────────────────────────────────────────────────────
// A true ImGui modal (dims the screen, blocks clicks) drawn on DpPanel. The
// caller's `open` flag IS the modal's state: DpModalBegin opens the popup when
// the flag is set, clears the flag if ImGui closes the popup underneath, and
// handles Escape (closing + claiming it). Written for the deck editor's four
// dialogs in round 210 and lifted here in round 212 for the menu's quit prompt.
//
//   float bw;
//   if (skin::DpModalBegin("##x", show_x_, S(400), sw, sh, &bw)) {
//       ... body at width bw ...
//       if (done) skin::DpModalClose(show_x_);
//       skin::DpModalEnd();
//   }
// `escape_closes` false: a modal with a second one stacked on top of it leaves
// Escape to that one, so one press closes one dialog.
bool  DpModalBegin(const char* id, bool& open, float w, float sw, float sh,
                   float* body_w, bool escape_closes = true);
void  DpModalClose(bool& open);
void  DpModalEnd();
// The two-button foot every modal ends with: a ghost on the left, the plate on
// the right. Returns 1 for the plate, -1 for the ghost, 0 for neither.
int   DpModalFoot(float body_w, const char* ghost, const char* plate);
// (DpModalFoot3 — the three-button "Save / Discard / Cancel" footer — went with
// round 223's dead-code sweep. Its one caller, the deck editor's unsaved-changes
// question, moved to DpPrompt in round 219 and nothing replaced it here.)
// A muted small-caps field label.
void  DpModalLabel(float body_w, const char* text);

// ── DpPrompt — the plaque confirm ────────────────────────────────────────────
//
// The duel's "Forfeit the Duel?" prompt, shared. Aimer, round 219: "this ui window
// is better than the current ones." A dimmed screen, a crimson plaque sized from
// its own content and centred, a gilded title, an optional line of body text and
// one to four buttons.
//
// Draw it every frame the prompt is up. Returns the index of the button clicked
// THIS frame, or -1 for none; `danger` is the index drawn in bright crimson (the
// destructive one), or -1 for none. Escape is not handled here on purpose — what
// it means differs per prompt — so the caller answers it.
// `center_x` names the horizontal centre to place it on; pass <= 0 for the
// window's own. The duel passes the MAT's centre, because the board sits right
// of a sidebar and every other panel on that screen is placed from it — a prompt
// on the window centre measures as centred and still reads as shoved left.
// `check`, when given, adds a tick box with `check_label` in the plaque's
// bottom-right corner ("Don't ask me again"); the caller owns the bool.
int   DpPrompt(const char* id, const char* title, const char* body,
               const char* const* labels, int nlabels, int danger,
               float center_x = -1.0f,
               bool* check = nullptr, const char* check_label = nullptr);

// ── Control heights, named once ──────────────────────────────────────────────
// Round 210's audit found the same control at S(24), S(30), S(34), S(38) and
// S(40) across the ported screens — each screen had picked its own number when
// it was ported. These are the three heights a control may have, and the screens
// read them by name so the next "snug it up" is one edit here, not seven.
//
//   DpFieldH      — a form's field, combo or stepper (dialogs, lobbies, the
//                   card maker's form)
//   DpFieldHDense — the same control in a dense tool panel where every row is
//                   a row of content lost (the deck editor's searcher/toolbar)
//   DpButtonH     — an action button beside fields
//   DpFootH       — the footer primary (HOST / START / SEARCH): the one plate on
//                   a screen that is allowed to be bigger than the fields
float DpFieldH();
float DpFieldHDense();
float DpButtonH();
float DpFootH();

// The design-port tick box: an S(15) square with a gold check and its caption,
// hit as ONE item so the label is clickable too. Returns true on the frame it
// changed. `h` is the row height it centres itself in; 0 takes the default.
bool  DpCheck(const char* id, const char* label, bool* v, float h = 0.0f);
float DpCheckWidth(const char* label);
float DpCheckHeight();

// A Cinzel section heading with an optional right-hand readout on the same line.
// `w` is PASSED, never asked of ImGui — a column placed with SetCursorScreenPos
// inside a shared window has no content region of its own.
// `scale` shrinks the title and the vertical band it costs (not the optional
// right-hand readout, which is a value). 1.0 everywhere except the deck
// editor's search column, which runs its two headings at 0.8.
void DpSectionHead(float w, const char* text, const char* right = nullptr,
                   float scale = 1.0f);

// Gold-to-nothing hairline. A full-strength rule reads as a division; this reads
// as a breath, which is what belongs between two sections of one panel.
void DpRule(float w);

// Footer/action button. `primary` is the red-gradient plate with the gold rim
// and a glow; otherwise a ghost outline.
bool DpButton(const char* id, const char* label, float w, float h, bool primary);
// The face of the DpButton drawn last, as drawn this frame (it rises on hover
// and sinks when pressed). For a glyph drawn over an unlabelled plate, so it
// sits on the face and moves with it, as a label does.
void DpLastButtonFace(ImVec2* p, ImVec2* q);

// The field well every design-port input shares: fill, gold hairline, and a
// hover/focus lift. Exposed because a screen that draws its own control still
// wants the same box around it.
void DpFieldWell(ImDrawList* dl, ImVec2 a, ImVec2 b, float t, bool focused);

// Gold dropdown. ImGui's own combo machinery does the popup — click-outside,
// z-order and keyboard are not worth re-implementing — but the closed box is
// drawn as the mockup's well with a geometric chevron. `right_text` puts a
// second, dimmer column in each row (the region list's pings).
//
// Note that ImGuiCol_Border must stay GOLD here and the closed frame is silenced
// with FrameBorderSize instead: the popup is opened while these pushes are live,
// so a transparent Border would take the dropdown's own rim with it (round 186).
// `caption` overrides the CLOSED box's text while *v == 0 — the list still shows
// items[0] in full. For self-labelling filter combos in a narrow column, where
// the closed box has a quarter of the room the open list does.
bool DpCombo(const char* id, int* v, const char* const* items, int count,
             float w, float h, const char* const* right_text = nullptr,
             const char* caption = nullptr);

// The same dropdown, opened up, for a list that is NOT a fixed const char*
// array — a std::vector of deck names, a repo list rebuilt on every DB scan, or
// a popup that wants its own keyboard handling (the deck editor's DECK combo
// arrow-loads and type-ahead-jumps inside its own list). DpCombo above is a thin
// wrapper over these three, so both routes draw the identical well and chevron.
//
// Usage:  if (DpComboBegin(id, preview, w, h)) { ...DpComboItem() rows... }
//         DpComboEnd();                     // ALWAYS called, open or not
//
// The open list is never narrower than the box, and widens to `list_w` (see
// DpComboListWidth) so every row reads in full even when the closed box is a
// quarter of a narrow column. It shows up to `rows` rows (0 = up to 10)
// before it scrolls.
bool  DpComboBegin(const char* id, const char* preview, float w, float h,
                   const char* right_text = nullptr, float list_w = 0.0f,
                   int rows = 0);
// The width a list needs to show every label (and right-hand column) in full.
float DpComboListWidth(const char* const* labels, int count,
                       const char* const* right = nullptr);
// One popup row. `idx` only has to be unique within the popup. `divider` draws
// the hairline under it (pass false for the last row).
bool  DpComboItem(int idx, const char* label, bool selected,
                  const char* right = nullptr, bool divider = true);
float DpComboItemHeight();
void  DpComboEnd();

// Up / Down on dropdowns, for the ones drawn while this is on. The last dropdown
// opened keeps the arrow keys after its list closes (its box shows the focus
// ring) until another one is opened. DpCombo then steps its value on its
// own, list open or not, and returns true as if the row had been clicked.
void  DpComboKeys(bool on);
// For a DpComboBegin list that handles its own rows: -1 / +1 when Up / Down was
// pressed for the CLOSED dropdown just ended, else 0. Read it after DpComboEnd.
int   DpComboStep();
// Was the dropdown just ended showing its list this frame?
bool  DpComboWasOpen();

// A text input in the same well. `dim` draws the text muted, for a field that is
// present but not the point (a locked port).
//
// The well is drawn BEFORE the widget: InputText renders its own text into this
// draw list during its call, so a fill submitted afterwards paints over the
// glyphs and the caret.
// Returns whatever the underlying InputText returned, so a field carrying
// ImGuiInputTextFlags_EnterReturnsTrue can be acted on.
bool DpTextField(const char* id, char* buf, size_t cap, float w, float h,
                 ImGuiInputTextFlags flags = 0, const char* hint = nullptr,
                 bool dim = false);

// The segmented option group: N captions sharing one bordered box, exactly one
// lit. The lit segment is the red plate; the rest are transparent with muted
// captions. Returns true on the frame the selection changed, with *v updated.
//
// This is what a two-to-four-way choice looks like in the design port, and it
// replaces a row of pre-lettered plate sprites (S / M / L / XL, 3D / TOP DOWN):
// the art carried its own text, so it could not be restyled, resized or
// translated, and a missing PNG left the row invisible.
// `max_w` (0 = natural) is a CEILING, not a size: a group wider than the column
// it was placed in used to draw straight past the edge and be clipped away —
// "1ST EDITION / UNLIMITED / LIMITED" losing its last word on a narrow window.
// Given one, the segments scale down together and their captions fit inside.
float DpSegWidth(const char* const* items, int count, float h);
bool  DpSeg(const char* id, const char* const* items, int count, int* v, float h,
            float max_w = 0.0f);

// A pill CHIP: a rounded outline that lights gold when it is on. Multi-select by
// nature — the card maker's ability flags, its frame picker, the ? on an unknown
// ATK — where DpSeg is a one-of-N box. Returns true on the frame it is clicked;
// the caller owns the flag, because a chip row is rarely a plain bool array.
float DpChipHeight();
float DpChipWidth(const char* label);
bool  DpChip(const char* id, const char* label, bool active);

// The mockup's slider: a thin track, a crimson-to-gold fill up to the value, and
// a rotated-square knob. `w` is the TRACK width; the caller prints the number.
// Held drag follows the mouse outside the track, which is what makes a slider
// feel attached to the cursor rather than to its own rectangle. `on` draws it
// inert, for a slider whose owning switch is off.
float DpSliderHeight();
bool  DpSlider(const char* id, int* v, int lo, int hi, float w, bool on = true);

// A small rounded caption chip (YOU / HOST). Draw-list only: it touches neither
// the cursor nor the item stack, so it is safe inside a row that submits one
// item and draws the rest itself.
float DpPillHeight();
float DpPillWidth(const char* text);
void  DpPill(ImDrawList* dl, ImVec2 pos, const char* text,
             ImU32 fill, ImU32 border, ImU32 ink);

} // namespace kaidan::ui::skin
