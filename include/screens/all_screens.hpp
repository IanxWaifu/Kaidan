#pragma once
#include "boards.hpp"
#include "screens/screen.hpp"
#include "ui/host_dialog.hpp"
#include "ui/rps.hpp"
#include "ui/particles.hpp"
#include "ui/skin.hpp"
#include "video/video.hpp"
#include "duel_engine.hpp"
#include <vector>
#include <string>
#include <cstdint>
#include <unordered_map>

namespace kaidan {

struct DeckData;   // deck_store.hpp

struct Card;  // defined in card.hpp; used by the deck editor search
namespace duel { struct CardInst; }  // defined in duel_state.hpp; used by DrawHoverMeta

// ── Main Menu ─────────────────────────────────────────────────────────────────
class ScreenMainMenu final : public IScreen {
public:
    void OnEnter() override;
    // Exists solely to shut the background video down on the way out. A menu
    // that is not on screen has no business holding a live VP9 decoder — see
    // the .cpp.
    void OnExit() override;
    void Render(App& app) override;
    bool OnEscape(App& app) override;
private:
    bool             quit_dialog_ = false;
    ParticleField    particles_;
    double           last_time_ = 0.0;   // for dt calculation
    video::VideoPlayer bg_video_;        // looping .webm menu background
    std::string      bg_video_path_;     // what bg_video_ currently has open, ""=none
    // Video/Image background, mode-switched by Settings -> Background. Re-opens
    // bg_video_ (or re-resolves the image path) whenever the Settings choice
    // changes, and draws whichever is active. Checked every frame — see the .cpp.
    void RenderBackground(ImDrawList* dl, float sw, float sh, float dt);
};

// ── Multiplayer Server Room ───────────────────────────────────────────────────
// One row of the room browser.
//
// There is no matchmaking server yet, so these are seeded locally — see
// ScreenMultiplayer::SeedRooms. The struct is shaped the way a real listing
// would arrive so that swapping the seed for a network reply is a change to one
// function and nothing else: the table, the filters and the sort all read these
// fields and know nothing about where they came from.
struct RoomInfo {
    char name[64]    = "";
    char host[40]    = "";
    bool tag         = false;   // false = Single, true = Tag
    char banlist[12] = "";      // TCG / OCG / CUSTOM / NA
    int  players     = 0;
    int  capacity    = 8;
    int  ping_ms     = 0;
    char region[20]  = "";
    // The room's IDENTITY, and what JOIN needs. Server-assigned, short, stable
    // for the room's life. The listing is rebuilt every refresh, so a selection
    // held as a row index would quietly come to mean a different room.
    //
    // This used to be ip + port, from when the browser was running on LAN
    // discovery as a stand-in for a server that did not exist yet. On the relay
    // every client dials the SAME address, so an address identifies nothing —
    // the room id is the only thing that tells two rooms apart.
    char id[16]      = "";
    // Set on the room THIS client created, so the browser can mark it and keep
    // it across a refresh. Rooms that came from elsewhere leave it false.
    bool mine        = false;
    bool locked      = false;   // password set
};

class ScreenMultiplayer final : public IScreen {
public:
    void OnEnter() override;
    void Render(App& app) override;
    bool OnEscape(App& app) override;
private:
    // ── Browser state ────────────────────────────────────────────────────────
    std::vector<RoomInfo> rooms_;
    char search_buf_[64]  = "";
    int  filter_mode_     = 0;   // 0 all, 1 single, 2 tag
    int  filter_banlist_  = 0;   // 0 all, 1 TCG, 2 OCG, 3 custom, 4 N/A
    int  filter_region_   = 0;   // 0 all, then kRegions order
    int  filter_ping_     = 0;   // 0 all, 1 <60, 2 <120, 3 <200
    int  sort_col_        = 0;   // 0 name, 1 mode, 2 banlist, 3 players, 4 ping, 5 region
    bool sort_asc_        = true;
    int  selected_room_   = -1;

    bool     auto_refresh_     = true;
    uint32_t last_auto_search_ = 0;
    static constexpr uint32_t kAutoRefreshMs = 10000;

    // The footer's ping and online state are deliberately NOT stored here: they
    // come from net::ping, which measures a real TCP round trip on a worker
    // thread. This used to be `bool online_ = true; int own_ping_ms_ = 32;` —
    // two members nothing ever wrote, so the footer showed a constant that
    // looked exactly like a reading. Removed rather than kept as a fallback,
    // because a stale fallback is what made it convincing.

    float fit_ = 1.0f;   // see ScreenLAN::fit_ — same solver, same rules

    // ── Entry gate ───────────────────────────────────────────────────────────
    // Every OTHER heavy screen in the game is entered through
    // App::RequestTransition, which holds an opaque curtain over ~940ms while the
    // new screen lays out, uploads its art and settles. The main menu reaches
    // Multiplayer and LAN with a plain GoTo instead, so this page's very first
    // frame is on the glass — and everything that settles, settles in view.
    // These three carry a LOCAL curtain over that window. See the long note in
    // screen_multiplayer.cpp.

    // ── CREATE ROOM ──────────────────────────────────────────────────────────
    // The same form LAN hosts with (ui/host_dialog.hpp), plus a SERVER REGION
    // row. `host_` outlives the dialog so reopening it shows what you last set
    // rather than resetting to defaults.
    ui::host_dialog::Options host_;
    bool  show_create_dialog_ = false;
    float fit_dlg_            = 1.0f;

    // The room this client is hosting. Held separately from rooms_ because the
    // listing is rebuilt from discovery every frame and your own room is the one
    // entry in it that this client, not the network, is the source of truth for.
    // The room WE opened, by id, once the server has answered with one. There is
    // no local RoomInfo copy any more: our room comes back in the listing like
    // everyone else's, so one authority instead of two that can disagree.
    std::string my_room_id_;
    // Tick by which the server must have answered our #HOST with a room id.
    // 0 means we are not waiting. A deadline rather than a bare flag, so a
    // request that is never answered re-arms the CREATE button instead of
    // leaving the screen waiting on something that is not coming.
    uint32_t    awaiting_room_until_ = 0;
    // How long the refresh spinner stays lit after asking. The relay answers in
    // one round trip, so this is a deliberate minimum rather than a real wait.
    uint32_t    refresh_until_ = 0;
    // Password typed for the room being joined. Empty for an open room; the
    // relay checks it and refuses the join if it is wrong.
    char        join_pw_[64] = "";
    bool        show_join_pw_ = false;    // the "this room has a password" prompt
    // The nickname box in the toolbar. One name across the whole game — the same
    // store the LAN screen reads — so editing it here renames you there too.
    char        nick_buf_[32] = "";
    // The CREATE form is held up past its own OK (host_dialog::Config::
    // hold_on_accept) so the browser is never uncovered between the click and
    // the black. This says a curtain is now on its way up over it and the form
    // may come down as soon as that curtain is dark enough to hide it going.
    bool        closing_create_ = false;

    // The selection, held by IDENTITY rather than by row index — see RoomInfo's
    // room id. selected_room_ is re-derived from it after every harvest.
    char     sel_id_[16] = "";

    // Ask the network for rooms. One broadcast; replies arrive over the next
    // couple of seconds and HarvestRooms() picks them up as they land.
    void RefreshRooms();
    // Rebuild rooms_ from what discovery currently holds, plus our own room.
    // Cheap and run every frame, so a room that answers late appears on its own
    // rather than waiting for the next refresh.
    void HarvestRooms();
    // Build a room from the current host_ options and start hosting it. The one
    // place that turns the dialog's values into a live room.
    void CreateRoom();
    // Join a room, asking for its password first when it has one.
    void TryJoin(App& app, const RoomInfo& r);
    // Indices into rooms_, filtered by the search box and the four combos and
    // then sorted. Rebuilt every frame: the list is small, and caching it would
    // mean invalidating on six inputs.
    void BuildView(std::vector<int>& out) const;
};

// ── LAN Connection ────────────────────────────────────────────────────────────
// Hand the Multiplayer screen's room settings to the waiting room before going
// to Screen::MPLobby.
//
// A free function rather than a pointer to the lobby instance, because the only
// thing that needs to cross is a value: App owns the screens, ScreenMultiplayer
// has no way to reach a sibling, and giving it one so it could poke at another
// screen's members is a worse coupling than a one-value handoff. Consumed by
// ScreenLAN::OnEnter in multiplayer mode and cleared.
// The real definition is in app.hpp; this header only needs the NAME. Declared
// here rather than including app.hpp, which would pull the whole App class into
// every screen translation unit for one enum.
enum class Screen;

namespace mplobby {
void SetPendingOptions(const ui::host_dialog::Options& o);

// Which waiting room the current duel was launched from.
//
// The duel's "BACK TO LOBBY" used to name Screen::LAN outright — right for a LAN
// duel, and it drops an online player into the LAN section for a multiplayer
// one. Recorded by ScreenLAN::OnEnter, so every entry to either instance stamps
// itself and no duel-start path can forget to.
void   SetLobbyScreen(Screen s);
Screen LobbyScreen();

// Is the current duel an ONLINE one (a relay room) rather than a LAN one?
// The mode question, asked once and by name, so the two places that need it are
// not each re-deriving it from a screen id.
bool   IsOnline();

// Where a duel goes when it is OVER: the room BROWSER for the mode it came from.
//
// Distinct from LobbyScreen(), which is the room — and that distinction is the
// bug this exists to close. A finished LAN match used to land on the MAIN MENU,
// on the reasoning that "a LAN duel has no browser to go back to". It does: the
// LAN screen IS its own browser, showing the search half whenever no room is
// live, which is exactly the state a finished duel leaves it in. Aimer: "it should
// exit to the LAN search page if you dueled in lan, or the multiplayer server
// search page if you were in a multiplayer game."
//
// One mapping, one place. A third mode would be taught here and nowhere else.
Screen BrowserScreen();

// ── The match ────────────────────────────────────────────────────────────────
//
// Best-of-3 lives HERE rather than in the engine, because a match is a property
// of the ROOM, not of a duel: it outlives every duel in it, the lobby starts it
// and the duel screen scores it, and those two screens already share this
// namespace for exactly that reason.
//
// ── Sides, not core seats ────────────────────────────────────────────────────
// Everything here is indexed by LOBBY side (roster slot in 1v1, team in tag),
// never by core seat. That distinction is the whole reason this is delicate:
// ygopro-core always gives turn 1 to core player 0, so "who goes first" IS the
// seat assignment and the core seats SWAP between duels whenever the order
// changes. A score kept by core seat would hand duel two's win to the wrong
// player. Core0Side() records which lobby side is core seat 0 in the duel that
// is running, and is the only bridge between the two numberings.
struct MatchInfo {
    int  best_of = 1;          // 1 or 3
    int  wins[2] = { 0, 0 };   // by LOBBY side
    int  duel_no = 1;          // 1-based, the duel now running
    int  core0   = 0;          // lobby side holding CORE seat 0 in that duel
    bool live    = false;
};
const MatchInfo& Match();
// The first duel of a match. best_of is 1 or 3; core0_side is the lobby side
// taking turn 1, which is what LaunchDuel was already handed.
void MatchBegin(int best_of, int core0_side);
// A following duel of the SAME match is starting.
void MatchNextDuel(int core0_side);
// A duel ended. `side` is the LOBBY side that won it.
//
// Returns whether the score MOVED. A duel is scored once: a second report of the
// same duel_no normally changes nothing and returns false, because a finished
// duel gets reported more than once on the machine of the player who ended it
// (the echoed concession, a clock expiring on the same frame). Callers that
// decide anything from the new score must therefore read MatchWinner() rather
// than assume this call moved it.
//
// `authoritative` is the exception, and it exists for a real race: in a
// best-of-3 both players can click Forfeit Duel inside one round trip, and each
// scores its own concession locally before announcing it. Only one of those can
// be the result, and the HOST picks — it acts on the first FFD it sees and
// relays exactly that one. A relayed result is therefore authoritative and
// REPLACES a provisional local one that disagrees; a client's own click is not.
// Without this the loser of the race kept its own answer for the rest of the
// match: inverted score, inverted order pick, and a "you win the match" for the
// wrong player.
bool MatchRecordWin(int side, bool authoritative);
// Has this duel's result already been counted? The host asks before relaying a
// concession onward, so the room hears one result and not two.
bool MatchDuelScored();
// Wins needed to take the match (1 for Single, 2 for Best of 3).
int  MatchNeeded();
// The lobby side that has taken the match, or -1 while it is still live.
int  MatchWinner();
// A card took the MATCH outright (MSG_MATCH_KILL — Victory Dragon and friends).
// Awards `side` however many wins the match needs, so MatchWinner() names them
// from here on and every "is this still live" test agrees with the notice.
// Idempotent, and it does not touch the duel score that came with it.
void MatchClinch(int side);

// A duel is STARTING. Continues the match a finished duel handed over to, or
// begins a new one, and consumes the handover either way.
//
// One function because there are three places a duel starts — the host's
// LaunchDuel and the guest's two START handlers — and they were three copies of
// the same six lines. The tag one was never written at all, so every guest in a
// Double room played a best-of-3 with no match layer: `live` stayed false, so
// their end-of-duel notice said "Leave" while the host's said "Next Duel", and
// all three of them walked out of a room the host was still sitting in.
void MatchStartDuel(int best_of, int core0_side);
// Forget the match entirely — leaving the room, or a fresh host.
void MatchClear();

// ── The hand-off from a finished duel back to the waiting room ───────────────
//
// Set by the duel screen when a duel ends with the match still live, read by
// ScreenLAN on the way back in. It is what turns "the duel is over" into "say
// who took it, let the LOSER choose the order, and start the next one" without
// the duel screen having to know anything about how a duel is launched.
struct NextDuel {
    bool pending = false;
    int  winner  = -1;   // lobby side that won the duel just finished
    int  chooser = -1;   // lobby side that picks the order — the LOSER
    int  duel_no = 0;    // the duel that just finished, for the notice
};
void             SetNextDuel(int winner_side, int loser_side, int duel_no);
const NextDuel&  PeekNextDuel();
void             ClearNextDuel();
}

class ScreenLAN final : public IScreen {
public:
    void OnEnter() override;
    void OnExit() override;
    void Render(App& app) override;
    bool OnEscape(App& app) override;

    // Marks this instance as the MULTIPLAYER waiting room rather than the LAN
    // screen. Set once at construction (see App::Init) and never toggled: it
    // changes the title, where BACK goes, and the fact that this instance never
    // shows the LAN game browser — the browsing happens on the Multiplayer page.
    void SetMultiplayerMode(bool on) { mp_mode_ = on; }
private:
    bool mp_mode_ = false;

