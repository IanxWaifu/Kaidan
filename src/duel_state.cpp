#include "duel_state.hpp"
// LocalSeat(): which seat this client actually plays. A LAN Guest is seat 1, so
// anything that decides "is this MY card" has to compare against it rather than
// assume seat 0 — see EnginePlaceCard's ELOC_HAND branch.
#include "duel_engine.hpp"
#include "ui/foils.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <random>
#include <string>
#include <unordered_map>

namespace kaidan::duel {

namespace {
std::mt19937 g_rng{ std::random_device{}() };
State        g_state;

// During an Xyz/Link summon the materials attach to an overlay GROUP before the
// host monster has been placed in its field zone — so the overlay "sequence" in
// the MOVE message is the group id (often the monster's source seq), not a field
// zone. We park such materials here, keyed by (player, overlay-seq), and flush
// them onto the monster once it lands in a zone.
struct PendingMaterials { int player; int ovseq; std::vector<uint32_t> mats; };
std::vector<PendingMaterials> g_pending_materials;

// Foils: the registered decks, and per seat a shuffled pool of the foils still
// to be handed out for each passcode (one entry per copy, 0 for a plain one).
struct FoilDeck { std::vector<uint32_t> ids; std::vector<int16_t> foil; };
std::vector<FoilDeck> g_foil_decks;
std::unordered_map<uint32_t, std::deque<int16_t>> g_foil_pool[2];

PendingMaterials* FindPending(int player, int ovseq) {
    for (auto& pm : g_pending_materials)
        if (pm.player == player && pm.ovseq == ovseq) return &pm;
    return nullptr;
}
}

State& Current() { return g_state; }

void Shuffle(int player) {
    if (player < 0 || player > 1) return;
    auto& d = g_state.players[player].deck;
    std::shuffle(d.begin(), d.end(), g_rng);
}

void ShuffleHand(int player) {
    if (player < 0 || player > 1) return;
    auto& h = g_state.players[player].hand;
    std::shuffle(h.begin(), h.end(), g_rng);
}

void Draw(int player, int count) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    for (int i = 0; i < count; ++i) {
        if (b.deck.empty()) break;
        b.hand.push_back(b.deck.back());   // top of deck = back()
        b.deck.pop_back();
    }
}

static void FillDeck(Board& b, const std::vector<uint32_t>& main_ids,
                     const std::vector<uint32_t>& extra_ids) {
    b = Board{};   // reset everything to empty
    b.deck.reserve(main_ids.size());
    for (uint32_t id : main_ids) {
        CardInst c; c.id = id; b.deck.push_back(c);
    }
    b.extra.reserve(extra_ids.size());
    for (uint32_t id : extra_ids) {
        CardInst c; c.id = id; b.extra.push_back(c);
    }
}

void StartHandTest(const std::vector<uint32_t>& main_ids,
                   const std::vector<uint32_t>& extra_ids,
                   bool no_opponent, bool no_shuffle, int hand_size) {
    g_state = State{};
    g_state.no_opponent = no_opponent;
    g_state.active_test = true;
    g_state.turn = 1;
    g_state.active = 0;

    // Player 0 (you) — fill from the deck.
    FillDeck(g_state.players[0], main_ids, extra_ids);
    if (!no_shuffle) Shuffle(0);
    Draw(0, hand_size);

    // Player 1 (opponent) — in hand-test we mirror the same deck so the field
    // looks populated, unless "no opponent" is set.
    if (!no_opponent) {
        FillDeck(g_state.players[1], main_ids, extra_ids);
        if (!no_shuffle) Shuffle(1);
        Draw(1, hand_size);
    }
}

// ── Engine-driven updates ────────────────────────────────────────────────────

static void SeedFoilPools(const std::vector<uint32_t>* seat_ids[2][2]);

void EngineReset(bool no_opponent,
                 const std::vector<uint32_t>& p0_main,
                 const std::vector<uint32_t>& p0_extra,
                 const std::vector<uint32_t>& p1_main,
                 const std::vector<uint32_t>& p1_extra,
                 bool is_test) {
    g_state = State{};
    g_state.no_opponent = no_opponent;
    g_state.active_test  = is_test;
    // Start with NO phase (0), not the struct's MAIN1 default. The engine reports
    // the real opening phase (Draw → Standby → Main1) over the next frames; leaving
    // the default MAIN1 here made the UI log a phantom "MP1" from before the duel
    // actually began (and carry the previous duel's phase into the new log).
    g_state.phase = 0;
    g_pending_materials.clear();
    g_state.turn   = 1;
    g_state.active = 0;
    g_state.players[0].life = 8000;
    g_state.players[1].life = 8000;

    auto seed = [](Board& b, const std::vector<uint32_t>& main,
                   const std::vector<uint32_t>& extra) {
        b.deck.clear();  b.extra.clear();
        for (uint32_t id : main)  { CardInst c; c.id = id; c.face_up = false; b.deck.push_back(c); }
        for (uint32_t id : extra) { CardInst c; c.id = id; c.face_up = false; b.extra.push_back(c); }
    };
    seed(g_state.players[0], p0_main, p0_extra);
    if (!no_opponent) seed(g_state.players[1], p1_main, p1_extra);
    static const std::vector<uint32_t> kNone;
    const std::vector<uint32_t>* seat_ids[2][2] = {
        { &p0_main, &p0_extra },
        { no_opponent ? &kNone : &p1_main, no_opponent ? &kNone : &p1_extra } };
    SeedFoilPools(seat_ids);
}

void RegisterDeckFoils(const std::vector<uint32_t>& ids, const std::vector<std::string>& keys) {
    FoilDeck d;
    d.ids = ids;
    d.foil.resize(ids.size(), 0);
    bool any = false;
    for (size_t i = 0; i < ids.size() && i < keys.size(); ++i) {
        d.foil[i] = (int16_t)foils::Find(keys[i]);
        any |= d.foil[i] > 0;
    }
    if (any) g_foil_decks.push_back(std::move(d));
}

