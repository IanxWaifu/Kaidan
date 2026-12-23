#pragma once
#include <cstdint>
#include <vector>
#include <utility>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
// Kaidan duel state — a lightweight model of a Yu-Gi-Oh field, following the
// EdoPro / Project Ignis zone layout. This is the data the Duel screen renders.
//
// Two players: 0 = you (bottom), 1 = opponent (top, mirrored). Zones use the
// modern master-rule layout: 5 main monster zones, 5 spell/trap zones,
// 2 extra-monster zones (shared, but tracked per side here), field zone,
// deck, extra deck, graveyard, banish, and hand.
// ─────────────────────────────────────────────────────────────────────────────

namespace kaidan::duel {

// A single card instance sitting somewhere on the field or in a pile.
struct CardInst {
    uint32_t id        = 0;       // passcode (0 = empty)
    bool     face_up   = true;    // face-up vs face-down/set
    // Has this card's identity ever been PUBLIC to us? Once a card has been seen
    // face-up on the field, turning it face-down doesn't unsee it — both players
    // watched it happen, so a Book of Moon'd monster is still known. Without this
    // the preview went blank the instant an effect Set a face-up monster, which
    // reads as the client forgetting something you plainly saw.
    //
    // Sticky on purpose: only ever set, never cleared while the instance lives. It
    // dies with the CardInst, so a card that LEAVES the field (to hand/deck) and
    // comes back is correctly unknown again.
    bool     known     = false;
    // Public to EVERYONE — what a spectator may see. `known` above is this
    // client's own knowledge (a player always knows their own hand); `pub` is
    // only set when the whole table saw the card: it came to the hand from a
    // public place (Graveyard, face-up on the field or banished) or was revealed
    // from the hand. Only the hand uses it; elsewhere face_up/known are already
    // public facts. Dies with the instance like `known`.
    bool     pub       = false;
    bool     defense   = false;   // defense position (rotated) vs attack
    std::vector<uint32_t> overlays;  // Xyz materials attached (passcodes)
    std::vector<uint32_t> astralay;  // Astralay materials (dormant Astrals) stacked
                                     // under this Astral — a pile distinct from Xyz
    std::vector<uint64_t> hint_descs;// client-hint strings (CHINT_DESC_ADD) on this card
    // Live stats for face-up field monsters, refreshed from the core after each
    // state change (-1 / 0 = unknown). cur_* are the current values including
    // continuous boosts; base_* are the printed values, so the UI can colour a
    // buffed stat yellow and a weakened one red. The identity fields (code/type/
    // attr/race/level/link) are also LIVE — they reflect in-duel effects that
    // change a monster's name, type, level, etc.
    int32_t  cur_atk   = -1;
    int32_t  cur_def   = -1;
    int32_t  base_atk  = -1;
    int32_t  base_def  = -1;
    uint32_t cur_code  = 0;    // effective passcode (for the live name)
    uint32_t cur_type  = 0;    // live type bitmask
    uint32_t cur_attr  = 0;    // live attribute
    uint32_t cur_race  = 0;    // live race
    int32_t  cur_level = -1;   // live level / rank
    int32_t  cur_link  = -1;   // live link rating (Link monsters)
    int32_t  cur_marks = -1;   // the Link Arrows it has right now, in the core's bits; -1 = not known
    int32_t  cur_lscale = -1;  // live left pendulum scale
    int32_t  cur_rscale = -1;  // live right pendulum scale
    std::vector<std::pair<uint16_t, uint16_t>> counters;   // {kind, how many}, live from the core
    bool     negated   = false;// effects currently negated (STATUS_DISABLED) →
                               // the UI greys the card, stamps the negate symbol,
                               // and shakes it the moment it becomes negated.
    // KACT_* bitmask straight from the rules core (QUERY_KAIDAN_ACT), refreshed
    // with the rest of this zone's live data. This is the core telling us WHY a
    // card cannot act — Set-this-turn lock, an activation ban, or (for a
    // face-down monster) Flip Summon eligibility. Deliberately not derived from
    // the idle action list: that only exists while a prompt is open, so anything
    // drawn from it blinks off between phases. See engine::ActivationBlockedAt.
    uint32_t kact_flags = 0;
    int8_t   owner = -1;          // whose card it is, whoever controls it (-1 = not told)
    // Foil on this copy: a number from ui/foils.hpp (0 = none), or -1 while not
    // decided. Copies of one card are interchangeable to the core, so a copy
    // takes a foil from its owner's pool for that card the first time its face
    // is drawn (FoilFor), keeps it through every move (EngineRemoveAt hands it
    // to EnginePlaceCard), and gives it back when it is shuffled into the Deck.
    int16_t  foil = -1;
    // Names this one copy for the battle log, so a line can light the card it is about
    // wherever that card has gone since; 0 = no line mentions it. It stays with the card
    // through a move, but not into a hand or Deck or face-down, where which copy it is
    // stops being anyone's to know.
    uint32_t log_tag = 0;
};

// One player's board.
struct Board {
    static constexpr int kMonsterZones = 5;
    static constexpr int kSpellZones   = 5;
    static constexpr int kExtraMonster = 2;   // master-rule extra monster zones