    // ── Entry gate ───────────────────────────────────────────────────────────
    // Both this screen and the Multiplayer page are reached with a bare GoTo,
    // with no covered transition to hide the first frame (see round 167). The
    // fit solve now lands in one frame rather than ramping, but that one frame
    // is still drawn at the un-solved scale and it is on the glass. A short
    // black cover holds it, then fades — the same treatment, and the same look,
    // as the page this lobby is entered from.

    char ip_buf_[64]     = "";        // join target host address
    char port_buf_[8]    = "7911";    // join target port
    bool ip_error_       = false;
    int  selected_host_  = -1;        // index into the discovered list
    bool show_host_dialog_ = false;   // EdoPro-style "Host" popup

    // ── Auto-refresh ─────────────────────────────────────────────────────────
    // Re-runs the LAN search on a timer so a game hosted after you opened the
    // browser turns up without anyone clicking anything. Off by default and
    // remembered in lan.cfg, because it is a broadcast on a fixed interval and
    // that should be the user's choice rather than something the screen does on
    // its own. Never fires while a search is already in flight.
    bool   auto_refresh_      = false;
    uint32_t last_auto_search_  = 0;
    static constexpr uint32_t kAutoRefreshMs = 10000;

    // Host options, plus the host's name / password / port. One struct because
    // the form that edits them is now shared with Multiplayer's CREATE ROOM —
    // see ui/host_dialog.hpp for why it is shared rather than copied. The values
    // are captured for when the duel system needs them and so they can be sent
    // to the guest; `region_idx` is unused on a LAN and stays at its default.
    ui::host_dialog::Options host_;

    // The IN-LOBBY settings dialog edits a COPY, and the copy is committed only
    // when APPLY is pressed.
    //
    // It used to edit `host_` in place, which had two consequences. CANCEL did
    // not cancel — every keystroke and every toggle was already applied, and
    // closing the dialog simply stopped editing something that had already
    // changed. And the LOBBY BEHIND THE MODAL relaid itself live: clicking
    // SINGLE / DOUBLE reflowed the seats, resized the card and re-solved its fit
    // while the dialog was still open on top of it, which is what Aimer saw as the
    // windows expanding and detracting under his cursor.
    //
    // The browser's HOST dialog is unaffected: it edits `host_` directly, as it
    // should — there is nothing behind it to disturb and its values ARE the
    // draft for the room about to be opened.
    ui::host_dialog::Options host_edit_;

    // The card's rect as it was actually placed this frame, so the modal can be
    // laid over it border-to-border. Written by Render, read by
    // RenderHostSettingsPopup — the two are separate functions and the popup has
    // no other way to know where the card ended up. Zero until the first frame,
    // which the dialog reads as "centre on the screen".
    float card_rect_y_ = 0.0f;
    float card_rect_h_ = 0.0f;

    // The room's rules as one "SET ..." line, and an empty roster with us in
    // seat 0. Both had two or three hand-written copies before — see their
    // definitions for why a second copy of either is a bug waiting to happen.
    void SettingsLine(char* out, size_t cap) const;
    void SeedHostRoster();

    // What this room ADVERTISES about itself to anyone searching the subnet:
    // mode, banlist, seats taken, whether it is locked. The discovery responder
    // reads it on every reply, so a player count that moves is visible to the
    // next search without anyone reconnecting.
    //
    // Without this the LAN browser's Mode / Banlist / Players columns read "--"
    // for every room forever — the reply carries the fields, but nobody was
    // filling them in. Cheap to call every frame: advert_sig_ holds what was
    // last published and the body returns immediately when nothing moved.
    void PublishAdvert();
    char advert_sig_[96] = "";

    // The 150 lines that actually start a duel, lifted out of the START
    // button's handler so the lobby's drawing is readable. Only ever called
    // with every gate already satisfied — see can_start at the call site.
    // `first` is the LOBBY side that takes turn 1 — a roster team in tag, a
    // roster slot in 1v1 — as decided by the rock-paper-scissors roll.
    void LaunchDuel(App& app, int first);

    // ── Rock-paper-scissors, the pre-duel roll ────────────────────────────────
    // REAL duels only, and the lobby is the only screen that has both players in
    // it before a duel exists, so it runs the roll. The host owns the state and
    // broadcasts it; guests render what they are told and send only their own
    // throw and (if they win) their own choice. See ui/rps.hpp.
    rps::State rps_;
    bool       rps_open_       = false;   // the overlay is up
    uint32_t   rps_arrived_ms_ = 0;       // when THIS client saw the current phase
    int        rps_sent_throw_ = rps::kNone;   // guest: what we have already sent
    int        rps_sent_choice_ = -1;
    // Roster slot <-> contestant. Only two people throw: the two seats in a 1v1,
    // and each team's A seat in a tag duel. -1 when this slot does not throw.
    int  RpsSideOf(int roster_slot) const;
    int  RpsContestantOf(int roster_slot) const;
    int  RpsSlotOf(int contestant) const;
    void RpsBroadcast() const;            // host: push the state to every guest
    // Set once the duel launch has been queued from a finished roll. The roll
    // stays on screen until the curtain covers it, so the lobby cannot flash
    // back in between; the early-out in Render clears it if the launch failed.
    bool     rps_launching_  = false;
    void RpsBegin();                      // host: open the roll
    void RpsClose();                      // both: tear it down
    // Draws the roll and drives it. Called from EVERY exit of Render, always
    // after the background window has been closed. Round 217.
    void RpsFrame(App& app, float sw, float sh);

    // DEV ONLY (KAIDAN_DEV_NET, see dev_net.hpp): host or join, sit, ready
    // and start without a person at the keyboard.
    void DevNetDrive(App& app);
    int      dev_stage_ = 0;
    uint32_t dev_next_ms_ = 0;
    uint32_t dev_all_ready_ms_ = 0;
    void LoadLanConfig();          // restore nickname + host options from cache
    void SaveLanConfig();          // persist them next to the exe

    // Lobby runtime (once two peers are connected).
    bool lobby_init_  = false;     // sent our intro for this connection yet?
    bool my_ready_    = false;
    bool start_recv_  = false;     // START signalled (host pressed / guest received)
    char peer_name_[32] = "";
    // The peer's deck, sent over the link when they READY UP, so the HOST can
    // build a real 2-player duel (their own deck + the peer's) instead of the
    // Test-Duel mirror-deck. Guest-side, this is unused for now.
    std::vector<uint32_t> peer_main_;
    std::vector<uint32_t> peer_extra_;
    bool peer_deck_valid_ = false;
    // Foil keys for the peer's deck, parallel to peer_main_ then peer_extra_
    // (the DECK line's optional FOILS tail; empty when they have none).
    std::vector<std::string> peer_foil_;
    // ── Tag (Double) lobby ────────────────────────────────────────────────────
    // The lobby seats people through the roster — TRUE for both modes now. It was
    // `tag_hosting_`, which conflated "has a roster" with "is a Double duel"; the
    // second question is `host_.duel_mode == 1` and is asked where it matters.
    bool     roster_lobby_   = false;
    // Shared tag roster (host-authoritative, mirrored on guests). Slots 0..3; teams
    // A = {0,1}, B = {2,3}. Host owns the truth and broadcasts it; guests render
    // this mirror. my_slot_ is which slot THIS client occupies.
    // `host` travels WITH the seat, so the HOST tag follows the host when they
    // move chairs — or vanishes from the table entirely when they go and watch.
    // It used to be inferred as "seat 0", which is only true until the host sits
    // somewhere else, and a guest's screen had no way to know better.
    struct TagSlot { char name[32] = ""; bool ready = false; bool occupied = false;
                     bool host = false; };
    TagSlot  roster_[4];
    // This client's seat, or kSpectator. A spectator watches: no deck, no ready,
    // and nothing they do can affect the duel.
    static constexpr int kSpectator = -1;
    int      my_slot_ = 0;                     // this client's slot (host = 0)
    // Host only: transport guest slot (0..kMaxGuests) -> roster slot (1..3), or
    // kSpectator for a connected guest with no seat. A guest that is not
    // connected at all is simply not live (lan::GuestConnected), which is how
    // "unseated" and "absent" stay different things.
    int      guest_to_roster_[4] = { -1, -1, -1, -1 };

    // ── Spectators ───────────────────────────────────────────────────────────
    // Host side: the name of each connected guest, needed because an unseated
    // guest has no roster slot to keep its name in. Guest side: the mirror the
    // host broadcasts, so everyone sees the same audience.
    static constexpr int kMaxSpectators = 5;
    char     guest_name_[4][32] = {};
    char     spec_names_[kMaxSpectators][32] = {};
    // Which of them owns the room. A host who leaves their seat is a
    // spectator and is still the host, and the row says so (round 219).
    bool     spec_host_[kMaxSpectators]     = {};
    int      spec_slot_[kMaxSpectators]     = { -1, -1, -1, -1, -1 };   // host only: their transport slot
    int      spec_count_ = 0;
    // Host only: each roster slot's deck (collected from DECK messages / own deck).
    // Indexed by roster slot 0..3. valid[i] gates whether slot i sent a real deck.
    std::vector<uint32_t> slot_main_[4];
    std::vector<uint32_t> slot_extra_[4];
    bool                  slot_deck_valid_[4] = { false, false, false, false };
    std::vector<std::string> slot_foil_[4];   // as peer_foil_, per roster slot
    // Hand the duel every deck's foils it knows (see duel::RegisterDeckFoils):
    // `mine` if given, then the seated slots, then the 1v1 peer.
    void RegisterDuelFoils(const DeckData* mine);
    bool duel_start_failed_ = false;   // START clicked but no valid peer deck yet
    // Set just before transitioning to Screen::Duel for a REAL match, so OnExit()
    // knows NOT to tear down the connection — without this, lan::Stop() closes
    // every socket the instant we leave this screen, killing the link (and racing
    // the just-sent "START" message) right as the duel is supposed to begin.
    bool keep_connection_on_exit_ = false;

    // Deck pick in the waiting room.
    std::vector<std::string> deck_list_;
    int  deck_sel_      = -1;       // index into deck_list_; -1 = none
    bool deck_loaded_   = false;    // refreshed once per lobby entry
    void RefreshDeckList();
    // Card counts for the selected deck, shown under the picker so a player can
    // see whether what they are bringing is legal before they ready up.
    //
    // CACHED, keyed on the deck's name. deck_store::Load() opens and parses a
    // file; calling it from the draw path would do that sixty to a hundred and
    // forty times a second for a number that changes when the combo changes.
    // -1 means "not counted"; -2 means "tried and failed to load".
    // ── Deck validation ──────────────────────────────────────────────────────
    // Whether the selected deck is usable under THIS room's rules, and why not
    // when it is not. Cached on the deck name AND on the rules that can change
    // the answer — a host who turns off deck-size checking has to see the verdict
    // change without touching the picker.
    //
    // Cached because Validate() reads the file and walks every card in it, and
    // this is read from the draw path.
    std::string deck_checked_;
    int  deck_check_key_  = -1;    // the rule bits the verdict was computed under
    bool deck_valid_      = false;
    std::string deck_reason_;
    void RefreshDeckCheck();
    // Send the selected deck's card ids to the peer ("DECK <mainN> <ids> <extraN>
    // <ids>"). BOTH sides need the other's: the host builds the real duel from
    // its own deck plus the guest's, and the guest seeds its mirror board from
    // the host's (see the START handler's peer_deck_valid_ check).
    //
    // A function rather than three copies of the same serialiser, because the
    // three moments it has to happen at are easy to miss one of: when you ready
    // up, when a peer connects to a lobby you were ALREADY ready in, and when you
    // change deck while ready. The middle one is what made this necessary — the
    // host can now ready with nobody connected, and SendMsg is a no-op until
    // someone is, so the deck has to go out again on link-up or the guest never
    // gets it and its mirror never seeds.
    // Back out of the room without necessarily leaving the server. See the
    // definition — LAN and the relay mean different things by "leave".
    void LeaveRoom();
    void ForgetRoom();             // everyone and everything that belonged to the last room

    // ── Between the duels of a match ─────────────────────────────────────────
    //
    // A full-screen overlay in the same slot the rock-paper-scissors roll uses:
    // it says which side took the duel just finished, then lets the LOSER of it
    // choose the order for the next one. Aimer: "then the loser gets to pick if
    // they want to go first or second (no rock paper scissors again)."
    //
    // The roll only happens once, at the top of a match. Every duel after it is
    // decided by the previous duel's result, which is the tournament rule and
    // also the reason there is nothing to roll for.
    bool order_open_    = false;
    int  order_winner_  = -1;   // lobby side that won the finished duel
    int  order_chooser_ = -1;   // lobby side that picks — the loser
    int  order_duel_    = 0;    // the duel that just finished
    int  order_sent_    = -1;   // guest latch, like rps_sent_choice_

    // ── Both players have to be HERE before the next duel starts ─────────────
    //
    // The pick and the readiness are two different things and the launch needs
    // both. Aimer: "the loser can click first or second and then instantly enter
    // the duel before the second player can click Next Duel ... the game didnt
    // put the second player into the second duel, only the person who chose."
    //
    // Those are one bug. The winner is still on the DUEL screen reading the
    // score when the loser picks, so the host's START reaches a client that is
    // not in the lobby — and the duel screen has no START handler, so the line
    // is silently dropped and that player is stranded in a duel that has ended.
    //
    // So the host holds the answer until every seat has reported in. The loser
    // may still choose the moment they arrive; it simply waits.
    bool order_ready_[4]  = {};   // by ROSTER SLOT: this seat is back in the room
    int  order_pick_      = -1;   // the chooser's answer: 0 = first, 1 = second
    // A guest REPEATS its "I am here" and its pick until the duel starts, rather
    // than sending each once.
    //
    // It has to. The host is usually still on the DUEL screen reading the score
    // when the guest arrives in the room, and the duel screen's pump does not
    // know NEXT or ORDER — it drains the queue for M/R/Q and drops everything
    // else. A one-shot send therefore lands in the gap between the two screens
    // and is gone, and the host then waits forever for a line that was already
    // spoken. Both halves are idempotent on the host (a bool set true, a pick
    // stored), so repeating costs nothing and removes the ordering requirement
    // completely.
    float order_resend_   = 0.0f; // seconds until the next repeat
    // The next duel has been launched and the curtain is carrying us to it, but
    // this screen is still the one being drawn. The overlay STAYS UP for that
    // whole fade — see the note at its draw site. Mirrors rps_launching_, and
    // for the same reason: the transition may fail without navigating anywhere,
    // and then the overlay has to come down on its own.
    bool order_launching_ = false;
    void OrderFrame(App& app, float sw, float sh);
    // A duel start that did not happen — one event, one place. See its note.
    void AbortDuelStart();
    void OrderClose();
    bool OrderAllHere() const;    // every occupied seat has reported in
    void SendMyDeck();
    // The DECK line for the selected deck, so a single joining guest can be
    // served without broadcasting to the whole room.
    bool BuildMyDeckLine(std::string& out);

