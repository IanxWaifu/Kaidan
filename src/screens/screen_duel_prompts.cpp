// screen_duel_prompts.cpp: the look every duel prompt shares (namespace prompt), and the
// small prompts themselves: Yes/No, a choice of effects, a battle position, an order of
// cards, the pause box. The card pickers are in screen_duel_browsers.cpp and the declare
// windows in screen_duel_declare.cpp; both are drawn with what is here.
#include "screens/all_screens.hpp"
#include "screen_duel_internal.hpp"
#include "app.hpp"
#include "ui/theme.hpp"
#include "ui/fonts.hpp"
#include "ui/textures.hpp"
#include "ui/skin.hpp"
#include "ui/settings_overlay.hpp"
#include "card.hpp"
#include "card_db.hpp"
#include "duel_engine.hpp"
#include "strings.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace kaidan {

namespace skin = ui::skin;
using theme::S;

namespace prompt {

ImFont* Body()  { return fonts::Body  ? fonts::Body  : ImGui::GetFont(); }
ImFont* Label() { return fonts::Label ? fonts::Label : ImGui::GetFont(); }
ImU32 Mix(uint32_t a, uint32_t b, float t, float al) {
    const ImVec4 x = theme::Col(a), y = theme::Col(b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, al));
}

void FadeFrom(ImDrawList* dl, int from, float k) {
    if (k >= 1.0f) return;
    for (int i = from; i < dl->VtxBuffer.Size; ++i) {
        ImU32& c = dl->VtxBuffer[i].col;
        c = (c & ~IM_COL32_A_MASK) | ((ImU32)((float)(c >> IM_COL32_A_SHIFT) * k) << IM_COL32_A_SHIFT);
    }
}

bool Tile(const char* id, float w, float h, uint32_t hex, bool on, ImVec2& a, ImVec2& b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    a = ImGui::GetCursorScreenPos(); b = ImVec2(a.x + w, a.y + h);
    const bool hit = ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hot = ImGui::IsItemHovered();
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float& lit = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID(), 0.0f);
    lit += ((on ? 1.0f : hot ? 0.62f : 0.0f) - lit) * std::min(1.0f, ImGui::GetIO().DeltaTime * 16.0f);
    const float ga = ImGui::GetStyle().Alpha, r = S(4.0f);
    dl->AddRectFilled(a, b, Mix(theme::HEX_DP_FIELD, hex, 0.42f * lit, ga), r);
    // Deeper toward its foot, inside the rounded corners.
    const ImU32 up = Mix(theme::HEX_DP_FIELD, hex, 0.62f * lit, 0.75f * lit * ga), dn = Mix(theme::HEX_DP_FIELD, hex, 0.62f * lit, 0.0f);
    dl->AddRectFilledMultiColor(ImVec2(a.x, a.y + r), ImVec2(b.x, b.y - r), up, up, dn, dn);
    dl->AddRect(a, b, Mix(theme::HEX_DP_GOLD, on ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_GOLD, 1.0f, (0.30f + 0.70f * lit) * ga), r, 0, S(1.0f + 0.8f * lit));
    return hit;
}

void Thumb(ImDrawList* dl, uint32_t code, const ImVec2& p, float w, float h) {
    int tw = 0, th = 0; float k = 1.0f;
    const ImTextureID tex = h > S(70.0f) ? textures::GetScaled(code, (int)h, &tw, &th) : textures::GetThumb(code, (int)h, &tw, &th, &k);
    if (!tex || k < 1.0f) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), theme::U32(theme::HEX_DP_FIELD), S(2.0f));
    if (tex) dl->AddImage(tex, p, ImVec2(p.x + w, p.y + h), ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(255.0f * k)));
}

std::string PickCount() {
    char t[48];
    const int got = engine::CardSelectProgress(), mn = engine::CardSelectMin(), mx = engine::CardSelectWanted(), sum = engine::CardSelectSumTarget();
    if (engine::CardSelectIsCounter())           std::snprintf(t, sizeof(t), "%d / %d", engine::CardSelectCounterMarked(), engine::CardSelectCounterGoal());
    else if (sum >= 0)                           std::snprintf(t, sizeof(t), "%d / %d total", engine::CardSelectSumPicked(), sum);
    else if (engine::CardSelectIsTribute())      std::snprintf(t, sizeof(t), "%d / %d", got, mn);
    // Picked one at a time by a script that never says how many it wants (it claims 1).
    else if (engine::CardSelectOneByOne() && mx <= 1) std::snprintf(t, sizeof(t), "%d picked", got);
    else if (mx > mn)                            std::snprintf(t, sizeof(t), "%d picked, %d to %d", got, mn, mx);
    else                                         std::snprintf(t, sizeof(t), "%d / %d", got, mn);
    return t;
}