    CardInst monster[kMonsterZones];   // main monster zones
    CardInst spell[kSpellZones];       // spell & trap zones
    CardInst extra_mon[kExtraMonster]; // extra monster zones
    CardInst field;                    // field spell zone
    CardInst pzone[2];                 // pendulum zones (0 = left/seq6, 1 = right/seq7)

    std::vector<CardInst> hand;        // cards in hand
    std::vector<CardInst> deck;        // main deck pile (top = back())
    std::vector<CardInst> extra;       // extra deck pile
    std::vector<CardInst> grave;       // graveyard
    std::vector<CardInst> banish;      // banished pile

    int life = 8000;
};

// The whole duel.
struct State {
    Board players[2];   // 0 = you, 1 = opponent
    int   turn   = 1;
    int   active = 0;   // whose turn (0 = you)
    int   phase  = 0x4; // current phase (PHASE_* bitflag from the core; MAIN1 default)

    bool  no_opponent = false;  // hand test: the opponent holds no cards (their zones are still there to use)
    bool  active_test = false;  // true while a test/duel is running
};

// Global current duel state (set up by the deck editor's Test Hand, read by the
// Duel screen). Simple global keeps the screen plumbing minimal for now.
State& Current();

// Build a fresh hand-test from a deck: fills decks, optionally shuffles, draws
// the opening hand. main/extra are lists of card ids (with duplicates expanded).
void StartHandTest(const std::vector<uint32_t>& main_ids,
                   const std::vector<uint32_t>& extra_ids,
                   bool no_opponent, bool no_shuffle, int hand_size);

// Draw one card from a player's deck to their hand (no-op if deck empty).
void Draw(int player, int count = 1);

// Shuffle a player's deck.
void Shuffle(int player);

// Shuffle the order of a player's hand at random.
void ShuffleHand(int player);

// ── Engine-driven updates ────────────────────────────────────────────────────
// When the real rules core (ygopro-core) is running, IT is the source of truth
// for the board. These let the engine glue write parsed messages straight into
// the State the Duel screen renders, instead of the local static simulation.

// Wipe both boards and seed the deck/extra piles so their counts display. Call
// once when a core duel starts, before feeding any messages. The id lists are
// the full main/extra decks for each player (player 1 lists may be empty in a
// no-opponent test). `is_test` marks this as a Test Duel (a local hand-test with
// no real second player) — it gates the engine's Test-Duel-only auto-pilot
// behaviors (auto end phase, auto-decline for player 1, etc.) so a REAL duel
// (LAN, etc.) never has its second seat silently auto-played.
void EngineReset(bool no_opponent,
                 const std::vector<uint32_t>& p0_main,
                 const std::vector<uint32_t>& p0_extra,
                 const std::vector<uint32_t>& p1_main,
                 const std::vector<uint32_t>& p1_extra,
                 bool is_test = true);

// A card was drawn by `player` from the core (MSG_DRAW). Moves one matching card
// from their deck pile into their hand (so the deck count goes down).
void EngineDraw(int player, uint32_t card_id);

// ── Foils ────────────────────────────────────────────────────────────────────
// A deck's foils, for the next EngineReset to hand out: every card id in the
// deck (Main, Extra and Side — a sided-in copy keeps its foil) with the foil key
// for that copy beside it ("" = none). EngineReset gives each seat the
// registered deck that shares the most cards with it, each deck to one seat.
// Kept until ClearDeckFoils, so every game of a match finds it again.
void RegisterDeckFoils(const std::vector<uint32_t>& ids, const std::vector<std::string>& keys);
void ClearDeckFoils();
// The foil to draw on this card's face (0 = none); decides it if still open.
// Call only where the face is actually shown.
int FoilFor(int player, const CardInst& c);

// Tag-duel partner swap: replace a player's hand and Extra Deck wholesale with the
// incoming partner's, and resize the (face-down) main Deck to its new size. There
// are no per-card MOVE messages for a swap, so this is how the board stays correct.
void EngineTagSwap(int player, const std::vector<CardInst>& new_hand,
                   const std::vector<CardInst>& new_extra, int deck_count);

// A pile we only know the SIZE of (a spectator is never told the decks): fill a
// player's Deck and Extra Deck with that many face-down id-0 placeholders. Moves
// out of the pile remove a placeholder (EngineRemoveAt / EngineDraw), so the count
// stays right and nothing ever shows a face it was not given.
void EngineSeedHiddenPiles(int player, int deck_count, int extra_count);

// Set a player's life points (MSG_LPUPDATE / damage / recover).
void EngineSetLife(int player, int life);

// Before an EngineRemoveAt / EnginePlaceCard pair: no battle log tag is in transit.
void EngineBeginMove();

// Remove a card from a SPECIFIC previous location + sequence (precise; avoids
// removing a same-passcode copy elsewhere). location is an ELOC_* value.
// Returns the removed copy's foil (-1 if none was removed or it had none yet),
// for the EnginePlaceCard that puts it down again.
int EngineRemoveAt(int player, int location, int sequence, uint32_t card_id);

// Empty a FIELD zone (MZONE / SZONE / FZONE) outright, whatever is sitting in it.
// This is the reconciliation counterpart to EngineRemoveAt: that function needs to
// be told which card is leaving and silently does nothing when its id doesn't
// match what we think is in the zone, so a single missed or mis-sequenced MSG_MOVE
// strands a card in a zone forever — it keeps rendering, and it keeps answering
// hover with its own (now wrong) name. The per-frame field query knows the truth,
// so it calls this for every zone the core reports as empty. `location` is an
// ELOC_* value; piles are deliberately NOT handled (their contents are ordered
// vectors, not fixed slots, and they are already rebuilt wholesale elsewhere).
void EngineClearZone(int player, int location, int sequence);

// Flip a card face-up at a board location+sequence (e.g. a Set spell/trap being
// activated, or a flip summon). No-op if no card is there.
void EngineFlipFaceUp(int player, int location, int sequence);

// Make a card's identity PUBLIC without turning it face-up (MSG_CONFIRM_CARDS on
// a field card). No-op if no card is there.
//
// The distinction from EngineFlipFaceUp is the whole point, and getting it wrong
// breaks the board in one direction or the rules in the other. When a script calls
// Duel.ConfirmCards on a Set card — say an effect that Sets a Spell from the Deck
// and reveals it — the card is shown to the opponent and then STAYS SET. It is
// still a face-down card for every rules purpose: it can be flipped, it can be
// destroyed as a Set card, the board must keep drawing its back. What changed is
// only that both players now know what it is, and that knowledge does not expire
// while the card sits there.
//
// So this latches `known` and leaves `face_up` alone. EngineFlipFaceUp would set
// both and leave a Set card drawn face-up on the field forever.
//
// Round 252. Before it, MSG_CONFIRM_CARDS drove the flip ANIMATION and nothing
// else, so the reveal was purely cosmetic: the moment the animation finished,
// LocalCanSee went back to "you may not see this", and the card the opponent had
// just been shown became a blank back again in the previewer and in every picker.
void EngineMarkKnown(int player, int location, int sequence);
// Spectator view: the card at hand[sequence] (or the newest card in the hand,
// sequence < 0) is now public to everyone.
void EngineMarkHandPublic(int player, int sequence);
// Overwrite just the passcode at a zone (face_up/defense untouched) — used to
// resync a Set card's identity after the core internally reshuffles which
// physical zone holds which card (see MSG_SHUFFLE_SET_CARD).
void EngineSetCardCode(int player, int location, int sequence, uint32_t card_id);
// Apply a MSG_POS_CHANGE: set the card's face_up / defense flags from a POS_* value.
void EngineSetPosition(int player, int location, int sequence, int pos);
// Client-hint strings (MSG_CARD_HINT): attach/detach an effect description to a card.
void EngineAddCardHint(int player, int location, int sequence, uint64_t desc);
void EngineRemoveCardHint(int player, int location, int sequence, uint64_t desc);

// Xyz material (overlay) attach/detach for the monster at a zone sequence.
// `overlay_is_group` distinguishes the two overlay locations the core emits:
//   - true  (loc 0xC0 = OVERLAY|EXTRA): an overlay GROUP gathering materials
//     before the Xyz host has landed. `host_sequence` is the group id (the host's
//     source seq), NOT a field zone — so the material is ALWAYS parked as pending
//     and flushed onto the host once it lands. (A monster may still physically
//     occupy that field seq mid-summon — it must NOT be treated as the host.)
//   - false (loc 0x84 = OVERLAY|MZONE): an overlay attaching to a monster already
//     ON the field at `host_sequence`; attach directly.
void EngineAttachMaterial(int player, int host_sequence, uint32_t material_id,
                          bool overlay_is_group = false);
// Kaidan custom: Astralay material attach/detach (separate pile from Xyz overlay).
void EngineAttachAstralay(int player, int host_sequence, uint32_t material_id);
void EngineDetachAstralay(int player, int host_sequence, uint32_t material_id);
void EngineDetachMaterial(int player, int host_sequence, uint32_t material_id);
// Flush materials parked under an overlay group onto a monster that just landed.
void EngineFlushPendingMaterials(int player, int ovseq, int field_sequence);
// List every material currently parked in an overlay group (host not landed yet)
// as (player, passcode) pairs, so the UI can keep them visible at their origin
// zones during the summon instead of letting them disappear.
void GetPendingMaterials(std::vector<std::pair<int, uint32_t>>& out);

// Set whose turn it is and the turn number (MSG_NEW_TURN).
void EngineSetTurn(int active_player, int turn_number);

// Set the current phase (MSG_NEW_PHASE). phase is the core's PHASE_* bitflag.
void EngineSetPhase(int phase);

// ── Card placement (MSG_MOVE) ────────────────────────────────────────────────
// The core's location constants (from common.h). We mirror them here so the
// engine glue can translate a move into a board change without leaking core
// headers into duel_state.
enum EngineLocation {
    ELOC_DECK    = 0x01,
    ELOC_HAND    = 0x02,
    ELOC_MZONE   = 0x04,   // monster zone
    ELOC_SZONE   = 0x08,   // spell/trap zone
    ELOC_GRAVE   = 0x10,
    ELOC_REMOVED = 0x20,   // banished
    ELOC_EXTRA   = 0x40,
    ELOC_OVERLAY = 0x80,   // xyz material
    ELOC_FZONE   = 0x100,  // field spell zone (EdoPro)
    ELOC_PZONE   = 0x200,  // pendulum zone (EdoPro)
};

// Clear all on-field zones + GY/banish/hand for both players, but KEEP the deck
// and extra piles. Called before re-applying a full board snapshot from moves.
void EngineClearField();

// Place (or move) a card for `player` into the given location/sequence. This is
// driven by MSG_MOVE: the engine tells us where each card now lives and we put
// it in the matching visual zone. position bit 0x0A (face-down) → face_down;
// 0x02|0x08 (defense) → defense rotated.
void EnginePlaceCard(int player, uint32_t card_id, int location,
                     int sequence, int position, int foil = -1);

// Remove one matching card from wherever it currently sits (used when a move's
// "from" side needs clearing). Safe no-op if not found.
void EngineRemoveFromZones(int player, uint32_t card_id);

// Set live data for the monster in (player, monster-zone seq). seq 0-4 are main
// monster zones; 5,6 are the Extra Monster Zones. Driven by a post-update query
// so the UI shows live (boosted/weakened, retyped, re-levelled) values. No-op if
// the zone is empty or seq is out of range.
void EngineSetMonsterLive(int player, int seq,
                          uint32_t code, uint32_t type, uint32_t attr, uint32_t race,
                          int level, int link,
                          int cur_atk, int cur_def, int base_atk, int base_def);

// Live name + type for a Spell/Trap zone card (seq 0-4 = S/T zones, 5 = field,
// 6-7 = pendulum zones). lscale/rscale are the live pendulum scales (-1 if N/A).
void EngineSetSpellLive(int player, int seq, uint32_t code, uint32_t type,
                        int lscale = -1, int rscale = -1);

// Set whether the card at (player, location, seq) has its effects negated
// (STATUS_DISABLED). location is LOCATION_MZONE (0x04) or LOCATION_SZONE (0x08).
void EngineSetNegated(int player, int location, int seq, bool negated);

// Store the core's QUERY_KAIDAN_ACT bitmask for the card at (player, location,
// seq). Kept separate from EngineSetSpellLive/EngineSetMonsterLive because it
// must survive for FACE-DOWN cards, which those two deliberately blank out.
void EngineSetActFlags(int player, int location, int seq, uint32_t flags);
// What a face-up monster fights with, as the core gives it at the moment of battle.
void EngineSetBattleStats(int player, int seq, int atk, int def);
void EngineSetOwner(int player, int location, int seq, int owner);
void EngineSetLinkMarks(int player, int location, int seq, int marks);
void EngineSetCounters(int player, int location, int seq, const std::vector<std::pair<uint16_t, uint16_t>>& list);
// The card in a field zone (0x04 / 0x08, numbered as the core does), or null.
const CardInst* FieldCard(int player, int location, int seq);

} // namespace kaidan::duel