    // ── Fit-to-panel scale ───────────────────────────────────────────────────
    //
    // None of the three LAN panels may scroll: everything has to be reachable
    // without a scrollbar, at any window size. The first attempt reserved space
    // with hand-picked constants, which is exactly the thing that broke — a
    // reserve is a guess about a layout, and it was wrong the moment the layout
    // changed.
    //
    // So nothing is guessed. Each panel lays itself out, reports how much height
    // it actually used, and this factor is solved from that: fit *= avail / used.
    // It SHRINKS in one step, so an overflow is never drawn, and grows back
    // gently so a panel that gets shorter (a lobby losing a player) eases back to
    // full size instead of snapping. Clamped so type can never shrink to a smear.
    //
    // Applied to theme::g_ui_scale (layout) AND to the per-window font stack
    // (text) together — one without the other is how you get a widget frame that
    // shrinks around text that does not. Deliberately NOT io.FontGlobalScale:
    // that is global and outlives the screen, and it is what made the KAI/DAN
    // SETTINGS tab render smaller here than on every other screen.
    // The action band's height, MEASURED on the previous frame rather than summed.
    //
    // The body child has to be sized before the footer is drawn, so the footer's
    // height has to be known early — and a hand-written sum of it counted two of
    // the FIVE ItemSpacing.y that ImGui puts between its items. The missing ~S(33)
    // is why the status line ran off the bottom of the card and printed a sliver
    // of text across the gold rim. Measuring costs one frame of lag on the single
    // occasion the band changes height (the host/guest role changing) and cannot
    // be wrong about a spacing.
    float footer_h_ = 0.0f;

    float fit_     = 1.0f;   // the browser / waiting-room card
    float fit_dlg_ = 1.0f;   // the host-settings dialog

    // Host can re-open the duel settings from inside the lobby.
    bool editing_settings_ = false; // true => dialog APPLIES instead of starts hosting
    void RenderHostSettingsPopup(App& app, float sw, float sh);
};

// ── Deck Editor ───────────────────────────────────────────────────────────────
// A card entry in a deck: passcode id, display name, and copy count.
// foil: key of the foil on THIS copy ("" = none), from assets/ui/foils/foils.cfg.
// Rides along with the entry through drags, moves and undo, and dies with it.
struct DeckEntry { uint32_t id; char name[96]; int count; char foil[32] = {}; };

class ScreenDeckEditor final : public IScreen {
public:
    void OnEnter() override;
    void Render(App& app) override;
    bool OnEscape(App& app) override;
private:
    // Leave for the main menu — asking first when the deck is not saved.
    void RequestLeave(App& app);
    char  deck_name_[64]    = "Untitled Deck";
    char  search_buf_[128]  = "";
    char  saveas_name_[64]  = "";
    int   banlist_idx_       = 0;   // 0 = 2026. The one banlist choice on this
                                    // screen (persisted in deckedit.cfg); the
                                    // hand test reads it too.
    int   deck_idx_          = 0;   // selected saved deck (none yet)

    static constexpr int kMaxMain  = 60;
    static constexpr int kMaxExtra = 15;
    static constexpr int kMaxSide  = 15;
    static constexpr int kMaxCards = 60; // legacy alias for main

    // ── Search filter state (Ignis-style) ─────────────────────────────────────
    int  category_idx_  = 0;   // 0 = All, 1 = Monster, 2 = Spell, 3 = Trap
    int  race_idx_      = 0;   // 0 = All, else monster race (Warrior, Fairy, ...)
    int  subtype_idx_   = 0;   // secondary type; options depend on category_idx_
    int  attribute_idx_ = 0;   // 0 = All, then DARK/LIGHT/EARTH/WATER/FIRE/WIND/DIVINE
    char atk_min_[8]    = "";
    char atk_max_[8]    = "";
    char def_min_[8]    = "";
    char def_max_[8]    = "";
    char level_buf_[8]  = "";
    char link_buf_[8]   = "";

    // Placeholder deck lists (populated when card DB is integrated)
    std::vector<DeckEntry> main_cards_;
    std::vector<DeckEntry> extra_cards_;
    std::vector<DeckEntry> side_cards_;

    // Saved decks shown in the DECK dropdown (file names, no extension)
    std::vector<std::string> saved_decks_;

    // Live search results (pointers into the loaded card DB)
    std::vector<const Card*> search_results_;
    // The card_db generation those pointers were taken from. card_db::Load()
    // clears and shrink_to_fit()s the store, so a reload turns every entry in
    // search_results_ into a dangling pointer — and the friend-repo sync
    // triggers exactly that, from the main loop, minutes into a session, with
    // no involvement from this screen. Checked at the top of Render().
    uint32_t search_db_gen_ = 0;
    bool search_done_ = false;   // has the user run a search yet?

    // ── Middle-click autoscroll over the results list ────────────────────────
    //
    // Windows' own: press the wheel and the list scrolls at a rate set by how
    // far the cursor has drifted from where you pressed it, with a marker left
    // at the anchor. Both of Windows' modes, because they are one gesture and
    // people use whichever their hand does — a quick CLICK latches it on until
    // the next click, while press-drag-release ends on the release.
    //
    // `moved` is what separates them: it records whether the cursor ever left
    // the dead zone while the button was down, which is the only difference
    // between the two.
    ui::skin::Autoscroll autoscroll_;   // middle-click autoscroll on the results
    int  sort_mode_   = 0;       // search sort dropdown (0=Standard,1=Level,2=Atk,3=Def,4=Name)
    int  repo_idx_    = 0;       // REPO dropdown: 0 = All Repos; 1 = Your Cards; 2.. = repository folders
    int  cdb_idx_     = 0;       // CDB dropdown: 0 = All Files; 1.. = a specific .cdb file
    // The NAMES behind the two indices above, taken at each search. A reload
    // (a repository or .cdb switched off) renumbers both lists, so after one the
    // indices are re-found by name — otherwise the filter silently pointed at a
    // different file, or past the end and showed nothing.
    std::string repo_sel_name_, cdb_sel_name_;
    uint32_t    filter_db_gen_ = 0;   // card_db generation the two names were taken in

    // Persist the Repo + Cdb + Sort selections (by name, so they survive a
    // re-scan) to a small cache so the next launch restores them.
    void SaveSearchPrefs();
    void LoadSearchPrefs();

    // True on frames where the mouse is over the previewer's highlightable text,
    // where Enter is reserved for highlight-search (so global Enter-to-search
    // skips it). Set by DrawCardTextSelectable, reset each frame.
    bool preview_text_hovered_ = false;

    // Card currently hovered (in search results or deck) → shown in the preview box.
    uint32_t hover_card_ = 0;   // what the preview shows this frame
    uint32_t next_hover_ = 0;   // set during the frame; promoted next frame
    int      hover_foil_ = 0;        // foil (1-based) of the hovered deck copy
    int      next_hover_foil_ = 0;

    // ── Card-text selection in the previewer (drag to highlight) ───────────────
    // Byte offsets into the displayed card's desc. Pressing Enter while a range is
    // highlighted copies it into the search box and runs a search; hl_term_ is the
    // phrase that then stays highlighted across other cards' previews.
    int         sel_anchor_   = -1;   // selection start (-1 = none)
    int         sel_head_     = -1;   // selection end
    uint32_t    sel_card_     = 0;    // which card the selection belongs to
    bool        sel_dragging_ = false;
    std::string hl_term_;             // phrase highlighted in every preview

    // Renders c->desc as wrapped, mouse-selectable text with match highlighting.
    void DrawCardTextSelectable(const std::string& text);

    // Most-recent MAIN deck card render size, so a card dragged from the search
    // results carries a ghost matching the deck's card size.
    float main_card_w_ = 0.0f;
    float main_card_h_ = 0.0f;

    // Modal flags
    bool show_delete_dialog_ = false;
    bool show_exit_dialog_   = false;   // "unsaved changes" on the way out
    // Another deck was asked for while this one has unsaved changes: its name, held
    // while the prompt is up. By name, because saving first can renumber the list.
    bool show_switch_dialog_ = false;
    std::string switch_to_;
    bool enter_taken_ = false;          // this frame's Enter went to an open list or menu
    bool exit_dialog_leaving_ = false;  // answered Save/Discard: held up under the curtain
    bool show_saveas_dialog_ = false;
    bool show_rename_dialog_ = false;
    bool show_testsettings_dialog_ = false;
    // Foils window: open while assigning foils; deck left-clicks then apply
    // foil_pick_ (a foil number, or 0 = take the foil off) instead of removing.
    bool show_foils_   = false;
    int  foil_pick_    = -1;     // -1 = nothing picked yet
    void RenderFoilsWindow(float x0, float x1, float top);
    char rename_buf_[64]     = "";
    // Deck share codes: the import box.
    bool show_import_dialog_ = false;
    char import_code_[4096]  = "";
    char import_name_[64]    = "";
    std::string import_err_;
    void CopyShareCode();
    void ImportShareCode();

    // ── Deck toolbar state (revamped layout) ──────────────────────────────────
    // The inline "+ New Deck" row: a name field with Confirm / Cancel that
    // creates an empty deck and switches to it, rather than the old flow of
    // clearing by hand and then Save As.
    bool newdeck_open_       = false;
    bool newdeck_focus_      = false;         // just opened: the cursor goes to the name
    char newdeck_name_[64]   = "";
    // The searcher's stat-range block folds away; most searches never touch it.
    bool stats_open_         = false;

    // ── Unsaved-changes tracking ──────────────────────────────────────────────
    // A cheap order-sensitive hash of the deck name plus every card id in every
    // section, recomputed each frame and compared against the value taken at the
    // last save/load. It drives the SAVE button's lit state and the toolbar's
    // "UNSAVED CHANGES" readout. A hash rather than a flag because every add,
    // remove, drag-reorder and cross-section move would otherwise have to
    // remember to set the flag, and one that forgets reads as data loss.
    uint64_t saved_sig_ = 0;
    uint64_t DeckSignature() const;
    void     MarkDeckSaved() { saved_sig_ = DeckSignature(); }
    // Empty the working deck, name it, save it, and select it.
    void     CreateNewDeck(const char* name);

    // ── Hand-test settings (persisted to cache) ────────────────────────────────
    bool test_no_opponent_  = false;  // solo test, no opponent board
    bool test_no_shuffle_   = false;  // keep deck order on load
    int  test_hand_size_    = 5;      // opening hand size

    void StartTestHand(App& app);     // launch the hand-test
    void LoadTestSettings();          // read from cache
    void SaveTestSettings();          // write to cache

    // Set when Test Hand/Duel launches, so returning from it does NOT reset the
    // editor — unsaved deck changes survive the round trip. A test duel always
    // exits back to this screen, so the flag is consumed immediately and can't
    // leak into a later fresh entry from the main menu.
    bool  resume_after_test_ = false;
    // The RIGHT column in full: search field, filter combos, stat ranges,
    // SEARCH/RESET, the result list and the source scope. It used to be split
    // between a cramped block at the top of the deck column (the filters) and
    // this column (the results); the revamp puts the whole searcher in one place.
    void RenderSearchPanel();
    void RenderCardInfo();
    void RenderDeckList();
    // The deck toolbar that heads the centre column: DECK / BAN LIST combos,
    // + NEW DECK, SAVE, and the "..." menu carrying Save As / Rename / Sort /
    // Clear / Delete. Drawn at a caller-supplied width because it is placed
    // inside the deck column's child, not a window of its own.
    void RenderDeckToolbar(float w);
    // The monster / spell / trap mix bar under the toolbar.
    void RenderComposition(float w);

    // Deck file operations
    void RefreshSavedDecks();
    void SaveCurrentAs(const char* new_name);
    void SaveCurrent();
    void LoadDeckByIndex(int idx);
    void RequestDeck(int idx);          // LoadDeckByIndex, asking first when there are unsaved changes
    void DeleteCurrent();
    void RenameCurrent(const char* new_name);

    // Search & sort
    void RunSearch();
    void ApplySearchSort();
    void SortDeck();
    void AddCardToDeck(const Card* c);
    void AddCardToDeckSection(const Card* c, int section);
    // Insert one copy of `c` into `section` (0=main,1=extra,2=side) at `index`
    // (clamped; <0 or past the end appends). Validates the 3-of cap, section cap,
    // and extra-deck routing (no rerouting — the chosen section is respected, and
    // an incompatible drop is rejected). Returns true if a copy was inserted.
    // Used by drag-and-drop from the search list to a specific deck position.
    bool InsertCardAt(int section, int index, const Card* c);
    // Move ONE copy of an existing deck entry from one section to another (drag a
    // card from Side into Main/Extra, etc.). Validates extra-deck eligibility and
    // the target section cap; a single copy is peeled off the source stack and
    // inserted at to_index (clamped; <0 appends). Returns true if the move happened.
    bool MoveEntryAcrossSections(int from_section, int from_entry,
                                 int to_section, int to_index);
    // Place a single copy honoring the 3-of cap and section caps, overflowing
    // Main/Extra into the Side deck when the preferred section is full. Returns
    // true if a copy was placed. Left-click add uses this (via AddCardToDeck).
    bool AddOneCopyWithOverflow(const Card* c);
    // Right-click add: place as many copies as possible up to the 3-of limit,
    // overflowing into Side as needed; stops early when no room remains.
    void AddMaxCopies(const Card* c);

    int  MainCount()  const;
    int  ExtraCount() const;
    int  SideCount()  const;

