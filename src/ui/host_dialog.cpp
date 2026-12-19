// ─────────────────────────────────────────────────────────────────────────────
// host_dialog.cpp  —  see ui/host_dialog.hpp for why this is one file and not
// two copies.
//
// Lifted from ScreenLAN::RenderHostSettingsPopup, which is where this form was
// born and where it had been the only copy. It is now the whole of DUEL SETTINGS
// and the whole of Multiplayer's CREATE ROOM: the two differ by a title string,
// an accept-button caption, the SERVER REGION row (multiplayer only — a LAN has
// no region) and whether the port is locked. Nothing else about them is allowed
// to diverge, and Config is the list of what may.
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/host_dialog.hpp"
#include "ui/theme.hpp"
#include "ui/skin.hpp"
#include "ui/fonts.hpp"
#include "ui/fit.hpp"
#include "prefs.hpp"

#include <cstring>
#include <fstream>
#include <string>

namespace kaidan::ui::host_dialog {

using theme::S;

namespace {

// The one list of regions in the game. The Multiplayer browser's SERVER REGION
// filter reads the same array through Regions(), so a region can never exist in
// the filter and not in the dialog, or be spelled differently in the two.
const char* const kRegions[] = {
    "US East", "US West", "Europe", "Asia", "South America",
};
constexpr int kRegionCount = (int)(sizeof(kRegions) / sizeof(kRegions[0]));

int Clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

} // namespace

namespace {
// One "key=value" line out of a config file, or "" if it is not there. Small
// enough to write twice over, but the migration below needs it against two
// different files and a second copy is a second place for the parsing to drift.
std::string ReadKey(const std::string& path, const char* key) {
    std::ifstream f(path);
    if (!f.is_open()) return {};
    const size_t klen = std::strlen(key);
    std::string line;
    while (std::getline(f, line)) {
        if (line.size() > klen && line.compare(0, klen, key) == 0 && line[klen] == '=') {
            std::string v = line.substr(klen + 1);
            while (!v.empty() && (v.back() == '\r' || v.back() == '\n')) v.pop_back();
            return v;
        }
    }
    return {};
}
std::string g_nick;
bool        g_nick_loaded = false;

// The relay this build ships pointed at, read from configs/relay.cfg
// ("server=host:port"). It is not written into the source: the source is
// public, and an address sitting in it is one any scraper of public code can
// find and hammer. The installer ships the file; git never sees it (configs/ is
// ignored). With no file, online play has no default and says so on connect.
// A hostname would be better than an IP, and the file accepts one.
std::string DefaultServerStr() {
    static std::string s;
    static bool loaded = false;
    if (!loaded) { loaded = true; s = ReadKey(prefs::ConfigPath("relay.cfg"), "server"); }
    return s;
}
std::string g_srv;
bool        g_srv_loaded = false;

// Both settings live in one file, so either write has to carry the other or it
// would erase it. Cheap: two short lines, written only when something changed.
void WritePlayerCfg();
} // namespace

namespace {
void WritePlayerCfg() {
    std::ofstream f(prefs::ConfigPath("player.cfg"), std::ios::out | std::ios::trunc);
    if (!f.is_open()) return;
    if (!g_nick.empty()) f << "nickname=" << g_nick << "\n";
    if (!g_srv.empty())  f << "server="   << g_srv  << "\n";
}
} // namespace

const char* SavedNickname() {
    if (!g_nick_loaded) {
        g_nick_loaded = true;
        g_nick = ReadKey(prefs::ConfigPath("player.cfg"), "nickname");
        // Migration. Before this file existed the nickname lived in lan.cfg, and
        // a player who has been using LAN already has one there. Falling back to
        // it means the name they set carries into Multiplayer the FIRST time they
        // open it, rather than the shared store starting empty and greeting them
        // as "Player" until they happen to save from the LAN screen again.
        if (g_nick.empty()) g_nick = ReadKey(prefs::ConfigPath("lan.cfg"), "nickname");
    }
    return g_nick.c_str();
}

void SaveNickname(const char* name) {
    if (!name || !*name) return;
    g_nick_loaded = true;
    if (g_nick == name) return;            // nothing changed; don't touch the disk
    g_nick = name;
    WritePlayerCfg();
}

// ── The server address ───────────────────────────────────────────────────────
const char* ServerAddress() {
    if (!g_srv_loaded) {
        g_srv_loaded = true;
        g_srv = ReadKey(prefs::ConfigPath("player.cfg"), "server");
        if (g_srv.empty()) g_srv = DefaultServerStr();
    }
    return g_srv.c_str();
}

void SaveServerAddress(const char* addr) {
    ServerAddress();                       // make sure the file has been read first
    std::string v = (addr && *addr) ? addr : DefaultServerStr();
    // One token, no whitespace: this goes into a config line and then into a
    // socket call, and a stray space in either is a failure with no message.
    std::string clean;
    for (char c : v) if ((unsigned char)c > 0x20 && c != 0x7f) clean.push_back(c);
    if (clean.empty()) clean = DefaultServerStr();
    if (g_srv == clean) return;
    g_srv = clean;
    WritePlayerCfg();
}

void ServerHostPort(std::string& host_out, uint16_t& port_out) {
    const std::string a = ServerAddress();
    port_out = kDefaultServerPort;
    // Last colon, not the first: this has to keep working the day the address is
    // an IPv6 literal or a hostname with a colon in a path-like suffix.
    const size_t c = a.rfind(':');
    if (c == std::string::npos) { host_out = a; return; }
    host_out = a.substr(0, c);
    const long p = std::strtol(a.c_str() + c + 1, nullptr, 10);
    if (p > 0 && p <= 65535) port_out = (uint16_t)p;
    if (host_out.empty()) host_out = DefaultServerStr();
}

Box DialogBox(float sh, float chrome_h) {
    const float m = S(22.0f);
    float h = sh - chrome_h - m * 2.0f;
    if (h > S(920.0f)) h = S(920.0f);
    if (h < S(200.0f)) h = S(200.0f);   // absurdly small window: clamp, don't vanish
    Box b;
    b.h = h;
    b.y = chrome_h + (sh - chrome_h - h) * 0.5f;
    return b;
}

const char* const* Regions()    { return kRegions; }
int                RegionCount(){ return kRegionCount; }

const char* RegionName(int idx) {
    if (idx < 0) idx = 0;
    if (idx >= kRegionCount) idx = kRegionCount - 1;
    return kRegions[idx];
}

// ═════════════════════════════════════════════════════════════════════════════
//  THE FORM  —  rebuilt from the design mockup (round 185)
// ═════════════════════════════════════════════════════════════════════════════
//
// Two columns instead of one tall stack. That is the whole reason the old
// version fought for room: thirteen rows of label + field down a 500-wide
// column is a shape that only gets taller, so every request for bigger type was
// answered by a taller dialog until it hit the ceiling and the fit solver took
// the type back. The mockup is 1000 wide and roughly 770 tall, and the same
// thirteen rows sit in it with air around them.
//
// EVERY number below is in mockup pixels passed through theme::S(). That is not
// a coincidence: fonts::Body is loaded at 18 * UI_SCALE, so S(18) IS its native
// size and S(1) IS one mockup pixel at the 1440p reference. The mockup can be
// transcribed literally.
//
// No new art. Every plate, well, chevron, switch and rule here is drawn from
// ImDrawList — which is what Aimer meant by script-dependent rather than
// asset-dependent.
namespace {

// Mockup metrics, named once.
constexpr float kDlgW    = 1000.0f;   // dialog width
constexpr float kPadX    =   30.0f;   // dialog side padding
constexpr float kColPadX =   30.0f;   // column side padding
constexpr float kColPadY =   26.0f;
constexpr float kFieldH  =   34.0f;   // every input, combo and segment.
                                      // == skin::DpFieldH() (round 210); a
                                      // constexpr because it feeds S() sums
                                      // at namespace scope below.
constexpr float kGap     =   22.0f;   // between field groups
constexpr float kLblGap  =    7.0f;   // label -> its control

ImU32 Gold(float a)   { return theme::U32(theme::HEX_DP_GOLD,    a); }
ImU32 GoldHi(float a) { return theme::U32(theme::HEX_DP_GOLD_HI, a); }
ImU32 Ink(float a)    { return theme::U32(theme::HEX_DP_INK,     a); }
ImU32 Muted(float a)  { return theme::U32(theme::HEX_DP_MUTED,   a); }

ImFont* FBody()  { return fonts::Body    ? fonts::Body    : ImGui::GetFont(); }
ImFont* FHead()  { return fonts::Label   ? fonts::Label   : ImGui::GetFont(); }

// ── Type ─────────────────────────────────────────────────────────────────────


// The mockup's field caption: small, tracked, warm grey, above its control.
void FieldLabel(const char* text) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float sz = S(13.0f);
    char up[64]; ui::skin::UpperCaption(text, up, sizeof(up));
    ui::skin::TrackedText(dl, FBody(), sz, ImGui::GetCursorScreenPos(),
                          Muted(1.0f), up, S(2.1f));
    ImGui::Dummy(ImVec2(1.0f, sz + S(kLblGap)));
}


// ── Controls ─────────────────────────────────────────────────────────────────

// Two-way segmented control: one well, a red gradient under the chosen half.
bool Seg2(const char* id, const char* a_lbl, const char* b_lbl, int* v, float w) {
    if (!v) return false;
    const float h = S(kFieldH);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + w, p.y + h);
    const float half = w * 0.5f;

