#pragma once
// Saved boards: a position in a Test Duel, to be put back later (SYS menu, Save Board).
//
// What is saved is not how the field looks but how it came to be: the seed, the order of
// the Decks and every answer given since. The rules core does the same thing again when it
// is given the same answers, so a loaded board has the whole past of the real one: what each
// monster was Summoned from and by what, on which turn, what has been used this turn. A
// picture of the field could never carry that.
#include <cstdint>
#include <string>
#include <vector>

namespace kaidan::boards {

struct Step {
    std::vector<uint8_t> ask, ans;     // what the core asked (type byte first) and what it was told
    bool     summon = false;           // "Summon to the field" was used here: the rest says of what
    uint8_t  con = 0, pos = 0;
    uint16_t loc = 0, seq = 0;
    uint32_t zone = 0, code = 0;
};
struct Board {
    std::string name, date, file;      // the date as "2026-12-24 14:03"
    uint64_t seed = 0;
    int  lp = 8000, hand = 5;
    bool no_opponent = false;
    std::vector<uint32_t> dealt[4], built[4];     // Deck, Extra Deck, then the opponent's: as given to the core, and as built
    std::vector<Step> steps;
    // Only to show it in the list, and to tell whether it came out the same.
    int  turn = 1, life[2] = { 8000, 8000 };
    std::vector<uint32_t> shown[2];    // the cards on each side of the field
    std::string digest;
};

const char* Dir();
std::vector<Board> List();                                     // newest first, without their steps
bool Load(const std::string& file, Board& out);
bool Exists(const std::string& name);
bool Save(const Board& b, std::string* err);                   // replaces the one of that name
bool Remove(const std::string& file);
std::string CleanName(const std::string& name);                // as a file name; "" = nothing left of it

} // namespace kaidan::boards