    // Center-screen toast for deck actions (Save / Save As / Delete). Same gold-on-
    // deep styling as the duel phase banner, but it pops in place and fades — no
    // slide. ShowToast starts it; RenderToast (called each frame) draws + advances.
    std::string toast_text_;
    float       toast_t_ = -1.0f;   // <0 = inactive; else seconds since shown
    void ShowToast(const std::string& text) { toast_text_ = text; toast_t_ = 0.0f; }
    void RenderToast();
};

// ── Duel / Hand-Test Field ────────────────────────────────────────────────────
// Renders the Yu-Gi-Oh field (EdoPro-style, your side on the bottom) for the
// hand-test and, later, full dueling.
class ScreenDuel final : public IScreen {
public:
    void OnEnter() override;
    // Hands the combat FX sprite sheets and the live cut-ins' offscreen target
    // back to the driver. They are of no use anywhere but here, so they do not
    // stay resident behind the deck editor and the menu. See the implementation
    // for why this is safe to do eagerly.
    void OnExit()  override;
    void Render(App& app) override;
    bool OnEscape(App& app) override;
private:
    // Queue the duel's static chrome and the opening hands into the async
    // texture pipeline. Called at the end of OnEnter, which now runs behind the
    // entry curtain — see the implementation for what is warmed and what is
    // deliberately left lazy.
    void PreloadDuelAssets();
    // ── Background (video or image) ──────────────────────────────────────────
    // The v3 duel mat is TRANSPARENT, so something has to sit behind it. This is
    // the same video/image the main menu uses, mode-switched in Settings →
    // Background. The video player is held per-screen (rather than shared with
    // the menu) because the two screens can be open at different times and each
    // needs its own decode position; the image path just goes through
    // textures::GetExternal(), which caches by path, so no per-screen state is
    // needed for that side.
    video::VideoPlayer bg_video_;
    std::string        bg_video_path_;   // what bg_video_ currently has open, ""=none
    // Re-open bg_video_ (Video mode) or resolve the image (Image mode) if the
    // Settings choice changed; draw whichever is active behind everything.
    void RenderBackground(ImDrawList* dl, float sw, float sh, float dt);

    // Open the pile-browser overlay for a given player's location.
    void OpenPileBrowser(int player, int location, const char* title);
    // Render the pile-browser overlay (no-op if not active).
    void RenderPileBrowser(App& app);
    // Plain, read-only pile preview — a SEPARATE overlay from the action browser
    // above, opened only by double-click. Independent state so it can be open at
    // the same time as the action browser (e.g. glancing through the whole GY
    // while you're still in the middle of ordering a "Use Effect" chain pick).
    void OpenPilePreview(int player, int location, const char* title);
    void RenderPilePreview(App& app);
    // Grouped multi-location selection window: lists every selectable card sorted
    // into per-location blocks (Hand / Deck / Extra / GY / Banished), each under a
    // location header, and toggles picks by exact instance.
    void RenderSelectGrouped(App& app);
    // True while a "Use Effect" / selection window owns the pointer (action menu,
    // effect terminal, Yes-No / option prompt, grouped selection, pile browser).
    // The board's manual click hit-tests are suppressed so clicks on those windows
    // can't fall through to the cards behind them.
    bool InputModalUp() const;
    bool InputModalUpNoMenu() const;   // ignores the cell effect menu (pile double-click)
    // InputModalUp() minus the card-selection windows, so a board or hand card
    // can still be clicked while the selector happens to be listing it.
    bool SelectClickThrough() const;
    // Render the effect/chain Yes/No prompt (no-op if not shown).
    void RenderEffectPrompt(App& app);
    // Background state machine for MANDATORY chain windows: resets forced_order_/
    // forced_queue_ when the window closes, and drains forced_queue_ (one pick per
    // frame, via ActivateChainByIndex) once RenderForcedEffectBrowser's Confirm has
    // been pressed. Draws no UI of its own.
    void RenderEffectTerminal(App& app);
    // Dedicated grouped browser for MANDATORY (forced-trigger) chain windows —
    // gathers every mandatory ChainOptions() entry from every location (Monster
    // Zone, Spell/Trap Zone, Hand, Deck, Extra Deck, GY, Banished) into one window,
    // same layout family as RenderSelectGrouped. Clicking a card toggles its place
    // in forced_order_ (order badge, not a dispatch); a "Confirm" button inside
    // this same window commits forced_order_ into forced_queue_ once every
    // mandatory option has a place. Auto-opens/closes with the engine's chain
    // state — there's no separate "open" call, unlike RenderPileBrowser.
    void RenderForcedEffectBrowser(App& app);
    // One picked forced effect, identified by CONTENT (not by option index —
    // indices renumber every time the window re-opens with fewer options left).
    struct ForcedPick { uint32_t code; uint64_t desc; uint8_t controller; uint32_t sequence; };
    std::vector<ForcedPick> forced_order_;      // clicked order, pre-"Confirm"
    std::vector<ForcedPick> forced_queue_;      // confirmed order being auto-dispatched
    bool forced_dispatch_active_ = false;       // true while the queue is draining
    // Render the "activate this effect? Yes/No" and multi-option choice overlays.
    void RenderEffectChoices(App& app);
    bool Arriving();                         // a Summon is still playing: questions wait
    // Whether the last frame kept one back, for what is asked before this frame's fields are drawn.
    bool QuestionHeld() const { return arrive_left_ > 0.0f && arrive_frame_ == ImGui::GetFrameCount() - 1; }
    void RenderAnnounce(App& app);   // coin/dice toss display + the declare and card-order prompts
    void RenderSort();                       // cards to be put in order
    bool RenderDeclare();                    // the open declare window; false when there is none
    static bool DeclaredUp();                // that notice is still to be read: other banners wait
    void RenderDeclared(ImDrawList* dl);     // what was just declared: a log line and a notice
    // Render the custom card action menu (summon/set/activate options).
    void RenderCardMenu(App& app);

    uint32_t hover_card_ = 0;   // card shown in the info viewer (persists)
    // When the player last pointed the previewer at a DIFFERENT card (a hover
    // or a log click). An effect's auto-focus only holds the previewer while
    // it is newer than this, so looking at something else always wins.
    float hover_changed_t_ = -1.0f;
    // A quick double left click on a card locks the previewer on it until this
    // time (3 s): hovering other cards and effect auto-focus leave it alone
    // meanwhile. Another double click on a card re-locks on that one.
    double preview_lock_until_ = -1.0;
    double hover_promote_t_    = -1.0;   // when next_hover_ was last promoted
    // Companion (location, sequence, controller) for whichever field/hand card
    // is CURRENTLY behind hover_card_, so the effect spotlight below can match
    // the exact physical card instance instead of just its passcode — two
    // copies of the same card can be mid-chain at once with different effects
    // active. kHoverLocUnknown means "hover_card_ didn't come from a real board
    // instance this time" (a pile browser / picker / candidate-list hover, etc.)
    // — those sites don't populate this, so spotlight matching falls back to
    // passcode-only for them, same as before this existed.
    static constexpr uint8_t kHoverLocUnknown = 0xFF;
    uint8_t  hover_loc_ = kHoverLocUnknown, next_hover_loc_ = kHoverLocUnknown;
    uint32_t hover_seq_ = 0,                next_hover_seq_ = 0;
    uint8_t  hover_ctl_ = 0,                next_hover_ctl_ = 0;

    // ── Effect spotlight (previewer highlight) ────────────────────────────────
    // When an effect activates (ignition "Use Effect", a chain pick, or a
    // direct hand/field quick-effect click), briefly spotlight that EXACT
    // effect's text in the side previewer: the matched span of the card's full
    // desc pulses, and — if settings::EffectSpotlightAutoFocusEnabled() —
    // the previewer snaps to show this card even if something else is
    // currently hovered. Captured client-side at each activation call site
    // from data the engine already hands back (IdleAction::desc /
    // ChainOption::desc, the ygopro aux.Stringid(code,n) convention every
    // multi-effect card script already sets to label its own options) — no
    // card script needs to change for this to work.
    //
    // Kept as a LIST, not a single slot: forming chain link 2 while link 1 is
    // still open used to overwrite the one-and-only spotlight, silently losing
    // link 1's highlight even though it hadn't resolved yet — which is exactly
    // what looked like "hover away and back and the highlight is gone." Each
    // entry now lives independently, keyed to the exact (location, sequence,
    // controller) of the card that activated it, and clears on its own.
    struct EffectSpotlight {
        uint32_t code       = 0;   // card passcode — which Card::desc to search
        uint64_t desc       = 0;   // aux.Stringid value; strings::GetDesc() resolves the snippet
        uint8_t  location   = 0;   // exact activating copy — the match key, not just code
        uint32_t sequence   = 0;
        uint8_t  controller = 0;
        int      link       = -1;  // chain link the core assigned, -1 = a plain idle activation
        float    t0         = 0.0f;  // ImGui::GetTime() when spotlighted (pulse phase + timeout)
        // Set true the first frame RenderInfoPanel auto-scrolls the previewer's rules-
        // text child window to bring the highlighted span into view, so it only ever
        // does that once per activation — after that the player can scroll freely
        // without it snapping back.
        bool     scrolled   = false;
        // engine::ACT_FLAG_* for this activation, as reported by MSG_CHAINING.
        // Only the chain sweep in Render() can fill this in — the click-side
        // Spotlight* entry points run BEFORE the core has said anything about
        // the activation, so they leave it 0 and the sweep adopts the real value
        // a frame later, the same way it adopts the link number and the desc.
        // Stays 0 forever against an unpatched ocgcore, which is what keeps the
        // description-less fallback highlight dormant there.
        //
        // Declared last and default-initialised on purpose: the aggregate
        // initialisations of this struct elsewhere list the members positionally
        // and stop before this one.
        uint8_t  act_flags  = 0;
        uint32_t uid        = 0;   // ChainLink::uid, 0 = not matched to an activation yet
    };
    std::vector<EffectSpotlight> effect_spotlights_;
    // Spotlight a just-fired CHAIN activation. Call AFTER
    // engine::ActivateChainByIndex()/ActivateChainByCode() — it looks up the
    // link the core just assigned (engine::ChainLinks(), matched by
    // location/sequence/controller) so UpdateEffectSpotlight() can clear the
    // instant that exact link resolves, rather than only guessing off a timer.
    // Replaces any existing entry for this exact (location, sequence,
    // controller) instead of adding a duplicate.
    void SpotlightChainActivation(uint32_t code, uint64_t desc, uint8_t location,
                                  uint32_t sequence, uint8_t controller);
    // Spotlight a plain (non-chain) idle/ignition activation.
    void SpotlightIdleActivation(uint32_t code, uint64_t desc, uint8_t location,
                                 uint32_t sequence, uint8_t controller);
    // Per-frame upkeep: clears each entry once its activation has actually
    // finished (chain link resolved / idle glow duration elapsed) or a
    // safety-net timeout elapses so nothing can get stuck lit forever.
    void UpdateEffectSpotlight();
    // Best spotlight entry for whichever card RenderInfoPanel is about to show:
    // prefers an exact (location, sequence, controller) instance match (needs
    // loc != kHoverLocUnknown) and only falls back to passcode-only matching
    // when instance info isn't available for this hover — see hover_loc_'s
    // comment. With multiple same-code entries and no instance info, picks the
    // most recently activated one rather than an arbitrary one.
    // Not const: RenderInfoPanel uses the returned pointer to set ::scrolled once
    // it auto-scrolls to this entry's highlight, so the entry itself is mutable.
    EffectSpotlight* FindSpotlight(uint32_t code, uint8_t loc, uint32_t seq, uint8_t ctl);

    // ── Equipped-pair raise ──────────────────────────────────────────────────
    // The ZONE the cursor was over LAST frame. Hovering either half of an equip
    // link lifts BOTH cards slightly, which shows the relationship on demand
    // instead of drawing a permanent beam across the board.
    //
    // Last frame's, necessarily: a cell doesn't learn it's hovered until after it
    // has drawn itself, and its partner may already be drawn by then — so the
    // current frame's hover simply isn't available to both halves. One frame of
    // lag at 60fps is imperceptible.
    uint8_t  eq_hov_con_ = 0xFF; uint8_t eq_hov_loc_ = 0; uint32_t eq_hov_seq_ = 0;
    uint8_t  eq_hov_con_n_ = 0xFF; uint8_t eq_hov_loc_n_ = 0; uint32_t eq_hov_seq_n_ = 0;
    bool     sys_menu_open_ = false;   // (SYS menu: retained, not rendered)
    // ── Test-duel "Summon to Field" flow (Stage 2) ─────────────────────────────
    // The combined all-zones monster picker. Picking a card summons it with a
    // position MASK, so the core runs its standard MSG_SELECT_POSITION prompt (and
    // then its normal zone picker) — no custom position/zone UI needed.
    bool     sys_summon_browse_  = false;
    // Saved boards (see boards.hpp): which window is up (1 save, 2 load), what is in it, and
    // the one to put back at the start of the next frame.
    int      board_ui_ = 0;
    bool     board_new_ = false;
    char     board_name_[64] = {};
    std::string board_err_, board_ask_, board_put_, board_last_;
    std::vector<boards::Board> board_list_;
    void     OpenBoards(int which);
    void     RenderBoards(float sh);
    // (sys_summon_scroll_ lived here. RenderSysSummonBrowser scrolls with a
    // BeginChild instead, so it was zeroed on open and read by nothing. Round 223.)
    uint32_t next_hover_ = 0;

