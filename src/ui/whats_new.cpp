#include "ui/whats_new.hpp"
#include "ui/changelog.hpp"
#include "ui/theme.hpp"
#include "ui/skin.hpp"
#include "ui/fonts.hpp"
#include "ui/textures.hpp"
#include "ui/signature_fx.hpp"
#include "net/repo_sync.hpp"
#include "card.hpp"
#include "card_db.hpp"
#include "util/open_path.hpp"
#include "prefs.hpp"
#include "strings.hpp"
#include "updater.hpp"
#include "version.hpp"

#include "imgui_internal.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace kaidan::ui::whats_new {
namespace rs = net::repo_sync;
using rs::CardChange;

static inline float S(float px) { return theme::S(px); }

// ── What was brought ─────────────────────────────────────────────────────────
struct Entry {
    long long   when = 0;            // seconds since 1970
    std::string repo;                // as the player sees it
    bool        fresh = false;       // the whole repository was new
    int         total = 0;           // cards it holds, for a fresh one
    int         removed = 0, files = 0;
    std::vector<CardChange> cards;   // new ones first
};
static std::vector<Entry> s_log;     // newest last
static std::vector<Entry> s_news;    // brought this session and not yet looked at
static bool   s_updated = false;     // the game itself is newer than last time
static bool   s_played = false;      // not the first time it runs here
static bool   s_open = false, s_cards = false;
static double s_news_t0 = -1.0;      // since the corner first showed it
static const size_t kKeep = 24, kKeepCards = 400, kKeepText = 3000000;

// New cards first, then those with a new cut-in, then the rest.
static bool IsNew(const CardChange& c)     { return (c.what & rs::kCardNew) != 0; }
static bool HasCutIn(const CardChange& c)  { return (c.what & rs::kCardCutIn) != 0; }
static bool IsChanged(const CardChange& c) { return !IsNew(c) && (c.what & ~rs::kCardCutIn) != 0; }
static int  Rank(const CardChange& c)      { return IsNew(c) ? 0 : HasCutIn(c) ? 1 : 2; }

static std::string LogPath() { return prefs::ConfigPath("updates.log"); }
static std::string Clean(std::string s) {
    for (char& c : s) if (c == '|' || c == '\n' || c == '\r') c = ' ';
    return s;
}
// A card's old and new words on one line each.
static std::string Fold(const std::string& s) {
    std::string o;
    for (char c : s) { if (c == '\\') o += "\\\\"; else if (c == '\n') o += "\\n"; else if (c != '\r') o += c; }
    return o;
}
static std::string Unfold(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) { ++i; o += s[i] == 'n' ? '\n' : s[i]; } else o += s[i];
    }
    return o;
}
static void Save() {
    // The oldest ones let go of their words first, should it ever come to that much.
    size_t text = 0;
    for (size_t i = s_log.size(); i-- > 0; )
        for (CardChange& c : s_log[i].cards) {
            text += c.was.size() + c.now.size();
            if (text > kKeepText) { c.was.clear(); c.now.clear(); }
        }
    const std::string path = LogPath(), tmp = path + ".part";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        for (const Entry& e : s_log) {
            f << "U|" << e.when << '|' << (e.fresh ? 1 : 0) << '|' << e.total << '|' << e.removed << '|' << e.files << '|' << Clean(e.repo) << '\n';
            for (const CardChange& c : e.cards) {
                f << "C|" << c.id << '|' << (int)c.what << '|' << Clean(c.name) << '\n';
                if (!c.was.empty() && !c.now.empty()) f << "B|" << Fold(c.was) << "\nA|" << Fold(c.now) << '\n';
            }
        }
        if (!f.good()) return;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
}
static void Load() {
    std::ifstream f(LogPath(), std::ios::binary);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> p;
        size_t a = 2;
        const size_t want = !line.empty() && line[0] == 'U' ? 6 : 3;
        if (line.size() < 3 || line[1] != '|') continue;
        if (line[0] == 'B' || line[0] == 'A') {
            if (!s_log.empty() && !s_log.back().cards.empty()) (line[0] == 'B' ? s_log.back().cards.back().was : s_log.back().cards.back().now) = Unfold(line.substr(2));
            continue;
        }
        while (p.size() + 1 < want) {
            const size_t b = line.find('|', a);
            if (b == std::string::npos) break;
            p.push_back(line.substr(a, b - a)); a = b + 1;
        }
        if (p.size() + 1 != want) continue;
        p.push_back(line.substr(a));
        if (line[0] == 'U') {
            Entry e;
            e.when = std::atoll(p[0].c_str()); e.fresh = p[1] == "1"; e.total = std::atoi(p[2].c_str());
            e.removed = std::atoi(p[3].c_str()); e.files = std::atoi(p[4].c_str()); e.repo = p[5];
            s_log.push_back(std::move(e));
        } else if (line[0] == 'C' && !s_log.empty() && s_log.back().cards.size() < kKeepCards) {
            CardChange c;
            c.id = (uint32_t)std::strtoul(p[0].c_str(), nullptr, 10); c.what = (uint8_t)std::atoi(p[1].c_str()); c.name = p[2];
            if (c.id) s_log.back().cards.push_back(std::move(c));
        }
    }
    if (s_log.size() > kKeep) s_log.erase(s_log.begin(), s_log.end() - (long)kKeep);
}

void Init() {
    Load();
    const std::string seen = prefs::GetStr("seen_version"), now = updater::CurrentVersion();
    std::error_code ec;
    // Someone who has played before has settings of their own, or has been updated before.
    const bool played = !prefs::GetStr("graphics_api").empty() || !prefs::GetStr("resolution").empty() || std::filesystem::exists("update", ec);
    s_updated = seen.empty() ? played : seen != now;
    s_played = played;
    if (seen != now) prefs::SetStr("seen_version", now);
    if (const char* d = std::getenv("KAIDAN_DEV_NEWS")) {      // "ids new;ids changed;ids with a new cut-in": a staged card update
        Entry e; e.when = (long long)std::time(nullptr); e.repo = "AimersCustoms"; e.files = 3;
        uint8_t what = rs::kCardNew;
        for (const char* p = d; *p; ) {
            char* q = nullptr; const unsigned long v = std::strtoul(p, &q, 10);
            if (q == p) { if (*p == ';') what = what == rs::kCardNew ? rs::kCardText | rs::kCardEffect : rs::kCardCutIn; ++p; continue; }
            e.cards.push_back({ (uint32_t)v, what, "" }); p = q;
        }
        s_log.push_back(e); s_news.push_back(e); s_updated = true;
    }
}