// A count on its own dark plate: the number large, what it is out of beside it. The number
// jumps and the plate lights up whenever it changes.
struct Tally { int n = -1, frame = -100; float pop = 0.0f; };
static std::unordered_map<ImGuiID, Tally> g_tallies;
static size_t Lead(const char* t) { size_t n = 0; while (t[n] >= '0' && t[n] <= '9') ++n; return n; }
float CountW(const char* text) {
    const size_t n = Lead(text);
    const float rest = text[n] ? S(5.0f) + Body()->CalcTextSizeA(S(16.0f), FLT_MAX, 0.0f, text + n + (text[n] == ' ')).x : 0.0f;
    return S(20.0f) + Label()->CalcTextSizeA(S(22.0f), FLT_MAX, 0.0f, text, text + n).x + rest;
}
void Count(ImDrawList* dl, const char* id, const char* text, ImVec2 p) {
    Tally& t = g_tallies[ImHashStr(id)];
    const int now = ImGui::GetFrameCount(), v = std::atoi(text);
    if (t.frame < now - 20) t = Tally{};
    if (t.n >= 0 && t.n != v) t.pop = 1.0f;
    t.n = v; t.frame = now;
    t.pop = std::max(0.0f, t.pop - std::min(ImGui::GetIO().DeltaTime, 0.05f) / 0.45f);
    const float k = t.pop * t.pop * (3.0f - 2.0f * t.pop), h = CountH(), r = S(4.0f), fs = S(22.0f), rs = S(16.0f);
    const ImVec2 q(p.x + CountW(text), p.y + h);
    for (int i = 1; k > 0.0f && i <= 6; ++i) {                      // a soft light around it
        const float g = S(1.8f) * i;
        dl->AddRectFilled(ImVec2(p.x - g, p.y - g), ImVec2(q.x + g, q.y + g), theme::U32(theme::HEX_DP_GOLD_HI, 0.055f * k), r + g);
    }
    dl->AddRectFilled(p, q, Mix(theme::HEX_DP_FIELD, theme::HEX_DP_GOLD, 0.40f * k), r);
    dl->AddRect(p, q, Mix(theme::HEX_DP_GOLD, theme::HEX_DP_GOLD_HI, k, 0.75f + 0.25f * k), r, 0, S(1.2f));
    const size_t n = Lead(text);
    const float nw = Label()->CalcTextSizeA(fs, FLT_MAX, 0.0f, text, text + n).x, x = p.x + S(10.0f), my = (p.y + q.y) * 0.5f;
    if (text[n]) dl->AddText(Body(), rs, ImVec2(std::floor(x + nw + S(5.0f)), std::floor(my - rs * 0.5f)), theme::U32(theme::HEX_GOLD_PALE), text + n + (text[n] == ' '));
    // While it jumps it is drawn at its largest size and shrunk to fit, so it stays sharp.
    const float top = 1.5f, z = k > 0.0f ? top : 1.0f, to = (1.0f + (top - 1.0f) * k) / z;
    const int v0 = dl->VtxBuffer.Size;
    const ImVec2 c(x + nw * 0.5f, my);
    dl->AddText(Label(), fs * z, ImVec2(std::floor(c.x - nw * z * 0.5f), std::floor(my - fs * z * 0.5f)), Mix(theme::HEX_DP_INK, theme::HEX_DP_GOLD_HI, k), text, text + n);
    if (z > 1.0f)
        for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
            ImVec2& a = dl->VtxBuffer[i].pos;
            a = ImVec2(c.x + (a.x - c.x) * to, c.y + (a.y - c.y) * to);
        }
}

float HeadH(uint32_t card, const char* sub) { return S(card || (sub && *sub) ? 66.0f : 50.0f); }

// How long each window has been open, and the size it last had.
struct Seen { int frame = -100; ImGuiID what = 0; float t = 0.0f, W = 0.0f, H = 0.0f; };
static std::unordered_map<ImGuiID, Seen> g_wins;