void ClearDeckFoils() { g_foil_decks.clear(); }

int FoilFor(int player, const CardInst& c) {
    if (c.foil >= 0) return c.foil;
    if (player < 0 || player > 1 || c.id == 0) return 0;
    // KAIDAN_DEV_DUEL_FOIL=<key> foils every card in a dev duel with that sheet,
    // or "all" deals the sheets out by card id, so foils can be looked at on a
    // full board without building foiled decks first.
    static const char* dev_foil = std::getenv("KAIDAN_DEV_DUEL_FOIL");
    if (dev_foil && *dev_foil) {
        const int n = (int)foils::List().size();
        const int f = std::strcmp(dev_foil, "all") == 0 && n > 0 ? 1 + (int)(c.id % (uint32_t)n)
                                                                 : foils::Find(dev_foil);
        const_cast<CardInst&>(c).foil = (int16_t)f;
        return f;
    }
    int16_t f = 0;
    auto it = g_foil_pool[player].find(c.id);
    if (it != g_foil_pool[player].end() && !it->second.empty()) {
        f = it->second.front();
        it->second.pop_front();
    }
    // The board's cards are this module's own state; the draw sites only hold
    // them const because drawing should not change them. Deciding the foil once
    // is the exception, and it lives here so it is made in exactly one place.
    const_cast<CardInst&>(c).foil = f;
    return f;
}

// Fill both seats' pools from the registered decks (see RegisterDeckFoils).
static void SeedFoilPools(const std::vector<uint32_t>* seat_ids[2][2]) {
    g_foil_pool[0].clear();
    g_foil_pool[1].clear();
    if (g_foil_decks.empty()) return;
    std::vector<bool> used(g_foil_decks.size(), false);
    for (int p = 0; p < 2; ++p) {
        std::unordered_map<uint32_t, int> have;
        size_t total = 0;
        for (int k = 0; k < 2; ++k)
            for (uint32_t id : *seat_ids[p][k]) { ++have[id]; ++total; }
        if (total == 0) continue;
        int best = -1; size_t best_n = 0;
        for (size_t r = 0; r < g_foil_decks.size(); ++r) {
            if (used[r]) continue;
            std::unordered_map<uint32_t, int> left = have;
            size_t n = 0;
            for (uint32_t id : g_foil_decks[r].ids) {
                auto it = left.find(id);
                if (it != left.end() && it->second > 0) { --it->second; ++n; }
            }
            if (n > best_n) { best_n = n; best = (int)r; }
        }
        // At least half the seat's cards, so a stray registration never paints
        // an unrelated deck.
        if (best < 0 || best_n * 2 < total) continue;
        used[(size_t)best] = true;
        const FoilDeck& d = g_foil_decks[(size_t)best];
        for (size_t i = 0; i < d.ids.size(); ++i)
            g_foil_pool[p][d.ids[i]].push_back(d.foil[i]);
        for (auto& kv : g_foil_pool[p])
            std::shuffle(kv.second.begin(), kv.second.end(), g_rng);
    }
}

void EngineDraw(int player, uint32_t card_id) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    // Remove one matching card from the deck pile (so its count drops), then add
    // it to the hand. If not found (shouldn't happen), still add to hand.
    auto it = std::find_if(b.deck.begin(), b.deck.end(),
                           [&](const CardInst& c){ return c.id == card_id; });
    int16_t drawn_foil = -1;
    if (it != b.deck.end())      { drawn_foil = it->foil; b.deck.erase(it); }
    else if (!b.deck.empty()) {
        // A deck we only know the size of (a spectator's, a tag partner's after a
        // swap) is id-0 placeholders, possibly mixed with a known card that was
        // shuffled back in. Take a placeholder, so the known card stays known;
        // only when there is none does the top entry go.
        auto ph = std::find_if(b.deck.rbegin(), b.deck.rend(),
                               [](const CardInst& c){ return c.id == 0; });
        if (ph != b.deck.rend()) b.deck.erase(std::next(ph).base());
        else                     b.deck.pop_back();
    }
    CardInst c; c.id = card_id; c.face_up = true; c.known = true;
    c.foil = drawn_foil;
    b.hand.push_back(c);
}

void EngineTagSwap(int player, const std::vector<CardInst>& new_hand,
                   const std::vector<CardInst>& new_extra, int deck_count) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    b.hand  = new_hand;
    b.extra = new_extra;
    // The incoming partner's main Deck is face-down, so only its size is known —
    // rebuild it as that many placeholder cards so the pile count is right. Drawing
    // pops the top placeholder (see EngineDraw), keeping the count correct.
    if (deck_count < 0) deck_count = 0;
    b.deck.assign((size_t)deck_count, CardInst{});
}

void EngineSeedHiddenPiles(int player, int deck_count, int extra_count) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    deck_count  = std::max(0, std::min(deck_count, 200));
    extra_count = std::max(0, std::min(extra_count, 100));
    CardInst back; back.face_up = false;   // CardInst defaults to face-up
    b.deck.assign((size_t)deck_count, back);
    b.extra.assign((size_t)extra_count, back);
}

void EngineSetLife(int player, int life) {
    if (player < 0 || player > 1) return;
    g_state.players[player].life = life;
}

// Battle log tags of the cards lifted off the board and not yet put down again.
static std::vector<std::pair<uint32_t, uint32_t>> g_tags_moving;
// Monsters on their way to another Monster Zone, with the cards they have under them.
static std::vector<CardInst> g_hosts_moving;
void EngineBeginMove() { g_tags_moving.clear(); g_hosts_moving.clear(); }