    // ── Draw animation ───────────────────────────────────────────────────────
    // When a player's hand grows (a card was drawn), the newly added cards fly
    // from the deck pile into their hand slot. We track, per player, how many
    // hand cards we've already "seen" so we can detect new arrivals, and a small
    // queue of in-flight animations.
    struct DrawAnim {
        int    player;       // 0 = you, 1 = opponent
        int    hand_index;   // slot in the hand this card lands in
        uint32_t id;         // card passcode (for face-up render)
        float  t;            // elapsed time (seconds)
        float  dur;          // total duration (seconds)
        bool   played_sfx = false;  // has this card's draw.wav fired yet?
        // Source center. <0 means "start on the deck pile" (a normal draw). A card
        // entering the hand from elsewhere (bounce / return-to-hand) sets these so
        // it flies from its true origin instead of the deck.
        float  src_x = -1.0f, src_y = -1.0f;
        bool   orb = false;         // on its way as an orb: not drawn until it is in
        bool   rift = false;        // out of banishment: not drawn until the rift has opened
        bool   swept = false;       // off the field: swept up off its zone, and over to the hand
        bool   s_back = false, s_side = false, s_flip = false;     // how it lay there
        ImVec2 q[4] = {};           // ...and where, its own corners
        float  out = 0.0f;          // searched: how long it takes to slide out of the Deck, before all that (0 = it was not)
        ImVec2 in[4] = {};          // its place among the Deck's cards
        float  way = -1.0f;         // out over the Deck's far edge (-1) or its near one (1)
        float  hid = 0.0f;          // how much of a card the ones on top of it hide past that edge
    };
    // A card flying from one place to another (e.g. hand → graveyard).
    struct MoveAnim {
        uint32_t id;         // card passcode
        float    sx, sy;     // start center
        float    ex, ey;     // end center
        float    w, h;       // card size
        float    t;          // elapsed
        float    dur;        // duration
        bool     face_up;
        bool     defense = false;   // render sideways (defense monster)
        float    spill = 0.0f;      // off a Deck along with many: how much of a spill (0..1)
        bool     last = false;      // ...and the last of them
        bool     flip180 = false;   // opponent-owned card → art faces away (180°)
        // Draw this card AT ITS SOURCE while `t` is still negative, instead of
        // not drawing it at all.
        //
        // A negative `t` means "wait, then launch", and the default is to render
        // nothing during the wait — right for a monster still inside the Extra
        // Deck, which genuinely is not on the field yet. It is wrong for an Xyz
        // MATERIAL: that card is standing in its own monster zone, in plain
        // sight, and the moment the engine reports it attached it stops being
        // drawn by the zone that holds it. Without this it would blink out and
        // reappear under the host. With it, the card sits exactly where it was,
        // at its own zone's size and tilt, until the flight actually starts.
        bool     hold_at_src = false;
        // Never drawn: something else is showing this card on its way (it burned,
        // scattered or shattered where it stood). The entry only keeps the pile
        // from showing the card before what is left of it has arrived there.
        bool     ghost = false;
        bool     heard = false;   // the pile it is going to has sounded for it
        bool     returned = false;   // put back into the Deck or Extra Deck, not destroyed or used
        // Finished with rather than destroyed (a resolved Spell, a cost, a
        // material): it dims where it stands, then is carried over whole. How it
        // was lying when it left, so it can turn upright and open on the way.
        bool     sent = false, from_side = false, from_back = false;
        float    wait = 0.0f;     // how long it stands there first
        // Changing sides: held in its new owner's light, then drawn over to them,
        // turning to face them on the way (quarter turns, from and to).
        bool     take = false;
        // Out of the Graveyard: it climbs out of the pile while t < 0 (the last `wait`
        // seconds of that) and flies on from there.
        bool     rise = false;
        // How it is Summoned, if it has a way of its own: 1 Ambush (in shadow), 2 Manifest
        // (it does not travel: it rises out of mist in its zone). An Astral Summon, the moment
        // monsters connect: 3 the one on top, 4 one going under it (both as a piece of night).
        uint8_t  look = 0;           // 7: sent off a Deck, turning over in the air on its way; 8: swept up and put back into one
        ImVec2   q[4] = {}, base[2] = {};   // look 8: how it lay (its own corners), and that place's right and down
        float    lay = 0.0f;         // ...how far round it was lying there
        bool     swaps = false, off_field = false;   // ...it was on the other side of the field; it was on the field at all
        uint8_t  src_loc = 0, src_con = 0;   // that Deck
        bool     shown = false;      // it was lying there face-up already
        bool     formed = false;     // it is in its zone, and is becoming the card
        float    look_from = 0.0f;   // how far along it was (0..1) when it took that look
        uint32_t was = 0;            // 5, a Rank-Up: the Xyz Monster it was, and which of `pile` that is; 6, an Astral swap: the one that was on top
        int      was_at = -1;
        std::vector<uint32_t> pile;  // moving to another zone: the cards it has under it and brings along
        float    turn0 = 0.0f, turn1 = 0.0f;
        // The SOURCE zone's geometry, captured at spawn from the zone's identity
        // rather than rediscovered later by position.
        //
        // The flight already morphs size and tilt from source to destination, but
        // it finds the source by searching the frame's logged zones for the one
        // whose centre is nearest the launch point, with a tolerance. That search
        // is fine for a card leaving a zone it was just drawn in, and unreliable
        // for an Xyz material: by the time the fly-in exists the engine has
        // already moved the card under its host, so what the search is really
        // being asked to do is recognise a zone that nothing is standing in. When
        // it misses, the card falls back to destination-only geometry — and if
        // the destination lookup misses too it gets the un-projected nominal zone
        // size with the tilt skipped entirely, which is a flat upright rectangle
        // at the wrong size sitting inside a trapezoid.
        //
        // The spawn site knows exactly which zone the card came from, so it can
        // just say so. Corners are stored as offsets from the zone's own centre,
        // which is the form the draw wants.
        bool     has_src_geom = false;
        ImVec2   src_off[4] = { ImVec2(0,0), ImVec2(0,0), ImVec2(0,0), ImVec2(0,0) };
        ImVec2   src_size   = ImVec2(0, 0);
        // Destination ZONE identity. The static render suppresses the card a fly-in
        // is carrying so it isn't drawn twice; matching on passcode alone hid EVERY
        // same-named copy (a duplicate in the GY/field blinked out whenever you moved
        // one). Matching the destination zone instead pins suppression to the single
        // card actually landing. loc: 0x04 monster, 0x08 spell/field, 0x10 GY,
        // 0x20 banish, 0x01 deck, 0x40 extra. seq = field zone index; piles use
        // 0xFFFF and match on loc+controller only (only one top lands at a time).
        uint8_t  dst_loc = 0;
        uint32_t dst_seq = 0xFFFFu;
        uint8_t  dst_con = 0;
        // Cards sliding to the BOTTOM of the deck (movetodeckbottom / sortdeckbottom)
        // tuck UNDER the deck stack; every other move rides on top of the piles.
        bool     under = false;
        // MATERIALISE IN PLACE instead of travelling.
        //
        // A token was never anywhere else — it is created directly in the zone —
        // so flying one in from the hand is a lie about where it came from, and
        // the hand is where it lands from by default because a created card has
        // no source location for zone_src to resolve. With this set the flight
        // start equals the flight end, and the draw fades and scales the card up
        // in the zone rather than lerping it across the board.
        //
        // The animation is still a MoveAnim rather than an instant placement so
        // it keeps the zone-suppression handshake: the zone stays empty while the
        // pop runs, and the static card takes over the moment it retires. A zero
        // duration would be erased the same frame and give a hard pop instead.
        bool     pop = false;
    };
    int seen_hand_[2] = { 0, 0 };       // hand sizes already accounted for
    std::vector<DrawAnim> draw_anims_;  // currently animating draws
    std::vector<MoveAnim> move_anims_;  // cards flying to a pile (e.g. GY)
    int  seen_grave_[2] = { 0, 0 };     // grave sizes already accounted for
    // Per-pile ID snapshots ([player][kind]: 0 GY, 1 banish, 2 deck, 3 Extra).
    // Pile arrivals are detected by CONTENT (multiset diff vs. last frame), not
    // by count — a burst that removes one card and adds another leaves the count
    // unchanged, and the count-based detection missed the newcomer entirely (it
    // teleported in with no animation).
    std::vector<uint32_t> pile_prev_ids_[2][4];
    int  seen_banish_[2] = { 0, 0 };    // banished-pile sizes already accounted for
    int  seen_deck_[2] = { 0, 0 };      // main-deck sizes already accounted for
    int  seen_extra_[2] = { 0, 0 };     // Extra-Deck sizes already accounted for
    float gy_pile_x_[2] = {0,0};        // last-known GY pile center
    float gy_pile_y_[2] = {0,0};
    float deck_pile_x_[2] = {0,0};      // last-known deck pile center (anim start)
    float deck_pile_y_[2] = {0,0};
    float extra_pile_x_[2] = {0,0};     // last-known Extra Deck pile center
    float extra_pile_y_[2] = {0,0};
    float banish_pile_x_[2] = {0,0};    // last-known banish pile center
    float banish_pile_y_[2] = {0,0};

    // ── Field-arrival animation ──────────────────────────────────────────────
    // Track each board zone's occupant so we can detect when a card newly
    // appears (summon / set / special summon) and fly it from the hand (or deck
    // for special summons) into that zone. Centers are captured during render.
    uint32_t prev_mon_[2][5]  = {{0}};   // last-frame monster-zone ids
    uint32_t prev_spell_[2][5]= {{0}};   // last-frame spell-zone ids
    uint32_t prev_field_[2]   = {0,0};   // last-frame field-zone id
    uint32_t prev_pzone_[2][2]= {{0}};   // last-frame pendulum-zone ids (seq 6,7)
    uint32_t prev_emz_[2][2]  = {{0}};   // last-frame Extra-Monster-Zone ids (seq 5,6)
    float mon_cx_[2][5] = {{0}}, mon_cy_[2][5] = {{0}};   // monster-zone centers
    float emz_cx_[2][2] = {{0}}, emz_cy_[2][2] = {{0}};   // EMZ centers (seq 5,6)
    float spell_cx_[2][5]={{0}}, spell_cy_[2][5]={{0}};   // spell-zone centers
    float field_cx_[2] = {0,0}, field_cy_[2] = {0,0};     // field-zone centers

    // ── Card-swing attack animation (settings::AttackAnimation::Swing) ───────
    // The attacking card itself performs the attack instead of an arrow being
    // drawn: it winds BACK out of its zone, lunges into the defender, recoils,
    // then settles home. Two consumers need to agree on the phase within a
    // single frame — the per-zone `cell` draw (which must leave the attacker's
    // zone EMPTY, or you'd see a second static copy of the card sitting behind
    // the swinging one) and the overlay pass that paints the moving card. They
    // run far apart in RenderField, so the timeline is resolved ONCE at the top
    // of the frame by UpdateAttackSwing() and both just read these.
    void UpdateAttackSwing();
    //
    // The beats are pinned to real battle progression (engine::AttackStage), not
    // to one wall-clock ramp: the card winds back when the attack is DECLARED and
    // then HOLDS there — for as long as the core takes resolving declaration and
    // any chain window — and only strikes once the battle steps forward, landing
    // its contact in the damage step. That's why there are two clocks below.
    uint32_t atk_swing_id_   = 0xFFFFFFFFu; // engine::AttackAnimId() this run is for
    float    atk_swing_t0_   = 0.0f;        // time the wind-back began (declared)
    float    atk_swing_t1_   = -1.0f;       // time the strike began; <0 = still wound
    // Unwind (cancel) clock. The card lunges ONLY when the core actually steps the
    // battle forward; a declaration that never becomes a battle — negated, or just
    // hanging far past any plausible chain window — must NOT fire a strike at thin
    // air. It slides back into its zone instead. <0 = not unwinding.
    float    atk_swing_cx_   = -1.0f;       // time the unwind began
    float    atk_swing_cl_   = 0.0f;        // the load value it was at when cancelled
    uint32_t atk_swing_code_ = 0;           // the card that declared it
    // The attack was negated: it strikes a wall short of the target and is thrown back.
    float    atk_swing_bk_   = -1.0f;       // time that began; <0 = not stopped
    bool     atk_swing_bkhit_ = false;      // the wall has been struck
    // This attack's animation has already played out. Retained ALONGSIDE the id
    // (rather than clearing the id back to the sentinel) so a finished swing can't
    // immediately re-arm itself: the core keeps reporting an attack as live for a
    // while after the damage step, and a cleared id would read that as a brand-new
    // attack and swing the same card a second time. A genuinely new attack always
    // carries a new AttackAnimId, so it still restarts.
    bool     atk_swing_done_ = true;        // true = idle, nothing to draw
    bool     atk_swing_on_   = false;       // the swing owns the attacker this frame
    float    atk_swing_ld_   = 0.0f;        // 0..1 wind-back progress (1 = loaded)
    float    atk_swing_st_   = -1.0f;       // <0 = not striking; else 0..1 strike
    bool     atk_swing_pre_  = false;       // was already lifted by the attack pick
    uint8_t  atk_swing_con_  = 0xFF;        // attacker's controller (0xFF = none)
    uint8_t  atk_swing_loc_  = 0;           // attacker's ELOC_*
    uint32_t atk_swing_seq_  = 0;           // attacker's zone sequence
    // Target snapshot, taken when the swing starts. The core can retire the
    // attack (MSG_DAMAGE_STEP_END) in the same message buffer that opened the
    // damage step, so engine::CurrentAttack() may already read false while the
    // card is still mid-air — the strike has to finish off this copy.
    bool     atk_swing_dir_  = false;       // direct attack (no target monster)?
    uint8_t  atk_swing_tcon_ = 0;
    uint8_t  atk_swing_tloc_ = 0;
    uint32_t atk_swing_tseq_ = 0;

    // ── Sticky attack-pick lift ──────────────────────────────────────────────
    // Committing to an attack ("Attack" on the card's action menu) tears the menu
    // down, so a lift driven only by menu_items_ would drop the card flat for the
    // whole round trip while the core chews on the declaration. This remembers the
    // zone you committed from and keeps it floating (with its rim embers) right up
    // until the swing itself takes the card over, so the hover never breaks.
    uint8_t  atk_lift_con_ = 0xFF;          // 0xFF = nothing held up
    uint8_t  atk_lift_loc_ = 0;
    uint32_t atk_lift_seq_ = 0;
    float    atk_lift_t_   = 0.0f;          // when it was armed (drives the timeout)
    // Per-slot hand-card centers (captured during the hand render). A fly-out
    // (summon / set / discard) sources from the EXACT slot the engine says the
    // card left — keyed by the move record's from_seq — instead of a passcode
    // lookup that returned whichever same-named copy rendered first.
    static constexpr int kMaxHandSlots = 64;
    float hand_slot_x_[2][kMaxHandSlots] = {{0}};
    float hand_slot_y_[2][kMaxHandSlots] = {{0}};
    // Which hand slot was hovered on the PREVIOUS frame, per player, or -1.
    //
    // A hovered hand card lifts and grows, and its clickable area has to follow
    // it — but the hitbox is what PRODUCES the hover, so this frame's hitbox can
    // only be sized from last frame's answer. Hence the one-frame memory. See
    // the hit-rect construction in draw_hand for why a one-frame lag is exactly
    // right here and not merely tolerable.
    int   hand_hover_slot_[2]     = { -1, -1 };
    int   hand_hover_slot_new_[2] = { -1, -1 };
    // ── Shuffle animations ───────────────────────────────────────────────────
    // Clocks in seconds since the shuffle started, or < 0 when idle, plus the
    // engine generation each one was started from. Purely presentational: the
    // hand and deck vectors are already in the core's new order by the time the
    // animation begins, so it only ever offsets where cards are DRAWN and can
    // never disturb the sequence numbers the engine addresses cards by.
    float    hand_shuf_t_[2]   = { -1.0f, -1.0f };
    uint32_t hand_shuf_gen_[2] = { 0, 0 };
    float    deck_shuf_t_[2]   = { -1.0f, -1.0f };
    uint32_t deck_shuf_gen_[2] = { 0, 0 };
    // MSG_SHUFFLE_SET_CARD. No clock and no animation — this one exists purely so
    // the field pass can tell a RE-LABELLING apart from an arrival. See the block
    // that reads it, just above the spawn_field_arrival loop.
    uint32_t set_shuf_gen_[2]  = { 0, 0 };