// ── New cut-ins ──────────────────────────────────────────────────────────────
// Which card has one is in the repositories' files, how it is drawn is in the game: either can come
// first. So it is not what a sync brought that counts, but what can play here now and could not before.
static std::string SeenPath() { return prefs::ConfigPath("cut-ins.seen"); }
static std::set<std::string> s_seen;      // "900800 binghoul"
static std::vector<std::string> s_whole;  // folders of repositories that came down whole this time
static double   s_check = -1.0;           // when a sync last brought something not looked through yet
static uint32_t s_check_gen = 0;
// What each card has that has not been told of yet, by repository folder. They count as told from now on.
static std::vector<signature_fx::Listed> TakeCutIns() {
    std::vector<signature_fx::Listed> out;
    for (signature_fx::Listed& l : signature_fx::AllListed())
        if (card_db::Find(l.code) && s_seen.insert(std::to_string(l.code) + " " + l.cutin).second && !l.repo.empty()) out.push_back(std::move(l));      // the player's own are no news to them
    return out;
}
static void SaveSeen() {
    std::ofstream f(SeenPath(), std::ios::binary | std::ios::trunc);
    for (const std::string& s : s_seen) f << s << '\n';
}
static void AddCutIn(Entry& e, const signature_fx::Listed& l) {
    for (CardChange& c : e.cards) if (c.id == l.code) { c.what |= rs::kCardCutIn; return; }
    if (e.cards.size() < kKeepCards) e.cards.push_back({ l.code, rs::kCardCutIn, card_db::Find(l.code)->name });
}
// Tells of the new ones: with what the same repository brought this session if it is still news, else as an entry of its own.
static void NoteCutIns() {
    const size_t had = s_seen.size();
    const std::vector<signature_fx::Listed> fresh = TakeCutIns();
    bool any = false;
    for (const rs::RepoConfig& rc : rs::LoadConfig()) {
        std::vector<const signature_fx::Listed*> v;
        for (const signature_fx::Listed& l : fresh) if (l.repo == rc.folder) v.push_back(&l);
        if (v.empty() || std::find(s_whole.begin(), s_whole.end(), rc.folder) != s_whole.end()) continue;      // a whole new repository: all of it is new
        const std::string name = rs::DisplayName(rc);
        Entry e; e.when = (long long)std::time(nullptr); e.repo = name;
        if (!s_news.empty() && s_news.back().repo == name && !s_log.empty() && s_log.back().when == s_news.back().when && s_log.back().repo == name) { e = std::move(s_log.back()); s_log.pop_back(); s_news.pop_back(); }
        for (const auto* l : v) AddCutIn(e, *l);
        std::stable_sort(e.cards.begin(), e.cards.end(), [](const CardChange& a, const CardChange& b) { return Rank(a) < Rank(b); });
        s_log.push_back(e); s_news.push_back(std::move(e)); any = true;
    }
    s_whole.clear();
    if (any) Save();
    if (s_seen.size() != had) SaveSeen();
}

void InitCutIns() {
    std::ifstream f(SeenPath(), std::ios::binary);
    const bool first = !f;
    for (std::string l; std::getline(f, l); ) { if (!l.empty() && l.back() == '\r') l.pop_back(); if (!l.empty()) s_seen.insert(l); }
    f.close();
    if (first) {
        // Up to 0.4.5 nothing was kept. Those who played it know the ones it had; to a new player none is news.
        static const char* const kOld[] = { "aeternum", "binghoul", "geas", "zorga", "accursed", "velitrus", "angramalog", "hotaru", "tenshin", "amakagami", "malbriva", "plagrixva", "belial", "astaroth" };
        for (const signature_fx::Listed& l : signature_fx::AllListed())
            if (!s_played || std::find(std::begin(kOld), std::end(kOld), l.cutin) != std::end(kOld)) s_seen.insert(std::to_string(l.code) + " " + l.cutin);
        SaveSeen();
    }
    NoteCutIns();
}
// After a sync, on the main menu and never in a duel: once the cards it brought are loaded too.
static void CheckCutIns(double now) {
    if (s_check < 0.0 || rs::IsBusy() || (card_db::Generation() == s_check_gen && now - s_check < 3.0)) return;
    s_check = -1.0;
    signature_fx::LoadRules();
    NoteCutIns();
}

void OnSync(const std::vector<rs::SyncStats>& results) {
    bool any = false;
    for (const rs::SyncStats& r : results) {
        if (!r.ok || r.updated <= 0) continue;
        if (r.fresh) s_whole.push_back(r.folder);
        s_check = ImGui::GetTime(); s_check_gen = card_db::Generation();
        Entry e;
        e.when = (long long)std::time(nullptr); e.repo = r.name.empty() ? r.folder : r.name;
        e.fresh = r.fresh; e.total = r.total; e.removed = r.removed; e.files = r.updated;
        for (CardChange c : r.cards) {
            // A script or picture of something that is not a card in any database is only a file.
            if (c.name.empty()) { if (const Card* k = card_db::Find(c.id)) c.name = k->name; else continue; }
            e.cards.push_back(std::move(c));
        }
        std::stable_sort(e.cards.begin(), e.cards.end(), [](const CardChange& a, const CardChange& b) { return Rank(a) < Rank(b); });
        if (e.cards.size() > kKeepCards) e.cards.resize(kKeepCards);
        s_log.push_back(e); s_news.push_back(std::move(e));
        any = true;
    }
    if (!any) return;
    if (s_log.size() > kKeep) s_log.erase(s_log.begin(), s_log.end() - (long)kKeep);
    s_news_t0 = -1.0;
    Save();
}

static CardChange s_cmp;                 // the card being compared; id 0 = none, the list shows
void OpenRecent(bool cards) { s_open = true; s_cards = cards; s_cmp = {}; }
bool IsOpen() { return s_open; }

