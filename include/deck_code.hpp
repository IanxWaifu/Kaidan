#pragma once
// ── Deck share codes ─────────────────────────────────────────────────────────
// A whole deck as one short line of text that players can paste to each other:
// no links, no files, nothing but the cards. The code holds, for each section
// (Main, Extra, Side), which card ids it contains and how many copies of each —
// and nothing else. Card ORDER is deliberately not stored: an imported deck is
// sorted on arrival.
//
// Layout (before the text encoding):
//   byte 0        format version (1)
//   per section   varint  number of distinct cards
//                 per card, in ascending id order:
//                   varint  (id - previous id) << 2  |  copies-1      (1..3 copies)
//                   or      (id - previous id) << 2  |  3, then varint copies  (4+)
//   last 3 bytes  check value over everything before it (catches typos and
//                 half-pasted codes)
// The bytes are written as URL-safe Base64 (A-Z a-z 0-9 - _) after the "KD1"
// prefix, so a code survives chat apps, and whitespace inside it is ignored.

#include <string>
#include "deck_store.hpp"

namespace kaidan::deck_code {

// The deck's cards as a share code. Never fails for a real deck.
std::string Encode(const DeckData& deck);

// A share code back into a deck (name left empty; each section's ids expanded
// to one entry per copy, ascending). False — with a reason a player can act on —
// when the text is not a valid code.
bool Decode(const std::string& text, DeckData& out, std::string* error);

// True when the text at least looks like a share code (for pre-filling the
// import box from the clipboard).
bool LooksLikeCode(const std::string& text);

} // namespace kaidan::deck_code