    bool changed = false;
    ImGui::PushID(id);
    auto seg = [&](const char* sid, float x0, int val, const char* label, bool left) {
        ImGui::SetCursorScreenPos(ImVec2(x0, p.y));
        ImGui::InvisibleButton(sid, ImVec2(half, h));
        const bool hot = ImGui::IsItemHovered();
        if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && *v != val) {
            *v = val; changed = true;
        }
        const float t   = ui::skin::Anim(ImGui::GetItemID(), hot);
        const bool  on  = (*v == val);
        // INSET by the border, and rounded only on the outside.
        //
        // The fill used to run corner to corner of the well, so its square
        // corners sat on top of the well's rounded ones and its edge sat on the
        // 1px gold border — the active half looked like it had burst out of its
        // box. Inside the border, with the outer pair of corners following the
        // well's radius and the inner pair square where the two halves meet.
        const float in = S(1.0f);
        const ImVec2 sa(x0 + (left ? in : 0.0f), p.y + in);
        const ImVec2 sb(x0 + half - (left ? 0.0f : in), q.y - in);
        const ImDrawFlags cf = left ? ImDrawFlags_RoundCornersLeft
                                    : ImDrawFlags_RoundCornersRight;
        if (on) {
            // GradientRect rounds every corner, so the plate is drawn here to
            // take the corner flags.
            dl->AddRectFilled(sa, sb, theme::U32(theme::HEX_DP_RED_T, 1.0f), S(2.0f), cf);
            dl->AddRectFilledMultiColor(ImVec2(sa.x, sa.y + S(2.0f)),
                                        ImVec2(sb.x, sb.y - S(2.0f)),
                                        theme::U32(theme::HEX_DP_RED_T, 1.0f),
                                        theme::U32(theme::HEX_DP_RED_T, 1.0f),
                                        theme::U32(theme::HEX_DP_RED_B, 1.0f),
                                        theme::U32(theme::HEX_DP_RED_B, 1.0f));
            dl->AddRectFilled(ImVec2(sa.x, sb.y - S(4.0f)), sb,
                              theme::U32(theme::HEX_DP_RED_B, 1.0f), S(2.0f), cf);
            dl->AddLine(ImVec2(sa.x + S(3.0f), sa.y + S(1.0f)),
                        ImVec2(sb.x - S(3.0f), sa.y + S(1.0f)),
                        IM_COL32(255, 255, 255, 46), S(1.0f));
        } else if (t > 0.0f) {
            dl->AddRectFilled(sa, sb, Gold(0.07f * t), S(2.0f), cf);
        }
        const float tsz = S(15.0f);
        char up[48]; ui::skin::UpperCaption(label, up, sizeof(up));
        const float tw = ui::skin::TrackedTextWidth(FBody(), tsz, up, S(1.6f));
        ui::skin::TrackedText(dl, FBody(), tsz,
                              ImVec2(x0 + (half - tw) * 0.5f, p.y + (h - tsz) * 0.5f),
                              on ? Ink(1.0f) : ui::skin::LerpCol(Muted(1.0f), GoldHi(1.0f), t),
                              up, S(1.6f));
    };

    // Well and border first: the halves paint inside it.
    dl->AddRectFilled(p, q, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(3.0f));
    seg("##a", p.x,        0, a_lbl, true);
    seg("##b", p.x + half, 1, b_lbl, false);
    dl->AddRect(p, q, Gold(0.25f), S(3.0f), 0, S(1.0f));

    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h));
    ImGui::PopID();
    return changed;
}

