#include "graphics_choice.hpp"
#include "app.hpp"
// ─────────────────────────────────────────────────────────────────────────────
// settings_overlay.cpp  —  Top-right "KAI/DAN over Settings" tab + overlay.
//
// The tab is drawn on the FOREGROUND draw list so it always sits on top of any
// screen (including the deck editor's full-screen panels), and the click is
// handled by a manual rect hit-test so window z-order can't swallow it.
//
// The overlay panel is a real, focused ImGui window — clicks inside it are
// captured by ImGui and don't reach ImGui widgets beneath. For screens that do
// their OWN raw mouse hit-tests (the duel field), settings::PointerInPanel()
// exposes the panel rect so those tests can opt out under the overlay.
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/settings_overlay.hpp"
#include "ui/signature_fx.hpp"
#include "ui/card_edge.hpp"
#include "ui/theme.hpp"
#include "duel_engine.hpp"
#include "ui/textures.hpp"   // card-back preview
#include "prefs.hpp"
#include "video/video.hpp"
#include "ui/menu_bg.hpp"
#include <cmath>
#include <filesystem>
#include <string>
#include "util/open_path.hpp"   // "Open Data Folder"
#include "net/repo_sync.hpp"     // the Card Repositories window
#include "card_db.hpp"           // AsyncBusy: no deletes while the card list rebuilds
#include "updater.hpp"            // Updates rows
#include <vector>
#include <unordered_map>
#include "ui/fonts.hpp"
#include "ui/skin.hpp"    // the design-port vocabulary this panel now wears
#include <cfloat>          // FLT_MAX, for CalcTextSizeA
#include "audio/music.hpp"
#include "audio/sfx.hpp"
#include <SDL.h>            // SDL_GetKeyName, for the key rows
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>          // std::getenv (dev hooks)
#include <cstring>          // std::strstr — hides a button's ##id when drawing

namespace kaidan::settings {

using theme::S;

namespace {
bool   g_open = false;
bool   g_restart_prompt = false;
bool   g_restart_failed = false;
bool   g_just_opened = false;

// ── Page routing ─────────────────────────────────────────────────────────────
// The panel used to be one long scroll: every setting in the game, stacked, with
// a few >/v drop-downs to keep it from being a mile high. That shape stops
// working at about twenty settings — the player is asked to remember where in a
// list something lives instead of which CATEGORY it belongs to, and every new
// option makes the problem worse.
//
// So: six fixed categories, one visible at a time, chosen from a rail. The
// content of each page is the code that was already here; only what is drawn at
// once has changed. The selected page persists, because reopening Settings to
// change a second graphics option and landing back on General is a small
// irritation that repeats forever.
enum class Page : int {
    General = 0, Audio, Graphics, Gameplay, CardAnims, Controls, Advanced,
    COUNT
};
Page g_page = Page::General;

struct PageDef { const char* label; };
// The icon column is gone (round 196). Every rail entry named a sprite under
// assets/ui/ that was drawn at about 14 points beside its label — a picture too
// small to identify, in the one place where the word beside it already says
// exactly the same thing. The design-port rail marks the current page with an
// upright gold bar instead, which is legible at any size and is not a file that
// can go missing.
const PageDef kPages[(int)Page::COUNT] = {
    { "GENERAL"  }, { "AUDIO"    }, { "GRAPHICS" },
    { "GAMEPLAY" }, { "CARD ANIMATIONS" }, { "CONTROLS" }, { "ADVANCED" },
};
// The number each category is SAVED under. Card Animations came later and sits
// in the middle, so it takes a new number and the others keep theirs.
const int kPageKey[(int)Page::COUNT] = { 0, 1, 2, 3, 6, 4, 5 };

// ── Docked vs detached ───────────────────────────────────────────────────────
// Docked is the right-hand panel this has always been: pinned under the tab,
// full height, never in the way of the board.
//
// Detached is the same content in a window the player can drag anywhere — which
// is what a duel actually needs, because the docked panel covers the opponent's
// spell/trap row, and "move the settings off the thing I am trying to look at"
// is not a request a docked panel can answer. It is also what F3 opens.
bool g_detached      = false;
// Drag is applied on the frame AFTER it happens, so the window's chrome and its
// contents move together — see the note beside SetNextWindowPos in Render.
ImVec2 g_drag_accum   = ImVec2(0.0f, 0.0f);
ImVec2 g_last_win_pos = ImVec2(0.0f, 0.0f);
// Same deferred trick for RESIZE. ImGui's own grips are drawn from the font size
// (roughly 1.35x it) with no style knob to shrink them, and at this panel's size
// that triangle reaches far enough into the footer to sit on top of the Close
// button — two hit targets in one corner, one of which resizes the window when
// you meant to shut it. So the built-in grips are turned off and this draws a
// smaller one.
ImVec2 g_size_accum   = ImVec2(0.0f, 0.0f);
ImVec2 g_last_win_size = ImVec2(0.0f, 0.0f);
bool g_center_next   = false;   // one-shot: centre the detached window on open

// ── The stage the floating panel was last sized against ─────────────────────
//
// Its size is applied with ImGuiCond_FirstUseEver, so after the first frame the
// window keeps whatever size it has — while the size CONSTRAINTS below are
// recomputed every frame against the current display. Shrink the game window and
// ImGui clamps the panel down to fit; grow it back and nothing restores it. A
// few resizes and the panel is sitting on its S(384) x S(240) floor, with the
// position it was centred at when the stage was a different shape.
//
// Aimer saw both halves of that: "isnt scaling proportionally to the resizing of
// the main game window, it ends up moving around", and — because a panel that
// has collapsed to its floor leaves the volume rows barely any track to grab —
// "i cant drag/click and change the volume of music/sounds anymore".
//
// So the stage is remembered, and a change to it (or to the UI scale, which is
// what every S() in the panel is measured in) re-derives the size and pulls the
// window back onto the screen. 0 means "not laid out yet".
float g_stage_w = 0.0f, g_stage_h = 0.0f, g_stage_scale = 0.0f;
bool g_reset_armed   = false;   // "Reset to Defaults" is a two-click action

// Hover dwell for the (?) marks. Keyed on the tip string's ADDRESS, which is a
// distinct literal per call site.
const void* g_help_key = nullptr;
float       g_help_t   = 0.0f;

// Y of each category band inside the scroll column, filled while drawing, and
// the pending jump the rail requests. -1 = nothing pending. The jump is applied
// on the NEXT frame because the anchors for a band below the fold are not known
// until it has been laid out once.
float g_sec_y[(int)Page::COUNT] = { 0 };
int   g_scroll_to = -1;
// Rail jumps GLIDE to their section instead of teleporting (see the content
// child). -1 = no glide in progress.
float g_scroll_glide = -1.0f;
// The category a rail click went to. It stays lit through the glide and after
// it lands, until the player scrolls by hand — the scroll rule below would
// otherwise light each band the glide passes, and at the bottom of the column
// (where a short category cannot reach the top) the last one instead.
int   g_pin_page = -1;
float g_pin_rest = -1.0f;   // where that glide landed
// 0 → 1 over the panel's entrance; the docked column slides in from the edge.
float g_open_anim = 1.0f;
// Eased hover for the KAI/DAN tab.
float g_tab_hot = 0.0f;
bool   g_show_tracks = false;     // "Arrange Soundtracks" expanded?
bool   g_show_cardback = false;   // "Card Back" expanded?
bool   g_show_background = false; // "Background" expanded?
bool   g_show_display = false;    // "Display" (resolution + interface scale) expanded?
// (g_track_group is gone: the arranger used to show ONE group chosen from a
//  combo, so it needed to remember which. All three groups are visible at once
//  now, so there is nothing to remember.)

// Cached screen rect covering the tab + open panel, refreshed every frame and
// used by PointerInPanel() (queried by screens BEFORE this renders, so a
// 1-frame lag is fine — the panel is anchored and its size is stable).
ImVec2 g_rect_min(0, 0), g_rect_max(0, 0);
bool   g_rect_valid = false;
}

// ── Card back ────────────────────────────────────────────────────────────────
namespace {
CardBack g_card_back = CardBack::Red;       // default: red

// Texture names, indexed by CardBack. These live under assets/ui/cards/, which is
// where textures::GetUI() looks (it searches assets/ui/<name>.<ext>).
//
// "Custom" points at Custom_Cover.png — shipped as a copy of the RED back (the
// default), so the option works out of the box and matches what you already see;
// players replace that ONE file with their own art.
const char* kCardBackTex[(int)CardBack::COUNT] = {
    "cards/card_back_gold",
    "cards/card_back_black",
    "cards/card_back_red",
    "cards/Custom_Cover",
};
const char* kCardBackLabel[(int)CardBack::COUNT] = { "Gold", "Black", "Red", "Custom" };
CardBand g_card_band = CardBand::Auto;
const char* kCardBandTex[(int)CardBand::COUNT] = { "", "", "russet", "charcoal", "ochre", "crimson", "royal", "violet", "emerald", "ivory", "gold", "silver" };
const char* kCardBandLabel[(int)CardBand::COUNT] = { "Match Cover", "None", "Russet", "Charcoal", "Ochre", "Crimson", "Royal Blue", "Violet", "Emerald", "Ivory", "Polished Gold", "Polished Silver" };
} // namespace

// ── Background ───────────────────────────────────────────────────────────────
namespace {
namespace bgfs = std::filesystem;

BackgroundMode g_bg_mode = BackgroundMode::Video;   // default: Video

struct BgClip { std::string stem; std::string path; };
std::vector<BgClip> g_bgs;          // scanned from assets/background/*.webm
int                 g_bg_idx = -1;  // -1 = None
bool                g_bg_scanned = false;

// ── Who the wheel belongs to: the page, or a list nested in it ──────────────
// Called just before the page's BeginChild, after ImGui has picked the window
// to scroll this frame but before either window has moved, so taking the roll
// away from a list costs nothing visible. The page keeps it when:
//   • the list is already at the end the wheel is heading for (ImGui keeps
//     scroll in whole pixels and ScrollMax is fractional, so a list at its foot
//     sits at 159 of 159.8: a whole pixel of slack, or it never "ends");
//   • the list is no longer under the pointer (the page moved it away while
//     ImGui still held the wheel on it);
//   • the page was being rolled under a pointer that has hardly moved, within
//     the last second. ImGui lets go of its lock 0.7 s after the last notch, or
//     when the mouse twitches 6 px, and the list then under the pointer used to
//     take the next flick and scroll through its own rows while the page stood
//     still: the pause in a fast run down the page. Moving onto a list on
//     purpose, or resting there, still lets the list have the wheel.
static ImGuiWindow* g_wheel_page = nullptr;   // the page, as of last frame
static ui::skin::Autoscroll g_autoscroll;         // middle-click autoscroll on the page
static double       g_wheel_page_t = -10.0;   // when the page last took a roll
static ImVec2       g_wheel_page_at;          // and where the pointer was then

static void RouteSettingsWheel() {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* page = g_wheel_page;
    const float wy = g.IO.MouseWheel;
    if (!page || !page->WasActive || wy == 0.0f) return;
    ImGuiWindow* w = g.WheelingWindow;
    if (w == page) { g_wheel_page_t = g.Time; g_wheel_page_at = g.IO.MousePos; return; }
    bool nested = false;
    for (ImGuiWindow* p = w ? w->ParentWindow : nullptr; p; p = p->ParentWindow)
        if (p == page) { nested = true; break; }
    if (!nested || page->ScrollMax.y <= 0.0f) return;
    const bool at_end = (wy > 0.0f && w->Scroll.y <= 1.0f) ||
                        (wy < 0.0f && w->Scroll.y >= w->ScrollMax.y - 1.0f);
    const bool under  = w->OuterRectClipped.Contains(g.IO.MousePos);
    const float drift = S(24.0f);
    const ImVec2 d(g.IO.MousePos.x - g_wheel_page_at.x, g.IO.MousePos.y - g_wheel_page_at.y);
    const bool recent = (g.Time - g_wheel_page_t) < 1.0 && (d.x * d.x + d.y * d.y) < drift * drift;
    if (!(at_end || !under || recent)) return;
    w->ScrollTarget.y = FLT_MAX;                          // the list stays where it is
    g.WheelingWindow = page;                              // and the rest of the roll is the page's
    g.WheelingWindowRefMousePos = g.IO.MousePos;
    g.WheelingWindowReleaseTimer = 0.70f;
    const float step = ImTrunc(ImMin(5.0f * page->FontRefSize, page->InnerRect.GetHeight() * 0.67f));
    ImGui::SetScrollY(page, page->Scroll.y - wy * step);
    g_wheel_page_t  = g.Time;
    g_wheel_page_at = g.IO.MousePos;
}

// Scan the folder ONCE. Options are files, not an enum, so a new backdrop is just
// a .webm dropped into assets/background/.
void ScanBackgrounds() {
    if (g_bg_scanned) return;
    g_bg_scanned = true;
    g_bgs.clear();
    std::error_code ec;
    for (const char* root : { "assets/background", "background" }) {
        if (!bgfs::exists(root, ec)) continue;
        for (auto& e : bgfs::directory_iterator(root, ec)) {
            if (ec) break;
            if (!e.is_regular_file(ec)) continue;
            std::string ext = e.path().extension().string();
            for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
            if (ext != ".webm") continue;
            g_bgs.push_back({ e.path().stem().string(), e.path().string() });
        }
        if (!g_bgs.empty()) break;      // first root that has clips wins
    }
    // The live menu background (ui/menu_bg) is always offered, file or no file.
    // Its path is its own name: menu_bg::IsLive recognises it, and nothing ever
    // tries to open it as a video.
    bool have_live = false;
    for (const BgClip& c : g_bgs) have_live = have_live || c.stem == menu_bg::kLiveName;
    if (!have_live) g_bgs.push_back({ menu_bg::kLiveName, menu_bg::kLiveName });
    std::sort(g_bgs.begin(), g_bgs.end(),
              [](const BgClip& a, const BgClip& b) { return a.stem < b.stem; });
}

// Same shape as ScanBackgrounds(), but for static images. "Black" (index -1) is
// always available as a built-in, file-less option, so Image mode always has
// something to show.
struct BgImage { std::string stem; std::string path; };
std::vector<BgImage> g_bg_images;        // scanned from assets/background/*.{png,jpg,jpeg,bmp}
int                  g_bg_img_idx = -1;  // -1 = built-in Black (default)
bool                 g_bg_img_scanned = false;

void ScanBackgroundImages() {
    if (g_bg_img_scanned) return;
    g_bg_img_scanned = true;
    g_bg_images.clear();
    std::error_code ec;
    for (const char* root : { "assets/background", "background" }) {
        if (!bgfs::exists(root, ec)) continue;
        for (auto& e : bgfs::directory_iterator(root, ec)) {
            if (ec) break;
            if (!e.is_regular_file(ec)) continue;
            std::string ext = e.path().extension().string();
            for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
            if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".bmp") continue;
            g_bg_images.push_back({ e.path().stem().string(), e.path().string() });
        }
        if (!g_bg_images.empty()) break;   // first root that has images wins
    }
    std::sort(g_bg_images.begin(), g_bg_images.end(),
              [](const BgImage& a, const BgImage& b) { return a.stem < b.stem; });
}
} // namespace

BackgroundMode GetBackgroundMode() { return g_bg_mode; }

void SetBackgroundMode(BackgroundMode m) {
    int i = (int)m;
    if (i < 0 || i > (int)BackgroundMode::Image) return;
    g_bg_mode = m;
    prefs::SetInt("background_mode", i);   // persists immediately
}

int BackgroundCount() { ScanBackgrounds(); return (int)g_bgs.size(); }

const char* BackgroundLabel(int i) {
    ScanBackgrounds();
    if (i < 0 || i >= (int)g_bgs.size()) return "None";
    return g_bgs[(size_t)i].stem.c_str();
}

int GetBackground() { ScanBackgrounds(); return g_bg_idx; }

void SetBackground(int i) {
    ScanBackgrounds();
    if (i < -1 || i >= (int)g_bgs.size()) return;
    g_bg_idx = i;
    // Persist the STEM, not the index: files can be added/removed between runs and
    // an index would then point at a different clip (or off the end).
    prefs::SetStr("background", i < 0 ? "" : g_bgs[(size_t)i].stem);
}

const char* BackgroundPath() {
    ScanBackgrounds();
    if (g_bg_idx < 0 || g_bg_idx >= (int)g_bgs.size()) return "";
    return g_bgs[(size_t)g_bg_idx].path.c_str();
}

int BackgroundImageCount() { ScanBackgroundImages(); return (int)g_bg_images.size(); }

const char* BackgroundImageLabel(int i) {
    ScanBackgroundImages();
    if (i < 0 || i >= (int)g_bg_images.size()) return "Black";
    return g_bg_images[(size_t)i].stem.c_str();
}

int GetBackgroundImage() { ScanBackgroundImages(); return g_bg_img_idx; }

void SetBackgroundImage(int i) {
    ScanBackgroundImages();
    if (i < -1 || i >= (int)g_bg_images.size()) return;
    g_bg_img_idx = i;
    // Persist the STEM, not the index (same reasoning as SetBackground above).
    // "" means the built-in Black.
    prefs::SetStr("background_image", i < 0 ? "" : g_bg_images[(size_t)i].stem);
}

const char* BackgroundImagePath() {
    ScanBackgroundImages();
    if (g_bg_img_idx < 0 || g_bg_img_idx >= (int)g_bg_images.size()) return "";
    return g_bg_images[(size_t)g_bg_img_idx].path.c_str();
}

// ── Card preview text size ───────────────────────────────────────────────────
namespace {
PreviewText g_prev_text = PreviewText::Medium;    // default: Medium
// SHORT labels: the four boxes have to fit one row of the settings panel, and
// "Small/Medium/Large" alone already filled its full width — the fourth landed off
// the right edge and simply wasn't visible. Tightening the gaps recovers ~39px of
// the ~70 needed, so the labels had to give too. S/M/L/XL is the usual size
// shorthand and needs ~190px for all four.
const char* kPrevTextLabel[(int)PreviewText::COUNT] = { "S", "M", "L", "XL" };
// XLarge is Large +25% => 1.5 * 1.25 = 1.875.
const float kPrevTextScale[(int)PreviewText::COUNT] = { 1.0f, 1.25f, 1.5f, 1.875f };

// ── Global UI scale ──────────────────────────────────────────────────────────
// Default P100 => factor 1.0 => the automatic window-height curve is untouched,
// so an existing install looks pixel-for-pixel identical until the user picks
// something else. 90% is included for the opposite complaint (a very large
// monitor where the chrome feels heavy and more board would be welcome).
UiScale g_ui_scale_sel = UiScale::P100;
const char* kUiScaleLabel[(int)UiScale::COUNT] = { "90%", "100%", "110%", "125%" };
const float kUiScaleFactor[(int)UiScale::COUNT] = { 0.90f, 1.00f, 1.10f, 1.25f };

// ── Window resolution ────────────────────────────────────────────────────────
// Default R1600x900 because that is App::kWinW x App::kWinH — the size the window
// has always opened at. An install that never touches this control therefore gets
// byte-identical behaviour, exactly like UiScale::P100 above.
//
// Labels are spaced ("1600 x 900") rather than crammed ("1600x900") because they
// are read at a glance in a combo, and the sizes are listed smallest-first so the
// list reads like a ladder.
Resolution g_resolution = Resolution::R1600x900;

const char* kResLabel[(int)Resolution::COUNT] = {
    "1280 x 720",
    "1366 x 768",
    "1600 x 900",
    "1920 x 1080",
    "2560 x 1440",
    "3840 x 2160",
};
const int kResW[(int)Resolution::COUNT] = { 1280, 1366, 1600, 1920, 2560, 3840 };
const int kResH[(int)Resolution::COUNT] = {  720,  768,  900, 1080, 1440, 2160 };

// Raised by SetResolution, consumed by App::Run. See the header for why the
// handshake is a flag rather than a window pointer.
bool g_res_request = false;

// Card animations switched off, one bit per CardAnim. 0 = everything plays.
uint64_t g_card_anims_off = 0;
bool g_field_art_mine = false;
int  g_field_art_str  = 100;

// Effect-spotlight auto-focus. Stored as the disable flag;
// summon-animations toggle above; default false => auto-focus is ON.
bool g_spotlight_autofocus_disabled = false;

// ── V-Sync ───────────────────────────────────────────────────────────────────
// Independent of the frame-rate limits below — see the header for why the two
// used to be one setting and why that made "Unlimited" a lie. Default ON: no
// tearing, matches every existing install's behaviour until this is touched.
bool g_vsync_enabled = true;

// ── Frame-rate limits ────────────────────────────────────────────────────────
// Two numbers, not one: a duel may be animating something the player is watching
// closely, while a menu never does anything that rewards a high refresh rate. The
// menu number is what makes an idle title screen cost almost nothing.
Pacing g_pacing = Pacing::Balanced;
int g_fps_cap      = 144;
int g_menu_fps_cap = 144;

// The offered choices. 0 is unlimited and is deliberately last — with V-Sync
// off (see above) it is the entry that can cost the most, so it should not sit
// next to the default.
const int   kFpsChoice[]      = { 30, 45, 60, 72, 90, 120, 144, 0 };
const char* kFpsChoiceLabel[] = { "30 fps", "45 fps", "60 fps", "72 fps", "90 fps",
                                  "120 fps", "144 fps", "Unlimited" };
constexpr int kFpsChoiceCount = (int)(sizeof(kFpsChoice) / sizeof(kFpsChoice[0]));

const char* FpsLabelFor(int fps) {
    for (int i = 0; i < kFpsChoiceCount; ++i)
        if (kFpsChoice[i] == fps) return kFpsChoiceLabel[i];
    return "Custom";      // hand-edited settings.conf — displayed, not overwritten
}

int ClampFps(int fps) {
    if (fps <= 0)  return 0;           // unlimited
    if (fps < 15)  return 15;          // below this the interface stops responding
    if (fps > 480) return 480;
    return fps;
}
} // namespace

// ── V-Sync ───────────────────────────────────────────────────────────────────
bool GetVsyncEnabled() { return g_vsync_enabled; }

void SetVsyncEnabled(bool on) {
    g_vsync_enabled = on;
    prefs::SetBool("vsync", g_vsync_enabled);
    // Nothing else to do here: App::Run re-reads this live and calls
    // SDL_GL_SetSwapInterval itself. This file deliberately contains no SDL.
}

// ── Frame-rate limit ─────────────────────────────────────────────────────────
Pacing GetPacing() { return g_pacing; }
static void SetPacing(Pacing value) {
    g_pacing = value;
    prefs::SetInt("frame_pacing", static_cast<int>(value));
}
int  GetFpsCap() { return g_fps_cap; }

void SetFpsCap(int fps) {
    g_fps_cap = ClampFps(fps);
    prefs::SetInt("fps_cap", g_fps_cap);
    // Nothing else to do here: App::Run re-reads this live and applies the
    // swap interval / precise limiter itself. This file deliberately contains
    // no SDL.
}

int  GetMenuFpsCap() { return g_menu_fps_cap; }

void SetMenuFpsCap(int fps) {
    g_menu_fps_cap = ClampFps(fps);
    prefs::SetInt("menu_fps_cap", g_menu_fps_cap);
}

PreviewText GetPreviewText() { return g_prev_text; }

float PreviewTextScale() {
    int i = (int)g_prev_text;
    if (i < 0 || i >= (int)PreviewText::COUNT) i = 0;
    return kPrevTextScale[i];
}

UiScale GetUiScale() { return g_ui_scale_sel; }

float UiScaleFactor() {
    int i = (int)g_ui_scale_sel;
    if (i < 0 || i >= (int)UiScale::COUNT) i = (int)UiScale::P100;
    return kUiScaleFactor[i];
}

void SetUiScale(UiScale s) {
    int i = (int)s;
    if (i < 0 || i >= (int)UiScale::COUNT) return;
    g_ui_scale_sel = s;
    prefs::SetInt("ui_scale", i);       // persists immediately
    // Nothing else to do: theme::SetUIScaleFromWindow is called once per frame
    // from the app loop and multiplies by this factor, so the whole interface
    // re-lays-out on the very next frame. Fonts follow too, because ImGui 1.92's
    // dynamic atlas re-rasterises glyphs at the final size rather than resampling
    // an already-baked bitmap — the text gets sharper, not just bigger.
}

// ── Window resolution ────────────────────────────────────────────────────────
Resolution GetResolution() { return g_resolution; }


void ResolutionSize(Resolution r, int& w, int& h) {
    int i = (int)r;
    if (i < 0 || i >= (int)Resolution::COUNT) i = (int)Resolution::R1600x900;
    w = kResW[i];
    h = kResH[i];
}

void StartupResolutionSize(int& w, int& h) { ResolutionSize(g_resolution, w, h); }

void SetResolution(Resolution r) {
    int i = (int)r;
    if (i < 0 || i >= (int)Resolution::COUNT) return;
    g_resolution = r;
    prefs::SetInt("resolution", i);     // persists immediately
    // Re-request even when the selection did not change: the window may have been
    // dragged-resized by hand since, and clicking the entry that is already ticked
    // is the obvious way to ask for it back.
    g_res_request = true;
}

bool g_win_fullscreen = false;
bool g_fs_request     = false;
bool GetWindowFullscreen() { return g_win_fullscreen; }
void SetWindowFullscreen(bool on) {
    g_win_fullscreen = on;
    prefs::SetBool("window_fullscreen", on);
    g_fs_request = true;
}
void NoteWindowFullscreen(bool on) {
    g_win_fullscreen = on;
    prefs::SetBool("window_fullscreen", on);
}
bool ConsumeFullscreenRequest(bool& want) {
    if (!g_fs_request) return false;
    g_fs_request = false;
    want = g_win_fullscreen;
    return true;
}

bool ConsumeResolutionRequest(int& w, int& h) {
    if (!g_res_request) return false;
    g_res_request = false;
    ResolutionSize(g_resolution, w, h);
    return true;
}

static const uint64_t kAllCardAnims = (1ull << (int)CardAnim::COUNT) - 1ull;
static void SaveCardAnims() {                 // saved as two numbers, 31 switches in each
    prefs::SetInt("card_anims_off",  (int)(g_card_anims_off & 0x7FFFFFFFull));
    prefs::SetInt("card_anims_off2", (int)(g_card_anims_off >> 31));
}
bool CardAnimOn(CardAnim a) { return !(g_card_anims_off & (1ull << (int)a)); }
void SetCardAnim(CardAnim a, bool on) {
    if (on) g_card_anims_off &= ~(1ull << (int)a);
    else    g_card_anims_off |=  (1ull << (int)a);
    SaveCardAnims();
}
void SetAllCardAnims(bool on) {
    g_card_anims_off = on ? 0 : kAllCardAnims;
    SaveCardAnims();
}

int  FieldArtStrength() { return g_field_art_str; }
void SetFieldArtStrength(int pct) {
    g_field_art_str = std::clamp(pct, 0, 100);
    prefs::SetInt("field_art_str", g_field_art_str);
}
bool FieldArtMineOnly() { return g_field_art_mine; }
void SetFieldArtMineOnly(bool on) {
    g_field_art_mine = on;
    prefs::SetBool("field_art_mine", on);
}

bool EffectSpotlightAutoFocusEnabled() { return !g_spotlight_autofocus_disabled; }

void SetEffectSpotlightAutoFocusDisabled(bool disabled) {
    g_spotlight_autofocus_disabled = disabled;
    prefs::SetBool("disable_effect_spotlight_autofocus", disabled);   // persists immediately
}

// ── Duel view perspective ─────────────────────────────────────────────────────
// Default is the 3D tabletop tilt. The ENUM VALUES are untouched by that change
// and must stay that way: "duel_view" is persisted as the integer, so renumbering
// DuelView would silently flip the view for everyone who has ever opened this
// page. Only the default and the on-screen order move.
namespace { DuelView g_duel_view = DuelView::Perspective3D; }   // default: 3D perspective

DuelView GetDuelView()      { return g_duel_view; }
bool     Is3DPerspective()  { return g_duel_view == DuelView::Perspective3D; }

void SetDuelView(DuelView v) {
    int i = (int)v;
    if (i < 0 || i >= (int)DuelView::COUNT) return;
    g_duel_view = v;
    prefs::SetInt("duel_view", i);      // persists immediately
}

// ── MD Hands ──────────────────────────────────────────────────────────────────
// Default OFF: the flat row is what every other piece of hand geometry — the
// deal-in flight, the fly-out sourcing, the hover pop — was tuned against, so
// the arc is something you opt into rather than something that arrives with an
// update and moves your hand out from under you.
namespace { bool g_md_hands = true; }   // on by default

bool MdHandsEnabled() { return g_md_hands; }

