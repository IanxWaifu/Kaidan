// ─────────────────────────────────────────────────────────────────────────────
// card_editor.cpp  —  In-game TCG-Editor-style card editor (overlay window).
//
//   LEFT  : input form (Kaidan-themed ImGui widgets) — the same field set the
//           standalone TCG Editor exposes.
//   RIGHT : live card preview, composited from the genuine card assets in
//           assets/cardgen/ (frames, attribute orbs, level/rank pips, fonts).
//
// The card anatomy + box-fitted effect text reproduce the look of a real card;
// the surrounding window uses the game's own crimson/gold theme.
//
// Toolbar: New · Save to .cdb (writes a real, playable EdoPro-schema card) ·
//          Export PNG · Reset.
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/card_editor.hpp"
#include "ui/theme.hpp"
#include "ui/fonts.hpp"
#include "ui/textures.hpp"
#include "ui/skin.hpp"      // the design-port vocabulary (round 198)
#include "ui/settings_overlay.hpp"   // UiScaleFactor, for the aux windows' own scale
#include "card.hpp"
#include "card_db.hpp"
#include "file_scan.hpp"

#include "imgui.h"
#include "imgui_internal.h"
#include "backends/imgui_impl_opengl3.h"

#include <cfloat>
#include <unordered_map>
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_syswm.h>   // native window handle, to OWN the file dialog
#include "util/open_path.hpp"   // OpenWithDefaultApp, used on every platform
#if defined(_WIN32)
#include <SDL_opengl.h>
#include "graphics.hpp"
#include "native_gpu.hpp"
#else
#include <GL/gl.h>
#endif

#include <sqlite3.h>
#include "prefs.hpp"

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <commdlg.h>
#  pragma comment(lib, "comdlg32.lib")
#endif

#include <filesystem>
#include <string>
#include <vector>
#include <map>
#include <fstream>
#include <sstream>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <cstdint>
#include <cmath>
#include <ctime>
#include <algorithm>

namespace fs = std::filesystem;
namespace kaidan::engine { void DebugLog(const char* fmt, ...); }

namespace kaidan::card_editor {

using theme::S;

// ═════════════════════════════════════════════════════════════════════════════
// 1.  Genuine card fonts (assets/cardgen/fonts/*). Rasterized at sizes that read
//     well when a full 813-px-wide card is drawn; the preview scales them down.
// ═════════════════════════════════════════════════════════════════════════════
namespace {
ImFont* fName   = nullptr;   // MatrixRegularSmallCaps — name + ATK/DEF
ImFont* fType   = nullptr;   // StoneSerif SC Bold      — [Type] line
ImFont* fRules  = nullptr;   // Matrix-Book             — effect/rules text + passcode
ImFont* fFlavor = nullptr;   // Stone Serif ITC Italic  — Normal-monster flavour text
ImFont* fRulesInput = nullptr;   // Matrix-Book again, line metrics repaired — the text boxes
}

// small.ttf stores its descender as +167 where the font format wants -167, so
// ImGui takes the face to be 466 units tall instead of 800: every glyph comes
// out about twice the size asked for and stands over the line above. The card
// render is tuned around that (see lay::CARD_LEAD), so the file is left as it
// is and the text boxes get their own copy with the sign put right in memory.
static ImFont* AddFontFixedDescender(const char* path, float px) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return nullptr;
    std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12) return nullptr;
    auto u16 = [&](size_t o) { return (unsigned)((unsigned char)bytes[o] << 8 | (unsigned char)bytes[o + 1]); };
    auto u32 = [&](size_t o) { return (u16(o) << 16) | u16(o + 2); };
    const unsigned ntab = u16(4);
    for (unsigned i = 0; i < ntab && 12 + i * 16 + 16 <= bytes.size(); ++i) {
        const size_t rec = 12 + i * 16;
        if (std::memcmp(&bytes[rec], "hhea", 4) != 0) continue;
        const size_t off = u32(rec + 8);
        if (off + 8 > bytes.size()) break;
        const int16_t desc = (int16_t)u16(off + 6);
        if (desc > 0) {
            const uint16_t fixed = (uint16_t)(int16_t)(-desc);
            bytes[off + 6] = (char)(fixed >> 8);
            bytes[off + 7] = (char)(fixed & 0xFF);
        }
        break;
    }
    void* mem = IM_ALLOC(bytes.size());      // the atlas owns and frees it
    std::memcpy(mem, bytes.data(), bytes.size());
    ImFont* f = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(mem, (int)bytes.size(), px);
    return f ? fonts::MergeSymbols(f, px) : nullptr;
}

void LoadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    // Same symbol merge the UI fonts get (see fonts::MergeSymbols): the card
    // fonts are Latin faces too, so ① and its neighbours would be question marks
    // on the rendered card without it — and the card is where effect numbering
    // actually appears.
    auto add = [&](const char* p, float px) -> ImFont* {
        ImFont* f = io.Fonts->AddFontFromFileTTF(p, px);
        return fonts::MergeSymbols(f, px);
    };
    // Rasterized large; the preview/export draw them smaller (a crisp down-scale).
    fName   = add("assets/cardgen/fonts/name.ttf",     76.0f);   // name (~62px) + ATK/DEF (~42px)
    fType   = add("assets/cardgen/fonts/typeline.ttf", 44.0f);   // type line (~38px)
    fRules  = add("assets/cardgen/fonts/small.ttf",    40.0f);   // effect/rules text + passcode
    fFlavor = add("assets/cardgen/fonts/effect.ttf",   40.0f);   // Normal-monster flavour (italic)
    fRulesInput = AddFontFixedDescender("assets/cardgen/fonts/small.ttf", 40.0f);
    // If a .ttf is missing the
    // handle stays null and the preview falls back to the UI fonts.
}

// ═════════════════════════════════════════════════════════════════════════════
// 2.  Card layout — fractions of the 813 × 1185 frame. Tweak here to nudge any
//     element. The art windows were measured directly from the frame PNGs.
// ═════════════════════════════════════════════════════════════════════════════
namespace lay {
    // Every frame's art window is a fully transparent hole, and the art is drawn
    // UNDER the frame, so the frame's own border always lies over the art's
    // edges. Ordinary frames: x 99..715, y 218..834 (617 x 617). Pendulum
    // frames: x 56..756, y 213..738 (701 x 526).
    constexpr float ART_L = 99.0f / 813.0f,   ART_T = 218.0f / 1185.0f,
                    ART_R = 716.0f / 813.0f,  ART_B = 835.0f / 1185.0f;
    constexpr float PART_L = 56.0f / 813.0f,  PART_T = 213.0f / 1185.0f,
                    PART_R = 757.0f / 813.0f, PART_B = 739.0f / 1185.0f;
    // Manifest / Ambush frames: x 53..759, y 212..737 (707 x 526), a few px
    // wider than the Pendulum window, so they get their own.
    constexpr float BART_L = 53.0f / 813.0f,  BART_T = 212.0f / 1185.0f,
                    BART_R = 760.0f / 813.0f, BART_B = 738.0f / 1185.0f;
    // The Pendulum box's rails stand at y 739-745 and 881-887. The text used
    // to start at 744, on the top rail; it now clears it by the same margin as
    // the Manifest / Ambush box and runs down to just above the lower rail.
    constexpr float PEND_L = 0.150f, PEND_T = 750.0f / 1185.0f, PEND_R = 0.850f, PEND_B = 877.0f / 1185.0f;
    // Manifest / Ambush frames: the box runs from the icon cell's divider
    // (x 145) to the frame's right edge (x 763), with the Pendulum box's
    // inset; the fixed Spell / Trap word sits under the icon (centre x 93,
    // icon centre y 797) in a cell 87 px wide.
    constexpr float BOX_L = 150.0f / 813.0f, BOX_R = 758.0f / 813.0f;
    constexpr float BOX_WORD_CX = 93.0f / 813.0f, BOX_WORD_CY = 846.0f / 1185.0f;
    constexpr float BOX_WORD_SIZE = 28.6f, BOX_WORD_ROOM = 80.0f;
    // Their baked "ATK/" "DEF/" stand on y 1109 (the bottom of the labels'
    // ink), a little lower than on the Pendulum frames.
    constexpr float BOX_STAT_BASE = 1109.0f;
    // Its text clears the box's top rail (y 743-750) and runs down to the
    // divider over the effect box (y 882).
    constexpr float BOX_T = 755.0f / 1185.0f, BOX_B = 878.0f / 1185.0f;
    // Card text: the largest face the effect and Pendulum boxes start from
    // (813-wide reference px) and the leading. Text shrinks from here to fit.
    // The rules face's glyphs stand far taller than its nominal size, so the
    // leading stays 1.80 (less and the lines overprint). The starting size was
    // 13.5, which printed a short effect at a fraction of a real card's text.
    constexpr float DESC_MAX = 19.0f, PEND_TEXT_MAX = 16.0f, CARD_LEAD = 1.80f;

    constexpr float NAME_L = 0.084f, NAME_R = 0.816f;
    constexpr float NAME_CY = 0.0841f, NAME_MAX = 67.0f;

    constexpr float ORB_RIGHT = 0.920f, ORB_TOP = 0.0450f, ORB_SIDE = 0.105f;
    // Link-frame attribute placement (adjust these freely — only affects FRAME_LINK).
    constexpr float ORB_RIGHT_LINK = 0.938f, ORB_TOP_LINK = 0.043f, ORB_SIDE_LINK = 0.105f;
    constexpr float ORB_SCALE_LINK = 0.8925f;   // <1 shrinks the Link attribute (stays centred)
    // The attribute sits 4 px in from the name bar's right bevel, a touch below
    // the bar's middle. Pendulum frames' bar runs 11 px further right than the
    // ordinary frames' (bevel at x 763, not 752), so their orb moves with it.
    // The Manifest / Ambush bar is wider still and shorter (x 772, y 48-128
    // against 48-137), so the orb there moves right and up and shrinks with
    // the bar, to the Link frame's size.
    constexpr float ORB_RIGHT_PEND = 759.0f / 813.0f;
    constexpr float ORB_RIGHT_BOX  = 768.0f / 813.0f, ORB_CY_BOX = 92.0f / 1185.0f;
    constexpr float ORB_SCALE_BOX  = 0.90f;

    constexpr float PIP_CY = 0.146f, PIP_SIDE = 0.062f;
    constexpr float PIP_R  = 0.9031f, PIP_L = 0.115f;
    constexpr float PIP_GROW = 1.04f;   // star size over its slot: ~2 px larger at 813 wide

    // Monster type line sits BELOW the art (top of the text box); Spell/Trap above.
    constexpr float TYPE_L = 0.085f, TYPE_R = 0.918f, TYPE_Y = 0.7642f, TYPE_MAX = 35.0f;
    constexpr float ST_TYPE_R = 0.905f, ST_TYPE_Y = 0.150f;

    constexpr float EFF_L = 0.085f, EFF_R = 0.912f;
    constexpr float EFF_T_MON = 0.7793f, EFF_B_MON = 0.900f;
    // Spell/Trap have no in-box type line, so their effect text starts near the box
    // content top. 0.7549 = the monster content-top (0.7642) raised 11px on the
    // 1185-px reference frame (11/1185 ≈ 0.0093). Bottom stays lower (no ATK/DEF row).
    constexpr float EFF_T_ST  = 0.7549f, EFF_B_ST  = 0.945f;

    // ATK/DEF: the frames bake the "ATK/" and "DEF/" labels (name.ttf) and the
    // divider; only the values are drawn, right-aligned in each slot and standing
    // on the labels' baseline. That baseline (the bottom edge of the labels' ink)
    // was measured on each frame PNG and is not quite the same on all of them.
    constexpr float ATK_MAX = 32.0f;
    constexpr float ATK_RIGHT  = 0.720f, DEF_RIGHT = 0.912f;
    // Indexed like kFrameFiles: normal, effect, ritual, fusion, synchro, xyz,
    // token, special, link. Every pendulum frame shares one value.
    constexpr float STAT_BASE[] = { 1106.40f, 1106.45f, 1106.90f, 1106.60f, 1106.35f,
                                    1105.70f, 1106.50f, 1106.90f, 1106.00f };
    constexpr float STAT_BASE_PEND = 1106.40f;
    // The pendulum frames set their labels (and the box's right edge) 10 px
    // further right than the others, so their values move with them.
    constexpr float STAT_SHIFT_PEND = 10.0f / 813.0f;
    constexpr float BOT_Y = 0.958f;
    // The passcode and set number hang ~5 px under the text box's lower rail.
    // That rail ends at y 1127 on the ordinary frames but at y 1135 on the
    // Manifest / Ambush ones, so there they drop with it; on Pendulum frames
    // they drop a little to split the strip below the box more evenly.
    constexpr float BOT_DROP_BOX = 7.5f / 1185.0f, BOT_DROP_PEND = 2.0f / 1185.0f;
    // Link frame: its baked "ATK/" and "LINK-" both stand on y = 1106 (the bottom
    // edge of their ink), so the ATK value and the rating are set on that line
    // rather than centred in the row. The ATK value is a little larger than on
    // the other frames, to hold its own beside the heavier Link lettering.
    constexpr float LINK_ATK_SIZE = 35.0f;
    constexpr float LINK_ATK_RIGHT = 0.7237f;
    constexpr float LINK_RATING_SIZE = 35.7f;
    constexpr float LINK_RATING_X    = 0.884f;   // just right of the baked "-"
    constexpr float LINK_RATING_BOLD = 0.55f;    // ref px of even thickening each side
    // On-card width (ref px) of the two link-arrow fills: corners are smaller. Sized to
    // fully cover the frame's black arrow interiors (edge interior measures ~145 wide).
    constexpr float ARROW_MID_W = 146.0f, ARROW_CORNER_W = 110.0f;
}

// ═════════════════════════════════════════════════════════════════════════════
// 3.  Editor state.
// ═════════════════════════════════════════════════════════════════════════════
namespace {

enum { CAT_MONSTER = 0, CAT_SPELL = 1, CAT_TRAP = 2 };

[[maybe_unused]] const char* const kFrameNames[] = { "Normal","Effect","Ritual","Fusion","Synchro","Xyz","Token","Special","Link" };
const char* const kFrameFiles[] = { "normal","effect","ritual","fusion","synchro","xyz","token","special","link" };
constexpr int FRAME_XYZ = 5;
constexpr int FRAME_LINK = 8;
[[maybe_unused]] constexpr int kFrameCount = 9;

// The 8 Link arrows: EdoPro marker bit, centre (fraction of 813x1185), and the
// rotation step (k*45 deg clockwise from apex-up) used to orient the arrow asset.
struct LinkArrow { uint32_t bit; float cx, cy; int dir; };
const LinkArrow kLinkArrows[8] = {
    { 0x040, 0.105f, 0.176f, 7 },   // top-left
    { 0x080, 0.500f, 0.158f, 0 },   // top
    { 0x100, 0.895f, 0.176f, 1 },   // top-right
    { 0x008, 0.105f, 0.435f, 6 },   // left
    { 0x020, 0.895f, 0.435f, 2 },   // right
    { 0x001, 0.105f, 0.705f, 5 },   // bottom-left
    { 0x002, 0.500f, 0.718f, 4 },   // bottom
    { 0x004, 0.895f, 0.705f, 3 },   // bottom-right
};

[[maybe_unused]] const char* const kAttrNames[] = { "EARTH","WATER","FIRE","WIND","LIGHT","DARK","DIVINE" };
const char* const kAttrFiles[] = { "earth","water","fire","wind","light","dark","divine" };
const uint32_t    kAttrMask [] = { ATTR_EARTH,ATTR_WATER,ATTR_FIRE,ATTR_WIND,ATTR_LIGHT,ATTR_DARK,ATTR_DIVINE };
[[maybe_unused]] constexpr int kAttrCount = 7;

const char* const kSpellProp[] = { "Normal","Continuous","Equip","Field","Quick-Play","Ritual" };
const char* const kTrapProp [] = { "Normal","Continuous","Counter" };
[[maybe_unused]] const char* const kEdition  [] = { "1st Edition","Unlimited","Limited" };

struct State {
    char name[128]      = "";
    int  cat            = CAT_MONSTER;
    int  frame          = 1;
    bool pendulum       = false;

    int  attribute      = 5;
    int  level          = 4;
    int  link_rating    = 2;
    int  link_markers   = 0;            // EdoPro marker bitmask -> exported in 'def'
    int  race           = 1;
    bool ab_effect      = true;
    bool ab_tuner       = false;
    bool ab_flip        = false;
    bool ab_spirit      = false;
    bool ab_toon        = false;
    bool ab_union       = false;
    bool ab_gemini      = false;
    bool ab_astral      = false;   // Kaidan custom typing
    // Kaidan custom typings with a second text box where a Pendulum's would
    // be: 1 Manifest (its box is a Spell, labelled "Spell" under the icon),
    // 2 Ambush (a Trap). The box's text lives in pend_text, as a Pendulum's
    // does. Never together with Pendulum, and not on a Link.
    int  mtype          = 0;
    // Typed by hand, printed on the card's type line. race_custom replaces the
    // Type / Race name (the database keeps the picked race for the rules);
    // type_custom adds a tag after it ("[ Warrior / Kaiju / Effect ]"). Kept in
    // artwork/<id>.typing beside the card, since a .cdb has no column for them.
    char race_custom[48] = "";
    char type_custom[48] = "";
    int  atk            = 0;
    int  def            = 0;
    bool atk_q          = false;
    bool def_q          = false;
    int  blue_scale     = 4;
    int  red_scale      = 4;
    char pend_text[1024]= "";

    int  spell_prop     = 0;
    int  trap_prop      = 0;

    char desc[4096]     = "";
    int  passcode       = 0;
    char setname[48]    = "KAID-EN001";
    int  edition        = 0;
    int  name_style     = 0;            // 0 Auto, 1 Silver, 2 Gold, 3 White, 4 Black, 5-9 Sheens
    char art_path[512]  = "";
    // Art crop: which square region of the source image fills the (square) art
    // window. Stored as source-image UV (0..1). art_crop=false => centered cover-fit.
    bool  art_crop = false;
    float art_u0 = 0.0f, art_v0 = 0.0f, art_u1 = 1.0f, art_v1 = 1.0f;
    bool  art_lock = true;              // lock crop to the card art aspect (square)

    // Database / metadata (not drawn on the card face).
    char cdb_name[256]  = "kaidan-cdb"; // target .cdb (batch); blank => kaidan-cdb
    char archetypes[256]= "";           // comma-separated, e.g. "Sylvestrie,Zefra"

    // ── SCRIPTING: common effects to emit when the .lua is generated ─────────
    // Tick what the card does; GenerateScript() writes real, working Lua for each.
    // Effects are numbered in the order below (e1, e2, ...) and their count limits
    // follow suit: the first is SetCountLimit(1,id), then {id,1}, {id,2}, ...
    bool scr_search      = false;   // add 1 archetype card from Deck to hand
    bool scr_spsummon    = false;   // Special Summon 1 archetype monster from Deck
    char strs[16][128]  = {};           // texts.str1..str16 (empty -> " " on export)
};

State st;
bool   g_open = false;
bool   g_just_opened = false;
bool   g_cfg_loaded = false;   // last-project cfg restored on first open
bool   g_auto_open_script = false;   // checkbox: open new scripts in the default editor
bool   g_adv_open   = false;        // "Advanced — strings & scripting" folded open?
char   g_lib_filter[64] = "";       // the library search box
// The in-game overlay draws its OWN header chrome (a drag strip and a close box)
// because it has no ImGui title bar any more; the standalone OS window has a
// real one for both, so it draws the same row without them. One header, one
// flag — rather than two headers that would drift apart.
bool   g_chrome_hdr = false;
bool   g_want_close = false;
// Escape in the editor's own OS window: the prompt, and the answer.
bool   g_exit_ask       = false;   // the confirm modal is up
bool   g_close_request  = false;   // ...and it was answered "close"
ImVec2 g_drag_accum(0.0f, 0.0f);
ImVec2 g_last_win_pos(0.0f, 0.0f);
bool   g_show_strs  = false;        // ...and the str1-16 table inside it

// ── Item tables ───────────────────────────────────────────────────────────────
// skin::DpCombo and DpSeg take an array of pointers, where ImGui's own combo
// took one packed "a\0b\0\0" string. Named tables rather than literals at each
// call site: three of these are read twice (the form and the type line), and two
// spellings of one list is how they drift apart.
const char* const kKindItems[3]  = { "Monster", "Spell", "Trap" };
const char* const kFrameItems[9] = { "Normal", "Effect", "Ritual", "Fusion", "Synchro",
                                     "Xyz", "Token", "Special", "Link" };
const char* const kSpellPropItems[6] = { "Normal", "Continuous", "Equip", "Field",
                                         "Quick-Play", "Ritual" };
const char* const kTrapPropItems[3]  = { "Normal", "Continuous", "Counter" };
const char* const kAttrItems[7]  = { "EARTH", "WATER", "FIRE", "WIND", "LIGHT",
                                     "DARK", "DIVINE" };
const char* const kEditionItems[3] = { "1st Edition", "Unlimited", "Limited" };
// About what fits in a real card's text box. The buffer is 4096; that is a
// storage figure, not a budget a person is writing to.
constexpr int kDescSoft = 600;

const char* const kNameStyleItems[10] = { "Auto", "Silver", "Gold", "White", "Black",
                                          "Black Sheen", "White Sheen", "Crimson Sheen",
                                          "Blue Sheen", "Green Sheen" };
bool   g_script_created = false;     // set by SaveToCdb when a NEW script was generated
std::string g_script_path;           // path of the script SaveToCdb touched
int    g_export_w = 560;             // PNG export size (aspect of a real card is 813:1185)
int    g_export_h = 816;
std::string g_status;
double      g_status_t = 0.0;
bool        g_crop_open = false;        // the Artwork crop/position sub-window
// CANCEL's undo point. The crop applies LIVE — every drag writes into
// st.art_u0..v1, which is what makes the card preview follow the box — so the
// window has to remember what it found when it opened. Taken on the first frame
// it draws, cleared when it closes (see SetCropOpen / the Crop button).
bool        g_crop_snap = false;
// Set wherever g_crop_open changes, so the NEXT open takes a fresh snapshot
// rather than restoring a crop from two images ago.
inline void CropSnapReset();
float       g_crop_u0 = 0.0f, g_crop_v0 = 0.0f, g_crop_u1 = 1.0f, g_crop_v1 = 1.0f;
bool        g_crop_had = false;
std::string g_crop_for;                 // the art file the snapshot was taken of
bool        g_crop_snap_early = false;  // ...taken before the full-card detection ran
inline void CropSnapReset() { g_crop_snap = false; }
// Closing the window any way but USE CROP (Cancel, its X, Escape, the OS
// window's own close button, closing the editor) leaves the crop as it was
// when the window opened: the box applies live, so closing has to undo. Only
// for the same art: a card picked from the library while the window was open
// brings its own crop, which a restore would overwrite.
void CropDiscard() {
    if (g_crop_snap && g_crop_for == st.art_path) {
        st.art_u0 = g_crop_u0; st.art_v0 = g_crop_v0;
        st.art_u1 = g_crop_u1; st.art_v1 = g_crop_v1;
        st.art_crop = g_crop_had;
    }
    g_crop_open = false;
    CropSnapReset();
}
bool        g_crop_external = false;    // ...and true while it lives in its OWN OS window
// Set when a new art file arrives; cleared once AutoCropFullCard has had a look.
// Deferred rather than run on the spot because GetExternal returns 0x0 until the
// image has actually been decoded and uploaded, and the frame a file is picked on
// is exactly the frame most likely to be out of upload budget.
bool        g_autocrop_pending = false;
double      g_autocrop_since   = 0.0;    // when the wait began, so it can time out

// Defined further down, beside the other crop helpers; declared here because the
// Artwork row in RenderForm has an "Un-frame" button that calls it, and that row
// is written above the definition.
bool AutoCropFullCard(bool announce);

void Status(const std::string& s) { g_status = s; g_status_t = ImGui::GetTime(); }

// ── Unsaved-changes tracking ─────────────────────────────────────────────────
// A byte snapshot of the card as it was last saved / loaded / created. The form
// is "dirty" whenever the live State differs from it, which is what lets New
// Card, a library click and Close ask before throwing work away instead of
// silently replacing the form.
State    g_clean;
bool     g_clean_init = false;
uint32_t g_loaded_code = 0;      // passcode of the card this form was loaded from / saved as
void MarkClean() { std::memcpy((void*)&g_clean, (const void*)&st, sizeof(State)); g_clean_init = true; }
bool IsDirty() {
    if (!g_clean_init) MarkClean();
    // The text boxes no longer write soft wraps into the text, so a line break
    // in them is an edit like any other.
    //
    // The Target Database is left out: it says where the card goes, not what
    // the card is, so picking one (which also switches the Library) is not
    // work that a library click or New Card should ask to save.
    static State live;
    std::memcpy((void*)&live, (const void*)&st, sizeof(State));
    std::memcpy(live.cdb_name, g_clean.cdb_name, sizeof(live.cdb_name));
    return std::memcmp((const void*)&live, (const void*)&g_clean, sizeof(State)) != 0;
}

// ── Confirm prompts (discard changes / replace an existing card) ─────────────
enum AskKind { ASK_NONE = 0, ASK_DISCARD_NEW, ASK_DISCARD_LOAD, ASK_OVERWRITE, ASK_EXPORT_ALL };
bool        g_ask_open = false;
int         g_ask_kind = ASK_NONE;
uint32_t    g_ask_load_id = 0;
std::string g_ask_name;

// ── Export All (batch PNG export) ────────────────────────────────────────────
// True while every card of the target database is being run through the form,
// one per frame, to be exported. The form's State is borrowed for the duration
// and handed back untouched at the end, so everything that could edit, replace
// or save it (Save, New, Duplicate, a library click, the form itself) stands
// down while this is up. The rest of the batch state sits beside BatchStep.
bool        g_batch_active = false;

// ── Collapsible sections ─────────────────────────────────────────────────────
// The six everyday plates of the form fold down to their header band. Indexed by
// position in this table; the bit order is also what .card_editor.cfg stores, so
// append rather than reorder. The sub-sections inside Advanced are not listed:
// Advanced already folds as a whole.
const char* const kFoldTitles[6] = { "IDENTITY", "CARD TYPE", "MONSTER", "PENDULUM",
                                     "CARD TEXT", "ARTWORK & PRINT" };
bool g_sec_open[6] = { true, true, true, true, true, true };
int FoldIndex(const char* title) {
    for (int i = 0; i < 6; ++i)
        if (title && std::strcmp(title, kFoldTitles[i]) == 0) return i;
    return -1;
}
// The tab strip calls this before it glides: arriving at a shut plate would look
// like the jump had missed.
void ExpandSection(const char* title) {
    const int i = FoldIndex(title);
    if (i >= 0) g_sec_open[i] = true;
}

// ── Section jump bar ─────────────────────────────────────────────────────────
// Each section band records where it sits in the form's scroll space, so the
// chips above the form can glide straight to it and light up as you pass it.
struct SecMark { const char* title; float y; };
std::vector<SecMark> g_secs, g_secs_build;
bool   g_in_form = false;
float  g_form_scroll = 0.0f;
float  g_form_view_h = 0.0f;
float  g_form_glide  = -1.0f;      // target scroll Y, or -1 when idle
const char* g_form_jump = nullptr; // section title asked for this frame
// The section a tab click went to. It stays the lit tab for the whole glide and
// after it lands, until the player scrolls by hand: reading the lit tab off the
// scroll position alone lights whichever band the glide is passing, and near the
// bottom (where a short section cannot reach the top) the one below it.
const char* g_form_target = nullptr;
float       g_form_rest   = -1.0f; // where the glide to g_form_target landed
int         g_form_glide_wait = 0; // frames a glide has waited for a scroll range
bool   g_lib_focus = false;        // Ctrl+F: put the caret in the library search
int    g_lib_kind  = 0;            // library filter: 0 All, 1 Monsters, 2 Spells, 3 Traps
std::unordered_map<uint32_t, uint32_t> g_lib_type;   // passcode → type bits

uint32_t RandomPasscode() {
    unsigned r = (unsigned)(SDL_GetPerformanceCounter() ^ (uint64_t)std::time(nullptr));
    return 10000000u + (r % 89999999u);
}

void ResetState() {
    char keep_cdb[256];
    std::snprintf(keep_cdb, sizeof(keep_cdb), "%s", st.cdb_name);  // batch cdb stays attached
    st = State{};
    std::snprintf(st.cdb_name, sizeof(st.cdb_name), "%s", keep_cdb);
    st.passcode = 0;   // ID is mandatory — user must enter (or roll) one before export
}

uint32_t BuildType() {
    uint32_t t = 0;
    if (st.cat == CAT_MONSTER) {
        t |= TYPE_MONSTER;
        switch (st.frame) {
            case 0: t |= TYPE_NORMAL; break;
            case 1: t |= TYPE_EFFECT; break;
            case 2: t |= TYPE_RITUAL; break;
            case 3: t |= TYPE_FUSION; break;
            case 4: t |= TYPE_SYNCHRO; break;
            case 5: t |= TYPE_XYZ; break;
            case 6: t |= TYPE_TOKEN; break;
            case 8: t |= TYPE_LINK; break;
            default: t |= TYPE_EFFECT; break;
        }
        if (st.pendulum)  t |= TYPE_PENDULUM;
        if (st.ab_effect && st.frame != 0) t |= TYPE_EFFECT;
        if (st.ab_tuner)  t |= TYPE_TUNER;
        if (st.ab_flip)   t |= TYPE_FLIP;
        if (st.ab_spirit) t |= TYPE_SPIRIT;
        if (st.ab_toon)   t |= TYPE_TOON;
        if (st.ab_union)  t |= TYPE_UNION;
        if (st.ab_gemini) t |= TYPE_GEMINI;
        if (st.ab_astral) t |= TYPE_ASTRAL;
        if (st.mtype == 1) t |= TYPE_MANIFEST;
        if (st.mtype == 2) t |= TYPE_AMBUSH;
    } else if (st.cat == CAT_SPELL) {
        t |= TYPE_SPELL;
        switch (st.spell_prop) {
            case 1: t |= TYPE_CONTINUOUS; break;
            case 2: t |= TYPE_EQUIP;      break;
            case 3: t |= TYPE_FIELD;      break;
            case 4: t |= TYPE_QUICKPLAY;  break;
            case 5: t |= TYPE_RITUAL;     break;
            default: break;
        }
    } else {
        t |= TYPE_TRAP;
        switch (st.trap_prop) {
            case 1: t |= TYPE_CONTINUOUS; break;
            case 2: t |= TYPE_COUNTER;    break;
            default: break;
        }
    }
    return t;
}

uint32_t BuildAttr() {
    if (st.cat != CAT_MONSTER) return 0;
    return kAttrMask[st.attribute];
}
uint32_t BuildRace() {
    if (st.cat != CAT_MONSTER) return 0;
    if (st.race < 0 || st.race >= card_db::kRaceCount) return 0;
    return card_db::kRaceMasks[st.race];
}
int64_t BuildLevelPacked() {
    // Link monsters carry their Link Rating in the level field (no scales/level).
    if (st.cat == CAT_MONSTER && st.frame == FRAME_LINK)
        return (int64_t)(st.link_rating & 0xFF);
    int lvl = st.level;
    int64_t v = (int64_t)(lvl & 0xFF);
    if (st.cat == CAT_MONSTER && st.pendulum) {
        int s = st.blue_scale & 0xFF;
        v |= ((int64_t)s << 24) | ((int64_t)s << 16);
    }
    return v;
}

// A Manifest or Ambush monster: the Pendulum layout (wide art window, ATK/DEF
// where a Pendulum's are) with a text box where the scales would be.
bool IsBoxed() { return st.cat == CAT_MONSTER && st.mtype != 0 && st.frame != FRAME_LINK; }
// Pendulum or boxed: either way the art window is the wide one.
bool WideArt() { return st.cat == CAT_MONSTER && (st.pendulum || IsBoxed()); }
// The art window of the frame on screen, as frame fractions: Manifest / Ambush,
// Pendulum or the ordinary square. Every place that draws, crops, picks or
// exports the art measures against this one, so they all agree on its shape.
struct ArtWin { float l, t, r, b; };
ArtWin ArtWindow() {
    if (IsBoxed()) return { lay::BART_L, lay::BART_T, lay::BART_R, lay::BART_B };
    if (WideArt()) return { lay::PART_L, lay::PART_T, lay::PART_R, lay::PART_B };
    return { lay::ART_L, lay::ART_T, lay::ART_R, lay::ART_B };
}
// Width over height of that window in card pixels (1 for the square one).
float ArtAspect(const ArtWin& w) {
    return ((w.r - w.l) * 813.0f) / ((w.b - w.t) * 1185.0f);
}
int ArtShape() { return IsBoxed() ? 2 : WideArt() ? 1 : 0; }

std::string FramePath() {
    std::string base = "assets/cardgen/frames/";
    if (st.cat == CAT_SPELL) return base + "spell.png";
    if (st.cat == CAT_TRAP)  return base + "trap.png";
    std::string f = kFrameFiles[st.frame];
    if (IsBoxed()) {
        // manifest_<frame>.png / ambush_<frame>.png. Only some exist yet
        // (Manifest: Effect, Fusion; Ambush: Effect, Synchro); any other
        // frame borrows the Effect one until its own template is dropped in.
        const std::string kind = st.mtype == 1 ? "manifest_" : "ambush_";
        const std::string want = base + kind + f + ".png";
        std::error_code ec;
        if (fs::exists(want, ec)) return want;
        return base + kind + "effect.png";
    }
    if (st.pendulum) return base + "pendulum_" + f + ".png";
    return base + f + ".png";
}
std::string AttrPath() {
    if (st.cat == CAT_SPELL) return "assets/cardgen/attributes/spell.png";
    if (st.cat == CAT_TRAP)  return "assets/cardgen/attributes/trap.png";
    return std::string("assets/cardgen/attributes/") + kAttrFiles[st.attribute] + ".png";
}

// Spell/Trap property icon to draw inline in the type line (empty = Normal/none).
std::string PropIconPath() {
    const char* base = "assets/cardgen/properties/";
    if (st.cat == CAT_SPELL) {
        switch (st.spell_prop) {
            case 1: return std::string(base) + "continuous.png";
            case 2: return std::string(base) + "equip.png";
            case 3: return std::string(base) + "field.png";
            case 4: return std::string(base) + "quickplay.png";
            case 5: return std::string(base) + "ritual.png";
            default: return "";
        }
    }
    if (st.cat == CAT_TRAP) {
        switch (st.trap_prop) {
            case 1: return std::string(base) + "continuous.png";
            case 2: return std::string(base) + "counter.png";
            default: return "";
        }
    }
    return "";
}

// Ask the streamer for everything the CURRENT card state is about to draw.
//
// Called when the editor is opened, which is several frames before it first
// draws: the window has to be created, its GL context and ImGui context made
// current, and the layout run. That head start is the whole point — the frame
// base alone is 813x1185, and loading it inline is the single synchronous load
// left anywhere in a session (`[tex] SYNC load 14.1ms`, right as the editor
// appears). Off-thread it costs the render thread nothing.
//
// Deliberately narrow: only the assets THIS card needs, not the whole
// assets/cardgen/ tree. All nine frame bases plus their pendulum variants would
// be over 100MB of decoded RGBA, which is more than the external-image budget
// holds — it would evict itself while loading and reintroduce the round-robin
// reload this cache was fixed for. One card's worth is a few megabytes.
//
// Safe to call at any time and as often as you like: each call is a no-op for a
// path already resident, already queued, or already known missing.
// Holding the previous image is a nicety for the live preview and a CORRECTNESS
// BUG for the export. ExportPng renders once to a file; if its asset somehow
// could not be loaded, falling back to whatever was on screen a moment ago would
// silently write out a card with the wrong frame — worse than the visible theme
// placeholder DrawCard falls back to on a real 0. Held only while drawing to the
// screen, never while exporting.
bool g_exporting = false;

// Draw the PREVIOUS image while the new one is still arriving.
//
// Round 145 moved the card editor's assets onto the streamer, and GetExternal
// returns 0 while a worker has one in flight. For a slot that changes because the
// USER changed it — picking Ritual in the Card Type combo — a 0 means the card
// preview loses its frame base for a frame or two. That reads as a flicker, which
// is the exact complaint the whole streaming effort started from.
//
// Keeping the old image up until the new one lands costs nothing and looks like
// nothing happened. The last path is remembered rather than the last texture id:
// an id can be evicted between frames and left dangling, whereas HasExternal is a
// pure probe that says whether the old path is still resident, and a hit on it is
// a cache lookup rather than a load.
ImTextureID HeldExternal(const char* want, char* last, size_t last_sz, float draw_h,
                         int* w = nullptr, int* h = nullptr) {
    ImTextureID t = textures::GetExternalCrisp(want, draw_h, w, h);
    if (t) { std::snprintf(last, last_sz, "%s", want); return t; }
    if (!g_exporting && last[0] && textures::HasExternal(last))
        return textures::GetExternalCrisp(last, draw_h, w, h);
    return (ImTextureID)0;
}
char g_last_frame_drawn[260] = {0};
char g_last_attr_drawn [260] = {0};

void PrewarmAssets() {
    textures::PreloadExternalAsync(FramePath().c_str());
    textures::PreloadExternalAsync(AttrPath().c_str());
    const std::string icon = PropIconPath();
    if (!icon.empty()) textures::PreloadExternalAsync(icon.c_str());
    if (st.cat == CAT_MONSTER && st.frame == FRAME_LINK) {
        textures::PreloadExternalAsync("assets/cardgen/link_arrows_color.png");
        textures::PreloadExternalAsync("assets/cardgen/link_top.png");
    }
    if (st.art_path[0]) textures::PreloadExternalAsync(st.art_path);
}

// ── Custom typing cache ──────────────────────────────────────────────────────
// Every custom Type / Race and card type typed is remembered (newest first, a
// dozen of each) in settings.conf, and offered as chips under its field, so a
// name is typed once and picked after that.
std::vector<std::string> TypingCache(const char* key) {
    std::vector<std::string> out;
    std::stringstream ss(prefs::GetStr(key));
    std::string tok;
    while (std::getline(ss, tok, '|')) if (!tok.empty()) out.push_back(tok);
    return out;
}
void TypingCachePush(const char* key, const char* value) {
    std::string v(value);
    v.erase(std::remove(v.begin(), v.end(), '|'), v.end());
    while (!v.empty() && v.back() == ' ') v.pop_back();
    while (!v.empty() && v.front() == ' ') v.erase(v.begin());
    if (v.empty()) return;
    std::vector<std::string> l = TypingCache(key);
    l.erase(std::remove(l.begin(), l.end(), v), l.end());
    l.insert(l.begin(), v);
    if (l.size() > 12) l.resize(12);
    std::string joined;
    for (size_t i = 0; i < l.size(); ++i) { if (i) joined += '|'; joined += l[i]; }
    prefs::SetStr(key, joined);
}
std::string TypingSidecar(uint32_t id) {
    return (fs::path(card_db::ExpansionsDir()) / "artwork/").string() + std::to_string(id) + ".typing";
}

std::string TypeLine() {
    if (st.cat == CAT_SPELL) {
        std::string p = (st.spell_prop == 0) ? "" : (std::string(kSpellProp[st.spell_prop]) + " ");
        return "[ " + p + "Spell Card ]";
    }
    if (st.cat == CAT_TRAP) {
        std::string p = (st.trap_prop == 0) ? "" : (std::string(kTrapProp[st.trap_prop]) + " ");
        return "[ " + p + "Trap Card ]";
    }
    std::string s = "[ ";
    const char* race = st.race_custom[0] ? st.race_custom
                     : (st.race > 0 && st.race < card_db::kRaceCount)
                       ? card_db::kRaceNames[st.race] : "?";
    s += race;
    auto add = [&](const char* tag){ s += " / "; s += tag; };
    if (st.type_custom[0]) add(st.type_custom);
    if (st.frame == 2) add("Ritual");
    if (st.frame == 3) add("Fusion");
    if (st.frame == 4) add("Synchro");
    if (st.frame == 5) add("Xyz");
    if (st.frame == FRAME_LINK) add("Link");
    if (st.pendulum)   add("Pendulum");
    // Kaidan's own typings lead the ability words, after the summon types:
    // Astral first, then Manifest / Ambush, then Spirit, Toon, Tuner and the rest.
    if (st.ab_astral)  add("Astral");
    if (IsBoxed())     add(st.mtype == 1 ? "Manifest" : "Ambush");
    if (st.ab_spirit)  add("Spirit");
    if (st.ab_union)   add("Union");
    if (st.ab_gemini)  add("Gemini");
    if (st.ab_toon)    add("Toon");
    if (st.ab_flip)    add("Flip");
    if (st.ab_tuner)   add("Tuner");
    if (st.ab_effect && st.frame != 0) add("Effect");
    if (st.frame == 0) add("Normal");
    s += " ]";
    return s;
}

// ───── Paragraph model ───────────────────────────────────────────────────────
// Card text has TWO kinds of line break and they must not be confused.
//
//   HARD  — a real structural break: a blank line, an effect bullet (● • ○ ◆),
//           an ordered marker (① ② ③, "1.", "-"), or a bracketed heading. These
//           start a new paragraph and are preserved everywhere.
//   SOFT  — a break that only exists because the text had to fit a box of some
//           particular width. It carries no meaning and must be re-flowed to
//           whatever width it is being drawn at.
//
// This distinction is what lets the editor's input box wrap text for editing
// (Dear ImGui's multiline input cannot wrap on its own — a paragraph with no
// newlines runs off the right edge forever) without those editing breaks
// hard-baking themselves into the printed card at a different width.
//
// True when the line STARTING at index i begins a new paragraph.
bool IsParagraphStart(const char* b, int len, int i) {
    if (i >= len) return true;
    // Skip leading spaces to find the first real character of the line.
    int j = i;
    while (j < len && b[j] == ' ') ++j;
    if (j >= len || b[j] == '\n') return true;          // blank line
    const unsigned char c = (unsigned char)b[j];
    if (c == '*' || c == '-' || c == '[' || c == '(' || c == '<') return true;
    // UTF-8 lead byte 0xE2 covers U+2000–U+2FFF: the bullets (U+2022, U+25CF,
    // U+25C6), the arrows, and the enclosed numerals U+2460+ that effect text
    // uses for numbering. Anything from that block at the head of a line is a
    // marker, not prose.
    if (c == 0xE2) return true;
    // "1." / "2)" style numbering.
    if (c >= '0' && c <= '9') {
        int k = j;
        while (k < len && b[k] >= '0' && b[k] <= '9') ++k;
        if (k < len && (b[k] == '.' || b[k] == ')')) return true;
    }
    return false;
}

// Re-flow `buf` in place to `max_w`, preserving every hard break.
//
// The trick that makes this safe to run on a live edit buffer: it only ever
// SWAPS a ' ' for a '\n' or a '\n' for a ' '. The length never changes and no
// character ever moves, so a caret sitting at offset N still means the same
// place afterwards and the callback doesn't have to remap it.
//
// Returns true if anything changed.
bool ReflowInPlace(char* buf, ImFont* f, float size, float max_w) {
    if (!buf || !f || max_w <= 1.0f) return false;
    const int len = (int)std::strlen(buf);
    if (len <= 0) return false;

    bool changed = false;

    // Pass 1 — dissolve every soft break back into a space, so the text is a
    // sequence of whole paragraphs again regardless of what width it was last
    // wrapped at.
    for (int i = 0; i < len; ++i) {
        if (buf[i] != '\n') continue;
        if (!IsParagraphStart(buf, len, i + 1)) { buf[i] = ' '; changed = true; }
    }

    // Pass 2 — greedy wrap of each paragraph. Widths are accumulated per word
    // rather than by re-measuring the line every time, so a 4000-character
    // effect stays cheap enough to run on every keystroke.
    const float space_w = f->CalcTextSizeA(size, FLT_MAX, 0.0f, " ").x;
    int   i = 0;
    float line_w   = 0.0f;
    int   last_sp  = -1;    // last space on the current line, the break candidate
    bool  line_any = false; // has this line got a word on it yet
    while (i < len) {
        if (buf[i] == '\n') { line_w = 0.0f; last_sp = -1; line_any = false; ++i; continue; }
        if (buf[i] == ' ')  { last_sp = i; ++i; continue; }
        // Measure one word.
        int e = i;
        while (e < len && buf[e] != ' ' && buf[e] != '\n') ++e;
        const float word_w = f->CalcTextSizeA(size, FLT_MAX, 0.0f, buf + i, buf + e).x;
        const float add    = line_any ? (space_w + word_w) : word_w;
        if (line_any && line_w + add > max_w && last_sp >= 0) {
            // Break at the space before this word. Same length, same offsets.
            if (buf[last_sp] != '\n') { buf[last_sp] = '\n'; changed = true; }
            line_w   = word_w;
            last_sp  = -1;
            line_any = true;
        } else {
            line_w  += add;
            line_any = true;
        }
        i = e;
    }
    return changed;
}

// Live re-flow for ImGui::InputTextMultiline. Runs on every edit so the box
// behaves like a text area instead of an ever-growing single line.
struct ReflowCtx { ImFont* font; float size; float width; };
int ReflowCallback(ImGuiInputTextCallbackData* d) {
    ReflowCtx* c = (ReflowCtx*)d->UserData;
    if (!c) return 0;
    if (ReflowInPlace(d->Buf, c->font, c->size, c->width)) d->BufDirty = true;
    return 0;
}

// Draw one of the card's multi-line text fields, wrapped.
float g_form_full = 0.0f;   // the form's field-column width this frame (0 outside the form)
void ReflowedInput(const char* id, char* buf, size_t cap, float h) {
    // Same complaint as the single-line fields: the card's own text was being
    // typed at the form's caption size. This is the longest thing anybody writes
    // in this editor and it deserves to be the most readable.
    //
    // Pushed BEFORE the reflow context is built, because the wrap width is
    // measured against this exact size — building the context first would wrap
    // the text to a font it is not drawn in.
    //
    // Typed in the card's own rules face (Matrix-Book), not the UI's Cinzel:
    // Cinzel has no lowercase, so every letter typed here read as a capital.
    // The copy with its line metrics repaired (AddFontFixedDescender): the
    // file's own made every letter about twice the size asked for, with the
    // lines printed over each other. The card image is unaffected.
    //
    // Wrapping is ImGui's own (WordWrap), so the buffer holds ONLY the line
    // breaks that were typed: Enter starts a new line, and it stays one. The
    // old in-place re-flow wrote soft breaks into the text and then had to
    // guess which breaks were real, and a typed Enter was guessed away.
    ImGui::PushFont(fRulesInput ? fRulesInput : fonts::Serif, kaidan::theme::FS(kaidan::theme::S(13.0f)));
    ImGui::InputTextMultiline(id, buf, cap, ImVec2(g_form_full > 0.0f ? g_form_full : -1.0f, h),
                              ImGuiInputTextFlags_WordWrap);
    ImGui::PopFont();
}


// ───── Text helpers (the "looks like a real card" part) ──────────────────────
// A wrapped line plus whether it is the last line of its paragraph. Real card
// text (and TCGEditor) renders fully justified — every line stretched to the box
// width EXCEPT the final line of each paragraph, which stays left-aligned. Carry
// that flag out of the wrapper so the drawer knows which lines to justify.
struct WrapLine { std::string text; bool para_end; };

std::vector<WrapLine> WrapText(ImFont* f, float size, const std::string& text, float max_w) {
    std::vector<WrapLine> out;
    size_t start = 0;
    while (start <= text.size()) {
        // Gather one PARAGRAPH, not one line: a newline that isn't a paragraph
        // start (see IsParagraphStart) was a soft break made to fit some other
        // box, so it dissolves into a space here and the text re-flows to the
        // width this card actually has. Bullets, numbered clauses and blank
        // lines still break, which is the only structure a card's text carries.
        // Every newline in the text is one somebody typed (the editor no
        // longer stores soft wraps, and LoadCardFromCdb dissolves the ones an
        // older save left behind), so each starts a new line.
        size_t nl = text.find('\n', start);
        std::string para = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        if (!para.empty() && para.back() == '\r') para.pop_back();
        std::string line;
        size_t i = 0;
        while (i < para.size()) {
            size_t sp = para.find(' ', i);
            std::string word = para.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
            std::string cand = line.empty() ? word : line + " " + word;
            float w = f->CalcTextSizeA(size, FLT_MAX, 0.0f, cand.c_str()).x;
            if (w <= max_w || line.empty()) line = cand;
            else { out.push_back({line, false}); line = word; }  // wrapped mid-paragraph → justify
            if (sp == std::string::npos) break;
            i = sp + 1;
        }
        out.push_back({line, true});   // final line of the paragraph → left-aligned
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}

// Draw one line spread across [x0, x0+box_w] by widening the inter-word gaps so
// the last word ends flush with the right edge. Falls back to a plain left-aligned
// draw when there is nothing to justify (single word) or the words already overrun
// the box (a long unbreakable token), so we never push glyphs off the edge.
void DrawJustifiedLine(ImDrawList* dl, ImFont* f, float size, float x0, float box_w,
                       float y, const std::string& line, ImU32 col) {
    std::vector<std::string> words;
    size_t i = 0;
    while (i < line.size()) {
        size_t sp = line.find(' ', i);
        std::string w = line.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
        if (!w.empty()) words.push_back(w);
        if (sp == std::string::npos) break;
        i = sp + 1;
    }
    if (words.size() <= 1) { dl->AddText(f, size, ImVec2(x0, y), col, line.c_str()); return; }
    std::vector<float> ww(words.size());
    float total = 0.0f;
    for (size_t k = 0; k < words.size(); ++k) {
        ww[k] = f->CalcTextSizeA(size, FLT_MAX, 0.0f, words[k].c_str()).x;
        total += ww[k];
    }
    float gap = (box_w - total) / (float)(words.size() - 1);
    if (gap <= 0.0f) { dl->AddText(f, size, ImVec2(x0, y), col, line.c_str()); return; }
    float x = x0;
    for (size_t k = 0; k < words.size(); ++k) {
        dl->AddText(f, size, ImVec2(x, y), col, words[k].c_str());
        x += ww[k] + gap;
    }
}

// max_px / min_px are in the card's own 813-wide reference pixels, and `sc`
// is how many screen pixels one of them is (card_w / 813). The search for a
// size that fits, and the line breaks, are worked out at the reference size
// and only then scaled down to draw. Searched in screen pixels, as it was,
// each 1 px step was a big share of a small preview's face and the 3 px floor
// bit early: shrink the window and the preview chose a different size and
// broke its lines elsewhere, so it no longer showed what the card would be.
void DrawFittedText(ImDrawList* dl, ImFont* f, ImVec2 p0, ImVec2 p1,
                    const std::string& text, ImU32 col, float max_px, float min_px,
                    float line_factor = 1.0f, float sc = 1.0f) {
    if (!f || text.empty() || sc <= 0.0f) return;
    float box_w = (p1.x - p0.x) / sc;   // reference px from here on
    float box_h = (p1.y - p0.y) / sc;
    if (box_w <= 1.0f || box_h <= 1.0f) return;

    const float kMinLead   = 1.06f;   // tightest leading before lines touch
    const float kHardFloor = 3.0f;    // absolute smallest face, in px

    // WrapText is O(n^2)-ish in characters (it re-measures the whole accumulated
    // line per word), so it is the expensive thing here and the number of calls
    // matters. Step by 1px — NOT 0.5 — and never re-wrap a size already tried:
    // an earlier version stepped by 0.5 AND always ran a third search pass, which
    // roughly QUADRUPLED the wraps per frame (x2 text boxes, every frame) and made
    // the editor crawl.
    float last_size = -1.0f;
    std::vector<WrapLine> lines;
    auto wrap_at = [&](float sz) -> const std::vector<WrapLine>& {
        if (sz != last_size) { lines = WrapText(f, sz, text, box_w); last_size = sz; }
        return lines;
    };

    float size = max_px;
    float lead = line_factor;
    bool fits = false;

    // ── 1. shrink the face at the nominal leading ─────────────────────────────
    for (; size >= min_px; size -= 1.0f) {
        if (size * lead * (float)wrap_at(size).size() <= box_h) { fits = true; break; }
    }

    // ── 2. at the floor face, tighten the LEADING instead ─────────────────────
    // This is the step that fixes long cards: the face used to bottom out here and
    // the leading stayed pinned at its nominal value, so the remaining lines were
    // simply dropped off the bottom of the box.
    if (!fits) {
        size = min_px;
        const auto& L = wrap_at(size);
        if (!L.empty()) {
            float need = box_h / (size * (float)L.size());
            if (need >= kMinLead) { lead = (need < line_factor) ? need : line_factor;
                                    fits = true; }
        }
    }

    // ── 3. last resort: face below the floor, at the tight leading ────────────
    // Only reachable for absurd amounts of text, so its cost is not paid normally.
    if (!fits) {
        lead = kMinLead;
        for (size = min_px - 1.0f; size > kHardFloor; size -= 1.0f) {
            if (size * lead * (float)wrap_at(size).size() <= box_h) { fits = true; break; }
        }
        if (!fits) { size = kHardFloor; wrap_at(size); }
    }

    // `lines` always corresponds to `size` — wrap_at() guarantees it. (The original
    // clamped size back UP to min_px after the loop while keeping the wrap from the
    // smaller size that had just failed, so it drew at one size using another
    // size's line breaks.)
    // Back to screen pixels to draw.
    const float draw_sz = size * sc;
    const float line_h  = size * lead * sc;
    const float draw_w  = box_w * sc;
    float y = p0.y;
    for (auto& wl : lines) {
        if (y + line_h > p1.y + 1.0f) break;
        if (wl.para_end)
            dl->AddText(f, draw_sz, ImVec2(p0.x, y), col, wl.text.c_str());   // last line: left-aligned
        else
            DrawJustifiedLine(dl, f, draw_sz, p0.x, draw_w, y, wl.text, col);  // body line: justified
        y += line_h;
    }
}

void DrawLineFit(ImDrawList* dl, ImFont* f, float x0, float x1, float cy,
                 const std::string& text, ImU32 col, float px) {
    if (!f || text.empty()) return;
    float maxw = x1 - x0;
    float size = px;
    float w = f->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x;
    if (w > maxw) size *= maxw / w;
    dl->AddText(f, size, ImVec2(x0, cy - size * 0.5f), col, text.c_str());
}

// Like DrawLineFit, but for a "[ inner ]" line where the bracket-to-word gap is a
// tunable fraction of a normal space (gap_scale < 1 tightens it). The whole line
// is left-anchored at x0, centred on cy, and shrunk to fit [x0,x1] if needed.
void DrawBracketLineFit(ImDrawList* dl, ImFont* f, float x0, float x1, float cy,
                        const std::string& full, ImU32 col, float px, float gap_scale) {
    if (!f || full.empty()) return;
    size_t a = full.find('['), b = full.rfind(']');
    if (a == std::string::npos || b == std::string::npos || b <= a) {
        DrawLineFit(dl, f, x0, x1, cy, full, col, px); return;   // not bracketed → plain
    }
    std::string mid = full.substr(a + 1, b - a - 1);
    size_t s0 = mid.find_first_not_of(' '), s1 = mid.find_last_not_of(' ');
    mid = (s0 == std::string::npos) ? "" : mid.substr(s0, s1 - s0 + 1);

    float size = px;
    auto W = [&](const char* t){ return f->CalcTextSizeA(size, FLT_MAX, 0.0f, t).x; };
    float total = W("[") + W(" ") * gap_scale + W(mid.c_str()) + W(" ") * gap_scale + W("]");
    float maxw = x1 - x0;
    if (total > maxw && total > 0.0f) size *= maxw / total;   // recomputes via W (size by ref)

    float gap = W(" ") * gap_scale;
    float y = cy - size * 0.5f;
    float x = x0;
    dl->AddText(f, size, ImVec2(x, y), col, "[");        x += W("[") + gap;
    dl->AddText(f, size, ImVec2(x, y), col, mid.c_str()); x += W(mid.c_str()) + gap;
    dl->AddText(f, size, ImVec2(x, y), col, "]");
}

float DrawLineRight(ImDrawList* dl, ImFont* f, float xr, float cy,
                    const std::string& text, ImU32 col, float px) {
    if (!f || text.empty()) return xr;
    float w = f->CalcTextSizeA(px, FLT_MAX, 0.0f, text.c_str()).x;
    dl->AddText(f, px, ImVec2(xr - w, cy - px * 0.5f), col, text.c_str());
    return xr - w;
}

ImFont* OrUI(ImFont* card, ImFont* fb) { return card ? card : (fb ? fb : ImGui::GetFont()); }

// Where to put the top of a line of text so its baseline lands on `base`.
// Rounded to a whole pixel here: ImGui truncates text positions, which would
// otherwise always lift the text, by up to a pixel.
float TopForBaseline(ImFont* f, float px, float base) {
    ImFontBaked* b = f ? f->GetFontBaked(px) : nullptr;
    const float ascent = (b && b->Size > 0.0f) ? b->Ascent * (px / b->Size) : px * 0.8f;
    return std::round(base - ascent);
}

// ───── Metallic name text (silver / gold gradient + dark outline) ────────────
// The authentic TCG-Editor look fills the glyphs with a chrome texture
// (assets/cardgen/nametex/silver.png == asset 3309). Because ImGui can't
// multitexture text inline, we pre-render the name glyph mask, composite it with
// the chrome on the CPU, and cache the result as a GL texture (built once per
// name/style change in Render(), drawn in DrawCard). The vertical-gradient code
// below remains as a fallback if the texture build is unavailable.
GLuint      g_nameTexId   = 0;
int         g_nameTexW    = 0, g_nameTexH = 0;
float       g_nameTexRefSize = 0.0f;   // nsize the texture was built at (ref scale)
float       g_nameTexPad   = 0.0f;     // padding around glyphs in the texture (ref px)
std::string g_nameTexKey;              // "style|size|text" guard

struct GradStop { float t; ImU32 c; };

ImU32 LerpU32(ImU32 a, ImU32 b, float t) {
    int out = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        int x = (a >> sh) & 0xFF, y = (b >> sh) & 0xFF;
        int v = (int)(x + (y - x) * t + 0.5f);
        v = v < 0 ? 0 : (v > 255 ? 255 : v);
        out |= (v << sh);
    }
    return (ImU32)out;
}
ImU32 RampColor(const GradStop* s, int n, float t) {
    if (t <= s[0].t) return s[0].c;
    if (t >= s[n-1].t) return s[n-1].c;
    for (int i = 1; i < n; ++i)
        if (t <= s[i].t) {
            float lt = (t - s[i-1].t) / (s[i].t - s[i-1].t);
            return LerpU32(s[i-1].c, s[i].c, lt);
        }
    return s[n-1].c;
}

// style: 0 Silver, 1 Gold, 2 White(flat), 3 Black(flat), 4 Black sheen,
//        5 White sheen, 6 Crimson sheen, 7 Blue sheen, 8 Green sheen
void DrawMetallicText(ImDrawList* dl, ImFont* f, ImVec2 pos, float size,
                      const std::string& text, int style, float outline_px) {
    if (!f || text.empty()) return;
    static const GradStop SIL[] = {
        {0.00f, IM_COL32(236,240,248,255)}, {0.35f, IM_COL32(255,255,255,255)},
        {0.55f, IM_COL32(220,226,236,255)}, {0.72f, IM_COL32(172,180,196,255)},
        {1.00f, IM_COL32(148,156,172,255)} };
    static const GradStop GLD[] = {
        {0.00f, IM_COL32(255,245,205,255)}, {0.35f, IM_COL32(255,232,140,255)},
        {0.55f, IM_COL32(238,196, 86,255)}, {0.74f, IM_COL32(198,148, 52,255)},
        {1.00f, IM_COL32(166,118, 40,255)} };
    static const GradStop BLK[] = {   // black with a steel sheen band
        {0.00f, IM_COL32( 78, 80, 90,255)}, {0.32f, IM_COL32(126,130,142,255)},
        {0.52f, IM_COL32( 46, 48, 54,255)}, {0.74f, IM_COL32( 22, 23, 27,255)},
        {1.00f, IM_COL32( 10, 10, 13,255)} };
    static const GradStop WHT[] = {   // pearl white
        {0.00f, IM_COL32(255,255,255,255)}, {0.35f, IM_COL32(255,255,255,255)},
        {0.55f, IM_COL32(234,236,242,255)}, {0.74f, IM_COL32(206,209,218,255)},
        {1.00f, IM_COL32(226,228,235,255)} };
    static const GradStop CRM[] = {   // crimson
        {0.00f, IM_COL32(244,128,116,255)}, {0.32f, IM_COL32(224, 64, 60,255)},
        {0.55f, IM_COL32(182, 32, 38,255)}, {0.74f, IM_COL32(134, 18, 26,255)},
        {1.00f, IM_COL32( 96, 12, 20,255)} };
    // Blue and green: the crimson ramp's shape (a bright head, a deep foot) in
    // their own hue, so the three sheens read as one family.
    static const GradStop BLU[] = {   // blue
        {0.00f, IM_COL32(150,196,255,255)}, {0.32f, IM_COL32( 70,132,236,255)},
        {0.55f, IM_COL32( 34, 82,190,255)}, {0.74f, IM_COL32( 20, 50,138,255)},
        {1.00f, IM_COL32( 12, 30, 96,255)} };
    static const GradStop GRN[] = {   // green
        {0.00f, IM_COL32(156,236,160,255)}, {0.32f, IM_COL32( 72,196, 92,255)},
        {0.55f, IM_COL32( 34,148, 58,255)}, {0.74f, IM_COL32( 20,104, 40,255)},
        {1.00f, IM_COL32( 12, 70, 28,255)} };
    // Soft edge colour per style (for the legibility outline).
    int er, eg, eb;
    switch (style) {
        case 1: er = 70; eg = 46; eb = 12; break;   // gold
        case 4: er =  0; eg =  0; eb =  0; break;   // black sheen
        case 5: er = 58; eg = 60; eb = 70; break;   // white sheen
        case 6: er = 50; eg = 10; eb = 14; break;   // crimson sheen
        case 7: er = 10; eg = 20; eb = 56; break;   // blue sheen
        case 8: er = 10; eg = 44; eb = 18; break;   // green sheen
        default:er = 38; eg = 40; eb = 50; break;   // silver / white flat
    }

    // Soft outline for legibility on the name plate: a thin ring built from a few
    // low-alpha offset copies. Replaces the old full-opacity 8-way halo, which read
    // as a hard black border. Skipped for flat Black (sits fine on the plate).
    if (style != 3 && outline_px > 0.0f) {
        // Tight ring (offset ~0.45x) so the eight low-alpha copies hug the glyph
        // edge instead of spilling into the descender space. At the old 0.8x spread
        // the downward copies pooled beneath the flat serif bottoms and merged,
        // across the row of letters, into a faint horizontal shadow line — the
        // "artifacting" under the name. Hugging the edge keeps it reading as an
        // outline, not a drop shadow.
        float o = outline_px * 0.45f, d = o * 0.7f;
        const ImVec2 off[8] = {{-o,0},{o,0},{0,-o},{0,o},{-d,-d},{d,-d},{-d,d},{d,d}};
        ImU32 e = IM_COL32(er, eg, eb, 84);
        for (int i = 0; i < 8; ++i)
            dl->AddText(f, size, ImVec2(pos.x + off[i].x, pos.y + off[i].y), e, text.c_str());
    }
    // Flat styles: a single solid fill (no gradient, no streaks).
    if (style == 2) { dl->AddText(f, size, pos, IM_COL32(249,250,255,255), text.c_str()); return; }
    if (style == 3) { dl->AddText(f, size, pos, IM_COL32(20,18,22,255),    text.c_str()); return; }

    // Pick the metallic ramp.
    const GradStop* stops = SIL;
    switch (style) {
        case 1: stops = GLD; break;
        case 4: stops = BLK; break;
        case 5: stops = WHT; break;
        case 6: stops = CRM; break;
        case 7: stops = BLU; break;
        case 8: stops = GRN; break;
        default: stops = SIL; break;
    }

    // Vertical metallic gradient via PER-VERTEX colouring: draw the glyphs once in
    // white, then tint each generated vertex by its Y position. The GPU interpolates
    // smoothly across every glyph quad — no horizontal-strip clipping, so none of
    // the double-blended seams that produced the streaks, and no per-strip redraw.
    int v0 = dl->VtxBuffer.Size;
    dl->AddText(f, size, pos, IM_COL32_WHITE, text.c_str());
    int v1 = dl->VtxBuffer.Size;
    float top = pos.y + size * 0.12f, bot = pos.y + size * 0.90f;
    float inv = (bot > top) ? 1.0f / (bot - top) : 0.0f;
    for (int i = v0; i < v1; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        float tn = (v.pos.y - top) * inv;
        tn = tn < 0.0f ? 0.0f : (tn > 1.0f ? 1.0f : tn);
        v.col = RampColor(stops, 5, tn);
    }
}

// Resolve the dropdown choice + card type into a concrete style code.
int ResolveNameStyle() {
    if (st.name_style == 0) {       // Auto
        bool light = (st.cat != CAT_MONSTER) || (st.cat == CAT_MONSTER && st.frame == FRAME_XYZ);
        return light ? 0 /*Silver*/ : 3 /*Black*/;
    }
    // 1->0 Silver 2->1 Gold 3->2 White 4->3 Black 5->4 BlackSheen 6->5 WhiteSheen
    // 7->6 CrimsonSheen 8->7 BlueSheen 9->8 GreenSheen
    return st.name_style - 1;
}
// Styles that fill the glyphs with the chrome texture (Silver, Gold, and the
// tinted-sheen colours). White(2)/Black(3) are flat.
bool IsTexturedStyle(int s) { return s == 0 || s == 1 || (s >= 4 && s <= 8); }

// Spell/Trap type line: "[ Trap Card <icon> ]" — right-aligned, with the
// property icon composited inline. Returns nothing; draws into dl.
void DrawSpellTrapTypeLine(ImDrawList* dl, ImVec2 o, float card_w, float card_h, ImU32 col) {
    ImFont* f = OrUI(fType, fonts::Label);
    float size = card_w / 813.0f * 34.0f;
    float cy   = o.y + lay::ST_TYPE_Y * card_h;
    float xr   = o.x + lay::ST_TYPE_R * card_w;

    std::string pre  = std::string("[ ") + (st.cat == CAT_SPELL ? "Spell Card" : "Trap Card");
    std::string post = " ]";
    std::string icon = PropIconPath();
    float gap   = size * 0.22f;
    float iconS = size * 1.02f;

    float wpre  = f->CalcTextSizeA(size, FLT_MAX, 0.0f, pre.c_str()).x;
    float wpost = f->CalcTextSizeA(size, FLT_MAX, 0.0f, post.c_str()).x;
    float wicon = icon.empty() ? 0.0f : (gap + iconS + gap * 0.4f);
    float total = wpre + wicon + wpost;

    float x = xr - total;
    dl->AddText(f, size, ImVec2(x, cy - size * 0.5f), col, pre.c_str());
    x += wpre;
    if (!icon.empty()) {
        x += gap;
        int iw = 0, ih = 0;
        ImTextureID ic = textures::GetExternalCrisp(icon.c_str(), iconS, &iw, &ih);
        if (ic) dl->AddImage(ic, ImVec2(x, cy - iconS * 0.5f), ImVec2(x + iconS, cy + iconS * 0.5f));
        x += iconS + gap * 0.4f;
    }
    dl->AddText(f, size, ImVec2(x, cy - size * 0.5f), col, post.c_str());
}

// ───── Composite the card into a rect (preview + export share this) ──────────
void DrawCard(ImDrawList* dl, ImVec2 o, float card_w) {
    const float REFW = 813.0f, REFH = 1185.0f;
    float sc = card_w / REFW;
    float card_h = card_w * (REFH / REFW);
    auto X  = [&](float fx){ return o.x + fx * card_w; };
    auto Y  = [&](float fy){ return o.y + fy * card_h; };
    auto PX = [&](float ref){ return ref * sc; };

    bool isXyz = (st.cat == CAT_MONSTER && st.frame == FRAME_XYZ);
    bool isMon = (st.cat == CAT_MONSTER);
    bool nameWhite = isXyz || st.cat == CAT_SPELL || st.cat == CAT_TRAP;

    // The frame's art window is transparent, so the artwork composites through it.
    // Normally we draw the frame first, then the art on top (frame bevel over the art).
    // For the LINK frame the art must sit at the ABSOLUTE BOTTOM (below the frame) so
    // the frame's opaque arrow slots cover the art's edges — otherwise those edges peek
    // through the top template's transparent arrow holes.

    auto drawFrame = [&]() {
        int fw = 0, fh = 0;
        ImTextureID frame = HeldExternal(FramePath().c_str(),
                                         g_last_frame_drawn, sizeof(g_last_frame_drawn), card_h,
                                         &fw, &fh);
        if (frame) dl->AddImage(frame, o, ImVec2(o.x + card_w, o.y + card_h));
        else {
            dl->AddRectFilled(o, ImVec2(o.x + card_w, o.y + card_h),
                              theme::U32(theme::HEX_PANEL), PX(18));
            dl->AddRect(o, ImVec2(o.x + card_w, o.y + card_h),
                        theme::U32(theme::HEX_GOLD, 0.5f), PX(18), 0, PX(2));
        }
    };

    auto drawArt = [&]() {
        const ArtWin aw_ = ArtWindow();
        float al = aw_.l, at = aw_.t, ar = aw_.r, ab = aw_.b;
        ImVec2 amin(X(al), Y(at)), amax(X(ar), Y(ab));
        int aw = 0, ah = 0;
        ImTextureID art = (st.art_path[0]) ? textures::GetExternal(st.art_path, &aw, &ah) : (ImTextureID)0;
        // Hold the art back until the auto-crop has ruled on it. Without this the
        // frame that finishes the decode draws the WHOLE source — i.e. a full card
        // squashed into the art window — for one frame before the crop lands, and
        // that flash is exactly what the crop is there to prevent anyone seeing.
        if (g_autocrop_pending) art = (ImTextureID)0;
        if (art && aw > 0 && ah > 0) {
            // Drawn a little past the window, snapped outward to whole pixels,
            // so no sliver of the hole is left uncovered at any scale or
            // sub-pixel offset. The frame drawn next hides the overlap.
            const float ov = (sc > 1.0f) ? (sc + 1.0f) : 1.0f;
            ImVec2 cmin(std::floor(amin.x - ov), std::floor(amin.y - ov));
            ImVec2 cmax(std::ceil (amax.x + ov), std::ceil (amax.y + ov));
            dl->PushClipRect(cmin, cmax, true);
            {   // the copy for the height the whole picture is drawn at, cropped away or not
                const float bw = cmax.x - cmin.x, bh = cmax.y - cmin.y;
                const float whole = st.art_crop ? bh / std::max(0.02f, std::fabs(st.art_v1 - st.art_v0)) : ah * std::max(bw / aw, bh / ah);
                if (const ImTextureID own = textures::GetExternalCrisp(st.art_path, whole)) art = own;
            }
            if (st.art_crop) {
                dl->AddImage(art, cmin, cmax,
                             ImVec2(st.art_u0, st.art_v0), ImVec2(st.art_u1, st.art_v1));
            } else {
                float bw = cmax.x - cmin.x, bh = cmax.y - cmin.y;
                float s = std::max(bw / aw, bh / ah);
                float dw = aw * s, dh = ah * s;
                float ox = cmin.x + (bw - dw) * 0.5f, oy = cmin.y + (bh - dh) * 0.5f;
                dl->AddImage(art, ImVec2(ox, oy), ImVec2(ox + dw, oy + dh));
            }
            dl->PopClipRect();
        } else if (g_autocrop_pending && st.art_path[0]) {
            // Decoding. Deliberately blank — no placeholder either, because
            // "ART" appearing for two frames between the old art and the new one
            // is its own flicker.
        } else {
            // No art: fill the hole as the old baked-in window did.
            dl->AddRectFilled(ImVec2(std::floor(amin.x), std::floor(amin.y)),
                              ImVec2(std::ceil(amax.x), std::ceil(amax.y)), IM_COL32(255, 255, 255, 255));
            const char* ph = "ART";
            ImFont* fp = OrUI(fRules, fonts::Caption);
            float w = fp->CalcTextSizeA(PX(26), FLT_MAX, 0, ph).x;
            dl->AddText(fp, PX(26), ImVec2((amin.x + amax.x) * 0.5f - w * 0.5f,
                        (amin.y + amax.y) * 0.5f - PX(13)), IM_COL32(175,175,185,255), ph);
        }
    };

    drawArt();
    drawFrame();

    // Link arrows — SANDWICH the colored arrows between the two templates:
    //   bottom = link.png (this frame, drawn already, with black arrow slots)
    //   middle = colored-arrow overlay, revealed only in ACTIVE marker cells
    //   top    = link_top.png (same frame but with TRANSPARENT arrow holes)
    // The top template masks each colored fill to the exact hole and lays the arrow
    // borders back over it, so active arrows read as clean coloured arrows and inactive
    // ones stay black — all beneath the frame's own edges.
    if (isMon && st.frame == FRAME_LINK) {
        ImVec2 cardMin(X(0.0f), Y(0.0f)), cardMax(X(1.0f), Y(1.0f));
        int aw2 = 0, ah2 = 0;
        ImTextureID arrows = textures::GetExternalCrisp("assets/cardgen/link_arrows_color.png", card_h, &aw2, &ah2);
        if (arrows && aw2 > 0) {
            for (const auto& m : kLinkArrows) {
                if (!(st.link_markers & m.bit)) continue;
                dl->PushClipRect(ImVec2(X(m.cx - 0.12f), Y(m.cy - 0.12f)),
                                 ImVec2(X(m.cx + 0.12f), Y(m.cy + 0.12f)), true);
                dl->AddImage(arrows, cardMin, cardMax);
                dl->PopClipRect();
            }
        }
        int tw3 = 0, th3 = 0;
        ImTextureID topTmpl = textures::GetExternalCrisp("assets/cardgen/link_top.png", card_h, &tw3, &th3);
        if (topTmpl && tw3 > 0) dl->AddImage(topTmpl, cardMin, cardMax);
    }

    ImU32 inkType = isXyz ? IM_COL32(245,245,248,255) : IM_COL32(18,16,18,255);      // type line (Xyz band is black)
    ImU32 inkText = IM_COL32(18,16,18,255);                                           // effect/ATK-DEF (light box) — always dark

    // Name — metallic style (silver default for spell/trap/xyz; black for other
    // monsters; overridable via the Name Style dropdown).
    {
        std::string nm = st.name[0] ? st.name : "Card Name";
        ImFont* nf = OrUI(fName, fonts::Display);
        float maxw = X(lay::NAME_R) - X(lay::NAME_L);
        float nsize = PX(lay::NAME_MAX);
        float w = nf->CalcTextSizeA(nsize, FLT_MAX, 0.0f, nm.c_str()).x;
        if (w > maxw) nsize *= maxw / w;
        int style = ResolveNameStyle();
        ImVec2 pos(X(lay::NAME_L), Y(lay::NAME_CY) - nsize * 0.5f);

        if (IsTexturedStyle(style) && g_nameTexId && g_nameTexRefSize > 0.0f) {
            // (Currently inactive: the chrome texture is never baked — names render
            // through DrawMetallicText below. Kept consistent in case it's revived.)
            float scale = card_w / 813.0f;
            float ol = std::max(1.0f, nsize * 0.045f) * 0.8f, d = ol * 0.7f;
            const ImVec2 off[8] = {{-ol,0},{ol,0},{0,-ol},{0,ol},{-d,-d},{d,-d},{-d,d},{d,d}};
            int er, eg, eb;
            switch (style) {
                case 1: er = 70; eg = 46; eb = 12; break;  // gold
                case 4: er =  0; eg =  0; eb =  0; break;  // black sheen
                case 5: er = 58; eg = 60; eb = 70; break;  // white sheen
                case 6: er = 50; eg = 10; eb = 14; break;  // crimson sheen
                case 7: er = 10; eg = 20; eb = 56; break;  // blue sheen
                case 8: er = 10; eg = 44; eb = 18; break;  // green sheen
                default:er = 38; eg = 40; eb = 50; break;  // silver
            }
            ImU32 e = IM_COL32(er, eg, eb, 84);
            for (int i = 0; i < 8; ++i)
                dl->AddText(nf, nsize, ImVec2(pos.x + off[i].x, pos.y + off[i].y), e, nm.c_str());
            ImVec2 mn(pos.x - g_nameTexPad * scale, pos.y - g_nameTexPad * scale);
            ImVec2 mx(mn.x + g_nameTexW * scale, mn.y + g_nameTexH * scale);
            dl->AddImage((ImTextureID)(intptr_t)g_nameTexId, mn, mx);
        } else {
            DrawMetallicText(dl, nf, pos, nsize, nm, style, std::max(1.0f, nsize * 0.045f));
        }
    }

    {
        bool linkF = (st.cat == CAT_MONSTER && st.frame == FRAME_LINK);
        float side = card_w * (linkF ? lay::ORB_SIDE_LINK : lay::ORB_SIDE);
        float x1 = X(linkF ? lay::ORB_RIGHT_LINK : lay::ORB_RIGHT), x0 = x1 - side;
        float y0 = Y(linkF ? lay::ORB_TOP_LINK   : lay::ORB_TOP),   y1 = y0 + side;
        if (linkF && lay::ORB_SCALE_LINK != 1.0f) {
            // Scale around the orb's centre so shrinking it doesn't shift its position.
            float ocx = (x0 + x1) * 0.5f, ocy = (y0 + y1) * 0.5f;
            float h = side * 0.5f * lay::ORB_SCALE_LINK;
            x0 = ocx - h; x1 = ocx + h; y0 = ocy - h; y1 = ocy + h;
        } else if (IsBoxed()) {
            const float h = side * 0.5f * lay::ORB_SCALE_BOX;
            const float ocx = X(lay::ORB_RIGHT_BOX) - h, ocy = Y(lay::ORB_CY_BOX);
            x0 = ocx - h; x1 = ocx + h; y0 = ocy - h; y1 = ocy + h;
        } else if (st.cat == CAT_MONSTER && st.pendulum) {
            x1 = X(lay::ORB_RIGHT_PEND); x0 = x1 - side;
        }
        int ow=0, oh=0;
        ImTextureID orb = HeldExternal(AttrPath().c_str(),
                                       g_last_attr_drawn, sizeof(g_last_attr_drawn), y1 - y0,
                                       &ow, &oh);
        if (orb) dl->AddImage(orb, ImVec2(x0, y0), ImVec2(x1, y1));
    }

    if (isMon && st.frame != FRAME_LINK) {
        int n = std::min(std::max(st.level, 0), 12);
        const char* file = isXyz ? "assets/cardgen/pips/rank.png" : "assets/cardgen/pips/level.png";
        int pw=0, ph=0; ImTextureID pip = textures::GetExternalCrisp(file, card_w * lay::PIP_SIDE * lay::PIP_GROW, &pw, &ph);
        if (pip && n > 0) {
            float side = card_w * lay::PIP_SIDE;
            float gap  = side * 1.08f;
            float cy   = Y(lay::PIP_CY);
            // Each star drawn a little larger than the slot it is spaced by,
            // grown about its own centre: on a printed card the twelve all but
            // touch, and at side-to-side spacing ours left a clear gap between
            // every pair. Spacing, and so where the row starts and ends, is
            // unchanged.
            const float draw = side * lay::PIP_GROW;
            const float grow = (draw - side) * 0.5f;
            for (int i = 0; i < n; ++i) {
                float cx = isXyz ? (X(lay::PIP_L) + i * gap)
                                 : (X(lay::PIP_R) - i * gap - side);
                dl->AddImage(pip, ImVec2(cx - grow, cy - draw * 0.5f),
                                  ImVec2(cx + side + grow, cy + draw * 0.5f));
            }
        }
    }

    if (isMon) {
        DrawBracketLineFit(dl, OrUI(fType, fonts::Label), X(lay::TYPE_L), X(lay::TYPE_R),
                           Y(lay::TYPE_Y), TypeLine(), inkType, PX(lay::TYPE_MAX), 0.70f);
    } else {
        // Spell/Trap: "[ Spell/Trap Card <prop-icon> ]" above the art, right-aligned.
        DrawSpellTrapTypeLine(dl, o, card_w, card_h, inkText);
    }

    // Effect / rules text uses the upright Matrix-Book; Normal monsters use the
    // italic flavour serif. Tight line spacing like a printed card.
    ImFont* bodyFont = (isMon && st.frame == 0) ? OrUI(fFlavor, fonts::Serif)
                                                : OrUI(fRules, fonts::Serif);

    if (isMon && st.pendulum && st.frame != FRAME_LINK) {
        // The scales are drawn whether or not the Pendulum box has text yet —
        // they used to wait for the first letter of it, so a new Pendulum card
        // showed no numerals at all.
        if (st.pend_text[0])
            DrawFittedText(dl, OrUI(fRules, fonts::Serif),
                           ImVec2(X(lay::PEND_L), Y(lay::PEND_T)),
                           ImVec2(X(lay::PEND_R), Y(lay::PEND_B)),
                           st.pend_text, inkText, lay::PEND_TEXT_MAX, 10.0f, lay::CARD_LEAD, sc);
        ImFont* fa = OrUI(fName, fonts::Numeral);
        char b[8]; std::snprintf(b, sizeof(b), "%d", st.blue_scale);
        char r[8]; std::snprintf(r, sizeof(r), "%d", st.red_scale);
        // Centred under each scale gem (blue left, red right), dark ink as
        // printed. They used to start at the gems' own height and sat on them.
        const float nsz = PX(46);
        const float yy  = Y(0.6905f);
        const ImU32 ink = IM_COL32(20, 18, 22, 255);
        const float bw  = fa->CalcTextSizeA(nsz, FLT_MAX, 0, b).x;
        const float rw  = fa->CalcTextSizeA(nsz, FLT_MAX, 0, r).x;
        dl->AddText(fa, nsz, ImVec2(X(0.1035f) - bw * 0.5f, yy), ink, b);
        dl->AddText(fa, nsz, ImVec2(X(0.8965f) - rw * 0.5f, yy), ink, r);
    }

    if (IsBoxed()) {
        // Manifest / Ambush: the word under the Continuous icon is fixed by
        // the typing, and the box beside it takes the Spell / Trap text the
        // way a Pendulum box does (same height, same face and leading).
        ImFont* fl = OrUI(fType, fonts::Label);
        const char* word = st.mtype == 1 ? "Spell" : "Trap";
        const float lsz  = PX(lay::BOX_WORD_SIZE);
        float lw = fl->CalcTextSizeA(lsz, FLT_MAX, 0.0f, word).x;
        float ls = lsz;
        const float room = PX(lay::BOX_WORD_ROOM);
        if (lw > room) { ls *= room / lw; lw = room; }
        dl->AddText(fl, ls, ImVec2(X(lay::BOX_WORD_CX) - lw * 0.5f, Y(lay::BOX_WORD_CY) - ls * 0.5f),
                    inkText, word);
        if (st.pend_text[0])
            DrawFittedText(dl, OrUI(fRules, fonts::Serif),
                           ImVec2(X(lay::BOX_L), Y(lay::BOX_T)),
                           ImVec2(X(lay::BOX_R), Y(lay::BOX_B)),
                           st.pend_text, inkText, lay::PEND_TEXT_MAX, 10.0f, lay::CARD_LEAD, sc);
    }

    {
        float t = isMon ? lay::EFF_T_MON : lay::EFF_T_ST;
        float b = isMon ? lay::EFF_B_MON : lay::EFF_B_ST;
        // Generate small with normal leading, and let long effects scale all the
        // way down so they wrap inside the box instead of overflowing it.
        DrawFittedText(dl, bodyFont,
                       ImVec2(X(lay::EFF_L), Y(t)), ImVec2(X(lay::EFF_R), Y(b)),
                       st.desc[0] ? st.desc : "", inkText, lay::DESC_MAX, 9.0f, lay::CARD_LEAD, sc);
    }

    if (isMon) {
        ImFont* fa = OrUI(fName, fonts::Numeral);
        float asz = PX(lay::ATK_MAX);
        // Where the values stand: this frame's measured label baseline.
        const int   fi   = (st.frame >= 0 && st.frame < 9) ? st.frame : 1;
        const float base = Y((IsBoxed() ? lay::BOX_STAT_BASE
                            : WideArt() && st.frame != FRAME_LINK ? lay::STAT_BASE_PEND
                                                                  : lay::STAT_BASE[fi]) / 1185.0f);
        std::string atkv = st.atk_q ? "?" : std::to_string(st.atk);
        if (st.frame == FRAME_LINK) {
            // The Link template bakes "ATK/", "LINK-" and the divider, so we draw ONLY
            // the numbers, both standing on the labels' own baseline.
            const float lsz  = PX(lay::LINK_ATK_SIZE);
            const float aw   = fa->CalcTextSizeA(lsz, FLT_MAX, 0.0f, atkv.c_str()).x;
            dl->AddText(fa, lsz, ImVec2(X(lay::LINK_ATK_RIGHT) - aw, TopForBaseline(fa, lsz, base)),
                        inkText, atkv.c_str());

            // The rating, after the baked "LINK-", thickened to sit with that bold
            // lettering: the same glyph drawn around a small circle, which grows
            // every stroke evenly and keeps the stroke ends clean.
            const float nsz = PX(lay::LINK_RATING_SIZE);
            const std::string lr = std::to_string(st.link_rating);
            const float nx = X(lay::LINK_RATING_X);
            const float r  = PX(lay::LINK_RATING_BOLD);
            const float ny = TopForBaseline(fa, nsz, base) - r;   // the thickening grows it down by r too
            constexpr int kTaps = 12;
            for (int i = 0; i < kTaps; ++i) {
                const float a = 6.2831853f * (float)i / (float)kTaps;
                dl->AddText(fa, nsz, ImVec2(nx + r * std::cos(a), ny + r * std::sin(a)), inkText, lr.c_str());
            }
            dl->AddText(fa, nsz, ImVec2(nx, ny), inkText, lr.c_str());
        } else {
            // The monster frames carry baked "ATK/" "DEF/" labels + divider — so we
            // render ONLY the numbers, right-aligned to sit after each baked label.
            const float top = TopForBaseline(fa, asz, base);
            const float sx  = WideArt() ? lay::STAT_SHIFT_PEND : 0.0f;
            std::string defv = st.def_q ? "?" : std::to_string(st.def);
            for (int k = 0; k < 2; ++k) {
                const std::string& v = k ? defv : atkv;
                const float w = fa->CalcTextSizeA(asz, FLT_MAX, 0.0f, v.c_str()).x;
                dl->AddText(fa, asz, ImVec2(X((k ? lay::DEF_RIGHT : lay::ATK_RIGHT) + sx) - w, top), inkText, v.c_str());
            }
        }
    }

    {
        // name.ttf for lining figures (small.ttf carries oldstyle ones). The id code
        // (bottom-left) and set code (bottom-right) now share ONE centre line and ONE
        // size so they sit perfectly even: the set code is bumped 10% (17 -> 18.7) and
        // the id code matches that size. DrawLineRight tops its text at cy - sz/2, so
        // the id code is anchored the same way to land on the identical baseline.
        ImFont* fs  = OrUI(fName, fonts::Caption);
        ImU32   bc  = nameWhite ? IM_COL32(235,235,235,255) : IM_COL32(20,20,20,255);
        const float drop = IsBoxed() ? lay::BOT_DROP_BOX
                         : (st.cat == CAT_MONSTER && st.pendulum) ? lay::BOT_DROP_PEND : 0.0f;
        float   bcy = Y(lay::BOT_Y + drop) + PX(4);     // shared horizontal line
        float   bsz = PX(18.7f);                 // set code +10%; id code matches
        char pc[16]; std::snprintf(pc, sizeof(pc), "%08d", st.passcode);
        dl->AddText(fs, bsz, ImVec2(X(0.075f), bcy - bsz * 0.5f), bc, pc);
        if (st.setname[0])
            DrawLineRight(dl, fs, X(0.905f), bcy, st.setname, bc, bsz);
    }
}

} // anonymous namespace

// ═════════════════════════════════════════════════════════════════════════════
// 6.  Save to a real EdoPro-schema .cdb  +  copy artwork  +  PNG export.
// ═════════════════════════════════════════════════════════════════════════════
namespace {

// Renders the fully-composed card (frame + art + name + text + stats) to a PNG.
// Defined later in this file; forward-declared so SaveToCdb can write the in-duel
// picture (Expansions/pics/<id>.png), which the duel shows as the entire card face.
bool ExportPng(const std::string& path, std::string& err);

// EdoPro card-database schema (shared by Create + Save).
const char* kCdbSchema =
    "CREATE TABLE IF NOT EXISTS datas(id INTEGER PRIMARY KEY,ot INTEGER,alias INTEGER,"
    "setcode INTEGER,type INTEGER,atk INTEGER,def INTEGER,level INTEGER,race INTEGER,"
    "attribute INTEGER,category INTEGER);"
    "CREATE TABLE IF NOT EXISTS texts(id INTEGER PRIMARY KEY,name TEXT,desc TEXT,"
    "str1 TEXT,str2 TEXT,str3 TEXT,str4 TEXT,str5 TEXT,str6 TEXT,str7 TEXT,str8 TEXT,"
    "str9 TEXT,str10 TEXT,str11 TEXT,str12 TEXT,str13 TEXT,str14 TEXT,str15 TEXT,str16 TEXT);";

std::string g_save_note;   // setcode / unresolved-archetype feedback for the status line

std::string TrimStr(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string LowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c){ return (char)std::tolower(c); });
    return s;
}

// The target's name as the picker shows it: its path under Expansions/, with
// forward slashes and no ".cdb" ("kaidan-cdb", "My Set/monsters"), or under
// the downloaded repositories, starting "repositories/" ("repositories/
// aimerscustoms/Daedra"). Blank or anything that tries to climb out means
// kaidan-cdb.
std::string CdbRel(const char* name) {
    std::string r = TrimStr(name ? name : "");
    std::replace(r.begin(), r.end(), '\\', '/');
    if (r.size() > 4 && LowerStr(r.substr(r.size() - 4)) == ".cdb") r.resize(r.size() - 4);
    while (!r.empty() && r.front() == '/') r.erase(r.begin());
    if (r.empty() || r.find("..") != std::string::npos || r.find(':') != std::string::npos)
        r = "kaidan-cdb";
    return r;
}

constexpr const char* kRepoPrefix = "repositories/";
bool IsRepoCdb(const std::string& rel) {
    return LowerStr(rel).rfind(kRepoPrefix, 0) == 0;
}

// Resolve the active target .cdb path (blank name => kaidan-cdb).
std::string CdbPath() {
    const std::string rel = CdbRel(st.cdb_name);
    if (IsRepoCdb(rel)) return fs::path(rel + ".cdb").string();   // beside the game, like the sync
    return (fs::path(card_db::ExpansionsDir()) / fs::path(rel + ".cdb")).string();
}

// Every .cdb under Expansions/, subfolders included, then every one in the
// downloaded repositories, by CdbRel name. kaidan-cdb is always first and
// always offered — saving to it creates it — and nothing is listed that is
// not a real file.
void CollectCdbs(const fs::path& root, const std::string& prefix, std::vector<std::string>& out) {
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return;
    std::vector<std::string> found;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec) || LowerStr(it->path().extension().string()) != ".cdb") continue;
        // The highlight overlay is a text table, not a card database.
        if (LowerStr(it->path().filename().string()) == "kaidan-text-highlight.cdb") continue;
        std::string rel = fs::relative(it->path(), root, ec).generic_string();
        if (ec || rel.empty()) { ec.clear(); continue; }
        rel = CdbRel((prefix + rel).c_str());
        if (rel != "kaidan-cdb") found.push_back(rel);
    }
    std::sort(found.begin(), found.end(), [](const std::string& a, const std::string& b) {
        return LowerStr(a) < LowerStr(b);
    });
    out.insert(out.end(), found.begin(), found.end());
}
std::vector<std::string> ListCdbs() {
    std::vector<std::string> out;
    out.push_back("kaidan-cdb");
    CollectCdbs(card_db::ExpansionsDir(), "", out);
    CollectCdbs("repositories", kRepoPrefix, out);
    return out;
}
std::vector<std::string> g_cdb_list;      // ListCdbs(), refreshed once a second
double                   g_cdb_list_t = -10.0;   // ...or at once after a Create

// Create (or ensure) an empty EdoPro-schema .cdb at path.
bool CreateCdb(const std::string& path, std::string& err) {
    fs::create_directories(card_db::ExpansionsDir());
    sqlite3* db = nullptr;
    if (sqlite3_open(path.c_str(), &db) != SQLITE_OK) {
        err = "cannot open " + path; if (db) sqlite3_close(db); return false;
    }
    char* serr = nullptr;
    if (sqlite3_exec(db, kCdbSchema, nullptr, nullptr, &serr) != SQLITE_OK) {
        err = serr ? serr : "schema error"; sqlite3_free(serr); sqlite3_close(db); return false;
    }
    sqlite3_close(db);
    return true;
}

// Parse every "!setname 0xHEX Name" entry from a top-level strings.conf and any
// .conf in Expansions/ into a name->hex map (names lower-cased, hex masked 16-bit).
std::map<std::string, uint64_t> LoadSetnames() {
    std::map<std::string, uint64_t> m;
    auto parse = [&](const fs::path& p) {
        std::ifstream f(p);
        if (!f) return;
        std::string line;
        while (std::getline(f, line)) {
            size_t a = line.find("!setname");
            if (a == std::string::npos) continue;
            std::istringstream iss(line.substr(a + 8));
            std::string hexs; iss >> hexs;
            if (hexs.size() < 3 || hexs[0] != '0' || (hexs[1] != 'x' && hexs[1] != 'X')) continue;
            uint64_t hex = std::strtoull(hexs.c_str() + 2, nullptr, 16);
            std::string rest = TrimStr(line.substr(line.find(hexs) + hexs.size()));
            if (rest.empty()) continue;
            m[LowerStr(rest)] = hex & 0xFFFFu;
        }
    };
    std::error_code ec;
    if (fs::exists("strings.conf", ec)) parse("strings.conf");
    if (fs::exists(card_db::ExpansionsDir(), ec))
        for (auto& e : fs::directory_iterator(card_db::ExpansionsDir(), ec))
            if (e.path().extension() == ".conf") parse(e.path());
    return m;
}

// Pack the card's archetypes into a 64-bit setcode (up to 4 x 16-bit). Each
// comma-separated token may be a literal hex code (e.g. 0x10c) OR an archetype
// name resolved against the project's strings. Hex tokens never need the strings;
// names that aren't found are collected for user feedback.
uint64_t ResolveSetcode(const std::string& archetypes, std::vector<std::string>& unresolved) {
    std::map<std::string, uint64_t> names;
    bool names_loaded = false;
    uint64_t setcode = 0; int slot = 0;
    std::stringstream ss(archetypes); std::string tok;
    while (std::getline(ss, tok, ',') && slot < 4) {
        tok = TrimStr(tok);
        if (tok.empty()) continue;
        // Literal hex code? (0x.. with only hex digits after)
        if (tok.size() > 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X')) {
            char* endp = nullptr;
            uint64_t v = std::strtoull(tok.c_str() + 2, &endp, 16);
            if (endp && *endp == '\0') {
                setcode |= (v & 0xFFFFull) << (16 * slot); ++slot; continue;
            }
        }
        // Otherwise resolve by name from the strings (loaded lazily, once).
        if (!names_loaded) { names = LoadSetnames(); names_loaded = true; }
        auto it = names.find(LowerStr(tok));
        if (it != names.end()) { setcode |= (it->second & 0xFFFFull) << (16 * slot); ++slot; }
        else unresolved.push_back(tok);
    }
    return setcode;
}

// ── Remember the last-used batch across sessions (.cdb + set + archetypes) ────
// Resolved lazily: ExpansionsDir() must not run before main().
static std::string EditorCfgPath() {
    return (fs::path(card_db::ExpansionsDir()) / ".card_editor.cfg").string();
}

void SaveProjectCfg() {
    std::error_code ec; fs::create_directories(card_db::ExpansionsDir(), ec);
    std::ofstream f(EditorCfgPath().c_str(), std::ios::trunc);
    if (!f) return;
    f << "cdb="        << TrimStr(st.cdb_name) << "\n";
    f << "setname="    << st.setname           << "\n";
    f << "archetypes=" << st.archetypes        << "\n";
    f << "auto_open="  << (g_auto_open_script ? 1 : 0) << "\n";
    f << "export_w="   << g_export_w << "\n";
    f << "export_h="   << g_export_h << "\n";
    // Which section plates are folded shut, one bit each (see kFoldTitles).
    int folded = 0;
    for (int i = 0; i < 6; ++i) if (!g_sec_open[i]) folded |= (1 << i);
    f << "collapsed="  << folded << "\n";
}

void LoadProjectCfg() {
    std::ifstream f(EditorCfgPath().c_str());
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = TrimStr(line.substr(0, eq));
        std::string v = TrimStr(line.substr(eq + 1));
        // "cdb" is not restored: the editor always opens on kaidan-cdb, and
        // another database is picked from Target Database each time.
        if (k == "setname" && !v.empty()) std::snprintf(st.setname,     sizeof(st.setname),     "%s", v.c_str());
        else if (k == "archetypes")            std::snprintf(st.archetypes,  sizeof(st.archetypes),  "%s", v.c_str());
        else if (k == "auto_open")             g_auto_open_script = (v == "1" || v == "true");
        else if (k == "export_w")              { int n = std::atoi(v.c_str()); if (n >= 64 && n <= 4096) g_export_w = n; }
        else if (k == "export_h")              { int n = std::atoi(v.c_str()); if (n >= 64 && n <= 4096) g_export_h = n; }
        else if (k == "collapsed")             { int n = std::atoi(v.c_str());
                                                 for (int i = 0; i < 6; ++i) g_sec_open[i] = !(n & (1 << i)); }
    }
}

// Lua script path for a card id (EdoPro convention: expansions/script/c<id>.lua).
// Both folder names are DETECTED (card_db::ExpansionsDir / ScriptDirName), so this
// writes next to whatever layout is actually on disk instead of forcing one.
std::string ScriptPath(uint32_t id) {
    return (fs::path(card_db::ExpansionsDir()) / card_db::ScriptDirName()
        / ("c" + std::to_string(id) + ".lua")).string();
}

// ─────────────────────────────────────────────────────────────────────────────
// Script generation.
//
// Emits real, working Lua for the effects ticked in the SCRIPTING section. Effects
// are numbered in registration order (e1, e2, ...) and their count limits follow:
// the FIRST is SetCountLimit(1,id), then {id,1}, {id,2}, ... — so every effect on
// the card gets its own independent once-per-turn.
//
// How an effect is triggered depends on the card kind:
//   Spell/Trap → EFFECT_TYPE_ACTIVATE + EVENT_FREE_CHAIN  (it's the activation)
//   Monster    → EFFECT_TYPE_SINGLE+EFFECT_TYPE_TRIGGER_O on EVENT_SUMMON_SUCCESS
//                (+ SPSUMMON/FLIP clones) with EFFECT_FLAG_DELAY
//
// NEVER overwrites an existing file: a hand-edited script is worth far more than
// anything generated, so the options only apply to a card whose .lua doesn't exist
// yet. The SCRIPTING section says so.
// ─────────────────────────────────────────────────────────────────────────────
namespace {

// The count-limit argument for effect #n (0-based): id, {id,1}, {id,2}, ...
std::string CountLimitArg(int n) {
    if (n == 0) return "id";
    return "{id," + std::to_string(n) + "}";
}

// The archetype to filter on. Uses the FIRST entry of the Archetypes field, as a
// setname constant (SET_FOO) — matching how the hand-written scripts read. Empty
// when the card has no archetype, in which case the filters fall back to a name
// check the author can edit.
std::string FirstArchetypeConst() {
    std::string a(st.archetypes);
    size_t comma = a.find(',');
    if (comma != std::string::npos) a = a.substr(0, comma);
    // trim
    size_t b = a.find_first_not_of(" \t");
    if (b == std::string::npos) return "";
    size_t e = a.find_last_not_of(" \t");
    a = a.substr(b, e - b + 1);
    if (a.empty()) return "";
    std::string out = "SET_";
    for (char c : a) out += (char)std::toupper((unsigned char)c);
    return out;
}

// Registration block for one effect, shared by every generated effect.
// `cat` may be empty (no CATEGORY_ line).
void EmitEffectHead(std::ostream& f, int n, const char* comment,
                    const std::string& cat, const std::string& tgt,
                    const std::string& op, bool is_monster) {
    std::string e = "e" + std::to_string(n + 1);
    f << "\t--" << comment << "\n"
      << "\tlocal " << e << "=Effect.CreateEffect(c)\n"
      << "\t" << e << ":SetDescription(aux.Stringid(id," << n << "))\n";
    if (!cat.empty())
        f << "\t" << e << ":SetCategory(" << cat << ")\n";
    if (is_monster) {
        f << "\t" << e << ":SetType(EFFECT_TYPE_SINGLE+EFFECT_TYPE_TRIGGER_O)\n"
          << "\t" << e << ":SetCode(EVENT_SUMMON_SUCCESS)\n"
          << "\t" << e << ":SetProperty(EFFECT_FLAG_DELAY)\n";
    } else {
        f << "\t" << e << ":SetType(EFFECT_TYPE_ACTIVATE)\n"
          << "\t" << e << ":SetCode(EVENT_FREE_CHAIN)\n";
    }
    f << "\t" << e << ":SetCountLimit(1," << CountLimitArg(n) << ")\n"
      << "\t" << e << ":SetTarget(s." << tgt << ")\n"
      << "\t" << e << ":SetOperation(s." << op << ")\n"
      << "\tc:RegisterEffect(" << e << ")\n";
    if (is_monster) {
        // A monster's on-summon effect should fire for every kind of summon.
        std::string c2 = "e" + std::to_string(n + 1) + "b";
        std::string c3 = "e" + std::to_string(n + 1) + "c";
        f << "\tlocal " << c2 << "=" << e << ":Clone()\n"
          << "\t" << c2 << ":SetCode(EVENT_SPSUMMON_SUCCESS)\n"
          << "\tc:RegisterEffect(" << c2 << ")\n"
          << "\tlocal " << c3 << "=" << e << ":Clone()\n"
          << "\t" << c3 << ":SetCode(EVENT_FLIP_SUMMON_SUCCESS)\n"
          << "\tc:RegisterEffect(" << c3 << ")\n";
    }
}

} // namespace

bool GenerateScript(uint32_t id, const char* name, bool& created, std::string& path) {
    created = false;
    path = ScriptPath(id);
    std::error_code ec;
    if (fs::exists(path, ec)) return true;            // keep the existing script untouched
    fs::create_directories(fs::path(card_db::ExpansionsDir()) / card_db::ScriptDirName(), ec);
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;

    const bool is_monster = (st.cat == CAT_MONSTER);
    const std::string arch = FirstArchetypeConst();
    // The filter predicate. With an archetype we can write a real one; without, fall
    // back to something obviously-editable rather than silently matching everything.
    const std::string arch_test = arch.empty()
        ? "--[[TODO: your filter]] true"
        : ("c:IsSetCard(" + arch + ")");

    f << "--" << (name && name[0] ? name : "Custom Card") << "\n"
      << "--Generated by the Kaidan card editor. Edit freely: this file is only ever\n"
      << "--written once, and is never regenerated over your changes.\n"
      << "local s,id,o=GetID()\n";
    if (!arch.empty())
        f << "s.listed_series={" << arch << "}\n";
    f << "function s.initial_effect(c)\n";

    int n = 0;   // effect index → e(n+1) and the count-limit tag
    if (st.scr_search) {
        EmitEffectHead(f, n, "Add 1 card from the Deck to your hand",
                       "CATEGORY_TOHAND+CATEGORY_SEARCH", "thtg", "thop", is_monster);
        ++n;
    }
    if (st.scr_spsummon) {
        EmitEffectHead(f, n, "Special Summon 1 monster from the Deck",
                       "CATEGORY_SPECIAL_SUMMON", "sptg", "spop", is_monster);
        ++n;
    }
    f << "end\n";

    if (st.scr_search) {
        f << "\n"
          << "--Add to hand\n"
          << "function s.thfilter(c)\n"
          << "\treturn " << arch_test << " and c:IsAbleToHand()\n"
          << "end\n"
          << "function s.thtg(e,tp,eg,ep,ev,re,r,rp,chk)\n"
          << "\tif chk==0 then return Duel.IsExistingMatchingCard(s.thfilter,tp,LOCATION_DECK,0,1,nil) end\n"
          << "\tDuel.SetOperationInfo(0,CATEGORY_TOHAND,nil,1,tp,LOCATION_DECK)\n"
          << "end\n"
          << "function s.thop(e,tp,eg,ep,ev,re,r,rp)\n"
          << "\tDuel.Hint(HINT_SELECTMSG,tp,HINTMSG_ATOHAND)\n"
          << "\tlocal g=Duel.SelectMatchingCard(tp,s.thfilter,tp,LOCATION_DECK,0,1,1,nil)\n"
          << "\tif #g>0 then\n"
          << "\t\tDuel.SendtoHand(g,nil,REASON_EFFECT)\n"
          << "\t\tDuel.ConfirmCards(1-tp,g)\n"
          << "\tend\n"
          << "end\n";
    }
    if (st.scr_spsummon) {
        f << "\n"
          << "--Special Summon from the Deck\n"
          << "function s.spfilter(c,e,tp)\n"
          << "\treturn " << arch_test << " and c:IsMonster()\n"
          << "\t\tand c:IsCanBeSpecialSummoned(e,0,tp,false,false)\n"
          << "end\n"
          << "function s.sptg(e,tp,eg,ep,ev,re,r,rp,chk)\n"
          << "\tif chk==0 then return Duel.GetLocationCount(tp,LOCATION_MZONE)>0\n"
          << "\t\tand Duel.IsExistingMatchingCard(s.spfilter,tp,LOCATION_DECK,0,1,nil,e,tp) end\n"
          << "\tDuel.SetOperationInfo(0,CATEGORY_SPECIAL_SUMMON,nil,1,tp,LOCATION_DECK)\n"
          << "end\n"
          << "function s.spop(e,tp,eg,ep,ev,re,r,rp)\n"
          << "\tif Duel.GetLocationCount(tp,LOCATION_MZONE)<=0 then return end\n"
          << "\tDuel.Hint(HINT_SELECTMSG,tp,HINTMSG_SPSUMMON)\n"
          << "\tlocal g=Duel.SelectMatchingCard(tp,s.spfilter,tp,LOCATION_DECK,0,1,1,nil,e,tp)\n"
          << "\tif #g>0 then\n"
          << "\t\tDuel.SpecialSummon(g,0,tp,tp,false,false,POS_FACEUP)\n"
          << "\tend\n"
          << "end\n";
    }
    created = true;
    return true;
}

// Open a file with the OS default associated program (the user's Lua editor).
void OpenInEditor(const std::string& path) {
    // Straight to the OS (ShellExecute on Windows), not through a command
    // line: a path is never parsed as shell syntax.
    platform::OpenWithDefaultApp(path);
}

bool IsImagePath(const std::string& p) {
    std::string e = LowerStr(fs::path(p).extension().string());
    return e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" ||
           e == ".gif" || e == ".webp";
}

// Open a native "choose file" dialog for picking artwork. Returns false if the
// user cancels (or on platforms without the dialog).
bool BrowseForImageFile(std::string& out) {
#if defined(_WIN32)
    char file[1024] = { 0 };
    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    // OWNER: this must be our window, not null. With no owner the dialog is not
    // owned by (or modal to) the game, so Windows was free to render it BEHIND the
    // card editor, and the game kept pumping events underneath it — resizing while
    // it was open corrupted the UI. Owning it makes Windows keep the dialog above
    // us and DISABLE the owner for its lifetime, which fixes both at once.
    ofn.hwndOwner = nullptr;
    {
        SDL_Window* win = gfx::GetCurrentWindow();
        if (win) {
            SDL_SysWMinfo wmi;
            SDL_VERSION(&wmi.version);
            if (SDL_GetWindowWMInfo(win, &wmi) && wmi.subsystem == SDL_SYSWM_WINDOWS)
                ofn.hwndOwner = wmi.info.win.window;
        }
    }
    ofn.lpstrFilter = "Images\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp\0All Files\0*.*\0";
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = sizeof(file);
    ofn.lpstrTitle  = "Choose card artwork";
    // OFN_NOCHANGEDIR is essential: the dialog must NOT change our working
    // directory, or every relative asset path (frames, fonts, cdbs) would break.
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    bool got = (GetOpenFileNameA(&ofn) != 0);
    // The owner was disabled while the modal dialog ran, so it saw none of the
    // mouse/keyboard traffic. Drop anything the OS queued during that time —
    // otherwise the click that dismissed the dialog can land on the editor behind.
    SDL_PumpEvents();
    SDL_FlushEvent(SDL_MOUSEBUTTONDOWN);
    SDL_FlushEvent(SDL_MOUSEBUTTONUP);
    SDL_FlushEvent(SDL_WINDOWEVENT);
    if (got) { out = file; return true; }
    return false;
#else
    (void)out;
    return false;
#endif
}

bool SaveToCdb(std::string& err) {
    if (st.passcode <= 0) { err = "ID is required (set it at the top)."; return false; }
    if (!st.name[0])      { err = "Name is required.";                    return false; }
    fs::create_directories(card_db::ExpansionsDir());
    std::string cdb = CdbPath();

    sqlite3* db = nullptr;
    if (sqlite3_open(cdb.c_str(), &db) != SQLITE_OK) {
        err = "cannot open " + cdb;
        if (db) sqlite3_close(db);
        return false;
    }
    char* serr = nullptr;
    if (sqlite3_exec(db, kCdbSchema, nullptr, nullptr, &serr) != SQLITE_OK) {
        err = serr ? serr : "schema error"; sqlite3_free(serr); sqlite3_close(db); return false;
    }

    uint32_t id   = (uint32_t)st.passcode;
    uint32_t type = BuildType();
    uint32_t attr = BuildAttr();
    uint32_t race = BuildRace();
    int32_t  atk  = st.atk_q ? -2 : st.atk;
    bool     isLink = (st.cat == CAT_MONSTER && st.frame == FRAME_LINK);
    int32_t  def  = isLink ? st.link_markers : (st.def_q ? -2 : st.def);   // Link: def = marker bitmask
    int64_t  lvl  = BuildLevelPacked();

    // Archetypes -> packed setcode, resolved against the project's strings.
    std::vector<std::string> unresolved;
    uint64_t setcode = ResolveSetcode(st.archetypes, unresolved);
    {
        std::ostringstream note;
        if (setcode) { note << "setcode 0x" << std::hex << setcode; }
        if (!unresolved.empty()) {
            note << (setcode ? "; " : "") << "unresolved: ";
            for (size_t i = 0; i < unresolved.size(); ++i)
                note << (i ? ", " : "") << unresolved[i];
        }
        g_save_note = note.str();
    }

    bool ok = true;
    sqlite3_stmt* s = nullptr;
    const char* dsql = "REPLACE INTO datas(id,ot,alias,setcode,type,atk,def,level,race,attribute,category)"
                       " VALUES(?,?,?,?,?,?,?,?,?,?,?);";
    if (sqlite3_prepare_v2(db, dsql, -1, &s, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(s, 1, id);
        sqlite3_bind_int64(s, 2, 3);    // ot = OCG|TCG
        sqlite3_bind_int64(s, 3, 0);
        sqlite3_bind_int64(s, 4, (long long)setcode);
        sqlite3_bind_int64(s, 5, type);
        sqlite3_bind_int(  s, 6, atk);
        sqlite3_bind_int(  s, 7, def);
        sqlite3_bind_int64(s, 8, lvl);
        sqlite3_bind_int64(s, 9, race);
        sqlite3_bind_int64(s,10, attr);
        sqlite3_bind_int64(s,11, 0);
        ok = (sqlite3_step(s) == SQLITE_DONE);
        sqlite3_finalize(s);
    } else ok = false;

    if (ok) {
        std::string desc = st.desc;
        if (st.cat == CAT_MONSTER && st.pendulum && st.pend_text[0])
            desc = std::string("[ Pendulum Effect ]\n") + st.pend_text +
                   "\n----------------------------------------\n[ Monster Effect ]\n" + desc;
        else if (IsBoxed() && st.pend_text[0])     // same shape, its own heading
            desc = std::string(st.mtype == 1 ? "[ Spell Effect ]\n" : "[ Trap Effect ]\n") +
                   st.pend_text +
                   "\n----------------------------------------\n[ Monster Effect ]\n" + desc;
        // Written with \r\n, as official databases are: that is what marks a
        // break as one the author typed when the card is opened again.
        {
            std::string crlf;
            crlf.reserve(desc.size() + 16);
            for (char ch : desc) {
                if (ch == '\r') continue;
                if (ch == '\n') crlf += '\r';
                crlf += ch;
            }
            desc.swap(crlf);
        }
        // ygopro-core dislikes NULL/empty text columns — every string must hold at
        // least one character, so any empty value is written as a single space.
        auto NE = [](const char* v) -> const char* { return (v && v[0]) ? v : " "; };
        std::string nm = NE(st.name);
        std::string ds = desc.empty() ? " " : desc;
        const char* tsql =
            "REPLACE INTO texts(id,name,desc,str1,str2,str3,str4,str5,str6,str7,str8,"
            "str9,str10,str11,str12,str13,str14,str15,str16) "
            "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
        if (sqlite3_prepare_v2(db, tsql, -1, &s, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(s, 1, id);
            sqlite3_bind_text(s, 2, nm.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 3, ds.c_str(), -1, SQLITE_TRANSIENT);
            for (int i = 0; i < 16; ++i)
                sqlite3_bind_text(s, 4 + i, NE(st.strs[i]), -1, SQLITE_TRANSIENT);
            ok = (sqlite3_step(s) == SQLITE_DONE);
            sqlite3_finalize(s);
        } else ok = false;
    }

    sqlite3_close(db);
    if (!ok) { err = "write failed"; return false; }

    // Render the FULL, composed card to Expansions/pics/<id>.png. The duel shows
    // pics/<id> as the ENTIRE card face (one texture — it does not re-draw the frame,
    // name, effect text or stats), so the picture must be the finished card, not the
    // raw art. Copying only the artwork — or nothing, when no art was set — is exactly
    // why the in-duel card showed just the template. DrawCard already composites
    // st.art_path into the art window, so this single render captures everything.
    {
        fs::create_directories(fs::path(card_db::ExpansionsDir()) / "pics");
        std::string picpath = (fs::path(card_db::ExpansionsDir()) / "pics/").string() + std::to_string(id) + ".png";
        std::string perr;
        if (!ExportPng(picpath, perr)) {
            // FBO render unavailable → fall back to copying the raw artwork so at least
            // the illustration shows in-duel.
            if (st.art_path[0] && fs::exists(st.art_path)) {
                try {
                    std::string ext = fs::path(st.art_path).extension().string();
                    if (ext.empty()) ext = ".png";
                    fs::copy_file(st.art_path,
                                  (fs::path(card_db::ExpansionsDir()) / "pics/").string() + std::to_string(id) + ext,
                                  fs::copy_options::overwrite_existing);
                } catch (...) {}
            }
            g_save_note += (g_save_note.empty() ? "" : "; ");
            g_save_note += "pic render failed: " + perr;
        }
    }
    // Refresh the in-game art for this id (drop any stale cached texture so the
    // new pic shows without restarting), and remember this batch for next time.
    textures::Invalidate(id);
    SaveProjectCfg();

    // Persist the RAW artwork + its crop/adjust alongside the card, so reopening
    // it (Load by ID / Library) restores the TRUE source image framed exactly as
    // it was — instead of re-feeding the composed pics/<id> render as the "art".
    if (st.art_path[0] && fs::exists(st.art_path)) {
        try {
            fs::create_directories(fs::path(card_db::ExpansionsDir()) / "artwork");
            std::string ext = fs::path(st.art_path).extension().string();
            if (ext.empty()) ext = ".png";
            std::string dst = (fs::path(card_db::ExpansionsDir()) / "artwork/").string() + std::to_string(id) + ext;
            std::error_code ec;
            bool same = fs::exists(dst, ec) && fs::equivalent(st.art_path, dst, ec);
            if (!same) {
                // Drop any other-extension copy for this id so probing stays unambiguous.
                for (const char* e : { ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".webp" }) {
                    std::string other = (fs::path(card_db::ExpansionsDir()) / "artwork/").string() + std::to_string(id) + e;
                    if (other != dst) { std::error_code e2; fs::remove(other, e2); }
                }
                fs::copy_file(st.art_path, dst, fs::copy_options::overwrite_existing);
            }
        } catch (...) {}

        // Crop sidecar (UV region + flags). Written even on a self-copy so crop
        // tweaks on a reopened card are saved.
        std::ofstream cf((fs::path(card_db::ExpansionsDir()) / "artwork/").string() + std::to_string(id) + ".crop",
                         std::ios::out | std::ios::trunc);
        if (cf) {
            cf << "crop=" << (st.art_crop ? 1 : 0) << "\n"
               << "lock=" << (st.art_lock ? 1 : 0) << "\n"
               << "u0="   << st.art_u0 << "\n" << "v0=" << st.art_v0 << "\n"
               << "u1="   << st.art_u1 << "\n" << "v1=" << st.art_v1 << "\n";
        }
    }

    // The hand-typed type line parts, beside the art. Removed when both are empty
    // so a card that drops its custom race does not get it back on reload.
    {
        const std::string tp = TypingSidecar(id);
        std::error_code tec;
        if (st.cat == CAT_MONSTER && (st.race_custom[0] || st.type_custom[0])) {
            fs::create_directories(fs::path(tp).parent_path(), tec);
            std::ofstream tf(tp, std::ios::out | std::ios::trunc);
            if (tf) tf << "race=" << st.race_custom << "\n" << "type=" << st.type_custom << "\n";
            TypingCachePush("ce_cache_races", st.race_custom);
            TypingCachePush("ce_cache_types", st.type_custom);
        } else {
            fs::remove(tp, tec);
        }
    }

    // Generate the card's Lua script if one doesn't exist yet (never overwrite, so
    // re-exporting updated art/text preserves your scripting work).
    g_script_created = false;
    GenerateScript(id, st.name, g_script_created, g_script_path);
    return true;
}

// ── Load existing cards back out of the active .cdb (round-trip editing) ──────
std::vector<std::pair<uint32_t,std::string>> g_library;  // (id,name) in active cdb

// Last state of the .cdb the library was built from: path, size and write time.
// Used by PollLibraryFreshness to notice edits made outside this editor.
std::string  g_lib_path;
uint64_t     g_lib_size = 0;
int64_t      g_lib_mtime = 0;
double       g_lib_check_t = 0.0;

void RefreshLibrary() {
    g_library.clear();
    g_lib_type.clear();
    sqlite3* db = nullptr;
    if (sqlite3_open(CdbPath().c_str(), &db) != SQLITE_OK) { if (db) sqlite3_close(db); return; }
    sqlite3_stmt* s = nullptr;
    const char* q = "SELECT d.id, COALESCE(t.name,''), d.type FROM datas d "
                    "LEFT JOIN texts t ON d.id=t.id ORDER BY t.name;";
    if (sqlite3_prepare_v2(db, q, -1, &s, nullptr) == SQLITE_OK) {
        while (sqlite3_step(s) == SQLITE_ROW) {
            uint32_t cid = (uint32_t)sqlite3_column_int64(s, 0);
            const unsigned char* nm = sqlite3_column_text(s, 1);
            g_library.emplace_back(cid, nm ? std::string((const char*)nm) : std::string());
            g_lib_type[cid] = (uint32_t)sqlite3_column_int64(s, 2);
        }
        sqlite3_finalize(s);
    }
    sqlite3_close(db);

    // Remember what we just read, so the poll below can tell when it changes.
    std::error_code ec;
    g_lib_path  = CdbPath();
    g_lib_size  = (uint64_t)fs::file_size(g_lib_path, ec);
    if (ec) g_lib_size = 0;
    auto wt = fs::last_write_time(g_lib_path, ec);
    g_lib_mtime = ec ? 0 : (int64_t)wt.time_since_epoch().count();
}

// Reload the card list when the .cdb it came from has changed underneath us.
//
// Three things can change it: picking a different database (handled at the combo,
// which calls RefreshLibrary directly), saving a card from this editor (which
// also calls it), and the file being written by ANYTHING ELSE — a second copy of
// the editor, EdoPro, a text tool, or simply dropping a new .cdb in and pointing
// at it. Only the last needs polling.
//
// Once a second, and only three filesystem calls: a path compare, a size and a
// timestamp. Cheap enough to run from the frame loop, and far cheaper than
// re-opening SQLite to diff the contents.
void PollLibraryFreshness() {
    const double now = ImGui::GetTime();
    if (now - g_lib_check_t < 1.0) return;
    g_lib_check_t = now;

    const std::string path = CdbPath();
    std::error_code ec;
    uint64_t sz = (uint64_t)fs::file_size(path, ec);
    if (ec) sz = 0;
    auto wt = fs::last_write_time(path, ec);
    const int64_t mt = ec ? 0 : (int64_t)wt.time_since_epoch().count();

    if (path != g_lib_path || sz != g_lib_size || mt != g_lib_mtime)
        RefreshLibrary();
}

// Card text as read from a database, with only its REAL line breaks kept.
// "\r\n" is a typed break (official databases, and this editor since it stopped
// storing soft wraps). A lone "\n" is one too unless it was a soft wrap an older
// save of this editor wrote into the text — those are told apart the way the old
// re-flow told them apart (IsParagraphStart) and become spaces again.
std::string LoadedCardText(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    const bool has_crlf = in.find("\r\n") != std::string::npos;
    for (size_t i = 0; i < in.size(); ++i) {
        const char ch = in[i];
        if (ch == '\r') continue;
        if (ch == '\n') {
            const bool typed = has_crlf || (i > 0 && in[i - 1] == '\r') ||
                               IsParagraphStart(in.c_str(), (int)in.size(), (int)i + 1);
            if (!typed) { out += ' '; continue; }
        }
        out += ch;
    }
    return out;
}

bool LoadCardFromCdb(uint32_t id, std::string& err) {
    sqlite3* db = nullptr;
    if (sqlite3_open(CdbPath().c_str(), &db) != SQLITE_OK) {
        err = "cannot open " + CdbPath(); if (db) sqlite3_close(db); return false;
    }
    sqlite3_stmt* s = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT type,atk,def,level,race,attribute,setcode FROM datas WHERE id=?;",
                           -1, &s, nullptr) != SQLITE_OK) { err = "query failed"; sqlite3_close(db); return false; }
    sqlite3_bind_int64(s, 1, id);
    if (sqlite3_step(s) != SQLITE_ROW) { err = "id not in " + CdbPath(); sqlite3_finalize(s); sqlite3_close(db); return false; }
    uint32_t type = (uint32_t)sqlite3_column_int64(s, 0);
    int      atk  = sqlite3_column_int(s, 1);
    int      def  = sqlite3_column_int(s, 2);
    int64_t  level= sqlite3_column_int64(s, 3);
    uint32_t race = (uint32_t)sqlite3_column_int64(s, 4);
    uint32_t attr = (uint32_t)sqlite3_column_int64(s, 5);
    uint64_t setc = (uint64_t)sqlite3_column_int64(s, 6);
    sqlite3_finalize(s);

    ResetState();                  // keeps the batch cdb attached
    st.passcode = (int)id;

    if (type & TYPE_SPELL) {
        st.cat = CAT_SPELL;
        st.spell_prop = (type&TYPE_CONTINUOUS)?1 : (type&TYPE_EQUIP)?2 : (type&TYPE_FIELD)?3 :
                        (type&TYPE_QUICKPLAY)?4 : (type&TYPE_RITUAL)?5 : 0;
    } else if (type & TYPE_TRAP) {
        st.cat = CAT_TRAP;
        st.trap_prop = (type&TYPE_CONTINUOUS)?1 : (type&TYPE_COUNTER)?2 : 0;
    } else {
        st.cat = CAT_MONSTER;
        if      (type & TYPE_LINK)    st.frame = FRAME_LINK;
        else if (type & TYPE_XYZ)     st.frame = 5;
        else if (type & TYPE_SYNCHRO) st.frame = 4;
        else if (type & TYPE_FUSION)  st.frame = 3;
        else if (type & TYPE_RITUAL)  st.frame = 2;
        else if (type & TYPE_TOKEN)   st.frame = 6;
        else if (type & TYPE_NORMAL)  st.frame = 0;
        else                          st.frame = 1;
        st.pendulum  = (type & TYPE_PENDULUM) != 0;
        st.ab_effect = (type & TYPE_EFFECT) != 0;
        st.ab_tuner  = (type & TYPE_TUNER)  != 0;
        st.ab_flip   = (type & TYPE_FLIP)   != 0;
        st.ab_spirit = (type & TYPE_SPIRIT) != 0;
        st.ab_toon   = (type & TYPE_TOON)   != 0;
        st.ab_union  = (type & TYPE_UNION)  != 0;
        st.ab_gemini = (type & TYPE_GEMINI) != 0;
        st.ab_astral = (type & TYPE_ASTRAL) != 0;
        st.mtype     = (type & TYPE_MANIFEST) ? 1 : (type & TYPE_AMBUSH) ? 2 : 0;
        for (int i = 0; i < (int)(sizeof(kAttrMask)/sizeof(kAttrMask[0])); ++i)
            if (attr & kAttrMask[i]) { st.attribute = i; break; }
        for (int i = 1; i < card_db::kRaceCount; ++i)
            if (race == card_db::kRaceMasks[i]) { st.race = i; break; }
        st.atk_q = (atk == -2); st.atk = st.atk_q ? 0 : atk;
        if (st.frame == FRAME_LINK) {
            st.link_rating = (int)(level & 0xFF); st.def = 0; st.def_q = false;
            st.link_markers = (int)def;          // def holds the marker bitmask
        } else {
            st.def_q = (def == -2); st.def = st.def_q ? 0 : def;
            st.level = (int)(level & 0xFF);
            if (st.pendulum) { st.blue_scale = (int)((level>>24)&0xFF); st.red_scale = (int)((level>>16)&0xFF); }
        }
    }

    // setcode -> archetypes (reverse-resolve to names where the strings allow it).
    {
        std::map<std::string,uint64_t> names = LoadSetnames();
        std::map<uint64_t,std::string> rev;
        for (auto& kv : names) rev[kv.second] = kv.first;
        std::string arch;
        for (int slot = 0; slot < 4; ++slot) {
            uint64_t lane = (setc >> (16*slot)) & 0xFFFFull;
            if (!lane) continue;
            if (!arch.empty()) arch += ",";
            auto it = rev.find(lane);
            if (it != rev.end()) arch += it->second;
            else { char b[16]; std::snprintf(b,sizeof(b),"0x%llx",(unsigned long long)lane); arch += b; }
        }
        std::snprintf(st.archetypes, sizeof(st.archetypes), "%s", arch.c_str());
    }

    // texts: a lone space written on export reads back as empty.
    if (sqlite3_prepare_v2(db, "SELECT name,desc,str1,str2,str3,str4,str5,str6,str7,str8,"
                               "str9,str10,str11,str12,str13,str14,str15,str16 FROM texts WHERE id=?;",
                           -1, &s, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(s, 1, id);
        if (sqlite3_step(s) == SQLITE_ROW) {
            auto col = [&](int c)->std::string {
                const unsigned char* p = sqlite3_column_text(s, c);
                std::string v = p ? (const char*)p : "";
                if (v == " ") v.clear();
                return v;
            };
            std::snprintf(st.name, sizeof(st.name), "%s", col(0).c_str());
            std::string d = LoadedCardText(col(1));
            // A Pendulum card's database text carries both boxes; give each
            // its own field again.
            // Manifest / Ambush cards carry theirs under "[ Spell Effect ]" /
            // "[ Trap Effect ]" in the same shape.
            st.pend_text[0] = '\0';
            size_t ph = d.find("[ Pendulum Effect ]");
            size_t hl = 19;
            if (ph == std::string::npos) { ph = d.find("[ Spell Effect ]"); hl = 16; }
            if (ph == std::string::npos) { ph = d.find("[ Trap Effect ]");  hl = 15; }
            const size_t dv = d.find("\n----");
            if (ph != std::string::npos && dv != std::string::npos && dv > ph) {
                std::string pt = d.substr(ph + hl, dv - (ph + hl));
                while (!pt.empty() && (pt.front() == '\n' || pt.front() == ' ')) pt.erase(pt.begin());
                while (!pt.empty() && (pt.back() == '\n' || pt.back() == ' ')) pt.pop_back();
                std::snprintf(st.pend_text, sizeof(st.pend_text), "%s", pt.c_str());
                size_t rest = d.find('\n', dv + 1);
                d = (rest == std::string::npos) ? std::string() : d.substr(rest + 1);
                const char* kMon = "[ Monster Effect ]";
                if (d.rfind(kMon, 0) == 0) {
                    size_t nl2 = d.find('\n');
                    d = (nl2 == std::string::npos) ? std::string() : d.substr(nl2 + 1);
                }
                while (!d.empty() && d.front() == '\n') d.erase(d.begin());
            }
            std::snprintf(st.desc, sizeof(st.desc), "%s", d.c_str());
            for (int i = 0; i < 16; ++i)
                std::snprintf(st.strs[i], sizeof(st.strs[i]), "%s", col(2+i).c_str());
        }
        sqlite3_finalize(s);
    }
    sqlite3_close(db);

    // Point the preview at this card's RAW artwork (NOT the composed pics/<id>
    // render) and restore the saved crop/adjust, so it reopens framed exactly as
    // it was last saved.
    st.art_path[0] = '\0';
    st.art_crop = false;
    st.art_lock = true;
    st.art_u0 = st.art_v0 = 0.0f;
    st.art_u1 = st.art_v1 = 1.0f;
    {
        std::error_code ec;
        for (const char* ext : { ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".webp" }) {
            std::string p = (fs::path(card_db::ExpansionsDir()) / "artwork/").string() + std::to_string(id) + ext;
            if (fs::exists(p, ec)) {
                std::snprintf(st.art_path, sizeof(st.art_path), "%s", p.c_str());
                break;
            }
        }
        // Fall back to the card's PICTURE when there is no raw artwork for it.
        //
        // This used to be refused on purpose: pics/<id> is the composed card —
        // frame, name plate, text box and all — and feeding that back in as "art"
        // produced a card drawn inside a card. That was the right call when the
        // editor had no way to undo the composition. It now does: AutoCropFullCard
        // recognises a full-card image by its aspect and crops the illustration
        // back out at the known art-window fractions.
        //
        // Which makes this the difference between "only cards I made in this
        // program have art" and "every card in every .cdb has art". A card loaded
        // from someone else's database has no Expansions/artwork entry and never
        // will — its picture is all that exists.
        if (!st.art_path[0]) {
            std::string pic = textures::CardArtPath(id);
            if (!pic.empty()) {
                std::snprintf(st.art_path, sizeof(st.art_path), "%s", pic.c_str());
                g_autocrop_pending = true;   // crops it if it is a full card
                g_autocrop_since = ImGui::GetTime();
            }
        }

        // Restore the crop sidecar if present.
        std::ifstream cf((fs::path(card_db::ExpansionsDir()) / "artwork/").string() + std::to_string(id) + ".crop");
        if (cf) {
            std::string line;
            while (std::getline(cf, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string k = line.substr(0, eq), v = line.substr(eq + 1);
                if      (k == "crop") st.art_crop = (std::atoi(v.c_str()) != 0);
                else if (k == "lock") st.art_lock = (std::atoi(v.c_str()) != 0);
                else if (k == "u0")   st.art_u0 = (float)std::atof(v.c_str());
                else if (k == "v0")   st.art_v0 = (float)std::atof(v.c_str());
                else if (k == "u1")   st.art_u1 = (float)std::atof(v.c_str());
                else if (k == "v1")   st.art_v1 = (float)std::atof(v.c_str());
            }
        }
    }
    // Hand-typed type line parts, if this card has any.
    st.race_custom[0] = st.type_custom[0] = '\0';
    {
        std::ifstream tf(TypingSidecar(id));
        std::string line;
        while (tf && std::getline(tf, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("race=", 0) == 0)
                std::snprintf(st.race_custom, sizeof(st.race_custom), "%s", line.c_str() + 5);
            else if (line.rfind("type=", 0) == 0)
                std::snprintf(st.type_custom, sizeof(st.type_custom), "%s", line.c_str() + 5);
        }
    }
    textures::Invalidate(id);      // show this card's art in the preview
    // The loaded card may be a different frame, attribute and property to the one
    // on screen a moment ago; ask for its assets now rather than at draw time.
    PrewarmAssets();
    return true;
}

// ── FBO entry points (loaded once; needed on Windows where GL defaults to 1.1) ─
#ifndef APIENTRY
#define APIENTRY
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
typedef void   (APIENTRY *KGenFB)(GLsizei, GLuint*);
typedef void   (APIENTRY *KBindFB)(GLenum, GLuint);
typedef void   (APIENTRY *KFBTex)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (APIENTRY *KChkFB)(GLenum);
typedef void   (APIENTRY *KDelFB)(GLsizei, const GLuint*);
KGenFB  p_GenFB  = nullptr;
KBindFB p_BindFB = nullptr;
KFBTex  p_FBTex  = nullptr;
KChkFB  p_ChkFB  = nullptr;
KDelFB  p_DelFB  = nullptr;
// The textures of every atlas this ImGui context draws with, the list
// ImGui::UpdateTexturesEndFrame would build, but current mid-frame.
void CurrentAtlasTextures(ImVector<ImTextureData*>& out) {
    out.resize(0);
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    if (!atlas) return;
    for (ImTextureData* tex : atlas->TexList) {
        tex->RefCount = (unsigned short)atlas->RefCount;
        out.push_back(tex);
    }
}
bool LoadFBO() {
    if (p_GenFB) return true;
    p_GenFB  = (KGenFB) gfx::GetProcAddress("glGenFramebuffers");
    p_BindFB = (KBindFB)gfx::GetProcAddress("glBindFramebuffer");
    p_FBTex  = (KFBTex) gfx::GetProcAddress("glFramebufferTexture2D");
    p_ChkFB  = (KChkFB) gfx::GetProcAddress("glCheckFramebufferStatus");
    p_DelFB  = (KDelFB) gfx::GetProcAddress("glDeleteFramebuffers");
    return p_GenFB && p_BindFB && p_FBTex && p_ChkFB && p_DelFB;
}

// Chrome texture pixels (RGB), loaded once from assets/cardgen/nametex/silver.png.
struct ChromePix { std::vector<unsigned char> rgb; int w = 0, h = 0; bool tried = false; };
ChromePix g_chrome;
void EnsureChrome() {
    if (g_chrome.tried) return;
    g_chrome.tried = true;
    SDL_Surface* s = IMG_Load("assets/cardgen/nametex/silver.png");
    if (!s) return;
    SDL_Surface* c = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_RGB24, 0);
    SDL_FreeSurface(s);
    if (!c) return;
    g_chrome.w = c->w; g_chrome.h = c->h;
    g_chrome.rgb.resize((size_t)c->w * c->h * 3);
    for (int y = 0; y < c->h; ++y)
        std::memcpy(g_chrome.rgb.data() + (size_t)y * c->w * 3,
                    (unsigned char*)c->pixels + (size_t)y * c->pitch, (size_t)c->w * 3);
    SDL_FreeSurface(c);
}

// Pre-render the name's glyph mask, composite it with the chrome (silver) or a
// gold-tinted chrome luminance (gold), and cache the result as a GL texture.
// style: 0 Silver, 1 Gold. No-op (leaves g_nameTexId) when nothing changed.
void BuildMetallicNameTexture(const std::string& text, int style, float refSize) {
    if (refSize < 1.0f || text.empty()) return;
    char key[320];
    std::snprintf(key, sizeof(key), "%d|%.1f|%s", style, refSize, text.c_str());
    if (g_nameTexId && g_nameTexKey == key) return;
    if (!LoadFBO()) return;
    EnsureChrome();
    if (g_chrome.rgb.empty()) return;

    ImFont* nf = OrUI(fName, fonts::Display);
    if (!nf) return;
    float pad = std::max(2.0f, refSize * 0.10f);
    float tw  = nf->CalcTextSizeA(refSize, FLT_MAX, 0.0f, text.c_str()).x;
    int W = (int)std::ceil(tw + pad * 2.0f);
    int H = (int)std::ceil(refSize * 1.15f + pad * 2.0f);
    if (W < 4 || H < 4 || W > 2048 || H > 1024) return;

    // 1) Glyph mask: white text on transparent, rendered to an FBO.
    GLuint tex = 0, fbo = 0;
    gfx::glGenTextures(1, &tex);
    gfx::glBindTexture(GL_TEXTURE_2D, tex);
    gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    p_GenFB(1, &fbo);
    p_BindFB(GL_FRAMEBUFFER, fbo);
    p_FBTex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (p_ChkFB(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        p_BindFB(GL_FRAMEBUFFER, 0); p_DelFB(1, &fbo); gfx::glDeleteTextures(1, &tex); return;
    }
    ImDrawList dl(ImGui::GetDrawListSharedData());
    dl._ResetForNewFrame();          // REQUIRED before PushClipRect/AddText on a standalone list
    dl.Flags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedFill;
    dl.PushTextureID(ImGui::GetIO().Fonts->TexRef);  // 1.92: live atlas ref, not legacy TexID
    dl.PushClipRect(ImVec2(0, 0), ImVec2((float)W, (float)H), false);
    dl.AddText(nf, refSize, ImVec2(pad, pad), IM_COL32(255,255,255,255), text.c_str());
    dl.PopClipRect();
    dl.PopTextureID();
    ImDrawData dd; dd.Clear(); dd.Valid = true;
#if defined(IMGUI_VERSION_NUM) && IMGUI_VERSION_NUM >= 19000
    dd.AddDrawList(&dl);
#else
    static ImDrawList* lists[1]; lists[0] = &dl;
    dd.CmdLists = lists; dd.CmdListsCount = 1;
    dd.TotalVtxCount = dl.VtxBuffer.Size; dd.TotalIdxCount = dl.IdxBuffer.Size;
#endif
    dd.DisplayPos = ImVec2(0, 0); dd.DisplaySize = ImVec2((float)W, (float)H);
    dd.FramebufferScale = ImVec2(1, 1);
    // 1.92: apply pending font-atlas uploads. The atlas's OWN list, not
    // PlatformIO.Textures: that one is only rebuilt at the end of a frame, and
    // this draw lands mid-frame at a size the atlas may have just grown for,
    // so a texture created by that growth was missing from it, never made,
    // and every glyph drew from texture 0 (black boxes on OpenGL, nothing on
    // Direct3D).
    ImVector<ImTextureData*> export_textures;
    CurrentAtlasTextures(export_textures);
    dd.Textures = &export_textures;
    GLint vp[4]; gfx::glGetIntegerv(GL_VIEWPORT, vp);
    gfx::glViewport(0, 0, W, H); gfx::glClearColor(0, 0, 0, 0); gfx::glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(&dd);
    std::vector<unsigned char> mask((size_t)W * H * 4);
    gfx::glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, mask.data());
    p_BindFB(GL_FRAMEBUFFER, 0);
    gfx::glViewport(vp[0], vp[1], vp[2], vp[3]);
    p_DelFB(1, &fbo); gfx::glDeleteTextures(1, &tex);

    // 2) Composite chrome (or a tint of its luminance); alpha = glyph coverage.
    //    Silver(0) uses the chrome directly; the others map luminance through a
    //    {dark -> bright} ramp so the diagonal sheen is preserved in colour.
    struct Tint { int d[3], b[3]; };
    static const Tint T[9] = {
        {{0,0,0},{0,0,0}},                    // 0 silver (identity, unused)
        {{120,80,18},{255,242,175}},          // 1 gold
        {{0,0,0},{0,0,0}},                    // 2 white flat (not textured)
        {{0,0,0},{0,0,0}},                    // 3 black flat (not textured)
        {{6,6,8},{125,128,138}},              // 4 black sheen (near-black + steel sheen)
        {{198,200,208},{255,255,255}},        // 5 white sheen (pearl)
        {{60,8,14},{232,66,74}},              // 6 crimson sheen
        {{10,26,84},{120,176,255}},           // 7 blue sheen
        {{10,60,24},{126,226,132}},           // 8 green sheen
    };
    std::vector<unsigned char> out((size_t)W * H * 4);
    int mw = g_chrome.w, mh = g_chrome.h;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            size_t i = ((size_t)y * W + x) * 4;
            unsigned char cov = mask[i + 3];
            int sx = (int)((float)x / W * mw); if (sx < 0) sx = 0; if (sx >= mw) sx = mw - 1;
            int sy = (int)((float)y / H * mh); if (sy < 0) sy = 0; if (sy >= mh) sy = mh - 1;
            const unsigned char* m = &g_chrome.rgb[((size_t)sy * mw + sx) * 3];
            unsigned char r, g, b;
            if (style == 0) { r = m[0]; g = m[1]; b = m[2]; }   // silver = chrome as-is
            else {
                const Tint& t = T[(style >= 0 && style < 9) ? style : 0];
                float l = (m[0] + m[1] + m[2]) / 3.0f / 255.0f;
                r = (unsigned char)(t.d[0] + (t.b[0] - t.d[0]) * l);
                g = (unsigned char)(t.d[1] + (t.b[1] - t.d[1]) * l);
                b = (unsigned char)(t.d[2] + (t.b[2] - t.d[2]) * l);
            }
            out[i+0] = r; out[i+1] = g; out[i+2] = b; out[i+3] = cov;
        }

    // 3) Upload as the cached name texture.
    if (g_nameTexId) gfx::glDeleteTextures(1, &g_nameTexId);
    gfx::glGenTextures(1, &g_nameTexId);
    gfx::glBindTexture(GL_TEXTURE_2D, g_nameTexId);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    g_nameTexW = W; g_nameTexH = H; g_nameTexRefSize = refSize; g_nameTexPad = pad;
    g_nameTexKey = key;
}

// Build the metallic name texture for the current card (call before drawing).
void PrepareNameTexture() {
    // The off-screen chrome-texture build is disabled: the names are rendered with
    // the pure-ImGui gradient path in DrawMetallicText (no FBO, can't crash). The
    // builder below is kept for future use but is intentionally not called here.
    (void)&BuildMetallicNameTexture;
}

// Render the card into an off-screen FBO at the configured size and save as PNG.
bool ExportPng(const std::string& path, std::string& err) {
    const int W = g_export_w, H = g_export_h;
    const bool native = gfx::Native();   // Direct3D: drawn by gpu::RenderOffscreen
    if (!native && !LoadFBO()) { err = "framebuffer objects unavailable"; return false; }

    // Pre-warm the assets this card needs (they're cached from the live preview,
    // but force a load so the synchronous draw definitely has them).
    // ...Now, not "when convenient". A plain GetExternal can answer 0 because the
    // per-frame sync budget is spent or because a prewarm job is in flight for
    // this very path — both fine on screen, both fatal here: this renders ONCE,
    // into an FBO, and a 0 is a card exported with no frame base.
    // RAII, not a bare assignment: ExportPng has early returns below (an
    // incomplete framebuffer is one) and a flag left stuck true would disable the
    // live preview's hold-the-previous-image behaviour for the rest of the
    // session — a bug that would only ever show up as "the editor flickers again,
    // but only after a failed export".
    struct ExportFlag {
        ExportFlag()  { g_exporting = true;  }
        ~ExportFlag() { g_exporting = false; }
    } export_flag;

    textures::GetExternalNow(FramePath().c_str());
    textures::GetExternalNow(AttrPath().c_str());
    if (st.art_path[0]) textures::GetExternalNow(st.art_path);

    GLuint tex = 0, fbo = 0;
    if (!native) {
        gfx::glGenTextures(1, &tex);
        gfx::glBindTexture(GL_TEXTURE_2D, tex);
        gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        p_GenFB(1, &fbo);
        p_BindFB(GL_FRAMEBUFFER, fbo);
        p_FBTex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        if (p_ChkFB(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            p_BindFB(GL_FRAMEBUFFER, 0); p_DelFB(1, &fbo); gfx::glDeleteTextures(1, &tex);
            err = "incomplete framebuffer"; return false;
        }
    }

    // Build a one-off draw list containing the card, scaled to fit W×H (the card
    // keeps its 813:1185 aspect and is centered; default 560×816 fills exactly).
    float aspect = 1185.0f / 813.0f;
    float card_w = (float)W, card_h = card_w * aspect;
    if (card_h > (float)H) { card_h = (float)H; card_w = card_h / aspect; }
    float ox = ((float)W - card_w) * 0.5f, oy = ((float)H - card_h) * 0.5f;

    ImDrawList dl(ImGui::GetDrawListSharedData());
    dl._ResetForNewFrame();          // REQUIRED: init CmdBuffer/clip stack before use
    dl.Flags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedFill;
    dl.PushTextureID(ImGui::GetIO().Fonts->TexRef);  // 1.92: live atlas ref, not legacy TexID
    dl.PushClipRect(ImVec2(0, 0), ImVec2((float)W, (float)H), false);
    DrawCard(&dl, ImVec2(ox, oy), card_w);
    dl.PopClipRect();
    dl.PopTextureID();

    ImDrawData dd;
    dd.Clear();
    dd.Valid = true;
#if defined(IMGUI_VERSION_NUM) && IMGUI_VERSION_NUM >= 19000
    dd.AddDrawList(&dl);
#else
    static ImDrawList* lists[1];
    lists[0] = &dl;
    dd.CmdLists = lists;
    dd.CmdListsCount = 1;
    dd.TotalVtxCount = dl.VtxBuffer.Size;
    dd.TotalIdxCount = dl.IdxBuffer.Size;
#endif
    dd.DisplayPos = ImVec2(0, 0);
    dd.DisplaySize = ImVec2((float)W, (float)H);
    dd.FramebufferScale = ImVec2(1, 1);
    // 1.92: apply pending font-atlas uploads. The atlas's OWN list, not
    // PlatformIO.Textures: that one is only rebuilt at the end of a frame, and
    // this draw lands mid-frame at a size the atlas may have just grown for,
    // so a texture created by that growth was missing from it, never made,
    // and every glyph drew from texture 0 (black boxes on OpenGL, nothing on
    // Direct3D).
    ImVector<ImTextureData*> export_textures;
    CurrentAtlasTextures(export_textures);
    dd.Textures = &export_textures;

    std::vector<unsigned char> px((size_t)W * H * 4);
    if (native) {
        // Top row first already.
        if (!gpu::RenderOffscreen(&dd, W, H, px)) { err = "off-screen render failed"; return false; }
    } else {
        GLint prev_vp[4]; gfx::glGetIntegerv(GL_VIEWPORT, prev_vp);
        gfx::glViewport(0, 0, W, H);
        gfx::glClearColor(0, 0, 0, 0);
        gfx::glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(&dd);

        gfx::glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());

        p_BindFB(GL_FRAMEBUFFER, 0);
        gfx::glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
        p_DelFB(1, &fbo);
        gfx::glDeleteTextures(1, &tex);
    }

    // Into an SDL surface and save; OpenGL's rows come bottom-up, so flip those.
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ABGR8888);
    if (!surf) { err = "surface alloc failed"; return false; }
    for (int y = 0; y < H; ++y)
        std::memcpy((unsigned char*)surf->pixels + (size_t)y * surf->pitch,
                    px.data() + (size_t)(native ? y : H - 1 - y) * W * 4, (size_t)W * 4);
    int rc = IMG_SavePNG(surf, path.c_str());
    SDL_FreeSurface(surf);
    if (rc != 0) { err = "PNG write failed"; return false; }
    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
// 7.  Input form (left column). Kaidan-themed standard ImGui widgets.
// ═════════════════════════════════════════════════════════════════════════════
// A banded heading, the same one the Settings panel uses: a crimson wash with a
// gold hairline under it and an icon on the left. Gold text on black with a plain
// separator was correct for a form; it does not group anything, and this editor
// has eight sections that need to read as eight blocks rather than as one long
// column of fields.
//
// `icon` names a sprite under assets/ui/ and may be null — the band then starts
// with its title, which is what every section without a natural glyph does.
// ── Section band ─────────────────────────────────────────────────────────────
// The design-port band (round 198): an upright gold tick, the title in tracked
// Cinzel, an optional right-hand read-out, and a gold hairline under the lot.
// The same shape the Settings panel and every lobby screen wear.
//
// The `icon` parameter is gone with the crimson wash it used to sit in. It named
// a sprite drawn at about twelve points beside a word that already said the same
// thing — the same argument that retired the settings rail's icons.
// ── Section panels ───────────────────────────────────────────────────────────
// Every section of the form sits on its own faint plate, so the column reads as
// a stack of labelled groups instead of one unbroken run of fields. The plate is
// only known to be finished when the NEXT band starts (or the form ends), so its
// background is drawn then, on a lower draw channel, behind what was laid out.
bool  g_panel_open = false;
float g_panel_x0 = 0.0f, g_panel_y0 = 0.0f, g_panel_w = 0.0f;
void FormPanelEnd() {
    if (!g_in_form || !g_panel_open) return;
    g_panel_open = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float y1 = ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y + S(12);
    const ImVec2 a(g_panel_x0 - S(12), g_panel_y0);
    const ImVec2 b(g_panel_x0 + g_panel_w + S(12), y1);
    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 46), S(5));
    dl->AddRectFilledMultiColor(ImVec2(a.x + S(1), a.y + S(1)), ImVec2(b.x - S(1), a.y + S(34)),
                                theme::U32(theme::HEX_DP_GOLD, 0.055f), theme::U32(theme::HEX_DP_GOLD, 0.055f),
                                theme::U32(theme::HEX_DP_GOLD, 0.0f),  theme::U32(theme::HEX_DP_GOLD, 0.0f));
    dl->AddRect(a, b, theme::U32(theme::HEX_DP_GOLD, 0.16f), S(5), 0, S(1));
    dl->ChannelsSetCurrent(1);
    ImGui::Dummy(ImVec2(0, S(20)));      // bottom padding + the gap to the next plate
}

// Returns whether the section's BODY should be laid out this frame. Always true
// for a band that does not fold (anything outside the form, and the sub-sections
// inside Advanced); for the six listed in kFoldTitles it is the plate's open
// state, toggled by clicking the band.
//
// The fold is a plain skip, not a child window: the form paints through a draw
// list captured at the top of RenderForm and splits it into two channels, and a
// child would have its own list and its own clip. Skipping the body also shrinks
// the plate for free — FormPanelEnd measures it from wherever the cursor stopped.
//
// `alert` marks a section holding a required field that is still empty. While
// such a section is shut its title turns red, so folding a plate away cannot
// hide the reason Save is greyed out.
bool SectionBandCol(const char* title, const char* right, uint32_t right_hex,
                    bool alert = false) {
    if (g_in_form) {
        FormPanelEnd();
        g_secs_build.push_back(SecMark{ title, ImGui::GetCursorPosY() });
        g_panel_open = true;
        g_panel_x0 = ImGui::GetCursorScreenPos().x;
        g_panel_y0 = ImGui::GetCursorScreenPos().y;
        g_panel_w  = g_form_full > 0.0f ? g_form_full : ImGui::GetContentRegionAvail().x - S(14);
    }
    ImGui::Dummy(ImVec2(0, S(4)));
    const float bar_h = S(26);
    const ImVec2 p0   = ImGui::GetCursorScreenPos();
    const float  w    = (g_in_form && g_form_full > 0.0f) ? g_form_full : ImGui::GetContentRegionAvail().x;
    ImDrawList*  dl   = ImGui::GetWindowDrawList();
    ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();
    ImFont* fb = fonts::Body  ? fonts::Body  : ImGui::GetFont();

    // The band is the fold's handle. Submitted first, then the cursor is put
    // back, so the Dummy at the bottom still lays the band out exactly as it
    // did before sections could fold.
    const int fold = g_in_form ? FoldIndex(title) : -1;
    bool  open = true;
    float ft = 1.0f, hv = 0.0f;
    if (fold >= 0) {
        char bid[24]; std::snprintf(bid, sizeof(bid), "##ce_sec_%d", fold);
        ImGui::InvisibleButton(bid, ImVec2(w, bar_h));
        const bool hot = ImGui::IsItemHovered();
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            g_sec_open[fold] = !g_sec_open[fold];
            SaveProjectCfg();      // remembered across sessions, like the PNG size
        }
        hv   = ui::skin::Anim(ImGui::GetItemID(), hot);
        open = g_sec_open[fold];
        ft   = ui::skin::FoldT(bid, open);
        ImGui::SetCursorScreenPos(p0);
        if (hv > 0.0f)
            dl->AddRectFilled(ImVec2(p0.x - S(6), p0.y), ImVec2(p0.x + w + S(6), p0.y + bar_h),
                              theme::U32(theme::HEX_DP_GOLD_HI, 0.06f * hv), S(3));
    }
    const bool  warn = alert && !open;
    const ImU32 tcol = warn
        ? theme::U32(theme::HEX_DP_DANGER, 1.0f)
        : ui::skin::LerpCol(theme::U32(theme::HEX_DP_GOLD, 1.0f),
                            theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), hv);

    const float tsz = S(13), rsz = S(12), mk = S(13);
    dl->AddRectFilled(ImVec2(p0.x, p0.y + (bar_h - mk) * 0.5f),
                      ImVec2(p0.x + S(3), p0.y + (bar_h + mk) * 0.5f),
                      tcol, S(1));
    ui::skin::TrackedText(dl, fh, tsz, ImVec2(p0.x + S(14), p0.y + (bar_h - tsz) * 0.5f),
                          tcol, title, S(3.1f));
    // A folding band keeps its right end for the chevron; the read-out moves in.
    const float rpad = (fold >= 0) ? S(22) : 0.0f;
    if (right && *right) {
        const float rw = ui::skin::TrackedTextWidth(fb, rsz, right, S(1.2f));
        ui::skin::TrackedText(dl, fb, rsz,
                              ImVec2(p0.x + w - rpad - rw, p0.y + (bar_h - rsz) * 0.5f),
                              theme::U32(right_hex, 1.0f), right, S(1.2f));
    }
    if (fold >= 0)
        ui::skin::FoldChevron(dl, ImVec2(p0.x + w - S(8), p0.y + bar_h * 0.5f), S(9),
                              ui::skin::LerpCol(theme::U32(theme::HEX_DP_GOLD, 0.80f),
                                                theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), hv),
                              ft);
    // The hairline separates the band from its fields; a shut plate has none,
    // and its own rim is already the edge.
    if (ft > 0.0f)
        dl->AddLine(ImVec2(p0.x, p0.y + bar_h), ImVec2(p0.x + w, p0.y + bar_h),
                    theme::U32(theme::HEX_DP_GOLD, 0.25f * ft), S(1));
    ImGui::Dummy(ImVec2(w, bar_h + S(8)));
    return open;
}

bool SectionBand(const char* title, const char* right = nullptr, bool alert = false) {
    return SectionBandCol(title, right, theme::HEX_DP_DIM, alert);
}

// Kept as a one-word alias so the form reads as prose rather than as calls.
void SectionHeader(const char* label) { SectionBand(label); }

void RenderForm() {
    // ── The design-port form (round 198) ─────────────────────────────────────
    //
    // Same fields, same behaviour, same state — a different vocabulary. Every
    // control here is now drawn rather than loaded: skin::DpTextField,
    // DpCombo, DpSeg, DpChip, DpButton and skin::Stepper, the set every other
    // screen in the game wears since the design port began.
    //
    // The CARD ITSELF is untouched. DrawCard still composites the genuine frame
    // bases, attribute orbs, pips and card fonts out of assets/cardgen/ — Aimer:
    // "dont change the card frame stuff though, it was just a mockup. we want to
    // use the frames we had before." Only the form around it changed.
    ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(14.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,   ImVec2(S(8), S(6)));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,  ImVec2(S(6), S(3)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, S(3));
    ImGui::PushStyleColor(ImGuiCol_FrameBg,        theme::Col(theme::HEX_DP_FIELD, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, theme::Col(theme::HEX_DP_FIELD, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive,  theme::Col(theme::HEX_DP_FIELD, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_CheckMark,      theme::Col(theme::HEX_DP_GOLD_HI, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Header,         theme::Col(theme::HEX_DP_RED_T, 0.34f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered,  theme::Col(theme::HEX_DP_RED_T, 0.46f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,   theme::Col(theme::HEX_DP_RED_T, 0.58f));
    ImGui::PushStyleColor(ImGuiCol_Border,         theme::Col(theme::HEX_DP_GOLD, 0.25f));
    ImGui::PushStyleColor(ImGuiCol_Text,           theme::Col(theme::HEX_DP_INK, 1.0f));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* fb = fonts::Body ? fonts::Body : ImGui::GetFont();
    // Two draw channels: 1 = the form itself, 0 = the section plates behind it
    // (see FormPanelEnd). Merged at the bottom of this function.
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);

    // ── The form does not get wider than it can use ──────────────────────────
    //
    // On a 2000-point window the left column is 1400 points wide, and every
    // field simply took its share of that: an ATTACK box six hundred points long
    // for four digits. A form is a column of decisions, and past a certain width
    // more pixels only push a label further from its control.
    //
    // Capped and CENTRED, exactly as the updated mockup does it. The column
    // itself still takes the whole width — the divider and the scroll stay where
    // they are — only the fields inside it stop growing.
    // Side margins so each section's plate has room to wrap its fields.
    float full = ImGui::GetContentRegionAvail().x - S(28);
    float indent = S(14);
    if (full > S(1080)) { indent += (full - S(1080)) * 0.5f; full = S(1080); }
    g_form_full = full;
    if (indent > 0.0f) {
        ImGui::Indent(indent);
        ImGui::PushItemWidth(full);
    }
    const float g     = S(14);
    const float half  = (full - g) * 0.5f;
    const float third = (full - g * 2.0f) / 3.0f;
    const float fieldh = ui::skin::DpFieldH();
    const float lblsz  = S(12);

    // A labelled column: the caption above, the control under it, and the whole
    // group pinned to EXACTLY w.
    //
    // The label is PAINTED, never submitted. An ImGui group is as wide as its
    // widest item, and several of these captions change with the card type
    // ("Frame"/"Property", "Level"/"Rank") — so a submitted label made the
    // column's geometry depend on its own text, and the dropdowns visibly slid
    // sideways as you worked. That bug predates the design port and is not being
    // reintroduced with it.
    auto beginCol = [&](float w, const char* label, bool required = false,
                        const char* tip = nullptr) {
        ImGui::BeginGroup();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        char up[64]; ui::skin::UpperCaption(label, up, sizeof(up));
        const float tw = ui::skin::FitTextOneLine(dl, fb, lblsz, p,
                             theme::U32(theme::HEX_DP_MUTED, 1.0f), up,
                             w - (required ? S(10) : 0.0f));
        if (required)
            dl->AddText(fb, lblsz, ImVec2(p.x + tw + S(4), p.y),
                        theme::U32(theme::HEX_DP_DANGER, 1.0f), "*");
        // A caption that has something to explain wears a small ring-and-dot
        // mark; resting on the caption (or the mark) shows the explanation.
        if (tip) {
            // A dotted underline under the caption: the quiet, familiar mark
            // for "rest here for an explanation". (It was a ring-and-dot beside
            // the caption, which read as a radio button.)
            const bool over = ImGui::IsWindowHovered() &&
                ImGui::IsMouseHoveringRect(ImVec2(p.x, p.y - S(2)),
                                           ImVec2(p.x + tw + S(4), p.y + lblsz + S(5)));
            const ImU32 uc = theme::U32(over ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_MUTED,
                                        over ? 0.95f : 0.50f);
            const float uy = p.y + lblsz + S(2.5f);
            for (float ux = p.x; ux < p.x + tw - S(1); ux += S(4))
                dl->AddLine(ImVec2(ux, uy), ImVec2(ux + S(2), uy), uc, S(1));
            if (over) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(S(300));
                ImGui::TextUnformatted(tip);
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
        }
        ImGui::Dummy(ImVec2(w, lblsz + S(7)));
        ImGui::SetNextItemWidth(w);
    };

    // ═════════════════════════════════════════════════════════════════════════
    // Each foldable section's body sits in the `if` its band returns. The bodies
    // are NOT re-indented: they are long, and a whitespace-only diff across the
    // whole form would bury the one-line change that matters. The closing brace
    // of each is labelled instead.
    //
    // A shut IDENTITY with no name or passcode turns its title red (see `alert`).
    if (SectionBand("IDENTITY", nullptr, st.name[0] == '\0' || st.passcode <= 0)) {

    {
        beginCol(half, "Card Name", true,
                 "The name printed on the card and shown in the deck editor. Required.");
        // A red rim while it is empty, because it is the one field that has no
        // sensible default and a nameless card is the commonest save failure.
        // Drawn AFTER the well, over its gold hairline, at the same weight — one
        // rim, red instead of gold. It used to be a pushed ImGuiCol_Border, which
        // DpTextField silences internally, so the red never rendered at all
        // (round 210 audit).
        const bool name_ok = (st.name[0] != '\0');
        const ImVec2 nf_p = ImGui::GetCursorScreenPos();
        ui::skin::DpTextField("ce_name", st.name, sizeof(st.name), half, fieldh, 0,
                              "Untitled Card");
        if (!name_ok)
            ImGui::GetWindowDrawList()->AddRect(nf_p, ImVec2(nf_p.x + half, nf_p.y + fieldh),
                                                theme::U32(theme::HEX_DP_DANGER, 0.75f),
                                                S(3.0f), 0, S(1.0f));
        ImGui::EndGroup();
    }
    ImGui::SameLine(0, g);
    {
        const float rbw = S(84);
        beginCol(half, "Passcode", true,
                 "The card's unique ID number. Saving with a passcode that already "
                 "exists replaces that card (you will be asked first). Random rolls a new one.");
        char pc[16]; std::snprintf(pc, sizeof(pc), "%d", st.passcode);
        ImGui::SetNextItemWidth(half - rbw - S(8));
        ui::skin::DpTextField("ce_id", pc, sizeof(pc), half - rbw - S(8), fieldh,
                              ImGuiInputTextFlags_CharsDecimal);
        st.passcode = std::atoi(pc);
        ImGui::SameLine(0, S(8));
        if (ui::skin::DpButton("ce_rand", "Random", rbw, fieldh, false))
            st.passcode = (int)RandomPasscode();
        ImGui::EndGroup();
    }

    {
        beginCol(third, "Archetype", false,
                 "Which archetype(s) this card belongs to, separated by commas - "
                 "for example: Sylvestrie, Zefra. Effects that name an archetype look at this.");
        ui::skin::DpTextField("ce_arch", st.archetypes, sizeof(st.archetypes),
                              third, fieldh, 0, "Comma separated");
        ImGui::EndGroup();
    }
    ImGui::SameLine(0, g);
    {
        beginCol(third, "Name Style", false,
                 "The finish of the printed name. Auto picks the usual colour for the card's frame.");
        ui::skin::DpCombo("ce_nstyle", &st.name_style, kNameStyleItems, 10, third, fieldh);
        ImGui::EndGroup();
    }
    ImGui::SameLine(0, g);
    {
        // ONE control, not two. The form had a "Target Database" text box with a
        // USE button AND an "Existing Database" dropdown beside it — two ways to
        // say the same thing, and no way to tell from looking which one the save
        // would actually use. The dropdown is the answer for every day; creating
        // a new file is a once-per-project act and has moved to Advanced.
        beginCol(third, "Target Database", false,
                 "The .cdb file this card is saved into. The Library on the right lists "
                 "the cards already in it. Create a new one under Advanced. Databases "
                 "under repositories/ come from a downloaded repository: a save there "
                 "is replaced when that repository updates the same file.");
        // Listed from the disk (cached for a second — it walks every subfolder
        // of Expansions/). Only real files appear, plus kaidan-cdb, which a save
        // creates. A target whose file has gone falls back to kaidan-cdb rather
        // than being listed as a name with nothing behind it.
        if (ImGui::GetTime() - g_cdb_list_t > 1.0) { g_cdb_list = ListCdbs(); g_cdb_list_t = ImGui::GetTime(); }
        const std::vector<std::string>& cdbs = g_cdb_list;
        std::vector<const char*> items;
        int sel = -1;
        const std::string cur = CdbRel(st.cdb_name);
        for (size_t i = 0; i < cdbs.size(); ++i) {
            items.push_back(cdbs[i].c_str());
            if (cdbs[i] == cur) sel = (int)i;
        }
        if (sel < 0 && !cdbs.empty()) {
            std::snprintf(st.cdb_name, sizeof(st.cdb_name), "%s", "kaidan-cdb");
            sel = 0;
            RefreshLibrary();
        }
        if (items.empty()) {
            static const char* none[] = { "(none yet)" };
            int z = 0;
            ImGui::BeginDisabled();
            ui::skin::DpCombo("ce_cdbpick", &z, none, 1, third, fieldh);
            ImGui::EndDisabled();
        } else if (ui::skin::DpCombo("ce_cdbpick", &sel, items.data(),
                                     (int)items.size(), third, fieldh) &&
                   sel >= 0 && sel < (int)cdbs.size()) {
            std::snprintf(st.cdb_name, sizeof(st.cdb_name), "%s", cdbs[(size_t)sel].c_str());
            if (IsRepoCdb(cdbs[(size_t)sel]))
                ui::skin::Toast("Repository database: saves here are replaced when that repository updates it.");
            // Switching database switches the card list with it. Without this the
            // library kept showing the PREVIOUS file's cards until someone
            // happened to press Refresh — which looks like the file failed to load.
            RefreshLibrary();
        }
        ImGui::EndGroup();
    }

    }   // IDENTITY body

    // ═════════════════════════════════════════════════════════════════════════
    if (SectionBand("CARD TYPE")) {
    {
        const float labw = S(72);
        ImGui::Dummy(ImVec2(labw, fieldh));
        {
            const ImVec2 p = ImGui::GetItemRectMin();
            ui::skin::TrackedText(dl, fb, lblsz,
                                  ImVec2(p.x, p.y + (fieldh - lblsz) * 0.5f),
                                  theme::U32(theme::HEX_DP_MUTED, 1.0f), "KIND", S(2.1f));
        }
        ImGui::SameLine(0, S(12));
        int kind = st.cat;
        if (ui::skin::DpSeg("ce_kind", kKindItems, 3, &kind, fieldh, full - labw - S(12)))
            st.cat = kind;
    }
    {
        const float labw = S(72);
        ImGui::Dummy(ImVec2(labw, ui::skin::DpChipHeight()));
        {
            const ImVec2 p = ImGui::GetItemRectMin();
            const float ch = ui::skin::DpChipHeight();
            ui::skin::TrackedText(dl, fb, lblsz, ImVec2(p.x, p.y + (ch - lblsz) * 0.5f),
                                  theme::U32(theme::HEX_DP_MUTED, 1.0f),
                                  st.cat == CAT_MONSTER ? "FRAME" : "PROPERTY", S(2.1f));
        }
        // Chips rather than a dropdown for the monster frame: nine values that
        // the card's whole look hangs on, and a closed combo shows one of them.
        // Spell and Trap properties stay dropdowns — they are ordinary fields.
        if (st.cat == CAT_MONSTER) {
            const float chip_x0 = ImGui::GetItemRectMin().x + labw + S(12);
            const float wrap_r  = ImGui::GetItemRectMin().x + full;
            float cx = chip_x0, cy = ImGui::GetItemRectMin().y;
            for (int i = 0; i < 9; ++i) {
                const float cw = ui::skin::DpChipWidth(kFrameItems[i]);
                if (cx > chip_x0 && cx + cw > wrap_r) {
                    cx = chip_x0;
                    cy += ui::skin::DpChipHeight() + S(6);
                }
                ImGui::SetCursorScreenPos(ImVec2(cx, cy));
                char cid[24]; std::snprintf(cid, sizeof(cid), "fr%d", i);
                if (ui::skin::DpChip(cid, kFrameItems[i], st.frame == i)) st.frame = i;
                cx += cw + S(6);
            }
            ImGui::SetCursorScreenPos(ImVec2(chip_x0 - labw - S(12),
                                             cy + ui::skin::DpChipHeight() + S(6)));
        } else {
            ImGui::SameLine(0, S(12));
            float pw2 = full - labw - S(12);
            if (pw2 > S(200)) pw2 = S(200);
            if (pw2 < S(80))  pw2 = S(80);
            if (st.cat == CAT_SPELL)
                ui::skin::DpCombo("ce_sprop", &st.spell_prop, kSpellPropItems, 6,
                                  pw2, fieldh);
            else
                ui::skin::DpCombo("ce_tprop", &st.trap_prop, kTrapPropItems, 3,
                                  pw2, fieldh);
        }
    }
    }   // CARD TYPE body

    if (st.cat == CAT_MONSTER) {
        bool isLink = (st.frame == FRAME_LINK);
        if (isLink) st.pendulum = false;                 // Pendulum Links don't exist
        if (isLink) st.mtype = 0;                        // nor Manifest / Ambush ones
        // Nor do Flip Links: a Link monster can't be Set, so it can never be
        // flipped face-up. CLEAR the flag rather than only greying the box —
        // ticking Flip and THEN switching to Link would otherwise bake TYPE_FLIP
        // into the saved type, invisibly.
        if (isLink) st.ab_flip = false;

        if (SectionBand("MONSTER")) {

        {
            beginCol(third, "Attribute");
            ui::skin::DpCombo("ce_attr", &st.attribute, kAttrItems, 7, third, fieldh);
            ImGui::EndGroup();
        }
        ImGui::SameLine(0, g);
        {
            beginCol(third, isLink ? "Link Rating"
                                   : (st.frame == FRAME_XYZ ? "Rank" : "Level"));
            if (isLink) {
                ui::skin::Stepper("ce_lr", &st.link_rating, 1, 1, 8, third, false, nullptr, fieldh);
            } else {
                ui::skin::Stepper("ce_lvl", &st.level, 1, 0, 13, third, false, nullptr, fieldh);
            }
            ImGui::EndGroup();
        }
        ImGui::SameLine(0, g);
        {
            beginCol(third, "Type / Race");
            std::vector<const char*> items;
            for (int i = 1; i < card_db::kRaceCount; ++i) items.push_back(card_db::kRaceNames[i]);
            int sel = (st.race >= 1) ? st.race - 1 : 0;
            if (ui::skin::DpCombo("ce_race", &sel, items.data(), (int)items.size(),
                                  third, fieldh))
                st.race = sel + 1;
            ImGui::EndGroup();
        }

        // ── Abilities, as chips ───────────────────────────────────────────────
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ui::skin::TrackedText(dl, fb, lblsz, p,
                                  theme::U32(theme::HEX_DP_MUTED, 1.0f), "ABILITIES", S(2.1f));
            ImGui::Dummy(ImVec2(full, lblsz + S(7)));

            struct Ab { const char* name; bool* flag; bool link_ok; };
            // Manifest, Ambush and Pendulum are one choice of three (each puts
            // its own box where the others would), so their chips are read
            // back into st.mtype / st.pendulum after the loop.
            bool man = st.mtype == 1, amb = st.mtype == 2;
            const bool man0 = man, amb0 = amb, pend0 = st.pendulum;
            const Ab abs_[] = {
                { "Effect",   &st.ab_effect, true  }, { "Tuner",    &st.ab_tuner,  true  },
                { "Flip",     &st.ab_flip,   false }, { "Pendulum", &st.pendulum,  false },
                { "Spirit",   &st.ab_spirit, true  }, { "Toon",     &st.ab_toon,   true  },
                { "Union",    &st.ab_union,  true  }, { "Gemini",   &st.ab_gemini, true  },
                { "Astral",   &st.ab_astral, true  },
                { "Manifest", &man,          false }, { "Ambush",   &amb,          false },
            };
            const float x0 = ImGui::GetCursorScreenPos().x;
            float cx = x0, cy = ImGui::GetCursorScreenPos().y;
            for (const Ab& a : abs_) {
                const float cw = ui::skin::DpChipWidth(a.name);
                if (cx > x0 && cx + cw > x0 + full) {
                    cx = x0; cy += ui::skin::DpChipHeight() + S(6);
                }
                ImGui::SetCursorScreenPos(ImVec2(cx, cy));
                const bool off = isLink && !a.link_ok;
                if (off) ImGui::BeginDisabled();
                if (ui::skin::DpChip(a.name, a.name, *a.flag) && !off) *a.flag = !*a.flag;
                if (off) ImGui::EndDisabled();
                cx += cw + S(6);
            }
            if (man && !man0)               { st.mtype = 1; st.pendulum = false; }
            else if (amb && !amb0)          { st.mtype = 2; st.pendulum = false; }
            else if (st.pendulum && !pend0) { st.mtype = 0; }
            else if (!man && !amb)          { st.mtype = 0; }
            ImGui::SetCursorScreenPos(ImVec2(x0, cy + ui::skin::DpChipHeight() + S(10)));
        }

        // ── Custom typing ─────────────────────────────────────────────────────
        // A Type / Race or card type the lists do not have, typed once and then
        // offered as a chip every time after (see TypingCache).
        {
            const float chalf = (full - g) * 0.5f;
            auto custom_col = [&](const char* id, const char* label, const char* tip,
                                  const char* hint, char* buf, size_t cap,
                                  const char* key) {
                beginCol(chalf, label, false, tip);
                ui::skin::DpTextField(id, buf, cap, chalf, fieldh, 0, hint);
                if (ImGui::IsItemDeactivatedAfterEdit() && buf[0]) TypingCachePush(key, buf);
                const std::vector<std::string> list = TypingCache(key);
                if (!list.empty()) {
                    ImGui::Dummy(ImVec2(0, S(2)));
                    const float x0 = ImGui::GetCursorScreenPos().x;
                    float cx = x0, cy = ImGui::GetCursorScreenPos().y;
                    ImGui::PushID(id);
                    int shown = 0;
                    for (const std::string& v : list) {
                        if (shown >= 8) break;
                        const float cw = ui::skin::DpChipWidth(v.c_str());
                        if (cx > x0 && cx + cw > x0 + chalf) {
                            cx = x0; cy += ui::skin::DpChipHeight() + S(4);
                        }
                        ImGui::SetCursorScreenPos(ImVec2(cx, cy));
                        const bool on = (v == buf);
                        ImGui::PushID(shown);
                        if (ui::skin::DpChip(v.c_str(), v.c_str(), on)) {
                            if (on) buf[0] = '\0';
                            else    std::snprintf(buf, cap, "%s", v.c_str());
                        }
                        ImGui::PopID();
                        cx += cw + S(4);
                        ++shown;
                    }
                    ImGui::PopID();
                    ImGui::SetCursorScreenPos(ImVec2(x0, cy + ui::skin::DpChipHeight()));
                    ImGui::Dummy(ImVec2(chalf, S(2)));
                }
                ImGui::EndGroup();
            };
            custom_col("ce_race_c", "Custom Type / Race",
                       "Printed on the card in place of the Type / Race above. The rules still use the race picked above. Typed names are remembered.",
                       "e.g. Kaiju", st.race_custom, sizeof(st.race_custom), "ce_cache_races");
            ImGui::SameLine(0, g);
            custom_col("ce_type_c", "Custom Card Type",
                       "An extra type printed after the Type / Race, as in [ Warrior / Kaiju / Effect ]. Typed names are remembered.",
                       "e.g. Ascended", st.type_custom, sizeof(st.type_custom), "ce_cache_types");
            ImGui::Dummy(ImVec2(0, S(6)));
        }

        // ── ATK / DEF ─────────────────────────────────────────────────────────
        {
            // ATK and DEF are ONE reading, so they sit together.
            //
            // They were a column each — half the form apart, with four hundred
            // points of nothing between a number and the number it is compared
            // against. A stat line is read across, not down.
            const float qw   = ui::skin::DpChipWidth("?");
            const float statw = S(160);
            const float cw   = statw + S(8) + qw;
            {
                beginCol(cw, "Attack", false,
                         "0 to 99999. Turn on the ? chip for a card whose ATK is printed as a question mark.");
                char b[16]; std::snprintf(b, sizeof(b), "%d", st.atk);
                ui::skin::DpTextField("ce_atk", b, sizeof(b), statw, fieldh,
                                      ImGuiInputTextFlags_CharsDecimal);
                st.atk = std::atoi(b);
                if (st.atk < 0) st.atk = 0;
                if (st.atk > 99999) st.atk = 99999;
                ImGui::SameLine(0, S(8));
                if (ui::skin::DpChip("ce_atkq", "?", st.atk_q)) st.atk_q = !st.atk_q;
                ImGui::EndGroup();
            }
            ImGui::SameLine(0, S(18));
            {
                beginCol(cw, isLink ? "Defence  (none)" : "Defence");
                if (isLink) ImGui::BeginDisabled();
                char b[16]; std::snprintf(b, sizeof(b), "%d", st.def);
                ui::skin::DpTextField("ce_def", b, sizeof(b), statw, fieldh,
                                      ImGuiInputTextFlags_CharsDecimal);
                if (!isLink) {
                    st.def = std::atoi(b);
                    if (st.def < 0) st.def = 0;
                    if (st.def > 99999) st.def = 99999;
                }
                ImGui::SameLine(0, S(8));
                if (ui::skin::DpChip("ce_defq", "?", st.def_q) && !isLink) st.def_q = !st.def_q;
                if (isLink) ImGui::EndDisabled();
                ImGui::EndGroup();
            }
        }

        }   // MONSTER body

        // The Pendulum plate is its own fold. It still appears while MONSTER is
        // shut — the chip that summons it lives in MONSTER, but the plate is
        // about the card, not about that chip being on screen.
        if (st.pendulum && SectionBand("PENDULUM")) {
            const float sw = (full - g) * 0.5f;
            { beginCol(sw, "Blue Scale");
              ui::skin::Stepper("ce_blue", &st.blue_scale, 1, 0, 13, sw, false, nullptr, fieldh);
              ImGui::EndGroup(); }
            ImGui::SameLine(0, g);
            { beginCol(sw, "Red Scale");
              ui::skin::Stepper("ce_red", &st.red_scale, 1, 0, 13, sw, false, nullptr, fieldh);
              ImGui::EndGroup(); }
            {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ui::skin::TrackedText(dl, fb, lblsz, p,
                                      theme::U32(theme::HEX_DP_MUTED, 1.0f),
                                      "PENDULUM EFFECT", S(2.1f));
                ImGui::Dummy(ImVec2(full, lblsz + S(7)));
            }
            ReflowedInput("##pend", st.pend_text, sizeof(st.pend_text), S(72));
        }
        // Manifest / Ambush: just the box's text. The word under the icon is
        // set by the typing (Spell / Trap) and there are no scales.
        if (IsBoxed() && SectionBand(st.mtype == 1 ? "MANIFEST" : "AMBUSH")) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ui::skin::TrackedText(dl, fb, lblsz, p,
                                  theme::U32(theme::HEX_DP_MUTED, 1.0f),
                                  st.mtype == 1 ? "SPELL EFFECT" : "TRAP EFFECT", S(2.1f));
            ImGui::Dummy(ImVec2(full, lblsz + S(7)));
            ReflowedInput("##mbox", st.pend_text, sizeof(st.pend_text), S(72));
        }
    }

    // ═════════════════════════════════════════════════════════════════════════
    bool text_open = true;
    {
        // A SOFT limit and a hard one, which are different facts.
        //
        // The band used to read "0 / 4095" — the size of the buffer, which is
        // not a budget anybody is working to. 600 is about what fits in a real
        // card's text box, so that is the number the counter counts against; it
        // turns gold past it as a nudge, and only turns red at the buffer's
        // actual edge, where the text would genuinely be lost.
        const int len  = (int)std::strlen(st.desc);
        const int hard = (int)sizeof(st.desc) - 1;
        char cnt[48];
        if (len > kDescSoft) std::snprintf(cnt, sizeof(cnt), "%d / %d  over card", len, kDescSoft);
        else                 std::snprintf(cnt, sizeof(cnt), "%d / %d", len, kDescSoft);
        if (len > hard - 1)  std::snprintf(cnt, sizeof(cnt), "%d / %d  at limit", len, hard);
        // Card text is the third thing a save needs, so an empty one shows
        // through a shut plate the same way an empty name does.
        text_open = SectionBandCol("CARD TEXT", cnt,
                       len > hard - 1  ? theme::HEX_DP_DANGER
                     : len > kDescSoft ? theme::HEX_DP_GOLD
                                       : theme::HEX_DP_DIM,
                       len == 0);
    }
    // S(84), not S(124). The box was taller than the card's own text area and it
    // was pushing ARTWORK & PRINT off the bottom of the form for no gain — the
    // field reflows and scrolls either way.
    if (text_open)
        ReflowedInput("##desc", st.desc, sizeof(st.desc), S(84));

    // ═════════════════════════════════════════════════════════════════════════
    if (SectionBand("ARTWORK & PRINT")) {

    // The drop well: a dashed box saying what it holds and what to do about it.
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float bw = S(92), bh = S(30);
        const float wh = S(64);
        const ImVec2 q(p.x + full, p.y + wh);
        ui::skin::DashedRect(dl, p, q, theme::U32(theme::HEX_DP_GOLD, 0.35f),
                             S(3), S(6), S(5), S(1));
        dl->AddRectFilled(p, q, theme::U32(theme::HEX_BLACK, 0.22f), S(3));

        const char* shown = st.art_path[0]
                          ? fs::path(st.art_path).filename().string().c_str()
                          : "No artwork selected";
        std::string shown_s = st.art_path[0]
                            ? fs::path(st.art_path).filename().string()
                            : std::string("No artwork selected");
        (void)shown;
        ui::skin::FitTextOneLine(dl, fb, S(15), ImVec2(p.x + S(14), p.y + S(14)),
                                 theme::U32(st.art_path[0] ? theme::HEX_DP_INK
                                                           : theme::HEX_DP_MUTED, 1.0f),
                                 shown_s.c_str(), full - bw * 3.0f - S(50));
        ui::skin::FitTextOneLine(dl, fb, S(12), ImVec2(p.x + S(14), p.y + S(35)),
                                 theme::U32(theme::HEX_DP_MUTED, 1.0f),
                                 "Drop an image here, or browse. Copied into Expansions/pics/",
                                 full - bw * 3.0f - S(50));

        float bx = p.x + full - S(12) - bw;
        const float by = p.y + (wh - bh) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(bx, by));
        if (ui::skin::DpButton("ce_browse", "Browse", bw, bh, false)) {
            std::string chosen;
            if (BrowseForImageFile(chosen)) {
                std::snprintf(st.art_path, sizeof(st.art_path), "%s", chosen.c_str());
                st.art_crop = false;
                g_autocrop_pending = true;
                g_autocrop_since = ImGui::GetTime();
                Status("Art set: " + fs::path(chosen).filename().string());
            }
        }
        bx -= bw + S(8);
        ImGui::SetCursorScreenPos(ImVec2(bx, by));
        ImGui::BeginDisabled(!st.art_path[0]);
        if (ui::skin::DpButton("ce_crop", "Crop", bw, bh, false)) { g_crop_open = true; CropSnapReset(); }
        ImGui::EndDisabled();
        bx -= bw + S(8);
        ImGui::SetCursorScreenPos(ImVec2(bx, by));
        ImGui::BeginDisabled(!st.art_path[0]);
        // Manual re-run. The automatic pass happens once, when the file arrives —
        // but the crop depends on whether the card is a Pendulum (a wider art
        // window), and that box is usually ticked AFTER the art is chosen. Rather
        // than silently re-cropping whenever a flag moves, the button leaves it
        // in the player's hands.
        if (ui::skin::DpButton("ce_unframe", "Un-frame", bw, bh, false)) {
            if (!AutoCropFullCard(/*announce=*/false))
                Status("That image is not shaped like a full card - nothing to crop.");
            else
                Status("Art lifted out of the card frame.");
        }
        ImGui::EndDisabled();

        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(full, wh + S(12)));
    }

    {
        beginCol(half, "Set Code", false,
                 "The small set number printed under the artwork, e.g. KAID-EN001.");
        ui::skin::DpTextField("ce_set", st.setname, sizeof(st.setname), half, fieldh);
        ImGui::EndGroup();
    }
    ImGui::SameLine(0, g);
    {
        beginCol(half, "Edition", false,
                 "The edition stamp printed beside the set code.");
        int ed = st.edition;
        // Capped to the column. Three captions at their natural width overflow a
        // half-width column on a narrow window, and an overflowing DpSeg is not
        // wrapped or scrolled — it is drawn past the edge and clipped, which is
        // "1ST EDITION / UNLIMITED / LIMI".
        if (ui::skin::DpSeg("ce_ed", kEditionItems, 3, &ed, fieldh, half)) st.edition = ed;
        ImGui::EndGroup();
    }

    }   // ARTWORK & PRINT body

    // ── Advanced ─────────────────────────────────────────────────────────────
    // Folded away, because it is the longest block in the editor and the one
    // least often touched: a card is scripted once and edited many times.
    FormPanelEnd();   // the fold row sits between plates, not inside one
    {
        const ImVec2 p    = ImGui::GetCursorScreenPos();
        const float  h    = S(38);
        ImGui::Dummy(ImVec2(0, S(6)));
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + S(6)));
        ImGui::InvisibleButton("##ce_adv", ImVec2(full, h));
        const bool hot = ImGui::IsItemHovered();
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (g_in_form)
            g_secs_build.push_back(SecMark{ "ADVANCED", ImGui::GetCursorPosY() - S(30) });
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) g_adv_open = !g_adv_open;
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        dl->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, a.y),
                    theme::U32(theme::HEX_DP_GOLD, 0.20f), S(1));
        if (hot || g_adv_open)
            dl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_GOLD_HI,
                                               g_adv_open ? 0.06f : 0.04f), S(2));
        const ImU32 gc = theme::U32(hot || g_adv_open ? theme::HEX_DP_GOLD_HI
                                                      : theme::HEX_DP_GOLD, 1.0f);
        const ImVec2 c(a.x + S(8), (a.y + b.y) * 0.5f);
        const float  d = S(5);
        if (g_adv_open) ui::skin::ChevronDown(dl, c, d * 1.7f, gc);
        else {
            dl->AddLine(ImVec2(c.x - d * 0.5f, c.y - d), ImVec2(c.x + d * 0.5f, c.y), gc, S(1.5f));
            dl->AddLine(ImVec2(c.x + d * 0.5f, c.y), ImVec2(c.x - d * 0.5f, c.y + d), gc, S(1.5f));
        }
        ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();
        // A HYPHEN, not an em dash. The Cinzel face this line is drawn in has no
        // U+2014 in its atlas, so the mockup's "Advanced — Strings & Scripting"
        // came out as "ADVANCED ??? STRINGS & SCRIPTING" on screen. Same rule
        // that keeps the rail's arrows drawn rather than typed: if the glyph is
        // not in the atlas, do not ask for it.
        ui::skin::TrackedText(dl, fh, S(13), ImVec2(a.x + S(22), (a.y + b.y) * 0.5f - S(6.5f)),
                              theme::U32(theme::HEX_DP_MUTED, 1.0f),
                              "ADVANCED - STRINGS & SCRIPTING", S(2.6f));
        const char* opt = "OPTIONAL";
        const float ow = ui::skin::TrackedTextWidth(fb, S(12), opt, S(1.4f));
        ui::skin::TrackedText(dl, fb, S(12), ImVec2(b.x - ow, (a.y + b.y) * 0.5f - S(6)),
                              theme::U32(theme::HEX_DP_DIM, 1.0f), opt, S(1.4f));
    }

    if (g_adv_open) {
        // ── Scripting ────────────────────────────────────────────────────────
        // Tick the common effects this card should have; the generated .lua gets
        // real working Lua for each, numbered e1/e2/... with matching count
        // limits.
        SectionBand("SCRIPTING");
        {
            const bool is_mon = (st.cat == CAT_MONSTER);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            char up[64];
            ui::skin::UpperCaption(is_mon ? "Effects (trigger on Summon)"
                                          : "Effects (trigger on Activate)",
                                  up, sizeof(up));
            ui::skin::TrackedText(dl, fb, lblsz, p,
                                  theme::U32(theme::HEX_DP_MUTED, 1.0f), up, S(2.1f));
            ImGui::Dummy(ImVec2(full, lblsz + S(8)));

            if (ui::skin::DpChip("ce_scr_search", "Search from Deck", st.scr_search))
                st.scr_search = !st.scr_search;
            ImGui::SameLine(0, S(6));
            if (ui::skin::DpChip("ce_scr_sp", "Special Summon from Deck", st.scr_spsummon))
                st.scr_spsummon = !st.scr_spsummon;
            ImGui::Dummy(ImVec2(0, S(6)));

            // Say what will actually be produced, so the chips are not a mystery.
            const int n = (st.scr_search ? 1 : 0) + (st.scr_spsummon ? 1 : 0);
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_MUTED, 1.0f));
            if (n == 0) {
                ImGui::TextWrapped("None ticked - an empty initial_effect stub is written.");
            } else {
                ImGui::TextWrapped("%d effect%s: %s. Count limits: %s.",
                    n, n == 1 ? "" : "s",
                    is_mon ? "EFFECT_TYPE_SINGLE+EFFECT_TYPE_TRIGGER_O on Summon/SpSummon/Flip, "
                             "EFFECT_FLAG_DELAY"
                           : "EFFECT_TYPE_ACTIVATE on EVENT_FREE_CHAIN",
                    n == 1 ? "SetCountLimit(1,id)" : "SetCountLimit(1,id) then {id,1}, ...");
                if (std::string(st.archetypes).empty())
                    ImGui::TextWrapped("No archetype set - filters are written with a TODO "
                                       "for you to fill in.");
                else
                    ImGui::TextWrapped("Filters use the first archetype as a setname constant.");
            }
            // The single most important thing to know about this section.
            ImGui::TextWrapped("Only applies when the card's .lua does not exist yet - an "
                               "existing script is NEVER overwritten.");
            ImGui::PopStyleColor();
        }

        SectionBand("DATABASE");
        {
            // Creating a .cdb is a once-per-project act, so it lives here rather
            // than beside the field you pick one with every day. Typing a name
            // and pressing CREATE makes the file and points the save at it; the
            // Target Database dropdown up top then shows it.
            // Its own buffer: typing here used to retarget the save letter by
            // letter, before any file existed, which is how a name with no
            // database behind it ended up stuck in the Target Database list.
            // A folder is allowed ("My Set/monsters" makes My Set/).
            static char new_cdb[256] = "";
            const float ubw = S(96);
            beginCol(half, "New Database Name");
            ui::skin::DpTextField("ce_cdb", new_cdb, sizeof(new_cdb),
                                  half - ubw - S(8), fieldh, 0, "kaidan-custom");
            ImGui::SameLine(0, S(8));
            const bool can_make = TrimStr(new_cdb)[0] != '\0';
            if (!can_make) ImGui::BeginDisabled();
            if (ui::skin::DpButton("ce_usecdb", "Create", ubw, fieldh, false) && can_make) {
                std::snprintf(st.cdb_name, sizeof(st.cdb_name), "%s", CdbRel(new_cdb).c_str());
                std::string err, path = CdbPath();
                std::error_code mec;
                fs::create_directories(fs::path(path).parent_path(), mec);
                if (CreateCdb(path, err)) { Status("Using " + path); new_cdb[0] = '\0';
                                            g_cdb_list_t = -10.0; RefreshLibrary(); }
                else                      Status("Create failed: " + err);
            }
            if (!can_make) ImGui::EndDisabled();
            ImGui::EndGroup();
        }

        SectionBand("STRINGS & EXPORT");
        {
            if (ui::skin::DpChip("ce_strs", "Edit card strings (str1-16)", g_show_strs))
                g_show_strs = !g_show_strs;
            ImGui::SameLine(0, S(6));
            if (ui::skin::DpChip("ce_autoopen", "Auto-open new script", g_auto_open_script))
                g_auto_open_script = !g_auto_open_script;
            ImGui::Dummy(ImVec2(0, S(6)));

            if (g_show_strs) {
                for (int i = 0; i < 16; ++i) {
                    char lbl[16]; std::snprintf(lbl, sizeof(lbl), "ce_str%d", i + 1);
                    char tag[8];  std::snprintf(tag, sizeof(tag), "%2d", i + 1);
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    ui::skin::TrackedText(dl, fb, S(12),
                                          ImVec2(p.x, p.y + (fieldh - S(12)) * 0.5f),
                                          theme::U32(theme::HEX_DP_MUTED, 1.0f), tag, S(1.0f));
                    ImGui::SetCursorScreenPos(ImVec2(p.x + S(24), p.y));
                    ui::skin::DpTextField(lbl, st.strs[i], sizeof(st.strs[i]),
                                          full - S(24), fieldh);
                }
                ImGui::Dummy(ImVec2(0, S(6)));
            }

            const float nw = S(90);
            const float exp_row_x0 = ImGui::GetCursorScreenPos().x;
            { beginCol(nw, "PNG Width");
              ui::skin::Stepper("ce_expw", &g_export_w, 16, 64, 4096, nw, false, " px", fieldh);
              ImGui::EndGroup(); }
            ImGui::SameLine(0, g);
            { beginCol(nw, "PNG Height");
              ui::skin::Stepper("ce_exph", &g_export_h, 16, 64, 4096, nw, false, " px", fieldh);
              ImGui::EndGroup(); }
            ImGui::SameLine(0, g);
            {
                beginCol(S(150), " ");
                if (ui::skin::DpButton("ce_stdsize", "Standard Size", S(150), fieldh, false)) {
                    g_export_w = 560; g_export_h = 816; SaveProjectCfg();
                }
                ImGui::EndGroup();
            }
            // Export All: every card in the target database, at the size set
            // just to its left. Asks first — it writes one file per card. Drops
            // to its own row when the form is too narrow to hold a fourth column.
            {
                const float eaw = S(130);
                if (ImGui::GetItemRectMax().x + g + eaw <= exp_row_x0 + full)
                    ImGui::SameLine(0, g);
                beginCol(eaw, " ");
                const bool none = g_library.empty();
                if (none) ImGui::BeginDisabled();
                if (ui::skin::DpButton("ce_exportall", "Export All", eaw, fieldh, false) && !none) {
                    g_ask_kind = ASK_EXPORT_ALL;
                    g_ask_open = true;
                }
                if (none) ImGui::EndDisabled();
                ImGui::EndGroup();
            }
        }
    }

    FormPanelEnd();
    ImGui::Dummy(ImVec2(0, S(10)));
    if (indent > 0.0f) { ImGui::PopItemWidth(); ImGui::Unindent(indent); }
    dl->ChannelsMerge();
    g_form_full = 0.0f;
    // Soft fades where the column scrolls out of view, so a row cut by the edge
    // reads as "more this way" rather than as a clipped field.
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        const float  fx1 = wp.x + ws.x - ImGui::GetStyle().ScrollbarSize;
        const float  fh2 = S(26);
        const ImU32 c1 = IM_COL32(26, 10, 12, 235), c0 = IM_COL32(26, 10, 12, 0);
        if (ImGui::GetScrollY() > 1.0f)
            dl->AddRectFilledMultiColor(wp, ImVec2(fx1, wp.y + fh2), c1, c1, c0, c0);
        if (ImGui::GetScrollY() < ImGui::GetScrollMaxY() - 1.0f)
            dl->AddRectFilledMultiColor(ImVec2(wp.x, wp.y + ws.y - fh2), ImVec2(fx1, wp.y + ws.y),
                                        c0, c0, c1, c1);
    }
    ImGui::PopStyleColor(9);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
}

} // anonymous namespace

// ═════════════════════════════════════════════════════════════════════════════
// 8.  Preview column + 9. Window + lifecycle.
// ═════════════════════════════════════════════════════════════════════════════
namespace {

// Force the NEXT window to open as its own OS window (separate viewport) instead of
// merging into the game's main window. Per-window, so the game's own dialogs are
// unaffected. No-op on the stable ImGui branch / when viewports are off.
void ForceOwnViewport() {
#ifdef IMGUI_HAS_DOCK
    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
        ImGuiWindowClass wc;
        wc.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
        ImGui::SetNextWindowClass(&wc);
    }
#endif
}

// Set the crop to the largest centred square of the current source image.
void InitCenteredSquareCrop() {
    if (!st.art_path[0]) { st.art_crop = false; return; }
    int aw = 0, ah = 0;
    textures::GetExternal(st.art_path, &aw, &ah);
    if (aw <= 0 || ah <= 0) { st.art_crop = false; return; }
    float u = (float)std::min(aw, ah) / aw;
    float v = (float)std::min(aw, ah) / ah;
    st.art_u0 = (1.0f - u) * 0.5f; st.art_u1 = st.art_u0 + u;
    st.art_v0 = (1.0f - v) * 0.5f; st.art_v1 = st.art_v0 + v;
    st.art_crop = true;
}

// ═════════════════════════════════════════════════════════════════════════════
//  Auto-crop the art out of a FULL CARD image
// ═════════════════════════════════════════════════════════════════════════════
// The problem this solves: art for a card you did not make here usually only
// exists as a finished card — frame, name plate, text box and all. Dropping that
// into the art window renders a card inside a card, which is the one thing a card
// editor must never do.
//
// The fix is available because the layout is known. lay::ART_* are the exact
// fractions this editor draws its own art window at, and they are the standard
// 813x1185 proportions every EdoPro-style render uses — so the art inside someone
// else's card sits at those same fractions of THEIR image, whatever its
// resolution. Cropping to them lifts the illustration back out cleanly.
//
// Detection is by ASPECT, and deliberately nothing cleverer. A full card is
// 813:1185 (0.686); raw illustration is square, landscape, or some arbitrary
// scan. Anything within 6% of the card ratio is treated as a card. Edge
// detection or border-colour scanning would catch a few more cases and would also
// mangle a legitimately portrait illustration, which is the failure that costs
// the user their work rather than a click.
//
// Returns true if it applied a crop.
// ── Frame-bleed trim ─────────────────────────────────────────────────────────
// lay::ART_* are the fractions THIS editor draws at, and they are right to
// within a pixel or two of any given third-party card render — but "within a
// pixel or two" is exactly what shows up as a thin light bar down one edge of
// the cropped art, because the frame's inner bevel is a hard white-ish line and
// the illustration behind it is not. The offset is also asymmetric (the sample
// that prompted this had 5 stale columns on the left, 2 rows on the top, and
// none on the right or bottom), so a symmetric inset would eat real art on two
// edges to fix one.
//
// So: walk inward from each edge of the nominal rect and drop lines that are
// FLAT. A bevel or matte border is near-constant along its length; illustration
// is not. Per-channel standard deviation along the line separates the two with
// a lot of daylight to spare (measured ~7 for the bleed columns, ~55 for the
// first art column). Corners are excluded from the sample — they hold the
// frame's rounded joinery on every template and would read as busy.
//
// Two guards keep this from ever destroying art: the walk stops at the FIRST
// non-flat line (so it can only ever remove a contiguous border run), and it
// refuses to remove more than kMaxTrimFrac of the window, which bounds the
// damage on artwork that genuinely opens on flat sky or a solid backdrop.
//
// Silent no-op if the file can't be decoded — the nominal fractions are still a
// good crop, just with the hairline the user reported.
void TrimFrameBleed(const char* path, float& fl, float& ft, float& fr, float& fb) {
    if (!path || !path[0]) return;
    SDL_Surface* raw = IMG_Load(path);
    if (!raw) return;
    SDL_Surface* s = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGB24, 0);
    SDL_FreeSurface(raw);
    if (!s) return;

    const int W = s->w, H = s->h;
    const unsigned char* px = (const unsigned char*)s->pixels;
    const int pitch = s->pitch;

    // Nominal window in source pixels.
    int x0 = (int)std::floor(fl * (float)W + 0.5f);
    int y0 = (int)std::floor(ft * (float)H + 0.5f);
    int x1 = (int)std::floor(fr * (float)W + 0.5f);
    int y1 = (int)std::floor(fb * (float)H + 0.5f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    if (x1 - x0 < 16 || y1 - y0 < 16) { SDL_FreeSurface(s); return; }

    const int rw = x1 - x0, rh = y1 - y0;
    // Never remove more than this much of the window from any one edge. 3.5% of
    // a 300px window is ~10px — comfortably more than any frame bevel, far less
    // than a composition.
    constexpr float kMaxTrimFrac = 0.035f;
    // Below this per-channel spread a line is "flat" enough to be frame, not art.
    constexpr float kFlatStd = 12.0f;

    const int maxX = std::max(1, (int)(rw * kMaxTrimFrac));
    const int maxY = std::max(1, (int)(rh * kMaxTrimFrac));

    auto at = [&](int x, int y) -> const unsigned char* {
        return px + (size_t)y * pitch + (size_t)x * 3;
    };
    // Worst per-channel std along a column (vertical=true) or row, sampled over
    // the middle 80% of its span so the frame's rounded corners never vote.
    auto lineStd = [&](int idx, bool vertical) -> float {
        int a, b;
        if (vertical) { a = y0 + rh / 10; b = y1 - rh / 10; }
        else          { a = x0 + rw / 10; b = x1 - rw / 10; }
        if (b - a < 8) { a = vertical ? y0 : x0; b = vertical ? y1 : x1; }
        const int n = b - a;
        if (n <= 1) return 1e9f;
        double sum[3] = {0,0,0}, sq[3] = {0,0,0};
        for (int i = a; i < b; ++i) {
            const unsigned char* p = vertical ? at(idx, i) : at(i, idx);
            for (int c = 0; c < 3; ++c) { double v = p[c]; sum[c] += v; sq[c] += v * v; }
        }
        float worst = 0.0f;
        for (int c = 0; c < 3; ++c) {
            double mean = sum[c] / n;
            double var  = sq[c] / n - mean * mean;
            if (var < 0.0) var = 0.0;
            float sd = (float)std::sqrt(var);
            if (sd > worst) worst = sd;
        }
        return worst;
    };

    int cutL = 0, cutR = 0, cutT = 0, cutB = 0;
    while (cutL < maxX && lineStd(x0 + cutL,     true)  < kFlatStd) ++cutL;
    while (cutR < maxX && lineStd(x1 - 1 - cutR, true)  < kFlatStd) ++cutR;
    while (cutT < maxY && lineStd(y0 + cutT,     false) < kFlatStd) ++cutT;
    while (cutB < maxY && lineStd(y1 - 1 - cutB, false) < kFlatStd) ++cutB;

    SDL_FreeSurface(s);

    if (cutL) fl += (float)cutL / (float)W;
    if (cutR) fr -= (float)cutR / (float)W;
    if (cutT) ft += (float)cutT / (float)H;
    if (cutB) fb -= (float)cutB / (float)H;
}

// When the frame changes shape under a card that already has its art cropped
// (Effect -> Pendulum / Manifest / Ambush, or back), the crop was cut for the
// OLD window and would be stretched into the new one: a square crop squashed
// flat into the wide window, a wide one pulled tall into the square. Instead
// the crop is re-cut to the new window's shape inside the old one, about its
// centre: going wide trims the top and bottom, going square trims the sides,
// so the art keeps its proportions and only grows to fill. Flipping straight
// back puts the earlier crop back exactly, so trying a type costs nothing.
//
// Only a frame change with the same art and an untouched crop counts: loading
// a card, choosing new art or editing the crop also changes the shape or the
// crop in the same frame, and those are resynced rather than re-cut.
void KeepArtFitOnReshape() {
    static int   s_shape = -1;
    static char  s_path[sizeof(st.art_path)] = {0};
    static bool  s_crop = false;
    static float s_uv[4] = {0, 0, 1, 1};
    static int   s_undo_from = -1, s_undo_to = -1;
    static float s_undo_before[4], s_undo_after[4];

    const int shape = ArtShape();
    float uv[4] = { st.art_u0, st.art_v0, st.art_u1, st.art_v1 };
    auto same4 = [](const float* a, const float* b) {
        return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
    };
    const bool reshaped = s_shape >= 0 && shape != s_shape
                       && std::strcmp(s_path, st.art_path) == 0
                       && s_crop == st.art_crop && same4(s_uv, uv)
                       && st.art_crop && st.art_path[0]
                       && !g_autocrop_pending && !g_batch_active;
    if (reshaped) {
        int aw = 0, ah = 0;
        textures::GetExternal(st.art_path, &aw, &ah);
        if (aw > 0 && ah > 0) {
            float nu[4];
            if (s_undo_from == shape && s_undo_to == s_shape && same4(s_undo_after, uv)) {
                std::memcpy(nu, s_undo_before, sizeof(nu));
            } else {
                const float want = ArtAspect(ArtWindow());
                float w = (uv[2] - uv[0]) * (float)aw, h = (uv[3] - uv[1]) * (float)ah;
                const float cx = (uv[0] + uv[2]) * 0.5f, cy = (uv[1] + uv[3]) * 0.5f;
                if (w > 0.0f && h > 0.0f) {
                    if (w / h > want) w = h * want;      // too wide: trim the sides
                    else              h = w / want;      // too tall: trim top and bottom
                }
                const float hu = w / (float)aw * 0.5f, hv = h / (float)ah * 0.5f;
                nu[0] = cx - hu; nu[2] = cx + hu; nu[1] = cy - hv; nu[3] = cy + hv;
                std::memcpy(s_undo_before, uv, sizeof(uv));
                std::memcpy(s_undo_after, nu, sizeof(nu));
                s_undo_from = s_shape; s_undo_to = shape;
            }
            st.art_u0 = nu[0]; st.art_v0 = nu[1]; st.art_u1 = nu[2]; st.art_v1 = nu[3];
            std::memcpy(uv, nu, sizeof(uv));
        }
    }
    s_shape = shape;
    std::snprintf(s_path, sizeof(s_path), "%s", st.art_path);
    s_crop = st.art_crop;
    std::memcpy(s_uv, uv, sizeof(uv));
}

bool AutoCropFullCard(bool announce) {
    if (!st.art_path[0]) return false;
    int aw = 0, ah = 0;
    textures::GetExternal(st.art_path, &aw, &ah);
    if (aw <= 0 || ah <= 0) return false;      // not decoded yet; caller retries

    constexpr float kCardAspect = 813.0f / 1185.0f;
    const float aspect = (float)aw / (float)ah;
    if (std::fabs(aspect - kCardAspect) > kCardAspect * 0.06f) return false;

    // Same window the preview will draw into, so a pendulum card's wider art box
    // is lifted with the wider crop and lands back exactly where it came from.
    const ArtWin win = ArtWindow();
    const float l = win.l, t = win.t, r = win.r, b = win.b;

    float cl = l, ct = t, cr = r, cb = b;
    // Nudge each edge past whatever slice of the frame's inner bevel the nominal
    // fractions left behind. Per-edge, because the offset is not symmetric.
    TrimFrameBleed(st.art_path, cl, ct, cr, cb);
    if (cr - cl < 0.05f || cb - ct < 0.05f) { cl = l; ct = t; cr = r; cb = b; }

    st.art_u0 = cl; st.art_u1 = cr;
    st.art_v0 = ct; st.art_v1 = cb;
    st.art_crop = true;
    if (announce)
        Status("Full card detected - art auto-cropped from the frame. "
               "Use Adjust/Crop to fine-tune.");
    return true;
}

// The "Artwork" crop/position window — pick which region of the source fills the
// card's art window. X/Y/W/H are source pixels.
//
// Layout note (this was rebuilt): the panes used to be laid out with a bare
// SameLine() after the source image. That looks right until you remember the
// crop box's move/resize hit areas are submitted with SetCursorScreenPos AFTER
// the image — so SameLine() aligned the controls to the LAST submitted item,
// which was the crop rectangle sitting somewhere in the middle of the picture.
// The whole right-hand column therefore drifted left over the artwork and the
// result preview and footer fell out of the window. Each pane is now its own
// child with its own bounds, so the interaction widgets can't move the outer
// cursor, and the footer is reserved before the body is measured.
// The contents, with no Begin/End of its own — so the same code fills either a
// floating sub-window inside the editor or the whole of the dedicated Artwork OS
// window, with nothing duplicated between the two.
void RenderCropBody() {
    int aw = 0, ah = 0;
    ImTextureID src = st.art_path[0] ? textures::GetExternal(st.art_path, &aw, &ah) : (ImTextureID)0;

    // ── The art window's aspect, for THIS card ───────────────────────────────
    //
    // Everything in this dialog used to be square, because the ordinary art
    // window IS square: lay::ART_* works out to 617 x 617 on an 813x1185 card,
    // exactly 1:1. A PENDULUM monster's does not — lay::PART_* is 701 x 526, or
    // 1.333:1 — and the dialog squared it anyway. The lock squared the drag, the
    // W/H steppers squared the numbers, the RESULT preview drew into a square
    // box, and the export said 560 x 560.
    //
    // So a pendulum crop that was lifted CORRECTLY by Detect Card Frame (which
    // has always used PART_*) was then squashed on the way back out. That is
    // Aimer's "it upscales and squished the art when it shouldnt squish it and
    // place it properly back as a pendulum image": the selection was right and
    // the destination was the wrong shape.
    //
    // One number now, derived from the same fractions the preview and the
    // auto-crop use, and every square in this file is measured against it.
    const bool  crop_pend = WideArt();
    const float kArtAR    = crop_pend ? ArtAspect(ArtWindow()) : 1.0f;
    // What the art is written out at. The width is fixed; the height follows the
    // window's shape, so a pendulum card exports a rectangle and lands back in
    // its own frame at the size it was cut for.
    const int   kOutW = 560;
    const int   kOutH = (int)(560.0f / kArtAR + 0.5f);

    // NOT const: the control column below swaps this for its child's list.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();
    ImFont* fb = fonts::Body  ? fonts::Body  : ImGui::GetFont();
    auto Gold   = [](float a) { return theme::U32(theme::HEX_DP_GOLD,    a); };
    auto GoldHi = [](float a) { return theme::U32(theme::HEX_DP_GOLD_HI, a); };
    auto Ink    = [](float a) { return theme::U32(theme::HEX_DP_INK,     a); };
    auto Muted  = [](float a) { return theme::U32(theme::HEX_DP_MUTED,   a); };
    auto Dim    = [](float a) { return theme::U32(theme::HEX_DP_DIM,     a); };

    // ── CANCEL has to mean something ─────────────────────────────────────────
    //
    // The crop applies LIVE — every drag writes straight into st.art_u0..v1, and
    // that is what makes the card preview follow the box. So the mockup's CANCEL
    // needs an undo point, and the moment to take one is when the window opens.
    // Without it CANCEL and USE CROP would do exactly the same thing, which is
    // the worst kind of button.
    // Taken again when the art changes under an open window (another card
    // picked from the library, a new image dropped in): Cancel then means "as
    // this art was when it arrived", never another image's crop. And kept fresh
    // while the full-card detection has yet to look at new art: its crop lands
    // a moment after the card loads, and that is the crop the card shows.
    if (!g_crop_snap || g_crop_for != st.art_path || g_crop_snap_early) {
        g_crop_snap = true;
        g_crop_snap_early = g_autocrop_pending;   // so the frame after it runs retakes
        g_crop_for = st.art_path;
        g_crop_u0 = st.art_u0; g_crop_v0 = st.art_v0;
        g_crop_u1 = st.art_u1; g_crop_v1 = st.art_v1;
        g_crop_had = st.art_crop;
    }

    ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(14.0f)));
    const float fw = ImGui::GetContentRegionAvail().x;

    // ── Header ───────────────────────────────────────────────────────────────
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float tsz = S(19), ssz = S(12);
        const float head_h = tsz + S(5) + ssz;
        ui::skin::TrackedText(dl, fh, tsz, p, Ink(1.0f), "CROP ARTWORK", S(4.0f));

        static char  s_cap_for[sizeof(st.art_path)] = {0};
        static std::string s_cap;
        if (std::strcmp(s_cap_for, st.art_path) != 0) {
            std::snprintf(s_cap_for, sizeof(s_cap_for), "%s", st.art_path);
            s_cap = fs::path(st.art_path).filename().string();
        }

        const float xbw = S(28);
        const ImVec2 xa(p.x + fw - xbw, p.y + head_h - xbw);
        ImGui::SetCursorScreenPos(xa);
        ImGui::InvisibleButton("##crop_x", ImVec2(xbw, xbw));
        const bool xhot = ImGui::IsItemHovered();
        if (xhot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool xhit = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        const ImVec2 xb(xa.x + xbw, xa.y + xbw);
        if (xhot) dl->AddRectFilled(xa, xb, GoldHi(0.08f), S(2));
        dl->AddRect(xa, xb, Gold(xhot ? 1.0f : 0.35f), S(2), 0, S(1));
        { const ImU32 gc = xhot ? GoldHi(1.0f) : Gold(1.0f);
          const float d = xbw * 0.26f;
          const ImVec2 c((xa.x + xb.x) * 0.5f, (xa.y + xb.y) * 0.5f);
          dl->AddLine(ImVec2(c.x - d, c.y - d), ImVec2(c.x + d, c.y + d), gc, S(1.4f));
          dl->AddLine(ImVec2(c.x - d, c.y + d), ImVec2(c.x + d, c.y - d), gc, S(1.4f)); }

        // The source's own dimensions, as a chip. "x", never U+00D7 — the body
        // atlas has no multiplication sign (round 200).
        float chip_r = xa.x - S(10);
        if (aw > 0 && ah > 0) {
            char dim[32]; std::snprintf(dim, sizeof(dim), "%d x %d", aw, ah);
            const float csz = S(12), chh = S(26);
            const float cw = ui::skin::TrackedTextWidth(fb, csz, dim, S(1.0f)) + S(22);
            const ImVec2 ca(chip_r - cw, xa.y + (xbw - chh) * 0.5f), cb(chip_r, ca.y + chh);
            dl->AddRectFilled(ca, cb, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(3));
            dl->AddRect(ca, cb, Gold(0.22f), S(3), 0, S(1));
            ui::skin::TrackedText(dl, fb, csz,
                                  ImVec2(ca.x + S(11), ca.y + (chh - csz) * 0.5f),
                                  Muted(1.0f), dim, S(1.0f));
            chip_r = ca.x - S(10);
        }
        ui::skin::FitTextOneLine(dl, fb, ssz, ImVec2(p.x, p.y + tsz + S(5)),
                                 Muted(1.0f),
                                 s_cap.empty() ? "No image loaded" : s_cap.c_str(),
                                 chip_r - p.x - S(12));

        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(fw, head_h + S(12)));
        const float ry = p.y + head_h + S(9);
        dl->AddLine(ImVec2(p.x - S(4), ry), ImVec2(p.x + fw + S(4), ry), Gold(0.25f), S(1));
        if (xhit) { CropDiscard(); ImGui::PopFont(); return; }
    }

    if (!src || aw <= 0 || ah <= 0) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ui::skin::FitTextOneLine(dl, fb, S(15), ImVec2(p.x, p.y + S(20)), Muted(1.0f),
            "Load an image first - Browse on the editor, or drag one onto it.", fw);
        ImGui::Dummy(ImVec2(fw, S(60)));
        if (ui::skin::DpButton("crop_close0", "Close", S(120), S(34), false)) {
            g_crop_open = false;
            CropSnapReset();
        }
        ImGui::PopFont();
        return;
    }
    if (!st.art_crop) InitCenteredSquareCrop();

    auto clamp01 = [](float v){ return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); };
    ImGuiIO& io = ImGui::GetIO();

    // ── Footer reserved BEFORE the body, so the buttons can never be pushed off
    //    the bottom by a tall pane. ─────────────────────────────────────────────
    const float foot_bh = ui::skin::DpFootH();
    const float foot_h  = S(16) + foot_bh + S(6) + S(1);
    const float gap     = S(18);
    ImVec2 cavail = ImGui::GetContentRegionAvail();
    float  body_h = cavail.y - foot_h;
    if (body_h < S(240)) body_h = S(240);

    float ctl_w = S(340);
    if (ctl_w > cavail.x * 0.46f) ctl_w = cavail.x * 0.46f;
    float srcp_w = cavail.x - ctl_w - gap;
    if (srcp_w < S(200)) srcp_w = S(200);

    const ImVec2 body_p = ImGui::GetCursorScreenPos();

    // ═══ Left: the source, with a draggable / resizable crop box ══════════════
    {
        const float caph = S(18);
        const ImVec2 a(body_p.x, body_p.y);
        const ImVec2 b(a.x + srcp_w, a.y + body_h - caph - S(8));
        dl->AddRectFilled(a, b, theme::U32(theme::HEX_BLACK, 0.40f), S(3));
        dl->AddRect(a, b, Gold(0.30f), S(3), 0, S(1));

        const float pad = S(8);
        const float pane_w = (b.x - a.x) - pad * 2.0f, pane_h = (b.y - a.y) - pad * 2.0f;
        float dispW = pane_w;
        float dispH = dispW * (float)ah / (float)aw;
        if (dispH > pane_h) { dispH = pane_h; dispW = dispH * (float)aw / (float)ah; }
        dispW = std::floor(dispW); dispH = std::floor(dispH);
        if (dispW < 8.0f) dispW = 8.0f;
        if (dispH < 8.0f) dispH = 8.0f;
        const ImVec2 ip(std::floor(a.x + pad + (pane_w - dispW) * 0.5f),
                        std::floor(a.y + pad + (pane_h - dispH) * 0.5f));

        dl->PushClipRect(ImVec2(a.x + S(1), a.y + S(1)), ImVec2(b.x - S(1), b.y - S(1)), true);
        dl->AddImage(src, ip, ImVec2(ip.x + dispW, ip.y + dispH));
        dl->AddRectFilled(ip, ImVec2(ip.x + dispW, ip.y + dispH), IM_COL32(0, 0, 0, 130));

        const ImVec2 r0(ip.x + clamp01(st.art_u0) * dispW, ip.y + clamp01(st.art_v0) * dispH);
        const ImVec2 r1(ip.x + clamp01(st.art_u1) * dispW, ip.y + clamp01(st.art_v1) * dispH);
        dl->AddImage(src, r0, r1, ImVec2(st.art_u0, st.art_v0), ImVec2(st.art_u1, st.art_v1));

        // The mockup's rule-of-thirds guides, inside the selection.
        for (int i = 1; i <= 2; ++i) {
            const float fx = r0.x + (r1.x - r0.x) * (float)i / 3.0f;
            const float fy = r0.y + (r1.y - r0.y) * (float)i / 3.0f;
            dl->AddLine(ImVec2(fx, r0.y), ImVec2(fx, r1.y), IM_COL32(255,255,255,40), S(1));
            dl->AddLine(ImVec2(r0.x, fy), ImVec2(r1.x, fy), IM_COL32(255,255,255,40), S(1));
        }
        dl->AddRect(r0, r1, IM_COL32(255, 255, 255, 90), 0, 0, S(1));
        // Corner brackets rather than a heavy box: they mark the grips without
        // drawing a second border over the art.
        { const float cl = S(14), th = S(2);
          const ImU32 c = GoldHi(1.0f);
          dl->AddLine(ImVec2(r0.x, r0.y), ImVec2(r0.x + cl, r0.y), c, th);
          dl->AddLine(ImVec2(r0.x, r0.y), ImVec2(r0.x, r0.y + cl), c, th);
          dl->AddLine(ImVec2(r1.x - cl, r0.y), ImVec2(r1.x, r0.y), c, th);
          dl->AddLine(ImVec2(r1.x, r0.y), ImVec2(r1.x, r0.y + cl), c, th);
          dl->AddLine(ImVec2(r0.x, r1.y - cl), ImVec2(r0.x, r1.y), c, th);
          dl->AddLine(ImVec2(r0.x, r1.y), ImVec2(r0.x + cl, r1.y), c, th);
          dl->AddLine(ImVec2(r1.x - cl, r1.y), ImVec2(r1.x, r1.y), c, th);
          dl->AddLine(ImVec2(r1.x, r1.y - cl), ImVec2(r1.x, r1.y), c, th); }
        dl->PopClipRect();

        // Hit areas. The resize grip is submitted FIRST so it wins the hover test
        // over the move area behind it.
        const float hs = S(16);
        ImGui::SetCursorScreenPos(ImVec2(r1.x - hs * 0.5f, r1.y - hs * 0.5f));
        ImGui::InvisibleButton("##rz", ImVec2(hs, hs));
        const bool resizing = ImGui::IsItemActive();
        if (ImGui::IsItemHovered() || resizing) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);

        ImGui::SetCursorScreenPos(r0);
        ImGui::InvisibleButton("##mv", ImVec2(std::max(1.0f, r1.x - r0.x),
                                              std::max(1.0f, r1.y - r0.y)));
        const bool moving = ImGui::IsItemActive() && !resizing;
        if (ImGui::IsItemHovered() || moving) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

        if (resizing && (io.MouseDelta.x || io.MouseDelta.y)) {
            float du = io.MouseDelta.x / dispW, dv = io.MouseDelta.y / dispH;
            if (st.art_lock) {
                // Hold the ART WINDOW's aspect in source pixels — 1:1 for an
                // ordinary card, 1.297:1 for a pendulum. The vertical delta is
                // converted to the horizontal one it is worth at that ratio, so
                // dragging by either edge moves the box the same way.
                float d = (std::fabs(du) > std::fabs(dv))
                        ? du : dv * (float)ah * kArtAR / (float)aw;
                st.art_u1 = clamp01(st.art_u1 + d);
                st.art_v1 = clamp01(st.art_v0 + (st.art_u1 - st.art_u0)
                                                * (float)aw / ((float)ah * kArtAR));
            } else {
                st.art_u1 = clamp01(st.art_u1 + du);
                st.art_v1 = clamp01(st.art_v1 + dv);
            }
        }
        if (moving && (io.MouseDelta.x || io.MouseDelta.y)) {
            float du = io.MouseDelta.x / dispW, dv = io.MouseDelta.y / dispH;
            float w = st.art_u1 - st.art_u0, h = st.art_v1 - st.art_v0;
            st.art_u0 = clamp01(st.art_u0 + du); if (st.art_u0 + w > 1.0f) st.art_u0 = 1.0f - w;
            st.art_u1 = st.art_u0 + w;
            st.art_v0 = clamp01(st.art_v0 + dv); if (st.art_v0 + h > 1.0f) st.art_v0 = 1.0f - h;
            st.art_v1 = st.art_v0 + h;
        }

        // The caption under the pane, with the live ratio on the right.
        const float cy = b.y + S(8);
        ui::skin::FitTextOneLine(dl, fb, S(13), ImVec2(a.x, cy), Dim(1.0f),
            "Drag inside the frame to move the selection, the corner to resize.",
            srcp_w - S(90));
        { const int Wd = (int)((st.art_u1 - st.art_u0) * aw + 0.5f);
          const int Hd = (int)((st.art_v1 - st.art_v0) * ah + 0.5f);
          char rl[32];
          if (Hd > 0 && Wd == Hd) std::snprintf(rl, sizeof(rl), "1 : 1");
          else if (Hd > 0)        std::snprintf(rl, sizeof(rl), "%.2f : 1", (double)Wd / (double)Hd);
          else                    std::snprintf(rl, sizeof(rl), "-");
          const float rw2 = ui::skin::TrackedTextWidth(fb, S(13), rl, S(1.0f));
          ui::skin::TrackedText(dl, fb, S(13), ImVec2(b.x - rw2, cy), Muted(1.0f), rl, S(1.0f)); }
    }

    // ═══ Right: selection numbers, then the result ════════════════════════════
    //
    // Inside a CHILD, bounded to exactly the body's height, and NOT scrollable.
    //
    // The child exists to CLIP — it used to lay itself out with a running `cy`
    // from the body's top and never check that it fitted, so on a short window
    // RESULT carried on past the bottom and painted the preview over CANCEL in
    // the footer. Clipping is the whole job.
    //
    // It was given a scrollbar as well, which was the wrong instinct: once the
    // window laid itself out at its OWN scale (round 203's AuxScale) the column
    // fits, so the scroll range is zero — and ImGui still ate the wheel and
    // nudged the child against that zero range, which is jitter and nothing
    // else. Exactly the fault the Card Maker's right column had. A panel that
    // cannot scroll must not answer the wheel.
    ImGui::SetCursorScreenPos(ImVec2(body_p.x + srcp_w + gap, body_p.y));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##crop_ctl", ImVec2(ctl_w, body_h), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        dl = ImGui::GetWindowDrawList();          // the CHILD's list from here on
        const float cx0 = ImGui::GetCursorScreenPos().x;
        float cw = ImGui::GetContentRegionAvail().x;
        float cy = ImGui::GetCursorScreenPos().y;

        auto band = [&](const char* title, const char* right, uint32_t rhex) {
            const float bh = S(24), tsz = S(13), mk = S(12);
            dl->AddRectFilled(ImVec2(cx0, cy + (bh - mk) * 0.5f),
                              ImVec2(cx0 + S(3), cy + (bh + mk) * 0.5f), Gold(1.0f), S(1));
            ui::skin::TrackedText(dl, fh, tsz, ImVec2(cx0 + S(14), cy + (bh - tsz) * 0.5f),
                                  Gold(1.0f), title, S(2.8f));
            if (right && *right) {
                const float rw2 = ui::skin::TrackedTextWidth(fb, S(12), right, S(1.0f));
                ui::skin::TrackedText(dl, fb, S(12),
                                      ImVec2(cx0 + cw - rw2, cy + (bh - S(12)) * 0.5f),
                                      theme::U32(rhex, 1.0f), right, S(1.0f));
            }
            dl->AddLine(ImVec2(cx0, cy + bh), ImVec2(cx0 + cw, cy + bh), Gold(0.25f), S(1));
            cy += bh + S(10);
        };

        band("SELECTION", nullptr, theme::HEX_DP_DIM);

        // ── Lock to the card's art window ────────────────────────────────────
        {
            const float rh = S(46), bx = S(17);
            ImGui::SetCursorScreenPos(ImVec2(cx0, cy));
            ImGui::InvisibleButton("##crop_lock", ImVec2(cw, rh));
            const bool hot = ImGui::IsItemHovered();
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                st.art_lock = !st.art_lock;
                if (st.art_lock) {
                    const float wpx = (st.art_u1 - st.art_u0) * aw;
                    st.art_v1 = clamp01(st.art_v0 + (wpx / kArtAR) / ah);
                }
            }
            const ImVec2 ba(cx0, cy + (rh - bx) * 0.5f), bb(ba.x + bx, ba.y + bx);
            dl->AddRectFilled(ba, bb, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(2));
            dl->AddRect(ba, bb, Gold(hot ? 0.90f : 0.45f), S(2), 0, S(1));
            if (st.art_lock) {
                // One polyline, joined — the same fix skin::DpCheck's tick got,
                // because this is the same tick copied. Two AddLine calls are two
                // quads with butt caps, and the outer corner of the elbow is
                // simply missing between them.
                const ImVec2 tick[3] = {
                    ImVec2(ba.x + bx * 0.22f, ba.y + bx * 0.52f),
                    ImVec2(ba.x + bx * 0.44f, ba.y + bx * 0.76f),
                    ImVec2(ba.x + bx * 0.82f, ba.y + bx * 0.22f),
                };
                dl->AddPolyline(tick, 3, GoldHi(1.0f), ImDrawFlags_None, S(2));
            }
            ui::skin::FitTextOneLine(dl, fb, S(15), ImVec2(bb.x + S(11), cy + S(8)),
                                     Ink(1.0f), "Lock to card art ratio", cw - bx - S(22));
            char lock_sub[72];
            if (crop_pend)
                std::snprintf(lock_sub, sizeof(lock_sub),
                              "%s %.2f:1 - matches the wider frame window",
                              IsBoxed() ? (st.mtype == 1 ? "Manifest" : "Ambush") : "Pendulum", kArtAR);
            else
                std::snprintf(lock_sub, sizeof(lock_sub),
                              "Square 1:1 - matches the frame window");
            ui::skin::FitTextOneLine(dl, fb, S(12), ImVec2(bb.x + S(11), cy + S(26)),
                                     Muted(1.0f), lock_sub, cw - bx - S(22));
            cy += rh + S(8);
        }

        // ── X / Y / Width / Height, as a 2x2 of steppers ─────────────────────
        int X  = (int)(st.art_u0 * aw + 0.5f), Y  = (int)(st.art_v0 * ah + 0.5f);
        int Wd = (int)((st.art_u1 - st.art_u0) * aw + 0.5f);
        int Hd = (int)((st.art_v1 - st.art_v0) * ah + 0.5f);
        {
            const float fgap = S(10), fh2 = S(32), lsz = S(12);
            const float colw = (cw - fgap) * 0.5f;
            bool ch = false;
            // The step scales with the image: one pixel at a time across a 4000px
            // source is a control nobody can use.
            const int stepx = aw > 1200 ? 8 : (aw > 500 ? 4 : 1);
            const int stepy = ah > 1200 ? 8 : (ah > 500 ? 4 : 1);
            auto fld = [&](int col, int row, const char* label, const char* id,
                           int* v, int lo, int hi, int step) {
                const float fx = cx0 + (float)col * (colw + fgap);
                const float fy = cy + (float)row * (lsz + S(6) + fh2 + S(10));
                char up[24]; ui::skin::UpperCaption(label, up, sizeof(up));
                ui::skin::TrackedText(dl, fb, lsz, ImVec2(fx, fy), Muted(1.0f), up, S(2.0f));
                ImGui::SetCursorScreenPos(ImVec2(fx, fy + lsz + S(6)));
                if (ui::skin::Stepper(id, v, step, lo, hi, colw, false, nullptr, fh2)) ch = true;
            };
            fld(0, 0, "X",      "cx",  &X,  0, aw, stepx);
            fld(1, 0, "Y",      "cy",  &Y,  0, ah, stepy);
            fld(0, 1, "Width",  "cw",  &Wd, 1, aw, stepx);
            fld(1, 1, "Height", "chh", &Hd, 1, ah, stepy);
            cy += (lsz + S(6) + fh2 + S(10)) * 2.0f;

            if (ch) {
                if (Wd < 1) Wd = 1;
                if (Hd < 1) Hd = 1;
                // Height follows width at the art window's ratio, not 1:1.
                if (st.art_lock) { Hd = (int)((float)Wd / kArtAR + 0.5f); if (Hd < 1) Hd = 1; }
                if (Wd > aw) Wd = aw;
                if (Hd > ah) Hd = ah;
                if (X + Wd > aw) X = aw - Wd;
                if (Y + Hd > ah) Y = ah - Hd;
                if (X < 0) X = 0;
                if (Y < 0) Y = 0;
                st.art_u0 = (float)X / aw; st.art_u1 = (float)(X + Wd) / aw;
                st.art_v0 = (float)Y / ah; st.art_v1 = (float)(Y + Hd) / ah;
                st.art_crop = true;
            }
        }

        // ── Presets ──────────────────────────────────────────────────────────
        {
            float px2 = cx0;
            const float chh = ui::skin::DpChipHeight();
            auto preset = [&](const char* id, const char* label) -> bool {
                const float w2 = ui::skin::DpChipWidth(label);
                if (px2 > cx0 && px2 + w2 > cx0 + cw) { px2 = cx0; cy += chh + S(6); }
                ImGui::SetCursorScreenPos(ImVec2(px2, cy));
                const bool hit = ui::skin::DpChip(id, label, false);
                px2 += w2 + S(6);
                return hit;
            };
            if (preset("cp_sq", "Centre Square")) InitCenteredSquareCrop();
            if (preset("cp_full", "Full Image")) {
                st.art_u0 = 0; st.art_v0 = 0; st.art_u1 = 1; st.art_v1 = 1; st.art_crop = true;
            }
            cy += chh + S(16);
        }

        // ── RESULT ───────────────────────────────────────────────────────────
        {
            char outl[32]; std::snprintf(outl, sizeof(outl), "%d x %d", Wd, Hd);
            band("RESULT", outl, theme::HEX_DP_MUTED);

            // The one part of this column that can give: it shrinks before the
            // child has to scroll.
            // pv is the preview's WIDTH; its height is pv / kArtAR, which for a
            // pendulum is shorter than the width. The room check is against the
            // taller of the two so the box never runs past the column's foot.
            float pv = S(122);
            const float room = (body_p.y + body_h) - cy - S(6);
            const float tall = (kArtAR < 1.0f) ? (1.0f / kArtAR) : 1.0f;
            if (pv * tall > room) pv = room / tall;
            if (pv < S(64)) pv = S(64);
            // The preview box is the DESTINATION's shape, not a square. It is
            // the one thing in this dialog that shows what the art will actually
            // look like once it is back in the frame, so a square box here is a
            // square box lying about a rectangular window — which is exactly what
            // Aimer was looking at when he said the result was squished.
            const ImVec2 po(cx0, cy);
            const float  pvw = pv;
            const float  pvh = pv / kArtAR;
            const ImVec2 pq(po.x + pvw, po.y + pvh);
            dl->AddRectFilled(po, pq, theme::U32(theme::HEX_BLACK, 0.85f), S(3));
            dl->AddImage(src, po, pq,
                         ImVec2(st.art_u0, st.art_v0), ImVec2(st.art_u1, st.art_v1));
            dl->AddRect(po, pq, Gold(0.45f), S(3), 0, S(1));

            // A real check, not a decoration: a selection smaller than what it
            // will be written out at is being blown up, and the person should
            // hear it here rather than notice it on the printed card. Measured
            // against BOTH targets now — a pendulum export is 560 x 432, and a
            // 500px-tall selection is fine for it while a 500px-wide one is not.
            const bool upscaled = (Wd < kOutW || Hd < kOutH);
            const ImU32 wc = theme::U32(upscaled ? theme::HEX_AMBER : theme::HEX_DP_OK, 1.0f);
            const float tx = po.x + pv + S(14);
            const float tw2 = cw - pv - S(14);
            dl->AddCircleFilled(ImVec2(tx + S(4), cy + S(10)), S(4), wc, 12);
            if (!upscaled)
                ui::skin::GlowRect(dl, ImVec2(tx, cy + S(6)), ImVec2(tx + S(8), cy + S(14)),
                                   theme::U32(theme::HEX_DP_OK, 0.30f), S(3), S(4));
            char up_msg[80], out_msg[80];
            std::snprintf(up_msg, sizeof(up_msg),
                          "Selection is under %d x %d - it will be upscaled", kOutW, kOutH);
            std::snprintf(out_msg, sizeof(out_msg),
                          "Saved to Expansions/pics/ at %d x %d.", kOutW, kOutH);
            ui::skin::FitTextOneLine(dl, fb, S(13), ImVec2(tx + S(14), cy + S(4)), wc,
                upscaled ? up_msg : "Selection is large enough", tw2 - S(14));
            ui::skin::FitTextOneLine(dl, fb, S(12), ImVec2(tx, cy + S(28)), Dim(1.0f),
                                     out_msg, tw2);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    dl = ImGui::GetWindowDrawList();              // back to the window's list

    ImGui::SetCursorScreenPos(body_p);
    ImGui::Dummy(ImVec2(cavail.x, body_h));

    // ═══ Footer ═══════════════════════════════════════════════════════════════
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddLine(ImVec2(p.x - S(4), p.y), ImVec2(p.x + fw + S(4), p.y), Gold(0.25f), S(1));
        const float by = p.y + S(16);

        ImGui::SetCursorScreenPos(ImVec2(p.x, by));
        if (ui::skin::DpButton("crop_detect", "Detect Card Frame", S(210), foot_bh, false)) {
            if (!AutoCropFullCard(/*announce=*/true))
                Status("That image isn't shaped like a full card - nothing to detect.");
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x + S(210) + S(10), by));
        if (ui::skin::DpButton("crop_reset", "Reset", S(110), foot_bh, false)) {
            st.art_u0 = g_crop_u0; st.art_v0 = g_crop_v0;
            st.art_u1 = g_crop_u1; st.art_v1 = g_crop_v1;
            st.art_crop = g_crop_had;
        }

        const float uw = S(170), cw2 = S(130);
        ImGui::SetCursorScreenPos(ImVec2(p.x + fw - uw, by));
        if (ui::skin::DpButton("crop_use", "Use Crop", uw, foot_bh, true)) {
            st.art_crop = true;
            g_crop_open = false;
            CropSnapReset();
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x + fw - uw - S(12) - cw2, by));
        if (ui::skin::DpButton("crop_cancel", "Cancel", cw2, foot_bh, false)) {
            CropDiscard();      // back the way it was when this window opened
        }
        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(fw, foot_h));
    }
    ImGui::PopFont();
}

// Floating sub-window form, used when the Artwork editor could NOT get its own OS
// window (or while the card editor itself is the in-game overlay).
void RenderArtCropWindow() {
    static bool s_was_open = false;
    if (!g_crop_open || g_crop_external) { s_was_open = false; return; }
    ImGui::SetNextWindowSize(ImVec2(S(940), S(620)), ImGuiCond_FirstUseEver);
    // A floor for the resize: below this the two panes have nothing to show.
    ImGui::SetNextWindowSizeConstraints(ImVec2(S(760), S(500)), ImVec2(FLT_MAX, FLT_MAX));
    // ── Front, on the frame it opens ─────────────────────────────────────────
    //
    // This window is drawn AFTER the editor's, but ImGui orders by focus, not by
    // submission — so an editor window that was clicked most recently sat on top
    // of a crop window that had just appeared. That is Aimer's "sometimes created
    // behind it" in the in-window case. One focus request, on the opening frame
    // only: asking every frame would make the editor unclickable.
    if (!s_was_open) { ImGui::SetNextWindowFocus(); s_was_open = true; }
    ForceOwnViewport();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Col(theme::HEX_DP_PANEL_B, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border,   theme::Col(theme::HEX_DP_GOLD, 0.85f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(16)));
    // Same rule as the control column: the body is sized to the window, so there
    // is nothing to scroll and the wheel must not be eaten.
    const bool vis = ImGui::Begin("Artwork", &g_crop_open,
                                  ImGuiWindowFlags_NoScrollbar |
                                  ImGuiWindowFlags_NoScrollWithMouse);
    if (vis) RenderCropBody();
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    if (!g_crop_open) CropDiscard();    // its own close button: not kept
}

void RenderPreview() {
    // No inner margin: the pane is now sized to exactly this card plus its
    // padding (see RenderBody), so taking another S(2) off here would shrink the
    // card away from the frame that was measured to hug it.
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float maxw = avail.x, maxh = avail.y;
    if (maxw < 32 || maxh < 32) return;
    float cw = std::floor(maxw);
    float ch = std::floor(cw * (1185.0f / 813.0f));
    if (ch > maxh) { ch = std::floor(maxh); cw = std::floor(ch * (813.0f / 1185.0f)); }
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 o(p.x + (avail.x - cw) * 0.5f, p.y + (avail.y - ch) * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(o.x + S(2), o.y + S(3)), ImVec2(o.x + cw + S(2), o.y + ch + S(3)),
                      IM_COL32(0, 0, 0, 90), S(6));
    DrawCard(dl, o, cw);

    // ── Click the ART frame to choose artwork ─────────────────────────────────
    // The same region DrawCard fills with the art (or the "ART" placeholder) is a
    // hit zone, so the picker is reachable straight from the preview rather than
    // only via the "..." button in the form. Uses the SAME lay:: constants and the
    // same pendulum switch DrawCard does, so the zone always tracks the artwork —
    // including when the frame changes shape.
    {
        const ArtWin aw_ = ArtWindow();
        float al = aw_.l, at = aw_.t, ar = aw_.r, ab = aw_.b;
        float chh = cw * (1185.0f / 813.0f);
        ImVec2 amn(o.x + al * cw, o.y + at * chh);
        ImVec2 amx(o.x + ar * cw, o.y + ab * chh);

        ImGui::SetCursorScreenPos(amn);
        ImGui::InvisibleButton("##art_pick_preview", ImVec2(amx.x - amn.x, amx.y - amn.y));
        if (ImGui::IsItemHovered()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            // Faint gold wash + rim so the region reads as clickable.
            dl->AddRectFilled(amn, amx, theme::U32(theme::HEX_DP_GOLD_HI, 0.13f));
            dl->AddRect(amn, amx, theme::U32(theme::HEX_DP_GOLD_HI, 0.67f), 0.0f, 0, S(2.0f));
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            std::string chosen;
            if (BrowseForImageFile(chosen)) {
                std::snprintf(st.art_path, sizeof(st.art_path), "%s", chosen.c_str());
                st.art_crop = false;
                // Same follow-up as the Browse button and drag-and-drop: if the
                // file turns out to be a whole card, crop to its art window.
                g_autocrop_pending = true;
                g_autocrop_since   = ImGui::GetTime();
                Status("Art set: " + fs::path(chosen).filename().string());
            }
        }
    }

    // ── Foil sheen under the pointer ─────────────────────────────────────────
    // A soft diagonal band of light that tracks the mouse across the card, the
    // way a sleeved card catches a lamp as you tilt it. Preview only — the PNG
    // export draws the card through its own path and never sees this.
    {
        const ImVec2 mp = ImGui::GetIO().MousePos;
        const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                          mp.x >= o.x && mp.x <= o.x + cw && mp.y >= o.y && mp.y <= o.y + ch;
        const float sh = ui::skin::Anim(ImGui::GetID("##ce_sheen"), over, 3.5f);
        if (sh > 0.01f) {
            float u = (mp.x - o.x) / cw; if (u < 0) u = 0; if (u > 1) u = 1;
            const float bx   = o.x + (u * 1.5f - 0.25f) * cw;   // band centre along the top edge
            const float skew = ch * 0.35f;                      // lean of the band
            dl->PushClipRect(o, ImVec2(o.x + cw, o.y + ch), true);
            const float widths[3] = { cw * 0.34f, cw * 0.20f, cw * 0.08f };
            const float alphas[3] = { 0.045f, 0.055f, 0.07f };
            for (int k = 0; k < 3; ++k) {
                const float hw = widths[k] * 0.5f;
                dl->AddQuadFilled(ImVec2(bx - hw + skew, o.y),      ImVec2(bx + hw + skew, o.y),
                                  ImVec2(bx + hw - skew, o.y + ch), ImVec2(bx - hw - skew, o.y + ch),
                                  IM_COL32(255, 250, 235, (int)(255.0f * alphas[k] * sh)));
            }
            dl->PopClipRect();
        }
    }

    // Link monsters: clickable arrow slots (toggle each marker on/off).
    if (st.cat == CAT_MONSTER && st.frame == FRAME_LINK) {
        float sc = cw / 813.0f;
        float hs = 84.0f * sc;                 // square hit area per arrow
        ImVec2 save = ImGui::GetCursorScreenPos();
        for (int i = 0; i < 8; ++i) {
            const LinkArrow& m = kLinkArrows[i];
            ImVec2 c(o.x + m.cx * cw, o.y + m.cy * ch);
            ImGui::SetCursorScreenPos(ImVec2(c.x - hs * 0.5f, c.y - hs * 0.5f));
            char id[16]; std::snprintf(id, sizeof(id), "##lm%d", i);
            if (ImGui::InvisibleButton(id, ImVec2(hs, hs))) st.link_markers ^= (int)m.bit;
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        ImGui::SetCursorScreenPos(save);
    }
}


// ── Header: title, status, and the three actions ─────────────────────────────
//
// Was three PLATE buttons (btn_save_cdb / btn_export_png / btn_new_card): art
// carrying its own lettering, which could not follow the palette, could not
// scale with the type, and left an invisible control when a file was missing.
// Same argument as the settings panel's plates, same answer — DpButton.
//
// `chrome` is true for the in-game overlay, which owns its own drag strip and
// close box. The standalone OS window has a real title bar for both, so it draws
// the row without them.
// ── The three header actions, callable from the buttons AND the keyboard ─────
bool CardReady() { return st.name[0] != '\0' && st.passcode > 0 && st.desc[0] != '\0'; }

void DoSaveNow() {
    std::string err;
    if (SaveToCdb(err)) {
        file_scan::Invalidate();   // a new .cdb may have just been created
        card_db::Load();   // refresh the in-memory store so it's playable now
        RefreshLibrary();  // reflect the new/updated card in the browser
        std::string msg = std::string("Saved \"") + (st.name[0] ? st.name : "Unnamed") +
                          "\" -> " + CdbPath();
        if (!g_save_note.empty()) msg += "  [" + g_save_note + "]";
        if (g_script_created) {
            msg += "  +script " + g_script_path;
            if (g_auto_open_script) OpenInEditor(g_script_path);
        }
        g_loaded_code = (uint32_t)st.passcode;
        MarkClean();
        Status(msg);
    } else Status("Save failed: " + err);
}

// Save, but stop and ask first if this passcode already belongs to a DIFFERENT
// card in the target database — REPLACE INTO would otherwise wipe it silently.
void DoSave() {
    if (!CardReady()) {
        Status("Save failed: a card needs a name, a passcode and card text first.");
        return;
    }
    if ((uint32_t)st.passcode != g_loaded_code) {
        for (const auto& e : g_library) {
            if (e.first == (uint32_t)st.passcode) {
                g_ask_kind = ASK_OVERWRITE;
                g_ask_name = e.second.empty() ? std::string("(no name)") : e.second;
                g_ask_open = true;
                return;
            }
        }
    }
    DoSaveNow();
}

void DoExport() {
    try { fs::create_directories(fs::path(card_db::ExpansionsDir()) / "exports"); } catch (...) {}
    std::string fname = (fs::path(card_db::ExpansionsDir()) / "exports/").string();
    if (st.name[0]) {
        for (const char* c = st.name; *c; ++c)
            fname.push_back((*c=='/'||*c=='\\'||*c==':'||*c=='*'||*c=='?'||*c=='"'||*c=='<'||*c=='>'||*c=='|') ? '_' : *c);
    } else if (st.passcode > 0) {
        char pc[16]; std::snprintf(pc, sizeof(pc), "%08d", st.passcode); fname += pc;
    } else {
        fname += "card";
    }
    fname += ".png";
    std::string err;
    if (ExportPng(fname, err)) Status("Exported " + fname);
    else Status("Export failed: " + err);
}

void DoNewNow() {
    ResetState();
    g_loaded_code = 0;
    MarkClean();
    g_form_glide = 0.0f; g_form_target = nullptr;
    Status("New card.");
}
void DoNew() {
    if (IsDirty()) { g_ask_kind = ASK_DISCARD_NEW; g_ask_open = true; return; }
    DoNewNow();
}

void DoLoadNow(uint32_t id) {
    std::string name;
    for (const auto& e : g_library) if (e.first == id) { name = e.second; break; }
    std::string err;
    if (LoadCardFromCdb(id, err)) {
        g_loaded_code = id;
        MarkClean();
        Status("Loaded \"" + name + "\"");
    } else Status("Load failed: " + err);
}
void DoLoad(uint32_t id) {
    if ((uint32_t)st.passcode == id && !IsDirty()) return;      // already showing it
    if (IsDirty()) {
        g_ask_kind = ASK_DISCARD_LOAD; g_ask_load_id = id; g_ask_open = true;
        return;
    }
    DoLoadNow(id);
}

// ── Duplicate ────────────────────────────────────────────────────────────────
// Turn the card in the form into a NEW card with the same fields: a fresh
// passcode nobody in the target database holds, " (Copy)" on the name, and no
// memory of where it was loaded from — so Save writes a second card (and asks
// before replacing anything) instead of quietly overwriting the original.
//
// No discard prompt: nothing is thrown away. Whatever was unsaved before is
// still in the form, still unsaved, and the form is left dirty to say so.
void DoDuplicate() {
    if (g_batch_active) return;
    // The clean snapshot must exist BEFORE the passcode changes. IsDirty takes
    // one lazily on first use, and a snapshot taken after this function ran
    // would call the copy "saved".
    if (!g_clean_init) MarkClean();

    auto taken = [](uint32_t c) {
        if (c == 0 || c == (uint32_t)st.passcode || c == (uint32_t)g_clean.passcode) return true;
        for (const auto& e : g_library) if (e.first == c) return true;
        return false;
    };
    uint32_t code = RandomPasscode();
    for (uint32_t i = 1; i <= 64 && taken(code); ++i)
        code = 10000000u + ((RandomPasscode() + i * 7919u) % 89999999u);
    // Sixty-four collisions in a row means something stranger than bad luck;
    // walk to the next free number rather than hand back a taken one.
    while (taken(code)) code = (code >= 99999998u) ? 10000000u : code + 1u;

    st.passcode = (int)code;
    static const char kSuffix[] = " (Copy)";
    const size_t n = std::strlen(st.name);
    if (n > 0 && n + sizeof(kSuffix) <= sizeof(st.name))
        std::memcpy(st.name + n, kSuffix, sizeof(kSuffix));     // includes the NUL
    g_loaded_code = 0;
    g_form_glide = 0.0f; g_form_target = nullptr;     // back to IDENTITY, where the new name and passcode are
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Duplicated as a new card (passcode %08u) - not saved yet.", code);
    Status(msg);
}

// ── Export All ───────────────────────────────────────────────────────────────
// Every card in the target database, rendered to Expansions/exports/<database>/.
//
// ONE card per frame, never the lot in a loop: a card is a database read, up to
// half a dozen image decodes and an 813x1185 composite, and two hundred of those
// back to back is a window that stops answering for a minute with no way out.
// Spread over frames it shows each card going past in the preview, counts in the
// status line, and can be cancelled.
//
// The form's own State is the workspace — LoadCardFromCdb and ExportPng both
// work on `st`, and teaching them a second target would mean threading a State
// through DrawCard. So the batch borrows it: the card being edited, its clean
// snapshot and its loaded-from passcode are copied aside at the start and copied
// back byte for byte at the end, whether the run finished or was cancelled.
// IsDirty() answers afterwards exactly what it answered before.
//
// Each card gets a frame between being loaded and being exported. The export
// itself does not need it (the assets are forced resident below), but the frame
// lets the preview draw the card, which is the only progress display that shows
// WHAT is being exported rather than how many.
State    g_batch_st, g_batch_clean;
uint32_t g_batch_loaded_code = 0;
bool     g_batch_autocrop    = false;      // g_autocrop_pending as it was found
std::vector<uint32_t> g_batch_ids;         // copied: the library may refresh mid-run
size_t   g_batch_next    = 0;              // index of the next card to load
bool     g_batch_waiting = false;          // a card is loaded and due for export
int      g_batch_done = 0, g_batch_failed = 0;
std::string g_batch_dir, g_batch_err;
std::unordered_map<std::string, int> g_batch_names;   // file stems used so far

// "<sanitised name>.png", or the passcode when there is no usable name. Two
// cards may share a name (alternate arts do); the second would silently replace
// the first's file, so a repeat gets its passcode appended. Compared lower-case
// because the filesystem this runs on does not tell "Kuriboh" from "kuriboh".
std::string BatchFileName() {
    std::string base;
    for (const char* c = st.name; *c; ++c) {
        const unsigned char u = (unsigned char)*c;
        base.push_back((u < 32 || *c=='/'||*c=='\\'||*c==':'||*c=='*'||*c=='?'||*c=='"'||
                        *c=='<'||*c=='>'||*c=='|') ? '_' : *c);
    }
    // Windows drops trailing dots and spaces from a file name, which would make
    // the name written differ from the name asked for.
    while (!base.empty() && (base.back() == ' ' || base.back() == '.')) base.pop_back();
    while (!base.empty() && base.front() == ' ') base.erase(base.begin());
    char pc[16]; std::snprintf(pc, sizeof(pc), "%08d", st.passcode);
    if (base.empty()) base = pc;
    if (g_batch_names.count(LowerStr(base))) base += std::string(" (") + pc + ")";
    g_batch_names[LowerStr(base)] = 1;
    return base + ".png";
}

void BatchFinish(bool cancelled) {
    if (!g_batch_active) return;
    g_batch_active  = false;
    g_batch_waiting = false;
    const int total = (int)g_batch_ids.size();

    // Hand the form back exactly as it was lent.
    std::memcpy((void*)&st,      (const void*)&g_batch_st,    sizeof(State));
    std::memcpy((void*)&g_clean, (const void*)&g_batch_clean, sizeof(State));
    g_clean_init  = true;
    g_loaded_code = g_batch_loaded_code;
    g_autocrop_pending = g_batch_autocrop;
    g_autocrop_since   = ImGui::GetTime();
    PrewarmAssets();           // the restored card's frame may have been evicted

    char head[96];
    if (cancelled)
        std::snprintf(head, sizeof(head), "Export cancelled - %d of %d card%s written to ",
                      g_batch_done, total, total == 1 ? "" : "s");
    else
        std::snprintf(head, sizeof(head), "Exported %d card%s to ",
                      g_batch_done, g_batch_done == 1 ? "" : "s");
    std::string msg = head + g_batch_dir;
    if (g_batch_failed > 0)
        msg += "  -  " + std::to_string(g_batch_failed) + " failed (" + g_batch_err + ")";
    Status(msg);

    g_batch_ids.clear();
    g_batch_names.clear();
}

void BatchCancel() { BatchFinish(/*cancelled=*/true); }

void BatchBegin() {
    if (g_batch_active) return;
    if (g_library.empty()) {
        Status("Nothing to export - the target database has no cards.");
        return;
    }
    const std::string stem = fs::path(CdbPath()).stem().string();
    const fs::path dir = fs::path(card_db::ExpansionsDir()) / "exports" / stem;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (!fs::is_directory(dir, ec)) {
        Status("Export failed: cannot create " + dir.string());
        return;
    }
    g_batch_dir = dir.string();

    // The crop window edits st.art_* live; left open it would be editing
    // whichever card the batch happened to be on.
    g_crop_open = false; CropSnapReset();

    if (!g_clean_init) MarkClean();      // what IsDirty() would have done itself
    std::memcpy((void*)&g_batch_st,    (const void*)&st,      sizeof(State));
    std::memcpy((void*)&g_batch_clean, (const void*)&g_clean, sizeof(State));
    g_batch_loaded_code = g_loaded_code;
    g_batch_autocrop    = g_autocrop_pending;
    g_autocrop_pending  = false;

    g_batch_ids.clear();
    g_batch_ids.reserve(g_library.size());
    for (const auto& e : g_library) g_batch_ids.push_back(e.first);
    g_batch_names.clear();
    g_batch_next = 0;
    g_batch_done = g_batch_failed = 0;
    g_batch_err.clear();
    g_batch_waiting = false;
    g_batch_active  = true;
}

// One step per frame, from the top of RenderBody: export the card loaded last
// frame, then load the next one for this frame's preview to draw.
void BatchStep() {
    if (!g_batch_active) return;

    if (g_batch_waiting) {
        g_batch_waiting = false;
        // Everything DrawCard will ask for, resident NOW. ExportPng forces the
        // frame base, the orb and the art itself; the pips, the property icon
        // and the Link overlays go through plain GetExternal, which may answer
        // "not yet" for an image a worker is still decoding — and "not yet" in
        // a one-shot render is a card exported without its level stars.
        const std::string icon = PropIconPath();
        if (!icon.empty()) textures::GetExternalNow(icon.c_str());
        if (st.cat == CAT_MONSTER && st.frame == FRAME_LINK) {
            textures::GetExternalNow("assets/cardgen/link_arrows_color.png");
            textures::GetExternalNow("assets/cardgen/link_top.png");
        } else if (st.cat == CAT_MONSTER) {
            textures::GetExternalNow(st.frame == FRAME_XYZ ? "assets/cardgen/pips/rank.png"
                                                           : "assets/cardgen/pips/level.png");
        }
        // A card with no raw artwork falls back to its composed picture, which
        // LoadCardFromCdb flags for un-framing. Normally RenderBody does that a
        // few frames later, once the image has decoded — and DrawCard hides the
        // art until then. Decode it and crop it here, so the export has both.
        if (st.art_path[0]) textures::GetExternalNow(st.art_path);
        if (g_autocrop_pending) {
            AutoCropFullCard(/*announce=*/false);
            g_autocrop_pending = false;
        }

        // Joined as strings, like DoExport: a card name is UTF-8 and fs::path
        // would read it as the system code page.
        const std::string file = g_batch_dir + "/" + BatchFileName();
        std::string err;
        if (ExportPng(file, err)) ++g_batch_done;
        else {
            ++g_batch_failed;
            if (g_batch_err.empty()) g_batch_err = err;
        }
    }

    while (g_batch_next < g_batch_ids.size()) {
        const uint32_t id = g_batch_ids[g_batch_next++];
        std::string err;
        if (LoadCardFromCdb(id, err)) {
            // So the header does not pulse "UNSAVED CHANGES" over cards that
            // came straight out of the database. The user's own snapshot is
            // safe in g_batch_clean and goes back at the end.
            MarkClean();
            g_batch_waiting = true;
            break;
        }
        // Deleted from the database since the run began, most likely. Count it
        // and move on; one missing row should not stop the other two hundred.
        ++g_batch_failed;
        if (g_batch_err.empty()) g_batch_err = err;
    }
    if (!g_batch_waiting) BatchFinish(/*cancelled=*/false);
}

void HeaderRow(bool chrome, bool& want_close, ImVec2& drag_delta) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();
    ImFont* fb = fonts::Body  ? fonts::Body  : ImGui::GetFont();

    const float tsz = S(21), ssz = S(12);
    const float head_h = tsz + S(5) + ssz;
    const float bh = S(34);
    const ImVec2 p  = ImGui::GetCursorScreenPos();
    const float  fw = ImGui::GetContentRegionAvail().x;

    // What still has to happen before a save can work. The mockup's line, and it
    // is the honest one: a card with no name and no passcode cannot be written.
    const bool name_ok = (st.name[0] != '\0');
    const bool code_ok = (st.passcode > 0);
    const bool text_ok = (st.desc[0] != '\0');
    // Card text counts now (the updated mockup's rule). A card saved with no
    // text reads as a bug in the duel rather than as a card somebody meant to
    // leave blank — and the third dot was already sitting there telling you.
    const bool ready   = name_ok && code_ok && text_ok;

    const float xbw   = chrome ? S(28) : 0.0f;
    // Four actions now (Duplicate joined them), so each gave up a little width:
    // 190/140/120 became 176/124/108, and the row grew by eighty points rather
    // than by a whole button. DpButton fits its caption to the plate, so the
    // narrower ones still read.
    float save_w = S(176), exp_w = S(124), new_w = S(108), dup_w = S(112);
    float bgap = S(10);
    // They are laid out from the right edge, and at full width they need some
    // 560 points: a narrower window used to slide them over the CARD MAKER
    // title. Whatever room the title leaves is shared out in proportion
    // instead (the captions shrink with their plates), down to a floor.
    {
        const float want  = save_w + exp_w + new_w + dup_w + bgap * 3.0f;
        const float title = ui::skin::TrackedTextWidth(fh, tsz, "CARD MAKER", S(4.0f));
        const float room  = fw - title - S(24) - (chrome ? xbw + S(10) : 0.0f);
        if (room < want) {
            float k = room / want;
            if (k < 0.55f) k = 0.55f;
            save_w *= k; exp_w *= k; new_w *= k; dup_w *= k; bgap *= k;
        }
    }
    const float btn_total = save_w + exp_w + new_w + dup_w + bgap * 3.0f
                          + (chrome ? xbw + S(10) : 0.0f);
    // While Export All is borrowing the form, none of these may touch it.
    const bool busy = g_batch_active;

    // The drag strip is everything the buttons do not need. Submitted FIRST so
    // the buttons, submitted after, win the hover test where they overlap it.
    if (chrome) {
        float drag_w = fw - btn_total - S(12);
        if (drag_w < S(40)) drag_w = S(40);
        ImGui::InvisibleButton("##ce_drag", ImVec2(drag_w, head_h));
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f))
            drag_delta = ImGui::GetIO().MouseDelta;
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }

    ui::skin::TrackedText(dl, fh, tsz, p, theme::U32(theme::HEX_DP_INK, 1.0f),
                          "CARD MAKER", S(4.0f));
    // ── The pre-save checks live HERE ────────────────────────────────────────
    //
    // They were a 106-point panel in the right column saying, at length, what
    // this line was already saying in a sentence — and that duplication was
    // being paid for in the one place the editor had none to spare: the card is
    // HEIGHT-limited in that column, so every point the panel took came
    // straight off the preview. Three dots on a line that already existed cost
    // nothing, and the card and the library split the 106 points between them.
    {
        struct Chk { bool ok; const char* label; };
        const Chk checks[3] = {
            { name_ok, "Name" }, { code_ok, "Passcode" }, { text_ok, "Text" },
        };
        float cx = p.x;
        const float cy = p.y + tsz + S(5) + ssz * 0.5f;
        // The buttons own the right end of this row, so the indicators stop
        // before them rather than sliding underneath — the header is the one
        // place in the editor where two things are laid out from opposite edges.
        const float cx_max = p.x + fw - btn_total - S(20);
        for (const Chk& c : checks) {
            if (cx > cx_max) break;
            const ImU32 col = theme::U32(c.ok ? theme::HEX_DP_OK : theme::HEX_DP_DANGER, 1.0f);
            dl->AddCircleFilled(ImVec2(cx + S(4), cy), S(4), col, 12);
            if (c.ok)
                ui::skin::GlowRect(dl, ImVec2(cx, cy - S(4)), ImVec2(cx + S(8), cy + S(4)),
                                   theme::U32(theme::HEX_DP_OK, 0.30f), S(3), S(4));
            char up[24]; ui::skin::UpperCaption(c.label, up, sizeof(up));
            const float lw = ui::skin::TrackedTextWidth(fb, ssz, up, S(1.6f));
            ui::skin::TrackedText(dl, fb, ssz, ImVec2(cx + S(14), cy - ssz * 0.5f),
                                  col, up, S(1.6f));
            cx += S(14) + lw + S(18);
        }
        // Only when all three are green, and only then. A line that always says
        // something says nothing.
        if (ready && cx < cx_max) {
            ui::skin::TrackedText(dl, fb, ssz, ImVec2(cx, cy - ssz * 0.5f),
                                  theme::U32(theme::HEX_DP_OK, 1.0f),
                                  "-  READY TO SAVE", S(1.6f));
            cx += ui::skin::TrackedTextWidth(fb, ssz, "-  READY TO SAVE", S(1.6f)) + S(18);
        }
        // Work that exists only in this window says so, with a slow pulse — the
        // answer to "did I save that?" without having to remember.
        if (IsDirty() && cx < cx_max) {
            const float pulse = 0.70f + 0.30f * (float)std::sin(ImGui::GetTime() * 3.2);
            dl->AddCircleFilled(ImVec2(cx + S(4), cy), S(3.5f),
                                theme::U32(theme::HEX_DP_GOLD_HI, pulse), 12);
            ui::skin::TrackedText(dl, fb, ssz, ImVec2(cx + S(14), cy - ssz * 0.5f),
                                  theme::U32(theme::HEX_DP_GOLD_HI, 1.0f),
                                  "UNSAVED CHANGES", S(1.6f));
        }
    }

    float bx = p.x + fw;
    const float by = p.y + head_h - bh;

    if (chrome) {
        bx -= xbw;
        const ImVec2 a(bx, by + (bh - xbw) * 0.5f), b(a.x + xbw, a.y + xbw);
        ImGui::SetCursorScreenPos(a);
        ImGui::InvisibleButton("##ce_x", ImVec2(xbw, xbw));
        const bool hot = ImGui::IsItemHovered();
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) want_close = true;
        if (hot) dl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_GOLD_HI, 0.08f), S(2));
        dl->AddRect(a, b, theme::U32(theme::HEX_DP_GOLD, hot ? 1.0f : 0.35f), S(2), 0, S(1));
        const ImU32 gc = theme::U32(hot ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_GOLD, 1.0f);
        const float d = xbw * 0.26f;
        const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        dl->AddLine(ImVec2(c.x - d, c.y - d), ImVec2(c.x + d, c.y + d), gc, S(1.4f));
        dl->AddLine(ImVec2(c.x - d, c.y + d), ImVec2(c.x + d, c.y - d), gc, S(1.4f));
        bx -= S(10);
    }

    // 1) SAVE TO DATABASE — the primary action, so it wears the red plate. Lit
    //    only when the card can actually be written; a save that fails on a
    //    missing name is a button that should not have been pressable.
    bx -= save_w;
    ImGui::SetCursorScreenPos(ImVec2(bx, by));
    const bool can_save = ready && !busy;
    if (!can_save) ImGui::BeginDisabled();
    if (ui::skin::DpButton("ce_save", "Save to Database", save_w, bh, true) && can_save)
        DoSave();
    if (!can_save) ImGui::EndDisabled();

    // 2) EXPORT PNG — works on whatever is in the preview right now; no .cdb save
    //    or even an ID/name required (falls back to the passcode, else "card").
    bx -= exp_w + bgap;
    ImGui::SetCursorScreenPos(ImVec2(bx, by));
    if (busy) ImGui::BeginDisabled();
    if (ui::skin::DpButton("ce_export", "Export PNG", exp_w, bh, false) && !busy) DoExport();

    // 3) DUPLICATE — the card in the form, as a new card.
    bx -= dup_w + bgap;
    ImGui::SetCursorScreenPos(ImVec2(bx, by));
    if (ui::skin::DpButton("ce_dup", "Duplicate", dup_w, bh, false) && !busy) DoDuplicate();

    // 4) NEW CARD
    bx -= new_w + bgap;
    ImGui::SetCursorScreenPos(ImVec2(bx, by));
    if (ui::skin::DpButton("ce_new", "New Card", new_w, bh, false) && !busy) DoNew();
    if (busy) ImGui::EndDisabled();

    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(fw, head_h + S(12)));
    const float ry = p.y + head_h + S(9);
    dl->AddLine(ImVec2(p.x - S(4), ry), ImVec2(p.x + fw + S(4), ry),
                theme::U32(theme::HEX_DP_GOLD, 0.25f), S(1));
}

} // anonymous namespace

// ── An auxiliary OS window lays out at ITS OWN size ──────────────────────────
//
// theme::g_ui_scale is ONE global, set once a frame in App::BeginFrame from the
// MAIN window's height. The Card Editor and the Artwork window are separate OS
// windows with their own sizes and their own ImGui contexts — and they were both
// drawing at the game window's scale.
//
// On a 1080-tall game window that scale is 1.5, so a 640-tall Artwork window was
// laying out every S() value about 1.7x too large for itself: buttons wider than
// the row that holds them, a result panel taller than the space under it. That
// is the whole of "the crop window is very weird when small sized" — nothing was
// mis-measured, it was measured against the wrong window.
//
// Set from this window, restored on the way out. RAII because the bodies below
// have early returns.
struct AuxScale {
    float prev_;
    float prev_font_;
    explicit AuxScale(const ImVec2& disp)
        : prev_(theme::g_ui_scale), prev_font_(ImGui::GetIO().FontGlobalScale) {
        theme::SetUIScaleFromWindow(disp.x, disp.y);
        // The player's own Interface Scale still applies, exactly as it does to
        // the main window — see App::BeginFrame, which this mirrors.
        const float k = settings::UiScaleFactor();
        if (k != 1.0f) {
            float s = theme::g_ui_scale * k;
            if (s < 0.60f) s = 0.60f;
            if (s > 3.30f) s = 3.30f;
            theme::g_ui_scale = s;
        }
        ImGui::GetIO().FontGlobalScale = theme::g_ui_scale / theme::UI_SCALE;
    }
    ~AuxScale() {
        theme::g_ui_scale = prev_;
        ImGui::GetIO().FontGlobalScale = prev_font_;
    }
    AuxScale(const AuxScale&) = delete;
    AuxScale& operator=(const AuxScale&) = delete;
};

// ── Public API ───────────────────────────────────────────────────────────────
bool g_external = false;   // true while the editor is shown in its own OS window

// The editor's actual content (toolbar + form + preview), drawn into whatever
// window/child is currently open. Shared by the in-game panel and the standalone window.
void RenderBody() {
    // A newly chosen file gets one look per frame until its texture exists, then
    // the flag is cleared whichever way the answer went. Bounded by the decode
    // itself — GetExternal either has the image or is loading it — so this cannot
    // spin: the first frame with real dimensions ends it.
    PollLibraryFreshness();

    // Export All advances by one card here, before anything reads the form: the
    // rest of this frame then draws one consistent card.
    BatchStep();

    // ── Keyboard ─────────────────────────────────────────────────────────────
    // The things done most often, without leaving the keys. Held off while a
    // prompt is up so a shortcut cannot act behind a question, and while Export
    // All has the form on loan (only Find is harmless then).
    {
        const ImGuiIO& kio = ImGui::GetIO();
        if (kio.KeyCtrl && !kio.KeyAlt && !kio.KeyShift && !g_ask_open && !g_exit_ask &&
            ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            if (!g_batch_active) {
                if (ImGui::IsKeyPressed(ImGuiKey_S, false)) DoSave();
                if (ImGui::IsKeyPressed(ImGuiKey_N, false)) DoNew();
                if (ImGui::IsKeyPressed(ImGuiKey_E, false)) DoExport();
                if (ImGui::IsKeyPressed(ImGuiKey_D, false)) DoDuplicate();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F, false)) g_lib_focus = true;
        }
    }

    KeepArtFitOnReshape();

    if (g_batch_active) {
        // The batch un-frames each card's art itself, synchronously, the frame
        // it exports it (see BatchStep). Doing it here as well would announce
        // "Full card detected" in the status line once per card.
    } else if (g_autocrop_pending && st.art_path[0]) {
        int aw = 0, ah = 0;
        textures::GetExternal(st.art_path, &aw, &ah);
        if (aw > 0 && ah > 0) {
            // The crop is the editor's own doing, not the user's: a card that was
            // unchanged when its picture finished decoding is unchanged after.
            const bool was_dirty = IsDirty();
            AutoCropFullCard(/*announce=*/true);
            if (!was_dirty) MarkClean();
            g_autocrop_pending = false;
        } else if (ImGui::GetTime() - g_autocrop_since > 4.0) {
            // The art is HIDDEN while this flag is up (see drawArt), so a file
            // that never decodes must not hide it forever. Give up after four
            // seconds and let whatever the loader has through.
            g_autocrop_pending = false;
        }
    } else if (g_autocrop_pending) {
        g_autocrop_pending = false;      // art cleared before it ever decoded
    }

    // The scrollbars are the design port's, for EVERY child below — the form,
    // the library, and anything added later. Pushed once here rather than around
    // each child: styling only the form is what left the library wearing the
    // game's crimson grab at ImGui's stock 14px, a red sliver on the panel edge.
    // A scrollbar you can SEE and can hit. S(8) at a third-alpha gold was a
    // hairline the eye skated over and the mouse missed — it was styled down to
    // stop it reading as a stray red rule, and overshot into invisible. S(13)
    // with a lit track and a solid grab: still the design port's gold, but a
    // control rather than a decoration.
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,         ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,       ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered,ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg,             ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,    S(12.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, S(5.0f));

    HeaderRow(g_chrome_hdr, g_want_close, g_drag_accum);

    // ── Two columns: the form, and the preview stack ─────────────────────────
    //
    // The mockup puts the card, the pre-save checks and the library together on
    // the right — one column that answers "what am I making, and is it ready".
    // The form scrolls; the right column does not, because a preview you have to
    // scroll to is a preview you stop looking at.
    ImVec2 bodyAvail = ImGui::GetContentRegionAvail();
    const float status_h = S(22);
    const float body_h   = bodyAvail.y - status_h;

    // ── The right column is derived from the CARD, not the other way round ───
    //
    // It was a fraction of the window width, and the card was then squeezed into
    // whatever HEIGHT was left after a fixed reservation for the checks and the
    // library. That gets both halves wrong at once, which is exactly what Aimer's
    // screenshot shows: a card too small for its column (a wide strip of nothing
    // beside it) and a library crushed to two clipped rows.
    //
    // A card has ONE degree of freedom — 813:1185 — so the honest order is:
    // decide how much height the card can have, derive its width from that, and
    // make the column that wide. A short window then yields a smaller card AND a
    // narrower column, and the form gets the width back instead of staring at a
    // gap. That is the "doesn't resize down well" complaint, and it is the same
    // aspect-first clamp the detached settings window uses.
    // ── Where the height goes ────────────────────────────────────────────────
    //
    // The card is HEIGHT-limited in this column, so "make the card bigger" and
    // "make the library bigger" are the same 300 pixels asked for twice. Rather
    // than rob one for the other, the space comes out of the two things that
    // were spending it badly:
    //
    //   • The checks panel was a 106-point box for three one-line answers. It is
    //     one compact row now — the same three answers, a third of the height.
    //   • The library's rows were 30 points each behind a 61-point header, so a
    //     150-point list showed two and a half rows. Tighter rows and a tighter
    //     header put four or five in the same space.
    //
    // Both halves of Aimer's complaint get better out of that, and neither is paid
    // for by the other.
    const float pv_head   = S(13) + S(6);                  // "LIVE PREVIEW" + gap
    const float lib_row   = S(30);                         // was 26 — the ids were cramped
    const float lib_head  = S(13) + S(8) + S(30) + S(8);   // title, then the search row
    // FIVE rows, not seven. The reservation is what the card's height is taken
    // from, so asking for seven costs the preview about eighty points and buys
    // rows the leftover was going to provide anyway — the list gets whatever the
    // card does not use, which at most window sizes is already five or six.
    // Five keeps the card exactly where round 199 put it and still makes the
    // list half again as tall as it was.
    const float lib_min   = lib_row * 5.0f + S(8);
    const float card_pad  = S(2);

    // The gaps between the four blocks are PUSHED below (ItemSpacing in the right
    // child), so they are a known quantity here rather than whatever the global
    // theme's raw-pixel spacing happens to be — which is the sort of unaccounted
    // term that makes a budget miss by thirty pixels and clip the last row.
    const float rgap = S(8);
    float card_h = body_h - pv_head - lib_head - lib_min - rgap * 3.0f;
    float card_w = card_h * (813.0f / 1185.0f);

    float right_w = card_w + card_pad * 2.0f;
    // S(260), not S(330). The floor exists so a library row stays readable, and
    // every point of it ABOVE what the card needs is a dead strip beside the
    // card — which is the other half of "not using up enough space".
    const float rw_min = S(240);
    const float rw_max = bodyAvail.x * 0.46f;
    if (right_w < rw_min) right_w = rw_min;
    if (right_w > rw_max) right_w = rw_max;
    // If either clamp bit, the card follows the WIDTH instead — the proportion is
    // the fixed quantity in both directions.
    if (card_w > right_w - card_pad * 2.0f) {
        card_w = right_w - card_pad * 2.0f;
        card_h = card_w * (1185.0f / 813.0f);
    }
    if (card_h < S(200)) { card_h = S(200); card_w = card_h * (813.0f / 1185.0f); }
    // Whole pixels, and the SAME integer for both: the card is drawn from a float
    // and its pane laid out from the same float, but ImGui rounds child
    // coordinates — so a pane at x.4 and a card at x.4 can land a pixel apart,
    // and the frame sits near the card's edge rather than on it.
    card_w = std::floor(card_w);
    card_h = std::floor(card_h);

    const float form_w = bodyAvail.x - right_w - S(16);

    // AlwaysVerticalScrollbar: without it the bar appears and disappears as the
    // form's height changes (the Monster block, Pendulum, the string table), and
    // every appearance narrows GetContentRegionAvail — which re-derives every
    // column and moves every dropdown. Reserving it always costs a few pixels
    // and makes the layout stop breathing.
    // The scrollbar is the design port's, not the global theme's. Left alone it
    // inherited the game's crimson grab at ImGui's stock 14px width, and in the
    // screenshot that reads as a red rule ruled down the middle of the editor —
    // a divider nobody drew.
    ImGui::BeginGroup();
    // ── Section jump bar ─────────────────────────────────────────────────────
    // The form is one long scroll; these chips are its table of contents. The
    // lit one is where you are, a click glides to that section.
    const float nav_h = S(34);
    {
        struct Nav { const char* label; const char* title; };
        static const Nav kNav[] = {
            { "Identity", "IDENTITY" }, { "Type", "CARD TYPE" }, { "Stats", "MONSTER" },
            { "Pendulum", "PENDULUM" }, { "Text", "CARD TEXT" },
            { "Artwork", "ARTWORK & PRINT" }, { "Advanced", "ADVANCED" },
        };
        // Current section = the last one whose band has scrolled to the top.
        const char* cur = nullptr;
        // Only bands that have a chip count, so the sub-sections inside
        // Advanced keep "Advanced" lit rather than lighting nothing.
        for (const SecMark& m : g_secs) {
            if (m.y > g_form_scroll + g_form_view_h * 0.38f + S(48)) continue;
            for (const Nav& n : kNav)
                if (std::strcmp(m.title, n.title) == 0) { cur = n.title; break; }
        }
        if (!cur) cur = "IDENTITY";
        if (g_form_target) {
            // Moved since the glide landed, and not by the glide: the hand
            // (scrollbar drag, keyboard) has taken over.
            if (g_form_glide < 0.0f && std::fabs(g_form_scroll - g_form_rest) > 2.0f)
                g_form_target = nullptr;
            else
                cur = g_form_target;
        }
        // A TAB STRIP — words on a rule, the current one underlined in gold.
        // Deliberately not pills: the form below is full of pills that are
        // toggles (frame, abilities), and navigation must not look like one.
        const ImVec2 np = ImGui::GetCursorScreenPos();
        ImDrawList* ndl = ImGui::GetWindowDrawList();
        ImFont* nf = fonts::Label ? fonts::Label : ImGui::GetFont();
        const float nsz = S(12.5f), ntrack = S(2.4f);
        const float rule_y = np.y + nav_h - S(8);
        const float strip_w = form_w - S(13);
        ndl->AddLine(ImVec2(np.x, rule_y), ImVec2(np.x + strip_w, rule_y),
                     theme::U32(theme::HEX_DP_GOLD, 0.20f), S(1));
        float nx = np.x;
        for (const Nav& n : kNav) {
            bool present = false;
            for (const SecMark& m : g_secs)
                if (std::strcmp(m.title, n.title) == 0) { present = true; break; }
            if (!present) continue;
            char up[24]; ui::skin::UpperCaption(n.label, up, sizeof(up));
            const float tw3 = ui::skin::TrackedTextWidth(nf, nsz, up, ntrack);
            const float iw3 = tw3 + S(26);
            if (nx + iw3 > np.x + strip_w) break;
            ImGui::SetCursorScreenPos(ImVec2(nx, np.y));
            char nid[32]; std::snprintf(nid, sizeof(nid), "##ce_nav_%s", n.label);
            ImGui::InvisibleButton(nid, ImVec2(iw3, nav_h - S(8)));
            const bool hot = ImGui::IsItemHovered();
            const bool act = cur && std::strcmp(cur, n.title) == 0;
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const float ht3 = ui::skin::Anim(ImGui::GetItemID(), hot);
            const float at3 = ui::skin::Anim(ImGui::GetItemID() ^ 0x7u, act);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                g_form_jump = n.title;
                if (std::strcmp(n.title, "ADVANCED") == 0) g_adv_open = true;
                // A folded plate opens when it is jumped to. Done here, before
                // RenderForm runs this frame, so the glide below measures the
                // form with the section already at its full height.
                ExpandSection(n.title);
            }
            if (ht3 > 0.0f)
                ndl->AddRectFilled(ImVec2(nx, np.y + S(1)), ImVec2(nx + iw3, rule_y),
                                   theme::U32(theme::HEX_DP_GOLD_HI, 0.06f * ht3), S(3),
                                   ImDrawFlags_RoundCornersTop);
            const ImU32 tc = ui::skin::LerpCol(
                ui::skin::LerpCol(theme::U32(theme::HEX_DP_MUTED, 1.0f),
                                  theme::U32(theme::HEX_DP_INK, 1.0f), ht3),
                theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), at3);
            ui::skin::TrackedText(ndl, nf, nsz,
                                  ImVec2(nx + S(13), np.y + (nav_h - S(8) - nsz) * 0.5f),
                                  tc, up, ntrack);
            if (at3 > 0.0f) {
                const float cx3 = nx + iw3 * 0.5f, hw3 = (iw3 * 0.5f - S(6)) * at3;
                ndl->AddRectFilled(ImVec2(cx3 - hw3, rule_y - S(1.5f)),
                                   ImVec2(cx3 + hw3, rule_y + S(1)),
                                   theme::U32(theme::HEX_DP_GOLD_HI, at3), S(1));
            }
            nx += iw3;
        }
        ImGui::SetCursorScreenPos(np);
        ImGui::Dummy(ImVec2(form_w, nav_h));
    }
    ImGui::BeginChild("##ce_form", ImVec2(form_w, body_h - nav_h - ImGui::GetStyle().ItemSpacing.y),
                      false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
    g_in_form = true;
    g_secs_build.clear();
    // During Export All the form shows each card as it goes past, but every
    // field in it belongs to a card that is about to be replaced — and the
    // database picker would change which file the batch is reading. Read-only
    // until the run ends. (Captured, not re-read: the pair must match even if
    // the flag changed in between.)
    const bool form_locked = g_batch_active;
    if (form_locked) ImGui::BeginDisabled();
    RenderForm();
    if (form_locked) ImGui::EndDisabled();
    g_in_form = false;
    g_secs.swap(g_secs_build);
    if (g_form_jump) {
        g_form_target = g_form_jump;
        g_form_glide  = 0.0f;               // re-aimed just below
        g_form_jump = nullptr;
    }
    // Aim at where the section is THIS frame, not where it was on the click:
    // a plate opening, art arriving or text wrapping above it moves it while
    // the glide is under way, and a fixed goal would stop short or overshoot.
    if (g_form_target && g_form_glide >= 0.0f)
        for (const SecMark& m : g_secs)
            if (std::strcmp(m.title, g_form_target) == 0) {
                g_form_glide = m.y - S(4) > 0.0f ? m.y - S(4) : 0.0f;
                break;
            }
    if (g_form_target && ImGui::GetIO().MouseWheel != 0.0f && ImGui::IsWindowHovered())
        g_form_target = nullptr;            // the wheel hands the tabs back to the scroll
    if (g_form_glide < 0.0f) g_form_glide_wait = 0;
    if (g_form_glide >= 0.0f) {
        const float max_y = ImGui::GetScrollMaxY();
        const float goal  = g_form_glide > max_y ? max_y : g_form_glide;
        const float cur_y = ImGui::GetScrollY();
        g_form_rest = goal;
        if (ImGui::GetIO().MouseWheel != 0.0f) g_form_glide = -1.0f;   // the hand wins
        else if (max_y <= 0.0f && g_form_glide > 0.0f && ++g_form_glide_wait < 4) {
            // Not laid out yet (first frame): keep the request for next frame.
            // A few frames at most — a form short enough to fit the view never
            // gets a scroll range, and waiting for one kept the glide (and the
            // lit tab) pending for ever, then fired it when a plate opened.
        } else if (max_y <= 0.0f) {
            ImGui::SetScrollY(0.0f);
            g_form_glide = -1.0f;
            g_form_rest  = 0.0f;
        } else {
            float k = ImGui::GetIO().DeltaTime * 13.0f;
            if (k > 1.0f) k = 1.0f;
            // Scroll is kept in whole pixels: always move at least one, or the
            // last few would be rounded away and the glide would never finish.
            float step = (goal - cur_y) * k;
            if (std::fabs(step) < 1.0f) step = (goal > cur_y) ? 1.0f : -1.0f;
            if (std::fabs(goal - cur_y) <= 1.5f) { ImGui::SetScrollY(goal); g_form_glide = -1.0f; }
            else                                   ImGui::SetScrollY(cur_y + step);
        }
    }
    g_form_scroll = ImGui::GetScrollY();
    g_form_view_h = (ImGui::GetScrollY() > 1.0f) ? ImGui::GetWindowSize().y : 0.0f;
    ImGui::EndChild();
    ImGui::EndGroup();

    // BETWEEN the form and the preview, deliberately.
    //
    // The form is where the card's type, attribute and property change, and the
    // preview beside it is what draws them. Prewarming here means a change made
    // THIS frame is already queued on a worker before anything asks for the
    // image, so the streamer's pending check takes over and the render thread
    // never decodes an 813x1185 frame base inline — which is exactly what Aimer's
    // log caught: a SYNC load of ritual.png the moment he switched frame.
    PrewarmAssets();

    ImGui::SameLine(0, S(16));

    // NoScrollWithMouse as well as NoScrollbar. The column's contents are sized
    // to fit it exactly, so there is nothing to scroll — but ImGui still ATE the
    // wheel here and nudged the child by a pixel or two against its own zero
    // scroll range, which is the jitter Aimer saw. A column that cannot scroll
    // should not answer the wheel at all; the event now falls through.
    ImGui::BeginChild("##ce_right", ImVec2(right_w, body_h), false,
                      ImGuiWindowFlags_NoScrollbar |
                      ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(14.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(8), rgap));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();
        ImFont* fb = fonts::Body  ? fonts::Body  : ImGui::GetFont();
        const float rw = ImGui::GetContentRegionAvail().x;

        // ── LIVE PREVIEW ─────────────────────────────────────────────────────
        // The card itself is DrawCard, untouched: the genuine frame bases,
        // attribute orbs, level pips and card fonts out of assets/cardgen/.
        // Aimer's instruction for this round was explicit — the mockup's CSS
        // gradients were a mockup, and the real frames stay.
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float hsz = S(13);
            ui::skin::TrackedText(dl, fh, hsz, p, theme::U32(theme::HEX_DP_GOLD, 1.0f),
                                  "LIVE PREVIEW", S(3.1f));
            // "x", not U+00D7 — the body atlas has no multiplication sign, and
            // "560 ?? 816" is what asking for one looks like.
            char dim[24]; std::snprintf(dim, sizeof(dim), "%d x %d", g_export_w, g_export_h);
            const float dw = ui::skin::TrackedTextWidth(fb, S(12), dim, S(1.0f));
            ui::skin::TrackedText(dl, fb, S(12), ImVec2(p.x + rw - dw, p.y + S(1)),
                                  theme::U32(theme::HEX_DP_DIM, 1.0f), dim, S(1.0f));
            ImGui::Dummy(ImVec2(rw, hsz + S(8)));
        }

        // Sizes settled by RenderBody above; nothing is re-derived here. Two
        // places computing one card size is how the pane and the card end up a
        // few pixels apart.
        const float pad = card_pad;
        if (rw > card_w + pad * 2.0f)
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (rw - card_w - pad * 2.0f) * 0.5f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Col(theme::HEX_BLACK, 0.30f));
        ImGui::PushStyleColor(ImGuiCol_Border,  theme::Col(theme::HEX_DP_GOLD, 0.28f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
        ImGui::BeginChild("##ce_preview", ImVec2(card_w + pad * 2.0f, card_h + pad * 2.0f), true);
        // The preview's click zones (pick artwork, toggle Link arrows) write to
        // the card; while Export All runs that card is not the user's.
        const bool pv_locked = g_batch_active;
        if (pv_locked) ImGui::BeginDisabled();
        RenderPreview();
        if (pv_locked) ImGui::EndDisabled();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);

        // ── LIBRARY ──────────────────────────────────────────────────────────
        // Moved out of the form (round 198). It is not a field of the card being
        // made; it is how you pick a DIFFERENT card to edit, which belongs beside
        // the preview with the rest of "what am I looking at".
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float hsz = S(13);
            ui::skin::TrackedText(dl, fh, hsz, p, theme::U32(theme::HEX_DP_GOLD, 1.0f),
                                  "LIBRARY", S(3.1f));
            // Shown/total while a filter is narrowing the list, so an empty
            // list reads as "nothing matches" rather than "nothing here".
            char cnt[48];
            {
                const std::string fq = LowerStr(g_lib_filter);
                int shown = 0;
                for (auto& e : g_library) {
                    if (g_lib_kind != 0) {
                        auto ti = g_lib_type.find(e.first);
                        const uint32_t ty = ti == g_lib_type.end() ? 0u : ti->second;
                        const uint32_t want = g_lib_kind == 1 ? TYPE_MONSTER
                                            : (g_lib_kind == 2 ? TYPE_SPELL : TYPE_TRAP);
                        if (!(ty & want)) continue;
                    }
                    if (!fq.empty()) {
                        char idb[16]; std::snprintf(idb, sizeof(idb), "%08u", e.first);
                        if (LowerStr(e.second).find(fq) == std::string::npos &&
                            std::string(idb).find(fq) == std::string::npos) continue;
                    }
                    ++shown;
                }
                if (shown != (int)g_library.size())
                    std::snprintf(cnt, sizeof(cnt), "%d of %d", shown, (int)g_library.size());
                else
                    std::snprintf(cnt, sizeof(cnt), "%d card%s", (int)g_library.size(),
                                  g_library.size() == 1 ? "" : "s");
            }
            // REFRESH sits on the title line beside the count, so the search box
            // below gets the full width. A search field cut short by a button is
            // the one field in this panel that most wants the room.
            const float rfw = S(76), rfh = S(22);
            ImGui::SetCursorScreenPos(ImVec2(p.x + rw - rfw, p.y - S(3)));
            if (ui::skin::DpButton("ce_librefresh", "Refresh", rfw, rfh, false))
                RefreshLibrary();
            const float cw2 = ui::skin::TrackedTextWidth(fb, S(12), cnt, S(1.0f));
            ui::skin::TrackedText(dl, fb, S(12),
                                  ImVec2(p.x + rw - rfw - S(10) - cw2, p.y + S(1)),
                                  theme::U32(theme::HEX_DP_MUTED, 1.0f), cnt, S(1.0f));
            ImGui::SetCursorScreenPos(p);
            ImGui::Dummy(ImVec2(rw, hsz));

            // Search and a kind filter share the row: the filter is narrow, and
            // giving it its own line would come straight off the card's height.
            {
                static const char* const kKinds[4] = { "All", "Monsters", "Spells", "Traps" };
                float kw = S(104);
                if (kw > rw * 0.42f) kw = rw * 0.42f;
                const float sw2 = rw - kw - S(6);
                if (g_lib_focus) { ImGui::SetKeyboardFocusHere(); g_lib_focus = false; }
                ui::skin::DpTextField("ce_libsearch", g_lib_filter, sizeof(g_lib_filter),
                                      sw2, S(30), 0, "Search cards");
                ImGui::SameLine(0, S(6));
                ui::skin::DpCombo("ce_libkind", &g_lib_kind, kKinds, 4, kw, S(30));
            }

            ImGui::PushStyleColor(ImGuiCol_ChildBg,  theme::Col(theme::HEX_BLACK, 0.26f));
            ImGui::PushStyleColor(ImGuiCol_Border,   theme::Col(theme::HEX_DP_GOLD, 0.22f));
            // Exactly what is left, with a one-row floor. Flooring it HIGHER than
            // the remaining space is what pushed the last row past the panel's
            // bottom edge in Aimer's screenshot — a list that overflows the window
            // it lives in is worse than a short list.
            // A WHOLE number of rows. A list that ends mid-row looks clipped
            // even when it is only scrolled, and this one sits on the panel's
            // bottom edge where that reads as a bug.
            float lh = ImGui::GetContentRegionAvail().y - S(4);
            const float inner = lh - S(4);            // the child's own border
            const int   rows  = (int)(inner / lib_row);
            if (rows >= 1) lh = (float)rows * lib_row + S(4);
            if (lh < lib_row + S(4)) lh = lib_row + S(4);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(4), S(3)));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,   ImVec2(0, 0));
            ImGui::BeginChild("##ce_lib", ImVec2(rw, lh), true);
            {
                ImDrawList* ld = ImGui::GetWindowDrawList();
                // Filter on BOTH the name and the passcode, because a card is
                // remembered by whichever the person happens to know.
                std::string q = LowerStr(g_lib_filter);
                const float row_h = lib_row;
                int shown_rows = 0;
                uint32_t want_load = 0;
                for (auto& e : g_library) {
                    char idb[16]; std::snprintf(idb, sizeof(idb), "%08u", e.first);
                    uint32_t ety = 0;
                    { auto ti = g_lib_type.find(e.first); if (ti != g_lib_type.end()) ety = ti->second; }
                    if (g_lib_kind != 0) {
                        const uint32_t want = g_lib_kind == 1 ? TYPE_MONSTER
                                            : (g_lib_kind == 2 ? TYPE_SPELL : TYPE_TRAP);
                        if (!(ety & want)) continue;
                    }
                    if (!q.empty() &&
                        LowerStr(e.second).find(q) == std::string::npos &&
                        std::string(idb).find(q) == std::string::npos) continue;
                    ++shown_rows;

                    const ImVec2 rp = ImGui::GetCursorScreenPos();
                    const float  rwid = ImGui::GetContentRegionAvail().x;
                    ImGui::PushID((int)e.first);
                    ImGui::InvisibleButton("##r", ImVec2(rwid, row_h));
                    const bool hot = ImGui::IsItemHovered();
                    const bool sel = (st.passcode == (int)e.first);
                    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    // Deferred to after the loop: loading can refresh g_library,
                    // which this loop is in the middle of walking.
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                        want_load = e.first;
                        ui::skin::ClickSound();
                    }
                    const float row_t = ui::skin::Anim(ImGui::GetItemID(), hot);
                    ImGui::PopID();
                    const ImVec2 rq(rp.x + rwid, rp.y + row_h);
                    if (sel) {
                        ui::skin::GradientRect(ld, rp, rq,
                                               theme::U32(theme::HEX_DP_RED_T, 0.40f),
                                               theme::U32(theme::HEX_DP_RED_B, 0.40f), S(2));
                        ld->AddRect(rp, rq, theme::U32(theme::HEX_DP_GOLD, 0.70f), S(2), 0, S(1));
                    } else if (row_t > 0.0f) {
                        ld->AddRectFilled(rp, rq, theme::U32(theme::HEX_DP_GOLD, 0.08f * row_t), S(2));
                    }
                    // A kind pip at the left edge: the frame colour family the
                    // card will wear, so a list of names can be scanned by type.
                    {
                        const ImU32 pip = (ety & TYPE_SPELL) ? IM_COL32( 46, 160, 140, 255)
                                        : (ety & TYPE_TRAP)  ? IM_COL32(176,  72, 140, 255)
                                        :                      IM_COL32(196, 150,  84, 255);
                        ld->AddRectFilled(ImVec2(rp.x + S(3), rp.y + S(7)),
                                          ImVec2(rp.x + S(6), rq.y - S(7)), pip, S(1));
                    }
                    // The NAME is what a card is found by, so it keeps its size
                    // and is cut with an ellipsis when it runs long; the passcode
                    // is reference detail and sits small and dim at the right.
                    // (Both used to share the row at similar weight, and a long
                    // name was shrunk until it was smaller than its own ID.)
                    const float isz = S(11);
                    const float iw = ui::skin::TrackedTextWidth(fb, isz, idb, S(0.6f));
                    {
                        const char* nm = e.second.empty() ? "(no name)" : e.second.c_str();
                        const float nsz2 = S(14);
                        const float room = rwid - iw - S(34);
                        const float nx0 = rp.x + S(13) + S(2) * row_t;
                        const float ny0 = rp.y + (row_h - nsz2) * 0.5f;
                        const ImU32 ncol = theme::U32(sel ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_INK,
                                                      0.97f);
                        if (fb->CalcTextSizeA(nsz2, FLT_MAX, 0.0f, nm).x <= room) {
                            ld->AddText(fb, nsz2, ImVec2(nx0, ny0), ncol, nm);
                        } else {
                            const float dots = fb->CalcTextSizeA(nsz2, FLT_MAX, 0.0f, "...").x;
                            const char* rem = nullptr;
                            fb->CalcTextSizeA(nsz2, room - dots, 0.0f, nm, nullptr, &rem);
                            if (!rem || rem <= nm) rem = nm + 1;
                            ld->AddText(fb, nsz2, ImVec2(nx0, ny0), ncol, nm, rem);
                            const float cut_w = fb->CalcTextSizeA(nsz2, FLT_MAX, 0.0f, nm, rem).x;
                            ld->AddText(fb, nsz2, ImVec2(nx0 + cut_w, ny0), ncol, "...");
                        }
                    }
                    ui::skin::TrackedText(ld, fb, isz,
                        ImVec2(rq.x - S(10) - iw, rp.y + (row_h - isz) * 0.5f),
                        theme::U32(theme::HEX_DP_DIM, 1.0f), idb, S(0.6f));
                    ld->AddLine(ImVec2(rp.x + S(4), rq.y), ImVec2(rq.x - S(4), rq.y),
                                theme::U32(theme::HEX_DP_GOLD, 0.10f), S(1));
                }
                if (shown_rows == 0) {
                    const char* msg = g_library.empty() ? "This database has no cards yet."
                                                        : "No cards match.";
                    const ImVec2 ep = ImGui::GetCursorScreenPos();
                    ui::skin::FitTextOneLine(ld, fb, S(13), ImVec2(ep.x + S(10), ep.y + S(8)),
                                             theme::U32(theme::HEX_DP_DIM, 1.0f), msg,
                                             ImGui::GetContentRegionAvail().x - S(20));
                }
                // Not while Export All is running: it is walking these same cards
                // through the form, and a load would be overwritten a frame later.
                if (want_load && !g_batch_active) DoLoad(want_load);
            }
            ImGui::EndChild();
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
        }
        ImGui::PopStyleVar();
        ImGui::PopFont();
    }
    ImGui::EndChild();

    // ── Status line ──────────────────────────────────────────────────────────
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* fb = fonts::Body ? fonts::Body : ImGui::GetFont();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const double age = ImGui::GetTime() - g_status_t;
        const bool fresh = !g_status.empty() && age < 6.0;
        const bool bad   = g_status.find("failed") != std::string::npos ||
                           g_status.find("Failed") != std::string::npos ||
                           g_status.find("cannot") != std::string::npos;
        // The resting line is a key legend plus where a save will actually go
        // (it used to name a file the editor does not default to).
        static std::string dest;
        dest = "Saves to " + CdbPath();
        const float availw = ImGui::GetContentRegionAvail().x;
        const float dw = fb->CalcTextSizeA(S(12), FLT_MAX, 0.0f, dest.c_str()).x;
        if (g_batch_active) {
            // Export All owns the line while it runs: a Cancel, the count, and
            // a hairline that fills as the cards go by. Drawn here rather than
            // pushed through Status(), which would raise a toast per card.
            const int total = (int)g_batch_ids.size();
            const int at    = (int)g_batch_next;        // cards loaded so far
            const float cbw = S(72), cbh = S(20);
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + S(1)));
            if (ui::skin::DpButton("ce_batch_cancel", "Cancel", cbw, cbh, false))
                BatchCancel();
            char line[96];
            std::snprintf(line, sizeof(line), "Exporting %d / %d ...", at, total);
            const float tx = p.x + cbw + S(12);
            const float tw = ui::skin::FitTextOneLine(dl, fb, S(12), ImVec2(tx, p.y + S(5)),
                                 theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), line,
                                 availw - dw - S(30) - cbw - S(12));
            const float bx0 = tx + tw + S(12);
            const float bx1 = p.x + availw - dw - S(30);
            if (total > 0 && bx1 - bx0 > S(40)) {
                const float by2 = p.y + S(5) + S(6);
                const float f = (float)at / (float)total;
                dl->AddLine(ImVec2(bx0, by2), ImVec2(bx1, by2),
                            theme::U32(theme::HEX_DP_GOLD, 0.20f), S(2));
                dl->AddLine(ImVec2(bx0, by2), ImVec2(bx0 + (bx1 - bx0) * f, by2),
                            theme::U32(theme::HEX_DP_GOLD_HI, 0.95f), S(2));
            }
            ImGui::SetCursorScreenPos(p);
        } else {
            ui::skin::FitTextOneLine(dl, fb, S(12), ImVec2(p.x, p.y + S(5)),
                theme::U32(fresh ? (bad ? theme::HEX_DP_DANGER : theme::HEX_DP_OK)
                                 : theme::HEX_DP_DIM, 1.0f),
                fresh ? g_status.c_str()
                      : "Ctrl+S  Save      Ctrl+N  New      Ctrl+E  Export      Ctrl+D  Duplicate      Ctrl+F  Find",
                availw - dw - S(30));
        }
        dl->AddText(fb, S(12), ImVec2(p.x + availw - dw, p.y + S(5)),
                    theme::U32(theme::HEX_DP_DIM, 1.0f), dest.c_str());
        ImGui::Dummy(ImVec2(0, status_h));

        // ── Toast ────────────────────────────────────────────────────────────
        // The status line is one dim row at the very bottom and was the ONLY
        // place a save, a load or a failure was ever reported — easy to miss
        // while looking at the card. The same message also rises as a pill over
        // the bottom of the editor for a few seconds: green rim for done, red
        // for failed.
        if (!g_status.empty() && age < 3.6) {
            const float in  = age < 0.18 ? (float)(age / 0.18) : 1.0f;
            const float out = age > 3.2  ? (float)((3.6 - age) / 0.4) : 1.0f;
            const float a   = (1.0f - (1.0f - in) * (1.0f - in)) * out;
            ImDrawList* fgd = ImGui::GetForegroundDrawList();
            const ImVec2 wp = ImGui::GetWindowPos();
            const ImVec2 ws = ImGui::GetWindowSize();
            const float tsz = S(15);
            float maxw = ws.x * 0.70f;
            ImVec2 tsize = fb->CalcTextSizeA(tsz, FLT_MAX, 0.0f, g_status.c_str());
            float tw = tsize.x > maxw ? maxw : tsize.x;
            const float padx = S(18), pady = S(10);
            const float bw2 = tw + padx * 2.0f + S(14), bh2 = tsz + pady * 2.0f;
            const ImVec2 ta(wp.x + (ws.x - bw2) * 0.5f,
                            wp.y + ws.y - bh2 - S(44) + (1.0f - a) * S(14));
            const ImVec2 tb(ta.x + bw2, ta.y + bh2);
            const uint32_t tone = bad ? theme::HEX_DP_DANGER : theme::HEX_DP_OK;
            fgd->AddRectFilled(ImVec2(ta.x + S(2), ta.y + S(4)), ImVec2(tb.x + S(2), tb.y + S(4)),
                               IM_COL32(0, 0, 0, (int)(110 * a)), bh2 * 0.5f);
            fgd->AddRectFilled(ta, tb, theme::U32(0x14090C, 0.96f * a), bh2 * 0.5f);
            fgd->AddRect(ta, tb, theme::U32(tone, 0.85f * a), bh2 * 0.5f, 0, S(1.2f));
            fgd->AddCircleFilled(ImVec2(ta.x + padx, ta.y + bh2 * 0.5f), S(4),
                                 theme::U32(tone, a), 12);
            fgd->PushClipRect(ImVec2(ta.x + padx + S(12), ta.y), ImVec2(tb.x - padx * 0.6f, tb.y), true);
            fgd->AddText(fb, tsz, ImVec2(ta.x + padx + S(14), ta.y + pady),
                         theme::U32(theme::HEX_DP_INK, a), g_status.c_str());
            fgd->PopClipRect();
        }
    }

    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
}

// In-game overlay path. Skipped when the editor is shown in its own OS window.
// Escape handling + the confirm prompt, shared by the overlay below and by the
// editor's own OS window. Defined next to RenderStandalone; both call it after
// their body, so the prompt lands over a finished frame.
static void HandleEscape(bool standalone);

static bool* g_overlay_was_open = nullptr;   // owned by Render's fade clock
void Render() {
    if (!g_open || g_external) {
        if (g_overlay_was_open) *g_overlay_was_open = false;
        return;
    }
    if (st.passcode <= 0) {
        const bool was_dirty = IsDirty();
        st.passcode = (int)RandomPasscode();
        if (!was_dirty) MarkClean();    // an auto-rolled ID is not the user's edit
    }

    PrepareNameTexture();   // refresh the chrome name texture if name/style changed

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(S(1000), S(680)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    // Never larger than the game window, and never left hanging off its edge:
    // the overlay keeps its own pixel size, so after the game window is made
    // smaller it used to spill past the right and bottom edges with its
    // buttons out of reach. Fit it, and pull it back on screen if it has ended
    // up outside.
    {
        // Room is kept above it for the KAI / DAN settings tab, which is drawn
        // over everything in the top-right corner and used to sit on the
        // overlay's Save button when the two met.
        const float tab_h = S(52);
        const ImVec2 dmax(io.DisplaySize.x - S(12), io.DisplaySize.y - tab_h - S(8));
        ImVec2 dmin(S(720), S(480));
        if (dmin.x > dmax.x) dmin.x = dmax.x;
        if (dmin.y > dmax.y) dmin.y = dmax.y;
        ImGui::SetNextWindowSizeConstraints(dmin, dmax);
        static ImVec2 s_last_size(0.0f, 0.0f);
        static ImVec2 s_last_display(0.0f, 0.0f);
        if (ImGuiWindow* w = ImGui::FindWindowByName("##card_maker")) s_last_size = w->Size;
        const bool display_changed = (s_last_display.x != io.DisplaySize.x || s_last_display.y != io.DisplaySize.y);
        s_last_display = io.DisplaySize;
        const float sx = s_last_size.x > dmax.x ? dmax.x : s_last_size.x;
        const float sy = s_last_size.y > dmax.y ? dmax.y : s_last_size.y;
        const bool off = s_last_size.x > 0.0f &&
                         (g_last_win_pos.x < 0.0f || g_last_win_pos.y < 0.0f ||
                          g_last_win_pos.x + sx > io.DisplaySize.x || g_last_win_pos.y + sy > io.DisplaySize.y ||
                          (g_last_win_pos.y < tab_h && g_last_win_pos.x + sx > io.DisplaySize.x - S(160)));
        if (off || (display_changed && s_last_size.x > 0.0f)) {
            ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, tab_h + (io.DisplaySize.y - tab_h) * 0.5f),
                                    ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            g_drag_accum = ImVec2(0.0f, 0.0f);
        }
    }
    if (g_just_opened) { ImGui::SetNextWindowFocus(); g_just_opened = false; }

    // ── No title bar (round 198) ──────────────────────────────────────────────
    //
    // The design-port header IS the title bar: it carries the name, the status
    // line, the three actions and a close box, and it is the window's only grab
    // area (NoMove + the drag strip inside HeaderRow). ImGui's own bar above all
    // that would be a second title saying the same word.
    //
    // The drag is applied on the frame AFTER it happens, so the window's chrome
    // and its contents move as one thing — the same reason the settings panel
    // does it, and the same 16ms nobody can see. ImGui's native RESIZE grip is
    // left alone: nothing sits in that corner here, so unlike the settings
    // footer there is nothing for it to collide with.
    if (g_drag_accum.x != 0.0f || g_drag_accum.y != 0.0f) {
        ImGui::SetNextWindowPos(ImVec2(g_last_win_pos.x + g_drag_accum.x,
                                       g_last_win_pos.y + g_drag_accum.y),
                                ImGuiCond_Always);
        g_drag_accum = ImVec2(0.0f, 0.0f);
    }

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(16)));
    // The overlay fades up over ~150ms when it opens. (Close() resets the
    // clock, so every opening eases.)
    {
        static double s_open_at = -1.0;
        static bool   s_was_open = false;
        if (!s_was_open) s_open_at = ImGui::GetTime();
        s_was_open = true;
        g_overlay_was_open = &s_was_open;
        float oa = (float)((ImGui::GetTime() - s_open_at) / 0.15);
        if (oa > 1.0f) oa = 1.0f;
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (1.0f - (1.0f - oa) * (1.0f - oa)));
    }

    bool open = ImGui::Begin("##card_maker", nullptr,
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar |
                             ImGuiWindowFlags_NoMove     | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoScrollWithMouse);
    if (open) {
        // The panel, under everything: the same gradient body and gold rim every
        // other design-port screen wears.
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        ui::skin::DpPanel(ImGui::GetWindowDrawList(), wp,
                          ImVec2(wp.x + ws.x, wp.y + ws.y));
        g_chrome_hdr = true;
        g_want_close = false;
        RenderBody();
        // Closing mid-export hands the form back first; a batch left paused
        // behind a closed window would be holding somebody else's card in it.
        if (g_want_close) { BatchCancel(); g_open = false; }
        g_last_win_pos = ImGui::GetWindowPos();   // what the next drag measures from
    }
    ImGui::End();

    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    if (!g_open && g_overlay_was_open) *g_overlay_was_open = false;   // next opening eases again

    RenderArtCropWindow();   // the Artwork crop/position sub-window (if open)

    HandleEscape(/*standalone=*/false);
}

// ── Escape ───────────────────────────────────────────────────────────────────
// Shared by both hosts: the in-game overlay (Render) and the editor's own OS
// window (RenderStandalone). The editor holds unsaved card state either way, so
// it asks either way — the two used to differ, with the overlay closing on the
// spot from the game's Escape router.
//
// Topmost window first, the same rule the router follows: the Artwork
// sub-window when it is the IN-WINDOW fallback. When Artwork has its own OS
// window it has its own focus and its own Escape, and neither of these hosts
// ever sees the key.
//
// Not while a field has focus: ImGui gives that Escape to the field, which
// reverts the edit, and taking it here as well would revert AND prompt.
//
// `standalone` decides what "close" means. The overlay can simply drop g_open;
// the OS window has to be hidden by editor_window, which owns it, so that path
// raises a flag it polls (see CloseRequested).
static void HandleEscape(bool standalone) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::GetIO().WantTextInput
        && !g_exit_ask) {
        // A running Export All is the topmost thing there is to back out of:
        // Escape cancels it, and only the next Escape asks about closing.
        if (g_batch_active)                       { BatchCancel();      ui::skin::ClaimEscape(); }
        else if (g_crop_open && !g_crop_external) { SetCropOpen(false); ui::skin::ClaimEscape(); }
        else                                      { g_exit_ask = true;  ui::skin::ClaimEscape(); }
    }

    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    float bw = 0.0f;
    if (ui::skin::DpModalBegin("##ce_exit", g_exit_ask, S(400), ds.x, ds.y, &bw)) {
        ui::skin::DpSectionHead(bw, "CLOSE THE CARD EDITOR?");
        ui::skin::DpRule(bw);
        ImGui::Dummy(ImVec2(bw, S(2.0f)));
        ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(15.0f)));
        ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_INK, 1.0f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw);
        ImGui::TextUnformatted(IsDirty()
            ? "This card has UNSAVED CHANGES. It stays in the editor - reopening "
              "brings it back - but nothing is written to the database until "
              "you press Save (Ctrl+S)."
            : "Nothing here is waiting to be saved. Reopening the editor brings "
              "the card back as you left it.");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(bw, S(4.0f)));
        const int r = ui::skin::DpModalFoot(bw, "CANCEL", "CLOSE");
        if (r == 1) {
            ui::skin::DpModalClose(g_exit_ask);
            BatchCancel();          // no-op unless Export All is mid-run
            if (standalone) g_close_request = true;
            else            g_open = false;
        } else if (r == -1) ui::skin::DpModalClose(g_exit_ask);
        ui::skin::DpModalEnd();
    }

    // ── Discard / replace prompts ────────────────────────────────────────────
    float aw = 0.0f;
    if (ui::skin::DpModalBegin("##ce_ask", g_ask_open, S(420), ds.x, ds.y, &aw)) {
        const bool overwrite  = (g_ask_kind == ASK_OVERWRITE);
        const bool export_all = (g_ask_kind == ASK_EXPORT_ALL);
        ui::skin::DpSectionHead(aw, export_all ? "EXPORT ALL CARDS?"
                                  : overwrite  ? "REPLACE EXISTING CARD?"
                                               : "DISCARD UNSAVED CHANGES?");
        ui::skin::DpRule(aw);
        ImGui::Dummy(ImVec2(aw, S(2.0f)));
        ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(15.0f)));
        ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_INK, 1.0f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + aw);
        if (export_all) {
            // The count and the folder, because those are the two things worth
            // checking before a few hundred files are written; and the promise
            // about the form, because the cards visibly pass through it.
            const std::string db = fs::path(CdbPath()).stem().string();
            ImGui::Text("Export %d card%s to Expansions/exports/%s/ ?",
                        (int)g_library.size(), g_library.size() == 1 ? "" : "s", db.c_str());
            ImGui::Text("Each is written as a %d x %d PNG; files already there with the "
                        "same name are replaced. The card you are editing is put back "
                        "untouched when it finishes.", g_export_w, g_export_h);
        } else if (overwrite) {
            ImGui::Text("Passcode %08d already belongs to \"%s\" in this database. "
                        "Saving will replace that card with this one.",
                        st.passcode, g_ask_name.c_str());
        } else {
            ImGui::TextUnformatted(g_ask_kind == ASK_DISCARD_NEW
                ? "The card you are editing has changes that are not saved. "
                  "Starting a new card will lose them."
                : "The card you are editing has changes that are not saved. "
                  "Loading another card will lose them.");
        }
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(aw, S(4.0f)));
        const int r = ui::skin::DpModalFoot(aw,
                          (overwrite || export_all) ? "CANCEL" : "KEEP EDITING",
                          export_all ? "EXPORT" : overwrite ? "REPLACE" : "DISCARD");
        if (r == 1) {
            const int kind = g_ask_kind;
            g_ask_kind = ASK_NONE;
            ui::skin::DpModalClose(g_ask_open);
            if      (kind == ASK_EXPORT_ALL)   BatchBegin();
            else if (kind == ASK_OVERWRITE)    DoSaveNow();
            else if (kind == ASK_DISCARD_NEW)  DoNewNow();
            else if (kind == ASK_DISCARD_LOAD) DoLoadNow(g_ask_load_id);
        } else if (r == -1) {
            g_ask_kind = ASK_NONE;
            ui::skin::DpModalClose(g_ask_open);
        }
        ui::skin::DpModalEnd();
    }
}

// Standalone path: fill the dedicated Card Editor OS window (its own ImGui context).
void RenderStandalone() {
    if (st.passcode <= 0) {
        const bool was_dirty = IsDirty();
        st.passcode = (int)RandomPasscode();
        if (!was_dirty) MarkClean();    // an auto-rolled ID is not the user's edit
    }
    PrepareNameTexture();

    // Dev: KAIDAN_DEV_EXPORT=<path.png> exports the open card once, 90 frames
    // in, so the renderers' exports can be compared.
    {
        static int s_dev_frames = 0;
        static const char* s_dev_export = std::getenv("KAIDAN_DEV_EXPORT");
        if (s_dev_export && *s_dev_export && ++s_dev_frames == 90) {
            std::string derr;
            const bool ok = ExportPng(s_dev_export, derr);
            engine::DebugLog("[dev] card export -> %s %s\n", s_dev_export, ok ? "ok" : derr.c_str());
        }
    }

    ImGuiIO& io = ImGui::GetIO();
    AuxScale scale(io.DisplaySize);   // this window's size, not the game's
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Col(theme::HEX_DP_PANEL_B, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(16)));
    ImGui::Begin("##ce_standalone", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse);
    // NoScrollWithMouse on the OUTER window too, not just on the columns inside
    // it. A child marked NoScrollWithMouse FORWARDS the wheel to its parent — so
    // with only the children guarded, rolling over the preview handed the event
    // to this window, which has zero scroll range of its own and jitters against
    // it. The form's own child still scrolls: the wheel reaches that directly.
    //
    // No rim here: the OS window's own border is the frame, and a gold ring
    // inset from it would read as a panel floating inside a panel.
    g_chrome_hdr = false;      // the OS title bar already moves and closes this
    g_want_close = false;
    RenderBody();
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    RenderArtCropWindow();   // crop sub-window floats inside the editor window

    HandleEscape(/*standalone=*/true);
}

bool CloseRequested()    { return g_close_request; }
void ClearCloseRequest() { g_close_request = false; }

void SetExternal(bool v) { g_external = v; }

// ── Artwork window, hosted elsewhere ─────────────────────────────────────────
bool IsCropOpen()            { return g_crop_open; }
void SetCropOpen(bool v)     { if (v) { g_crop_open = true; CropSnapReset(); } else CropDiscard(); }
void SetCropExternal(bool v) { g_crop_external = v; }

// Fill the dedicated Artwork OS window. Mirrors RenderStandalone: one borderless
// window pinned to the viewport, the shared body inside it.
void RenderCropStandalone() {
    ImGuiIO& io = ImGui::GetIO();
    AuxScale scale(io.DisplaySize);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Col(theme::HEX_DP_PANEL_B, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(16)));
    ImGui::Begin("##crop_standalone", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse);
    RenderCropBody();
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void DevScroll(float y) { if (y > 0.0f) { g_form_glide = y; g_form_target = nullptr; } }
void DevJump(const char* title) {
    static std::string s_title;   // g_form_jump keeps the pointer
    s_title = title ? title : "";
    // Dev shots only, not reachable from the UI: "card:<id>" opens that card
    // as a library click does; "dirty" logs whether the form counts as edited.
    if (s_title.rfind("card:", 0) == 0) {
        DoLoadNow((uint32_t)std::strtoul(s_title.c_str() + 5, nullptr, 10));
        return;
    }
    // "export:<path>" writes the card at twice the frame's own size (1626 x
    // 2370), for measuring the layout against the template.
    if (s_title.rfind("export:", 0) == 0) {
        const int w = g_export_w, h = g_export_h;
        g_export_w = 1626; g_export_h = 2370;
        std::string err;
        const bool ok = ExportPng(s_title.c_str() + 7, err);
        g_export_w = w; g_export_h = h;
        engine::DebugLog("[dev] card export %s\n", ok ? "ok" : err.c_str());
        return;
    }
    // "frame:<n>" / "pend:<0|1>" switch the loaded card's frame.
    // "cdb:<name>" picks a Target Database, as the combo does.
    if (s_title.rfind("cdb:", 0) == 0) {
        std::snprintf(st.cdb_name, sizeof(st.cdb_name), "%s", s_title.c_str() + 4);
        RefreshLibrary();
        return;
    }
    if (s_title.rfind("frame:", 0) == 0) { st.frame = std::atoi(s_title.c_str() + 6); return; }
    if (s_title.rfind("pend:", 0) == 0)  { st.pendulum = std::atoi(s_title.c_str() + 5) != 0; return; }
    if (s_title.rfind("level:", 0) == 0) { st.level = std::atoi(s_title.c_str() + 6); return; }
    if (s_title.rfind("mtype:", 0) == 0) { st.mtype = std::atoi(s_title.c_str() + 6); if (st.mtype) st.pendulum = false; return; }
    if (s_title.rfind("boxtext:", 0) == 0) { std::snprintf(st.pend_text, sizeof(st.pend_text), "%s", s_title.c_str() + 8); return; }
    if (s_title.rfind("style:", 0) == 0) { st.name_style = std::atoi(s_title.c_str() + 6); return; }
    if (s_title == "artstate") {
        int aw = 0, ah = 0;
        ImTextureID t = st.art_path[0] ? textures::GetExternal(st.art_path, &aw, &ah) : (ImTextureID)0;
        engine::DebugLog("[editor] art '%s' tex=%d %dx%d has=%d pending=%d crop=%d uv=%.3f,%.3f-%.3f,%.3f\n",
                         st.art_path, t ? 1 : 0, aw, ah, textures::HasExternal(st.art_path) ? 1 : 0,
                         g_autocrop_pending ? 1 : 0, st.art_crop ? 1 : 0,
                         st.art_u0, st.art_v0, st.art_u1, st.art_v1);
        return;
    }
    // "cropopen" / "cropuv:u0,v0,u1,v1" (a drag) / "cropclose" (X or Escape) /
    // "cropuse" (USE CROP) drive the Artwork window for tests.
    if (s_title == "cropopen")  { SetCropOpen(true);  return; }
    if (s_title == "cropclose") { SetCropOpen(false); return; }
    if (s_title == "cropuse")   { st.art_crop = true; g_crop_open = false; CropSnapReset(); return; }
    if (s_title.rfind("cropuv:", 0) == 0) {
        std::sscanf(s_title.c_str() + 7, "%f,%f,%f,%f", &st.art_u0, &st.art_v0, &st.art_u1, &st.art_v1);
        st.art_crop = true;
        return;
    }
    if (s_title == "dirty") {
        engine::DebugLog("[editor] form %s\n", IsDirty() ? "has unsaved changes" : "is unchanged");
        return;
    }
    for (const SecMark& m : g_secs)
        if (s_title == m.title) { g_form_jump = m.title; break; }
    if (s_title == "ADVANCED") g_adv_open = true;
    ExpandSection(s_title.c_str());
}
void Open()  { if (!g_cfg_loaded) { LoadProjectCfg(); g_cfg_loaded = true; } g_open = true; g_just_opened = true; RefreshLibrary(); PrewarmAssets(); }
// Closing the editor takes the Artwork window with it — leaving a crop editor
// floating over the game with nothing behind it would be its own bug report.
// BatchCancel comes BEFORE SaveProjectCfg in both: the cfg records the set code
// and archetypes out of the form, and mid-export the form is holding whichever
// card the batch had reached rather than the one being edited.
void Close() { BatchCancel(); CropDiscard(); SaveProjectCfg(); g_open = false;
               g_exit_ask = false; g_close_request = false; }
void Toggle(){ if (!g_cfg_loaded) { LoadProjectCfg(); g_cfg_loaded = true; }
               g_open = !g_open;
               if (g_open) { g_just_opened = true; RefreshLibrary(); PrewarmAssets(); }
               else { BatchCancel(); CropDiscard(); SaveProjectCfg(); } }
bool IsOpen(){ return g_open; }

void OnDropFile(const char* path) {
    if (!path || !g_open) return;
    if (g_batch_active) return;          // the form is on loan to Export All
    if (!IsImagePath(path)) return;
    std::snprintf(st.art_path, sizeof(st.art_path), "%s", path);
    st.art_crop = false;                 // re-center crop for the new image
    g_autocrop_pending = true;           // ...unless it turns out to be a full card
    g_autocrop_since = ImGui::GetTime();
    Status(std::string("Art set: ") + fs::path(path).filename().string());
}

} // namespace kaidan::card_editor
