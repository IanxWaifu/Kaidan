#include "ui/repo_install.hpp"
#include "ui/theme.hpp"
#include "ui/skin.hpp"
#include "ui/fonts.hpp"
#include "net/repo_sync.hpp"
#include "prefs.hpp"

#include "imgui.h"
#include "imgui_internal.h"   // ShadeVertsLinearColorGradientKeepAlpha

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace kaidan::ui::repo_install {

using theme::S;
namespace rs = net::repo_sync;

namespace {

constexpr const char* kPrefOff = "repo_prompt_off";   // "Don't ask me again"

bool   s_decided   = false;    // this launch's prompt question was settled
bool   s_prompt    = false;    // the prompt is up
bool   s_dont_ask  = false;    // its tick box
bool   s_page      = false;    // the install page is up
bool   s_page_init = false;    // its tick boxes were set for this opening
std::vector<char> s_pick;      // the page's tick boxes, one per standard repository
double s_menu_t0   = -1.0;     // first menu frame this launch
double s_last_busy = -1.0;     // last frame the box had something to show

// The folder a standard repository was installed to, or "" if it is not tracked.
std::string FolderOf(const rs::StandardRepo& s) {
    for (const auto& rc : rs::LoadConfig()) {
        auto lo = [](std::string x) { for (auto& c : x) c = (char)std::tolower((unsigned char)c); return x; };
        if (lo(rc.owner) == lo(s.cfg.owner) && lo(rc.repo) == lo(s.cfg.repo)) return rc.folder;
    }
    return {};
}

const rs::Progress* FindProg(const std::vector<rs::Progress>& v, const std::string& folder) {
    for (const auto& p : v) if (p.folder == folder) return &p;
    return nullptr;
}

float Fraction(const rs::Progress& p) {
    if (!p.listed) return 0.0f;
    if (p.total <= 0) return p.finished ? 1.0f : 0.0f;
    return std::min(1.0f, (float)p.done / (float)p.total);
}

// A slim gold bar, the update notice's, with the fill shaded top to bottom.
void Bar(ImDrawList* dl, ImVec2 a, float w, float h, float k, float alpha, bool bad) {
    const float r = h * 0.5f;
    dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), theme::U32(theme::HEX_DP_GOLD, 0.16f * alpha), r);
    if (k <= 0.0f) return;
    const ImVec2 b(a.x + std::max(h, w * k), a.y + h);
    if (bad) { dl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_DANGER, 0.85f * alpha), r); return; }
    const int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, theme::U32(0xFFFFFF, 0.95f * alpha), r);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a, ImVec2(a.x, b.y),
                                                  theme::U32(theme::HEX_DP_GOLD_HI), theme::U32(theme::HEX_DP_GOLD));
}

} // namespace

void OpenPage() { s_page = true; s_page_init = false; }