void SetMdHandsEnabled(bool enabled) {
    g_md_hands = enabled;
    prefs::SetBool("md_hands", enabled);       // persists immediately
}

// ── Attack animation ──────────────────────────────────────────────────────────
// Default is Swing (the card-swing animation) — it's the richer presentation and
// the one the field is tuned for; the arrow stays available for anyone who wants
// the plain read of "attacker → target" with no card motion.
namespace { AttackAnimation g_attack_anim = AttackAnimation::Swing; }

AttackAnimation GetAttackAnimation() { return g_attack_anim; }
bool            AttackSwingEnabled() { return g_attack_anim == AttackAnimation::Swing; }

void SetAttackAnimation(AttackAnimation a) {
    int i = (int)a;
    if (i < 0 || i >= (int)AttackAnimation::COUNT) return;
    g_attack_anim = a;
    prefs::SetInt("attack_anim", i);    // persists immediately
}

namespace { int g_card_speed = 1; bool g_dev_bottom = false; }

// ── Rebindable keys ──────────────────────────────────────────────────────────
// SDL keycodes, kept as plain ints so this file needs nothing from SDL beyond
// the name lookup. Defaults: F3, F4, F11 (SDLK_F1 is 0x4000003A).
namespace {
const int kKeyDefaults[(int)KeyAction::COUNT] = { 0x4000003C, 0x4000003D, 0x40000044 };
const char* const kKeyPrefs[(int)KeyAction::COUNT] = { "key_settings", "key_cardeditor", "key_fullscreen" };
int  g_keys[(int)KeyAction::COUNT] = { 0x4000003C, 0x4000003D, 0x40000044 };
bool g_keys_loaded = false;
int  g_key_capture = -1;          // which action is waiting for a key, or -1
bool g_ace_shown = true, g_perf_shown = false, g_misc_loaded = false;
bool g_show_credits = false;
// ── Card Repositories window ─────────────────────────────────────────────────
bool        g_show_repos = false;
char        g_repo_input[256] = "";
std::string g_repo_msg;            // last add/remove result, shown under the field
bool        g_repo_msg_bad = false;
std::string g_repo_remove;         // folder awaiting "Delete?" confirmation ("" = none)
bool        g_repo_del_open = false;   // the Delete Repository dialog (stacked on the list)
std::vector<std::string> g_repo_expanded;   // folders whose card databases are listed
// Each expanded repository's .cdb files, read from disk at most every 2 seconds
// (and right after a sync) rather than walking the folder every frame.
struct RepoCdbCache { std::vector<std::string> files; double at = -1.0; };
std::unordered_map<std::string, RepoCdbCache> g_repo_cdbs;
bool g_closing = false;           // docked panel is sliding shut
bool g_sec_shut[8] = { false, false, false, false, false, false, false, false };
bool g_sec_shut_loaded = false;
bool g_sec_fold_open = false;     // a section's fold child is currently begun
void LoadKeys() {
    if (g_keys_loaded) return;
    g_keys_loaded = true;
    for (int i = 0; i < (int)KeyAction::COUNT; ++i) {
        const int v = prefs::GetInt(kKeyPrefs[i], kKeyDefaults[i]);
        g_keys[i] = v > 0 ? v : kKeyDefaults[i];
    }
}
void LoadMisc() {
    if (g_misc_loaded) return;
    g_misc_loaded = true;
    g_ace_shown  = prefs::GetBool("menu_ace_card", true);
    g_perf_shown = prefs::GetBool("perf_overlay", false);
}
} // namespace
int  KeyFor(KeyAction a) { LoadKeys(); return g_keys[(int)a]; }
void SetKey(KeyAction a, int code) {
    LoadKeys();
    if (code <= 0) return;
    g_keys[(int)a] = code;
    prefs::SetInt(kKeyPrefs[(int)a], code);
}
bool KeyCaptureActive() { return g_key_capture >= 0; }
void KeyCaptureFeed(int code) {
    if (g_key_capture < 0) return;
    const int which = g_key_capture;
    g_key_capture = -1;
    if (code == 27) return;                         // Escape cancels
    LoadKeys();
    // One key, one action: if another shortcut already uses it, they swap, so
    // no action is ever left without a key.
    for (int i = 0; i < (int)KeyAction::COUNT; ++i)
        if (i != which && g_keys[i] == code) SetKey((KeyAction)i, g_keys[which]);
    SetKey((KeyAction)which, code);
}
void ToggleDetachedFromKey() {
    if (g_restart_prompt) return;
    if (g_open && g_detached) {
        g_open = false;                 // the key again closes what it opened
    } else {
        g_open        = true;
        g_just_opened = true;
        g_detached    = true;
        g_center_next = true;           // centre it, once
        prefs::SetBool("settings_detached", true);
    }
}
bool AceCardShown()  { LoadMisc(); return g_ace_shown; }
void SetAceCardShown(bool on) { LoadMisc(); g_ace_shown = on; prefs::SetBool("menu_ace_card", on); }
bool PerfOverlayShown() { LoadMisc(); return g_perf_shown; }
void SetPerfOverlayShown(bool on) { LoadMisc(); g_perf_shown = on; prefs::SetBool("perf_overlay", on); }
void DevOpen(bool detached, bool scroll_bottom) {
    g_open = true; g_just_opened = true; g_detached = detached;
    g_autoscroll = ui::skin::Autoscroll{};   // never carried over from the last visit
    if (detached) g_center_next = true;
    g_dev_bottom = scroll_bottom;
}
// Dev screenshots only: open with the Card Repositories window up.
void DevOpenRepos() {
    DevOpen(false, true);
    g_show_repos = true;
    // KAIDAN_DEV_REPOS: "open" lists the first repository's databases, "del"
    // opens the Delete dialog for it (nothing is deleted without a click).
    if (const char* m = std::getenv("KAIDAN_DEV_REPOS")) {
        const auto repos = net::repo_sync::LoadConfig();
        if (!repos.empty()) {
            if (std::strstr(m, "open")) g_repo_expanded.push_back(repos.front().folder);
            if (std::strstr(m, "del"))  { g_repo_remove = repos.front().folder; g_repo_del_open = true; }
        }
    }
}
void DevJump(int page) {
    if (page < 0 || page >= (int)Page::COUNT) return;
    g_dev_bottom = false;
    g_page = (Page)page;
    g_scroll_to = page;
}
int   GetCardSpeed()   { return g_card_speed; }
float CardSpeedScale() { return g_card_speed == 0 ? 0.85f : (g_card_speed == 2 ? 1.25f : 1.0f); }
void  SetCardSpeed(int level) {
    if (level < 0 || level > 2) return;
    g_card_speed = level;
    prefs::SetInt("card_speed", level);  // persists immediately
}

// ── Close-up arts ─────────────────────────────────────────────────────────────
// Default ON: a card only gets a close-up if the artwork actually exists in a
// Closeup/ folder, so leaving this enabled costs nothing for the cards that
// don't have one.
namespace { bool g_closeup_arts = true; }

bool CloseupArtsEnabled() { return g_closeup_arts; }

void SetCloseupArtsEnabled(bool enabled) {
    g_closeup_arts = enabled;
    prefs::SetBool("closeup_arts", enabled);   // persists immediately
}

// ── Turn glow ─────────────────────────────────────────────────────────────────
// Default ON: it is the mat-level answer to "whose move is it", and a new player
// is far more likely to be looking at the board than at the LP bar. Stores the
// ENABLED value, matching how the row is phrased.
namespace { bool g_turn_glow = true; }

bool TurnGlowEnabled() { return g_turn_glow; }

void SetTurnGlowEnabled(bool enabled) {
    g_turn_glow = enabled;
    prefs::SetBool("turn_glow", enabled);      // persists immediately
}

// Strength lives beside the on/off rather than folded into it (0 meaning off)
// because the two answer different questions: whether the player wants the cue
// at all, and how loud it should be. Keeping them apart means turning the glow
// off and back on returns it to the brightness they picked instead of to full.
namespace { int g_turn_glow_str = 100; }

int TurnGlowStrength() { return g_turn_glow_str; }

void SetTurnGlowStrength(int pct) {
    if (pct <   0) pct =   0;
    if (pct > 100) pct = 100;
    g_turn_glow_str = pct;
    prefs::SetInt("turn_glow_str", pct);       // persists immediately
}

// ── Face-Down Shown ───────────────────────────────────────────────────────────
// Default OFF — see the header. Stores the SHOWN value, matching the row.
namespace { bool g_facedown_shown = true; }   // on by default

bool FaceDownShown() { return g_facedown_shown; }

void SetFaceDownShown(bool shown) {
    g_facedown_shown = shown;
    prefs::SetBool("facedown_shown", shown);   // persists immediately
}

// ── Hide IP addresses ─────────────────────────────────────────────────────────
// Purely a display switch — see the header. Default OFF.
namespace { bool g_hide_ip = false; }

bool HideIpEnabled() { return g_hide_ip; }

void SetHideIpEnabled(bool enabled) {
    g_hide_ip = enabled;
    prefs::SetBool("hide_ip", enabled);        // persists immediately
}

// ── Battle log verbosity ──────────────────────────────────────────────────────
//
// Read at the EMIT site in ScreenDuel::UpdateBattleLog rather than at the draw
// site: the log keeps only its last 48 entries, so a filtered row that was still
// recorded would push a real one out of the window the player came to read.
namespace {
bool g_log_phases = true;
bool g_log_draws  = true;
bool g_log_moves  = true;
bool g_log_pictures = false;
} // namespace

bool LogPhasesShown() { return g_log_phases; }
void SetLogPhasesShown(bool shown) {
    g_log_phases = shown;
    prefs::SetBool("log_phases", shown);
}
bool LogDrawsShown() { return g_log_draws; }
void SetLogDrawsShown(bool shown) {
    g_log_draws = shown;
    prefs::SetBool("log_draws", shown);
}
bool LogMovesShown() { return g_log_moves; }
void SetLogMovesShown(bool shown) {
    g_log_moves = shown;
    prefs::SetBool("log_moves", shown);
}
bool LogPicturesShown() { return g_log_pictures; }
void SetLogPicturesShown(bool shown) {
    g_log_pictures = shown;
    prefs::SetBool("log_pictures", shown);
}

// ── The game's data folder ────────────────────────────────────────────────────
//
// The working directory the game was started in — the one holding configs/,
// decks/, replays/ and the custom card files. Resolved once and cached: it
// cannot change while the process is running, and current_path() touches the
// filesystem.
const char* DataFolderPath() {
    static std::string path;
    if (path.empty()) {
        std::error_code ec;
        const auto p = std::filesystem::current_path(ec);
        path = ec ? std::string(".") : p.string();
    }
    return path.c_str();
}

void OpenDataFolder() {
    // platform::OpenWithDefaultApp, not a hand-rolled ShellExecute here.
    //
    // This project already had exactly this: the deck editor opens a card's .lua
    // in the user's editor through it, and it is the one place that knows how to
    // hand a path to each platform's shell without a console window flashing up
    // or a space in the user's name breaking the quoting. A second copy of that
    // knowledge in this file is the duplication Aimer keeps asking me to stop
    // making — and it would be the copy that rots, because nobody exercises it.
    platform::OpenWithDefaultApp(DataFolderPath());
}

const char* MaskIp(const char* ip) {
    if (!g_hide_ip) return ip ? ip : "";
    // Same dotted shape as a v4 address so the line doesn't visibly change width
    // when the setting is flipped. Deliberately NOT a partial mask (192.168.x.x):
    // the first two groups of a home LAN address are near-universal, but a public
    // address's first groups are exactly the part that identifies you.
    return "***.***.***.***";
}

void SetPreviewText(PreviewText p) {
    int i = (int)p;
    if (i < 0 || i >= (int)PreviewText::COUNT) return;
    g_prev_text = p;
    prefs::SetInt("preview_text", i);
}

CardBack GetCardBack() { return g_card_back; }

const char* CardBackTexture() {
    int i = (int)g_card_back;
    if (i < 0 || i >= (int)CardBack::COUNT) i = 0;
    static const CardBand own[(int)CardBack::COUNT] = { CardBand::Ochre, CardBand::Charcoal, CardBand::Russet, CardBand::None };
    const CardBand band = g_card_band == CardBand::Auto ? own[i] : g_card_band;
    if (band == CardBand::None) return kCardBackTex[i];
    static std::string names[(int)CardBack::COUNT][(int)CardBand::COUNT];       // made once each: asked for by every card, every frame
    std::string& n = names[i][(int)band];
    if (n.empty()) n = std::string(kCardBackTex[i]) + "+band_" + kCardBandTex[(int)band];
    return n.c_str();
}

CardBand GetCardBand() { return g_card_band; }
void SetCardBand(CardBand b) {
    if ((int)b < 0 || b >= CardBand::COUNT || b == g_card_band) return;
    const std::string was = CardBackTexture();
    g_card_band = b;
    if (was != CardBackTexture()) textures::ReleaseUI(was.c_str());             // as SetCardBack
    prefs::SetInt("card_band", (int)b);
}

CardEdges GetCardEdges() { return ui::g_stock_edges ? CardEdges::Stock : CardEdges::Band; }
void SetCardEdges(CardEdges e) {
    ui::g_stock_edges = e != CardEdges::Band;
    prefs::SetInt("card_edges", ui::g_stock_edges ? 0 : 1);
}

void SetCardBack(CardBack cb) {
    int i = (int)cb;
    if (i < 0 || i >= (int)CardBack::COUNT) return;
    // The back being replaced, and every pre-scaled copy of it (~1 MB each),
    // stayed resident for the rest of the session: clicking through the designs
    // kept them all. Released at the start of the next frame — after this one,
    // which may still draw it, has been presented.
    if (cb != g_card_back) textures::ReleaseUI(CardBackTexture());
    g_card_back = cb;
    prefs::SetInt("card_back", i);      // persists immediately
}

void InitPrefs() {
    prefs::Init();
    int i = prefs::GetInt("card_back", (int)CardBack::Red);
    if (i < 0 || i >= (int)CardBack::COUNT) i = (int)CardBack::Red;
    g_card_back = (CardBack)i;
    ui::g_stock_edges = prefs::GetInt("card_edges", 0) != 1;
    i = prefs::GetInt("card_band", 0);
    g_card_band = i < 0 || i >= (int)CardBand::COUNT ? CardBand::Auto : (CardBand)i;

    // Background: stored as a file stem. Resolve it against what is actually on
    // disk now — a clip that has since been deleted simply falls back to the
    // default rather than leaving a dangling choice.
    g_log_phases = prefs::GetBool("log_phases", true);
    g_log_draws  = prefs::GetBool("log_draws",  true);
    g_log_moves  = prefs::GetBool("log_moves",  true);
    g_log_pictures = prefs::GetBool("log_pictures", false);

    int pt = prefs::GetInt("preview_text", (int)PreviewText::Medium);
    if (pt < 0 || pt >= (int)PreviewText::COUNT) pt = (int)PreviewText::Medium;
    g_prev_text = (PreviewText)pt;

    int us = prefs::GetInt("ui_scale", (int)UiScale::P100);
    if (us < 0 || us >= (int)UiScale::COUNT) us = (int)UiScale::P100;
    g_ui_scale_sel = (UiScale)us;

    // Loaded directly into the variable, NOT through SetResolution — that would
    // raise the one-shot resize request, and App::Init already seeds the window
    // from StartupResolutionSize(). Asking the loop to resize a window that is
    // already the right size would be harmless but pointless.
    int rs = prefs::GetInt("resolution", (int)Resolution::R1600x900);
    if (rs < 0 || rs >= (int)Resolution::COUNT) rs = (int)Resolution::R1600x900;
    g_resolution = (Resolution)rs;
    // Fullscreen last time: ask the app loop to switch on its first frame.
    g_win_fullscreen = prefs::GetBool("window_fullscreen", false);
    g_fs_request     = g_win_fullscreen;

    // Loaded straight into the variables for the same reason as the resolution
    // above: the setters persist, and persisting a value we just read back is a
    // pointless write. App::Run picks these up on its own schedule.
    g_vsync_enabled = prefs::GetBool("vsync", true);
    const int pacing = prefs::GetInt("frame_pacing", 1);
    g_pacing = (pacing >= 0 && pacing <= 2) ? static_cast<Pacing>(pacing) : Pacing::Balanced;
    g_fps_cap      = ClampFps(prefs::GetInt("fps_cap", 144));
    g_menu_fps_cap = ClampFps(prefs::GetInt("menu_fps_cap", 144));

    int pg = prefs::GetInt("settings_page", (int)Page::General);
    g_page = Page::General;
    for (int k = 0; k < (int)Page::COUNT; ++k) if (kPageKey[k] == pg) g_page = (Page)k;
    g_detached = prefs::GetBool("settings_detached", false);

    // Before there was a switch for each, one setting covered the five summon
    // cut-ins: someone who had it off keeps those five off.
    const int anims_off = prefs::GetInt("card_anims_off", -1);
    if (anims_off < 0) g_card_anims_off = prefs::GetBool("disable_summon_anims", false) ? 0x1F : 0;
    else g_card_anims_off = (uint64_t)anims_off | ((uint64_t)std::max(0, prefs::GetInt("card_anims_off2", 0)) << 31);
    g_card_anims_off &= kAllCardAnims;
    g_field_art_mine = prefs::GetBool("field_art_mine", false);
    g_field_art_str  = std::clamp(prefs::GetInt("field_art_str", 100), 0, 100);
    g_spotlight_autofocus_disabled =
        prefs::GetBool("disable_effect_spotlight_autofocus", false);

    int dv = prefs::GetInt("duel_view", (int)DuelView::Perspective3D);
    if (dv < 0 || dv >= (int)DuelView::COUNT) dv = (int)DuelView::Perspective3D;
    g_duel_view = (DuelView)dv;
    // Dev: KAIDAN_DEV_VIEW=flat|3d shows that duel view for this run only,
    // without touching the saved preference (screenshot runs of both views).
    if (const char* v = std::getenv("KAIDAN_DEV_VIEW")) {
        if (std::strcmp(v, "flat") == 0) g_duel_view = DuelView::TopDown;
        else if (std::strcmp(v, "3d") == 0) g_duel_view = DuelView::Perspective3D;
    }

    int av = prefs::GetInt("attack_anim", (int)AttackAnimation::Swing);
    if (av < 0 || av >= (int)AttackAnimation::COUNT) av = (int)AttackAnimation::Swing;
    g_attack_anim = (AttackAnimation)av;
    {
        int cs = prefs::GetInt("card_speed", 1);
        g_card_speed = (cs < 0 || cs > 2) ? 1 : cs;
    }

    g_closeup_arts = prefs::GetBool("closeup_arts", true);
    // The `true` here has to agree with the static initializer above. GetBool
    // returns the default for a key that isn't in settings.conf, which is every
    // config file written before this setting existed — so a player upgrading
    // gets the glow ON, and the key only appears on disk once they touch the row.
    g_turn_glow    = prefs::GetBool("turn_glow", true);
    // Clamped inline rather than routed through SetTurnGlowStrength: the setter
    // persists, and calling it here would rewrite settings.conf on every launch
    // just to store a value that came out of settings.conf. A hand-edited or
    // corrupted file can still hold anything, hence the clamp.
    {
        int tgs = prefs::GetInt("turn_glow_str", 100);
        if (tgs <   0) tgs =   0;
        if (tgs > 100) tgs = 100;
        g_turn_glow_str = tgs;
    }
    // Default false, agreeing with the static initializer above: an upgrading
    // player's settings.conf has no such key, and the aid should stay off until
    // it is asked for.
    g_facedown_shown = prefs::GetBool("facedown_shown", true);
    g_hide_ip      = prefs::GetBool("hide_ip", false);
    g_md_hands     = prefs::GetBool("md_hands", true);

    ScanBackgrounds();
    std::string want = prefs::GetStr("background", "main_menu");
    g_bg_idx = -1;
    if (!want.empty()) {
        for (int k = 0; k < (int)g_bgs.size(); ++k)
            if (g_bgs[(size_t)k].stem == want) { g_bg_idx = k; break; }
        // First run (or the saved clip is gone): prefer main_menu, else the first.
        if (g_bg_idx < 0 && !prefs::GetStr("background", "").empty()) {
            // an explicit choice that no longer exists -> None
        } else if (g_bg_idx < 0 && !g_bgs.empty()) {
            for (int k = 0; k < (int)g_bgs.size(); ++k)
                if (g_bgs[(size_t)k].stem == "main_menu") { g_bg_idx = k; break; }
            if (g_bg_idx < 0) g_bg_idx = 0;
        }
    }

    int bm = prefs::GetInt("background_mode", (int)BackgroundMode::Video);
    if (bm < 0 || bm > (int)BackgroundMode::Image) bm = (int)BackgroundMode::Video;
    g_bg_mode = (BackgroundMode)bm;

    // Background image: same stem-based resolution as the video clip above, but
    // the fallback is simpler — an unset or missing choice is just the built-in
    // Black (-1), no "prefer a default file" step needed.
    ScanBackgroundImages();
    std::string want_img = prefs::GetStr("background_image", "");
    g_bg_img_idx = -1;
    if (!want_img.empty()) {
        for (int k = 0; k < (int)g_bg_images.size(); ++k)
            if (g_bg_images[(size_t)k].stem == want_img) { g_bg_img_idx = k; break; }
    }
}

bool IsOpen() { return g_open; }
void Close() {
    if (g_restart_prompt) { g_restart_prompt = false; return; }
    g_open = false;
}

bool PointerInPanel() {
    if (g_restart_prompt) return true;
    ImGuiIO& pio = ImGui::GetIO();
    ImVec2 mp = pio.MousePos;
    // The tab, from its own geometry rather than from a cache. It is a fixed rect
    // in the top-right corner that exists whether or not the panel is open, and
    // deriving it here means this answer can never be a frame out of date — which
    // it was, once the panel became movable.
    const float tw = S(150.0f), th = S(50.0f);
    const float tx = pio.DisplaySize.x - tw;
    if (mp.x >= tx && mp.x <= pio.DisplaySize.x && mp.y >= 0.0f && mp.y <= th)
        return true;
    if (!g_rect_valid) return false;
    return mp.x >= g_rect_min.x && mp.x <= g_rect_max.x &&
           mp.y >= g_rect_min.y && mp.y <= g_rect_max.y;
}

