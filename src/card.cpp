// ─────────────────────────────────────────────────────────────────────────────
// card.cpp  —  decode helpers for card bitmask fields
// ─────────────────────────────────────────────────────────────────────────────

#include "card.hpp"

namespace kaidan::card_decode {

const char* Category(const Card& c) {
    if (c.isMonster()) return "Monster";
    if (c.isSpell())   return "Spell";
    if (c.isTrap())    return "Trap";
    return "?";
}

// One table, walked by both the single-name and the join-them-all form, so the
// two can never disagree about spelling or order.
namespace {
struct BitName { uint32_t bit; const char* name; };

const BitName kAttrs[] = {
    { ATTR_EARTH, "EARTH" }, { ATTR_WATER, "WATER" }, { ATTR_FIRE,  "FIRE"  },
    { ATTR_WIND,  "WIND"  }, { ATTR_LIGHT, "LIGHT" }, { ATTR_DARK,  "DARK"  },
    { ATTR_DIVINE,"DIVINE" },
};

const BitName kRaces[] = {
    { 0x1,        "Warrior"        }, { 0x2,        "Spellcaster"    },
    { 0x4,        "Fairy"          }, { 0x8,        "Fiend"          },
    { 0x10,       "Zombie"         }, { 0x20,       "Machine"        },
    { 0x40,       "Aqua"           }, { 0x80,       "Pyro"           },
    { 0x100,      "Rock"           }, { 0x200,      "Winged Beast"   },
    { 0x400,      "Plant"          }, { 0x800,      "Insect"         },
    { 0x1000,     "Thunder"        }, { 0x2000,     "Dragon"         },
    { 0x4000,     "Beast"          }, { 0x8000,     "Beast-Warrior"  },
    { 0x10000,    "Dinosaur"       }, { 0x20000,    "Fish"           },
    { 0x40000,    "Sea Serpent"    }, { 0x80000,    "Reptile"        },
    { 0x100000,   "Psychic"        }, { 0x200000,   "Divine-Beast"   },
    { 0x400000,   "Creator God"    }, { 0x800000,   "Wyrm"           },
    { 0x1000000,  "Cyberse"        }, { 0x2000000,  "Illusion"       },
    // Rush Duel races
    { 0x4000000,  "Cyborg"         }, { 0x8000000,  "Magical Knight" },
    { 0x10000000, "High Dragon"    }, { 0x20000000, "Omega Psychic"  },
    { 0x40000000, "Celestial Warrior" }, { 0x80000000u, "Galaxy"     },
};

template <size_t N>
const char* FirstName(const BitName (&tab)[N], uint32_t mask) {
    for (size_t i = 0; i < N; ++i) if (mask & tab[i].bit) return tab[i].name;
    return "";
}

template <size_t N>
std::string JoinNames(const BitName (&tab)[N], uint32_t mask) {
    std::string s;
    for (size_t i = 0; i < N; ++i) {
        if (!(mask & tab[i].bit)) continue;
        if (!s.empty()) s += '/';
        s += tab[i].name;
    }
    return s;
}
} // namespace

const char* Attribute(uint32_t a) { return FirstName(kAttrs, a); }

std::string AttributeAll(uint32_t a) { return JoinNames(kAttrs, a); }

// NOTE: this used to switch on the WHOLE mask, so a monster that had been made
// to GAIN a type matched no case at all and its race rendered as an empty
// string — the type line just lost a field. Testing bits fixes that as well as
// giving RaceAll something to build on.
const char* Race(uint32_t r) { return FirstName(kRaces, r); }

std::string RaceAll(uint32_t r) { return JoinNames(kRaces, r); }

std::string SubtypeString(const Card& c) {
    std::string s;
    auto add = [&](const char* w) {
        if (!s.empty()) s += " / ";
        s += w;
    };

    if (c.isMonster()) {
        // Summon mechanic first
        if (c.type_raw & TYPE_RITUAL)   add("Ritual");
        if (c.type_raw & TYPE_FUSION)   add("Fusion");
        if (c.type_raw & TYPE_SYNCHRO)  add("Synchro");
        if (c.type_raw & TYPE_XYZ)      add("Xyz");
        if (c.type_raw & TYPE_LINK)     add("Link");
        if (c.type_raw & TYPE_PENDULUM) add("Pendulum");
        // Normal has no modifiers to follow, so it can go straight out.
        if (c.type_raw & TYPE_NORMAL)   add("Normal");
        // Kaidan's own typings lead the ability words, after the summon types:
        // Astral first, then Manifest / Ambush, then Flip, Toon, Spirit, Tuner...
        if (c.type_raw & TYPE_ASTRAL)   add("Astral");
        if (c.type_raw & TYPE_MANIFEST) add("Manifest");
        if (c.type_raw & TYPE_AMBUSH)   add("Ambush");
        // Ability modifiers come BEFORE "Effect" — a real card reads
        // [ Warrior / Tuner / Effect ] or [ Spellcaster / Spirit / Effect ], never
        // "Effect / Tuner". Effect is always the LAST word of the type line.
        if (c.type_raw & TYPE_FLIP)     add("Flip");
        if (c.type_raw & TYPE_TOON)     add("Toon");
        if (c.type_raw & TYPE_SPIRIT)   add("Spirit");
        if (c.type_raw & TYPE_TUNER)    add("Tuner");
        if (c.type_raw & TYPE_UNION)    add("Union");
        if (c.type_raw & TYPE_GEMINI)   add("Gemini");
        if (c.type_raw & TYPE_EFFECT)   add("Effect");
        if (s.empty()) add("Monster");
    } else if (c.isSpell()) {
        if (c.type_raw & TYPE_QUICKPLAY)  add("Quick-Play");
        else if (c.type_raw & TYPE_CONTINUOUS) add("Continuous");
        else if (c.type_raw & TYPE_EQUIP)      add("Equip");
        else if (c.type_raw & TYPE_FIELD)      add("Field");
        else if (c.type_raw & TYPE_RITUAL)     add("Ritual");
        else add("Normal");
        add("Spell");
    } else if (c.isTrap()) {
        if (c.type_raw & TYPE_CONTINUOUS)   add("Continuous");
        else if (c.type_raw & TYPE_COUNTER) add("Counter");
        else add("Normal");
        add("Trap");
    }
    return s;
}

} // namespace kaidan::card_decode