    // "Forfeit the Duel?" confirmation. Only ever raised in a REAL duel — a Test
    // Duel's Exit is a free action and asking there would be nagging.
    // ── The turn clock ───────────────────────────────────────────────────────
    //
    // A chess clock, one side each, reset at the top of every turn. It charges
    // whichever player the CORE is waiting on — so an opponent who sits on a
    // chain window during your turn burns their own time, and you lose none of
    // yours while they think. Aimer: "even your opponent can run out of their time
    // during your turn if they think too much ... players dont lose time during
    // their opponent's idle and opponents actions."
    //
    // Indexed by CORE seat, like duel::State::players and g_lp_roll — not
    // viewer-relative. The drawing flips to put the local player on the left.
    //
    // The HOST owns these. It is the only side running a rules core, so it is
    // the only side that can say whose prompt is genuinely pending; a guest
    // counts down locally so the display is smooth and is corrected by the
    // host's broadcast a few times a second.
    float clock_[2]      = { 0.0f, 0.0f };   // seconds left, per core seat
    int   clock_turn_    = -1;               // duel::State::turn these belong to
    uint64_t clock_epoch_ = 0;               // which duel, so a new one starts clean
    float clock_send_    = 0.0f;             // seconds until the host's next broadcast
    // ── The verdict on this duel ────────────────────────────────────────────
    //
    // ONE struct with ONE lifetime: it belongs to the duel being played and
    // means nothing outside it. Clear() is `*this = Verdict{}`, so a field added
    // here is reset by every existing caller the moment it is declared — the
    // only thing a future reader has to get right is putting it IN here.
    //
    // It is a struct because it used to be ten loose members swept by hand in
    // three different functions. The lists drifted: LeaveDuelNow was missing
    // ffd_seat and match_continues outright, and round 241's phantom
    // "<name> forfeited" in front of both players at the start of duel two was a
    // flag from this group surviving a path that did not know to clear it.
    //
    // forfeit_ask_ and forfeit_notice_ stay outside it: they are read all over
    // the screen for input gating, and ClearEndNotice() resets them alongside.
    struct Verdict {
        // Which CORE seat ran out, or -1. Drives the notice's wording: the prompt
        // is the forfeit prompt either way, only the sentence differs.
        int  timeout_seat = -1;
        // Core seat that conceded just this duel (best-of-3's "Forfeit Duel").
        int  ffd_seat = -1;
        // The other side stopped existing rather than saying anything — a crash,
        // an unplug, a host that closed the room. Its own wording, because
        // "forfeited" and "ran out of time" both claim to know something this
        // does not.
        bool link_notice = false;
        // The duel ended but the MATCH did not. The notice's one button becomes
        // "Next Duel" and goes back to the waiting room instead of leaving.
        bool match_continues = false;
        // Whoever left, for the notice that says so. The FF (whole match) path
        // fills it; the FFD (this duel) path deliberately does not — see the note
        // where FFD is parsed.
        char who[40] = "";
        // ── The CORE ended it: life points, a Deck run dry, or a card ────────
        // loser is the core seat that lost (-1 while nothing has, and for a draw,
        // which has no loser to name). reason is an engine::DuelEndInfo::Reason.
        // shown is the latch: engine::DuelEnd() STAYS set for the rest of the
        // duel — that is what stops the engine pumping a decided board — so it
        // cannot be consumed by clearing it the way the inbox is.
        int  loser  = -1;
        int  reason = 0;
        bool draw   = false;   // the core named no winner
        bool kill   = false;   // a card took the whole match, not just the duel

        void Clear() { *this = Verdict{}; }
    };
    Verdict verdict_;

    // ── The consume-latch for engine::DuelEnd(), and NOT part of Verdict ─────
    //
    // It is outside that struct because it has a different LIFETIME, and putting
    // two lifetimes in one group is what this whole refactor is undoing.
    //
    // engine::DuelEnd() stays set for the rest of the duel — that is what keeps
    // Process() off a core that has already named a winner, and this core does
    // not stop on its own. So this latch, which says "I have already turned that
    // result into a notice", has to be let go of at exactly the same moment the
    // result is: never on an exit, only when a new duel starts. Round 241's
    // phantom "<name> forfeited" was this being cleared on the way OUT, which
    // re-opened the gate and let the notice re-raise itself behind the curtain,
    // after the function that had just lowered it.
    //
    // ForgetDuelResult() is the only thing that touches either, and it touches
    // both. They cannot come apart again.
    bool duel_end_shown_ = false;
    void ForgetDuelResult();

    // How long until this guest re-announces its chain mode to the host, and what
    // it last said. See engine::SetPeerChainMode: the host cannot know whether a
    // guest wants to stop on its own empty chain windows unless the guest keeps
    // telling it.
    float chm_send_  = 0.0f;
    int   chm_last_  = -1;
    // Has this duel ever asked for Always Pause? Once it has, the host may be
    // holding our empty chain windows open, so we keep answering them for the
    // rest of the duel — there is no acknowledgement that would let us stop
    // earlier. Cleared with everything else in OnEnter. See the send site.
    bool  chm_relay_latch_ = false;
    void  ToNextDuel(App& app);    // back to the room, connection intact
    // Take the prompt off the screen, keeping what it said.
    void  HideEndNotice();
    // Reset the verdict group. Does NOT touch duel_end_shown_ — see its note.
    void  ClearEndNotice();
    // Everything a duel has to let go of, however it ends. The shared half of
    // ToNextDuel and LeaveDuelNow, so those two cannot disagree about it again.
    void  EndOfDuelTeardown();
    bool  forfeit_ask_ = false;
    // The other side conceded, and this screen is showing them the door. Same
    // panel, one button, and the name of whoever left so it does not read as the
    // game having crashed.
    bool  forfeit_notice_ = false;
    // The one place that actually tears a duel down and leaves. Both the Test
    // Duel's direct Exit and the real duel's confirmed Forfeit route through it,
    // so the LAN teardown can never be done by one path and forgotten by the
    // other.
    //
    // `announce` is what separates conceding from being told about a concession:
    // the player who presses Yes tells the room on the way out, and everyone who
    // receives that must NOT echo it back.
    // LeaveDuel queues the teardown behind the transition curtain; LeaveDuelNow
    // is the body it runs there. Never call LeaveDuelNow from Render — see the
    // note on LeaveDuel in the implementation.
    void  LeaveDuel(App& app, bool announce = false);
    void  LeaveDuelNow(App& app, bool announce);
    // "Forfeit the Duel?" / "<name> forfeited" — drawn in the overlay pass.
    void  RenderForfeitConfirm(App& app);

    bool  zones_primed_ = false;        // skip animating the very first frame

    // Duel-mat geometry (the field rectangle, excluding the left sidebar/info
    // panel). Captured each frame at the top of Render. The mat is offset to the
    // right of the window center because of the sidebar — popups that should
    // appear "in the middle of the mat" (Activate Effect?, Pause Viewer, the
    // selection banner, the pile browser) reference mat_x_ + mat_w_/2 instead of
    // sw/2 so they don't drift left into the sidebar.
    float mat_x_ = 0, mat_y_ = 0, mat_w_ = 0, mat_h_ = 0;

    // Once the Activate Effect prompt / Pause Viewer (effect_prompt_) closes, the
    // click that closed it is still "down" this frame and would otherwise keep
    // the hold-left timer ticking and immediately re-open the viewer. This flag
    // forces a left-button release before the timer can start again.
    bool lmb_release_required_ = false;

    // Screen rect of the "Activate this effect?" (EffectYN / option) prompt while
    // it's open, captured each frame in RenderEffectChoices. The hold-left Pause
    // Viewer is suppressed ONLY while the cursor is inside this rect — elsewhere
    // on the board you can still hold-left to pause. Zero-area when no prompt.
    float effchoice_x0_ = 0, effchoice_y0_ = 0, effchoice_x1_ = 0, effchoice_y1_ = 0;
    bool  effchoice_open_ = false;
    float arrive_left_ = 0.0f, arrive_for_ = 0.0f;   // Arriving(): how much longer, and for how long so far
    int   arrive_frame_ = -100;

    int      toss_last_gen_ = 0;           // last toss generation we saw

    // Last on-screen center of each card id drawn on the field this frame and
    // last frame, so animations (e.g. a destroyed Xyz + its materials going to the
    // GY) can start from where the card actually was, regardless of zone-sequence
    // bookkeeping. Rebuilt each frame; the previous frame's snapshot is kept.
    struct CardPos { uint32_t id; float x; float y; };
    std::vector<CardPos> card_pos_;
    std::vector<CardPos> card_pos_prev_;

    // ── Effect / chain prompt (EdoPro-style) ─────────────────────────────────
    // Holding the left button beside the mat pauses the duel.
    bool  effect_prompt_   = false;     // the pause box is up
    float lmb_hold_ = 0.0f;             // left-button hold timer
    // (The manual pile double-click tracker lived here. ImGui::IsMouseDoubleClicked
    // replaced it and the two members were left behind, reset in OnEnter and read
    // by nothing. Removed in round 223.)

    // ── Custom card action menu (replaces fragile ImGui popups) ──────────────
    // When you click a card with available actions, we open our own menu at the
    // card. menu_open_=true, menu_x/y_ = top-left, and menu_actions_ holds the
    // (label, engine IdleAction) pairs to show as clickable rows.
    bool  menu_open_ = false;
    // Which HAND card the open menu belongs to, or -1 for a menu opened from the
    // field. Exists to hold that card's hover state up for as long as its menu is
    // on screen.
    //
    // The problem it solves: the menu is drawn just above the card, and the card
    // is only lifted while the pointer is inside its hit rect. Moving from the
    // card up to the row you want crosses the few pixels between the two, hover
    // drops, the card falls back into the fan — and the menu is then floating over
    // a card that no longer looks selected. Latching hover to the menu means the
    // card stays lifted from the click until the menu closes, which is also the
    // only reading that matches what the player is doing: they are still working
    // on that card.
    int   menu_hand_player_ = -1;   // 0/1 seat index, -1 = not a hand menu
    int   menu_hand_slot_   = -1;   // hand slot the menu was opened from
    float menu_x_ = 0, menu_y_ = 0;
    double menu_opened_t_ = -1.0;   // time the menu opened (guards same-click dismiss)
    // True while the pointer sits over the (about-to-be-drawn) card menu's own
    // rect. RenderCardMenu is a real ImGui window and correctly blocks hover/
    // click for widgets built from ImGui::IsItemHovered()/IsItemClicked() — but
    // it renders AFTER RenderField this frame, and some RenderField hit-tests
    // (pileBox) fall back to a raw mouse-position check that ImGui's window
    // stacking can't intercept. This recomputes the menu's geometry independent
    // of render order (same formula as RenderCardMenu) so those raw checks can
    // exclude it too.
    bool PointerInCardMenu() const;
    // A menu row can either run an idle-phase action (Summon/Set/Activate from
    // the IDLECMD list) or activate a card in a CHAIN window. The chain branch
    // takes a passcode and calls engine::ActivateChainByCode at click time so we
    // confirm chain-link-2+ activations with the same dropdown as link-1 instead
    // of auto-activating on first click.
    // PileBrowse: a pile's single-click category row ("Special Summon" / "Use
    // Effect"). Doesn't fire an engine action directly like the other kinds —
    // it opens the pile browser scoped (filtered) to just that category, via
    // pile_loc/pile_mode (1 = Special Summon, 2 = Use Effect/chain).
    enum class MenuKind : uint8_t { Idle, Chain, Attack, BattleActivate, PileBrowse };
    struct MenuItem {
        std::string          label;
        engine::IdleAction   action {};                // used when kind == Idle
        engine::BattleAction battle {};                // used when kind == Attack/BattleActivate
        MenuKind             kind   = MenuKind::Idle;
        uint32_t             code   = 0;               // used when kind == Chain (legacy)
        int                  chain_index = -1;          // exact chain option index (kind == Chain)
        int                  pile_loc  = 0;             // used when kind == PileBrowse
        int                  pile_mode = 0;             // 1 = Special Summon, 2 = Use Effect
        // Carried through from the matched engine::ChainOption so the dispatch site
        // (RenderCardMenu, MenuKind::Chain) can call SpotlightChainActivation without
        // a second lookup — see EffectSpotlight's doc comment above. Unused for any
        // other MenuKind. uint64_t to match engine::ChainOption::desc — the core's
        // aux.Stringid(code,n) value overflows 32 bits for virtually any real card
        // passcode (see IdleAction::desc's comment in duel_engine.hpp).
        uint64_t             desc       = 0;
        uint8_t              location   = 0;
        uint32_t             sequence   = 0;
        uint8_t              controller = 0;
    };
    std::vector<MenuItem> menu_items_;

