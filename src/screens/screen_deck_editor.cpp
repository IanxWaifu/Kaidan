// ─────────────────────────────────────────────────────────────────────────────
// screen_deck_editor.cpp  —  Deck Editor
// Three columns are CHILD windows of one background window, so they tile
// side-by-side with no z-order overlap. Scale-safe via theme::S().
// ─────────────────────────────────────────────────────────────────────────────

#include "screens/all_screens.hpp"
#include "app.hpp"
#include "ui/theme.hpp"
#include "ui/fonts.hpp"
#include "ui/settings_overlay.hpp"
#include "ui/chrome.hpp"
#include "ui/skin.hpp"
#include "ui/textures.hpp"
#include "ui/foils.hpp"
#include "deck_store.hpp"
#include "deck_code.hpp"
#include "deck_ace.hpp"
#include "card.hpp"
#include "card_db.hpp"
#include "prefs.hpp"
#include "strings.hpp"
#include "duel_state.hpp"
#include "duel_engine.hpp"
#include "util/open_path.hpp"
#include "imgui.h"
#include "imgui_internal.h"
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cfloat>
#include <vector>
#include <fstream>
#include <string>
#include <cstdlib>
#include <filesystem>
#include <utility>

namespace kaidan {
extern bool g_dev_start_handtest;   // dev screenshot harness (app.cpp)

// The skin helpers live in kaidan::ui::skin. Alias them here so the skin::
// calls throughout this file resolve from the kaidan namespace.
namespace skin = ui::skin;

using theme::S;
// theme::SB is deliberately NOT pulled in here. It has no window-size term, so
// draw-list text sized with it never scales; see the note on SB() in theme.hpp.
// Everything hand-drawn in this file uses S().

// How much of the previewer column is reserved for the detail block under the
// art: name, level pips, ATK/DEF, attribute + type, the id line, the rule and
// the effect text. Render() sizes the whole COLUMN from this — the card is
// height-bound, so the column is made exactly as wide as the tallest card that
// fits above the text and the art then spans it edge to edge. One number in one
// place: if this and RenderCardInfo's reserve drift apart, the art stops being
// snug and mat reappears either side of it, which is the state Aimer reported.
static float PreviewTextReserve() { return S(320.0f); }

// The margin the previewer's TEXT keeps from the panel rim. The column's own
// padding is S(3) so the card art sits against the gold; prose at that margin
// reads as bleeding out of the panel. Read by RenderCardInfo, which indents by
// it, and by DrawCardTextSelectable, which has to take it off the wrap width on
// the RIGHT — an indent only moves the left edge.
static float PreviewTextInset() { return S(7.0f); }


// Locates a card's Lua script (c<passcode>.lua) on disk and opens it in the OS
// default editor. Search order mirrors the engine's script resolver, then adds
// the shared "repositories/" folder:
//   1) Expansions script roots (the user's own cards)
//   2) repositories/ (friend-contributed cards)
// Both are scanned recursively as a fallback. Returns true if a script was found
// and an open request dispatched.
static bool OpenCardScript(uint32_t id) {
    namespace fs = std::filesystem;
    char name[32];
    std::snprintf(name, sizeof(name), "c%u.lua", id);
    std::error_code ec;

    auto try_open = [&](const fs::path& p) -> bool {
        if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return false;
        fs::path abs = fs::absolute(p, ec);
        std::string s = abs.empty() ? p.string() : abs.string();
        engine::DebugLog("[script] opening %s\n", s.c_str());
        return platform::OpenWithDefaultApp(s);
    };

    // 1) Direct roots relative to the working dir (Expansions first, then repos).
    static const char* roots[] = {
        "expansions/script", "expansions/script/official",
        "Expansions/scripts", "Expansions/scripts/official", "Expansions/script",
        "script", "scripts",
        "repositories",
        // a few parents in case the exe runs from build/Release etc.
        "../Expansions/scripts", "../../Expansions/scripts", "../../../Expansions/scripts",
        "../repositories", "../../repositories", "../../../repositories",
    };
    for (const char* root : roots)
        if (try_open(fs::path(root) / name)) return true;

    // 2) Recursive scan: Expansions first, then repositories.
    for (const char* base : { "expansions", "Expansions", "../expansions", "../Expansions", "../../Expansions",
                              "../../../Expansions",
                              "repositories", "../repositories",
                              "../../repositories", "../../../repositories" }) {
        if (!fs::exists(base, ec)) continue;
        for (auto& e : fs::recursive_directory_iterator(
                 base, fs::directory_options::skip_permission_denied, ec)) {
            if (e.is_regular_file(ec) && e.path().filename() == name)
                if (try_open(e.path())) return true;
        }
    }

    engine::DebugLog("[script] not found: %s (searched Expansions + repositories)\n", name);
    return false;
}


// Draws a texture into the box [dst_min, dst_max] WITHOUT distorting it: the
// image is scaled to fit inside the box preserving its aspect ratio, then
// centered (letterboxed). If no texture, draws a placeholder frame with "?".
// Loading placeholder: a card-shaped well with a soft light band sweeping across
// it (a "skeleton" shimmer), so art that is still streaming in reads as loading
// rather than as missing.
// ── Thumbnail requests ───────────────────────────────────────────────────────
// The list rows and the deck grid draw through textures::GetThumb, which loads
// the small pre-filtered image only (from the on-disk thumbnail cache when it
// can) and never the megapixel card face. These remember the pixel heights those
// two last drew at, because the places that know a batch of cards is about to
// appear — a search finishing, a deck being opened — run outside Render and have
// no layout to measure. Zero until the first frame has drawn.
static int      s_de_list_thumb_h    = 0;
static int      s_de_grid_thumb_h[3] = { 0, 0, 0 };   // main, extra, side
// Look-ahead state for the result list: where it was scrolled to last frame and
// which way it was last moving.
static float    s_de_list_scroll     = -1.0f;
static int      s_de_list_dir        = 1;
// Identity of the result set the disk cache was last asked to warm for.
static uint64_t s_de_warm_sig        = 0;

static void DrawCardSkeleton(ImDrawList* dl, ImVec2 dst_min, ImVec2 dst_max, float alpha) {
    if (alpha <= 0.01f) return;
    float box_w = dst_max.x - dst_min.x;
    float box_h = dst_max.y - dst_min.y;
    // Card aspect (59:86) letterboxed into the box, like the art will be.
    float cw = box_w, ch = box_w * (86.0f / 59.0f);
    if (ch > box_h) { ch = box_h; cw = box_h * (59.0f / 86.0f); }
    ImVec2 a(dst_min.x + (box_w - cw) * 0.5f, dst_min.y + (box_h - ch) * 0.5f);
    ImVec2 b(a.x + cw, a.y + ch);
    const float r = cw * 0.04f;
    dl->AddRectFilled(a, b, theme::U32(theme::HEX_DEEP, 0.85f * alpha), r);
    // Sweep: a band travelling left→right every ~1.1s, phase-shifted by position
    // so a column of placeholders ripples instead of blinking in unison.
    float ph = (float)std::fmod(ImGui::GetTime() * 0.9 + (a.x + a.y) * 0.0015, 1.0);
    float bx = a.x + (ph * 1.6f - 0.3f) * cw;
    float bw = cw * 0.30f;
    float x0 = std::max(a.x, bx - bw), x1 = std::min(b.x, bx + bw);
    if (x1 > x0) {
        ImU32 mid  = theme::U32(theme::HEX_BORDER_LIT, 0.22f * alpha);
        ImU32 edge = theme::U32(theme::HEX_BORDER_LIT, 0.0f);
        float xm = std::min(b.x, std::max(a.x, bx));
        dl->AddRectFilledMultiColor(ImVec2(x0, a.y), ImVec2(xm, b.y), edge, mid, mid, edge);
        dl->AddRectFilledMultiColor(ImVec2(xm, a.y), ImVec2(x1, b.y), mid, edge, edge, mid);
    }
    dl->AddRect(a, b, theme::U32(theme::HEX_BORDER_LIT, 0.55f * alpha), r);
}

static void DrawCardFit(ImDrawList* dl, ImTextureID tex, int tex_w, int tex_h,
                        ImVec2 dst_min, ImVec2 dst_max, bool border = false,
                        float fade = 1.0f) {
    float box_w = dst_max.x - dst_min.x;
    float box_h = dst_max.y - dst_min.y;

    if (!tex || tex_w <= 0 || tex_h <= 0) {
        DrawCardSkeleton(dl, dst_min, dst_max, 1.0f);
        return;
    }
    if (fade < 0.999f) {
        // Art just arrived: cross-fade it in over the placeholder.
        DrawCardSkeleton(dl, dst_min, dst_max, 1.0f - fade);
        float scale = (box_w / tex_w < box_h / tex_h) ? box_w / tex_w : box_h / tex_h;
        float draw_w = tex_w * scale, draw_h = tex_h * scale;
        float ox = dst_min.x + (box_w - draw_w) * 0.5f;
        float oy = dst_min.y + (box_h - draw_h) * 0.5f;
        dl->AddImage(tex, ImVec2(ox, oy), ImVec2(ox + draw_w, oy + draw_h),
                     ImVec2(0, 0), ImVec2(1, 1),
                     IM_COL32(255, 255, 255, (int)(255.0f * fade)));
        if (border) dl->AddRect(dst_min, dst_max, theme::U32(theme::HEX_BORDER));
        return;
    }

    // Fit preserving aspect ratio
    float scale = (box_w / tex_w < box_h / tex_h) ? box_w / tex_w : box_h / tex_h;
    float draw_w = tex_w * scale;
    float draw_h = tex_h * scale;
    float ox = dst_min.x + (box_w - draw_w) * 0.5f;
    float oy = dst_min.y + (box_h - draw_h) * 0.5f;
    dl->AddImage(tex, ImVec2(ox, oy), ImVec2(ox + draw_w, oy + draw_h));
    if (border) dl->AddRect(dst_min, dst_max, theme::U32(theme::HEX_BORDER));
}

// Draws a card thumbnail centered on the mouse cursor as a drag "ghost". Used
// together with ImGuiDragDropFlags_SourceNoPreviewTooltip so the cursor sits at
// the CENTER of the lifted card instead of its top-left corner. Drawn on the
// foreground list each frame of the drag (the source block runs every frame).
static void DrawCenteredDragGhost(ImTextureID tex, float w, float h) {
    if (!tex) return;
    ImVec2 mp = ImGui::GetIO().MousePos;
    ImVec2 a(mp.x - w * 0.5f, mp.y - h * 0.5f);
    ImVec2 b(mp.x + w * 0.5f, mp.y + h * 0.5f);
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    fg->AddRectFilled(ImVec2(a.x + S(2.0f), a.y + S(3.0f)),
                      ImVec2(b.x + S(2.0f), b.y + S(3.0f)), IM_COL32(0,0,0,90), S(3.0f));
    fg->AddImage(tex, a, b);
    fg->AddRect(a, b, theme::U32(theme::HEX_GOLD, 0.6f), S(3.0f), 0, S(1.5f));
}

// ── Undo / redo ──────────────────────────────────────────────────────────────
// Snapshots of the three sections. The stacks are fed by WATCHING the deck, not
// by the places that change it: once a frame UndoTrack compares the sections
// with the copy it took last frame and, if they differ, files that copy as an
// undo step. It is the same bargain DeckSignature makes for the dirty readout —
// there are twenty-odd places that mutate a section (clicks, drags, drops, the
// menu), and a push that one of them forgets is an edit that cannot be undone.
// It also makes one gesture one step: a right-click that adds three copies, or
// a Sort across all three sections, lands as a single undo.
//
// File-static rather than members so the shared screens header is untouched;
// there is exactly one deck editor.
struct DeckSnap { std::vector<DeckEntry> main, extra, side; };
static std::vector<DeckSnap> g_undo, g_redo;
static DeckSnap g_undo_last;            // the deck as of the last frame
static bool     g_undo_resync = true;   // take g_undo_last afresh, record nothing
static const size_t kUndoCap = 100;

static bool SameCards(const std::vector<DeckEntry>& a, const std::vector<DeckEntry>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].id != b[i].id || a[i].count != b[i].count ||
            std::strcmp(a[i].foil, b[i].foil) != 0) return false;
    return true;
}

// A different deck is on the table (loaded, created, deleted, fresh entry).
// Its history is not this one's: both stacks go, and the next UndoTrack adopts
// whatever is there as the starting point instead of recording it as an edit.
static void UndoReset() {
    g_undo.clear();
    g_redo.clear();
    g_undo_resync = true;
}

static void UndoTrack(const std::vector<DeckEntry>& m, const std::vector<DeckEntry>& e,
                      const std::vector<DeckEntry>& s) {
    if (g_undo_resync) {
        g_undo_last.main = m; g_undo_last.extra = e; g_undo_last.side = s;
        g_undo_resync = false;
        return;
    }
    if (SameCards(g_undo_last.main, m) && SameCards(g_undo_last.extra, e) &&
        SameCards(g_undo_last.side, s))
        return;
    g_undo.push_back(std::move(g_undo_last));
    if (g_undo.size() > kUndoCap) g_undo.erase(g_undo.begin());
    g_redo.clear();                     // a new edit ends the redo line
    g_undo_last = DeckSnap{};
    g_undo_last.main = m; g_undo_last.extra = e; g_undo_last.side = s;
}

// One step in either direction: the current deck goes onto `to`, the top of
// `from` becomes the deck. Undo is (g_undo -> g_redo), redo the reverse.
// g_undo_last is moved along with it so UndoTrack does not then mistake the
// restored deck for a fresh edit and wipe the redo stack.
static bool UndoStep(std::vector<DeckSnap>& from, std::vector<DeckSnap>& to,
                     std::vector<DeckEntry>& m, std::vector<DeckEntry>& e,
                     std::vector<DeckEntry>& s) {
    if (from.empty()) return false;
    DeckSnap cur;
    cur.main.swap(m); cur.extra.swap(e); cur.side.swap(s);
    to.push_back(std::move(cur));
    if (to.size() > kUndoCap) to.erase(to.begin());
    DeckSnap snap = std::move(from.back());
    from.pop_back();
    m = snap.main; e = snap.extra; s = snap.side;
    g_undo_last = std::move(snap);
    g_undo_resync = false;
    return true;
}

// ── Per-deck ace card (include/deck_ace.hpp) ─────────────────────────────────
// prefs is "key=value" per line with both sides trimmed, so a deck name goes
// into the key with anything that would break that line swapped out.
static std::string AceKey(const std::string& deck_name) {
    std::string k = "ace_";
    for (char ch : deck_name)
        k.push_back((ch == '=' || ch == '\n' || ch == '\r' || ch == '\t') ? '_' : ch);
    while (k.size() > 4 && k.back() == ' ') k.pop_back();
    return k;
}

namespace deck_ace {

uint32_t Get(const std::string& deck_name) {
    if (deck_name.empty()) return 0;
    const int v = prefs::GetInt(AceKey(deck_name).c_str(), 0);
    return v > 0 ? (uint32_t)v : 0u;
}

void Set(const std::string& deck_name, uint32_t code) {
    if (deck_name.empty()) return;
    // Nothing to clear: do not leave an "ace_<name>=0" line behind for every
    // deck that never had one.
    if (code == 0 && Get(deck_name) == 0) return;
    prefs::SetInt(AceKey(deck_name).c_str(), (int)code);
}

uint32_t ForLastDeck(std::string* foil) {
    if (foil) foil->clear();
    const std::string name = deck_store::GetLastDeck();
    if (name.empty()) return 0;
    const uint32_t ace = Get(name);
    if (ace == 0) return 0;              // no ace chosen: nothing is shown, nothing picked for you
    DeckData d;
    if (!deck_store::Load(name, d)) return 0;
    // An ace that has since been taken out of the deck is not shown: the
    // deck as it is saved now has no ace.
    auto has = [ace](const std::vector<uint32_t>& v) {
        return std::find(v.begin(), v.end(), ace) != v.end();
    };
    if (!(has(d.main) || has(d.extra) || has(d.side))) return 0;
    if (foil) {
        auto pick = [&](const std::vector<uint32_t>& ids, const std::vector<std::string>& keys) {
            for (size_t i = 0; i < ids.size() && i < keys.size() && foil->empty(); ++i)
                if (ids[i] == ace && !keys[i].empty()) *foil = keys[i];
        };
        pick(d.main, d.main_foil); pick(d.extra, d.extra_foil); pick(d.side, d.side_foil);
    }
    return ace;
}

} // namespace deck_ace

// A clickable header for an eased fold (skin::FoldBegin with `fold_id`, called
// by the caller right after, in the same id scope). Toggles *open and returns
// true on the frame it did, so the caller can remember the choice. The hover
// wash, the lit rim and the hand cursor are what say "this row is a control":
// a bare caption with a caret beside it reads as a heading.
static bool FoldHeader(const char* id, const char* fold_id, const char* label,
                       float w, float h, bool* open, const char* badge = nullptr) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + w, p.y + h);
    ImGui::PushID(id);
    const bool hit = ImGui::InvisibleButton("##foldhead", ImVec2(w, h));
    const bool hot = ImGui::IsItemHovered();
    const float ht = skin::Anim(ImGui::GetItemID(), hot);
    ImGui::PopID();
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (hit && open) *open = !*open;
    const bool is_open = open ? *open : true;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, q, theme::U32(theme::HEX_BLACK, 0.22f), S(3.0f));
    if (ht > 0.0f)
        dl->AddRectFilled(p, q, theme::U32(theme::HEX_DP_GOLD_HI, 0.10f * ht), S(3.0f));
    dl->AddRect(p, q, skin::LerpCol(theme::U32(theme::HEX_DP_GOLD, 0.24f),
                                    theme::U32(theme::HEX_DP_GOLD_HI, 0.75f), ht),
                S(3.0f), 0, S(1.0f));

    const float cy = p.y + h * 0.5f;
    skin::FoldChevron(dl, ImVec2(p.x + S(10.0f), cy), S(8.0f),
                      theme::U32(theme::HEX_DP_GOLD_HI, 1.0f),
                      skin::FoldT(fold_id, is_open));

    ImFont* f = fonts::Body ? fonts::Body : ImGui::GetFont();
    dl->AddText(f, S(12.0f), ImVec2(p.x + S(20.0f), cy - S(6.0f)),
                skin::LerpCol(theme::U32(theme::HEX_DP_MUTED, 1.0f),
                              theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), ht), label);
    if (badge && badge[0]) {
        const float bw = f->CalcTextSizeA(S(11.0f), FLT_MAX, 0.0f, badge).x;
        // Only when it clears the caption: a badge drawn over the label helps
        // nobody, and the description header is narrow.
        const float lw = f->CalcTextSizeA(S(12.0f), FLT_MAX, 0.0f, label).x;
        if (p.x + S(20.0f) + lw + S(8.0f) < q.x - S(8.0f) - bw)
            dl->AddText(f, S(11.0f), ImVec2(q.x - S(8.0f) - bw, cy - S(5.5f)),
                        theme::U32(theme::HEX_DP_DIM, 1.0f), badge);
    }
    return hit;
}

// Forward declaration (defined later) so rename/save can use it.
static DeckData BuildDeckData(const char* name,
                              const std::vector<DeckEntry>& main,
                              const std::vector<DeckEntry>& extra,
                              const std::vector<DeckEntry>& side);

static const char* kBanlists[] = { "2026" };

// ── Card type data (real Yu-Gi-Oh typings) ───────────────────────────────────
static const char* kCategories[]  = { "All", "Monster", "Spell", "Trap" };
static const char* kMonsterTypes[] = {
    "All", "Normal", "Effect", "Ritual", "Fusion", "Synchro", "Xyz",
    "Pendulum", "Link", "Tuner", "Flip", "Toon", "Spirit", "Union", "Gemini",
    // Kaidan custom typing. APPENDED, not inserted: card_db.cpp's SubtypeMask()
    // maps this dropdown BY INDEX, so slotting it next to the other ability types
    // would silently re-point every filter after it.
    "Astral", "Manifest", "Ambush"
};
static const char* kSpellTypes[] = {
    "All", "Normal", "Quick-Play", "Continuous", "Equip", "Field", "Ritual"
};
static const char* kTrapTypes[] = { "All", "Normal", "Continuous", "Counter" };
static const char* kNoTypes[]   = { "All" };
static const char* kAttributes[] = {
    "All", "DARK", "LIGHT", "EARTH", "WATER", "FIRE", "WIND", "DIVINE"
};

// Limit / legality filter (matches EdoPro's Limit dropdown)

static const char** SubtypesFor(int cat, int& count_out) {
    switch (cat) {
        case 1: count_out = IM_ARRAYSIZE(kMonsterTypes); return kMonsterTypes;
        case 2: count_out = IM_ARRAYSIZE(kSpellTypes);   return kSpellTypes;
        case 3: count_out = IM_ARRAYSIZE(kTrapTypes);    return kTrapTypes;
        default: count_out = IM_ARRAYSIZE(kNoTypes);     return kNoTypes;
    }
}

// ── Lifecycle ────────────────────────────────────────────────────────────────
void ScreenDeckEditor::OnEnter() {
    // Autoscroll never survives leaving the screen. It is latched by a click and
    // released by one, so a session that ended with it on (Test Hand, Escape,
    // anything that is not a click on the list) would come back to a list that
    // scrolls on its own with the marker nowhere on screen to explain it. Before
    // the resume branch below, because that branch returns early.
    autoscroll_ = skin::Autoscroll{};
    exit_dialog_leaving_ = false;
    show_switch_dialog_ = false;
    // Returning from a Test Hand / Test Duel: keep the working deck EXACTLY as it
    // was, including unsaved changes, and keep the search results and scroll state
    // so the user lands back where they left off. Only leaving the editor to the
    // main menu discards unsaved work (a fresh entry re-runs the reset below and
    // reloads the last SAVED deck).
    if (resume_after_test_) {
        resume_after_test_ = false;
        // Re-warm the art. The texture cache sweeps card art that has gone
        // unused for 30 s, and a test hand is usually longer than that, so the
        // deck comes back to a grid of "?" while sixty cards re-decode one draw
        // call at a time. Queueing them all here, the frame BEFORE the grid
        // draws, puts every decode on the worker threads at once — the same
        // thing LoadDeckByIndex does when a deck is opened. (Round 211.)
        //
        // Thumbnails now, not full faces: that is all the grid and the list
        // draw, and with the disk cache they are back within a frame or two.
        // The heights are the ones those views last drew at, which on this path
        // (coming BACK to the editor) are always known.
        if (s_de_grid_thumb_h[0] > 0)
            for (const auto& e : main_cards_)  textures::PreloadThumbAsync(e.id, s_de_grid_thumb_h[0]);
        if (s_de_grid_thumb_h[1] > 0)
            for (const auto& e : extra_cards_) textures::PreloadThumbAsync(e.id, s_de_grid_thumb_h[1]);
        if (s_de_grid_thumb_h[2] > 0)
            for (const auto& e : side_cards_)  textures::PreloadThumbAsync(e.id, s_de_grid_thumb_h[2]);
        return;
    }
    std::strcpy(deck_name_, "Untitled Deck");
    std::memset(search_buf_,  0, sizeof(search_buf_));
    std::memset(saveas_name_, 0, sizeof(saveas_name_));
    banlist_idx_ = 0;
    deck_idx_    = 0;
    main_cards_.clear();
    extra_cards_.clear();
    side_cards_.clear();
    UndoReset();     // a fresh entry starts a fresh history (the resume path above keeps it)

    category_idx_  = 0;
    subtype_idx_   = 0;
    attribute_idx_ = 0;
    std::memset(atk_min_, 0, sizeof(atk_min_));
    std::memset(atk_max_, 0, sizeof(atk_max_));
    std::memset(def_min_, 0, sizeof(def_min_));
    std::memset(def_max_, 0, sizeof(def_max_));
    std::memset(level_buf_, 0, sizeof(level_buf_));
    std::memset(link_buf_, 0, sizeof(link_buf_));

    show_delete_dialog_ = false;
    show_saveas_dialog_ = false;
    show_rename_dialog_ = false;
    show_testsettings_dialog_ = false;
    show_exit_dialog_ = false;
    exit_dialog_leaving_ = false;
    sort_mode_ = 0;
    cdb_idx_   = 0;

    LoadTestSettings();

    // Restore the cached Repo / Cdb / Sort scope (overrides the resets above).
    LoadSearchPrefs();
    // Those were just resolved by name against the CURRENT card list; start
    // tracking from here rather than re-mapping from names held over from the
    // last visit.
    filter_db_gen_ = 0;

    search_results_.clear();
    search_done_ = false;

    RefreshSavedDecks();
    newdeck_open_ = false;
    newdeck_name_[0] = '\0';
    MarkDeckSaved();

    // Restore the last deck the user had open (persists across game restarts).
    std::string last = deck_store::GetLastDeck();
    if (!last.empty()) {
        for (int i = 0; i < (int)saved_decks_.size(); ++i)
            if (saved_decks_[i] == last) { LoadDeckByIndex(i); break; }
    }
}

int ScreenDeckEditor::MainCount()  const { int n=0; for (auto&e:main_cards_)  n+=e.count; return n; }
int ScreenDeckEditor::ExtraCount() const { int n=0; for (auto&e:extra_cards_) n+=e.count; return n; }
int ScreenDeckEditor::SideCount()  const { int n=0; for (auto&e:side_cards_)  n+=e.count; return n; }

// ── Search ───────────────────────────────────────────────────────────────────
static int ParseIntOr(const char* s, int fallback) {
    if (!s || s[0] == '\0') return fallback;
    return std::atoi(s);
}

void ScreenDeckEditor::RunSearch() {
    SearchFilter f;
    f.name      = search_buf_;
    f.category  = category_idx_;
    f.race      = race_idx_;
    f.subtype   = subtype_idx_;
    f.attribute = attribute_idx_;
    f.atk_min   = ParseIntOr(atk_min_, -1);
    f.atk_max   = ParseIntOr(atk_max_, -1);
    f.def_min   = ParseIntOr(def_min_, -1);
    f.def_max   = ParseIntOr(def_max_, -1);
    f.level     = ParseIntOr(level_buf_, -1);
    f.link      = ParseIntOr(link_buf_, -1);
    // (After a card-list reload the indices were already re-found by name at
    // the top of Render — see SyncFilterNames.) Guard the range regardless.
    if (repo_idx_ < 0 || repo_idx_ >= (int)card_db::Sources().size()) repo_idx_ = 0;
    if (cdb_idx_  < 0 || cdb_idx_  >= (int)card_db::Cdbs().size())    cdb_idx_  = 0;
    f.source    = repo_idx_;   // 0 = Your Cards (Expansions); 1.. = repository folder
    f.cdb       = cdb_idx_;    // 0 = All Files; 1.. = a specific .cdb (overrides source)
    f.regex     = prefs::GetBool("deckedit_regex", false);

    search_results_ = card_db::Search(f);
    search_db_gen_  = card_db::Generation();   // these pointers belong to THIS load
    search_done_    = true;
    ApplySearchSort();

    // Prefetch the head of the result list — as THUMBNAILS. This used to queue
    // the full card face for the first 80 results: eighty megapixel decodes and
    // ~300MB of uploads for a list that draws each card a few dozen pixels tall,
    // all of it in the same queue as the small images the rows were waiting on.
    // The rows only need the small one. (The list's own look-ahead takes over
    // from the first frame; this just gets the top rows moving a frame sooner.)
    if (s_de_list_thumb_h > 0) {
        int prefetch = (int)search_results_.size();
        if (prefetch > 24) prefetch = 24;
        for (int i = 0; i < prefetch; ++i)
            textures::PreloadThumbAsync(search_results_[(size_t)i]->id, s_de_list_thumb_h);
    }
    // A new result set: have the list re-issue its disk-cache warm-up (and with
    // it cancel the one for the results just replaced) on its next frame.
    s_de_warm_sig    = 0;
    s_de_list_scroll = -1.0f;
}

void ScreenDeckEditor::ApplySearchSort() {
    card_db::SortCards(search_results_,
        static_cast<card_db::SortMode>(sort_mode_));
}

// Sort a deck section in place by the canonical standard order.
static void SortDeckSection(std::vector<DeckEntry>& cards) {
    std::stable_sort(cards.begin(), cards.end(),
        [](const DeckEntry& a, const DeckEntry& b) {
            const Card* ca = card_db::Find(a.id);
            const Card* cb = card_db::Find(b.id);
            if (!ca || !cb) return a.id < b.id;
            return card_db::StandardLessPublic(ca, cb);
        });
}

void ScreenDeckEditor::SortDeck() {
    SortDeckSection(main_cards_);
    SortDeckSection(extra_cards_);
    SortDeckSection(side_cards_);
}

// ── Deck share codes ─────────────────────────────────────────────────────────
// Copy: the working deck as a code, on the clipboard. Import: a code becomes a
// NEW saved deck (never written over the one being edited), sorted.
void ScreenDeckEditor::CopyShareCode() {
    DeckData d = BuildDeckData(deck_name_, main_cards_, extra_cards_, side_cards_);
    if (d.main.empty() && d.extra.empty() && d.side.empty()) {
        ShowToast("The deck is empty - add some cards first");
        return;
    }
    const std::string code = deck_code::Encode(d);
    ImGui::SetClipboardText(code.c_str());
    ShowToast("Share code copied - paste it to a friend");
}