// ── Drawing ──────────────────────────────────────────────────────────────────
static ImFont* Body()  { return fonts::Body ? fonts::Body : ImGui::GetFont(); }
static ImFont* Title() { return fonts::Display ? fonts::Display : Body(); }
static float   Ease(float a, float b, float x) { x = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); }
static void    Text(ImDrawList* dl, ImFont* f, float sz, ImVec2 p, ImU32 col, const char* s, float room = 0.0f) {
    if (room <= 0.0f || f->CalcTextSizeA(sz, FLT_MAX, 0.0f, s).x <= room) { dl->AddText(f, sz, p, col, s); return; }
    std::string t = s;                                          // cut to the room there is, never through a character
    while (!t.empty() && f->CalcTextSizeA(sz, FLT_MAX, 0.0f, (t + "...").c_str()).x > room) {
        t.pop_back();
        while (!t.empty() && ((unsigned char)t.back() & 0xC0) == 0x80) t.pop_back();
        if (!t.empty() && ((unsigned char)t.back() & 0xC0) == 0xC0) t.pop_back();
    }
    dl->AddText(f, sz, p, col, (t + "...").c_str());
}
static std::string What(uint8_t w) {
    if (w & rs::kCardNew) return w & rs::kCardCutIn ? "New card, with a Cut-In" : "New card";
    if (w == rs::kCardCutIn) return "New Cut-In";
    std::string s;
    auto add = [&](uint8_t b, const char* n) { if (w & b) { if (!s.empty()) s += ", "; s += n; } };
    add(rs::kCardStats, "Stats"); add(rs::kCardText, "Text"); add(rs::kCardEffect, "Effect"); add(rs::kCardArt, "Artwork");
    return s + " changed" + (w & rs::kCardCutIn ? ", new Cut-In" : "");
}
static bool Compared(const CardChange& c) { return !c.was.empty() && !c.now.empty(); }
static std::string Count(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
static int  CountIf(const Entry& e, bool (*f)(const CardChange&)) { int n = 0; for (const CardChange& c : e.cards) if (f(c)) ++n; return n; }
static std::string Summary(const Entry& e) {
    if (e.fresh) return "Repository installed: " + Count(e.total, "card", "cards");
    const int nw = CountIf(e, IsNew), cu = CountIf(e, HasCutIn), ch = CountIf(e, IsChanged);
    std::string s;
    if (nw) s = Count(nw, "new card", "new cards");
    if (cu) s += (s.empty() ? "" : ", ") + Count(cu, "new Cut-In", "new Cut-Ins");
    if (ch) s += (s.empty() ? "" : ", ") + std::to_string(ch) + " changed";
    if (e.removed) s += (s.empty() ? "" : ", ") + std::to_string(e.removed) + " removed";
    return s.empty() ? Count(e.files, "file updated", "files updated") : s;
}
static void Card4(ImDrawList* dl, uint32_t id, const ImVec2 q[4], float h, float a) {
    int tw = 0, th = 0; float fade = 1.0f;
    const ImTextureID t = textures::GetThumb(id, (int)h, &tw, &th, &fade);
    const ImU32 none = IM_COL32(30, 16, 16, (int)(255 * a));
    if (!t || fade < 1.0f) dl->AddQuadFilled(q[0], q[1], q[2], q[3], none);
    if (t) dl->AddImageQuad(t, q[0], q[1], q[2], q[3], ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), IM_COL32(255, 255, 255, (int)(255 * a * fade)));
}
static void Shadow(ImDrawList* dl, const ImVec2 q[4], float s, float a) {
    for (int k = 3; k >= 1; --k) {
        ImVec2 o[4]; const ImVec2 c((q[0].x + q[2].x) * 0.5f, (q[0].y + q[2].y) * 0.5f + s * 0.5f);
        for (int i = 0; i < 4; ++i) { const float g = 1.0f + 0.045f * (float)k; o[i] = ImVec2(c.x + (q[i].x - (q[0].x + q[2].x) * 0.5f) * g, c.y + (q[i].y - (q[0].y + q[2].y) * 0.5f) * g); }
        dl->AddQuadFilled(o[0], o[1], o[2], o[3], IM_COL32(0, 0, 0, (int)(46 * a)));
    }
}
// The full card, with what happened to it: beside the pointer, or standing at a given bottom left corner.
static void Tip(uint32_t id, const std::string& name, const std::string& what, const ImVec2* at = nullptr) {
    if (at) ImGui::SetNextWindowPos(*at, ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12.0f), S(12.0f)));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::Col(theme::HEX_DP_MENU, 0.98f));
    ImGui::PushStyleColor(ImGuiCol_Border, theme::Col(theme::HEX_DP_GOLD, 0.45f));
    if (ImGui::BeginTooltip()) {
        const float h = S(360.0f), w = h * 0.686f;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(w, h));
        int tw = 0, th = 0;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (const ImTextureID t = textures::GetScaled(id, (int)h, &tw, &th)) dl->AddImage(t, p, ImVec2(p.x + w, p.y + h));
        else dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(30, 16, 16, 255));
        const ImVec2 n = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(w, S(40.0f)));
        Text(dl, Body(), S(16.0f), n, theme::U32(theme::HEX_DP_INK, 1.0f), name.c_str(), w);
        Text(dl, Body(), S(14.0f), ImVec2(n.x, n.y + S(20.0f)), theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), what.c_str(), w);
        ImGui::EndTooltip();
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
}
static std::string NameOf(const CardChange& c) {
    if (!c.name.empty()) return c.name;
    const Card* k = card_db::Find(c.id);
    return k ? k->name : std::to_string(c.id);
}

// ── The corner ───────────────────────────────────────────────────────────────
// One small panel; p1 = its bottom right corner. Returns its top left.
static ImVec2 Panel(ImDrawList* dl, ImVec2 p1, float w, float h, float a) {
    const ImVec2 p0(p1.x - w, p1.y - h);
    dl->AddRectFilled(p0, p1, theme::U32(theme::HEX_DP_PANEL_B, 0.90f * a), S(6.0f));
    dl->AddRectFilledMultiColor(ImVec2(p0.x + S(3.0f), p0.y + S(3.0f)), ImVec2(p1.x - S(3.0f), p0.y + h * 0.55f), theme::U32(theme::HEX_DP_PANEL_T, 0.75f * a), theme::U32(theme::HEX_DP_PANEL_T, 0.75f * a),
                                theme::U32(theme::HEX_DP_PANEL_T, 0.0f), theme::U32(theme::HEX_DP_PANEL_T, 0.0f));
    dl->AddRect(p0, p1, theme::U32(theme::HEX_DP_GOLD, 0.55f * a), S(6.0f), 0, S(1.2f));
    return p0;
}
static bool Close(ImDrawList* dl, const char* id, ImVec2 p, float a) {
    const float r = S(22.0f);
    ImGui::SetCursorScreenPos(p);
    const bool hit = ImGui::InvisibleButton(id, ImVec2(r, r));
    const ImU32 c = theme::U32(ImGui::IsItemHovered() ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_MUTED, a);
    const ImVec2 m(p.x + r * 0.5f, p.y + r * 0.5f); const float k = S(4.5f);
    dl->AddLine(ImVec2(m.x - k, m.y - k), ImVec2(m.x + k, m.y + k), c, S(1.5f));
    dl->AddLine(ImVec2(m.x + k, m.y - k), ImVec2(m.x - k, m.y + k), c, S(1.5f));
    return hit;
}

