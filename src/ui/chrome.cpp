// ─────────────────────────────────────────────────────────────────────────────
// chrome.cpp
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/chrome.hpp"
#include "ui/theme.hpp"
#include "ui/skin.hpp"
#include "ui/fonts.hpp"
#include "imgui.h"

namespace kaidan::ui {

using theme::S;

bool ChromeBar(const char* title, float sw, float chrome_h) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0,0), ImVec2(sw, chrome_h), theme::U32(theme::HEX_DEEP));
    dl->AddLine(ImVec2(0, chrome_h), ImVec2(sw, chrome_h), theme::U32(theme::HEX_BORDER));

    // Back button (left) — just a crimson arrow now, no "MAIN MENU" label.
    float btn_w = S(46.0f), btn_h = S(38.0f);
    ImGui::SetCursorScreenPos(ImVec2(S(16.0f), (chrome_h - btn_h) * 0.5f));
    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::Col(theme::HEX_CRIMSON, 0.18f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  theme::Col(theme::HEX_CRIMSON, 0.30f));
    ImGui::PushStyleColor(ImGuiCol_Border,        ImVec4(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_Text,          theme::Crimson());
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImFont* af = fonts::Label ? fonts::Label : ImGui::GetFont();
    ImGui::PushFont(af);
    bool back = kaidan::ui::skin::Button("<", ImVec2(btn_w, btn_h));
    if (back) kaidan::ui::skin::NavSound();   // leaving for the main menu
    ImGui::PopFont();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(5);

    // Title — placed just right of the arrow, vertically centered.
    //
    // Sized with S(), not SB(). SB(v) is v * 2.0, a constant with no window term
    // in it; the premise was that FontGlobalScale would then bring the rendering
    // down to v * g_ui_scale, and it does not. FontGlobalScale is applied when
    // ImGui picks the current font size for widgets and for the DEFAULT
    // ImDrawList::AddText overload — the explicit-size overload used here,
    // AddText(font, size, ...), renders at exactly `size` pixels and ignores it.
    // So this title never shrank: every other thing in the bar (the bar's own
    // height, the arrow, the inset) is on S() and moved with the window while
    // the one string stood still, which is what reads as "doesn't scale".
    //
    // Invisible at the reference height, where g_ui_scale is 2.0 and SB(v) and
    // S(v) agree exactly — which is why it survived this long. This is the same
    // mistake, and the same fix, as the long note at the top of
    // screen_main_menu.cpp; ChromeBar was the last caller of SB() left in the
    // tree, and it is shared by the Deck Editor, LAN and Server Room bars, so
    // all three titles are corrected by this one line.
    //
    // The measurement half matters too: tsz comes back from CalcTextSizeA(ls)
    // already in real on-screen pixels, so the old `tsz.y * fgs` correction
    // factor was measuring against a size the text was BELIEVED to render at
    // rather than the one it does, and mis-centered the title vertically by
    // that same ratio. Rendering and measurement now agree by construction.
    ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();
    float   ls = S(20.0f);
    ImVec2  tsz = lf->CalcTextSizeA(ls, FLT_MAX, 0.0f, title);
    dl->AddText(lf, ls, ImVec2(S(74.0f), (chrome_h - tsz.y) * 0.5f),
                theme::U32(theme::HEX_WHITE), title);

    // (KAI/DAN logo lives in the top-right Settings tab now, so it's not drawn here.)

    return back;
}

} // namespace kaidan::ui