    // ── Pile browser overlay (Deck / Extra / GY / Banish viewer) ─────────────
    // Right-clicking a pile opens a scrollable overlay showing its contents (the
    // same overlay a card script uses when it asks you to pick a card from a
    // location, e.g. a Deck search). When browse_active_ is true the duel input
    // is suspended and the overlay handles clicks.
    bool browse_active_ = false;        // overlay currently shown?
    int  browse_player_ = 0;            // whose pile (0 = you, 1 = opponent)
    int  browse_loc_    = 0;            // ELOC_* of the pile being viewed
    const char* browse_title_ = "";     // header label
    // Card-selection mode: when a script asks you to pick from a location, the
    // overlay doubles as the picker. browse_select_ = true enables clicking
    // cards to choose them; the chosen hand-sequence/index list is sent back.
    bool browse_select_ = false;        // overlay is a selection prompt?
    bool browse_extra_summon_ = false;  // overlay is the Extra-Deck summon picker
    // Overlay is an "activate an ignition effect from this pile" picker (opened by
    // clicking a GY/Banished/etc. pile that glows because a card sitting in it has
    // an activatable effect). Cards that match one of the current idle Activate
    // options glow gold in the viewer; clicking one sends that exact option.
    bool browse_activate_ = false;
    // Same picker, but for a CHAIN window (AwaitingChain) instead of an idle
    // ignition: the pile holds one or more chainable effects (e.g. two "used as
    // material" triggers landing in the GY at once). Reuses browse_activate_sel_
    // for the selected card and the "Use Effect" button, but dispatches through
    // ActivateChainByIndex so you pick which effect to chain — and, because the
    // core re-opens the window for the rest, in which order.
    bool browse_chain_ = false;
    // Which card in the pile (by index) is currently SELECTED for activation while
    // browse_activate_ is true. -1 = none selected yet. Clicking a glowing card only
    // selects it; the "Use Effect" button under it is the actual confirm, so a stray
    // click never fires an effect by accident.
    int browse_activate_sel_ = -1;
    // Has this browser ever actually drawn a card row? Set the first frame the
    // (filtered) list is non-empty and cleared only by OpenPileBrowser.
    //
    // It's the difference between "this pile is empty" and "this pile JUST went
    // empty". Opening a genuinely empty Graveyard should say so and wait for OK;
    // a Graveyard whose last card you just banished with its own ignition effect
    // should take the window with it instead of flashing the empty message while
    // the cut-in plays. Same state, opposite correct behaviour, and this flag is
    // the only thing that tells them apart.
    bool browse_had_rows_ = false;
    // browse_chain_'s multi-trigger flow: the core can only ever answer ONE chain
    // decision at a time (it re-offers whatever's left after each pick), so under
    // the hood each click still dispatches immediately — but the picker window
    // stays open across the whole sequence so every remaining option can be picked
    // the same way. Each committed card's green "N" badge is read LIVE from
    // engine::ChainLinks() (the core's own link numbering) rather than a locally
    // counted order, so it's correct even when other effects elsewhere already
    // hold earlier link numbers — no local bookkeeping needed.

    // ── Plain (read-only) pile preview ───────────────────────────────────────
    // Separate from the action-browser state above: double-click ALWAYS opens
    // this, whether or not the action browser (Special Summon / Use Effect
    // picker) is currently open on the same pile — the two are independent
    // windows so both can be up at once.
    bool pv_active_ = false;
    int  pv_player_ = 0;
    int  pv_loc_    = 0;
    const char* pv_title_ = "";
    // Cached screen rect of the left card-previewer panel (set each frame by
    // RenderInfoPanel). The previewer draws its card art/plaque with raw draw-list
    // calls rather than its own dedicated window, so board clicks need an explicit
    // check against this rect to avoid acting on a zone/pile through it.
    float info_panel_x_ = 0, info_panel_y_ = 0, info_panel_w_ = 0, info_panel_h_ = 0;
    bool PointerInInfoPanel() const;
    // Explicit card list to browse (used for Xyz materials, which aren't a normal
    // pile location). When non-empty, the browser shows these instead of a pile.
    std::vector<uint32_t> browse_explicit_;
    // Serial of the SELECT_CARD prompt the browser is currently built for; when
    // engine::CardSelectSerial() differs, a new prompt opened and the browser is
    // rebuilt for the new location/candidates.
    int cardsel_serial_seen_ = -1;
    // True while the grouped multi-location selection window is showing.
    bool select_grouped_ = false;

    // ── Animated life points ─────────────────────────────────────────────────
    // The bar fill shows disp_lp_, which eases toward the real life total so the
    // bar visibly drains/refills when a player takes damage or recovers.
    float disp_lp_[2]  = { 8000.0f, 8000.0f };
    int   start_lp_     = 8000;          // full-bar reference (starting LP)
    bool  lp_init_      = false;         // snap to real LP on first frame
    int   prev_real_lp_[2] = { -1, -1 }; // detect LP drops → spawn damage floats

    // Floating "-NNNN" damage numbers above an LP bar.
    // A floating "-NNNN" damage number. It drifts from its spawn (under the bar
    // that took the hit) toward a screen CORNER: top-RIGHT when the opponent was
    // damaged, top-LEFT when you were — so the direction itself tells you who took
    // it, before you've read the number. tx/ty are that corner target.
    // `fly`: damage, which starts at the card (or the side of the field) that was
    // hit and flies to the life bar at (tx,ty). Otherwise it rises where it is.
    struct LpFloat { float x, y, tx, ty, t, dur; int amount; ImU32 col;
                     bool fly = false; bool hit = false; int seat = 0;
                     float glow = 0.0f; };       // a gain: how strongly the edge lights up as it arrives
    std::vector<LpFloat> lp_floats_;

    // ── Hit splat (damage impact sheet) ──────────────────────────────────────
    // The red burst that marks a hit. It replaced a procedural ring-and-spokes
    // flare that was drawn straight from the swing clock at the strike point;
    // that one still had no state because it could be derived from the swing
    // every frame. This pool exists for the OTHER trigger — an LP total simply
    // dropping (burn, a direct attack, a cost) — which has no clock of its own,
    // so the splat has to carry its own. `r` is the splat's half-size in pixels
    // and `seed` decorrelates the garnish particles between simultaneous hits.
    struct HitSplat { float cx, cy, r, t; uint32_t seed; };
    std::vector<HitSplat> hit_splats_;

    // ── Card crack (battle destruction) ──────────────────────────────────────
    // A monster that loses a battle doesn't just vanish from its zone: a ghost of
    // it stays behind for a moment, greys out, and the card-crack sheet shatters
    // across it before the card flies to the graveyard. The engine's MSG_MOVE
    // reason (REASON_DESTROY | REASON_BATTLE) is what singles these out; the
    // graveyard fly-in is held back by exactly `dur` (a negative MoveAnim::t, the
    // same delay idiom the Xyz-material lead uses) so the card leaves the board
    // only once it has finished breaking.
    //
    // The quad is captured at spawn rather than looked up at draw time because by
    // then the zone is already empty — there is nothing left to ask. `defense`
    // and `flip180` mirror how the card was actually sitting so the ghost matches
    // the card that was there a frame ago.
    struct CardCrack {
        uint32_t code;            // passcode, for the ghost's art
        float    cx, cy, w, h;    // where it sat, in screen pixels
        float    t;               // elapsed; retired at kCardCrackDur
        bool     defense;         // it was lying sideways
        bool     face_up;         // false → the ghost shows the card back
        bool     flip180;         // opponent-owned → art faces away
        float    tx = 0.0f, ty = 0.0f;   // the pile its pieces are drawn to
        uint32_t key = 0;                // the zone it stood in, (controller << 16) | (location << 8) | sequence
        int      pair = 0;               // it broke on another that breaks too: 1 the attacker, 2 its target
        float    ux = 0.0f, uy = 0.0f;   // ...and is thrown back this way
        ImVec2   at[4] = {};             // where the attacker was as they met
    };
    std::vector<CardCrack> card_cracks_;
    struct TokenSeen { uint32_t code = 0; bool defense = false; int frame = -10; };
    TokenSeen token_seen_[2][7];         // the Tokens on the field, to see one off when it leaves
    // Queued once per duel: both FX sheets are large enough that a synchronous
    // decode at the first hit would drop a frame, so they stream in on a worker.
    bool fx_sheets_preloaded_ = false;

    // ── Battle log ───────────────────────────────────────────────────────────
    // A scrolling record of duel events (draws, summons, sets, sends, banishes,
    // phase changes, effect activations). Fed by a per-frame diff of the duel
    // state, independent of the animation system so it can't perturb it. `kind`
    // selects the type badge (0=none 1=mon 2=spl 3=trp); `actor` selects the
    // diamond (0=system 1=you 2=opponent) so you can tell who — or the game
    // itself — did something. `code` (when nonzero) makes the row CLICKABLE:
    // clicking shows that card in the previewer; `desc` (when nonzero — effect
    // activations) additionally pins that exact effect's text highlight there.
    struct LogEntry {
        // Retain the static text layout while hover, tint and slide animate.
        float wrap_width = 0, font_size = 0, text_height = 0;
        const void* layout_font = nullptr;
        std::string text; int kind; int actor; float t;
        uint32_t code = 0;    // card the row refers to (0 = not clickable)
        uint64_t desc = 0;    // effect string id (aux.Stringid), 0 = none
        // ── A Set whose identity may yet become public ────────────────────────
        // A face-down Set is written as "Set a card", because at the moment the
        // card lands nobody is entitled to know what it is. That can change one
        // message later: a script that Sets from the Deck and then calls
        // Duel.ConfirmCards makes the card public knowledge while it stays Set,
        // and from then on the row SHOULD name it.
        //
        // So the row remembers the zone it is talking about and the real passcode,
        // and UpdateBattleLog re-asks each frame until the answer is yes. Once it
        // is, the row is rewritten, made clickable, and set_code is zeroed — the
        // promotion is a LATCH. What you were legitimately shown stays shown, even
        // if the card is later shuffled or leaves the field.
        //
        // set_code is also zeroed if the zone stops holding this passcode before
        // it ever became public: the card left, or a Set-card shuffle moved things
        // around, and in both cases the row can never honestly be resolved.
        uint32_t set_code = 0;   // 0 = nothing pending for this row
        uint8_t  set_con  = 0;
        uint8_t  set_loc  = 0;
        uint32_t set_seq  = 0;
        uint32_t move_uid = 0;   // a card put in a hand unseen, that may yet be shown (MoveRecord::uid)
        uint32_t tag      = 0;   // the very copy it is about (CardInst::log_tag), 0 = none
        bool     hidden   = false;   // that copy went down unseen: its picture is a card back
        float    lit      = 0.0f;    // eased: the line itself is pointed at or picked
    };
    std::vector<LogEntry> duel_log_;
    // Pointing at a line lights its card on the board; clicking keeps it lit a while.
    struct LogLit { uint32_t tag; float k; };
    std::vector<LogLit> log_lit_;            // fading in and out
    uint32_t log_hover_tag_ = 0, log_pin_tag_ = 0;
    float    log_pin_t_     = -9.0f;         // when it was clicked
    float LogLitFor(uint32_t tag) const { for (const LogLit& l : log_lit_) if (l.tag == tag) return l.k; return 0.0f; }
    void  UpdateLogLights(float dt);
    uint32_t log_move_uid_ = 0;   // the last move the log has read
    size_t log_seen_count_ = 0;   // last-rendered entry count (for auto-scroll)
    int    log_tab_ = 0;          // 0 = Battle Log, 1 = Console (engine/script output)
    // Right-click on the BATTLE LOG title: a small menu to show pictures or text. A
    // right-click also passes a chain, confirms a selection and answers No, wherever it
    // lands, so the clicks this menu uses are kept from all of those.
    bool   log_menu_open_ = false;               // drawn last frame
    ImVec4 log_title_     = ImVec4(0, 0, 0, 0);  // the title's box, last frame
    bool   log_ate_rmb_   = false;               // held until the button comes up
    // ── Sidebar plaque folding ───────────────────────────────────────────────
    // Each of the two lower sidebar plaques wears a disclosure arrow and folds
    // down to just its title row. These are the only state behind that, and they
    // are deliberately NOT persisted: a folded panel is a "give me the board for
    // a moment" gesture, not a preference, and a log that came back folded next
    // duel would read as the log having broken.
    //
    // The log's fold drives LAYOUT, not just its own drawing: Player Restrictions
    // is positioned off the log's actual height, so folding the log lifts the
    // restrictions plaque up under it and unfolding pushes it back down.
    bool   log_open_      = true;   // BATTLE LOG / CONSOLE plaque
    bool   restrict_open_ = true;   // PLAYER RESTRICTIONS plaque
    size_t console_seen_ = 0;     // last-rendered console line count (for auto-scroll)
    // Highest chain link already given its own "Effect: X" log row (resets when
    // the chain empties, since the next chain numbers from 1 again).
    uint32_t log_top_uid_ = 0;
    void PushLog(const std::string& text, int kind, int actor,
                 uint32_t code = 0, uint64_t desc = 0, const duel::CardInst* inst = nullptr);
    void UpdateBattleLog();          // diff state → append entries
    void RenderBattleLog(float x, float y, float w, float h);
    // The two EdoPro-style chain-auto toggles (Chain OFF / Always pause), drawn
    // SIDE BY SIDE in the top control strip — same row as the sidebar's icon
    // buttons, starting just right of Shuffle and ending flush with the battle
    // log's right edge. `h` is that strip's height, so the pair lines up with the
    // icon buttons exactly. Returns the bottom Y of the row.
    float RenderChainToggles(float x, float y, float w, float h);
    // ── Player Restrictions ──────────────────────────────────────────────────
    // A second battle-log-style plaque, below the log, listing the ongoing
    // effects each PLAYER is under — the client hints a script registers with
    // aux.RegisterClientHint(c, nil, tp, ...). Split in half: your restrictions
    // on top, the opponent's beneath. Each half scrolls on its own wheel, and a
    // row's leading card name is clickable, opening that card in the previewer
    // the same way a battle-log row does.
    void RenderPlayerRestrictions(float x, float y, float w, float h);

    // ── The restriction reader ───────────────────────────────────────────────
    //
    // The plaque's rows are deliberately small — reference text you scan, several
    // entries a side, in a column S(172) wide. That is the right size for "what
    // am I under" and the wrong size for "what does this one actually SAY", so
    // clicking a row's BODY blows it up over the life bars, at a size meant to be
    // read once and dismissed.
    //
    // The NAME keeps what it always did (opens the card in the previewer and
    // pins its effect line). Two different questions, two different targets, and
    // the body had no click of its own before this.
    //
    // Drawn late, over the top strip, at partial opacity so the bars and the turn
    // crest stay legible underneath — the reader is a note held up in front of
    // the board, not a screen that replaces it.
    bool        restrict_note_open_ = false;
    std::string restrict_note_name_;
    std::string restrict_note_body_;
    // Centred on this x span (the life-bar strip's), filled in where the bars are
    // laid out and read one call later when the note is drawn.
    float       restrict_note_x_ = 0.0f, restrict_note_w_ = 0.0f;
    float       restrict_note_y_ = 0.0f;
    void RenderRestrictionNote();