int EngineRemoveAt(int player, int location, int sequence, uint32_t card_id) {
    if (player < 0 || player > 1) return -1;
    int removed_foil = -1;
    auto lift = [&](const CardInst& c) {
        removed_foil = c.foil;
        if (c.log_tag) g_tags_moving.push_back({ card_id, c.log_tag });
        if (location == ELOC_MZONE && (!c.overlays.empty() || !c.astralay.empty())) g_hosts_moving.push_back(c);
    };
    Board& b = g_state.players[player];
    // Remove the EXACT instance at `sequence` when we can. Piles routinely hold
    // duplicates, and erasing the first card matching the code removed the WRONG
    // copy — e.g. Special Summoning the 3rd Extra Deck copy of a card visibly
    // removed the 1st, so it always looked like the top one was summoned. The id
    // check keeps this safe if a pile's order ever drifts from the core's
    // sequence; it then falls back to the old code scan.
    auto rm_first = [&](std::vector<CardInst>& v){
        if (sequence >= 0 && (size_t)sequence < v.size() && v[(size_t)sequence].id == card_id) {
            lift(v[(size_t)sequence]);
            v.erase(v.begin() + sequence);
            return;
        }
        auto it = std::find_if(v.begin(), v.end(),
                               [&](const CardInst& c){ return c.id == card_id; });
        if (it != v.end()) { lift(*it); v.erase(it); return; }
        // Not in the pile by code. A pile we were only told the SIZE of (a
        // spectator's Deck / Extra Deck, a tag partner's Deck) is made of id-0
        // placeholders, and the card that just left was one of them: take one
        // out so the count stays right. Prefer the one at `sequence`.
        if (location != ELOC_DECK && location != ELOC_EXTRA) return;
        if (sequence >= 0 && (size_t)sequence < v.size() && v[(size_t)sequence].id == 0) {
            v.erase(v.begin() + sequence);
            return;
        }
        for (size_t i = v.size(); i-- > 0;)
            if (v[i].id == 0) { v.erase(v.begin() + (std::ptrdiff_t)i); return; }
    };
    // Same "exact instance first, code scan second" shape as rm_first above, but
    // for the fixed field slots. The fallback is the important half and it was
    // missing: every branch below used to be a bare `if (id matches) clear`, with
    // NO else — so the moment the core's sequence disagreed with where we think a
    // card sits (a Trap Monster that Special Summons itself out of the GY is a
    // good way to get there: it changes location AND type mid-resolution, and the
    // zone it vacates is reported by a different sequence than the one it was
    // placed at), the removal silently did nothing and the card was stranded in
    // the zone. A stranded card still draws and still answers hover with its own
    // name, which is exactly the "this zone is showing the wrong card's name"
    // symptom. Scanning the whole location for the passcode costs at most 8
    // comparisons and can only ever remove a card the core has already told us
    // has left this location.
    auto rm_zone = [&](CardInst* exact, CardInst** all, int n) {
        if (exact && exact->id == card_id) { lift(*exact); *exact = CardInst{}; return; }
        for (int i = 0; i < n; ++i)
            if (all[i]->id == card_id) { lift(*all[i]); *all[i] = CardInst{}; return; }
    };
    switch (location) {
        case ELOC_MZONE: {
            CardInst* zs[7] = { &b.monster[0], &b.monster[1], &b.monster[2],
                                &b.monster[3], &b.monster[4],
                                &b.extra_mon[0], &b.extra_mon[1] };
            CardInst* exact = nullptr;
            if (sequence >= 0 && sequence < Board::kMonsterZones) exact = &b.monster[sequence];
            else if (sequence >= 5 && sequence < 7)               exact = &b.extra_mon[sequence-5];
            rm_zone(exact, zs, 7);
            break;
        }
        case ELOC_SZONE: {
            CardInst* zs[8] = { &b.spell[0], &b.spell[1], &b.spell[2], &b.spell[3],
                                &b.spell[4], &b.field, &b.pzone[0], &b.pzone[1] };
            CardInst* exact = nullptr;
            if (sequence >= 0 && sequence < Board::kSpellZones) exact = &b.spell[sequence];
            else if (sequence == 5)                             exact = &b.field;
            else if (sequence == 6 || sequence == 7)            exact = &b.pzone[sequence-6];
            rm_zone(exact, zs, 8);
            break;
        }
        case ELOC_FZONE:
            if (b.field.id == card_id) { lift(b.field); b.field = CardInst{}; }
            break;
        case ELOC_HAND:   rm_first(b.hand);   break;
        case ELOC_GRAVE:  rm_first(b.grave);  break;
        case ELOC_REMOVED:rm_first(b.banish); break;
        case ELOC_DECK:   rm_first(b.deck);   break;
        case ELOC_EXTRA:  rm_first(b.extra);  break;
        case 0:
            // Just created (a Token): it was nowhere before. The scan below would
            // take another Token with the same passcode off the field instead.
            break;
        default:
            // Unknown previous location: fall back to a code scan as a safety net.
            EngineRemoveFromZones(player, card_id);
            break;
    }
    return removed_foil;
}

void EngineFlipFaceUp(int player, int location, int sequence) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    // Revealed → face-up AND permanently known (see CardInst::known).
    auto flip = [](CardInst& c){ if (c.id != 0) { c.face_up = true; c.known = true; } };
    switch (location) {
        case ELOC_MZONE:
            if (sequence >= 0 && sequence < Board::kMonsterZones) flip(b.monster[sequence]);
            else if (sequence >= 5 && sequence < 7) flip(b.extra_mon[sequence-5]);
            break;
        case ELOC_SZONE:
            if (sequence >= 0 && sequence < Board::kSpellZones) flip(b.spell[sequence]);
            else if (sequence == 5) flip(b.field);
            else if (sequence == 6 || sequence == 7) flip(b.pzone[sequence-6]);
            break;
        case ELOC_FZONE: flip(b.field); break;
        default: break;
    }
}