// One deck-validation row: title, explanation, switch, hairline.
bool ToggleRow(const char* id, const char* title, const char* desc, bool* v,
               float w, bool last) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rowh = S(62.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();

    const float sw_w = ui::skin::SwitchWidth(), sw_h = ui::skin::SwitchHeight();
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - sw_w, p.y + (rowh - sw_h) * 0.5f));
    const bool changed = ui::skin::Switch(id, v);

    const float tsz = S(16.0f), dsz = S(13.0f);
    ui::skin::TrackedText(dl, FBody(), tsz,
                          ImVec2(p.x, p.y + rowh * 0.5f - tsz - S(2.0f)),
                          Ink(1.0f), title, S(0.6f));
    ui::skin::FitTextOneLine(dl, FBody(), dsz,
                             ImVec2(p.x, p.y + rowh * 0.5f + S(4.0f)),
                             Muted(1.0f), desc, w - sw_w - S(16.0f));
    if (!last)
        dl->AddLine(ImVec2(p.x, p.y + rowh), ImVec2(p.x + w, p.y + rowh),
                    Gold(0.12f), S(1.0f));

    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, rowh));
    return changed;
}


} // namespace

Result Render(const Config& cfg, Options& o, float sw, float sh,
              float& fit, bool& open) {
    Result result = Result::None;

    // `open` is the form's visibility, not a one-shot request, and ImGui's popup
    // stack is what it mirrors. Opening is the only thing done from out here;
    // closing has to happen from inside the popup's own Begin/End, so a caller
    // that has cleared `open` is served by the early-out just below the Begin.
    if (open && !ImGui::IsPopupOpen(cfg.popup_id)) ImGui::OpenPopup(cfg.popup_id);

    // The dialog's own scale, over the game's BASE — ui::fit::Scope multiplies
    // ui::fit::g_base, never whatever is current, so a card's factor cannot be
    // multiplied into a modal drawn over it. That is not free: the caller must
    // Release() its own card scope before getting here. Both callers do.
    ui::fit::Scope dlg_fit(fit);

    const float dlg_margin = S(22.0f);
    float dlg_w = S(kDlgW);
    if (dlg_w > sw - dlg_margin * 2.0f) dlg_w = sw - dlg_margin * 2.0f;

    const bool  anchored  = (cfg.anchor_h > 1.0f);
    const float dlg_max_h = anchored ? cfg.anchor_h : (sh - dlg_margin * 2.0f);
    const float dlg_min_h = anchored ? cfg.anchor_h : 0.0f;

    ImGui::SetNextWindowSize(ImVec2(dlg_w, dlg_min_h));
    ImGui::SetNextWindowSizeConstraints(ImVec2(dlg_w, dlg_min_h),
                                        ImVec2(dlg_w, dlg_max_h));
    ImGui::SetNextWindowPos(
        anchored ? ImVec2(sw * 0.5f, cfg.anchor_y + cfg.anchor_h * 0.5f)
                 : ImVec2(sw * 0.5f, sh * 0.5f),
        ImGuiCond_Always, ImVec2(0.5f, 0.5f));

    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, S(3.0f));
    // ItemSpacing ZERO, and this matters twice over.
    //
    // Every position in this dialog is set explicitly and every Dummy() exists
    // only to claim extent, so an automatic gap between them would be added on
    // top of gaps that are already in the mockup's numbers. Worse, ImGui's
    // ItemSpacing is set once at startup in RAW pixels (theme::Apply) and never
    // scales — so leaving it on would put a constant into a height the fit
    // solver assumes is proportional, and the dialog would creep toward its
    // answer a 2% step per frame instead of landing on it. That is round 183's
    // bug, and zero is the version of the fix that also makes the metrics exact.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));

    if (ImGui::BeginPopupModal(cfg.popup_id, nullptr,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse)) {
        // The caller took the form down — it was being held open past its OK
        // (Config::hold_on_accept) and whatever OK started has now finished, or
        // failed. Close and draw nothing: one more frame of a form the caller
        // has finished with is a frame of a dialog with no way out of it.
        if (!open) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor(2);
            return Result::None;
        }
        // ── The dialog's text size, in S() like everything else ─────────────
        //
        // NOT ui::fit::Font. That pushes `style.FontSizeBase * fit`, and
        // FontSizeBase is a FIXED atlas figure — fonts::Body is loaded at
        // 18 * UI_SCALE — so it carries the fit factor but NOT theme::g_ui_scale,
        // while every other number in this file carries both.
        //
        // On a small window g_ui_scale falls toward its 0.75 floor: S(40) drops
        // to 30 while GetFontSize() stays 36, the field paddings computed as
        // (S(40) - GetFontSize()) / 2 go NEGATIVE, frame heights invert, and the
        // requirement handed to the solver starts moving the WRONG WAY as the
        // factor changes. A solve whose target moves against it does not settle;
        // it hunts. That is the violent shaking at certain window sizes.
        //
        // S(16) is the mockup's body size, and now literally so.
        ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(16.0f)));

        // FramePadding to match, so GetFrameHeight() IS kFieldH — every input,
        // combo, segment and stepper the same height by construction, and
        // proportional, so nothing reintroduces round 183's constant term.
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                            ImVec2(S(13.0f), (S(kFieldH) - S(16.0f)) * 0.5f));

        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        const ImVec2 wq(wp.x + ws.x, wp.y + ws.y);
        ImDrawList*  dl = ImGui::GetWindowDrawList();

        // ── The panel ────────────────────────────────────────────────────────
        // Body gradient and one prominent gold rim. The whole frame is
        // skin::DpPanel now: it was written out longhand here, in the waiting
        // room, in the Multiplayer browser and in the LAN browser — four copies
        // of one forty-line shape, which is the duplication Aimer keeps asking me
        // to stop making.
        ui::skin::DpPanel(dl, wp, wq);

        // ── Header ───────────────────────────────────────────────────────────
        const float body_w = ws.x - S(kPadX) * 2.0f;
        ImGui::SetCursorScreenPos(ImVec2(wp.x + S(kPadX), wp.y + S(20.0f)));
        {
            // No subtitle. It said DUEL RULES directly under a title that
            // already says DUEL SETTINGS, and the band it needed was two rows of
            // header for one row of information. The space goes to the form.
            const float tsz = S(25.0f);
            char up[64]; ui::skin::UpperCaption(cfg.title, up, sizeof(up));
            ui::skin::TrackedText(dl, FHead(), tsz,
                                  ImGui::GetCursorScreenPos(), Ink(1.0f), up, S(5.5f));

            // Close X, centred on the title rather than aligned to its top: with
            // the subtitle gone the band is the title's own height, and a 34px
            // box hung from the same y as 25px type sits visibly low.
            const float xs = S(34.0f);
            const float xy = wp.y + S(20.0f) + (tsz - xs) * 0.5f;
            ImGui::SetCursorScreenPos(ImVec2(wq.x - S(kPadX) - xs, xy));
            ImGui::PushID("hdx");
            ImGui::InvisibleButton("##x", ImVec2(xs, xs));
            const bool xhot = ImGui::IsItemHovered();
            const bool xhit = ImGui::IsItemClicked(ImGuiMouseButton_Left);
            if (xhot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const float xt = ui::skin::Anim(ImGui::GetItemID(), xhot);
            ImGui::PopID();
            const ImVec2 xa(wq.x - S(kPadX) - xs, xy);
            const ImVec2 xb(xa.x + xs, xa.y + xs);
            if (xt > 0.0f) dl->AddRectFilled(xa, xb, GoldHi(0.08f * xt), S(2.0f));
            dl->AddRect(xa, xb, ui::skin::LerpCol(Gold(0.35f), GoldHi(1.0f), xt),
                        S(2.0f), 0, S(1.0f));
            const float m = xs * 0.33f;
            const ImU32 xc = ui::skin::LerpCol(Gold(1.0f), GoldHi(1.0f), xt);
            dl->AddLine(ImVec2(xa.x + m, xa.y + m), ImVec2(xb.x - m, xb.y - m), xc, S(1.6f));
            dl->AddLine(ImVec2(xb.x - m, xa.y + m), ImVec2(xa.x + m, xb.y - m), xc, S(1.6f));
            // Inert while the caller is acting on an OK, like the footer's two.
            if (xhit && !cfg.busy) { result = Result::Cancelled; ImGui::CloseCurrentPopup(); }

            // Inset to the hairline. Edge to edge is what the mockup does, but
            // the mockup's border is one pixel; ours is four rings, and a rule
            // that runs into them reads as a crack in the frame.
            const float hdr_h = S(20.0f) + tsz + S(18.0f);
            dl->AddLine(ImVec2(wp.x + S(10.0f), wp.y + hdr_h),
                        ImVec2(wq.x - S(10.0f), wp.y + hdr_h),
                        Gold(0.25f), S(1.0f));
            ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y + hdr_h));
        }

        // ── Footer geometry, measured before the body so the body knows what is
        //    left and the buttons can be pinned to the bottom rim ─────────────
        const float foot_bh = ui::skin::DpFootH();
        const float foot_h  = S(20.0f) + foot_bh + S(24.0f) + S(1.0f);
        const float body_y0 = ImGui::GetCursorScreenPos().y;
        const float body_h  = (wp.y + ws.y - foot_h) - body_y0;

        // ── Two columns ──────────────────────────────────────────────────────
        //
        // The right column carries a black wash and a hairline along its top,
        // spanning the FULL body height rather than its own content — which is
        // known here, before either column is laid out, because the header and
        // the footer are both fixed. Drawing it now means no draw-list channel
        // split, and no split means nothing to get wrong when a combo popup
        // opens inside the region.
        const float col_w = ws.x * 0.5f;
        dl->AddRectFilled(ImVec2(wp.x + col_w, body_y0),
                          ImVec2(wq.x - S(10.0f), body_y0 + body_h),
                          theme::U32(theme::HEX_BLACK, 0.18f));
        dl->AddLine(ImVec2(wp.x + col_w, body_y0),
                    ImVec2(wq.x - S(10.0f), body_y0), Gold(0.14f), S(1.0f));

        const float inner_w = col_w - S(kColPadX) * 2.0f;

        // ── LEFT: match rules + hosting ──────────────────────────────────────
        ImGui::SetCursorScreenPos(ImVec2(wp.x + S(kColPadX), body_y0 + S(kColPadY)));
        ImGui::BeginGroup();
        ImGui::PushItemWidth(inner_w);
        {
            ui::skin::DpSectionHead(inner_w, "Match Rules");
            ImGui::Dummy(ImVec2(0, S(kGap)));

            FieldLabel("Forbidden List");
            {
                const char* kForb[] = { "2026.05 TCG", "2026.05 OCG", "No Banlist" };
                ui::skin::DpCombo("forb", &o.forbidden_idx, kForb, 3, inner_w, S(kFieldH));
            }
            ImGui::Dummy(ImVec2(0, S(kGap)));

            FieldLabel("Duel Mode");
            {
                const int prev = o.duel_mode;
                Seg2("mode", "Single", "Double (Tag)", &o.duel_mode, inner_w);
                if (o.duel_mode != prev)          // LP default tracks the mode
                    o.starting_lp = (o.duel_mode == 1) ? 16000 : 8000;
            }
            ImGui::Dummy(ImVec2(0, S(kGap)));

            // Match length and time limit share a row: the mockup's
            // `minmax(0,1fr) 124px`.
            {
                const float tw = S(150.0f), gp = S(16.0f);
                const float mw = inner_w - tw - gp;
                const ImVec2 rp = ImGui::GetCursorScreenPos();
                ImGui::BeginGroup();
                FieldLabel("Match Length");
                Seg2("bo", "Single", "Best of 3", &o.best_of, mw);
                ImGui::EndGroup();
                ImGui::SetCursorScreenPos(ImVec2(rp.x + mw + gp, rp.y));
                ImGui::BeginGroup();
                FieldLabel("Time Limit");
                ui::skin::Stepper("time", &o.time_limit, 50, 100, 999, tw, false, " s");
                ImGui::EndGroup();
                ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + S(13.0f) + S(kLblGap) + S(kFieldH)));
                ImGui::Dummy(ImVec2(inner_w, 0.0f));
            }
            ImGui::Dummy(ImVec2(0, S(kGap)));
            ui::skin::DpRule(inner_w);
            ImGui::Dummy(ImVec2(0, S(kGap)));

            ui::skin::DpSectionHead(inner_w, "Hosting");
            ImGui::Dummy(ImVec2(0, S(kGap)));

            // label column + field column, the mockup's `104px minmax(0,1fr)`
            const float lw = S(112.0f), lg = S(14.0f);
            const float fw = inner_w - lw - lg;
            auto row = [&](const char* label, auto&& draw) {
                const ImVec2 rp = ImGui::GetCursorScreenPos();
                const float lsz = S(13.0f);
                char up[48]; ui::skin::UpperCaption(label, up, sizeof(up));
                ui::skin::TrackedText(dl, FBody(), lsz,
                                      ImVec2(rp.x, rp.y + (S(kFieldH) - lsz) * 0.5f),
                                      Muted(1.0f), up, S(2.1f));
                ImGui::SetCursorScreenPos(ImVec2(rp.x + lw + lg, rp.y));
                draw(fw);
                ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + S(kFieldH) + S(14.0f)));
                ImGui::Dummy(ImVec2(inner_w, 0.0f));
            };

            row(cfg.name_label, [&](float w) {
                ui::skin::DpTextField("hn", o.name, sizeof(o.name), w, S(kFieldH));
            });
            row("Password", [&](float w) {
                ui::skin::DpTextField("pw", o.password, sizeof(o.password), w, S(kFieldH),
                                      ImGuiInputTextFlags_Password, "Optional");
            });
            if (cfg.show_region) {
                row("Server Region", [&](float w) {
                    o.region_idx = Clampi(o.region_idx, 0, kRegionCount - 1);
                    ui::skin::DpCombo("region", &o.region_idx, kRegions, kRegionCount, w, S(kFieldH));
                });
            }
            if (cfg.show_port) {
                row("Host Port", [&](float w) {
                    if (cfg.lock_port) ImGui::BeginDisabled();
                    ui::skin::DpTextField("hp", o.port, sizeof(o.port), w, S(kFieldH),
                                          ImGuiInputTextFlags_CharsDecimal, nullptr,
                                          cfg.lock_port);
                    if (cfg.lock_port) ImGui::EndDisabled();
                });
            }
        }
        ImGui::PopItemWidth();
        ImGui::EndGroup();
        const float col_h_left = ImGui::GetItemRectSize().y;

        // ── RIGHT: starting values + deck validation ─────────────────────────
        ImGui::SetCursorScreenPos(ImVec2(wp.x + col_w + S(kColPadX),
                                         body_y0 + S(kColPadY)));
        ImGui::BeginGroup();
        {
            ui::skin::DpSectionHead(inner_w, "Starting Values");
            ImGui::Dummy(ImVec2(0, S(kGap)));

            const float sw_col = S(170.0f), sgap = S(16.0f);
            auto value_row = [&](const char* label, const char* id, int* v,
                                 int step, int lo, int hi, bool thousands,
                                 const char* suffix) {
                const ImVec2 rp = ImGui::GetCursorScreenPos();
                const float lsz = S(14.0f);
                char up[48]; ui::skin::UpperCaption(label, up, sizeof(up));
                ui::skin::TrackedText(dl, FBody(), lsz,
                                      ImVec2(rp.x, rp.y + (S(kFieldH) - lsz) * 0.5f),
                                      Ink(1.0f), up, S(1.8f));
                ImGui::SetCursorScreenPos(ImVec2(rp.x + inner_w - sw_col, rp.y));
                ui::skin::Stepper(id, v, step, lo, hi, sw_col, thousands, suffix);
                ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + S(kFieldH) + S(12.0f)));
                ImGui::Dummy(ImVec2(inner_w, 0.0f));
                (void)sgap;
            };
            value_row("Life Points",    "lp",   &o.starting_lp,   1000, 1000, 99000, true,  nullptr);
            value_row("Starting Hand",  "hand", &o.starting_hand, 1,    0,    20,    false, nullptr);
            value_row("Cards Per Draw", "draw", &o.cards_per_draw,1,    0,    10,    false, nullptr);

            ImGui::Dummy(ImVec2(0, S(kGap)));
            ui::skin::DpRule(inner_w);
            ImGui::Dummy(ImVec2(0, S(kGap)));

            // No "Strict / N rules relaxed" read-out. The three switches below
            // ARE the answer, in full, one line each — a counter above them says
            // the same thing again in a vaguer form, and Aimer asked for it gone.
            ui::skin::DpSectionHead(inner_w, "Deck Validation");
            ImGui::Dummy(ImVec2(0, S(6.0f)));

            ToggleRow("t_shuffle", "Skip deck shuffle",
                      "Draw in deck order - testing only",
                      &o.dont_shuffle, inner_w, false);
            ToggleRow("t_cards", "Allow any card",
                      "Ignore forbidden list and copy limits",
                      &o.dont_check_contents, inner_w, false);
            ToggleRow("t_size", "Allow any deck size",
                      "No 40\xE2\x80\x93" "60 card requirement",
                      &o.dont_check_size, inner_w, true);
        }
        ImGui::EndGroup();
        const float col_h_right = ImGui::GetItemRectSize().y;

        // Clamp anything the steppers could not (they clamp themselves, but the
        // values also arrive from a config file and from the wire).
        o.time_limit     = Clampi(o.time_limit,     100, 999);
        o.starting_lp    = Clampi(o.starting_lp,      1, 99999);
        o.starting_hand  = Clampi(o.starting_hand,    0, 40);
        o.cards_per_draw = Clampi(o.cards_per_draw,   0, 40);

        // ── Footer ───────────────────────────────────────────────────────────
        const float fy = wp.y + ws.y - foot_h;
        dl->AddLine(ImVec2(wp.x + S(10.0f), fy), ImVec2(wq.x - S(10.0f), fy),
                    Gold(0.25f), S(1.0f));

        {
            // The room in one line, so the decision you are about to APPLY is
            // readable without re-reading two columns of controls.
            char lp[24]; std::snprintf(lp, sizeof(lp), "%d", o.starting_lp);
            char lpg[32]; { int n = (int)std::strlen(lp), oi = 0;
                for (int i = 0; i < n && oi + 2 < (int)sizeof(lpg); ++i) {
                    if (i > 0 && (n - i) % 3 == 0) lpg[oi++] = ',';
                    lpg[oi++] = lp[i]; }
                lpg[oi] = 0; }
            char sum[160];
            std::snprintf(sum, sizeof(sum), "%s  /  %s  /  %s LP  /  %ds",
                          o.duel_mode ? "Double (Tag)" : "Single",
                          o.best_of ? "Best of 3" : "Single Match", lpg, o.time_limit);
            char su[176]; ui::skin::UpperCaption(sum, su, sizeof(su));
            const float ssz = S(13.0f);
            ui::skin::FitTextOneLine(dl, FBody(), ssz,
                                     ImVec2(wp.x + S(kPadX), fy + S(20.0f) + (foot_bh - ssz) * 0.5f),
                                     Muted(1.0f), su, body_w * 0.5f);

            const float gapb = S(12.0f);
            const float bw_cn = S(150.0f), bw_ok = S(178.0f);
            ImGui::SetCursorScreenPos(ImVec2(wq.x - S(kPadX) - bw_ok - gapb - bw_cn,
                                             fy + S(20.0f)));
            // Escape is Cancel — the dialog is the topmost window, so it takes
            // the press before the screen behind it can (App::RouteEscape), and
            // claims it so that screen does not also act. Not while a field is
            // being typed in: ImGui gives that Escape to the field.
            const bool esc = ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                             !ImGui::GetIO().WantTextInput;
            // Both buttons are DRAWN whatever `busy` says, and only their
            // answers are dropped. Disabling them would grey the footer on the
            // frame the curtain starts to rise, which is a flinch in exactly the
            // place this whole hold exists to keep still.
            if ((ui::skin::DpButton("cancel", "Cancel", bw_cn, foot_bh, false) || esc)
                && !cfg.busy) {
                result = Result::Cancelled;
                ImGui::CloseCurrentPopup();
                if (esc) ui::skin::ClaimEscape();
            }
            ImGui::SetCursorScreenPos(ImVec2(wq.x - S(kPadX) - bw_ok, fy + S(20.0f)));
            if (ui::skin::DpButton("ok", cfg.ok_label, bw_ok, foot_bh, true) && !cfg.busy) {
                result = Result::Accepted;
                // Held open on purpose when the caller asked for it: see
                // Config::hold_on_accept. The caller closes it from behind its
                // own curtain, so the form is never seen to go.
                if (!cfg.hold_on_accept) ImGui::CloseCurrentPopup();
            }
        }

        // ── What the dialog NEEDS, for the fit solver ────────────────────────
        //
        // Measured as the taller column plus the fixed furniture, NOT from the
        // cursor: the columns are groups placed at absolute positions and the
        // footer is pinned to the bottom rim, so the cursor says nothing about
        // overflow. A pinned footer makes `used` equal `avail` on every frame,
        // which would freeze the fit wherever it happened to be — the same trap
        // as round 180's, and the reason this figure is built rather than read.
        const float col_need = (col_h_left > col_h_right) ? col_h_left : col_h_right;
        const float need = (body_y0 - wp.y) + S(kColPadY) + col_need
                         + S(kColPadY) + foot_h;
        ui::fit::Solve(fit, need, dlg_max_h);

        ImGui::PopStyleVar();     // FramePadding
        ImGui::PopFont();
        ImGui::EndPopup();
    }

    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);

    // Whatever ImGui thinks, the caller now thinks. A form dismissed from inside
    // itself — Cancel, the X, Escape, or an OK that did not hold — clears the
    // caller's flag here rather than at each of those four places.
    open = ImGui::IsPopupOpen(cfg.popup_id);
    return result;
}

} // namespace kaidan::ui::host_dialog
