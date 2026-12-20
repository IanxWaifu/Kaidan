// ─────────────────────────────────────────────────────────────────────────────
// theme.cpp  —  Apply Kaidan's dark UI style to ImGui
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/theme.hpp"
#include "imgui.h"

namespace kaidan::theme {

// What PushFont multiplies a size by (see FS in theme.hpp).
float FontGlobalScaleNow() { return ImGui::GetIO().FontGlobalScale; }


// Live UI scale. Starts at the reference 2.0 and is updated each frame from the
// window size so the whole interface scales proportionally on resize.
float g_ui_scale = 2.0f;

float ScaleForHeight(float win_h) {
    constexpr float kRefHeight = 1440.0f;
    float s = (win_h / kRefHeight) * 2.0f;
    if (s < 0.75f) s = 0.75f;   // floor so tiny windows stay usable
    if (s > 2.20f) s = 2.20f;   // cap so huge monitors don't over-enlarge
    return s;
}

float WithUserScale(float base, float user_k) {
    if (user_k == 1.0f) return base;
    float s = base * user_k;
    // Re-clamped against a ceiling widened by the largest offered factor: the
    // 2.20 cap above exists to stop a huge monitor auto-enlarging past what the
    // art was drawn for, and it should not also veto a deliberate choice.
    if (s < 0.60f) s = 0.60f;
    if (s > 3.30f) s = 3.30f;   // 2.20 * 1.50, the widest deliberate case
    return s;
}

void SetUIScaleFromWindow(float /*win_w*/, float win_h) {
    // The reference layout (compact, ~11 cards per Main row) was authored to look
    // right at scale 2.0 on a large/maximized window. We treat 1440px tall as the
    // reference height where scale == 2.0; smaller windows scale DOWN proportionally
    // and larger ones scale up only modestly. This keeps the full-screen look fixed
    // and makes the UI shrink (not grow) as the window gets smaller.
    g_ui_scale = ScaleForHeight(win_h);
}

void Apply() {
    ImGuiStyle& s = ImGui::GetStyle();

    // ── Geometry ─────────────────────────────────────────────────────────────
    s.WindowRounding    = 0.0f;   // Sharp edges everywhere — Kaidan aesthetic
    s.ChildRounding     = 0.0f;
    s.FrameRounding     = 0.0f;
    s.PopupRounding     = 0.0f;
    s.ScrollbarRounding = 6.0f;
    s.GrabRounding      = 0.0f;
    s.TabRounding       = 0.0f;

    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 1.0f;
    s.FrameBorderSize   = 1.0f;
    s.PopupBorderSize   = 1.0f;

    s.WindowPadding     = ImVec2(16, 14);
    s.FramePadding      = ImVec2(10,  7);
    s.ItemSpacing       = ImVec2(10,  8);
    s.ItemInnerSpacing  = ImVec2( 8,  6);
    s.ScrollbarSize     = 12.0f;
    s.GrabMinSize       = 6.0f;
    s.IndentSpacing     = 16.0f;

    // ── Colours ───────────────────────────────────────────────────────────────
    ImVec4* c = s.Colors;

    c[ImGuiCol_WindowBg]            = Col(HEX_BLACK);
    c[ImGuiCol_ChildBg]             = Col(HEX_PANEL);
    c[ImGuiCol_PopupBg]             = Col(HEX_PANEL);

    c[ImGuiCol_Border]              = Col(HEX_BORDER);
    c[ImGuiCol_BorderShadow]        = Col(HEX_BLACK, 0.0f);

    c[ImGuiCol_FrameBg]             = Col(HEX_DEEP);
    c[ImGuiCol_FrameBgHovered]      = Col(HEX_BORDER_LIT);
    c[ImGuiCol_FrameBgActive]       = Col(HEX_CRIMSON_DIM);

    c[ImGuiCol_TitleBg]             = Col(HEX_DEEP);
    c[ImGuiCol_TitleBgActive]       = Col(HEX_DEEP);
    c[ImGuiCol_TitleBgCollapsed]    = Col(HEX_DEEP);
    c[ImGuiCol_MenuBarBg]           = Col(HEX_DEEP);

    // Clear on purpose: skin::DrawScrollbars paints every bar as a rounded
    // groove over this one, and a visible stock bar showed its square corners
    // past the groove's rounded ends.
    c[ImGuiCol_ScrollbarBg]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab]       = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrabHovered]= ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrabActive] = ImVec4(0, 0, 0, 0);

    c[ImGuiCol_CheckMark]           = Col(HEX_CRIMSON);
    c[ImGuiCol_SliderGrab]          = Col(HEX_CRIMSON);
    c[ImGuiCol_SliderGrabActive]    = Col(HEX_CRIMSON_GLOW);

    c[ImGuiCol_Button]              = Col(HEX_BORDER);
    c[ImGuiCol_ButtonHovered]       = Col(HEX_CRIMSON);
    c[ImGuiCol_ButtonActive]        = Col(HEX_CRIMSON_DIM);

    c[ImGuiCol_Header]              = Col(HEX_CRIMSON_DIM);
    c[ImGuiCol_HeaderHovered]       = Col(HEX_CRIMSON,     0.7f);
    c[ImGuiCol_HeaderActive]        = Col(HEX_CRIMSON);

    c[ImGuiCol_Separator]           = Col(HEX_BORDER);
    c[ImGuiCol_SeparatorHovered]    = Col(HEX_CRIMSON,     0.5f);
    c[ImGuiCol_SeparatorActive]     = Col(HEX_CRIMSON);

    c[ImGuiCol_ResizeGrip]          = Col(HEX_ASH,         0.4f);
    c[ImGuiCol_ResizeGripHovered]   = Col(HEX_CRIMSON,     0.6f);
    c[ImGuiCol_ResizeGripActive]    = Col(HEX_CRIMSON);

    c[ImGuiCol_Tab]                 = Col(HEX_DEEP);
    c[ImGuiCol_TabHovered]          = Col(HEX_CRIMSON,     0.8f);
    c[ImGuiCol_TabActive]           = Col(HEX_CRIMSON_DIM);
    c[ImGuiCol_TabUnfocused]        = Col(HEX_DEEP);
    c[ImGuiCol_TabUnfocusedActive]  = Col(HEX_BORDER);

    c[ImGuiCol_PlotLines]           = Col(HEX_CRIMSON);
    c[ImGuiCol_PlotLinesHovered]    = Col(HEX_CRIMSON_GLOW);
    c[ImGuiCol_PlotHistogram]       = Col(HEX_GOLD);
    c[ImGuiCol_PlotHistogramHovered]= Col(HEX_GOLD_PALE);

    c[ImGuiCol_TableHeaderBg]       = Col(HEX_DEEP);
    c[ImGuiCol_TableBorderStrong]   = Col(HEX_BORDER);
    c[ImGuiCol_TableBorderLight]    = Col(HEX_BORDER);
    c[ImGuiCol_TableRowBg]          = Col(HEX_BLACK,        0.0f);
    c[ImGuiCol_TableRowBgAlt]       = Col(HEX_PANEL,        0.5f);

    c[ImGuiCol_TextSelectedBg]      = Col(HEX_CRIMSON_DIM);
    c[ImGuiCol_DragDropTarget]      = Col(HEX_GOLD);
    c[ImGuiCol_NavHighlight]        = Col(HEX_CRIMSON);
    c[ImGuiCol_NavWindowingHighlight]= Col(HEX_WHITE,       0.7f);
    c[ImGuiCol_NavWindowingDimBg]   = Col(HEX_BLACK,        0.4f);
    c[ImGuiCol_ModalWindowDimBg]    = Col(HEX_BLACK,        0.65f);

    // Text
    c[ImGuiCol_Text]                = Col(HEX_WHITE);
    c[ImGuiCol_TextDisabled]        = Col(HEX_ASH);
}