// ── The download box ─────────────────────────────────────────────────────────
// Only repositories that actually bring files down get a row: the sync at every
// launch checks them all, and a box flashing up for "nothing new" each time
// would be noise. A first download shows from the start, before its file list
// has even arrived. Held for a moment at 100% once done, then faded out.
void DrawProgressBox(ImDrawList* dl) {
    const auto prog = rs::SyncProgress();
    std::vector<const rs::Progress*> rows;
    for (const auto& p : prog) if (p.fresh || p.total > 0) rows.push_back(&p);
    const bool busy = rs::IsBusy();
    const double now = ImGui::GetTime();
    if (rows.empty()) return;
    if (busy) s_last_busy = now;
    if (s_last_busy < 0.0) return;                    // a sync that ended before the menu
    const double since = now - s_last_busy;
    const float hold = 3.0f, fade = 0.6f;
    if (!busy && since > hold + fade) return;
    const float a = busy ? 1.0f : (float)std::clamp(1.0 - (since - hold) / fade, 0.0, 1.0);

    ImFont* hf = fonts::Label ? fonts::Label : ImGui::GetFont();
    ImFont* bf = fonts::Body  ? fonts::Body  : ImGui::GetFont();
    const float pad = S(14.0f), w = S(320.0f), hsz = S(12.0f), nsz = S(14.5f);
    const float rowh = S(38.0f), headh = S(26.0f);
    // Inside the menu's corner bracket, not on it.
    const ImVec2 p0(S(46.0f), S(46.0f));
    const ImVec2 p1(p0.x + w, p0.y + pad + headh + rowh * (float)rows.size() + pad * 0.5f);
    // Solid: the menu's side lettering sits behind the top-left corner, and any
    // see-through fill lets it read through the rows.
    dl->AddRectFilled(p0, p1, theme::U32(0x0A0709, a), S(6.0f));
    dl->AddRect(p0, p1, theme::U32(theme::HEX_DP_GOLD, 0.55f * a), S(6.0f), 0, S(1.2f));

    bool all_done = !busy;
    for (auto* r : rows) if (!r->finished) all_done = false;
    skin::TrackedText(dl, hf, hsz, ImVec2(p0.x + pad, p0.y + pad),
                      theme::U32(theme::HEX_DP_GOLD_HI, 0.95f * a),
                      all_done ? "CARDS DOWNLOADED" : "DOWNLOADING CARDS", S(1.6f));

    float y = p0.y + pad + headh;
    const float iw = w - pad * 2.0f;
    for (auto* r : rows) {
        const float k = Fraction(*r);
        const bool bad = r->finished && !r->ok;
        char pct[24];
        if (bad) std::snprintf(pct, sizeof(pct), "Failed");
        else     std::snprintf(pct, sizeof(pct), "%d%%", (int)std::floor(k * 100.0f + 0.0001f));
        const ImVec2 ps = bf->CalcTextSizeA(nsz, FLT_MAX, 0.0f, pct);
        skin::FitTextOneLine(dl, bf, nsz, ImVec2(p0.x + pad, y), theme::U32(theme::HEX_DP_INK, a),
                             r->name.c_str(), iw - ps.x - S(12.0f));
        dl->AddText(bf, nsz, ImVec2(p0.x + pad + iw - ps.x, y),
                    theme::U32(bad ? theme::HEX_DP_DANGER : theme::HEX_DP_GOLD_HI, a), pct);
        Bar(dl, ImVec2(p0.x + pad, y + nsz + S(6.0f)), iw, S(5.0f), bad ? 1.0f : k, a, bad);
        y += rowh;
    }
}