void Begin(Win& w, const char* id, float W, float H, ImVec2 centre, const char* title, const char* right, uint32_t card, const char* sub) {
    const ImGuiIO& io = ImGui::GetIO();
    W = std::floor(std::min(W, io.DisplaySize.x - S(16.0f)));
    H = std::floor(std::min(H, io.DisplaySize.y - S(16.0f)));
    Seen& s = g_wins[ImHashStr(id)];
    const int now = ImGui::GetFrameCount();
    const ImGuiID what = ImHashStr(sub ? sub : "", 0, ImHashStr(title ? title : ""));
    w.fresh = s.frame != now - 1;
    w.anew = s.frame < now - 20 || s.what != what;        // not between the picks of one selection
    if (w.fresh) s = Seen{};
    s.what = what;
    s.frame = now;
    s.t += std::min(io.DeltaTime, 0.05f);
    w.W = W; w.H = H; w.fade = std::min(1.0f, s.t / 0.14f);

    if (w.fresh) ImGui::SetNextWindowPos(ImVec2(std::floor(centre.x - W * 0.5f), std::floor(std::max(S(8.0f), centre.y - H * 0.5f))));
    else if (s.W != W || s.H != H) {                                 // the next question needs another size: it stays about the same middle
        if (const ImGuiWindow* iw = ImGui::FindWindowByName(id))
            ImGui::SetNextWindowPos(ImVec2(std::floor(iw->Pos.x + (s.W - W) * 0.5f), std::floor(std::max(S(8.0f), iw->Pos.y + (s.H - H) * 0.5f))));
    }
    s.W = W; s.H = H;
    ImGui::SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, S(10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, theme::Col(theme::HEX_DP_GOLD, 0.35f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, theme::Col(theme::HEX_DP_GOLD, 0.60f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, theme::Col(theme::HEX_DP_GOLD_HI, 0.80f));
    // It can be dragged aside to see the field.
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
    if (w.fresh) ImGui::SetWindowFocus();
    ImDrawList* dl = w.dl = ImGui::GetWindowDrawList();
    w.p = ImGui::GetWindowPos();
    w.v0 = dl->VtxBuffer.Size;
    dl->PushClipRectFullScreen();
    dfx::DropShadow(dl, w.p, ImVec2(w.p.x + W, w.p.y + H), 0.0f, S(6.0f), S(18.0f), 0.55f);
    dl->PopClipRect();
    skin::DpPanel(dl, w.p, ImVec2(w.p.x + W, w.p.y + H));

    w.top = w.p.y + (title ? HeadH(card, sub) : kPad());
    w.on_card = false;
    if (!title) return;
    // The card that asks, then what it asks for.
    float hx = w.p.x + kPad();
    const float hy = w.p.y + S(12.0f);
    const bool two = card || (sub && *sub);
    if (card) {
        const ImVec2 a(hx, hy), b(hx + S(30.0f), hy + S(43.7f));
        Thumb(dl, card, a, b.x - a.x, b.y - a.y);
        w.on_card = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(a, b);
        hx += S(42.0f);
    }
    const float room = W - (hx - w.p.x) - kPad();
    const float cw = right && *right ? CountW(right) : 0.0f, left = room - (cw > 0.0f ? cw + S(14.0f) : 0.0f);
    if (cw > 0.0f) Count(dl, id, right, ImVec2(std::floor(w.p.x + W - kPad() - cw), std::floor(hy + S(two ? 7.0f : 0.0f))));
    ImGui::SetCursorScreenPos(ImVec2(hx, hy + S(two ? 2.0f : 5.0f)));
    skin::DpSectionHead(left, title, nullptr);
    if (two) {
        const Card* c = card ? card_db::Find(card) : nullptr;
        const char* line = sub && *sub ? sub : c ? c->name.c_str() : "";
        skin::FitTextOneLine(dl, Body(), S(17.0f), ImVec2(hx, hy + S(24.0f)), theme::U32(theme::HEX_DP_INK, 0.92f), line, left, 0.75f);
    }
}

void End(Win& w) {
    FadeFrom(w.dl, w.v0, w.fade);
    ImGui::End();
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(4);
}

Flow Lay(const std::vector<int>& groups, float cw, float ch, float gap, float between, float label, int across) {
    Flow f;
    f.step = cw + gap;
    float x = 0.0f;
    for (int n : groups) {
        if (n > 0 && x > 0.0f) x += between - gap;
        f.heads.push_back(ImVec2(x, 0.0f));
        for (int i = 0; i < n; ++i, x += f.step) { f.at.push_back(ImVec2(x, label)); f.w = x + cw; }
    }
    const float room = across * f.step - gap;
    f.more = f.w > room + 1.0f;
    f.shown = std::min(f.w, room);
    f.h = label + ch;
    f.view = f.h + S(4.0f) + (f.more ? S(16.0f) : 0.0f);
    return f;
}
float FlowW(const Flow& f) { return std::max(f.shown, S(380.0f)) + kPad() * 2.0f; }

ImVec2 BeginFlow(Win& w, const Flow& f, const char* id) {
    const float in = w.W - kPad() * 2.0f;
    ImGui::SetCursorScreenPos(ImVec2(w.p.x + kPad() - S(2.0f), w.top));
    ImGui::BeginChild(id, ImVec2(in + S(4.0f), f.view), 0, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);   // a little over, for the rims
    w.fv0 = ImGui::GetWindowDrawList()->VtxBuffer.Size;
    // The wheel moves the row a card at a time, gliding there.
    float& to = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("##to"), -1.0f);
    if (w.anew) { ImGui::SetScrollX(0.0f); to = -1.0f; }
    const float wheel = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) ? ImGui::GetIO().MouseWheel : 0.0f;
    const float now = ImGui::GetScrollX(), most = ImGui::GetScrollMaxX();
    if (wheel != 0.0f) to = std::clamp((to < 0.0f ? now : to) - wheel * f.step, 0.0f, most);
    else if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) to = -1.0f;                          // the bar is being dragged
    if (to >= 0.0f) {
        const float left = to - now;
        if (std::fabs(left) <= 1.0f) { ImGui::SetScrollX(to); to = -1.0f; }
        else {
            const float go = left * std::min(1.0f, ImGui::GetIO().DeltaTime * 18.0f);
            ImGui::SetScrollX(now + (std::fabs(go) < 1.0f ? (left > 0.0f ? 1.0f : -1.0f) : go));
        }
    }
    const ImVec2 o = ImGui::GetCursorScreenPos();
    return ImVec2(std::floor(o.x + S(2.0f) + std::max(0.0f, (in - f.w) * 0.5f)), std::floor(o.y + S(2.0f)));
}
void EndFlow(Win& w, const Flow& f, ImVec2 o) {
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(f.w + S(2.0f), f.h));
    FadeFrom(ImGui::GetWindowDrawList(), w.fv0, w.fade);
    ImGui::EndChild();
}
void GroupHead(const char* text, ImVec2 p, float w) {
    // It stays in sight while its cards go by.
    const float tw = Body()->CalcTextSizeA(S(16.0f), FLT_MAX, 0.0f, text).x, left = ImGui::GetWindowPos().x + S(2.0f);
    p.x = std::max(p.x, std::min(left, p.x + w - tw));
    skin::FitTextOneLine(ImGui::GetWindowDrawList(), Body(), S(16.0f), p, theme::U32(theme::HEX_DP_GOLD_HI), text, w);
}