    // The turn clock: advance it (host) or apply what the host said (guest), and
    // draw it. One call, because the countdown and the bar are the same thing and
    // splitting them would be two places that have to agree about whose clock is
    // running. Placed in the strip between the chain toggles and the LP bars.
    void RenderTurnClock(ImDrawList* dl, float x0, float x1, float y, float h);
    // (chain_toggles_bottom_ lived here — "so anything that wants to sit beneath
    // the log column can find the free space". Nothing ever wanted to: it was
    // written every frame and read by nothing. Round 223.)
    void ResetBattleLog();           // clear entries + diff trackers on (re)start
    // Snapshot of last-seen state for the log diff.
    uint32_t log_mon_[2][7] = {{0}};
    uint32_t log_spl_[2][5] = {{0}};
    uint32_t log_field_[2]  = {0};
    int  log_hand_n_[2]  = {-1,-1};
    int  log_gy_n_[2]    = {-1,-1};
    int  log_ban_n_[2]   = {-1,-1};
    int  log_shown_phase_ = -1;
    bool log_primed_     = false;
    uint64_t log_epoch_  = 0;   // last duel epoch the log was synced to
    // Last duel epoch the RENDER/animation state was synced to. A restart bumps the
    // engine epoch; when we notice the change we snap every animation tracker to the
    // fresh board so the reset is INSTANT (no cards flying from the old duel).
    uint64_t render_epoch_ = 0;
    void SnapToCurrentDuel();   // resync all fly-in/animation trackers, no animation

    // ── Phase display latch ──────────────────────────────────────────────────
    // The core blows through DRAW/STANDBY in the same instant it reaches MAIN1,
    // so the raw phase value is almost never seen on those phases. We keep a
    // small queue of phases the engine has passed through and show each for a
    // brief minimum time so the player can actually read DRAW → STANDBY → MAIN1.
    std::vector<int> phase_queue_;       // phases waiting to be shown, in order
    int   shown_phase_   = 0;            // the phase currently on the plate
    int   last_eng_phase_ = -1;         // last engine phase we enqueued
    float phase_timer_   = 0.0f;        // time the current phase has been shown

    void RenderField(App& app, float x, float y, float w, float h);
    // Draw the cursor-anchored metadata panel for a face-up card (field or hand).
    // loc8 = the card's LOCATION_* byte (0x04 monster, 0x08 S/T, 0x02 hand …) so the
    // panel can tell a Pendulum scale (in the S/T zone) from a monster on the field.
    void DrawHoverMeta(const duel::CardInst& c, uint8_t loc8);
    void RenderInfoPanel(float x, float y, float w, float h);
    // Bottom-right "SYS" menu. NO LONGER CALLED — its actions were placeholders, so
    // it was removed from both test and live duels (see the commented-out call in
    // ScreenDuel::Render). Kept compiled so the code is one edit away if wanted.
    void RenderSystemMenu(App& app, float sw, float sh);
    // Stage 2 "Summon to Field": the combined all-zones monster picker, and the
    // placement-mode hint/handling (click an empty monster zone to summon there).
    struct SysSummonCand { uint8_t con; uint16_t loc; uint16_t seq; uint32_t code; };
    void RenderSysSummonBrowser(App& app, float sw, float sh);
    void BuildSysSummonList(std::vector<SysSummonCand>& out);
    void RenderSidebar(App& app, float x, float y, float w, float h);

    // ── System (test-duel cheat) menu ────────────────────────────────────────
    // A lower-right button that opens an upward-expanding panel of test actions
    // (spawn cards/effects on demand). Effects are wired later; for now the
    // button toggles and the action rows are clickable.

    // ── Card-activation pop-up ("show card", EdoPro-style) ───────────────────
    // When a new chain link forms (a card effect activates), the activating
    // card's art pops up at the mat centre with a flash, holds, then fades out.
    uint32_t announce_code_     = 0;
    float    announce_t_        = -1.0f;   // <0 = inactive; else seconds since trigger
    uint32_t announce_top_uid_  = 0;       // the newest activation already announced (ChainLink::uid)
    void RenderActivationPopup(ImDrawList* dl);

    // In-place activation glow (EdoPro is_highlighting): a brief cyan glowing
    // outline on the field card whose effect just activated, during the SFX.
    uint8_t  hl_controller_ = 0;
    uint8_t  hl_location_   = 0;
    uint32_t hl_sequence_   = 0;
    float    hl_t_          = -1.0f;        // <0 = inactive
    void DrawCardActivationGlow(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float t);

    // Become-target blink (EdoPro): the field cards an effect just targeted fade
    // out/in 3× with a cyan glow. Snapshotted from the engine on the trigger bump.
    uint32_t target_seen_id_ = 0;
    std::vector<engine::TargetRef> target_cards_;
    float    target_t_ = -1.0f;             // <0 = inactive; else seconds since trigger

    // Negated-card visuals: track per-zone negation so we can (a) shake + spark
    // the instant a card BECOMES negated, and (b) grey it + stamp the symbol for
    // as long as it stays negated. Keyed by zone: (controller<<16)|(loc<<8)|seq.
    std::unordered_map<uint32_t, char>  neg_prev_;   // last-seen negated per zone
    // Last-seen Xyz material (overlay) list per host zone, keyed the same way as
    // neg_prev_ (controller<<16 | location<<8 | sequence). Compared each frame so
    // a newly-attached material can fly in from wherever it actually came from,
    // instead of just appearing under the host.
    std::unordered_map<uint32_t, std::vector<uint32_t>> overlay_prev_;
    // Kaidan custom: per-zone snapshot of the Astralay pile, so newly-scooped or
    // freshly-rotated Astral materials fly in (parallel to overlay_prev_).
    std::unordered_map<uint32_t, std::vector<uint32_t>> astralay_prev_;
    std::unordered_map<uint32_t, float> neg_shake_;  // shake end-time per zone
    std::unordered_map<uint32_t, float> neg_pulse_;  // transient negate-stamp end-time
                                                     // (activation-negate flash)

    // Upward "summon burst" particles spawned with the pop-up: small embers that
    // burst slightly upward and sweep colour white → off-white → yellow.
    struct SummonParticle { float x, y, vx, vy, life, maxlife, r; float tr, tg, tb; bool warm; };
    std::vector<SummonParticle> summon_particles_;
    void SpawnSummonBurst(ImU32 tint = 0);      // 0 = gold
    void SpawnSummonBurstAt(float cx, float cy, float cwid, float chh,
                            float tr, float tg, float tb, bool warm);
    void UpdateSummonParticles(ImDrawList* dl, float dt);

    // ── Summon bloom ─────────────────────────────────────────────────────────
    // When a monster is Normal/Special Summoned, bloom the SAME particle + glow
    // effect (as the effect-activation pop-up) on the ACTUAL summoned card in its
    // zone. Keyed to engine::SummonFlashId(); the bloom starts the moment the card
    // lands in its zone (no longer in fly-in), so the glow blooms on the visible
    // card rather than an empty cell.
    uint32_t summon_flash_seen_id_   = 0;      // last engine flash id consumed
    bool     summon_bloom_pending_   = false;  // a summon awaits its card landing
    float    summon_bloom_pending_t_ = 0.0f;   // age of the pending wait (safety)
    uint8_t  summon_bloom_con_ = 0;
    uint8_t  summon_bloom_loc_ = 0;
    uint32_t summon_bloom_seq_ = 0;
    uint8_t  summon_bloom_kind_ = 0;           // 0 normal,1 fusion,2 synchro,3 xyz,4 ritual,5 link
    float    summon_bloom_t_   = -1.0f;        // <0 = inactive; else seconds in
    void DrawSummonBloom(ImDrawList* dl, const ImVec2& mn, const ImVec2& mx, float t, uint8_t kind);

    // ── Ritual-summon cut-in ─────────────────────────────────────────────────
    // Plays the ritual sprite sheet (8×8, 64 frames) emerging from the mat centre
    // with alpha — not a window, just blended on the mat. Triggered when the
    // engine reports a Ritual monster was Special Summoned.
    uint32_t ritual_seen_id_ = 0;
    float    ritual_cutin_t_ = -1.0f;   // <0 = inactive; else seconds since trigger
    void RenderRitualCutin(ImDrawList* dl);
    uint32_t fusion_seen_id_ = 0;
    float    fusion_cutin_t_ = -1.0f;
    void RenderFusionCutin(ImDrawList* dl);
    uint32_t synchro_seen_id_ = 0;
    float    synchro_cutin_t_ = -1.0f;
    void RenderSynchroCutin(ImDrawList* dl);
    uint32_t link_seen_id_ = 0;
    float    link_cutin_t_ = -1.0f;
    void RenderLinkCutin(ImDrawList* dl);
    uint32_t xyz_seen_id_ = 0;
    float    xyz_cutin_t_ = -1.0f;
    void RenderXyzCutin(ImDrawList* dl);
    // A card's own cut-in (ui/signature_fx), as it is activated or Summoned.
    uint32_t own_seen_id_ = 0;
    int      own_which_ = 0;
    bool     own_rises_ = false;        // it comes up off the duel mat
    bool     own_cutin_on_ = false;
    float    own_cutin_t_ = 0.0f;       // below 0: the card is still seen to be activated
    float    own_wait_ = 0.0f;          // spent waiting for its picture
    void RenderOwnCutin(ImDrawList* dl);
    // One-shot flag: the live cut-ins have been warmed (shaders compiled) for
    // this duel. Reset on duel entry and when summon animations are switched
    // off, so they are warmed again when needed (a no-op once compiled).
    bool cutin_preloaded_ = false;
    bool want_astral_ = false, want_manifest_ = false;      // a card here can use that art (set with cutin_preloaded_)
    // Seconds since this duel's board first appeared, used to HOLD the heavy
    // preloads back off the entry frames. Duel entry is the single busiest moment
    // in the program — card art decoding, the field mats uploading, the engine
    // starting the core and loading Lua — and adding the cut-in warm-up and the
    // combat FX sheets to that same instant is what makes a weak machine stutter
    // on load. Nothing needs a cut-in until somebody
    // Special Summons, which cannot happen in the first second. Reset per duel
    // alongside cutin_preloaded_.
    float cutin_hold_t_ = 0.0f;
    // Card-reveal strip (CONFIRM_DECKTOP / CONFIRM_EXTRATOP / CONFIRM_CARDS): a
    // timed centred row of the revealed cards + a caption. Serial-driven like the
    // ritual cut-in above.
    uint32_t reveal_seen_id_ = 0;
    float    reveal_t_ = -1.0f;          // <0 = inactive; else seconds shown
    std::vector<uint32_t> reveal_codes_;
    std::string reveal_title_;
    void RenderCardReveal(ImDrawList* dl);
    // Confirm-reveal flip: a face-down field card that was just made public flips
    // face-up, holds a beat, then sets back down. Keyed to engine::ConfirmRevealSerial();
    // each active flip tracks its zone, code, and elapsed time. ConfirmFlipAt() reports
    // whether a given board cell is mid-flip (and the code + horizontal squash to draw).
    uint32_t confirm_seen_id_ = 0;
    struct ConfirmFlipFx { uint8_t con; uint8_t loc; uint32_t seq; uint32_t code; float t; };
    std::vector<ConfirmFlipFx> confirm_flips_;
    bool ConfirmFlipAt(uint8_t con, uint8_t loc, uint32_t seq,
                       uint32_t& out_code, float& out_turn, float& out_air) const;
    // Big EdoPro-style phase announcement: the phase name slides in from the left,
    // holds centred, then slides off to the right (fading in/out). Driven off the
    // latched shown_phase_ so it fires once per phase change.
    int      phase_slide_shown_ = 0;    // last shown_phase_ we launched a slide for
    int      phase_slide_code_  = 0;    // phase currently animating
    float    phase_slide_t_     = -1.0f;// <0 = inactive; else seconds since launch
    void RenderPhaseSlide(ImDrawList* dl);
    // The mat ARTWORK rect (aspect-fitted inside the field panel). Its centre is the
    // red diamond — used to anchor the ritual circle. Set each frame in RenderField.
    float matart_x_ = 0, matart_y_ = 0, matart_w_ = 0, matart_h_ = 0;
    // The centre of the board as drawn (the BP slot's middle, through the 3D
    // homography in the 3D view). The summon cut-ins are anchored on it.
    float board_cx_ = 0, board_cy_ = 0;
    // The mat's left and right edges on the board centre's row, as drawn: how
    // far a cut-in may spread before it leaves the mat.
    float board_l_ = 0, board_r_ = 0;
    // Vertical span of the mat-art region (between the two hand strips); used to gate
    // the hold-to-pause to the black margins around the mat.
    float board_top_ = 0, board_bot_ = 0;

    // ── Animated chain rings ─────────────────────────────────────────────────
    // One per active chain link: quick fade-IN when the link forms, fade-OUT
    // when it leaves the chain (resolves). Positions are refreshed each frame
    // from the card the link sits on; rings persist (fading) after the link is
    // gone so the resolve reads as a fade rather than a snap.
    // `key` identifies the physical slot the ring is anchored to (a field cell,
    // or a whole pile — GY/Banishment collapse every card to one stack). Several
    // links sharing a slot (most often two+ pile triggers chaining at once) fan
    // out a few pixels right+up per extra link instead of drawing on top of each
    // other; see the fan-out offset applied where each ring is registered.
    // `code` used to live here and was never read by anything — the draw pass
    // works entirely off cx/cy/r/linkno/fade/seen, and `key` (the slot a ring
    // belongs to) is what the multi-link fan counts against. A field that looks
    // like it carries identity but does not is worse than no field. Round 255.
    struct ChainRingFx { float cx, cy, r; int linkno; float fade; bool seen; uint32_t key; };
    std::vector<ChainRingFx> chain_rings_;

    // Register (or refresh) the ring for one chain link at one slot.
    //
    // The field cells and the piles had grown two copies of this — same fan count,
    // same find-by-linkno, same update-or-push — differing only in how they work
    // out their anchor. They had already drifted (the pile copy recomputed its
    // anchor inside the per-link loop), which is the usual fee for keeping two.
    // Callers now supply the slot `key`, the link number and the UNFANNED anchor;
    // this owns the rest.
    void RegisterChainRing(uint32_t key, int linkno, float cx0, float cy0, float r);
};

// ── LAN pump for frames that are never rendered ──────────────────────────────
// The whole networked-duel pump — socket read, relayed-line drain, chain pacing,
// engine::Process() — lives inside ScreenDuel::Render(). That is fine while the
// window is on screen, and a trap when it isn't: a MINIMIZED window skips the
// entire frame (App::Run's render_ok gate), so it stops reading the socket, stops
// feeding the peer's relayed answers into its core, and stops calling Process().
// A minimized HOST therefore leaves the guest's answer sitting unread in the
// kernel buffer forever — the guest clicks, its options clear, and the duel is
// simply over with no error anywhere. Called from the skipped-frame path so the
// link keeps moving with nobody looking at it.
void PumpLanWhileHidden(float dt);

} // namespace kaidan