void ScreenDeckEditor::ImportShareCode() {
    DeckData d;
    std::string err;
    if (!deck_code::Decode(import_code_, d, &err)) { import_err_ = err; return; }

    // A name nobody has used yet: what was typed, or "... 2", "... 3".
    std::string base = import_name_;
    while (!base.empty() && base.front() == ' ') base.erase(base.begin());
    while (!base.empty() && base.back() == ' ') base.pop_back();
    if (base.empty()) base = "Imported Deck";
    // Room for a " 999" suffix inside the 63 bytes a deck name holds. A name at
    // the limit used to get " 2" appended, which SaveCurrentAs then cut off
    // again — saving straight over the existing deck of that name. Cut on a
    // character boundary, never through a UTF-8 sequence.
    {
        const size_t kMaxBase = sizeof(deck_name_) - 1 - 4;
        if (base.size() > kMaxBase) {
            size_t cut = kMaxBase;
            while (cut > 0 && ((unsigned char)base[cut] & 0xC0) == 0x80) --cut;
            base.resize(cut);
            while (!base.empty() && base.back() == ' ') base.pop_back();
            if (base.empty()) base = "Imported Deck";
        }
    }
    auto taken = [&](const std::string& n) {
        for (const auto& sd : saved_decks_) {
            if (sd.size() != n.size()) continue;
            bool same = true;
            for (size_t k = 0; k < n.size(); ++k)
                if (std::tolower((unsigned char)sd[k]) != std::tolower((unsigned char)n[k])) { same = false; break; }
            if (same) return true;
        }
        return false;
    };
    std::string name = base;
    for (int n = 2; taken(name) && n < 1000; ++n) name = base + " " + std::to_string(n);

    int unknown = 0;
    auto build = [&](std::vector<DeckEntry>& out, const std::vector<uint32_t>& ids) {
        out.clear();
        for (uint32_t id : ids) {
            DeckEntry e; e.id = id; e.count = 1;
            const Card* c = card_db::Find(id);
            if (c) std::snprintf(e.name, sizeof(e.name), "%s", c->name.c_str());
            else { std::snprintf(e.name, sizeof(e.name), "Unknown #%u", id); ++unknown; }
            out.push_back(e);
        }
        SortDeckSection(out);
    };
    build(main_cards_,  d.main);
    build(extra_cards_, d.extra);
    build(side_cards_,  d.side);
    UndoReset();                       // a different deck, not an edit of the last one
    SaveCurrentAs(name.c_str());
    skin::DpModalClose(show_import_dialog_);
    import_code_[0] = '\0';
    if (unknown > 0)
        ShowToast("Imported \"" + name + "\" - " + std::to_string(unknown) +
                  " card(s) are not in your card database (a card repository may be missing)");
    else
        ShowToast("Imported \"" + name + "\"");
}

void ScreenDeckEditor::RenameCurrent(const char* new_name) {
    if (!new_name || new_name[0] == '\0') return;
    // The ace is stored under the deck's name, so it has to move with it.
    // Applied at the foot of the function, once deck_name_ holds the new name.
    const std::string ace_from = deck_name_;

    // If a saved deck is selected, rename its file (save-as new, delete old).
    if (deck_idx_ >= 0 && deck_idx_ < (int)saved_decks_.size()) {
        std::string old_name = saved_decks_[deck_idx_];
        std::strncpy(deck_name_, new_name, sizeof(deck_name_) - 1);
        deck_name_[sizeof(deck_name_) - 1] = '\0';
        DeckData d = BuildDeckData(deck_name_, main_cards_, extra_cards_, side_cards_);
        deck_store::Save(d);
        if (old_name != deck_name_) deck_store::Delete(old_name);
        RefreshSavedDecks();
        for (int i = 0; i < (int)saved_decks_.size(); ++i)
            if (saved_decks_[i] == deck_name_) { deck_idx_ = i; break; }
    } else {
        // No saved deck yet — just rename the working deck.
        std::strncpy(deck_name_, new_name, sizeof(deck_name_) - 1);
        deck_name_[sizeof(deck_name_) - 1] = '\0';
    }

    if (ace_from != deck_name_) {
        deck_ace::Set(deck_name_, deck_ace::Get(ace_from));
        deck_ace::Set(ace_from, 0);
    }
}

// Count how many copies of a given card id exist across ALL three decks. Copies
// are counted by EFFECTIVE id: alternate artworks (alias within ±10) share their
// base card's 3-copy limit, exactly like EdoPro. So passing any printing of a card
// tallies every printing of it across the decks.
static uint32_t EffId(uint32_t id) {
    const Card* c = card_db::Find(id);
    return c ? c->effectiveId() : id;
}
static int CopiesOf(uint32_t id,
                    const std::vector<DeckEntry>& a,
                    const std::vector<DeckEntry>& b,
                    const std::vector<DeckEntry>& c) {
    uint32_t key = EffId(id);
    int n = 0;
    for (auto& e : a) if (EffId(e.id) == key) n += e.count;
    for (auto& e : b) if (EffId(e.id) == key) n += e.count;
    for (auto& e : c) if (EffId(e.id) == key) n += e.count;
    return n;
}

// Drag-drop payload for reordering a card stack within its own deck section.
// `section` is 0=main, 1=extra, 2=side; `entry` is the index into that section's
// DeckEntry vector. A reorder only applies when the drop lands in the SAME
// section it was picked up from.
struct ReorderPayload { int section; int entry; };

// Move the DeckEntry at index `from` to index `to` (insertion index in the
// ORIGINAL vector ordering). Used to let the player pre-arrange deck order by
// dragging stacks between others; the manual order is what gets saved.
static void MoveDeckEntry(std::vector<DeckEntry>& v, int from, int to) {
    int n = (int)v.size();
    if (from < 0 || from >= n) return;
    if (to < 0) to = 0;
    if (to > n) to = n;
    if (to == from || to == from + 1) return;   // dropped onto itself → no change
    DeckEntry e = v[from];
    v.erase(v.begin() + from);
    if (to > from) --to;                          // erase shifted later indices left
    if (to > (int)v.size()) to = (int)v.size();
    v.insert(v.begin() + to, e);
}

// Place a single copy of `c`. Honors the 3-of cap across the whole deck. The
// card goes to its PREFERRED section (Extra-deck monsters → Extra, everything
// else → Main); if that section is full, it OVERFLOWS into the Side deck. If the
// side is also full, nothing happens. Returns true iff a copy was placed.
bool ScreenDeckEditor::AddOneCopyWithOverflow(const Card* c) {
    if (!c) return false;
    if (CopiesOf(c->id, main_cards_, extra_cards_, side_cards_) >= 3) return false;

    bool extra_type = c->isExtraDeck();
    std::vector<DeckEntry>* pref = extra_type ? &extra_cards_ : &main_cards_;
    int pref_cap = extra_type ? kMaxExtra : kMaxMain;

    auto count_of = [](std::vector<DeckEntry>* v) {
        int n = 0; for (auto& e : *v) n += e.count; return n;
    };
    // Each copy is its own entry (count == 1). To keep newly-added copies tidy,
    // a new copy is inserted right AFTER the last existing copy of the same card
    // if one is present; otherwise it's appended. The player can then drag it
    // anywhere. (Never merge into a stack — that would make copies inseparable.)
    auto add_to = [&](std::vector<DeckEntry>* v) -> bool {
        DeckEntry e;
        e.id = c->id;
        std::snprintf(e.name, sizeof(e.name), "%s", c->name.c_str());
        e.count = 1;
        int last_same = -1;
        for (int i = 0; i < (int)v->size(); ++i) if ((*v)[i].id == c->id) last_same = i;
        if (last_same >= 0) v->insert(v->begin() + last_same + 1, e);
        else                v->push_back(e);
        return true;
    };

    if (count_of(pref) < pref_cap)            return add_to(pref);      // preferred has room
    if (count_of(&side_cards_) < kMaxSide)    return add_to(&side_cards_); // overflow → side
    return false;                                                       // everything full
}

void ScreenDeckEditor::AddCardToDeck(const Card* c) {
    // Left-click add: a single copy, with Main/Extra → Side overflow.
    AddOneCopyWithOverflow(c);
}

void ScreenDeckEditor::AddMaxCopies(const Card* c) {
    if (!c) return;
    // Add up to the standard 3-of limit. Each copy uses the same overflow path,
    // and AddOneCopyWithOverflow stops returning true once the 3-of cap is hit or
    // both the preferred section and the Side deck are full — so we place "the max
    // that fits" rather than forcing 3.
    for (int i = 0; i < 3; ++i)
        if (!AddOneCopyWithOverflow(c)) break;
}

// Add a card to a SPECIFIC section (0=main,1=extra,2=side), used by drag-and-drop
// into a section's empty space. Respects the 3-copy rule, section caps, and the
// extra-deck routing constraint (extra-deck monsters reroute to Extra; non-extra
// reroute out of Extra). Appends as its own entry (no count-merging).
void ScreenDeckEditor::AddCardToDeckSection(const Card* c, int section) {
    if (!c) return;
    if (CopiesOf(c->id, main_cards_, extra_cards_, side_cards_) >= 3) return;

    bool extra_type = c->isExtraDeck();
    std::vector<DeckEntry>* target = nullptr;
    int cap = 0;

    if (section == 0) {            // Main
        if (extra_type) { target = &extra_cards_; cap = kMaxExtra; } // reroute
        else            { target = &main_cards_;  cap = kMaxMain;  }
    } else if (section == 1) {     // Extra
        if (!extra_type) { target = &main_cards_; cap = kMaxMain; }  // reroute
        else             { target = &extra_cards_; cap = kMaxExtra; }
    } else {                       // Side — anything allowed
        target = &side_cards_; cap = kMaxSide;
    }

    int cur = 0; for (auto& e : *target) cur += e.count;
    if (cur >= cap) return;

    DeckEntry e;
    e.id = c->id;
    std::snprintf(e.name, sizeof(e.name), "%s", c->name.c_str());
    e.count = 1;
    target->push_back(e);
}

// Validated positional insert (no rerouting). Used when a search card is dropped
// directly ONTO a position among the deck cards.
bool ScreenDeckEditor::InsertCardAt(int section, int index, const Card* c) {
    if (!c) return false;
    if (CopiesOf(c->id, main_cards_, extra_cards_, side_cards_) >= 3) return false;

    bool extra_type = c->isExtraDeck();
    std::vector<DeckEntry>* target = nullptr;
    int cap = 0;
    if (section == 1) {                  // Extra — only extra-deck monsters
        if (!extra_type) return false;
        target = &extra_cards_; cap = kMaxExtra;
    } else if (section == 2) {           // Side — anything
        target = &side_cards_;  cap = kMaxSide;
    } else {                             // Main — no extra-deck monsters
        if (extra_type) return false;
        target = &main_cards_;  cap = kMaxMain;
    }

    int cur = 0; for (auto& e : *target) cur += e.count;
    if (cur >= cap) return false;

    DeckEntry e;
    e.id = c->id;
    std::snprintf(e.name, sizeof(e.name), "%s", c->name.c_str());
    e.count = 1;
    if (index < 0 || index > (int)target->size()) target->push_back(e);
    else                                          target->insert(target->begin() + index, e);
    return true;
}

// Move ONE copy of a DeckEntry between sections (the fix that lets you drag cards
// from the Side deck into Main/Extra, and freely between any sections). Total
// copies across the deck don't change, so the 3-of cap needn't be re-checked —
// only the target section's type rule and capacity. If the source entry holds
// several copies, just one is peeled off; the rest stay where they are.
bool ScreenDeckEditor::MoveEntryAcrossSections(int from_section, int from_entry,
                                               int to_section, int to_index) {
    if (from_section == to_section) return false;
    auto vec = [&](int s) -> std::vector<DeckEntry>* {
        return s == 0 ? &main_cards_ : s == 1 ? &extra_cards_
             : s == 2 ? &side_cards_ : nullptr;
    };
    std::vector<DeckEntry>* src = vec(from_section);
    std::vector<DeckEntry>* dst = vec(to_section);
    if (!src || !dst) return false;
    if (from_entry < 0 || from_entry >= (int)src->size()) return false;

    DeckEntry& srcent = (*src)[from_entry];
    const Card* mc = card_db::Find(srcent.id);
    bool extra_type = mc && mc->isExtraDeck();
    // Eligibility mirrors InsertCardAt: Main takes no extra-deck monsters, Extra
    // takes only extra-deck monsters, Side takes anything.
    if (to_section == 0 && extra_type)  return false;
    if (to_section == 1 && !extra_type) return false;

    int cap = (to_section == 0) ? kMaxMain : (to_section == 1) ? kMaxExtra : kMaxSide;
    int cur = 0; for (auto& e : *dst) cur += e.count;
    if (cur + 1 > cap) return false;                // no room for one more

    // Build the single moved copy first (srcent is about to be invalidated).
    DeckEntry moved;
    moved.id = srcent.id;
    std::snprintf(moved.name, sizeof(moved.name), "%s", srcent.name);
    std::snprintf(moved.foil, sizeof(moved.foil), "%s", srcent.foil);
    moved.count = 1;

    // Peel one copy off the source: drop the count, erase the entry if it empties.
    if (srcent.count > 1) srcent.count -= 1;
    else                  src->erase(src->begin() + from_entry);

    int ti = to_index;
    if (ti < 0) ti = 0;
    if (ti > (int)dst->size()) ti = (int)dst->size();
    dst->insert(dst->begin() + ti, moved);
    return true;
}
void ScreenDeckEditor::RefreshSavedDecks() {
    saved_decks_ = deck_store::List();
}

// ── Search-scope persistence (Repo + Cdb + Sort), cached next to the exe ───────
// Saved by name so the choice survives a re-scan that reorders the lists.
void ScreenDeckEditor::SaveSearchPrefs() {
    std::ofstream f(prefs::ConfigPath("deckedit.cfg"), std::ios::out | std::ios::trunc);
    if (!f.is_open()) return;
    const auto& srcs = card_db::Sources();
    const auto& cdbs = card_db::Cdbs();
    f << "repo=" << ((repo_idx_ >= 0 && repo_idx_ < (int)srcs.size()) ? srcs[repo_idx_] : "All Repos") << "\n";
    f << "cdb="  << ((cdb_idx_  >= 0 && cdb_idx_  < (int)cdbs.size()) ? cdbs[cdb_idx_] : "All Files") << "\n";
    f << "sort=" << sort_mode_ << "\n";
    // The toolbar's BAN LIST. Nothing reads it yet (no banlist data), but a
    // choice that is not remembered reads as a control that does nothing at
    // all — and this is the one place a banlist will be read from when it lands.
    f << "banlist=" << banlist_idx_ << "\n";
}

void ScreenDeckEditor::LoadSearchPrefs() {
    std::ifstream f(prefs::ConfigPath("deckedit.cfg"));
    if (!f.is_open()) return;
    std::string repo_name, cdb_name; int sort = sort_mode_;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if      (k == "repo") repo_name = v;
        else if (k == "cdb")  cdb_name  = v;
        else if (k == "sort") sort = std::atoi(v.c_str());
        else if (k == "banlist") {
            int b = std::atoi(v.c_str());
            if (b < 0) b = 0;
            if (b >= IM_ARRAYSIZE(kBanlists)) b = IM_ARRAYSIZE(kBanlists) - 1;
            banlist_idx_ = b;
        }
    }
    // Resolve names to current indices (card_db is loaded at startup). Anything
    // that no longer exists falls back to the "all" entry at index 0.
    const auto& srcs = card_db::Sources();
    const auto& cdbs = card_db::Cdbs();
    repo_idx_ = 0;
    for (int i = 0; i < (int)srcs.size(); ++i) if (srcs[i] == repo_name) { repo_idx_ = i; break; }
    cdb_idx_ = 0;
    for (int i = 0; i < (int)cdbs.size(); ++i) if (cdbs[i] == cdb_name)  { cdb_idx_ = i; break; }
    if (sort < 0) sort = 0;
    if (sort > 4) sort = 4;
    sort_mode_ = sort;
}

// ── Hand-test settings persistence (cached next to the exe) ───────────────────
void ScreenDeckEditor::SaveTestSettings() {
    std::ofstream f(prefs::ConfigPath("handtest.cfg"), std::ios::out | std::ios::trunc);
    if (!f.is_open()) return;
    f << "no_opponent=" << (test_no_opponent_ ? 1 : 0) << "\n";
    f << "no_shuffle="  << (test_no_shuffle_  ? 1 : 0) << "\n";
    f << "hand_size="   << test_hand_size_   << "\n";
}

void ScreenDeckEditor::LoadTestSettings() {
    std::ifstream f(prefs::ConfigPath("handtest.cfg"));
    if (!f.is_open()) return;
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        int val = std::atoi(v.c_str());
        if      (k == "no_opponent") test_no_opponent_ = (val != 0);
        else if (k == "no_shuffle")  test_no_shuffle_  = (val != 0);
        else if (k == "hand_size")   test_hand_size_   = (val < 1 ? 1 : (val > 10 ? 10 : val));
    }
}

void ScreenDeckEditor::StartTestHand(App& app) {
    SaveTestSettings();

    // Expand the in-memory stacks into flat id lists (with duplicates).
    std::vector<uint32_t> main_ids, extra_ids;
    for (auto& e : main_cards_)  for (int i=0;i<e.count;++i) main_ids.push_back(e.id);
    for (auto& e : extra_cards_) for (int i=0;i<e.count;++i) extra_ids.push_back(e.id);

    if (main_ids.empty()) return;   // nothing to test

    // This deck's foils, for the duel to hand out to the right copies.
    {
        duel::ClearDeckFoils();
        std::vector<uint32_t> ids; std::vector<std::string> keys;
        for (const auto* sec : { &main_cards_, &extra_cards_, &side_cards_ })
            for (const auto& e : *sec)
                for (int i = 0; i < e.count; ++i) { ids.push_back(e.id); keys.push_back(e.foil); }
        duel::RegisterDeckFoils(ids, keys);
    }

    // Everything below runs one frame from now, behind a black curtain that this
    // frame will present — see App::RequestTransition.
    //
    // The split point is chosen so that the only work left OUTSIDE the curtain is
    // work that can decide "actually, no": the empty-deck check above returns
    // without ever raising it, so an empty deck stays a silent no-op rather than
    // a black flash. Everything expensive — the shuffle, OCG_CreateDuel, and the
    // Lua compile per distinct passcode — is inside.
    //
    // `this` is captured raw because the screen is a permanently-owned singleton
    // in app.cpp's g_screens array; it cannot be destroyed between the request
    // and the run. The id vectors are captured BY VALUE: they are locals of this
    // function and would be long gone by the time the lambda fires.
    App* papp = &app;
    app.RequestTransition([this, papp, main_ids, extra_ids]() {
        // Prefer the REAL rules core when it's available: it draws the opening
        // hands and owns the board. EngineReset() (inside StartDuel) wipes the
        // state first, then parsed MSG_DRAW etc. populate it. Fall back to the
        // local static hand-test only when the core isn't built in.
        bool engine_ok = false;
        if (engine::CoreAvailable()) {
            engine::StartOptions eo;
            eo.main_deck     = main_ids;
            eo.extra_deck    = extra_ids;
            eo.opp_main      = main_ids;   // mirror deck for the opponent in tests
            eo.opp_extra     = extra_ids;
            eo.starting_hand = test_hand_size_;
            eo.no_shuffle    = test_no_shuffle_;
            eo.no_opponent   = test_no_opponent_;
            // Nothing of an online duel played before this may carry into it.
            engine::SetNetRole(0);
            engine_ok = engine::StartDuel(eo);
        }

        if (!engine_ok) {
            // Fallback: local static simulation (no real rules). Note this path
            // ALWAYS succeeds, so the hand test always reaches the duel screen —
            // the curtain's auto-cancel (action ran, screen unchanged) is for the
            // LAN paths, which really can fail.
            duel::StartHandTest(main_ids, extra_ids,
                                test_no_opponent_, test_no_shuffle_, test_hand_size_);
        }

        // Keep the editor's state across the round trip (see OnEnter).
        resume_after_test_ = true;
        papp->GoTo(Screen::Duel);
    });
}

// Convert our in-memory DeckEntry lists into a DeckData of real card ids.
static DeckData BuildDeckData(const char* name,
                              const std::vector<DeckEntry>& main,
                              const std::vector<DeckEntry>& extra,
                              const std::vector<DeckEntry>& side) {
    DeckData d;
    d.name = name;
    auto fill = [](std::vector<uint32_t>& out, std::vector<std::string>& foil,
                   const std::vector<DeckEntry>& src) {
        bool any = false;
        for (auto& e : src)
            for (int i = 0; i < e.count; ++i) {
                out.push_back(e.id);
                foil.push_back(e.foil);
                any |= e.foil[0] != '\0';
            }
        if (!any) foil.clear();
    };
    fill(d.main,  d.main_foil,  main);
    fill(d.extra, d.extra_foil, extra);
    fill(d.side,  d.side_foil,  side);
    return d;
}

// ── Unsaved-changes signature ────────────────────────────────────────────────
// FNV-1a over the deck name and every card id in every section, IN ORDER. Order
// matters because a drag-reorder is a real change the player will want saved.
// Recomputed once a frame over ~90 ids, which is nothing, and it needs no
// cooperation from the twenty-odd places that mutate a section — a dirty FLAG
// that one of them forgets to set reads to the player as lost work.
uint64_t ScreenDeckEditor::DeckSignature() const {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (i * 8)) & 0xFFu;
            h *= 1099511628211ull;
        }
    };
    for (const char* p = deck_name_; *p; ++p) mix((uint64_t)(unsigned char)*p);
    const std::vector<DeckEntry>* secs[3] = { &main_cards_, &extra_cards_, &side_cards_ };
    for (int sidx = 0; sidx < 3; ++sidx) {
        mix(0xFFFFFFFFull + (uint64_t)sidx);       // section separator
        for (const auto& e : *secs[sidx]) {
            mix(e.id);
            mix((uint64_t)e.count);
            for (const char* f = e.foil; *f; ++f) mix((uint64_t)(unsigned char)*f);
        }
    }
    return h;
}

// "+ New Deck": empty the working deck, name it, write it out, select it.
void ScreenDeckEditor::CreateNewDeck(const char* name) {
    if (!name || name[0] == '\0') return;
    main_cards_.clear(); extra_cards_.clear(); side_cards_.clear();
    // A new deck, not an edit of the old one: Ctrl+Z must not bring the previous
    // deck's cards back under the new name.
    UndoReset();
    SaveCurrentAs(name);         // names, saves, refreshes the list and selects it
}

void ScreenDeckEditor::SaveCurrentAs(const char* new_name) {
    if (!new_name || new_name[0] == '\0') return;
    const std::string prev_name = deck_name_;
    std::strncpy(deck_name_, new_name, sizeof(deck_name_) - 1);
    deck_name_[sizeof(deck_name_) - 1] = '\0';

    DeckData d = BuildDeckData(deck_name_, main_cards_, extra_cards_, side_cards_);
    deck_store::Save(d);

    // The ace is kept per deck NAME, so a copy under a new name takes it along —
    // but only if the card is actually in what was just written. "+ New Deck"
    // comes through here with an empty deck and must not inherit the old one's.
    if (prev_name != deck_name_) {
        uint32_t carry = deck_ace::Get(prev_name);
        if (carry != 0 &&
            std::find(d.main.begin(),  d.main.end(),  carry) == d.main.end()  &&
            std::find(d.extra.begin(), d.extra.end(), carry) == d.extra.end() &&
            std::find(d.side.begin(),  d.side.end(),  carry) == d.side.end())
            carry = 0;
        deck_ace::Set(deck_name_, carry);
    }

    RefreshSavedDecks();
    // Select the newly-saved deck in the dropdown
    for (int i = 0; i < (int)saved_decks_.size(); ++i)
        if (saved_decks_[i] == deck_name_) { deck_idx_ = i; break; }
    deck_store::SetLastDeck(deck_name_);
    MarkDeckSaved();
    ShowToast(std::string("Saved  \"") + deck_name_ + "\"");
}

void ScreenDeckEditor::SaveCurrent() {
    // Save over the current deck name (no prompt). If never named, behaves like Save As.
    if (deck_name_[0] == '\0') return;
    DeckData d = BuildDeckData(deck_name_, main_cards_, extra_cards_, side_cards_);
    deck_store::Save(d);
    RefreshSavedDecks();
    for (int i = 0; i < (int)saved_decks_.size(); ++i)
        if (saved_decks_[i] == deck_name_) { deck_idx_ = i; break; }
    deck_store::SetLastDeck(deck_name_);
    MarkDeckSaved();
    ShowToast("Deck Saved");
}

void ScreenDeckEditor::LoadDeckByIndex(int idx) {
    if (idx < 0 || idx >= (int)saved_decks_.size()) return;
    DeckData d;
    if (!deck_store::Load(saved_decks_[idx], d)) return;

    std::strncpy(deck_name_, d.name.c_str(), sizeof(deck_name_) - 1);
    deck_name_[sizeof(deck_name_) - 1] = '\0';

    // Resolve each card id to its real name via the loaded DB. Each card is its
    // OWN entry (no count-merging): the editor keeps a flat, ordered list so the
    // player can drag individual copies into any position and the saved order is
    // preserved. Identical copies are simply adjacent entries.
    main_cards_.clear(); extra_cards_.clear(); side_cards_.clear();
    auto rebuild = [](std::vector<DeckEntry>& out, const std::vector<uint32_t>& ids,
                      const std::vector<std::string>& foil) {
        for (size_t i = 0; i < ids.size(); ++i) {
            const uint32_t id = ids[i];
            DeckEntry e; e.id = id; e.count = 1;
            const Card* c = card_db::Find(id);
            if (c) std::snprintf(e.name, sizeof(e.name), "%s", c->name.c_str());
            else   std::snprintf(e.name, sizeof(e.name), "Unknown #%u", id);
            // Kept even when this install does not have that foil: it still
            // saves back out, and draws once the foil is installed.
            if (i < foil.size()) std::snprintf(e.foil, sizeof(e.foil), "%s", foil[i].c_str());
            out.push_back(e);
        }
    };
    rebuild(main_cards_,  d.main,  d.main_foil);
    rebuild(extra_cards_, d.extra, d.extra_foil);
    rebuild(side_cards_,  d.side,  d.side_foil);

    // Warm the whole deck's art in the background the moment the deck is chosen
    // (decoded on worker threads, streamed to the GPU a few MB per frame), so
    // the grid draws with art already resident instead of filling in visibly.
    //
    // As thumbnails: the grid draws the small pre-filtered image, and queueing
    // sixty full-size faces behind it was ~230MB of decode and upload competing
    // with the images actually on screen. Skipped when the grid has never been
    // laid out (first entry) — its first frame then asks for exactly the same
    // thing itself, one frame later.
    if (s_de_grid_thumb_h[0] > 0)
        for (const auto& e : main_cards_)  textures::PreloadThumbAsync(e.id, s_de_grid_thumb_h[0]);
    if (s_de_grid_thumb_h[1] > 0)
        for (const auto& e : extra_cards_) textures::PreloadThumbAsync(e.id, s_de_grid_thumb_h[1]);
    if (s_de_grid_thumb_h[2] > 0)
        for (const auto& e : side_cards_)  textures::PreloadThumbAsync(e.id, s_de_grid_thumb_h[2]);

    deck_idx_ = idx;
    deck_store::SetLastDeck(saved_decks_[idx]);
    MarkDeckSaved();     // freshly loaded == exactly what is on disk
    UndoReset();         // another deck's history does not apply to this one
}

// Every way of picking another deck (a click, Enter, the arrow keys) comes through
// here, so unsaved changes are always asked about first.
void ScreenDeckEditor::RequestDeck(int idx) {
    if (idx < 0 || idx >= (int)saved_decks_.size()) return;
    if (DeckSignature() == saved_sig_) { LoadDeckByIndex(idx); return; }
    switch_to_ = saved_decks_[(size_t)idx];
    show_switch_dialog_ = true;
}

void ScreenDeckEditor::DeleteCurrent() {
    std::string deleted;
    if (deck_idx_ >= 0 && deck_idx_ < (int)saved_decks_.size()) {
        deleted = saved_decks_[deck_idx_];
        deck_store::Delete(saved_decks_[deck_idx_]);
        deck_ace::Set(deleted, 0);   // a later deck of the same name starts with no ace
    }

    main_cards_.clear(); extra_cards_.clear(); side_cards_.clear();
    UndoReset();         // the deck is gone from disk; undo must not resurrect its cards
    std::strcpy(deck_name_, "Untitled Deck");
    deck_idx_ = 0;
    RefreshSavedDecks();
    MarkDeckSaved();     // an empty unnamed deck has nothing to lose
    ShowToast(deleted.empty() ? "Deck Deleted"
                              : std::string("Deleted  \"") + deleted + "\"");
}