int Foot(Win& w, const char* first, const char* second, bool first_ready) {
    const float h = S(38.0f), gap = S(12.0f), y = w.p.y + w.H - kPad() - h, in = w.W - kPad() * 2.0f;
    const int n = (first ? 1 : 0) + (second ? 1 : 0);
    if (!n) return 0;
    const float bw = std::min(S(230.0f), (in - gap * (n - 1)) / n);
    float x = w.p.x + (w.W - bw * n - gap * (n - 1)) * 0.5f;
    int hit = 0;
    if (first) {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        if (!first_ready) ImGui::BeginDisabled();
        if (skin::DpButton("##first", first, bw, h, true) && first_ready) hit = 1;
        if (!first_ready) ImGui::EndDisabled();
        x += bw + gap;
    }
    if (second) {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        if (skin::DpButton("##second", second, bw, h, false)) hit = 2;
    }
    return hit;
}
float FootH() { return S(38.0f) + S(14.0f) + kPad(); }

} // namespace prompt

namespace {

// Text over several lines, and the height it takes.
float TextH(ImFont* f, float size, const char* s, float w) { return f->CalcTextSizeA(size, FLT_MAX, w, s).y; }

// Some system questions carry %ls where the card's name goes.
std::string Question(uint64_t desc, const Card* c) {
    std::string q = strings::GetDesc(desc);
    for (size_t at; (at = q.find("%ls")) != std::string::npos; ) q.replace(at, 3, c ? c->name : std::string("this card"));
    while (!q.empty() && (unsigned char)q.back() <= ' ') q.pop_back();
    return q;
}

} // namespace