void Render(App& app, bool in_duel) {
    ImGuiIO& io = ImGui::GetIO();
    float sw = io.DisplaySize.x;
    float sh = io.DisplaySize.y;

    // ── Tab geometry (top-right) ───────────────────────────────────────────────
    float tab_w = S(150.0f);
    float tab_h = S(50.0f);
    float tab_x = sw - tab_w;
    ImVec2 tmin(tab_x, 0.0f);
    ImVec2 tmax(tab_x + tab_w, tab_h);

    // Manual hover + click detection (independent of window z-order)
    ImVec2 mp = io.MousePos;
    bool over_tab = (mp.x >= tmin.x && mp.x <= tmax.x && mp.y >= tmin.y && mp.y <= tmax.y);

    // ── Draw the tab on the foreground list (always on top) ───────────────────
    // No background fill behind the tab — the "KAI / DAN / SETTINGS" text stays
    // over the transparent screen whether the panel is open or closed (an opaque
    // plate here read as an ugly gray box over the title).
    ImDrawList* fg = ImGui::GetForegroundDrawList();

    // Resting tints lifted to match the menu below: this tab sits over the same
    // near-black title screen, so plain MIST/ASH read as grey text there too.
    // Eased, so the tab warms up under the pointer instead of flipping colour.
    {
        const float want = (g_open || over_tab) ? 1.0f : 0.0f;
        float k = io.DeltaTime * (want > g_tab_hot ? 16.0f : 9.0f);
        if (k > 1.0f) k = 1.0f;
        g_tab_hot += (want - g_tab_hot) * k;
    }
    ImU32 top_col = ui::skin::LerpCol(theme::U32(theme::HEX_MIST_LIT),
                                      theme::U32(theme::HEX_WHITE), g_tab_hot);
    ImU32 bot_col = g_open ? theme::U32(theme::HEX_CRIMSON)
                           : ui::skin::LerpCol(theme::U32(theme::HEX_ASH_LIT),
                                               theme::U32(theme::HEX_GOLD), g_tab_hot);
    const char* top = "KAI / DAN";
    const char* bot = "SETTINGS";
    // While a card's own cut-in darkens the duel the tab goes dark with it, unless it is being used.
    const float shown = 1.0f - signature_fx::Veil() * (g_open ? 0.0f : 1.0f - g_tab_hot);
    auto lit = [shown](ImU32 c) { return (c & ~IM_COL32_A_MASK) | ((ImU32)((c >> IM_COL32_A_SHIFT) * shown) << IM_COL32_A_SHIFT); };
    top_col = lit(top_col); bot_col = lit(bot_col);
    ImVec2 ts = ImGui::CalcTextSize(top);
    ImVec2 bs = ImGui::CalcTextSize(bot);
    float cx = tab_x + tab_w * 0.5f;

    fg->AddText(ImVec2(cx - ts.x * 0.5f, S(7.0f)), top_col, top);
    float bar_y = tab_h * 0.5f + S(2.0f);
    float bar_hw = (ts.x > bs.x ? ts.x : bs.x) * 0.5f + S(4.0f);
    fg->AddLine(ImVec2(cx - bar_hw, bar_y), ImVec2(cx + bar_hw, bar_y),
                lit(theme::U32(theme::HEX_BORDER_LIT)), 1.0f);
    // A gold underline that grows out from the centre as the tab lights up.
    if (g_tab_hot > 0.01f)
        fg->AddLine(ImVec2(cx - bar_hw * g_tab_hot, bar_y), ImVec2(cx + bar_hw * g_tab_hot, bar_y),
                    theme::U32(g_open ? theme::HEX_CRIMSON : theme::HEX_GOLD, 0.85f * g_tab_hot),
                    S(1.5f));
    fg->AddText(ImVec2(cx - bs.x * 0.5f, bar_y + S(3.0f)), bot_col, bot);

    // ── Handle the toggle click (after drawing) ───────────────────────────────
    // The tab must not fire when a DETACHED panel is parked over it — otherwise a
    // click on its header or dock button also toggles the overlay shut.
    //
    // Tested against the panel's own cached rect, NOT against io.WantCaptureMouse.
    // WantCaptureMouse was the first attempt and it broke the tab outright: every
    // screen in this game draws into a full-screen ImGui window, so ImGui reports
    // that it wants the mouse essentially everywhere, and the guard was true on
    // every frame. The tab simply stopped opening the panel.
    const bool over_detached =
        g_open && g_detached && g_rect_valid &&
        mp.x >= g_rect_min.x && mp.x <= g_rect_max.x &&
        mp.y >= g_rect_min.y && mp.y <= g_rect_max.y;
    if (!g_restart_prompt && over_tab && !over_detached &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_open = !g_open;
        if (g_open) g_just_opened = true;
        ui::skin::ClickSound();
    }

    // ── F3: open Settings as a centred, movable window ───────────────────────
    // A keyboard route in, from anywhere, landing in the middle of the screen
    // where the eye already is — the shape every other game uses for this.
    //
    // Guarded on WantTextInput so it cannot fire while the player is typing a
    // deck name, a LAN address or a chat line; F3 in a text field must be a
    // keystroke, not a global command. Repeat is off, so holding it does not
    // strobe the panel.
    // (The key itself is rebindable now, so it is read in the app's event loop,
    // which calls ToggleDetachedFromKey().)

    // Closing: the docked column slides back out the way it came in rather
    // than vanishing. `g_closing` keeps it drawn for those few frames.
    {
        static bool s_was_open = false;
        if (s_was_open && !g_open && !g_detached && g_open_anim > 0.0f) g_closing = true;
        if (g_open) g_closing = false;
        s_was_open = g_open;
        if (g_closing) {
            g_open_anim -= io.DeltaTime * 8.5f;
            if (g_open_anim <= 0.0f) { g_open_anim = 0.0f; g_closing = false; }
        }
    }
    if (!g_open && !g_closing) {
        // Tab still blocks clicks even when the panel is closed.
        g_rect_min = tmin; g_rect_max = tmax; g_rect_valid = true;
        g_open_anim = 0.0f;
        g_scroll_glide = -1.0f;
        g_key_capture = -1;
        return;
    }
    // Entrance: ~150ms, ease-out. Only the docked column uses it (it slides in
    // from the screen edge); a detached window appears where it was left.
    if (g_open && g_open_anim < 1.0f) {
        g_open_anim += io.DeltaTime * 6.5f;
        if (g_open_anim > 1.0f) g_open_anim = 1.0f;
    }
    const float open_e     = 1.0f - (1.0f - g_open_anim) * (1.0f - g_open_anim) * (1.0f - g_open_anim);
    const float open_slide = (1.0f - open_e) * (g_closing ? S(300.0f) : S(56.0f));

    // ── Overlay panel — mostly-opaque dark plate with a thin gold lining, compact
    //    text, each toggle BUTTON to the LEFT of its volume slider. ─────────────
    // S(268), up from S(232). The design-port row is a caption with a
    // sub-caption on the left and a real control flush right; at 232 that row
    // stacked on every single line, which is the fallback layout, not the
    // intended one. Thirty-six points buys the side-by-side shape back without
    // taking a meaningful extra bite out of the board.
    float pan_w = S(268.0f);
    float pan_x = sw - pan_w;
    // Detached: a real window — sized once, centred on request, moved by its
    // header (see the drag handle below), and resizable within sane bounds.
    // Docked: exactly where it has always been, pinned under the tab.
    if (g_detached) {
        // Apply the previous frame's drag BEFORE Begin().
        //
        // Moving the window from inside Begin/End offsets the widgets but not the
        // frame that was already emitted: the plate, the gold border and the clip
        // rect stay at the old position for that frame, so a fast drag visibly
        // tears the chrome away from its contents. Accumulating the delta and
        // spending it here means the whole window moves as one thing, one frame
        // later — which at 60fps is 16ms nobody can see.
        // EXACTLY ONE SetNextWindowPos per frame, and that is why the header drag
        // did nothing before.
        //
        // SetNextWindowPos does not queue: each call REPLACES the pending request,
        // condition and all. The drag position was being set first and then
        // overwritten by the centring call below it, which carries
        // ImGuiCond_FirstUseEver — a condition that is false on every frame after
        // the first, so Begin() discarded the request entirely and the window
        // never moved. The cursor changed, the button was active, and nothing
        // happened: all three symptoms of a request that was silently dropped.
        // Opens landscape: 20% wider than it is tall, and it STAYS that shape
        // when the stage forces it smaller.
        //
        // The previous version set a width and a height and then clamped each
        // against the display independently, which quietly changed the aspect
        // whenever either clamp bit — on a 900px-tall window the height was
        // trimmed and the width was not, so the window opened at a shape nobody
        // chose. Here the ratio is the fixed quantity: pick a height, derive the
        // width from it, and if the width does not fit, derive the height back
        // from the width instead. Both clamps preserve the proportion.
        //
        // Landscape because the content is landscape. Every row in this panel is
        // "a caption on the left, controls on the right", and the rail takes a
        // fixed bite out of the left before any of that starts — height buys
        // nothing but scrolling, while width is what stops the toggles wrapping
        // onto a second line.
        constexpr float kAspect = 1.20f;              // width / height
        ImVec2 def_size(0.0f, S(480.0f));
        def_size.x = def_size.y * kAspect;
        const float max_w = sw - S(40.0f);
        const float max_h = sh - S(40.0f);
        if (def_size.y > max_h) { def_size.y = max_h; def_size.x = def_size.y * kAspect; }
        if (def_size.x > max_w) { def_size.x = max_w; def_size.y = def_size.x / kAspect; }
        // Has the stage moved under us since this window was last sized?
        //
        // prev_w/prev_h are captured BEFORE the globals are overwritten, and that
        // is the whole of Aimer's "the menu shifts places and doesnt follow the
        // place it should be after resize ... ends up in the new resized lower
        // left corner". The re-anchor below divides the panel's centre by the
        // stage to get a FRACTION, and it was dividing last frame's centre by
        // THIS frame's stage — which algebraically gives back the same centre in
        // PIXELS (sw * (c/sw) == c). So the panel held an absolute position while
        // the stage moved out from under it, and the edge clamps at the end then
        // walked it into whichever corner it had been pushed past. Dragging a
        // window edge runs this every frame, so the error compounded over the
        // whole drag instead of showing up once.
        const float prev_w = g_stage_w, prev_h = g_stage_h;
        const bool stage_changed =
            (g_stage_w != sw) || (g_stage_h != sh) || (g_stage_scale != theme::S(1.0f));
        g_stage_w = sw; g_stage_h = sh; g_stage_scale = theme::S(1.0f);
        const bool first_layout = (g_last_win_size.x <= 0.0f);

        const bool have_drag = (g_drag_accum.x != 0.0f || g_drag_accum.y != 0.0f);
        if (g_center_next) {
            ImGui::SetNextWindowPos(ImVec2(sw * 0.5f, sh * 0.5f), ImGuiCond_Always,
                                    ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(def_size, ImGuiCond_Always);
            g_center_next = false;
            g_drag_accum  = ImVec2(0.0f, 0.0f);   // a re-centre outranks a drag
        } else if (have_drag) {
            ImGui::SetNextWindowPos(ImVec2(g_last_win_pos.x + g_drag_accum.x,
                                           g_last_win_pos.y + g_drag_accum.y),
                                    ImGuiCond_Always);
            ImGui::SetNextWindowSize(def_size, ImGuiCond_FirstUseEver);
            g_drag_accum = ImVec2(0.0f, 0.0f);
        } else if (g_size_accum.x != 0.0f || g_size_accum.y != 0.0f) {
            // Resize from our own grip, spent the frame after it was gathered so
            // the window frame and its contents change size together.
            ImGui::SetNextWindowSize(ImVec2(g_last_win_size.x + g_size_accum.x,
                                            g_last_win_size.y + g_size_accum.y),
                                     ImGuiCond_Always);
            g_size_accum = ImVec2(0.0f, 0.0f);
        } else if (stage_changed && !first_layout) {
            // The game window was resized (or the UI scale changed). Re-derive
            // the size from the new stage and keep the panel on it, preserving
            // where the player had put it: the CENTRE is carried across in
            // fractions of the stage, so a window dragged to the top-right stays
            // top-right instead of being yanked back to the middle.
            // Against the stage the panel was actually placed on — see prev_w.
            const float fx = (prev_w > 1.0f)
                ? (g_last_win_pos.x + g_last_win_size.x * 0.5f) / prev_w : 0.5f;
            const float fy = (prev_h > 1.0f)
                ? (g_last_win_pos.y + g_last_win_size.y * 0.5f) / prev_h : 0.5f;
            float nx = sw * ((fx > 0.0f && fx < 1.0f) ? fx : 0.5f) - def_size.x * 0.5f;
            float ny = sh * ((fy > 0.0f && fy < 1.0f) ? fy : 0.5f) - def_size.y * 0.5f;
            const float m = S(10.0f);
            if (nx < m) nx = m;
            if (ny < m) ny = m;
            if (nx + def_size.x > sw - m) nx = sw - m - def_size.x;
            if (ny + def_size.y > sh - m) ny = sh - m - def_size.y;
            if (nx < m) nx = m;
            if (ny < m) ny = m;
            ImGui::SetNextWindowPos(ImVec2(nx, ny), ImGuiCond_Always);
            ImGui::SetNextWindowSize(def_size, ImGuiCond_Always);
        } else {
            ImGui::SetNextWindowPos(ImVec2(sw * 0.5f, sh * 0.5f),
                                    ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(def_size, ImGuiCond_FirstUseEver);
        }
        // A floor that keeps the rail and a readable column of content, and a
        // ceiling that keeps the window inside the stage.
        // Minimum keeps the same landscape bias, so dragging the corner in does
        // not leave a window too narrow for a row of toggles.
        ImGui::SetNextWindowSizeConstraints(ImVec2(S(384.0f), S(240.0f)),
                                            ImVec2(sw - S(20.0f), sh - S(20.0f)));
    } else {
        // Explicit height, not AlwaysAutoResize.
        //
        // The content is now a child window that fills whatever room is left, and
        // a fill-height child inside an auto-resizing parent is circular: the
        // parent asks the child how tall it wants to be, the child answers "as
        // tall as the parent". ImGui resolves that by collapsing to nothing. So
        // the docked panel takes the full height under the tab and the child
        // scrolls inside it — which is also what the blueprint shows.
        ImGui::SetNextWindowPos(ImVec2(pan_x + open_slide, tab_h));
        float dock_h = sh - tab_h - S(8.0f);
        if (dock_h < S(150.0f)) dock_h = S(150.0f);
        ImGui::SetNextWindowSize(ImVec2(pan_w, dock_h));
    }

    // ── Docked density ───────────────────────────────────────────────────────
    //
    // The docked panel is a COLUMN, not a window: it gets roughly a fifth of the
    // screen's width where the detached one gets whatever it is dragged to. Laid
    // out at the same scale it wore switches, segmented groups and footer
    // buttons sized for a window twice its width — Aimer's "too large icons", and
    // the reason RESET and CLOSE overlapped each other in the footer.
    //
    // One factor, applied to theme::g_ui_scale for the life of the panel, so
    // EVERY S() below it moves together: type, row heights, switches, sliders,
    // padding, the lot. Multiplying the CURRENT scale rather than fit's captured
    // base on purpose — this is a density choice about this panel, not a fit
    // solve, and it must compose with whatever scale the frame is already at.
    //
    // The window's OUTER size is decided above and is deliberately outside this:
    // the panel occupies the same strip of screen as before, it just uses it
    // better.
    const float dens = g_detached ? 1.0f : 0.78f;
    const float scale_saved = theme::g_ui_scale;
    theme::g_ui_scale = scale_saved * dens;

    if (g_just_opened) { ImGui::SetNextWindowFocus(); g_just_opened = false; }
    // Mostly visible: only a touch of transparency so the board reads faintly
    // behind it (was ~41% opaque, which washed the panel out).
    // ── Palette ──────────────────────────────────────────────────────────────
    // The blueprint is not neutral dark grey with red accents; it is a warm,
    // nearly-black MAROON with gold rules and crimson controls. The difference is
    // small per-channel and large on screen: a grey panel over this game's
    // near-black red board reads as a foreign dialog dropped on top of it, while
    // a warm one reads as part of the same table.
    // Round 196: the panel is drawn by skin::DpPanel, the same gradient body and
    // gold rim the Duel Settings dialog, the waiting room and both
    // browsers wear. ImGui therefore paints NO background and NO border for this
    // window — a plate under the plate would show at every rounded corner.
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0, 0, 0, 0));
    // The blueprint's accent is crimson, not the stock ImGui blue that every
    // slider grab and scrollbar has been quietly wearing. Pushed at the panel
    // level so it reaches the arranger's child windows too.
    ImGui::PushStyleColor(ImGuiCol_SliderGrab,        theme::Col(theme::HEX_DP_GOLD, 0.95f));
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive,  theme::Col(theme::HEX_DP_GOLD_HI, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg,           theme::Col(theme::HEX_DP_FIELD, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered,    theme::Col(theme::HEX_DP_FIELD, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive,     theme::Col(theme::HEX_DP_FIELD, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,       ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,     ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive,  ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_CheckMark,         theme::Col(theme::HEX_DP_GOLD_HI, 1.00f));
    // Body text is warm off-white rather than ImGui's flat grey, separators are
    // gold at a whisper, and combo rows highlight crimson like everything else
    // that answers the mouse in this panel.
    ImGui::PushStyleColor(ImGuiCol_Text,           theme::Col(theme::HEX_DP_INK, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled,   theme::Col(theme::HEX_DP_DIM, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_Separator,      theme::Col(theme::HEX_DP_GOLD, 0.20f));
    ImGui::PushStyleColor(ImGuiCol_Header,         theme::Col(theme::HEX_DP_RED_T, 0.34f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered,  theme::Col(theme::HEX_DP_RED_T, 0.46f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,   theme::Col(theme::HEX_DP_RED_T, 0.58f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg,        theme::Col(theme::HEX_DP_MENU, 0.985f));
    // Vertical padding/spacing trimmed ~35% from the original (S(10)/S(8)) —
    // the panel had a lot of extra air between rows/sections. Horizontal
    // padding/spacing is left as-is; only vertical density changes.
    // Tightened: the panel is a list of one-line decisions now, and the old
    // spacing was sized for two-line rows with a paragraph under half of them.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    ImVec2(S(14.0f), S(10.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,      ImVec2(S(5.0f), S(2.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,    S(3.0f));
    // ── Make the panel's INTERNAL metrics scale too ───────────────────────────
    // Everything that decides this panel's layout — pan_w, the gaps, the font —
    // is a multiple of g_ui_scale, EXCEPT the four ImGui style metrics below.
    // theme::Apply() runs once at startup and nothing ever calls
    // ImGui::GetStyle().ScaleAllSizes(), so FramePadding/ItemInnerSpacing/
    // ScrollbarSize/GrabMinSize keep ImGui's stock ABSOLUTE pixel values (4,3 /
    // 4,4 / 14 / 12) forever. On a 1440p screen g_ui_scale is 2.0 and that
    // happens to look right, which is why it was never noticed. On a shorter
    // window g_ui_scale drops (a 1002px-tall window gives ~1.39), so the panel
    // and its text shrink to ~70% while every button's horizontal padding and
    // every checkbox's inner gap stay exactly where they were. Rows that fit at
    // 1440p then run past the right edge — which is the "XL is cut off" report.
    //
    // The values below are chosen so that S(v) reproduces the stock number
    // EXACTLY at the 2.0 reference (S(2.0)=4, S(1.5)=3, S(7.0)=14, S(6.0)=12).
    // A 1440p install therefore renders byte-identically to before; only smaller
    // (and larger) scales change, and they change to be proportional.
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,      ImVec2(S(2.0f), S(1.5f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing,  ImVec2(S(2.0f), S(2.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,     S(12.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize,       S(6.0f));

    // NoMove in BOTH modes, even detached. The window is dragged by its header
    // and only by its header (see the drag handle below): an ImGui window with no
    // title bar is otherwise moved by dragging ANY empty space in it, which means
    // a missed click beside a slider slides the whole panel across the screen.
    // That is the difference between a window and a thing that wanders.
    // NoScrollWithMouse + NoScrollbar on the PANEL itself, in both modes. Only
    // the content column inside it scrolls. Without these the wheel, used over
    // the header, the rail or the footer, scrolled the whole panel — and the
    // footer is positioned from the panel's own rectangle, so every notch pushed
    // the content taller, which made room for another notch: the panel could be
    // scrolled downward for ever, dragging its header off the top as it went.
    ImGuiWindowFlags win_flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoMove     | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (g_detached) {
        // NoResize kills ImGui's own corner grips — see g_size_accum. The panel
        // is still resizable, from the smaller grip drawn in the footer.
        win_flags |= ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoResize;
    } else {
        win_flags |= ImGuiWindowFlags_NoResize;
    }
    ImGui::Begin("##settings_panel", nullptr, win_flags);
    // Belt and braces: the panel never scrolls, whatever asked it to.
    if (ImGui::GetScrollY() != 0.0f) ImGui::SetScrollY(0.0f);

    // ── The panel's own type size, in S() ────────────────────────────────────
    //
    // This was SetWindowFontScale(0.76f), and that is the round-188 trap: the
    // window font scale multiplies style.FontSizeBase, which is a FIXED atlas
    // figure carrying no g_ui_scale at all, while every metric around it is an
    // S() value that carries it in full. The two agree at the 2.0 reference and
    // drift apart everywhere else — which is the same fault that made the Duel
    // Settings dialog shake, met here as rows whose text and boxes scale at
    // different rates.
    //
    // Pushing an explicit S() size makes the type one more proportional term in
    // a layout built entirely out of them.
    ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(14.0f)));

    // The panel itself, under everything: gradient body and one gold rim. Drawn to the window's own list at the window's rect, so it
    // sits behind the content and inside the clip.
    {
        // At the FULL scale, not the docked density: the rim is chrome, and a
        // thinner rim on the docked panel would make it read as a lesser thing
        // than the same panel floating.
        const float d_save = theme::g_ui_scale;
        theme::g_ui_scale = scale_saved;
        const ImVec2 pmin = ImGui::GetWindowPos();
        const ImVec2 pmax(pmin.x + ImGui::GetWindowSize().x,
                          pmin.y + ImGui::GetWindowSize().y);
        ui::skin::DpPanel(ImGui::GetWindowDrawList(), pmin, pmax);
        theme::g_ui_scale = d_save;
    }

    // Portion of a pill sprite that is its rounded cap, per side. Declared HERE,
    // immediately above its only user: it was left behind when drawPill was moved
    // up to sit before toggleBtn, and a constant that lives fifty lines below the
    // lambda that reads it is a build break waiting for the next move.
    // ── Pill geometry ────────────────────────────────────────────────────────
    // The pill sprites are 320x76 with the SOLID PLATE at x 10..309, y 10..65 —
    // a ten-pixel margin holding an outer glow, which the hover and pressed
    // frames fill right out to the canvas edge.
    //
    // That margin is CROPPED, not drawn. Letting it render (either inside the
    // button's footprint or spilling outside it) is what reads as bloom leaking
    // off the button, and it is the same thing the duel's phase buttons avoid by
    // drawing only their plate. So every sample below is taken from inside the
    // plate box and the glow never reaches the screen — the button is exactly the
    // rectangle it claims to be.
    const float kPlateX    = 10.0f / 320.0f;  // margin, as a fraction of canvas
    const float kPlateY    = 10.0f /  76.0f;
    const float kCapPlate  = 0.12f;           // cap width, as a fraction of PLATE

    auto drawPill = [&](const char* tex, ImVec2 a, ImVec2 b) -> bool {
        int tw = 0, th = 0;
        ImTextureID t = textures::GetUI(tex, &tw, &th);
        if (!t || tw <= 0 || th <= 0) return false;

        // The plate, in uv.
        const float u0 = kPlateX, u1 = 1.0f - kPlateX;
        const float v0 = kPlateY, v1 = 1.0f - kPlateY;
        const float span = u1 - u0;

        // Cap width on screen, kept at the plate's own aspect so the rounded ends
        // never smear, and clamped so a narrow button gets two caps rather than
        // two overlapping ones.
        const float plate_w_px = (float)tw * span;
        const float plate_h_px = (float)th * (v1 - v0);
        const float h = b.y - a.y, w = b.x - a.x;
        float cap = h * (plate_w_px * kCapPlate / plate_h_px);
        if (cap > w * 0.5f) cap = w * 0.5f;

        const float cu = span * kCapPlate;    // cap width in uv
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddImage(t, a, ImVec2(a.x + cap, b.y),
                     ImVec2(u0, v0), ImVec2(u0 + cu, v1));
        dl->AddImage(t, ImVec2(a.x + cap, a.y), ImVec2(b.x - cap, b.y),
                     ImVec2(u0 + cu, v0), ImVec2(u1 - cu, v1));
        dl->AddImage(t, ImVec2(b.x - cap, a.y), b,
                     ImVec2(u1 - cu, v0), ImVec2(u1, v1));
        return true;
    };

    auto toggleBtn = [&](const char* label, bool on, float w) -> bool {
        // Every On/Off in the panel is now the painted pill: crimson primary art
        // when the option is ON, the dark secondary plate when it is OFF. The
        // caption is written over the plate, so this is the "pill" case — three
        // slices, caps at their own aspect (see drawPill).
        //
        // ImGui's own Button is replaced by an InvisibleButton of the same size,
        // which keeps focus, keyboard activation, hover and active state exactly
        // as they were; only the pixels are ours.
        //
        // `label` may carry an "##id" suffix. CalcTextSize(..., true) hides it
        // when measuring, and text_end below hides it when drawing — otherwise
        // every button would render its own internal identifier.
        const char* cut = std::strstr(label, "##");
        const ImVec2 lblsz = ImGui::CalcTextSize(label, nullptr, true);
        const float  h  = ImGui::GetFrameHeight() * 1.02f;
        // The floor applies ONLY to auto-sized buttons, so "On" and "Off" match
        // each other. A caller that passes an explicit width has already decided
        // — and when the header passed one, the floor silently widened both of
        // its icon buttons past the space reserved for them and pushed the close
        // button off the panel edge, where it could not be clicked.
        if (w <= 0.0f) {
            w = lblsz.x + S(12.0f);
            const float wmin = S(30.0f);
            if (w < wmin) w = wmin;
        }

        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 b(a.x + w, a.y + h);
        ImGui::InvisibleButton(label, ImVec2(w, h));
        const bool hot = ImGui::IsItemHovered();
        const bool act = ImGui::IsItemActive();

        const char* tex = on ? (act ? "buttons/btn_primary_pressed"
                                    : (hot ? "buttons/btn_primary_hover"
                                           : "buttons/btn_primary_normal"))
                             : (hot ? "buttons/btn_secondary_hover"
                                    : "buttons/btn_secondary_normal");
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (!drawPill(tex, a, b)) {
            // Art missing: the drawn look this panel shipped with, so a missing
            // file degrades to a plainer button rather than to an invisible one.
            dl->AddRectFilled(a, b,
                              theme::U32(on ? theme::HEX_CRIMSON : theme::HEX_DEEP,
                                         on ? 0.42f : 0.85f), S(3.0f));
            dl->AddRect(a, b,
                        theme::U32(on ? theme::HEX_CRIMSON : theme::HEX_ASH,
                                   on ? 0.90f : 0.45f), S(3.0f));
        }
        {
            // Eased hover wash + press sink over the art, so the pill answers
            // the pointer the same way the drawn buttons do.
            const ImGuiID tid = ImGui::GetItemID();
            const float ht = ui::skin::Anim(tid, hot);
            const float pr = ui::skin::Press(tid, false, act);
            if (ht > 0.0f)
                dl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_GOLD_HI, 0.06f * ht), h * 0.5f);
            if (pr > 0.0f)
                dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, (int)(46.0f * pr)), h * 0.5f);
            dl->AddText(ImVec2(a.x + (w - lblsz.x) * 0.5f,
                               a.y + (h - lblsz.y) * 0.5f + S(1.0f) * pr),
                        theme::U32(on ? theme::HEX_WHITE : theme::HEX_MIST_LIT),
                        label, cut);
        }
        const bool fired = ImGui::IsItemDeactivated() && hot;
        if (fired) ui::skin::ClickSound();
        return fired;
    };

    // (The measure-and-wrap row helpers — rowBegin / rowNext / chkW — lived here.
    // Their last caller was the Interface Scale checkbox row, which is a DpSeg
    // now; a segmented group sizes itself and never wraps. Round 210.)

    // Section captions were TextColored, which never wraps: "Hide IP (LAN /
    // Online)" and friends ran off the edge on a narrow panel exactly like the
    // boxes did. TextWrapped breaks them onto a second line instead.
    // ═══════════════════════════════════════════════════════════════════════
    //  Painted buttons
    // ═══════════════════════════════════════════════════════════════════════
    // The panel's controls were ImGui rectangles wearing pushed colours. These
    // draw the real artwork instead, hit-tested by an InvisibleButton so ImGui
    // still owns focus, keyboard and the active/hovered state machine — only the
    // pixels change hands.
    //
    // Two kinds, and the difference matters:
    //
    //   PILL   a blank plate (btn_primary / btn_secondary / btn_danger) that we
    //          write a caption onto. Its width varies with the caption, so it is
    //          drawn as THREE SLICES — left cap, stretched middle, right cap — and
    //          the rounded ends keep their shape at any width. Stretching the
    //          whole sprite instead would flatten the corner radius on a wide
    //          button and bulge it on a narrow one, which is the tell that a UI
    //          is scaling its art rather than composing it.
    //
    //   PLATE  art that already carries its own label or glyph (S / M / L / XL,
    //          TOP DOWN, 3D, the swing icons, CLOSE). Nothing is written over it
    //          and its ASPECT IS PRESERVED — the caption is part of the image, so
    //          distorting the plate distorts the lettering.


    // ── The painted-plate helpers are gone (round 196) ───────────────────────
    //
    // drawPill / pillBtn / plateBtn / plateW / pctBar drew this panel's controls
    // from buttons/*.png — a blank pill the caption was written onto, and a
    // family of PRE-LETTERED plates (S / M / L / XL, 3D, TOP DOWN, SWING, ARROW,
    // CLOSE) whose words were pixels rather than text.
    //
    // Every one of them is now a skin::DpSeg, a skin::Switch, a skin::DpSlider
    // or a skin::DpButton: drawn, not loaded. That is Aimer's "more script
    // dependent rather than asset dependent" applied to the last screen still
    // holding out, and it takes three real faults with it — art that could not
    // follow the panel's palette, captions that could not scale with the type,
    // and a control that vanished entirely when its file was missing.

    // ── (?) help marks ───────────────────────────────────────────────────────
    // Every explanatory paragraph that used to sit under a setting is now behind
    // one of these. The paragraphs were honest but they tripled the height of
    // every page, so the panel read as a document rather than as a control
    // surface — and a player who already knows what "MD Hands" does had to
    // scroll past the explanation every single time.
    //
    // The dwell is 0.35s and is measured HERE rather than with
    // ImGuiHoveredFlags_DelayNormal, because that flag is tied to io.HoverDelay*
    // (0.40 by default) and is not available in every ImGui this project might be
    // built against. Identity is the tip POINTER: every call site passes a
    // distinct string literal, so it is unique and stable without an ImGui id.
    auto helpMark = [&](const char* tip) {
        // A gold ring with a ? in it, drawn rather than typed: "(?)" in a serif
        // face is three glyphs of different weights that never centre on each
        // other, and at this size it read as punctuation the player had run into
        // rather than as a control they could use.
        //
        // Only three settings carry one. A mark on every row is noise — it stops
        // meaning "there is something worth knowing here" the moment it is
        // everywhere.
        // No SameLine of its own any more: the design-port rows draw their
        // caption to the draw list and then place this mark at a measured
        // point, so a helper that moved the cursor itself would land it twice.
        const float d  = ImGui::GetFontSize() * 0.92f;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton(tip, ImVec2(d, d));   // the tip doubles as the id
        const bool hov = ImGui::IsItemHovered();

        const ImVec2 c(p.x + d * 0.5f, p.y + d * 0.5f);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddCircle(c, d * 0.5f, theme::U32(theme::HEX_GOLD, hov ? 0.95f : 0.55f),
                      0, 1.0f);
        const ImVec2 qs = ImGui::CalcTextSize("?");
        dl->AddText(ImVec2(c.x - qs.x * 0.5f, c.y - qs.y * 0.5f),
                    theme::U32(theme::HEX_GOLD, hov ? 1.0f : 0.70f), "?");

        if (hov) {
            if (g_help_key != (const void*)tip) { g_help_key = (const void*)tip; g_help_t = 0.0f; }
            g_help_t += io.DeltaTime;
            // 0.35s of dwell, timed here rather than with
            // ImGuiHoveredFlags_DelayNormal — that flag is 0.40s, is driven by
            // io.HoverDelay*, and is not present in every ImGui this may build
            // against.
            if (g_help_t >= 0.35f) {
                ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.09f, 0.09f, 0.11f, 0.97f));
                ImGui::PushStyleColor(ImGuiCol_Border,  theme::Col(theme::HEX_GOLD, 0.45f));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(6.0f), S(4.5f)));
                ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(S(160.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, theme::Mist());
                ImGui::TextUnformatted(tip);
                ImGui::PopStyleColor(1);
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);
            }
        } else if (g_help_key == (const void*)tip) {
            g_help_key = nullptr;
            g_help_t   = 0.0f;
        }
    };

    // Width the ring needs when a caption reserves room for one.
    auto markW = [&]() { return ImGui::GetFontSize() * 0.92f + S(4.0f); };

    auto sectionLabel = [&](const char* text) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* fb = fonts::Body ? fonts::Body : ImGui::GetFont();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float sz = S(12.0f);
        char up[64]; ui::skin::UpperCaption(text, up, sizeof(up));
        ui::skin::TrackedText(dl, fb, sz, ImVec2(p.x, p.y + S(4.0f)),
                              theme::U32(theme::HEX_DP_GOLD, 0.85f), up, S(2.4f));
        ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, sz + S(9.0f)));
    };

    // ═══════════════════════════════════════════════════════════════════════
    //  One setting row — the mockup's shape
    // ═══════════════════════════════════════════════════════════════════════
    //
    //   Preview Text Size                                  [ S | M | L | XL ]
    //   Card text in previews and tooltips
    //   ─────────────────────────────────────────────────────────────────────
    //
    // Caption and sub-caption on the left, the control flush RIGHT, a hairline
    // under the pair. `draw` is handed nothing and returns whether it changed;
    // it is called with the cursor already parked on the control's slot and
    // inside a PushID, so two rows can use the same widget id safely.
    //
    // Below a threshold the row STACKS — caption on one line, control on the
    // next. The docked panel is a narrow column and a segmented group beside a
    // two-line caption simply does not fit in it; the old panel had the same
    // fallback and it is still the right answer, so it is kept rather than
    // letting a control run off the edge where it is half unclickable.
    //
    // Nothing here is submitted to ImGui except the control and the optional
    // (?) — the captions and the rule are drawn — so a row is exactly as many
    // hit targets as it has controls.
    // ── The distinction the options get ──────────────────────────────────────
    //
    // With the content column transparent the whole panel is one warm gradient,
    // and rows separated only by a 15-alpha hairline would swim in it. Each row
    // sits in its own well instead: the design port's FIELD colour, the same one
    // every text box and dropdown body in the game uses, at an alpha low enough
    // to read as a recess in the panel rather than as a box drawn on it.
    //
    // The well replaces the hairline rather than joining it. Two separators for
    // one boundary is how a settings page starts looking like a spreadsheet, and
    // the S(1.5) the well is inset by leaves a gutter that does the same job.
    // ── Round 2: no boxes ────────────────────────────────────────────────────
    // Aimer: "the darker rectangular spots which contain the changeable things
    // doesnt look triple AAA game studio to me and doesnt match a lot of the
    // game's own aesthetics." A stack of flat dark boxes is how a debug panel
    // looks. The rest of the game separates things with LIGHT — gold hairlines
    // that fade at their ends, crimson washes, a gold tick for "this one" — so
    // the rows do too:
    //   at rest   nothing behind the row; a gold hairline under it that fades
    //             out toward both ends, so rows read as a ruled list
    //   hovered   a warm crimson wash eases in from the left edge and a short
    //             gold bar lights beside the caption
    // The hover is the row's, not the control's: the whole line answers the
    // pointer, which is what makes a list of options feel like one surface.
    auto rowWell = [&](ImDrawList* dl, ImVec2 p, float w, float h, const char* key) {
        const ImVec2 a(p.x - S(8.0f), p.y + S(1.0f)), b(p.x + w + S(5.0f), p.y + h - S(1.0f));
        const bool hot = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem |
                                                ImGuiHoveredFlags_ChildWindows) &&
                         ImGui::IsMouseHoveringRect(a, b, false);
        const float ht = ui::skin::Anim(ImGui::GetID(key ? key : "##row") ^ 0x524F5757u, hot, 9.0f);
        if (ht > 0.0f) {
            const float mid = a.x + (b.x - a.x) * 0.72f;
            dl->AddRectFilledMultiColor(a, ImVec2(mid, b.y),
                                        theme::U32(theme::HEX_DP_RED_T, 0.30f * ht),
                                        theme::U32(theme::HEX_DP_RED_T, 0.0f),
                                        theme::U32(theme::HEX_DP_RED_T, 0.0f),
                                        theme::U32(theme::HEX_DP_RED_T, 0.30f * ht));
            dl->AddRectFilled(ImVec2(a.x, a.y + S(5.0f)), ImVec2(a.x + S(2.0f), b.y - S(5.0f)),
                              theme::U32(theme::HEX_DP_GOLD_HI, 0.85f * ht), S(1.0f));
        }
        // The rule: brightest a third of the way in, fading to nothing at both ends.
        const float ry = std::floor(p.y + h) - 0.5f;
        const float rx0 = a.x + S(4.0f), rx1 = b.x, rm = rx0 + (rx1 - rx0) * 0.35f;
        const ImU32 g0 = theme::U32(theme::HEX_DP_GOLD, 0.0f), g1 = theme::U32(theme::HEX_DP_GOLD, 0.22f);
        dl->AddRectFilledMultiColor(ImVec2(rx0, ry), ImVec2(rm, ry + 1.0f), g0, g1, g1, g0);
        dl->AddRectFilledMultiColor(ImVec2(rm, ry), ImVec2(rx1, ry + 1.0f), g1, g0, g0, g1);
    };

    auto settingRow = [&](const char* name, const char* sub, const char* tip,
                          float ctl_w, float ctl_h, auto&& draw) -> bool {
        ImDrawList* dl    = ImGui::GetWindowDrawList();
        ImFont* fb        = fonts::Body ? fonts::Body : ImGui::GetFont();
        const ImVec2 p    = ImGui::GetCursorScreenPos();
        const float avail = ImGui::GetContentRegionAvail().x;
        const float nsz = S(15.0f), ssz = S(12.5f);
        const float mw  = tip ? markW() : 0.0f;

        const bool  side  = (avail >= ctl_w + S(160.0f));
        float cap_w = side ? (avail - ctl_w - S(18.0f) - mw) : (avail - mw);
        if (cap_w < S(50.0f)) cap_w = S(50.0f);
        const float txt_h = sub ? (nsz + S(4.0f) + ssz) : nsz;
        float h = side ? (txt_h + S(20.0f)) : (txt_h + S(10.0f) + ctl_h + S(16.0f));
        if (side && h < ctl_h + S(14.0f)) h = ctl_h + S(14.0f);

        rowWell(dl, p, avail, h, name);

        const float ty = p.y + (side ? (h - txt_h) * 0.5f : S(7.0f));
        const float used = ui::skin::FitTextOneLine(dl, fb, nsz, ImVec2(p.x, ty),
                               theme::U32(theme::HEX_DP_INK, 1.0f), name, cap_w);
        if (sub)
            ui::skin::FitTextOneLine(dl, fb, ssz, ImVec2(p.x, ty + nsz + S(4.0f)),
                                     theme::U32(theme::HEX_DP_MUTED, 1.0f), sub, cap_w);
        if (tip) {
            ImGui::SetCursorScreenPos(ImVec2(p.x + used + S(6.0f),
                                             ty + (nsz - markW()) * 0.5f));
            helpMark(tip);
        }

        ImGui::SetCursorScreenPos(side
            ? ImVec2(p.x + avail - ctl_w, p.y + (h - ctl_h) * 0.5f)
            : ImVec2(p.x, ty + txt_h + S(10.0f)));
        ImGui::PushID(name);
        const bool changed = draw();
        ImGui::PopID();

        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(avail, h));
        return changed;
    };

    // A switch row. Returns -1 unchanged, else the new value as 0/1 — the
    // settings behind these live behind getters and setters rather than in a
    // bool this could point at.
    auto switchRow = [&](const char* name, const char* sub, bool on,
                         const char* tip = nullptr) -> int {
        bool v = on;
        const bool ch = settingRow(name, sub, tip,
                                   ui::skin::SwitchWidth(), ui::skin::SwitchHeight(),
                                   [&] { return ui::skin::Switch("sw", &v); });
        return ch ? (v ? 1 : 0) : -1;
    };

    // A segmented choice. Returns -1 unchanged, else the new index.
    auto segRow = [&](const char* name, const char* sub,
                      const char* const* items, int count, int cur,
                      const char* tip = nullptr) -> int {
        const float h = S(30.0f);
        int v = cur;
        const bool ch = settingRow(name, sub, tip,
                                   ui::skin::DpSegWidth(items, count, h), h,
                                   [&] { return ui::skin::DpSeg("sg", items, count, &v, h); });
        return ch ? v : -1;
    };

    // A dropdown row. Returns -1 unchanged, else the picked index. The GRAPHICS
    // page's five dropdowns were the last stock ImGui::BeginCombo boxes in the
    // game (round 210 audit) — grey frames with the blue selection highlight,
    // inside a panel where every other control is a design-port well.
    auto comboRow = [&](const char* name, const char* sub, const char* const* items,
                        int count, int cur, const char* tip = nullptr) -> int {
        const float h = S(30.0f);
        const float avail = ImGui::GetContentRegionAvail().x;
        float w = avail * 0.48f;
        if (w < S(120.0f)) w = S(120.0f);
        if (w > S(230.0f)) w = S(230.0f);
        int v = cur;
        const bool ch = settingRow(name, sub, tip, w, h,
                                   [&] { return ui::skin::DpCombo("cb", &v, items, count, w, h); });
        return ch ? v : -1;
    };

    // A slider with its label and its percentage — the audio rows and Turn Glow
    // intensity. Its own shape rather than a settingRow, because the track has
    // to take every pixel the caption and the number do not.
    auto sliderRow = [&](const char* name, const char* id, int cur, bool on) -> int {
        ImDrawList* dl    = ImGui::GetWindowDrawList();
        ImFont* fb        = fonts::Body ? fonts::Body : ImGui::GetFont();
        const ImVec2 p    = ImGui::GetCursorScreenPos();
        const float avail = ImGui::GetContentRegionAvail().x;
        const float nsz = S(15.0f), h = S(38.0f);
        const float num_w = S(46.0f);
        float lab_w = avail * 0.34f;
        if (lab_w > S(132.0f)) lab_w = S(132.0f);
        float trk_w = avail - lab_w - num_w - S(22.0f);
        // The CAPTION gives way, not the track.
        //
        // trk_w used to be clamped UP to a floor, which does not create room —
        // it just runs the slider past the right edge of the row and under the
        // percentage. The track then ends somewhere the player cannot see, and
        // the part of it they CAN see is a stub. On a panel squeezed to its
        // minimum that is most of the control, and it is why the volume rows
        // stopped feeling draggable.
        //
        // Taking the width off the label instead keeps the track and the number
        // where they are drawn. "Volume" and "Intensity" shorten gracefully —
        // FitTextOneLine already fits them — and a label is a name, while the
        // track is the thing the hand is reaching for.
        if (trk_w < S(90.0f)) {
            float want = S(90.0f) - trk_w;
            float give = lab_w - S(28.0f);
            if (give < 0.0f)  give = 0.0f;
            if (give > want)  give = want;
            lab_w -= give;
            trk_w += give;
        }
        if (trk_w < S(40.0f)) trk_w = S(40.0f);

        rowWell(dl, p, avail, h, id);

        const ImU32 ink = theme::U32(on ? theme::HEX_DP_INK : theme::HEX_DP_MUTED, 1.0f);
        ui::skin::FitTextOneLine(dl, fb, nsz, ImVec2(p.x, p.y + (h - nsz) * 0.5f),
                                 ink, name, lab_w);
        int v = cur;
        ImGui::SetCursorScreenPos(ImVec2(p.x + lab_w + S(11.0f),
                                         p.y + (h - ui::skin::DpSliderHeight()) * 0.5f));
        const bool ch = ui::skin::DpSlider(id, &v, 0, 100, trk_w, on);

        char pct[16]; std::snprintf(pct, sizeof(pct), "%d%%", v);
        const float pw2 = fb->CalcTextSizeA(nsz, FLT_MAX, 0.0f, pct).x;
        dl->AddText(fb, nsz, ImVec2(p.x + avail - pw2, p.y + (h - nsz) * 0.5f), ink, pct);

        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(avail, h));
        // ── Return the VALUE, like every other row here ──────────────────────
        //
        // This returned `ch` — a bool, through an int return type — and threw `v`
        // away. `cur` comes in BY VALUE, so the caller's own variable was never
        // touched: it read the volume, handed a copy to the slider, got back
        // "something changed", and then set the volume to the copy it still had.
        // The old value. Every frame.
        //
        // Which is exactly what Aimer saw once the track was wide enough to grab:
        // "we can move the sliders, but they rebound back to previous position
        // and wont change the volumes". The knob follows the mouse because
        // DpSlider draws from its own local; the next frame re-reads the setting,
        // finds it unchanged, and snaps back.
        //
        // comboRow, segRow and switchRow all return `ch ? v : -1` and always
        // did. This was the one that did not.
        return ch ? v : -1;
    };

    // A row that OPENS something. The mockup pushes a sub-page; ours expand in
    // place, which is why the chevron turns to point DOWN when it is open —
    // a mark that always points right would be describing a navigation that
    // does not happen here.
    auto linkRow = [&](const char* name, const char* sub, bool* open) -> bool {
        ImDrawList* dl    = ImGui::GetWindowDrawList();
        ImFont* fb        = fonts::Body ? fonts::Body : ImGui::GetFont();
        const ImVec2 p    = ImGui::GetCursorScreenPos();
        const float avail = ImGui::GetContentRegionAvail().x;
        const float nsz = S(15.0f), ssz = S(12.5f);
        const float txt_h = sub ? (nsz + S(4.0f) + ssz) : nsz;
        const float h = txt_h + S(20.0f);

        ImGui::PushID(name);
        ImGui::InvisibleButton("##lk", ImVec2(avail, h));
        const bool hot = ImGui::IsItemHovered();
        const bool hit = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float lk_t  = ui::skin::Anim(ImGui::GetItemID(), hot);
        const float lk_pr = ui::skin::Press(ImGui::GetItemID(), hit, ImGui::IsItemActive());
        ImGui::PopID();
        if (hit) ui::skin::ClickSound();
        if (hit && open) *open = !*open;
        // A null flag means the row DOES something instead of expanding
        // something — "Open Data Folder". It never reads as open, and its
        // chevron keeps pointing right.
        const bool on = (open && *open);

        rowWell(dl, p, avail, h, name);
        {
            // Open, or pressed: a faint gold wash over the row's own hover.
            const float wash = (on ? 0.05f : 0.0f) + 0.07f * lk_pr;
            (void)lk_t;
            if (wash > 0.0f)
                dl->AddRectFilledMultiColor(ImVec2(p.x - S(8.0f), p.y + S(1.0f)),
                                            ImVec2(p.x + avail + S(5.0f), p.y + h - S(1.0f)),
                                            theme::U32(theme::HEX_DP_GOLD_HI, wash),
                                            theme::U32(theme::HEX_DP_GOLD_HI, wash * 0.2f),
                                            theme::U32(theme::HEX_DP_GOLD_HI, wash * 0.2f),
                                            theme::U32(theme::HEX_DP_GOLD_HI, wash));
        }
        const float ty = p.y + (h - txt_h) * 0.5f;
        ui::skin::FitTextOneLine(dl, fb, nsz, ImVec2(p.x, ty),
                                 theme::U32(on || hot ? theme::HEX_DP_GOLD_HI
                                                      : theme::HEX_DP_INK, 1.0f),
                                 name, avail - S(30.0f));
        if (sub)
            ui::skin::FitTextOneLine(dl, fb, ssz, ImVec2(p.x, ty + nsz + S(4.0f)),
                                     theme::U32(theme::HEX_DP_MUTED, 1.0f), sub,
                                     avail - S(30.0f));

        // The chevron leans toward the pointer: a small nudge that says "this opens".
        const ImVec2 c(p.x + avail - S(12.0f) + S(2.5f) * lk_t * (on ? 0.0f : 1.0f), p.y + h * 0.5f);
        const float  d = S(5.0f);
        const ImU32  gc = theme::U32(hot || on ? theme::HEX_DP_GOLD_HI
                                               : theme::HEX_DP_GOLD, 1.0f);
        if (on) ui::skin::ChevronDown(dl, c, d * 1.7f, gc);
        else {
            dl->AddLine(ImVec2(c.x - d * 0.5f, c.y - d), ImVec2(c.x + d * 0.5f, c.y),
                        gc, S(1.5f));
            dl->AddLine(ImVec2(c.x + d * 0.5f, c.y), ImVec2(c.x - d * 0.5f, c.y + d),
                        gc, S(1.5f));
        }
        return hit;
    };

    // ═══════════════════════════════════════════════════════════════════════
    //  Header — title, subtitle, drag handle, dock/detach, close
    // ═══════════════════════════════════════════════════════════════════════
    // The header is also the ONLY grab area. An InvisibleButton spanning the row
    // gives us a hit rect ImGui already tracks, and dragging it moves the window
    // by the frame's mouse delta — the standard recipe for a custom title bar,
    // and the reason the window flags above say NoMove.
    //
    // The two icon buttons are submitted BEFORE the drag strip is sized, so the
    // strip can never be handed room the buttons need: undercounting that by one
    // gap is what once pushed the close button past the content edge, where the
    // panel border clipped it away.
    {
        ImDrawList* hdl   = ImGui::GetWindowDrawList();
        ImFont* fh        = fonts::Label ? fonts::Label : ImGui::GetFont();
        const float tsz   = S(20.0f);
        const float btn   = S(28.0f);
        // ONE line. The subtitle under it said "CHANGES SAVE AS YOU MAKE THEM"
        // (and, detached, "DRAG THE TITLE TO MOVE" before it) -- a sentence that
        // reports no state and changes no decision, spending a whole row of a
        // panel whose whole problem is that too little of it fits at once. Aimer,
        // round 221: "we dont need the 'drag title to move save changes' text at
        // the top of the settings. removeng this text we can bump the entirety of
        // the settings page up a tad allowing for more options to be seen at
        // once." The drag affordance survives where it belongs -- the header
        // still takes the ResizeAll cursor when it is draggable.
        const float head_h = (tsz > btn) ? tsz : btn;
        const ImVec2 head_p = ImGui::GetCursorScreenPos();
        const float avail_w = ImGui::GetContentRegionAvail().x;

        const float ctrl_w = btn * 2.0f + S(8.0f);
        float drag_w = avail_w - ctrl_w - S(8.0f);
        if (drag_w < S(30.0f)) drag_w = S(30.0f);

        ImGui::InvisibleButton("##settings_drag", ImVec2(drag_w, head_h));
        const bool dragging = g_detached && ImGui::IsItemActive() &&
                              ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f);
        if (dragging) g_drag_accum = io.MouseDelta;   // spent before next Begin()
        // The cursor is the only affordance a bare header has — without it the
        // player has no way to learn the row is draggable except by accident.
        if (g_detached && ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

        // Title and subtitle, painted over the invisible button so the whole
        // strip stays one hit target.
        ui::skin::TrackedText(hdl, fh, tsz,
                              ImVec2(head_p.x, head_p.y + (head_h - tsz) * 0.5f),
                              theme::U32(theme::HEX_DP_INK, 1.0f), "SETTINGS", S(4.0f));

        // A small ghost square, twice: dock/detach, then close. The dock glyph
        // is the mockup's — a rectangle with a filled left edge, which is a
        // picture of where the panel goes.
        auto iconBtn = [&](const char* id, float x, bool close_glyph) -> bool {
            const ImVec2 a(x, head_p.y + (head_h - btn) * 0.5f);
            const ImVec2 b(a.x + btn, a.y + btn);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(id);
            ImGui::InvisibleButton("##b", ImVec2(btn, btn));
            const bool hot = ImGui::IsItemHovered();
            const bool hit = ImGui::IsItemClicked(ImGuiMouseButton_Left);
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const float ib_t  = ui::skin::Anim(ImGui::GetItemID(), hot);
            const float ib_pr = ui::skin::Press(ImGui::GetItemID(), hit, ImGui::IsItemActive());
            ImGui::PopID();
            if (hit) ui::skin::ClickSound();
            if (ib_t > 0.0f || ib_pr > 0.0f)
                hdl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_GOLD_HI,
                                                    0.10f * ib_t + 0.14f * ib_pr), S(2.0f));
            hdl->AddRect(a, b, theme::U32(theme::HEX_DP_GOLD, 0.35f + 0.65f * ib_t),
                         S(2.0f), 0, S(1.0f));
            const ImU32 gc = theme::U32(hot ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_GOLD, 1.0f);
            if (close_glyph) {
                const float d = btn * 0.26f;
                const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
                hdl->AddLine(ImVec2(c.x - d, c.y - d), ImVec2(c.x + d, c.y + d), gc, S(1.4f));
                hdl->AddLine(ImVec2(c.x - d, c.y + d), ImVec2(c.x + d, c.y - d), gc, S(1.4f));
            } else {
                const float gw = btn * 0.50f, gh = btn * 0.40f;
                const ImVec2 ga((a.x + b.x) * 0.5f - gw * 0.5f, (a.y + b.y) * 0.5f - gh * 0.5f);
                const ImVec2 gb(ga.x + gw, ga.y + gh);
                hdl->AddRect(ga, gb, gc, S(1.0f), 0, S(1.0f));
                // The filled edge shows which side it docks to. Docked already?
                // Then the button UNDOCKS, and the mark moves to the middle —
                // the same button, saying which way it is about to go.
                if (g_detached)
                    hdl->AddRectFilled(ImVec2(gb.x - gw * 0.32f, ga.y),
                                       ImVec2(gb.x, gb.y), gc);
                else
                    hdl->AddRectFilled(ImVec2(ga.x + gw * 0.34f, ga.y + gh * 0.22f),
                                       ImVec2(gb.x - gw * 0.34f, gb.y - gh * 0.22f), gc);
            }
            return hit;
        };

        const float bx = head_p.x + avail_w - btn * 2.0f - S(8.0f);
        if (iconBtn("dock", bx, false)) {
            g_detached = !g_detached;
            prefs::SetBool("settings_detached", g_detached);
            if (g_detached) g_center_next = true;   // arrive somewhere sensible
        }
        if (iconBtn("close", bx + btn + S(8.0f), true)) g_open = false;

        ImGui::SetCursorScreenPos(head_p);
        ImGui::Dummy(ImVec2(avail_w, head_h + S(9.0f)));
        const float ry = head_p.y + head_h + S(7.0f);
        hdl->AddLine(ImVec2(head_p.x - S(4.0f), ry),
                     ImVec2(head_p.x + avail_w + S(4.0f), ry),
                     theme::U32(theme::HEX_DP_GOLD, 0.25f), S(1.0f));
    }
    ImGui::Dummy(ImVec2(0, S(4.0f)));

    // ═══════════════════════════════════════════════════════════════════════
    //  Category rail
    // ═══════════════════════════════════════════════════════════════════════
    // Two layouts from one list, chosen by how much width there is. A 232px
    // docked panel cannot host a side rail AND a readable content column, so
    // there the categories run across the top as a wrapped row of chips; give it
    // the width of a detached window and they become the vertical rail from the
    // blueprint. Same state, same code, no second implementation to keep in step.
    // The docked panel NEVER gets a side rail, whatever the arithmetic says.
    //
    // This was a bare width test, and the density factor introduced above breaks
    // it in a way worth naming: S() shrank by 22% while the panel's physical
    // width did not, so a threshold expressed in S() suddenly cleared — and the
    // docked column would have grown a vertical rail eating a third of its width
    // for six words. Docked is a column by definition; the chip layout is what a
    // column wants, and it is not a fallback there but the intended shape.
    const bool side_rail = g_detached &&
                           ImGui::GetContentRegionAvail().x >= S(300.0f);

    // The rail sets its own type size and then MEASURES ITSELF against it.
    //
    // The width was a fixed S(96) and the labels were drawn at the panel's font
    // size, so "GRAPHICS" ran out of its box — and it did so only at some UI
    // scales, because the box scaled with S() while the glyphs scaled with the
    // font. Two different scales deciding one fit is the bug; measuring the
    // actual text at the actual size is the fix, and it stays correct at every
    // scale and for any label added later.
    const float rail_font = S(12.5f);
    float rail_w = 0.0f;
    if (side_rail) {
        ImFont* rf = fonts::Label ? fonts::Label : ImGui::GetFont();
        float widest = 0.0f;
        for (int i = 0; i < (int)Page::COUNT; ++i) {
            const float tw = rf->CalcTextSizeA(rail_font, FLT_MAX, 0.0f, kPages[i].label).x;
            if (tw > widest) widest = tw;
        }
        // mark + gaps + the widest label + right margin.
        rail_w = S(11.0f) + S(3.0f) + S(11.0f) + widest + S(12.0f);
        const float cap = ImGui::GetContentRegionAvail().x * 0.42f;
        if (rail_w > cap) rail_w = cap;
    }

    auto pageButton = [&](int i, float w) {
        const bool sel = ((int)g_page == i);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float row_h = S(34.0f);
        if (w <= 0.0f) w = ImGui::GetContentRegionAvail().x;

        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 b(a.x + w, a.y + row_h);
        ImGui::PushID(i);
        ImGui::InvisibleButton("##page", ImVec2(w, row_h));
        const bool hot = ImGui::IsItemHovered();
        const bool hit = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float pg_t  = ui::skin::Anim(ImGui::GetItemID(), hot);
        const float pg_pr = ui::skin::Press(ImGui::GetItemID(), hit, ImGui::IsItemActive());
        ImGui::PopID();
        if (hit && !sel) ui::skin::ClickSound();

        // Selected is the red plate with a gold rim; everything else is a
        // near-transparent ghost. The mockup's language, and the same one the
        // duel's phase buttons already use.
        // Round 2 (Aimer: the boxed look "doesnt look triple AAA"): no outlined
        // boxes. The current category is a band of crimson light that fades out
        // to the right, edged by gold hairlines that fade the same way, with a
        // solid gold bar at its left edge. The others are bare captions that
        // gather a faint gold wash under the pointer.
        {
            const float sel_t = ui::skin::Anim(ImGui::GetID(kPages[i].label) ^ 0x53454Cu, sel, 8.0f);
            const float mid = a.x + (b.x - a.x) * 0.85f;
            if (sel_t > 0.0f) {
                const ImU32 c0 = theme::U32(theme::HEX_DP_RED_T, 0.95f * sel_t);
                const ImU32 c1 = theme::U32(theme::HEX_DP_RED_B, 0.0f);
                dl->AddRectFilledMultiColor(a, ImVec2(mid, b.y), c0, c1, c1, c0);
                const ImU32 g0 = theme::U32(theme::HEX_DP_GOLD, 0.75f * sel_t);
                const ImU32 gz = theme::U32(theme::HEX_DP_GOLD, 0.0f);
                dl->AddRectFilledMultiColor(a, ImVec2(b.x, a.y + 1.0f), g0, gz, gz, g0);
                dl->AddRectFilledMultiColor(ImVec2(a.x, b.y - 1.0f), b, g0, gz, gz, g0);
            }
            const float hw = 0.10f * pg_t * (1.0f - sel_t) + 0.10f * pg_pr;
            if (hw > 0.0f)
                dl->AddRectFilledMultiColor(a, ImVec2(mid, b.y),
                                            theme::U32(theme::HEX_DP_GOLD_HI, hw),
                                            theme::U32(theme::HEX_DP_GOLD_HI, 0.0f),
                                            theme::U32(theme::HEX_DP_GOLD_HI, 0.0f),
                                            theme::U32(theme::HEX_DP_GOLD_HI, hw));
        }

        // The mockup's little upright mark, then the label. No sprite: this
        // panel's six icons were the last art dependency in the rail, and a
        // 3-pixel gold bar says "current" more clearly than a glyph at 12px.
        float tx = a.x + S(11.0f);
        const float mk = S(14.0f);
        if (sel) {
            // The selected row's bar runs its full height, flush with its edge.
            dl->AddRectFilled(ImVec2(a.x, a.y), ImVec2(a.x + S(3.0f), b.y),
                              theme::U32(theme::HEX_DP_GOLD_HI, 1.0f));
        } else {
            dl->AddRectFilled(ImVec2(tx, (a.y + b.y) * 0.5f - mk * 0.5f),
                              ImVec2(tx + S(3.0f), (a.y + b.y) * 0.5f + mk * 0.5f),
                              theme::U32(theme::HEX_DP_GOLD, 0.25f + 0.45f * pg_t), S(1.0f));
        }
        tx += S(3.0f) + S(11.0f);

        ImFont* rf = fonts::Label ? fonts::Label : ImGui::GetFont();
        ui::skin::FitTextOneLine(dl, rf, rail_font,
                                 ImVec2(tx, (a.y + b.y) * 0.5f - rail_font * 0.5f),
                                 theme::U32(sel ? theme::HEX_DP_INK
                                                : (hot ? theme::HEX_DP_GOLD_HI
                                                       : theme::HEX_DP_MUTED), 1.0f),
                                 kPages[i].label, b.x - tx - S(8.0f));

        if (hit) {
            g_page = (Page)i;
            if (i < 8 && g_sec_shut[i]) {          // jumping to a shut category opens it
                g_sec_shut[i] = false;
                char k[24]; std::snprintf(k, sizeof(k), "set_fold_%d", kPageKey[i]);
                prefs::SetBool(k, false);
            }
            g_scroll_to = i;                       // jump the column, next frame
            prefs::SetInt("settings_page", kPageKey[i]);
        }
        return hit;
    };

    // ── The rail ─────────────────────────────────────────────────────────────
    // Navigation now, not a filter: every category is always in the column below,
    // and clicking one scrolls to it.
    if (!side_rail) {
        // Narrow (docked) layout: two per line, so the icon and the word both fit.
        const float chip_w = (ImGui::GetContentRegionAvail().x - S(4.0f)) * 0.5f;
        for (int i = 0; i < (int)Page::COUNT; ++i) {
            if (i & 1) ImGui::SameLine(0, S(4.0f));
            pageButton(i, chip_w);
        }
        ImGui::Dummy(ImVec2(0, S(2.6f)));
        ui::skin::DpRule(ImGui::GetContentRegionAvail().x);
        ImGui::Dummy(ImVec2(0, S(1.3f)));
    }

    // Height the footer needs: one button row plus the rule above it. Reserved
    // from the scroll column so Reset and Close stay put while the settings move
    // under them — a destructive button that scrolls is a button that gets hit by
    // accident.
    const float footer_h = S(34.0f) + S(32.0f);   // the button row plus its rule

    // ── One shade, and it is the game's ──────────────────────────────────────
    //
    // Aimer, round 221: "im not a fan of the colorization of our settings menu
    // being two completely different shades."
    //
    // He is describing a measurable thing. The panel BODY is ui::skin::DpPanel —
    // the warm design-port gradient, 0x331816 down to 0x200D0D, the same one the
    // lobby, the browser and every dialog wear. The content column and the rail
    // are CHILD WINDOWS, and a child paints ImGuiCol_ChildBg over that body: the
    // app-wide style still carries the pre-design-port 0x13131A, a cold blue-grey
    // charcoal. So the frame of the panel was warm and everything inside it was
    // cold, meeting along a hard edge.
    //
    // Transparent children let the one warm body run edge to edge, and the option
    // rows get their distinction from their own wells instead (see rowWell) —
    // which is the second half of what he asked for: "standardized ... but also
    // making sure to give the options themselves a bit of distinction."
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    if (side_rail) {
        ImGui::BeginGroup();
        ImGui::BeginChild("##settings_rail", ImVec2(rail_w, -footer_h), false, 0);
        for (int i = 0; i < (int)Page::COUNT; ++i) {
            pageButton(i, -1.0f);
            ImGui::Dummy(ImVec2(0, S(6.0f)));
        }
        ImGui::EndChild();
        ImGui::EndGroup();
        // The divider between the page list and the settings: a gold hairline
        // down the middle of the gap, its ends faded like the section rules.
        {
            const ImVec2 rmn = ImGui::GetItemRectMin(), rmx = ImGui::GetItemRectMax();
            const float  lx  = std::floor(rmx.x + S(4.0f)) + 0.5f;
            const float  y0  = rmn.y + S(2.0f), y1 = rmx.y - S(2.0f);
            const float  fade = std::min(S(36.0f), (y1 - y0) * 0.25f);
            const ImU32  on  = theme::U32(theme::HEX_DP_GOLD, 0.55f);
            const ImU32  off = theme::U32(theme::HEX_DP_GOLD, 0.0f);
            ImDrawList*  wdl = ImGui::GetWindowDrawList();
            wdl->AddRectFilledMultiColor(ImVec2(lx - 0.5f, y0), ImVec2(lx + 0.5f, y0 + fade),
                                         off, off, on, on);
            wdl->AddRectFilled(ImVec2(lx - 0.5f, y0 + fade), ImVec2(lx + 0.5f, y1 - fade), on);
            wdl->AddRectFilledMultiColor(ImVec2(lx - 0.5f, y1 - fade), ImVec2(lx + 0.5f, y1),
                                         on, on, off, off);
        }
        ImGui::SameLine(0, S(8.0f));
    }
    // The two list children inside the content column want their own darker
    // well, so the transparent default is popped as soon as the content child
    // has been opened with it.


    // ── Content column ───────────────────────────────────────────────────────
    // A child window in BOTH layouts, so scrolling belongs to the page rather
    // than to the panel: the rail must not scroll away from under the player
    // while they are reading a long page, and in the docked panel the header has
    // to stay put for the same reason.
    // AlwaysUseWindowPadding moved from ImGuiWindowFlags to ImGuiChildFlags in
    // ImGui 1.90; passing the old name into the flags word is a compile error
    // with obsolete symbols disabled, and silently wrong padding with them
    // enabled. Version-guarded rather than assumed.
    RouteSettingsWheel();
