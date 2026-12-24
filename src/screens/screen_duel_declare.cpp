// screen_duel_declare.cpp: the windows that ask a player to declare something (an
// Attribute, a Type, a number or a Level, a card's name) and the notice that shows
// both players what was declared.
//
// The card window lists the player's own cards and the cards the opponent has shown
// in public, from engine::OwnDeckCards / SeenCards. The opponent's deck list is never
// read here: on a host or a test duel it is in this very process.
#include "screens/all_screens.hpp"
#include "screen_duel_internal.hpp"
#include "app.hpp"
#include "ui/theme.hpp"
#include "ui/fonts.hpp"
#include "ui/textures.hpp"
#include "ui/skin.hpp"
#include "card.hpp"
#include "card_db.hpp"
#include "duel_engine.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace kaidan {

namespace skin = ui::skin;
using theme::S;

namespace {

struct AttrLook { const char* name; const char* icon; uint32_t hex; };
constexpr AttrLook kAttr[7] = {
    { "EARTH",  "icons/attr_earth",  0x94703C }, { "WATER",  "icons/attr_water",  0x2F7FD0 },
    { "FIRE",   "icons/attr_fire",   0xCC342E }, { "WIND",   "icons/attr_wind",   0x2E9A56 },
    { "LIGHT",  "icons/attr_light",  0xD8B93A }, { "DARK",   "icons/attr_dark",   0x8A3BC0 },
    { "DIVINE", "icons/attr_divine", 0xD09A30 },
};
const char* TypeName(int bit) { return bit == 62 ? "Yokai" : bit < 32 ? card_decode::Race(1u << bit) : ""; }
int  Bits(uint64_t x) { int c = 0; for (; x; x &= x - 1) ++c; return c; }
using prompt::Body; using prompt::Label; using prompt::Mix; using prompt::FadeFrom; using prompt::Tile; using prompt::Thumb;

// A name as it is compared: lower case, accents off, hyphens as spaces, other marks gone.
std::string Plain(const char* s) {
    static const char* const kLatin1 = "aaaaaaaceeeeiiiidnooooo ouuuuyty";      // U+00E0..U+00FF
    static const char* const kLatinA =                                          // U+0100..U+017F
        "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllll"
        "lllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    std::string o;
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p) {
        unsigned char c = *p;
        if (c == 0xC3 && p[1] >= 0x80) { ++p; c = (unsigned char)kLatin1[*p & 0x1F]; }
        else if ((c == 0xC4 || c == 0xC5) && p[1] >= 0x80) { ++p; c = (unsigned char)kLatinA[(c - 0xC4) * 64 + (*p & 0x3F)]; }
        else if (c == 0xE2 && p[1] == 0x80 && p[2]) { p += 2; if (*p > 0x95) continue; c = ' '; }     // dashes; curly quotes go
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if (c == '-' || c == '/' || c == '_') c = ' ';
        if (std::strchr("'\".,:;!?()", c)) continue;
        if (c == ' ' && (o.empty() || o.back() == ' ')) continue;
        o += (char)c;
    }
    return o;
}
// How well a name answers what was typed: 0 the name itself, 1 starts with it, 2 a word
// does, 3 has it somewhere, 4 has every word of it, -1 not at all.
int Match(const std::string& name, const std::string& q, const std::vector<std::string>& words) {
    const size_t at = name.find(q);
    if (at == 0) return name.size() == q.size() ? 0 : 1;
    if (at != std::string::npos) return name.find(" " + q) != std::string::npos ? 2 : 3;
    if (words.size() < 2) return -1;
    for (const std::string& w : words) if (name.find(w) == std::string::npos) return -1;
    return 4;
}

struct NameRow { uint32_t code; std::string plain; };
struct ListRow { uint32_t code; const char* head; };         // head: a heading instead of a card

struct State {
    bool     open = false;
    float    t = 0.0f;                    // since it opened
    uint64_t mask = 0;                    // Attributes or Types ticked so far
    char     text[64] = {};
    std::string at_text;                  // the text the list was built for
    int      tab = 0, at_tab = -1;        // 0 everything, 1 yours, 2 your opponent's
    uint32_t gen = 0;                     // card list the names came from
    uint32_t pick = 0;
    bool     follow = false;              // bring the picked row into view
    std::vector<NameRow> own, seen, rest;
    std::vector<ListRow> rows;
    void Close() { *this = State{}; }
} g;