// ─────────────────────────────────────────────────────────────────────────────
// RIGHT COLUMN — the card searcher, in full
// ─────────────────────────────────────────────────────────────────────────────
// This used to be two halves that could not see each other: the filter controls
// were crammed into a S(340)-wide block at the top of the DECK column (where
// every pixel they took came straight out of the card grid) and the results list
// lived over here. The revamp puts the whole searcher in one column — field,
// filters, stat ranges, the buttons, the results and the source scope — which is
// both what the mock shows and the reason the deck column can now run its grid
// full width from the toolbar down.
void ScreenDeckEditor::RenderSearchPanel() {
    const float w  = ImGui::GetContentRegionAvail().x;
    // The mockup's controls are 38 tall on a 1000-pixel canvas; this column has
    // to hold thirteen stacked items plus a result list in the ~622 units a 16:9
    // window leaves under the chrome bar, so the metrics are trimmed a couple of
    // units each. They are the difference between the SOURCE block fitting and
    // the column needing a scrollbar of its own.
    // Aimer, twice: "the search bar is tall tall and the ui search and dropdown
    // boxes are too tall still." S(24) is the floor for these — the value text
    // inside a combo is S(16), so a 24-tall well is four units of padding above
    // and below it and any shorter starts crowding the glyphs.
    const float fh = skin::DpFieldHDense();   // control height
    const float g  = S(6.0f);       // grid gutter
    const float sp = S(5.0f);       // vertical rhythm

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(g, sp));

    skin::DpSectionHead(w, "CARD SEARCH", nullptr, 0.8f);

    // ── The name / text box ───────────────────────────────────────────────────
    // Searching a phrase also HIGHLIGHTS it — in the preview text and in the
    // result rows — so both routes to a search light the same phrase the same
    // way.
    // The ".*" button beside it switches the box to regular expressions (a
    // query written /like this/ is one either way). Remembered.
    {
        bool rx_on = prefs::GetBool("deckedit_regex", false);
        const float bw = fh * 1.45f;
        const ImVec2 row0 = ImGui::GetCursorScreenPos();
        if (skin::DpTextField("##search", search_buf_, sizeof(search_buf_), w - bw - g, fh,
                              ImGuiInputTextFlags_EnterReturnsTrue,
                              rx_on ? "Regular expression (name or text)"
                                    : "Search by name or card text")) {
            const size_t n = std::strlen(search_buf_);
            const bool is_rx = rx_on || (n >= 2 && search_buf_[0] == '/' && search_buf_[n - 1] == '/');
            // A pattern is not a phrase: highlighting it literally would light nothing.
            hl_term_ = is_rx ? std::string() : std::string(search_buf_);
            RunSearch();
        }
        const ImVec2 after = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(row0.x + w - bw, row0.y));
        if (skin::DpButton("##search_rx", ".*", bw, fh, rx_on)) {
            prefs::SetBool("deckedit_regex", !rx_on);
            if (search_buf_[0]) {
                if (!rx_on) hl_term_.clear();
                RunSearch();
            }
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(rx_on ? "RegEx: On" : "RegEx: Off");
        ImGui::SetCursorScreenPos(after);
    }

    // ── The filter block folds ────────────────────────────────────────────────
    // Category / type / race / attribute, the source scope and the stat ranges
    // collapse under one header so the result list can have the room. The search
    // field above and SEARCH / RESET below stay put: a folded searcher still
    // searches. Open by default, and the choice is remembered.
    static bool filters_open = prefs::GetBool("deckedit_filters_open", true);

    // The housekeeping the filter rows do as they draw has to happen whether or
    // not they are drawn. Folded shut, nothing below runs — and a race, an
    // attribute or a stat range left over from a Monster search must not keep
    // filtering from behind a closed header, nor may a source index outlive the
    // list it points into after a database reload.
    if (category_idx_ != 1) {
        race_idx_ = 0; attribute_idx_ = 0;
        atk_min_[0]='\0'; atk_max_[0]='\0';
        def_min_[0]='\0'; def_max_[0]='\0';
        level_buf_[0]='\0'; link_buf_[0]='\0';
    }
    if (repo_idx_ < 0 || repo_idx_ >= (int)card_db::Sources().size()) repo_idx_ = 0;
    if (cdb_idx_  < 0 || cdb_idx_  >= (int)card_db::Cdbs().size())    cdb_idx_  = 0;

    {
        // Folded, the header still says whether anything in the block is
        // narrowing the search, so shutting it hides the controls and not the
        // fact that they are set.
        const bool narrowing = category_idx_ != 0 || subtype_idx_ != 0 || race_idx_ != 0 ||
                               attribute_idx_ != 0 || repo_idx_ != 0 || cdb_idx_ != 0 ||
                               atk_min_[0] || atk_max_[0] || def_min_[0] || def_max_[0] ||
                               level_buf_[0] || link_buf_[0];
        const char* badge = filters_open ? "HIDE" : (narrowing ? "ACTIVE" : "SHOW");
        if (FoldHeader("filterhead", "##filterfold", "FILTERS", w, S(20.0f),
                       &filters_open, badge))
            prefs::SetBool("deckedit_filters_open", filters_open);
    }

    // Everything from here to the matching FoldEnd is the folded block. It is
    // left at the column's own indentation: it is the same code that has always
    // been here, now inside the fold's clipped child, and every draw in it
    // already asks ImGui for the CURRENT window's draw list.
    if (skin::FoldBegin("##filterfold", filters_open)) {

    // ── Four filter combos, two by two ────────────────────────────────────────
    // Each one LABELS ITSELF while it sits at "All": the closed box reads
    // "Category" / "Race" / "Type" / "Attribute" until a choice is made, which is
    // what lets four dropdowns share two rows with no label row above them. The
    // display arrays are rebuilt from the real option lists with entry 0 swapped
    // for the label, so the indices the search filter reads are untouched.
    static std::vector<const char*> cat_disp, race_disp, sub_disp, attr_disp;
    auto self_items = [](const char* const* src, int n, const char* label,
                         std::vector<const char*>& out) -> const char* const* {
        out.assign(src, src + n);
        if (!out.empty()) out[0] = label;
        return out.data();
    };

    const float halfw  = (w - g) * 0.5f;              // the stat range boxes
    // Four across, one line. Aimer, round 221: "i think we should move
    // Category/Type/race/attribute all on one line, then have all all
    // repo/all files/sort all on one line. keep in mind we must shrink these
    // too." Two rows become one, and one below it becomes one — three rows of
    // column saved, which in this column is three more result rows.
    //
    // The order is HIS order, not the old grid's: Category, Type, Race,
    // Attribute. It also happens to be the order they gate each other in —
    // Category enables Type, and Monster enables the two on the right — so the
    // line reads left to right as the search narrows.
    const float quartw = (w - g * 3.0f) * 0.25f;
    const float thirdw = (w - g * 2.0f) / 3.0f;
    const bool  monster_only = (category_idx_ == 1);

    // A control that is present but not applicable (RACE / ATTRIBUTE / the stat
    // boxes on a non-monster search) is blocked AND greyed. BeginDisabled only
    // multiplies ImGui's style alpha, and these wells are drawn straight to the
    // draw list, so without a scrim over the item just submitted the box looks
    // live and simply refuses to open.
    auto disabled_scrim = [&](bool on) {
        if (!on) return;
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
            theme::U32(theme::HEX_BLACK, 0.45f), S(3.0f));
    };

    // The two long ones carry a SHORT closed caption. Aimer, round 222: "we can
    // shorten attribute to ATTRI and category to CATEG (the remainder can clip
    // behind and not be seen in the boxes obviously)." The open list still reads
    // Category and Attribute in full — it has the room, and that is where the
    // word has to be unambiguous. TYPE and RACE are already short enough.
    if (skin::DpCombo("##category", &category_idx_,
                      self_items(kCategories, IM_ARRAYSIZE(kCategories), "Category", cat_disp),
                      IM_ARRAYSIZE(kCategories), quartw, fh, nullptr, "Categ"))
        subtype_idx_ = 0;
    ImGui::SameLine(0, g);

    int sub_count = 0;
    const char** subs = SubtypesFor(category_idx_, sub_count);
    if (category_idx_ == 0) ImGui::BeginDisabled();
    skin::DpCombo("##subtype", &subtype_idx_,
                  self_items(subs, sub_count, "Type", sub_disp),
                  sub_count, quartw, fh);
    if (category_idx_ == 0) { ImGui::EndDisabled(); disabled_scrim(true); }
    ImGui::SameLine(0, g);

    if (!monster_only) race_idx_ = 0;
    if (!monster_only) ImGui::BeginDisabled();
    skin::DpCombo("##race", &race_idx_,
                  self_items(card_db::kRaceNames, card_db::kRaceCount, "Race", race_disp),
                  card_db::kRaceCount, quartw, fh);
    if (!monster_only) { ImGui::EndDisabled(); disabled_scrim(true); }
    ImGui::SameLine(0, g);

    if (!monster_only) attribute_idx_ = 0;
    if (!monster_only) ImGui::BeginDisabled();
    skin::DpCombo("##attribute", &attribute_idx_,
                  self_items(kAttributes, IM_ARRAYSIZE(kAttributes), "Attribute", attr_disp),
                  IM_ARRAYSIZE(kAttributes), quartw, fh, nullptr, "Attri");
    if (!monster_only) { ImGui::EndDisabled(); disabled_scrim(true); }

    // ── Source scope, on the same grid as the filters ────────────────────────
    // LIMIT / REPO / CDB / SORT decide which cards the search may see and in what
    // order. They were a labelled block at the foot of the column, then a fold —
    // both wrong. They are read as often as the filters above them (Aimer: "allow
    // the repo/banlist tabs always shown"), so they belong on the same two-across
    // grid, one row below, with no heading of their own. Four fewer chrome
    // elements, and the rows they cost are paid for by the heights coming down.
    static std::vector<const char*> repo_disp;
    {
        const auto& srcs = card_db::Sources();
        if (repo_idx_ >= (int)srcs.size()) repo_idx_ = 0;
        repo_disp.clear();
        for (const auto& n : srcs) repo_disp.push_back(n.c_str());
        if (repo_disp.empty()) repo_disp.push_back("Your Cards");
    }

    // REPO: 0 = Your Cards (Expansions); 1.. = capitalized repository folders.
    if (skin::DpCombo("##repo", &repo_idx_, repo_disp.data(),
                      (int)repo_disp.size(), thirdw, fh)) {
        SaveSearchPrefs();
        if (search_done_) RunSearch();   // re-filter to the chosen source
    }
    ImGui::SameLine(0, g);

    // CDB: restrict to one specific .cdb file (0 = All Files). Filtered to just
    // the currently selected repo — "All Repos" shows every .cdb, but picking a
    // specific source narrows this to that source's files, so you are not hunting
    // through an unrelated repo's list. A selection that falls out of view falls
    // back to "All Files" rather than staying invisible and unreachable.
    {
        static std::vector<const char*> cdb_disp;
        static std::vector<int>         cdb_map;
        const auto& cdbs   = card_db::Cdbs();
        const auto& cdbSrc = card_db::CdbSources();
        cdb_disp.clear(); cdb_map.clear();
        if (!cdbs.empty()) { cdb_disp.push_back(cdbs[0].c_str()); cdb_map.push_back(0); }
        for (int i = 1; i < (int)cdbs.size(); ++i) {
            const int sc = (i < (int)cdbSrc.size()) ? cdbSrc[i] : -1;
            if (repo_idx_ == 0 || sc == repo_idx_) {
                cdb_disp.push_back(cdbs[i].c_str()); cdb_map.push_back(i);
            }
        }
        if (cdb_disp.empty()) { cdb_disp.push_back("All Files"); cdb_map.push_back(0); }
        int vis = 0;
        for (int i = 0; i < (int)cdb_map.size(); ++i) if (cdb_map[i] == cdb_idx_) vis = i;
        if (cdb_map[(size_t)vis] != cdb_idx_) cdb_idx_ = cdb_map[(size_t)vis];
        if (skin::DpCombo("##cdb", &vis, cdb_disp.data(), (int)cdb_disp.size(),
                          thirdw, fh)) {
            cdb_idx_ = cdb_map[(size_t)vis];
            SaveSearchPrefs();
            if (search_done_) RunSearch();
        }
    }
    ImGui::SameLine(0, g);
    // (LIMIT used to sit here. It never reached the search — SearchFilter has
    // no limit field and there is no banlist data to filter on — so selecting
    // "Banned" re-ran a query that could not change. It comes back with the
    // banlist work, wired to the toolbar's BAN LIST. Round 210 audit.)
    // Third on the same line as REPO and CDB, so the whole "what may the search
    // see, and in what order" question is one row. The captions lose the "Sort: "
    // prefix they carried when this box was full width: at a third of the column
    // the prefix is what gets ellipsised, so it would have cost the one word that
    // says which sort it is. The box sits beside two source pickers and is the
    // only ordering control in the column — it does not need to announce itself.
    static const char* kSorts[] = { "Standard", "Level", "Attack",
                                    "Defense", "Name" };
    if (skin::DpCombo("##sort", &sort_mode_, kSorts, IM_ARRAYSIZE(kSorts),
                      thirdw, fh)) {
        ApplySearchSort();
        SaveSearchPrefs();
    }

    // ── Disclosure rows ───────────────────────────────────────────────────────
    // The stat ranges fold: six numeric boxes most searches never touch, one
    // short row instead of three full ones, and in this column a row saved is a
    // row of RESULTS gained — see the five-visible rule below.
    auto fold_row = [&](const char* id, const char* label, bool* open,
                        const char* closed_badge) {
        const float rowh = S(20.0f);
        const ImVec2 fp  = ImGui::GetCursorScreenPos();
        ImGui::PushID(id);
        if (ImGui::InvisibleButton("##fold", ImVec2(w, rowh))) *open = !*open;
        const bool hot = ImGui::IsItemHovered();
        ImGui::PopID();
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        ImDrawList* fdl = ImGui::GetWindowDrawList();
        const ImU32 rule = theme::U32(theme::HEX_DP_GOLD, 0.18f);
        fdl->AddLine(fp, ImVec2(fp.x + w, fp.y), rule, S(1.0f));
        fdl->AddLine(ImVec2(fp.x, fp.y + rowh), ImVec2(fp.x + w, fp.y + rowh), rule, S(1.0f));

        // Caret: right-pointing when closed, down when open.
        const float cy = fp.y + rowh * 0.5f;
        const float cs = S(4.0f);
        const ImU32 cc = theme::U32(theme::HEX_DP_GOLD, 1.0f);
        if (*open)
            fdl->AddTriangleFilled(ImVec2(fp.x + S(1.0f), cy - cs * 0.6f),
                                   ImVec2(fp.x + S(1.0f) + cs * 2.0f, cy - cs * 0.6f),
                                   ImVec2(fp.x + S(1.0f) + cs, cy + cs * 0.9f), cc);
        else
            fdl->AddTriangleFilled(ImVec2(fp.x + S(2.0f), cy - cs),
                                   ImVec2(fp.x + S(2.0f) + cs * 1.6f, cy),
                                   ImVec2(fp.x + S(2.0f), cy + cs), cc);

        ImFont* ff = fonts::Body ? fonts::Body : ImGui::GetFont();
        fdl->AddText(ff, S(12.0f), ImVec2(fp.x + S(14.0f), cy - S(6.0f)),
                     theme::U32(theme::HEX_DP_MUTED, hot ? 1.0f : 0.85f), label);
        // Closed, the row still reports what the block is set to, so folding it
        // hides the CONTROLS and not the information.
        const char* badge = *open ? "HIDE" : (closed_badge ? closed_badge : "SHOW");
        const float bw = ff->CalcTextSizeA(S(11.0f), FLT_MAX, 0.0f, badge).x;
        fdl->AddText(ff, S(11.0f), ImVec2(fp.x + w - bw, cy - S(5.5f)),
                     theme::U32(theme::HEX_DP_DIM, 1.0f), badge);
    };

    fold_row("statfold", "STAT RANGES", &stats_open_, nullptr);

    // Cleared whether or not the fold is open: a stat typed while Monster was
    // selected must not keep filtering a Spell search from behind a closed
    // disclosure, where there is nothing on screen to explain the empty result.
    if (!monster_only) {
        atk_min_[0]='\0'; atk_max_[0]='\0';
        def_min_[0]='\0'; def_max_[0]='\0';
        level_buf_[0]='\0'; link_buf_[0]='\0';
    }
    if (stats_open_) {
        if (!monster_only) ImGui::BeginDisabled();
        const int enter = ImGuiInputTextFlags_CharsDecimal |
                          ImGuiInputTextFlags_EnterReturnsTrue;
        const float rh = S(24.0f);
        bool go = false;
        struct { const char* id; char* buf; size_t cap; const char* hint; } rng[6] = {
            { "##atkmin", atk_min_,   sizeof(atk_min_),   "ATK min" },
            { "##atkmax", atk_max_,   sizeof(atk_max_),   "ATK max" },
            { "##defmin", def_min_,   sizeof(def_min_),   "DEF min" },
            { "##defmax", def_max_,   sizeof(def_max_),   "DEF max" },
            { "##level",  level_buf_, sizeof(level_buf_), "Level"   },
            { "##link",   link_buf_,  sizeof(link_buf_),  "Link"    },
        };
        for (int i = 0; i < 6; ++i) {
            if (skin::DpTextField(rng[i].id, rng[i].buf, rng[i].cap, halfw, rh,
                                  enter, rng[i].hint)) go = true;
            disabled_scrim(!monster_only);
            if ((i & 1) == 0) ImGui::SameLine(0, g);
        }
        if (!monster_only) ImGui::EndDisabled();
        if (go) RunSearch();
    }

    skin::FoldEnd();
    }   // ##filterfold

    // ── SEARCH / RESET ────────────────────────────────────────────────────────
    {
        // Shorter and narrower again (round 221). S(26) is DpFieldHDense plus a
        // couple: a button that shares a column with S(24) wells should not tower
        // over them, and the cap height of a S(14) label needs nothing more.
        const float bh = S(26.0f);
        const float rw = S(72.0f);
        if (skin::DpButton("##dosearch", "SEARCH", w - rw - g, bh, true)) {
            hl_term_ = search_buf_;
            RunSearch();
        }
        ImGui::SameLine(0, g);
        if (skin::DpButton("##doreset", "RESET", rw, bh, false)) {
            // RESET clears the SEARCH, not just the filter combos. It used to
            // leave the typed phrase in the box, the highlight lit on every
            // preview, and the previous results on screen — so pressing it and
            // watching nothing happen was the correct reading of what it did.
            category_idx_ = race_idx_ = subtype_idx_ = attribute_idx_ = 0;
            atk_min_[0]='\0'; atk_max_[0]='\0';
            def_min_[0]='\0'; def_max_[0]='\0';
            level_buf_[0]='\0'; link_buf_[0]='\0';
            search_buf_[0]='\0';
            hl_term_.clear();
            search_results_.clear();
            search_done_ = false;      // back to "Search to view cards"
        }
    }

    // ── RESULTS ───────────────────────────────────────────────────────────────
    char rc[32] = "";
    if (search_done_)
        std::snprintf(rc, sizeof(rc), "%d cards", (int)search_results_.size());
    skin::DpSectionHead(w, "RESULTS", search_done_ ? rc : nullptr, 0.8f);

    // The result list takes the whole foot of the column now that the source
    // scope has moved up onto the filter grid.
    float grid_h = ImGui::GetContentRegionAvail().y;
    // A floor, not a target: on a very short window the list gives up its space
    // last, and the column's own scrollbar (see the flags it is opened with)
    // catches whatever still does not fit rather than clipping the SOURCE block
    // off the bottom edge.
    if (grid_h < S(100.0f)) grid_h = S(100.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Col(theme::HEX_BLACK, 0.24f));
    ImGui::BeginChild("##thumb_grid", ImVec2(-1, grid_h), false);

    // Middle-click autoscroll (skin::MiddleAutoscroll). First inside the
    // child, before a row is submitted: the scroll calls act on the current
    // window, and hover is only a clean answer while no item holds the pointer.
    skin::MiddleAutoscroll(autoscroll_);

    if (!search_done_) {
        float aw = ImGui::GetContentRegionAvail().x;
        float ah = ImGui::GetContentRegionAvail().y;
        const char* l1 = "NO RESULTS";
        const char* l2 = "Search to view cards";
        ImGui::Dummy(ImVec2(0, ah * 0.4f));
        ImGui::SetCursorPosX((aw - ImGui::CalcTextSize(l1).x) * 0.5f);
        ImGui::TextColored(theme::Col(theme::HEX_DP_MUTED), "%s", l1);
        ImGui::SetCursorPosX((aw - ImGui::CalcTextSize(l2).x) * 0.5f);
        ImGui::TextColored(theme::Col(theme::HEX_DP_DIM), "%s", l2);
    } else if (search_results_.empty()) {
        float aw = ImGui::GetContentRegionAvail().x;
        const char* l1 = "NO MATCHES";
        ImGui::Dummy(ImVec2(0, S(20.0f)));
        ImGui::SetCursorPosX((aw - ImGui::CalcTextSize(l1).x) * 0.5f);
        ImGui::TextColored(theme::Col(theme::HEX_DP_MUTED), "%s", l1);
    } else {
        // Result-row text. Sized with S() (not the fixed 2x base) so the names
        // and stats scale with the window on resize, matching the thumbnails.
        ImFont* small_font = fonts::Caption ? fonts::Caption : ImGui::GetFont();
        float   small_sz   = S(13.0f) * 0.8f * 1.15f;   // +15% for readability
        float   small_adv  = S(13.0f) * 0.8f * 1.15f;   // on-screen line height

        // ── Five results visible at once ──────────────────────────────────────
        // The row used to be sized from a FIXED thumbnail width, and whether five
        // of them fitted was left to whatever height the column had left over —
        // which came out at three. It is the other way round now: the pitch is
        // the list's own visible height divided five ways and the thumbnail is
        // derived from THAT, so five rows fit at any window size and the art is
        // as large as five rows allow rather than as large as a constant said.
        // Clamped at both ends so a very short column still leaves a legible row
        // and a very tall one does not blow the thumbnails up past a card's worth.
        const float sp_row = ImGui::GetStyle().ItemSpacing.y;
        const float pad    = S(5.0f);
        float art_h = (ImGui::GetContentRegionAvail().y - sp_row * 4.0f) / 5.0f
                    - pad * 2.0f;
        if (art_h < S(30.0f)) art_h = S(30.0f);
        if (art_h > S(72.0f)) art_h = S(72.0f);
        // Whole pixels. ImGui truncates every row's advance to a whole pixel
        // while the clipper places the first visible row from the fractional
        // pitch, so a fractional row height made the rows (and the hover box
        // behind the name / stats) snap up and down by a pixel or more each
        // time a row crossed the top under a spun mouse wheel.
        art_h = std::floor(art_h);
        float art_w   = art_h * (560.0f / 816.0f);   // TRUE card aspect (816/560)
        float row_h   = std::floor(art_h + pad * 2.0f);

        ImDrawList* rdl = ImGui::GetWindowDrawList();

        // VIRTUALIZED: only the rows actually on screen are built. The list used to
        // render EVERY result each frame — each row allocating a SubtypeString and
        // hitting the texture cache twice — which is why the search had to be capped
        // at 300 to stay responsive. With the clipper, the cost is a function of the
        // window height, not the result count, so the cap can go and every match is
        // reachable by scrolling.
        //
        // Safe because every row is exactly row_h tall: the InvisibleButton below is
        // the only thing that advances the cursor, and everything else draws through
        // the draw list.
        ImGuiListClipper clipper;
        // Pitch, NOT row_h: ImGui adds ItemSpacing.y after the InvisibleButton that
        // makes each row, so the real step is row_h + spacing. Handing the clipper
        // the bare row_h would drift a fraction of a row per screen and misplace the
        // rows it decides to build.
        // The gap is folded INTO each row's button (spacing pushed to zero), so
        // there is no dead strip between rows for the pointer to fall through:
        // hover used to blink off, and the previewer swap, as a gap passed under
        // a still cursor during a scroll.
        float row_pitch = row_h + std::floor(ImGui::GetStyle().ItemSpacing.y);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                            ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
        clipper.Begin((int)search_results_.size(), row_pitch);
        while (clipper.Step())
        for (int ri = clipper.DisplayStart; ri < clipper.DisplayEnd; ++ri) {
            const Card* c = search_results_[(size_t)ri];
            ImGui::PushID((int)c->id);

            ImVec2 rmin = ImFloor(ImGui::GetCursorScreenPos());
            float  rw   = ImGui::GetContentRegionAvail().x;

            // Full-width clickable row
            bool clicked  = ImGui::InvisibleButton("##row", ImVec2(rw, row_pitch));
            bool hov      = ImGui::IsItemHovered();
            bool rclicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);

            // Drag source: pick up this card to drop into a deck section. The
            // cursor carries the card's thumbnail, centered on the cursor.
            if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                uint32_t cid = c->id;
                ImGui::SetDragDropPayload("KAIDAN_CARD", &cid, sizeof(cid));
                // Match the deck's card size so the grabbed card looks the same as
                // it will once dropped (falls back to a sane size pre-first-render).
                float gw = main_card_w_ > 0.0f ? main_card_w_ : S(60.0f);
                float gh = main_card_h_ > 0.0f ? main_card_h_ : S(79.0f);
                DrawCenteredDragGhost(textures::GetScaled(c->id, (int)gh), gw, gh);
                ImGui::EndDragDropSource();
            }

            if (hov) {
                rdl->AddRectFilled(rmin, ImVec2(rmin.x + rw, rmin.y + row_h),
                                   theme::U32(theme::HEX_DP_GOLD, 0.10f));
                next_hover_ = c->id;   // feed the preview box on the left panel
            }

            // Card art on the LEFT, fit (aspect preserved) into the 107x141 box
            int tw=0, th=0;
            // Pre-filtered to the row's draw height: far less GPU upload per row
            // than the full-size face, and no minification shimmer while scrolling.
            // GetThumb, not GetScaled: the row needs the small image only, and
            // GetScaled would also queue the full card face for every row that
            // scrolls past. art_fade is 1 unless the row sat on its placeholder
            // long enough for a pop to be visible.
            float art_fade = 1.0f;
            ImTextureID tex = textures::GetThumb(c->id, (int)art_h, &tw, &th, &art_fade);
            ImVec2 art_min(rmin.x + pad, rmin.y + pad);
            ImVec2 art_max(art_min.x + art_w, art_min.y + art_h);
            DrawCardFit(rdl, tex, tw, th, art_min, art_max, false, art_fade);

            // Text block to the RIGHT of the art.
            float tx = art_max.x + S(10.0f);
            float ty = rmin.y + pad + S(2.0f);
            float line = small_adv + S(3.0f);

            // Line 1: name — with every occurrence of the searched phrase lit,
            // the same way the previewer lights it. Measuring the prefix gives the
            // x offset and the match itself gives the width, so the box tracks the
            // real glyphs rather than an estimate.
            if (!hl_term_.empty()) {
                std::string ln = c->name, lq = hl_term_;
                std::transform(ln.begin(), ln.end(), ln.begin(),
                               [](unsigned char ch){ return (char)std::tolower(ch); });
                std::transform(lq.begin(), lq.end(), lq.begin(),
                               [](unsigned char ch){ return (char)std::tolower(ch); });
                for (size_t pos = 0; (pos = ln.find(lq, pos)) != std::string::npos;
                     pos += lq.size()) {
                    const char* nb = c->name.c_str();
                    float px = small_font->CalcTextSizeA(small_sz, FLT_MAX, 0.0f,
                                                         nb, nb + pos).x;
                    float pw = small_font->CalcTextSizeA(small_sz, FLT_MAX, 0.0f,
                                                         nb + pos, nb + pos + lq.size()).x;
                    rdl->AddRectFilled(ImVec2(tx + px, ty),
                                       ImVec2(tx + px + pw, ty + small_adv),
                                       theme::U32(theme::HEX_GOLD, 0.30f), S(2.0f));
                }
            }
            rdl->AddText(small_font, small_sz, ImVec2(tx, ty),
                         theme::U32(theme::HEX_DP_INK),
                         c->name.c_str());

            // Line 2: subtype string (no spaces around slashes, matching preview)
            std::string sub = card_decode::SubtypeString(*c);
            // `slash`, not `sp` — the column's vertical rhythm is `sp` in this
            // function's scope now, and MSVC C4456s the shadow.
            for (size_t slash; (slash = sub.find(" / ")) != std::string::npos; )
                sub.replace(slash, 3, "/");
            rdl->AddText(small_font, small_sz, ImVec2(tx, ty + line),
                         theme::U32(theme::HEX_DP_MUTED), sub.c_str());

            // Line 3: monsters show attribute + atk/def + level, plus the Pendulum
            // scale (L/R) for Pendulum monsters.
            if (c->isMonster()) {
                char line3[128];
                std::string attrs = card_decode::AttributeAll(c->attr_raw);
                const char* attr = attrs.c_str();
                bool ispend = (c->type_raw & TYPE_PENDULUM) != 0;
                bool isxyz  = (c->type_raw & TYPE_XYZ) != 0;
                const char* lvw = isxyz ? "Rk" : "Lv";
                // A printed "?" is stored below zero (-1 or -2), so never the raw number.
                const std::string atk = StatStr(c->atk), def = StatStr(c->def);
                if (c->type_raw & TYPE_LINK)
                    std::snprintf(line3, sizeof(line3), "%s  %s/LINK", attr, atk.c_str());
                else if (ispend)
                    std::snprintf(line3, sizeof(line3), "%s  %s/%s  %s%d  Scale %d/%d",
                                  attr, atk.c_str(), def.c_str(), lvw, c->level, c->scale, c->rscale);
                else
                    std::snprintf(line3, sizeof(line3), "%s  %s/%s  %s%d",
                                  attr, atk.c_str(), def.c_str(), lvw, c->level);
                rdl->AddText(small_font, small_sz, ImVec2(tx, ty + line*2),
                             theme::U32(theme::HEX_DP_MUTED), line3);
            }

            // Row divider
            rdl->AddLine(ImVec2(rmin.x, rmin.y + row_h),
                         ImVec2(rmin.x + rw, rmin.y + row_h),
                         theme::U32(theme::HEX_DP_GOLD, 0.12f));

            if (clicked)  AddCardToDeck(c);   // left-click: one copy (overflow to side)
            if (rclicked) AddMaxCopies(c);    // right-click: max copies (overflow to side)
            ImGui::PopID();
        }
        ImGui::PopStyleVar();

        // ── Look-ahead ───────────────────────────────────────────────────────
        // The clipper builds only the rows on screen, so until now a row's art
        // was first asked for on the frame it scrolled INTO view — which is one
        // frame too late by definition, and is the placeholder you see flash by.
        // Ask for the rows the list is about to reach instead: three screens in
        // the direction of travel, one behind in case it reverses. Each call is
        // a hash probe once the thumbnail is resident or in flight, and the
        // texture side caps new requests per frame and drops any that stop being
        // repeated, so a fling does not leave a queue of rows already passed.
        {
            const int   total   = (int)search_results_.size();
            const float sy      = ImGui::GetScrollY();
            const float view_h  = ImGui::GetWindowHeight();
            const int   thumb_h = (int)art_h;
            float travel = 0.0f;
            if (s_de_list_scroll >= 0.0f) {
                travel = sy - s_de_list_scroll;
                if      (travel >  0.5f) s_de_list_dir =  1;
                else if (travel < -0.5f) s_de_list_dir = -1;
            }
            s_de_list_scroll  = sy;
            s_de_list_thumb_h = thumb_h;

            const int first  = (int)(sy / row_pitch);                 // first row on screen
            const int last   = (int)((sy + view_h) / row_pitch) + 1;  // one past the last
            const int screen = std::max(1, last - first);
            // A hard fling outruns three screens before the first read is back,
            // so reach further when the list is moving fast: about a dozen
            // frames of travel at the current speed, within reason.
            int ahead = screen * 3;
            const int fling = (int)(std::fabs(travel) * 12.0f / row_pitch);
            if (fling > ahead) ahead = fling;
            if (ahead > 60)    ahead = 60;
            const int behind = screen;
            // Nearest first, so if the per-frame cap bites it bites far away.
            for (int k = 0; k < ahead; ++k) {
                const int ri = (s_de_list_dir > 0) ? last + k : first - 1 - k;
                if (ri < 0 || ri >= total) break;
                textures::PreloadThumbAsync(search_results_[(size_t)ri]->id, thumb_h);
            }
            for (int k = 0; k < behind; ++k) {
                const int ri = (s_de_list_dir > 0) ? first - 1 - k : last + k;
                if (ri < 0 || ri >= total) break;
                textures::PreloadThumbAsync(search_results_[(size_t)ri]->id, thumb_h);
            }

            // ── Warm the disk cache for the whole result set ─────────────────
            // Once per result set (and per thumbnail size bucket, since that is
            // what a cached file is keyed on): hand the list to the texture
            // module, which makes sure a thumbnail FILE exists for each card in
            // the background and uploads nothing. A new search replaces the
            // list, which is what cancels the old one. Done here rather than in
            // RunSearch because the row height is only known once laid out.
            uint64_t sig = (uint64_t)total;
            sig = sig * 1000003ull + (uint64_t)search_db_gen_;
            sig = sig * 1000003ull + (uint64_t)search_results_.front()->id;
            sig = sig * 1000003ull + (uint64_t)search_results_[(size_t)(total / 2)]->id;
            sig = sig * 1000003ull + (uint64_t)search_results_.back()->id;
            sig = sig * 1000003ull + (uint64_t)((thumb_h + 63) / 64);
            if (sig == 0) sig = 1;                     // 0 means "ask again"
            if (sig != s_de_warm_sig) {
                s_de_warm_sig = sig;
                const size_t n = std::min<size_t>((size_t)total, 4000);
                std::vector<uint32_t> ids;
                ids.reserve(n);
                for (size_t i = 0; i < n; ++i) ids.push_back(search_results_[i]->id);
                textures::WarmThumbCache(ids.data(), ids.size(), thumb_h);
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::PopStyleVar();   // ItemSpacing
}

// One wrapped line, as a byte range into the source string.
struct WrapLine { int b, e; };

// ── Per-frame memos for the card-text previewer ──────────────────────────────
// DrawCardTextSelectable ran two genuinely expensive passes on EVERY frame, over
// text that changes only when the hovered card does:
//
//   1. The word wrap. CalcWordWrapPosition walks the string glyph by glyph,
//      looking each one up in the font, and is called once per wrapped line — a
//      few thousand glyph lookups per frame for a normal card's effect text.
//   2. The search highlight. With a term in the search box it built TWO fresh
//      lowercase copies of the whole card text via std::transform (two heap
//      allocations plus the copies) and re-ran find() across it, again per frame.
//
// Both results depend only on inputs that are stable between frames, so both are
// remembered here and recomputed on change. The guards are a float compare and a
// string compare against a warm buffer, which is nothing next to what they skip.
// Byte OFFSETS are stored rather than pointers, so a memo stays valid against the
// next frame's copy of the same string.
//
// One slot each: the previewer draws exactly one card's text per frame.
static std::vector<WrapLine> g_dei_lines;
static std::string           g_dei_text;
static const ImFont*         g_dei_font   = nullptr;
static float                 g_dei_fsz    = -1.0f;
static float                 g_dei_wrap_w = -1.0f;

static std::vector<WrapLine> g_dei_hits;      // [begin,end) of each match
static std::string           g_dei_hit_text;  // what g_dei_hits was computed from
static std::string           g_dei_hit_term;

void ScreenDeckEditor::DrawCardTextSelectable(const std::string& text) {
    ImFont* font   = ImGui::GetFont();
    float   fsz    = ImGui::GetFontSize();
    float   lh     = ImGui::GetTextLineHeight();
    ImVec2  origin = ImGui::GetCursorScreenPos();
    // The caller's Indent has already taken the inset off the LEFT; the content
    // region knows nothing about the right one, so it comes off here. Without it
    // the longest line in every card's effect text ran under the panel rim.
    float   wrap_w = ImGui::GetContentRegionAvail().x - PreviewTextInset();
    if (wrap_w < 8.0f) wrap_w = 8.0f;

    const char* base = text.c_str();
    const char* end  = base + text.size();

    // ── Word-wrap into line byte-ranges (mirrors ImGui's wrapping) ─────────────
    // Recomputed only when one of the four things the wrap actually depends on has
    // changed: the string, the font, the size, or the wrap width. See the memo
    // comment above the statics for why this is worth guarding.
    using Line = WrapLine;
    if (g_dei_font != font || g_dei_fsz != fsz || g_dei_wrap_w != wrap_w ||
        g_dei_text != text) {
        g_dei_font   = font;
        g_dei_fsz    = fsz;
        g_dei_wrap_w = wrap_w;
        g_dei_text   = text;

        g_dei_lines.clear();
        const char* p = base;
        if (p == end) g_dei_lines.push_back({0, 0});
        while (p < end) {
            const char* wrap = font->CalcWordWrapPosition(fsz, p, end, wrap_w);
            if (wrap <= p) wrap = p + 1;                 // guarantee forward progress
            g_dei_lines.push_back({ (int)(p - base), (int)(wrap - base) });
            p = wrap;
            while (p < end && *p == ' ') ++p;            // swallow spaces at the break
            if (p < end && *p == '\n') ++p;             // and a hard newline
        }
    }
    // Named `lines` so every user below is untouched. The memo holds byte OFFSETS,
    // never pointers, so it is valid against this frame's `base`.
    const std::vector<WrapLine>& lines = g_dei_lines;
    int nlines = (int)lines.size();

    auto measure = [&](int b, int e) -> float {
        if (e <= b) return 0.0f;
        return font->CalcTextSizeA(fsz, FLT_MAX, 0.0f, base + b, base + e).x;
    };
    auto hitTest = [&](ImVec2 m) -> int {
        if (nlines == 0) return 0;
        int li = (int)((m.y - origin.y) / lh);
        if (li < 0) li = 0;
        if (li >= nlines) li = nlines - 1;
        Line L = lines[li];
        int   best = L.b; float bestd = 1e9f;
        for (int k = L.b; k <= L.e; ++k) {              // nearest char boundary
            float x = origin.x + measure(L.b, k);
            float d = fabsf(x - m.x);
            if (d < bestd) { bestd = d; best = k; }
        }
        return best;
    };

    // Selection belongs to one card; drop it when the preview switches cards.
    if (sel_card_ != hover_card_) {
        sel_anchor_ = sel_head_ = -1;
        sel_dragging_ = false;
        sel_card_ = hover_card_;
    }

    // ── Capture the mouse over the text and update the drag selection ──────────
    float total_h = (float)nlines * lh;
    ImGui::InvisibleButton("##ct_sel", ImVec2(wrap_w, total_h > 1.0f ? total_h : 1.0f));
    bool   active  = ImGui::IsItemActive();
    bool   hovered = ImGui::IsItemHovered();
    preview_text_hovered_ = hovered;   // Enter over this area is reserved for highlight-search
    ImVec2 mouse   = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActivated()) {
        int o = hitTest(mouse);
        sel_anchor_ = o; sel_head_ = o; sel_dragging_ = true;
    }
    if (active && sel_dragging_) sel_head_ = hitTest(mouse);
    if (!active) sel_dragging_ = false;
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);

    int sa = -1, sb = -1;
    if (sel_anchor_ >= 0 && sel_head_ >= 0 && sel_anchor_ != sel_head_) {
        sa = std::min(sel_anchor_, sel_head_);
        sb = std::max(sel_anchor_, sel_head_);
    }

    // ── Enter on a highlight → fill the search box, search, and keep it lit ────
    bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                 ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    if (sa >= 0 && hovered && enter && !ImGui::IsAnyItemActive()) {
        // Collapse any internal whitespace (including wrapped newlines) to single
        // spaces and trim — a clean phrase for both the search and the highlight.
        std::string sel;
        bool in_ws = true;   // start true so leading whitespace is dropped
        for (size_t k = (size_t)sa; k < (size_t)sb && k < text.size(); ++k) {
            unsigned char ch = (unsigned char)text[k];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                if (!in_ws) { sel.push_back(' '); in_ws = true; }
            } else { sel.push_back((char)ch); in_ws = false; }
        }
        while (!sel.empty() && sel.back() == ' ') sel.pop_back();
        if (!sel.empty()) {
            std::strncpy(search_buf_, sel.c_str(), sizeof(search_buf_) - 1);
            search_buf_[sizeof(search_buf_) - 1] = '\0';
            hl_term_ = sel;
            RunSearch();
        }
    }

    // ── Ctrl+C (or Cmd+C) copies the highlighted text to the OS clipboard ──────
    // The previewer isn't an ImGui input, so we wire copy manually. Guarded on
    // !IsAnyItemActive() so a focused search box keeps its own native copy.
    ImGuiIO& kio = ImGui::GetIO();
    bool copy_chord = (kio.KeyCtrl || kio.KeySuper) &&
                      ImGui::IsKeyPressed(ImGuiKey_C, false);
    if (sa >= 0 && hovered && copy_chord && !ImGui::IsAnyItemActive()) {
        // Copy the exact highlighted span (original spacing/line breaks intact).
        std::string clip = text.substr(sa, sb - sa);
        ImGui::SetClipboardText(clip.c_str());
    }

    ImDrawList* dl      = ImGui::GetWindowDrawList();
    ImU32       sel_col = IM_COL32(86, 142, 222, 110);          // blue: live selection
    ImU32       hit_col = theme::U32(theme::HEX_GOLD, 0.34f);   // gold: searched-term matches
    ImU32       txt_col = theme::U32(theme::HEX_WHITE);

    auto paintRange = [&](int a, int b, ImU32 col) {
        if (b <= a) return;
        for (int li = 0; li < nlines; ++li) {
            int lb = lines[li].b, le = lines[li].e;
            int s = std::max(a, lb), e = std::min(b, le);
            if (s >= e) continue;
            float x0 = origin.x + measure(lb, s);
            float x1 = origin.x + measure(lb, e);
            float y  = origin.y + (float)li * lh;
            dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + lh), col);
        }
    };

    // Highlight every (case-insensitive) occurrence of the searched phrase.
    // The match positions depend only on the card text and the search term, so
    // they are found once and remembered; the per-frame work is then just the
    // painting. Previously this lowercased the entire card description into a
    // fresh std::string on every single frame the previewer was up.
    if (g_dei_hit_text != text || g_dei_hit_term != hl_term_) {
        g_dei_hit_text = text;
        g_dei_hit_term = hl_term_;
        g_dei_hits.clear();
        if (!hl_term_.empty() && !text.empty()) {
            std::string lt = text, lq = hl_term_;
            std::transform(lt.begin(), lt.end(), lt.begin(),
                           [](unsigned char ch){ return (char)std::tolower(ch); });
            std::transform(lq.begin(), lq.end(), lq.begin(),
                           [](unsigned char ch){ return (char)std::tolower(ch); });
            for (size_t pos = 0; (pos = lt.find(lq, pos)) != std::string::npos; pos += lq.size())
                g_dei_hits.push_back({ (int)pos, (int)(pos + lq.size()) });
        }
    }
    for (const WrapLine& h : g_dei_hits) paintRange(h.b, h.e, hit_col);

    // Live selection on top, then the text itself.
    if (sa >= 0) paintRange(sa, sb, sel_col);
    for (int li = 0; li < nlines; ++li) {
        ImVec2 p(origin.x, origin.y + (float)li * lh);
        dl->AddText(font, fsz, p, txt_col, base + lines[li].b, base + lines[li].e);
    }
}