// A game update to fetch, on its way, or waiting for a restart. Its height, 0 = there is none.
static float GamePanel(ImDrawList* dl, ImVec2 p1, float w, bool& quit) {
    using updater::Phase;
    const updater::Status us = updater::State();
    if (us.phase != Phase::Available && us.phase != Phase::Downloading && us.phase != Phase::Ready && us.phase != Phase::NeedsInstaller) return 0.0f;
    const bool two = w < S(296.0f);                              // no room for both buttons side by side
    const float h = S(two ? 132.0f : 96.0f), in = S(14.0f);
    const ImVec2 p0 = Panel(dl, p1, w, h, 1.0f);
    // A card sync still running holds the update back: the restart would cut the sync off
    // half-written, and the download would share its bandwidth.
    const bool syncing = rs::IsBusy();
    char l1[96], l2[96] = "";
    std::snprintf(l1, sizeof(l1), us.phase == Phase::Ready ? "Update v%s is ready" : us.phase == Phase::Downloading ? "Updating to v%s"
                                : us.phase == Phase::NeedsInstaller ? "Version %s is out" : "Update v%s available", us.latest.c_str());
    if (us.phase == Phase::Downloading && us.bytes_total > 0)
        std::snprintf(l2, sizeof(l2), "Downloading... %d%%", (int)(100.0 * (double)us.bytes_done / (double)us.bytes_total));
    else if (us.phase == Phase::Available && us.bytes_total > 0)
        std::snprintf(l2, sizeof(l2), "%.1f MB download", (double)us.bytes_total / (1024.0 * 1024.0));
    else if (us.phase == Phase::NeedsInstaller)
        std::snprintf(l2, sizeof(l2), "Too big a jump to patch: get the new installer");
    else if (us.phase == Phase::Ready && updater::AutoCheck() && !updater::AutoRestartAllowed())
        // Downloaded after the player had gone into a duel or lobby: no restart sprung
        // on them now, it goes in at the next launch.
        std::snprintf(l2, sizeof(l2), "Installs the next time you open Kaidan");
    else if (us.phase == Phase::Ready)
        std::snprintf(l2, sizeof(l2), "Kaidan will close and reopen on v%s", us.latest.c_str());
    if (syncing && (us.phase == Phase::Available || us.phase == Phase::Ready))
        std::snprintf(l2, sizeof(l2), "Waiting for the card sync to finish");
    Text(dl, Body(), S(16.0f), ImVec2(p0.x + in, p0.y + S(10.0f)), theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), l1, w - in * 2.0f);
    if (l2[0]) Text(dl, Body(), S(13.0f), ImVec2(p0.x + in, p0.y + S(33.0f)), theme::U32(theme::HEX_DP_MUTED, 1.0f), l2, w - in * 2.0f);
    const float gap = S(8.0f), bh = S(28.0f), room = w - in * 2.0f, mw = two ? room : S(96.0f), aw = two ? room : room - mw - gap;
    const ImVec2 bp(p0.x + in, p1.y - bh - S(11.0f) - (two ? bh + gap : 0.0f));
    if (us.phase == Phase::Downloading) {
        const float k = us.bytes_total > 0 ? std::clamp((float)((double)us.bytes_done / (double)us.bytes_total), 0.0f, 1.0f) : 0.0f, by = bp.y + bh * 0.5f - S(4.0f), bw = aw;
        dl->AddRectFilled(ImVec2(bp.x, by), ImVec2(bp.x + bw, by + S(8.0f)), theme::U32(theme::HEX_DP_GOLD, 0.15f), S(4.0f));
        dl->AddRectFilled(ImVec2(bp.x, by), ImVec2(bp.x + bw * k, by + S(8.0f)), theme::U32(theme::HEX_DP_GOLD_HI, 0.9f), S(4.0f));
    } else {
        ImGui::SetCursorScreenPos(bp);
        const char* label = us.phase == Phase::Ready ? "Restart to Update" : us.phase == Phase::NeedsInstaller ? "Open Download Page" : "Download Update";
        const bool hold = syncing && us.phase != Phase::NeedsInstaller;
        if (hold) ImGui::BeginDisabled();
        const bool clicked = skin::DpButton("upd_btn", label, aw, bh, true);
        if (hold) ImGui::EndDisabled();
        if (clicked && !hold) {
            if (us.phase == Phase::Available) updater::StartDownload();
            else if (us.phase == Phase::Ready) { if (updater::RestartToApply()) quit = true; }
            else platform::OpenWithDefaultApp("https://github.com/IanxWaifu/kaidan-releases/releases/latest");
        }
    }
    ImGui::SetCursorScreenPos(ImVec2(p1.x - in - mw, p1.y - bh - S(11.0f)));
    if (skin::DpButton("upd_more", "More Info", mw, bh, false)) OpenRecent(false);
    return h;
}

// The headings of what a version brought, for the small window.
static std::vector<std::string> Headings(const char* t, size_t most) {
    std::vector<std::string> v;
    for (const char* p = t; *p && v.size() < most; ) {
        const char* e = std::strchr(p, '\n'); const std::string l(p, e ? (size_t)(e - p) : std::strlen(p));
        if (l.size() > 4 && l.compare(0, 2, "**") == 0) { const size_t b = l.find("**", 2); if (b != std::string::npos) v.push_back(l.substr(2, b - 2)); }
        if (!e) break;
        p = e + 1;
    }
    return v;
}
static float UpdatedPanel(ImDrawList* dl, ImVec2 p1, float w, float a) {
    const ChangeEntry* e = nullptr;
    for (const ChangeEntry& c : kChangelog) if (std::string(c.version) == updater::CurrentVersion()) e = &c;
    const std::vector<std::string> head = e ? Headings(e->text, 3) : std::vector<std::string>{};
    const float in = S(14.0f), row = S(18.0f), h = S(84.0f) + row * (float)head.size();
    const ImVec2 p0 = Panel(dl, p1, w, h, a);
    char l[64]; std::snprintf(l, sizeof(l), "Updated to v%s", updater::CurrentVersion());
    Text(dl, Body(), S(16.0f), ImVec2(p0.x + in, p0.y + S(10.0f)), theme::U32(theme::HEX_DP_GOLD_HI, a), l, w - in * 2.0f - S(22.0f));
    for (size_t i = 0; i < head.size(); ++i)
        Text(dl, Body(), S(14.0f), ImVec2(p0.x + in, p0.y + S(34.0f) + row * (float)i), theme::U32(theme::HEX_DP_INK, 0.86f * a), head[i].c_str(), w - in * 2.0f);
    const float bh = S(28.0f);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + in, p1.y - bh - S(11.0f)));
    if (skin::DpButton("new_more", "More Info", w - in * 2.0f, bh, true)) { OpenRecent(false); s_updated = false; }
    if (Close(dl, "new_x", ImVec2(p1.x - S(28.0f), p0.y + S(6.0f)), a)) s_updated = false;
    return h;
}