// ── The install page ─────────────────────────────────────────────────────────
static void Page(float sw, float sh) {
    float bw = 0.0f;
    if (!skin::DpModalBegin("##std_repos", s_page, S(560.0f), sw, sh, &bw)) return;
    skin::DpSectionHead(bw, "CUSTOM CARD REPOSITORIES");
    skin::DpRule(bw);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::Col(theme::HEX_DP_MUTED, 1.0f));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw);
    ImGui::TextUnformatted("Custom card repositories created by the community.");
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(bw, S(8.0f)));

    const auto& list = rs::StandardRepos();
    // Every repository not yet installed starts ticked; the player unticks the
    // ones they do not want.
    if (!s_page_init || s_pick.size() != list.size()) {
        s_pick.assign(list.size(), 1);
        s_page_init = true;
    }
    const auto prog = rs::SyncProgress();
    const bool busy = rs::IsBusy();
    ImFont* bf = fonts::Body ? fonts::Body : ImGui::GetFont();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rh = S(58.0f), btw = S(120.0f), bth = S(32.0f);
    const float tx = S(34.0f);            // text starts right of the tick box
    bool any_missing = false, any_picked = false;
    for (size_t i = 0; i < list.size(); ++i) {
        const auto& s = list[i];
        ImGui::PushID((int)i);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(bw, rh));
        // Gold hairline under the row, fading out at both ends (the repository
        // manager's rows).
        {
            const float ry = std::floor(p0.y + rh) - 0.5f, rm = p0.x + bw * 0.35f;
            const ImU32 g0 = theme::U32(theme::HEX_DP_GOLD, 0.0f), g1 = theme::U32(theme::HEX_DP_GOLD, 0.24f);
            dl->AddRectFilledMultiColor(ImVec2(p0.x, ry), ImVec2(rm, ry + 1.0f), g0, g1, g1, g0);
            dl->AddRectFilledMultiColor(ImVec2(rm, ry), ImVec2(p0.x + bw, ry + 1.0f), g1, g0, g0, g1);
        }
        const std::string folder = FolderOf(s);
        const bool installed = !folder.empty();
        char sub[160];
        std::snprintf(sub, sizeof(sub), "github.com/%s/%s", s.cfg.owner.c_str(), s.cfg.repo.c_str());

        // ── The tick box: the whole row is its click target ────────────────
        // Settings' tick-box look (a field-dark square, gold rim, one-stroke
        // tick). An installed repository has no box, only its status.
        float hot_t = 0.0f;
        if (!installed) {
            any_missing = true;
            ImGui::SetCursorScreenPos(p0);
            if (ImGui::InvisibleButton("##pick", ImVec2(bw, rh))) s_pick[i] = !s_pick[i];
            const bool hot = ImGui::IsItemHovered();
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            hot_t = skin::Anim(ImGui::GetItemID(), hot);
            if (s_pick[i]) any_picked = true;
            const float bx = S(18.0f);
            const ImVec2 ba(p0.x + S(4.0f), p0.y + (rh - bx) * 0.5f), bb(ba.x + bx, ba.y + bx);
            dl->AddRectFilled(ba, bb, theme::U32(theme::HEX_DP_FIELD, 1.0f), S(2.0f));
            if (hot_t > 0.0f) dl->AddRectFilled(ba, bb, theme::U32(theme::HEX_DP_GOLD_HI, 0.10f * hot_t), S(2.0f));
            dl->AddRect(ba, bb, theme::U32(theme::HEX_DP_GOLD, 0.50f + 0.45f * hot_t), S(2.0f), 0, S(1.0f));
            if (s_pick[i]) {
                const ImVec2 tick[3] = {
                    ImVec2(ba.x + bx * 0.22f, ba.y + bx * 0.52f),
                    ImVec2(ba.x + bx * 0.44f, ba.y + bx * 0.76f),
                    ImVec2(ba.x + bx * 0.82f, ba.y + bx * 0.22f),
                };
                dl->AddPolyline(tick, 3, theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), ImDrawFlags_None, S(2.2f));
            }
        }
        const float nx = p0.x + (installed ? S(4.0f) : tx);
        dl->AddText(bf, S(17.0f), ImVec2(nx, p0.y + S(9.0f)),
                    theme::U32(installed || s_pick[i] ? theme::HEX_DP_INK : theme::HEX_DP_MUTED, 1.0f), s.name);
        dl->AddText(bf, S(12.5f), ImVec2(nx, p0.y + S(32.0f)),
                    theme::U32(theme::HEX_DP_MUTED, 1.0f), sub);

        const ImVec2 bp(p0.x + bw - btw, p0.y + (rh - bth) * 0.5f);
        if (!installed) {
            const char* st = "Not installed";
            const float tsz = S(14.0f);
            const ImVec2 ts = bf->CalcTextSizeA(tsz, FLT_MAX, 0.0f, st);
            dl->AddText(bf, tsz, ImVec2(bp.x + btw - ts.x, p0.y + (rh - ts.y) * 0.5f),
                        theme::U32(theme::HEX_DP_DIM, 1.0f), st);
        } else {
            // Installed: its download, while one runs, else a gold "Installed".
            const rs::Progress* p = FindProg(prog, folder);
            char st[48];
            ImU32 col = theme::U32(theme::HEX_DP_GOLD_HI, 1.0f);
            if (p && busy && !p->finished && (p->fresh || p->total > 0)) {
                std::snprintf(st, sizeof(st), "Downloading %d%%", (int)std::floor(Fraction(*p) * 100.0f));
                Bar(dl, ImVec2(bp.x - S(40.0f), bp.y + bth - S(5.0f)), btw + S(40.0f), S(5.0f), Fraction(*p), 1.0f, false);
            } else if (busy && (!p || !p->finished)) {
                std::snprintf(st, sizeof(st), "Waiting...");
                col = theme::U32(theme::HEX_DP_MUTED, 1.0f);
            } else if (p && p->finished && !p->ok) {
                std::snprintf(st, sizeof(st), "Download failed");
                col = theme::U32(theme::HEX_DP_DANGER, 1.0f);
            } else {
                std::snprintf(st, sizeof(st), "Installed");
            }
            const float tsz = S(14.0f);
            const ImVec2 ts = bf->CalcTextSizeA(tsz, FLT_MAX, 0.0f, st);
            dl->AddText(bf, tsz, ImVec2(bp.x + btw - ts.x, bp.y + S(3.0f)), col, st);
        }
        ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + rh));
        ImGui::Dummy(ImVec2(bw, S(4.0f)));
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(bw, S(10.0f)));
    // Install Selected while something not yet installed is ticked; otherwise
    // the plate reads Done and just closes the page. (It used to be disabled
    // with nothing ticked, and BeginDisabled around the foot took Close with it.)
    const bool install = any_missing && any_picked;
    const int r = skin::DpModalFoot(bw, "Close", install ? "Install Selected" : "Done");
    if (r == 1) {
        if (install) {
            bool added = false;
            for (size_t i = 0; i < list.size(); ++i)
                if (s_pick[i] && rs::InstallStandard(i, /*start_sync=*/false)) added = true;
            if (added) rs::StartSyncAll();
        } else {
            skin::DpModalClose(s_page);
        }
    } else if (r == -1) {
        skin::DpModalClose(s_page);
    }
    skin::DpModalEnd();
}