void ScreenDeckEditor::RenderCardInfo() {
    float avail_w = ImGui::GetContentRegionAvail().x;

    // The art spans the column. It used to be sized to a naive fit, boosted 5%
    // and then clamped down by the text reserve, which left it NARROWER than the
    // panel it sat in — a band of dead mat down both sides, inside the gold rim.
    // The column is now derived from this same reserve (see Render), so the
    // width-derived and the height-derived sizes agree and the clamp below is a
    // safety net rather than the thing that decides the size.
    float total_h = ImGui::GetContentRegionAvail().y;
    float img_w = avail_w;
    float img_h = img_w * (816.0f / 560.0f);

    // S(1) of tolerance. Render() derives the column width so that the
    // width-driven height lands EXACTLY on this ceiling, and an exact float
    // comparison decided by the last bit rounds the art down by a hair on some
    // window sizes and not others — which shows up as the art no longer touching
    // its rim. The tolerance costs a unit of text room and makes it touch always.
    float max_img_h = total_h - PreviewTextReserve() + S(1.0f);
    if (max_img_h < S(180.0f)) max_img_h = S(180.0f);
    if (img_h > max_img_h) {
        img_h = max_img_h;
        img_w = img_h * (560.0f / 816.0f);
    }

    ImVec2 p = ImGui::GetCursorScreenPos();
    float img_x = p.x + (avail_w - img_w) * 0.5f; // center horizontally
    ImVec2 imin(img_x, p.y);
    ImVec2 imax(img_x + img_w, p.y + img_h);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const Card* c = (hover_card_ != 0) ? card_db::Find(hover_card_) : nullptr;

    if (c) {
        // Subtle dark backing behind the art (covers any letterbox / transparency).
        dl->AddRectFilled(imin, imax, theme::U32(theme::HEX_BLACK, 0.30f), S(5.0f));
        int tw=0, th=0;
        ImTextureID tex = textures::GetScaled(c->id, (int)(imax.y - imin.y), &tw, &th);
        float pfade = textures::ArtFade(c->id);
        // The list and the grid no longer pull the full-size face in behind
        // every thumbnail, so the first hover of a card finds it not loaded yet
        // (a frame or three). The thumbnail that was just under the cursor IS
        // loaded, so show that, stretched, instead of a placeholder — and when
        // the real one lands, fade it in over the thumbnail rather than over a
        // skeleton, so the picture sharpens instead of blinking.
        int sw = 0, sh = 0;
        ImTextureID thumb_tex = textures::PeekThumb(c->id, &sw, &sh);
        if (thumb_tex && sw > 0 && sh > 0 && (!tex || tw <= 0 || th <= 0)) {
            DrawCardFit(dl, thumb_tex, sw, sh, imin, imax, true, 1.0f);
        } else if (thumb_tex && sw > 0 && sh > 0 && pfade < 0.999f) {
            DrawCardFit(dl, thumb_tex, sw, sh, imin, imax, false, 1.0f);
            const float bw = imax.x - imin.x, bh = imax.y - imin.y;
            const float sc = (bw / tw < bh / th) ? bw / tw : bh / th;
            const float dw = tw * sc, dh = th * sc;
            const ImVec2 a(imin.x + (bw - dw) * 0.5f, imin.y + (bh - dh) * 0.5f);
            dl->AddImage(tex, a, ImVec2(a.x + dw, a.y + dh), ImVec2(0, 0), ImVec2(1, 1),
                         IM_COL32(255, 255, 255, (int)(255.0f * pfade)));
            dl->AddRect(imin, imax, theme::U32(theme::HEX_BORDER));
        } else {
            DrawCardFit(dl, tex, tw, th, imin, imax, true, pfade);
        }
        // The hovered deck copy's foil, over whichever face was just drawn.
        const int pv_foil = hover_foil_;
        if (pv_foil > 0) {
            const float bw = imax.x - imin.x, bh = imax.y - imin.y;
            const float asp = 816.0f / 560.0f;
            float dw = bw, dh = bw * asp;
            if (dh > bh) { dh = bh; dw = bh / asp; }
            const ImVec2 fa(imin.x + (bw - dw) * 0.5f, imin.y + (bh - dh) * 0.5f);
            foils::DrawRect(dl, pv_foil, fa, ImVec2(fa.x + dw, fa.y + dh), 1.0f);
        }
    } else {
        // Empty slot — blend into the crimson background instead of a flat gray
        // box: a barely-there tinted fill with a thin gold trim, prompt centered
        // on both axes within the trim.
        dl->AddRectFilled(imin, imax, theme::U32(theme::HEX_BLACK, 0.40f), S(3.0f));
        dl->AddRect(imin, imax, theme::U32(theme::HEX_DP_GOLD, 0.28f), S(3.0f), 0, S(1.0f));
        const char* h = "CARD RENDER";
        ImFont* hf = fonts::Label ? fonts::Label : ImGui::GetFont();
        const ImVec2 hs = hf->CalcTextSizeA(S(11.0f), FLT_MAX, 0.0f, h);
        dl->AddText(hf, S(11.0f), ImVec2(imin.x + (img_w - hs.x) * 0.5f,
                                         imin.y + (img_h - hs.y) * 0.5f),
                    theme::U32(theme::HEX_DP_DIM, 1.0f), h);
    }

    // ── ACE, pinned to the art's top-left corner ─────────────────────────────
    // Lit when this card is the deck's ace; a click sets or clears it. Only a
    // card that is in THIS deck can be its ace, so for anything else (a search
    // result) it is dimmed rather than hidden: the control does not come and go
    // as the pointer crosses from the results to the deck. The preview keeps
    // showing the last card hovered, so the pointer can travel here from the
    // deck grid without losing it.
    if (c) {
        bool in_deck = false;
        for (const auto* sec : { &main_cards_, &extra_cards_, &side_cards_ })
            for (const auto& de : *sec)
                if (de.id == c->id) { in_deck = true; break; }
        const bool is_ace = in_deck && deck_ace::Get(deck_name_) == c->id;
        // Sized and placed from the CARD, not from S(): the card face's dark
        // border and the strip above its name box fill the top ~5% of it, and
        // the name's letters start at 5.5% (measured on the 560x816 frame). A
        // plate no taller than 3.4% of the card, starting 0.8% down, ends at
        // 4.2% and so never touches a letter, at any window size.
        ImFont* af  = fonts::Label ? fonts::Label : ImGui::GetFont();
        const float ah  = std::round(img_h * 0.034f);
        const float asz = ah * 0.64f;                       // letter height
        const float trk = asz * 0.08f;                      // tight tracking
        const float tw  = skin::TrackedTextWidth(af, asz, "ACE", trk);
        const float aw  = std::round(tw + ah * 0.9f);
        const ImVec2 amin(std::round(imin.x + img_w * 0.012f), std::round(imin.y + img_h * 0.008f));
        const ImVec2 amax(amin.x + aw, amin.y + ah);
        ImGui::SetCursorScreenPos(amin);
        if (!in_deck) ImGui::BeginDisabled();
        const bool hit = ImGui::InvisibleButton("##ace", ImVec2(aw, ah));
        const bool hot = in_deck && ImGui::IsItemHovered();
        if (!in_deck) ImGui::EndDisabled();
        if (hit && in_deck) deck_ace::Set(deck_name_, is_ace ? 0u : c->id);
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float ht = skin::Anim(ImGui::GetItemID(), hot);
        const float al = in_deck ? 1.0f : 0.45f;
        const float rr = ah * 0.22f;
        if (is_ace) {
            const int v0 = dl->VtxBuffer.Size;
            dl->AddRectFilled(amin, amax, theme::U32(0xFFFFFF, al), rr);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size,
                amin, ImVec2(amin.x, amax.y),
                theme::U32(theme::HEX_DP_RED_T), theme::U32(theme::HEX_DP_RED_B));
        } else
            dl->AddRectFilled(amin, amax, theme::U32(theme::HEX_BLACK, 0.72f * al), rr);
        dl->AddRect(amin, amax, skin::LerpCol(theme::U32(theme::HEX_DP_GOLD, 0.70f * al),
                                              theme::U32(theme::HEX_DP_GOLD_HI, al), ht),
                    rr, 0, std::max(1.0f, S(1.0f)));
        skin::TrackedText(dl, af, asz,
                          ImVec2(std::round(amin.x + (aw - tw) * 0.5f), std::round(amin.y + (ah - asz) * 0.5f)),
                          theme::U32(is_ace ? 0xFFF4D6 : theme::HEX_DP_GOLD_HI, al), "ACE", trk);
        ImGui::SetCursorScreenPos(p);
    }

    // Advance the cursor below the image (tighter gap so the text sits higher).
    ImGui::Dummy(ImVec2(avail_w, img_h + S(2.0f)));

    if (!c) return;

    // ── The text is inset; the ART is not ────────────────────────────────────
    // The column's own padding is S(3), which is what puts the gold rim on the
    // card art where Aimer wants it. Text at that margin reads as bleeding out of
    // the panel, which is exactly what he saw. So the detail block carries its
    // own indent instead of the column carrying it for everything: the picture
    // gets the rim, the prose gets a margin.
    //
    // avail_w is narrowed by the SAME amount on both sides, because half of what
    // follows wraps against it and half measures a right edge from it (the
    // level-pip row, the id line's tail, the divider rule). Indent moves the left
    // edge; only this keeps the right one honest.
    // ── The detail block scrolls; the art above it does not ───────────────────
    // Its own child, sized to whatever the column has left under the art. The
    // scrollbar is reserved every frame so the wrap width the text is laid out
    // against is the same on frame 1 as on frame 2 (a bar that appears later
    // reflows every line).
    // NOT a scroller. It bounds the block and fixes the wrap width, nothing
    // more — the effect text below has always had its own scroller (##cardtext),
    // and a scrolling child inside a scrolling child is two bars side by side,
    // which is the second one Aimer is looking at. The inner one keeps the job;
    // this one is a box. (Round 215.)
    ImGui::BeginChild("##pv_text", ImVec2(avail_w, ImGui::GetContentRegionAvail().y), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float kTextInset = PreviewTextInset();
    ImGui::Indent(kTextInset);
    // The child's content region already excludes its scrollbar; the indent has
    // taken the inset off the left, so only the right one comes off here.
    avail_w = ImGui::GetContentRegionAvail().x - kTextInset;
    if (avail_w < S(40.0f)) avail_w = S(40.0f);

    // ── Detail block below the image (small EdoPro-style text) ─────────────────
    // Sized with S() (not the fixed 2x base) so the draw-list text scales with the
    // window on resize. Larger than before for readability, with tight line
    // spacing so the three lines sit close together.
    ImFont* sf = fonts::Caption ? fonts::Caption : ImGui::GetFont();

    ImDrawList* wdl = ImGui::GetWindowDrawList();
    std::string sub = card_decode::SubtypeString(*c);
    // Tighten the type line: no spaces around the slashes ("Dragon/Link/Effect").
    for (size_t pos; (pos = sub.find(" / ")) != std::string::npos; )
        sub.replace(pos, 3, "/");

    // ── Metadata, styled to match the Test-Duel inspect panel EXACTLY ──────────
    // Same fonts, colours, spacing and gilded ATK/DEF numerals as the duel's
    // RenderCardInfo (screen_duel.cpp): gold engraved name, level stars, gilded
    // ATK/DEF, attribute symbol + parchment type line, crimson clickable [id].
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(4.0f), S(1.0f)));
    // PARCH matches the duel previewer's (see duelui:: in screen_duel.cpp):
    // brightened from 0xE9DCC0 for legibility. Keep the two in step — they are
    // the same panel to the player.
    constexpr uint32_t GOLD_HI = 0xFBF0C4, PARCH = 0xF6F2E8, CRIMSON = 0xD2242C;

    // Name — Cinzel, bright gold, wrapped.
    if (fonts::Label) ImGui::PushFont(fonts::Label);
    ImGui::SetWindowFontScale(0.78f);
    ImGui::PushTextWrapPos(avail_w);
    ImGui::TextColored(theme::Col(GOLD_HI), "%s", c->name.c_str());
    ImGui::PopTextWrapPos();
    ImGui::SetWindowFontScale(1.0f);
    if (fonts::Label) ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, S(1.0f)));

    if (c->isMonster()) {
        bool islink = (c->type_raw & TYPE_LINK) != 0;
        // Level stars (or LINK-n / Lv n) — gilded.
        ImVec2 rp = ImGui::GetCursorScreenPos();
        float rowh = S(18.0f), cxp = rp.x;
        ImFont* cf = fonts::Caption ? fonts::Caption : ImGui::GetFont();
        if (islink) {
            char lvb[24]; std::snprintf(lvb, sizeof(lvb), "LINK-%d", c->level);
            skin::GildedText(wdl, cf, S(13.0f), ImVec2(cxp, rp.y+S(2)), lvb);
        } else {
            int n = c->level; if (n < 0) n = 0; if (n > 13) n = 13;
            bool isxyz = (c->type_raw & TYPE_XYZ) != 0;
            const char* pip = isxyz ? "icons/rank_star" : "icons/level_star";
            float room = (rp.x + avail_w) - cxp;
            float starsz = S(15.0f);
            if (n > 0) { float fit = (room - (n - 1) * S(2.0f)) / (float)n;
                         if (fit < starsz) starsz = fit; }
            if (starsz < S(7.0f)) starsz = S(7.0f);
            const ImTextureID star = textures::GetUICrisp(pip, starsz);
            float row_x0 = cxp;
            if (star && n > 0) {
                float sy = rp.y + (rowh - starsz) * 0.5f;
                for (int s = 0; s < n; ++s) {
                    wdl->AddImage(star, ImVec2(cxp, sy), ImVec2(cxp + starsz, sy + starsz));
                    cxp += starsz + S(2.0f);
                }
            } else {
                char lvb[24]; std::snprintf(lvb, sizeof(lvb), "%s %d",
                                            isxyz ? "Rank" : "Lv", n);
                skin::GildedText(wdl, cf, S(13.0f), ImVec2(cxp, rp.y+S(2)), lvb);
            }
            // Hover the star row → a tooltip naming it ("RANK 4" / "LEVEL 8"),
            // matching the attribute orb's hover and the duel screen.
            if (n > 0) {
                ImGui::SetCursorScreenPos(ImVec2(row_x0, rp.y));
                ImGui::PushID("de_lvltip");
                ImGui::InvisibleButton("##lvl", ImVec2(std::max(cxp - row_x0, S(12.0f)), rowh));
                bool lvlhov = ImGui::IsItemHovered();
                ImGui::PopID();
                if (lvlhov) {
                    char tb[24]; std::snprintf(tb, sizeof(tb), "%s %d",
                                               isxyz ? "RANK" : "LEVEL", n);
                    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.28f, 0.28f, 0.28f, 0.45f));
                    ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(1.0f, 1.0f, 1.0f, 0.10f));
                    ImGui::PushStyleColor(ImGuiCol_Text,    ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(6.0f), S(3.0f)));
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(3.0f));
                    ImGui::BeginTooltip();
                    ImGui::SetWindowFontScale(0.85f);
                    ImGui::TextUnformatted(tb);
                    ImGui::EndTooltip();
                    ImGui::PopStyleVar(2);
                    ImGui::PopStyleColor(3);
                }
                ImGui::SetCursorScreenPos(rp);   // restore for the row spacer below
            }
        }
        ImGui::Dummy(ImVec2(0, rowh));

        // ATK / DEF — gilded Cinzel numerals.
        ImVec2 sp = ImGui::GetCursorScreenPos();
        ImFont* nf = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
        char atkb[24]; std::snprintf(atkb, sizeof(atkb), "ATK %s", StatStr(c->atk).c_str());
        ImVec2 atksz = nf->CalcTextSizeA(S(14.0f), FLT_MAX, 0.0f, atkb);
        skin::GildedText(wdl, nf, S(14.0f), sp, atkb);
        float nextx = sp.x + atksz.x + S(16);
        if (!islink) {
            char defb[24]; std::snprintf(defb, sizeof(defb), "DEF %s", StatStr(c->def).c_str());
            ImVec2 defsz = nf->CalcTextSizeA(S(14.0f), FLT_MAX, 0.0f, defb);
            skin::GildedText(wdl, nf, S(14.0f), ImVec2(nextx, sp.y), defb);
            nextx += defsz.x + S(16);
        }
        // Pendulum monsters: show the scale as "L/R" (e.g. "8/8") right of ATK/DEF.
        if (c->type_raw & TYPE_PENDULUM) {
            char scb[16]; std::snprintf(scb, sizeof(scb), "%d/%d", c->scale, c->rscale);
            skin::GildedText(wdl, nf, S(14.0f), ImVec2(nextx, sp.y), scb);
        }
        // Advance exactly one text line so the gap below matches every other line.
        ImGui::Dummy(ImVec2(0, atksz.y));

        // Attribute SYMBOL + Race / Subtype (parchment).
        // ONE ICON PER ATTRIBUTE BIT, not one icon for the card.
        //
        // datas.attribute is a bitmask and the core keeps it that way: an effect
        // that grants an attribute ORs the bit in, so a LIGHT monster that gained
        // WIND is both. This panel is the only place that reports a monster's
        // CURRENT state, so showing whichever bit happened to be lowest was
        // actively misleading — the field it is answering is "what is this
        // monster right now", and the answer decides whether it is a legal
        // material or a legal target.
        static const struct { uint32_t bit; const char* icon; } kAttrIcons[] = {
            { 0x01, "icons/attr_earth"  }, { 0x02, "icons/attr_water" },
            { 0x04, "icons/attr_fire"   }, { 0x08, "icons/attr_wind"  },
            { 0x10, "icons/attr_light"  }, { 0x20, "icons/attr_dark"  },
            { 0x40, "icons/attr_divine" },
        };
        bool drew_attr = false;
        for (const auto& ae : kAttrIcons) {
            if (!(c->attr_raw & ae.bit)) continue;
            const ImTextureID ic = textures::GetUICrisp(ae.icon, S(13.0f));
            if (ic) {
                if (drew_attr) ImGui::SameLine(0, S(2.0f));
                ImGui::Image(ic, ImVec2(S(13.0f), S(13.0f)));
                // The tooltip names EVERY attribute the monster has, whichever
                // orb you happen to be pointing at — the question a hover here
                // asks is about the monster, not about that one orb.
                if (ImGui::IsItemHovered()) {
                    std::string all = card_decode::AttributeAll(c->attr_raw);
                    const char* an = all.c_str();
                    if (an[0]) {
                        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.28f, 0.28f, 0.28f, 0.45f));
                        ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(1.0f, 1.0f, 1.0f, 0.10f));
                        ImGui::PushStyleColor(ImGuiCol_Text,    ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(6.0f), S(3.0f)));
                        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(3.0f));
                        ImGui::BeginTooltip();
                        ImGui::SetWindowFontScale(0.85f);
                        ImGui::TextUnformatted(an);
                        ImGui::EndTooltip();
                        ImGui::PopStyleVar(2);
                        ImGui::PopStyleColor(3);
                    }
                }
                drew_attr = true;
            }
        }
        if (drew_attr) ImGui::SameLine(0, S(3.0f));
        if (fonts::Serif) ImGui::PushFont(fonts::Serif);
        ImGui::SetWindowFontScale(0.74f);
        ImGui::PushTextWrapPos(avail_w);
        // RaceAll for the same reason as the orbs: a monster can be made to
        // gain a TYPE as well, and then it has two.
        if (drew_attr)
            ImGui::TextColored(theme::Col(PARCH), "%s/%s",
                               card_decode::RaceAll(c->race_raw).c_str(), sub.c_str());
        else
            ImGui::TextColored(theme::Col(PARCH), "%s/%s/%s",
                               card_decode::AttributeAll(c->attr_raw).c_str(),
                               card_decode::RaceAll(c->race_raw).c_str(), sub.c_str());
        ImGui::PopTextWrapPos();
        ImGui::SetWindowFontScale(1.0f);
        if (fonts::Serif) ImGui::PopFont();
    } else {
        if (fonts::Serif) ImGui::PushFont(fonts::Serif);
        ImGui::SetWindowFontScale(0.77f);
        ImGui::PushTextWrapPos(avail_w);
        ImGui::TextColored(theme::Col(PARCH), "%s", sub.c_str());
        ImGui::PopTextWrapPos();
        ImGui::SetWindowFontScale(1.0f);
        if (fonts::Serif) ImGui::PopFont();
    }

    // Passcode + archetype(s) — red. The card's archetypes come from its packed
    // setcode (up to 4 × 16-bit codes), each resolved against the loaded !setname
    // strings from the configs. If the card belongs to one or more archetypes,
    // those names are shown; if it belongs to none, we fall back to the OCG/TCG
    // legality (which is "Unlisted" for the custom cards).
    std::string tail;
    {
        uint64_t sc = (uint64_t)c->setcode;
        std::vector<std::string> names;
        for (int i = 0; i < 4; ++i) {
            uint16_t code = (uint16_t)((sc >> (i * 16)) & 0xFFFF);
            if (!code) continue;
            std::string nm = strings::GetSetName(code);
            if (nm.empty()) nm = strings::GetSetName((uint32_t)(code & 0x0FFF)); // base archetype
            if (!nm.empty() &&
                std::find(names.begin(), names.end(), nm) == names.end())
                names.push_back(nm);
        }
        if (!names.empty()) {
            for (size_t k = 0; k < names.size(); ++k) {
                if (k) tail += "/";
                tail += names[k];
            }
        } else {
            switch (c->ot & 0x3) {
                case 1:  tail = "OCG"; break;
                case 2:  tail = "TCG"; break;
                case 3:  tail = "OCG/TCG"; break;
                default: tail = "Unlisted"; break;
            }
        }
    }
    // Passcode [id] — CLICKABLE: opens the card's Lua script (c<id>.lua) in your
    // default editor. The archetype / legality tail trails to its right (crimson).
    {
        if (fonts::Caption) ImGui::PushFont(fonts::Caption);
        ImFont* cf  = fonts::Caption ? fonts::Caption : ImGui::GetFont();
        float   fsz = ImGui::GetFontSize();
        char idtag[32]; std::snprintf(idtag, sizeof(idtag), "[%u]", c->id);
        ImVec2 cp  = ImGui::GetCursorScreenPos();
        float  idw = cf->CalcTextSizeA(fsz, FLT_MAX, 0.0f, idtag).x;

        // Clickable hotspot over the [id] only.
        ImGui::InvisibleButton("##open_script", ImVec2(idw, fsz));
        bool id_hov = ImGui::IsItemHovered();
        if (id_hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemClicked()) OpenCardScript(c->id);

        // [id] brightens to gold + underlines on hover, reading as a link.
        ImU32 idcol = id_hov ? theme::U32(GOLD_HI) : theme::U32(CRIMSON);
        wdl->AddText(cf, fsz, cp, idcol, idtag);
        if (id_hov)
            wdl->AddLine(ImVec2(cp.x, cp.y + fsz), ImVec2(cp.x + idw, cp.y + fsz),
                         idcol, S(1.0f));

        // Archetype / legality tail to the right of the id (not clickable).
        //
        // This used to be a wrapped ImGui::TextColored, and a card with three or
        // four setcodes made it wrap: the tail dropped onto a second line, which
        // pushed the ornament and everything under it down and reflowed the whole
        // metadata block depending on which card you happened to be looking at.
        // It is one line now, and if it will not fit at full size the type shrinks
        // by exactly the deficit — see skin::FitTextOneLine.
        //
        // Drawn to the draw list rather than as an ImGui item, so no SameLine and
        // no cursor advance: the InvisibleButton above already claimed a line of
        // height fsz and moved the cursor past it, and the tail rides inside that
        // same line. cp.x is the panel's left content edge (the button was the
        // first item on its line), so cp.x + avail_w is the right edge.
        if (!tail.empty()) {
            float tail_x = cp.x + idw + S(5.0f);
            float room   = (cp.x + avail_w) - tail_x;
            skin::FitTextOneLine(wdl, cf, fsz, ImVec2(tail_x, cp.y),
                                 theme::U32(CRIMSON), tail.c_str(), room);
        }
        if (fonts::Caption) ImGui::PopFont();
    }
    ImGui::PopStyleVar();   // ItemSpacing (pushed at the top of the metadata block)

    ImGui::Dummy(ImVec2(0, S(2.0f)));
    // Whether the effect text is shown. Its toggle is the small chevron at the
    // right end of the divider below, so the text box gets the whole height
    // under the rule (the CARD TEXT bar and SET AS ACE button that used to sit
    // here took a row of their own; ACE is on the art now).
    static bool desc_open = prefs::GetBool("deckedit_desc_open", true);
    // Dev screenshots only: KAIDAN_DEV_DESCFOLD=<seconds>[,<seconds>...] flips
    // the fold at those times, so it can be captured frame by frame.
    if (const char* df = std::getenv("KAIDAN_DEV_DESCFOLD")) {
        static int s_done = 0;
        const char* at = df;
        for (int k = 0; k < s_done && at; ++k) { at = std::strchr(at, ','); if (at) ++at; }
        if (at && *at && ImGui::GetTime() > std::atof(at)) { ++s_done; desc_open = !desc_open; }
    }
    // Was a bare ImGui::Separator() — a flat grey hairline, the one line in this
    // panel that did NOT belong to the game's line-and-diamond motif even though
    // the duel's version of this exact panel has the ornament here. Same call,
    // same S(10) cap as the duel card previewer, so the two previewers match.
    //
    // DiamondRule returns the thickness it actually drew; feeding that straight to
    // Dummy() is what steps the cursor past the art without re-deriving the
    // aspect maths (and drifting out of step with it later). It stops short of
    // the right edge to leave room for the text toggle.
    {
        const float tg = S(18.0f);                 // the toggle's square
        ImVec2 dp = ImGui::GetCursorScreenPos();
        float dh = skin::DiamondRule(wdl, dp.x, dp.y, avail_w - tg - S(4.0f), 1.0f, S(10.0f));
        const ImVec2 tmin(dp.x + avail_w - tg, dp.y + dh * 0.5f - tg * 0.5f);
        ImGui::SetCursorScreenPos(tmin);
        if (ImGui::InvisibleButton("##descfold_tg", ImVec2(tg, tg))) {
            desc_open = !desc_open;
            prefs::SetBool("deckedit_desc_open", desc_open);
        }
        const bool hot = ImGui::IsItemHovered();
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float ht = skin::Anim(ImGui::GetItemID(), hot);
        const ImVec2 tmax(tmin.x + tg, tmin.y + tg);
        if (ht > 0.0f)
            wdl->AddRectFilled(tmin, tmax, theme::U32(theme::HEX_DP_GOLD_HI, 0.12f * ht), S(3.0f));
        wdl->AddRect(tmin, tmax, skin::LerpCol(theme::U32(theme::HEX_DP_GOLD, 0.30f),
                                               theme::U32(theme::HEX_DP_GOLD_HI, 0.80f), ht),
                     S(3.0f), 0, S(1.0f));
        skin::FoldChevron(wdl, ImVec2(tmin.x + tg * 0.5f, tmin.y + tg * 0.5f), S(8.0f),
                          theme::U32(theme::HEX_DP_GOLD_HI, 1.0f),
                          skin::FoldT("##descfold", desc_open));
        ImGui::SetCursorScreenPos(dp);
        ImGui::Dummy(ImVec2(0, std::max(dh, tg * 0.5f + dh * 0.5f)));
    }
    ImGui::Dummy(ImVec2(0, S(2.0f)));

    // Full card text — small font, wrapped, scrollable. Drag to highlight a span;
    // press Enter on a highlight to search it (and keep it lit across previews).
    //
    // The room left under the header, read BEFORE the fold opens: the fold is an
    // auto-sizing child, so "all the height that is left" (-1) means nothing
    // inside it and the text box has to be told its height outright.
    float text_h = ImGui::GetContentRegionAvail().y;
    if (text_h < S(24.0f)) text_h = S(24.0f);
    // Its height is passed in: the fold eases from the box's real height
    // rather than one measured on an earlier frame (which could be another
    // card's, and made the collapse jump and then stall).
    if (skin::FoldBegin("##descfold", desc_open, false, text_h)) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0,0,0,0));
        // AlwaysVerticalScrollbar: the ONE bar in this column, and reserved every
        // frame so the wrap width DrawCardTextSelectable measures against is the same
        // on a two-line card as on a twenty-line one. A bar that appears only when
        // needed reflows every line of the text the moment it shows up.
        ImGui::BeginChild("##cardtext", ImVec2(-1, text_h), false,
                          ImGuiWindowFlags_AlwaysVerticalScrollbar);
        ImGui::PushFont(sf);
        // 0.74 is this panel's own body size; the Settings choice multiplies it, so the
        // two previewers scale in step and "Small" is exactly the old look.
        ImGui::SetWindowFontScale(0.74f * settings::PreviewTextScale());
        DrawCardTextSelectable(c->desc);
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopFont();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        skin::FoldEnd();
    }

    ImGui::Unindent(kTextInset);
    ImGui::EndChild();   // ##pv_text
}