// The cards that came down, dealt out of one stack into a fan.
static float CardsPanel(ImDrawList* dl, ImVec2 p1, float w, float a, float t) {
    std::vector<const CardChange*> v;
    int nw = 0, cu = 0, ch = 0, files = 0, total = 0; std::string names;
    for (const Entry& e : s_news) {
        nw += CountIf(e, IsNew); cu += CountIf(e, HasCutIn); ch += CountIf(e, IsChanged); files += e.files; total += e.fresh ? e.total : 0;
        if (names.find(e.repo) == std::string::npos) names += (names.empty() ? "" : ", ") + e.repo;
    }
    for (int pass = 0; pass < 3; ++pass)
        for (const Entry& e : s_news) for (const CardChange& c : e.cards) if (Rank(c) == pass) v.push_back(&c);
    const int n = (int)std::min<size_t>(v.size(), 7);
    const float in = S(14.0f), ch_ = S(98.0f), cw = ch_ * 0.686f, fan = n ? ch_ + S(38.0f) : 0.0f, h = S(100.0f) + fan;
    const ImVec2 p0 = Panel(dl, p1, w, h, a);
    std::string sub;
    if (nw) sub = Count(nw, "new card", "new cards");
    if (cu) sub += (sub.empty() ? "" : ", ") + Count(cu, "new Cut-In", "new Cut-Ins");
    if (ch) sub += (sub.empty() ? "" : ", ") + std::to_string(ch) + " changed";
    if (sub.empty()) sub = total ? Count(total, "card installed", "cards installed") : Count(files, "file updated", "files updated");
    Text(dl, Body(), S(16.0f), ImVec2(p0.x + in, p0.y + S(10.0f)), theme::U32(theme::HEX_DP_GOLD_HI, a), nw ? "New cards" : cu ? "New Cut-Ins" : total ? "Cards installed" : "Cards updated", w - in * 2.0f - S(22.0f));
    // The fan: a shallow arc about a point well below it.
    int over = -1;
    ImVec2 Q[7][4];
    static float s_lift[7] = {};
    const ImVec2 mid(p0.x + w * 0.5f, p0.y + S(54.0f) + S(14.0f) + ch_ * 0.5f);
    const float step = n > 1 ? std::min(cw * 0.62f, (w - in * 2.0f - cw - S(16.0f)) / (float)(n - 1)) : 0.0f, turn = std::min(0.085f, 0.36f / (float)std::max(1, n - 1));
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool live = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    for (int i = 0; i < n; ++i) {
        const float e = Ease(0.0f, 1.0f, (t - 0.22f - 0.045f * (float)i) / 0.46f), k = ((float)i - (float)(n - 1) * 0.5f), lift = s_lift[i];
        const float an = k * turn * e, x = mid.x + k * step * e, y = mid.y + S(3.4f) * k * k * e * (7.0f / (float)std::max(4, n)) * 0.6f - S(12.0f) * lift + S(10.0f) * (1.0f - Ease(0.0f, 0.3f, t));
        const float z = 1.0f + 0.10f * lift, cs = std::cos(an), sn = std::sin(an);
        for (int c = 0; c < 4; ++c) {
            const float ux = (c == 1 || c == 2 ? 0.5f : -0.5f) * cw * z, uy = (c >= 2 ? 0.5f : -0.5f) * ch_ * z;
            Q[i][c] = ImVec2(x + ux * cs - uy * sn, y + ux * sn + uy * cs);
        }
        const float dx = mouse.x - x, dy = mouse.y - y, lx = dx * cs + dy * sn, ly = -dx * sn + dy * cs;
        if (live && t > 0.7f && std::fabs(lx) < cw * 0.5f && std::fabs(ly) < ch_ * 0.5f + S(6.0f)) over = i;      // the one on top is the last
    }
    const float dt = ImGui::GetIO().DeltaTime;
    for (int i = 0; i < 7; ++i) s_lift[i] += ((i == over ? 1.0f : 0.0f) - s_lift[i]) * (1.0f - std::exp(-dt * 16.0f));
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < n; ++i) {
            if ((i == over) != (pass == 1)) continue;
            const float ca = a * Ease(0.0f, 0.25f, t);
            Shadow(dl, Q[i], S(4.0f), ca);
            Card4(dl, v[(size_t)i]->id, Q[i], ch_ * 1.1f, ca);
        }
    // Named while the pointer is on one; otherwise what it all comes to, and where from.
    const std::string l2 = over >= 0 ? NameOf(*v[(size_t)over]) : sub + "  -  " + names;
    Text(dl, Body(), S(13.0f), ImVec2(p0.x + in, p0.y + S(33.0f)), theme::U32(over >= 0 ? theme::HEX_DP_INK : theme::HEX_DP_MUTED, a), l2.c_str(), w - in * 2.0f);
    if (over >= 0) {
        const ImVec2 beside(p1.x + S(10.0f), p1.y);
        Tip(v[(size_t)over]->id, NameOf(*v[(size_t)over]), What(v[(size_t)over]->what), &beside);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {      // straight to what changed about it
            const CardChange c = *v[(size_t)over];
            OpenRecent(true); if (Compared(c)) s_cmp = c;
            s_news.clear(); return h;
        }
    }
    const float bh = S(28.0f);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + in, p1.y - bh - S(11.0f)));
    const bool more = skin::DpButton("card_more", "More Info", w - in * 2.0f, bh, true), shut = Close(dl, "card_x", ImVec2(p1.x - S(28.0f), p0.y + S(6.0f)), a);
    if (more) OpenRecent(true);
    if (more || shut) s_news.clear();
    return h;
}

bool DrawCorner(ImDrawList* dl, float sw, float sh) {
    bool quit = false;
    static double s_t0 = -1.0;
    const double now = ImGui::GetTime();
    if (s_t0 < 0.0) s_t0 = now;
    CheckCutIns(now);
    // Never over the menu beside it, on a window that is not wide.
    const float w = std::clamp(sw * 0.5f - S(216.0f) - S(24.0f), S(200.0f), S(316.0f));
    ImVec2 at(S(24.0f) + w, sh - S(64.0f));                     // on the left: the Ace card has the right
    if (const float h = GamePanel(dl, at, w, quit)) at.y -= h + S(10.0f);
    else if (s_updated) { const float a = Ease(0.6f, 1.0f, (float)(now - s_t0)); if (a > 0.0f) at.y -= UpdatedPanel(dl, at, w, a) + S(10.0f); }
    if (!s_news.empty() && !rs::IsBusy()) {
        static const double hold = [] { const char* d = std::getenv("KAIDAN_DEV_NEWSAT"); return d ? std::atof(d) : 0.6; }();
        if (s_news_t0 < 0.0) s_news_t0 = std::max(now, s_t0 + hold);
        const float t = (float)(now - s_news_t0);
        if (t > 0.0f) CardsPanel(dl, at, w, Ease(0.0f, 0.30f, t), t);
    } else s_news_t0 = -1.0;
    // Always there, for looking back: the Settings tab's twin, in the opposite corner.
    (void)sw;
    const ImVec2 tab(S(150.0f), S(50.0f)), p0(0.0f, sh - tab.y);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("recent", tab)) { OpenRecent(!s_news.empty()); skin::ClickSound(); }
    static float s_hot = 0.0f;
    const float want = ImGui::IsItemHovered() || s_open ? 1.0f : 0.0f;
    s_hot += (want - s_hot) * std::min(1.0f, ImGui::GetIO().DeltaTime * (want > s_hot ? 16.0f : 9.0f));
    const char* top = "RECENT"; const char* bot = "UPDATES";
    const ImVec2 ts = ImGui::CalcTextSize(top), bs = ImGui::CalcTextSize(bot);
    const float cx = tab.x * 0.5f, bar = p0.y + tab.y * 0.5f - S(2.0f), hw = std::max(ts.x, bs.x) * 0.5f + S(4.0f);
    dl->AddText(ImVec2(cx - ts.x * 0.5f, bar - S(3.0f) - ts.y), skin::LerpCol(theme::U32(theme::HEX_MIST_LIT), theme::U32(theme::HEX_WHITE), s_hot), top);
    dl->AddLine(ImVec2(cx - hw, bar), ImVec2(cx + hw, bar), theme::U32(theme::HEX_BORDER_LIT), 1.0f);
    if (s_hot > 0.01f)                                          // gold, growing out from the middle under the pointer
        dl->AddLine(ImVec2(cx - hw * s_hot, bar), ImVec2(cx + hw * s_hot, bar), theme::U32(theme::HEX_GOLD, 0.85f * s_hot), S(1.5f));
    dl->AddText(ImVec2(cx - bs.x * 0.5f, bar + S(3.0f)), skin::LerpCol(theme::U32(theme::HEX_ASH_LIT), theme::U32(theme::HEX_GOLD), s_hot), bot);
    return quit;
}