// ── The launch prompt ────────────────────────────────────────────────────────
void Frame(float sw, float sh, bool blocked) {
    const double now = ImGui::GetTime();
    if (s_menu_t0 < 0.0) s_menu_t0 = now;
    // Settled once per launch, a moment after the menu first appears so it does
    // not land on top of the menu's own fade-in. Not in a dev screenshot run,
    // unless that run is a test of this prompt (KAIDAN_DEV_REPOPROMPT).
    if (!s_decided && now - s_menu_t0 > 0.8 && !blocked) {
        s_decided = true;
        const bool dev = std::getenv("KAIDAN_DEV_SHOT") != nullptr;
        const bool dev_force = std::getenv("KAIDAN_DEV_REPOPROMPT") != nullptr;
        if ((dev_force || (!dev && !prefs::GetBool(kPrefOff, false))) && !rs::AllStandardTracked())
            s_prompt = true;
    }

    if (s_prompt) {
        const char* btns[2] = { "Yes", "No" };
        const int r = skin::DpPrompt("##repo_prompt",
                                     "Would you like to install commonly used custom card repositories?",
                                     "AimersCustoms, Reflexxion and Spagrolls. You can manage them later in Settings > Advanced.",
                                     btns, 2, /*danger=*/0, -1.0f, &s_dont_ask, "Don't ask me again");
        bool no = (r == 1);
        if (r < 0 && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !skin::EscapeClaimed()) {
            skin::ClaimEscape();
            no = true;
        }
        if (r == 0 || no) {
            if (s_dont_ask) prefs::SetBool(kPrefOff, true);
            s_prompt = false;
            if (r == 0) OpenPage();
        }
    }

    if (s_page) Page(sw, sh);
}

} // namespace kaidan::ui::repo_install