// The box that holds a duel still. Opened by holding the left button beside the mat.
void ScreenDuel::RenderEffectPrompt(App& app) {
    (void)app;
    if (!effect_prompt_) return;
    prompt::Win w;
    prompt::Begin(w, "##effectprompt", S(320.0f), S(50.0f) + prompt::FootH(), ImVec2(mat_x_ + mat_w_ * 0.5f, ImGui::GetIO().DisplaySize.y * 0.22f), "Duel paused", nullptr, 0, nullptr);
    if (prompt::Foot(w, "Resume", nullptr, true)) effect_prompt_ = false;
    prompt::End(w);
}

// A question about a card waits for the card: no window opens over a Summon that is still
// playing, nor over the first moment of it standing there.
bool ScreenDuel::Arriving() {
    const int now = ImGui::GetFrameCount();
    if (arrive_frame_ == now) return arrive_left_ > 0.0f;
    if (arrive_frame_ != now - 1) arrive_left_ = arrive_for_ = 0.0f;
    arrive_frame_ = now;
    bool on = ritual_cutin_t_ >= 0.0f || fusion_cutin_t_ >= 0.0f || synchro_cutin_t_ >= 0.0f || link_cutin_t_ >= 0.0f || xyz_cutin_t_ >= 0.0f || own_cutin_on_ || dfx::ArrivalOn();
    for (const MoveAnim& m : move_anims_) on |= m.dst_loc == 0x04 && !m.ghost && !m.under && m.t < m.dur;
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.1f);
    arrive_for_ = on ? arrive_for_ + dt : 0.0f;
    if (on && arrive_for_ < 6.0f) arrive_left_ = 0.30f;            // never for good, whatever is stuck
    else arrive_left_ = std::max(0.0f, arrive_left_ - dt);
    return arrive_left_ > 0.0f;
}

