#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// card.hpp  —  Card data model + YGOPro/EdoPro bitmask constants.
//
// The .cdb "datas" table stores type / race / attribute / link markers as
// DECIMAL bitmask integers. This header defines the bit meanings (the hex
// values), and Card decodes the decimal columns into readable fields.
// ─────────────────────────────────────────────────────────────────────────────

#include <cstdint>
#include <string>
#include <vector>

namespace kaidan {

// ── TYPE bitmask (datas.type) ────────────────────────────────────────────────
// These are the standard YGOPro TYPE_* values (hex). A card's type column is a
// bitwise OR of these — e.g. a Normal Monster = 0x1 | 0x10.
enum CardType : uint32_t {
    TYPE_MONSTER       = 0x1,
    TYPE_SPELL         = 0x2,
    TYPE_TRAP          = 0x4,
    TYPE_NORMAL        = 0x10,
    TYPE_EFFECT        = 0x20,
    TYPE_FUSION        = 0x40,
    TYPE_RITUAL        = 0x80,
    TYPE_TRAPMONSTER   = 0x100,
    TYPE_SPIRIT        = 0x200,
    TYPE_UNION         = 0x400,
    TYPE_GEMINI        = 0x800,
    TYPE_TUNER         = 0x1000,
    TYPE_SYNCHRO       = 0x2000,
    TYPE_TOKEN         = 0x4000,
    TYPE_QUICKPLAY     = 0x10000,
    TYPE_CONTINUOUS    = 0x20000,
    TYPE_EQUIP         = 0x40000,
    TYPE_FIELD         = 0x80000,
    TYPE_COUNTER       = 0x100000,
    TYPE_FLIP          = 0x200000,
    TYPE_TOON          = 0x400000,
    TYPE_XYZ           = 0x800000,
    TYPE_PENDULUM      = 0x1000000,
    TYPE_SPSUMMON      = 0x2000000,
    TYPE_LINK          = 0x4000000,
    // Kaidan custom monster typing. MUST MATCH ocgapi_constants.h — the client
    // keeps its own copy of this enum (it does not include the core header), so
    // this value is a DUPLICATE that has to be re-based by hand whenever the core's
    // is. It was missed when TYPE_ASTRAL moved 0x8000000 -> 0x80000000, which left
    // the client hunting for the old bit: migrated cards stopped reading as Astral.
    //
    // Allocated from the TOP of the space downward (mainline's highest is TYPE_LINK
    // 0x4000000), leaving 0x8000000..0x40000000 as buffer for it to grow into.
    TYPE_ASTRAL        = 0x80000000,
    // Kaidan custom typings: Manifest (carries a Spell box) and Ambush (a Trap
    // box). There is no free bit left in the core's 32-bit type, so they take
    // EDOPro's Speed Duel / Rush bits, TYPE_ACTION and TYPE_PLUS, which Kaidan
    // never plays: no card in its databases carries them and the core never
    // tests them. Mirrored in expansions/script/constant.lua.
    TYPE_MANIFEST      = 0x10000000,
    TYPE_AMBUSH        = 0x20000000,
};

// ── ATTRIBUTE bitmask (datas.attribute) ──────────────────────────────────────
enum CardAttribute : uint32_t {
    ATTR_EARTH  = 0x01,
    ATTR_WATER  = 0x02,
    ATTR_FIRE   = 0x04,
    ATTR_WIND   = 0x08,
    ATTR_LIGHT  = 0x10,
    ATTR_DARK   = 0x20,
    ATTR_DIVINE = 0x40,
};

// ── LINK MARKER bitmask (stored in datas.def for Link monsters) ──────────────
enum LinkMarker : uint32_t {
    LINK_BOTTOM_LEFT  = 0x001,
    LINK_BOTTOM       = 0x002,
    LINK_BOTTOM_RIGHT = 0x004,
    LINK_LEFT         = 0x008,
    LINK_RIGHT        = 0x020,
    LINK_TOP_LEFT     = 0x040,
    LINK_TOP          = 0x080,
    LINK_TOP_RIGHT    = 0x100,
};

// ── A single card, fully decoded from the .cdb rows ──────────────────────────
struct Card {
    uint32_t    id        = 0;      // passcode (datas.id)
    uint32_t    alias     = 0;      // datas.alias (0 = none); "treated as" that card
    std::string name;               // texts.name
    std::string desc;               // texts.desc

