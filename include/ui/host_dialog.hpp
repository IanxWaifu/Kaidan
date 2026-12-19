#pragma once

#include <cstdint>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// host_dialog.hpp  —  the HOST GAME / CREATE ROOM form, once.
//
// LAN's "Host" popup and Multiplayer's "Create Room" popup are the same form:
// the same banlist, duel mode, best-of, time limit, three deck checks, starting
// LP / hand / draw, and the same name / password / port identity block. They
// differ in four small ways — the title, the section heading, the OK caption,
// and whether a SERVER REGION combo appears — and in what happens when OK is
// pressed, which is not this module's business at all.
//
// It lives here rather than being copied into the Multiplayer screen because a
// copy of a 200-line form is a copy that drifts. The first time a rule is added
// (and there will be rules: EdoPro's list is longer than this) one of the two
// copies gets it. Everything about the LOOK and the VALUES is here; everything
// about the CONSEQUENCE stays in the screen that opened it.
//
// Render() draws the popup and returns what the user did. It never hosts
// anything, never touches the network, and never navigates — the caller reads
// Accepted and does whatever "accepted" means for it: LAN starts hosting on the
// port, Multiplayer creates a room. That split is the whole point of the file.
// ─────────────────────────────────────────────────────────────────────────────

#include "imgui.h"

namespace kaidan::ui::host_dialog {

// Every value the form edits. One struct so a screen holds ONE member instead of
// thirteen, so it can be saved and restored in one place, and so adding a rule
// is a field here plus a row in the .cpp rather than an edit in two screens.
struct Options {
    int  forbidden_idx       = 0;
    int  duel_mode           = 0;      // 0 = Single, 1 = Double (tag)
    int  best_of             = 0;      // 0 = one,    1 = three
    int  time_limit          = 500;    // 100..999
    bool dont_shuffle        = false;
    bool dont_check_contents = false;
    bool dont_check_size     = false;
    int  starting_lp         = 8000;   // 1..99999 (8000 single / 16000 double)
    int  starting_hand       = 5;
    int  cards_per_draw      = 1;

    char name[32]     = "Player";
    char password[32] = "";
    char port[8]      = "7911";

    // Multiplayer only; ignored entirely when Config::show_region is false, so a
    // LAN host never has to think about a field that means nothing on a LAN.
    int  region_idx   = 0;             // index into Regions()
};

enum class Result { None, Accepted, Cancelled };

// What differs between the two callers, and nothing else. Anything that would
// need a fifth field here is a sign the two forms are diverging for real, at
// which point they should be two forms again — deliberately, not by accident.
struct Config {
    // MUST be unique per caller: ImGui popups are addressed by this string, and
    // two screens sharing one id share one popup state.
    const char* popup_id   = "##host_dlg";
    const char* title      = "HOST GAME";
    const char* name_label = "Host Name";
    const char* ok_label   = "OK  /  HOST";
    const char* ok_art     = "host/btn_host";   // nullptr => procedural plaque
    bool show_region       = false;
    bool show_port         = true;
    bool lock_port         = false;             // hosting has begun; cannot rebind

    // ── Stay on screen after OK ──────────────────────────────────────────────
    //
    // OK normally dismisses the form on the spot. That is wrong for a caller
    // whose OK starts a faded transition: the form vanished on the click frame
    // and the curtain does not begin to rise until the next one, so the page
    // underneath — the room browser, the LAN card — was uncovered, at full
    // brightness, for the whole 120 ms close-out. Aimer: "you briefly see the
    // server window again for a frame before the fade happens."
    //
    // With this set, OK reports Accepted and LEAVES THE FORM UP. The caller
    // takes it down by clearing its own `open` flag, which it does from inside
    // the transition's action — that runs behind an already-opaque curtain, so
    // the form is never seen to leave. A caller that sets this MUST clear `open`
    // on every path out of its accept, including the ones that fail, or the
    // form has no way down.
    bool hold_on_accept    = false;

    // The form is committed and waiting on whatever OK set in motion. It still
    // draws exactly as it was — changing its look mid-fade would be the same
    // flinch this is here to remove — but its buttons stop answering, so a
    // second click during the wait cannot create a second room.
    bool busy              = false;

