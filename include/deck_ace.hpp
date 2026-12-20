#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// deck_ace.hpp  —  The one card a player has marked as a deck's "ace".
//
// Stored per deck NAME in prefs (configs/settings.conf) as "ace_<deck name>" =
// passcode, so it needs no change to the .ydk format and a deck shared with
// EdoPro stays a plain .ydk. Set from the deck editor's preview panel.
//
// Defined in src/screens/screen_deck_editor.cpp. None of these need the deck
// editor to be open: they read prefs and the decks folder directly.
// ─────────────────────────────────────────────────────────────────────────────

#include <string>
#include <cstdint>

namespace kaidan::deck_ace {

// The ace passcode marked for `deck_name`, or 0 when none is set.
uint32_t Get(const std::string& deck_name);

// Mark `code` as the ace of `deck_name`. 0 clears it.
void     Set(const std::string& deck_name, uint32_t code);

// The ace of the most recently used deck (deck_store::GetLastDeck). 0 when that
// deck has no ace set, the ace is no longer in the saved deck, or there is no
// last deck: nothing is picked in its place (the main menu then shows no card).
// `foil`, when given, gets the foil key of the first foiled copy of the ace in
// that deck ("" when no copy is foiled).
uint32_t ForLastDeck(std::string* foil = nullptr);

} // namespace kaidan::deck_ace