// ─────────────────────────────────────────────────────────────────────────────
// CENTER COLUMN — deck controls + main/extra/side lists
// ─────────────────────────────────────────────────────────────────────────────
// The counts moved here from the old footer, which is gone so the columns can run
// to the bottom of the screen. There used to be a dim "MAIN"/"EXTRA"/"SIDE" tag
// printed after each count; it's gone now — the header already says MAIN DECK on
// the left, so the tag only repeated it — and the numerals took over the rightmost
// slot the tag used to end on.
// One header band's height. RenderDeckList budgets the sections' vertical space
// against this, so it has to be a function both can read rather than a literal
// in one place and GetFrameHeight() in the other.
static float DeckHeaderH() { return S(22.0f); }

static void DeckSectionHeader(const char* name, int count, int max,
                              bool green_at_40 = false) {
    const float h = DeckHeaderH();
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* d  = ImGui::GetWindowDrawList();

    // The mock's zone heading: a short gold pip, the name in Cinzel gold, the
    // count flush right, and a hairline under the lot. (The old band was a
    // crimson fill with a full-strength gold rule, which read as a title bar
    // rather than as a divider between two parts of one panel.)
    const float pip_h = S(12.0f);
    d->AddRectFilled(ImVec2(p.x, p.y + (h - pip_h) * 0.5f),
                     ImVec2(p.x + S(3.0f), p.y + (h + pip_h) * 0.5f),
                     theme::U32(theme::HEX_DP_GOLD, 1.0f), S(1.5f));

    ImFont* hf = fonts::Label ? fonts::Label : ImGui::GetFont();
    const float tsz = S(14.0f);
    d->AddText(hf, tsz, ImVec2(p.x + S(12.0f), p.y + (h - tsz) * 0.5f),
               theme::U32(theme::HEX_DP_GOLD, 1.0f), name + 2);  // skip the "##" id

    // Over capacity → danger; Main under the 40-card minimum → danger (an
    // illegal deck, same as over capacity); Main at 40+ (a legal deck) → lit
    // green; else ink.
    char cl[32]; std::snprintf(cl, sizeof(cl), "%d/%d", count, max);
    ImFont* nf = fonts::Body ? fonts::Body : ImGui::GetFont();
    const float csz = S(14.0f);
    const float clw = nf->CalcTextSizeA(csz, FLT_MAX, 0.0f, cl).x;
    const ImU32 ccol = (count > max)                      ? theme::U32(theme::HEX_DP_DANGER, 1.0f)
                     : (green_at_40 && count < 40)        ? theme::U32(theme::HEX_DP_DANGER, 1.0f)
                     : (green_at_40 && count >= 40)       ? theme::U32(theme::HEX_DP_OK, 1.0f)
                                                          : theme::U32(theme::HEX_DP_INK, 1.0f);
    d->AddText(nf, csz, ImVec2(p.x + w - clw, p.y + (h - csz) * 0.5f), ccol, cl);

    d->AddLine(ImVec2(p.x, p.y + h - S(1.0f)), ImVec2(p.x + w, p.y + h - S(1.0f)),
               theme::U32(theme::HEX_DP_GOLD, 0.22f), S(1.0f));
    ImGui::Dummy(ImVec2(w, h));
}