// Identity becomes public; the card stays exactly as it is on the board.
// See the header for why this is not EngineFlipFaceUp with a flag.
void EngineMarkHandPublic(int player, int sequence) {
    if (player < 0 || player > 1) return;
    auto& h = g_state.players[player].hand;
    if (h.empty()) return;
    if (sequence < 0) { h.back().pub = true; return; }
    if (sequence < (int)h.size()) h[(size_t)sequence].pub = true;
}

void EngineMarkKnown(int player, int location, int sequence) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    // `known` only, and only ON. face_up, defense and position are untouched: a
    // confirmed Set card is still a Set card.
    auto mark = [](CardInst& c){ if (c.id != 0) c.known = true; };
    switch (location & 0x7F) {          // the overlay bit rides along on this byte
        case ELOC_MZONE:
            if (sequence >= 0 && sequence < Board::kMonsterZones) mark(b.monster[sequence]);
            else if (sequence >= 5 && sequence < 7) mark(b.extra_mon[sequence-5]);
            break;
        case ELOC_SZONE:
            if (sequence >= 0 && sequence < Board::kSpellZones) mark(b.spell[sequence]);
            else if (sequence == 5) mark(b.field);
            else if (sequence == 6 || sequence == 7) mark(b.pzone[sequence-6]);
            break;
        case ELOC_FZONE: mark(b.field); break;
        default: break;
    }
}

// Overwrite JUST the passcode of the card at a zone, leaving face_up/defense/etc.
// untouched. Used to resync a Set card's identity after the core internally
// reshuffles which physical zone holds which card (MSG_SHUFFLE_SET_CARD) — the
// shuffle message itself carries no new-mapping info, so the caller re-queries the
// core directly (OCG_DuelQuery) and pushes the ground truth back in here. A card_id
// of 0 clears the slot's identity display without otherwise touching it.
void EngineSetCardCode(int player, int location, int sequence, uint32_t card_id) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    // Rebinding a zone has to drop the per-card facts that were true of the
    // previous occupant, or they silently transfer to whatever lands here. This
    // runs for MSG_SHUFFLE_SET_CARD, which permutes which zone holds which Set
    // card: without the reset, a Trap Set this turn can shuffle into the slot of
    // one Set two turns ago and inherit its "you can use this" reading, and the
    // older Trap inherits the wash — until the next field refresh corrects both.
    //
    // kact_flags and negated are cleared UNCONDITIONALLY, not just when the
    // passcode changes. Shuffling Set cards happens precisely when a player Set
    // several at once, and multiple copies of the same trap are routine — two
    // copies swapping zones leaves c.id == card_id while still being different
    // physical cards, which is exactly the case a passcode test cannot see.
    // Clearing costs nothing: both fields are rewritten from the core by the
    // next RefreshFieldStats, so the worst case is one frame of "no opinion".
    //
    // hint_descs is different and IS gated on the passcode: it is only ever
    // written from MSG_CARD_HINT and is never re-derived from a query, so
    // clearing it throws information away for good. Gating means a same-passcode
    // swap can carry a hint to the wrong copy — the lesser of the two evils,
    // since the alternative loses the hint outright.
    // `known` is cleared for a FACE-DOWN occupant, and that is the point of the
    // whole message rather than a detail of it (round 252). MSG_SHUFFLE_SET_CARD
    // exists precisely so nobody can tell which Set card is which afterwards —
    // the core randomises the mapping and refuses to say what it did. Carrying
    // `known` across the rebind broke that in both directions at once: a card the
    // opponent had revealed (Duel.ConfirmCards) passed its public status to
    // whatever unknown card shuffled into its zone, so the previewer showed the
    // NEW card's face, and the genuinely-known card landed in a zone flagged
    // unknown and went dark. Set one trap, reveal it, then Set a second: the
    // shuffle handed the first card's "you may look at this" to the second.
    //
    // Only face-down cards, so a face-up continuous Spell in one of the re-queried
    // zones keeps its `known` — irrelevant while it is face-up (LocalCanSee
    // short-circuits on face_up) but not irrelevant later, when an effect Sets it
    // face-down and it is supposed to stay public because everyone watched it.
    auto setid = [&](CardInst& c){
        if (c.id == 0) return;
        c.kact_flags = 0;          // core's QUERY_KAIDAN_ACT verdict
        c.negated    = false;      // STATUS_DISABLED / STATUS_FORBIDDEN
        if (!c.face_up) c.known = false;   // the shuffle is the forgetting
        if (c.id != card_id) { c.hint_descs.clear(); c.foil = -1; }
        if (!c.face_up || c.id != card_id) c.log_tag = 0;
        c.id = card_id;
    };
    switch (location & 0x7F) {   // the overlay bit rides along on this byte
        case ELOC_MZONE:
            if (sequence >= 0 && sequence < Board::kMonsterZones) setid(b.monster[sequence]);
            else if (sequence >= 5 && sequence < 7) setid(b.extra_mon[sequence-5]);
            break;
        case ELOC_SZONE:
            if (sequence >= 0 && sequence < Board::kSpellZones) setid(b.spell[sequence]);
            else if (sequence == 5) setid(b.field);
            else if (sequence == 6 || sequence == 7) setid(b.pzone[sequence-6]);
            break;
        case ELOC_FZONE: setid(b.field); break;
        default: break;
    }
}