#if defined(IMGUI_VERSION_NUM) && IMGUI_VERSION_NUM >= 19000
    ImGui::BeginChild("##settings_content", ImVec2(0, -footer_h),
                      ImGuiChildFlags_AlwaysUseWindowPadding, 0);
#else
    ImGui::BeginChild("##settings_content", ImVec2(0, -footer_h), false,
                      ImGuiWindowFlags_AlwaysUseWindowPadding);
#endif
    ImGui::PopStyleColor();   // ChildBg — the column is open, nested lists keep theirs
    g_wheel_page = ImGui::GetCurrentWindow();
    // Font scale inherits from the panel (0.82). See the rail above.

    // A rail click asked for a jump on the PREVIOUS frame; spend it now, inside
    // the child that owns the scroll. Deferred by one frame on purpose: a band
    // below the fold has no recorded Y until it has been laid out once.
    if (g_scroll_to >= 0 && g_scroll_to < (int)Page::COUNT) {
        // Minus the padding, so the band lands under the top edge rather than
        // half-hidden behind it.
        float y = g_sec_y[g_scroll_to] - ImGui::GetStyle().WindowPadding.y;
        g_scroll_glide = y < 0.0f ? 0.0f : y;      // glide there (below)
        g_pin_page = g_scroll_to;
        g_scroll_to = -1;
    }
    // Re-aim every frame at where the band is NOW: a category opening or a
    // row growing above it moves it while the glide is under way.
    if (g_pin_page >= 0 && g_scroll_glide >= 0.0f) {
        const float y = g_sec_y[g_pin_page] - ImGui::GetStyle().WindowPadding.y;
        g_scroll_glide = y < 0.0f ? 0.0f : y;
    }
    if (g_pin_page >= 0 && ImGui::GetIO().MouseWheel != 0.0f && ImGui::IsWindowHovered())
        g_pin_page = -1;                           // the wheel hands the rail back to the scroll
    if (g_dev_bottom) {
        static int n = 0;
        ImGui::SetScrollY(ImGui::GetScrollMaxY());
        if ((n++ % 20) == 0)
            engine::DebugLog("[dev] settings scroll y=%.0f max=%.0f\n",
                             ImGui::GetScrollY(), ImGui::GetScrollMaxY());
    }
    // Glide toward the requested section: exponential approach, so it leaves
    // quickly and settles softly. The wheel (or a drag on the scrollbar) takes
    // over at once — a glide must never fight the hand.
    if (g_scroll_glide >= 0.0f) {
        const float max_y = ImGui::GetScrollMaxY();
        const float goal  = g_scroll_glide > max_y ? max_y : g_scroll_glide;
        const float cur   = ImGui::GetScrollY();
        g_pin_rest = goal;
        if (ImGui::GetIO().MouseWheel != 0.0f) g_scroll_glide = -1.0f;
        if (g_scroll_glide >= 0.0f) {
            float k = ImGui::GetIO().DeltaTime * 13.0f;
            if (k > 1.0f) k = 1.0f;
            // ImGui keeps scroll in whole pixels, so a step under one pixel
            // would be rounded away and the glide would hang just short of
            // its goal for ever. Always move at least one.
            float step = (goal - cur) * k;
            if (std::fabs(step) < 1.0f) step = (goal > cur) ? 1.0f : -1.0f;
            if (std::fabs(goal - cur) <= 1.5f) { ImGui::SetScrollY(goal); g_scroll_glide = -1.0f; }
            else                                 ImGui::SetScrollY(cur + step);
        }
    }

    // Middle-click autoscroll, as on the deck editor's results: press the
    // wheel and drift up or down. Still before any item of the page, and it
    // takes the scroll from a rail glide the way the wheel does.
    ui::skin::MiddleAutoscroll(g_autoscroll);
    if (g_autoscroll.on) { g_scroll_glide = -1.0f; g_pin_page = -1; }

    // Clear the help dwell when nothing is hovered. Without this, hovering a (?)
    // and then switching page (or collapsing the section, or closing the panel)
    // leaves the timer above the threshold, and the NEXT hover of that same mark
    // pops its tooltip instantly with no dwell at all.
    if (!ImGui::IsAnyItemHovered()) { g_help_key = nullptr; g_help_t = 0.0f; }

    // One page is visible at a time. `pg` is what every section below is gated
    // on; a section's code is untouched, only its visibility is new.

    // ═══════════════════════════════════════════════════════════════════════
    //  One continuous column, banded by category
    // ═══════════════════════════════════════════════════════════════════════
    // Not one page at a time any more. Everything is in a single scroll, in a
    // fixed order, under a banded heading per category — so a player who does not
    // know which category owns a setting can simply roll the wheel and read, and
    // one who does can jump straight there from the rail. The rail is now
    // navigation, not a filter: clicking a category scrolls this column to it.
    //
    // sectionBar records each band's Y INSIDE this child, which is what the rail
    // scrolls to on the next frame.
    int sec_i = 0;
    if (!g_sec_shut_loaded) {
        g_sec_shut_loaded = true;
        for (int i = 0; i < (int)Page::COUNT && i < 8; ++i) {
            char k[24]; std::snprintf(k, sizeof(k), "set_fold_%d", kPageKey[i]);
            g_sec_shut[i] = prefs::GetBool(k, false);
        }
    }
    g_sec_fold_open = false;
    // Each category is a FOLD: click its band to shut it and the column becomes
    // a short list of headings. The band ends the previous category's fold and
    // begins its own, so the hundreds of lines of rows below did not have to be
    // re-nested; a shut category is still laid out, clipped to nothing.
    auto sectionBar = [&](const char* title, const char* sub) {
        if (g_sec_fold_open) { ui::skin::FoldEnd(); g_sec_fold_open = false; }
        const int idx = (sec_i < (int)Page::COUNT) ? sec_i++ : (int)Page::COUNT - 1;
        g_sec_y[idx] = ImGui::GetCursorPosY();
        if (idx) ImGui::Dummy(ImVec2(0, S(14.0f)));

        const float bar_h = S(30.0f);
        const ImVec2 p0   = ImGui::GetCursorScreenPos();
        const float  w    = ImGui::GetContentRegionAvail().x;
        ImDrawList*  dl   = ImGui::GetWindowDrawList();
        ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();
        ImFont* fb = fonts::Body  ? fonts::Body  : ImGui::GetFont();

        // The mockup's band: an upright gold tick, the category in tracked
        // Cinzel, a muted line saying what lives under it, and a gold hairline
        // beneath the lot. The six category SPRITES are gone with it — they were
        // the panel's last art dependency, and at this size a 3px bar reads more
        // clearly than a 14px picture.
        const float tsz = S(14.0f), ssz = S(12.0f);
        const float mk  = S(13.0f);
        // A crimson glow behind the title, fading out across the band: the same
        // light the lobby's headings sit in, so a category reads as a heading
        // rather than as one more row.
        dl->AddRectFilledMultiColor(ImVec2(p0.x - S(8.0f), p0.y + S(1.0f)),
                                    ImVec2(p0.x + w * 0.62f, p0.y + bar_h),
                                    theme::U32(theme::HEX_DP_RED_T, 0.34f),
                                    theme::U32(theme::HEX_DP_RED_T, 0.0f),
                                    theme::U32(theme::HEX_DP_RED_T, 0.0f),
                                    theme::U32(theme::HEX_DP_RED_T, 0.34f));
        dl->AddRectFilled(ImVec2(p0.x, p0.y + (bar_h - mk) * 0.5f),
                          ImVec2(p0.x + S(3.0f), p0.y + (bar_h + mk) * 0.5f),
                          theme::U32(theme::HEX_DP_GOLD, 1.0f), S(1.0f));
        float tx = p0.x + S(3.0f) + S(11.0f);
        tx += ui::skin::TrackedText(dl, fh, tsz, ImVec2(tx, p0.y + (bar_h - tsz) * 0.5f),
                                    theme::U32(theme::HEX_DP_GOLD, 1.0f), title, S(3.4f));
        if (sub && *sub) {
            char up[64]; ui::skin::UpperCaption(sub, up, sizeof(up));
            ui::skin::FitTextOneLine(dl, fb, ssz,
                                     ImVec2(tx + S(13.0f), p0.y + (bar_h - ssz) * 0.5f),
                                     theme::U32(theme::HEX_DP_DIM, 1.0f), up,
                                     (p0.x + w) - (tx + S(13.0f)) - S(26.0f));
        }
        // The gold rule under it: full strength at the tick, fading out to the
        // right.
        {
            const float ry = std::floor(p0.y + bar_h) - 0.5f;
            dl->AddRectFilledMultiColor(ImVec2(p0.x - S(8.0f), ry), ImVec2(p0.x + w, ry + 1.0f),
                                        theme::U32(theme::HEX_DP_GOLD, 0.70f),
                                        theme::U32(theme::HEX_DP_GOLD, 0.0f),
                                        theme::U32(theme::HEX_DP_GOLD, 0.0f),
                                        theme::U32(theme::HEX_DP_GOLD, 0.70f));
        }
        // The whole band is the fold's handle.
        char fid[24]; std::snprintf(fid, sizeof(fid), "##secfold%d", idx);
        ImGui::InvisibleButton(fid, ImVec2(w, bar_h));
        const bool bhot = ImGui::IsItemHovered();
        if (bhot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && idx < 8) {
            g_sec_shut[idx] = !g_sec_shut[idx];
            char k[24]; std::snprintf(k, sizeof(k), "set_fold_%d", kPageKey[idx]);
            prefs::SetBool(k, g_sec_shut[idx]);
        }
        const float bt = ui::skin::Anim(ImGui::GetItemID(), bhot);
        if (bt > 0.0f)
            dl->AddRectFilled(ImVec2(p0.x - S(4.0f), p0.y + S(2.0f)),
                              ImVec2(p0.x + w + S(4.0f), p0.y + bar_h - S(1.0f)),
                              theme::U32(theme::HEX_DP_GOLD_HI, 0.06f * bt), S(3.0f));
        const bool is_open = !(idx < 8 && g_sec_shut[idx]);
        char cid[24]; std::snprintf(cid, sizeof(cid), "##secbody%d", idx);
        ui::skin::FoldChevron(dl, ImVec2(p0.x + w - S(11.0f), p0.y + bar_h * 0.5f), S(9.0f),
                              theme::U32(bhot ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_GOLD, 1.0f),
                              ui::skin::FoldT(cid, is_open));
        ImGui::Dummy(ImVec2(w, S(6.0f)));
        g_sec_fold_open = ui::skin::FoldBegin(cid, is_open, /*keep=*/true);
    };

    sectionBar("GENERAL", "Interface and privacy");
    // ── Preview text size ────────────────────────────────────────────────────
    // A segmented group, exactly one lit. It was four PRE-LETTERED PLATES —
    // btn_size_s_active and friends — which meant the letters S / M / L / XL
    // were pixels in a PNG: they could not be restyled with the rest of the
    // panel, they did not scale with the type, and a missing file left an
    // invisible control. Aimer's "more script dependent rather than asset
    // dependent" applies here as much as it did to the lobby.
    {
        static const char* kSizes[(int)PreviewText::COUNT] = { "S", "M", "L", "XL" };
        const int nv = segRow("Preview Text Size", "Card text in previews and tooltips",
                              kSizes, (int)PreviewText::COUNT, (int)GetPreviewText());
        if (nv >= 0) SetPreviewText((PreviewText)nv);
    }

    // ── Hide IP Addresses ─────────────────────────────────────────────────────
    // Streaming safety. Masks every address the LAN screen prints — yours, the
    // discovered hosts', and the one typed into Host Address — without touching
    // the networking itself. (Online rooms go through the relay and never show
    // an address, so the caption names LAN only.) Applies live, so it can be
    // turned on after a lobby is already open.
    {
        const int nv = switchRow("Hide IP Address",
                                 "Mask your address in LAN rooms",
                                 HideIpEnabled());
        if (nv >= 0) SetHideIpEnabled(nv != 0);
    }
    {
        ImGui::Dummy(ImVec2(0, S(2.6f)));
        const int nv = switchRow("Menu Ace Card",
                                 "Show your deck's ace card behind the main menu",
                                 AceCardShown(),
                                 "Pick a deck's ace in the Deck Editor. With none picked, "
                                 "the deck's first Extra Deck card is used.");
        if (nv >= 0) SetAceCardShown(nv != 0);
    }

    sectionBar("AUDIO", "Volume and sound sets");
    // ── Music and sound effects ──────────────────────────────────────────────
    //
    // Each is a MASTER SWITCH row and a VOLUME row under it, rather than the old
    // "a toggle button and a bar sharing one line". They are two different
    // decisions — whether you hear it at all, and how loud — and giving each its
    // own row is what lets the volume track run the full width of the panel
    // instead of whatever was left after a button.
    //
    // The two audio SPRITES went with that change. A note and a bolt at 14
    // points beside the words "Music" and "Sound Effects" identified nothing the
    // words did not.
    bool music_on = music::IsEnabled();
    {
        const int nv = switchRow("Music", "Background soundtrack", music_on);
        if (nv >= 0) { music::SetEnabled(nv != 0); music_on = (nv != 0); }
        const int nvol = sliderRow("Volume", "music_vol", music::GetVolume(), music_on);
        if (nvol >= 0 && music_on) music::SetVolume(nvol);
    }

    bool sfx_on = sfx::IsEnabled();
    {
        const int nv = switchRow("Sound Effects", "Summons, attacks and interface cues", sfx_on);
        if (nv >= 0) { sfx::SetEnabled(nv != 0); sfx_on = (nv != 0); }
        const int nsvol = sliderRow("Volume", "sfx_vol", sfx::GetVolume(), sfx_on);
        if (nsvol >= 0 && sfx_on) sfx::SetVolume(nsvol);
    }

    // ── MDuel SFX ────────────────────────────────────────────────────────────
    // Swaps the one generic special-summon cue for method-specific stingers
    // (Fusion / Synchro / Xyz / Ritual / Link / Pendulum). Off by default and
    // persisted by the sfx module itself the instant it's clicked, so it sticks
    // across restarts. Greyed out when the SFX master is off, since it changes
    // WHICH sound plays and there's no sound to change.
    {
        if (!sfx_on) ImGui::BeginDisabled();
        const int nv = switchRow("Master Duel Sound Effects",
                                 "Use the alternate summon, attack, chain and card sounds",
                                 sfx::MduelEnabled(),
                                 "Play Master Duel-style summon stingers instead of the single generic special-summon cue.");
        if (nv >= 0) sfx::SetMduelEnabled(nv != 0);
        if (!sfx_on) ImGui::EndDisabled();
    }

    // ── "Arrange Soundtracks" — expandable drop-down section ──────────────────
    {
        // The mockup's link row. It expands in place rather than pushing a
        // sub-page, so the chevron turns to point DOWN when it is open.
        linkRow("Arrange Soundtracks", "Reorder and disable individual tracks", &g_show_tracks);
    }

    if (g_show_tracks) {
        ImGui::Dummy(ImVec2(0, S(1.3f)));

        // Randomized songs toggle (top of the arranger).
        bool rnd = music::IsRandomized();
        if (toggleBtn(rnd ? "Randomized: ON##rnd" : "Randomized: OFF##rnd", rnd, -1))
            music::SetRandomized(!rnd);

        ImGui::Dummy(ImVec2(0, S(1.3f)));

        // ── The arranger ──────────────────────────────────────────────────────
        // Four lists, all open at once: "All Songs" (every distinct song found on
        // disk) on top, then Main Screens / Deck Edit / Dueling. Songs are dragged
        // from any list into any group list.
        //
        // This replaces a combo that showed ONE group at a time. A combo is the
        // wrong control for this job for a simple reason: the question the user is
        // actually asking is "which songs play where", and that is a comparison
        // across groups. You cannot compare against a list you have to close in
        // order to see the other one, and you certainly cannot drag between them.
        //
        // Dropping is a COPY, never a move. A song may sit in all three groups at
        // once — which is exactly what "the menu and the deck editor share a
        // soundtrack" means, and is why those two folders shipped as duplicates.
        // Dragging within a single list REORDERS instead (sequential playback
        // follows list order).
        //
        // The drag payload carries the LIBRARY index plus where the drag started,
        // so the drop can tell "copy this song in" from "move this row up".
        struct SongDrag { int lib; int from_group; int from_slot; };
        const char* kDragId = "KDN_SONG";

        // Row text is shrunk ~35% (vs the child default) so long song names fit;
        // names that still overflow wrap to a second line (clipped past that).
        const float kRowScale = 0.66f;
        const float est_row   = ImGui::GetFrameHeight() * 1.5f;

        // Draws one song row and returns the height it used. Shared by the
        // library list and the three group lists, because they differ only in
        // which trailing control they carry (nothing / On-Off + remove).
        //
        // `slot` is the row's position in whichever list is being drawn, and
        // `gi` is that list's group index or -1 for the library.
        auto songRow = [&](int gi, int slot, int lib, const char* name,
                           bool enabled, bool playing_here, float ctl_w) -> void {
            float avail  = ImGui::GetContentRegionAvail().x;
            float name_w = avail - ctl_w;
            if (name_w < S(30.0f)) name_w = S(30.0f);

            char disp[176];
            std::snprintf(disp, sizeof(disp), "%s%s", playing_here ? "> " : "", name);

            ImFont* font   = ImGui::GetFont();
            float   fs     = ImGui::GetFontSize();
            float   line_h = ImGui::GetTextLineHeight();
            ImVec2  unwrapped = ImGui::CalcTextSize(disp);
            bool    two    = (unwrapped.x > name_w);
            float   text_h = two ? line_h * 2.0f : line_h;
            float   row_h  = (text_h > ImGui::GetFrameHeight()) ? text_h
                                                                : ImGui::GetFrameHeight();

            // Clickable, highlightable row (empty label — the name is drawn
            // manually so it can wrap). Selecting it plays the track now.
            ImVec2 rp = ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_Header,        theme::Col(theme::HEX_CRIMSON_DIM, 0.55f));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme::Col(theme::HEX_CRIMSON_DIM, 0.40f));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive,  theme::Col(theme::HEX_CRIMSON, 0.55f));
            bool clicked = ImGui::Selectable("##s", playing_here, ImGuiSelectableFlags_None,
                                             ImVec2(name_w, row_h));
            ImGui::PopStyleColor(3);

            // Drag SOURCE. Must be set up before the click is acted on, so a
            // press-and-drag doesn't also fire the play-this-song click.
            bool dragging = false;
            if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
                SongDrag pl{ lib, gi, slot };
                ImGui::SetDragDropPayload(kDragId, &pl, sizeof(pl));
                ImGui::TextUnformatted(name);       // the thing under the cursor
                ImGui::EndDragDropSource();
                dragging = true;
            }
            if (clicked && !dragging && gi >= 0)
                music::PlayTrack(music::GroupAt(gi), slot);
            if (clicked && !dragging && gi < 0) {
                // Clicking a library row auditions it wherever it already lives,
                // preferring the group currently playing. If it lives nowhere yet
                // there is nothing to play — dragging it somewhere comes first.
                for (int q = 0; q < music::GroupCount(); ++q) {
                    music::Group gq = music::GroupAt(q);
                    if (!music::GroupHasTrack(gq, lib)) continue;
                    for (int r = 0; r < music::TrackCount(gq); ++r)
                        if (music::TrackLibraryIndex(gq, r) == lib) {
                            music::PlayTrack(gq, r);
                            q = music::GroupCount();
                            break;
                        }
                }
            }

            // Drop TARGET on the row itself: within one list this reorders, and
            // from another list it inserts at this position rather than at the end.
            if (gi >= 0 && ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* pay = ImGui::AcceptDragDropPayload(kDragId)) {
                    const SongDrag* d = (const SongDrag*)pay->Data;
                    music::Group gt = music::GroupAt(gi);
                    if (d->from_group == gi) {
                        music::MoveTrackInGroup(gt, d->from_slot, slot);
                    } else if (!music::GroupHasTrack(gt, d->lib)) {
                        music::AddTrackToGroup(gt, d->lib);
                        // Landed at the end; walk it up to where it was dropped.
                        int last = music::TrackCount(gt) - 1;
                        if (last > slot) music::MoveTrackInGroup(gt, last, slot);
                    }
                }
                ImGui::EndDragDropTarget();
            }

            // Draw the (optionally wrapped) name, clipped to the row so a
            // 3rd line can't bleed into the next entry.
            ImU32 col = playing_here ? theme::U32(theme::HEX_GOLD)
                                     : (enabled ? theme::U32(theme::HEX_WHITE)
                                                : theme::U32(theme::HEX_ASH));
            ImVec2 tp(rp.x + S(2.0f), rp.y + (row_h - text_h) * 0.5f);
            ImVec4 clip(rp.x, rp.y, rp.x + name_w, rp.y + row_h);
            ImGui::GetWindowDrawList()->AddText(font, fs, tp, col, disp, nullptr,
                                                two ? name_w : 0.0f, &clip);
        };

        // One group block: caption, then its list. The list is a child window so
        // it scrolls independently and so the WHOLE box is a drop target, not
        // just the rows in it — dropping into the empty space below the last row
        // has to work, otherwise an empty group is impossible to fill.
        auto groupBlock = [&](int gi) {
            music::Group g   = music::GroupAt(gi);
            int          n   = music::TrackCount(g);
            int          playing = music::CurrentTrack(g);

            ImGui::PushID(7100 + gi);
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Gold());
            ImGui::TextWrapped("%s  (%d)", music::GroupLabel(gi), n);
            ImGui::PopStyleColor(1);

            // Four rows visible per group instead of five: three group lists plus
            // the library now share the panel's height budget, and the panel is
            // already capped to the screen.
            float list_h = std::min((float)(n > 0 ? n : 1), 4.0f) * est_row + S(6.0f);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.05f, 0.05f, 0.06f, 0.55f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(4.0f), S(2.6f)));
            ImGui::BeginChild("##glist", ImVec2(-1, list_h), true);
            ImGui::SetWindowFontScale(kRowScale);

            if (n == 0) {
                ImGui::PushStyleColor(ImGuiCol_Text, theme::Ash());
                ImGui::TextWrapped("Empty - drag songs here.");
                ImGui::PopStyleColor(1);
            } else {
                const float tog_w = S(40.0f);
                const float rem_w = S(16.0f);
                const float ctl_w = tog_w + rem_w + S(12.0f);
                // Removal is DEFERRED to after the loop rather than done inline:
                // erasing mid-iteration would shift every following row's index
                // for the rest of this frame. Recording the position and applying
                // it once the list has finished drawing keeps the frame coherent
                // and keeps every PushID paired with exactly one PopID.
                int remove_at = -1;
                for (int i = 0; i < n; ++i) {
                    ImGui::PushID(i);
                    bool on   = music::IsTrackEnabled(g, i);
                    bool here = (i == playing);
                    songRow(gi, i, music::TrackLibraryIndex(g, i),
                            music::TrackName(g, i), on, here, ctl_w);

                    // On/Off enable toggle, then the remove control.
                    ImGui::SameLine(0, S(6.0f));
                    if (toggleBtn(on ? "On##t" : "Off##t", on, tog_w))
                        music::SetTrackEnabled(g, i, !on);
                    ImGui::SameLine(0, S(6.0f));
                    // "x" removes the song from THIS group only; the file and the
                    // song's place in any other group are untouched. Deliberately
                    // not a confirm dialog — dragging it back is one gesture.
                    // (toggleBtn pushes its own ImGuiCol_Text, so tinting the
                    // label from out here would have no effect — don't try.)
                    if (toggleBtn("x##rm", false, rem_w))
                        remove_at = i;
                    ImGui::PopID();
                }
                if (remove_at >= 0)
                    music::RemoveTrackFromGroup(g, remove_at);
            }

            ImGui::SetWindowFontScale(1.0f);
            ImGui::EndChild();

            // Whole-box drop target. EndChild() leaves the child behaving as the
            // last item in the parent window, so this covers the entire list —
            // including the empty area under the rows.
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* pay = ImGui::AcceptDragDropPayload(kDragId)) {
                    const SongDrag* d = (const SongDrag*)pay->Data;
                    // The row-level target already refuses a duplicate; this one did
                // not, so dropping onto the empty space BELOW the rows of a group
                // that already had the song added a second identical entry.
                if (d->from_group != gi && !music::GroupHasTrack(g, d->lib))
                    music::AddTrackToGroup(g, d->lib);
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::PopStyleVar(1);
            ImGui::PopStyleColor(1);
            ImGui::PopID();
            ImGui::Dummy(ImVec2(0, S(1.95f)));
        };

        // ── All Songs (the drag source) ───────────────────────────────────────
        // Every distinct song across the three music folders, deduplicated: a
        // song that sits in both menu/ and deckedit/ appears ONCE here.
        {
            int lib_n = music::LibraryCount();
            ImGui::PushID(7000);
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Gold());
            ImGui::TextWrapped("All Songs  (%d)", lib_n);
            ImGui::PopStyleColor(1);

            float list_h = std::min((float)(lib_n > 0 ? lib_n : 1), 5.0f) * est_row + S(6.0f);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.05f, 0.05f, 0.06f, 0.55f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(4.0f), S(2.6f)));
            ImGui::BeginChild("##lib_list", ImVec2(-1, list_h), true);
            ImGui::SetWindowFontScale(kRowScale);

            if (lib_n == 0) {
                ImGui::PushStyleColor(ImGuiCol_Text, theme::Ash());
                ImGui::TextWrapped("No audio files found under assets/audio/music.");
                ImGui::PopStyleColor(1);
            } else {
                for (int i = 0; i < lib_n; ++i) {
                    ImGui::PushID(i);
                    songRow(-1, i, i, music::LibraryName(i), true, false, S(4.0f));
                    ImGui::PopID();
                }
            }
            ImGui::SetWindowFontScale(1.0f);
            ImGui::EndChild();
            ImGui::PopStyleVar(1);
            ImGui::PopStyleColor(1);
            ImGui::PopID();
            ImGui::Dummy(ImVec2(0, S(1.95f)));
        }

        for (int gi = 0; gi < music::GroupCount(); ++gi) groupBlock(gi);

        ImGui::PushStyleColor(ImGuiCol_Text, theme::Ash());
        ImGui::TextWrapped("Click to play. Drag between lists to add; drag inside a "
                           "list to reorder. x removes from that list only.");
        ImGui::PopStyleColor(1);
    }

    sectionBar("GRAPHICS", "Display and visual assets");
    {
        static const char* const names[] = {
            "Automatic", "OpenGL", "DirectX 11", "Vulkan"
        };
        // Reserve actual layout space for every option. No popup overlaps
        // Display, Background or Card Back, even in the narrow docked panel.
        const int count = gfx::ChoiceCount();
        const int current = gfx::Preference();
        const float gap = S(6.0f), h = S(32.0f);
        const float width = std::min(ImGui::GetContentRegionAvail().x, S(316.0f));
        const float bw = (width - gap) * 0.5f;
        settingRow("Graphics API", gfx::Status(),
            "Automatic tries OpenGL first, then DirectX 11. DirectX 11 and Vulkan "
            "fall back to OpenGL if they cannot start.",
            width, count > 2 ? h * 2 + gap : h, [&] {
                const ImVec2 start = ImGui::GetCursorScreenPos();
                for (int i = 0; i < count; ++i) {
                    ImGui::SetCursorScreenPos(ImVec2(start.x + (i % 2) * (bw + gap),
                                                    start.y + (i / 2) * (h + gap)));
                    if (ui::skin::DpButton(names[i], names[i], bw, h, i == current) && i != current) {
                        gfx::Select(i);
                        g_restart_failed = false;
                        g_restart_prompt = true;
                    }
                }
                return false;
            });
    }
    // ── "Display" — window resolution + interface scale, under one >/v header ──
    // These two were previously unrelated: Interface Scale sat loose among the
    // duel toggles and there was no resolution control at all. They belong
    // together because they are the two halves of one question — "how big is the
    // game, and how big is the interface inside it" — and grouping them stops the
    // flat list of rows from growing a ninth entry that reads like the other eight
    // but changes something structural.
    //
    // Same >/v header shape as Card Back / Background / Arrange Soundtracks
    // below, so there is exactly one visual language for "section you can fold".
    // Preview Text Size deliberately stays OUT of here: it scales card body text
    // in the previewer panels, which is a card-reading setting, not a window one.
    {
        // The mockup's link row; it expands in place, so the chevron turns
        // to point DOWN when open.
        linkRow("Display", "Resolution, window mode, frame rate cap", &g_show_display);
    }

    if (g_show_display) {
        ImGui::Dummy(ImVec2(0, S(1.3f)));

        // ── Resolution ────────────────────────────────────────────────────────
        // A combo rather than a row of boxes: six entries with six-to-eleven
        // character labels have no chance of fitting across this panel, and a
        // resolution list is the one control every player already expects to find
        // as a drop-down.
        //
        // Picking one raises a one-shot request that App::Run consumes; the actual
        // SDL_SetWindowSize + re-centre happens there, clamped to the display's
        // usable bounds. Nothing here touches SDL.
        {
            int cur_res = (int)GetResolution();
            if (cur_res < 0 || cur_res >= (int)Resolution::COUNT)
                cur_res = (int)Resolution::R1600x900;
            const int r = comboRow("Resolution", nullptr, kResLabel,
                                   (int)Resolution::COUNT, cur_res);
            if (r >= 0) SetResolution((Resolution)r);
        }
        {
            static const char* kWinMode[2] = { "Windowed", "Fullscreen" };
            const int nv = segRow("Window Mode", "F11 switches between them too",
                                  kWinMode, 2, GetWindowFullscreen() ? 1 : 0);
            if (nv >= 0) SetWindowFullscreen(nv == 1);
        }

        // ── V-Sync ───────────────────────────────────────────────────────────
        // Its own row, independent of the frame-rate limit below — they used to
        // be one setting and that is exactly why "Unlimited" never actually was
        // one: vsync alone always caps at the panel's refresh rate no matter
        // what a limiter says on top of it. On disables tearing and is the
        // default; Off trades that for lower input latency and is also what
        // makes "Unlimited" below genuinely uncapped instead of vsync in a
        // trenchcoat.
        ImGui::Dummy(ImVec2(0, S(6.0f)));
        {
            const int nv = switchRow("V-Sync", "Sync frames to the monitor's refresh rate",
                                     GetVsyncEnabled(),
                                     "Caps the frame rate to your monitor's refresh rate and "
                                     "removes tearing. Turn this off for the frame rate limit "
                                     "below to be able to exceed your monitor's refresh rate, or "
                                     "for \"Unlimited\" to mean genuinely uncapped.");
            if (nv >= 0) SetVsyncEnabled(nv != 0);
        }

        {
            static const char* const modes[] = { "Efficient", "Balanced", "Precise" };
            const int choice = comboRow("Frame pacing", "CPU timing for capped FPS", modes, 3,
                static_cast<int>(GetPacing()),
                "Efficient spends less CPU time waiting. Balanced adapts to timer accuracy. "
                "Precise reserves more CPU time for the end of each wait. "
                "All modes preserve graphics quality and your FPS caps.");
            if (choice >= 0) SetPacing(static_cast<Pacing>(choice));
        }

        // ── Frame-rate limit ──────────────────────────────────────────────────
        // The largest CPU control in the game, and the one a player is most
        // likely to want on a laptop. Two entries because a duel and a title
        // screen deserve different answers: the duel number bounds the animated
        // case, the menu number bounds the case that is running for no reason at
        // all while somebody reads the options.
        //
        // Whatever is picked here is now always honoured EXACTLY — see
        // App::Run's frame-pacing block. A target that divides the refresh rate
        // evenly rides the swap interval for free; anything else is paced by a
        // wall-clock limiter instead of being silently rounded to the nearest
        // vblank multiple the way it used to be.
        {
            // The caps are values, not indices; a value that is not one of the
            // presets (a hand-edited config) shows as the first entry until the
            // user picks, and nothing is written until they do.
            auto fps_index = [](int cap) {
                for (int i = 0; i < kFpsChoiceCount; ++i) if (kFpsChoice[i] == cap) return i;
                return 0;
            };
            int r = comboRow("Frame rate limit (in duel)", nullptr, kFpsChoiceLabel,
                             kFpsChoiceCount, fps_index(GetFpsCap()));
            if (r >= 0) SetFpsCap(kFpsChoice[r]);
            r = comboRow("Frame rate limit (menus)", nullptr, kFpsChoiceLabel,
                         kFpsChoiceCount, fps_index(GetMenuFpsCap()));
            if (r >= 0) SetMenuFpsCap(kFpsChoice[r]);
        }

        // ── Interface Scale ───────────────────────────────────────────────────
        // Same radio-row shape as Preview Text Size, but this one multiplies the
        // ENTIRE interface rather than just previewer body text. It exists for
        // smaller screens: the automatic scale is a straight ratio against a 1440p
        // reference, so a 1080p laptop renders every control at ~75% of its
        // designed size and the smallest labels fall to single-digit pixel heights.
        //
        // The tradeoff is real and belongs to the user, not to a heuristic —
        // scaling up buys legibility and costs screen real estate (fewer
        // deck-editor cards per row, a tighter duel board). 100% is the default and
        // is byte-identical to the behaviour before this control existed, so an
        // existing install sees no change at all until it's touched.
        //
        // The labels are percentages rather than S/M/L because "110%" tells you
        // what you're getting; nobody can guess what "L" does to their whole
        // screen.
        //
        // Laid out with an explicit WRAP rather than a flat SameLine chain. Five
        // percentage labels do not fit across a S(232) panel — the preview-text row
        // above already had to be cut down to "S/M/L/XL" to fit FOUR — so the boxes
        // are measured and pushed to a second line when the next one would run past
        // the panel edge. Measuring instead of hard-coding "three then two" keeps it
        // correct if the panel width, the font or the labels ever change. That
        // measure-and-wrap is now rowBegin()/rowNext() up top, shared with every
        // other row in the panel rather than living only here.
        {
            // One-of-five is a segmented group, the same control the preview-text
            // size uses above; five checkboxes that uncheck each other were the
            // last stock Checkbox in the game.
            const int r = segRow("Interface Scale", nullptr, kUiScaleLabel,
                                 (int)UiScale::COUNT, (int)GetUiScale());
            if (r >= 0) SetUiScale((UiScale)r);
        }

        ImGui::Dummy(ImVec2(0, S(1.3f)));
    }

    ImGui::Dummy(ImVec2(0, S(0.4f)));
    ui::skin::DpRule(ImGui::GetContentRegionAvail().x);

    // ── "Background" — same >/v section shape ────────────────────────────────
    // Picks the looping .webm shown behind the main menu AND behind the duel mat
    // (which is transparent, so this IS the duel's backdrop).
    {
        // The mockup's link row; it expands in place, so the chevron turns
        // to point DOWN when open.
        linkRow("Background", "Duel field and menu backdrop", &g_show_background);
    }

    if (g_show_background) {
        ImGui::Dummy(ImVec2(0, S(1.3f)));

        // Video / Image, as the same segmented pair everything else uses.
        static const char* kBgModes[2] = { "Video", "Image" };
        const int bgm = segRow("Backdrop", "What plays behind the menus and the board",
                               kBgModes, 2,
                               GetBackgroundMode() == BackgroundMode::Video ? 0 : 1);
        if (bgm >= 0) SetBackgroundMode(bgm == 0 ? BackgroundMode::Video
                                                 : BackgroundMode::Image);
        const bool video_mode = (GetBackgroundMode() == BackgroundMode::Video);

        ImGui::Dummy(ImVec2(0, S(1.95f)));

        if (video_mode) {
            // Entry 0 is "None"; the clips follow, so the combo index is the
            // background index plus one.
            static std::vector<const char*> clips;
            clips.clear();
            clips.push_back("None");
            for (int i = 0; i < BackgroundCount(); ++i) clips.push_back(BackgroundLabel(i));
            const int r = comboRow("Looping video", nullptr, clips.data(),
                                   (int)clips.size(), GetBackground() + 1);
            if (r >= 0) SetBackground(r - 1);
            // Only the built-in live background, no clips of the player's own.
            if (BackgroundCount() <= 1 || !video::VideoPlayer::Supported()) {
                ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_MUTED, 1.0f));
                if (BackgroundCount() <= 1)
                    ImGui::TextWrapped("Drop a .webm into assets/background/ to add your own.");
                if (!video::VideoPlayer::Supported())
                    ImGui::TextWrapped("(This build has no video decoder - backgrounds are disabled.)");
                ImGui::PopStyleColor();
            }
        } else {
            static std::vector<const char*> imgs;
            imgs.clear();
            imgs.push_back("Black");
            for (int i = 0; i < BackgroundImageCount(); ++i) imgs.push_back(BackgroundImageLabel(i));
            const int r = comboRow("Static image", nullptr, imgs.data(),
                                   (int)imgs.size(), GetBackgroundImage() + 1);
            if (r >= 0) SetBackgroundImage(r - 1);
        }
        ImGui::Dummy(ImVec2(0, S(1.3f)));
    }

    ImGui::Dummy(ImVec2(0, S(0.4f)));
    ui::skin::DpRule(ImGui::GetContentRegionAvail().x);


    // ── Card Back ───────────────────────────────────────────────────────────
    // Under GRAPHICS: it is a choice of artwork, which is what this band is for.
    // It sat under GAMEPLAY only because that is where the section landed when
    // the pages were flattened into one column.
    //
    // Same shape as "Arrange Soundtracks": a full-width >/v header button that
    // expands an inline section, rather than a bare combo.
    {
        // The mockup's link row; it expands in place, so the chevron turns
        // to point DOWN when open.
        linkRow("Card Back", "Choose the cover of your cards, its band and their edges", &g_show_cardback);
    }

    if (g_show_cardback) {
        ImGui::Dummy(ImVec2(0, S(1.3f)));
        // Applies instantly: every face-down card resolves its texture through
        // settings::CardBackTexture() each frame, so picking one repoints them all
        // on the next frame — nothing to reload.
        {
            const int r = comboRow("Cover", nullptr, kCardBackLabel,
                                   (int)CardBack::COUNT, (int)GetCardBack());
            if (r >= 0) SetCardBack((CardBack)r);
            const int b = comboRow("Band", nullptr, kCardBandLabel, (int)CardBand::COUNT, (int)GetCardBand());
            if (b >= 0) SetCardBand((CardBand)b);
            static const char* const kEdges[(int)CardEdges::COUNT] = { "Grey-Black", "Match Band" };
            const int e = comboRow("Edges", nullptr, kEdges, (int)CardEdges::COUNT, (int)GetCardEdges());
            if (e >= 0) SetCardEdges((CardEdges)e);
        }

        ImGui::Dummy(ImVec2(0, S(1.95f)));

        // Live preview of the chosen back, drawn the way the DUEL draws a
        // face-down card. A preview that does not match what you will actually
        // see is worse than no preview, and two differences had crept in here:
        //
        //   1. GetUI, not GetUIScaled. That hands back the full-resolution
        //      480x700 image and leaves the sampler to shrink it to ~64px — a
        //      ~10x reduction, four linear taps out of a hundred covered texels.
        //      It is precisely the softening the pre-filtered variants exist to
        //      prevent, and the duel has used them since the round that
        //      added them (see CardBack() in screen_duel_internal.hpp). So the
        //      settings preview was showing a visibly worse image than the game.
        //
        //   2. A hardcoded 59:86 box. The stock backs are 480x700, which is the
        //      same ratio to three decimals, so this looked right — but a user's
        //      Custom_Cover.png at any other shape came out stretched, while the
        //      duel fits the image's own aspect. Now derived from the texture,
        //      exactly as DrawCardFit does.
        {
            int bw = 0, bh = 0;
            float ph = S(150.0f);                      // large enough to judge the band by
            ImTextureID back = textures::GetUICrisp(CardBackTexture(), ph,
                                                     &bw, &bh);
            float pw = (bw > 0 && bh > 0) ? ph * ((float)bw / (float)bh)
                                          : ph * (59.0f / 86.0f);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            float avail = ImGui::GetContentRegionAvail().x;
            p0.x += (avail - pw) * 0.5f;               // centred in the section
            ImVec2 p1(p0.x + pw, p0.y + ph);
            ImDrawList* d = ImGui::GetWindowDrawList();
            if (back) d->AddImage(back, p0, p1);
            else      d->AddRectFilled(p0, p1, theme::U32(theme::HEX_DEEP), S(3.0f));
            ImGui::Dummy(ImVec2(0, ph + S(6.0f)));
        }
        if (GetCardBack() == CardBack::Custom) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_ASH, 1.0f));
            ImGui::TextWrapped("Replace assets/ui/cards/Custom_Cover.png with your own "
                               "art (480x700), then restart.");
            ImGui::PopStyleColor();
        }
    }

    ImGui::Dummy(ImVec2(0, S(0.4f)));
    ui::skin::DpRule(ImGui::GetContentRegionAvail().x);

    sectionBar("GAMEPLAY", "Duel presentation");
    // ── Duel View ─────────────────────────────────────────────────────────────
    // Two boxes side by side (mutually exclusive): "3D Perspective" (the field
    // zones + their cards recede with a tabletop tilt — the default) and "Top
    // Down" (flat). Applies live to the duel field; the choice is persisted.
    //
    // The DEFAULT one goes first, which is why 3D leads here. The widget ids keep
    // their original numbering (##dv0 is still Top Down) — they are ImGui identity,
    // not position, and renaming them would only discard any per-widget state
    // ImGui is holding for no benefit.
    {
        ImGui::Dummy(ImVec2(0, S(2.6f)));
        // A segmented pair, not two pre-lettered plates. The words "3D" and
        // "TOP DOWN" were pixels in btn_view_*.png before, which is why they
        // could not follow the panel's type or its palette.
        static const char* kViews[2] = { "3D", "Top Down" };
        const int nv = segRow("Duel View", "Camera perspective during a duel",
                              kViews, 2,
                              GetDuelView() == DuelView::TopDown ? 1 : 0);
        if (nv >= 0) SetDuelView(nv == 1 ? DuelView::TopDown : DuelView::Perspective3D);
    }

    // ── Attack Animation ──────────────────────────────────────────────────────
    // Same two-box mutually-exclusive shape as Duel View above. "Card Swing"
    // animates the attacking card itself — it lifts when picked, winds back, then
    // lunges into the defender; "Arrow" is the original curved bolt from attacker
    // to target. Applies live; the next declared attack uses the new choice.
    //
    // Swing leads because it is the default (it already was — see g_attack_anim's
    // initialiser and the "attack_anim" load below; only the on-screen order moves
    // here). Enum values are persisted and are deliberately left alone.
    {
        // Swing leads because it is the default. The enum values are persisted
        // and are deliberately left alone; only the on-screen order is fixed.
        static const char* kAnims[2] = { "Swing", "Arrow" };
        const int nv = segRow("Attack Animation", "How declared attacks are shown",
                              kAnims, 2, AttackSwingEnabled() ? 0 : 1);
        if (nv >= 0) SetAttackAnimation(nv == 0 ? AttackAnimation::Swing
                                                : AttackAnimation::Arrow);
    }

    // ── Card Speed ────────────────────────────────────────────────────────────
    // One rate for every card flight (summon, set, draw, send to a pile…), so
    // the whole board speeds up or relaxes together. Applies to the next move.
    {
        ImGui::Dummy(ImVec2(0, S(2.6f)));
        static const char* kSpeeds[3] = { "Relaxed", "Standard", "Swift" };
        const int nv = segRow("Card Speed", "How fast cards travel across the board",
                              kSpeeds, 3, GetCardSpeed());
        if (nv >= 0) SetCardSpeed(nv);
    }

    // ── MD Hands ──────────────────────────────────────────────────────────────
    // Fans the hand along a fixed arc with each card tilted to the curve, the way
    // Master Duel presents it, instead of the flat row. Sits next to Duel View and
    // Attack Animation because it belongs to the same family of "how the duel is
    // presented" choices. Applies live — the hand redraws on the next frame.
    {
        ImGui::Dummy(ImVec2(0, S(2.6f)));
        {
            const int nv = switchRow("Master Duel Hands", "Fan the hand along an arc, tilted to the curve",
                                     MdHandsEnabled());
            if (nv >= 0) SetMdHandsEnabled(nv != 0);
        }
    }

    // ── Close-Up Arts ─────────────────────────────────────────────────────────
    // Transparent close-up artwork that hovers above a monster in a Monster Zone
    // or the Extra Monster Zone, anchored to the card so it rides every animation
    // the card already has. Only cards with a Closeup/<id> image get one, so this
    // being On is free for everything else. Applies live.
    {
        ImGui::Dummy(ImVec2(0, S(2.6f)));
        {
            const int nv = switchRow("Close-Up Arts", "Hovering artwork above a summoned monster",
                                     CloseupArtsEnabled());
            if (nv >= 0) SetCloseupArtsEnabled(nv != 0);
        }
    }

    // ── Turn Glow ─────────────────────────────────────────────────────────────
    // The light on the mat that shows whose action window is open: it rises off a
    // player's back edge and washes forward over their Spell/Trap row, blue for
    // you and red for the opponent. Drawn under every card, so it never hides
    // anything. Applies live.
    {
        ImGui::Dummy(ImVec2(0, S(2.6f)));
        const bool tg = TurnGlowEnabled();
        {
            const int nv = switchRow("Turn Glow", "Lights the row of whoever can act now", tg);
            if (nv >= 0) SetTurnGlowEnabled(nv != 0);
        }

        // Intensity on its own row under the switch, because a track needs the
        // full panel width to be draggable at a useful resolution. Drawn INERT
        // rather than hidden when the glow is off, so the value the player set
        // does not vanish out from under them — the mockup dims this row for the
        // same reason, and it is the same treatment the volume sliders get.
        //
        // Live while dragging, persisted once on release. The slider reports a
        // change on EVERY frame of a drag and SetTurnGlowStrength rewrites the
        // whole settings.conf each call — routing the drag through it would
        // rewrite the file sixty times a second for as long as the mouse is
        // held. The in-memory value is updated directly instead (same file, so
        // the static is in reach), and the one write happens on release.
        static bool tgs_moved = false;
        int tgs = sliderRow("Intensity", "turn_glow_str", TurnGlowStrength(), tg);
        if (tgs >= 0 && tg) {
            if (tgs > 100) tgs = 100;
            g_turn_glow_str = tgs;             // applies to the mat this frame
            tgs_moved = true;
        }
        // The row ends on a plain spacer, so ImGui's own "edit finished" test
        // never sees the slider: watch the button instead.
        if (tgs_moved && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            tgs_moved = false;
            SetTurnGlowStrength(g_turn_glow_str);   // one write, on release
        }
    }

    // ── Face-Down Shown ───────────────────────────────────────────────────────
    // Draws the front of a face-down card under its back, with the back's opacity
    // breathing so the art reads through. Gated on the duel screen's LocalCanSee()
    // — the same test the hover preview uses — so it only ever surfaces what this
    // seat is already entitled to see. Applies live, mid-duel.
    {
        ImGui::Dummy(ImVec2(0, S(2.6f)));
        {
            const int nv = switchRow("Show Face-Down Cards", "Reveal your own set cards to you",
                                     FaceDownShown());
            if (nv >= 0) SetFaceDownShown(nv != 0);
        }
    }

    // ── Effect spotlight auto-focus ──────────────────────────────────────────
    // On by default: the previewer DOES snap to whichever card just activated an effect. The
    // pulsing highlight on the matched effect text still happens regardless —
    // this only controls whether viewing a DIFFERENT card gets interrupted.
    {
        const int nv = switchRow("Effect Spotlight Auto-Focus",
                                 "Pull the camera to a resolving effect",
                                 EffectSpotlightAutoFocusEnabled(),
                                 "Dim the board and pull focus to a card as its effect resolves.");
        if (nv >= 0) SetEffectSpotlightAutoFocusDisabled(nv == 0);
    }

    ImGui::Dummy(ImVec2(0, S(0.4f)));
    ui::skin::DpRule(ImGui::GetContentRegionAvail().x);

    sectionBar("CARD ANIMATIONS", "");
    {
        // Neither side is lit when only some are off.
        static const char* kAll[2] = { "All On", "All Off" };
        const int nv = segRow("All Card Animations",
                              g_card_anims_off == 0 ? "Everything below is on"
                                  : (g_card_anims_off == kAllCardAnims ? "Everything below is off" : "Some of them are off"),
                              kAll, 2, g_card_anims_off == 0 ? 0 : (g_card_anims_off == kAllCardAnims ? 1 : -1));
        if (nv >= 0) SetAllCardAnims(nv == 0);

        struct AnimRow { CardAnim a; const char* group; const char* name; const char* sub; };
        static const AnimRow kRows[] = {
            { CardAnim::Ritual,        "Summons",           "Ritual Summon",           "The Ritual Summon sequence" },
            { CardAnim::Fusion,        nullptr,             "Fusion Summon",           "The Fusion Summon sequence" },
            { CardAnim::Synchro,       nullptr,             "Synchro Summon",          "The Synchro Summon sequence" },
            { CardAnim::Xyz,           nullptr,             "Xyz Summon",              "The Xyz Summon sequence" },
            { CardAnim::Link,          nullptr,             "Link Summon",             "The Link Summon sequence" },
            { CardAnim::Pendulum,      nullptr,             "Pendulum Summon",         "Two streams of light meet between the scales" },
            { CardAnim::Ambush,         nullptr,             "Ambush Monsters",        "The monster lunges out of the shadows" },
            { CardAnim::Manifest,       nullptr,             "Manifest Monsters",      "The monster rises out of mist in its zone" },
            { CardAnim::Astral,         nullptr,             "Astral Summon",          "Astral Monsters that connect turn to night sky" },
            { CardAnim::RankUp,         nullptr,             "Rank-Up",                "Light climbs the old Xyz Monster's materials and forges the new one" },
            { CardAnim::OwnCutin,       nullptr,             "Card Cut-ins",           "A few cards have a cut-in of their own as they are activated" },
            { CardAnim::Revive,        nullptr,             "From the Graveyard",      "The pile opens and the card climbs out of the grave" },
            { CardAnim::Unbanish,      nullptr,             "Back from Banishment",    "The rift opens again and lets the card out" },
            { CardAnim::ToGrave,       "Leaving the field", "Sent to the Graveyard",   "The card dims and is carried to the pile" },
            { CardAnim::Milled,        nullptr,             "Sent from the Deck",      "Cards spill off the Deck, faster the more there are" },
            { CardAnim::Discard,       nullptr,             "Discarded",               "The card crumbles to ash on its way" },
            { CardAnim::Banish,        nullptr,             "Banished",                "The card is pulled into a rift" },
            { CardAnim::BattleBreak,   nullptr,             "Destroyed in Battle",     "The card breaks apart; two of equal ATK break on each other" },
            { CardAnim::EffectBurn,    nullptr,             "Destroyed by an Effect",  "The card goes up in flames" },
            { CardAnim::BoardWipe,      nullptr,             "Many Destroyed at Once", "One wave crosses the mat and each goes as it passes" },
            { CardAnim::Material,      nullptr,             "Used as Material",        "The card melts into a light in its Summon's colour" },
            { CardAnim::Detach,        nullptr,             "Xyz Material Detached",   "It is pulled out from under the monster and burns" },
            { CardAnim::ReturnHome,    nullptr,             "Returned to Hand or Deck", "Off the field, the card is swept up and carried back" },
            { CardAnim::Search,        nullptr,             "Added from the Deck",     "The card slides out of the Deck, then goes to the hand" },
            { CardAnim::Token,         "On the board",      "Tokens",                  "Tokens take shape out of smoke and go back to it" },
            { CardAnim::Landing,       nullptr,             "Heavy Landings",          "High Level monsters kick up dust and jolt the board" },
            { CardAnim::SetDown,       nullptr,             "Setting a Card",          "The card settles with a little smoke off its sides" },
            { CardAnim::AttributeGlow, nullptr,             "Attribute Glow",          "Light in the monster's Attribute colour around it" },
            { CardAnim::BossAura,       nullptr,             "Strongest Monster",      "A heavy aura around the highest ATK, 2500 or more" },
            { CardAnim::LinkArrows,     nullptr,             "Link Arrows",            "The arrows and the zones they point to light up" },
            { CardAnim::CoLink,         nullptr,             "Co-Linked Monsters",     "A current runs between arrows that point at each other" },
            { CardAnim::Piles,         nullptr,             "Pile Height",             "Piles sink and grow smoothly as cards come and go" },
            { CardAnim::Activation,    nullptr,             "Activations",             "The card lights up on the field too: gold for monsters, teal for Spells, magenta for Traps" },
            { CardAnim::ChainStack,    nullptr,             "Chain Stack",             "The cards on the chain pile up at the side" },
            { CardAnim::CounterTrap,   nullptr,             "Counter Traps",           "They slam down on the chain link they answer" },
            { CardAnim::ResolveCall,   nullptr,             "Resolve Call",            "The word Resolve appears as a chain starts to resolve" },
            { CardAnim::Negated,       nullptr,             "Negated",                 "The light is snuffed out of the card" },
            { CardAnim::Targeted,      nullptr,             "Targeted",                "A ring of light closes in on the card" },
            { CardAnim::StatChange,    nullptr,             "ATK and DEF Changes",     "The card swells with light, or sags" },
            { CardAnim::Control,       nullptr,             "Taking Control",          "The card is drawn over in its new owner's light" },
            { CardAnim::Stolen,         nullptr,             "Held by the Other Side", "Light leads from the card back to its owner's side" },
            { CardAnim::Equip,         nullptr,             "Equipped",                "The equip's light runs into the monster" },
            { CardAnim::FlipUp,        nullptr,             "Turned Face-Up",          "Light under the card, and a heavy drop for a Flip Summon" },
            { CardAnim::Position,      nullptr,             "Battle Position",         "A shield for Defense, a surge for Attack" },
            { CardAnim::Barrier,       nullptr,             "Can't Be Destroyed",      "Gold against battle, violet against effects" },
            { CardAnim::Unaffected,    nullptr,             "Unaffected by Effects",   "The card hovers over a soft pale light" },
            { CardAnim::Locked,        nullptr,             "Locked Cards",            "Red chains: can't attack. Violet: can't use effects" },
            { CardAnim::LockBreak,      nullptr,             "Locks Breaking",         "The chains snap when a lock ends" },
            { CardAnim::FieldArt,      nullptr,             "Field Spell Art",         "The newest Field Spell's artwork spreads over the mat" },
            { CardAnim::FieldMood,     nullptr,             "Field Spell Light",       "The table takes on a little of the Field Spell's colour" },
            { CardAnim::DamageNumber,  "Battle and LP",     "Damage Number",           "Damage flies from the card to the LP bar" },
            { CardAnim::LifeGain,      nullptr,             "Gaining LP",              "Soft light runs into the LP bar" },
            { CardAnim::Clash,         nullptr,             "Battle Clashes",          "The bigger the ATK difference, the harder the hit" },
            { CardAnim::AttrAttack,     nullptr,             "Attribute Attacks",      "The hit takes the attacker's Attribute" },
            { CardAnim::Pierce,         nullptr,             "Piercing Damage",        "The attack breaks through and carries on into the LP" },
            { CardAnim::WinningBlow,    nullptr,             "Winning Blow",           "The mat darkens around an attack that will end the duel" },
            { CardAnim::FinishingBlow, nullptr,             "Finishing Blow",          "Time slows on the hit that ends the duel" },
            { CardAnim::DirectAttack,  nullptr,             "Direct Attacks",          "A longer lunge, and the view leans in on the player hit" },
            { CardAnim::AttackStopped, nullptr,             "Stopped Attacks",         "The attacker is thrown back by a wall" },
            { CardAnim::LowLife,       nullptr,             "Low LP Warning",          "The screen darkens when you are nearly out of LP" },
        };
        for (const AnimRow& r : kRows) {
            if (r.group) { ImGui::Dummy(ImVec2(0, S(10.0f))); sectionLabel(r.group); }
            const int v = switchRow(r.name, r.sub, CardAnimOn(r.a));
            if (v >= 0) SetCardAnim(r.a, v != 0);
            // Choices about that art, not animations: All On / All Off leave them.
            if (r.a == CardAnim::FieldArt && CardAnimOn(r.a)) {
                // Live while dragging, saved once on release (as Turn Glow's is).
                const int vis = sliderRow("Visibility", "field_art_str", FieldArtStrength(), true);
                static bool vis_moved = false;
                if (vis >= 0) { g_field_art_str = std::clamp(vis, 0, 100); vis_moved = true; }
                if (vis_moved && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) { vis_moved = false; SetFieldArtStrength(g_field_art_str); }
                const int m = switchRow("Only My Field Spells", "Never show the opponent's artwork on your screen",
                                        FieldArtMineOnly());
                if (m >= 0) SetFieldArtMineOnly(m != 0);
            }
        }
    }

    ImGui::Dummy(ImVec2(0, S(0.4f)));
    ui::skin::DpRule(ImGui::GetContentRegionAvail().x);

    sectionBar("CONTROLS", "Key bindings");
    {
        // The mockup's binding table, read-only — because that is what it
        // honestly is. Nothing in this game rebinds a key yet, and a row that
        // LOOKS editable and is not is worse than a plain reference: it invites
        // a click that can never do anything. The keycap is drawn as the
        // mockup's inset chip, which reads as a key rather than as a button.
        auto keyRow = [&](const char* what, const char* key) {
            ImDrawList* dl    = ImGui::GetWindowDrawList();
            ImFont* fb        = fonts::Body ? fonts::Body : ImGui::GetFont();
            const ImVec2 p    = ImGui::GetCursorScreenPos();
            const float avail = ImGui::GetContentRegionAvail().x;
            const float nsz = S(15.0f), ksz = S(13.0f), h = S(34.0f);

            const float kw_txt = ui::skin::TrackedTextWidth(fb, ksz, key, S(1.0f));
            float kw = kw_txt + S(24.0f);
            const float kmin = S(84.0f);
            if (kw < kmin) kw = kmin;
            const float kh = S(24.0f);
            const ImVec2 ka(p.x + avail - kw, p.y + (h - kh) * 0.5f);
            const ImVec2 kb(ka.x + kw, ka.y + kh);

            ui::skin::FitTextOneLine(dl, fb, nsz, ImVec2(p.x, p.y + (h - nsz) * 0.5f),
                                     theme::U32(theme::HEX_DP_INK, 1.0f), what,
                                     avail - kw - S(14.0f));
            dl->AddRectFilled(ka, kb, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(3.0f));
            dl->AddRect(ka, kb, theme::U32(theme::HEX_DP_GOLD, 0.30f), S(3.0f), 0, S(1.0f));
            ui::skin::TrackedText(dl, fb, ksz,
                                  ImVec2(ka.x + (kw - kw_txt) * 0.5f, ka.y + (kh - ksz) * 0.5f),
                                  theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), key, S(1.0f));

            ImGui::Dummy(ImVec2(avail, h));
            dl->AddLine(ImVec2(p.x, p.y + h), ImVec2(p.x + avail, p.y + h),
                        IM_COL32(255, 255, 255, 15), S(1.0f));
        };

        // A row whose keycap is a BUTTON: click it, press the new key. Escape
        // cancels; a key already used by another row swaps with it.
        auto keyBindRow = [&](const char* what, KeyAction act) {
            ImDrawList* dl    = ImGui::GetWindowDrawList();
            ImFont* fb        = fonts::Body ? fonts::Body : ImGui::GetFont();
            const ImVec2 p    = ImGui::GetCursorScreenPos();
            const float avail = ImGui::GetContentRegionAvail().x;
            const float nsz = S(15.0f), ksz = S(13.0f), h = S(34.0f);
            const bool cap = (g_key_capture == (int)act);
            char kname[40];
            if (cap) std::snprintf(kname, sizeof(kname), "PRESS A KEY");
            else {
                const char* nm = SDL_GetKeyName((SDL_Keycode)KeyFor(act));
                ui::skin::UpperCaption((nm && *nm) ? nm : "?", kname, sizeof(kname));
            }
            const float kw_txt = ui::skin::TrackedTextWidth(fb, ksz, kname, S(1.0f));
            float kw = kw_txt + S(24.0f);
            if (kw < S(84.0f)) kw = S(84.0f);
            const float kh = S(24.0f);
            const ImVec2 ka(p.x + avail - kw, p.y + (h - kh) * 0.5f);
            const ImVec2 kb(ka.x + kw, ka.y + kh);
            ui::skin::FitTextOneLine(dl, fb, nsz, ImVec2(p.x, p.y + (h - nsz) * 0.5f),
                                     theme::U32(theme::HEX_DP_INK, 1.0f), what,
                                     avail - kw - S(14.0f));
            ImGui::SetCursorScreenPos(ka);
            ImGui::PushID((int)act + 9100);
            ImGui::InvisibleButton("##kb", ImVec2(kw, kh));
            const bool hot = ImGui::IsItemHovered();
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) g_key_capture = cap ? -1 : (int)act;
            const float ht = ui::skin::Anim(ImGui::GetItemID(), hot || cap);
            ImGui::PopID();
            // Raised like every other button, so it reads as pressable.
            dl->AddRectFilled(ImVec2(ka.x, ka.y + S(2.0f)), ImVec2(kb.x, kb.y + S(2.0f)),
                              IM_COL32(10, 4, 6, 235), S(3.0f));
            ui::skin::GradientRect(dl, ka, kb, IM_COL32(66, 30, 33, 245), IM_COL32(34, 14, 17, 245), S(3.0f));
            if (cap) {
                const float pulse = 0.55f + 0.45f * (float)std::sin(ImGui::GetTime() * 6.0);
                dl->AddRectFilled(ka, kb, theme::U32(theme::HEX_DP_RED_T, 0.55f * pulse), S(3.0f));
            }
            dl->AddRect(ka, kb, ui::skin::LerpCol(theme::U32(theme::HEX_DP_GOLD, 0.55f),
                                                  theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), ht),
                        S(3.0f), 0, S(1.0f));
            ui::skin::TrackedText(dl, fb, ksz,
                                  ImVec2(ka.x + (kw - kw_txt) * 0.5f, ka.y + (kh - ksz) * 0.5f),
                                  theme::U32(cap ? theme::HEX_DP_INK : theme::HEX_DP_GOLD_HI, 1.0f),
                                  kname, S(1.0f));
            ImGui::SetCursorScreenPos(p);
            ImGui::Dummy(ImVec2(avail, h));
            dl->AddLine(ImVec2(p.x, p.y + h), ImVec2(p.x + avail, p.y + h),
                        IM_COL32(255, 255, 255, 15), S(1.0f));
        };

        sectionLabel("Keyboard  -  click a key to change it");
        keyBindRow("Open Settings in a movable window",  KeyAction::Settings);
        keyBindRow("Open the Card Maker window",         KeyAction::CardEditor);
        keyBindRow("Toggle fullscreen",                  KeyAction::Fullscreen);
        keyRow("Close the topmost panel or dialog",  "Esc");
        {
            ImGui::Dummy(ImVec2(0, S(6.0f)));
            const float rw2 = S(150.0f);
            if (ui::skin::DpButton("keys_reset", "Default Keys", rw2, S(28.0f), false)) {
                for (int i = 0; i < (int)KeyAction::COUNT; ++i) SetKey((KeyAction)i, kKeyDefaults[i]);
                g_key_capture = -1;
            }
        }

        ImGui::Dummy(ImVec2(0, S(8.0f)));
        sectionLabel("Mouse");
        keyRow("Select a card, confirm a prompt",    "LMB");
        keyRow("Open a card's close-up preview",     "RMB");
        keyRow("Scroll a pile browser or long list", "Wheel");

        // The "Alt+F4 still quits" note is gone. It was a footnote about the
        // operating system's own shortcut on a page about this game's controls,
        // and nobody reading a key list needs telling how to close a window.
        ImGui::Dummy(ImVec2(0, S(8.0f)));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* fb = fonts::Body ? fonts::Body : ImGui::GetFont();
        dl->AddText(fb, S(13.0f), ImGui::GetCursorScreenPos(),
                    theme::U32(theme::HEX_DP_DIM, 1.0f),
                    "Mouse buttons are fixed. Escape cancels a key change.");
        ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, S(20.0f)));
    }

    sectionBar("ADVANCED", "Diagnostics and data");
    {
        // ── Battle log verbosity ─────────────────────────────────────────────
        //
        // The log derives its rows from a per-frame diff of the duel state,
        // which catches everything — including the opening five draws, a marker
        // every time the phase moves, and a row for every card that lands in a
        // graveyard. Aimer wants it to read as "what a card did and to what", so
        // the three noise sources each get a switch.
        //
        // These are read where the row is EMITTED, not where it is drawn: the
        // log keeps only its last 48 entries, so a filtered row that was still
        // recorded would push a real one out of the window.
        {
            const int nv = switchRow("Battle Log Pictures",
                                     "Each line shows its card's picture instead of icons",
                                     LogPicturesShown());
            if (nv >= 0) SetLogPicturesShown(nv != 0);
        }
        {
            const int nv = switchRow("Log Phase Markers",
                                     "The \"- MP1 -\" rows between turns",
                                     LogPhasesShown());
            if (nv >= 0) SetLogPhasesShown(nv != 0);
        }
        {
            const int nv = switchRow("Log Card Draws",
                                     "Including the five cards of the opening hand",
                                     LogDrawsShown());
            if (nv >= 0) SetLogDrawsShown(nv != 0);
        }
        {
            const int nv = switchRow("Log Card Movement",
                                     "Cards added to the hand, sent to the Graveyard or banished",
                                     LogMovesShown(),
                                     "Turn all three off to leave the log with summons, "
                                     "sets, activations and effect resolutions only.");
            if (nv >= 0) SetLogMovesShown(nv != 0);
        }

        // ── Open Data Folder ─────────────────────────────────────────────────
        // A real link row: it does something rather than expanding something, so
        // it takes no `open` flag and the chevron stays pointing right.
        // The resolved path is NOT printed under this row.
        //
        // It reads "C:\\Users\\<their name>\\..." — the person's account name,
        // and often their real one, sitting in a panel that is open on stream
        // and in every screenshot. The button opens the folder; anyone who wants
        // the path can read it from the window that opens. Aimer asked for it gone
        // and he is right: a diagnostic that leaks who you are is not worth the
        // line it saves.
        if (linkRow("Open Data Folder", "Decks, replays, logs and custom cards", nullptr))
            OpenDataFolder();
        {
            const int nv = switchRow("Performance Readout",
                                     "Frames per second and frame time in the corner",
                                     PerfOverlayShown());
            if (nv >= 0) SetPerfOverlayShown(nv != 0);
        }
        // ── Updates ──────────────────────────────────────────────────────────
        {
            const int nv = switchRow("Update Automatically",
                                     "When the game opens, installs a new version and restarts",
                                     updater::AutoCheck());
            if (nv >= 0) updater::SetAutoCheck(nv != 0);
        }
        {
            const updater::Status us = updater::State();
            char sub[160];
            switch (us.phase) {
                case updater::Phase::Checking:   std::snprintf(sub, sizeof(sub), "Version %s - checking...", updater::CurrentVersion()); break;
                case updater::Phase::UpToDate:   std::snprintf(sub, sizeof(sub), "Version %s - up to date", updater::CurrentVersion()); break;
                case updater::Phase::Available:  std::snprintf(sub, sizeof(sub), "Version %s - v%s available (see the main menu)", updater::CurrentVersion(), us.latest.c_str()); break;
                case updater::Phase::Downloading:std::snprintf(sub, sizeof(sub), "Downloading v%s...", us.latest.c_str()); break;
                case updater::Phase::Ready:      std::snprintf(sub, sizeof(sub), "v%s downloaded - restart the game to apply it", us.latest.c_str()); break;
                case updater::Phase::NeedsInstaller: std::snprintf(sub, sizeof(sub), "v%s is out - it needs the new installer", us.latest.c_str()); break;
                case updater::Phase::Error:      std::snprintf(sub, sizeof(sub), "Version %s - %s", updater::CurrentVersion(), us.error.c_str()); break;
                default:                         std::snprintf(sub, sizeof(sub), "Version %s", updater::CurrentVersion()); break;
            }
            if (linkRow("Check for Updates", sub, nullptr)) updater::StartCheck();
        }
        if (linkRow("Card Repositories", "Community card sets synced from GitHub", nullptr)) {
            g_show_repos = true;
            g_repo_msg.clear();
            g_repo_remove.clear();
            g_repo_del_open = false;
            g_repo_cdbs.clear();         // re-read every list on opening
        }
        if (linkRow("Credits & Licences", "Fonts, sounds and libraries this game is built on", nullptr))
            g_show_credits = true;

        // Targeting is NOT in this list, and not because it was forgotten. The
        // engine's ChainLink carries the activating card and its effect id but
        // no target list, so there is nothing to log yet — a "Log Targets"
        // switch would be a control with nothing behind it. It lands the day the
        // core reports targets.
    }

    if (g_sec_fold_open) { ui::skin::FoldEnd(); g_sec_fold_open = false; }

    // ── Which band am I looking at? ──────────────────────────────────────────
    // The rail highlight has to follow the SCROLL, not just the last click.
    // Scrolling from General down to Audio while the rail still says General is
    // the interface telling the player something it knows to be false.
    //
    // The rule is "the last band whose heading has passed the top of the view",
    // with a small lead so a band that is one pixel from the top counts as
    // arrived. Skipped while a click-jump is pending, because during that one
    // frame the scroll still reflects where we came from.
    if (g_pin_page >= 0 && g_scroll_glide < 0.0f &&
        std::fabs(ImGui::GetScrollY() - g_pin_rest) > 2.0f)
        g_pin_page = -1;                           // moved by hand since it landed
    if (g_pin_page >= 0) {
        g_page = (Page)g_pin_page;
    } else if (g_scroll_to < 0) {
        const float sy   = ImGui::GetScrollY();
        const float lead = ImGui::GetFrameHeight() * 1.5f;
        int now_at = 0;
        for (int i = 0; i < (int)Page::COUNT; ++i)
            if (g_sec_y[i] <= sy + lead) now_at = i;
        // At the very bottom the last band may be too short to ever reach the
        // top; treat "scrolled to the end" as being on it.
        if (ImGui::GetScrollMaxY() > 0.0f &&
            sy >= ImGui::GetScrollMaxY() - 1.0f)
            now_at = (int)Page::COUNT - 1;
        if ((int)g_page != now_at) g_page = (Page)now_at;   // not persisted: this
                                                           // is where the eye is,
                                                           // not a choice made
    }

    ImGui::EndChild();          // ##settings_content

    float restart_width = 0;
    if (ui::skin::DpModalBegin("##graphics_restart", g_restart_prompt,
                              std::min(S(460.0f), sw - S(32.0f)), sw, sh, &restart_width)) {
        ui::skin::DpSectionHead(restart_width, "GRAPHICS API");
        ui::skin::DpRule(restart_width);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + restart_width);
        ImGui::TextUnformatted("Restart Kaidan now to apply your graphics settings?");
        ImGui::TextUnformatted("Choose No to keep playing and apply the change next time.");
        if (in_duel || g_restart_failed) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_GOLD_HI, 1.0f));
            if (in_duel) ImGui::TextUnformatted("Restarting will leave this duel.");
            if (g_restart_failed) ImGui::TextUnformatted("Could not restart. Your selection is saved.");
            ImGui::PopStyleColor();
        }
        ImGui::PopTextWrapPos();
        const float gap = S(12.0f), bw = (restart_width - gap) * 0.5f;
        if (ui::skin::DpButton("restart_yes", "Yes", bw, S(36.0f), true)) {
            prefs::Flush();
            // Reuse the game's launcher. The new process waits for this
            // instance to finish saving and releasing its graphics device.
            if (updater::RestartToApply()) {
                ui::skin::DpModalClose(g_restart_prompt);
                app.RequestQuit();
            } else {
                g_restart_failed = true;
            }
        }
        ImGui::SameLine(0, gap);
        if (ui::skin::DpButton("restart_no", "No", bw, S(36.0f), false))
            ui::skin::DpModalClose(g_restart_prompt);
        ui::skin::DpModalEnd();
    }

    // ── Credits & licences ───────────────────────────────────────────────────
    {
        float cbw = 0.0f;
        if (ui::skin::DpModalBegin("##credits", g_show_credits, S(560.0f), sw, sh, &cbw)) {
            ui::skin::DpSectionHead(cbw, "CREDITS & LICENCES");
            ui::skin::DpRule(cbw);
            // Read once: the sound credits live beside the sounds themselves, so
            // adding a sound and crediting it is one folder, not two.
            static std::string s_sfx_credits;
            static bool s_loaded = false;
            if (!s_loaded) {
                s_loaded = true;
                if (FILE* f = std::fopen("assets/audio/sfx/CREDITS.md.txt", "rb")) {
                    char buf[4096]; size_t n;
                    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) s_sfx_credits.append(buf, n);
                    std::fclose(f);
                }
            }
            ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Col(theme::HEX_BLACK, 0.22f));
            ImGui::BeginChild("##credits_body", ImVec2(cbw, S(360.0f)), true);
            ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(14.0f)));
            ImGui::PushTextWrapPos(0.0f);
            auto head = [&](const char* t) {
                ImGui::Dummy(ImVec2(0, S(4.0f)));
                ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_GOLD_HI, 1.0f));
                ImGui::TextUnformatted(t);
                ImGui::PopStyleColor();
            };
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_INK, 0.92f));
            head("KAIDAN TCG");
            ImGui::TextUnformatted("Client, card maker and presentation: the Kaidan project.");
            head("DUEL ENGINE");
            ImGui::TextUnformatted("edo9300's YGOPro script engine (ocgcore). "
                                   "Copyright (C) 2019-2026 Edoardo Lolletti. See third_party/ygopro-core/LICENSE.");
            head("LIBRARIES");
            ImGui::TextUnformatted("Dear ImGui - Copyright (c) 2014-2026 Omar Cornut - MIT License.\n"
                                   "Lua - Copyright (C) 1994-2025 Lua.org, PUC-Rio - MIT License.\n"
                                   "SDL2, SDL2_image, SDL2_mixer - zlib License.\n"
                                   "FFmpeg (libavcodec, libavformat, libswscale, libswresample) - LGPL.\n"
                                   "SQLite - public domain.\n"
                                   "libpng, libjpeg-turbo, zlib, Ogg Vorbis, mpg123, WavPack - their respective licences.");
            head("FONTS");
            ImGui::TextUnformatted("Cinzel and Cinzel Decorative - SIL Open Font License.");
            if (!s_sfx_credits.empty()) {
                head("SOUND EFFECTS");
                ImGui::TextUnformatted(s_sfx_credits.c_str());
            }
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::Dummy(ImVec2(cbw, S(2.0f)));
            if (ui::skin::DpButton("credits_close", "Close", S(120.0f), S(34.0f), true))
                ui::skin::DpModalClose(g_show_credits);
            ui::skin::DpModalEnd();
        }
    }

    // ── Card Repositories ────────────────────────────────────────────────────
    // The list in repositories/sync.cfg, managed in the game: add one by link
    // or owner/repo, remove one (optionally with its downloaded cards), sync now.
    // Every change is the same file the game already reads at start-up, and a
    // sync that brings new cards reloads the card database by itself.
    {
        namespace rs = net::repo_sync;
        float rbw = 0.0f;
        if (ui::skin::DpModalBegin("##repos", g_show_repos, S(600.0f), sw, sh, &rbw,
                                   /*escape_closes=*/!g_repo_del_open)) {
            ui::skin::DpSectionHead(rbw, "CARD REPOSITORIES");
            ui::skin::DpRule(rbw);
            const bool busy = rs::IsBusy();
            auto repos = rs::LoadConfig();
            rs::SortStandardFirst(repos);
            const auto results = rs::LastResults();
            ImFont* fb = fonts::Body ? fonts::Body : ImGui::GetFont();
            const float fsz = S(14.0f), ssz = S(12.5f);

            // Column heads over the list. Space is kept here; the labels are
            // drawn from inside the list, which is where the columns are known.
            ImDrawList* hdr_dl = ImGui::GetWindowDrawList();
            const ImVec2 hdr_p = ImGui::GetCursorScreenPos();
            const float  hdr_h = S(20.0f);
            ImGui::Dummy(ImVec2(rbw, hdr_h));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Col(theme::HEX_BLACK, 0.22f));
            // A little taller than it was: a repository's databases list under it.
            ImGui::BeginChild("##repo_list", ImVec2(rbw, S(300.0f)), true);
            if (repos.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_MUTED, 1.0f));
                ImGui::TextWrapped("No repositories yet. Add one below to get a friend's or the community's custom cards.");
                ImGui::PopStyleColor();
            }
            const float lw = ImGui::GetContentRegionAvail().x;
            // Not during a duel: the cards in play would lose their scripts and
            // pictures under the players' feet. Not mid-sync either.
            // Nor while the card list is being rebuilt: that load has these
            // repositories' .cdb files open, and Windows will not delete an open
            // file.
            const bool lock = busy || engine::DuelActive() || card_db::AsyncBusy();
            const double now = ImGui::GetTime();
            // The right-hand controls, one column for every row and every
            // database under it, so the switches line up down the whole list.
            const float swW = ui::skin::SwitchWidth(), swH = ui::skin::SwitchHeight();
            const float xb  = S(26.0f);                                  // the X
            const float swX = lw - xb - S(16.0f) - swW;                  // switch column
            const ImU32 red0 = theme::U32(theme::HEX_DP_RED_T, 0.0f);
            // The auto-update circle sits in its own column at the far left,
            // wide enough for its head; everything else in the row starts after it.
            const float hsz = S(12.0f);
            const char* kHdAuto = "Auto-Update";
            const char* kHdName = "Repo Name";
            const char* kHdOn   = "On/Off";
            const char* kHdDel  = "Delete";
            const float ax = std::max(S(30.0f), fb->CalcTextSizeA(hsz, FLT_MAX, 0.0f, kHdAuto).x + S(14.0f));
            {
                // The heads, each over its column, and a faint gold split
                // running down the list between the columns.
                const float x0 = ImGui::GetCursorScreenPos().x;
                const ImU32 hc = theme::U32(theme::HEX_DP_GOLD, 0.80f);
                const float hy = hdr_p.y + (hdr_h - hsz) * 0.5f;
                auto head_at = [&](const char* s, float cx, bool centre) {
                    const float w = fb->CalcTextSizeA(hsz, FLT_MAX, 0.0f, s).x;
                    hdr_dl->AddText(fb, hsz, ImVec2(std::floor(centre ? cx - w * 0.5f : cx), hy), hc, s);
                };
                head_at(kHdAuto, x0 + ax * 0.5f - S(2.0f), true);
                head_at(kHdName, x0 + ax + S(10.0f), false);
                head_at(kHdOn,   x0 + swX + swW * 0.5f, true);
                head_at(kHdDel,  x0 + lw - xb * 0.5f - S(4.0f), true);
                ImDrawList* ldl = ImGui::GetWindowDrawList();
                const float wy0 = ImGui::GetWindowPos().y + S(6.0f);
                const float wy1 = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y - S(6.0f);
                auto split_at = [&](float x) {
                    x = std::floor(x) + 0.5f;
                    const float ym = (wy0 + wy1) * 0.5f;
                    const ImU32 s0 = theme::U32(theme::HEX_DP_GOLD, 0.0f), s1 = theme::U32(theme::HEX_DP_GOLD, 0.16f);
                    ldl->AddRectFilledMultiColor(ImVec2(x, wy0), ImVec2(x + 1.0f, ym), s0, s0, s1, s1);
                    ldl->AddRectFilledMultiColor(ImVec2(x, ym), ImVec2(x + 1.0f, wy1), s1, s1, s0, s0);
                };
                split_at(x0 + ax - S(3.0f));
                split_at(x0 + swX - S(12.0f));
                split_at(x0 + lw - xb - S(11.0f));
            }
            // Rows are laid out by hand; ItemSpacing would only add gaps between
            // a row and its own drop-down.
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(10.0f), 0.0f));
            for (size_t i = 0; i < repos.size(); ++i) {
                const auto& r = repos[i];
                ImGui::PushID(r.folder.c_str());   // stable whatever the order
                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                const float rh = S(52.0f);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                auto ex_it = std::find(g_repo_expanded.begin(), g_repo_expanded.end(), r.folder);
                const bool expanded = ex_it != g_repo_expanded.end();

                // ── The row itself opens its databases ───────────────────────
                // Everything between the auto-update circle and the switch is
                // the click target.
                ImGui::SetCursorScreenPos(ImVec2(p0.x + ax, p0.y));
                ImGui::InvisibleButton("##row", ImVec2(std::max(1.0f, swX - S(8.0f) - ax), rh));
                const bool row_hot = ImGui::IsItemHovered();
                if (row_hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    if (expanded) g_repo_expanded.erase(ex_it);
                    else { g_repo_expanded.push_back(r.folder); g_repo_cdbs[r.folder].at = -1.0; }
                }
                const bool open_now = std::find(g_repo_expanded.begin(), g_repo_expanded.end(),
                                                r.folder) != g_repo_expanded.end();
                const float ht = ui::skin::Anim(ImGui::GetItemID(), row_hot || open_now);
                // The Settings rows' hover: a crimson glow from the left edge.
                if (ht > 0.0f) {
                    const ImU32 rc = theme::U32(theme::HEX_DP_RED_T, 0.26f * ht);
                    dl->AddRectFilledMultiColor(ImVec2(p0.x + ax, p0.y), ImVec2(p0.x + lw * 0.62f, p0.y + rh), rc, red0, red0, rc);
                }
                // The tick at the left: lit gold while the repository is on.
                dl->AddRectFilled(ImVec2(p0.x + ax + S(2.0f), p0.y + S(10.0f)), ImVec2(p0.x + ax + S(4.5f), p0.y + rh - S(10.0f)),
                                  theme::U32(r.enabled ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_DIM, r.enabled ? 0.9f : 0.6f),
                                  S(1.0f));
                // Gold hairline under the row, fading out at both ends.
                {
                    const float ry = std::floor(p0.y + rh) - 0.5f, rm = p0.x + lw * 0.35f;
                    const ImU32 g0 = theme::U32(theme::HEX_DP_GOLD, 0.0f), g1 = theme::U32(theme::HEX_DP_GOLD, 0.22f);
                    dl->AddRectFilledMultiColor(ImVec2(p0.x, ry), ImVec2(rm, ry + 1.0f), g0, g1, g1, g0);
                    dl->AddRectFilledMultiColor(ImVec2(rm, ry), ImVec2(p0.x + lw, ry + 1.0f), g1, g0, g0, g1);
                }
                // The chevron turns with the drop-down.
                ui::skin::FoldChevron(dl, ImVec2(p0.x + ax + S(17.0f), p0.y + rh * 0.5f), S(5.0f),
                                      theme::U32(theme::HEX_DP_GOLD_HI, 0.55f + 0.40f * ht),
                                      ui::skin::FoldT("##cdbs", open_now));
                const float tx = p0.x + ax + S(32.0f);
                char line1[256];
                std::snprintf(line1, sizeof(line1), "%s / %s", r.owner.c_str(), r.repo.c_str());
                dl->AddText(fb, fsz, ImVec2(tx, p0.y + S(8.0f)),
                            theme::U32(r.enabled ? theme::HEX_DP_INK : theme::HEX_DP_MUTED, 1.0f), line1);
                // Status: this repository's line from the last sync.
                char line2[256];
                const rs::SyncStats* st = nullptr;
                for (const auto& x : results) if (x.folder == r.folder) { st = &x; break; }
                ImU32 c2 = theme::U32(theme::HEX_DP_MUTED, 1.0f);
                if (!r.enabled)  { std::snprintf(line2, sizeof(line2), "branch %s  -  turned off (kept on this PC, not loaded)", r.branch.c_str());
                                   c2 = theme::U32(theme::HEX_DP_DIM, 1.0f); }
                else if (!r.auto_update) {
                    if (st && st->ok) std::snprintf(line2, sizeof(line2), "branch %s  -  auto-update off, %d files", r.branch.c_str(), st->checked);
                    else              std::snprintf(line2, sizeof(line2), "branch %s  -  auto-update off (not checked for new cards)", r.branch.c_str());
                }
                else if (busy)     std::snprintf(line2, sizeof(line2), "branch %s  -  syncing...", r.branch.c_str());
                else if (!st)      std::snprintf(line2, sizeof(line2), "branch %s  -  not synced yet", r.branch.c_str());
                else if (!st->ok) { std::snprintf(line2, sizeof(line2), "branch %s  -  failed: %s", r.branch.c_str(), st->error.c_str());
                                    c2 = theme::U32(theme::HEX_DP_DANGER, 1.0f); }
                else if (st->failed > 0) {
                    std::snprintf(line2, sizeof(line2), "branch %s  -  %d of %d files could not be downloaded (retried next sync)",
                                  r.branch.c_str(), st->failed, st->checked);
                    c2 = theme::U32(theme::HEX_DP_DANGER, 1.0f);
                }
                else               std::snprintf(line2, sizeof(line2), "branch %s  -  up to date, %d files (%d updated)",
                                                 r.branch.c_str(), st->checked, st->updated);
                ui::skin::FitTextOneLine(dl, fb, ssz, ImVec2(tx, p0.y + S(29.0f)), c2, line2,
                                         swX - S(14.0f) - (tx - p0.x));

                // ── Auto-update: the circle at the far left ──────────────────
                // On: a bright gold ring with a gold dot and a soft gold glow.
                // Off: a dim, hollow ring. Hover lifts it, a press sinks it,
                // and a switch pops the dot and throws a ring outward.
                {
                    const float cd = S(22.0f);
                    const ImVec2 cp(p0.x + (ax - cd) * 0.5f - S(2.0f), p0.y + (rh - cd) * 0.5f);
                    ImGui::SetCursorScreenPos(cp);
                    const bool cclick = ImGui::InvisibleButton("##autoupd", ImVec2(cd, cd));
                    const bool chot = ImGui::IsItemHovered();
                    const bool cdown = ImGui::IsItemActive();
                    const ImGuiID cid = ImGui::GetItemID();
                    if (chot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    const float ct = ui::skin::Anim(cid, chot);
                    const float on_t = ui::skin::Anim(ImGui::GetID("##autoupd_on"), r.auto_update);
                    ImGuiStorage* stg = ImGui::GetStateStorage();
                    const ImGuiID kid = ImGui::GetID("##autoupd_kick");
                    const float since = (float)(now - (double)stg->GetFloat(kid, -100.0f));
                    const ImVec2 c(cp.x + cd * 0.5f, cp.y + cd * 0.5f);
                    // Lift on hover, sink while held.
                    const float sc = cdown ? 0.90f : (1.0f + 0.08f * ct);
                    const float rr = (cd * 0.5f - S(1.5f)) * sc;
                    // Glow behind it while on.
                    if (on_t > 0.01f) {
                        for (int g = 3; g >= 1; --g)
                            dl->AddCircleFilled(c, rr + S(2.2f) * (float)g,
                                                theme::U32(theme::HEX_DP_GOLD_HI, 0.07f * on_t), 28);
                    }
                    // Body: dark when off, a warm crimson when on; brighter on hover.
                    dl->AddCircleFilled(c, rr, theme::U32(theme::HEX_BLACK, 0.45f), 28);
                    if (on_t > 0.01f)
                        dl->AddCircleFilled(c, rr, theme::U32(theme::HEX_DP_RED_T, 0.45f * on_t), 28);
                    if (ct > 0.0f)
                        dl->AddCircleFilled(c, rr, theme::U32(theme::HEX_DP_RED_T, 0.35f * ct), 28);
                    // Ring: dim muted gold when off, bright and heavier when on.
                    const ImU32 ring = ui::skin::LerpCol(theme::U32(theme::HEX_DP_DIM, 0.85f + 0.15f * ct),
                                                         theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), std::max(on_t, ct * 0.5f));
                    dl->AddCircle(c, rr, ring, 28, S(1.2f) + S(0.8f) * on_t);
                    // The dot: pops past full size when switched on.
                    if (on_t > 0.01f) {
                        float pop = 1.0f;
                        if (since < 0.35f && r.auto_update) pop = 1.0f + 0.45f * std::sin(since / 0.35f * 3.14159265f);
                        dl->AddCircleFilled(c, rr * 0.50f * on_t * pop, theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), 20);
                    }
                    // The switch's ripple.
                    if (since < 0.45f) {
                        const float u = since / 0.45f, k = 1.0f - u;
                        dl->AddCircle(c, rr + S(14.0f) * u,
                                      theme::U32(r.auto_update ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_DIM, 0.85f * k * k),
                                      28, S(1.0f) + S(1.5f) * k);
                    }
                    if (chot) {
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(r.auto_update ? "Auto-Update On" : "Auto-Update Off");
                        ImGui::EndTooltip();
                    }
                    if (cclick) {
                        const bool nv = !r.auto_update;
                        rs::SetRepoAutoUpdate(r.folder, nv);
                        stg->SetFloat(kid, (float)now);
                        g_repo_msg = nv
                            ? r.owner + "/" + r.repo + ": auto-update on. It is checked for new cards on each sync."
                            : r.owner + "/" + r.repo + ": auto-update off. It keeps the cards it has and is not updated.";
                        g_repo_msg_bad = false;
                        if (nv && r.enabled && !busy) rs::StartSyncAll();   // catch up now
                    }
                }

                // ── On / off ──────────────────────────────────────────────────
                {
                    bool v = r.enabled;
                    ImGui::SetCursorScreenPos(ImVec2(p0.x + swX, p0.y + (rh - swH) * 0.5f));
                    if (lock) ImGui::BeginDisabled();
                    if (ui::skin::Switch("onoff", &v) && !lock) {
                        rs::SetRepoEnabled(r.folder, v);
                        g_repo_msg = v
                            ? r.owner + "/" + r.repo + " turned on. Its cards are being loaded."
                            : r.owner + "/" + r.repo + " turned off. Its cards are unloaded; the files stay on this PC.";
                        g_repo_msg_bad = false;
                        if (v) rs::StartSyncAll();   // catch up on what it missed while off
                    }
                    if (lock) ImGui::EndDisabled();
                }

                // ── Delete: an X, which asks first ───────────────────────────
                {
                    const ImVec2 xp(p0.x + lw - xb - S(4.0f), p0.y + (rh - xb) * 0.5f);
                    ImGui::SetCursorScreenPos(xp);
                    if (lock) ImGui::BeginDisabled();
                    const bool xclick = ImGui::InvisibleButton("##del", ImVec2(xb, xb));
                    const bool xhot = ImGui::IsItemHovered();
                    if (xhot && !lock) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    const float xt = ui::skin::Anim(ImGui::GetItemID(), xhot && !lock);
                    if (lock) ImGui::EndDisabled();
                    const float ga = lock ? 0.45f : 1.0f;
                    const ImVec2 c(xp.x + xb * 0.5f, xp.y + xb * 0.5f);
                    const float rr = xb * 0.5f - S(1.0f);
                    if (xt > 0.0f)
                        dl->AddCircleFilled(c, rr, theme::U32(theme::HEX_DP_RED_T, 0.85f * xt * ga), 24);
                    dl->AddCircle(c, rr, theme::U32(theme::HEX_DP_GOLD, (0.30f + 0.55f * xt) * ga), 24, S(1.0f));
                    const float k = xb * 0.17f;
                    const ImU32 xc = ui::skin::LerpCol(theme::U32(theme::HEX_DP_MUTED, 0.95f * ga),
                                                       theme::U32(theme::HEX_DP_GOLD_HI, ga), xt);
                    dl->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), xc, S(1.7f));
                    dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), xc, S(1.7f));
                    if (xclick && !lock) {
                        g_repo_remove   = r.folder;
                        g_repo_del_open = true;
                    }
                }
                ImGui::SetCursorScreenPos(p0);
                ImGui::Dummy(ImVec2(lw, rh));   // the row claims its space

                // ── Its card databases, staired under it ─────────────────────
                // Every .cdb in the repository, each with its own switch. They can
                // be switched off, never deleted: the files belong to the
                // repository and come back on the next sync anyway.
                auto& cc = g_repo_cdbs[r.folder];
                if (open_now && (cc.at < 0.0 || now - cc.at > 2.0)) {
                    cc.files = rs::RepoCdbFiles(r.folder);
                    cc.at = now;
                }
                const float cdh = S(34.0f);
                const int   nrows = std::max(1, (int)cc.files.size());
                const float fold_h = S(4.0f) + cdh * (float)nrows + S(6.0f);
                if (ui::skin::FoldBegin("##cdbs", open_now, false, fold_h)) {
                    ImDrawList* fdl = ImGui::GetWindowDrawList();
                    const ImVec2 q0 = ImGui::GetCursorScreenPos();
                    const float thread_x = std::floor(q0.x + ax + S(17.0f)) + 0.5f;
                    const float y0 = q0.y + S(4.0f);
                    // The stair's rail: a gold thread down from the chevron to
                    // the last database, with an elbow out to each one.
                    if (!cc.files.empty()) {
                        const float last_mid = y0 + cdh * ((float)cc.files.size() - 0.5f);
                        fdl->AddLine(ImVec2(thread_x, q0.y - S(2.0f)), ImVec2(thread_x, last_mid),
                                     theme::U32(theme::HEX_DP_GOLD, 0.35f), S(1.0f));
                    }
                    if (cc.files.empty()) {
                        fdl->AddText(fb, ssz, ImVec2(q0.x + ax + S(32.0f), y0 + (cdh - ssz) * 0.5f),
                                     theme::U32(theme::HEX_DP_DIM, 1.0f),
                                     r.enabled ? "No card databases downloaded yet."
                                               : "No card databases on this PC.");
                    }
                    for (size_t j = 0; j < cc.files.size(); ++j) {
                        const std::string& rel = cc.files[j];
                        ImGui::PushID((int)j);
                        const float ry = y0 + cdh * (float)j;
                        const float mid = std::floor(ry + cdh * 0.5f) + 0.5f;
                        const bool on = rs::CdbEnabled(r.folder, rel);
                        const bool live = on && r.enabled;
                        // Elbow from the rail, ending in a small diamond that is
                        // lit while the database is loaded.
                        const float ex = q0.x + ax + S(30.0f);
                        fdl->AddLine(ImVec2(thread_x, mid), ImVec2(ex - S(4.0f), mid),
                                     theme::U32(theme::HEX_DP_GOLD, 0.35f), S(1.0f));
                        {
                            const float d = S(3.2f);
                            const ImU32 dc = live ? theme::U32(theme::HEX_DP_GOLD_HI, 0.95f)
                                                  : theme::U32(theme::HEX_DP_DIM, 0.8f);
                            fdl->AddQuadFilled(ImVec2(ex, mid - d), ImVec2(ex + d, mid),
                                               ImVec2(ex, mid + d), ImVec2(ex - d, mid), dc);
                        }
                        // File name; a sub-folder path, when there is one, dimmer
                        // in front of it.
                        const size_t sl = rel.find_last_of('/');
                        const std::string dir  = (sl == std::string::npos) ? std::string() : rel.substr(0, sl + 1);
                        const std::string file = (sl == std::string::npos) ? rel : rel.substr(sl + 1);
                        float nx = ex + S(12.0f);
                        const float ny = ry + (cdh - ssz) * 0.5f;
                        const float name_room = swX - S(12.0f) - (nx - q0.x);
                        if (!dir.empty()) {
                            const float dw = std::min(fb->CalcTextSizeA(ssz, FLT_MAX, 0.0f, dir.c_str()).x,
                                                      name_room * 0.5f);
                            ui::skin::FitTextOneLine(fdl, fb, ssz, ImVec2(nx, ny),
                                                     theme::U32(theme::HEX_DP_DIM, 1.0f), dir.c_str(), dw);
                            nx += dw;
                        }
                        ui::skin::FitTextOneLine(fdl, fb, ssz, ImVec2(nx, ny),
                                                 theme::U32(live ? theme::HEX_DP_INK : theme::HEX_DP_MUTED,
                                                            live ? 0.92f : 0.85f),
                                                 file.c_str(), swX - S(12.0f) - (nx - q0.x));
                        // Its switch, in the same column as the repository's.
                        // Off with the repository: the database can still be
                        // set, it just has no effect until the repository is on.
                        bool v = on;
                        ImGui::SetCursorScreenPos(ImVec2(q0.x + swX, ry + (cdh - swH) * 0.5f));
                        if (lock) ImGui::BeginDisabled();
                        if (ui::skin::Switch("cdb", &v) && !lock) {
                            rs::SetCdbEnabled(r.folder, rel, v);
                            g_repo_msg = v ? file + " turned on. Its cards are being loaded."
                                           : file + " turned off. Its cards are unloaded.";
                            if (!r.enabled) g_repo_msg += " (The repository itself is off.)";
                            g_repo_msg_bad = false;
                        }
                        if (lock) ImGui::EndDisabled();
                        ImGui::PopID();
                    }
                    ImGui::SetCursorScreenPos(q0);
                    ImGui::Dummy(ImVec2(lw, fold_h));
                    ui::skin::FoldEnd();
                }
                ImGui::Dummy(ImVec2(lw, S(6.0f)));   // gap to the next repository
                ImGui::PopID();
            }
            ImGui::PopStyleVar();
            ImGui::EndChild();
            ImGui::PopStyleColor();

            // ── Delete Repository? ───────────────────────────────────────────
            // Its own dialog, stacked on this one. Delete takes the repository
            // out of the list AND its downloaded files off this PC.
            {
                float dbw = 0.0f;
                if (ui::skin::DpModalBegin("##repo_del", g_repo_del_open, S(460.0f), sw, sh, &dbw)) {
                    std::string label = g_repo_remove;
                    for (const auto& r : repos)
                        if (r.folder == g_repo_remove) { label = r.owner + " / " + r.repo; break; }
                    ui::skin::DpSectionHead(dbw, "DELETE REPOSITORY");
                    ui::skin::DpRule(dbw);
                    ImGui::PushFont(nullptr, theme::FS(S(19.0f)));
                    ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_GOLD_HI, 1.0f));
                    ImGui::TextUnformatted("Delete the Repository?");
                    ImGui::PopStyleColor();
                    ImGui::PopFont();
                    ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_INK, 1.0f));
                    ImGui::TextUnformatted(label.c_str());
                    ImGui::PopStyleColor();
                    ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_MUTED, 1.0f));
                    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + dbw);
                    ImGui::TextUnformatted("It is removed from the list, and its downloaded cards, scripts and "
                                           "pictures are deleted from this PC. Decks that use its cards will "
                                           "not be able to duel until it is added again.");
                    ImGui::PopTextWrapPos();
                    ImGui::PopStyleColor();
                    ImGui::Dummy(ImVec2(dbw, S(2.0f)));
                    const int choice = ui::skin::DpModalFoot(dbw, "Cancel", "Delete");
                    if (choice == 1) {
                        if (rs::IsBusy() || engine::DuelActive() || card_db::AsyncBusy()) {
                            g_repo_msg = "Could not delete it right now - try again when nothing is syncing.";
                            g_repo_msg_bad = true;
                        } else if (rs::RemoveRepo(g_repo_remove, /*delete_files=*/true)) {
                            g_repo_msg = "Deleted " + label + ".";
                            g_repo_msg_bad = false;
                            g_repo_expanded.erase(std::remove(g_repo_expanded.begin(), g_repo_expanded.end(),
                                                              g_repo_remove), g_repo_expanded.end());
                            g_repo_cdbs.erase(g_repo_remove);
                        }
                        ui::skin::DpModalClose(g_repo_del_open);
                    } else if (choice == -1) {
                        ui::skin::DpModalClose(g_repo_del_open);
                    }
                    ui::skin::DpModalEnd();
                }
                if (!g_repo_del_open) g_repo_remove.clear();   // also covers Escape
            }

            // ── Why the switches are dimmed, when they are ───────────────────
            // A fixed-height line under the list (empty while nothing locks it,
            // so the window never jumps). The hover hints that used to explain
            // the lock are gone, and a dimmed switch with no reason reads as a
            // broken one. Each toggle reloads the card list for a moment, so
            // this line is mostly seen right after a flip.
            {
                const float lh = S(20.0f);
                const ImVec2 lp = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(rbw, lh));
                if (lock && !repos.empty()) {
                    const char* why = engine::DuelActive() ? "Locked while a duel is running: its cards are in use."
                                    : busy                 ? "Locked while repositories sync..."
                                                           : "Locked while the card list reloads...";
                    const float tsz = S(12.5f);
                    ImGui::GetWindowDrawList()->AddText(fb, tsz, ImVec2(lp.x + S(2.0f), lp.y + (lh - tsz) * 0.5f),
                                                        theme::U32(theme::HEX_DP_MUTED, 0.9f), why);
                }
            }
            ui::skin::DpModalLabel(rbw, "ADD A REPOSITORY");
            const float addw = S(110.0f);
            const bool entered = ui::skin::DpTextField("##repo_add", g_repo_input, sizeof(g_repo_input),
                                                       rbw - addw - S(8.0f), ui::skin::DpFieldH(),
                                                       ImGuiInputTextFlags_EnterReturnsTrue,
                                                       "github.com/owner/repo  or  owner/repo");
            ImGui::SameLine(0.0f, S(8.0f));
            if (busy) ImGui::BeginDisabled();
            const bool add = ui::skin::DpButton("repo_add_btn", "Add", addw, ui::skin::DpFieldH(), true);
            if (busy) ImGui::EndDisabled();
            if ((add || entered) && !busy) {
                rs::RepoConfig rc; std::string err;
                if (rs::ParseRepoInput(g_repo_input, rc, &err) && rs::AddRepoToConfig(rc)) {
                    g_repo_msg = "Added " + rc.owner + "/" + rc.repo + " - downloading its cards now.";
                    g_repo_msg_bad = false;
                    g_repo_input[0] = '\0';
                    rs::StartSyncAll();
                } else {
                    g_repo_msg = err.empty() ? std::string("That repository could not be added.") : err;
                    g_repo_msg_bad = true;
                }
            }
            if (!g_repo_msg.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(g_repo_msg_bad ? theme::HEX_DP_DANGER
                                                                               : theme::HEX_DP_MUTED, 1.0f));
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + rbw);
                ImGui::TextUnformatted(g_repo_msg.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }

            // ── Footer: sync now / close ─────────────────────────────────────
            ImGui::Dummy(ImVec2(rbw, S(6.0f)));
            const float fbw = S(140.0f), fbh = S(34.0f);
            if (busy || repos.empty()) ImGui::BeginDisabled();
            if (ui::skin::DpButton("repo_sync", busy ? "Syncing..." : "Sync Now", fbw, fbh, false) &&
                !busy && !repos.empty()) {
                rs::StartSyncAll();
                g_repo_msg = "Checking every repository for new or changed cards...";
                g_repo_msg_bad = false;
            }
            if (busy || repos.empty()) ImGui::EndDisabled();
            ImGui::SameLine(rbw - fbw + ImGui::GetStyle().WindowPadding.x);
            if (ui::skin::DpButton("repo_close", "Close", fbw, fbh, true))
                ui::skin::DpModalClose(g_show_repos);
            ui::skin::DpModalEnd();
        }
    }


    // ═══════════════════════════════════════════════════════════════════════
    //  Footer — Reset bottom-left, Close bottom-right
    // ═══════════════════════════════════════════════════════════════════════
    // Outside the scroll, so both are always reachable and neither moves. Reset
    // is still two clicks: it discards every preference, there is no undo, and it
    // now sits permanently under the player's cursor rather than at the end of a
    // page they had to deliberately scroll to.
    {
        ImDrawList* fdl = ImGui::GetWindowDrawList();
        const ImVec2 fp = ImGui::GetCursorScreenPos();
        const float  fw = ImGui::GetContentRegionAvail().x;
        fdl->AddLine(ImVec2(fp.x - S(6.0f), fp.y), ImVec2(fp.x + fw + S(6.0f), fp.y),
                     theme::U32(theme::HEX_DP_GOLD, 0.25f), S(1.0f));

        const float bh = S(34.0f);
        const float by = fp.y + S(12.0f);
        const float gap = S(10.0f);

        // Both buttons were FIXED widths — S(190) and S(120) — which is fine in
        // a window and is exactly why they sat on top of each other in the
        // docked column: two constants adding up to more than the row had, with
        // no one to notice. Sized from what is actually there instead, so the
        // pair can shrink but can never overlap.
        float cw = S(112.0f);
        if (cw > fw * 0.46f) cw = fw * 0.46f;
        float rw = fw - cw - gap;
        if (rw > S(190.0f)) rw = S(190.0f);
        if (rw < S(60.0f))  rw = S(60.0f);

        // ── CLOSE, right ─────────────────────────────────────────────────────
        //
        // The mockup's footer is CANCEL + APPLY. This panel has neither, and the
        // reason is not laziness: every control above writes its preference the
        // instant it is touched, which is what lets you HEAR a volume change and
        // SEE a background change while the panel is still open. An APPLY over
        // that would do nothing and a CANCEL would revert nothing — two buttons
        // lying about what they do. One honest button instead.
        ImGui::SetCursorScreenPos(ImVec2(fp.x + fw - cw, by));
        if (ui::skin::DpButton("set_close", "Close", cw, bh, true)) g_open = false;

        // ── RESET TO DEFAULTS, left ──────────────────────────────────────────
        // Two clicks, because it discards every preference and there is no undo.
        // Red-ghost rather than a red plate: it is the most destructive control
        // in the game and it should not be the brightest thing in the footer.
        ImGui::SetCursorScreenPos(ImVec2(fp.x, by));
        if (!g_reset_armed) {
            const ImVec2 a(fp.x, by), b(a.x + rw, a.y + bh);
            ImGui::InvisibleButton("##rst0", ImVec2(rw, bh));
            const bool hot = ImGui::IsItemHovered();
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) g_reset_armed = true;
            if (hot) fdl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_DANGER, 0.12f), S(3.0f));
            fdl->AddRect(a, b, theme::U32(theme::HEX_DP_DANGER, hot ? 1.0f : 0.45f),
                         S(3.0f), 0, S(1.0f));
            ImFont* fh2 = fonts::Label ? fonts::Label : ImGui::GetFont();
            const float tsz2 = S(13.0f);
            // The short caption when the long one will not fit, rather than a
            // long one squeezed until it clips. Measured, not guessed.
            char up[40];
            ui::skin::UpperCaption("Reset to Defaults", up, sizeof(up));
            float tw2 = ui::skin::TrackedTextWidth(fh2, tsz2, up, S(2.6f));
            if (tw2 > rw - S(16.0f)) {
                ui::skin::UpperCaption("Reset", up, sizeof(up));
                tw2 = ui::skin::TrackedTextWidth(fh2, tsz2, up, S(2.6f));
            }
            ui::skin::TrackedText(fdl, fh2, tsz2,
                                  ImVec2(a.x + (rw - tw2) * 0.5f, a.y + (bh - tsz2) * 0.5f),
                                  theme::U32(theme::HEX_DP_DANGER, 1.0f), up, S(2.6f));
        } else {
            // The armed pair splits the row rather than using two constants.
            const float aw = (fw - gap) * 0.55f;
            if (ui::skin::DpButton("rst1", "Confirm Reset", aw, bh, true)) {
                gfx::Select(0);
                SetVsyncEnabled(true);
                SetPacing(Pacing::Balanced);
                SetFpsCap(144);
                SetMenuFpsCap(144);
                SetUiScale(UiScale::P100);
                SetPreviewText(PreviewText::Medium);
                SetDuelView(DuelView::Perspective3D);
                SetAttackAnimation(AttackAnimation::Swing);
                SetCardSpeed(1);
                SetMdHandsEnabled(true);
                SetCloseupArtsEnabled(true);
                SetTurnGlowEnabled(true);
                SetTurnGlowStrength(100);
                SetFaceDownShown(true);
                SetHideIpEnabled(false);
                SetAllCardAnims(true);
                SetFieldArtMineOnly(false);
                SetFieldArtStrength(100);
                SetLogPicturesShown(false);
                SetEffectSpotlightAutoFocusDisabled(false);
                SetCardBack(CardBack::Red);
                SetCardBand(CardBand::Auto);
                SetCardEdges(CardEdges::Stock);
                SetBackgroundMode(BackgroundMode::Video);
                g_reset_armed = false;
            }
            ImGui::SetCursorScreenPos(ImVec2(fp.x + aw + gap, by));
            if (ui::skin::DpButton("rst2", "Keep Mine", fw - aw - gap, bh, false))
                g_reset_armed = false;
        }

        ImGui::SetCursorScreenPos(fp);
        ImGui::Dummy(ImVec2(fw, bh + S(20.0f)));
    }

    // ── Resize grip ──────────────────────────────────────────────────────────
    // Drawn in the window's own bottom-right corner rather than in the footer's
    // layout flow, so it cannot push anything around, and sized at 0.9x the font
    // rather than ImGui's 1.35x so it sits inside the corner instead of reaching
    // across the Close button beside it.
    if (g_detached) {
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        const float  gs = ImGui::GetFontSize() * 0.9f;
        const ImVec2 gp(wp.x + ws.x - gs - S(1.0f), wp.y + ws.y - gs - S(1.0f));

        ImGui::SetCursorScreenPos(gp);
        ImGui::InvisibleButton("##settings_resize", ImVec2(gs, gs));
        const bool grip_hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f))
            g_size_accum = io.MouseDelta;
        if (grip_hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);

        ImDrawList* gdl = ImGui::GetWindowDrawList();
        const ImU32 gc = theme::U32(theme::HEX_GOLD, grip_hot ? 0.85f : 0.40f);
        // Three hairlines rather than a filled wedge: the same corner mark the
        // rest of this interface uses, and it does not read as a button.
        for (int i = 1; i <= 3; ++i) {
            const float o = gs * (float)i / 4.0f;
            gdl->AddLine(ImVec2(gp.x + gs, gp.y + gs - o),
                         ImVec2(gp.x + gs - o, gp.y + gs), gc, 1.0f);
        }
    }

    // Cache the live panel rect for PointerInPanel().
    //
    // Docked, the tab and the panel are one contiguous shape and the union of the
    // two is the honest answer. DETACHED they are not: the window can be in the
    // middle of the board with the tab still up in the corner, and unioning them
    // would claim the entire rectangle between — a dead zone across the field
    // where clicks stop reaching the duel. So the detached case reports the
    // window alone, and the tab is added separately.
    ImVec2 wpos = ImGui::GetWindowPos();
    ImVec2 wsz  = ImGui::GetWindowSize();
    g_last_win_pos  = wpos;     // what the next frame's drag is measured from
    g_last_win_size = wsz;      // ...and the next frame's resize
    if (g_detached) {
        // The PANEL only. The tab is tested live inside PointerInPanel from its
        // own fixed geometry — folding it in here produced a rect that depended
        // on where the pointer happened to be on the frame the cache was written,
        // so moving from the tab into the panel and clicking on the next frame
        // asked about the TAB's four pixels and let the click through to the
        // duel field underneath the panel.
        g_rect_min = wpos;
        g_rect_max = ImVec2(wpos.x + wsz.x, wpos.y + wsz.y);
    } else {
        g_rect_min = ImVec2(std::min(tmin.x, wpos.x), tmin.y);
        g_rect_max = ImVec2(std::max(tmax.x, wpos.x + wsz.x),
                            std::max(tmax.y, wpos.y + wsz.y));
    }
    g_rect_valid = true;

    ImGui::PopFont();
    ImGui::End();
    ImGui::PopStyleVar(8);
    ImGui::PopStyleColor(19);
    theme::g_ui_scale = scale_saved;   // the density never leaves this panel
}

} // namespace kaidan::settings