// Yes/No, a choice of effects, a battle position.
void ScreenDuel::RenderEffectChoices(App& app) {
    (void)app;
    bool yn = engine::AwaitingEffectYN();
    // Dev captures: KAIDAN_DEV_EFFYN=<text> shows the Yes/No prompt with that text.
    static const char* s_dev_yn = std::getenv("KAIDAN_DEV_EFFYN");
    if (s_dev_yn && *s_dev_yn) yn = true;
    const bool opt = engine::AwaitingOption(), pos = engine::AwaitingPosition();
    if (!yn && !opt && !pos) { effchoice_open_ = false; return; }

    // Still the open question, so the field keeps out of it, but with no window yet.
    if (Arriving()) {
        effchoice_open_ = true;
        effchoice_x0_ = effchoice_y0_ = 0.0f; effchoice_x1_ = effchoice_y1_ = -1.0f;
        return;
    }

    // A right-click anywhere answers No. The other two need an answer of their own.
    if (yn && !log_ate_rmb_ && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        engine::AnswerEffectYN(false);
        effchoice_open_ = false;
        return;
    }
    const ImVec2 mid(mat_x_ + mat_w_ * 0.5f, mat_y_ + mat_h_ * 0.5f);
    const float pad = prompt::kPad();
    // Where the window is, so a press inside it is not taken for the field's.
    auto publish = [&](const prompt::Win& w) {
        effchoice_open_ = true;
        effchoice_x0_ = w.p.x; effchoice_y0_ = w.p.y; effchoice_x1_ = w.p.x + w.W; effchoice_y1_ = w.p.y + w.H;
    };
    prompt::Win w;

    if (pos) {
        const uint32_t code = engine::PositionCode();
        const uint8_t mask = engine::PositionMask();
        struct Pos { uint8_t bit; const char* name; bool side, down; };
        static const Pos kAll[4] = { { 0x1, "Attack", false, false }, { 0x4, "Defense", true, false }, { 0x8, "Face-down Defense", true, true }, { 0x2, "Face-down Attack", false, true } };
        Pos it[4]; int n = 0;
        for (const Pos& p : kAll) if (mask & p.bit) it[n++] = p;
        if (n == 0) { effchoice_open_ = false; return; }
        const float box = S(118.0f), in = S(10.0f), tw = box + in * 2.0f, th = box + in * 2.0f + S(26.0f), gap = S(10.0f);
        const float row = n * tw + (n - 1) * gap;
        prompt::Begin(w, "##positionpicker", std::max(row, S(300.0f)) + pad * 2.0f, prompt::HeadH(code, nullptr) + th + pad, mid, "Choose a battle position", nullptr, code, nullptr);
        publish(w);
        if (w.on_card) next_hover_ = code;
        for (int i = 0; i < n; ++i) {
            ImGui::SetCursorScreenPos(ImVec2(std::floor(w.p.x + (w.W - row) * 0.5f + i * (tw + gap)), w.top));
            ImGui::PushID(i);
            ImVec2 a, b;
            const bool hit = prompt::Tile("##pos", tw, th, theme::HEX_DP_RED_T, false, a, b);
            ImGui::PopID();
            int iw = 0, ih = 0;
            const ImTextureID tex = it[i].down ? CardBack(box, &iw, &ih) : textures::GetScaled(code, (int)box, &iw, &ih);
            const ImVec2 c0(a.x + in, a.y + in), c1(c0.x + box, c0.y + box);
            if (tex) { if (it[i].side) DrawCardFitRotated(w.dl, tex, iw, ih, c0, c1); else DrawCardFit(w.dl, tex, iw, ih, c0, c1); }
            const float ts = S(17.0f), lw = std::min(tw - S(12.0f), prompt::Body()->CalcTextSizeA(ts, FLT_MAX, 0.0f, it[i].name).x);
            skin::FitTextOneLine(w.dl, prompt::Body(), ts, ImVec2((a.x + b.x - lw) * 0.5f, c1.y + S(9.0f)), theme::U32(theme::HEX_DP_INK), it[i].name, tw - S(12.0f));
            if (hit) { engine::ChoosePosition(it[i].bit); break; }
        }
        prompt::End(w);
        return;
    }

    if (yn) {
        const uint32_t own = engine::EffectYNCode(), code = own ? own : engine::AskingCard();
        const Card* c = code ? card_db::Find(code) : nullptr;
        std::string q = s_dev_yn && *s_dev_yn ? std::string(s_dev_yn) : Question(engine::EffectYNDesc(), c);
        if (c && q == c->name) q.clear();
        // With a question of its own the card's name is only a caption to it.
        const char* head = c ? (own ? "Use this effect?" : "Your call") : nullptr;
        if (!c && q.empty()) q = "Go ahead?";
        const float ns = S(q.empty() ? 20.0f : 16.0f);
        // The card on the left and the question beside it. It keeps small, to leave the field in
        // sight, and only a long question makes it wider.
        const float iw = c ? S(64.0f) : 0.0f, ih = iw * 86.0f / 59.0f, qs = S(17.0f);
        const float tx = pad + (c ? iw + S(14.0f) : 0.0f);
        float W = S(c ? 364.0f : 320.0f);
        if (!q.empty() && TextH(prompt::Body(), qs, q.c_str(), W - tx - pad) > qs * 5.5f) W = S(450.0f);
        const float room = W - tx - pad;
        const float text = (c ? S(50.0f) : 0.0f) + (q.empty() ? 0.0f : TextH(prompt::Body(), qs, q.c_str(), room));
        prompt::Begin(w, "##effectyn", W, pad + std::max(ih, text) + prompt::FootH(), mid, nullptr, nullptr, 0, nullptr);
        publish(w);
        const float x = w.p.x + tx, y = w.p.y + pad;
        if (c) {
            const ImVec2 a(w.p.x + pad, y), b(a.x + iw, a.y + ih);
            prompt::Thumb(w.dl, code, a, iw, ih);
            if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(a, b)) next_hover_ = code;
        }
        if (head) {
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            skin::DpSectionHead(room, head);
            skin::FitTextOneLine(w.dl, prompt::Body(), ns, ImVec2(x, y + S(26.0f)), theme::U32(q.empty() ? theme::HEX_DP_INK : theme::HEX_DP_MUTED), c->name.c_str(), room, 0.75f);
        }
        if (!q.empty()) w.dl->AddText(prompt::Body(), qs, ImVec2(x, y + (c ? S(50.0f) : 0.0f)), theme::U32(theme::HEX_DP_INK), q.c_str(), nullptr, room);
        const int hit = prompt::Foot(w, "Yes", "No", true);
        prompt::End(w);
        if (hit) engine::AnswerEffectYN(hit == 1);
        return;
    }

    // One row for each effect, as tall as its words need.
    const uint32_t code = engine::AskingCard();
    const Card* c = code ? card_db::Find(code) : nullptr;
    const int n = engine::OptionCount();
    const float in = S(14.0f), ts = S(17.0f), gap = S(6.0f), foot = S(14.0f);
    float W = S(364.0f), room = 0.0f, all = 0.0f;
    std::vector<std::string> text; std::vector<float> rh;
    for (int i = 0; i < n; ++i) {
        text.push_back(Question(engine::OptionDesc(i), c));
        if (text.back().empty()) text.back() = "Effect " + std::to_string(i + 1);
        room = W - pad * 2.0f - in * 2.0f - S(12.0f);
        if (TextH(prompt::Body(), ts, text.back().c_str(), room) > ts * 3.5f) W = S(450.0f);     // long ones get more room
    }
    room = W - pad * 2.0f - in * 2.0f - S(12.0f);
    for (int i = 0; i < n; ++i) {
        rh.push_back(std::max(S(35.0f), TextH(prompt::Body(), ts, text[(size_t)i].c_str(), room) + S(16.0f)));
        all += rh.back() + (i ? gap : 0.0f);
    }
    const float most = ImGui::GetIO().DisplaySize.y * 0.62f, view = std::min(all, most);
    prompt::Begin(w, "##effectchoices", W, prompt::HeadH(c ? code : 0, nullptr) + view + foot, mid, "Choose an effect", nullptr, c ? code : 0, nullptr);
    publish(w);
    if (w.on_card) next_hover_ = code;
    ImGui::SetCursorScreenPos(ImVec2(w.p.x + pad, w.top));
    ImGui::BeginChild("##rows", ImVec2(W - pad * 2.0f, view + S(1.0f)));
    ImDrawList* gl = ImGui::GetWindowDrawList();
    const int gv0 = gl->VtxBuffer.Size;
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float rw = W - pad * 2.0f - (all > view ? S(16.0f) : 0.0f);
    float y = o.y;
    int hit = -1;
    for (int i = 0; i < n; ++i) {
        ImGui::SetCursorScreenPos(ImVec2(o.x, std::floor(y)));
        ImGui::PushID(i);
        ImVec2 a, b;
        if (prompt::Tile("##opt", rw, rh[(size_t)i], theme::HEX_DP_RED_T, false, a, b)) hit = i;
        ImGui::PopID();
        const float h = TextH(prompt::Body(), ts, text[(size_t)i].c_str(), room);
        gl->AddText(prompt::Body(), ts, ImVec2(a.x + in, (a.y + b.y - h) * 0.5f), theme::U32(theme::HEX_DP_INK), text[(size_t)i].c_str(), nullptr, room);
        y += rh[(size_t)i] + gap;
    }
    prompt::FadeFrom(gl, gv0, w.fade);
    ImGui::EndChild();
    prompt::End(w);
    if (hit >= 0) engine::ChooseOption(hit);
}