// ── Recent Updates ───────────────────────────────────────────────────────────
static std::string DateOf(long long when) {
    static const char* kMon[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    const std::time_t t = (std::time_t)when; std::tm* m = std::localtime(&t);
    if (!m) return "";
    char b[64]; const int h = m->tm_hour % 12;
    std::snprintf(b, sizeof(b), "%s %d, %d  -  %d:%02d %s", kMon[m->tm_mon], m->tm_mday, m->tm_year + 1900, h ? h : 12, m->tm_min, m->tm_hour < 12 ? "AM" : "PM");
    return b;
}
// A line of the changelog, wrapped, its **words** in gold.
static void Line(const std::string& raw, float x, float w, float sz, ImU32 ink, ImU32 mark) {
    ImFont* f = Body(); ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float lh = sz * 1.42f, space = f->CalcTextSizeA(sz, FLT_MAX, 0.0f, " ").x;
    float cx = 0.0f, cy = 0.0f; bool on = false;
    for (size_t i = 0; i < raw.size(); ) {
        std::string word; bool gold = on;
        while (i < raw.size() && raw[i] != ' ') {
            if (raw.compare(i, 2, "**") == 0) { on = !on; gold = gold || on; i += 2; continue; }
            word += raw[i++];
        }
        while (i < raw.size() && raw[i] == ' ') ++i;
        const float ww = f->CalcTextSizeA(sz, FLT_MAX, 0.0f, word.c_str()).x;
        if (cx > 0.0f && cx + ww > w - x) { cx = 0.0f; cy += lh; }
        dl->AddText(f, sz, ImVec2(o.x + x + cx, o.y + cy), gold ? mark : ink, word.c_str());
        cx += ww + space;
    }
    ImGui::Dummy(ImVec2(w, cy + lh));
}
static void Head(float w, const std::string& title, const std::string& right, const char* tag) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float sz = S(19.0f), rs_ = S(13.0f);
    const float rw = Body()->CalcTextSizeA(rs_, FLT_MAX, 0.0f, right.c_str()).x;
    Text(dl, Title(), sz, p, theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), title.c_str(), w - rw - S(20.0f));
    if (tag) dl->AddText(Body(), rs_, ImVec2(p.x + Title()->CalcTextSizeA(sz, FLT_MAX, 0.0f, title.c_str()).x + S(12.0f), p.y + S(5.0f)), theme::U32(theme::HEX_DP_OK, 0.9f), tag);
    dl->AddText(Body(), rs_, ImVec2(p.x + w - rw, p.y + S(5.0f)), theme::U32(theme::HEX_DP_MUTED, 1.0f), right.c_str());
    ImGui::Dummy(ImVec2(w, sz * 1.25f));
}
static void GamePage(float w) {
    const updater::Status us = updater::State();
    const ImU32 ink = theme::U32(theme::HEX_DP_INK, 0.88f), gold = theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), dim = theme::U32(theme::HEX_DP_MUTED, 1.0f);
    const float sz = S(15.0f);
    const bool pending = us.phase == updater::Phase::Available || us.phase == updater::Phase::Downloading || us.phase == updater::Phase::Ready || us.phase == updater::Phase::NeedsInstaller;
    if (pending) {
        Head(w, "v" + us.latest, "Not installed yet", nullptr);
        Line(us.notes.empty() ? "Everything it changes is listed here once it is installed." : us.notes, 0.0f, w, sz, ink, gold);
        ImGui::Dummy(ImVec2(w, S(6.0f))); skin::DpRule(w); ImGui::Dummy(ImVec2(w, S(4.0f)));
    }
    bool first = true;
    for (const ChangeEntry& c : kChangelog) {
        if (!first) { ImGui::Dummy(ImVec2(w, S(6.0f))); skin::DpRule(w); ImGui::Dummy(ImVec2(w, S(4.0f))); }
        first = false;
        Head(w, std::string("v") + c.version, c.date, std::string(c.version) == updater::CurrentVersion() ? "Installed" : nullptr);
        for (const char* p = c.text; *p; ) {
            const char* e = std::strchr(p, '\n'); std::string l(p, e ? (size_t)(e - p) : std::strlen(p));
            const bool head = l.compare(0, 2, "**") == 0, dot = l.compare(0, 2, "- ") == 0;
            if (head) { ImGui::Dummy(ImVec2(w, S(4.0f))); Line(l, 0.0f, w, S(16.0f), dim, gold); }
            else if (dot) {
                const ImVec2 q = ImGui::GetCursorScreenPos();
                ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(q.x + S(7.0f), q.y + sz * 0.62f), S(1.8f), theme::U32(theme::HEX_DP_GOLD, 0.8f));
                Line(l.substr(2), S(18.0f), w, sz, ink, gold);
            } else Line(l, 0.0f, w, sz, ink, gold);
            if (!e) break;
            p = e + 1;
        }
    }
}
// One row of cards, left to right; the wheel moves it when it runs past the edge.
static void Row(const char* id, float w, const char* label, const std::vector<const CardChange*>& v) {
    const float h = S(118.0f), cw = h * 0.686f, gap = S(8.0f), full = (cw + gap) * (float)v.size() - gap;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 l = ImGui::GetCursorScreenPos();
    dl->AddText(Body(), S(14.0f), l, theme::U32(theme::HEX_DP_MUTED, 1.0f), (std::string(label) + "  (" + std::to_string(v.size()) + ")").c_str());
    ImGui::Dummy(ImVec2(w, S(18.0f)));
    const ImGuiID key = ImGui::GetID(id); ImGuiStorage* st = ImGui::GetStateStorage();
    const float most = std::max(0.0f, full - w);
    float x = st->GetFloat(key, 0.0f), to = std::clamp(st->GetFloat(key + 1, 0.0f), 0.0f, most);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(w, h + (most > 0.0f ? S(12.0f) : 0.0f)));
    const bool hov = ImGui::IsItemHovered();
    if (most > 0.0f) {
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);           // the page stays put while the pointer is on a row that moves
        if (hov && ImGui::GetIO().MouseWheel != 0.0f) to = std::clamp(to - ImGui::GetIO().MouseWheel * (cw + gap) * 1.5f, 0.0f, most);
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) { to = std::clamp(to - ImGui::GetIO().MouseDelta.x, 0.0f, most); x = to; }
    }
    x += (to - x) * (1.0f - std::exp(-ImGui::GetIO().DeltaTime * 14.0f));
    if (std::fabs(to - x) < 0.5f) x = to;
    st->SetFloat(key, x); st->SetFloat(key + 1, to);
    dl->PushClipRect(ImVec2(p.x, p.y), ImVec2(p.x + w, p.y + h), true);
    const ImVec2 m = ImGui::GetIO().MousePos;
    for (size_t i = 0; i < v.size(); ++i) {
        const float cx = std::floor(p.x + (cw + gap) * (float)i - x);
        if (cx > p.x + w || cx + cw < p.x) continue;
        const ImVec2 q[4] = { ImVec2(cx, p.y), ImVec2(cx + cw, p.y), ImVec2(cx + cw, p.y + h), ImVec2(cx, p.y + h) };
        Card4(dl, v[i]->id, q, h, 1.0f);
        if (hov && m.x >= cx && m.x < cx + cw && m.y >= p.y && m.y < p.y + h) {
            dl->AddRect(q[0], q[2], theme::U32(theme::HEX_DP_GOLD_HI, 0.95f), 0.0f, 0, S(2.0f));
            if (!ImGui::IsMouseDragging(ImGuiMouseButton_Left)) Tip(v[i]->id, NameOf(*v[i]), What(v[i]->what) + (Compared(*v[i]) ? "  -  click to compare" : ""));
            // A click, not the end of a drag along the row.
            if (Compared(*v[i]) && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < S(5.0f) * S(5.0f)) s_cmp = *v[i];
        }
    }
    dl->PopClipRect();
    if (most > 0.0f) {
        const float by = p.y + h + S(6.0f), k = w / full, bx = p.x + (w - w * k) * (x / most);
        dl->AddRectFilled(ImVec2(p.x, by), ImVec2(p.x + w, by + S(3.0f)), theme::U32(theme::HEX_DP_GOLD, 0.12f), S(1.5f));
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + w * k, by + S(3.0f)), theme::U32(theme::HEX_DP_GOLD, 0.75f), S(1.5f));
    }
}
// ── Before and after ─────────────────────────────────────────────────────────
struct Side { std::string name, desc; Card c; std::vector<uint16_t> sets; };
static Side Read(const std::string& s) {
    Side o;
    const size_t a = s.find('\x1f'), b = a == std::string::npos ? a : s.find('\x1f', a + 1);
    if (b == std::string::npos) return o;
    o.name = s.substr(0, a); o.desc = s.substr(b + 1);
    long long v[7] = {}; const char* p = s.c_str() + a + 1;
    for (long long& n : v) { char* e = nullptr; n = std::strtoll(p, &e, 10); p = e + (*e == ','); }
    o.c.type_raw = (uint32_t)v[0]; o.c.atk = (int32_t)v[1]; o.c.def = (int32_t)v[2]; o.c.level = (int32_t)(v[3] & 0xFF);
    o.c.scale = (int32_t)((v[3] >> 24) & 0xFF); o.c.race_raw = (uint32_t)v[4]; o.c.attr_raw = (uint32_t)v[5];
    for (int k = 0; k < 4; ++k) if (const uint16_t one = (uint16_t)((unsigned long long)v[6] >> (16 * k))) o.sets.push_back(one);
    return o;
}
static std::string Sets(const Side& s) {
    std::string o;
    for (uint16_t k : s.sets) {
        std::string n = strings::GetSetName(k);
        if (n.empty()) { char b[16]; std::snprintf(b, sizeof(b), "0x%X", k); n = b; }
        o += (o.empty() ? "" : ", ") + n;
    }
    return o.empty() ? "None" : o;
}
static std::string Arrows(uint32_t m) {
    static const struct { uint32_t bit; const char* n; } K[] = { { 0x40, "Top-Left" }, { 0x80, "Top" }, { 0x100, "Top-Right" }, { 0x8, "Left" }, { 0x20, "Right" }, { 0x1, "Bottom-Left" }, { 0x2, "Bottom" }, { 0x4, "Bottom-Right" } };
    std::string o;
    for (const auto& k : K) if (m & k.bit) o += (o.empty() ? "" : ", ") + std::string(k.n);
    return o.empty() ? "None" : o;
}
// Text as words, with line breaks as words of their own.
static std::vector<std::string> Words(const std::string& s) {
    std::vector<std::string> v; std::string w;
    for (char c : s) {
        if (c == ' ' || c == '\n') { if (!w.empty()) v.push_back(w); w.clear(); if (c == '\n') v.push_back("\n"); }
        else if (c != '\r') w += c;
    }
    if (!w.empty()) v.push_back(w);
    return v;
}
// Marks the words that are only in one of the two (longest common run of the rest).
static void Differ(const std::vector<std::string>& a, const std::vector<std::string>& b, std::vector<char>& da, std::vector<char>& db) {
    da.assign(a.size(), 0); db.assign(b.size(), 0);
    size_t h = 0, ta = a.size(), tb = b.size();
    while (h < ta && h < tb && a[h] == b[h]) ++h;
    while (ta > h && tb > h && a[ta - 1] == b[tb - 1]) { --ta; --tb; }
    const size_t n = ta - h, m = tb - h;
    if (n * m > 4000000) { std::fill(da.begin() + (long)h, da.begin() + (long)ta, 1); std::fill(db.begin() + (long)h, db.begin() + (long)tb, 1); return; }
    std::vector<uint16_t> L((n + 1) * (m + 1), 0);
    for (size_t i = n; i-- > 0; ) for (size_t j = m; j-- > 0; )
        L[i * (m + 1) + j] = a[h + i] == b[h + j] ? (uint16_t)(L[(i + 1) * (m + 1) + j + 1] + 1) : std::max(L[(i + 1) * (m + 1) + j], L[i * (m + 1) + j + 1]);
    size_t i = 0, j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && a[h + i] == b[h + j]) { ++i; ++j; }
        else if (j >= m || (i < n && L[(i + 1) * (m + 1) + j] >= L[i * (m + 1) + j + 1])) da[h + i++] = 1;
        else db[h + j++] = 1;
    }
}
// Those words, wrapped to w; the marked ones on a wash of their own colour. Its height.
static float Marked(ImDrawList* dl, const std::vector<std::string>& v, const std::vector<char>& on, ImVec2 o, float w, float sz, uint32_t mark, float wash) {
    ImFont* f = Body(); const float lh = sz * 1.40f, space = f->CalcTextSizeA(sz, FLT_MAX, 0.0f, " ").x;
    float x = 0.0f, y = 0.0f;
    for (int pass = 0; pass < 2; ++pass) {                      // the washes, a whole run in one, then the words on them
        float from = -1.0f, to = 0.0f; x = y = 0.0f;
        auto lay = [&] {
            if (from >= 0.0f && !pass) dl->AddRectFilled(ImVec2(o.x + from - S(2.0f), o.y + y - sz * 0.08f), ImVec2(o.x + to + S(2.0f), o.y + y + sz * 1.16f), theme::U32(mark, wash), S(2.0f));
            from = -1.0f; };
        for (size_t i = 0; i < v.size(); ++i) {
            if (v[i] == "\n") { lay(); x = 0.0f; y += lh; continue; }
            const float ww = f->CalcTextSizeA(sz, FLT_MAX, 0.0f, v[i].c_str()).x;
            if (x > 0.0f && x + ww > w) { lay(); x = 0.0f; y += lh; }
            if (!on[i]) lay();
            else { if (from < 0.0f) from = x; to = x + ww; }
            if (pass) dl->AddText(f, sz, ImVec2(o.x + x, o.y + y), on[i] ? theme::U32(mark == theme::HEX_DP_GOLD ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_INK, 1.0f) : theme::U32(theme::HEX_DP_INK, 0.72f), v[i].c_str());
            x += ww + space;
        }
        lay();
    }
    return y + lh;
}
static void ComparePage(float w) {
    // Kept until another card is chosen: working out the difference is not for every frame.
    static std::string key; static Side A, B; static std::vector<std::string> wa, wb; static std::vector<char> da, db;
    static std::vector<std::pair<std::string, std::pair<std::string, std::string>>> rows;
    const std::string want = s_cmp.was + '\x1e' + s_cmp.now;
    if (key != want) {
        key = want; A = Read(s_cmp.was); B = Read(s_cmp.now); wa = Words(A.desc); wb = Words(B.desc); Differ(wa, wb, da, db); rows.clear();
        auto row = [&](const char* n, const std::string& a, const std::string& b) { if (a != b) rows.push_back({ n, { a.empty() ? "None" : a, b.empty() ? "None" : b } }); };
        auto lv = [](const Side& s) { return std::string(s.c.type_raw & TYPE_LINK ? "Link " : s.c.type_raw & TYPE_XYZ ? "Rank " : "Level ") + std::to_string(s.c.level); };
        const bool mon = A.c.isMonster() || B.c.isMonster(), link = (A.c.type_raw & B.c.type_raw & TYPE_LINK) != 0;
        row("Name", A.name, B.name);
        row("Card type", card_decode::SubtypeString(A.c), card_decode::SubtypeString(B.c));
        if (mon) {
            row("Attribute", card_decode::AttributeAll(A.c.attr_raw), card_decode::AttributeAll(B.c.attr_raw));
            row("Type", card_decode::RaceAll(A.c.race_raw), card_decode::RaceAll(B.c.race_raw));
            row("Level", lv(A), lv(B));
            if ((A.c.type_raw | B.c.type_raw) & TYPE_PENDULUM) row("Scale", std::to_string(A.c.scale), std::to_string(B.c.scale));
            row("ATK", StatStr(A.c.atk), StatStr(B.c.atk));
            if (link) row("Link Arrows", Arrows((uint32_t)A.c.def), Arrows((uint32_t)B.c.def));
            else row("DEF", StatStr(A.c.def), StatStr(B.c.def));
        }
        row("Archetype", Sets(A), Sets(B));
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::string name = NameOf(s_cmp);
    Head(w, name, What(s_cmp.what), nullptr);
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float ch = S(232.0f), cw = ch * 0.686f, gap = S(18.0f), x0 = o.x + cw + gap, room = w - cw - gap, col = (room - gap) * 0.5f, sz = S(15.0f), small = S(13.0f);
    const ImVec2 q[4] = { o, ImVec2(o.x + cw, o.y), ImVec2(o.x + cw, o.y + ch), ImVec2(o.x, o.y + ch) };
    int tw = 0, th = 0;
    if (const ImTextureID t = textures::GetScaled(s_cmp.id, (int)ch, &tw, &th)) dl->AddImageQuad(t, q[0], q[1], q[2], q[3]);
    else Card4(dl, s_cmp.id, q, ch, 1.0f);
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(cw, ch));
    if (ImGui::IsItemHovered()) Tip(s_cmp.id, name, What(s_cmp.what));
    const float xb = x0 + col + gap;
    float y = o.y;
    dl->AddText(Body(), S(16.0f), ImVec2(x0, y), theme::U32(theme::HEX_DP_MUTED, 1.0f), "Before");
    dl->AddText(Body(), S(16.0f), ImVec2(xb, y), theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), "After");
    y += S(26.0f);
    const std::vector<char> all(64, 1);
    for (const auto& r : rows) {
        std::vector<std::string> va = Words(r.second.first), vb = Words(r.second.second);
        va.resize(std::min<size_t>(va.size(), 64)); vb.resize(std::min<size_t>(vb.size(), 64));
        dl->AddText(Body(), small, ImVec2(x0, y), theme::U32(theme::HEX_DP_MUTED, 0.9f), r.first.c_str());
        dl->AddText(Body(), small, ImVec2(xb, y), theme::U32(theme::HEX_DP_MUTED, 0.9f), r.first.c_str());
        y += small * 1.30f;
        const float ha = Marked(dl, va, all, ImVec2(x0, y), col, sz, theme::HEX_DP_RED_T, 0.55f), hb = Marked(dl, vb, all, ImVec2(xb, y), col, sz, theme::HEX_DP_GOLD, 0.24f);
        y += std::max(ha, hb) + S(6.0f);
    }
    if (A.desc != B.desc) {
        if (!rows.empty()) {
            dl->AddText(Body(), small, ImVec2(x0, y), theme::U32(theme::HEX_DP_MUTED, 0.9f), "Card text");
            dl->AddText(Body(), small, ImVec2(xb, y), theme::U32(theme::HEX_DP_MUTED, 0.9f), "Card text");
            y += small * 1.30f;
        }
        const float ha = Marked(dl, wa, da, ImVec2(x0, y), col, sz, theme::HEX_DP_RED_T, 0.55f), hb = Marked(dl, wb, db, ImVec2(xb, y), col, sz, theme::HEX_DP_GOLD, 0.24f);
        y += std::max(ha, hb);
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, std::max(y, o.y + ch)));
    ImGui::Dummy(ImVec2(w, S(2.0f)));
}
static void CardsPage(float w) {
    if (s_log.empty()) {
        ImGui::Dummy(ImVec2(w, S(14.0f)));
        Line("No card updates yet. When a card repository brings new or changed cards, or new Cut-Ins for them, they are listed here.", 0.0f, w, S(15.0f), theme::U32(theme::HEX_DP_MUTED, 1.0f), theme::U32(theme::HEX_DP_GOLD_HI, 1.0f));
        return;
    }
    for (size_t i = s_log.size(); i-- > 0; ) {
        const Entry& e = s_log[i];
        ImGui::PushID((int)i);
        if (i + 1 < s_log.size()) { ImGui::Dummy(ImVec2(w, S(6.0f))); skin::DpRule(w); ImGui::Dummy(ImVec2(w, S(4.0f))); }
        Head(w, e.repo, DateOf(e.when), nullptr);
        std::vector<const CardChange*> nw, cu, ch;
        for (const CardChange& c : e.cards) { if (IsNew(c)) nw.push_back(&c); if (HasCutIn(c)) cu.push_back(&c); if (IsChanged(c)) ch.push_back(&c); }
        Line(Summary(e), 0.0f, w, S(15.0f), theme::U32(theme::HEX_DP_INK, 0.88f), theme::U32(theme::HEX_DP_GOLD_HI, 1.0f));
        if (!nw.empty()) Row("##new", w, "New", nw);
        if (!cu.empty()) Row("##cut", w, "New Cut-Ins", cu);
        if (!ch.empty()) Row("##chg", w, "Changed", ch);
        ImGui::PopID();
    }
}
void Frame(float sw, float sh) {
    if (const char* d = std::getenv("KAIDAN_DEV_NEWSOPEN")) { static bool s = false; if (!s) { s = true; OpenRecent(*d == 'c'); } }
    if (!s_open) return;
    float bw = 0.0f;
    if (!skin::DpModalBegin("##recent_updates", s_open, std::min(S(720.0f), sw * 0.92f), sw, sh, &bw)) return;
    skin::DpSectionHead(bw, "Recent Updates");
    const float tw = (bw - S(10.0f)) * 0.5f;
    if (skin::DpButton("##tab_game", "Game", tw, S(32.0f), !s_cards)) { s_cards = false; s_cmp = {}; }
    ImGui::SameLine(0, S(10.0f));
    if (skin::DpButton("##tab_cards", "Cards", tw, S(32.0f), s_cards)) { s_cards = true; s_cmp = {}; }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(8.0f), S(4.0f)));
    const bool cmp = s_cards && s_cmp.id;
    if (ImGui::BeginChild(cmp ? "##compare" : s_cards ? "##cards" : "##game", ImVec2(bw, std::min(S(470.0f), sh * 0.58f)))) {
        const float w = bw - S(20.0f);
        ImGui::Dummy(ImVec2(w, S(2.0f)));
        if (cmp) ComparePage(w); else if (s_cards) CardsPage(w); else GamePage(w);
        ImGui::Dummy(ImVec2(w, S(6.0f)));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    skin::DpRule(bw);
    if (cmp) {
        if (skin::DpButton("##back", "Back", tw, skin::DpButtonH(), false)) s_cmp = {};
        ImGui::SameLine(0, S(10.0f));
    }
    if (skin::DpButton("##close", "Close", cmp ? tw : bw, skin::DpButtonH(), true)) skin::DpModalClose(s_open);
    skin::DpModalEnd();
}

} // namespace kaidan::ui::whats_new
