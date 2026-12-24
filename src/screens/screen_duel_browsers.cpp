// ─────────────────────────────────────────────────────────────────────────────
// screen_duel_browsers.cpp — every overlay the duel screen puts IN FRONT of the
// board to ask the player something, split out of screen_duel.cpp.
//
// The family, in the order they appear below:
//   OpenPileBrowser / RenderPileBrowser  the Deck/GY/Banished/Extra viewer and
//                                        the select-then-confirm flow that
//                                        drives activations out of a pile
//   RenderPilePreview                    the read-only peek at a pile
//   RenderSelectGrouped                  grouped MSG_SELECT_CARD picking
//   RenderForcedEffectBrowser            mandatory chain picks, ordered then
//                                        confirmed in one window
//   RenderEffectTerminal
//
// The window they are drawn in is namespace prompt, screen_duel_prompts.cpp.
//
// They belong together: they share the browse_* / pv_* / effect_* member state,
// they read the engine's option lists rather than duel state directly, and each
// is a modal the others must not draw behind. A change to how a pile is
// presented now touches one file instead of hunting through sixteen thousand
// lines.
//
// Every method here is already declared on ScreenDuel in all_screens.hpp, so no
// public header changed. screen_duel_internal.hpp supplies the shared
// perspective helpers — a browser thumbnail is skewed like the card on the mat.
// ─────────────────────────────────────────────────────────────────────────────
#include "screens/all_screens.hpp"
#include "screen_duel_internal.hpp"
#include "app.hpp"
#include "ui/theme.hpp"
#include "ui/fonts.hpp"
#include "ui/textures.hpp"
#include "ui/skin.hpp"
#include "ui/settings_overlay.hpp"
#include "card.hpp"
#include "card_db.hpp"
#include "duel_state.hpp"
#include "duel_engine.hpp"
#include "replay.hpp"
#include "strings.hpp"
#include "audio/sfx.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>