// ─────────────────────────────────────────────────────────────────────────────
void ApplyPanelStyle() {
    ImGuiStyle& s = ImGui::GetStyle();

    // ── Geometry ─────────────────────────────────────────────────────────────
    // Tighter than the base style, and for the same reason the Settings panel was
    // tightened: these windows are lists of one-line decisions, and the stock
    // padding was sized for a dialog with a paragraph in it. Scrollbars and grabs
    // are thin because the blueprint's are hairlines.
    s.WindowPadding     = ImVec2(12, 10);
    s.FramePadding      = ImVec2( 7,  4);
    s.ItemSpacing       = ImVec2( 7,  5);
    s.ItemInnerSpacing  = ImVec2( 5,  4);
    s.ScrollbarSize     = 12.0f;
    s.GrabMinSize       = 8.0f;
    s.FrameRounding     = 2.0f;   // a hair, so a crimson fill does not look stamped
    s.ChildRounding     = 2.0f;
    s.PopupRounding     = 2.0f;
    s.WindowBorderSize  = 1.0f;
    s.FrameBorderSize   = 1.0f;

    ImVec4* c = s.Colors;

    // ── Ground ───────────────────────────────────────────────────────────────
    // Warm near-black. The difference from neutral grey is a couple of hundredths
    // per channel and it is the whole reason the panel reads as part of this game
    // rather than as a dialog dropped on top of it.
    c[ImGuiCol_WindowBg]        = ImVec4(0.086f, 0.055f, 0.063f, 0.980f);
    c[ImGuiCol_ChildBg]         = ImVec4(0.066f, 0.042f, 0.049f, 0.600f);
    c[ImGuiCol_PopupBg]         = ImVec4(0.075f, 0.048f, 0.055f, 0.985f);
    c[ImGuiCol_Border]          = Col(HEX_GOLD, 0.38f);
    c[ImGuiCol_BorderShadow]    = Col(HEX_BLACK, 0.0f);

    // ── Fields ───────────────────────────────────────────────────────────────
    c[ImGuiCol_FrameBg]         = ImVec4(0.100f, 0.100f, 0.120f, 0.900f);
    c[ImGuiCol_FrameBgHovered]  = ImVec4(0.160f, 0.120f, 0.140f, 0.950f);
    c[ImGuiCol_FrameBgActive]   = ImVec4(0.200f, 0.130f, 0.150f, 0.950f);

    // ── Anything that answers the mouse is crimson ───────────────────────────
    c[ImGuiCol_Button]          = Col(HEX_CRIMSON, 0.30f);
    c[ImGuiCol_ButtonHovered]   = Col(HEX_CRIMSON, 0.46f);
    c[ImGuiCol_ButtonActive]    = Col(HEX_CRIMSON, 0.60f);
    c[ImGuiCol_Header]          = Col(HEX_CRIMSON, 0.34f);
    c[ImGuiCol_HeaderHovered]   = Col(HEX_CRIMSON, 0.46f);
    c[ImGuiCol_HeaderActive]    = Col(HEX_CRIMSON, 0.58f);
    c[ImGuiCol_CheckMark]       = Col(HEX_CRIMSON, 1.00f);
    c[ImGuiCol_SliderGrab]      = Col(HEX_CRIMSON, 0.95f);
    c[ImGuiCol_SliderGrabActive]= Col(HEX_CRIMSON, 1.00f);
    c[ImGuiCol_ResizeGrip]      = Col(HEX_GOLD,    0.30f);
    c[ImGuiCol_ResizeGripHovered]= Col(HEX_GOLD,   0.55f);
    c[ImGuiCol_ResizeGripActive] = Col(HEX_GOLD,   0.85f);

    // ── Rules, bars and tabs ─────────────────────────────────────────────────
    c[ImGuiCol_Separator]         = Col(HEX_GOLD, 0.20f);
    c[ImGuiCol_SeparatorHovered]  = Col(HEX_GOLD, 0.45f);
    c[ImGuiCol_SeparatorActive]   = Col(HEX_GOLD, 0.70f);
    c[ImGuiCol_ScrollbarBg]       = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab]     = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TitleBg]           = ImVec4(0.075f, 0.048f, 0.055f, 1.0f);
    c[ImGuiCol_TitleBgActive]     = Col(HEX_CRIMSON, 0.26f);
    c[ImGuiCol_TitleBgCollapsed]  = ImVec4(0.075f, 0.048f, 0.055f, 0.85f);
    c[ImGuiCol_MenuBarBg]         = ImVec4(0.075f, 0.048f, 0.055f, 1.0f);
    c[ImGuiCol_Tab]               = ImVec4(0.100f, 0.065f, 0.075f, 1.0f);
    c[ImGuiCol_TabHovered]        = Col(HEX_CRIMSON, 0.46f);
    c[ImGuiCol_TabActive]         = Col(HEX_CRIMSON, 0.34f);
    c[ImGuiCol_TabUnfocused]      = ImVec4(0.090f, 0.058f, 0.066f, 1.0f);
    c[ImGuiCol_TabUnfocusedActive]= Col(HEX_CRIMSON, 0.22f);

    // ── Text ─────────────────────────────────────────────────────────────────
    // Warm off-white, not ImGui's flat grey; disabled is ash rather than a dimmer
    // grey, so a greyed-out control still belongs to the same palette.
    c[ImGuiCol_Text]            = Col(HEX_MIST_LIT, 1.00f);
    c[ImGuiCol_TextDisabled]    = Col(HEX_ASH,      0.70f);
    c[ImGuiCol_TextSelectedBg]  = Col(HEX_CRIMSON,  0.40f);
    c[ImGuiCol_DragDropTarget]  = Col(HEX_GOLD,     0.90f);
}

} // namespace kaidan::theme
