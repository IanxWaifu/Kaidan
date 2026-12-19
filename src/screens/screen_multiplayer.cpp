// ─────────────────────────────────────────────────────────────────────────────
// screen_multiplayer.cpp  —  the room browser.
//
// Built to Aimer's mockup: a search box and four filter combos across the top, a
// sortable table of rooms with mode / banlist chips and a ping meter, a details
// pane beside it, and a footer carrying the connection readout and the two
// actions.
//
// THERE IS NO MATCHMAKING SERVER YET. The listing is seeded locally by
// LAN discovery, and every other part of this file reads RoomInfo without
// caring where it came from — filters, sort, the table and the details pane all
// work off the same struct. Swapping discovery for a matchmaking-server reply is
// a change to RefreshRooms() and HarvestRooms(), and to nothing else.
//
// Layout rules this screen inherits from the LAN work (see ui/aux_window.hpp and
// the history doc, rounds 155-157):
//   • Nothing may absorb the leftover space except the ONE element that is
//     genuinely elastic — here the room table, which is allowed to scroll
//     because a room list legitimately can. Everything else is sized from its
//     own content so the fit solver can see an overflow when there is one.
//   • The fit factor is a DIRECT solve, never a ratchet.
//   • Text scales with the per-window font stack, never io.FontGlobalScale.
// ─────────────────────────────────────────────────────────────────────────────

#include "screens/all_screens.hpp"
#include "app.hpp"
#include "ui/theme.hpp"
#include "ui/fonts.hpp"
#include "ui/skin.hpp"
#include "ui/fit.hpp"
#include "ui/settings_overlay.hpp"
#include "ui/chrome.hpp"
#include "ui/textures.hpp"
#include "ui/host_dialog.hpp"
#include "net/lan.hpp"
#include "net/ping.hpp"
#include "profile.hpp"
#include "imgui.h"
#include <SDL_timer.h>     // NOT SDL.h — see round 159: it renames DeckData::main
#include <algorithm>
#include <cctype>      // std::tolower — pulled in transitively by g++, not by MSVC
#include <cfloat>      // FLT_MAX      — same
#include <cmath>       // std::sin     — the scanning dot's pulse
#include <cstdio>
#include <cstring>
#include <string>

namespace kaidan { namespace engine { void DebugLog(const char* fmt, ...); } }