// The name to declare for a card: its own, or the one it is always treated as.
uint32_t NameFor(uint32_t code) {
    if (engine::Declarable(code)) return code;
    const Card* c = card_db::Find(code);
    return c && c->alias && engine::Declarable(c->alias) ? c->alias : 0;
}

void BuildNames() {
    g.own.clear(); g.seen.clear(); g.rest.clear();
    g.gen = card_db::Generation();
    auto has = [](const std::vector<NameRow>& v, uint32_t c) {
        for (const NameRow& r : v) if (r.code == c) return true;
        return false;
    };
    auto add = [&](std::vector<NameRow>& v, uint32_t code) {
        const uint32_t n = NameFor(code);
        const Card* c = n ? card_db::Find(n) : nullptr;
        if (c && !has(v, n)) v.push_back({ n, Plain(c->name.c_str()) });
    };
    const std::vector<uint32_t> mine = engine::OwnDeckCards();
    for (uint32_t c : mine) add(g.own, c);
    auto kind = [](uint32_t code) { const Card* c = card_db::Find(code); return !c || c->isMonster() ? 0 : c->isSpell() ? 1 : 2; };
    std::sort(g.own.begin(), g.own.end(), [&](const NameRow& a, const NameRow& b) {
        const int x = kind(a.code), y = kind(b.code);
        return x != y ? x < y : a.plain < b.plain; });
    // Theirs, newest first. One held by this side counts when it is not from this deck:
    // it was taken from them.
    const int me = engine::LocalSeat() & 1;
    for (const engine::SeenCard& s : engine::SeenCards())
        if (s.seat != me || std::find(mine.begin(), mine.end(), s.code) == mine.end()) add(g.seen, s.code);
    for (const Card* c : card_db::Search(SearchFilter{}, 1 << 30))
        if (c && engine::Declarable(c->id)) g.rest.push_back({ c->id, Plain(c->name.c_str()) });
    g.at_tab = -1;
}

void BuildRows() {
    if (g.at_tab == g.tab && g.at_text == g.text) return;
    const bool typed = g.at_text != g.text;
    g.at_tab = g.tab; g.at_text = g.text;
    g.rows.clear();
    const std::string q0 = Plain(g.text);
    const std::string q = q0.empty() || q0.back() != ' ' ? q0 : q0.substr(0, q0.size() - 1);
    std::vector<std::string> words;
    for (size_t i = 0; i < q.size(); ) { size_t e = q.find(' ', i); if (e == std::string::npos) e = q.size(); words.push_back(q.substr(i, e - i)); i = e + 1; }
    std::vector<uint32_t> listed;
    auto group = [&](const std::vector<NameRow>& v, const char* head, bool skip_listed) {
        std::vector<std::pair<int, const NameRow*>> hit;
        for (const NameRow& r : v) {
            const int m = q.empty() ? 0 : Match(r.plain, q, words);
            if (m < 0 || (skip_listed && std::find(listed.begin(), listed.end(), r.code) != listed.end())) continue;
            hit.push_back({ m, &r });
        }
        if (hit.empty()) return;
        if (!q.empty()) std::stable_sort(hit.begin(), hit.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second->plain < b.second->plain; });
        g.rows.push_back({ 0, head });
        for (const auto& h : hit) { g.rows.push_back({ h.second->code, nullptr }); if (skip_listed || &v != &g.rest) listed.push_back(h.second->code); }
    };
    if (g.tab != 2) group(g.own, "Your cards", false);
    if (g.tab != 1) group(g.seen, "Shown by your opponent", g.tab == 0);
    if (g.tab == 0 && !q.empty()) {
        std::sort(listed.begin(), listed.end());
        std::vector<std::pair<int, const NameRow*>> hit;
        for (const NameRow& r : g.rest) {
            const int m = Match(r.plain, q, words);
            if (m >= 0 && !std::binary_search(listed.begin(), listed.end(), r.code)) hit.push_back({ m, &r });
        }
        std::sort(hit.begin(), hit.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second->plain != b.second->plain ? a.second->plain < b.second->plain : a.second->code < b.second->code; });
        if (!hit.empty()) g.rows.push_back({ 0, "Every other card" });
        for (const auto& h : hit) g.rows.push_back({ h.second->code, nullptr });
    }
    if (typed) {                                   // Enter then declares the best answer
        g.pick = q.empty() || g.rows.size() < 2 ? 0 : g.rows[1].code;
        g.follow = true;
    }
}