// Apply a battle-position change (MSG_POS_CHANGE) to the card at a zone. `pos` is
// the core POS_* bitfield: FACEUP_ATTACK 0x1, FACEDOWN_ATTACK 0x2, FACEUP_DEFENSE
// 0x4, FACEDOWN_DEFENSE 0x8. We translate that into our face_up / defense flags so
// the on-field art rotates (DEF) or hides (face-down) immediately.
void EngineSetPosition(int player, int location, int sequence, int pos) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    bool face_up = (pos & 0x05) != 0;   // FACEUP_ATTACK | FACEUP_DEFENSE
    // Only a monster zone has a defense position (EnginePlaceCard keeps the same
    // rule). A card activated in a Spell/Trap Zone is flipped to plain POS_FACEUP,
    // which carries the defense bit too: a monster Set there as a Trap turned
    // sideways for a moment before it Summoned itself.
    bool defense = location == ELOC_MZONE && (pos & 0x0C) != 0;   // FACEUP_DEFENSE | FACEDOWN_DEFENSE
    // face_up flips both ways; `known` only ever latches ON — a monster Set
    // face-down by an effect was public a moment ago and stays known.
    auto apply = [&](CardInst& c){ if (c.id != 0) { c.face_up = face_up; c.defense = defense;
                                                    if (face_up) c.known = true; } };
    switch (location) {
        case ELOC_MZONE:
            if (sequence >= 0 && sequence < Board::kMonsterZones) apply(b.monster[sequence]);
            else if (sequence >= 5 && sequence < 7) apply(b.extra_mon[sequence-5]);
            break;
        case ELOC_SZONE:
            if (sequence >= 0 && sequence < Board::kSpellZones) apply(b.spell[sequence]);
            else if (sequence == 5) apply(b.field);
            else if (sequence == 6 || sequence == 7) apply(b.pzone[sequence-6]);
            break;
        case ELOC_FZONE: apply(b.field); break;
        default: break;
    }
}

// Resolve a writable CardInst* for a field zone (monster / extra-monster / S-T /
// field-spell / pendulum). Returns nullptr for pile locations (hand/GY/…), which
// don't carry client hints in practice. `location` may include the overlay bit.
static CardInst* CardAtZone(Board& b, int location, int sequence) {
    switch (location & 0x7F) {
        case ELOC_MZONE:
            if (sequence >= 0 && sequence < Board::kMonsterZones) return &b.monster[sequence];
            if (sequence >= 5 && sequence < 7)                    return &b.extra_mon[sequence-5];
            break;
        case ELOC_SZONE:
            if (sequence >= 0 && sequence < Board::kSpellZones) return &b.spell[sequence];
            if (sequence == 5)                                  return &b.field;
            if (sequence == 6 || sequence == 7)                 return &b.pzone[sequence-6];
            break;
        case ELOC_FZONE: return &b.field;
        default: break;
    }
    return nullptr;
}

// Empty a field zone outright — see the header for why this exists alongside
// EngineRemoveAt. Deliberately unconditional: the caller is the field query, which
// is authoritative about what the core actually has in that zone.
void EngineClearZone(int player, int location, int sequence) {
    if (player < 0 || player > 1) return;
    CardInst* c = CardAtZone(g_state.players[player], location, sequence);
    if (!c || c->id == 0) return;      // already empty: nothing to do, no churn
    *c = CardInst{};
}

// Attach a client-hint description (MSG_CARD_HINT / CHINT_DESC_ADD) to the card at
// a field zone. Resolved to text for the hover panel via strings::GetDesc.
void EngineAddCardHint(int player, int location, int sequence, uint64_t desc) {
    if (player < 0 || player > 1 || desc == 0) return;
    CardInst* c = CardAtZone(g_state.players[player], location, sequence);
    if (!c || c->id == 0) return;
    for (uint64_t d : c->hint_descs) if (d == desc) return;   // no duplicates
    c->hint_descs.push_back(desc);
}
// Remove a client-hint description (CHINT_DESC_REMOVE) from the card at a zone.
void EngineRemoveCardHint(int player, int location, int sequence, uint64_t desc) {
    if (player < 0 || player > 1) return;
    CardInst* c = CardAtZone(g_state.players[player], location, sequence);
    if (!c) return;
    for (size_t i = 0; i < c->hint_descs.size(); ++i)
        if (c->hint_descs[i] == desc) { c->hint_descs.erase(c->hint_descs.begin()+i); return; }
}

// Return a pointer to the monster CardInst at a given zone sequence (handles the
// main 5 zones and the two extra-monster zones), or nullptr.
static CardInst* MonsterAt(Board& b, int sequence) {
    if (sequence >= 0 && sequence < Board::kMonsterZones) return &b.monster[sequence];
    if (sequence >= 5 && sequence < 7)                     return &b.extra_mon[sequence-5];
    return nullptr;
}

// Attach an Xyz material (overlay unit) to the monster at the given zone. If no
// monster occupies that zone yet (summon in progress), park it as pending.
// When `overlay_is_group` is set, the sequence is an overlay-GROUP id rather than
// a field zone, so we ALWAYS park as pending — even if a monster currently sits
// at that field seq (it may be another material that simply hasn't moved into the
// group yet; treating it as the host would attach the material to the wrong card
// and then lose it when that card leaves the zone).
void EngineAttachMaterial(int player, int host_sequence, uint32_t material_id,
                          bool overlay_is_group) {
    if (player < 0 || player > 1) return;
    if (!overlay_is_group) {
        CardInst* host = MonsterAt(g_state.players[player], host_sequence);
        if (host && host->id != 0) { host->overlays.push_back(material_id); return; }
    }
    PendingMaterials* pm = FindPending(player, host_sequence);
    if (!pm) { g_pending_materials.push_back({player, host_sequence, {}}); pm = &g_pending_materials.back(); }
    pm->mats.push_back(material_id);
}

// Detach an Xyz material from the monster at the given zone (removes one copy).
void EngineDetachMaterial(int player, int host_sequence, uint32_t material_id) {
    if (player < 0 || player > 1) return;
    CardInst* host = MonsterAt(g_state.players[player], host_sequence);
    if (host) {
        for (size_t i = 0; i < host->overlays.size(); ++i)
            if (host->overlays[i] == material_id) {
                host->overlays.erase(host->overlays.begin() + i);
                return;
            }
    }
    // Also try pending pools (rare).
    PendingMaterials* pm = FindPending(player, host_sequence);
    if (pm) {
        for (size_t i = 0; i < pm->mats.size(); ++i)
            if (pm->mats[i] == material_id) { pm->mats.erase(pm->mats.begin()+i); return; }
    }
}