    // ── Anchor the dialog to the panel behind it ─────────────────────────────
    //
    // Screen coordinates, UNSCALED — the caller's card rect as it was actually
    // placed, not something to run S() over. Given a height above 1, the dialog
    // takes exactly that height at exactly that y, so its gold rim sits border
    // to border with the card underneath and the two read as layers of one
    // thing rather than as two panels that happen to be near each other.
    //
    // The content is then fitted DOWN into that height by the dialog's own
    // solver, which is the only direction it goes: it never stretches to fill.
    // Leave `anchor_h` at 0 and the dialog centres on the screen as before.
    float anchor_y = 0.0f;
    float anchor_h = 0.0f;
};

// ── Where the dialog goes ────────────────────────────────────────────────────
//
// A centred column under the chrome bar: at most S(920) tall, S(22) clear of
// the edges. Call it at the game's BASE scale (it is written in S()), and pass
// the height of the chrome bar on the screen that is opening it.
//
// ONE definition, because THREE things have to agree about this rectangle and
// two of them are on different screens: the LAN card, the settings modal that
// lies over that card rim to rim, and Multiplayer's CREATE ROOM — which is
// opened from a screen whose own card is full-bleed and would otherwise put the
// identical dialog somewhere else entirely. Aimer's requirement is that the two
// dialogs are the same dialog in the same place; a constant copied into a second
// screen is a promise that holds until someone edits one of them.
struct Box { float y = 0.0f, h = 0.0f; };
Box DialogBox(float sh, float chrome_h);

// ── The player's nickname, once ──────────────────────────────────────────────
//
// One name, shared by every screen that asks for one and remembered between
// sessions. It used to live only in lan.cfg, read only by the LAN screen — so a
// player who set "Aimer" for LAN opened Multiplayer and was greeted as "Player",
// because the Multiplayer screen had its own Options struct and nothing ever
// told it what the player was called.
//
// It lives HERE, next to the Options::name field it fills, rather than in either
// screen: a nickname belongs to the player, not to the screen that happened to
// ask for it first.
//
// SavedNickname() returns "" when nothing has ever been set. Reading it is
// cheap after the first call (cached).
const char* SavedNickname();
void        SaveNickname(const char* name);

// ── The Kaidan server, once ──────────────────────────────────────────────────
//
// "host:port", or just "host" for the default port. Stored beside the nickname
// for the same reason: it belongs to the player's setup, not to whichever screen
// asked first, and Multiplayer is not the only thing that will ever want it.
//
// A HOSTNAME is preferable to an IP and the field accepts either. An IP baked
// into a build stops working the day the server moves, and every player then
// needs a new build to play again.
const char*  ServerAddress();            // configs/relay.cfg's address by default
void         SaveServerAddress(const char* addr);
// Split for the transport. Returns the default port when the string carries none.
void         ServerHostPort(std::string& host_out, uint16_t& port_out);
constexpr uint16_t kDefaultServerPort = 7930;

// The regions the SERVER REGION combo offers. Exposed so the Multiplayer room
// table and this dialog cannot end up with two different lists of the same
// thing — the browser's filter reads these too.
const char* const* Regions();
int                RegionCount();
const char*        RegionName(int idx);        // clamped; never null

// Draws the popup and reports what the user did.
//
// `open` is the form's VISIBILITY, owned by the caller: set it true to put the
// form up, and it stays true for as long as the form is on screen. A bool rather
// than a call, because ImGui::OpenPopup has to be issued from inside the same
// window stack the popup is defined in, which is here and not at the button that
// wants it open.
//
// It is written back as well as read. A form that closed itself — Cancel, the X,
// Escape, or OK without Config::hold_on_accept — leaves it false without the
// caller having to notice, and clearing it takes a form down that is being held
// open. ImGui's popup stack is the single authority; this only mirrors it.
//
// `fit` is the caller's persistent fit factor for this dialog (see the LAN
// screen's fit_dlg_): the form shrinks its own metrics on a window too short for
// it rather than growing a scrollbar.
Result Render(const Config& cfg, Options& o, float sw, float sh,
              float& fit, bool& open);

} // namespace kaidan::ui::host_dialog