const char* KindLine(const Card& c, char* buf, size_t n) {
    if (c.isMonster()) std::snprintf(buf, n, "%s  %s", card_decode::AttributeAll(c.attr_raw).c_str(), card_decode::RaceAll(c.race_raw).c_str());
    else               std::snprintf(buf, n, "%s", card_decode::SubtypeString(c).c_str());
    return buf;
}

// ── What was declared ────────────────────────────────────────────────────────
struct Notice { engine::Declared d; float t; };
std::deque<Notice> g_notices;
uint64_t g_notice_epoch = ~0ull;

std::string DeclaredText(const engine::Declared& d) {
    std::string s;
    auto add = [&](const char* w) { if (!w || !*w) return; if (!s.empty()) s += ", "; s += w; };
    switch (d.kind) {
        case engine::Declared::Attribute: for (int b = 0; b < 7; ++b) if (d.value >> b & 1) add(kAttr[b].name); break;
        case engine::Declared::Type:      for (int b = 0; b < 64; ++b) if (d.value >> b & 1) add(TypeName(b)); break;
        case engine::Declared::Name:      if (const Card* c = card_db::Find((uint32_t)d.value)) s = c->name; break;
        case engine::Declared::Level:     s = "Level " + std::to_string(d.value); break;
        case engine::Declared::Number:    s = std::to_string(d.value); break;
    }
    return s;
}

void DrawNotice(ImDrawList* dl, float cx, float cy, float max_w, float dt) {
    if (g_notices.empty()) return;
    Notice& n = g_notices.front();
    n.t += dt;
    const float hold = dfx::TossUp() ? 0.55f : g_notices.size() > 1 ? 0.75f : 1.55f, in = 0.18f, out = 0.38f;      // one waiting hurries it along, and so does a throw
    if (n.t > hold + out) { g_notices.pop_front(); return; }
    const float a = std::min(1.0f, n.t / in) * (1.0f - std::clamp((n.t - hold) / out, 0.0f, 1.0f));
    const float ease = 1.0f - (1.0f - std::min(1.0f, n.t / in)) * (1.0f - std::min(1.0f, n.t / in));
    const std::string what = DeclaredText(n.d);
    const bool mine = n.d.seat == (engine::LocalSeat() & 1);
    const char* who = engine::IsSpectator() ? "Declared" : mine ? "You declared" : "Your opponent declared";

    const bool card = n.d.kind == engine::Declared::Name;
    const float ph = card ? S(148.0f) : S(58.0f), pw = card ? ph * 59.0f / 86.0f : ph;
    int icons = 0;
    if (card) icons = 1;
    else if (n.d.kind == engine::Declared::Attribute) icons = Bits(n.d.value & 0x7F);
    else if (n.d.kind == engine::Declared::Level) icons = 1;
    const float iw = icons ? icons * pw + (icons - 1) * S(8.0f) + S(20.0f) : 0.0f;
    float ts = S(34.0f);
    float tw = Label()->CalcTextSizeA(ts, FLT_MAX, 0.0f, what.c_str()).x;
    const float room = max_w - iw;
    if (tw > room) { ts = std::max(S(15.0f), ts * room / tw); tw = std::min(room, Label()->CalcTextSizeA(ts, FLT_MAX, 0.0f, what.c_str()).x); }
    const float ws = S(16.0f), wt = S(2.2f);
    const float ww = skin::TrackedTextWidth(Body(), ws, who, wt);
    const float cw = std::max(tw, ww), th = ws + S(6.0f) + ts, w = iw + cw, h = std::max(icons ? ph : 0.0f, th);
    const float x0 = cx - w * 0.5f, y0 = cy - h * 0.5f + (1.0f - ease) * S(10.0f);

    dfx::DropShadow(dl, ImVec2(x0 - S(46.0f), y0 - S(20.0f)), ImVec2(x0 + w + S(46.0f), y0 + h + S(20.0f)), 0.0f, 0.0f, S(34.0f), 0.86f * a);
    const ImU32 white = IM_COL32(255, 255, 255, (int)(255.0f * a));
    float x = x0;
    if (card) {
        int cwx = 0, chx = 0;
        if (const ImTextureID tex = textures::GetScaled((uint32_t)n.d.value, (int)ph, &cwx, &chx))
            dl->AddImage(tex, ImVec2(x, y0 + (h - ph) * 0.5f), ImVec2(x + pw, y0 + (h + ph) * 0.5f), ImVec2(0, 0), ImVec2(1, 1), white);
    } else for (int b = 0, k = 0; b < 7 && k < icons; ++b) {
        const bool level = n.d.kind == engine::Declared::Level;
        if (!level && !(n.d.value >> b & 1)) continue;
        if (const ImTextureID tex = textures::GetUICrisp(level ? "icons/level_star" : kAttr[b].icon, ph))
            dl->AddImage(tex, ImVec2(x, y0 + (h - ph) * 0.5f), ImVec2(x + pw, y0 + (h + ph) * 0.5f), ImVec2(0, 0), ImVec2(1, 1), white);
        x += pw + S(8.0f); ++k;
    }
    const float tx = x0 + iw, ty = y0 + (h - th) * 0.5f;
    skin::TrackedText(dl, Body(), ws, ImVec2(icons ? tx : cx - ww * 0.5f, ty), theme::U32(mine ? theme::HEX_DP_GOLD : 0xE0807E, a), who, wt);
    skin::FitTextOneLine(dl, Label(), ts, ImVec2(icons ? tx : cx - tw * 0.5f, ty + ws + S(6.0f)), theme::U32(theme::HEX_DP_INK, a), what.c_str(), room + 1.0f, 0.5f);
}

} // namespace

