#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// duel_engine.hpp — host integration for the EdoPro / Project Ignis rules core
// (ygopro-core, via the modern OCGAPI in ocgapi.h).
//
// This wrapper owns one OCG duel handle, supplies the host callbacks the core
// needs (card data + script reading), and runs the message loop that drives the
// game. The Kaidan UI talks to THIS, not to the core directly.
//
// Build requirement: ygopro-core must be cloned to third_party/ygopro-core and
// linked (see CMakeLists.txt). The card scripts (ygopro-scripts: constant.lua,
// utility.lua, c<passcode>.lua, ...) must live under Expansions/scripts/ so the
// scriptReader can find them.
// ─────────────────────────────────────────────────────────────────────────────
#include <cstdint>
#include "boards.hpp"
#include "ui/signature_fx.hpp"
#include <string>
#include <vector>
#include <deque>
#include <functional>

namespace kaidan::engine {

// Whether the core was found and linked at build time. When false, the duel
// screen falls back to the existing static hand-test board.
bool CoreAvailable();

// ── LAN guest placeholder ─────────────────────────────────────────────────────
// Set on the GUEST side when the host signals a real duel has started. The guest
// never runs its own OCG core (only the host does) and there is no live message
// relay between machines yet, so the guest has no actual duel state to render.
// Rather than drop them into an empty/uninitialized board, the duel screen shows
// an explicit "not synced yet" placeholder while this is true.
void SetLanGuestPlaceholder(bool waiting);
bool LanGuestPlaceholder();

// ── LAN networking: real 2-machine duels ──────────────────────────────────────
// Solo=0 (Test Duel / offline), Host=1 (runs the real core, relays messages
// out), Guest=2 (renders entirely from relayed messages, sends responses back).
void SetNetRole(int role);
int  GetNetRole();
// Spectating: this client follows a real duel as a guest mirror but owns no
// seat. Every prompt is someone else's (nothing armed, nothing sent). Cleared by
// every duel start; set by the spectator's start path right after StartGuestDuel.
void SetSpectator(bool on);
// The card-script locations are walked again on the next lookup (a card
// repository was turned on or off).
void ForceScriptIndexRebuild();
bool IsSpectator();
// Which seat (0/1) this client's local UI answers for — 0 on Solo/Host, 1 on
// Guest. Every "is this my prompt" gate in the engine checks this instead of a
// hardcoded 0, so the guest can answer ITS OWN prompts once relayed.
int  LocalSeat();

// ── Which core seat the HOST holds (0 or 1) ──────────────────────────────────
// ygopro-core always gives turn 1 to core player 0 — field::infos.turn_player is
// 0 at creation and no option moves it. "Who goes first" is therefore not a duel
// setting at all: it IS this mapping. The lobby's rock-paper-scissors decides a
// winner, the winner picks first or second, and the host seats the two sides
// accordingly before StartDuel — loading the going-first side's deck into core
// slot 0 and telling every client which seat it now holds.
//
// Default 0, which is what every duel did before: host first, always.
// Non-tag only; a tag duel carries the same decision through SetTagSeat, whose
// `team` is the CORE team.
void SetHostSeat(int seat);
int  HostSeat();
// ── Tag (2v2) seat identity ───────────────────────────────────────────────────
// SetTagSeat marks this client's identity in a tag duel: team (0/1) and duelist
// (0/1) within that team. IsTagDuel() reports whether tag mode is active. The
// engine uses these to route each team prompt to the team's currently active
// sub-player over the relay.
void SetTagSeat(int team, int duelist);
bool IsTagDuel();
int  TagTeam();
int  TagDuelist();
int  TagActive(int team);
// Wire up how relayed bytes actually get sent (screen_lan.cpp supplies these,
// so this file doesn't need to depend on net/lan.hpp). Each callback receives a
// hex-encoded line ready to send as-is over the existing LAN text transport.
void SetNetSendCallbacks(std::function<void(const std::string&)> send_message,
                         std::function<void(const std::string&)> send_response);
// Feed one hex-encoded relayed line in: a duel MESSAGE (is_response=false, host
// → guest) or a player RESPONSE (is_response=true, guest → host). Called once
// per line received over the LAN link while a real duel is in progress.
void FeedRelayedLine(const std::string& hex, bool is_response);

// Host->guest live field-state (ATK/DEF/position/negation) sync. The host reads
// this from its core via queries and relays it; the guest has no core to query,
// so without this it never sees stat changes. SetNetStateCallback wires the host's
// "Q ..." broadcast; ApplyFieldStateLine applies a received line on the guest.
void SetNetStateCallback(std::function<void(const std::string&)> send_state);
void ApplyFieldStateLine(const std::string& line);

// HOST: one location's raw OCG_DuelQueryLocation buffer (u32 size, then one
// record per slot) — the payload of an EdoPro MSG_UPDATE_DATA. Used by the bot
// bridge to keep WindBot's view of the board current. False on a guest or with
// no core running.
bool QueryLocationRaw(int con, uint32_t loc, uint32_t flags, std::vector<uint8_t>& out);

// A human-readable version string from the core (or "unavailable").
std::string CoreVersion();

// Options for starting a duel/hand-test through the real core.
struct StartOptions {
    std::vector<uint32_t> main_deck;   // player 0 main deck (card ids)
    std::vector<uint32_t> extra_deck;  // player 0 extra deck
    std::vector<uint32_t> opp_main;    // player 1 main (mirror in hand-test)
    std::vector<uint32_t> opp_extra;
    int  starting_hand = 5;
    int  start_lp      = 8000;
    bool no_shuffle    = false;
    bool no_opponent   = false;
    uint32_t seed      = 0;            // 0 = random
    // True for a Test Duel (single local player, opponent auto-played/no driver).
    // False for a REAL duel (LAN, etc.) — both seats are real players, so the
    // engine's Test-Duel-only auto-pilot shortcuts (auto end phase, auto-decline
    // for player 1, and so on) are disabled and every prompt for either seat is
    // treated as a genuine awaited decision.
    bool is_test       = true;

    // ── Tag (2v2) fields ──────────────────────────────────────────────────────
    // When is_tag is true, this is a 4-player tag duel. Each team has two decks:
    //   Team 0 = {main_deck/extra_deck (duelist 0), tag0_main/tag0_extra (duelist 1)}
    //   Team 1 = {opp_main/opp_extra   (duelist 0), tag1_main/tag1_extra (duelist 1)}
    // The partner deck (duelist 1) is loaded into the core's extra_lists and swaps
    // in via MSG_TAG_SWAP.
    //
    // These lists are in CORE order, not lobby order: core team 0 takes turn 1,
    // so the lobby puts the going-first team's decks here (see SetHostSeat and
    // ScreenLAN::LaunchDuel). There was a `first_team` field here that said the
    // same thing a second time and that nothing ever read — removed in round 214
    // when the rock-paper-scissors it was reserved for actually landed.
    bool is_tag = false;
    std::vector<uint32_t> tag0_main, tag0_extra;   // Team 0, duelist 1 (slot 2)
    std::vector<uint32_t> tag1_main, tag1_extra;   // Team 1, duelist 1 (slot 4)