    uint32_t    type_raw  = 0;      // raw datas.type bitmask
    uint32_t    attr_raw  = 0;      // raw datas.attribute bitmask
    uint32_t    race_raw  = 0;      // raw datas.race bitmask
    int32_t     atk       = 0;      // datas.atk  (-2 = "?")
    int32_t     def       = 0;      // datas.def  (-2 = "?"); link markers for Link
    int32_t     level     = 0;      // low byte of datas.level
    int32_t     scale     = 0;      // pendulum LEFT scale (datas.level bits 24-31)
    int32_t     rscale    = 0;      // pendulum RIGHT scale (datas.level bits 16-23)
    uint32_t    link_markers = 0;   // decoded link arrows (Link monsters only)
    int64_t     ot        = 0;      // datas.ot  (OCG/TCG legality)
    int64_t     setcode   = 0;      // datas.setcode (packed archetypes, 16 bits each)

    // ── Convenience predicates ────────────────────────────────────────────────
    bool isMonster() const { return type_raw & TYPE_MONSTER; }
    bool isSpell()   const { return type_raw & TYPE_SPELL; }
    bool isTrap()    const { return type_raw & TYPE_TRAP; }

    // Extra-deck monster types go to the Extra Deck, everything else to Main.
    bool isExtraDeck() const {
        return type_raw & (TYPE_FUSION | TYPE_SYNCHRO | TYPE_XYZ | TYPE_LINK);
    }

    bool hasType(uint32_t mask) const { return (type_raw & mask) == mask; }
    bool hasAttr(uint32_t mask) const { return (attr_raw & mask) != 0; }

    // ── Alias handling (matches EdoPro / Project Ignis) ───────────────────────
    // A card with alias != 0 is "treated as" the aliased card for gameplay. It's an
    // ALTERNATE ARTWORK when it also shares the aliased card's exact name — those
    // are hidden from deck-editor search and share the base card's 3-copy limit.
    // A same-alias card with a DIFFERENT name (e.g. "Token #2" aliased to "Token")
    // is a distinct card that merely counts as the alias for effects, and stays
    // visible. EdoPro documents a "|id - alias| <= 10" heuristic for its own data,
    // but the name match is exact and works for custom cards with larger gaps too;
    // `alt_art_` is resolved once at DB-load and cached here.
    bool        alt_art_ = false;   // set at load: alias set AND same name as target
    bool hasAlias() const { return alias != 0; }
    bool isAltArt() const { return alt_art_; }
    // The passcode this card counts AS for deck limits / gameplay: the alias when
    // it's an alternate artwork, otherwise its own id.
    uint32_t effectiveId() const { return alt_art_ ? alias : id; }
};

// ATK/DEF for a "?" monster is stored as a negative sentinel (EdoPro uses -2; some
// card data uses -1). Real ATK/DEF are never negative, so render ANY negative value
// as "?". Use this everywhere ATK/DEF is shown (deck editor + duel) so unknown stats
// read as "?" instead of "-1"/"-2".
inline std::string StatStr(int v) { return (v < 0) ? std::string("?") : std::to_string(v); }

// ── Decode helpers (decimal bitmask → readable strings) ──────────────────────
namespace card_decode {

// Primary category string: "Monster" / "Spell" / "Trap" / "?"
const char* Category(const Card& c);

// Human-readable attribute, e.g. "DARK". Empty for non-monsters. When several
// attribute bits are set this returns the FIRST — use AttributeAll for the
// complete picture.
const char* Attribute(uint32_t attr_raw);

// EVERY attribute the mask carries, "/"-joined: "LIGHT/WIND".
//
// datas.attribute is a bitmask and the core treats it as one: an effect that
// makes a monster GAIN an attribute simply ORs the new bit in, so a LIGHT
// monster that gained WIND is genuinely both at once. Anything showing a card's
// CURRENT state has to say so — reporting one of the two is not a rounding
// error, it is the wrong answer to "what is this monster right now", and it is
// the difference between a card being a legal material and not.
std::string AttributeAll(uint32_t attr_raw);

// Human-readable monster race/type, e.g. "Warrior", "Dragon", "Fairy".
// Returns "" for a zero/unknown race; the FIRST race when several bits are set.
const char* Race(uint32_t race_raw);

// EVERY race the mask carries, "/"-joined: "Warrior/Beast". Same reasoning as
// AttributeAll — a monster can be made to gain a type, and then it has two.
std::string RaceAll(uint32_t race_raw);

// Build a "Normal / Effect / Tuner" style subtype string.
std::string SubtypeString(const Card& c);

} // namespace card_decode
} // namespace kaidan
