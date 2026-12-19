// ─────────────────────────────────────────────────────────────────────────────
// deck_check.cpp  —  see deck_check.hpp for what is and is not checked here.
// ─────────────────────────────────────────────────────────────────────────────

#include "deck_check.hpp"
#include "card_db.hpp"

#include <cstdarg>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace kaidan::deck_check {
namespace {

constexpr size_t kMainMin  = 40;
constexpr size_t kMainMax  = 60;
constexpr size_t kExtraMax = 15;
constexpr size_t kSideMax  = 15;
constexpr int    kMaxCopies = 3;

// Alternate art is the same card. The deck editor already resolves through
// `alias` when it enforces the three-copy limit while you build a deck; a
// checker that did not would call a legal deck illegal the moment somebody used
// two different printings of the same card.
uint32_t BaseId(uint32_t id) {
    const Card* c = card_db::Find(id);
    return (c && c->alias) ? c->alias : id;
}

const char* NameOf(uint32_t id) {
    const Card* c = card_db::Find(id);
    return (c && !c->name.empty()) ? c->name.c_str() : nullptr;
}

Result Fail(const char* fmt, ...) {
    Result r;
    r.ok = false;
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    r.reason = buf;
    return r;
}

} // namespace

Result Validate(const DeckData& d, const Rules& r) {
    // An empty deck is not "a deck that fails a size rule" — it is no deck, and
    // saying "needs 40 more cards" to somebody who has not picked one yet is
    // answering a question they did not ask.
    if (d.main.empty() && d.extra.empty())
        return Fail("This deck is empty.");

    // A card whose only database is switched off (Settings → Card Repositories:
    // a whole repository, or one .cdb inside one). This machine has no data for
    // it, so the duel core could not build it. Checked even when the room skips
    // content checks — that setting relaxes the RULES, it cannot conjure a card.
    // Side deck included: siding it in later would hit the same wall.
    for (const std::vector<uint32_t>* pile : { &d.main, &d.extra, &d.side })
        for (uint32_t id : *pile) {
            std::string nm, where;
            if (!card_db::Find(id) && card_db::SwitchedOffCard(id, &nm, &where))
                return Fail("%s is in %s, which is turned off.", nm.c_str(), where.c_str());
        }

    if (!r.skip_size) {
        if (d.main.size() < kMainMin)
            return Fail("Main deck has %d cards - needs at least %d.",
                        (int)d.main.size(), (int)kMainMin);
        if (d.main.size() > kMainMax)
            return Fail("Main deck has %d cards - the limit is %d.",
                        (int)d.main.size(), (int)kMainMax);
        if (d.extra.size() > kExtraMax)
            return Fail("Extra deck has %d cards - the limit is %d.",
                        (int)d.extra.size(), (int)kExtraMax);
        if (d.side.size() > kSideMax)
            return Fail("Side deck has %d cards - the limit is %d.",
                        (int)d.side.size(), (int)kSideMax);
    }

    if (!r.skip_contents) {
        // Copies, counted across main + extra + side together, because three of a
        // card is three of it wherever they sit.
        std::unordered_map<uint32_t, int> copies;
        auto count_pile = [&](const std::vector<uint32_t>& pile) -> Result {
            for (uint32_t id : pile) {
                const uint32_t base = BaseId(id);
                const int n = ++copies[base];
                if (n > kMaxCopies) {
                    const char* nm = NameOf(base);
                    if (nm) return Fail("%d copies of %s - the limit is %d.",
                                        n, nm, kMaxCopies);
                    return Fail("%d copies of card %u - the limit is %d.",
                                n, (unsigned)base, kMaxCopies);
                }
            }
            return Result{ true, {} };
        };
        for (const std::vector<uint32_t>* pile : { &d.main, &d.extra, &d.side }) {
            Result c = count_pile(*pile);
            if (!c.ok) return c;
        }

        // Right pile. A Fusion / Synchro / Xyz / Link in the MAIN deck is not a
        // deck the core can shuffle, and the failure it produces mid-duel is far
        // harder to read than this sentence.
        for (uint32_t id : d.main) {
            const Card* c = card_db::Find(id);
            if (!c) return Fail("Main deck contains an unknown card (%u).", (unsigned)id);
            if (c->isExtraDeck())
                return Fail("%s belongs in the Extra Deck.", c->name.c_str());
        }
        for (uint32_t id : d.extra) {
            const Card* c = card_db::Find(id);
            if (!c) return Fail("Extra deck contains an unknown card (%u).", (unsigned)id);
            if (!c->isExtraDeck())
                return Fail("%s belongs in the Main Deck.", c->name.c_str());
        }
    }

    // >>> The forbidden list goes HERE when one exists — see the header. Nothing
    // above needs to change for it; it is one more loop over the same piles.
    (void)r.forbidden_idx;

    return Result{ true, {} };
}

} // namespace kaidan::deck_check