namespace kaidan {

// The buttons under a card picker. An exact number of cards is sent with the last click and
// needs none; Confirm is for the rest, once the core takes what is picked. With nothing
// picked, a selection that may be refused can be. A right-click does the same.
static bool PickHasFoot() { return engine::CardSelectFinishable() || engine::CardSelectMax() > engine::CardSelectMin(); }
static int PickFoot(prompt::Win& w) {
    if (!PickHasFoot()) return 0;
    const bool fin = engine::CardSelectFinishable();
    return fin && !engine::CardSelectAnyPicked() ? prompt::Foot(w, nullptr, "Decline", true) : prompt::Foot(w, "Confirm", nullptr, fin);
}

namespace skin = ui::skin;
using theme::S;
using duel::CardInst;
using duel::Board;

// ─────────────────────────────────────────────────────────────────────────────
// Pile browser overlay
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::OpenPileBrowser(int player, int location, const char* title) {
    browse_active_ = true;
    browse_player_ = player;
    browse_loc_    = location;
    browse_title_  = title;
    browse_select_ = false;
    browse_activate_ = false;
    browse_chain_ = false;
    browse_activate_sel_ = -1;
    // Fresh browser: it has shown nothing yet, so an empty pile right now is the
    // pile genuinely BEING empty and gets its message — see the emptied-out check
    // in RenderPileBrowser, which only fires once this has been set.
    browse_had_rows_ = false;
}

// Plain, read-only preview — independent of the action-browser state above, so
// it can be open at the same time (see the pv_* members' doc comment).
void ScreenDuel::OpenPilePreview(int player, int location, const char* title) {
    pv_active_ = true;
    pv_player_ = player;
    pv_loc_    = location;
    pv_title_  = title;
}

void ScreenDuel::RenderPileBrowser(App& app) {
    (void)app;
    if (!browse_active_) return;

    // Chain-order picking has nothing left to do once the core stops waiting on
    // this decision — close on our own rather than making the player click OK
    // after their last pick (there's no more "confirm" step to take).
    //
    // BUT: right after a pick, the core doesn't jump straight to the next
    // MSG_SELECT_CHAIN — it PACES (holds ~0.3-0.5s for the chaining flash/cutin
    // before resuming), and AwaitingChain() reads false for that whole hold
    // (nothing is actually being asked yet). Closing on that alone slammed the
    // window shut for every forced trigger the instant you activated one, even
    // though the very next SELECT_CHAIN — for the NEXT forced trigger you still
    // have to activate anyway — was only a fraction of a second away. Also
    // requiring !PaceActive() means we only close once the core is genuinely
    // idle with nothing further queued up, so one click through a whole run of
    // forced triggers stays in the same window the entire time.
    if (browse_chain_ && !engine::AwaitingChain()) {
        // The pacing grace above is only worth having while there is still
        // something in this pile to pick. Sending an activation CLEARS the
        // engine's option list, so for the whole hold the only rows the focused
        // filter can still build are chain-link rows for cards already
        // committed — a window with nothing selectable in it, parked on top of
        // the activation animation it exists to let you watch.
        //
        // Measured, not assumed: in Aimer's log a deck chain window offered NINE
        // optional options, all at loc=01. He picked one and the core answered
        // with SELECT_CHAIN count=0 twice — it re-offered none of the other
        // eight. So "were there other options when you clicked" predicts nothing
        // about whether more are coming, which is why gating the close on that
        // count did not fire here. What actually matters is whether anything is
        // pickable RIGHT NOW.
        bool pickable = false;
        const uint8_t gbl = (uint8_t)(browse_loc_ & 0x7F);
        for (auto& o : engine::ChainOptions())
            if (o.controller == engine::LocalSeat() && o.optional &&
                (o.location & 0x7F) == gbl) { pickable = true; break; }
        if (!pickable) {
            browse_active_ = false;
            browse_chain_  = false;
            return;
        }
    }

    // Ignition/idle "Use Effect" picking follows the same rule now that it uses
    // the select-then-confirm button too: don't slam the browser shut the
    // instant one effect is used — only close once THIS location genuinely has
    // no activatable idle action left (checked fresh every frame, so using one
    // ignition effect that leaves another still activatable keeps the window
    // open for it). PaceActive() gets the same grace period as the chain check
    // above so the just-used effect's cut-in isn't interrupted by the browser
    // vanishing mid-animation.
    if (browse_activate_ && !engine::PaceActive()) {
        bool any_left = false;
        uint8_t bl = (uint8_t)browse_loc_;
        for (auto& a : engine::IdleActions())
            if (a.kind == engine::IdleKind::Activate && (a.location & 0x7F) == bl) {
                any_left = true; break;
            }
        if (!any_left) {
            browse_active_ = false;
            browse_activate_ = false;
            browse_activate_sel_ = -1;
            return;
        }
    }

    duel::State& st = duel::Current();
    if (browse_player_ < 0 || browse_player_ > 1) { browse_active_ = false; return; }
    duel::Board& b = st.players[browse_player_];

    // Pick the vector for the requested location. If an explicit list was set
    // (Xyz materials), build a temporary pile from those passcodes instead.
    std::vector<duel::CardInst> explicit_pile;
    std::vector<duel::CardInst> ordered_pile;
    // The core's zone SEQUENCE for each displayed row.
    //
    // The browser lists piles top-first (newest first, matching the mat), so a row's
    // position is NOT its sequence: row 0 is the LAST element of the pile vector.
    // Activation dispatches by (location, sequence), so it must read the real
    // sequence from here instead of assuming it equals the row index — assuming that
    // sent EVERY activation to the pile's BOTTOM card.
    std::vector<int> pile_seq;
    const std::vector<duel::CardInst>* pile = nullptr;
    if (!browse_explicit_.empty()) {
        for (uint32_t mid : browse_explicit_) {
            duel::CardInst ci; ci.id = mid; ci.face_up = true;
            explicit_pile.push_back(ci);
        }
        pile = &explicit_pile;
        pile_seq.assign(explicit_pile.size(), -1);   // Xyz materials have no zone seq
    } else {
        switch (browse_loc_) {
            case 0x01: pile = &b.deck;   break;   // DECK
            case 0x40: pile = &b.extra;  break;   // EXTRA
            case 0x10: pile = &b.grave;  break;   // GRAVE
            case 0x20: pile = &b.banish; break;   // BANISH
            default:   pile = &b.grave;  break;
        }
        // TOP OF THE PILE FIRST.
        //
        // The pile vectors run bottom→top: index 0 is the OLDEST card and the last
        // element is the one showing face-up on the mat. Listing them in vector
        // order therefore put the card you just sent to the Graveyard at the very
        // END of the browser — the exact opposite of what the mat shows, and of how
        // you read a real Graveyard (you look at the top).
        //
        // Reversed here, once, so every pile (GY, Banished, Deck, Extra) reads the
        // same way round. The EXPLICIT list above is NOT reversed: Xyz materials are
        // supplied in their own meaningful order.
        int n = (int)pile->size();
        ordered_pile.assign(pile->rbegin(), pile->rend());
        pile_seq.resize(n);
        for (int k = 0; k < n; ++k) pile_seq[k] = n - 1 - k;   // row k → real seq

        // THE DECK HAS NO ORDER WE KNOW, so don't present one.
        //
        // players[p].deck is seeded from the DECKLIST and never reordered: the
        // core shuffles at duel start and MSG_SHUFFLE_DECK carries only a player
        // byte (deck order is hidden information ocgcore won't leak), so there is
        // nothing to reorder it FROM. What survives is exact but unordered — the
        // multiset is right, because EngineReset seeds every card and EngineDraw
        // /EngineRemoveAt take the correct codes out again, so this list really is
        // "what is still in your deck". Only its sequence is meaningless.
        //
        // Listing it in raw mirror order therefore showed a confident, wrong
        // ordering AND implied the top card was on top. Sorting by name drops
        // that false claim, groups the remaining copies of a card together, and
        // leaves a view that is both truthful and more useful than it was: you
        // know your own decklist and what you've drawn, so what remains is
        // information you are entitled to.
        //
        // Only in the PLAIN browser. The focused views (chain / activate /
        // special-summon) are filtered to engine options further down and take
        // their card identity from those options' authoritative passcodes, so
        // they must keep the mirror's indexing intact to match on sequence.
        if (browse_loc_ == 0x01 && !browse_select_ && !browse_extra_summon_ &&
            !browse_activate_ && !browse_chain_ && n > 1) {
            std::vector<int> idx(n);
            for (int k = 0; k < n; ++k) idx[k] = k;
            std::stable_sort(idx.begin(), idx.end(), [&](int a, int c) {
                const Card* ca = card_db::Find(ordered_pile[a].id);
                const Card* cc = card_db::Find(ordered_pile[c].id);
                // Unknown cards sort last rather than clumping at the front under
                // an empty name, where they read as a rendering fault.
                if (!ca || !cc) return ca && !cc;
                if (ca->name != cc->name) return ca->name < cc->name;
                return ordered_pile[a].id < ordered_pile[c].id;
            });
            std::vector<duel::CardInst> sorted_pile;
            std::vector<int>            sorted_seq;
            sorted_pile.reserve(n);
            sorted_seq.reserve(n);
            for (int k : idx) {
                sorted_pile.push_back(ordered_pile[k]);
                // The sequence rides along with its card. It is fiction either
                // way, but keeping the pairing means nothing downstream that
                // reads pile_seq starts disagreeing with what it sees.
                sorted_seq.push_back(pile_seq[k]);
            }
            ordered_pile.swap(sorted_pile);
            pile_seq.swap(sorted_seq);
        }
        pile = &ordered_pile;
    }

    // How many cards the LOCATION itself holds, before either of the filters
    // below narrows the view down. Captured here because "the Graveyard emptied
    // while you were looking at it" and "the one option in it stopped being
    // offered" are different events and the emptied-out check further down needs
    // to tell them apart.
    const size_t raw_count = pile ? pile->size() : 0;

    // In SELECTION mode, show ONLY the cards that are valid picks (candidates the
    // engine offered). Non-candidates are removed from the viewer entirely so the
    // list contains exactly what you can choose.
    std::vector<duel::CardInst> filtered_pile;
    if (browse_select_ && pile && browse_loc_ != 0x80) {
        // Filtering drops rows, so the sequence mapping has to be filtered WITH it
        // or the two fall out of step.
        std::vector<int> filtered_seq;
        for (size_t k = 0; k < pile->size(); ++k) {
            if (!engine::IsSelectableCard((*pile)[k].id)) continue;
            filtered_pile.push_back((*pile)[k]);
            filtered_seq.push_back(k < pile_seq.size() ? pile_seq[k] : -1);
        }
        pile = &filtered_pile;
        pile_seq.swap(filtered_seq);
    }

    // Category-focused browser (opened via the pile's "Special Summon" / "Use
    // Effect" click menu): show ONLY the cards that category actually covers —
    // "a previewer of all the Special Summon [[/]] Use Effect options", not the
    // whole pile with the rest just sitting there inert. A card already committed
    // to the chain (present in engine::ChainLinks(), i.e. actually sent) is kept
    // too, so its number badge doesn't vanish once the engine stops listing it as
    // a live pending option.
    std::vector<duel::CardInst> focused_pile;
    if (!browse_select_ && (browse_extra_summon_ || browse_activate_ || browse_chain_) && pile) {
        std::vector<int> focused_seq;
        std::vector<uint32_t> spCodesPre;
        if (browse_extra_summon_) spCodesPre = engine::SpSummonCodesFrom((uint8_t)browse_loc_);
        uint8_t bl = (uint8_t)browse_loc_;
        uint8_t bctl = (uint8_t)(browse_player_ & 1);

        // HIDDEN PILES: the local mirror's ORDER is fiction, so its ART cannot be
        // trusted — only the engine's own options can say what a row really is.
        //
        // The client never learns the Deck's true order and never can. EngineReset
        // seeds players[p].deck straight from the DECKLIST, the core shuffles at
        // duel start, and MSG_SHUFFLE_DECK carries ONLY a player byte — no card
        // identities, because deck order is hidden information the core must not
        // leak. Its handler therefore cannot reorder the mirror, and EngineDraw
        // removes by code scan rather than by position, so the mirror drifts further
        // apart from the core with every draw. deck[i].id means "the i-th card left
        // over from the decklist" and has no relationship at all to list_main[i].
        //
        // That is exactly the reported bug. The row -> sequence mapping and the
        // option we SEND were both already correct (the right effect always
        // resolved), but the thumbnail was drawn from (*pile)[k].id — the mirror —
        // so it showed an unrelated card, and a slot the decklist had already used
        // up drew as the blank/unknown thumbnail at the bottom of the list.
        //
        // Every row in this focused view exists BECAUSE it matched an engine option,
        // and ChainOption / IdleAction / ChainLink each carry the card's real
        // passcode. So draw from THAT instead: authoritative, it arrives with the
        // prompt itself, and it needs no correct mirror whatsoever.
        //
        // Only the Deck (0x01) and Extra Deck (0x40) need the extra pass below. The
        // Graveyard and Banished pile are public and ocgcore only ever appends to
        // them, so their mirrors stay correct and keep their real order/duplicates.
        const bool hidden_pile = (bl == 0x01 || bl == 0x40);

        for (size_t k = 0; k < pile->size(); ++k) {
            uint32_t cid = (*pile)[k].id;
            int tseq = (k < pile_seq.size()) ? pile_seq[k] : (int)k;
            bool keep = false;
            uint32_t true_code = 0;   // engine's authoritative passcode (0 = none)
            if (browse_extra_summon_)
                for (uint32_t sc : spCodesPre) if (sc == cid) { keep = true; break; }
            if (!keep && browse_activate_ && tseq >= 0)
                for (auto& a : engine::IdleActions())
                    if (a.kind == engine::IdleKind::Activate &&
                        (a.location & 0x7F) == bl && a.sequence == (uint32_t)tseq) {
                        keep = true; true_code = a.code; break; }
            if (!keep && browse_chain_ && tseq >= 0) {
                for (auto& o : engine::ChainOptions())
                    if (o.controller == engine::LocalSeat() &&
                        (o.location & 0x7F) == bl && o.sequence == (uint32_t)tseq) {
                        keep = true; true_code = o.code; break; }
                if (!keep)
                    for (auto& cl : engine::ChainLinks())
                        if ((cl.location & 0x7F) == bl && cl.sequence == (uint32_t)tseq &&
                            cl.controller == bctl) {
                            keep = true; true_code = cl.code; break; }
            }
            if (!keep) continue;
            duel::CardInst row = (*pile)[k];
            if (true_code && row.id != true_code) {
                // The engine's word beats the mirror's guess. cur_code is cleared
                // because a live-name override cached here belonged to a DIFFERENT
                // card and would otherwise re-label the corrected row.
                row.id       = true_code;
                row.cur_code = 0;
                row.face_up  = true;    // the engine just told us what this is
                row.known    = true;
            }
            focused_pile.push_back(row);
            focused_seq.push_back(tseq);
        }

        // An option whose sequence sits past the end of the mirror gets no row from
        // the loop above (it can only walk slots the mirror actually has). On a
        // hidden pile that is a live, activatable effect silently missing from its
        // own browser, so add it straight from the option.
        if (hidden_pile) {
            auto add_missing = [&](uint32_t code, uint32_t s) {
                for (int fs : focused_seq)
                    if (fs >= 0 && (uint32_t)fs == s) return;   // already listed
                duel::CardInst c{};
                c.id = code; c.face_up = true; c.known = true;
                focused_pile.push_back(c);
                focused_seq.push_back((int)s);
            };
            if (browse_chain_)
                for (auto& o : engine::ChainOptions())
                    if (o.controller == engine::LocalSeat() && (o.location & 0x7F) == bl)
                        add_missing(o.code, o.sequence);
            if (browse_activate_)
                for (auto& a : engine::IdleActions())
                    if (a.kind == engine::IdleKind::Activate && (a.location & 0x7F) == bl)
                        add_missing(a.code, a.sequence);
        }

        pile = &focused_pile;
        pile_seq.swap(focused_seq);
    }

    // ── Nothing left to show ─────────────────────────────────────────────────
    // An ignition effect fired FROM a pile usually moves its own card out of
    // that pile, and when that was the only card there the list this window is
    // built from empties out from under it. Both close checks at the top of the
    // function are deliberately held off while the core is PACING — so the cut-in
    // for the effect you just used isn't cut short — and for that whole hold the
    // browser went on drawing itself around a list of zero cards, flashing up
    // "This location is empty." on its way out. That empty frame is the bug the
    // player actually sees: the effect worked, so the window should just be gone.
    //
    // Closing here rather than loosening the checks above keeps the cut-in's
    // grace period intact for every case where the pile still HAS something —
    // this only ever fires on a view that has nothing left to draw.
    //
    // browse_had_rows_ is what keeps this from eating the legitimate empty
    // state: a Graveyard you open while it is genuinely empty never showed a row,
    // so it still gets its message and its OK button. Only a list that emptied
    // WHILE OPEN closes itself.
    //
    // Selection mode is exempt — the core is waiting on a pick there, and
    // vanishing the picker would strand the duel with nothing left to click.
    {
        const bool shown_empty = !pile || pile->empty();
        if (!shown_empty) browse_had_rows_ = true;
        if (shown_empty && browse_had_rows_ && !browse_select_) {
            // raw_count == 0 means the LOCATION emptied, which is final and needs
            // no grace period at all. A merely-unfocused view — the pile still
            // holds cards, but nothing in it is being offered this instant — waits
            // out the pace hold before closing, because engine::IdleActions() is
            // legitimately empty for a moment while the core works, and a view
            // that closed on that would shut on EVERY activation instead of only
            // the last one.
            if (raw_count == 0 || !engine::PaceActive()) {
                browse_active_       = false;
                browse_explicit_.clear();
                browse_extra_summon_ = false;
                browse_activate_     = false;
                browse_chain_        = false;
                browse_activate_sel_ = -1;
            }
            // Either way, NOTHING IS DRAWN this frame. Waiting out the hold with
            // the window still up is what put "No options available right now."
            // on screen for half a second after every effect; the window simply
            // stepping aside for the cut-in and coming back if there really is
            // another option reads as the effect resolving, which is what
            // happened. State is untouched here, so it comes back exactly as it
            // was — same scroll, same selection.
            return;
        }
    }

    // The board stays in view behind it: nothing is dimmed.
    const float cardh = S(150.0f), cardw = cardh * 0.685f, cpad = S(10.0f);
    const prompt::Flow flow = prompt::Lay({ (int)pile->size() }, cardw, cardh, cpad, 0.0f, 0.0f, 5);
    const bool acting = browse_activate_ || browse_chain_;
    const std::string hint = browse_select_ ? engine::SelectHintText() : std::string();
    const char* say = browse_select_ ? (hint.empty() ? "Select a card." : hint.c_str())
                    : browse_extra_summon_ && acting ? "Click a monster to Summon it, or pick a card and use its effect."
                    : browse_extra_summon_ ? "Click a monster to Summon it."
                    : acting ? "Pick a card, then use its effect." : nullptr;
    // How many cards are in the pile, or while picking from it, how many are picked.
    const std::string have = browse_select_ ? prompt::PickCount() : std::to_string(pile->size()) + (pile->size() == 1 ? " card" : " cards");
    const uint32_t asks = browse_select_ ? engine::AskingCard() : 0;
    prompt::Win w;
    prompt::Begin(w, "##pilebrowser", prompt::FlowW(flow), prompt::HeadH(asks, say) + flow.view + (!browse_select_ || PickHasFoot() ? prompt::FootH() : prompt::kPad()),
                  ImVec2(mat_x_ + mat_w_ * 0.5f, ImGui::GetIO().DisplaySize.y * 0.5f), browse_title_, have.c_str(), asks, say);
    if (w.on_card) next_hover_ = asks;
    const ImVec2 o = prompt::BeginFlow(w, flow, "##cards");

    // The action of the card picked to activate (browse_activate_sel_), found again each
    // frame for the "Use effect" button under the cards.
    bool sel_found = false;
    engine::IdleAction sel_action{};
    // Same idea, for an optional chain-trigger pick — ignition and chain share
    // the one "Use Effect" button below, so it needs to know which kind of
    // action the current selection is (sel_is_chain) and enough of the picked
    // option's identity to dispatch it (sel_chain_idx / sel_chain_opt).
    bool sel_is_chain = false;
    int sel_chain_idx = -1;
    engine::ChainOption sel_chain_opt{};

    // Passcodes summonable from this pile RIGHT NOW, computed once — the unified
    // picker checks each row against this instead of treating every row as
    // summonable, since a pile can show summon AND effect options side by side.
    std::vector<uint32_t> spCodes;
    if (browse_extra_summon_) spCodes = engine::SpSummonCodesFrom((uint8_t)browse_loc_);

    if (pile->empty()) {
        // A filtered view can run out of matches while the pile still holds cards.
        const char* none = !browse_select_ && (browse_extra_summon_ || acting) ? "No options available right now." : "This location is empty.";
        ImGui::GetWindowDrawList()->AddText(prompt::Body(), S(16.0f), ImVec2(w.p.x + prompt::kPad(), w.top + cardh * 0.42f), theme::U32(theme::HEX_DP_MUTED), none);
    } else {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        for (int i = 0; i < (int)pile->size(); ++i) {
            const ImVec2 cur(o.x + flow.at[(size_t)i].x, o.y + flow.at[(size_t)i].y);
            ImGui::SetCursorScreenPos(cur);
            ImGui::PushID(i);
            ImGui::InvisibleButton("##bc", ImVec2(cardw, cardh));
            bool hov = ImGui::IsItemHovered();
            const bool vis = ImGui::IsItemVisible();             // scrolled out of sight, its picture is not asked for
            uint32_t id = (*pile)[i].id;
            // A face-down BANISHED card is hidden information exactly the way a
            // Set card on the field is, and this viewer showed it face-up. The
            // "the Graveyard and Banished pile are public" note further up is true
            // of the GY and was ASSUMED of the banish pile — face-down banishment
            // is the case it does not cover, and it is not an exotic one. Round
            // 251, the same fix as the selection list.
            //
            // LocalCanSee directly, with no sequence indirection, because this
            // loop is standing on the CardInst itself. Scoped to 0x20: the Deck
            // and Extra Deck viewers have their own rules about what they show,
            // and the GY is genuinely public to both players.
            const bool hide_id = PileCardIdentityHidden((*pile)[i], browse_player_,
                                                        (uint8_t)browse_loc_);
            int tw=0, th=0;
            ImTextureID tex = !vis ? 0 : hide_id ? CardBack(cardh, &tw, &th)
                                              : textures::GetScaled(id, (int)cardh, &tw, &th);
            if (tex)
                DrawCardFit(cdl, tex, tw, th, cur, ImVec2(cur.x+cardw, cur.y+cardh));
            else
                cdl->AddRectFilled(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                                   theme::U32(0x241830), S(4.f));

            bool overlay_pick = browse_select_ && (browse_loc_ == 0x80);
            // Gate by THIS pile's (location, sequence, controller), not code alone:
            // a copy of the same passcode in another zone OR the OTHER player's
            // matching pile must not light up here. Code-only matching let a
            // candidate 998923 in one hand mark the SAME-code card in the opponent's
            // hand as selectable, and the code-only select then grabbed whichever
            // copy sorted first -> summoning the wrong player's card / a freeze.
            // Real zone sequence for THIS row (pile_seq maps the shown order, which
            // is newest-first, back to the core's actual zone sequence). Used for
            // every (location, sequence, controller) match below.
            int true_seq = (i >= 0 && i < (int)pile_seq.size()) ? pile_seq[i] : i;
            bool selectable = browse_select_ &&
                              (overlay_pick ||
                               engine::IsCardSelectableAt(id, (uint8_t)browse_loc_,
                                   (uint32_t)true_seq, (uint8_t)browse_player_));
            bool picked = browse_select_ &&
                          engine::IsCardSelectedAt(id, (uint8_t)browse_loc_,
                              (uint32_t)true_seq, (uint8_t)browse_player_);
            // Special summon: is THIS row's exact card among the codes currently
            // summonable from this pile? Per-row now (not "every row"), so a pile
            // can show a summonable card and a separately effect-activatable card
            // side by side without one hiding the other.
            bool summonable = false;
            if (browse_extra_summon_)
                for (uint32_t sc : spCodes) if (sc == id) { summonable = true; break; }
            // Activate-mode: this exact card (by its position in the pile, which
            // matches the core's zone sequence — cards are pushed in arrival order)
            // has a currently-activatable ignition effect. Find its precise action
            // so a click sends the EXACT (location, sequence) — never by code alone,
            // so multiple copies of the same card are told apart correctly.
            // (true_seq computed above.)
            const engine::IdleAction* actAt = nullptr;
            if (browse_activate_ && true_seq >= 0) {
                uint8_t bl = (uint8_t)browse_loc_;
                for (auto& a : engine::IdleActions())
                    if (a.kind == engine::IdleKind::Activate &&
                        (a.location & 0x7F) == bl && a.sequence == (uint32_t)true_seq) {
                        actAt = &a; break;
                    }
            }
            // Chain-window match: this card carries an activatable chain option.
            // (Same (location, sequence) matching, so multiple copies are told apart.)
            // chainOptAt is kept alongside chainIdx (ChainOptions() returns a const
            // ref, so the pointer stays valid for the rest of this frame) purely so
            // the click handler below can hand its desc/location/sequence/controller
            // to SpotlightChainActivation without a second lookup.
            // Only OPTIONAL options match here — a MANDATORY one is handled
            // exclusively by the dedicated Forced Effect Browser.
            int chainIdx = -1;
            const engine::ChainOption* chainOptAt = nullptr;
            if (browse_chain_ && true_seq >= 0) {
                uint8_t bl = (uint8_t)browse_loc_;
                for (auto& co : engine::ChainOptions())
                    if (co.controller == engine::LocalSeat() && co.optional &&
                        (co.location & 0x7F) == bl && co.sequence == (uint32_t)true_seq) {
                        chainIdx = co.index; chainOptAt = &co; break;
                    }
            }
            // Has this exact card already been committed to the chain? The badge
            // shows the TRUE link number the core assigned it (engine::ChainLinks(),
            // the same source the on-field chain rings use) — not a locally-counted
            // "1st/2nd picked this session" number — so it reads correctly even when
            // other effects elsewhere on the board (or from an earlier window) already
            // hold earlier link numbers. Stable even after the engine stops listing
            // the card as a live pending option, since it's already been sent.
            int chainOrder = -1;
            if (browse_chain_ && true_seq >= 0) {
                uint8_t bl = (uint8_t)browse_loc_;
                uint8_t bctl = (uint8_t)(browse_player_ & 1);
                for (auto& cl : engine::ChainLinks())
                    if ((cl.location & 0x7F) == bl && cl.sequence == (uint32_t)true_seq &&
                        cl.controller == bctl) { chainOrder = cl.link; break; }
            }
            bool hasAct   = (actAt != nullptr);      // ignition: select, then confirm
            bool hasChain = (chainIdx >= 0);         // optional chain: select, then confirm
            bool actSel   = (hasAct || hasChain) && browse_activate_sel_ == i;
            // The list is pre-filtered to candidates in selection mode, so every
            // shown card is selectable. Selection candidates get the hue-shifting
            // green rim; already-picked cards get a solid bright rim (+ a dim
            // overlay) so you can click them off; Extra-Deck summon picks stay gold.
            if (chainOrder > 0) {
                // Already chained this session — solid green, same as a select-group
                // pick, so it reads consistently; its order number is drawn below.
                cdl->AddRectFilled(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                                   theme::U32(theme::HEX_GREEN_LIT, 0.22f), S(4.f));
                cdl->AddRect(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                             theme::U32(theme::HEX_GREEN_LIT), S(4.f), 0, S(4.5f));
            } else if (actSel) {
                // Currently selected for activation — same green used for a picked
                // card in select/unselect prompts, so "selected" reads consistently
                // everywhere in the client.
                cdl->AddRectFilled(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                                   theme::U32(theme::HEX_GREEN_LIT, 0.22f), S(4.f));
                cdl->AddRect(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                             theme::U32(theme::HEX_GREEN_LIT), S(4.f), 0, S(4.5f));
            } else if (summonable || hasAct || hasChain) {
                cdl->AddRect(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                             theme::U32(theme::HEX_GOLD), S(4.f), 0, S(3.0f));
            } else if (picked) {
                cdl->AddRectFilled(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                                   theme::U32(theme::HEX_GREEN_LIT, 0.22f), S(4.f));
                cdl->AddRect(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                             theme::U32(theme::HEX_GREEN_LIT), S(4.f), 0, S(4.0f));
            } else if (selectable) {
                cdl->AddRect(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                             HueShiftingGreen(0.92f), S(4.f), 0, S(3.0f));
            } else if (hov) {
                cdl->AddRect(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                             theme::U32(theme::HEX_GOLD), S(4.f), 0, S(2.5f));
            }

            // Action caption ("Special Summon" / "Use Effect") near the card's
            // bottom edge, same idea as the SYS Summon-to-Field picker's zone tag —
            // so the action is named, not just implied by a coloured rim. Hidden
            // once a chain pick is committed; its order badge takes over instead.
            if (chainOrder <= 0) {
                const char* actionLabel = summonable            ? "Special Summon"
                                        : (hasAct || hasChain)   ? "Effect"
                                                                  : nullptr;
                if (actionLabel) {
                    ImFont* capf = fonts::Caption ? fonts::Caption : ImGui::GetFont();
                    float fs = S(10.0f);
                    ImVec2 ts = capf->CalcTextSizeA(fs, FLT_MAX, 0.0f, actionLabel);
                    float lx = cur.x + (cardw - ts.x) * 0.5f;
                    float ly = cur.y + cardh - ts.y - S(4.0f);
                    cdl->AddRectFilled(ImVec2(lx - S(4.0f), ly - S(2.0f)),
                                       ImVec2(lx + ts.x + S(4.0f), ly + ts.y + S(2.0f)),
                                       theme::U32(theme::HEX_BLACK, 0.68f), S(3.0f));
                    cdl->AddText(capf, fs, ImVec2(lx, ly), theme::U32(theme::HEX_GOLD), actionLabel);
                }
            } else {
                // Chain order badge: green circle + "1"/"2"/"3"… top-left, so a
                // multi-trigger pick reads left-to-right as it's built, matching the
                // select/unselect group's green-highlight language plus the order
                // the user asked to see overlaid on it.
                char nb[4]; std::snprintf(nb, sizeof(nb), "%d", chainOrder);
                ImFont* bf = fonts::Label ? fonts::Label : ImGui::GetFont();
                float bfs = S(15.0f);
                ImVec2 bs = bf->CalcTextSizeA(bfs, FLT_MAX, 0.0f, nb);
                float bcx = cur.x + S(14.0f), bcy = cur.y + S(14.0f);
                float br  = (bs.x > bs.y ? bs.x : bs.y) * 0.65f + S(3.0f);
                cdl->AddCircleFilled(ImVec2(bcx, bcy), br, theme::U32(theme::HEX_GREEN_LIT, 0.92f), 20);
                cdl->AddCircle(ImVec2(bcx, bcy), br, theme::U32(theme::HEX_BLACK, 0.8f), 20, S(1.5f));
                cdl->AddText(bf, bfs, ImVec2(bcx - bs.x*0.5f, bcy - bs.y*0.5f),
                             theme::U32(theme::HEX_BLACK), nb);
            }

            if (hov && id) {
                next_hover_ = hide_id ? kHoverCardBack : id;   // no leak via preview
                // Exact instance, for effect-spotlight matching (see hover_loc_'s
                // comment) — lets a GY/Banish ignition effect that's still
                // chain-pending keep showing its highlight when you hover off
                // the pile and back, same as a field/hand card.
                next_hover_loc_ = (uint8_t)(browse_loc_ & 0x7F);
                next_hover_seq_ = (uint32_t)true_seq;
                next_hover_ctl_ = (uint8_t)browse_player_;
            }

            // Ignition effects AND optional chain triggers now share one
            // select-then-confirm flow: clicking a glowing card only SELECTS it
            // (a second click on the same card deselects it) — the "Use Effect"
            // button drawn under the strip (below the card) is the actual confirm
            // for either kind, so a stray click on the art can't fire an effect by
            // accident and the browser can offer the next option afterward instead
            // of closing.
            if ((hasAct || hasChain) && ImGui::IsItemClicked(ImGuiMouseButton_Left))
                browse_activate_sel_ = (browse_activate_sel_ == i) ? -1 : i;
            if (hasAct && i == browse_activate_sel_) {
                sel_found = true;
                sel_action = *actAt;
                sel_is_chain = false;
            }
            // Only OPTIONAL chain options ever reach here — MANDATORY ones never
            // match chainOptAt (see chainIdx's gate above); those go exclusively
            // through the dedicated Forced Effect Browser. Copy the option's
            // fields out rather than holding chainOptAt across frames: dispatching
            // from the "Use Effect" button can resolve synchronously and refill
            // engine::ChainOptions() with a fresh list right away, which would
            // leave a held pointer dangling.
            if (hasChain && chainOrder <= 0 && i == browse_activate_sel_) {
                sel_found = true;
                sel_is_chain = true;
                sel_chain_idx = chainIdx;
                if (chainOptAt) sel_chain_opt = *chainOptAt;
            }
            if (browse_select_ && selectable &&
                ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                if (overlay_pick) {
                    // Overlay materials may share a passcode, so pick by the
                    // viewer index (matches the candidate order).
                    engine::SelectOverlayCandidate(i);
                    if (!engine::AwaitingCardSelect()) {
                        browse_active_ = false;
                        browse_explicit_.clear();
                    }
                } else {
                    // Unique (location, sequence, controller) select -- never code
                    // alone, which could resolve to the wrong player's same-code copy.
                    engine::SelectCardAt((uint8_t)browse_loc_,
                        (uint32_t)true_seq, (uint8_t)browse_player_);
                    if (!engine::AwaitingCardSelect()) browse_active_ = false;
                }
            }
            // Special-summon picker: clicking a card runs its summon procedure from
            // whichever pile the picker was opened on (Extra / GY / Banished / Deck).
            if (summonable && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                engine::SpSummonByCode(id, (uint8_t)browse_loc_);
                browse_active_ = false;
                browse_extra_summon_ = false;
                browse_explicit_.clear();
            }
            ImGui::PopID();
        }
        // The selected card no longer has a valid activate/chain option this frame
        // (the idle/chain options changed underneath us) — drop the stale
        // selection so the button below doesn't try to fire something that's gone.
        if (browse_activate_sel_ >= 0 && !sel_found) browse_activate_sel_ = -1;
    }
    prompt::EndFlow(w, flow, o);

    // "Use effect" sends the card picked above, an ignition effect or an optional chain
    // trigger alike. The window stays while there is more to pick here; the checks at the
    // top close it once there is not. Mandatory effects are ordered and sent from
    // RenderForcedEffectBrowser, never from here.
    const bool use = acting && browse_activate_sel_ >= 0 && sel_found;
    const int hit = browse_select_ ? PickFoot(w) : prompt::Foot(w, acting ? "Use effect" : nullptr, "Close", use);
    prompt::End(w);
    if (browse_select_ && hit) { engine::FinishCardSelection(); return; }
    if (hit == 1) {
        // IS THERE ANYTHING ELSE TO PICK IN HERE? Counted BEFORE the dispatch,
        // because sending clears the engine's option list.
        //
        // Committing an effect used to leave this browser open through the
        // core's pacing hold (the chaining flash), and by then the only row the
        // focused filter could still find was the card just sent — it stays in
        // ChainLinks() so its link badge survives. The window therefore
        // appeared to close and immediately reopen as a fresh, one-card pile
        // showing the effect already being used, highlighted, and then shut
        // itself again when the hold ended. Nothing was pickable in it for that
        // entire time.
        //
        // The pacing grace itself is still right — it is what lets a run of
        // triggers in one pile be answered in a single window instead of it
        // slamming shut between them. It just must not apply when this pile has
        // nothing left to offer, which is the common case and the one Aimer hit.
        const uint8_t cbl = (uint8_t)(browse_loc_ & 0x7F);
        int others_here = 0;
        if (sel_is_chain) {
            // A chain activation ends this window, full stop. Counting the
            // other options first was wrong: they are alternatives to the one
            // being sent, not a queue, and the core does not re-offer them
            // (see the guard at the top of this function). Closing on the same
            // frame as the send means the dead one-card view never draws even
            // once, so the activation animation comes up on a clear board.
            others_here = 0;
        } else {
            for (auto& a : engine::IdleActions())
                if (a.kind == engine::IdleKind::Activate &&
                    (a.location & 0x7F) == cbl &&
                    !(a.sequence == sel_action.sequence && a.code == sel_action.code))
                    ++others_here;
        }
        if (sel_is_chain) {
            // What this browser BELIEVES it's sending, logged before the
            // send so it can be diffed against the engine's own "CHAIN
            // option[]"/"ACTIVATE index=" lines for the same event — added
            // for a bug report that a deck-triggered chain's selection UI
            // showed the wrong card. sel_chain_opt was captured this same
            // frame (see the per-card loop above), so this is exactly what
            // the player was looking at when they clicked, not a stale copy.
            engine::DebugLog(
                "[ui] pile chain confirm: browse_loc=%02X browse_player=%d row=%d "
                "-> idx=%d code=%u loc=%02X seq=%u con=%u\n",
                (uint8_t)browse_loc_, browse_player_, browse_activate_sel_,
                sel_chain_idx, sel_chain_opt.code, sel_chain_opt.location,
                sel_chain_opt.sequence, sel_chain_opt.controller);
            engine::ActivateChainByIndex(sel_chain_idx);
            SpotlightChainActivation(sel_chain_opt.code, sel_chain_opt.desc,
                                     sel_chain_opt.location, sel_chain_opt.sequence,
                                     sel_chain_opt.controller);
        } else {
            SpotlightIdleActivation(sel_action.code, sel_action.desc, sel_action.location,
                                    sel_action.sequence, sel_action.controller);
            engine::ChooseIdleAction(sel_action);
        }
        browse_activate_sel_ = -1;
        // Nothing else in this pile can be chosen, so the decision is over:
        // close now rather than riding the pacing hold with a dead, unpickable
        // window on screen. The activation itself is unaffected — the cut-in
        // spotlight is its own overlay and the chain link's badge is read live
        // from the engine, neither of which needs this browser to be open.
        //
        // Flags only: the guard at the top of this function closes it on the next frame.
        if (others_here == 0) {
            browse_active_       = false;
            browse_chain_        = false;
            browse_activate_     = false;
            browse_extra_summon_ = false;
        }
    }
    if (hit == 2) {
        browse_active_ = false;
        browse_explicit_.clear();
        browse_extra_summon_ = false;
        browse_activate_ = false;
        // Closing manually mid-chain doesn't decline anything already SENT —
        // those picks stand (the core keeps them; badges are read live from
        // engine::ChainLinks(), not local state) — it just drops OUT of the
        // picker. Any still-QUEUED mandatory picks (forced_order_, gold badges,
        // never sent) are deliberately left alone rather than cleared here —
        // the Forced Effect Browser's "Confirm" button still shows and can
        // send them even with this pile browser closed (forced_order_ isn't
        // scoped to it).
        browse_chain_ = false;
        browse_activate_sel_ = -1;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Plain pile preview — read-only, opened ONLY by double-click. Deliberately a
// separate overlay (pv_*) from the action browser above: it never touches
// browse_active_/browse_chain_/etc, so it can be popped open just to look at a
// pile's full contents while an ordered "Use Effect" chain pick is still in
// progress in the other window — closing this one never disturbs that one.
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderPilePreview(App& app) {
    (void)app;
    if (!pv_active_) return;

    duel::State& st = duel::Current();
    if (pv_player_ < 0 || pv_player_ > 1) { pv_active_ = false; return; }
    duel::Board& b = st.players[pv_player_];

    std::vector<duel::CardInst> ordered_pile;
    switch (pv_loc_) {
        case 0x01: ordered_pile.assign(b.deck.rbegin(), b.deck.rend());     break;
        case 0x40: ordered_pile.assign(b.extra.rbegin(), b.extra.rend());   break;
        case 0x10: ordered_pile.assign(b.grave.rbegin(), b.grave.rend());   break;
        case 0x20: ordered_pile.assign(b.banish.rbegin(), b.banish.rend()); break;
        default:   ordered_pile.assign(b.grave.rbegin(), b.grave.rend());   break;
    }
    const std::vector<duel::CardInst>* pile = &ordered_pile;

    const float cardh = S(150.0f), cardw = cardh * 0.685f, cpad = S(10.0f);
    const prompt::Flow flow = prompt::Lay({ (int)pile->size() }, cardw, cardh, cpad, 0.0f, 0.0f, 5);
    char have[24];
    std::snprintf(have, sizeof(have), "%d", (int)pile->size());
    // A little down and to the right of the action browser, for when both are open.
    prompt::Win w;
    prompt::Begin(w, "##pilepreview", prompt::FlowW(flow), prompt::HeadH(0, nullptr) + flow.view + prompt::FootH(),
                  ImVec2(mat_x_ + mat_w_ * 0.5f + S(46.0f), ImGui::GetIO().DisplaySize.y * 0.5f + S(46.0f)), pv_title_, have, 0, nullptr);
    const ImVec2 o = prompt::BeginFlow(w, flow, "##cards");

    if (pile->empty()) {
        ImGui::GetWindowDrawList()->AddText(prompt::Body(), S(16.0f), ImVec2(w.p.x + prompt::kPad(), w.top + cardh * 0.42f), theme::U32(theme::HEX_DP_MUTED), "This location is empty.");
    } else {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        for (int i = 0; i < (int)pile->size(); ++i) {
            const ImVec2 cur(o.x + flow.at[(size_t)i].x, o.y + flow.at[(size_t)i].y);
            ImGui::SetCursorScreenPos(cur);
            ImGui::PushID(i);
            ImGui::InvisibleButton("##pvc", ImVec2(cardw, cardh));
            if (!ImGui::IsItemVisible()) { ImGui::PopID(); continue; }
            bool hov = ImGui::IsItemHovered();
            uint32_t id = (*pile)[i].id;
            // Same gate as the pile browser above — this is the read-only
            // peek at the same pile, so it must not be the easier way in.
            bool hide_id = PileCardIdentityHidden((*pile)[i], pv_player_,
                                                  (uint8_t)pv_loc_);
            // The OPPONENT's Deck and Extra Deck. Both players' machines hold
            // both decklists (the host runs the rules, a guest's mirror is seeded
            // from them), and this read-only peek drew every card in them face-up
            // — the whole of the other player's remaining Deck and Extra Deck,
            // one double-click away. Only face-up cards (a face-up Pendulum, a
            // revealed deck) are public; the rest is a card back. Your own piles
            // are unchanged: what is left of your own decklist is yours to see.
            // This is the read-only preview only — the action browser above is
            // opened by effects that DO reveal an opponent's pile while they
            // resolve, and keeps its own rule.
            // Not in a replay: its stream names every card on both sides and
            // either chair can be watched from, so there is nothing to protect.
            if (!hide_id && pv_player_ != engine::LocalSeat() &&
                (pv_loc_ == 0x01 || pv_loc_ == 0x40) && !replay::Playing() &&
                !(duel::Current().active_test && engine::GetNetRole() == 0))
                hide_id = !LocalCanSee((*pile)[i], pv_player_, (uint8_t)pv_loc_);
            int tw=0, th=0;
            ImTextureID tex = hide_id ? CardBack(cardh, &tw, &th)
                                      : textures::GetScaled(id, (int)cardh, &tw, &th);
            if (tex)
                DrawCardFit(cdl, tex, tw, th, cur, ImVec2(cur.x+cardw, cur.y+cardh));
            else
                cdl->AddRectFilled(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                                   theme::U32(0x241830), S(4.f));
            if (hov) {
                cdl->AddRect(cur, ImVec2(cur.x+cardw,cur.y+cardh),
                             theme::U32(theme::HEX_GOLD), S(4.f), 0, S(2.5f));
                if (id) next_hover_ = hide_id ? kHoverCardBack : id;
            }
            ImGui::PopID();
        }
    }
    prompt::EndFlow(w, flow, o);
    if (prompt::Foot(w, nullptr, "Close", true)) pv_active_ = false;
    prompt::End(w);
}

// ─────────────────────────────────────────────────────────────────────────────
// Grouped multi-location selection window
//
// When the core asks you to select cards that live across several locations
// (e.g. Fusion materials from Hand + Deck + Graveyard), this window lists ALL of
// them sorted into per-location blocks, each under a "HAND / MAIN DECK / …"
// header. Each card is toggled by its exact instance (location+sequence), so a
// chosen Deck/GY material can be clicked again to DE-select it — which a by-code
// pick couldn't do reliably. Picks turn green; click again to remove.
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderSelectGrouped(App& app) {
    (void)app;
    // A material just picked is held in sight for a moment before the core goes on: the
    // window stays up through it as it was, with that card and the count lit.
    const bool held = engine::MaterialHoldActive();
    if (!select_grouped_ || !(engine::AwaitingCardSelect() || held)) return;
    // Hold the selection back while the excavation reveal is still flipping cards up
    // at the deck, so you pick AFTER seeing what was excavated.
    if (reveal_t_ >= 0.0f) return;
    if (!held && Arriving()) return;                  // and until a Summon has finished playing

    struct Entry { uint32_t code; uint8_t loc; uint32_t seq; uint8_t con; };
    struct Group { uint8_t loc; const char* label; std::vector<Entry> cards; };
    static Group groups[7] = {
        { 0x04, "Monster Zones",      {} },
        { 0x08, "Spell & Trap Zones", {} },
        { 0x02, "Hand",               {} },
        { 0x01, "Deck",               {} },
        { 0x40, "Extra Deck",         {} },
        { 0x10, "Graveyard",          {} },
        { 0x20, "Banished",           {} },
    };
    static bool foot = false;
    if (!held) { foot = PickHasFoot(); for (auto& g : groups) g.cards.clear(); }
    if (!held) for (const auto& c : engine::CardChoices()) {
        uint8_t l = c.location;
        if (l & 0x80) continue;                       // overlay → its own viewer
        // Omit materials that can't belong to any valid selection (the no-waste
        // ones) so the previewer lists only actually-usable picks. Already picked
        // cards pass — IsSelectableAt returns true for them so they can be
        // un-picked — and empty groups then fall out via the size checks below.
        //
        // THIS is the only selectability gate in the window. The draw loop below
        // used to ask the same question again per card per frame, which on a
        // SELECT_SUM prompt means running a subset-sum search twice over; it now
        // trusts this filter, so an entry existing at all means it can be clicked.
        if (!engine::IsSelectableAt(l, c.sequence, c.controller, c.code)) continue;
        for (auto& g : groups)
            if (g.loc == l) { g.cards.push_back({ c.code, l, c.sequence, c.controller }); break; }
    }
    // Asked one card at a time, the core lists the picked cards after the rest. Back in the
    // order it gives a whole list, so that no card changes place when one is picked.
    if (!held && engine::CardSelectOneByOne())
        for (auto& g : groups)
            std::stable_sort(g.cards.begin(), g.cards.end(), [&](const Entry& x, const Entry& y) {
                if (x.con != y.con) return x.con < y.con;
                return (g.loc & 0x71) ? x.seq > y.seq : x.seq < y.seq;     // piles from the top
            });
    int total = 0;
    for (auto& g : groups) total += (int)g.cards.size();
    if (total == 0) return;

    const float cardh = S(140.0f), cardw = cardh * 0.685f, cpad = S(9.0f);
    std::vector<int> counts;
    for (auto& g : groups) counts.push_back((int)g.cards.size());
    const prompt::Flow flow = prompt::Lay(counts, cardw, cardh, cpad, S(26.0f), S(22.0f), 6);

    // What is asked for, and how much of it is picked.
    std::string hint = engine::SelectHintText();
    if (hint.empty()) hint = "Select cards";
    const std::string have = prompt::PickCount();
    const uint32_t asks = engine::AskingCard();
    prompt::Win w;
    prompt::Begin(w, "##selgrouped", prompt::FlowW(flow), prompt::HeadH(asks, hint.c_str()) + flow.view + (foot ? prompt::FootH() : prompt::kPad()),
                  ImVec2(mat_x_ + mat_w_ * 0.5f, ImGui::GetIO().DisplaySize.y * 0.5f), "Select cards", have.c_str(), asks, hint.c_str());
    if (w.on_card) next_hover_ = asks;
    const ImVec2 o = prompt::BeginFlow(w, flow, "##cards");
    ImDrawList* cdl = ImGui::GetWindowDrawList();

    int uid = 0;
    size_t gi = 0;
    bool clicked = false;
    for (auto& g : groups) {
        const ImVec2 hp = flow.heads[gi++];
        if (g.cards.empty()) continue;
        prompt::GroupHead(g.label, ImVec2(o.x + hp.x, o.y + hp.y), std::max(cardw + S(12.0f), g.cards.size() * (cardw + cpad) - cpad));

        for (auto& e : g.cards) {
            const ImVec2 cur(o.x + flow.at[(size_t)uid].x, o.y + flow.at[(size_t)uid].y);
            ImGui::SetCursorScreenPos(cur);
            ImGui::PushID(uid++);
            ImGui::InvisibleButton("##sc", ImVec2(cardw, cardh));
            const bool hov = ImGui::IsItemHovered();
            if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (!ImGui::IsItemVisible()) { ImGui::PopID(); continue; }      // scrolled out of sight

            // ── Draw the BACK for a candidate we are not entitled to identify ──
            // Round 251: "my friend was setting his cards facedown, and i had no
            // public knowledge on those cards and what they were. but when i went
            // to target cards on the field, it showed what the cards were instead
            // of their back covers."
            //
            // The core sends a real passcode for every candidate — it has to name
            // the card somehow — so this list happily drew the front of an
            // opponent's Set monster while the board behind it drew the back.
            // Targeting a face-down card is meant to be a blind pick, so that was
            // a straight leak of information the player had not earned.
            //
            // CandidateIdentityHidden is the board's own rule (LocalCanSee), asked
            // about this candidate's zone, so the list and the board can no longer
            // disagree. It is scoped to field zones — a Deck or opposing-Hand
            // candidate is revealed BY being offered, and hiding those would turn
            // every search into a row of anonymous backs. See its comment.
            const bool hide_id = CandidateIdentityHidden(e.loc, e.seq, e.con, e.code);
            int tw = 0, th = 0;
            ImTextureID tex = hide_id ? CardBack(cardh, &tw, &th)
                                      : textures::GetScaled(e.code, (int)cardh, &tw, &th);
            if (tex)
                DrawCardFit(cdl, tex, tw, th, cur, ImVec2(cur.x + cardw, cur.y + cardh));
            else
                cdl->AddRectFilled(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                                   theme::U32(0x241830), S(4.f));

            bool picked = held ? engine::MaterialHoldAt(e.loc, e.seq, e.con) : engine::IsSelectedAt(e.loc, e.seq, e.con);
            // No selectability test here, deliberately. The build loop above already
            // dropped every candidate IsSelectableAt refuses — with these exact four
            // arguments — and nothing between there and here can change its answer
            // (the one mutator, SelectCardAt below, breaks out of both loops on the
            // same statement). So every entry that reaches this point is selectable
            // by construction.
            //
            // Asking again was not just redundant, it was the expensive half of this
            // window: on a SELECT_SUM prompt IsSelectableAt falls through to an
            // unmemoised subset-sum, so the list was paying that twice per candidate
            // per frame for an answer it already had. The dim "not usable" branch
            // that used to live here went with it — it had been unreachable since the
            // build loop took over the filtering.
            if (picked) {
                // Picked: the colour the board uses for a chosen card, a light
                // wash of it over the card, same rim weight as the unpicked ones.
                cdl->AddRectFilled(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                                   (PickedRim() & ~IM_COL32_A_MASK) | (60u << IM_COL32_A_SHIFT), S(4.f));
                cdl->AddRect(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                             PickedRim(), S(4.f), 0, S(3.0f));
            } else {
                // Green for yours, red for theirs — the same language the board
                // wears, so a candidate reads the same in the list and in the zone
                // it came from. This list is exactly where it matters most: it is
                // what opens when the candidates span several zones, so it is the
                // one view that routinely puts both players' cards side by side.
                cdl->AddRect(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                             HueShiftingSelect(e.con != (uint8_t)engine::LocalSeat(), 0.92f),
                             S(4.f), 0, S(3.0f));
            }
            if (hov) {
                // The preview panel is the second door into the same leak: setting
                // next_hover_ to the real code would show the card's full text on
                // the side of the screen we just refused to show on the card. The
                // sentinel is what the board already uses when you hover an
                // opponent's Set card — "something is there, but you are not
                // allowed to know what".
                next_hover_ = hide_id ? kHoverCardBack : e.code;
                cdl->AddRect(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                             theme::U32(theme::HEX_GOLD), S(4.f), 0, S(2.0f));
            }
            if (!held && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                // Toggle this exact instance. In incremental (unselect) mode this
                // sends immediately and the core re-prompts, so we stop drawing the
                // now-stale list this frame; it rebuilds next frame.
                engine::SelectCardAt(e.loc, e.seq, e.con);
                clicked = true;
            }
            ImGui::PopID();
            if (clicked) break;
        }
        if (clicked) break;
    }

    prompt::EndFlow(w, flow, o);

    const int hit = held ? (foot ? prompt::Foot(w, "Confirm", nullptr, false) : 0) : PickFoot(w);
    prompt::End(w);
    if (hit && !held && !clicked) engine::FinishCardSelection();
}

// ─────────────────────────────────────────────────────────────────────────────
// Forced Effect Browser — grouped window for MANDATORY (forced-trigger) chain
// windows. Modeled directly on RenderSelectGrouped above: every candidate,
// wherever it lives, sorted into per-location blocks under a location header.
// The difference is what a click DOES — RenderSelectGrouped toggles a plain
// picked/not-picked selection; here a click toggles this card's place in an
// ORDER (forced_order_), shown as a numbered badge instead of a flat pick, and
// a "Confirm" button inside this same window is the only thing that actually
// sends anything (RenderEffectTerminal drains the queue afterward). Auto-opens
// whenever the engine has a forced window with at least one mandatory option —
// there's no separate "open" call the way RenderPileBrowser needs one.
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderForcedEffectBrowser(App& app) {
    (void)app;
    if (!(engine::AwaitingChain() && engine::ChainForced()) || Arriving()) return;
    const auto& opts = engine::ChainOptions();

    struct Entry { uint32_t code; uint64_t desc; uint8_t loc; uint32_t seq; uint8_t con; };
    struct Group { uint8_t loc; const char* label; std::vector<Entry> cards; };
    Group groups[7] = {
        { 0x04, "Monster Zones",      {} },
        { 0x08, "Spell & Trap Zones", {} },
        { 0x02, "Hand",               {} },
        { 0x01, "Deck",               {} },
        { 0x40, "Extra Deck",         {} },
        { 0x10, "Graveyard",          {} },
        { 0x20, "Banished",           {} },
    };
    for (const auto& o : opts) {
        if (o.optional) continue;                  // optional stays on the board itself
        uint8_t l = (uint8_t)(o.location & 0x7F);   // strip the overlay-material bit
        for (auto& g : groups)
            if (g.loc == l) { g.cards.push_back({ o.code, o.desc, l, o.sequence, o.controller }); break; }
    }
    int total = 0;
    for (auto& g : groups) total += (int)g.cards.size();
    if (total == 0) return;

    auto same = [](const ForcedPick& p, const Entry& e) {
        return p.code == e.code && p.desc == e.desc &&
               p.controller == e.con && p.sequence == e.seq;
    };
    // Prune picks the window no longer offers (content can change between frames
    // as costs/targets resolve mid-chain) before drawing, so a stale badge never
    // shows a number that no longer matches anything actually on offer.
    forced_order_.erase(
        std::remove_if(forced_order_.begin(), forced_order_.end(),
            [&](const ForcedPick& p) {
                for (auto& g : groups) for (auto& e : g.cards) if (same(p, e)) return false;
                return true;
            }),
        forced_order_.end());
    // ── Hard-once-per-turn siblings ─────────────────────────────────────────
    // Two cards offering the SAME effect (same code, same desc, same
    // controller) are one effect wearing two bodies. If that effect is hard
    // once per turn, activating either copy makes the other illegal — and the
    // core simply won't offer the sibling in the next window of the series.
    //
    // But this panel doesn't see that series. ocgcore presents simultaneous
    // mandatory triggers one window at a time (pick one, it re-offers the
    // rest); the panel deliberately collapses that into a single interaction by
    // collecting the whole order up front, from the FIRST window — the one
    // window where both copies are still on the table. Demanding a slot for
    // every card on screen therefore demanded an order for a copy that could
    // never legally resolve, and left Confirm dark with no way forward.
    //
    // So the gate counts EFFECTS, not cards: one representative per group is
    // enough to confirm. Siblings stay clickable rather than being hidden or
    // disabled, because nothing in the engine wrapper tracks once-per-turn
    // state — that lives entirely inside the core — and plenty of mandatory
    // triggers are NOT once per turn, in which case both copies genuinely do
    // have to resolve and the player must still be able to order them. Being
    // wrong in this direction costs one extra Confirm on a window the core
    // re-opens with the leftovers; being wrong in the other direction is the
    // softlock this replaces. That asymmetry is the whole argument.
    struct GKey { uint32_t code; uint64_t desc; uint8_t con; };
    auto group_picked = [&](const Entry& e) {
        for (const auto& p : forced_order_)
            if (p.code == e.code && p.desc == e.desc && p.controller == e.con) return true;
        return false;
    };
    // Distinct effects on offer, and how many of them currently have a
    // representative in the order. Recomputed rather than cached because clicks
    // land in the middle of this function's own card loop.
    auto count_groups = [&](bool picked_only) {
        int n = 0;
        std::vector<GKey> seen;
        for (auto& g : groups) for (auto& e : g.cards) {
            bool dup = false;
            for (auto& s : seen)
                if (s.code == e.code && s.desc == e.desc && s.con == e.con) { dup = true; break; }
            if (dup) continue;
            seen.push_back(GKey{ e.code, e.desc, e.con });
            if (!picked_only || group_picked(e)) ++n;
        }
        return n;
    };
    const int required = count_groups(false);

    // Trivial single-effect case: nothing to order, so pre-fill it — Confirm is
    // then just one click, same convenience RenderEffectTerminal used to give.
    //
    // Keyed on `total`, not on `required`: two copies of one once-per-turn
    // effect are ONE effect but TWO choices, and which body activates is the
    // player's call — the copies can sit in different zones, carry different
    // materials, and leave different things behind.
    if (total == 1 && forced_order_.empty()) {
        for (auto& g : groups)
            if (!g.cards.empty()) {
                const auto& e = g.cards[0];
                forced_order_.push_back(ForcedPick{ e.code, e.desc, e.con, e.seq });
                break;
            }
    }

    const float cardh = S(140.0f), cardw = cardh * 0.685f, cpad = S(9.0f);
    std::vector<int> counts;
    for (auto& g : groups) counts.push_back((int)g.cards.size());
    const prompt::Flow flow = prompt::Lay(counts, cardw, cardh, cpad, S(26.0f), S(22.0f), 6);

    // Effects are counted, not cards: ordering both copies of a repeated one still reads
    // 1 / 1. Said when it comes up, or the dimmed copy looks like a mistake.
    char have[24];
    std::snprintf(have, sizeof(have), "%d / %d", count_groups(true), required);
    const char* say = total == 1 ? "This effect must activate." : required == 1 ? "Click the card to use." : required < total ? "Click them in the order they activate. Second copies may be left out." : "Click them in the order they activate.";
    prompt::Win w;
    prompt::Begin(w, "##forcedeffbrowser", prompt::FlowW(flow), prompt::HeadH(0, say) + flow.view + prompt::FootH(),
                  ImVec2(mat_x_ + mat_w_ * 0.5f, ImGui::GetIO().DisplaySize.y * 0.5f), required > 1 ? "Mandatory effects" : "Mandatory effect", have, 0, say);
    const ImVec2 o = prompt::BeginFlow(w, flow, "##cards");
    ImDrawList* cdl = ImGui::GetWindowDrawList();

    int uid = 0;
    size_t gi = 0;
    for (auto& g : groups) {
        const ImVec2 hp = flow.heads[gi++];
        if (g.cards.empty()) continue;
        prompt::GroupHead(g.label, ImVec2(o.x + hp.x, o.y + hp.y), std::max(cardw + S(12.0f), g.cards.size() * (cardw + cpad) - cpad));

        for (auto& e : g.cards) {
            const ImVec2 cur(o.x + flow.at[(size_t)uid].x, o.y + flow.at[(size_t)uid].y);
            ImGui::SetCursorScreenPos(cur);
            ImGui::PushID(uid++);
            ImGui::InvisibleButton("##fc", ImVec2(cardw, cardh));
            const bool hov = ImGui::IsItemHovered();
            if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            int tw = 0, th = 0; ImTextureID tex = textures::GetScaled(e.code, (int)cardh, &tw, &th);
            if (tex)
                DrawCardFit(cdl, tex, tw, th, cur, ImVec2(cur.x + cardw, cur.y + cardh));
            else
                cdl->AddRectFilled(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                                   theme::U32(0x241830), S(4.f));

            int ord = 0;
            for (size_t k = 0; k < forced_order_.size(); ++k)
                if (same(forced_order_[k], e)) { ord = (int)k + 1; break; }
            if (ord > 0) {
                cdl->AddRectFilled(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                                   theme::U32(theme::HEX_GOLD, 0.20f), S(4.f));
                cdl->AddRect(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                             theme::U32(theme::HEX_GOLD), S(4.f), 0, S(4.0f));
            } else if (group_picked(e)) {
                // Another copy of this exact effect already holds a place in
                // the order, so this one is no longer required. Dimmed, and the
                // live green "pick me" border swapped for a flat, quiet one —
                // but still clickable, because a mandatory trigger that ISN'T
                // once per turn really does want both copies chained.
                cdl->AddRectFilled(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                                   theme::U32(theme::HEX_BLACK, 0.55f), S(4.f));
                cdl->AddRect(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                             theme::U32(theme::HEX_GOLD, 0.28f), S(4.f), 0, S(2.0f));
            } else {
                cdl->AddRect(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                             HueShiftingGreen(0.92f), S(4.f), 0, S(3.0f));
            }
            if (hov) {
                next_hover_ = e.code;
                cdl->AddRect(cur, ImVec2(cur.x + cardw, cur.y + cardh),
                             theme::U32(theme::HEX_GOLD), S(4.f), 0, S(2.0f));
            }
            if (ord > 0) {
                // Order badge — gold circle + number, top-left.
                char nb[4]; std::snprintf(nb, sizeof(nb), "%d", ord);
                ImFont* bf = fonts::Label ? fonts::Label : ImGui::GetFont();
                float bfs = S(15.0f);
                ImVec2 bs = bf->CalcTextSizeA(bfs, FLT_MAX, 0.0f, nb);
                float bcx = cur.x + S(14.0f), bcy = cur.y + S(14.0f);
                float br  = (bs.x > bs.y ? bs.x : bs.y) * 0.65f + S(3.0f);
                cdl->AddCircleFilled(ImVec2(bcx, bcy), br, theme::U32(theme::HEX_GOLD, 0.92f), 20);
                cdl->AddCircle(ImVec2(bcx, bcy), br, theme::U32(theme::HEX_BLACK, 0.8f), 20, S(1.5f));
                cdl->AddText(bf, bfs, ImVec2(bcx - bs.x*0.5f, bcy - bs.y*0.5f),
                             theme::U32(theme::HEX_BLACK), nb);
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                // Toggle: un-pick removes and later picks renumber (vector order);
                // pick appends as the next free number.
                if (ord > 0) forced_order_.erase(forced_order_.begin() + (ord - 1));
                else          forced_order_.push_back(ForcedPick{ e.code, e.desc, e.con, e.seq });
            }
            ImGui::PopID();
        }
    }

    prompt::EndFlow(w, flow, o);

    // Ready once every distinct EFFECT has a place in the order, not every card: two bodies
    // of one hard-once-per-turn effect only ever make one link. It can't be declined.
    const bool ready = !forced_order_.empty() && count_groups(true) == required;
    if (prompt::Foot(w, "Confirm", nullptr, ready)) {
        forced_queue_ = forced_order_;
        forced_order_.clear();
        forced_dispatch_active_ = true;
    }
    prompt::End(w);
}

// ─────────────────────────────────────────────────────────────────────────────
// Effect Terminal — state machine (no UI of its own) for MANDATORY chain windows.
//
// The core opens a chain window (MSG_SELECT_CHAIN) for many things, but the ones
// that used to freeze the duel are the END-PHASE and lingering/trigger windows:
// a card's effect MUST go on the chain, with no way to just glance at it and
// pass. The actual picking/ordering UI lives in RenderForcedEffectBrowser (a
// dedicated grouped window, auto-opened whenever a forced window has mandatory
// options — see its own doc comment); this function just resets state when the
// chain window closes and drains the confirmed queue (forced_queue_) one pick
// per frame once that browser's Confirm button has been pressed — see
// forced_dispatch_active_ below.
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderEffectTerminal(App& app) {
    (void)app;
    if (!engine::AwaitingChain()) {
        // No chain window open. Drop any half-built ordering (a new window's
        // options renumber, so pre-"Okay" picks can't carry across) — but KEEP
        // the confirmed queue: mid-dispatch the core routinely closes the window
        // (targets, costs, resolutions) before re-opening it for the remainder.
        forced_order_.clear();
        if (forced_queue_.empty()) forced_dispatch_active_ = false;
        return;
    }
    const auto& opts = engine::ChainOptions();
    if (opts.empty()) return;
    bool forced = engine::ChainForced();

    // The terminal is ONLY for MANDATORY resolves — a card whose effect must go on
    // the chain (temporary-banish returns, continuous/lingering triggers, forced
    // end-phase effects). Optional "do you want to respond?" windows (forced=0)
    // fire constantly and should stay quiet: the player just clicks a glowing card
    // to activate or right-clicks to pass, with no modal popping up. Optional
    // yes/no resolves come through MSG_SELECT_EFFECTYN (RenderEffectChoices).
    if (!forced) return;

    // Every MANDATORY option in this forced window counts here — not just
    // Duel.RegisterEffect-style no-location resolutions. Even a normal mandatory
    // MONSTER/SPELL/TRAP trigger (e.g. two Traps flipping simultaneously) is
    // included: the hand/field/pile direct-click sites deliberately DON'T offer
    // mandatory options any more (see each site's ".optional" gate) — they're
    // reachable ONLY through RenderForcedEffectBrowser now, so there's exactly
    // one place a mandatory effect can be ordered and sent.
    bool has_registered = false;
    for (auto& o : opts)
        if (!o.optional) { has_registered = true; break; }
    if (!has_registered) return;

    // The actionable rows this window offers (mandatory only).
    std::vector<int> regs;
    for (int i = 0; i < (int)opts.size(); ++i)
        if (!opts[i].optional) regs.push_back(i);

    auto same = [](const ForcedPick& p, const engine::ChainOption& o) {
        return p.code == o.code && p.desc == o.desc &&
               p.controller == o.controller && p.sequence == o.sequence;
    };

    // ── Confirmed queue: auto-dispatch, no panel ─────────────────────────────
    // After "Okay", each time the core re-opens the window with the remaining
    // mandatory effects, send the next confirmed pick — matched by content,
    // since the option indices renumber with every re-offer. A pick that's no
    // longer offered (negated / left the field mid-chain) is silently skipped.
    if (forced_dispatch_active_) {
        while (!forced_queue_.empty()) {
            const ForcedPick fp = forced_queue_.front();
            int send = -1;
            for (int ri : regs)
                if (same(fp, opts[ri])) { send = opts[ri].index; break; }
            forced_queue_.erase(forced_queue_.begin());
            if (send >= 0) {
                engine::ActivateChainByIndex(send);
                SpotlightChainActivation(fp.code, fp.desc, 0, fp.sequence, fp.controller);
                return;   // window re-opens for the rest; resume next frame
            }
        }
        forced_dispatch_active_ = false;   // queue drained → fresh windows get a panel
        return;
    }

    // ── Ordering panel ───────────────────────────────────────────────────────
    // Prune picks the window no longer offers (content can change between
    // frames), then auto-assign the trivial single-effect case so it's just
    // one "Okay" click.
    forced_order_.erase(
        std::remove_if(forced_order_.begin(), forced_order_.end(),
            [&](const ForcedPick& p) {
                for (int ri : regs) if (same(p, opts[ri])) return false;
                return true;
            }),
        forced_order_.end());
    if (regs.size() == 1 && forced_order_.empty()) {
        const auto& o = opts[regs[0]];
        forced_order_.push_back(ForcedPick{ o.code, o.desc, o.controller, o.sequence });
    }

    // No panel drawn here any more. Ordering now happens by clicking the actual
    // card art wherever it lives — hand, field, or the pile browser — each of
    // which toggles this SAME forced_order_ state directly (gold highlight +
    // badge). Confirming is a single dedicated "Confirm" button drawn in the
    // Card Previewer (RenderInfoPanel), so there's exactly one place that
    // commits the order, however it was built. This function's only remaining
    // jobs are: reset state when the window closes (top of fn) and drain
    // forced_queue_ one pick per frame once Confirm has been pressed (above).
}

} // namespace kaidan