// Kaidan custom: attach / detach an Astralay material (dormant Astral) to the
// monster at a zone. Its own pile, kept separate from Xyz overlays. Astralay
// materials always attach to a monster already on the field (never a group).
void EngineAttachAstralay(int player, int host_sequence, uint32_t material_id) {
    if (player < 0 || player > 1) return;
    CardInst* host = MonsterAt(g_state.players[player], host_sequence);
    if (host && host->id != 0) host->astralay.push_back(material_id);
}
void EngineDetachAstralay(int player, int host_sequence, uint32_t material_id) {
    if (player < 0 || player > 1) return;
    CardInst* host = MonsterAt(g_state.players[player], host_sequence);
    if (!host) return;
    for (size_t i = 0; i < host->astralay.size(); ++i)
        if (host->astralay[i] == material_id) {
            host->astralay.erase(host->astralay.begin() + i);
            return;
        }
}

// When a monster lands in a zone, flush any pending materials parked under the
// overlay group `ovseq` onto it. Called from EnginePlaceCard for monsters.
void EngineFlushPendingMaterials(int player, int ovseq, int field_sequence) {
    if (player < 0 || player > 1) return;
    PendingMaterials* pm = FindPending(player, ovseq);
    if (!pm || pm->mats.empty()) return;
    CardInst* host = MonsterAt(g_state.players[player], field_sequence);
    if (!host || host->id == 0) return;
    for (uint32_t m : pm->mats) host->overlays.push_back(m);
    pm->mats.clear();
}

// Snapshot of every material currently parked in an overlay group (i.e. its Xyz
// host hasn't landed yet). The UI keeps these visible as frozen cards at their
// origin zones — EdoPro-style — instead of letting them vanish for the paced
// window between "material left its zone" and "host arrived".
void GetPendingMaterials(std::vector<std::pair<int, uint32_t>>& out) {
    out.clear();
    for (const auto& pm : g_pending_materials)
        for (uint32_t m : pm.mats) out.emplace_back(pm.player, m);
}

void EngineSetTurn(int active_player, int turn_number) {
    if (active_player < 0 || active_player > 1) return;
    g_state.active = active_player;
    g_state.turn   = turn_number;
}

void EngineSetPhase(int phase) {
    g_state.phase = phase;
}

// ── Card placement (MSG_MOVE) ────────────────────────────────────────────────

// Position flags from the core: 0x1 FACEUP_ATK, 0x2 FACEDOWN_ATK? Actually the
// core uses: POS_FACEUP_ATTACK=0x1, POS_FACEDOWN_ATTACK=0x2, POS_FACEUP_DEF=0x4,
// POS_FACEDOWN_DEF=0x8. FACEDOWN = 0x2|0x8 = 0xA; DEFENSE = 0x4|0x8 = 0xC.
static void ApplyPosition(CardInst& c, int position) {
    bool face_down = (position & 0x0A) != 0;   // facedown attack or defense
    bool defense   = (position & 0x0C) != 0;   // faceup or facedown defense
    c.face_up = !face_down;
    if (!face_down) c.known = true;
    c.defense = defense;
}

void EngineClearField() {
    for (int p = 0; p < 2; ++p) {
        Board& b = g_state.players[p];
        for (int i = 0; i < Board::kMonsterZones; ++i) b.monster[i] = CardInst{};
        for (int i = 0; i < Board::kSpellZones;   ++i) b.spell[i]   = CardInst{};
        for (int i = 0; i < Board::kExtraMonster; ++i) b.extra_mon[i] = CardInst{};
        b.field = CardInst{};
        b.pzone[0] = CardInst{}; b.pzone[1] = CardInst{};
        b.hand.clear();
        b.grave.clear();
        b.banish.clear();
        // deck and extra piles are intentionally preserved.
    }
}

void EngineRemoveFromZones(int player, uint32_t card_id) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    auto rm_vec = [&](std::vector<CardInst>& v){
        auto it = std::find_if(v.begin(), v.end(),
                               [&](const CardInst& c){ return c.id == card_id; });
        if (it != v.end()) { v.erase(it); return true; }
        return false;
    };
    if (rm_vec(b.hand) || rm_vec(b.grave) || rm_vec(b.banish) ||
        rm_vec(b.deck) || rm_vec(b.extra)) return;
    auto rm_slot = [&](CardInst* arr, int n){
        for (int i=0;i<n;++i) if (arr[i].id==card_id) { arr[i]=CardInst{}; return true; }
        return false;
    };
    if (rm_slot(b.monster, Board::kMonsterZones)) return;
    if (rm_slot(b.spell,   Board::kSpellZones))   return;
    if (rm_slot(b.extra_mon, Board::kExtraMonster)) return;
    if (b.field.id == card_id) b.field = CardInst{};
}