bool ScreenDuel::DeclaredUp() { return !g_notices.empty(); }

// Fresh declarations: a line in the battle log and the notice over the field.
void ScreenDuel::RenderDeclared(ImDrawList* dl) {
    if (g_notice_epoch != engine::DuelEpoch()) { g_notice_epoch = engine::DuelEpoch(); g_notices.clear(); }
    for (const engine::Declared& d : engine::TakeDeclared()) {
        const std::string what = DeclaredText(d);
        if (what.empty()) continue;
        const Card* c = d.kind == engine::Declared::Name ? card_db::Find((uint32_t)d.value) : nullptr;
        PushLog("Declared " + what, !c ? 0 : c->isMonster() ? 1 : c->isSpell() ? 2 : 3, d.seat == (engine::LocalSeat() & 1) ? 1 : 2, c ? c->id : 0);
        // A script may repeat what the core has just said.
        if (!g_notices.empty() && g_notices.back().d.kind == d.kind && g_notices.back().d.seat == d.seat && g_notices.back().d.value == d.value) continue;
        if (g_notices.size() < 6) g_notices.push_back({ d, 0.0f });
    }
    DrawNotice(dl, mat_x_ + mat_w_ * 0.5f, mat_y_ + mat_h_ * 0.42f, mat_w_ * 0.72f, std::min(ImGui::GetIO().DeltaTime, 0.05f));
}

