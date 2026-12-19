#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// deck_check.hpp  —  is this deck usable in this room?
//
// One place, because the question is asked in at least three: the waiting room
// before you ready up, the host before it starts a duel, and eventually the deck
// editor. Three copies of "40 to 60, 15 extra, 3 of a card" is three chances for
// one of them to disagree with the others about what legal means.
//
// WHAT IT ACTUALLY CHECKS, and this matters more than the list itself:
//
//   • the deck loads at all
//   • main deck size, against the room's rules (skipped when the host has
//     turned deck-size checking off)
//   • extra and side deck ceilings
//   • at most three copies of a card, resolved through alias so alternate art
//     counts against the card it is art of — the same rule the deck editor
//     enforces when you build one
//   • every card is in the pile it belongs in (a Fusion in the main deck is not
//     a deck, it is a mistake) and every id is a card this build knows
//
// WHAT IT DOES NOT CHECK, deliberately and until the data exists: the FORBIDDEN
// LIST. There is no banlist in this game yet — the deck editor's banlist combo
// has a single entry and nothing behind it — so per-card forbidden / limited /
// semi-limited counts cannot be verified, and a checker that returned "legal"
// while silently not looking would be worse than one that does not claim to.
// When a banlist file lands, it lands in Validate() and nowhere else.
//
// Neither is the OCG/TCG `ot` flag consulted. It is populated for cards that came
// from official data and meaningless for the custom cards this game is mostly
// made of, so testing it would fail an entire homebrew deck for being homebrew.
// ─────────────────────────────────────────────────────────────────────────────

#include "deck_store.hpp"

#include <string>

namespace kaidan::deck_check {

// The room's rules, reduced to the parts a deck can violate. Deliberately NOT
// ui::host_dialog::Options: a deck checker has no business knowing about a
// dialog, and passing the three fields it uses keeps that true.
struct Rules {
    int  forbidden_idx = 0;      // 0 TCG list, 1 OCG list, 2 none — see the note above
    bool skip_size     = false;  // host turned off "check Deck size"
    bool skip_contents = false;  // host turned off "check Deck contents"
};

struct Result {
    bool        ok = false;
    // Empty when ok. Otherwise ONE short sentence naming the first thing wrong,
    // written to be shown to a player rather than logged: "Main deck has 37
    // cards (needs 40)." A list of every fault would be more complete and less
    // useful — you fix them one at a time anyway.
    std::string reason;
};

Result Validate(const DeckData& d, const Rules& r);

} // namespace kaidan::deck_check