// ── The deck toolbar ─────────────────────────────────────────────────────────
// DECK and BAN LIST as design-port combos, then + NEW DECK, SAVE and a "..."
// menu carrying the actions that used to occupy a whole second row of buttons
// (Save As / Rename / Sort / Clear / Delete). Everything that block used to do
// is still here; it just does not spend three rows of the deck column doing it.
void ScreenDeckEditor::RenderDeckToolbar(float w) {
    // Snug: the controls are 30 tall with an 8 margin and a 13 label line, not
    // 38 in a 12 margin under a 15 label. That is 20 units off the toolbar, and
    // every unit taken off here is a unit the card grid below gets.
    const float fh   = skin::DpFieldHDense();
    const float g    = S(7.0f);
    const float pad  = S(7.0f);
    const float labh = S(12.0f);
    const float box_h = pad * 2.0f + labh + S(3.0f) + fh;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + w, p0.y + box_h);
    dl->AddRectFilled(p0, p1, theme::U32(theme::HEX_BLACK, 0.26f), S(4.0f));
    dl->AddRect(p0, p1, theme::U32(theme::HEX_DP_GOLD, 0.28f), S(4.0f), 0, S(1.0f));

    ImFont* lf = fonts::Body ? fonts::Body : ImGui::GetFont();
    const float row_y = p0.y + pad + labh + S(3.0f);   // the controls' top edge
    const float lab_y = p0.y + pad;

    // ── Width budget, right to left ───────────────────────────────────────────
    // The fixed-width controls are claimed first and DECK takes what is left, so
    // a narrow window shrinks the deck NAME rather than clipping a button off the
    // edge of the panel (which is how DELETE used to lose half of itself).
    const float more_w = S(40.0f);
    const float save_w = S(92.0f);
    const float new_w  = S(112.0f);
    float ban_w  = S(124.0f);
    float deck_w = w - pad * 2.0f - (ban_w + new_w + save_w + more_w + g * 4.0f);
    if (deck_w < S(120.0f)) {              // very narrow: give BAN LIST back first
        const float owed = S(120.0f) - deck_w;
        const float give = (owed < ban_w - S(80.0f)) ? owed : (ban_w - S(80.0f));
        ban_w  -= give;
        deck_w += give;
    }
    if (deck_w < S(70.0f)) deck_w = S(70.0f);

    float x = p0.x + pad;

    // Labels over the two combos.
    dl->AddText(lf, S(12.0f), ImVec2(x, lab_y),
                theme::U32(theme::HEX_DP_MUTED, 1.0f), "DECK");
    dl->AddText(lf, S(12.0f), ImVec2(x + deck_w + g, lab_y),
                theme::U32(theme::HEX_DP_MUTED, 1.0f), "BAN LIST");

    // ── DECK: its own popup, so the keyboard behaviour survives the reskin ────
    //   * Arrow up/down cycles the highlight AND auto-loads the deck you land on,
    //     with the list open or closed (skin::DpComboKeys).
    //   * Typing letters jumps the highlight to the first matching deck WITHOUT
    //     loading it — Enter or a click opens it.
    ImGui::SetCursorScreenPos(ImVec2(x, row_y));
    if (saved_decks_.empty()) {
        ImGui::BeginDisabled();
        skin::DpComboBegin("##deckselect", "(no saved decks)", deck_w, fh);
        skin::DpComboEnd();
        ImGui::EndDisabled();
    } else {
        if (deck_idx_ >= (int)saved_decks_.size()) deck_idx_ = 0;
        static bool        combo_was_open = false;
        static int         focus_i        = 0;
        static std::string ta_buf;              // type-ahead accumulator
        static double      ta_last        = -1.0;

        // A deck that is not on disk (the blank one left by Delete Deck) is on no row
        // of the list: the box says so, and the first arrow lands on the row it is at.
        const bool on_list =
            std::strncmp(deck_name_, saved_decks_[(size_t)deck_idx_].c_str(), sizeof(deck_name_) - 1) == 0;
        if (skin::DpComboBegin("##deckselect", on_list ? saved_decks_[deck_idx_].c_str() : deck_name_,
                               deck_w, fh)) {
            ImGuiIO& cio = ImGui::GetIO();
            const int ndeck = (int)saved_decks_.size();
            int scroll_to = -1;

            if (!combo_was_open) {              // just opened -> start on current
                focus_i = deck_idx_; ta_buf.clear(); scroll_to = focus_i;
                combo_was_open = true;
            }
            if (focus_i >= ndeck) focus_i = ndeck - 1;
            if (focus_i < 0)      focus_i = 0;

            // Drive selection ourselves — stop ImGui's own nav from also moving
            // the highlight or activating a row on the same keys.
            if (ImGuiWindow* pw = ImGui::GetCurrentWindow())
                pw->Flags |= ImGuiWindowFlags_NoNavInputs;

            bool arrowed = false;
            const bool stay = !on_list && focus_i == deck_idx_;
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) {
                if (!stay && focus_i < ndeck - 1) ++focus_i;
                arrowed = true;
            } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) {
                if (!stay && focus_i > 0) --focus_i;
                arrowed = true;
            }
            if (arrowed) {
                scroll_to = focus_i; ta_buf.clear();
                if (focus_i != deck_idx_ || !on_list) RequestDeck(focus_i);   // auto-load
            }

            if (!cio.InputQueueCharacters.empty()) {
                const double now = ImGui::GetTime();
                if (now - ta_last > 1.0) ta_buf.clear();   // reset after a pause
                ta_last = now;
                for (ImWchar ch : cio.InputQueueCharacters)
                    if (ch >= 32 && ch < 128) ta_buf.push_back((char)std::tolower((int)ch));
                if (!ta_buf.empty()) {
                    auto starts_with = [&](int i) -> bool {
                        const std::string& nm = saved_decks_[(size_t)i];
                        if (nm.size() < ta_buf.size()) return false;
                        for (size_t k = 0; k < ta_buf.size(); ++k)
                            if (std::tolower((unsigned char)nm[k]) != ta_buf[k]) return false;
                        return true;
                    };
                    int found = -1;
                    if (ta_buf.size() == 1) {
                        for (int k = 1; k <= ndeck; ++k) {
                            const int i = (focus_i + k) % ndeck;
                            if (starts_with(i)) { found = i; break; }
                        }
                    } else {
                        for (int i = 0; i < ndeck; ++i)
                            if (starts_with(i)) { found = i; break; }
                    }
                    if (found >= 0) { focus_i = found; scroll_to = found; }  // no load
                }
            }

            if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
                if (focus_i != deck_idx_ || !on_list) RequestDeck(focus_i);
                ImGui::CloseCurrentPopup();
            }

            for (int i = 0; i < ndeck; ++i) {
                if (skin::DpComboItem(i, saved_decks_[(size_t)i].c_str(), i == focus_i,
                                      nullptr, i + 1 < ndeck)) {
                    focus_i = i;
                    RequestDeck(i);             // click opens the chosen deck
                }
                if (i == scroll_to) ImGui::SetScrollHereY(0.5f);
            }
            if (show_switch_dialog_) ImGui::CloseCurrentPopup();   // the question needs the screen
        } else {
            combo_was_open = false;             // closed -> reset for the next open
        }
        skin::DpComboEnd();
        if (skin::DpComboWasOpen()) enter_taken_ = true;
        if (const int st = skin::DpComboStep()) {
            const int to = on_list ? std::clamp(deck_idx_ + st, 0, (int)saved_decks_.size() - 1) : deck_idx_;
            if (to != deck_idx_ || !on_list) RequestDeck(to);
        }
    }

    x += deck_w + g;
    ImGui::SetCursorScreenPos(ImVec2(x, row_y));
    if (skin::DpCombo("##banlist_top", &banlist_idx_, kBanlists, IM_ARRAYSIZE(kBanlists),
                      ban_w, fh))
        SaveSearchPrefs();
    if (skin::DpComboWasOpen()) enter_taken_ = true;

    x += ban_w + g;
    ImGui::SetCursorScreenPos(ImVec2(x, row_y));
    if (skin::DpButton("##newdeck", "+ NEW DECK", new_w, fh, false)) {
        newdeck_open_ = newdeck_focus_ = true;
        newdeck_name_[0] = '\0';
    }

    // SAVE is lit only while there is something to save.
    const bool dirty = (DeckSignature() != saved_sig_);
    x += new_w + g;
    ImGui::SetCursorScreenPos(ImVec2(x, row_y));
    if (dirty) {
        if (skin::DpButton("##save", "SAVE", save_w, fh, true)) SaveCurrent();
    } else {
        ImGui::BeginDisabled();
        skin::DpButton("##save", "SAVE", save_w, fh, false);
        ImGui::EndDisabled();
    }

    x += save_w + g;
    ImGui::SetCursorScreenPos(ImVec2(x, row_y));
    static int menu_sel = -1;              // the row the arrow keys are on, -1 = none yet
    if (skin::DpButton("##deckmore_btn", "...", more_w, fh, false)) {
        ImGui::OpenPopup("##deckmore");
        menu_sel = -1;
    }

    // ── The "..." menu ────────────────────────────────────────────────────────
    ImGui::SetNextWindowSize(ImVec2(S(196.0f), 0.0f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg,       theme::Col(theme::HEX_DP_MENU, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border,        theme::Col(theme::HEX_DP_GOLD, 0.45f));
    ImGui::PushStyleColor(ImGuiCol_Header,        theme::Col(theme::HEX_DP_GOLD, 0.16f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme::Col(theme::HEX_DP_GOLD, 0.14f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,  theme::Col(theme::HEX_DP_GOLD, 0.22f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    ImVec2(0, S(4.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,      ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, S(1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,    S(3.0f));
    if (ImGui::BeginPopup("##deckmore")) {
        // Up / Down walk the menu and Enter picks. The arrows never run a row by
        // themselves here: these are actions, and one of them deletes the deck.
        enter_taken_ = true;
        constexpr int kRows = 7;
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) menu_sel = std::min(menu_sel + 1, kRows - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true))   menu_sel = menu_sel < 0 ? kRows - 1 : std::max(menu_sel - 1, 0);
        const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        const ImVec2 md = ImGui::GetIO().MouseDelta;
        int row = 0;
        auto menu_item = [&](int idx, const char* label, bool danger, bool divider) {
            const int me = row++;
            const float rh = S(34.0f);
            ImGui::PushID(idx);
            const ImVec2 ip = ImGui::GetCursorScreenPos();
            bool hit = ImGui::Selectable("##mi", me == menu_sel, 0, ImVec2(0, rh));
            if (ImGui::IsItemHovered() && (md.x != 0.0f || md.y != 0.0f)) menu_sel = me;
            const bool hov = ImGui::IsItemHovered() || me == menu_sel;
            if (enter && me == menu_sel) { hit = true; ImGui::CloseCurrentPopup(); }
            ImDrawList* pd = ImGui::GetWindowDrawList();
            const float iw = ImGui::GetItemRectSize().x;
            ImFont* bf = fonts::Body ? fonts::Body : ImGui::GetFont();
            const ImU32 col = danger ? theme::U32(theme::HEX_DP_DANGER, 1.0f)
                            : hov    ? theme::U32(theme::HEX_DP_GOLD_HI, 1.0f)
                                     : theme::U32(theme::HEX_DP_INK, 1.0f);
            pd->AddText(bf, S(15.0f),
                        ImVec2(ip.x + S(14.0f), ip.y + (rh - S(15.0f)) * 0.5f), col, label);
            if (divider)
                pd->AddLine(ImVec2(ip.x, ip.y + rh), ImVec2(ip.x + iw, ip.y + rh),
                            theme::U32(theme::HEX_DP_GOLD, 0.12f), S(1.0f));
            ImGui::PopID();
            return hit;
        };
        if (menu_item(0, "Save As...", false, true)) {
            std::strncpy(saveas_name_, deck_name_, sizeof(saveas_name_) - 1);
            saveas_name_[sizeof(saveas_name_) - 1] = '\0';
            show_saveas_dialog_ = true;
        }
        if (menu_item(1, "Rename", false, true)) {
            std::strncpy(rename_buf_, deck_name_, sizeof(rename_buf_) - 1);
            rename_buf_[sizeof(rename_buf_) - 1] = '\0';
            show_rename_dialog_ = true;
        }
        if (menu_item(2, "Sort", false, true)) SortDeck();
        if (menu_item(5, "Copy Share Code", false, true)) CopyShareCode();
        if (menu_item(6, "Import Share Code", false, true)) {
            // Pre-fill from the clipboard when it already holds a code: the
            // usual case is "a friend sent me this, now paste it".
            import_code_[0] = '\0';
            const char* clip = ImGui::GetClipboardText();
            if (clip && deck_code::LooksLikeCode(clip))
                std::snprintf(import_code_, sizeof(import_code_), "%s", clip);
            std::snprintf(import_name_, sizeof(import_name_), "%s", "Imported Deck");
            import_err_.clear();
            show_import_dialog_ = true;
        }
        if (menu_item(3, "Clear", false, true)) {
            main_cards_.clear(); extra_cards_.clear(); side_cards_.clear();
        }
        if (menu_item(4, "Delete Deck", true, false)) show_delete_dialog_ = true;
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(5);

    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y));
    ImGui::Dummy(ImVec2(w, box_h));

    // ── The inline "+ New Deck" row ───────────────────────────────────────────
    // Creates an EMPTY deck and switches to it, which is what the old flow could
    // only do as "clear everything by hand, then Save As".
    if (newdeck_open_) {
        ImGui::Dummy(ImVec2(w, S(6.0f)));
        const float nb_h = pad * 2.0f + labh + S(3.0f) + fh + S(3.0f) + S(12.0f);
        const ImVec2 n0 = ImGui::GetCursorScreenPos();
        const ImVec2 n1(n0.x + w, n0.y + nb_h);
        dl->AddRectFilled(n0, n1, theme::U32(theme::HEX_DP_RED_B, 0.18f), S(4.0f));
        dl->AddRect(n0, n1, theme::U32(theme::HEX_DP_GOLD_HI, 0.50f), S(4.0f), 0, S(1.0f));

        const char* trimmed = newdeck_name_;
        while (*trimmed == ' ') ++trimmed;
        bool taken = false;
        if (*trimmed) {
            for (const auto& d : saved_decks_) {
                if (d.size() != std::strlen(trimmed)) continue;
                bool same = true;
                for (size_t k = 0; k < d.size(); ++k)
                    if (std::tolower((unsigned char)d[k]) !=
                        std::tolower((unsigned char)trimmed[k])) { same = false; break; }
                if (same) { taken = true; break; }
            }
        }
        const bool can_create = (*trimmed != '\0') && !taken;

        dl->AddText(lf, S(12.0f), ImVec2(n0.x + pad, n0.y + pad),
                    theme::U32(theme::HEX_DP_GOLD, 1.0f), "NEW DECK NAME");

        const float ny = n0.y + pad + labh + S(3.0f);
        const float cw = S(100.0f), xw = S(86.0f);
        float nw = w - pad * 2.0f - cw - xw - g * 2.0f;
        if (nw < S(80.0f)) nw = S(80.0f);

        ImGui::SetCursorScreenPos(ImVec2(n0.x + pad, ny));
        if (newdeck_focus_) { ImGui::SetKeyboardFocusHere(); newdeck_focus_ = false; }
        const bool entered = skin::DpTextField("##newdeckname", newdeck_name_,
                                               sizeof(newdeck_name_), nw, fh,
                                               ImGuiInputTextFlags_EnterReturnsTrue,
                                               "Untitled Deck");
        if (entered) { enter_taken_ = true; newdeck_focus_ = !can_create; }      // no name yet, or taken: stay in the box
        ImGui::SetCursorScreenPos(ImVec2(n0.x + pad + nw + g, ny));
        bool confirm = false;
        if (can_create) {
            confirm = skin::DpButton("##ndok", "CONFIRM", cw, fh, true);
        } else {
            ImGui::BeginDisabled();
            skin::DpButton("##ndok", "CONFIRM", cw, fh, false);
            ImGui::EndDisabled();
        }
        ImGui::SetCursorScreenPos(ImVec2(n0.x + pad + nw + g + cw + g, ny));
        const bool nd_esc = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if (skin::DpButton("##ndcancel", "CANCEL", xw, fh, false) || nd_esc) {
            newdeck_open_ = false;
            newdeck_name_[0] = '\0';
            if (nd_esc) skin::ClaimEscape();   // this press closed a row; it does not also leave
        } else if ((confirm || entered) && can_create) {
            CreateNewDeck(trimmed);
            newdeck_open_ = false;
            newdeck_name_[0] = '\0';
        }

        dl->AddText(lf, S(12.0f), ImVec2(n0.x + pad, ny + fh + S(3.0f)),
                    theme::U32(theme::HEX_DP_MUTED, 1.0f),
                    taken ? "A deck with that name already exists."
                          : "Creates an empty deck and switches to it. Press Enter to confirm.");

        ImGui::SetCursorScreenPos(ImVec2(n0.x, n0.y));
        ImGui::Dummy(ImVec2(w, nb_h));
    }
}

// ── Composition ──────────────────────────────────────────────────────────────
// A seam's divider: a gold pin set through the bar in a dark slot, like a
// fitting in a lacquered rod. Its lit half and bronze half meet on the seam
// line, with a bright ridge and a glint on the lit side; it stands one pixel
// proud of the bar and ends in short pointed tips above and below. The colours
// stop at the slot, softly shaded into it, their corners cut. Everything sits
// on whole pixels (P = one crisp pixel at any UI scale), and the pin slims (6,
// 4, then 2 px) next to a narrow segment so a one-card sliver keeps its colour.
// Polygons are wound clockwise for ImGui's antialiasing, and each tip has a
// base triangle under its two halves so their shared edge leaves no hairline.
// sx is the seam (the right segment's first column); [l0,l1) / [r0,r1) are the
// segments either side, `inner` when that segment has a pin at both ends.
static void DrawSeamPin(ImDrawList* dl, float sx, float by0, float by1,
                        float l0, float l1, bool lInner, float r0, float r1, bool rInner) {
    const float P = std::max(1.0f, std::round(S(0.5f)));
    auto fit = [P](float x0, float x1, bool inner) -> int {
        return inner ? (int)std::floor(((x1 - x0) - 6.0f * P) / (2.0f * P)) - 1
                     : (int)std::floor((x1 - x0) / P) - 9;
    };
    const float w = P * (float)std::max(1, std::min(3, std::min(fit(l0, l1, lInner), fit(r0, r1, rInner))));
    auto shadeW = [&](float x0, float x1, bool inner) -> float {
        const float run = (x1 - x0) - (inner ? 2.0f : 1.0f) * (w + P);
        return run >= 12.0f * P ? 2.0f * P : (run >= 7.0f * P ? P : 0.0f);
    };
    const float ewL = shadeW(l0, l1, lInner), ewR = shadeW(r0, r1, rInner);
    const float xl = sx - w - P, xr = sx + w + P, t = by0 - P, b = by1 + P;
    const float tipT = by0 - 4.5f * P, tipB = by1 + 4.5f * P;
    // The colours shading into the slot.
    const ImU32 k0 = theme::U32(0x000000, 0.0f);
    if (ewL > 0.0f) {
        const ImU32 k = theme::U32(0x000000, 0.30f * (ewL == 2.0f * P ? 1.0f : 0.6f));
        dl->AddRectFilledMultiColor(ImVec2(xl - ewL, by0), ImVec2(xl, by1), k0, k, k, k0);
    }
    if (ewR > 0.0f) {
        const ImU32 k = theme::U32(0x000000, 0.30f * (ewR == 2.0f * P ? 1.0f : 0.6f));
        dl->AddRectFilledMultiColor(ImVec2(xr, by0), ImVec2(xr + ewR, by1), k, k0, k0, k);
    }
    // Their corners cut at the slot (one half-dark pixel where there is no room).
    const ImU32 g = theme::U32(theme::HEX_DP_FIELD, 1.0f), gh = theme::U32(theme::HEX_DP_FIELD, 0.5f);
    const float c = 2.0f * P;
    if (ewL == 2.0f * P) {
        dl->AddTriangleFilled(ImVec2(xl - c, by0), ImVec2(xl, by0), ImVec2(xl, by0 + c), g);
        dl->AddTriangleFilled(ImVec2(xl, by1 - c), ImVec2(xl, by1), ImVec2(xl - c, by1), g);
    } else {
        dl->AddRectFilled(ImVec2(xl - P, by0), ImVec2(xl, by0 + P), gh);
        dl->AddRectFilled(ImVec2(xl - P, by1 - P), ImVec2(xl, by1), gh);
    }
    if (ewR == 2.0f * P) {
        dl->AddTriangleFilled(ImVec2(xr, by0), ImVec2(xr + c, by0), ImVec2(xr, by0 + c), g);
        dl->AddTriangleFilled(ImVec2(xr, by1 - c), ImVec2(xr + c, by1), ImVec2(xr, by1), g);
    } else {
        dl->AddRectFilled(ImVec2(xr, by0), ImVec2(xr + P, by0 + P), gh);
        dl->AddRectFilled(ImVec2(xr, by1 - P), ImVec2(xr + P, by1), gh);
    }
    // The setting: a dark slot, rimmed, pointed where the tips are.
    const ImVec2 hex[6] = { ImVec2(sx, tipT - 1.3f * P), ImVec2(xr, t - 0.4f * P), ImVec2(xr, b + 0.4f * P),
                            ImVec2(sx, tipB + 1.3f * P), ImVec2(xl, b + 0.4f * P), ImVec2(xl, t - 0.4f * P) };
    dl->AddConvexPolyFilled(hex, 6, theme::U32(0x070304, 1.0f));
    // The pin: lit half and bronze half.
    const ImU32 lt = theme::U32(0xF2D898), lb = theme::U32(0xCFA862);
    const ImU32 st = theme::U32(0xA07A3E), sb = theme::U32(0x684622);
    dl->AddRectFilledMultiColor(ImVec2(sx - w, t), ImVec2(sx, b), lt, lt, lb, lb);
    dl->AddRectFilledMultiColor(ImVec2(sx, t), ImVec2(sx + w, b), st, st, sb, sb);
    // Its tips: a base, then the lit and shaded halves.
    dl->AddTriangleFilled(ImVec2(sx - w, t), ImVec2(sx, tipT), ImVec2(sx + w, t), theme::U32(0xC9A35E));
    dl->AddTriangleFilled(ImVec2(sx + w, b), ImVec2(sx, tipB), ImVec2(sx - w, b), theme::U32(0x7A5428));
    dl->AddTriangleFilled(ImVec2(sx - w, t), ImVec2(sx, tipT), ImVec2(sx, t),     theme::U32(0xFFF0C2));
    dl->AddTriangleFilled(ImVec2(sx, t),     ImVec2(sx, tipT), ImVec2(sx + w, t), theme::U32(0xC9A35E));
    dl->AddTriangleFilled(ImVec2(sx, b),     ImVec2(sx, tipB), ImVec2(sx - w, b), theme::U32(0xB48A48));
    dl->AddTriangleFilled(ImVec2(sx + w, b), ImVec2(sx, tipB), ImVec2(sx, b),     theme::U32(0x4A2F14));
    // Ridge, the bronze side's outer edge, and the glint.
    const ImU32 rgA = theme::U32(0xFFF6D8, 1.0f), rgB = theme::U32(0xFFF6D8, 0.5f);
    dl->AddRectFilledMultiColor(ImVec2(sx - P, t), ImVec2(sx, b), rgA, rgA, rgB, rgB);
    if (w > P) dl->AddRectFilled(ImVec2(sx + w - P, t), ImVec2(sx + w, b), theme::U32(0x2A1808, 0.30f));
    dl->AddRectFilled(ImVec2(sx - P, by0 + P), ImVec2(sx, by0 + 2.0f * P), theme::U32(0xFFFFFF, 0.95f));
}

// The monster / spell / trap mix of the MAIN deck as one stacked bar plus a
// legend. It answers, at a glance, the question the three section counters
// cannot: whether the deck you are holding is monster-heavy or spell-heavy.
// Colours the vertices from v0 on by height: `top` at y0, `mid` at ym, `bot`
// at y1, keeping each vertex's own alpha (so antialiased edges stay soft).
// Draw the shape in white first, then call this on what it added.
static void ShadeY3(ImDrawList* dl, int v0, float y0, float ym, float y1,
                    uint32_t top, uint32_t mid, uint32_t bot) {
    auto c4 = [](uint32_t hex) {
        return ImVec4(((hex >> 16) & 0xFF) / 255.0f, ((hex >> 8) & 0xFF) / 255.0f,
                      (hex & 0xFF) / 255.0f, 1.0f);
    };
    const ImVec4 a = c4(top), m = c4(mid), b = c4(bot);
    for (int v = v0; v < dl->VtxBuffer.Size; ++v) {
        ImDrawVert& vx = dl->VtxBuffer[v];
        const bool upper = vx.pos.y < ym;
        const ImVec4& p = upper ? a : m;
        const ImVec4& q = upper ? m : b;
        const float lo = upper ? y0 : ym, hi = upper ? ym : y1;
        float f = (hi > lo) ? (vx.pos.y - lo) / (hi - lo) : 0.0f;
        f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
        const ImU32 alpha = vx.col & IM_COL32_A_MASK;
        vx.col = (ImGui::ColorConvertFloat4ToU32(ImVec4(p.x + (q.x - p.x) * f, p.y + (q.y - p.y) * f,
                                                        p.z + (q.z - p.z) * f, 1.0f))
                  & ~IM_COL32_A_MASK) | alpha;
    }
}

void ScreenDeckEditor::RenderComposition(float w) {
    int mons = 0, spells = 0, traps = 0;
    for (const auto& e : main_cards_) {
        const Card* c = card_db::Find(e.id);
        if (!c)                 continue;
        if      (c->isMonster()) mons   += e.count;
        else if (c->isSpell())   spells += e.count;
        else                     traps  += e.count;
    }
    const int total = mons + spells + traps;

    const float pad = S(5.0f);
    const float h   = pad * 2.0f + S(16.0f);
    ImDrawList* dl  = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + w, p0.y + h);
    dl->AddRectFilled(p0, p1, theme::U32(theme::HEX_BLACK, 0.20f), S(4.0f));
    dl->AddRect(p0, p1, theme::U32(theme::HEX_DP_GOLD, 0.18f), S(4.0f), 0, S(1.0f));

    ImFont* lf = fonts::Body ? fonts::Body : ImGui::GetFont();
    const float cy = (p0.y + p1.y) * 0.5f;
    float x = p0.x + pad;

    dl->AddText(lf, S(12.0f), ImVec2(x, cy - S(6.0f)),
                theme::U32(theme::HEX_DP_MUTED, 1.0f), "COMPOSITION");
    x += lf->CalcTextSizeA(S(12.0f), FLT_MAX, 0.0f, "COMPOSITION").x + S(14.0f);

    // Legend and the dirty readout are measured first so the bar can take
    // whatever horizontal room is actually left, rather than a guessed share.
    char lm[24], ls[24], lt[24];
    std::snprintf(lm, sizeof(lm), "Monsters %d", mons);
    std::snprintf(ls, sizeof(ls), "Spells %d",   spells);
    std::snprintf(lt, sizeof(lt), "Traps %d",    traps);
    const char* legend[3] = { lm, ls, lt };
    // Each colour as three tones, top to bottom: deep, muted metals in keeping
    // with the rest of the panel (antique bronze, verdigris, garnet), shaded
    // gently so the bar has some depth without turning glossy.
    const uint32_t ltop[3] = { 0xE2B272, 0x78CCBA, 0xD682BA };
    const uint32_t lmid[3] = { 0xBF8744, 0x3D9F8D, 0xAA4B8C };
    const uint32_t lbot[3] = { 0x6E4620, 0x1C5249, 0x531E42 };
    const int      lnum[3] = { mons, spells, traps };

    float legend_w = 0.0f;
    for (int i = 0; i < 3; ++i)
        legend_w += S(8.0f) + S(7.0f) + lf->CalcTextSizeA(S(13.0f), FLT_MAX, 0.0f, legend[i]).x
                  + (i < 2 ? S(14.0f) : 0.0f);

    const bool dirty = (DeckSignature() != saved_sig_);
    const char* dtx  = dirty ? "UNSAVED CHANGES" : "ALL CHANGES SAVED";
    const float dtw  = lf->CalcTextSizeA(S(12.0f), FLT_MAX, 0.0f, dtx).x;

    float bar_w = (p1.x - pad - dtw - S(16.0f)) - legend_w - S(14.0f) - x;
    if (bar_w < S(60.0f)) bar_w = S(60.0f);

    // The stacked bar.
    // Every edge on a whole pixel, and each segment starts exactly where the
    // last one ended (cumulative, rounded once). Fractional edges made each
    // colour's top, bottom and seams fall on different sub-pixels, so the
    // three never sat flush; and the plain segments were cut square by a clip
    // over a rounded groove, so the groove's rounded ends showed around them.
    const float bh = std::round(S(8.0f));
    const float by0 = std::round(cy - bh * 0.5f), by1 = by0 + bh;
    const float bx0 = std::round(x), bx1 = std::round(x + bar_w);
    const float rr  = bh * 0.5f;
    dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), theme::U32(theme::HEX_DP_FIELD, 1.0f), rr);
    if (total > 0) {
        int first = -1, last = -1;
        for (int i = 0; i < 3; ++i)
            if (lnum[i] > 0) { if (first < 0) first = i; last = i; }
        int run = 0;
        // Where each drawn segment starts and ends, for the seam gems below.
        float seg0[3] = { 0, 0, 0 }, seg1[3] = { 0, 0, 0 };
        int nd = 0;
        for (int i = 0; i < 3; ++i) {
            if (lnum[i] <= 0) continue;
            const float sx0 = std::round(bx0 + (bx1 - bx0) * ((float)run / (float)total));
            run += lnum[i];
            const float sx1 = (i == last) ? bx1
                                          : std::round(bx0 + (bx1 - bx0) * ((float)run / (float)total));
            if (sx1 <= sx0) continue;
            // Every segment is the SAME shape — the whole rounded bar — cut to
            // its own columns by a clip. Drawing them as separate rectangles gave
            // the rounded end pieces a soft antialiased rim that the square middle
            // piece did not have, so the colours never sat on one line.
            dl->PushClipRect(ImVec2(sx0, by0 - 2.0f), ImVec2(sx1, by1 + 2.0f), true);
            const int v0 = dl->VtxBuffer.Size;
            dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), IM_COL32_WHITE, rr);
            ShadeY3(dl, v0, by0, by0 + bh * 0.45f, by1, ltop[i], lmid[i], lbot[i]);
            dl->PopClipRect();
            seg0[nd] = sx0; seg1[nd] = sx1; ++nd;
        }
        (void)first;
        // A faint dark rim, so the bar sits in the panel instead of on it.
        dl->AddRect(ImVec2(bx0 - 0.5f, by0 - 0.5f), ImVec2(bx1 + 0.5f, by1 + 0.5f),
                    theme::U32(0x000000, 0.45f), rr + 0.5f, 0, 1.0f);
        // A gilded pin through every seam, so no two colours meet edge to
        // edge: two saturated hues side by side (teal against magenta above
        // all) fool the eye into seeing one sit a pixel higher than the other,
        // though every edge is on the same whole pixel. It rides the seam as
        // the counts change. See DrawSeamPin.
        for (int k = 1; k < nd; ++k)
            DrawSeamPin(dl, seg0[k], by0, by1, seg0[k - 1], seg1[k - 1], k - 1 > 0,
                        seg0[k], seg1[k], k < nd - 1);
    }
    x += bar_w + S(14.0f);

    for (int i = 0; i < 3; ++i) {
        {
            const ImVec2 dc(x + S(4.0f), cy);
            const float  dr = S(4.0f);
            dl->AddCircleFilled(dc, dr + 1.0f, theme::U32(0x000000, 0.45f), 20);
            const int v0 = dl->VtxBuffer.Size;
            dl->AddCircleFilled(dc, dr, IM_COL32_WHITE, 20);
            ShadeY3(dl, v0, dc.y - dr, dc.y, dc.y + dr, ltop[i], lmid[i], lbot[i]);
        }
        x += S(8.0f) + S(7.0f);
        dl->AddText(lf, S(13.0f), ImVec2(x, cy - S(6.5f)),
                    theme::U32(theme::HEX_DP_INK, 0.85f), legend[i]);
        x += lf->CalcTextSizeA(S(13.0f), FLT_MAX, 0.0f, legend[i]).x + S(14.0f);
    }

    dl->AddText(lf, S(12.0f), ImVec2(p1.x - pad - dtw, cy - S(6.0f)),
                theme::U32(dirty ? theme::HEX_DP_GOLD : theme::HEX_DP_DIM, 1.0f), dtx);

    ImGui::Dummy(ImVec2(w, h));
}