// The open declare window, if there is one.
bool ScreenDuel::RenderDeclare() {
    const bool num = engine::AwaitingNumber(), att = engine::AwaitingAttribute(), rac = engine::AwaitingRace(), dec = engine::AwaitingDeclare();
    if (!num && !att && !rac && !dec) { if (g.open) g.Close(); return false; }
    if (!g.open && Arriving()) return false;
    ImGuiIO& io = ImGui::GetIO();
    const bool fresh = !g.open;
    if (fresh) {
        g.open = true;
        if (dec) BuildNames();
    }
    g.t += std::min(io.DeltaTime, 0.05f);
    const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);

    // What there is to choose from, and the window it needs.
    const float pad = S(20.0f), gap = S(8.0f), head = prompt::HeadH(engine::AskingCard(), nullptr);
    std::vector<int> bits;                                       // the Attributes or Types on offer
    int cols = 1, rows = 1, count = 1, most = 0;                 // how many to pick; `most` when it may be more
    float tw = 0.0f, th = 0.0f, W = 0.0f, H = 0.0f;
    const bool level = num && engine::SelectHintDesc() == 567;
    const char* title = "Declare a card name";
    if (att) {
        count = engine::AttributeCount();
        most = engine::AttributeMax();
        title = most > 1 ? "Declare Attributes" : "Declare an Attribute";
        for (int b = 0; b < 7; ++b) if (engine::AttributeAvailable() >> b & 1) bits.push_back(b);
        cols = bits.size() <= 4 ? (int)bits.size() : 4;
        tw = S(112.0f); th = S(44.0f);
    } else if (rac) {
        count = engine::RaceCount();
        title = count > 1 ? "Declare Types" : "Declare a Type";
        for (int b = 0; b < 64; ++b) if ((engine::RaceAvailable() >> b & 1) && TypeName(b)[0]) bits.push_back(b);
        std::sort(bits.begin(), bits.end(), [](int a, int b) { return std::strcmp(TypeName(a), TypeName(b)) < 0; });
        cols = bits.size() <= 4 ? (int)bits.size() : bits.size() <= 12 ? 4 : 5;
        tw = S(118.0f); th = S(32.0f);
    } else if (num) {
        title = level ? "Declare a Level" : "Declare a number";
        const int n = engine::NumberCount();
        cols = n <= 6 ? n : 6;
        th = level ? S(66.0f) : S(54.0f);
        tw = S(62.0f);
        for (int i = 0; i < n; ++i) {
            char b[24]; std::snprintf(b, sizeof(b), "%llu", (unsigned long long)engine::NumberOption(i));
            tw = std::max(tw, Label()->CalcTextSizeA(S(24.0f), FLT_MAX, 0.0f, b).x + S(28.0f));
        }
    }
    most = std::max(most, count);
    const int n = num ? engine::NumberCount() : (int)bits.size();
    if (!dec && (n == 0 || (num ? false : Bits(att ? engine::AttributeAvailable() : engine::RaceAvailable()) < count))) return false;
    cols = std::max(1, cols);
    rows = (n + cols - 1) / cols;
    const int shown = std::min(rows, 7);                         // more than that scrolls
    const bool filter = rac && n > 10, confirm = most > 1 || count != 1;
    const float grid = shown * th + (shown - 1) * gap;
    const float bar = rows > shown ? S(14.0f) : 0.0f;
    if (dec) { W = S(720.0f); H = S(498.0f); }
    else {
        W = std::max(cols * tw + (cols - 1) * gap + bar + pad * 2.0f, S(380.0f));
        H = head + (filter ? S(44.0f) : 0.0f) + grid + (confirm ? S(52.0f) : 0.0f) + pad;
    }
    char have[40] = "";                                          // how many are picked, when it takes more than one
    if (confirm && most > count) std::snprintf(have, sizeof(have), "%d picked, %d to %d", Bits(g.mask), count, most);
    else if (confirm)            std::snprintf(have, sizeof(have), "%d / %d", Bits(g.mask), count);
    prompt::Win w;
    prompt::Begin(w, "##declare", W, H, ImVec2(mat_x_ + mat_w_ * 0.5f, mat_y_ + mat_h_ * 0.5f), title, have, engine::AskingCard(), nullptr);
    W = w.W; H = w.H;
    ImDrawList* dl = w.dl;
    const ImVec2 wp = w.p;
    const float fade = w.fade, top = w.top;
    effchoice_open_ = true;
    effchoice_x0_ = wp.x; effchoice_y0_ = wp.y; effchoice_x1_ = wp.x + W; effchoice_y1_ = wp.y + H;
    if (w.on_card) next_hover_ = engine::AskingCard();
    bool answered = false;

    if (!dec) {
        float y = top;
        std::string q;
        if (filter) {
            ImGui::SetCursorScreenPos(ImVec2(wp.x + pad, y));
            if (fresh) ImGui::SetKeyboardFocusHere();
            skin::DpTextField("##typefilter", g.text, sizeof(g.text), W - pad * 2.0f, S(34.0f), 0, "Type to narrow it down");
            y += S(44.0f);
            q = Plain(g.text);
            if (!q.empty()) {
                std::vector<int> hit;
                for (int pass = 0; pass < 2; ++pass)
                    for (int b : bits) { const size_t at = Plain(TypeName(b)).find(q); if (pass ? at != 0 && at != std::string::npos : at == 0) hit.push_back(b); }
                bits.swap(hit);
            }
        }
        const int m = num ? n : (int)bits.size();
        ImGui::SetCursorScreenPos(ImVec2(wp.x + pad, y));
        const bool scroll = rows > shown;
        ImDrawList* gl = dl; int gv0 = 0;
        if (scroll) { ImGui::BeginChild("##grid", ImVec2(W - pad * 2.0f, grid + S(2.0f))); gl = ImGui::GetWindowDrawList(); gv0 = gl->VtxBuffer.Size; }
        const ImVec2 o = ImGui::GetCursorScreenPos();
        const float inner = W - pad * 2.0f - bar;
        if (m == 0) gl->AddText(Body(), S(16.0f), ImVec2(o.x, o.y + S(6.0f)), theme::U32(theme::HEX_DP_MUTED), "No Type by that name.");
        for (int i = 0; i < m; ++i) {
            const int r = i / cols, in_row = std::min(cols, m - r * cols);
            // A short last row stands in the middle; a list in order of the alphabet fills from the left.
            const float rw = (rac ? cols : in_row) * (tw + gap) - gap;
            const float x = o.x + (inner - rw) * 0.5f + (i % cols) * (tw + gap);
            ImGui::SetCursorScreenPos(ImVec2(std::floor(x), std::floor(o.y + r * (th + gap))));
            ImGui::PushID(num ? i : bits[(size_t)i]);
            const uint64_t bit = num ? 0 : 1ull << bits[(size_t)i];
            const bool on = (g.mask & bit) != 0, first = !q.empty() && i == 0;
            ImVec2 a, b;
            bool hit = Tile("##t", tw, th, att ? kAttr[bits[(size_t)i]].hex : theme::HEX_DP_RED_T, on || first, a, b);
            if (first && enter) hit = true;
            ImGui::PopID();
            const float ga = ImGui::GetStyle().Alpha, my = (a.y + b.y) * 0.5f;
            const ImU32 ink = theme::U32(theme::HEX_DP_INK, ga);
            if (att) {
                const AttrLook& k = kAttr[bits[(size_t)i]];
                const float is = S(28.0f), ts = S(16.0f);
                const float lw = Label()->CalcTextSizeA(ts, FLT_MAX, 0.0f, k.name).x, x0 = a.x + S(8.0f);
                if (const ImTextureID tex = textures::GetUICrisp(k.icon, is))
                    gl->AddImage(tex, ImVec2(x0, my - is * 0.5f), ImVec2(x0 + is, my + is * 0.5f));
                const float left = x0 + is + S(5.0f), space = b.x - S(7.0f) - left;
                skin::FitTextOneLine(gl, Label(), ts, ImVec2(left + std::max(0.0f, (space - lw) * 0.5f), my - ts * 0.5f), ink, k.name, space);
            } else if (rac) {
                const char* nm = TypeName(bits[(size_t)i]);
                const float ts = S(15.0f), space = tw - S(10.0f), lw = std::min(space, Body()->CalcTextSizeA(ts, FLT_MAX, 0.0f, nm).x);
                skin::FitTextOneLine(gl, Body(), ts, ImVec2((a.x + b.x - lw) * 0.5f, my - ts * 0.5f), ink, nm, space);
            } else {
                char t[24]; std::snprintf(t, sizeof(t), "%llu", (unsigned long long)engine::NumberOption(i));
                const float ts = S(24.0f), lw = Label()->CalcTextSizeA(ts, FLT_MAX, 0.0f, t).x, ss = S(22.0f);
                if (level) if (const ImTextureID tex = textures::GetUICrisp("icons/level_star", ss))
                    gl->AddImage(tex, ImVec2((a.x + b.x - ss) * 0.5f, a.y + S(8.0f)), ImVec2((a.x + b.x + ss) * 0.5f, a.y + S(8.0f) + ss));
                gl->AddText(Label(), ts, ImVec2((a.x + b.x - lw) * 0.5f, level ? a.y + S(34.0f) : my - ts * 0.5f), ink, t);
            }
            if (!hit || answered) continue;
            if (num) { g.Close(); answered = true; engine::ChooseNumber(i); }
            else if (!confirm) { g.Close(); answered = true; if (att) engine::AnnounceAttribute((uint32_t)bit); else engine::AnnounceRace(bit); }
            else if (on) g.mask &= ~bit;
            else if (Bits(g.mask) < most) { g.mask |= bit; if (first) g.text[0] = '\0'; }
        }
        if (scroll) { if (fade < 1.0f) FadeFrom(gl, gv0, fade); ImGui::EndChild(); }
        if (confirm && !answered) {
            const int got = Bits(g.mask);
            char t[40];
            if (most > count) std::snprintf(t, sizeof(t), got ? "Declare  %d" : "Declare", got);
            else              std::snprintf(t, sizeof(t), "Declare  %d / %d", got, count);
            const bool ready = got >= count;
            ImGui::SetCursorScreenPos(ImVec2(wp.x + pad, wp.y + H - pad - S(34.0f)));
            if (!ready) ImGui::BeginDisabled();
            const uint64_t mask = g.mask;
            if (skin::DpButton("##declare_ok", t, W - pad * 2.0f, S(36.0f), true) && ready) {
                g.Close(); answered = true;
                if (att) engine::AnnounceAttribute((uint32_t)mask); else engine::AnnounceRace(mask);
            }
            if (!ready) ImGui::EndDisabled();
        }
    } else {
        if (g.gen != card_db::Generation()) BuildNames();
        const float rx = wp.x + W - pad - S(214.0f), lw = rx - S(18.0f) - (wp.x + pad);    // the picked card on the right, the list on the left
        ImGui::SetCursorScreenPos(ImVec2(wp.x + pad, top));
        if (fresh) ImGui::SetKeyboardFocusHere();
        skin::DpTextField("##cardname", g.text, sizeof(g.text), lw, S(36.0f), 0, "Type a card name");
        static const char* const kTabs[3] = { "All", "Yours", "Opponent's" };
        ImGui::SetCursorScreenPos(ImVec2(wp.x + pad, top + S(44.0f)));
        skin::DpSeg("##whose", kTabs, 3, &g.tab, S(28.0f), lw);
        BuildRows();

        // Up and Down walk the cards past the headings.
        const int step = (ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 1 : 0) - (ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? 1 : 0);
        if (step) {
            int at = -1;
            for (int i = 0; i < (int)g.rows.size(); ++i) if (g.pick && g.rows[(size_t)i].code == g.pick) { at = i; break; }
            for (int i = at < 0 ? (step > 0 ? 0 : -1) : at + step; i >= 0 && i < (int)g.rows.size(); i += step)
                if (g.rows[(size_t)i].code) { g.pick = g.rows[(size_t)i].code; g.follow = true; break; }
        }

        const float ly = top + S(80.0f), lh = wp.y + H - pad - ly, rh = S(48.0f), hh = S(26.0f);
        uint32_t over = 0, chosen = 0;
        ImGui::SetCursorScreenPos(ImVec2(wp.x + pad, ly));
        ImGui::BeginChild("##names", ImVec2(lw, lh));
        {
            ImDrawList* gl = ImGui::GetWindowDrawList();
            const int gv0 = gl->VtxBuffer.Size;
            const float cw = lw - S(14.0f), y0 = ImGui::GetCursorPosY(), view = ImGui::GetScrollY();
            float y = y0;
            for (const ListRow& row : g.rows) {
                const float h = row.head ? hh : rh;
                if (row.code && row.code == g.pick && g.follow) {
                    if (y - hh < view) ImGui::SetScrollY(y - y0 - hh); else if (y + h > view + lh) ImGui::SetScrollY(y + h - lh);
                    g.follow = false;
                }
                if (y + h < view - rh || y > view + lh + rh) { y += h; continue; }
                ImGui::SetCursorPos(ImVec2(0, y));
                const ImVec2 p = ImGui::GetCursorScreenPos();
                y += h;
                if (row.head) { gl->AddText(Body(), S(14.0f), ImVec2(p.x + S(2.0f), p.y + S(6.0f)), theme::U32(theme::HEX_DP_GOLD), row.head); continue; }
                const Card* c = card_db::Find(row.code);
                if (!c) continue;
                ImGui::PushID((int)(size_t)(&row - g.rows.data()));
                const bool hit = ImGui::InvisibleButton("##n", ImVec2(cw, h - S(3.0f)));
                const bool hot = ImGui::IsItemHovered(), on = row.code == g.pick;
                ImGui::PopID();
                if (hot) { over = row.code; ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
                if (hit) g.pick = row.code;
                if (hot && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) chosen = row.code;
                const ImVec2 q(p.x + cw, p.y + h - S(3.0f));
                gl->AddRectFilled(p, q, on ? theme::U32(theme::HEX_DP_RED_B, 0.80f) : hot ? theme::U32(theme::HEX_DP_RED_B, 0.38f) : theme::U32(theme::HEX_DP_FIELD, 0.70f), S(3.0f));
                const float ih = h - S(9.0f), iw = ih * 59.0f / 86.0f;
                Thumb(gl, row.code, ImVec2(p.x + S(4.0f), p.y + S(3.0f)), iw, ih);
                const float tx = p.x + iw + S(14.0f);
                char k[160];
                skin::FitTextOneLine(gl, Body(), S(16.0f), ImVec2(tx, p.y + S(6.0f)), theme::U32(theme::HEX_DP_INK), c->name.c_str(), q.x - S(8.0f) - tx, 0.72f);
                skin::FitTextOneLine(gl, Body(), S(13.0f), ImVec2(tx, p.y + S(25.0f)), theme::U32(theme::HEX_DP_MUTED), KindLine(*c, k, sizeof(k)), q.x - S(8.0f) - tx);
            }
            ImGui::SetCursorPos(ImVec2(0, y));
            ImGui::Dummy(ImVec2(1.0f, S(1.0f)));
            const bool typed = g.text[0] != '\0';
            const char* none = !g.rows.empty() ? nullptr
                             : typed ? "No card by that name can be declared here."
                             : g.tab == 2 ? "Your opponent has not shown a card you can declare yet."
                             : g.tab == 1 ? "None of your cards can be declared here."
                             : "Type a name to search every card.";
            if (none) { const ImVec2 p = ImGui::GetWindowPos(); gl->AddText(Body(), S(15.0f), ImVec2(p.x + S(2.0f), p.y + S(8.0f)), theme::U32(theme::HEX_DP_MUTED), none, nullptr, cw); }
            if (fade < 1.0f) FadeFrom(gl, gv0, fade);
        }
        ImGui::EndChild();

        // The card itself: the one picked, or the one pointed at until then.
        const uint32_t show = over ? over : g.pick;
        const float pw = S(214.0f), ph = pw * 86.0f / 59.0f;
        const Card* sc = show ? card_db::Find(show) : nullptr;
        if (sc) {
            next_hover_ = show;                                 // its text, in the panel on the left
            int iw = 0, ih = 0;
            if (const ImTextureID tex = textures::GetScaled(show, (int)ph, &iw, &ih)) dl->AddImage(tex, ImVec2(rx, top), ImVec2(rx + pw, top + ph));
            else dl->AddRectFilled(ImVec2(rx, top), ImVec2(rx + pw, top + ph), theme::U32(theme::HEX_DP_FIELD), S(3.0f));
        } else {
            dl->AddRectFilled(ImVec2(rx, top), ImVec2(rx + pw, top + ph), theme::U32(theme::HEX_DP_FIELD, 0.75f), S(3.0f));
            const char* t = "Pick a card";
            const float pick_w = Body()->CalcTextSizeA(S(16.0f), FLT_MAX, 0.0f, t).x;
            dl->AddText(Body(), S(16.0f), ImVec2(rx + (pw - pick_w) * 0.5f, top + ph * 0.5f - S(8.0f)), theme::U32(theme::HEX_DP_DIM), t);
        }
        // What the button will declare, which is the one picked.
        const Card* pc = g.pick ? card_db::Find(g.pick) : nullptr;
        const float by = wp.y + H - pad - S(38.0f), ny = top + ph + (by - top - ph) * 0.5f;
        const char* say = engine::DeclareRefused() ? "That name can't be declared here." : pc ? pc->name.c_str() : "";
        const float sw = std::min(pw, Body()->CalcTextSizeA(S(16.0f), FLT_MAX, 0.0f, say).x);
        skin::FitTextOneLine(dl, Body(), S(16.0f), ImVec2(rx + (pw - sw) * 0.5f, ny - S(8.0f)), theme::U32(engine::DeclareRefused() ? theme::HEX_DP_DANGER : theme::HEX_DP_INK), say, pw);
        ImGui::SetCursorScreenPos(ImVec2(rx, by));
        if (!pc) ImGui::BeginDisabled();
        if (skin::DpButton("##declare_ok", "Declare", pw, S(38.0f), true) && pc) chosen = g.pick;
        if (!pc) ImGui::EndDisabled();
        if (enter && pc) chosen = g.pick;
        if (chosen) {
            answered = true;
            engine::DeclareCard(chosen);
            if (!engine::DeclareRefused()) g.Close();           // a refusal keeps the search as it was
        }
    }
    prompt::End(w);
    return true;
}

} // namespace kaidan