namespace kaidan {

using theme::S;
namespace lan = net::lan;

namespace {

const char* const kModeFilter[]    = { "All Modes", "Single", "Tag" };
const char* const kBanlistFilter[] = { "All Banlists", "TCG", "OCG", "Custom", "N/A" };
const char* const kPingFilter[]    = { "All", "< 60 ms", "< 120 ms", "< 200 ms" };
const int         kPingLimit[]     = { 0, 60, 120, 200 };

// The SERVER REGION filter is "All Regions" followed by host_dialog's list,
// built once rather than typed out a second time. There used to be a literal
// array here that duplicated the dialog's — two lists of the same thing, in two
// files, and nothing to stop a region existing in one and not the other or being
// spelled differently in each. Filtering compares strings, so a spelling drift
// would silently show an empty browser.
constexpr int kRegionFilterMax = 16;
const char* const* RegionFilterItems() {
    static const char* items[kRegionFilterMax];
    static int         count = 0;
    if (count == 0) {
        items[0] = "All Regions";
        count = 1;
        const char* const* r = ui::host_dialog::Regions();
        const int n = ui::host_dialog::RegionCount();
        for (int i = 0; i < n && count < kRegionFilterMax; ++i) items[count++] = r[i];
    }
    return items;
}
int RegionFilterCount() {
    RegionFilterItems();
    const int n = ui::host_dialog::RegionCount() + 1;
    return (n > kRegionFilterMax) ? kRegionFilterMax : n;
}


bool ContainsNoCase(const char* hay, const char* needle) {
    if (!needle || !*needle) return true;
    if (!hay) return false;
    size_t n = std::strlen(needle);
    for (const char* p = hay; *p; ++p) {
        size_t i = 0;
        while (i < n && p[i] &&
               std::tolower((unsigned char)p[i]) == std::tolower((unsigned char)needle[i])) ++i;
        if (i == n) return true;
    }
    return false;
}


// Three dots breathing in sequence, for wherever the page is waiting on the
// network. A static "..." says the same thing whether or not anything is still
// happening; this only moves while something is. `left_mid` is the left edge at
// the text's vertical centre. Returns the width taken, so text can sit beside it.
float WaitDots(ImDrawList* dl, ImVec2 left_mid, float r, uint32_t hex) {
    const float pitch = r * 3.2f;
    const float t = (float)ImGui::GetTime();
    for (int i = 0; i < 3; ++i) {
        const float ph = 0.5f + 0.5f * std::sin(t * 5.0f - (float)i * 0.9f);
        dl->AddCircleFilled(ImVec2(left_mid.x + r + pitch * (float)i, left_mid.y),
                            r * (0.70f + 0.30f * ph),
                            theme::U32(hex, 0.30f + 0.70f * ph), 12);
    }
    return pitch * 2.0f + r * 2.0f;
}

// (The entry-curtain constants and its art-settle list lived here. The page is
// entered through App::GoToFaded now, whose curtain is up before OnEnter runs
// and covers the settling this was built to hide. Round 213.)


} // namespace

void ScreenMultiplayer::OnEnter() {
    // The player's name, from the one place it lives. This screen used to start
    // every session with Options::name at its "Player" default, so a player who
    // had set "Aimer" on the LAN screen was greeted here as somebody else.
    //
    // Re-read on EVERY entry, not once per session. The toolbar now has a name
    // box of its own and the LAN screen's host form writes the same store, so a
    // copy seeded once would go stale the moment the name was changed on the
    // other screen — and then write the stale name back over the new one the
    // first time this box was touched.
    {
        if (const char* n = ui::host_dialog::SavedNickname(); n && *n)
            std::snprintf(host_.name, sizeof(host_.name), "%s", n);
        if (host_.name[0] == '\0') std::snprintf(host_.name, sizeof(host_.name), "Player");
        std::snprintf(nick_buf_, sizeof(nick_buf_), "%s", host_.name);
    }
    // A room we opened earlier is only still ours if the transport still says so.
    // Our room is in the server's listing like everyone else's, so there is no
    // local copy to keep in step. If we are no longer hosting, the id goes.
    if (!lan::IsHost()) my_room_id_.clear();
    // On the relay, or get on it. Idempotent: re-entering the screen with a live
    // connection does nothing, which matters because backing out of a lobby and
    // returning must not drop a room you are hosting.
    if (!lan::IsRelay()) {
        std::string h; uint16_t sp = ui::host_dialog::kDefaultServerPort;
        ui::host_dialog::ServerHostPort(h, sp);
        lan::RelayConnect(h, sp, host_.name);
    }
    RefreshRooms();
    last_auto_search_ = SDL_GetTicks();
    // Begin measuring the connection. Idempotent, so re-entering the screen does
    // not spawn a second worker; the probe keeps running afterwards, which is
    // what makes the reading current the moment the page opens rather than five
    // seconds later.
    net::ping::Start();

    // Ask for this page's art NOW, not when the first frame that needs it is
    // drawn. GoTo runs behind an opaque curtain that stays up for ~940 ms, so a
    // preload started here is almost always resident before anything is visible;
    // started from Render it lands seconds into the page being on screen, and
    // every plate that is sized from its own art changes size when it arrives.
    // That late resize is what makes the page look like it is still assembling
    // itself after it has opened.
    static const char* const kWarm[] = {
        "icons/globe_active",
    };
    for (const char* a : kWarm) textures::PreloadUIAsync(a);

    // ── Nothing is open on the way in ────────────────────────────────────────
    //
    // These are the caller's own "is this form up" flags, and leaving the page
    // does not clear them — so backing out to the menu with CREATE ROOM (or the
    // password prompt) on screen and then coming back re-opened it, on a page the
    // player had just arrived at. The LAN screen already resets its equivalent on
    // entry; this is that, here.
    show_create_dialog_ = false;
    show_join_pw_       = false;
    closing_create_     = false;
    awaiting_room_until_ = 0;
}

void ScreenMultiplayer::RefreshRooms() {
    // One request to the server; the listing comes back over the next moment and
    // HarvestRooms() picks it up. Returns immediately either way, so the page
    // never freezes waiting on the network.
    //
    // This used to be lan::StartSearch() — a UDP BROADCAST, which cannot leave
    // the subnet. The browser was running on LAN discovery as a stand-in while
    // there was no server, so every "internet room" it ever listed was a room on
    // your own network. The note that used to sit here said the server would
    // replace "exactly one call: this one", and that turned out to be true.
    lan::RelayRequestList();
    refresh_until_ = SDL_GetTicks() + 700;   // how long the spinner stays lit
}

void ScreenMultiplayer::HarvestRooms() {
    // Rebuilt from the server's listing every time. The selection is re-found by
    // ROOM ID afterwards, never held as a row index: the listing re-sorts as
    // rooms open and close, and a stored index would quietly come to mean a
    // different room than the one under the cursor a moment ago.
    rooms_.clear();

    for (const lan::RelayRoom& h : lan::RelayRooms()) {
        RoomInfo r;
        std::snprintf(r.id,   sizeof(r.id),   "%s", h.id.c_str());
        std::snprintf(r.name, sizeof(r.name), "%s",
                      h.name.empty() ? "Untitled Room" : h.name.c_str());
        std::snprintf(r.host, sizeof(r.host), "%s",
                      h.host.empty() ? "Player" : h.host.c_str());
        // "the host did not say" stays visibly unknown rather than being filled
        // in with a plausible default, which would be a row full of numbers
        // nobody sent.
        std::snprintf(r.banlist, sizeof(r.banlist), "%s",
                      h.banlist.empty() ? "?" : h.banlist.c_str());
        std::snprintf(r.region,  sizeof(r.region),  "%s",
                      h.region.empty()  ? "?" : h.region.c_str());
        r.tag      = h.tag;
        r.players  = h.players;
        r.capacity = h.capacity;
        r.locked   = h.locked;
        // Our own room comes back in the server's listing like everyone else's —
        // there is no separate local copy to keep in step any more. It is marked
        // by id so the browser can still badge it as yours.
        r.mine     = (!my_room_id_.empty() && h.id == my_room_id_);
        // The relay measures to the SERVER, which is the same hop for every room
        // on the list — it is not the other player's latency and the column says
        // so. 0 while the first probe is still in flight; PingBars lights nothing
        // for it rather than inventing a plausible number.
        { const int ms = net::ping::LastMs(); r.ping_ms = (ms > 0) ? ms : 0; }
        rooms_.push_back(r);
    }

    // Re-find the selection by room id.
    selected_room_ = -1;
    if (sel_id_[0]) {
        for (int i = 0; i < (int)rooms_.size(); ++i) {
            if (std::strcmp(rooms_[(size_t)i].id, sel_id_) == 0) { selected_room_ = i; break; }
        }
        // The room we had selected has closed. Forget it rather than leaving a
        // JOIN button armed at nothing.
        if (selected_room_ < 0) sel_id_[0] = '\0';
    }
}

// ── CREATE ROOM ──────────────────────────────────────────────────────────────
//
// The one place the dialog's values become a live room.
//
// THERE IS NO MATCHMAKING SERVER YET, and this does not pretend otherwise. What
// it does is real: it opens the listening socket on the chosen port through the
// same transport LAN hosts with, so the room genuinely exists and someone who
// can reach this machine can connect to it. What is missing is exactly one
// thing — telling a server the room is here, so it appears in other people's
// browsers. That is the line marked below, and nothing else in this function
// changes when it lands.
//
// Deliberately NOT faked: the room is not given an invented player count, and
// its ping is this client's own measured round trip rather than a number chosen
// to look plausible. Round 164 removed a constant that read like a measurement
// from the footer; putting one back in the table would be the same mistake.
void ScreenMultiplayer::CreateRoom() {
    if (!lan::RelayOnline()) {
        // Nothing was asked for, so nothing will answer, so awaiting_room_until_
        // stays 0 and no curtain will ever take the form down. Do it here. (The
        // CREATE button is disabled without a connection, so this is the race
        // where the link drops between the click and this line.)
        show_create_dialog_ = false;
        return;
    }

    // Whatever they are hosting under is now their name everywhere. Saved here
    // rather than in the dialog, because CANCEL should not rename the player.
    //
    // The toolbar's name box and the server are brought along with it: the form
    // edits host_.name directly, so hosting under a new name without these two
    // lines left the box showing the old one and the room listing crediting the
    // old one, with nothing on screen to explain either.
    ui::host_dialog::SaveNickname(host_.name);
    std::snprintf(nick_buf_, sizeof(nick_buf_), "%s", host_.name);
    lan::RelaySetNick(host_.name);

    const bool tag = (host_.duel_mode == 1);
    const char* banlist = host_.forbidden_idx == 0 ? "TCG"
                        : host_.forbidden_idx == 1 ? "OCG" : "NA";

    // The server assigns the id and answers with it; my_room_id_ is filled in
    // from that answer, not guessed here. Capacity is what the room will
    // actually seat, which is the transport's business rather than the form's.
    lan::RelayHost(tag ? 4 : 2, tag, banlist,
                   ui::host_dialog::RegionName(host_.region_idx),
                   host_.password,
                   host_.name[0] ? host_.name : "Untitled Room");

    // The password is REAL now. It used to set a padlock icon and nothing else —
    // there was no password verb on the wire and the host accepted every
    // connection — so a locked room was locked in appearance only. The relay
    // stores a hash of it and checks every join against it.
    awaiting_room_until_ = SDL_GetTicks() + 8000;
}

void ScreenMultiplayer::BuildView(std::vector<int>& out) const {
    out.clear();
    for (int i = 0; i < (int)rooms_.size(); ++i) {
        const RoomInfo& r = rooms_[(size_t)i];
        if (!ContainsNoCase(r.name, search_buf_) && !ContainsNoCase(r.host, search_buf_))
            continue;
        if (filter_mode_ == 1 && r.tag)  continue;
        if (filter_mode_ == 2 && !r.tag) continue;
        if (filter_banlist_ > 0) {
            const char* want = kBanlistFilter[filter_banlist_];
            // "N/A" is stored as "NA"; compare on the first letter, which is
            // unique across TCG / OCG / CUSTOM / NA.
            if (std::tolower((unsigned char)r.banlist[0]) !=
                std::tolower((unsigned char)want[0])) continue;
        }
        if (filter_region_ > 0 &&
            std::strcmp(r.region, RegionFilterItems()[filter_region_]) != 0)
            continue;
        if (filter_ping_ > 0 && r.ping_ms >= kPingLimit[filter_ping_]) continue;
        out.push_back(i);
    }

    const int  col = sort_col_;
    const bool asc = sort_asc_;
    const std::vector<RoomInfo>& rooms = rooms_;
    std::stable_sort(out.begin(), out.end(), [&](int a, int b) {
        const RoomInfo& x = rooms[(size_t)a];
        const RoomInfo& y = rooms[(size_t)b];
        int c = 0;
        switch (col) {
            case 1: c = (int)x.tag - (int)y.tag; break;
            case 2: c = std::strcmp(x.banlist, y.banlist); break;
            case 3: c = x.players - y.players; break;
            case 4: c = x.ping_ms - y.ping_ms; break;
            case 5: c = std::strcmp(x.region, y.region); break;
            default: c = std::strcmp(x.name, y.name); break;
        }
        if (c == 0) c = std::strcmp(x.name, y.name);
        return asc ? (c < 0) : (c > 0);
    });
}

// ═════════════════════════════════════════════════════════════════════════════
//  THE SERVER BROWSER  —  rebuilt from the design mockup (round 191)
// ═════════════════════════════════════════════════════════════════════════════
//
// Same rules as the Duel Settings dialog and the waiting room: every number is a
// mockup pixel through theme::S(), everything is drawn from ImDrawList, and the
// page pushes its OWN font size in S() units rather than inheriting
// style.FontSizeBase (which carries the fit factor but not g_ui_scale — see
// round 188, the violent shake).
//
// kContentScale is GONE. It was 0.65, and it was never a design decision: round
// 168 found it was simply where the runaway fit had already parked itself before
// the reservation bug behind that runaway was fixed, and pinning it preserved
// the page Aimer had been looking at. The page is authored at mockup scale now,
// like its two neighbours, so a constant that exists to reproduce an accident is
// a constant that has to go.
//
// EVERY control that was clickable before is still clickable: the search box,
// the four filter dropdowns, the sortable column headers, auto-refresh, REFRESH,
// a room row (click to select, double-click to join), JOIN ROOM and CREATE ROOM.
// Join the selected room, asking for the password first if it has one.
//
// Before the relay a password was decorative — there was no password verb on the
// wire and the host accepted every connection — so JOIN never had to ask. Now
// the server checks it, and a locked room joined without one comes back "wrong
// password" with nothing on screen having asked for it.
void ScreenMultiplayer::TryJoin(App& app, const RoomInfo& r) {
    if (!lan::RelayOnline() || !r.id[0] || r.mine) return;
    std::snprintf(sel_id_, sizeof(sel_id_), "%s", r.id);
    if (r.locked && join_pw_[0] == '\0') { show_join_pw_ = true; return; }
    engine::DebugLog("[mp] joining \"%s\" (room %s)", r.name, r.id);
    lan::RelayJoin(r.id, join_pw_);
    mplobby::SetPendingOptions(host_);
    app.GoToFaded(Screen::MPLobby);
}

void ScreenMultiplayer::Render(App& app) {
    ImGuiIO& io = ImGui::GetIO();
    float sw = io.DisplaySize.x, sh = io.DisplaySize.y;
    ui::fit::CaptureBase();

    // Pump the sockets, then rebuild the listing from whatever discovery holds
    // right now. Both every frame: Update() is what actually reads the replies,
    // and harvesting every frame means a room that answers late appears on its
    // own instead of waiting for the next refresh.
    lan::Update();
    HarvestRooms();

    // The held-open CREATE form comes down mid-fade, once the curtain is dark
    // enough that it cannot be seen going. Not in the transition's action: that
    // runs at the moment the screen SWITCHES, so this screen would never draw
    // again and the form would be left in ImGui's popup stack — harmless (an
    // unsubmitted modal stops blocking after a frame) but untidy, and untidy
    // here means a stale modal in the stack while the lobby is up. Clearing it
    // while this screen is still drawing lets the dialog close itself properly.
    if (closing_create_ && app.CurtainAlpha() >= 0.85f) {
        closing_create_     = false;
        show_create_dialog_ = false;
    }

    // ── Did the server answer our CREATE? ────────────────────────────────────
    // The room id arrives a round trip after CreateRoom() asked for it, so the
    // handoff to the waiting room happens HERE rather than there. Until it
    // lands there is no room — announcing one before the server has made it is
    // how you end up in a lobby for a room that does not exist.
    if (awaiting_room_until_ != 0) {
        if (lan::IsHost() && !lan::RelayRoomId().empty()) {
            awaiting_room_until_ = 0;
            my_room_id_ = lan::RelayRoomId();
            mplobby::SetPendingOptions(host_);
            // Not GoToFaded: the CREATE form is still up (Config::hold_on_accept)
            // and has to be taken down from INSIDE the curtain's action, where
            // the screen is already black. Closing it out here would uncover the
            // browser for the length of the fade, which is the whole bug.
            App* papp = &app;
            app.RequestTransition([this, papp]() {
                show_create_dialog_ = false;
                papp->GoTo(Screen::MPLobby);
            }, App::TransSpeed::Quick);
            closing_create_ = true;
        } else if (SDL_GetTicks() > awaiting_room_until_ || !lan::RelayOnline()) {
            // Refused (the server's reason is already in StatusText) or the
            // connection went. Drop the form and re-arm the button rather than
            // sit here: the status line under the browser is what says why, and
            // it is behind the form.
            awaiting_room_until_ = 0;
            show_create_dialog_  = false;
        }
    }

    // Background
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Black());
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0, 0, 0, 0));
    ImGui::Begin("##mp_bg", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    float chrome_h = S(46.0f);
    if (ui::ChromeBar("MULTIPLAYER", sw, chrome_h)) app.GoToFaded(Screen::MainMenu);

    if (auto_refresh_) {
        const uint32_t now = SDL_GetTicks();
        if (now - last_auto_search_ >= kAutoRefreshMs) {
            last_auto_search_ = now;
            RefreshRooms();
        }
    }

    // ── The card ─────────────────────────────────────────────────────────────
    //
    // Full-bleed, unlike the dialog and the waiting room. Those are FORMS and
    // have a natural width; this is a TABLE, and a table's job is to use the
    // room it is given. It follows the window at every size.
    const float margin = S(18.0f);
    float card_w = sw - margin * 2.0f;
    float card_h = sh - chrome_h - margin * 2.0f;
    if (card_w < S(420.0f)) card_w = S(420.0f);
    if (card_h < S(240.0f)) card_h = S(240.0f);
    const float card_x = margin;
    const float card_y = chrome_h + margin;

    ui::fit::Scope card_fit(fit_);

    ImGui::SetNextWindowPos(ImVec2(card_x, card_y));
    ImGui::SetNextWindowSize(ImVec2(card_w, card_h));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, S(3.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,   ImVec2(0, 0));
    ImGui::Begin("##mp_card", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);

    // The page's own type size and frame metrics, in S() — see the header note.
    ImGui::PushFont(nullptr, kaidan::theme::FS(kaidan::theme::S(16.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(13.0f), S(12.0f)));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp(card_x, card_y);
    const ImVec2 wq(card_x + card_w, card_y + card_h);

    auto Gold   = [](float a) { return theme::U32(theme::HEX_DP_GOLD,    a); };
    auto GoldHi = [](float a) { return theme::U32(theme::HEX_DP_GOLD_HI, a); };
    auto Ink    = [](float a) { return theme::U32(theme::HEX_DP_INK,     a); };
    auto Muted  = [](float a) { return theme::U32(theme::HEX_DP_MUTED,   a); };
    ImFont* fb = fonts::Body  ? fonts::Body  : ImGui::GetFont();
    ImFont* fh = fonts::Label ? fonts::Label : ImGui::GetFont();

    // ── Panel ────────────────────────────────────────────────────────────────
    // The frame is drawn at the BASE scale, not the fitted one: the gold rim is
    // chrome, and shrinking it along with a cramped layout is what made it read
    // lighter than the deck editor's.
    {
        ui::fit::Scope base_frame(1.0f);
        ui::skin::DpPanel(dl, wp, wq);
    }

    constexpr float kPad = 26.0f;
    const float pw = card_w - S(kPad) * 2.0f;
    const float px = wp.x + S(kPad);

    // ── Header ───────────────────────────────────────────────────────────────
    float y = wp.y + S(18.0f);
    {
        const float tsz = S(24.0f);
        ui::skin::TrackedText(dl, fh, tsz, ImVec2(px, y), Ink(1.0f), "MULTIPLAYER", S(5.2f));
        const float ssz = S(13.0f);
        const float swid = ui::skin::TrackedTextWidth(fb, ssz, "SERVER BROWSER", S(2.4f));
        ui::skin::TrackedText(dl, fb, ssz,
                              ImVec2(px + pw - swid, y + (tsz - ssz) * 0.5f),
                              Muted(1.0f), "SERVER BROWSER", S(2.4f));
        // Round 210: the bands around the title and the toolbar came in — every
        // unit here is a unit the room list does not get, and the list is the
        // point of the page. S(14)+S(16) -> S(10)+S(12) around the rule, S(96)
        // -> S(84) for the toolbar wells, S(16) -> S(12) under them, and the
        // footer's own bands S(18)/S(20) -> S(14)/S(14). About a row and a half
        // of rooms at 1440p.
        y += tsz + S(10.0f);
        dl->AddLine(ImVec2(wp.x + S(10.0f), y), ImVec2(wq.x - S(10.0f), y),
                    Gold(0.25f), S(1.0f));
        y += S(12.0f);
    }

    // ── Toolbar: NICKNAME | SEARCH | FILTERS ─────────────────────────────────
    //
    // Three wells side by side, each captioned. The filters used to be a bare
    // row of dropdowns with a heading floating over them; boxing them says which
    // controls belong to which idea without a word of explanation.
    //
    // NICKNAME leads, because it is who you are and the other two are what you
    // are looking for — and it is the one thing on this page a player should
    // settle before anything else, since it is the name every room they join
    // will show. It edits the SAME store the LAN screen reads, so a name set
    // here is the name set there — one player, one nickname. Before this, the
    // only way to fix your name before joining a room was to back out to a
    // screen you were not going to use and open its host form.
    const float field_h = ui::skin::DpFieldH();
    {
        const float gap    = S(14.0f);
        const float bar_h  = S(84.0f);
        // NICKNAME is the fixed one and the other two divide what is left: a
        // name box wants about twenty characters and gains nothing from more,
        // so giving it a share of the bar would only make it grow past useful on
        // a wide window. Capped against pw as well, so a narrow window does not
        // hand a quarter of the bar to the smallest control.
        //
        // S(210) -> S(256) when the avatar medallion moved in beside the name
        // box: the extra is the medallion's own width, so the box keeps the
        // twenty characters it had.
        float nick_w = S(256.0f);
        if (nick_w > pw * 0.25f) nick_w = pw * 0.25f;
        const float srch_w = pw * 0.26f;
        const float filt_w = pw - srch_w - nick_w - gap * 2.0f;
        const float nick_x = px;
        const float srch_x = nick_x + nick_w + gap;
        const float filt_x = srch_x + srch_w + gap;

        auto well = [&](float x0, float w, const char* cap) {
            const ImVec2 a(x0, y), b(x0 + w, y + bar_h);
            dl->AddRectFilled(a, b, theme::U32(theme::HEX_BLACK, 0.22f), S(3.0f));
            dl->AddRect(a, b, Gold(0.18f), S(3.0f), 0, S(1.0f));
            const float csz = S(12.0f);
            dl->AddCircleFilled(ImVec2(a.x + S(16.0f), a.y + S(15.0f)), S(3.0f),
                                theme::U32(theme::HEX_DP_RED_T, 1.0f), 10);
            ui::skin::TrackedText(dl, fb, csz, ImVec2(a.x + S(26.0f), a.y + S(9.0f)),
                                  Gold(0.9f), cap, S(2.2f));
        };
        well(nick_x, nick_w, "NICKNAME");
        well(srch_x, srch_w, "SEARCH");
        well(filt_x, filt_w, "FILTERS");

        // One labelled field, wherever it goes. Two copies of "caption above, box
        // below" is two places for the same two offsets to drift apart.
        //
        // No width parameter: the caption hangs off the well's LEFT edge and the
        // field below it is sized by the caller, so a width was passed by both
        // call sites and read by neither. (MSVC C4100, from Aimer's build — this
        // container's sweep was running -Wno-unused-parameter and never saw it.)
        auto labelled = [&](float x0, const char* label) {
            const float lsz = S(12.0f);
            ui::skin::TrackedText(dl, fb, lsz, ImVec2(x0 + S(16.0f), y + S(28.0f)),
                                  Muted(1.0f), label, S(2.1f));
            ImGui::SetCursorScreenPos(ImVec2(x0 + S(16.0f), y + S(43.0f)));
        };

        // NICKNAME: the one name, editable from here.
        {
            labelled(nick_x, "YOUR NAME");

            // ── The player's card: avatar, name, record ──────────────────────
            // The medallion sits in the name row and is as tall as the field, so
            // the well keeps its height. Clicking it steps to the next emblem.
            // All of it is local: nothing here is sent to the server, which has
            // no verb for an avatar or a record.
            const float av_r = field_h * 0.5f;
            const ImVec2 av_c(nick_x + S(16.0f) + av_r, y + S(43.0f) + field_h * 0.5f);
            // The "change" badge first, so it wins the hover test over the
            // medallion it sits on: emblem step, Image..., Remove image. The
            // avatar is shared with the players of a room you are in (by the
            // room, not by this browser — the server has no verb for it).
            profile::AvatarBadge("mp_av", av_c, av_r);
            ImGui::SetCursorScreenPos(ImVec2(av_c.x - av_r, av_c.y - av_r));
            ImGui::InvisibleButton("##mp_avatar", ImVec2(av_r * 2.0f, av_r * 2.0f));
            const bool  av_hot = ImGui::IsItemHovered();
            const float av_t   = ui::skin::Anim(ImGui::GetItemID(), av_hot);
            if (av_hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) profile::CycleAvatar();
            profile::DrawAvatar(dl, av_c, av_r, profile::Avatar());
            if (av_t > 0.0f)
                dl->AddCircle(av_c, av_r + S(2.5f), GoldHi(0.85f * av_t), 32, S(1.2f));
            profile::DrawAvatarBadge(dl, av_c, av_r);

            // The record, on the caption's line. Dropped rather than squeezed
            // when the well is too narrow to hold it beside "YOUR NAME".
            {
                char rec[40]; profile::FormatRecord(rec, sizeof(rec));
                const float rsz = S(12.0f);
                const float rw  = ui::skin::TrackedTextWidth(fb, rsz, rec, S(1.2f));
                const float lw  = ui::skin::TrackedTextWidth(fb, S(12.0f), "YOUR NAME", S(2.1f));
                if (lw + S(12.0f) + rw <= nick_w - S(32.0f))
                    ui::skin::TrackedText(dl, fb, rsz,
                                          ImVec2(nick_x + nick_w - S(16.0f) - rw, y + S(28.0f)),
                                          Gold(0.95f), rec, S(1.2f));
            }

            const float av_adv = av_r * 2.0f + S(10.0f);
            ImGui::SetCursorScreenPos(ImVec2(nick_x + S(16.0f) + av_adv, y + S(43.0f)));
            ui::skin::DpTextField("mp_nick", nick_buf_, sizeof(nick_buf_),
                                  nick_w - S(32.0f) - av_adv, field_h, 0, "Player");
            // Committed when the box is LEFT (or Enter is pressed), not on every
            // keystroke. Per-keystroke would rewrite player.cfg once per letter
            // and — far worse — send the relay a rename per letter, so everyone
            // watching the room list would see the name spelled out one
            // character at a time.
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                // A name that is only spaces reads as blank in every room list
                // there is, and the server trims it to nothing and refuses it.
                std::string n = nick_buf_;
                while (!n.empty() && std::isspace((unsigned char)n.front())) n.erase(n.begin());
                while (!n.empty() && std::isspace((unsigned char)n.back()))  n.pop_back();
                if (n.empty()) n = "Player";
                std::snprintf(nick_buf_,  sizeof(nick_buf_),  "%s", n.c_str());
                std::snprintf(host_.name, sizeof(host_.name), "%s", n.c_str());
                ui::host_dialog::SaveNickname(n.c_str());  // LAN re-reads this on entry
                lan::RelaySetNick(n);                      // and the server, live
            }
        }

        // SEARCH.
        {
            labelled(srch_x, "ROOM / HOST");
            ui::skin::DpTextField("mp_search", search_buf_, sizeof(search_buf_),
                                  srch_w - S(32.0f), field_h, 0,
                                  "Search by room name or host");
        }

        // FILTERS: four dropdowns, and nothing else.
        //
        // AUTO-REFRESH and REFRESH used to share the caption line with them, and
        // they collided with it: the tick box sat over the last letters of
        // REGION (measured off Aimer's screenshot at 737..767 against REGION's
        // 672..759) and the REFRESH plate's left edge landed two pixels from
        // PING. Nudging widths would have bought a few pixels at one window size
        // and lost them at the next — the row simply had two jobs.
        //
        // They live on the table's heading row now, which is where the LAN
        // browser has always put them. Aimer: "can you replicate the refresh bar
        // that LAN uses". So the captions get the whole line back, and the two
        // browsers stop being two different answers to one question.
        {
            const float fx = filt_x;

            // The four dropdowns, evenly across the well.
            const float fgap = S(10.0f);
            const float cw   = (filt_w - S(32.0f) - fgap * 3.0f) / 4.0f;
            auto filter = [&](int i, const char* label, int* v,
                              const char* const* items, int n) {
                const float cx = fx + S(16.0f) + (float)i * (cw + fgap);
                const float lsz = S(12.0f);
                ui::skin::TrackedText(dl, fb, lsz, ImVec2(cx, y + S(28.0f)),
                                      Muted(1.0f), label, S(2.1f));
                ImGui::SetCursorScreenPos(ImVec2(cx, y + S(43.0f)));
                char cid[24]; std::snprintf(cid, sizeof(cid), "mpf%d", i);
                ui::skin::DpCombo(cid, v, items, n, cw, field_h);
            };
            filter(0, "MODE",    &filter_mode_,    kModeFilter,    3);
            filter(1, "BANLIST", &filter_banlist_, kBanlistFilter, 5);
            filter(2, "REGION",  &filter_region_,  RegionFilterItems(), RegionFilterCount());
            filter(3, "PING",    &filter_ping_,    kPingFilter,    4);
        }
        y += bar_h + S(12.0f);
    }

    // ── Footer geometry, measured before the body so the table can have the
    //    rest and the footer can be pinned to the bottom rim ─────────────────
    const float foot_bh = ui::skin::DpFootH();
    const float foot_h  = S(14.0f) + foot_bh + S(14.0f) + S(1.0f);
    const float body_y0 = y;
    const float body_h  = (wq.y - foot_h) - body_y0 - S(10.0f);

    // ── AVAILABLE ROOMS | ROOM DETAILS ───────────────────────────────────────
    std::vector<int> view;
    BuildView(view);

    const float dgap  = S(14.0f);
    // The details column is a fraction, not a constant: on a wide monitor a
    // fixed S(250) is a sliver beside the table, and on a narrow one it is half
    // the page. Clamped at both ends so it stays a panel either way.
    float det_w = pw * 0.26f;
    if (det_w < S(230.0f)) det_w = S(230.0f);
    if (det_w > S(360.0f)) det_w = S(360.0f);
    if (det_w > pw * 0.45f) det_w = pw * 0.45f;
    const float tbl_w = pw - det_w - dgap;

    {
        const ImVec2 a(px, body_y0), b(px + tbl_w, body_y0 + body_h);
        dl->AddRectFilled(a, b, theme::U32(theme::HEX_BLACK, 0.22f), S(3.0f));
        dl->AddRect(a, b, Gold(0.18f), S(3.0f), 0, S(1.0f));

        // ── Heading row: title, count, auto-refresh, REFRESH ─────────────────
        //
        // Laid out by hand rather than through DpSectionHead, for the same reason
        // the LAN browser's is: the section head draws a title and ONE right-hand
        // readout, and this row carries four things. Deliberately the same
        // numbers as LAN's — S(50) band, S(18) inset, the count S(16) after the
        // title, REFRESH at S(150) x DpButtonH() as the PRIMARY plate, the tick
        // box S(16) to its left. Aimer asked for this bar to be that bar, and two
        // browsers that do the same job should not wear two different chromes.
        const float hdr_h = S(50.0f);
        {
            const float hsz = S(16.25f);        // DpSectionHead's size, by hand
            const float hy  = a.y + (hdr_h - hsz) * 0.5f;
            const char* title = "AVAILABLE ROOMS";
            ui::skin::TrackedText(dl, fh, hsz, ImVec2(a.x + S(18.0f), hy),
                                  Gold(1.0f), title, S(3.1f));

            char cnt[48];
            // Asking, or still shaking hands with the server: either way the
            // number is not in yet. The trailing dots are drawn, and move.
            const bool linking = lan::IsRelay() && !lan::RelayOnline();
            const bool asking  = linking ||
                                 (refresh_until_ != 0 && SDL_GetTicks() < refresh_until_);
            if (linking)
                std::snprintf(cnt, sizeof(cnt), "CONNECTING TO THE SERVER");
            else if (asking)
                std::snprintf(cnt, sizeof(cnt), "ASKING THE SERVER");
            else
                std::snprintf(cnt, sizeof(cnt), "%d ROOM%s FOUND",
                              (int)view.size(), view.size() == 1 ? "" : "S");
            const float csz = S(13.0f);
            const float cnt_x = a.x + S(18.0f)
                              + ui::skin::TrackedTextWidth(fh, hsz, title, S(3.1f))
                              + S(16.0f);
            ui::skin::TrackedText(dl, fb, csz,
                ImVec2(cnt_x, a.y + (hdr_h - csz) * 0.5f),
                Muted(1.0f), cnt, S(1.3f));
            if (asking)
                WaitDots(dl, ImVec2(cnt_x + ui::skin::TrackedTextWidth(fb, csz, cnt, S(1.3f))
                                    + S(6.0f), a.y + hdr_h * 0.5f),
                         S(2.2f), theme::HEX_DP_GOLD_HI);

            const bool  offline = !lan::RelayOnline();
            const float rb_w = S(150.0f), rb_h = ui::skin::DpButtonH();
            const float rb_y = a.y + (hdr_h - rb_h) * 0.5f;
            ImGui::SetCursorScreenPos(ImVec2(b.x - S(18.0f) - rb_w, rb_y));
            if (offline) ImGui::BeginDisabled();
            if (ui::skin::DpButton("mp_refresh", "Refresh", rb_w, rb_h, true) && !offline) {
                RefreshRooms();
                last_auto_search_ = SDL_GetTicks();
            }
            if (offline) ImGui::EndDisabled();

            char lbl[40];
            std::snprintf(lbl, sizeof(lbl), "AUTO-REFRESH (%us)",
                          (unsigned)(kAutoRefreshMs / 1000));
            const float aw = ui::skin::DpCheckWidth(lbl);
            ImGui::SetCursorScreenPos(ImVec2(b.x - S(18.0f) - rb_w - S(16.0f) - aw, rb_y));
            if (ui::skin::DpCheck("mp_auto", lbl, &auto_refresh_, rb_h))
                last_auto_search_ = SDL_GetTicks();
        }
        float ty = a.y + hdr_h;

        // ── Column headers, and they SORT ────────────────────────────────────
        struct Col { const char* name; float frac; };
        static const Col kC[6] = {
            { "Room Name", 0.34f }, { "Mode",   0.11f }, { "Banlist", 0.13f },
            { "Players",   0.13f }, { "Ping",   0.13f }, { "Region",  0.16f },
        };
        const float ix = a.x + S(14.0f);
        const float iw = tbl_w - S(28.0f);
        const float hsz = S(12.0f);
        const float hh  = S(26.0f);
        {
            float cx = ix;
            for (int c = 0; c < 6; ++c) {
                const float cwid = iw * kC[c].frac;
                ImGui::SetCursorScreenPos(ImVec2(cx, ty));
                ImGui::PushID(c);
                ImGui::InvisibleButton("##h", ImVec2(cwid, hh));
                const bool hhot = ImGui::IsItemHovered();
                if (hhot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    // Same column: flip. Different column: adopt it, ascending.
                    if (sort_col_ == c) sort_asc_ = !sort_asc_;
                    else { sort_col_ = c; sort_asc_ = true; }
                }
                ImGui::PopID();
                char up[24]; ui::skin::UpperCaption(kC[c].name, up, sizeof(up));
                const bool on = (sort_col_ == c);
                ui::skin::TrackedText(dl, fb, hsz, ImVec2(cx, ty + (hh - hsz) * 0.5f),
                                      on ? Gold(1.0f) : (hhot ? GoldHi(0.9f) : Muted(1.0f)),
                                      up, S(1.6f));
                if (on) {
                    // A small triangle, pointing the way the list is going.
                    const float aw = S(4.0f);
                    const float axx = cx + ui::skin::TrackedTextWidth(fb, hsz, up, S(1.6f))
                                    + S(7.0f);
                    const float ayy = ty + hh * 0.5f;
                    if (sort_asc_)
                        dl->AddTriangleFilled(ImVec2(axx - aw, ayy + aw * 0.6f),
                                              ImVec2(axx + aw, ayy + aw * 0.6f),
                                              ImVec2(axx, ayy - aw * 0.7f), Gold(1.0f));
                    else
                        dl->AddTriangleFilled(ImVec2(axx - aw, ayy - aw * 0.6f),
                                              ImVec2(axx + aw, ayy - aw * 0.6f),
                                              ImVec2(axx, ayy + aw * 0.7f), Gold(1.0f));
                }
                cx += cwid;
            }
            ty += hh;
            dl->AddLine(ImVec2(a.x + S(10.0f), ty), ImVec2(b.x - S(10.0f), ty),
                        Gold(0.22f), S(1.0f));
            ty += S(2.0f);
        }

        // ── The rows ─────────────────────────────────────────────────────────
        const float list_h = (b.y - S(10.0f)) - ty;
        ImGui::SetCursorScreenPos(ImVec2(a.x + S(1.0f), ty));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,          theme::Col(theme::HEX_BLACK, 0.28f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,        theme::Col(theme::HEX_DP_GOLD, 0.42f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, theme::Col(theme::HEX_DP_GOLD, 0.72f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive,  theme::Col(theme::HEX_DP_GOLD_HI, 0.95f));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, S(12.0f));
        ImGui::BeginChild("##mp_rows", ImVec2(tbl_w - S(2.0f), list_h > S(40.0f) ? list_h : S(40.0f)),
                          0, ImGuiWindowFlags_NoBackground);
        ImDrawList* rd = ImGui::GetWindowDrawList();

        if (view.empty()) {
            // ONE line, centred, and nothing else. It used to be a globe, a
            // title and an explanatory sentence stacked in the middle of the
            // table — three marks to say a number that is already printed in
            // the heading above ("0 rooms") and in the footer below. Aimer asked
            // for this to match the LAN browser, and the LAN mockup is right:
            // an empty table needs a label, not a poster.
            //
            // A filter that hides everything is still worth telling apart from
            // an empty network — the first is the user's doing and one click
            // from fixed.
            // The relay answers a listing request in one round trip, far faster
            // than a UDP search window — so "searching" is a short lit period
            // after asking, not a real wait on anything.
            // Not yet through the server's handshake is a different wait from a
            // listing in flight, and "No Rooms Found" would be a claim about a
            // list nobody has been able to ask for.
            const bool linking   = lan::IsRelay() && !lan::RelayOnline();
            const bool searching = linking || (SDL_GetTicks() < refresh_until_);
            const char* t1 = rooms_.empty()
                           ? (linking   ? "Connecting to the Server"
                              : searching ? "Searching the Network" : "No Rooms Found")
                           : "No Rooms Match Your Filters";
            char up[48]; ui::skin::UpperCaption(t1, up, sizeof(up));
            const float esz = S(15.0f), etr = S(3.0f);
            const float ew  = ui::skin::TrackedTextWidth(fh, esz, up, etr);
            const ImVec2 ep = ImGui::GetCursorScreenPos();
            const float  ey = ep.y + (list_h - esz) * 0.5f;
            const float  ex = a.x + tbl_w * 0.5f - ew * 0.5f;
            ui::skin::TrackedText(rd, fh, esz, ImVec2(ex, ey), Muted(1.0f), up, etr);
            // The scanning dots, where the mockup puts its one: three, pulsing in
            // turn, so the line reads as waiting rather than as a blinking cursor.
            if (searching && rooms_.empty())
                WaitDots(rd, ImVec2(ex + ew + S(8.0f), ey + esz * 0.5f),
                         S(2.6f), theme::HEX_DP_GOLD_HI);
        } else {
            const float row_h = S(44.0f);
            const float rsz   = S(15.0f);

            // Where the list begins — the deselect backdrop goes back here
            // AFTER the rows. See the note where it is submitted.
            const ImVec2 list_top = ImGui::GetCursorScreenPos();

            for (int vi = 0; vi < (int)view.size(); ++vi) {
                const int ri = view[(size_t)vi];
                const RoomInfo& r = rooms_[(size_t)ri];
                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                char id[24]; std::snprintf(id, sizeof(id), "##r%d", ri);
                ImGui::InvisibleButton(id, ImVec2(tbl_w - S(14.0f), row_h));
                const bool hot = ImGui::IsItemHovered();
                const bool sel = (selected_room_ == ri);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    selected_room_ = ri;
                    // Remember WHICH ROOM, not which row: HarvestRooms rebuilds
                    // the listing every frame and re-derives the index from these.
                    std::snprintf(sel_id_, sizeof(sel_id_), "%s", r.id);
                }
                // Double-click joins, exactly as it did before.
                if (hot && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    TryJoin(app, r);
                }
                if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

                const ImVec2 q0(p0.x + tbl_w - S(14.0f), p0.y + row_h);
                // Eased, like every other plate in the game: the wash follows
                // the pointer in and out, and the selection plate fades up
                // instead of snapping. The selection is keyed by ROOM ID, not by
                // the row's item id — rows are numbered by listing index, and
                // the listing re-sorts, so an index-keyed fade would hand one
                // room's half-finished plate to whichever room took its place.
                const float hov_t = ui::skin::Anim(ImGui::GetItemID(), hot);
                ImGui::PushID("mp_sel");
                const float sel_t = ui::skin::Anim(ImGui::GetID(r.id), sel, 7.0f);
                ImGui::PopID();
                if (sel_t > 0.0f) {
                    ui::skin::GradientRect(rd, p0, q0,
                                           theme::U32(theme::HEX_DP_RED_T, 0.42f * sel_t),
                                           theme::U32(theme::HEX_DP_RED_B, 0.42f * sel_t), S(2.0f));
                    rd->AddRect(p0, q0, Gold(0.75f * sel_t), S(2.0f), 0, S(1.0f));
                }
                if (hov_t > 0.0f && sel_t < 1.0f)
                    rd->AddRectFilled(p0, q0, Gold(0.07f * hov_t * (1.0f - sel_t)), S(2.0f));
                rd->AddLine(ImVec2(p0.x + S(6.0f), q0.y), ImVec2(q0.x - S(6.0f), q0.y),
                            Gold(0.10f), S(1.0f));

                float cx = p0.x + S(12.0f);
                const float cy = p0.y + (row_h - rsz) * 0.5f;
                auto cell = [&](int c, const char* txt, ImU32 col) {
                    const float cwid = iw * kC[c].frac;
                    ui::skin::FitTextOneLine(rd, fb, rsz, ImVec2(cx, cy), col, txt,
                                             cwid - S(10.0f));
                    cx += cwid;
                };
                auto chip = [&](int c, const char* txt) {
                    const float cwid = iw * kC[c].frac;
                    ui::skin::TagChipAt(rd,
                        ImVec2(cx, p0.y + (row_h - ui::skin::TagChipHeight()) * 0.5f),
                        txt, ui::skin::TagHueBanlist(txt));
                    cx += cwid;
                };
                // A room YOU created reads in gold: it is the one row in the list
                // you cannot join, and saying so once here is better than a
                // disabled button explaining it later.
                // Values, not labels: Ink. They were drawn in Muted, which is
                // the colour for the column HEADINGS above them, and a row whose
                // content is dimmer than its heading is backwards — Aimer's
                // "mode/banlist/ping/players/region ... too dim to see".
                cell(0, r.name[0] ? r.name : "Untitled Room",
                     r.mine ? Gold(1.0f) : Ink(0.97f));
                cell(1, r.tag ? "Tag" : "Single", Ink(0.92f));
                // The banlist is a coloured chip again — TCG green, OCG blue,
                // CUSTOM gold, N/A violet. skin::TagChipAt and TagHueBanlist
                // have been here since before the design port; the round-191
                // rebuild flattened them to grey text and lost the one column
                // you can read at a glance without reading it.
                //
                // A chip is a positive statement, so only a room that actually
                // SAID gets one: "?" is what HarvestRooms writes for a reply
                // that carried no banlist, and unknown stays a plain dash.
                if (r.banlist[0] && r.banlist[0] != '?')
                    chip(2, r.banlist);
                else
                    cell(2, "--", Muted(1.0f));
                { char pc[16]; std::snprintf(pc, sizeof(pc), "%d / %d", r.players, r.capacity);
                  cell(3, pc, r.players >= r.capacity ? theme::U32(theme::HEX_DP_DANGER, 1.0f)
                                                      : Ink(0.92f)); }
                // The signal meter beside the figure, in the figure's own hue.
                // Only when there IS a figure: with no measurement in yet the
                // cell stays a plain dash, and no bars are drawn at all — four
                // dim stubs would still be a meter, reading "no signal" about a
                // connection nobody has measured.
                if (r.ping_ms > 0) {
                    char pg[16]; std::snprintf(pg, sizeof(pg), "%d ms", r.ping_ms);
                    const float cwid = iw * kC[4].frac;
                    const ImU32 pc   = theme::U32(ui::skin::PingHue(r.ping_ms), 1.0f);
                    const float bh   = S(13.0f);
                    const float badv = S(22.0f);      // the meter's width, and its gap
                    ui::skin::PingBars(rd, ImVec2(cx, p0.y + (row_h - bh) * 0.5f), bh,
                                       ui::skin::PingBarCount(r.ping_ms), pc);
                    ui::skin::FitTextOneLine(rd, fb, rsz, ImVec2(cx + badv, cy), pc, pg,
                                             cwid - S(10.0f) - badv);
                    cx += cwid;
                } else {
                    cell(4, "--", Muted(1.0f));
                }
                cell(5, r.region[0] ? r.region : "--", Ink(0.92f));

                // The padlock sits at the right edge, outside the columns: it is
                // a property of the room, not a value in one.
                if (r.locked) {
                    const float ls = S(11.0f);
                    const ImVec2 la(q0.x - S(20.0f), p0.y + (row_h - ls) * 0.5f);
                    rd->AddRectFilled(ImVec2(la.x, la.y + ls * 0.42f),
                                      ImVec2(la.x + ls, la.y + ls), Gold(0.85f), S(1.0f));
                    rd->AddCircle(ImVec2(la.x + ls * 0.5f, la.y + ls * 0.42f), ls * 0.30f,
                                  Gold(0.85f), 12, S(1.4f));
                }
            }

            // ── Clicking empty space clears the selection ────────────────────
            // AFTER the rows, and this is the same fix applied to the LAN
            // browser in round 216: "the lobby selected doesnt highlight up".
            //
            // ImGui hit-tests overlapping items FIRST-come. ItemHoverable
            // rejects an item when g.HoveredId is already taken by another, so
            // a backdrop covering the whole list and submitted BEFORE the rows
            // claims every click in it and the rows are never hovered and never
            // clicked. The comment that used to sit above the loop said the
            // opposite of how ImGui works, which is why it survived a
            // rims-and-handlers audit.
            //
            // Submitted last it is correct by construction and needs no
            // AllowOverlap flag: a row takes the hover wherever there IS a row,
            // and the backdrop only ever gets what is left over. Sized to the
            // greater of the visible area and the rows so it adds no scroll,
            // and the cursor is restored so the rows own the scroll extent.
            {
                const ImVec2 after = ImGui::GetCursorScreenPos();
                const float rows_h = row_h * (float)view.size();
                ImGui::SetCursorScreenPos(list_top);
                ImGui::InvisibleButton("##mp_deselect",
                    ImVec2(tbl_w - S(14.0f), rows_h > list_h ? rows_h : list_h));
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    // sel_id_ too: HarvestRooms re-finds the selection from the
                    // room id every frame, so clearing only the index would put
                    // it straight back.
                    selected_room_ = -1;
                    sel_id_[0]     = '\0';
                }
                ImGui::SetCursorScreenPos(after);
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(5);
    }

    // ── ROOM DETAILS ─────────────────────────────────────────────────────────
    {
        const float dx = px + tbl_w + dgap;
        const ImVec2 a(dx, body_y0), b(dx + det_w, body_y0 + body_h);
        dl->AddRectFilled(a, b, theme::U32(theme::HEX_BLACK, 0.22f), S(3.0f));
        dl->AddRect(a, b, Gold(0.18f), S(3.0f), 0, S(1.0f));

        ImGui::SetCursorScreenPos(ImVec2(a.x + S(16.0f), a.y + S(12.0f)));
        ui::skin::DpSectionHead(det_w - S(32.0f), "Room Details");
        float dy = ImGui::GetCursorScreenPos().y + S(10.0f);

        const bool have = (selected_room_ >= 0 && selected_room_ < (int)rooms_.size());
        if (!have) {
            const float s1 = S(16.0f), s2 = S(13.0f);
            const float cx = a.x + det_w * 0.5f;
            const float w1 = fb->CalcTextSizeA(s1, FLT_MAX, 0.0f, "Select a room").x;
            dl->AddText(fb, s1, ImVec2(cx - w1 * 0.5f, a.y + body_h * 0.42f),
                        Muted(1.0f), "Select a room");
            const char* t2 = "to see its rules and players";
            const float w2 = fb->CalcTextSizeA(s2, FLT_MAX, 0.0f, t2).x;
            dl->AddText(fb, s2, ImVec2(cx - w2 * 0.5f, a.y + body_h * 0.42f + s1 + S(6.0f)),
                        Muted(0.75f), t2);
        } else {
            const RoomInfo& r = rooms_[(size_t)selected_room_];
            const float nsz = S(19.0f);
            ui::skin::FitTextOneLine(dl, fb, nsz, ImVec2(a.x + S(16.0f), dy),
                                     r.mine ? Gold(1.0f) : Ink(1.0f),
                                     r.name[0] ? r.name : "Untitled Room",
                                     det_w - S(32.0f));
            dy += nsz + S(6.0f);
            { char hb[80]; std::snprintf(hb, sizeof(hb), "Hosted by %s",
                                         r.host[0] ? r.host : "unknown");
              // A medallion for the host. Our own room wears our own avatar;
              // anyone else's gets the neutral one, picked from their name —
              // the listing carries a name and nothing else about them.
              const float hr = S(9.0f);
              const ImVec2 hc(a.x + S(16.0f) + hr, dy + S(7.0f));
              if (r.mine) profile::DrawAvatar(dl, hc, hr, profile::Avatar());
              else        profile::DrawNeutralAvatar(dl, hc, hr, r.host);
              const float hadv = hr * 2.0f + S(8.0f);
              ui::skin::FitTextOneLine(dl, fb, S(14.0f), ImVec2(a.x + S(16.0f) + hadv, dy),
                                       Muted(1.0f), hb, det_w - S(32.0f) - hadv); }
            dy += S(14.0f) + S(14.0f);
            dl->AddLine(ImVec2(a.x + S(14.0f), dy), ImVec2(b.x - S(14.0f), dy),
                        Gold(0.14f), S(1.0f));
            dy += S(12.0f);

            const float ksz = S(12.5f), vsz = S(14.5f), rowh = S(26.0f);
            auto drow = [&](const char* k, const char* v, ImU32 col) {
                char up[32]; ui::skin::UpperCaption(k, up, sizeof(up));
                ui::skin::TrackedText(dl, fb, ksz, ImVec2(a.x + S(16.0f), dy + (rowh - ksz) * 0.5f),
                                      Muted(1.0f), up, S(1.7f));
                const float vw = ui::skin::TrackedTextWidth(fb, vsz, v, S(0.6f));
                ui::skin::FitTextOneLine(dl, fb, vsz,
                                         ImVec2(b.x - S(16.0f) - vw, dy + (rowh - vsz) * 0.5f),
                                         col, v, det_w * 0.55f);
                dy += rowh;
            };
            char pcv[16]; std::snprintf(pcv, sizeof(pcv), "%d / %d", r.players, r.capacity);
            char pgv[16];
            if (r.ping_ms > 0) std::snprintf(pgv, sizeof(pgv), "%d ms", r.ping_ms);
            else               std::snprintf(pgv, sizeof(pgv), "--");
            drow("Mode",    r.tag ? "Double (Tag)" : "Single", Ink(0.95f));
            drow("Banlist", (r.banlist[0] && r.banlist[0] != '?') ? r.banlist : "--",
                 (r.banlist[0] && r.banlist[0] != '?')
                     ? theme::U32(ui::skin::TagHueBanlist(r.banlist), 1.0f)
                     : Muted(1.0f));
            drow("Region",  r.region[0]  ? r.region  : "--",   Ink(0.95f));
            drow("Players", pcv, r.players >= r.capacity ? theme::U32(theme::HEX_DP_DANGER, 1.0f)
                                                         : Ink(0.95f));
            {
                const float ping_y = dy;      // drow advances dy; the meter wants this row
                drow("Ping",    pgv, r.ping_ms > 0 ? theme::U32(ui::skin::PingHue(r.ping_ms), 1.0f)
                                                   : Muted(1.0f));
                // The same meter the table row carries, left of the figure. And
                // the same rule: no measurement, no bars.
                if (r.ping_ms > 0) {
                    const float bh = S(13.0f);
                    const float vw = ui::skin::TrackedTextWidth(fb, vsz, pgv, S(0.6f));
                    ui::skin::PingBars(dl,
                        ImVec2(b.x - S(16.0f) - vw - S(24.0f), ping_y + (rowh - bh) * 0.5f),
                        bh, ui::skin::PingBarCount(r.ping_ms),
                        theme::U32(ui::skin::PingHue(r.ping_ms), 1.0f));
                }
            }
            drow("Access",  r.locked ? "Password" : "Open",
                 r.locked ? theme::U32(theme::HEX_AMBER, 1.0f) : theme::U32(theme::HEX_DP_OK, 1.0f));
            if (r.mine) {
                dy += S(8.0f);
                ui::skin::FitTextOneLine(dl, fb, S(13.0f), ImVec2(a.x + S(16.0f), dy),
                                         Gold(1.0f), "This is your room.", det_w - S(32.0f));
            }
        }
    }

    // ── Footer ───────────────────────────────────────────────────────────────
    const float fy = wq.y - foot_h;
    dl->AddLine(ImVec2(wp.x + S(10.0f), fy), ImVec2(wq.x - S(10.0f), fy),
                Gold(0.25f), S(1.0f));
    {
        const float by = fy + S(14.0f);   // in step with foot_h's top band

        // CONNECTED REGION: the globe, the region, its bars and the round trip.
        // The ping is a real TCP-connect-time probe on a worker thread (not
        // ICMP), read here as two atomics.
        {
            const int  ms     = net::ping::LastMs();
            const bool online = net::ping::Online() && ms >= 0;

            // The globe, SMALL and inline. It was S(40) and stacked above the
            // caption, which made a decorative icon the tallest thing in the
            // band; beside the words it is a status light, which is all it was
            // ever meant to be.
            const float gs = S(26.0f);
            const float gy = by + (foot_bh - gs) * 0.5f;
            // Offline is the same globe, dimmed and a little desaturated
            // (the old globe_inactive.png was exactly that, as a second file).
            int giw = 0, gih = 0;
            if (ImTextureID g = textures::GetUI("icons/globe_active", &giw, &gih)) {
                const float asp = (gih > 0) ? (float)giw / (float)gih : 1.0f;
                const ImVec2 d  = ui::skin::FitAspect(ImVec2(gs, gs), asp);
                const ImU32 tint = online ? IM_COL32_WHITE : IM_COL32(178, 168, 172, 255);
                dl->AddImage(g, ImVec2(px + (gs - d.x) * 0.5f, gy + (gs - d.y) * 0.5f),
                             ImVec2(px + (gs + d.x) * 0.5f, gy + (gs + d.y) * 0.5f),
                             ImVec2(0, 0), ImVec2(1, 1), tint);
            } else {
                // Missing or still loading. A ring rather than nothing, so the
                // row never collapses to a gap and a missing file is visible.
                dl->AddCircle(ImVec2(px + gs * 0.5f, gy + gs * 0.5f), gs * 0.42f,
                              theme::U32(online ? theme::HEX_DP_GOLD : theme::HEX_DP_MUTED, 0.9f),
                              24, S(1.6f));
            }

            float tx = px + gs + S(12.0f);
            const float csz = S(11.0f);
            ui::skin::TrackedText(dl, fb, csz, ImVec2(tx, by + S(6.0f)),
                                  Gold(0.9f), "CONNECTED REGION", S(2.0f));
            const float rsz = S(15.0f);
            const char* rn = ui::host_dialog::RegionName(host_.region_idx);
            ui::skin::TrackedText(dl, fb, rsz, ImVec2(tx, by + S(22.0f)),
                                  online ? Ink(1.0f) : Muted(1.0f), rn, S(0.8f));
            tx += ui::skin::TrackedTextWidth(fb, rsz, rn, S(0.8f)) + S(14.0f);

            const int bars = online ? ui::skin::PingBarCount(ms) : 0;
            const ImU32 bc = online ? theme::U32(ui::skin::PingHue(ms), 1.0f) : Muted(0.8f);
            ui::skin::PingBars(dl, ImVec2(tx, by + S(20.0f)), S(15.0f), bars, bc);
            tx += S(26.0f);
            char msb[24];
            if (online) std::snprintf(msb, sizeof(msb), "%d ms", ms);
            else        std::snprintf(msb, sizeof(msb), "offline");
            ui::skin::TrackedText(dl, fb, S(14.0f), ImVec2(tx, by + S(22.0f)),
                                  bc, msb, S(0.8f));
        }

        // JOIN ROOM / CREATE ROOM.
        {
            const float jw = S(190.0f), cwid = S(200.0f), g = S(12.0f);
            const bool can_join =
                (lan::RelayOnline() &&
                 selected_room_ >= 0 && selected_room_ < (int)rooms_.size() &&
                 !rooms_[(size_t)selected_room_].mine &&
                 rooms_[(size_t)selected_room_].id[0] != '\0');

            ImGui::SetCursorScreenPos(ImVec2(wq.x - S(kPad) - cwid, by));
            if (ui::skin::DpButton("mp_create", "Create Room", cwid, foot_bh, true)) {
                host_.region_idx  = filter_region_ > 0 ? filter_region_ - 1 : host_.region_idx;
                show_create_dialog_ = true;
            }
            ImGui::SetCursorScreenPos(ImVec2(wq.x - S(kPad) - cwid - g - jw, by));
            if (!can_join) ImGui::BeginDisabled();
            if (ui::skin::DpButton("mp_join", "Join Room", jw, foot_bh, false) && can_join) {
                TryJoin(app, rooms_[(size_t)selected_room_]);
            }
            // (TryJoin carries the player to MULTIPLAYER's own waiting room —
            // literally the same class as the LAN lobby, a second instance in
            // multiplayer mode, so BACK out of it returns here rather than
            // dropping the player into the LAN section.)
            if (!can_join) ImGui::EndDisabled();
        }
    }

    // ── What the page NEEDS, for the fit solver ──────────────────────────────
    //
    // The room list is ELASTIC: it swallows every pixel the rest of the page
    // gives up, so its drawn height says nothing. The requirement is everything
    // above it, plus the list's FLOOR, plus the footer — a quantity the answer
    // cannot move. Feeding the solver a measured height here is what let round
    // 167's reservation error ratchet the whole page down to the 0.55 floor.
    {
        const float list_min = S(26.0f) + S(44.0f) * 3.0f;   // header + three rows
        const float need = (body_y0 - wp.y) + list_min + S(24.0f) + foot_h;
        ui::fit::Solve(fit_, need, card_h);
    }

    ImGui::PopStyleVar();   // FramePadding
    ImGui::PopFont();
    ImGui::End();   // card
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);

    // ── CREATE ROOM dialog ──────────────────────────────────────────────────
    // Same form LAN hosts with, plus SERVER REGION. Drawn after the card's End()
    // for the same reason LAN draws it there: it is a modal over the whole
    // screen, not a part of the card, and the fit factor it uses must not be
    // multiplied by the card's.
    {
        card_fit.Release();     // the dialog is not part of the card — see ui::fit::Scope

        // CREATE ROOM *is* DUEL SETTINGS.
        //
        // Same form, same box, same place on the screen, same section heading,
        // same field captions. The only things that differ are the two strings
        // that have to: the title, and the caption on the accept button. It had
        // been quietly diverging — "ROOM SETTINGS", "Room Name", and a box
        // centred on the whole screen rather than in the band the LAN dialog
        // uses — and three cosmetic differences between two identical forms read
        // as two different screens.
        //
        // The box comes from host_dialog::DialogBox rather than from THIS
        // screen's card, whose card is full-bleed: anchoring to it would put the
        // same dialog in a different place depending on which screen opened it.
        // `chrome_h` is this screen's bar, which is the one figure DialogBox
        // cannot know.
        //
        // One row does remain that DUEL SETTINGS has not got: SERVER REGION. It
        // is not styling — a LAN has no region and a room's region is what the
        // browser's filter reads — so removing it to make the two pixel-identical
        // would have made every room advertise the default. Aimer's call.
        const auto dbox = ui::host_dialog::DialogBox(sh, chrome_h);

        ui::host_dialog::Config cfg;
        cfg.popup_id    = "##mp_create_dlg";
        cfg.title       = "CREATE ROOM";
        cfg.name_label  = "Host Name";
        cfg.ok_label    = "CREATE";
        cfg.anchor_y    = dbox.y;
        cfg.anchor_h    = dbox.h;
        cfg.show_region = true;
        cfg.show_port   = true;
        cfg.lock_port   = false;
        // The form stays up from OK until the room actually exists, and is taken
        // down from behind the curtain that carries us to the waiting room. It
        // used to vanish on the click and leave the browser bare for the whole
        // server round trip — Aimer: "you briefly see the server window again for
        // a frame before the fade happens." Held, the page never changes at all
        // between the click and the black.
        cfg.hold_on_accept = true;
        cfg.busy           = (awaiting_room_until_ != 0);

        const auto r = ui::host_dialog::Render(cfg, host_, sw, sh,
                                               fit_dlg_, show_create_dialog_);
        if (r == ui::host_dialog::Result::Accepted) {
            CreateRoom();
            // Straight to the waiting room, for the same reason JOIN goes there:
            // a host who stays on the browser has nowhere to see a guest arrive,
            // pick a deck, or ready up.
            //
            // The room's settings go with it. The lobby shows the duel rules,
            // and it has to show the ones this room was actually created with
            // rather than whatever the LAN screen last saved to lan.cfg.
            // ...but NOT from here. On the relay the room does not exist until
            // the server has answered with its id, a round trip later, so the
            // handoff to the waiting room happens in Render's awaiting_room_until_
            // check. Announcing a room before the server has made it is how you
            // land in a lobby for a room that is not there.
        }
    }

    // ── "This room has a password" ───────────────────────────────────────────
    if (show_join_pw_) {
        float bw = 0.0f;
        if (ui::skin::DpModalBegin("##mp_join_pw", show_join_pw_, S(400.0f), sw, sh, &bw)) {
            ui::skin::DpSectionHead(bw, "ROOM PASSWORD");
            ui::skin::DpRule(bw);
            ImGui::Dummy(ImVec2(bw, S(4.0f)));
            ui::skin::DpModalLabel(bw, "Password");
            // EnterReturnsTrue so the obvious key finishes the job, which is what
            // anyone typing a password into a one-field box expects.
            const bool entered = ui::skin::DpTextField("##joinpw", join_pw_, sizeof(join_pw_),
                                                       bw, ui::skin::DpFieldH(),
                                                       ImGuiInputTextFlags_EnterReturnsTrue,
                                                       "Required for this room");
            ImGui::Dummy(ImVec2(bw, S(4.0f)));
            const int rr = ui::skin::DpModalFoot(bw, "CANCEL", "JOIN");
            if (rr == 1 || entered) {
                ui::skin::DpModalClose(show_join_pw_);
                if (selected_room_ >= 0 && selected_room_ < (int)rooms_.size())
                    TryJoin(app, rooms_[(size_t)selected_room_]);
            } else if (rr == -1) {
                // Clear it on cancel. A password left in the box would silently
                // be offered to the NEXT room joined, and be wrong there.
                join_pw_[0] = '\0';
                ui::skin::DpModalClose(show_join_pw_);
            }
            ui::skin::DpModalEnd();
        }
    }

    // (The private entry curtain lived here. It existed because this page was
    // entered with a bare GoTo, so its first frame — laid out before the fit
    // solve, with its art still loading — was on the glass. Every navigation
    // goes through App::GoToFaded now, whose curtain is already up when OnEnter
    // runs, so a second one here would only be revealed by the first one
    // lifting. Round 213.)

    ImGui::End();   // bg
}

// Escape (App::RouteEscape). The CREATE ROOM form cancels itself on Escape and
// claims it, so this only runs with nothing open: it is the back button.
bool ScreenMultiplayer::OnEscape(App& app) {
    app.GoToFaded(Screen::MainMenu);
    return true;
}

} // namespace kaidan