// The order of a few cards (MSG_SORT_CARD, MSG_SORT_CHAIN): drag them into place.
void ScreenDuel::RenderSort() {
    static std::vector<int> s_order;              // the card standing in each place
    static std::vector<int> s_first;              // as it was asked
    static std::vector<ImVec2> s_at;              // where each card is drawn, from the first place
    static int s_held = -1;
    static ImVec2 s_grab;
    // It waits for the cards to be turned over, so they are seen before they are ordered.
    const int n = engine::AwaitingSort() && reveal_t_ < 0.0f && !Arriving() ? engine::SortCount() : 0;
    if (n <= 0) { s_order.clear(); s_held = -1; return; }

    const bool chain = engine::SortIsChain();
    const float cw = S(96.0f), ch = cw * 86.0f / 59.0f, gap = S(12.0f), pad = prompt::kPad(), line = ch + S(30.0f);
    const int cols = std::min(n, 7), rows = (n + cols - 1) / cols;
    auto place = [&](int i) {
        const int r = i / cols, in_row = std::min(cols, n - r * cols);
        return ImVec2((cols - in_row) * (cw + gap) * 0.5f + (i % cols) * (cw + gap), r * line);
    };
    if ((int)s_order.size() != n) {
        s_order.resize((size_t)n);
        for (int i = 0; i < n; ++i) s_order[(size_t)i] = i;
        // Cards of the Deck stand as they lie in it, the top one first.
        if (!chain) std::stable_sort(s_order.begin(), s_order.end(), [](int a, int b) { return engine::SortCardSequence(a) > engine::SortCardSequence(b); });
        s_first = s_order; s_held = -1;
        s_at.assign((size_t)n, ImVec2());
        for (int i = 0; i < n; ++i) s_at[(size_t)s_order[(size_t)i]] = place(i);
    }
    const float grid = cols * cw + (cols - 1) * gap;
    const char* say = chain ? "Drag the cards. The first one activates first." : "Drag the cards. The first one lies nearest the top of the Deck.";
    prompt::Win w;
    prompt::Begin(w, "##sortcards", std::max(grid, S(460.0f)) + pad * 2.0f, prompt::HeadH(0, say) + rows * line - S(4.0f) + prompt::FootH(),
                  ImVec2(mat_x_ + mat_w_ * 0.5f, mat_y_ + mat_h_ * 0.5f), "Set the order", nullptr, 0, say);
    effchoice_open_ = true;
    effchoice_x0_ = w.p.x; effchoice_y0_ = w.p.y; effchoice_x1_ = w.p.x + w.W; effchoice_y1_ = w.p.y + w.H;
    const ImVec2 o(std::floor(w.p.x + (w.W - grid) * 0.5f), w.top);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float step = std::min(1.0f, ImGui::GetIO().DeltaTime * 14.0f);

    // Where they go, and which it is.
    for (int i = 0; i < n; ++i) {
        const ImVec2 p = place(i);
        const ImVec2 a(o.x + p.x, o.y + p.y), b(a.x + cw, a.y + ch);
        w.dl->AddRectFilled(a, b, theme::U32(theme::HEX_DP_FIELD, 0.80f), S(4.0f));
        char t[32];
        const char* end = n < 2 ? "" : i == 0 ? (chain ? "First" : "Top") : i == n - 1 ? (chain ? "Last" : "Bottom") : "";
        if (*end) std::snprintf(t, sizeof(t), "%d  %s", i + 1, end); else std::snprintf(t, sizeof(t), "%d", i + 1);
        const float lw = prompt::Body()->CalcTextSizeA(S(15.0f), FLT_MAX, 0.0f, t).x;
        w.dl->AddText(prompt::Body(), S(15.0f), ImVec2((a.x + b.x - lw) * 0.5f, b.y + S(5.0f)), theme::U32(*end ? theme::HEX_DP_GOLD : theme::HEX_DP_MUTED), t);
    }
    if (s_held >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) s_held = -1;
    if (s_held >= 0) {
        ImVec2& at = s_at[(size_t)s_held];
        at = ImVec2(mouse.x - s_grab.x - o.x, mouse.y - s_grab.y - o.y);
        int to = 0; float best = FLT_MAX;
        for (int i = 0; i < n; ++i) { const ImVec2 p = place(i); const float dx = p.x - at.x, dy = p.y - at.y, d = dx * dx + dy * dy; if (d < best) { best = d; to = i; } }
        const int from = (int)(std::find(s_order.begin(), s_order.end(), s_held) - s_order.begin());
        if (to != from) { s_order.erase(s_order.begin() + from); s_order.insert(s_order.begin() + to, s_held); }
    }
    // The one in hand last: it lies over the others.
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < n; ++i) {
            const int c = s_order[(size_t)i];
            if ((c == s_held) != (pass == 1)) continue;
            ImVec2& at = s_at[(size_t)c];
            if (c != s_held) { const ImVec2 p = place(i); at.x += (p.x - at.x) * step; at.y += (p.y - at.y) * step; }
            const uint32_t code = engine::SortCardCode(c);
            const ImVec2 a(o.x + at.x, o.y + at.y), b(a.x + cw, a.y + ch);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(c);
            ImGui::InvisibleButton("##card", ImVec2(cw, ch));
            const bool hot = ImGui::IsItemHovered() || c == s_held;
            if (ImGui::IsItemActivated()) { s_held = c; s_grab = ImVec2(mouse.x - a.x, mouse.y - a.y); }
            ImGui::PopID();
            if (hot) { ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); if (code) next_hover_ = code; }
            if (c == s_held) dfx::DropShadow(w.dl, a, b, 0.0f, S(5.0f), S(14.0f), 0.60f);
            prompt::Thumb(w.dl, code, a, cw, ch);
            if (hot) w.dl->AddRect(a, b, theme::U32(theme::HEX_DP_GOLD_HI), S(4.0f), 0, S(2.0f));
        }

    const int hit = prompt::Foot(w, "Confirm", s_order != s_first ? "Reset" : nullptr, true);
    prompt::End(w);
    if (hit == 2) s_order = s_first;
    if (hit == 1) {
        std::vector<int> rank;                    // left empty, they stay as they are
        if (s_order != s_first) { rank.resize((size_t)n); for (int i = 0; i < n; ++i) rank[(size_t)s_order[(size_t)i]] = i; }
        s_order.clear(); s_held = -1;
        engine::ChooseSortOrder(rank);
    }
}

} // namespace kaidan