    // ── The turn clock ────────────────────────────────────────────────────────
    //
    // Seconds each player gets PER TURN, or 0 for no clock at all. The lobby's
    // "Time Limit" is the source (host_dialog::Options::time_limit, 100..999
    // seconds), and it has to travel with the duel rather than being read from
    // the lobby later: the duel screen has no route to the LAN screen's Options,
    // and a guest's copy arrives over the wire in the SET line.
    //
    // It rides in the OPTIONS, not in a setter, so a Test Duel gets no clock by
    // simply not asking for one. Every test-duel launch leaves this at 0 and
    // nothing has to remember to switch a clock off. Aimer: "test duel has no
    // timer".
    int turn_seconds = 0;
};

// Create + initialise a duel from a deck. Returns false if the core is
// unavailable or duel creation failed. On success the message loop has run up to
// the first point that needs player input (or idle).
bool StartDuel(const StartOptions& opts);

// LAN GUEST: seed a local mirror board from both decks (host's + your own),
// without creating a real rules core — only the host runs one. Call this once,
// right before switching to the duel screen, so the board is ready before any
// relayed messages start arriving. con=0 is always the host's deck, con=1 is
// always your own (matches LocalSeat() == 1 for a guest).
bool StartGuestDuel(const std::vector<uint32_t>& host_main,
                    const std::vector<uint32_t>& host_extra,
                    const std::vector<uint32_t>& my_main,
                    const std::vector<uint32_t>& my_extra,
                    int start_lp, int turn_seconds = 0);

// ── The turn clock's limit, for whoever is drawing it ────────────────────────
//
// Seconds per player per turn, 0 when the duel has no clock. Set by StartDuel /
// StartGuestDuel from their options and read by the duel screen, which owns the
// countdown itself — the engine has no frame to tick on and no business knowing
// what a second looks like. It lives here only because it is a property of THIS
// duel, and the duel is what the engine owns.
int TurnClockSeconds();

// Restart the most recently started duel from scratch, re-using the same options
// (same deck, hand size, and shuffle setting). Re-shuffles unless no_shuffle was
// set, deals a fresh opening hand. Returns false if no duel was started yet.
bool RestartDuel();

// True if a core duel is currently active (so the UI can route Restart/Draw to
// the engine instead of the static board).
bool DuelActive();
// Identity of the current duel; bumps on every (re)start. Used to reset per-duel
// UI state the instant the duel changes.
uint64_t DuelEpoch();

// ── Turn actions (MSG_SELECT_IDLECMD) ────────────────────────────────────────
// When the core asks the active player what to do in their Main Phase, we expose
// the legal actions here so the duel screen can present them as clickable
// options. The UI calls ChooseIdleAction() with the player's pick, which encodes
// the response and resumes the core.

enum class IdleKind { Summon, SpSummon, Reposition, MonsterSet, SpellSet, Activate };

// ── Zone FX ──────────────────────────────────────────────────────────────────
// Cosmetic zone animations, drawn live (no sprite sheets). Two ways in:
//
//  1. FROM THE CORE'S OWN STATE — the normal path, and the reason a ported card
//     needs no zone-FX code at all. UpdateZoneFX watches two things the core
//     already reports for every card in the game:
//       • the per-card negated flag (STATUS_DISABLED). When two or more cards are
//         negated in the same step (a column or area effect), their zones get a
//         lingering wash, and every column that took two or more of them gets a
//         lightning zap. A lone negation joins the wash only if its column is
//         already washed; a single targeted negation keeps just the card's stamp.
//       • the disabled-zone mask (MSG_FIELD_DISABLED). A zone switching off zaps
//         its column; the zone itself is drawn sealed for as long as it stays off.
//     Both clear themselves the moment the core says so — the source leaving the
//     field, its effect being negated, the duration running out — because the
//     core recomputes them; nothing here has to be told.
//
//  2. FROM A SCRIPT, optionally, for flavour the state can't express:
//       Duel.Hint(HINT_ZONE, player, ZoneFX(kind, zones))
//     (see the ZONEFX_* block in constant.lua). ZoneFX() tags the desc (bit 40),
//     so the stock HINT_ZONE that official scripts send to highlight a chosen
//     zone is no longer mistaken for ZONEFX_CLEAR.
enum class ZoneFXKind : int { Clear = 0, ColumnZap = 1, Negated = 2 };

struct ZoneFX {
    uint8_t     player = 0;      // whose zones
    uint16_t    mzone  = 0;      // bit N = monster zone seq N (0-4 MMZ, 5-6 EMZ)
                                 // (a ColumnZap with bit 5 / 6 runs on through that EMZ)
    uint16_t    szone  = 0;      // bit N = spell/trap zone seq N (0-4)
    ZoneFXKind  kind   = ZoneFXKind::Clear;
    float       t      = 0.0f;   // seconds since it started
    uint32_t    seed   = 0;      // varies the live lightning from one strike to the next
};

// Every scripted FX plus every state-driven zap currently running. ColumnZap
// entries retire themselves when their strike ends; scripted Negated ones linger
// until the script sends ZONEFX_CLEAR.
const std::vector<ZoneFX>& ZoneFXList();
// Advance the FX clocks, drop finished strikes, and turn this frame's negation /
// disabled-zone changes into zaps and washes. Call once per frame.
void UpdateZoneFX(float dt);
// Length of one column strike, in seconds.
float ColumnZapLength();
// Zones under a state-driven negation wash, per player: bits 0-6 MZONE (5-6 EMZ),
// bits 8-12 SZONE — the same per-player shape as a ZoneFX mask.
uint16_t AutoWashMask(int player);

struct IdleAction {
    IdleKind  kind;
    uint32_t  code;       // card passcode (for showing art / name)
    int       index;      // index within its category list (for the response)
    // Effect description (activate only) — the core's aux.Stringid(code,n) value,
    // which packs a card passcode into its own high bits (code = desc >> 20). A
    // uint32_t here silently truncated that passcode for any card whose passcode
    // made (passcode << 20) exceed 2^32 — i.e. almost every custom TCG card, since
    // passcodes are typically 8 digits — leaving strings::GetDesc() unable to
    // decode it correctly. Widened to match what the core actually sends (uint64_t
    // desc off the wire, see MSG_SELECT_IDLECMD parsing in duel_engine.cpp).
    uint64_t  desc = 0;
    bool      manifest = false;  // effect carried EFFECT_FLAG2_MANIFEST: label this
                                 // option "Activate" whatever the card's kind is.
                                 // Arrives on the spare top bit of the client-mode
                                 // byte (activate only).
    uint8_t   location = 0;  // ELOC_* where the card is (hand / mzone / szone / …)
    uint32_t  sequence = 0;  // zone/hand sequence of the card
    uint8_t   controller = 0; // who controls the card (0/1, absolute). Lets the UI
                              // tell YOUR field spell from an OPPONENT's BOTH_SIDE
                              // field spell you're allowed to activate.
};

// True while the core is waiting at a Main-Phase idle prompt for the local player.
bool AwaitingIdle();
// Which seat (0/1) the current idle prompt belongs to; -1 if none is pending.
int  IdlePromptSeat();
// True while the idle prompt is genuinely pending but for the OTHER seat in a
// real (non-Test) duel, with no local UI able to answer it yet (no live relay
// to a second screen). The duel screen shows "waiting for opponent" instead.
bool AwaitingOpponentIdle();

// The legal actions available right now (empty if not AwaitingIdle()).
const std::vector<IdleAction>& IdleActions();

// Find an ACTIVATE action for a card at a given board location+sequence (e.g. a
// monster in a monster zone with an ignition/trigger effect). Returns nullptr if
// none. ELOC_* location values: MZONE=0x04, SZONE=0x08, FZONE=0x100, GRAVE=0x10.
const IdleAction* ActivatableAt(uint32_t location, uint32_t sequence, uint8_t controller = 0xFF);
// Match an activatable effect by card passcode + location, ignoring sequence.
const IdleAction* ActivatableByCodeAt(uint32_t code, uint32_t location, uint8_t controller = 0xFF);
// An Xyz material's ignition effect, reachable through its host monster.
const IdleAction* ActivatableMaterialOn(uint32_t host_location, uint32_t host_sequence);

// Battle-position changes: the monster at this location/sequence (or passcode) may
// switch ATK↔DEF or flip-summon if non-null. Choosing it sends idle command 2.
const IdleAction* RepositionableAt(uint32_t location, uint32_t sequence);
const IdleAction* RepositionableByCodeAt(uint32_t code, uint32_t location);
// On-field Normal Summon (face-up Gemini re-summon): the summonable entry sits in
// LOCATION_MZONE, so the field UI looks it up by zone to add a "Summon" command.
const IdleAction* SummonableAt(uint32_t location, uint32_t sequence);
const IdleAction* SummonableByCodeAt(uint32_t code, uint32_t location);

// Field-anchored special summons (Pendulum Summon: the scale card appears as a
// special-summonable entry in the S/T zone). Choosing it sends idle command 1.
const IdleAction* SpSummonableAt(uint32_t location, uint32_t sequence);
const IdleAction* SpSummonableByCodeAt(uint32_t code, uint32_t location);

// ── Special summons from any pile (location-agnostic) ────────────────────────
// Glow / drive a picker for ANY pile that can special-summon right now. `location`
// is an ELOC_* byte (0x40 Extra, 0x01 Deck, 0x10 GY, 0x20 Banished, …).
bool SpSummonsAvailableFrom(uint8_t location);
std::vector<uint32_t> SpSummonCodesFrom(uint8_t location);
void SpSummonByCode(uint32_t code, uint8_t location);

// ── Extra Deck special summons (wrappers over the generic accessors) ─────────
// True if any Extra-Deck monster can be special summoned right now (glow cue).
bool ExtraDeckSummonsAvailable();
// Passcodes of Extra-Deck monsters summonable now (for the filtered viewer).
std::vector<uint32_t> ExtraDeckSummonCodes();
// Perform the Extra-Deck special summon for a given passcode.
void SpSummonExtraByCode(uint32_t code);

// Whether the player may move to Battle Phase / End Phase from here.
bool CanEnterBattle();
bool CanEnterEndPhase();
// Whether the core is offering a hand shuffle this idle (hand > 1, once-per-turn
// gated core-side).
bool CanShuffleHand();

// The player picks an action (by reference into IdleActions()). Encodes the
// response, sends it to the core, and processes until the next stop.
void ChooseIdleAction(const IdleAction& a);

// Pass to Battle Phase or End Phase from the idle prompt.
void ChooseBattlePhase();
void ChooseEndPhase();
// Shuffle the player's own hand via the core (idle command 8). Keeps sequences
// in sync — unlike a client-side reorder. No-op unless CanShuffleHand().
void ShuffleHandIdle();
// TEST-DUEL: draw a card via the core (idle command 9), so it's a real, fully
// registered, activatable card. Only meaningful at your own idle Main Phase.
void DrawCardIdle();
// TEST-DUEL: summon a card already in the duel (con/location/sequence) to the
// field as its card type's summon kind (idle command 10). position = POS_*,
// zone = allowed target-zone bitmask (0xff = any). Your idle Main Phase only.
void SummonToFieldIdle(uint8_t con, uint16_t location, uint16_t sequence,
                       uint8_t position, uint32_t zone);
// TEST-DUEL: same as above but identifies the card by CODE (passcode). The board's
// pile vectors are tracked by id, so their index drifts from the core's live
// sequence after draws/duplicates — this resolves the real sequence from the core,
// so the summon matches the card the picker showed. fallback_seq is used only if the
// core lookup fails.
void SummonToFieldIdleByCode(uint8_t con, uint16_t location, uint32_t code,
                             uint8_t position, uint32_t zone, uint16_t fallback_seq = 0);

// ── Battle actions (MSG_SELECT_BATTLECMD) ────────────────────────────────────
// Once you enter the Battle Phase, the core asks (each Battle Step) what to do:
// declare an attack with one of your monsters, activate an effect, go to Main
// Phase 2, or go to the End Phase. We expose the legal actions the same way as
// the Main-Phase idle prompt so the duel screen can present them.
//
// Response encoding (mirrors EdoPro / ygopro-core):
//   attack   → (index << 16) | 1   (index into the attackable list)
//   activate → (index << 16) | 0   (index into the activatable list)
//   to M2    → 2
//   to EP    → 3
// Declaring an attack only selects the ATTACKER; the core then drives target
// selection (a normal SELECT_CARD on the opponent's monsters, or an automatic
// direct attack) which the existing card-selection path already handles.

enum class BattleKind { Attack, Activate };

struct BattleAction {
    BattleKind kind;
    uint32_t   code;        // card passcode (for art / name)
    int        index;       // index within the attackable or activatable list
    // Effect description (activate only) — see IdleAction::desc's comment above
    // for why this has to be uint64_t.
    uint64_t   desc = 0;
    uint8_t    controller = 0;
    uint8_t    location = 0;   // ELOC_* where the card sits
    uint32_t   sequence = 0;   // zone sequence of the card
    bool       can_direct = false;  // attacker may attack directly (attack only)
};

// True while the core is waiting at a Battle-Phase command prompt for you.
bool AwaitingBattle();
int  BattlePromptSeat();
bool AwaitingOpponentBattle();

// The legal battle actions available right now (empty if not AwaitingBattle()).
const std::vector<BattleAction>& BattleActions();

// Find the ATTACK action for one of your monsters at a board location+sequence
// (used to glow the monster and declare its attack on click). Returns nullptr if
// that monster can't attack right now.
const BattleAction* AttackableAt(uint8_t location, uint32_t sequence, uint8_t controller);
const BattleAction* AttackableByCodeAt(uint32_t code, uint8_t location);
// Whether a monster at this board position can declare an attack now.
bool IsAttackable(uint8_t location, uint32_t sequence, uint8_t controller);

// Battle-Phase activatable effect at a board position (quick effects in BP).
const BattleAction* BattleActivatableAt(uint8_t location, uint32_t sequence, uint8_t controller);
const BattleAction* BattleActivatableByCodeAt(uint32_t code, uint8_t location);

// Declare an attack with the given action (sends (index<<16)|1 and resumes).
void DeclareAttack(const BattleAction& a);
// Activate the given effect during the Battle Phase (sends (index<<16)|0).
void ActivateBattle(const BattleAction& a);

// Whether you may move to Main Phase 2 / End Phase from the battle prompt.
bool CanGoMain2();
bool CanEndFromBattle();
// Pass to Main Phase 2 (sends 2) or End Phase (sends 3) from the battle prompt.
void ChooseMain2();
void ChooseEndPhaseFromBattle();

// ── Attack announcement (MSG_ATTACK) ─────────────────────────────────────────
// When an attack is declared the core emits MSG_ATTACK with the attacker and
// (unless it's a direct attack) the target. We stash it so the duel screen can
// draw an attack arrow during the battle step. AttackAnimId() bumps on each new
// attack; the arrow is shown while CurrentAttack() returns true and clears at
// the end of the damage step / start of a new turn.
struct AttackAnim {
    uint8_t  a_controller, a_location; uint32_t a_sequence;   // attacker
    bool     direct;                                          // direct attack?
    uint8_t  t_controller, t_location; uint32_t t_sequence;   // target (if !direct)
};
uint32_t AttackAnimId();
bool      CurrentAttack(AttackAnim& out);

// Where the CURRENT attack has got to inside the battle, which the card-swing
// animation needs on top of the bare "an attack is happening" flag — its beats
// are pinned to real battle progression rather than to a wall clock:
//   0 = declared      (MSG_ATTACK)            the attacker winds back and waits
//   1 = battle step   (first battle marker)   it lunges forward
//   2 = damage step   (second battle marker)  contact; damage is being calculated
// Only ever ADVANCES within one attack, so if the core emits MSG_BATTLE and
// MSG_DAMAGE_STEP_START in an order we didn't predict the animation can't snap
// backwards — whichever arrives first opens the battle step and the other one
// opens the damage step. Resets to 0 on the next MSG_ATTACK.
uint8_t   AttackStage();
// It was aimed at a face-down monster: that one is turned up first, and only then struck (at
// AttackStage() 2 instead of 1).
bool      AttackWaits();
// The AttackAnimId() of the last attack that was negated (MSG_ATTACK_DISABLED), 0 = none.
uint32_t  AttackStoppedId();
// A card's own cut-in: which one (0 = none), how long the card is seen first, and how long the duel waits in all.
struct OwnCutin { int which = 0; float lead = 0, wait = 0; };
// How long the duel holds for these animations, in seconds (0 = no longer than usual):
// an attacker thrown back, a change of control, an equip, a change of battle position.
struct AnimHolds { float stop = 0, control = 0, equip = 0, turn = 0, flip = 0, revive = 0, rift = 0, life = 0; bool together = false; float blow = 0; bool set_first = false; float show = 0; float mill = 0; float unset = 0; float home = 0; float find = 0; OwnCutin (*own)(const signature_fx::Moment&) = nullptr; };      // together: cards one effect destroys go at once; set_first: see AttackWaits; show: multiplies RevealTime and kConfirmTime (0 = no wait)
void      SetAnimHolds(const AnimHolds& h);
// Is this message buffer nothing but cards that go together as one event? 1: on the field and
// destroyed by an effect. 2: sent off a Deck or Extra Deck to a pile. 3: back to a hand. 4: back into a Deck.
// 5: added from a Deck to a hand (not drawn). 0: none of these.
int       RunKind(const uint8_t* bytes, uint32_t len, int* cards = nullptr);


// ── Life-point changes ───────────────────────────────────────────────────────
// Why a player's life total last moved. The duel screen counts LP to its new
// value rather than snapping to it, and paces that count off the length of the
// cue that plays alongside — so it needs to know which cue that was, and this is
// the only layer that can say. By the time the new total reaches the UI it is
// just a number that got smaller; nothing in it records what made it smaller.
//
// None is the starting value and the one MSG_LPUPDATE leaves in place: that
// message is the core's authoritative absolute set, it makes no sound, and it
// usually only restates a total an earlier message already applied. A screen
// that sees None should pace off its own default rather than off silence.
enum class LpChange : uint8_t {
    None = 0,
    AttackDamage,   // battle damage, or a direct attack (MSG_DAMAGE in the
                    // core's damage-step window)
    EffectDamage,   // burn damage, or life paid as an activation cost
    Recover         // life points gained (MSG_RECOVER)
};
LpChange LastLpChange(int player);
// Bumps on every noted change, so a caller can tell "hit for 500 twice" from
// "hit for 500 once" without diffing life totals it may have missed a frame of.
uint32_t LpChangeSerial(int player);


// ── Chain windows (MSG_SELECT_CHAIN) ─────────────────────────────────────────
// When the core offers the local player a chance to activate a card in response
// (a chain window), we expose the chainable cards here. The UI glows them green,
// lets the player left-click one to activate (ActivateChain) or right-click to
// pass (DeclineChain). If no card is chainable the engine declines automatically.

struct ChainOption {
    uint32_t code;        // card passcode (to match the on-screen card)
    int      index;       // index to send as the response
    uint8_t  controller;  // 0 = you, 1 = opponent
    uint8_t  location;    // ELOC_* of the card
    uint32_t sequence;    // zone/hand sequence
    // Effect description hint — see IdleAction::desc's comment above for why this
    // has to be uint64_t (the core's aux.Stringid(code,n) value overflows 32 bits
    // for virtually any real card passcode).
    uint64_t desc = 0;
    bool     optional = false;  // true = optional response (quick/optional trigger/
                                // activate); kept OUT of the forced "resolve" modal
                                // and instead clicked on the field/hand.
    // CHAIN_SHAPE_* below: what KIND of effect this option is. Readers must treat
    // 0 as "unknown", not as "not a trigger".
    //
    // Worth being straight about the unpatched-core case: the shape byte is read
    // under a remaining() guard, but the "optional" byte above it is not, so a
    // stock ocgcore already desyncs this option list from the first entry on.
    // This field does not make that worse and cannot fix it — the parser has
    // assumed the Kaidan SelectChain patch since that byte was added. It matters
    // for a MIXED LAN pair (the guest parses the host's relayed buffers and the
    // protocol carries no version), so host and guest must ship together.
    uint8_t  shape = 0;
};

// Shape bits on ChainOption::shape, written by the core's SelectChain.
enum : uint8_t {
    CHAIN_SHAPE_TRIGGER   = 0x01,   // EFFECT_TYPE_TRIGGER_O / _F
    CHAIN_SHAPE_QUICK     = 0x02,   // EFFECT_TYPE_QUICK_O / _F
    CHAIN_SHAPE_MANDATORY = 0x04,   // forced — must resolve if activated
};

// True while the core is waiting at a chain prompt the local player can answer.
bool AwaitingChain();
// True while a chain window is genuinely pending but for the OTHER seat in a
// real duel, with no live relay to a second screen yet.
bool AwaitingOpponentChain();

// Which seat (0/1) the current chain window belongs to; -1 if none is pending.
// The seat-only sibling of IdlePromptSeat()/BattlePromptSeat(): unlike
// AwaitingChain() it does NOT filter to prompts this client can answer, because
// the caller (the mat's turn-idle glow) wants to know who the core is waiting on
// regardless of which machine will end up answering.
int  ChainPromptSeat();

// True when the current chain window is FORCED (a mandatory trigger, e.g. an
// end-phase / lingering effect): the player MUST activate one of the options and
// cannot pass. The UI hides its Pass control in this case.
bool ChainForced();

// The cards that can be activated right now (empty if not AwaitingChain()).
const std::vector<ChainOption>& ChainOptions();

// Whether a card passcode currently has a chainable option (for the green glow).
bool IsChainable(uint32_t code);
// Exact chain matchers: the option at this precise card (not a same-named copy).
const ChainOption* ChainOptionAt(uint8_t location, uint32_t sequence, uint8_t controller);
const ChainOption* ChainOptionMaterialOn(uint8_t host_location, uint32_t host_sequence,
                                         uint8_t controller);
const ChainOption* ChainOptionInLocation(uint32_t code, uint8_t location, uint8_t controller);

// Activate the chain option for a given card (by passcode); picks the first
// matching option. Sends the response and resumes the core.
void ActivateChainByCode(uint32_t code);
void ActivateChainByIndex(int index);

// Decline the chain window (pass / proceed with the phase). Sends -1.
void DeclineChain();

// ── Chain auto-response mode (EdoPro-style toggle) ────────────────────────────
// Governs whether the local player is PROMPTED at their OWN chain windows, or the
// engine answers for them automatically:
//   OnAvail (default) — prompt only when you actually have a card to activate.
//   Ignore  ("Chain: OFF")    — auto-pass every optional window; never interrupt.
//   Always  ("Always pause")  — prompt at every window (even trivial ones).
// Mutually exclusive: exactly one is active at a time. A FORCED (mandatory) window
// always prompts regardless of the mode.
// How aggressively the engine stops the duel to offer YOU a response window.
//
//   OnAvail  (default) prompt whenever you have anything at all to activate.
//   Ignore   never prompt on an optional window ("Chain: OFF").
//   Always   prompt at every window, even one with nothing to activate.
//   Triggers prompt only when the window is worth your attention — see below.
//
// Triggers exists because OnAvail stops for every quick effect you happen to be
// holding, which in a deck full of hand traps is most windows in the game, while
// Ignore skips the ones that mattered. It stops only when you have something to
// activate AND one of: the option is a TRIGGER effect, the window is mandatory,
// or the opponent is doing something to YOUR cards. Note the first half of that:
// having no activatable option is always silence, so this mode can never pause
// on a window you could not have answered anyway.
enum class ChainMode { OnAvail = 0, Ignore = 1, Always = 2, Triggers = 3 };
ChainMode GetChainMode();
void      SetChainMode(ChainMode m);

// ── A remote seat's chain mode, as that client last announced it ─────────────
//
// HOST SIDE ONLY, and it exists for exactly one decision: whether to stop on a
// guest's EMPTY chain window instead of answering it for them.
//
// The core opens a response window for a seat even when that seat has nothing it
// could activate, and the host resolves those for the guest without a round trip
// — which is what keeps a duel over the internet from paying one relay latency
// per action. That is right for every mode except Always Pause, where the whole
// point is to stop at every window, empty ones included. The host cannot know
// which mode the guest chose, so the guest says so and the host remembers it.
//
// Both ways of being out of date are harmless by construction, which is why
// there is no acknowledgement handshake:
//   • Host waiting when the guest has since switched away — the guest answers
//     every window of its own seat whether it paused on it or not, so the host
//     is never left holding one.
//   • Host not waiting when the guest has just switched to Always — the guest's
//     answer arrives for a window the core has passed and is dropped as stale by
//     the prompt tag. It self-corrects on the next announcement.
// -1 means "never heard from that client", which behaves exactly as before.
//
// Recorded per (SEAT, DUELIST), not per seat, and the read takes the seat's
// ACTIVE duelist. In a tag duel a core seat is a TEAM of two clients: one is in
// play and one is benched, and only the one in play can answer a window at all
// (PromptIsLocal). Keying on the seat alone meant the last of the two to speak
// won, so a BENCHED player who had ticked Always Pause could make the host hold
// a window open that the player actually in play had no reason to answer —
// four screens stuck on "waiting for opponent" (round 245).
//
// Aimer's rule, which is also the rule that makes this sound: "always pause needs
// to work in tag duels for the two players only who are having the turn. the
// other two who arent currently playing and idling with each other cannot pause
// the game." The client whose setting is honoured is therefore exactly the
// client that will be answering, which is why the deadlock cannot come back.
//
// In a 1v1 duel the duelist index is always 0 and this degenerates to what it
// was.
void SetPeerChainMode(int core_seat, int duelist, int mode);

// ── GUEST SIDE of the same question: might the host be waiting for us? ───────
//
// The mirror of SetPeerChainMode. A guest must answer any window of its own seat
// that the host could be holding open, or the host waits forever — and the host
// holds an EMPTY one open only while it believes we are on Always Pause.
//
// Set by LEVEL from the duel screen every frame, the same discipline as
// SetChainHold, because it has to stay true for a moment AFTER the player leaves
// Always: the host is still acting on the last announcement it received, and the
// gap between "we stopped asking" and "it stopped waiting" is the only place a
// hung window could live. The screen holds it up across that gap.
//
// False is the cheap state and the normal one: without it the guest answered
// every empty window on its seat, which in a real duel was 42 of 51 relayed
// responses — all of them discarded as stale at the far end, and all of them
// showing up in Aimer's log as dropped answers.
void SetChainRelayAll(bool on);

// ── Momentary chain-off (hold RIGHT MOUSE in a duel) ─────────────────────────
// A transient OVERRIDE layered on top of the mode above: while it is set, every
// optional window of ours auto-passes exactly as if Chain: OFF were selected,
// and the instant it clears we are back to whatever the toggles actually say.
//
// It is deliberately a SEPARATE flag rather than "save the mode, write Ignore,
// restore on release". Save/restore needs the release to actually arrive to undo
// itself, and a mouse-up that lands while the window is unfocused, or on the
// frame a dialog opens, or during a screen change simply never gets seen — and
// the failure mode there is the worst one available: the player is silently left
// unable to chain, with the toggles insisting nothing is wrong. An override that
// is re-asserted from the live button state every frame cannot get stuck, and it
// leaves GetChainMode() reporting the player's real setting the whole time, so
// the toggle buttons keep editing the persistent value instead of a copy.
//
// Set by LEVEL (not on edges) from the duel screen, once per frame.
void SetChainHold(bool held);
bool ChainHeld();

// ── Momentary chain-STOP (hold LEFT MOUSE on the board) ─────────────────────
// The mirror of the hold above: while set, every window of ours stops exactly
// as Always Pause would — empty ones included — so the player can stop the duel
// to think, look at piles and read cards even when nothing of theirs can
// respond. Same level-set discipline. The right-mouse hold outranks it.
void SetChainStopHold(bool held);
bool ChainStopHeld();

// ── Active chain links (visual chain image + number) ─────────────────────────
// A card currently on the chain. The UI overlays the chain sprite + link number
// on the matching board/hand card until the chain finishes resolving.
// ── Activation-shape flags (ChainLink::act_flags) ────────────────────────────
// Bits of the Kaidan trailing byte on MSG_CHAINING. The core knows three things
// at the moment it builds that message that the client otherwise has no way to
// learn, and the previewer's effect spotlight needs all three to decide whether
// a description-less activation deserves a fallback highlight:
//
//   * whether the effect being chained is the card's ACTIVATION effect
//     (EFFECT_TYPE_ACTIVATE) rather than one of its ignition/trigger effects,
//   * whether that effect actually has an operation function — a Continuous or
//     Field Spell can be activated with no effect body at all, and those must
//     NOT light anything up,
//   * whether the activating card is a Spell or Trap.
//
// The byte is appended at the very end of the payload and read defensively, so
// an ocgcore built without the Kaidan patch simply leaves every bit clear and
// the feature stays dormant rather than mis-parsing.
enum : uint8_t {
    ACT_FLAG_ACTIVATE_EFFECT = 0x01,
    ACT_FLAG_HAS_OPERATION   = 0x02,
    ACT_FLAG_SPELL_TRAP      = 0x04,
    ACT_FLAG_NOT_ITS_OWN     = 0x08,      // copied from another card, given to it by one, or an Xyz Material's
};

struct ChainLink {
    uint32_t code;        // card passcode
    uint8_t  controller;  // 0 = you, 1 = opponent
    uint8_t  location;    // ELOC_* where the card sits while chaining
    uint32_t sequence;    // zone sequence
    int      link;        // chain link number (1 = first activated)
    uint64_t desc = 0;    // the activated effect's description id (MSG_CHAINING's
                          // aux.Stringid value) — lets the UI spotlight the exact
                          // effect text even for engine-auto-chained triggers that
                          // never pass through a player click.
    uint8_t  act_flags = 0;  // ACT_FLAG_* above; 0 on an unpatched core
    bool     negated   = false;  // its activation or effect was negated
    uint32_t uid       = 0;      // no two activations share one; link numbers start over with every chain
    bool     forced    = false;  // see ForcedActivations
    bool     told      = false;  // forced: the core has said which effect it is (desc)
};

// All cards currently on the chain (empty when no chain is building/resolving).
const std::vector<ChainLink>& ChainLinks();
int ChainSolvingLink();   // the link resolving now, 0 = none
// Cards the resolving link has activated itself (Bait Doll): the script turns the card up and
// runs its effect there and then, so it never gets a link. `link` is the one that did it, and
// they go when it does.
const std::vector<ChainLink>& ForcedActivations();
// Staged captures only.
void DevFxChain(int con, uint32_t code, int loc, int seq);
void DevFxSolve(int link, int stage);   // 0 negate, 1 solving, 2 solved
void DevFxScript(const char* lua);     // run by the rules core, then the board is read back
void DevFxToss(bool dice, int player, const std::vector<int>& v);

// ── Player restrictions (MSG_PLAYER_HINT / client-hint effects) ──────────────
// A restriction or ongoing effect a PLAYER is under, as opposed to one attached
// to a card. The core emits these for any effect carrying both
// EFFECT_FLAG_PLAYER_TARGET and EFFECT_FLAG_CLIENT_HINT — the shape Lua builds
// via aux.RegisterClientHint(c, nil, tp, ...) — with PHINT_DESC_ADD when the
// effect is registered and PHINT_DESC_REMOVE when it resets.
//
// That is the whole lifetime story: we never age these out on a UI timer. An
// entry lives exactly as long as the effect that asserted it, because the core
// tells us when it dies, so a "for the rest of this turn" restriction disappears
// on the turn boundary the SCRIPT chose and a permanent one simply never leaves.
//
// `count` exists because the description is the only thing the message carries.
// Two copies of the same card, or two effects sharing a string, produce two
// identical ADDs and later two identical REMOVEs; refcounting is what stops the
// first removal from wiping a restriction the player is still under. It is also
// worth showing — "×2" on a stacking effect is real information.
struct PlayerHint {
    uint64_t desc  = 0;   // effect description (aux.Stringid: code<<20 | idx)
    int      count = 0;   // live effects currently asserting this exact string
};

// Restrictions currently on `player` (a CORE seat: 0/1, i.e. what LocalSeat()
// returns, NOT a viewer-relative index). Out-of-range returns an empty list.
const std::vector<PlayerHint>& PlayerHints(int player);

// An activation that just got negated (MSG_CHAIN_NEGATED / MSG_CHAIN_DISABLED).
// Unlike a persistent STATUS_DISABLED, this is a one-shot event, so the UI flashes
// the card (shake + negate stamp + spark) for a moment. location is the core
// LOCATION_* byte; only field zones (MZONE/SZONE) are reported.
struct NegatePulse {
    uint8_t  controller;
    uint8_t  location;
    uint32_t sequence;
};
// Move out the pulses accumulated since the last call (clears the engine list).
void TakeNegatePulses(std::vector<NegatePulse>& out);

// A card on the field that was about to be destroyed, and that its own protection
// kept there. kind: 1 battle, 2 card effect. One-shot, like NegatePulse.
struct CardSave { uint8_t controller, location; uint32_t sequence; int kind; };
void TakeCardSaves(std::vector<CardSave>& out);
// What the core says a face-up card cannot be destroyed by, out of kact_flags:
// 0 no, 1 only sometimes, 2 always.
int SafeFromBattle(uint32_t kact);
int SafeFromEffects(uint32_t kact);
int UnaffectedByEffects(uint32_t kact);      // the same: 0 no, 1 only by some effects, 2 yes
bool Pierces(uint32_t kact);                 // its attacks on a Defense Position monster inflict piercing damage
bool OddBattleDamage(uint32_t kact);         // some effect has a say in the damage of its battles
bool HeldFromAttacking(uint32_t kact);       // an effect keeps this face-up monster from attacking
bool HeldFromEffects(uint32_t kact);         // ... this face-up card's effects from being activated

// Summon cut-ins: each Id() bumps when a monster is Special Summoned by that
// METHOD (the duel screen plays the matching sheet on change); Code() is that
// monster. Keyed on the actual summon method, so a GY-revived Fusion/etc. plays
// nothing.
uint32_t RitualCutinId();
uint32_t RitualCutinCode();
// Counts the activations and Summons that have a cut-in of the card's own (AnimHolds::own says so), and the last one.
uint32_t OwnCutinId();
OwnCutin LastOwnCutin();
uint32_t FusionCutinId();
uint32_t FusionCutinCode();
uint32_t SynchroCutinId();
uint32_t SynchroCutinCode();
uint32_t LinkCutinId();
uint32_t LinkCutinCode();
uint32_t XyzCutinId();
uint32_t XyzCutinCode();
// Summon flash: SummonFlashId() bumps when a monster is Normal/Special Summoned;
// the controller/location/sequence identify the cell to bloom.
uint32_t SummonFlashId();
uint32_t SummonFlashCode();
uint8_t  SummonFlashController();
// Pendulum Summon aura (the beam between the scales): PendulumAuraId() bumps
// ONCE per Pendulum Summon, as it gets under way (for your own, right after the
// monster pick is confirmed; the next placement prompt is held a beat while it
// plays). PendulumSummonUnderway() stays true until the summon completes.
uint32_t PendulumAuraId();
uint8_t  PendulumAuraController();
bool     PendulumSummonUnderway();
uint8_t  SummonFlashLocation();
uint32_t SummonFlashSequence();
// Summon method (for colour-coding the bloom): 0 normal, 1 fusion, 2 synchro,
// 3 xyz, 4 ritual, 5 link. Derived from card->summon.type on MSG_SPSUMMONING.
uint8_t  SummonFlashType();

// Become-target: cards an effect just targeted (MSG_BECOME_TARGET). TargetAnimId()
// bumps when a new set arrives; the duel screen blinks those field cards.
struct TargetRef { uint8_t controller; uint8_t location; uint32_t sequence; };
uint32_t TargetAnimId();
const std::vector<TargetRef>& TargetedCards();

// A persistent "this card targets that card" relationship (MSG_CARD_TARGET), drawn
// as an arrow between the two board zones until MSG_CANCEL_TARGET removes it.
struct TargetPair {
    uint8_t  c1, l1; uint32_t s1;   // source card (controller / location / sequence)
    uint8_t  c2, l2; uint32_t s2;   // targeted card
};
// The live set of targeting relationships (empty if none).
const std::vector<TargetPair>& CardTargets();

// The live set of EQUIP relationships: c1/l1/s1 is the equip card (an Equip Spell,
// or anything using the equip mechanic like Call of the Haunted), c2/l2/s2 the
// monster it's attached to. Same shape as CardTargets, and MSG_EQUIP happens to use
// the identical two-info_location payload. Cleared by MSG_UNEQUIP and whenever
// either card leaves the field.
const std::vector<TargetPair>& EquipLinks();
// The equips made since the last call.
void TakeNewEquips(std::vector<TargetPair>& out);
// Bitmask of disabled field zones (MSG_FIELD_DISABLED); 0 if none. Same bit layout
// as a SELECT_PLACE flag. The UI greys any zone whose bit is set.
uint32_t DisabledFieldMask();

// ── Card reveals (CONFIRM_DECKTOP / CONFIRM_EXTRATOP / CONFIRM_CARDS) ─────────
// Bumps each time the core reveals a batch of cards to the players; the UI shows a
// timed reveal strip when it changes.
uint32_t RevealSerial();
// The passcodes currently being revealed, and a short caption for them.
const std::vector<uint32_t>& RevealedCodes();
std::string RevealTitle();
// Pile the reveal anchors on: controller (0 you / 1 opp) and base location
// (0x01 Deck, 0x40 Extra Deck). The cards flip up from that pile one by one.
uint8_t RevealController();
uint8_t RevealLocation();
// Confirm reveal: a face-down field card that was just confirmed/made public. The
// duel screen briefly flips it face-up then sets it back down. ConfirmRevealSerial()
// bumps when a new batch arrives; each entry carries the card's zone + passcode.
// Cards turned up off a pile: each rises off it, turns over in the air above it and settles on
// top; each is read before the next covers it, and they go back. How long that takes, in seconds.
inline float RevealStep(int n) { return n <= 1 ? 0.0f : std::min(0.66f, 3.0f / (float)(n - 1)); }
inline float RevealRead(int) { return 0.42f; }
static constexpr float kRevealTurn = 0.46f, kRevealBack = 0.38f;
inline float RevealTime(int n) { return RevealStep(n) * (float)(n - 1) + kRevealTurn + RevealRead(n) + kRevealBack; }
// Cards sent off a Deck: each turns over in the air on its way, the next close behind it.
// The more there are, the faster it runs: one is turned over and laid down, ten spill. When the
// i-th of them goes, how long it is in the air, and how much of a spill it is part of (0..1).
inline float MillAt(int i, int n) {
    const float least = std::min(0.045f, 0.9f / (float)std::max(1, n));
    float at = 0.0f, step = 0.15f;
    for (int k = 0; k < i; ++k) { at += std::max(least, step); step *= 0.84f; }
    return at;
}
inline float MillSpill(int i, int n) { return n <= 2 ? 0.0f : std::min(1.0f, (float)(n - 2) / 8.0f) * std::min(1.0f, 0.35f + (float)i / 6.0f); }
static constexpr float kMillFly = 0.66f;
inline float MillAir(int i, int n) { return kMillFly * (1.0f - 0.24f * MillSpill(i, n)); }
inline float MillTime(int n) { return n <= 0 ? 0.0f : MillAt(n - 1, n) + MillAir(n - 1, n) + 0.10f; }
static constexpr int   kRevealMax = 12;
static constexpr float kConfirmTurn = 0.34f, kConfirmTime = 1.05f;        // a Set card shown and put back
struct ConfirmReveal { uint8_t controller; uint8_t location; uint32_t sequence; uint32_t code; };
uint32_t ConfirmRevealSerial();
const std::vector<ConfirmReveal>& ConfirmReveals();
// Publicly-known top-of-Deck card for a player (MSG_DECK_TOP / reversed deck), or
// 0 when the top is hidden. Lets the deck pile show the real card face-up.
uint32_t DeckTopReveal(int player);

// Code of a card that won the whole MATCH via MSG_MATCH_KILL (0 if none). Match
// orchestration reads this after MSG_WIN to end the match instead of siding into
// another game. Cleared at each duel start.
uint32_t MatchKillCode();

// ── How the duel ended, when the CORE ended it ───────────────────────────────
//
// Life points to zero, and drawing from an empty Deck. Both are the core's own
// rules and it has always enforced them; what was missing was anyone listening.
// MSG_WIN had no handler at all, so a duel won on the board simply stopped —
// the board froze, no result, no score. Concession and the turn clock were the
// only two endings the UI knew about.
//
// The result is derived from the relayed message stream, not announced over the
// wire. The host relays every core buffer to the guest verbatim and both sides
// parse it through the same loop, so both arrive at this from the same bytes at
// the same point in the duel. That is why this needs no protocol verb of its own
// — unlike FF/FFD/CLKOUT, which describe things the core never said.
struct DuelEndInfo {
    // Reasons, derived from the board rather than decoded from the core's own
    // win_reason byte. That byte is not in any header this build compiles
    // against, and a table of values guessed from memory is exactly the kind of
    // thing that is silently wrong for years. What the loser's life points and
    // Deck actually read at the moment the duel ended is not a guess.
    // Effect is everything that is neither of the first two, and that is a
    // derivation rather than a shrug: life points are clamped at zero by the
    // damage handler, so a loser at zero lost on life; a loser who drew from an
    // empty Deck has one that is still empty. A loser with life left AND cards
    // left did not lose to either, and the only other way this core ends a duel
    // is a card that says it does — Exodia, Destiny Board, Final Countdown. The
    // core's own surrender and match-timer paths are never entered by this build.
    enum Reason { Unknown = 0, LifePoints = 1, DeckOut = 2, Effect = 3 };
    bool    over   = false;
    int     winner = -1;   // CORE seat that won; -1 = a draw (or nobody)
    int     reason = Unknown;
    uint8_t raw    = 0;    // the core's own win_reason byte, logged for later
    // A card took the whole MATCH, not just this duel (MSG_MATCH_KILL — Victory
    // Dragon and friends). The core announces it just before the MSG_WIN it
    // belongs to, so it is captured here where the two can be read together.
    bool     match_kill = false;
    uint32_t kill_code  = 0;   // the card that did it
};
// The duel's result, or {over=false} while it is still being played.
const DuelEndInfo& DuelEnd();
// Forget it. Called at every duel start; the UI clears it once it has acted.
void ClearDuelEnd();

// A recent card movement, used by the UI to animate cards from their true
// source (e.g. a detached Xyz material flies off its host monster, not the hand).
struct MoveRecord {
    uint32_t code = 0;
    uint8_t  from_con = 0, from_loc = 0; uint32_t from_seq = 0;
    uint8_t  to_con   = 0, to_loc   = 0; uint32_t to_seq   = 0;
    // The core's raw MSG_MOVE reason bitmask (REASON_DESTROY 0x1, REASON_BATTLE
    // 0x20, …). Carried through so the UI can tell WHY a card left its zone: a
    // monster that lost a battle gets the card-crack animation over the zone it
    // vacated, while the same card tributed, bounced, milled or destroyed by an
    // effect just flies to its pile as before. Without this the client only ever
    // saw "a card appeared in the graveyard" and every trip there looked alike.
    uint32_t reason = 0;
    double   at = 0.0;          // when it was told, on a steady clock (seconds); 0 = already shown (TakeHandMove)
    // The position the card held BEFORE it moved (POS_FACEUP_ATTACK 0x1,
    // POS_FACEDOWN_ATTACK 0x2, POS_FACEUP_DEFENSE 0x4, POS_FACEDOWN_DEFENSE 0x8).
    // The card-crack ghost needs it: a defending monster was lying sideways and a
    // face-down one was showing its back, and by the time the client reacts the
    // zone is already empty, so there is nothing left on the board to ask.
    uint32_t from_pos = 0;
    uint32_t uid = 0;           // counts up over every move told, never starts over
    // To a hand: who saw which card it was, a bit per seat (3 = everyone). It came from
    // somewhere public, or was shown before that hand was shuffled (`shut`).
    uint8_t  seen = 0;
    bool     shut = false;
};
// The latest moves, oldest first.
const std::vector<MoveRecord>& RecentMoves();
// May this client know which card a move put in a hand?
bool HandMoveSeen(const MoveRecord& r);
// Most recent move with the given code that landed at to_location; returns true
// and fills `out` if found. Searches newest-first.
bool FindRecentMove(uint32_t code, uint8_t to_location, MoveRecord& out);
// The same for one player's side only. Several copies of a card can arrive together:
// skip = how many of them have already been told apart, newest first.
bool FindRecentMove(uint32_t code, uint8_t to_location, uint8_t to_con, int skip, MoveRecord& out);
// The move that has just put this card in a hand, each given out once: two copies going back
// together each come from their own zone, and a later draw is never taken for an old return.
// code 0 = a card in a hidden hand.
bool TakeHandMove(uint32_t code, uint8_t to_con, MoveRecord& out);

// DEV ONLY (KAIDAN_DEV_FXLIVE, see screen_duel.cpp): state the screen's effects
// read, set by hand so a capture can stage them. Nothing in a duel calls these.
void DevFxMove(const MoveRecord& mr);
void DevFxLp(int player, LpChange why);
void DevFxAttack(int con, int seq, int target_seq);   // target_seq < 0 = direct
void DevFxAttackStep();
void DevFxAttackStop();
void DevFxEquip(const TargetPair& p);
void DevFxReveal(int con, int loc, const std::vector<uint32_t>& codes);      // off the top of a pile
void DevFxDeckTop(int con, uint32_t code);                                   // its top card is known to all (0 = no longer)
void DevFxConfirm(int con, int loc, int seq, uint32_t code);                 // a Set card shown and put back
void DevFxTarget(const std::vector<TargetRef>& t);
void DevFxNegate(int con, int loc, int seq);
void DevFxSave(int con, int loc, int seq, int kind);
void DevFxWin(int winner);
// A pick prompt carrying hint `desc`, with one card already chosen.
void DevFxPick(uint64_t desc, uint32_t code, uint8_t con, uint8_t loc, uint32_t seq);

// ── Shuffle pulses ───────────────────────────────────────────────────────────
// Counters bumped every time the core reports that this player's hand / Deck was
// shuffled (MSG_SHUFFLE_HAND / MSG_SHUFFLE_DECK). The duel screen remembers the
// last value it saw and plays its shuffle animation when the two differ; it never
// reorders anything itself, so the animation cannot affect card sequencing.
//
// Note on the hand: the core emits MSG_SHUFFLE_HAND for an explicit
// Duel.ShuffleHand AND automatically whenever a card in the hand was revealed
// (so the opponent cannot track it). Those two are indistinguishable in the
// message stream, so anything driven off this fires for both.
uint32_t HandShuffleGen(int player);
uint32_t DeckShuffleGen(int player);
// True once for a shuffle that came with cards going back into that Deck: the engine left its
// sound to the screen, which plays it as they are in.
bool TakeQuietShuffle(int player);
// Bumped by MSG_SHUFFLE_SET_CARD: the core has re-labelled WHICH face-down zone
// holds which Set card. Nothing moved — see the note at the call site in
// screen_duel.cpp for why the field pass has to be told, and what it does about it.
uint32_t SetShuffleGen(int player);

// True when the FACE-DOWN card at this zone is barred from activating (or, for a
// face-down monster, from being Flip Summoned). Safe to call every frame, prompt
// or no prompt — unlike IdleActions(), which only exists while a prompt is open
// and therefore blinked the "asleep" wash on and off at every phase transition.
//
// Answered entirely by the rules core through the QUERY_KAIDAN_ACT extension, so
// it covers the cases a client cannot work out for itself: a Trap whose own
// effect lets it be used the turn it was Set stays live, a Set Normal Spell
// stays live (that rule binds only Traps and Quick-Plays), and a card under
// EFFECT_CANNOT_ACTIVATE / EFFECT_CANNOT_TRIGGER finally reads as dead. No phase
// or turn-player term is involved, so the answer only moves when the game does.
// Face-up cards always answer false.
bool ActivationBlockedAt(uint8_t location, uint32_t sequence, uint8_t controller);

// Append a line to engine_log.txt (printf-style). For UI-side diagnostics.
void DebugLog(const char* fmt, ...);
// Silence ELOG / DebugLog (file, stderr and Console) until switched back. Off by
// default. Used only around a replay's catch-up feed (replay.cpp RebuildTo).
void SetLogMuted(bool muted);

// ── In-game Console ──────────────────────────────────────────────────────────
// Every engine_log line is mirrored into a capped ring buffer so the duel
// screen's Console tab can surface output — especially Lua/[ocgcore] script
// errors that make an effect fizzle — without opening engine_log.txt. Lines
// flagged `error` are drawn highlighted; ConsoleErrorCount() drives the tab's
// badge so a fizzle is visible at a glance during playtesting.
struct ConsoleLine { std::string text; bool error = false; };
const std::deque<ConsoleLine>& ConsoleLog();   // oldest → newest, capped
void ClearConsoleLog();
int  ConsoleErrorCount();                       // error lines currently held

// Chain-resolution pacing: call PaceTick(dt) once per frame so paused chain
// steps resume after their hold time. PaceActive() is true while a step is held.
void PaceTick(float dt);
// Whether the chain's cards are being shown at the side. While they are, every activation
// is held long enough for its ring, and then its card, to land before play goes on.
void SetChainCardPace(bool on);
// The same for the word RESOLVE: while it is being shown, a chain of two or more waits for
// it before its last link resolves.
void SetResolveCallPace(bool on);
// Goes up by one each time such a chain starts to resolve, and how many links it had.
uint32_t ResolveCallSerial();
int      ResolveCallLinks();
bool PaceActive();
// Every relayed message buffer fed so far has been parsed (always true off a guest).
bool RelayInboxEmpty();

// ── Manual zone placement (MSG_SELECT_PLACE) ─────────────────────────────────
// True while the core is waiting for YOU to choose where to place a card.
bool AwaitingPlace();
// Is this board zone open for the pending placement? (your zones only)
//   location: 0x04 monster, 0x08 spell/trap; seq 0..4; controller 0 = you.
bool IsPlaceableZone(uint8_t location, uint32_t seq, uint8_t controller);
// Commit the chosen zone and resume.
void ChoosePlacement(uint8_t location, uint32_t seq, uint8_t controller);

// ── Yes/No effect prompt (MSG_SELECT_EFFECTYN / YESNO) ───────────────────────
// True while the core is asking "activate this effect?" and you must answer.
bool AwaitingEffectYN();
uint32_t EffectYNCode();      // passcode of the prompting card (0 if generic)
uint64_t EffectYNDesc();      // effect-description desc (resolve via strings::GetDesc)
void AnswerEffectYN(bool yes);

// ── Battle-position prompt (MSG_SELECT_POSITION) ─────────────────────────────
// True while an effect/summon lets you choose the battle position. PositionMask()
// is the bitmask of allowed positions: 0x1 face-up attack, 0x2 face-down attack,
// 0x4 face-up defense, 0x8 face-down defense. The UI shows a button per allowed
// position; ChoosePosition() sends the single chosen bit and resumes the core.
bool     AwaitingPosition();
uint32_t PositionCode();    // passcode of the card being positioned (for art/name)
uint8_t  PositionMask();    // allowed-position bitmask
void     ChoosePosition(uint8_t pos);

// ── Multi-option prompt (MSG_SELECT_OPTION) ──────────────────────────────────
bool AwaitingOption();
int  OptionCount();
uint64_t OptionDesc(int i);   // desc for option i (resolve via strings::GetDesc)
void ChooseOption(int index);

// ── Announce / declare prompts (MSG_ANNOUNCE_*) ──────────────────────────────
// AnnounceNumber/Level: choose one of a list of numbers; ChooseNumber sends the
// INDEX. The displayed number is NumberOption(i).
bool     AwaitingNumber();
int      NumberCount();
uint64_t NumberOption(int i);
void     ChooseNumber(int index);

// AnnounceAttribute: choose AttributeCount() attribute bit(s) from the
// AttributeAvailable() mask (EARTH=0x1,WATER=0x2,FIRE=0x4,WIND=0x8,LIGHT=0x10,
// DARK=0x20,DIVINE=0x40); AnnounceAttribute() sends the chosen bitmask.
bool     AwaitingAttribute();
int      AttributeCount();
int      AttributeMax();       // more than AttributeCount() when the script gives a range
uint32_t AttributeAvailable();
void     AnnounceAttribute(uint32_t mask);

// AnnounceRace: choose RaceCount() race bit(s) from RaceAvailable(); AnnounceRace
// sends the chosen 64-bit mask.
bool     AwaitingRace();
int      RaceCount();
uint64_t RaceAvailable();
void     AnnounceRace(uint64_t mask);

// AnnounceCard: declare a card by passcode. The core validates the code and (on
// an illegal declaration) re-opens the prompt automatically.
bool AwaitingDeclare();
void DeclareCard(uint32_t code);
// Whether the open prompt accepts that card's name: the core's own test, so a list
// built from it never offers a name that would be refused.
bool Declarable(uint32_t code);
// True once the last answer was refused and the same prompt opened again.
bool DeclareRefused();
// The card whose effect is asking (0 = none known).
uint32_t AskingCard();
// Cards that have been shown to this side this duel, newest first: put face-up on the
// field, in the Graveyard or face-up elsewhere, activated, or revealed. `seat` is who
// held it. Never filled from a deck list, so it knows nothing a player could not.
struct SeenCard { uint32_t code; uint8_t seat; };
std::vector<SeenCard> SeenCards();
// This player's own Main and Extra Deck, one of each, in deck order.
std::vector<uint32_t> OwnDeckCards();
// What was declared, by either side, since the last call.
struct Declared { enum Kind { Type, Attribute, Name, Number, Level } kind; int seat; uint64_t value; };
std::vector<Declared> TakeDeclared();

// ── Card-order prompt (MSG_SORT_CARD) ────────────────────────────────────────
// The core asks the player to set the order of a group of cards (e.g. cards put
// on top of / bottom of the deck). SortCardCode(i) is the i-th card to order.
// ChooseSortOrder takes one rank per card (a permutation of 0..count-1); pass an
// empty vector to keep the current order.
bool     AwaitingSort();
int      SortCount();
uint32_t SortCardCode(int i);
uint32_t SortCardSequence(int i);          // where it lies now; in the Deck, higher is nearer the top
bool     SortIsChain();                    // effects going on the chain, not cards of the Deck
void     ChooseSortOrder(const std::vector<int>& order);

// ── Coin / dice toss results (MSG_TOSS_COIN / MSG_TOSS_DICE) ──────────────────
// Display-only. TossGeneration() bumps on each new toss so the UI can detect a
// fresh result and time its own fade-out. Values are coins (0/1) or dice (1-6).
int  TossGeneration();
bool TossIsDice();
int  TossPlayer();
const std::vector<int>& TossValues();

// ── Card selection (MSG_SELECT_CARD) ─────────────────────────────────────────
// The core asks the local player to choose card(s) — most commonly the forced
// End-Phase discard when over the hand-size limit. We expose the choosable cards
// and let the UI send one pick at a time (the core re-prompts until `min` is
// satisfied). The UI white-rims the hand while this is pending.

struct CardChoice {
    uint32_t code;        // card passcode
    int      index;       // index to send as the response (combined select+unselect)
    uint8_t  controller;  // 0 = you, 1 = opponent
    uint8_t  location;    // ELOC_* of the card
    uint32_t sequence;    // hand/zone sequence
    bool     selected = false;  // already chosen (in the unselect list) → click removes
    // Per-candidate weight for weighted prompts: the tribute value (SELECT_TRIBUTE),
    // the sum parameter (SELECT_SUM), or the card's counter total (SELECT_COUNTER).
    // 0 for a plain SELECT_CARD candidate (treated as 1 where a weight is needed).
    int      weight = 0;
    // SELECT_SUM only: the card's SECOND possible value (sum_param >> 16), 0 if it
    // has just one. `weight` holds the first value (sum_param & 0xffff). Cards like
    // "treat as Level X or Y" tributes carry both.
    int      weight2 = 0;
};

// True while the core is waiting for the local player to select card(s).
bool AwaitingCardSelect();

// Caption for the current selection prompt, from MSG_HINT/SELECTMSG (e.g.
// "Select the card(s) to discard"). Empty if the core gave no hint.
std::string SelectHintText();
// True when the current selection prompt is picking summon materials or
// tributes (the core's Fusion / Synchro / Xyz / Link material and tribute
// hints), as opposed to targets, costs or discards.
bool SelectIsSummonMaterial();
// Which Summon that pick is for: 0 Tribute, 1 Link, 2 Synchro, 3 Xyz, 4 Fusion,
// 5 Ritual (the order of dfx::Orb), -1 when it is not a material pick.
int  SelectSummonKind();
// The current prompt's hint as the core sent it (a string id such as 533), or
// 0 when it carried none. Set even when strings.conf has no caption for it.
uint64_t SelectHintDesc();

// The cards that may be selected right now (empty if not AwaitingCardSelect()).
const std::vector<CardChoice>& CardChoices();

// How many must be selected (min) — for prompt text / completion.
int CardSelectMin();
// How many may be selected at most (max).
int CardSelectMax();
// For a SELECT_SUM prompt, the target value the picked cards (+ forced cards) must
// add up to; -1 when the active prompt isn't a sum selection. Lets the UI show the
// goal in the selection banner.
int CardSelectSumTarget();

// ── SELECT_COUNTER helpers (removing counters, distributed across cards) ──────
// True while a counter-removal prompt is waiting on the player.
bool CardSelectIsCounter();
// Total counters that must be removed, and how many the player has marked so far.
int  CardSelectCounterGoal();
int  CardSelectCounterMarked();
// Counters the player has marked on a specific board card (0 if none / not a
// candidate). Lets the field cell draw a small "removing N" badge.
int  CardSelectCounterMarkAt(uint8_t location, uint32_t sequence, uint8_t controller);
// True when an incremental (SELECT_UNSELECT) pick may be ended now → show "Done".
bool CardSelectFinishable();
// End an incremental selection early (sends the core's -1 "finish" response).
void FinishCardSelection();
// True if at least one card is currently picked (right-click then confirms).
bool CardSelectAnyPicked();
// How many the player has clicked so far.
int CardSelectedCount();
// Cards picked so far in the current prompt, in either protocol: the ones
// clicked here, or (incremental SELECT_UNSELECT) the ones the core reports as
// already chosen. 0 when no selection is waiting.
int CardPickedCount();
// How far the picks are toward CardSelectMin(): cards, or for a Tribute the Tributes they
// are worth (one card can count as two).
int CardSelectProgress();
// For a SELECT_SUM prompt, what the forced cards and the picks add up to so far.
int CardSelectSumPicked();
// True while the core takes the cards one at a time, asking again after each.
bool CardSelectOneByOne();
// The most cards the whole selection takes, where CardSelectMax() is 1 for each of those asks.
int CardSelectWanted();
// True for a Tribute pick, whose minimum is a number of Tributes.
bool CardSelectIsTribute();
// The material hold: after a summon-material pick is answered the core waits
// about half a second, so the chosen cards are still seen lit before they
// leave the field. While it lasts: how many were chosen, and whether a board
// card is one of them.
bool MaterialHoldActive();
int  MaterialHoldPicked();
bool MaterialHoldAt(uint8_t location, uint32_t sequence, uint8_t controller);

// True if a particular passcode is among the current selectable cards.
bool IsSelectableCard(uint32_t code);
// The by-CODE and by-SEQUENCE selection helpers that used to sit around here are
// gone (round 255). Every caller was converted to the (location, sequence,
// controller) triple below, because matching a candidate by passcode alone picked
// whichever copy sorted first — a card in your hand could mark the same card in
// the opponent's hand as selectable, and clicking it acted on the wrong one. The
// triple identifies one physical card, so there is nothing the old shape can
// express that this one cannot.
//
// On-field selection: match/select a candidate by its board position.
bool IsSelectableAt(uint8_t location, uint32_t sequence, uint8_t controller, uint32_t code);
bool IsSelectedAt(uint8_t location, uint32_t sequence, uint8_t controller);
void SelectCardAt(uint8_t location, uint32_t sequence, uint8_t controller);

bool IsCardSelectableAt(uint32_t code, uint8_t location, uint32_t sequence, uint8_t controller);
bool IsCardSelectedAt(uint32_t code, uint8_t location, uint32_t sequence, uint8_t controller);

// The ELOC location of the cards in the current SELECT_CARD prompt (e.g. 0x01
// deck, 0x02 hand, 0x10 grave). 0 if no prompt is active. When the cards are not
// in the hand, the UI should open the pile browser as the picker.
int CardSelectLocation();
// Increments whenever a new card-selection prompt opens (lets the UI re-sync its
// browser when two prompts fire back-to-back, e.g. reveal-Extra then send-Deck).
int CardSelectSerial();
// Overlay-material candidates (for the detach material viewer).
std::vector<uint32_t> CardSelectOverlayCodes();
void SelectOverlayCandidate(int viewer_index);

// Advance the core until it next needs input or the duel ends. Safe to call
// every frame; it no-ops when there's nothing to process.
void Process();

// Tear down the current duel and free core resources.
void EndDuel();

// Saved boards (see boards.hpp). Test Duels only, and only while it is the player's move in
// a Main or Battle Phase with nothing pending; otherwise WhyNoBoard says what is in the way.
const char* WhyNoBoard();                      // nullptr = it can be saved now
bool TakeBoard(boards::Board& out);
struct BoardLoad { bool ok = false, same = false; int done = 0, total = 0; };   // same = it came out as it was saved
BoardLoad PutBoard(const boards::Board& b);

} // namespace kaidan::engine