void ScreenDeckEditor::RenderDeckList() {
    const float w = ImGui::GetContentRegionAvail().x;

    // No ItemSpacing between the three blocks: each draws its own frame and
    // advances by exactly its own height, and the gaps are explicit Dummies, so
    // the vertical budget for the card grid below is a sum of known numbers
    // rather than a sum of numbers plus whatever the style happened to be.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(6.0f), 0.0f));

    RenderDeckToolbar(w);
    ImGui::Dummy(ImVec2(w, S(6.0f)));
    RenderComposition(w);
    ImGui::Dummy(ImVec2(w, S(6.0f)));

    // ── The sections, in a framed well of their own ───────────────────────────
    // Everything above stays pinned; only the card sections scroll.
    const float spad  = S(8.0f);
    const ImVec2 sa   = ImGui::GetCursorScreenPos();
    float sec_h = ImGui::GetContentRegionAvail().y;
    if (sec_h < S(160.0f)) sec_h = S(160.0f);
    const ImVec2 sb(sa.x + w, sa.y + sec_h);
    {
        ImDrawList* sdl = ImGui::GetWindowDrawList();
        sdl->AddRectFilled(sa, sb, theme::U32(theme::HEX_BLACK, 0.26f), S(4.0f));
        sdl->AddRect(sa, sb, theme::U32(theme::HEX_DP_GOLD, 0.30f), S(4.0f), 0, S(1.0f));
    }
    ImGui::PopStyleVar();   // block ItemSpacing

    // TRUE card aspect (height / width). The art is 560x816 (and a real card is 59:86 = 1.4576), so
    // this must be 816/560 = 1.4571. It was 70.5/53.5 = 1.3178 — the ratio of a card
    // including its printed border margins, not of the image we actually draw.
    //
    // DrawCardFit LETTERBOXES into whatever rect it's handed, so a too-square slot
    // made every card render ~9.6% narrower than its slot: squashed-looking, with
    // dead space at the sides — and the hover rim, which is drawn on the SLOT, sat
    // outside the card by exactly that gap.
    const float kCardRatio = 816.0f / 560.0f;
    float gap = S(4.0f);

    // Extra and Side decks each cap at 15 and pack 15 cards per row, so they are
    // always exactly ONE row and MUST scale identically. We size that single row
    // from the column width (a slight over-estimate vs the child's inner width,
    // which guarantees the row fits with a little vertical slack). Main packs 12
    // per row and takes the remaining vertical space.
    // The three sections now live inside their own scroller (see below), whose
    // permanent scrollbar eats a slice of this width — count it here or the
    // one-row height derived from it comes out slightly too tall.
    float col_w        = (w - spad * 2.0f) - ImGui::GetStyle().ScrollbarSize;
    // Derive the one-row card size from the CHILD's inner width (col_w minus the
    // child window padding) so the section height matches the rendered row
    // instead of over-reserving slack beneath it.
    float side_card_w  = (col_w - S(12.0f) - gap * 14.0f) / 15.0f;
    if (side_card_w < S(8.0f)) side_card_w = S(8.0f);
    float side_card_h  = side_card_w * kCardRatio;

    // ── Fit-to-height budget: MAIN + EXTRA on open, SIDE below the fold ───────
    // The three sections used to be squeezed so all of them fit the column at
    // once, which cost Main two rows of cards for a Side deck most players never
    // touch. Now the sections live in their own scroller: Main and Extra are laid
    // out to fill exactly one screenful, and Side hangs below it — one scroll
    // down. Main therefore reclaims the whole of Side's old band (its header, its
    // card row and both gaps) and shows that many more cards on open.
    // One 15-wide row plus a hair of slack. The pad was S(6); it is S(2) now
    // because side_card_h is already the exact rendered card height, so all S(6)
    // ever did was hold empty band under the Extra row — band that is better
    // spent on a Main Deck row.
    float other_h = side_card_h + S(2.0f);
    // Main's height needs the scroller's own viewport, so it's computed just
    // inside it (main_h, below) rather than here — and so is the ceiling on the
    // card size that keeps all sixty visible (main_cap_h).
    float main_cap_h = 0.0f;

    auto draw_empty = [&](float cw, const char* msg) {
        // `tw`, not `w` — the column's width is `w` in this function's scope now.
        const float tw = ImGui::CalcTextSize(msg).x;
        ImGui::SetCursorPosX((cw - tw) * 0.5f);
        ImGui::TextColored(theme::Col(theme::HEX_DP_DIM), "%s", msg);
    };

    // Vertically-centered single-line empty message for the compact sections.
    auto draw_empty_centered = [&](const char* msg) {
        float ah = ImGui::GetContentRegionAvail().y;
        float lh = ImGui::GetTextLineHeight();
        ImGui::Dummy(ImVec2(0, (ah - lh) * 0.5f));
        draw_empty(ImGui::GetContentRegionAvail().x, msg);
    };

    // The deck's ace, read once for all three sections. Only the FIRST copy
    // found (Main, then Extra, then Side) wears the marker: the ace is a card,
    // not a slot, and three diamonds in a row would read as three aces.
    const uint32_t ace_id = deck_ace::Get(deck_name_);
    bool ace_marked = false;

    // Renders a deck section as a grid of card-art thumbnails (EdoPro-style).
    // `per_row` fixes how many cards fit on each line: card width is derived so
    // exactly that many (plus gaps) span the section width, and wrapping is
    // count-based so the row count is exact regardless of sub-pixel rounding.
    // `section` (0=main,1=extra,2=side) tags the reorder drag payload so a stack
    // can be dragged to a new position WITHIN its section (pre-arranging order).
    // Left-click removes one copy of that card; right-click removes the whole
    // stack. Hover shows the card in the preview box.
    // `max_card_h` (0 = none) is a CEILING on the card height, so a section can be
    // bounded by the room it has as well as by the room it spans. Without it the
    // card size is a pure division of the width, and on a wide window that makes
    // five rows of Main taller than the section — the deck hides part of itself,
    // which is the one thing this grid is not allowed to do. When the ceiling
    // bites, the grid CENTRES rather than hugging the left edge.
    auto render_cards = [&](std::vector<DeckEntry>& cards, int per_row, int section,
                            float max_card_h = 0.0f) {
        if (per_row < 1) per_row = 1;
        float g = S(4.0f);
        float avail_w = ImGui::GetContentRegionAvail().x;
        float card_w = (avail_w - g * (float)(per_row - 1)) / (float)per_row;
        if (max_card_h > 0.0f) {
            const float wcap = max_card_h / kCardRatio;
            if (card_w > wcap) card_w = wcap;
        }
        if (card_w < S(8.0f)) card_w = S(8.0f);
        float card_h = card_w * kCardRatio;   // same true aspect as the side rows

        // When the height ceiling bites, the row comes out narrower than the
        // section. The leftover is spent on the HORIZONTAL gaps first: a grid
        // that still spans its section with a little more air between the cards
        // reads as deliberate, where the same grid pushed against one edge with a
        // band of dead mat beside it reads as a layout that gave up. Only what
        // the gaps cannot absorb (capped at 3x, past which it stops looking like
        // spacing) is centred.
        //
        // The VERTICAL gap does not move with it. row_h is what the fit budget
        // above was solved against, and widening the pitch would push the fifth
        // row of a full Main straight back out of the section.
        float gx = g;
        const float gy = g;
        if (per_row > 1) {
            const float slack = avail_w - card_w * (float)per_row;
            if (slack > gx * (float)(per_row - 1)) {
                gx = slack / (float)(per_row - 1);
                if (gx > g * 3.0f) gx = g * 3.0f;
            }
        }
        float row_h  = card_h + gy;

        // Remember the MAIN section's card size so a card dragged from the search
        // results carries a ghost matching the deck's card size.
        if (section == 0) { main_card_w_ = card_w; main_card_h_ = card_h; }
        // And each section's draw height, so a deck opened later can ask for
        // its thumbnails before the first frame that draws them.
        if (section >= 0 && section < 3) s_de_grid_thumb_h[section] = (int)card_h;

        ImDrawList* dl = ImGui::GetWindowDrawList();

        const float ox = ImGui::GetCursorScreenPos().x;   // the section's left edge
        const float grid_w = card_w * (float)per_row + gx * (float)(per_row - 1);
        float x0 = ox + (avail_w - grid_w) * 0.5f;
        if (x0 < ox) x0 = ox;
        float y0 = ImGui::GetCursorScreenPos().y;
        float x = x0, y = y0;
        int   col = 0, row = 0;
        int   removed_index = -1;
        bool  remove_stack  = false;
        // Middle-click adds ANOTHER copy. Deferred like the removal below: adding
        // straight from the loop would push_back into `cards` while we're iterating
        // it, invalidating the iteration mid-frame.
        uint32_t add_copy_id = 0;

        // Per-card geometry, used after the loop to turn a drop location into an
        // insertion index (reading order: left→right, top→bottom).
        struct Slot { int row; float cx; };
        std::vector<Slot> slots;
        slots.reserve(cards.size());

        for (int i = 0; i < (int)cards.size(); ++i) {
            DeckEntry& e = cards[i];
            // Each card is its own entry now (count == 1), but keep the loop so a
            // stray count>1 still renders safely.
            for (int copy = 0; copy < e.count; ++copy) {
                if (col >= per_row) { col = 0; ++row; x = x0; y += row_h; }

                ImVec2 cmin(x, y);
                ImVec2 cmax(x + card_w, y + card_h);
                slots.push_back(Slot{ row, (cmin.x + cmax.x) * 0.5f });

                ImGui::PushID(i * 100 + copy);
                ImGui::SetCursorScreenPos(cmin);
                bool clicked = ImGui::InvisibleButton("##card", ImVec2(card_w, card_h));
                bool hov     = ImGui::IsItemHovered();
                bool rclick  = ImGui::IsItemClicked(ImGuiMouseButton_Right);
                bool mclick  = ImGui::IsItemClicked(ImGuiMouseButton_Middle);

                int tw=0, th=0;
                // The small image only — see the note on s_de_list_thumb_h. The
                // grid draws every card of the section every frame, so there is
                // no look-ahead to do here: each one is a live request.
                float tfade = 1.0f;
                ImTextureID tex = textures::GetThumb(e.id, (int)card_h, &tw, &th, &tfade);

                // Drag SOURCE — the cursor carries this card's thumbnail at the
                // deck's card size, centered on the cursor (no default tooltip).
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
                    ReorderPayload rp{ section, i };
                    ImGui::SetDragDropPayload("KAIDAN_REORDER", &rp, sizeof(rp));
                    DrawCenteredDragGhost(tex, card_w, card_h);
                    ImGui::EndDragDropSource();
                }
                ImGui::PopID();

                // Is THIS card the one currently on the cursor? Compare the live
                // payload's (section, entry) against ours — matching by id would
                // lift every copy of the card, not the one you grabbed.
                bool being_dragged = false;
                if (const ImGuiPayload* pl = ImGui::GetDragDropPayload()) {
                    if (pl->IsDataType("KAIDAN_REORDER") &&
                        pl->DataSize == (int)sizeof(ReorderPayload)) {
                        const ReorderPayload* rp = (const ReorderPayload*)pl->Data;
                        being_dragged = (rp->section == section && rp->entry == i);
                    }
                }

                if (being_dragged) {
                    // LIFTED: leave an empty socket, don't draw the card here. It
                    // was drawn unconditionally, so the cursor's copy AND the
                    // original showed at once — which reads as the drag SPAWNING a
                    // duplicate and abandoning the original, rather than picking the
                    // card up. The socket also shows where it'll snap back to if you
                    // drop it nowhere.
                    dl->AddRectFilled(cmin, cmax, theme::U32(theme::HEX_BLACK, 0.35f), S(3.0f));
                    dl->AddRect(cmin, cmax, theme::U32(theme::HEX_GOLD, 0.45f), S(3.0f), 0, S(1.5f));
                } else {
                    DrawCardFit(dl, tex, tw, th, cmin, cmax, false, tfade);
                    // The foil on this copy — or, while the Foils window has one
                    // picked, a preview of it on the card under the cursor.
                    int foil = foils::Find(e.foil);
                    if (show_foils_ && hov && foil_pick_ >= 0) foil = foil_pick_;
                    if (foil > 0 && tex && tw > 0 && th > 0) {
                        const float bw = cmax.x - cmin.x, bh = cmax.y - cmin.y;
                        const float sc = (bw / tw < bh / th) ? bw / tw : bh / th;
                        const float dw = tw * sc, dh = th * sc;
                        const ImVec2 fa(cmin.x + (bw - dw) * 0.5f, cmin.y + (bh - dh) * 0.5f);
                        foils::DrawRect(dl, foil, fa, ImVec2(fa.x + dw, fa.y + dh), tfade);
                    }
                }
                // Red rim when hovered — normally, AND while a card is being
                // dragged over this one, so you can see the drop target. Gold
                // while foiling: the click paints, it does not remove.
                bool drag_over = (ImGui::GetDragDropPayload() != nullptr) &&
                                 ImGui::IsMouseHoveringRect(cmin, cmax);
                if (hov || drag_over) {
                    const bool painting = show_foils_ && foil_pick_ >= 0 && !drag_over;
                    dl->AddRect(cmin, cmax, painting ? theme::U32(theme::HEX_DP_GOLD)
                                                     : theme::U32(theme::HEX_CRIMSON),
                                0, 0, S(2.0f));
                    if (hov) { next_hover_ = e.id; next_hover_foil_ = foils::Find(e.foil); }
                }
                // The ace marker: a gold diamond pinned to the card's top-left
                // corner, on a dark backing so it reads over any artwork. Sized
                // from the card so it is the same proportion in Main's rows and
                // in the smaller Extra / Side ones.
                if (ace_id != 0 && e.id == ace_id && !ace_marked) {
                    ace_marked = true;
                    if (!being_dragged) {
                        float ar = card_w * 0.12f;
                        if (ar < S(3.5f)) ar = S(3.5f);
                        if (ar > S(6.5f)) ar = S(6.5f);
                        const ImVec2 ac(cmin.x + ar + S(1.5f), cmin.y + ar + S(1.5f));
                        // A cut gem rather than flat paint: a metal rim lit from
                        // above (pale at the top, deep brown at the bottom), a dark
                        // line inside it, and a gold face shading from pale gold
                        // through mid gold to bronze. Each layer is drawn white-ish
                        // and then coloured by height, three stops top to bottom.
                        struct Stop { float y; ImVec4 c; };
                        auto diamond = [&](float rr, ImU32 dcol) {
                            dl->AddQuadFilled(ImVec2(ac.x, ac.y - rr), ImVec2(ac.x + rr, ac.y),
                                              ImVec2(ac.x, ac.y + rr), ImVec2(ac.x - rr, ac.y),
                                              dcol);
                        };
                        auto shaded = [&](float rr, ImVec4 top, ImVec4 mid, ImVec4 bot) {
                            const int v0 = dl->VtxBuffer.Size;
                            diamond(rr, IM_COL32_WHITE);
                            const Stop st[3] = { { ac.y - rr, top }, { ac.y, mid }, { ac.y + rr, bot } };
                            for (int v = v0; v < dl->VtxBuffer.Size; ++v) {
                                ImDrawVert& vx = dl->VtxBuffer[v];
                                const int k = vx.pos.y < ac.y ? 0 : 1;
                                float f = (vx.pos.y - st[k].y) / (st[k + 1].y - st[k].y);
                                f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
                                const ImVec4& a = st[k].c; const ImVec4& b = st[k + 1].c;
                                const ImU32 alpha = vx.col & IM_COL32_A_MASK;
                                vx.col = (ImGui::ColorConvertFloat4ToU32(ImVec4(
                                              a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f,
                                              a.z + (b.z - a.z) * f, 1.0f)) & ~IM_COL32_A_MASK) | alpha;
                            }
                        };
                        auto rgb = [](int r, int g, int b) {
                            return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, 1.0f);
                        };
                        diamond(ar + S(1.0f), theme::U32(theme::HEX_BLACK, 0.80f));
                        shaded(ar,          rgb(190, 180, 160), rgb(110, 94, 64),  rgb(58, 41, 16));   // rim
                        diamond(ar * 0.92f, IM_COL32(96, 76, 40, 255));                              // inner line
                        shaded(ar * 0.86f,  rgb(246, 231, 177), rgb(220, 185, 102), rgb(150, 112, 47)); // face
                    }
                }
                if (clicked && show_foils_) {
                    // The Foils window is open: a left click paints this one copy
                    // with the picked foil (clicking the same foil again takes it
                    // off) instead of removing the card.
                    if (foil_pick_ > 0) {
                        const char* key = foils::KeyOf(foil_pick_);
                        if (std::strcmp(e.foil, key) == 0) e.foil[0] = '\0';
                        else std::snprintf(e.foil, sizeof(e.foil), "%s", key);
                    } else if (foil_pick_ == 0) {
                        e.foil[0] = '\0';
                    } else {
                        ShowToast("Pick a foil first");
                    }
                } else if (clicked) { removed_index = i; remove_stack = false; }
                if (rclick)  { removed_index = i; remove_stack = true;  }
                if (mclick)  { add_copy_id = e.id; }   // middle-click: +1 copy

                x += card_w + gx;
                ++col;
            }
        }

        float grid_bottom = (cards.empty() ? y0 : y + card_h);

        // Advance the ImGui cursor past the grid so scroll height is correct.
        // From the section's own left edge, not the (possibly centred) grid's, or
        // the reserved width would overrun the section by the centring offset.
        ImGui::SetCursorScreenPos(ImVec2(ox, y0));
        ImGui::Dummy(ImVec2(avail_w, grid_bottom - y0));

        // ── Single position-based drop target over the whole section ───────────
        // Computes a reading-order insert index from the cursor location, then
        // either reorders an existing card or inserts a card from the search
        // list at that exact slot. One custom target avoids per-item drop-target
        // priority ambiguity (which previously made positional drops unreliable).
        int   drop_reorder_from = -1, drop_reorder_to = -1;
        int   xmove_from_sec = -1, xmove_from_entry = -1, xmove_to_idx = -1;
        uint32_t drop_insert_id = 0;  int drop_insert_at = -1;
        {
            ImGuiWindow* win = ImGui::GetCurrentWindow();
            if (ImGui::BeginDragDropTargetCustom(win->Rect(), win->ID)) {
                ImVec2 mp = ImGui::GetIO().MousePos;
                int mrow = (int)std::floor((mp.y - y0) / row_h);
                int idx = 0;
                for (auto& s : slots) {
                    bool before = (s.row < mrow) || (s.row == mrow && s.cx <= mp.x);
                    if (before) ++idx;
                }
                if (const ImGuiPayload* pr =
                        ImGui::AcceptDragDropPayload("KAIDAN_REORDER")) {
                    if (pr->DataSize == (int)sizeof(ReorderPayload)) {
                        ReorderPayload rp = *(const ReorderPayload*)pr->Data;
                        if (rp.section == section) {       // same section → reorder
                            drop_reorder_from = rp.entry; drop_reorder_to = idx;
                        } else {                           // other section → move in
                            xmove_from_sec = rp.section; xmove_from_entry = rp.entry;
                            xmove_to_idx = idx;
                        }
                    }
                } else if (const ImGuiPayload* pc =
                               ImGui::AcceptDragDropPayload("KAIDAN_CARD")) {
                    if (pc->DataSize == (int)sizeof(uint32_t)) {
                        drop_insert_id = *(const uint32_t*)pc->Data;
                        drop_insert_at = idx;
                    }
                }
                ImGui::EndDragDropTarget();
            }
        }

        // Apply mutations AFTER drawing (mutating mid-iteration is unsafe).
        if (add_copy_id != 0 && removed_index < 0) {
            // Middle-click → one more copy in THIS SAME section. AddCardToDeckSection
            // enforces the 3-of rule, the section cap and the extra-deck routing, so
            // "if able" is its call — a middle-click that isn't allowed simply does
            // nothing rather than producing an illegal deck.
            if (const Card* ac = card_db::Find(add_copy_id))
                AddCardToDeckSection(ac, section);
        }
        if (removed_index >= 0) {
            uint32_t rid = cards[removed_index].id;
            if (remove_stack) {
                cards.erase(std::remove_if(cards.begin(), cards.end(),
                            [rid](const DeckEntry& d){ return d.id == rid; }),
                            cards.end());
            } else {
                cards.erase(cards.begin() + removed_index);
            }
        } else if (drop_reorder_from >= 0) {
            MoveDeckEntry(cards, drop_reorder_from, drop_reorder_to);
        } else if (xmove_from_sec >= 0) {
            MoveEntryAcrossSections(xmove_from_sec, xmove_from_entry, section, xmove_to_idx);
        } else if (drop_insert_id != 0) {
            const Card* ic = card_db::Find(drop_insert_id);
            if (!InsertCardAt(section, drop_insert_at, ic))
                AddCardToDeck(ic);
        }
    };

    // Accept a dropped card into the given section. Uses the current window's
    // rect as a custom drop target so it works over the card grid.
    auto accept_drop = [&](int section) {
        ImGuiWindow* win = ImGui::GetCurrentWindow();
        ImRect r = win->Rect();
        if (ImGui::BeginDragDropTargetCustom(r, win->ID)) {
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("KAIDAN_CARD")) {
                if (pl->DataSize == (int)sizeof(uint32_t)) {
                    uint32_t cid = *(const uint32_t*)pl->Data;
                    const Card* c = card_db::Find(cid);
                    if (c) AddCardToDeckSection(c, section);
                }
            } else if (const ImGuiPayload* pr =
                           ImGui::AcceptDragDropPayload("KAIDAN_REORDER")) {
                // Card dragged from another section into this (empty) one.
                if (pr->DataSize == (int)sizeof(ReorderPayload)) {
                    ReorderPayload rp = *(const ReorderPayload*)pr->Data;
                    MoveEntryAcrossSections(rp.section, rp.entry, section, -1);
                }
            }
            ImGui::EndDragDropTarget();
        }
    };

    // ── The three sections, in a scroller of their own ────────────────────────
    // Everything above this point (the deck controls and the searcher) stays
    // pinned; only the card sections scroll. AlwaysVerticalScrollbar for the same
    // reason ##main_body uses it — a scrollbar that appears on frame 2 would
    // silently restyle every card's width — and because a permanently visible bar
    // is the cue that the Side deck is down there.
    ImGui::SetCursorScreenPos(ImVec2(sa.x + spad, sa.y + spad));
    ImGui::BeginChild("##deck_sections", ImVec2(w - spad * 2.0f, sec_h - spad * 2.0f),
                      false, ImGuiWindowFlags_AlwaysVerticalScrollbar);

    // Halve the vertical rhythm INSIDE the scroller. The app style's S(8) gap is
    // sized for stacked forms; here it lands four times above the fold — under the
    // MAIN DECK bar, above and below the EXTRA DECK bar — as four bands of empty
    // mat between elements that read better tight against each other. S(4) still
    // separates them; the S(16) it gives back is a further chunk of card row.
    // Pushed rather than hard-coded so sp_y below reads the SAME number the gaps
    // actually draw with — the budget and the layout cannot drift apart.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(ImGui::GetStyle().ItemSpacing.x, S(4.0f)));

    // One screenful of that scroller. MAIN + EXTRA are sized to fill it exactly,
    // so SIDE begins just past the bottom edge.
    float view_h  = ImGui::GetContentRegionAvail().y;
    float sp_y    = ImGui::GetStyle().ItemSpacing.y;
    float frame_h = DeckHeaderH();                     // one section header's band
    // Above the fold, in order: MAIN header, main body, Spacing(), EXTRA header,
    // extra body — five items, so four ItemSpacing gaps between them (the
    // Spacing() item is zero-height itself; it earns its keep as the extra gap).
    // The gap + Spacing() that follow EXTRA used to be RESERVED here (sp_y * 2),
    // which parked the Extra row two gaps clear of the fold and left a visible
    // dead band under it — the band this pass is reclaiming. It is zero now, so
    // the Extra row's last pixel lands on the fold and Extra sits snug to the
    // bottom of the panel. Nothing is lost by it: SIDE still begins below the
    // fold (the scroller's own bottom WindowPadding sits between them), and the
    // permanent scrollbar on ##deck_sections is what advertises that it is down
    // there — the sliver of header never was.
    float fold_gap = 0.0f;
    // How much of the SIDE header band is left peeking above the fold: enough to
    // read as "there is more below", not enough to read as a clipped row. The
    // scroller's bottom WindowPadding already sits under the last item and is
    // part of that sliver, so it comes off the target rather than adding to it.
    float peek = S(6.0f) - ImGui::GetStyle().WindowPadding.y;
    if (peek < 0.0f) peek = 0.0f;
    // ── The rule this grid is not allowed to break ───────────────────────────
    // A full 60-card Main is visible without scrolling, with Extra's fifteen on
    // one line under it; Side stays below the fold, one scroll down. Twelve
    // across makes a full Main five rows, and on a wide window the width-derived
    // card is big enough that five of those rows run past the bottom edge — so
    // the cards are bounded by the room the sections HAVE as well as by the room
    // they span, and Main and Extra shrink by the SAME factor so Extra never ends
    // up with bigger cards than the deck it supports.
    //
    // k is solved with the constant terms taken OUT of the budget first. They do
    // not scale — a gap is a gap at any card size — and leaving them in makes the
    // solve affine, which is the failure this project has hit before: the factor
    // comes out systematically too large and the last row clips by exactly the
    // constants' share.
    {
        const int   rows   = (kMaxMain + 11) / 12;      // 60 across twelve -> 5
        const float body_w = col_w - S(12.0f);   // ##main_body's padding; it has no bar
        float mch_nat = ((body_w - gap * 11.0f) / 12.0f) * kCardRatio;   // natural
        if (mch_nat < S(12.0f)) mch_nat = S(12.0f);

        const float have  = view_h - (frame_h * 2.0f + sp_y * 4.0f + fold_gap + peek);
        const float fixed = gap * (float)(rows - 1)   // the gaps between Main's rows
                          + S(12.0f)                  // ##main_body's own padding
                          + S(2.0f)                   // Extra's sliver of slack
                          + S(2.0f);                  // rounding guard, below
        // That last term is not decoration. The solve is EXACT: at k just under
        // 1 the fifth row's last pixel lands on main_h's bottom edge, and ImGui
        // floors child heights while the row positions accumulate float error
        // over five rows — so an exact fit is a fit that clips a sliver off the
        // bottom row on some window sizes and not others. S(2) of clearance costs
        // about half a percent of card width and makes "all sixty visible" true
        // at every size rather than at most of them.
        const float cards = mch_nat * (float)rows + side_card_h;
        float k = 1.0f;
        if (cards > 0.0f && have > fixed) {
            const float budget = have - fixed;
            if (budget < cards) k = budget / cards;
        }
        if (k < 0.25f) k = 0.25f;
        if (k > 1.0f)  k = 1.0f;          // slack goes to Main's drop area, not to
                                          // cards blown up past their natural size
        main_cap_h   = mch_nat * k;
        side_card_h *= k;
        other_h      = side_card_h + S(2.0f);
    }

    float main_h = view_h - (frame_h * 2.0f + sp_y * 4.0f + other_h + fold_gap + peek);
    if (main_h < S(120.0f)) main_h = S(120.0f);

    // MAIN
    DeckSectionHeader("##MAIN DECK", MainCount(), kMaxMain, true);
    // NO scrollbar. It used to reserve one every frame, because whether ImGui
    // shows one is decided from the PREVIOUS frame's content height and a bar
    // popping in on frame 2 would steal ~14 units and restyle every card's width
    // at once. That reasoning applied when Main could overflow; it cannot any
    // more — the card size is capped so a full sixty always fits (see the budget
    // above) — so the bar was a permanent, unusable second scrollbar sitting
    // beside the sections' own, which is exactly what Aimer is looking at.
    // NoScrollWithMouse hands the wheel to ##deck_sections instead, which is
    // where the travel to the Side deck lives.
    ImGui::BeginChild("##main_body", ImVec2(-1, main_h), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (main_cards_.empty()) {
        accept_drop(0);   // empty section: whole area accepts a dropped card
        float ah = ImGui::GetContentRegionAvail().y;
        ImGui::Dummy(ImVec2(0, ah * 0.4f));
        float cw = ImGui::GetContentRegionAvail().x;
        draw_empty(cw, "YOUR DECK IS EMPTY");
        draw_empty(cw, "SEARCH FOR CARDS TO ADD THEM HERE");
    } else {
        // 12 across, not 10. card_w is a straight division of the section width,
        // so this IS the size change — the cards come out about an eighth smaller
        // than they did at 10, after the column's own widening gives some of it
        // back. The point of 12 is the row count: a full 60-card Main is five rows
        // instead of six, which fits the section outright at full screen, so the
        // deck you are building never hides part of itself behind a scroll.
        render_cards(main_cards_, 12, 0, main_cap_h);   // own positional drops
    }
    // (Main's own drag auto-scroll and wheel hand-off used to live here. Both
    // existed because Main could scroll; it cannot now, so both drove a window
    // with zero range — the shape of bug that produced the crop window's jitter
    // in round 204. ##deck_sections keeps its own drag auto-scroll, below, which
    // is the one that matters: it is what brings the Side deck up to meet a card
    // you are carrying.)
    ImGui::EndChild();

    ImGui::Spacing();

    // EXTRA
    DeckSectionHeader("##EXTRA DECK", ExtraCount(), kMaxExtra);
    // NoScrollWithMouse as well as NoScrollbar: these rows are a fixed single
    // line, so any scroll they could absorb is rounding error — handing the wheel
    // straight to ##deck_sections means the user can spin it anywhere over Extra
    // or Side and still travel between them.
    ImGui::BeginChild("##extra_body", ImVec2(-1, other_h), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (extra_cards_.empty()) { accept_drop(1); draw_empty_centered("NO EXTRA DECK CARDS"); }
    else render_cards(extra_cards_, 15, 1, side_card_h);
    ImGui::EndChild();

    ImGui::Spacing();

    // SIDE — deliberately parked past the bottom of the scroller's first
    // screenful (see the `peek` term in main_h above). Side decks go unused in
    // most casual play, so trading their permanent shelf for two more rows of
    // Main is the better default; one scroll down brings them back.
    DeckSectionHeader("##SIDE DECK", SideCount(), kMaxSide);
    ImGui::BeginChild("##side_body", ImVec2(-1, other_h), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (side_cards_.empty()) { accept_drop(2); draw_empty_centered("NO SIDE DECK CARDS"); }
    else render_cards(side_cards_, 15, 2, side_card_h);
    ImGui::EndChild();

    // Drag auto-scroll for the scroller itself. Main has had this for a while
    // (above), but now that Side starts off-screen, a card dragged out of the
    // search results would have had nowhere to go: hover near the bottom of the
    // sections view while carrying one and it scrolls down to meet you, the same
    // ramp-by-proximity feel as Main's.
    if (ImGui::GetDragDropPayload() != nullptr) {
        ImVec2 dspos = ImGui::GetWindowPos();
        ImVec2 dssz  = ImGui::GetWindowSize();
        ImVec2 dsmp  = ImGui::GetIO().MousePos;
        if (dsmp.x >= dspos.x && dsmp.x <= dspos.x + dssz.x) {
            const float ds_edge = S(40.0f);   // shallower than Main's S(56): this
                                              // zone overlaps Main's own bottom
                                              // one, so keep it out of the way
            const float ds_step = S(14.0f);
            float ds_top = dsmp.y - dspos.y;
            float ds_bot = (dspos.y + dssz.y) - dsmp.y;
            float ds_dy = 0.0f;
            if (ds_top >= 0.0f && ds_top < ds_edge)      ds_dy = -ds_step * (1.0f - ds_top / ds_edge);
            else if (ds_bot >= 0.0f && ds_bot < ds_edge) ds_dy =  ds_step * (1.0f - ds_bot / ds_edge);
            if (ds_dy != 0.0f) {
                float ds_y  = ImGui::GetScrollY() + ds_dy;
                float ds_mx = ImGui::GetScrollMaxY();
                if (ds_y < 0.0f)   ds_y = 0.0f;
                if (ds_y > ds_mx)  ds_y = ds_mx;
                ImGui::SetScrollY(ds_y);
            }
        }
    }

    ImGui::PopStyleVar();   // the scroller's tightened ItemSpacing
    ImGui::EndChild();   // ##deck_sections
}

// ─────────────────────────────────────────────────────────────────────────────
// LEAVING
// ─────────────────────────────────────────────────────────────────────────────
// Every way out of the editor — the back button, Escape — comes through here, so
// a deck that differs from what is on disk is always asked about, and asked the
// same way. A clean deck leaves at once.
void ScreenDeckEditor::RequestLeave(App& app) {
    if (DeckSignature() != saved_sig_) { show_exit_dialog_ = true; return; }
    app.GoToFaded(Screen::MainMenu);
}

// Escape, with nothing above the screen (App::RouteEscape). The four modals
// handle and claim their own; the "+ New Deck" row claims its own. What is left
// is the screen itself, and Escape there means leave.
// ─────────────────────────────────────────────────────────────────────────────
// FOILS — a palette of the installed foils. Not modal: the deck stays live under
// it, and while it is open a left click on a deck card paints that one copy
// with the picked foil (see the grid) instead of removing it.
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDeckEditor::RenderFoilsWindow(float x0, float x1, float top) {
    if (!show_foils_) return;
    const auto& list = foils::List();
    // Lies exactly over the search panel, x0..x1 from its top edge down, rim on
    // rim, so the whole deck stays clickable. Placed every frame: the columns are
    // solved from the window's size, and this has to follow them.
    const float w    = x1 - x0;
    const float padx = S(16.0f);
    ImGui::SetNextWindowPos(ImVec2(x0, top));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    ImVec2(padx, S(18.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,      ImVec2(S(10.0f), S(10.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool vis = ImGui::Begin("##foils_window", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
    if (vis) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        {
            const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
            // From x0..x1, not the window's own corners: ImGui rounds those to
            // whole pixels, which would leave the two rims a hair apart.
            skin::DpPanel(dl, ImVec2(x0, top), ImVec2(x1, wp.y + ws.y));
        }
        const float bw = w - padx * 2.0f;

        int foiled = 0;
        for (const auto* sec : { &main_cards_, &extra_cards_, &side_cards_ })
            for (const auto& e : *sec) if (e.foil[0]) foiled += e.count;
        char right[32];
        std::snprintf(right, sizeof(right), "%d FOILED", foiled);
        skin::DpSectionHead(bw, "CARD FOILS", right);
        skin::DpRule(bw);

        ImFont* bf = fonts::Body ? fonts::Body : ImGui::GetFont();
        ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();
        {
            const char* hint = list.empty()
                ? "No foils installed (assets/ui/foils)."
                : "Pick a foil, then click a card.";
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float fs = S(12.5f);
            const ImVec2 ts = bf->CalcTextSizeA(fs, FLT_MAX, bw, hint);
            dl->AddText(bf, fs, p, theme::U32(theme::HEX_DP_INK, 0.72f), hint, nullptr, bw);
            ImGui::Dummy(ImVec2(bw, ts.y));
        }

        // Swatches: REMOVE first, then every foil. Each is a crop of the middle
        // of the sheet, which is where its pattern reads best.
        const int   cols   = 4;
        const float gapx   = S(7.0f);
        const float tile_w = (bw - gapx * (cols - 1)) / cols;
        const float tile_h = tile_w * 1.05f;
        const float lab_h  = S(15.0f);
        const float row_h  = tile_h + lab_h + S(6.0f);
        const int   count  = (int)list.size() + 1;
        const ImVec2 g0    = ImGui::GetCursorScreenPos();
        const float  vcrop = (tile_h / tile_w) / (816.0f / 560.0f);   // visible share of the sheet's height
        for (int k = 0; k < count; ++k) {
            const int col = k % cols, row = k / cols;
            const ImVec2 a(g0.x + col * (tile_w + gapx), g0.y + row * row_h);
            const ImVec2 b(a.x + tile_w, a.y + tile_h);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(k);
            const bool hit = ImGui::InvisibleButton("##sw", ImVec2(tile_w, tile_h + lab_h));
            const bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            if (hit) foil_pick_ = (foil_pick_ == k) ? -1 : k;
            const bool sel = (foil_pick_ == k);

            dl->AddRectFilled(a, b, theme::U32(theme::HEX_BLACK, 0.55f), S(3.0f));
            if (k == 0) {
                // REMOVE: an empty well with a struck ring.
                const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
                const float r = tile_w * 0.24f;
                const ImU32 ic = theme::U32(theme::HEX_DP_GOLD, sel || hov ? 0.95f : 0.60f);
                dl->AddCircle(c, r, ic, 32, S(2.0f));
                dl->AddLine(ImVec2(c.x - r * 0.70f, c.y + r * 0.70f),
                            ImVec2(c.x + r * 0.70f, c.y - r * 0.70f), ic, S(2.0f));
            } else {
                int tw = 0, th = 0;
                ImTextureID t = foils::Texture(k, (int)(tile_h / vcrop), &tw, &th);
                if (t) {
                    const float v0 = 0.5f - vcrop * 0.5f, v1 = 0.5f + vcrop * 0.5f;
                    dl->AddImageRounded(t, a, b, ImVec2(0, v0), ImVec2(1, v1),
                                        IM_COL32(255, 255, 255, sel || hov ? 255 : 215), S(3.0f));
                }
            }
            if (sel) {
                skin::GlowRect(dl, a, b, theme::U32(theme::HEX_DP_GOLD_HI, 0.55f), S(7.0f), S(3.0f));
                dl->AddRect(a, b, theme::U32(theme::HEX_DP_GOLD_HI), S(3.0f), 0, S(2.0f));
            } else {
                dl->AddRect(a, b, theme::U32(theme::HEX_DP_GOLD, hov ? 0.75f : 0.28f), S(3.0f), 0,
                            hov ? S(1.5f) : S(1.0f));
            }
            const char* name = k == 0 ? "Remove" : list[(size_t)k - 1].name.c_str();
            const float fs = S(11.0f);
            const float nw = std::min(lf->CalcTextSizeA(fs, FLT_MAX, 0.0f, name).x, tile_w);
            skin::FitTextOneLine(dl, lf, fs, ImVec2(a.x + (tile_w - nw) * 0.5f, b.y + S(3.0f)),
                                 theme::U32(sel ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_INK,
                                            sel ? 1.0f : 0.78f),
                                 name, tile_w);
        }
        const int rows = (count + cols - 1) / cols;
        ImGui::SetCursorScreenPos(g0);
        ImGui::Dummy(ImVec2(bw, rows * row_h - S(6.0f)));

        skin::DpRule(bw);
        const float bh = skin::DpButtonH();
        const float half = (bw - S(10.0f)) * 0.5f;
        if (skin::DpButton("##foil_clear", "CLEAR ALL", half, bh, false)) {
            for (auto* sec : { &main_cards_, &extra_cards_, &side_cards_ })
                for (auto& e : *sec) e.foil[0] = '\0';
        }
        ImGui::SameLine(0.0f, S(10.0f));
        if (skin::DpButton("##foil_done", "DONE", half, bh, true)) show_foils_ = false;

        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !skin::EscapeClaimed()) {
            show_foils_ = false;
            skin::ClaimEscape();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

bool ScreenDeckEditor::OnEscape(App& app) {
    RequestLeave(app);
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// MAIN RENDER
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDeckEditor::RenderToast() {
    if (toast_t_ < 0.0f) return;
    ImGuiIO& io = ImGui::GetIO();
    toast_t_ += io.DeltaTime;
    const float IN = 0.20f, HOLD = 1.15f, OUT = 0.50f;   // pop, linger, fade
    float t = toast_t_;
    if (t >= IN + HOLD + OUT) { toast_t_ = -1.0f; return; }

    float alpha, scale;
    if (t < IN) {                              // pop in (scale up + fade in)
        float f = t / IN;
        float e = 1.0f - (1.0f - f) * (1.0f - f);   // ease-out
        alpha = f;  scale = 0.86f + 0.14f * e;
    } else if (t < IN + HOLD) {                // hold
        alpha = 1.0f;  scale = 1.0f;
    } else {                                   // fade out (gentle upward drift)
        float f = (t - IN - HOLD) / OUT;
        alpha = 1.0f - f;  scale = 1.0f + 0.05f * f;
    }
    if (alpha < 0.0f) alpha = 0.0f; else if (alpha > 1.0f) alpha = 1.0f;

    // Foreground list so the toast floats above the whole editor + any modal.
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    float cx = io.DisplaySize.x * 0.5f;
    float cy = io.DisplaySize.y * 0.42f;

    // Label, pinned — the same reason as the duel's phase banner: this chain
    // resolved to Label for as long as the toast has existed, and round 210
    // making Display load would have tripled it too. (Round 211.)
    ImFont* fnt = fonts::Label;
    if (fnt) ImGui::PushFont(fnt);
    const float base_scale = 1.35f;
    float fsz = ImGui::GetFontSize() * base_scale * scale;
    ImVec2 base = ImGui::CalcTextSize(toast_text_.c_str());
    ImVec2 ts(base.x * base_scale * scale, base.y * base_scale * scale);
    ImVec2 tp(cx - ts.x * 0.5f, cy - ts.y * 0.5f);

    // Deep translucent band + faint gold frame + crimson underline (Kaidan palette).
    // Background fill bumped 20% more opaque (0.52 → 0.624) — the flat band was
    // reading as too see-through against a busy board/editor behind it.
    float padx = S(34.f) * scale, pady = S(14.f) * scale;
    ImVec2 bmn(tp.x - padx, tp.y - pady), bmx(tp.x + ts.x + padx, tp.y + ts.y + pady);
    dl->AddRectFilled(bmn, bmx, theme::U32(theme::HEX_DP_MENU, 0.92f * alpha), S(4.f));
    dl->AddRect(bmn, bmx, theme::U32(theme::HEX_DP_GOLD, 0.55f * alpha), S(4.f), 0, S(1.0f));
    float uy = bmx.y - S(5.f);
    dl->AddLine(ImVec2(tp.x, uy), ImVec2(tp.x + ts.x, uy),
                theme::U32(theme::HEX_DP_GOLD_HI, 0.95f * alpha), S(2.2f));

    // White (card-previewer parchment) text with a soft drop shadow — was gold;
    // switched to match the previewer's own text color. Same hex as the PARCH
    // constant used elsewhere in this file / duelui::PARCH in screen_duel.cpp.
    constexpr uint32_t kParch = 0xF6F2E8;
    ImU32 shadow = theme::U32(theme::HEX_BLACK, 0.60f * alpha);
    ImU32 txt    = theme::U32(kParch, alpha);
    ImFont* gf = ImGui::GetFont();
    dl->AddText(gf, fsz, ImVec2(tp.x + S(2.f), tp.y + S(2.f)), shadow, toast_text_.c_str());
    dl->AddText(gf, fsz, tp, txt, toast_text_.c_str());
    if (fnt) ImGui::PopFont();
}

void ScreenDeckEditor::Render(App& app) {
    ImGuiIO& io = ImGui::GetIO();
    float sw = io.DisplaySize.x, sh = io.DisplaySize.y;

    // ── Has the card database been reloaded under us? ────────────────────────
    // search_results_ holds raw pointers into card_db's master store, and
    // card_db::Load() clears + shrink_to_fit()s it, so a reload leaves every one
    // of them dangling. The reload is NOT under this screen's control: the
    // friend-repo sync runs on a background thread and app.cpp calls Load() from
    // the main loop the moment it completes — which can be minutes into a
    // session, on an iteration where this screen is not even drawing (the loop
    // skips frames entirely while the window is minimized, but still polls the
    // sync). The next frame that DID draw then walked freed heap and took the
    // process out with an access violation and no log line.
    //
    // Re-running the search rather than merely clearing keeps the user's list on
    // screen, which is the point of reloading the database at all — new cards
    // should appear. RunSearch reads the filter widgets, which are plain values,
    // so it is safe to call here.
    // ── The REPO / CDB filter survives a reload by NAME ──────────────────────
    // A repository or .cdb switched on or off rebuilds the card list and
    // renumbers both dropdowns; the filter used to keep its old index and
    // silently point at another file (or past the end, showing nothing). The
    // names are tracked every frame — so a pick made at any time, searched or
    // not, is what gets kept — and re-found the moment the generation changes.
    {
        const auto& srcs = card_db::Sources();
        const auto& cdbs = card_db::Cdbs();
        const uint32_t g = card_db::Generation();
        if (filter_db_gen_ != g) {
            if (filter_db_gen_ != 0) {
                int ri = 0, ci = 0;
                for (int i = 0; i < (int)srcs.size(); ++i) if (srcs[i] == repo_sel_name_) { ri = i; break; }
                for (int i = 0; i < (int)cdbs.size(); ++i) if (cdbs[i] == cdb_sel_name_)  { ci = i; break; }
                repo_idx_ = ri;
                cdb_idx_  = ci;
            }
            filter_db_gen_ = g;
        }
        if (repo_idx_ < 0 || repo_idx_ >= (int)srcs.size()) repo_idx_ = 0;
        if (cdb_idx_  < 0 || cdb_idx_  >= (int)cdbs.size()) cdb_idx_  = 0;
        if (!srcs.empty() && repo_sel_name_ != srcs[(size_t)repo_idx_]) repo_sel_name_ = srcs[(size_t)repo_idx_];
        if (!cdbs.empty() && cdb_sel_name_  != cdbs[(size_t)cdb_idx_])  cdb_sel_name_  = cdbs[(size_t)cdb_idx_];
    }
    if (search_done_ && search_db_gen_ != card_db::Generation()) {
        engine::DebugLog("[carddb] reload detected (gen %u -> %u) — refreshing "
                         "deck-editor search results\n",
                         search_db_gen_, card_db::Generation());
        search_results_.clear();     // drop the dangling pointers FIRST
        RunSearch();                 // then rebuild from the live store
    }

    // Promote any new hover from last frame into the persistent preview. If
    // nothing new was hovered (next_hover_ == 0), keep showing the last card.
    if (next_hover_ != 0) { hover_card_ = next_hover_; hover_foil_ = next_hover_foil_; }
    next_hover_ = 0;
    next_hover_foil_ = 0;
    enter_taken_ = false;
    // Up / Down work the dropdowns, except under a dialog or the settings panel.
    skin::DpComboKeys(!(show_delete_dialog_ || show_saveas_dialog_ || show_rename_dialog_ ||
                        show_testsettings_dialog_ || show_exit_dialog_ || show_import_dialog_ ||
                        show_switch_dialog_ || settings::IsOpen()));
    preview_text_hovered_ = false;   // set true by the previewer if its text is hovered

    // ── Undo / redo ───────────────────────────────────────────────────────────
    // Whatever last frame did to the deck is filed as one undo step here, before
    // anything is drawn (see UndoTrack). Then Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z.
    //
    // Nothing here touches the saved-state tracking: that is DeckSignature, a
    // hash of the deck recomputed every frame, so an undo lights SAVE and reads
    // "UNSAVED CHANGES" exactly as the edit it reverses did — and undoing all the
    // way back to what is on disk reads as saved, which is also true.
    UndoTrack(main_cards_, extra_cards_, side_cards_);
    {
        const bool chord = (io.KeyCtrl || io.KeySuper) && !io.KeyAlt;
        const bool z_key = ImGui::IsKeyPressed(ImGuiKey_Z, true);    // held = keep stepping
        const bool y_key = ImGui::IsKeyPressed(ImGuiKey_Y, true);
        const bool want_redo = chord && (y_key || (z_key && io.KeyShift));
        const bool want_undo = chord && z_key && !io.KeyShift && !want_redo;
        // Not while typing (the text field has its own Ctrl+Z), not under a
        // dialog, a dropdown or the settings panel, and not mid-drag or
        // mid-click: a drag payload names a card by its INDEX in a section, and
        // swapping the sections out from under it would drop a different card.
        const bool blocked =
            io.WantTextInput ||
            show_delete_dialog_ || show_saveas_dialog_ || show_rename_dialog_ ||
            show_testsettings_dialog_ || show_exit_dialog_ || show_import_dialog_ ||
            show_switch_dialog_ || settings::IsOpen() ||
            ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) ||
            ImGui::GetDragDropPayload() != nullptr ||
            ImGui::IsAnyItemActive();
        if ((want_undo || want_redo) && !blocked) {
            const bool ok = want_undo
                ? UndoStep(g_undo, g_redo, main_cards_, extra_cards_, side_cards_)
                : UndoStep(g_redo, g_undo, main_cards_, extra_cards_, side_cards_);
            // One toast per PRESS. Holding the chord repeats the step, and a
            // toast per repeat would bury the screen in "Undo".
            const bool fresh = ImGui::IsKeyPressed(ImGuiKey_Z, false) ||
                               ImGui::IsKeyPressed(ImGuiKey_Y, false);
            if (fresh)
                skin::Toast(ok ? (want_undo ? "Undo" : "Redo")
                               : (want_undo ? "Nothing to undo" : "Nothing to redo"));
        }
    }

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Black());
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0,0,0,0));
    ImGui::Begin("##deck_bg", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    // Skinned background across the whole window (falls back to flat black).
    skin::Background(dl, ImVec2(0, 0), ImVec2(sw, sh));

    // ── Cohesive widget theming ───────────────────────────────────────────────
    // Brings ImGui's stock controls (text fields, dropdowns, scrollbars, list
    // selections, modal buttons) in line with the gold/crimson skin, so nothing
    // reads as a flat gray default. Popped just before End().
    ImGui::PushStyleColor(ImGuiCol_FrameBg,             theme::Col(theme::HEX_DEEP, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered,      theme::Col(theme::HEX_CRIMSON_DIM, 0.40f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive,       theme::Col(theme::HEX_CRIMSON_DIM, 0.60f));
    ImGui::PushStyleColor(ImGuiCol_Border,              theme::Col(theme::HEX_GOLD, 0.32f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,         ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,       ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered,ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Header,              theme::Col(theme::HEX_CRIMSON_DIM, 0.65f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered,       theme::Col(theme::HEX_CRIMSON, 0.65f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,        theme::Col(theme::HEX_CRIMSON, 0.80f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg,             theme::Col(theme::HEX_PANEL, 0.98f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,     S(3.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,   1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, S(5.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,     S(12.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding,      S(3.0f));

    float chrome_h = S(46.0f);   // was S(56) — shrunk to reclaim room for the deck panels below
    if (ui::ChromeBar("DECK EDITOR", sw, chrome_h)) RequestLeave(app);

    // ── Test-hand controls: centered tab pair in the chrome bar ────────────────
    {
        float bh = skin::DpButtonH();
        float by = (chrome_h - bh) * 0.5f;
        float tw = S(150.0f);               // Test Hand button width
        float sw_btn = S(210.0f);           // Settings button width
        float gap = S(10.0f);
        float pair_w = tw + gap + sw_btn;
        // Center the pair in the bar, but never let it slide under the title.
        float bx = (sw - pair_w) * 0.5f;
        float title_right = S(300.0f);
        if (bx < title_right) bx = title_right;

        // DpButton, not skin::Tab. The tabs were the last plate sprites on this
        // screen — the mock draws both as the ghost outline every other action
        // in the port uses.
        ImGui::SetCursorPos(ImVec2(bx, by));
        if (skin::DpButton("##testhand", "TEST HAND", tw, bh, false)) StartTestHand(app);
        if (g_dev_start_handtest) { g_dev_start_handtest = false; StartTestHand(app); }   // dev screenshot harness

        ImGui::SetCursorPos(ImVec2(bx + tw + gap, by));
        if (skin::DpButton("##handtestcfg", "HAND TEST SETTINGS", sw_btn, bh, false))
            show_testsettings_dialog_ = true;

        // FOILS opens the foil palette beside the deck. Drawn lit while it is
        // open, since the deck's left click means something else until it shuts.
        ImGui::SetCursorPos(ImVec2(bx + tw + gap + sw_btn + gap, by));
        if (skin::DpButton("##foils", "FOILS", S(110.0f), bh, show_foils_))
            show_foils_ = !show_foils_;
    }
    // (The KAI / DAN SETTINGS tab is drawn globally by settings_overlay.cpp on the
    // foreground draw list, so we do NOT render one here — doing so produced a
    // duplicate, offset copy overlapping the real tab.)

    // ── Three columns, laid out like the mock ─────────────────────────────────
    // Page padding and a real gutter between the columns, rather than three
    // panels butted edge to edge: the previewer and the searcher are gradient
    // panels with a gold hairline, and the CENTRE has no outer frame at all —
    // its toolbar, its composition bar and its section well each carry their
    // own, which is what lets the card grid run the full width of the column.
    const float pagex = S(12.0f);
    const float gapc  = S(10.0f);
    const float col_top = chrome_h + S(6.0f);
    const float col_bot = sh - S(10.0f);

    // ── The previewer is sized TO ITS CARD ────────────────────────────────────
    // The art is height-bound: it can only be as tall as the column leaves above
    // the detail block, and its width follows from that. Fixing the column at
    // S(320) therefore did not make the card bigger — it parked a band of dead
    // mat down both sides of it, inside the gold rim. So the column is derived
    // instead: as wide as the tallest card that fits, plus the panel's margins,
    // and the art then spans it edge to edge. The reclaimed width goes straight
    // to the deck grid.
    // Vertical and horizontal margins are NOT the same, because the previewer
    // always carries a scrollbar (a long effect text overflows it) and that bar
    // comes out of the content WIDTH only. Deriving the column from a single
    // margin left the art a scrollbar narrower than the space it was centred in
    // — the few pixels of red background Aimer can see either side of it.
    //
    // The column is opened with AlwaysVerticalScrollbar for the same reason the
    // deck grid once was: a bar that appears on frame 2 changes the content width
    // after the layout has been solved against it. Reserved every frame, the
    // width is the same whether the text is two lines or twenty.
    // No scrollbar term any more (round 212): the column itself no longer
    // scrolls. The art sits at the top at the column's full width and the
    // detail text below it is its own scrolling child, so the bar runs beside
    // the prose and never beside the picture — Aimer: "this scroll bar shouldn't
    // be here". The art gains the bar's width.
    const float pv_margin = S(3.0f) * 2.0f + S(3.0f) * 2.0f;   // inset + padding
    float left_w = ((col_bot - col_top) - pv_margin - PreviewTextReserve())
                     * (560.0f / 816.0f) + pv_margin;
    if (left_w < S(200.0f)) left_w = S(200.0f);
    if (left_w > S(300.0f)) left_w = S(300.0f);

    // The searcher was S(360) — wider than anything in it needs. S(285) still
    // clears the widest closed combo caption ("Attribute") at two across, and
    // hands S(75) to the grid.
    float right_w = S(285.0f);
    // A narrow window takes it out of the side columns before it takes it out of
    // the grid: the grid is where the deck lives, and a previewer or a result row
    // reads fine at 70% width where a 60-card grid at 70% does not.
    {
        const float need_mid = S(420.0f);
        float mid = sw - pagex * 2.0f - gapc * 2.0f - left_w - right_w;
        if (mid < need_mid) {
            float owed = need_mid - mid;
            const float lmin = S(196.0f), rmin = S(244.0f);
            const float slack = (left_w - lmin) + (right_w - rmin);
            if (slack > 0.0f) {
                if (owed > slack) owed = slack;
                left_w  -= owed * ((left_w  - lmin) / slack);
                right_w -= owed * ((right_w - rmin) / slack);
            }
        }
    }
    float mid_w = sw - pagex * 2.0f - gapc * 2.0f - left_w - right_w;
    if (mid_w < S(200.0f)) mid_w = S(200.0f);

    const float lx0 = pagex,          lx1 = lx0 + left_w;
    const float mx0 = lx1 + gapc,     mx1 = mx0 + mid_w;
    const float rx0 = mx1 + gapc,     rx1 = rx0 + right_w;

    // DpPanel draws the body gradient as well as the rim; this used to paint a
    // base and a gradient of its own first, which DpPanel then painted over in
    // full (round 210 audit — the "longhand panel plus DpPanel for one rect").
    auto side_panel = [&](float x0, float x1) {
        skin::DpPanel(dl, ImVec2(x0, col_top), ImVec2(x1, col_bot));
    };
    side_panel(lx0, lx1);
    side_panel(rx0, rx1);

    // ── The columns as CHILD windows ──────────────────────────────────────────
    // Placed inside each panel's interior so ImGui clips ALL content to inside
    // the gold hairline — nothing can spill over the trim.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0,0,0,0));

    // `inset` is the margin between the panel rect and the child; `pad` is the
    // child's own WindowPadding inside that. They used to be S(8) and a shared
    // S(6), which put S(14) of mat between the previewer's art and its gold rim
    // — the gap Aimer is pointing at. Per-column now, because the three columns
    // want different things: the previewer is a picture and wants the rim on the
    // art, the searcher is a form and wants room to breathe, the deck column has
    // no outer frame to clear at all and every unit of margin there costs twelve
    // cards a twelfth of a unit each.
    auto begin_column = [&](const char* id, float x0, float x1, float inset,
                            float pad, ImGuiWindowFlags wflags = 0) {
        const float cw = (x1 - x0) - 2.0f * inset;
        const float ch = (col_bot - col_top) - 2.0f * inset;
        ImGui::SetCursorScreenPos(ImVec2(x0 + inset, col_top + inset));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
        ImGui::BeginChild(id, ImVec2(cw, ch), ImGuiChildFlags_None, wflags);
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x);
    };
    auto end_column = [&]() {
        ImGui::PopItemWidth(); ImGui::EndChild(); ImGui::PopStyleVar();
    };

    begin_column("##col_preview", lx0, lx1, S(3.0f), S(3.0f),
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    RenderCardInfo();               // the whole left column is the card previewer
    end_column();

    begin_column("##col_deck", mx0, mx1, 0.0f, S(6.0f),
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    RenderDeckList();
    end_column();

    // No NoScrollbar here: the searcher is sized to fit a normal window exactly,
    // but a very short one (or the stat block open on a small display) has to go
    // somewhere, and a scrollbar that appears only then is better than a SOURCE
    // row clipped away under the panel rim. It has zero range the rest of the
    // time, so the wheel passes straight through.
    begin_column("##col_search", rx0, rx1, S(8.0f), S(6.0f));
    RenderSearchPanel();
    end_column();

    ImGui::PopStyleColor();

    ImGui::PopStyleVar(5);
    ImGui::PopStyleColor(12);
    ImGui::End(); // bg

    // ── Delete confirmation ───────────────────────────────────────────────────
    {
        float bw = 0.0f;
        if (skin::DpModalBegin("##del_dlg", show_delete_dialog_, S(380.0f), sw, sh, &bw)) {
            skin::DpSectionHead(bw, "DELETE THE DECK?");
            skin::DpRule(bw);
            ImGui::Dummy(ImVec2(bw, S(2.0f)));
            char msg[96];
            std::snprintf(msg, sizeof(msg), "\"%s\" will be permanently removed.", deck_name_);
            ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(15.0f)));
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_INK, 1.0f));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw);
            ImGui::TextUnformatted(msg);
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(bw, S(4.0f)));
            const int r = skin::DpModalFoot(bw, "CANCEL", "DELETE");
            if (r == 1) DeleteCurrent();
            if (r != 0) skin::DpModalClose(show_delete_dialog_);
            skin::DpModalEnd();
        }
    }

    // ── Save As ───────────────────────────────────────────────────────────────
    {
        float bw = 0.0f;
        if (skin::DpModalBegin("##saveas_dlg", show_saveas_dialog_, S(400.0f), sw, sh, &bw)) {
            skin::DpSectionHead(bw, "SAVE DECK AS");
            skin::DpRule(bw);
            ImGui::Dummy(ImVec2(bw, S(2.0f)));
            skin::DpModalLabel(bw, "DECK NAME");
            // Enter confirms, the same as Rename — it used to confirm one of the
            // two and not the other (round 210 audit).
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            const bool entered = skin::DpTextField("##saveas_name", saveas_name_,
                                                   sizeof(saveas_name_), bw, skin::DpFieldH(),
                                                   ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::Dummy(ImVec2(bw, S(4.0f)));
            const int r = skin::DpModalFoot(bw, "CANCEL", "SAVE");
            if (entered) enter_taken_ = true;
            if (r == 1 || entered) {
                if (std::strlen(saveas_name_) > 0) SaveCurrentAs(saveas_name_);
                skin::DpModalClose(show_saveas_dialog_);
            } else if (r == -1) skin::DpModalClose(show_saveas_dialog_);
            skin::DpModalEnd();
        }
    }

    // ── Rename ────────────────────────────────────────────────────────────────
    {
        float bw = 0.0f;
        if (skin::DpModalBegin("##rename_dlg", show_rename_dialog_, S(400.0f), sw, sh, &bw)) {
            skin::DpSectionHead(bw, "RENAME DECK");
            skin::DpRule(bw);
            ImGui::Dummy(ImVec2(bw, S(2.0f)));
            skin::DpModalLabel(bw, "NEW NAME");
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            const bool entered = skin::DpTextField("##rename_name", rename_buf_,
                                                   sizeof(rename_buf_), bw, skin::DpFieldH(),
                                                   ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::Dummy(ImVec2(bw, S(4.0f)));
            const int r = skin::DpModalFoot(bw, "CANCEL", "RENAME");
            if (entered) enter_taken_ = true;
            if (r == 1 || entered) {
                if (std::strlen(rename_buf_) > 0) RenameCurrent(rename_buf_);
                skin::DpModalClose(show_rename_dialog_);
            } else if (r == -1) skin::DpModalClose(show_rename_dialog_);
            skin::DpModalEnd();
        }
    }

    // ── Import a deck share code ──────────────────────────────────────────────
    {
        float bw = 0.0f;
        if (skin::DpModalBegin("##import_dlg", show_import_dialog_, S(520.0f), sw, sh, &bw)) {
            skin::DpSectionHead(bw, "IMPORT SHARE CODE");
            skin::DpRule(bw);
            ImGui::Dummy(ImVec2(bw, S(2.0f)));
            skin::DpModalLabel(bw, "SHARE CODE");
            if (ImGui::IsWindowAppearing() && !import_code_[0]) ImGui::SetKeyboardFocusHere();
            const bool entered = skin::DpTextField("##import_code", import_code_,
                                                   sizeof(import_code_), bw, skin::DpFieldH(),
                                                   ImGuiInputTextFlags_EnterReturnsTrue,
                                                   "Paste a code that starts with KD1");
            ImGui::Dummy(ImVec2(bw, S(4.0f)));
            skin::DpModalLabel(bw, "SAVE AS");
            if (ImGui::IsWindowAppearing() && import_code_[0]) ImGui::SetKeyboardFocusHere();   // the code came from the clipboard
            skin::DpTextField("##import_name", import_name_, sizeof(import_name_),
                              bw, skin::DpFieldH(), 0, "Imported Deck");
            if (!import_err_.empty()) {
                ImGui::Dummy(ImVec2(bw, S(4.0f)));
                ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_DANGER, 1.0f));
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw);
                ImGui::TextUnformatted(import_err_.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }
            ImGui::Dummy(ImVec2(bw, S(4.0f)));
            const int r = skin::DpModalFoot(bw, "CANCEL", "IMPORT");
            if (entered) enter_taken_ = true;
            if (r == 1 || entered) {
                ImportShareCode();          // closes the box itself on success
            } else if (r == -1) skin::DpModalClose(show_import_dialog_);
            skin::DpModalEnd();
        }
    }

    // ── Leave with unsaved changes? ───────────────────────────────────────────
    // Opened by RequestLeave (the back button, Escape) when the deck differs from
    // what is on disk. SAVE writes and leaves; DISCARD leaves; CANCEL stays.
    // The plaque prompt, shared with the duel's forfeit and the menu's quit
    // question (round 219: "this ui window is better than the current ones").
    // SAVE writes and leaves; DISCARD leaves; CANCEL stays.
    if (show_exit_dialog_) {
        char msg[160];
        std::snprintf(msg, sizeof(msg), "\"%s\" has changes that are not saved.",
                      deck_name_);
        const char* btns[3] = { "Save", "Discard", "Cancel" };
        const int r0 = skin::DpPrompt("##leave_dlg", "Unsaved Changes", msg,
                                      btns, 3, /*danger=*/1);
        // Once answered with Save or Discard, the prompt STAYS UP, answering
        // nothing, until the curtain has covered the screen and the menu takes
        // over. Closing it on the click dropped its dark backdrop at once, so
        // the undimmed editor flashed for a frame or two before the curtain
        // (which rises from zero) caught up. The duel's Leave does the same.
        const int r = exit_dialog_leaving_ ? -1 : r0;
        if (r == 0 || r == 1) {
            if (r == 0) SaveCurrent();
            exit_dialog_leaving_ = true;
            app.GoToFaded(Screen::MainMenu);
        }
        if (exit_dialog_leaving_) skin::ClaimEscape();   // nothing to cancel any more
        else if (r == 2) show_exit_dialog_ = false;
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                 !skin::EscapeClaimed()) {
            // Escape is CANCEL, never Discard: the destructive answer is not the
            // one a player gets by reflex.
            show_exit_dialog_ = false;
            skin::ClaimEscape();
        }
    }

    // ── Another deck, with unsaved changes in this one? ───────────────────────
    // SAVE writes and switches; DISCARD switches; CANCEL stays on this deck.
    if (show_switch_dialog_) {
        char msg[200];
        std::snprintf(msg, sizeof(msg), "\"%s\" has changes that are not saved.", deck_name_);
        const char* btns[3] = { "Save", "Discard", "Cancel" };
        const int r = skin::DpPrompt("##switch_dlg", "Unsaved Changes", msg, btns, 3, /*danger=*/1);
        if (r == 0) SaveCurrent();
        if (r == 0 || r == 1) {
            for (int i = 0; i < (int)saved_decks_.size(); ++i)
                if (saved_decks_[(size_t)i] == switch_to_) { LoadDeckByIndex(i); break; }
        }
        if (r >= 0) show_switch_dialog_ = false;
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !skin::EscapeClaimed()) {
            show_switch_dialog_ = false;
            skin::ClaimEscape();
        }
    }

    RenderFoilsWindow(rx0, rx1, col_top);

    // ── Hand Test Settings ────────────────────────────────────────────────────
    // Rebuilt in the design-port vocabulary in round 209; its chrome became
    // BeginDpModal in round 210 so the other three could share it. The BAN LIST
    // combo it carried is gone: it duplicated the toolbar's, and neither is read
    // by anything yet (there is no banlist data) — one control for one setting.
    {
        float bw = 0.0f;
        if (skin::DpModalBegin("##handtest_modal", show_testsettings_dialog_, S(430.0f), sw, sh, &bw)) {
            skin::DpSectionHead(bw, "HAND TEST SETTINGS");
            skin::DpRule(bw);
            ImGui::Dummy(ImVec2(bw, S(2.0f)));

            bool changed = false;

            // Switches, not checkboxes: these are settings you flip, not items
            // in a list you tick. Label on the left, control flush right, so the
            // two rows read as one column of state.
            auto switch_row = [&](const char* id, const char* label, bool* v) {
                const float rowh = skin::SwitchHeight();
                const ImVec2 rp  = ImGui::GetCursorScreenPos();
                ImFont* lf = fonts::Body ? fonts::Body : ImGui::GetFont();
                ImGui::GetWindowDrawList()->AddText(
                    lf, S(16.0f), ImVec2(rp.x, rp.y + (rowh - S(16.0f)) * 0.5f),
                    theme::U32(theme::HEX_DP_INK, 1.0f), label);
                ImGui::SetCursorScreenPos(ImVec2(rp.x + bw - skin::SwitchWidth(), rp.y));
                const bool hit = skin::Switch(id, v);
                ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y));
                ImGui::Dummy(ImVec2(bw, rowh));
                return hit;
            };
            changed |= switch_row("##ht_noopp",  "No opponent",       &test_no_opponent_);
            changed |= switch_row("##ht_noshuf", "Skip deck shuffle", &test_no_shuffle_);

            ImGui::Dummy(ImVec2(bw, S(2.0f)));
            skin::DpModalLabel(bw, "STARTING HAND");
            if (skin::Stepper("##handsize", &test_hand_size_, 1, 1, 10,
                              S(150.0f), false, nullptr, skin::DpFieldH()))
                changed = true;
            if (changed) SaveTestSettings();

            ImGui::Dummy(ImVec2(bw, S(4.0f)));
            const int r = skin::DpModalFoot(bw, "EXIT", "START");
            if (r == 1) {
                SaveTestSettings();
                skin::DpModalClose(show_testsettings_dialog_);
                StartTestHand(app);
            } else if (r == -1) skin::DpModalClose(show_testsettings_dialog_);
            skin::DpModalEnd();
        }
    }

    // ── Enter anywhere runs the search with the current filters ────────────────
    // Exceptions: over the previewer's highlightable text (Enter is reserved
    // there for highlight-search), while a text field is focused (its own
    // Enter already searches), or while a modal dialog is open (Enter confirms
    // the dialog).
    // Each flag IS its dialog's open state (BeginDpModal keeps them in step with
    // ImGui's popup), so this reads them directly.
    bool any_dialog = show_delete_dialog_ || show_saveas_dialog_ ||
                      show_rename_dialog_ || show_testsettings_dialog_ ||
                      show_exit_dialog_ || show_import_dialog_ || show_switch_dialog_;
    bool enter_now = ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    if (enter_now && !preview_text_hovered_ && !any_dialog && !enter_taken_ &&
        !ImGui::IsAnyItemActive()) {
        RunSearch();
    }

    skin::DpComboKeys(false);
    RenderToast();   // deck-action popup (Save / Save As / Delete), drawn on top
}

} // namespace kaidan