void EnginePlaceCard(int player, uint32_t card_id, int location,
                     int sequence, int position, int foil) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    // NOTE: `known` deliberately starts FALSE here and is granted only by
    // ApplyPosition (face-up positions) or by the per-location branches below.
    // It used to be seeded true, which quietly defeated the entire visibility
    // system: `known` latches ON and never off (ApplyPosition, EngineSetPosition),
    // and LocalCanSee() in screen_duel.cpp tests `if (c.known) return true;`
    // BEFORE it ever reaches the `controller == LocalSeat()` ownership test. So
    // every card the core placed — including a card your OPPONENT Set face-down
    // from their hand — arrived pre-marked as public and the previewer happily
    // showed you its real face. Starting false makes the face-down path fall
    // through to the ownership test, which is what it was always meant to do.
    CardInst c; c.id = card_id; c.face_up = true; c.defense = false;
    c.foil = (int16_t)(foil < 0 ? -1 : foil);
    for (size_t i = 0; i < g_tags_moving.size(); ++i)
        if (g_tags_moving[i].first == card_id) {
            const bool hidden = location == ELOC_HAND || location == ELOC_DECK || (location != ELOC_GRAVE && (position & 0xA) != 0);
            if (!hidden) c.log_tag = g_tags_moving[i].second;
            g_tags_moving.erase(g_tags_moving.begin() + (std::ptrdiff_t)i);
            break;
        }
    ApplyPosition(c, position);
    // "Defense" (sideways) only ever applies in a monster zone. If a monster
    // leaves the field or moves elsewhere — e.g. becomes an equip card in the
    // Spell/Trap zone, goes to the GY, hand, banishment — it must render upright
    // again, even if the core still reports a defense position bit.
    if (location != ELOC_MZONE) c.defense = false;
    else for (size_t i = 0; i < g_hosts_moving.size(); ++i)
        if (g_hosts_moving[i].id == card_id) {     // the core only tells of the monster itself
            c.overlays = g_hosts_moving[i].overlays;
            c.astralay = g_hosts_moving[i].astralay;
            g_hosts_moving.erase(g_hosts_moving.begin() + (std::ptrdiff_t)i);
            break;
        }

    switch (location) {
        case ELOC_MZONE:
            if (sequence >= 0 && sequence < Board::kMonsterZones)
                b.monster[sequence] = c;
            else if (sequence >= 5 && sequence < 7)           // extra monster zones
                b.extra_mon[sequence - 5] = c;
            break;
        case ELOC_SZONE:
            if (sequence >= 0 && sequence < Board::kSpellZones)
                b.spell[sequence] = c;
            else if (sequence == 5)   // S/T zone seq 5 IS the Field Spell zone
                b.field = c;
            else if (sequence == 6 || sequence == 7)   // pendulum zones (left/right)
                b.pzone[sequence - 6] = c;
            break;
        case ELOC_FZONE:
            b.field = c;
            break;
        case ELOC_HAND:
            // Your OWN hand is face-up to you, the other seat's is hidden. This
            // used to read `player == 0`, which is only right for Solo/Host — a
            // LAN GUEST is seat 1, so the comparison handed the guest the HOST's
            // hand as public and hid the guest's own from itself.
            c.face_up = (player == engine::LocalSeat());
            c.known   = c.face_up;
            b.hand.push_back(c);
            break;
        case ELOC_GRAVE:
            c.face_up = true;
            c.known   = true;          // the GY is public to both players
            b.grave.push_back(c);
            break;
        case ELOC_REMOVED:
            // Banishment can be face-down, so ApplyPosition's verdict stands.
            b.banish.push_back(c);
            break;
        case ELOC_EXTRA:
            // Face-down and NOT public: the Extra Deck is private to its owner.
            // LocalCanSee falls through to the ownership test, so you still see
            // your own. Cleared explicitly because ApplyPosition may have granted
            // `known` from a face-up position flag before we got here.
            //
            // EXCEPT a face-up Pendulum: it sits in the Extra Deck face-up and is
            // public to everyone, spectators included. Only an explicit face-up
            // position counts; a bare 0 stays face-down.
            c.face_up = (position & 0x5) != 0 && (position & 0xA) == 0;
            c.known   = c.face_up;
            // `sequence` is the card's TRUE final index in the core's list —
            // see the ELOC_DECK comment just below, which is the reported bug;
            // this branch has the identical latent defect (ocgcore's field.cpp
            // add_card() inserts BEFORE the pendulum tail — list_extra.end() -
            // extra_p_count — when pendulum cards already occupy the end of the
            // Extra Deck, not always at the back) and gets the identical fix
            // for the same reason, even though nobody has hit it yet: a plain
            // push_back only reproduces "goes to the very end" correctly.
            if (sequence >= 0 && sequence <= (int)b.extra.size())
                b.extra.insert(b.extra.begin() + sequence, c);
            else
                b.extra.push_back(c);   // defensive: out-of-range still lands somewhere
            break;
        case ELOC_DECK:
            c.face_up = false;
            c.known   = false;
            // Shuffled in: no longer this particular copy. Its foil goes back
            // to the pool for the next copy of the card that comes out.
            if (c.foil >= 0 && card_id) g_foil_pool[player][card_id].push_back(c.foil);
            c.foil = -1;
            // `sequence` here is NOT a request code — it's the card's TRUE
            // final index in ocgcore's list_main after the move already
            // happened (field.cpp's add_card sets pcard->current.sequence to
            // list_main.size()-1 for a card returned to the TOP, but INSERTS
            // AT THE FRONT — index 0 — for the BOTTOM case and renumbers
            // every other card up by one). A blind push_back only reproduces
            // the "top" case correctly: a card sent to the BOTTOM of the deck
            // landed at the wrong end of this client's own mirror instead,
            // permanently shifting every deck-browse position relative to the
            // core's real order from that point on. That's the reported bug —
            // "an effect procs in the deck and the card/sequence shown for
            // effect selection wasn't the correct card" — the pile browser's
            // own (location, sequence) matching (see ChainOptionAt/
            // ChainOptionInLocation and RenderPileBrowser's pile_seq mapping
            // in duel_engine.cpp/screen_duel.cpp) was already exact-matching
            // correctly; it was matching against a deck whose card-to-slot
            // mapping had already drifted from the core's true one. Inserting
            // at `sequence`, exactly like the MZONE/SZONE branches above use
            // it as a literal slot index, reproduces the core's actual
            // placement instead of assuming "always append". (Removal is
            // unaffected — EngineRemoveAt already verifies the id at the
            // expected position before trusting it and falls back to a full
            // scan otherwise, so it was never able to remove the wrong card;
            // it just couldn't fix the shape of an already-drifted list.)
            if (sequence >= 0 && sequence <= (int)b.deck.size())
                b.deck.insert(b.deck.begin() + sequence, c);
            else
                b.deck.push_back(c);   // defensive: out-of-range still lands somewhere
            break;
        default:
            break;   // overlay/pendulum handled later
    }
}

void EngineSetMonsterLive(int player, int seq,
                          uint32_t code, uint32_t type, uint32_t attr, uint32_t race,
                          int level, int link,
                          int cur_atk, int cur_def, int base_atk, int base_def) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    CardInst* c = nullptr;
    if (seq >= 0 && seq < Board::kMonsterZones)      c = &b.monster[seq];
    else if (seq >= 5 && seq < 7)                    c = &b.extra_mon[seq - 5];
    if (!c || c->id == 0) return;
    // A face-down monster has NO live identity. The core happily answers a zone
    // query with the true code for a Set monster, and DrawHoverMeta prefers
    // cur_code over id (`lcode = c.cur_code ? c.cur_code : c.id`), so writing it
    // here leaked the name of every Set monster on the opponent's board. Only
    // the identity fields are blanked — the stat fields are left alone because
    // nothing reads them for a face-down card and clearing them would make an
    // atk/def of 0 flash when the card is flipped. EngineSetSpellLive has had
    // this same guard from the start; the monster path simply never got it.
    if (!c->face_up) {
        c->cur_code = 0; c->cur_type = 0; c->cur_attr = 0; c->cur_race = 0;
        c->cur_level = -1; c->cur_link = -1;   // -1 is this struct's "unknown"
        return;
    }
    c->cur_code = code; c->cur_type = type; c->cur_attr = attr; c->cur_race = race;
    c->cur_level = level; c->cur_link = link;
    c->cur_atk = cur_atk; c->cur_def = cur_def;
    c->base_atk = base_atk; c->base_def = base_def;
}

// Live name + type for a Spell/Trap zone card (no monster stats). seq 0-4 are the
// S/T zones, seq 5 is the field zone. Only face-up cards get a live identity so a
// face-down set card is never revealed through the preview.
void EngineSetSpellLive(int player, int seq, uint32_t code, uint32_t type,
                        int lscale, int rscale) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    CardInst* c = nullptr;
    if (seq >= 0 && seq < Board::kSpellZones) c = &b.spell[seq];
    else if (seq == 5)                        c = &b.field;
    else if (seq == 6 || seq == 7)            c = &b.pzone[seq - 6];
    if (!c || c->id == 0) return;
    if (!c->face_up) { c->cur_code = 0; c->cur_type = 0; c->cur_lscale = -1; c->cur_rscale = -1; return; }
    c->cur_code = code;
    c->cur_type = type;
    c->cur_lscale = lscale;
    c->cur_rscale = rscale;
}

void EngineSetBattleStats(int player, int seq, int atk, int def) {
    if (player < 0 || player > 1) return;
    CardInst* c = const_cast<CardInst*>(FieldCard(player, 0x04, seq));
    if (!c || c->id == 0 || !c->face_up) return;
    c->cur_atk = atk; c->cur_def = def;
}

void EngineSetActFlags(int player, int location, int seq, uint32_t flags) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    CardInst* c = nullptr;
    if (location == 0x04) {                 // LOCATION_MZONE
        if (seq >= 0 && seq < Board::kMonsterZones) c = &b.monster[seq];
        else if (seq >= 5 && seq < 7)               c = &b.extra_mon[seq - 5];
    } else if (location == 0x08) {          // LOCATION_SZONE
        if (seq >= 0 && seq < Board::kSpellZones)   c = &b.spell[seq];
        else if (seq == 5)                          c = &b.field;
        else if (seq == 6 || seq == 7)              c = &b.pzone[seq - 6];
    }
    if (!c || c->id == 0) return;
    c->kact_flags = flags;
}

void EngineSetOwner(int player, int location, int seq, int owner) {
    CardInst* c = const_cast<CardInst*>(FieldCard(player, location, seq));
    if (c && c->id) c->owner = (int8_t)(owner == 0 || owner == 1 ? owner : -1);
}

void EngineSetLinkMarks(int player, int location, int seq, int marks) {
    CardInst* c = const_cast<CardInst*>(FieldCard(player, location, seq));
    if (c) c->cur_marks = c->face_up ? marks : -1;
}

const CardInst* FieldCard(int player, int location, int seq) {
    if (player < 0 || player > 1 || seq < 0) return nullptr;
    const Board& b = g_state.players[player];
    const CardInst* c = nullptr;
    if (location == 0x04) {
        if (seq < Board::kMonsterZones) c = &b.monster[seq];
        else if (seq >= 5 && seq < 7)   c = &b.extra_mon[seq - 5];
    } else if (location == 0x08) {
        if (seq < Board::kSpellZones)    c = &b.spell[seq];
        else if (seq == 5)               c = &b.field;
        else if (seq == 6 || seq == 7)   c = &b.pzone[seq - 6];
    }
    return c && c->id != 0 ? c : nullptr;
}

void EngineSetCounters(int player, int location, int seq, const std::vector<std::pair<uint16_t, uint16_t>>& list) {
    if (CardInst* c = const_cast<CardInst*>(FieldCard(player, location, seq))) c->counters = list;
}

void EngineSetNegated(int player, int location, int seq, bool negated) {
    if (player < 0 || player > 1) return;
    Board& b = g_state.players[player];
    CardInst* c = nullptr;
    if (location == 0x04) {                 // LOCATION_MZONE
        if (seq >= 0 && seq < Board::kMonsterZones) c = &b.monster[seq];
        else if (seq >= 5 && seq < 7)               c = &b.extra_mon[seq - 5];
    } else if (location == 0x08) {          // LOCATION_SZONE
        if (seq >= 0 && seq < Board::kSpellZones)   c = &b.spell[seq];
        else if (seq == 5)                          c = &b.field;
        else if (seq == 6 || seq == 7)              c = &b.pzone[seq - 6];
    }
    if (!c || c->id == 0) return;
    c->negated = negated;
}

} // namespace kaidan::duel
