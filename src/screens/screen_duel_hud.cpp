// ─────────────────────────────────────────────────────────────────────────────
// screen_duel_hud.cpp — the duel screen's right-hand HUD, split out of
// screen_duel.cpp.
//
// Four panels that stack down the same column, plus the machinery each needs:
//   PushLog / ResetBattleLog / UpdateBattleLog / RenderBattleLog
//       the duel log. UpdateBattleLog derives entries from a per-frame,
//       READ-ONLY diff of duel state, so the log never perturbs the animation
//       system it is describing.
//   RenderPlayerRestrictions   the "cannot special summon this turn" hint list
//   RenderChainToggles         the per-option auto-chain switches
//   RenderInfoPanel            the hovered/focused card readout, plus the
//       effect-spotlight tracking and the Fuzzy* text search that highlights the
//       sentence of a card's text an activated effect corresponds to
//
// These share the log_* / effect_spotlights_ member state and the fold-arrow
// styling, and none of them draw the board — they read duel and engine state and
// present it. Every method is already declared on ScreenDuel in all_screens.hpp,
// so no public header changed.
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
#include "strings.hpp"
#include "audio/sfx.hpp"
#include "util/open_path.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <cstring>
#include <cctype>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <system_error>

namespace kaidan {

namespace fs = std::filesystem;
namespace skin = ui::skin;
using theme::S;
using duel::CardInst;
using duel::Board;

// ── Battle log ────────────────────────────────────────────────────────────────
// PushLog appends an entry (stamped for the slide-in animation). UpdateBattleLog
// derives entries from a per-frame, read-only diff of the duel state so it never
// perturbs the animation system. RenderBattleLog draws the gilded log panel.
void ScreenDuel::PushLog(const std::string& text, int kind, int actor,
                         uint32_t code, uint64_t desc, const duel::CardInst* inst) {
    LogEntry e; e.text = text; e.kind = kind; e.actor = actor;
    e.t = (float)ImGui::GetTime();
    e.code = code;   // nonzero → the row is clickable (shows the card in the previewer)
    e.desc = desc;   // nonzero → clicking also pins that effect's text highlight
    if (inst) {
        // The board hands its cards out const, as drawing must not change them; naming
        // one for the log is not a change anything else can see.
        static uint32_t next = 0;
        if (inst->log_tag == 0) const_cast<duel::CardInst*>(inst)->log_tag = ++next;
        e.tag = inst->log_tag;
        e.hidden = code == 0;
    }
    // Mirrored into the engine log, so a bug report's log shows what the
    // battle log showed.
    engine::DebugLog("[battlelog] %s\n", text.c_str());
    duel_log_.push_back(std::move(e));
    if (duel_log_.size() > 48)
        duel_log_.erase(duel_log_.begin(), duel_log_.begin() + (duel_log_.size() - 48));
}

void ScreenDuel::ResetBattleLog() {
    // Wipe the log and every diff-tracker so a fresh/restarted duel starts with an
    // empty panel and doesn't replay the opening board as if it just happened.
    // log_primed_ = false makes the next UpdateBattleLog re-prime silently.
    duel_log_.clear();
    log_seen_count_  = 0;
    log_primed_      = false;
    log_shown_phase_ = -1;
    log_top_uid_     = 0;
    log_lit_.clear(); log_hover_tag_ = log_pin_tag_ = 0;
    for (int p = 0; p < 2; ++p) {
        for (int i = 0; i < 7; ++i) log_mon_[p][i] = 0;
        for (int i = 0; i < 5; ++i) log_spl_[p][i] = 0;
        log_field_[p]  = 0;
        log_hand_n_[p] = -1;
        log_gy_n_[p]   = -1;
        log_ban_n_[p]  = -1;
    }
}

void ScreenDuel::UpdateBattleLog() {
    // If the engine has (re)started a duel since we last synced, wipe the log and
    // its diff-trackers BEFORE doing any diffing this frame. Doing it here — keyed
    // to the engine's duel identity rather than to a button handler — means a fast
    // restart can never leave a prior-duel entry behind, regardless of frame timing.
    {
        uint64_t ep = engine::DuelEpoch();
        if (ep != log_epoch_) {
            ResetBattleLog();
            // The phase-banner pipeline also carries the previous duel's phase
            // (a restart skips OnEnter), so clear it here too — otherwise the old
            // phase can flash in the banner and seed the new log.
            phase_queue_.clear();
            shown_phase_     = 0;
            last_eng_phase_  = -1;
            phase_timer_     = 0.0f;
            phase_slide_shown_ = 0; phase_slide_code_ = 0; phase_slide_t_ = -1.0f;
            log_epoch_ = ep;
        }
    }
    duel::State& st = duel::Current();
    auto kindOf = [](uint32_t id)->int{
        const Card* c = id ? card_db::Find(id) : nullptr;
        if (!c) return 0;
        if (c->isMonster()) return 1;
        if (c->isTrap())    return 3;
        return 2;
    };
    auto nameOf = [](uint32_t id)->std::string{
        const Card* c = id ? card_db::Find(id) : nullptr;
        return c ? c->name : std::string("a card");
    };
    // A Spell/Trap activation reaches the log twice: the card lands face-up in
    // its zone ("Activated X", or "Field: X") and the chain link then arrives
    // for the same activation. It should read once. This finds the row either
    // path has just written for a card (the last few rows, the last 1.5 s), so
    // the other path can fold into it instead of adding its own.
    auto recentActivation = [this](uint32_t code) -> LogEntry* {
        const float now = (float)ImGui::GetTime();
        int looked = 0;
        for (auto it = duel_log_.rbegin(); it != duel_log_.rend() && looked < 6; ++it, ++looked) {
            if (now - it->t > 1.5f) break;
            if (it->code == code && (it->text.rfind("Activated ", 0) == 0 ||
                                     it->text.rfind("Field: ", 0) == 0))
                return &*it;
        }
        return nullptr;
    };
    // A card put in a hand, drawn ones aside: from the field it returns, from anywhere else it is added.
    auto handRow = [&](const engine::MoveRecord& r, bool see) -> std::string {
        const std::string nm = see ? nameOf(r.code) : std::string("a card");
        if (r.from_loc != 0x04 && r.from_loc != 0x08) return "Added " + nm + " to hand";
        return (see ? nm : std::string("A card")) + " returned to hand";
    };
    for (int p = 0; p < 2; ++p) {
        auto& pl = st.players[p];
        const int actor = (p == engine::LocalSeat()) ? 1 : 2;   // 1 = you, 2 = opponent
        // Monster zones (0..4) + Extra Monster Zones (5..6).
        for (int i = 0; i < 7; ++i) {
            uint32_t cur = (i < 5) ? pl.monster[i].id      : pl.extra_mon[i-5].id;
            bool     fup = (i < 5) ? pl.monster[i].face_up : pl.extra_mon[i-5].face_up;
            if (cur != log_mon_[p][i]) {
                if (log_primed_ && cur != 0) {
                    // A face-DOWN Set isn't public knowledge, so don't name it in the
                    // log for either side — just record that a card was set.
                    std::string nm = !fup ? "a monster" : nameOf(cur);
                    char b[180]; std::snprintf(b, sizeof(b), "%s %s",
                        fup ? "Summoned" : "Set", nm.c_str());
                    // Clickable only when the card is public (face-up) — a set
                    // card's identity must not leak through a log click.
                    PushLog(b, kindOf(cur), actor, fup ? cur : 0, 0, (i < 5) ? &pl.monster[i] : &pl.extra_mon[i-5]);
                    // Remember which zone this row is about, so the promotion pass
                    // at the end of this function can name it if the card is
                    // confirmed public later. See LogEntry::set_code.
                    if (!fup && !duel_log_.empty()) {
                        LogEntry& e = duel_log_.back();
                        e.set_code = cur;
                        e.set_con  = (uint8_t)p;
                        e.set_loc  = 0x04;
                        e.set_seq  = (uint32_t)i;
                    }
                }
                log_mon_[p][i] = cur;
            }
        }
        // Spell/Trap zones.
        for (int i = 0; i < 5; ++i) {
            uint32_t cur = pl.spell[i].id;
            bool     fup = pl.spell[i].face_up;
            if (cur != log_spl_[p][i]) {
                // Already written by this activation's chain link (it arrived
                // first): one row is enough.
                if (log_primed_ && cur != 0 && !(fup && recentActivation(cur))) {
                    // Face-down Set spell/trap: hidden info, so don't name it.
                    std::string nm = !fup ? "a card" : nameOf(cur);
                    char b[180]; std::snprintf(b, sizeof(b), "%s %s",
                        fup ? "Activated" : "Set", nm.c_str());
                    PushLog(b, kindOf(cur), actor, fup ? cur : 0, 0, &pl.spell[i]);
                    if (!fup && !duel_log_.empty()) {
                        LogEntry& e = duel_log_.back();
                        e.set_code = cur;
                        e.set_con  = (uint8_t)p;
                        e.set_loc  = 0x08;
                        e.set_seq  = (uint32_t)i;
                    }
                }
                log_spl_[p][i] = cur;
            }
        }
        // Field spell.
        if (pl.field.id != log_field_[p]) {
            if (log_primed_ && pl.field.id != 0 &&
                !(LocalCanSee(pl.field, p, 0x08) && recentActivation(pl.field.id))) {
                // A Field Spell SET face-down is not named (same rule as the board).
                const bool see = LocalCanSee(pl.field, p, 0x08);
                char b[180]; std::snprintf(b, sizeof(b), "Field: %s",
                    see ? nameOf(pl.field.id).c_str() : "a Set card");
                PushLog(b, 2, actor, see ? pl.field.id : 0, 0, &pl.field);
            }
            log_field_[p] = pl.field.id;
        }
        // Put in the hand by an effect. Named only to those who may know it.
        int put = 0;
        for (const engine::MoveRecord& r : engine::RecentMoves()) {
            if (r.uid <= log_move_uid_ || r.to_loc != 0x02 || r.to_con != p || (r.from_loc == 0x02 && r.from_con == p)) continue;
            ++put;
            if (!log_primed_ || !settings::LogMovesShown()) continue;
            const bool see = engine::HandMoveSeen(r);
            // Its place in the hand is only pointed at in your own: the other player's is not known.
            const CardInst* inst = nullptr;
            if (see && actor == 1 && !engine::IsSpectator())
                for (const CardInst& c : pl.hand) if (c.id == r.code) inst = &c;
            PushLog(handRow(r, see), see ? kindOf(r.code) : 0, actor, see ? r.code : 0, 0, inst);
            if (!see) duel_log_.back().move_uid = r.uid;
        }
        // Hand draws (what else the hand grew by).
        int hn = (int)pl.hand.size();
        if (log_hand_n_[p] < 0) log_hand_n_[p] = hn;
        else {
            // Filtered at the EMIT site, not at the draw site: the log keeps
            // only its last 48 entries, so a row that was recorded and then
            // hidden would still push a real one out of the window.
            if (log_primed_ && hn - put > log_hand_n_[p] && settings::LogDrawsShown()) {
                int n = hn - put - log_hand_n_[p];
                char b[96]; std::snprintf(b, sizeof(b), "Drew %d card%s",
                    n, n > 1 ? "s" : "");
                PushLog(b, 0, actor);
            }
            log_hand_n_[p] = hn;
        }
        // Graveyard arrivals.
        int gn = (int)pl.grave.size();
        if (log_gy_n_[p] < 0) log_gy_n_[p] = gn;
        else {
            if (log_primed_ && gn > log_gy_n_[p] && settings::LogMovesShown()) {
                uint32_t top = pl.grave.empty() ? 0 : pl.grave.back().id;
                char b[180]; std::snprintf(b, sizeof(b), "%s to Graveyard", nameOf(top).c_str());
                PushLog(b, kindOf(top), actor, top, 0, pl.grave.empty() ? nullptr : &pl.grave.back());
            }
            log_gy_n_[p] = gn;
        }
        // Banishments.
        int bn = (int)pl.banish.size();
        if (log_ban_n_[p] < 0) log_ban_n_[p] = bn;
        else {
            if (log_primed_ && bn > log_ban_n_[p] && settings::LogMovesShown()) {
                uint32_t top = pl.banish.empty() ? 0 : pl.banish.back().id;
                // Banished FACE-DOWN is hidden information: not named.
                if (top && !LocalCanSee(pl.banish.back(), p, 0x20)) top = 0;
                char b[180]; std::snprintf(b, sizeof(b), "%s banished",
                    top ? nameOf(top).c_str() : "A card was");
                PushLog(b, top ? kindOf(top) : 0, actor, top, 0, pl.banish.empty() ? nullptr : &pl.banish.back());
            }
            log_ban_n_[p] = bn;
        }
    }
    // ── Effect activations (chain links) ─────────────────────────────────────
    // Each NEW chain link gets its own row, carrying the activating card's code
    // AND its effect's desc — so clicking the row previews the card with that
    // exact effect's text highlighted. Link numbers start over with every
    // chain, so what has been written is told by uid.
    {
        {
            uint32_t top = log_top_uid_;
            for (const auto* v : { &engine::ChainLinks(), &engine::ForcedActivations() })
            for (const auto& cl : *v) {
                if (cl.code == 0 || cl.uid <= log_top_uid_) continue;
                if (log_primed_) {
                    // A Spell/Trap CARD's activation (not a later effect of a
                    // face-up Continuous card) reads once, as "Activated X":
                    // folded into the row its zone change wrote, which takes
                    // over the effect id so a click still highlights the text;
                    // or written here when there is none — a Set card flipping
                    // face-up to activate changes no zone, so it has no row.
                    // A core without the Kaidan flags reports 0: then a fresh
                    // zone row for a Spell/Trap is the only sign it has.
                    const bool flagged = (cl.act_flags & engine::ACT_FLAG_ACTIVATE_EFFECT) &&
                                         (cl.act_flags & engine::ACT_FLAG_SPELL_TRAP);
                    const int  kind    = kindOf(cl.code);
                    // A Pendulum Monster activated as a Spell into its zone is
                    // a monster by type; the core's Spell/Trap bit says how it
                    // was activated.
                    const bool st_card = (kind == 2 || kind == 3) ||
                                         (cl.act_flags & engine::ACT_FLAG_SPELL_TRAP);
                    LogEntry*  row     = st_card ? recentActivation(cl.code) : nullptr;
                    if (row && row->desc == 0 && (flagged || cl.act_flags == 0)) {
                        row->desc = cl.desc;
                        if (row->text.rfind("Field: ", 0) == 0)
                            row->text = "Activated " + nameOf(cl.code);
                        row->layout_font = nullptr;          // re-wrap the changed text
                        engine::DebugLog("[battlelog] (one row) %s\n", row->text.c_str());
                    } else {
                        char b[180]; std::snprintf(b, sizeof(b), "%s %s",
                            flagged ? "Activated" : "Effect:", nameOf(cl.code).c_str());
                        // Where it was activated: a zone, or its place in a pile or hand.
                        const duel::Board& cb = st.players[cl.controller & 1];
                        const uint8_t at = (uint8_t)(cl.location & 0x7F);
                        const duel::CardInst* inst = FieldCellAt(cl.controller & 1, at, cl.sequence);
                        const std::vector<duel::CardInst>* pile = at == 0x02 ? &cb.hand : at == 0x10 ? &cb.grave : at == 0x20 ? &cb.banish : at == 0x40 ? &cb.extra : nullptr;
                        if (pile && cl.sequence < pile->size()) inst = &(*pile)[cl.sequence];
                        PushLog(b, kind, cl.controller == engine::LocalSeat() ? 1 : 2,
                                cl.code, cl.desc, inst && inst->id == cl.code ? inst : nullptr);
                    }
                }
                if (cl.uid > top) top = cl.uid;
            }
            log_top_uid_ = top;
        }
    }
    // Phase change (uses the latched display phase computed in RenderField).
    if (shown_phase_ != log_shown_phase_) {
        if (log_primed_ && shown_phase_ != 0 && settings::LogPhasesShown()) {
            const char* pn = nullptr;
            switch (shown_phase_) {
                case 0x01: pn = "DP";  break;   // Draw Phase
                case 0x02: pn = "SP";  break;   // Standby Phase
                case 0x04: pn = "MP1"; break;   // Main Phase 1
                case 0x08: case 0x10: case 0x20:
                case 0x40: case 0x80: pn = "BP"; break;   // Battle Phase
                case 0x100: pn = "MP2"; break;  // Main Phase 2
                case 0x200: pn = "EP";  break;  // End Phase
                default: break;
            }
            if (pn) { char b[64]; std::snprintf(b, sizeof(b), "- %s -", pn); PushLog(b, 0, 0); }
        }
        log_shown_phase_ = shown_phase_;
    }

    // ── Name the Sets that have since become public knowledge ────────────────
    // "when moving cards to the field facedown, while the opponent has public
    // knowledge of what is being set ... the battle log should say which card's
    // were Set to the field (only while public) currently it just says Set a Card."
    //
    // The row cannot be written correctly when it is created: a script Sets the
    // card and confirms it a message later, so at the instant the zone fills,
    // nobody is entitled to know what landed there. Hence the re-ask, once per
    // frame, over the rows that are still waiting.
    //
    // Runs at the END of the function on purpose. The Set and the Duel.ConfirmCards
    // that reveals it arrive in the SAME engine batch, so the row pushed above is
    // already promotable on this very pass — no frame where the log flashes "Set a
    // card" and then corrects itself.
    //
    // Three outcomes per pending row, and the two that are not "name it" both end
    // the row's candidacy for good:
    //   - the zone no longer holds this passcode → the card left, or a Set-card
    //     shuffle re-labelled the zones. Either way nothing here can honestly say
    //     which card this row was about, so it stays generic. Forever.
    //   - LocalCanSee still says no → leave it pending and ask again next frame.
    //   - yes → rewrite it, make it clickable, and stop asking. The promotion is a
    //     latch: what you were shown stays shown.
    for (LogEntry& e : duel_log_) {
        if (e.move_uid != 0) {                    // put in a hand unseen, and shown since
            const engine::MoveRecord* r = nullptr;
            for (const engine::MoveRecord& m : engine::RecentMoves()) if (m.uid == e.move_uid) r = &m;
            if (r && engine::HandMoveSeen(*r)) {
                e.text = handRow(*r, true); e.text_height = 0; e.layout_font = nullptr;
                e.kind = kindOf(r->code); e.code = r->code; e.move_uid = 0;
                engine::DebugLog("[battlelog] (now shown) %s\n", e.text.c_str());
            } else if (!r || r->shut) e.move_uid = 0;
        }
        if (e.set_code == 0) continue;
        const duel::CardInst* c = FieldCellAt((int)e.set_con, e.set_loc, e.set_seq);
        if (!c || c->id != e.set_code) { e.set_code = 0; continue; }
        if (!LocalCanSee(*c, (int)e.set_con, e.set_loc)) continue;
        e.text = "Set " + nameOf(e.set_code);
        e.text_height = 0;
        e.kind = kindOf(e.set_code);
        e.code = e.set_code;     // the row becomes clickable, like a face-up one
        e.set_code = 0;          // latched
        e.hidden = false;
    }

    if (!engine::RecentMoves().empty()) log_move_uid_ = std::max(log_move_uid_, engine::RecentMoves().back().uid);
    log_primed_ = true;
}

// Ease the lights of the lines pointed at or picked, and let go of the rest.
void ScreenDuel::UpdateLogLights(float dt) {
    const float now = (float)ImGui::GetTime();
    if (log_pin_tag_ != 0 && now - log_pin_t_ > 2.6f) log_pin_tag_ = 0;
    // One line at a time. A line picked by a click holds until the mouse goes to another;
    // one that only scrolled under a still mouse does not count.
    if (log_pin_tag_ != 0 && log_hover_tag_ != log_pin_tag_) {
        const ImVec2 d = ImGui::GetIO().MouseDelta;
        if (log_hover_tag_ != 0 && (d.x != 0.0f || d.y != 0.0f)) log_pin_tag_ = 0;
        else log_hover_tag_ = 0;
    }
    for (const uint32_t t : { log_hover_tag_, log_pin_tag_ })
        if (t != 0 && LogLitFor(t) <= 0.0f) log_lit_.push_back({ t, 0.001f });
    for (LogLit& l : log_lit_) {
        const float to = l.tag == log_pin_tag_ ? 1.0f : l.tag == log_hover_tag_ ? 0.80f : 0.0f;
        l.k += (to - l.k) * (1.0f - std::exp(-dt * (to > l.k ? 16.0f : 7.0f)));
    }
    log_lit_.erase(std::remove_if(log_lit_.begin(), log_lit_.end(), [&](const LogLit& l) {
        return l.k < 0.01f && l.tag != log_pin_tag_ && l.tag != log_hover_tag_; }), log_lit_.end());
}

// kPanelFoldedH moved to screen_duel_internal.hpp — the duel screen's layout
// positions the restrictions panel from the folded log height, so both files
// must read the same number.

// The disclosure triangle both sidebar plaques wear at the right of their title
// row. Returns true on the frame it's clicked; the caller owns the flag, so the
// arrow never has to know which panel it belongs to.
//
// Drawn as raw triangles rather than a font glyph on purpose: ▼/▶ aren't in the
// Cinzel/serif atlases this UI loads, and a fallback glyph here would be the one
// piece of the sidebar not wearing the same gold.
static bool PanelFoldArrow(ImDrawList* dl, ImVec2 mn, ImVec2 mx, bool open, int id,
                           float fold_t = -1.0f) {
    ImGui::PushID(id);
    ImGui::SetCursorScreenPos(mn);
    ImGui::InvisibleButton("##foldarrow", ImVec2(mx.x - mn.x, mx.y - mn.y));
    const bool hov = ImGui::IsItemHovered();
    const bool hit = ImGui::IsItemClicked();
    ImGui::PopID();

    const float cx = (mn.x + mx.x) * 0.5f, cy = (mn.y + mx.y) * 0.5f;
    float r = (mx.x - mn.x) * 0.28f;
    if (r < S(3.0f)) r = S(3.0f);
    const ImU32 col = theme::U32(duelui::GOLD_MID, hov ? 1.0f : 0.70f);
    if (fold_t >= 0.0f) {
        // The arrow TURNS with the plaque: right (folded) to down (open), the
        // same triangle rotated by the fold's eased progress.
        const float ang = 1.5707963f * fold_t;
        const float cs = std::cos(ang), sn = std::sin(ang);
        const ImVec2 pts[3] = { ImVec2(-r * 0.62f, -r), ImVec2(r * 0.78f, 0.0f), ImVec2(-r * 0.62f, r) };
        ImVec2 q[3];
        for (int i = 0; i < 3; ++i)
            q[i] = ImVec2(cx + pts[i].x * cs - pts[i].y * sn, cy + pts[i].x * sn + pts[i].y * cs);
        dl->AddTriangleFilled(q[0], q[1], q[2], col);
    } else if (open) {
        // ▼ — the body is showing; clicking folds it away.
        dl->AddTriangleFilled(ImVec2(cx - r, cy - r * 0.62f),
                              ImVec2(cx + r, cy - r * 0.62f),
                              ImVec2(cx,     cy + r * 0.78f), col);
    } else {
        // ▶ — folded; clicking opens it.
        dl->AddTriangleFilled(ImVec2(cx - r * 0.62f, cy - r),
                              ImVec2(cx + r * 0.78f, cy),
                              ImVec2(cx - r * 0.62f, cy + r), col);
    }
    return hit;
}

void ScreenDuel::RenderBattleLog(float x, float y, float w, float h) {
    log_hover_tag_ = 0;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pmn(x, y), pmx(x + w, y + h);
    duelui::Plaque(dl, pmn, pmx, duelui::CRIMSON, S(7.0f));

    // The fold arrow belongs to the BATTLE LOG tab and only to it. The Console's
    // copy/clear pair right-aligns in this same row and was there first, so rather
    // than shuffle them left to share the space, the arrow simply isn't drawn while
    // the Console is up and copy/clear keep their original position exactly.
    //
    // Width is reserved here (before the tabs measure themselves) but the arrow is
    // DRAWN after them, so a click that switches tabs takes effect on the same
    // frame and there's never a stale triangle sitting over the console header.
    const float fold_w = (log_tab_ == 0) ? S(20.0f) : 0.0f;

    // ── Tabs: Battle Log ⟷ Console ───────────────────────────────────────────
    // Two clickable tabs replace the old static title. The Console mirrors the
    // engine / [ocgcore] output so Lua script errors (which silently fizzle an
    // effect) are visible while playtesting; a red badge counts pending errors.
    ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();
    {
        float tabsz = S(12.0f);
        float tab_y = y + S(6.0f);
        float tab_h = S(17.0f);
        float tabx  = x + S(10.0f);
        // The arrow took the right end of this row, and at the column's real width
        // the two tabs plus a live error badge were already close to filling it —
        // close enough that a two-digit count would have run under the triangle.
        // So measure the pair first and shrink the whole row to fit, the same way
        // the restrictions title shrinks. Nothing shrinks in the common case; this
        // only bites when the badge is showing.
        {
            const int errn = engine::ConsoleErrorCount();
            float need = lf->CalcTextSizeA(tabsz, FLT_MAX, 0.0f, "BATTLE LOG").x
                       + lf->CalcTextSizeA(tabsz, FLT_MAX, 0.0f, "CONSOLE").x
                       + S(14.0f) + (errn > 0 ? S(18.0f) : 0.0f);
            float room = w - S(20.0f) - fold_w;
            if (need > room && need > 0.0f) tabsz *= (room / need);
        }
        bool want_menu = false;
        auto draw_tab = [&](const char* label, int id, int errn){
            ImVec2 ts = lf->CalcTextSizeA(tabsz, FLT_MAX, 0.0f, label);
            float badge_w = (errn > 0) ? S(18.0f) : 0.0f;
            float tw = ts.x + badge_w;
            ImGui::PushID(7100 + id);
            ImGui::SetCursorScreenPos(ImVec2(tabx, tab_y));
            ImGui::InvisibleButton("##logtab", ImVec2(tw + S(4.0f), tab_h));
            bool hov = ImGui::IsItemHovered();
            if (id == 0) {
                log_title_ = ImVec4(tabx, tab_y, tabx + tw + S(4.0f), tab_y + tab_h);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !settings::PointerInPanel()) want_menu = true;
            }
            if (ImGui::IsItemClicked()) {
                if (id == 1 && log_tab_ != 1) console_seen_ = (size_t)-1;  // force scroll to newest
                log_tab_ = id;
                // Reaching for the Console means you want to READ it, so a folded
                // panel unfolds on the way in. This is also what keeps the Console
                // from being a trap: it has no arrow of its own, so a panel folded
                // on the Battle Log tab would otherwise have no way back open once
                // you switched.
                if (id == 1) log_open_ = true;
            }
            ImGui::PopID();
            bool active = (log_tab_ == id);
            float ty = tab_y + (tab_h - ts.y) * 0.5f;
            if (active) {
                duelui::GoldText(dl, lf, tabsz, ImVec2(tabx, ty), label);
                dl->AddLine(ImVec2(tabx, tab_y + tab_h - S(0.5f)),
                            ImVec2(tabx + ts.x, tab_y + tab_h - S(0.5f)),
                            theme::U32(duelui::GOLD_MID), S(1.6f));
            } else {
                dl->AddText(lf, tabsz, ImVec2(tabx, ty),
                            theme::U32(duelui::PARCH_DIM, hov ? 0.95f : 0.5f), label);
            }
            if (errn > 0) {
                char nb[16]; std::snprintf(nb, sizeof nb, "%d", errn);
                ImVec2 ns = lf->CalcTextSizeA(S(9.0f), FLT_MAX, 0.0f, nb);
                float px = tabx + ts.x + S(4.0f);
                float py = tab_y + (tab_h - S(12.0f)) * 0.5f;
                dl->AddRectFilled(ImVec2(px, py), ImVec2(px + ns.x + S(7.0f), py + S(12.0f)),
                                  IM_COL32(0xD2, 0x24, 0x2C, 0xFF), S(6.0f));
                dl->AddText(lf, S(9.0f), ImVec2(px + S(3.5f), py + S(1.5f)),
                            IM_COL32(255, 255, 255, 255), nb);
            }
            tabx += tw + S(14.0f);
        };
        draw_tab("BATTLE LOG", 0, 0);
        draw_tab("CONSOLE", 1, engine::ConsoleErrorCount());

        // ── Right-click on the title: pictures, or back to text ──────────────
        // One line, always the one you don't have. The same setting as Settings >
        // Advanced > Battle Log Pictures.
        if (want_menu) ImGui::OpenPopup("##logmenu");
        ImGui::SetNextWindowPos(ImVec2(std::floor(log_title_.x), std::floor(log_title_.w + S(3.0f))));
        ImGui::SetNextWindowSize(ImVec2(S(92.0f), 0.0f));
        ImGui::PushStyleColor(ImGuiCol_PopupBg,       theme::Col(theme::HEX_DP_MENU, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border,        theme::Col(theme::HEX_DP_GOLD, 0.55f));
        ImGui::PushStyleColor(ImGuiCol_Header,        theme::Col(theme::HEX_DP_GOLD, 0.16f));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme::Col(theme::HEX_DP_GOLD, 0.14f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,  theme::Col(theme::HEX_DP_GOLD, 0.22f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    ImVec2(0, S(3.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,      ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, S(1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding,    S(3.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,    ImVec2(1.0f, 1.0f));
        if (ImGui::BeginPopup("##logmenu")) {
            log_menu_open_ = true;
            const bool  on = settings::LogPicturesShown();
            const float rh = S(22.0f), ts = S(13.0f);
            const ImVec2 ip = ImGui::GetCursorScreenPos();
            const bool hit = ImGui::Selectable("##pics", false, 0, ImVec2(0, rh));
            ImFont* bf = fonts::Body ? fonts::Body : ImGui::GetFont();
            ImGui::GetWindowDrawList()->AddText(bf, ts, ImVec2(ip.x + S(10.0f), ip.y + (rh - ts) * 0.5f),
                theme::U32(ImGui::IsItemHovered() ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_INK, 1.0f), on ? "Text Only" : "Images");
            if (hit) { settings::SetLogPicturesShown(!on); log_tab_ = 0; log_open_ = true; }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(5);
        ImGui::PopStyleColor(5);
        // Both tabs stay live while folded: clicking CONSOLE with the panel shut
        // switches which body will be there when it opens, which is what someone
        // reaching for the tab means. The error badge stays visible too — the
        // whole point of a count on a folded panel is that it can still call you.

        // "copy" / "clear" affordances, right-aligned, only on the Console tab.
        // Stacked: copy on top, clear beneath it, each taking half the tab row.
        if (log_tab_ == 1) {
            ImFont* cf = fonts::Caption ? fonts::Caption : lf;
            const char* cpy = "copy";
            const char* clr = "clear";
            ImVec2 ps = cf->CalcTextSizeA(S(10.0f), FLT_MAX, 0.0f, cpy);
            ImVec2 cs = cf->CalcTextSizeA(S(10.0f), FLT_MAX, 0.0f, clr);
            float colw = (ps.x > cs.x) ? ps.x : cs.x;
            // Original position, unshifted: this block only ever runs on the
            // Console tab, and the fold arrow is never drawn there.
            float colx = x + w - colw - S(12.0f);
            float halfh = tab_h * 0.5f;

            // ── copy: the whole console log → clipboard ──────────────────────
            ImGui::PushID(7198);
            ImGui::SetCursorScreenPos(ImVec2(colx - S(3.0f), tab_y));
            ImGui::InvisibleButton("##cpycon", ImVec2(colw + S(8.0f), halfh));
            bool phov = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked()) {
                // Copy the whole console, oldest → newest, one line each — the same
                // text shown below, ready to paste into a bug report.
                const auto& lines = engine::ConsoleLog();
                std::string all;
                for (const auto& ln : lines) { all += ln.text; all += '\n'; }
                ImGui::SetClipboardText(all.c_str());
            }
            ImGui::PopID();
            dl->AddText(cf, S(10.0f), ImVec2(colx, tab_y + (halfh - ps.y) * 0.5f),
                        theme::U32(duelui::PARCH_DIM, phov ? 0.95f : 0.45f), cpy);

            // ── clear: nudged down beneath copy ──────────────────────────────
            ImGui::PushID(7199);
            ImGui::SetCursorScreenPos(ImVec2(colx - S(3.0f), tab_y + halfh));
            ImGui::InvisibleButton("##clrcon", ImVec2(colw + S(8.0f), halfh));
            bool chov = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked()) engine::ClearConsoleLog();
            ImGui::PopID();
            dl->AddText(cf, S(10.0f), ImVec2(colx, tab_y + halfh + (halfh - cs.y) * 0.5f),
                        theme::U32(duelui::PARCH_DIM, chov ? 0.95f : 0.45f), clr);
        }
    }

    // Fold arrow — after the tabs, so it reads the tab state those clicks just
    // set rather than the one from the top of the function.
    if (log_tab_ == 0) {
        float ax = x + w - S(20.0f) - S(6.0f), ay = y + S(5.0f);
        if (PanelFoldArrow(dl, ImVec2(ax, ay), ImVec2(ax + S(20.0f), ay + S(19.0f)),
                           log_open_, 7090, g_log_fold_t))
            log_open_ = !log_open_;
    }

    // Folded: the title row IS the panel. Returning here skips the ornament and
    // both scroll children — no BeginChild is opened, so there is nothing to
    // unwind, and the log keeps accumulating entries either way (UpdateBattleLog
    // runs at the call site, not in here). Opening it again shows everything
    // that happened while it was shut.
    // The body waits for the plaque to finish opening (it is laid out for the
    // full height) and leaves at once when it starts to close.
    if (!log_open_ || g_log_fold_t < 0.94f) return;

    float uy = y + S(26.0f);
    // The shared line-and-diamond motif (skin::DiamondRule) — the SAME ornament
    // the card previewer below uses, where it was ornaments/title_underline (a
    // flat gold gem) before. S(8) is the cap the old code used, so the rule sits
    // in exactly the band it always did and list_y below needs no adjustment.
    skin::DiamondRule(dl, x + S(10.0f), uy, w - S(20.0f), 1.0f, S(8.0f));

    // Scrolling entry list.
    float list_y = uy + S(9.0f);
    float list_h = (y + h) - list_y - S(8.0f);
    if (list_h < S(20.0f)) list_h = S(20.0f);

    if (log_tab_ == 1) {
        // ── Console: engine + Lua/[ocgcore] output, errors highlighted ───────
        ImGui::SetCursorScreenPos(ImVec2(x + S(6.0f), list_y));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        duelui::PushScroll();
        ImGui::BeginChild("##duel_console", ImVec2(w - S(12.0f), list_h), false);
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        ImFont* cf = fonts::Caption ? fonts::Caption : ImGui::GetFont();
        float cfsz = S(10.0f);
        const auto& clog = engine::ConsoleLog();

        // ── Wrap width ───────────────────────────────────────────────────────
        // Derived from the child's OWN geometry with the scrollbar lane always
        // reserved, rather than from GetContentRegionAvail(). Two reasons, and
        // both of them are the clipping this console used to do:
        //
        //  * the content region only loses the scrollbar's width once the bar is
        //    actually up, so every line written before the console started
        //    scrolling had wrapped to a width that no longer existed, and their
        //    tails ended up underneath the bar;
        //  * reserving the lane unconditionally also means the paragraphs DON'T
        //    REFLOW the moment the log grows past the panel — the difference
        //    between a log you can read and one that re-breaks under your eyes.
        //
        // Text is drawn at +S(2) and wraps S(6) short of the lane, so there is a
        // real margin on BOTH sides instead of glyphs touching the bevel.
        const float cinner = ImGui::GetWindowWidth()
                           - ImGui::GetStyle().WindowPadding.x * 2.0f
                           - ImGui::GetStyle().ScrollbarSize;
        float cwrap = cinner - S(6.0f);
        if (cwrap < S(24.0f)) cwrap = S(24.0f);

        if (clog.empty()) {
            // Wrapped and laid out like a real row. This used to be a bare
            // AddText with no wrap width at all — which made the one line most
            // players ever see in here also the one line guaranteed to run off
            // the side of the panel. Short now, and wrapped anyway, because the
            // panel narrows with the window and "short" is relative.
            const char* msg = "No Script Errors";
            ImVec2 rp = ImGui::GetCursorScreenPos();
            ImVec2 ts = cf->CalcTextSizeA(cfsz, FLT_MAX, cwrap, msg);
            cdl->AddText(cf, cfsz, ImVec2(rp.x + S(2.0f), rp.y + S(2.0f)),
                         theme::U32(duelui::PARCH_DIM, 0.55f), msg, nullptr, cwrap);
            ImGui::Dummy(ImVec2(cwrap, ts.y + S(4.0f)));
        }
        for (const auto& ln : clog) {
            ImVec2 rp = ImGui::GetCursorScreenPos();
            ImU32 col = ln.error ? IM_COL32(0xFF, 0x6B, 0x52, 0xFF)            // bright red = error
                                 : theme::U32(duelui::PARCH_DIM, 0.82f);
            ImVec2 ts = cf->CalcTextSizeA(cfsz, FLT_MAX, cwrap, ln.text.c_str());
            cdl->AddText(cf, cfsz, ImVec2(rp.x + S(2.0f), rp.y), col,
                         ln.text.c_str(), nullptr, cwrap);
            // Entries are paragraphs, so they get paragraph spacing. A script
            // error that wraps to three lines and the entry after it were S(1.5)
            // apart, which ran consecutive errors together into one grey block
            // with no way to tell where one ended.
            ImGui::Dummy(ImVec2(cwrap, ts.y + S(4.0f)));
        }
        // Follow the tail on new output, unless the user scrolled up to read.
        // console_seen_ is set to -1 to jump to the newest (opening the tab).
        bool near_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - S(28.0f);
        if (near_bottom || console_seen_ == (size_t)-1 || console_seen_ == 0)
            ImGui::SetScrollHereY(1.0f);
        console_seen_ = clog.size();
        ImGui::EndChild();
        duelui::PopScroll();
        ImGui::PopStyleColor();
        return;
    }

    ImGui::SetCursorScreenPos(ImVec2(x + S(6.0f), list_y));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0,0,0,0));
    duelui::PushScroll();
    ImGui::BeginChild("##duel_log", ImVec2(w - S(12.0f), list_h), false);
    ImDrawList* wdl = ImGui::GetWindowDrawList();
    float now = (float)ImGui::GetTime();
    float availw = ImGui::GetContentRegionAvail().x;
    ImFont* sf = fonts::Serif ? fonts::Serif : ImGui::GetFont();
    float badge = std::floor(S(15.0f) + 0.5f), fsz = S(12.0f);
    const bool  pictures = settings::LogPicturesShown();
    const float pic = S(35.0f), ldt = std::min(ImGui::GetIO().DeltaTime, 0.1f);

    if (duel_log_.empty()) {
        ImFont* cf = fonts::Caption ? fonts::Caption : ImGui::GetFont();
        ImVec2 rp = ImGui::GetCursorScreenPos();
        wdl->AddText(cf, S(11.0f), ImVec2(rp.x + S(2.0f), rp.y + S(2.0f)),
                     theme::U32(duelui::PARCH_DIM, 0.6f), "No actions yet.");
    }
    int row_idx = 0;
    for (auto& e : duel_log_) {
        float age = now - e.t;
        float k = age < 0.5f ? (age / 0.5f) : 1.0f;   // ease 0..1
        float slide = (1.0f - k) * S(18.0f);
        float alpha = k < 0.05f ? 0.05f : k;
        ImU32 tint = IM_COL32(255, 255, 255, (int)(alpha * 255.0f));
        ImVec2 rp = ImGui::GetCursorScreenPos();
        float bx = rp.x + S(2.0f) - slide;

        // ── Geometry first (badges → text origin → wrapped height) so the row's
        //    click hit-box is known BEFORE anything draws. ─────────────────────
        const int actorBadge = e.actor == 1 ? 0 : e.actor == 2 ? 1 : 2;
        const bool bn = e.kind >= 1 && e.kind <= 3;
        // Its card's picture in place of the icons, or a card back for one nobody saw.
        // A line about no one card (a draw, a phase) keeps its icon.
        const bool has_pic = pictures && (e.code != 0 || (e.hidden && e.tag != 0));
        float cx = bx + badge + S(3.0f);
        float b2 = std::floor(badge * 0.86f + 0.5f);
        if (bn) cx += b2 + S(2.0f);
        if (has_pic) cx = bx + S(1.0f) + pic + S(2.0f);
        float tx = cx + S(4.0f);
        // Wrap a long entry onto as many lines as it needs, and grow the row to
        // fit ALL of them. There used to be a two-line cap here, with the clip
        // rect below cut to match, and that silently truncated exactly the rows
        // you most want to read — long card names and effect entries lost their
        // tail with no ellipsis to say so. The panel scrolls, so a tall row costs
        // nothing but scroll length, whereas a clipped one costs information.
        //
        // The wrap width is taken from the SETTLED position (hence the `+ slide`,
        // which cancels the slide already baked into `tx`) so the slide-in doesn't
        // reflow the text mid-animation — the line breaks are chosen once and the
        // whole block just glides in.
        float toff = (badge - fsz) * 0.5f; if (toff < 0.0f) toff = 0.0f;
        float wrap_w = (rp.x + availw) - (tx + slide);
        if (wrap_w < S(24.0f)) wrap_w = S(24.0f);
        if (e.text_height <= 0 || e.layout_font != sf ||
            e.font_size != fsz || e.wrap_width != wrap_w) {
            e.text_height = sf->CalcTextSizeA(fsz, FLT_MAX, wrap_w, e.text.c_str()).y;
            e.layout_font = sf;
            e.font_size = fsz;
            e.wrap_width = wrap_w;
        }
        float text_h = e.text_height;
        float row_h = badge;
        float need  = toff + text_h;
        if (need > row_h) row_h = need;
        if (has_pic) {
            row_h = std::max(pic, text_h) + S(4.0f);
            toff  = (row_h - text_h) * 0.5f;
        }

        // ── Click-to-preview: rows that name a public card are clickable — the
        //    card jumps into the previewer, and an effect row (desc != 0) also
        //    pins that exact effect's text highlight there. The button doubles
        //    as the layout advance (it moves the cursor exactly like the old
        //    Dummy did).
        bool hov_row = false;
        if (e.code != 0 || e.tag != 0) {
            ImGui::PushID(7300 + row_idx);
            ImGui::SetCursorScreenPos(rp);
            ImGui::InvisibleButton("##logrow", ImVec2(availw, row_h + S(3.0f)));
            hov_row = ImGui::IsItemHovered();
            if (hov_row) { ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); if (e.tag) log_hover_tag_ = e.tag; }
            const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
            if (clicked && e.tag) { log_pin_tag_ = e.tag; log_pin_t_ = now; }
            if (clicked && e.code != 0) {
                // Show this card in the previewer (kHoverLocUnknown: the log row
                // isn't tied to a live board instance, so spotlight matching
                // falls back to passcode — exactly what the pin below relies on).
                next_hover_     = e.code;
                next_hover_loc_ = kHoverLocUnknown;
                next_hover_seq_ = 0;
                next_hover_ctl_ = 0;
                // One log pin at a time: drop any previous one (link == -2).
                effect_spotlights_.erase(
                    std::remove_if(effect_spotlights_.begin(), effect_spotlights_.end(),
                                   [](const EffectSpotlight& s){ return s.link == -2; }),
                    effect_spotlights_.end());
                if (e.desc != 0) {
                    // Pin the logged effect's highlight. Sentinel instance
                    // (location 0xFB — above the 0x7F mask any real zone entry
                    // uses) so it can never collide with a live activation's
                    // entry, and link == -2 gives it the long "reading" lifetime
                    // in UpdateEffectSpotlight instead of the brief idle glow.
                    effect_spotlights_.push_back(EffectSpotlight{
                        e.code, e.desc, 0xFB, 0xFFFFFFFFu, 0xFF, -2,
                        (float)ImGui::GetTime(), false });
                }
            }
            ImGui::PopID();
        } else {
            ImGui::Dummy(ImVec2(availw, row_h + S(3.0f)));
        }

        // ── Draw (hover brightens the text to gold so clickability is visible) ─
        e.lit += (((log_pin_tag_ != 0 ? e.tag == log_pin_tag_ : hov_row) ? 1.0f : 0.0f) - e.lit) * (1.0f - std::exp(-ldt * 14.0f));
        {
            // Keep hit testing, IDs and scroll extent even for clipped rows.
            if (rp.y + row_h + S(2.0f) < wdl->GetClipRectMin().y ||
                rp.y - S(1.0f) > wdl->GetClipRectMax().y) {
                ++row_idx;
                continue;
            }
            if (e.lit > 0.01f) {
                // The line lights with its card: warm at the bar, gone by the far side.
                const ImVec2 l0(rp.x, rp.y - S(1.5f)), l1(rp.x + availw, rp.y + row_h + S(1.5f));
                const ImU32 warm = IM_COL32(172, 96, 30, (int)(120 * e.lit)), none = IM_COL32(172, 96, 30, 0);
                wdl->AddRectFilledMultiColor(l0, l1, warm, none, none, warm);
                wdl->AddRectFilled(l0, ImVec2(l0.x + S(2.0f), l1.y), IM_COL32(240, 198, 108, (int)(235 * e.lit)));
            }
            ImVec2 uv0, uv1;
            ImTextureID ai = has_pic ? (ImTextureID)0 : textures::LogBadge(actorBadge, (int)badge, uv0, uv1);
            if (has_pic) {
                const ImVec2 p0(std::floor(bx + S(2.0f)), std::floor(rp.y + (row_h - pic) * 0.5f)), p1(p0.x + std::floor(pic), p0.y + std::floor(pic));
                // The artwork and none of the frame, as a square of an 813 x 1185 card:
                // its middle, and half its side. Two windows cover every template: the
                // square one (99..716 x 218..835), and the wide one of the Pendulum,
                // Ambush and Manifest cards (56..757 x 213..738). Every card is shown about
                // the middle of its own, as close up as any other, which keeps the frame
                // well out of it. A card back is taken about the eye of its swirl.
                const Card* pc = e.code != 0 ? card_db::Find(e.code) : nullptr;
                const bool wide = pc && (pc->type_raw & (TYPE_PENDULUM | TYPE_AMBUSH | TYPE_MANIFEST)) != 0;
                float mx_ = 407.5f, my_ = wide ? 475.5f : 526.5f, half = 222.0f;
                if (e.code == 0) { mx_ = 406.5f; my_ = 0.468f * 1185.0f; half = 0.33f * 813.0f; }
                const int ch = (int)(p1.y - p0.y) * 1185 / (int)(half * 2.0f);
                int tw = 0, th = 0;
                ImTextureID t = e.code != 0 ? textures::GetScaled(e.code, ch, &tw, &th) : textures::GetUICrisp(settings::CardBackTexture(), (float)ch, &tw, &th);
                ImVec2 a0((mx_ - half) / 813.0f, (my_ - half) / 1185.0f), a1((mx_ + half) / 813.0f, (my_ + half) / 1185.0f);
                const float ar = th > 0 ? (float)tw / (float)th : 813.0f / 1185.0f;
                if (std::fabs(ar - 813.0f / 1185.0f) > 0.05f) {      // no framed card: the middle of the picture
                    const float fx = std::min(1.0f, 1.0f / ar) * 0.5f, fy = std::min(1.0f, ar) * 0.5f;
                    a0 = ImVec2(0.5f - fx, 0.5f - fy); a1 = ImVec2(0.5f + fx, 0.5f + fy);
                }
                wdl->AddRectFilled(p0, p1, IM_COL32(10, 5, 8, (int)(255 * alpha)));
                if (t) wdl->AddImage(t, p0, p1, a0, a1, tint);
                // Whose it is: blue for you, red for them, gold when lit.
                const float g = e.lit;
                const ImU32 rim = e.actor == 1 ? IM_COL32((int)(70 + 170 * g), (int)(134 + 64 * g), (int)(238 - 130 * g), (int)(235 * alpha))
                                               : IM_COL32((int)(214 + 26 * g), (int)(52 + 146 * g), (int)(58 + 50 * g), (int)(235 * alpha));
                wdl->AddRect(p0, p1, rim, 0.0f, 0, std::max(1.0f, std::floor(S(1.4f))));
            }
            else if (ai) {
                const ImVec2 at(std::floor(bx + 0.5f), std::floor(rp.y + 0.5f));
                wdl->AddImage(ai, at, ImVec2(at.x + badge, at.y + badge), uv0, uv1, tint);
            }
            else {
                uint32_t fc = e.actor==1 ? duelui::T_SPL
                            : e.actor==2 ? duelui::CRIMSON : duelui::GOLD_MID;
                wdl->AddCircleFilled(ImVec2(bx+badge*0.5f, rp.y+badge*0.5f), badge*0.4f,
                                     theme::U32(fc, alpha));
            }
        }
        if (bn && !has_pic) {
            const float bx2 = std::floor(bx + 0.5f) + badge + std::floor(S(3.0f) + 0.5f);
            const float by2 = std::floor(rp.y + 0.5f) + std::floor((badge - b2) * 0.5f);
            ImVec2 uv0, uv1;
            ImTextureID bi = textures::LogBadge(e.kind + 2, (int)b2, uv0, uv1);
            if (bi) wdl->AddImage(bi, ImVec2(bx2, by2), ImVec2(bx2+b2, by2+b2), uv0, uv1, tint);
        }
        ImU32 tcol = hov_row
            ? theme::U32(duelui::GOLD_MID)
            : ((theme::U32(duelui::PARCH) & 0x00FFFFFF) | ((ImU32)(alpha*255.0f) << 24));
        // Clip to the row's OWN full height (text_h, not a fixed cap) so wrapping
        // is the only thing that decides where the text ends. The small pads keep
        // descenders and the leftmost glyph stems from being shaved.
        ImVec4 clip(tx - S(1.0f), rp.y - S(1.0f),
                    rp.x + availw + S(2.0f), rp.y + toff + text_h + S(2.0f));
        wdl->AddText(sf, fsz, ImVec2(tx, rp.y + toff), tcol, e.text.c_str(),
                     nullptr, wrap_w, &clip);
        ++row_idx;
    }
    // Auto-scroll so the newest entry stays visible. SetScrollHereY uses the
    // current cursor (this frame's content), so it lands correctly even when a
    // whole burst of entries is appended at once — unlike SetScrollY(MaxY), which
    // lags a frame behind the content and overshoots on big jumps. We snap on any
    // growth, and otherwise keep following only while the user is near the bottom
    // (so scrolling up to read history isn't yanked away between entries).
    //
    // New entries follow ONLY while the reader is at the bottom. Snapping on
    // every new entry pulled anyone reading back up the log down again the
    // moment an effect activated. "At the bottom" is judged against last
    // frame's extent, i.e. before this frame's new rows, which is what the
    // reader was looking at. A fresh log (count 0) always starts at the end.
    if (!duel_log_.empty()) {
        bool near_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - S(28.0f);
        if (near_bottom || log_seen_count_ == 0) ImGui::SetScrollHereY(1.0f);
    }
    log_seen_count_ = duel_log_.size();
    ImGui::EndChild();
    duelui::PopScroll();
    ImGui::PopStyleColor();
}

// ─────────────────────────────────────────────────────────────────────────────
// RenderPlayerRestrictions — a second battle-log-style plaque, directly under the
// battle log, listing what each PLAYER is currently under rather than what has
// happened. Split in half: your restrictions on top, the opponent's beneath.
//
// The source is MSG_PLAYER_HINT, which the core emits from add_effect /
// remove_effect for any effect flagged EFFECT_FLAG_PLAYER_TARGET|CLIENT_HINT —
// i.e. exactly what a script registers with
//   aux.RegisterClientHint(c, nil, tp, 1, 0, aux.Stringid(id, 2), nil)
// The engine keeps the live set (see engine::PlayerHints); everything about
// LIFETIME is decided over there by the core's own ADD/REMOVE pairs, so a
// "for the rest of this turn" restriction leaves this panel on the exact turn
// boundary the SCRIPT chose and a permanent one simply never leaves. Nothing
// here ages anything out.
//
// The message carries no card code — the description is the whole payload — but
// a description IS a packed aux.Stringid(code, idx), so `desc >> 20` recovers the
// applying card. That's what lets each row lead with the card's NAME and makes
// that name clickable: clicking opens the card in the previewer exactly the way a
// battle-log row does, using the same one-pin-at-a-time spotlight (link == -2).
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderPlayerRestrictions(float x, float y, float w, float h) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pmn(x, y), pmx(x + w, y + h);
    duelui::Plaque(dl, pmn, pmx, duelui::CRIMSON, S(7.0f));

    ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();

    // Fold arrow, same size and same inset as the log's, so the two sit on one
    // vertical line down the right of the column.
    const float fold_w = S(20.0f);
    {
        float ax = x + w - fold_w - S(6.0f), ay = y + S(5.0f);
        if (PanelFoldArrow(dl, ImVec2(ax, ay), ImVec2(ax + fold_w, ay + S(19.0f)),
                           restrict_open_, 7490, g_restrict_fold_t))
            restrict_open_ = !restrict_open_;
    }

    // Title row + ornament, matched to the battle log's so the two plaques read as
    // a matched pair rather than two different widgets stacked.
    {
        float tabsz = S(12.0f);
        float tab_y = y + S(6.0f);
        float tab_h = S(17.0f);
        const char* title = "PLAYER RESTRICTIONS";
        ImVec2 ts = lf->CalcTextSizeA(tabsz, FLT_MAX, 0.0f, title);
        // The title is longer than "BATTLE LOG" and the column is narrow, so shrink
        // it to fit instead of letting it run under the plaque's right edge — and
        // now under the arrow's, which is why the arrow's width comes off first.
        float avail_t = w - S(20.0f) - fold_w;
        if (ts.x > avail_t && ts.x > 0.0f) {
            tabsz *= (avail_t / ts.x);
            ts = lf->CalcTextSizeA(tabsz, FLT_MAX, 0.0f, title);
        }
        duelui::GoldText(dl, lf, tabsz,
                         ImVec2(x + S(10.0f), tab_y + (tab_h - ts.y) * 0.5f), title);
    }

    // Folded: title row only, exactly as the log folds. Nothing here ages hints
    // out (the engine owns their lifetime), so a restriction that came and went
    // while the panel was shut is simply gone when it reopens — correct, and the
    // same thing that would have happened had it been open and scrolled away.
    if (!restrict_open_ || g_restrict_fold_t < 0.94f) return;

    float uy = y + S(26.0f);
    // Same shared ornament, same cap, as the battle log directly above — these
    // two panels are siblings in the sidebar and any difference between their
    // title rules reads as a mistake.
    skin::DiamondRule(dl, x + S(10.0f), uy, w - S(20.0f), 1.0f, S(8.0f));

    // Cut the remaining body exactly in half: you on top, opponent below. Each
    // half owns a small caption and its own scroll child, so the wheel over one
    // side never moves the other.
    float body_y = uy + S(9.0f);
    float body_h = (y + h) - body_y - S(8.0f);
    if (body_h < S(40.0f)) body_h = S(40.0f);
    const float half_h = body_h * 0.5f;
    const float cap_h  = S(14.0f);

    ImFont* sf = fonts::Serif   ? fonts::Serif   : ImGui::GetFont();
    ImFont* cf = fonts::Caption ? fonts::Caption : lf;
    // Half the battle log's row size. Restrictions are reference text you scan
    // rather than a feed you read line by line, and the panel has to hold several
    // multi-line entries per side at once — at log size two entries filled the
    // whole half. Small enough that everything currently on you fits without
    // scrolling is the point.
    // ...which then overshot: at this size the panel held everything but was a
    // squint to read. Nudged back up, and split in two so the card name — the
    // clickable, scannable part of a row — leads a little harder than its body.
    // ...then both got another 5%, and another 10% after that. Multipliers stay
    // compounded against the same base rather than folded into a new base, so the
    // ratio the name holds over its body text (1.20 vs 1.12) survives every pass
    // and each round of feedback is one factor you can read off and change.
    const float base_sz = S(5.5f);
    const float name_sz = base_sz * 1.20f * 1.05f * 1.10f;
    const float body_sz = base_sz * 1.12f * 1.05f * 1.10f;

    const int me  = engine::LocalSeat();
    const int foe = 1 - me;

    // One half. `seat` is a CORE seat (what PlayerHints wants); `side` only
    // distinguishes the two ImGui scopes so their scroll positions and widget IDs
    // can't collide.
    auto draw_half = [&](float hy, int seat, int side, const char* caption) {
        // Caption ("YOU" / "OPPONENT"), dim gold, sitting above its own list.
        {
            ImVec2 cs = cf->CalcTextSizeA(S(10.0f), FLT_MAX, 0.0f, caption);
            dl->AddText(cf, S(10.0f),
                        ImVec2(x + S(10.0f), hy + (cap_h - cs.y) * 0.5f),
                        theme::U32(duelui::GOLD_MID, 0.85f), caption);
            // Hairline out to the right of the caption, so the split between the
            // two halves is readable even when both lists are empty.
            float ly = hy + cap_h * 0.5f;
            dl->AddLine(ImVec2(x + S(12.0f) + cs.x, ly), ImVec2(x + w - S(10.0f), ly),
                        theme::U32(duelui::GOLD_DEEP, 0.35f), S(1.0f));
        }

        float list_y = hy + cap_h;
        float list_h = half_h - cap_h - S(3.0f);
        if (list_h < S(18.0f)) list_h = S(18.0f);

        ImGui::PushID(7500 + side);
        ImGui::SetCursorScreenPos(ImVec2(x + S(6.0f), list_y));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        // These halves scroll the most of any panel here, so they're where the
        // stock grey scrollbar was most obvious. Same gold treatment as every
        // other plaque-backed list now — see duelui::PushScroll.
        duelui::PushScroll();
        ImGui::BeginChild(side == 0 ? "##restrict_you" : "##restrict_foe",
                          ImVec2(w - S(12.0f), list_h), false);
        ImDrawList* wdl = ImGui::GetWindowDrawList();
        float availw = ImGui::GetContentRegionAvail().x - S(4.0f);
        if (availw < S(24.0f)) availw = S(24.0f);

        const auto& hints = engine::PlayerHints(seat);
        if (hints.empty()) {
            ImVec2 rp = ImGui::GetCursorScreenPos();
            wdl->AddText(cf, S(8.0f), ImVec2(rp.x + S(2.0f), rp.y + S(2.0f)),
                         theme::U32(duelui::PARCH_DIM, 0.5f), "None.");
        }

        int row_idx = 0;
        for (const auto& ph : hints) {
            const uint32_t code = (uint32_t)(ph.desc >> 20);

            // Body text. GetDescRaw is deliberate: GetDesc falls back to the card's
            // NAME when the string slot isn't authored, which here would print
            // "Foo: Foo". Raw returns "" instead, and we say something honest.
            std::string body = strings::GetDescRaw(ph.desc);

            // Name. The card database is the better source (it's what the rest of
            // the duel screen shows), with the string table behind it for a card
            // that isn't in the loaded db.
            std::string name;
            if (code != 0) {
                const Card* cd = card_db::Find(code);
                if (cd && !cd->name.empty()) name = cd->name;
                else                         name = strings::GetCardName(code);
            }
            if (body.empty())
                body = name.empty() ? std::string("Ongoing effect")
                                    : std::string("is applying an ongoing effect");

            // Two effects asserting the same string stack, and that's real
            // information — "can't Special Summon" twice means two separate things
            // have to end before you can.
            if (ph.count > 1) {
                char nb[16];
                std::snprintf(nb, sizeof nb, "  x%d", ph.count);
                body += nb;
            }

            const std::string prefix = name.empty() ? std::string() : (name + ": ");

            ImVec2 rp = ImGui::GetCursorScreenPos();
            const float tx = rp.x + S(2.0f);

            // The name gets its OWN line and the body wraps underneath it, indented.
            // This started out as a hanging indent — body beginning immediately after
            // the name on the same line — which was fine for a short name and awful
            // for a long one: it left the body a sliver of column to wrap in, so a
            // sentence came out as a vertical ladder of one or two words per line
            // while the space under the name sat empty. There's no width threshold
            // that makes both cases look right in a column this narrow, so every row
            // stacks. Uniform, and every line of body text gets the full width.
            ImVec2 ns = prefix.empty() ? ImVec2(0.0f, 0.0f)
                                       : sf->CalcTextSizeA(name_sz, FLT_MAX, 0.0f, prefix.c_str());
            float pw = ns.x;

            float body_x    = tx + (prefix.empty() ? 0.0f : S(8.0f));
            float body_top  = prefix.empty() ? rp.y : (rp.y + ns.y + S(1.0f));
            float body_wrap = (tx + availw) - body_x;
            if (body_wrap < S(24.0f)) body_wrap = S(24.0f);
            ImVec2 bs = sf->CalcTextSizeA(body_sz, FLT_MAX, body_wrap, body.c_str());

            float row_h = (body_top + bs.y) - rp.y;
            if (row_h < ns.y) row_h = ns.y;
            if (row_h < body_sz) row_h = body_sz;

            // Only the NAME is clickable — the user asked for the card-name area
            // specifically, and keeping the hit-box off the body means a long
            // wrapped restriction isn't one big button you can't select text near.
            bool hov_name = false;
            if (code != 0 && !prefix.empty()) {
                ImGui::PushID(7600 + row_idx);
                ImGui::SetCursorScreenPos(ImVec2(tx, rp.y));
                // Trim the trailing ": " out of the hit-box so it covers the name.
                float hitw = pw - S(4.0f); if (hitw < S(8.0f)) hitw = S(8.0f);
                ImGui::InvisibleButton("##restrictname", ImVec2(hitw, ns.y));
                hov_name = ImGui::IsItemHovered();
                if (hov_name) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    // Same contract as a battle-log row: show the card, and pin its
                    // exact effect line in the previewer. kHoverLocUnknown because a
                    // restriction isn't tied to one board instance — spotlight
                    // matching falls back to passcode, which is what the pin needs.
                    next_hover_     = code;
                    next_hover_loc_ = kHoverLocUnknown;
                    next_hover_seq_ = 0;
                    next_hover_ctl_ = 0;
                    effect_spotlights_.erase(
                        std::remove_if(effect_spotlights_.begin(), effect_spotlights_.end(),
                                       [](const EffectSpotlight& s){ return s.link == -2; }),
                        effect_spotlights_.end());
                    effect_spotlights_.push_back(EffectSpotlight{
                        code, ph.desc, 0xFB, 0xFFFFFFFFu, 0xFF, -2,
                        (float)ImGui::GetTime(), false });
                }
                ImGui::PopID();
            }

            // The BODY opens the reader. The name already had a click and it does
            // something else entirely — it shows you the card — so the text of the
            // restriction itself had nowhere to go until now. At this size (a
            // fraction of the log's, in a column S(172) wide) a three-line effect
            // is something you squint at; the reader is where you actually read it.
            //
            // Submitted BEFORE the Dummy that advances the layout, and covering
            // only the body's own lines, so it cannot steal the name's hit-box
            // above it — ImGui gives an overlapping item to whichever was
            // submitted FIRST, and the name went in already.
            bool hov_body = false;
            {
                ImGui::PushID(7700 + row_idx);
                ImGui::SetCursorScreenPos(ImVec2(body_x, body_top));
                float bh_hit = bs.y; if (bh_hit < body_sz) bh_hit = body_sz;
                ImGui::InvisibleButton("##restrictbody", ImVec2(body_wrap, bh_hit));
                hov_body = ImGui::IsItemHovered();
                if (hov_body) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    restrict_note_name_ = name;
                    restrict_note_body_ = body;
                    restrict_note_open_ = true;
                }
                ImGui::PopID();
            }

            // Advance the layout over the WHOLE row (the buttons above covered
            // only the name and the body), so the next entry starts below this
            // one's last wrapped line.
            ImGui::SetCursorScreenPos(rp);
            ImGui::Dummy(ImVec2(availw, row_h + S(4.0f)));

            if (!prefix.empty()) {
                // Bright gold, not the deep bronze this used to be — the name is the
                // clickable part of the row, so it should read as the brightest thing
                // in it rather than the dimmest.
                wdl->AddText(sf, name_sz, ImVec2(tx, rp.y),
                             theme::U32(hov_name ? duelui::GOLD_HI : duelui::GOLD, 1.0f),
                             prefix.c_str());
            }
            // Lifts to full parchment on hover — the only affordance the body
            // gets, because an underline or a plate at this size would read as
            // clutter on every row at once rather than as a thing you can click.
            wdl->AddText(sf, body_sz, ImVec2(body_x, body_top),
                         theme::U32(duelui::PARCH, hov_body ? 1.0f : 0.92f),
                         body.c_str(), nullptr, body_wrap);
            ++row_idx;
        }

        ImGui::EndChild();
        duelui::PopScroll();
        ImGui::PopStyleColor();    // ChildBg
        ImGui::PopID();
    };

    draw_half(body_y,          me,  0, "YOU");
    draw_half(body_y + half_h, foe, 1, "OPPONENT");
}

// ─────────────────────────────────────────────────────────────────────────────
// RenderRestrictionNote — one restriction, big enough to actually read.
//
// The plaque above is a scan list: several entries a side, in a column S(172)
// wide, at a fraction of the battle log's type size. That is right for "what am
// I under" and useless for "what does this one SAY", so clicking a row's body
// puts that one entry up over the life bars at a size meant to be read once.
//
// It sits ON the life-bar strip and is deliberately not opaque: Aimer asked for
// the bars and the turn crest to stay visible underneath, and they should — the
// note is a card held up in front of the board, not a screen that replaces it.
// Legibility over a lit bar is bought with a dark underlay on the glyphs rather
// than with a more solid plate, which is what lets the plate stay this thin.
//
// Draws only. The click that dismisses it is taken at the top of Render, before
// anything else in the frame reads the mouse — see g_note_ate_click.
// ─────────────────────────────────────────────────────────────────────────────
void ScreenDuel::RenderRestrictionNote() {
    if (!restrict_note_open_) return;
    if (restrict_note_w_ <= 1.0f) return;   // bars not laid out yet this frame

    // The FOREGROUND list, not the current window's. This is drawn after every
    // board overlay has had its turn and has to sit over all of them — the
    // selection banner, "Waiting for opponent...", the effect prompts — none of
    // which live in the same window, so submission order inside one draw list
    // was never going to decide it. Coordinates here are already screen-space,
    // which is what the foreground list wants.
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();
    ImFont* sf = fonts::Serif ? fonts::Serif : ImGui::GetFont();
    ImFont* cf = fonts::Caption ? fonts::Caption : lf;

    // Width: the life-bar strip's, clamped. The strip is a fraction of the field
    // so it runs from cramped to absurd across the window sizes this game is
    // played at, and a reader that is 1400px wide holds one line of text with a
    // hand of whitespace either side.
    float w = restrict_note_w_;
    const float w_min = S(380.0f), w_max = S(720.0f);
    if (w < w_min) w = w_min;
    if (w > w_max) w = w_max;
    const float cx = restrict_note_x_ + restrict_note_w_ * 0.5f;

    const float padx = S(18.0f), pady = S(14.0f);
    const float name_sz = S(17.0f);
    float       body_sz = S(14.5f);
    const float hint_sz = S(10.0f);
    const float wrap    = w - padx * 2.0f;

    const bool  has_name = !restrict_note_name_.empty();
    const ImVec2 ns = has_name
        ? lf->CalcTextSizeA(name_sz, FLT_MAX, 0.0f, restrict_note_name_.c_str())
        : ImVec2(0.0f, 0.0f);
    // The body is shown QUOTED, which is how Aimer described it — name, then the
    // restriction in quotes. It also does the reader a favour the plaque cannot:
    // a hint string is a fragment ("cannot Special Summon this turn") and quoting
    // it is what makes it read as the card's words rather than as the game's.
    const std::string quoted = "\"" + restrict_note_body_ + "\"";
    ImVec2 bs = sf->CalcTextSizeA(body_sz, FLT_MAX, wrap, quoted.c_str());

    const float gap_nb = has_name ? S(9.0f) : 0.0f;
    const float gap_bh = S(12.0f);
    const float fixed_h = pady + ns.y + gap_nb + gap_bh + hint_sz + pady;
    float h = fixed_h + bs.y;

    // A hint string is usually a fragment, but nothing stops a script from
    // registering a paragraph, and a reader that grows until it covers the board
    // it is explaining has stopped being a note. Past a little over half the mat
    // the TYPE shrinks instead of the panel growing — measured once against the
    // real wrap rather than guessed, because the saving from a smaller size is
    // not linear in it (fewer lines, then the same number of shorter ones).
    const float h_max = (mat_h_ > 1.0f) ? mat_h_ * 0.55f : h;
    if (h > h_max && bs.y > 1.0f) {
        float k = (h_max - fixed_h) / bs.y;
        if (k < 0.45f) k = 0.45f;          // never past unreadable; clip instead
        if (k < 1.0f) {
            body_sz *= k;
            bs = sf->CalcTextSizeA(body_sz, FLT_MAX, wrap, quoted.c_str());
            h  = fixed_h + bs.y;
        }
    }

    const ImVec2 mn(cx - w * 0.5f, restrict_note_y_);
    const ImVec2 mx(mn.x + w, mn.y + h);
    const float  rnd = S(9.0f);

    // ── The plate ────────────────────────────────────────────────────────────
    // 0.70 black, not a maroon Plaque. A Plaque is opaque by construction and
    // would hide exactly what Aimer asked to keep visible; flat black at this alpha
    // darkens the bars enough to read over without erasing them, and reads as
    // glass rather than as a missing panel.
    dl->AddRectFilled(mn, mx, theme::U32(theme::HEX_BLACK, 0.70f), rnd);
    // Two rings, the board's usual pairing: a deep one carrying the weight and a
    // brighter hairline just inside it.
    dl->AddRect(mn, mx, theme::U32(duelui::GOLD_DEEP, 0.85f), rnd, 0, S(2.0f));
    dl->AddRect(ImVec2(mn.x + S(2.5f), mn.y + S(2.5f)),
                ImVec2(mx.x - S(2.5f), mx.y - S(2.5f)),
                theme::U32(duelui::GOLD, 0.45f), rnd - S(1.5f), 0, S(1.0f));

    float ty = mn.y + pady;

    // ── The card's name ──────────────────────────────────────────────────────
    if (has_name) {
        duelui::GoldText(dl, lf, name_sz,
                         ImVec2(cx - ns.x * 0.5f, ty), restrict_note_name_.c_str());
        ty += ns.y + gap_nb;
        // Hairline under the name, the same ornament the plaques use to separate
        // a title from its body.
        skin::DiamondRule(dl, mn.x + padx, ty - gap_nb * 0.5f, wrap, 1.0f, S(8.0f));
    }

    // ── The restriction ──────────────────────────────────────────────────────
    // Centred as a block if it is one line, left-aligned once it wraps: a wrapped
    // paragraph with a centred first line looks broken, and a single short line
    // sitting hard left under a centred name looks unintentional.
    const bool one_line = bs.y <= body_sz * 1.6f;
    const float bx = one_line ? (cx - bs.x * 0.5f) : (mn.x + padx);
    dl->AddText(sf, body_sz, ImVec2(bx + S(1.0f), ty + S(1.0f)),
                theme::U32(theme::HEX_BLACK, 0.65f), quoted.c_str(), nullptr, wrap);
    dl->AddText(sf, body_sz, ImVec2(bx, ty),
                theme::U32(duelui::PARCH, 1.0f), quoted.c_str(), nullptr, wrap);
    ty += bs.y + gap_bh;

    // ── How to get rid of it ─────────────────────────────────────────────────
    // Said once, quietly. The note takes the next click anywhere, which is not a
    // thing a player can be expected to guess.
    {
        const char* hint = "Click anywhere to close";
        ImVec2 hs = cf->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, hint);
        dl->AddText(cf, hint_sz, ImVec2(cx - hs.x * 0.5f, ty),
                    theme::U32(duelui::GOLD_MID, 0.70f), hint);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// RenderChainToggles — the EdoPro-style chain-auto buttons, sitting SIDE BY SIDE
// in the top control strip: the row that already carries the sidebar's icon
// buttons, picking up immediately right of Shuffle and ending flush with the
// battle log's right edge. They used to be stacked BELOW the log; moving them up
// here costs nothing (the strip was empty across the log column) and frees the
// whole space under the log for the Player Restrictions panel.
// Both are OVERRIDES of the normal behaviour and are mutually
// exclusive; clicking the active one DESELECTS it, leaving neither lit:
//   • Chain: OFF   — auto-pass every optional window; never interrupt.
//   • Always pause — pause at every window (even empty ones on the core side).
//   • (neither lit) — regular chaining: prompt whenever you actually have a card
//     to activate. This is the default, and like EdoPro it has no button of its
//     own — you get it by deselecting. (There used to be a "Chain: ON" button for
//     it, which meant one toggle was ALWAYS lit and the mode could never be
//     switched off; it was just this default wearing a button.)
// Returns the row's bottom Y.
// ─────────────────────────────────────────────────────────────────────────────
// (A rounded-gradient helper lived here for about ten minutes. ui::skin::
// GradientRect already IS one, and its own comment documents an earlier round of
// exactly this bug on a different control — "Aimer saw it as the red fill clipping
// out of the button". A second implementation of a solved problem is a second
// thing to get wrong.)

float ScreenDuel::RenderChainToggles(float x, float y, float w, float h) {
    using kaidan::engine::ChainMode;
    ChainMode cur = engine::GetChainMode();

    // Holding right mouse forces Chain: OFF for as long as it's down. Light that
    // button while it lasts and say why on its face, so the override is visible
    // rather than being an invisible mode the board is silently in. `held` is
    // kept strictly separate from `active` below — see the click handler.
    const bool held = engine::ChainHeld();
    // Holding LEFT does the opposite — stop at every window of ours, empty ones
    // included — and lights PAUSE the same way. Right wins when both are down.
    const bool stop_held = !held && engine::ChainStopHeld();

    struct Opt { const char* word; ChainMode mode; };
    // Order is deliberate and reads left-to-right as "how much does the duel stop
    // for me": never, only when it matters, always. Triggers took the middle slot
    // (where Always pause used to sit) rather than being appended on the end,
    // because that ordering is the thing that makes the row legible at a glance.
    //
    // Each face is two lines: a small caption ("CHAIN", or "ALWAYS" on the last)
    // over the one word that differs.
    // The three old labels ("Chain: OFF", "Chain: Triggers", "Always pause") did
    // not fit a third of the log column at one size, so each had been shrunk by
    // a different amount and the row read as three different controls.
    const Opt opts[3] = {
        { "OFF",      ChainMode::Ignore   },
        { "TRIGGERS", ChainMode::Triggers },
        { "PAUSE",    ChainMode::Always   },
    };
    const int kOptCount = 3;

    // Side by side, splitting the log column exactly: equal faces with one gap
    // between each, so the row starts at `x` (right of Shuffle) and the last
    // button's right edge lands on x + w — the battle log's right edge — with no
    // rounding drift. Height comes from the caller so the buttons match the icon
    // strip they now share a row with.
    const float gap   = S(6.0f);
    const float btn_h = h;
    const float btn_w = (w - gap * (float)(kOptCount - 1)) / (float)kOptCount;

    // Draw straight onto the CURRENT window's draw list (##duel_bg) — exactly how
    // RenderBattleLog works. A separate Begin() here does NOT render (nested inside
    // the board window it's dropped; after the board's End() it lands at the wrong
    // z-order), so we hit-test with InvisibleButton and paint with the draw list.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();
    const float rnd = S(4.0f);

    // ONE word size for all three faces: the largest at which the widest word
    // fits, so the row reads as a single control. "(held)" rides on the caption
    // line instead of lengthening a word, so it never forces a shrink.
    const float avail = btn_w - S(10.0f);
    float wsz = S(12.5f);
    for (int i = 0; i < kOptCount; ++i) {
        const float tw = lf->CalcTextSizeA(wsz, FLT_MAX, 0.0f, opts[i].word).x;
        if (tw > avail && tw > 0.0f) wsz *= avail / tw;
    }
    if (wsz < S(8.0f)) wsz = S(8.0f);
    const float csz = std::max(S(7.0f), wsz * 0.68f);   // the "CHAIN" caption

    for (int i = 0; i < kOptCount; ++i) {
        bool active = (cur == opts[i].mode);
        const float bx = x + (float)i * (btn_w + gap);
        ImVec2 p0(bx, y), p1(bx + btn_w, y + btn_h);

        ImGui::PushID(7200 + i);
        ImGui::SetCursorScreenPos(p0);
        ImGui::InvisibleButton("##chaintoggle", ImVec2(btn_w, btn_h));
        const bool hovered = ImGui::IsItemHovered();
        const bool pressed_now = ImGui::IsItemActive();
        if (ImGui::IsItemClicked()) {
            // Mutually exclusive, and DESELECTABLE: re-clicking the active toggle
            // drops back to OnAvail — regular chaining — which has no button, so
            // neither lights up. Clicking the other selects it.
            engine::SetChainMode(active ? ChainMode::OnAvail : opts[i].mode);
            cur = engine::GetChainMode();
            active = (cur == opts[i].mode);
        }
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const ImGuiID aid = ImGui::GetID("##chainanim");
        ImGui::PopID();

        // PAINT state, which is not the same as the CLICK state above. `active` is
        // the player's persistent setting and is what the click handler toggles;
        // `lit` adds the momentary right-mouse override on top for display only.
        // Keeping them apart is what stops a left-click on Chain: OFF during a
        // hold from reading as "deselect the thing that's lit" and wiping the real
        // mode back to OnAvail — the button still edits the setting underneath.
        const bool lit = active || (held && opts[i].mode == ChainMode::Ignore) ||
                         (stop_held && opts[i].mode == ChainMode::Always);

        // ── The face ─────────────────────────────────────────────────────────
        // Unlit, the toggles are what they were always meant to be: quiet,
        // translucent crimson glass the board shows faintly through, a step
        // below the gold-rimmed Exit / Shuffle plates beside them, because most
        // of the time none of them is on. What changed is everything ON that
        // glass: one rim, one label size, and states that ease rather than snap.
        //   lt — selected (or held), ht — under the pointer, pt — pressed.
        const float lt = skin::Anim(aid,        lit,     7.0f);
        const float ht = skin::Anim(aid ^ 0x5Au, hovered, 9.0f);
        const float pt = skin::Anim(aid ^ 0xA5u, pressed_now, 14.0f);
        // A press sinks the face a pixel; everything below is drawn from q0/q1.
        const float sink = S(1.0f) * pt;
        const ImVec2 q0(p0.x, p0.y + sink), q1(p1.x, p1.y + sink);

        // Selected: a soft gold bloom OUTSIDE the plate, so the lit one is found
        // from the corner of the eye without the plate itself getting louder.
        if (lt > 0.01f)
            skin::GlowRect(dl, q0, q1, theme::U32(theme::HEX_DP_GOLD, 0.22f * lt), S(5.0f), rnd);

        // Fill. Idle and hover stay see-through (0.55 → 0.70 alpha); the lit
        // face goes solid in the crimson-plate gradient the rest of the UI uses.
        //
        // ONE rounded shape whose vertices are shaded top-to-bottom — not
        // skin::GradientRect, which lays a band over a base: on a translucent
        // face the two overlap and the overlap shows as a darker inner frame.
        // (And never AddRectFilledMultiColor, which cannot round: a square fill
        // under a round rim was the old hover bug.)
        {
            const float a = (0.55f + 0.15f * ht) * (1.0f - lt) + 0.96f * lt;
            const ImU32 top = skin::LerpCol(theme::U32(0x3A1118, 1.0f),
                                            theme::U32(theme::HEX_DP_RED_T, 1.0f), lt);
            const ImU32 bot = skin::LerpCol(theme::U32(0x16070B, 1.0f),
                                            theme::U32(theme::HEX_DP_RED_B, 1.0f), lt);
            const int v0 = dl->VtxBuffer.Size;
            dl->AddRectFilled(q0, q1, theme::U32(theme::HEX_WHITE, a), rnd);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size,
                                                          ImVec2(q0.x, q0.y), ImVec2(q0.x, q1.y),
                                                          top, bot);
        }
        // Glass: a faint highlight across the top third, so the face reads as a
        // pane with light on it rather than a flat patch of colour.
        {
            const float gh = (q1.y - q0.y) * 0.42f;
            // Inset past the corner radius, so its square ends stay inside the
            // rounded face.
            dl->AddRectFilledMultiColor(ImVec2(q0.x + rnd, q0.y + S(1.5f)),
                                        ImVec2(q1.x - rnd, q0.y + gh),
                                        theme::U32(theme::HEX_WHITE, 0.06f + 0.03f * ht),
                                        theme::U32(theme::HEX_WHITE, 0.06f + 0.03f * ht),
                                        theme::U32(theme::HEX_WHITE, 0.0f),
                                        theme::U32(theme::HEX_WHITE, 0.0f));
        }
        // Rim: dim gold at rest (the same family as its neighbours, just
        // quieter), warming under the pointer, full gold and heavier when lit.
        {
            const float ra = 0.30f + 0.30f * ht + 0.40f * lt;
            dl->AddRect(q0, q1, skin::LerpCol(theme::U32(theme::HEX_DP_GOLD, ra),
                                              theme::U32(theme::HEX_DP_GOLD_HI, 0.95f), lt),
                        rnd, 0, S(1.0f) + S(0.8f) * lt);
        }
        // Lit: a short gold bar inset along the bottom edge — the "this one"
        // mark, readable even at a glance across the screen.
        if (lt > 0.01f) {
            const float bw2 = (q1.x - q0.x) * 0.34f * (0.6f + 0.4f * lt);
            const float cxm = (q0.x + q1.x) * 0.5f;
            dl->AddRectFilled(ImVec2(cxm - bw2 * 0.5f, q1.y - S(4.0f)),
                              ImVec2(cxm + bw2 * 0.5f, q1.y - S(2.5f)),
                              theme::U32(theme::HEX_DP_GOLD_HI, 0.95f * lt), S(1.0f));
        }

        // ── The label: "CHAIN" over the word ─────────────────────────────────
        // While the right-mouse hold is the ONLY reason OFF is lit, the caption
        // says HELD instead, so a button the player never clicked explains
        // itself. If OFF was already selected the hold changes nothing, and the
        // caption does not flicker to suggest otherwise.
        const bool held_only = !active && ((held && opts[i].mode == ChainMode::Ignore) ||
                                           (stop_held && opts[i].mode == ChainMode::Always));
        const char* cap  = held_only ? "HELD" : (opts[i].mode == ChainMode::Always ? "ALWAYS" : "CHAIN");
        const char* word = opts[i].word;
        const ImVec2 cs = lf->CalcTextSizeA(csz, FLT_MAX, 0.0f, cap);
        const ImVec2 ws = lf->CalcTextSizeA(wsz, FLT_MAX, 0.0f, word);
        const float line_gap = S(1.0f);
        const float block = cs.y + line_gap + ws.y;
        const float ty0 = q0.y + ((q1.y - q0.y) - block) * 0.5f - S(0.5f) - S(1.0f) * lt;
        const float cxm = (q0.x + q1.x) * 0.5f;
        // Caption: muted gold, brightening with the state.
        dl->AddText(lf, csz, ImVec2(std::floor(cxm - cs.x * 0.5f), std::floor(ty0)),
                    skin::LerpCol(theme::U32(theme::HEX_DP_GOLD, 0.66f + 0.24f * ht),
                                  theme::U32(theme::HEX_DP_GOLD_HI, 0.95f), lt),
                    cap);
        // Word: soft parchment at rest, white when lit, with a drop shadow so it
        // holds on the see-through face whatever the board behind is doing.
        const ImVec2 wp(std::floor(cxm - ws.x * 0.5f), std::floor(ty0 + cs.y + line_gap));
        dl->AddText(lf, wsz, ImVec2(wp.x + S(1.0f), wp.y + S(1.0f)),
                    theme::U32(theme::HEX_BLACK, 0.55f), word);
        dl->AddText(lf, wsz, wp,
                    skin::LerpCol(theme::U32(0xD8C2B8, 0.78f + 0.17f * ht),
                                  theme::U32(theme::HEX_WHITE, 1.0f), lt),
                    word);
    }
    return y + btn_h;   // bottom edge of the row
}
// default editor — same resolver as the deck editor, so the [id] in the duel
// previewer opens scripts for editing exactly the way Deck Edit does.
static bool OpenCardScript(uint32_t id) {
    namespace fs = std::filesystem;
    char name[32];
    std::snprintf(name, sizeof(name), "c%u.lua", id);
    std::error_code ec;

    auto try_open = [&](const fs::path& p) -> bool {
        if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return false;
        fs::path abs = fs::absolute(p, ec);
        std::string s = abs.empty() ? p.string() : abs.string();
        engine::DebugLog("[script] opening %s\n", s.c_str());
        return platform::OpenWithDefaultApp(s);
    };

    // 1) Direct roots relative to the working dir (Expansions first, then repos).
    static const char* roots[] = {
        "expansions/script", "expansions/script/official",
        "Expansions/scripts", "Expansions/scripts/official", "Expansions/script",
        "script", "scripts",
        "repositories",
        "../Expansions/scripts", "../../Expansions/scripts", "../../../Expansions/scripts",
        "../repositories", "../../repositories", "../../../repositories",
    };
    for (const char* root : roots)
        if (try_open(fs::path(root) / name)) return true;

    // 2) Recursive scan: Expansions first, then repositories.
    for (const char* base : { "expansions", "Expansions", "../expansions", "../Expansions", "../../Expansions",
                              "../../../Expansions",
                              "repositories", "../repositories",
                              "../../repositories", "../../../repositories" }) {
        if (!fs::exists(base, ec)) continue;
        for (auto& e : fs::recursive_directory_iterator(
                 base, fs::directory_options::skip_permission_denied, ec)) {
            if (e.is_regular_file(ec) && e.path().filename() == name)
                if (try_open(e.path())) return true;
        }
    }

    engine::DebugLog("[script] not found: %s (searched Expansions + repositories)\n", name);
    return false;
}

// True while the mouse sits over the left card-previewer panel. The previewer's
// card art / plaque are drawn with raw draw-list calls rather than a dedicated
// ImGui window, so they don't automatically block clicks to whatever's rendered
// underneath at that screen position — this explicit check does that instead,
// mirroring settings::PointerInPanel()'s role for the Settings overlay.
bool ScreenDuel::PointerInInfoPanel() const {
    if (info_panel_w_ <= 0.0f || info_panel_h_ <= 0.0f) return false;
    ImVec2 mp = ImGui::GetIO().MousePos;
    return mp.x >= info_panel_x_ && mp.x <= info_panel_x_ + info_panel_w_ &&
           mp.y >= info_panel_y_ && mp.y <= info_panel_y_ + info_panel_h_;
}

// ── Effect spotlight (previewer highlight) ──────────────────────────────────
// See EffectSpotlight's doc comment (all_screens.hpp) for the full design. The
// two Spotlight* entry points below are called from every activation dispatch
// site (idle menu, pile-browser confirm/chain-click, card-menu Chain/Idle
// rows, the effect terminal's resolve buttons) the instant the local player
// commits to an activation — never from inside the engine, which knows nothing
// about this UI-only feature.
void ScreenDuel::SpotlightChainActivation(uint32_t code, uint64_t desc, uint8_t location,
                                          uint32_t sequence, uint8_t controller) {
    // NOTE: desc==0 (no per-option description string) does NOT bail out here —
    // the previewer should still swap to show the activating card even when
    // there's no specific span to pulse (RenderInfoPanel simply finds no match
    // and skips the highlight). Bailing on desc==0 used to mean cards whose
    // script never called SetDescription() on this option never got the
    // auto-focus swap at all, which read as "it doesn't always work."
    // Find the TRUE chain link the core is about to assign this activation so
    // UpdateEffectSpotlight can watch for it dropping out of ChainLinks() (i.e.
    // MSG_CHAIN_SOLVED) to clear at exactly the right moment. Matched the same
    // way the chain-order badge above matches it: (location, sequence, controller),
    // never code alone (two copies of the same card could both be mid-chain).
    uint8_t bl = (uint8_t)(location & 0x7F);
    int link = -1; uint32_t uid = 0;
    for (auto& cl : engine::ChainLinks())
        if ((cl.location & 0x7F) == bl && cl.sequence == sequence && cl.controller == controller) {
            link = cl.link; uid = cl.uid; break;
        }
    EffectSpotlight sp{ code, desc, bl, sequence, controller, link, (float)ImGui::GetTime(), false };
    sp.uid = uid;
    // Replace any existing entry for this EXACT card instance (re-activating the
    // same physical copy just refreshes its timer) — otherwise append. Each
    // still-open chain link gets its OWN entry, so forming link 2 while link 1
    // is still open doesn't clobber link 1's highlight (see EffectSpotlight's
    // doc comment, all_screens.hpp, for why this used to be a single slot).
    for (auto& e : effect_spotlights_)
        if (e.location == bl && e.sequence == sequence && e.controller == controller) { e = sp; return; }
    effect_spotlights_.push_back(sp);
}

void ScreenDuel::SpotlightIdleActivation(uint32_t code, uint64_t desc, uint8_t location,
                                         uint32_t sequence, uint8_t controller) {
    // desc==0 doesn't bail — see the comment in SpotlightChainActivation above.
    // Plain ignition/idle activations never land on the chain-link list (they
    // resolve immediately, no chain window), so link stays -1 — see the plain-
    // idle branch of UpdateEffectSpotlight below.
    uint8_t bl = (uint8_t)(location & 0x7F);
    EffectSpotlight sp{ code, desc, bl, sequence, controller, -1, (float)ImGui::GetTime(), false };
    for (auto& e : effect_spotlights_)
        if (e.location == bl && e.sequence == sequence && e.controller == controller) { e = sp; return; }
    effect_spotlights_.push_back(sp);
}

// Called once per frame (see the UpdateEffectSpotlight() call site right after
// engine::PaceTick in Render()) to drop each entry once ITS activation has
// actually finished — a chain entry clears when that exact link resolves (the
// user's requested "persist until chain resolution", now per-entry so an
// earlier still-open link isn't collateral damage when a later one forms), a
// plain idle/battle entry after a fixed glow duration (no "resolved" event to
// key off of there).
void ScreenDuel::UpdateEffectSpotlight() {
    if (effect_spotlights_.empty()) return;
    const float kMaxDur      = 300.0f; // ultra safety net (a real chain window can
                                        // legitimately sit open for a while as the
                                        // player thinks) so nothing can get PERMANENTLY
                                        // stuck lit if link-matching ever misses
    const float kMinShowDur  = 1.0f;   // always visible at least this long, even if
                                        // the chain link resolves almost instantly
    const float kIdleGlowDur = 2.5f;   // plain idle/ignition/battle activations have
                                        // no "resolved" event to key off of, so just
                                        // hold a fixed, clearly-noticeable glow
    float now = (float)ImGui::GetTime();
    const auto& chain_links = engine::ChainLinks();
    effect_spotlights_.erase(
        std::remove_if(effect_spotlights_.begin(), effect_spotlights_.end(),
            [&](const EffectSpotlight& e) {
                float age = now - e.t0;
                if (age >= kMaxDur) return true;
                if (e.link == -2) {
                    // Battle-log pin (click on an "Effect: X" row): the user is
                    // READING this one, so it lingers well past the idle glow —
                    // a fresh click replaces it, and the safety net above still
                    // caps it absolutely.
                    return age >= 60.0f;
                }
                if (e.link >= 0) {
                    if (age < kMinShowDur) return false;   // guarantee a moment on screen
                    for (const auto* v : { &chain_links, &engine::ForcedActivations() })
                        for (auto& cl : *v) if (e.uid ? cl.uid == e.uid : cl.link == e.link) return false;  // still open
                    return true;   // that exact link resolved — drop it
                }
                return age >= kIdleGlowDur;
            }),
        effect_spotlights_.end());
}

ScreenDuel::EffectSpotlight* ScreenDuel::FindSpotlight(uint32_t code, uint8_t loc,
                                                        uint32_t seq, uint8_t ctl) {
    if (effect_spotlights_.empty()) return nullptr;
    if (loc != kHoverLocUnknown) {
        // Exact instance match — the precise fix for "two copies of the same
        // card, only the right one's highlight should show."
        for (auto& e : effect_spotlights_)
            if (e.code == code && e.location == loc && e.sequence == seq && e.controller == ctl)
                return &e;
        return nullptr;   // a real instance was given and it just isn't spotlit
    }
    // No instance info for this hover (pile browser / candidate list / etc. —
    // see hover_loc_'s comment) — fall back to passcode matching; if more than
    // one entry shares that code (rare: two copies both mid-chain), prefer
    // whichever activated most recently.
    EffectSpotlight* best = nullptr;
    for (auto& e : effect_spotlights_)
        if (e.code == code && (!best || e.t0 > best->t0)) best = &e;
    return best;
}

// ── Fuzzy sentence fallback for the effect spotlight ─────────────────────────
//
// The exact path (below, in RenderInfoPanel) finds the activated effect's own
// words inside the card's description by plain substring search, because for a
// standard-authored card the str_N text IS a literal slice of the desc. That
// covers modern cards and every card someone has written a Kaidan-Text-Highlight
// entry for. It covers NOTHING for an old ported card whose str_N slots hold
// short scripting labels ("Destroy 1 card", "Special Summon effect") that appear
// nowhere in the printed text — those cards activate an effect and the previewer
// highlights nothing at all.
//
// This is the fallback for that case, and it is a heuristic, stated plainly:
// score every sentence of the description by how many DISTINCT words it shares
// with the effect snippet, and if the best one clears four, highlight that whole
// sentence. Four is high enough that "the a of to" can't trigger it on its own —
// four distinct shared words between a scripting label and a sentence of card
// text is a real signal, not a coincidence — and low enough that a paraphrased
// label still lands. It will occasionally pick the wrong sentence on a card whose
// two effects are worded alike. That is an acceptable trade against highlighting
// nothing, and it only ever runs when the exact match has already failed.
//
// Three deliberate choices:
//
//   * A TOKEN is a maximal run of letters and digits, compared whole. That is
//     what makes "1" not match "1000" — they are two different tokens, not a
//     prefix of one another — which is exactly the behaviour asked for. It also
//     means punctuation, bullets and any multi-byte UTF-8 sequence act as
//     separators, since none of their bytes are alphanumeric in the C locale.
//
//   * DISTINCT tokens are counted, not occurrences. Otherwise a sentence that
//     says "card" four times would score four against a snippet that says "card"
//     once, and the longest sentence would win every card.
//
//   * A SENTENCE runs from just past one period (or newline) to the next one
//     INCLUSIVE, so the highlight covers the full thought — the words before the
//     matched phrase as well as the ones after it — rather than stopping at
//     whichever fragment happened to contain the shared words.
//
// Exactly one sentence is ever highlighted: the highest scorer, and on a tie the
// EARLIER one (the comparison below is a strict >, so a later equal score never
// displaces an earlier one). The single-range shape is what lets this reuse
// DrawSpotlitCardText's existing two-int hl_a/hl_b signature untouched.
namespace {

// Lowercased alphanumeric tokens of s[b, e), appended into `out` (cleared first).
void FuzzyTokens(const std::string& s, size_t b, size_t e,
                 std::vector<std::string>& out) {
    out.clear();
    if (e > s.size()) e = s.size();
    std::string cur;
    for (size_t i = b; i < e; ++i) {
        unsigned char ch = (unsigned char)s[i];
        // std::isalnum is fed an unsigned char, never a raw (possibly negative)
        // char — the classic UB in this exact loop. UTF-8 continuation bytes are
        // >= 0x80 and are not alphanumeric in the C locale, so they end a token,
        // which is the behaviour wanted anyway.
        if (std::isalnum(ch)) {
            cur.push_back((char)std::tolower(ch));
        } else if (!cur.empty()) {
            out.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) out.push_back(cur);
}

// Sort + unique in place, so the vector can be binary-searched as a set.
void FuzzyMakeSet(std::vector<std::string>& v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
}

// True at a byte that ENDS a sentence. Three kinds:
//   '.'  the ordinary terminator.
//   '\n' card text is stored with hard newlines between separate effects, and an
//        effect line frequently has no trailing period at all (the materials line
//        of a Fusion/Synchro monster, for one), so a newline has to end a
//        sentence or two unrelated effects would fuse into a single span.
//   the bullet that opens each branch of a multi-effect card. In the desc these
//        are '\xE2\x80\xA2' (U+2022) after card_db's SubstituteUnsupportedGlyphs
//        normalises the original '\xE2\x97\x8F' (U+25CF); both are matched, on
//        their LEAD byte, so a bullet that sits mid-line — some cards do run
//        their branches inline — still separates them. Testing the lead byte of
//        a 3-byte sequence is safe because UTF-8 lead bytes never appear as
//        continuation bytes, so this can never fire mid-character.
bool FuzzyIsSentenceEnd(const std::string& s, size_t i) {
    if (i >= s.size()) return false;
    char c = s[i];
    if (c == '.' || c == '\n') return true;
    if ((unsigned char)c == 0xE2 && i + 2 < s.size()) {
        unsigned char b1 = (unsigned char)s[i + 1], b2 = (unsigned char)s[i + 2];
        if (b1 == 0x80 && b2 == 0xA2) return true;   // U+2022  •
        if (b1 == 0x97 && b2 == 0x8F) return true;   // U+25CF  ●
    }
    return false;
}

// Trim [a, b) inward to the first and last visible byte. Without this a span
// that begins at the space following the previous sentence's period draws as a
// stray lit gap at the end of the line above.
void FuzzyTrimSpan(const std::string& s, size_t& a, size_t& b) {
    auto isSpace = [](char ch) {
        return ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t';
    };
    while (a < b && isSpace(s[a])) ++a;
    while (b > a && isSpace(s[b - 1])) --b;
}

// ── Grow a byte range out to the sentence(s) that contain it ─────────────────
//
// This is what makes a match light a THOUGHT rather than a fragment. The exact
// path in RenderInfoPanel finds the effect's own words inside the description by
// substring search, and those words are very often only a piece of the sentence
// they sit in — a Ritual monster whose slot text is the bare phrase "Ritual
// Summon" used to light exactly those two words, stranded in the middle of a
// sentence that explains what is actually happening. The whole point of the
// spotlight is to answer "which part of this card just fired", and two words out
// of a clause does not answer it.
//
// So: walk BACKWARD from the start of the match to just past the previous
// terminator, and FORWARD from the end of the match to the next one inclusive.
// Both directions, because the matched phrase can sit anywhere in its sentence
// and the words before it are as much a part of the thought as the words after.
//
// A span that already covers a whole sentence is unchanged by this — the walk
// finds the very terminators the span already sits between — so it is safe to
// run on EVERY match, curated or heuristic, and there is no need to guess
// whether a given span "looks like" a full sentence. A span that straddles two
// sentences keeps everything in between and extends both ends, which is right:
// it matched across the boundary, so both belong.
//
// If the description holds no terminator at all, the sentence containing the
// match is the entire description, and lighting all of it is the correct answer
// rather than a bug.
void FuzzyExpandToSentence(const std::string& s, int& a, int& b) {
    if (a < 0 || b <= a || (size_t)b > s.size()) return;

    size_t lo = (size_t)a;
    while (lo > 0 && !FuzzyIsSentenceEnd(s, lo - 1)) --lo;
    // Landing ON a terminator's continuation bytes is possible when the previous
    // sentence ended in a bullet: lo-1 tested true on the LEAD byte, so lo is
    // that lead byte + 1, i.e. mid-character. Step over the rest of it.
    while (lo < s.size() && ((unsigned char)s[lo] & 0xC0) == 0x80) ++lo;

    size_t hi = (size_t)b;
    while (hi < s.size() && !FuzzyIsSentenceEnd(s, hi)) ++hi;
    if (hi < s.size()) {
        // Include the terminator itself. A period is one byte; a bullet is
        // three, and half of one would render as garbage.
        hi += ((unsigned char)s[hi] == 0xE2) ? 3 : 1;
        if (hi > s.size()) hi = s.size();
    }

    FuzzyTrimSpan(s, lo, hi);
    if (hi <= lo) return;               // all whitespace — leave the match alone
    a = (int)lo;
    b = (int)hi;
}

// ── The first sentence of a description ──────────────────────────────────────
//
// The last-resort span for an activation that carries NO text of its own. A
// Spell or Trap whose script never called SetDescription on its activation
// effect gives the previewer nothing to search for — not a snippet to match
// exactly, not even words to fuzzy-score — so both paths above come back empty
// and, until now, such a card lit nothing at all despite being the card the
// player just watched fire.
//
// For that specific shape the first sentence is not a guess. A Spell/Trap's
// activation effect IS the card's opening line — that is how the text is
// written — so lighting it says exactly what just happened. This is deliberately
// NOT applied to monsters, whose opening line is usually a summoning condition,
// nor to activations that DO carry a description (those have a real answer and
// should not be papered over), nor to Continuous and Field Spells that activate
// with no effect body at all, which have nothing to announce. The caller gates
// on all three; see RenderInfoPanel.
//
// Leading bullets and whitespace are skipped before the span starts, so a
// description authored as "● Do the thing." lights "Do the thing." and not the
// marker glyph in front of it.
//
// An opening sentence that only says when the card may be activated ("... you can activate it
// the turn it was Set.") is passed over: it is not what the activation does.
bool FuzzyFirstSentence(const std::string& s, int& out_a, int& out_b, size_t i = 0) {
    out_a = out_b = -1;
    while (i < s.size()) {
        const unsigned char ch = (unsigned char)s[i];
        if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') { ++i; continue; }
        // A leading bullet reads as a terminator to FuzzyIsSentenceEnd, which
        // would end the "sentence" before it began. Step the whole 3-byte
        // sequence, never one byte of it.
        if (ch == 0xE2 && FuzzyIsSentenceEnd(s, i)) { i += 3; continue; }
        break;
    }
    if (i >= s.size()) return false;

    size_t hi = i;
    while (hi < s.size() && !FuzzyIsSentenceEnd(s, hi)) ++hi;
    if (hi < s.size()) {
        hi += ((unsigned char)s[hi] == 0xE2) ? 3 : 1;   // include the terminator whole
        if (hi > s.size()) hi = s.size();
    }

    size_t lo = i;
    FuzzyTrimSpan(s, lo, hi);
    if (hi <= lo) return false;
    const std::string line = s.substr(lo, hi - lo);
    auto has = [&](const char* w) { return line.find(w) != std::string::npos; };
    if ((has("activate it") || has("activate this card")) && (has("turn it was Set") || has("from your hand")) &&
        FuzzyFirstSentence(s, out_a, out_b, hi)) return true;
    out_a = (int)lo;
    out_b = (int)hi;
    return true;
}

// The number of distinct shared tokens a sentence must reach to be highlighted.
constexpr size_t kFuzzyMinShared = 4;

bool FuzzySentenceSpan(const std::string& desc, const std::string& snippet,
                       int& out_a, int& out_b) {
    out_a = out_b = -1;
    if (desc.empty() || snippet.empty()) return false;

    std::vector<std::string> want;
    FuzzyTokens(snippet, 0, snippet.size(), want);
    FuzzyMakeSet(want);
    // A snippet that doesn't itself hold four distinct words can never produce a
    // score of four, so stop before walking the description at all.
    if (want.size() < kFuzzyMinShared) return false;

    std::vector<std::string> have;
    size_t best_score = 0;
    size_t best_a = 0, best_b = 0;

    size_t s = 0;
    while (s < desc.size()) {
        // [s, e) is the sentence body; `stop` is one past its terminator, and is
        // where the next sentence begins. A final sentence with no trailing
        // period still gets scored — e and stop both land on desc.size().
        //
        // FuzzyIsSentenceEnd is the SAME predicate FuzzyExpandToSentence walks
        // against, deliberately: if the splitter and the expander disagreed about
        // where a sentence ends, a fuzzy hit would be scored over one span and
        // then drawn over a different one.
        size_t e = s;
        while (e < desc.size() && !FuzzyIsSentenceEnd(desc, e)) ++e;
        // Step past the terminator whole — a bullet is three bytes, a period one.
        // `stop` is therefore always strictly greater than `s`, which is what
        // guarantees this loop terminates.
        size_t stop = desc.size();
        if (e < desc.size())
            stop = std::min(desc.size(), e + (((unsigned char)desc[e] == 0xE2) ? 3u : 1u));

        FuzzyTokens(desc, s, e, have);
        FuzzyMakeSet(have);

        size_t score = 0;
        for (const std::string& t : have)
            if (std::binary_search(want.begin(), want.end(), t)) ++score;

        if (score > best_score) {   // strict >: a tie leaves the EARLIER sentence
            best_score = score;
            best_a = s;
            best_b = stop;
        }
        s = stop;
    }

    if (best_score < kFuzzyMinShared) return false;

    FuzzyTrimSpan(desc, best_a, best_b);
    if (best_b <= best_a) return false;

    out_a = (int)best_a;
    out_b = (int)best_b;
    return true;
}

// Memoised wrapper. The previewer redraws every frame, and the two inputs change
// only when the player hovers a different card or a different effect activates —
// so without this, a card sitting under the cursor would re-tokenize its whole
// description sixty times a second for no new answer. Same shape as the wrap and
// search-hit memos in the deck editor's previewer.
bool FuzzySentenceSpanMemo(const std::string& desc, const std::string& snippet,
                           int& out_a, int& out_b) {
    static std::string s_desc, s_snip;
    static int  s_a = -1, s_b = -1;
    static bool s_ok = false;
    static bool s_valid = false;

    if (!s_valid || s_desc != desc || s_snip != snippet) {
        s_desc  = desc;
        s_snip  = snippet;
        s_ok    = FuzzySentenceSpan(desc, snippet, s_a, s_b);
        s_valid = true;
    }
    out_a = s_a;
    out_b = s_b;
    return s_ok;
}

} // namespace

void ScreenDuel::RenderInfoPanel(float x, float y, float w, float h) {
    // Cache the live rect for PointerInInfoPanel() — the previewer draws its card
    // art/plaque with raw draw-list calls (no dedicated ImGui window of its own),
    // so board zone/pile clicks need this explicit check to avoid acting through it.
    info_panel_x_ = x; info_panel_y_ = y; info_panel_w_ = w; info_panel_h_ = h;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Effect spotlight auto-focus: BRIEFLY show whichever card just activated an
    // effect, even if something else is currently hovered — unless the user has
    // disabled it in Settings (the pulsing highlight further below still applies
    // to whichever card ends up shown either way; this only decides WHICH card).
    // With more than one still-live entry (several chain links open at once),
    // auto-focus follows the most recently activated one.
    //
    // "Briefly" is load-bearing: an effect_spotlights_ entry itself can persist
    // much longer — until its chain link actually resolves, so the highlight is
    // still there if you hover back to that exact card later (see
    // EffectSpotlight's doc comment) — but FORCING the previewer to stay locked
    // on it for that entire window meant you couldn't hover anything else for as
    // long as a chain (or a string of pile activations) stayed open, which
    // defeated the point of a "brief" steal. So auto-focus only overrides for a
    // short window after each activation; once that elapses, hovering drives the
    // previewer again even though the entry — and its highlight — are still live.
    const float kAutoFocusDur = 2.5f;
    uint32_t preview_id  = hover_card_;
    uint8_t  preview_loc = hover_loc_;
    uint32_t preview_seq = hover_seq_;
    uint8_t  preview_ctl = hover_ctl_;
    if (settings::EffectSpotlightAutoFocusEnabled() && !effect_spotlights_.empty()) {
        // A log / restriction pin (link == -2) is the player's own click, not
        // an activation: it never steals the previewer back from a hover.
        EffectSpotlight* newest = nullptr;
        for (auto& e : effect_spotlights_)
            if (e.link != -2 && (!newest || e.t0 > newest->t0)) newest = &e;
        if (newest && (float)ImGui::GetTime() - newest->t0 <= kAutoFocusDur &&
            hover_changed_t_ <= newest->t0 && ImGui::GetTime() >= preview_lock_until_) {
            preview_id = newest->code;
            preview_loc = newest->location; preview_seq = newest->sequence; preview_ctl = newest->controller;
        }
    }
    // kHoverCardBack is a sentinel, not a passcode — never look it up (it would
    // scan the whole DB to find nothing, and could in theory collide with a real
    // card). c == nullptr here means "draw the back", handled below.
    const Card* c = (preview_id != 0 && preview_id != kHoverCardBack)
                        ? card_db::Find(preview_id) : nullptr;

    // Reserve space below the art for the info plaque.
    float reserve_text = S(172.0f);
    float img_area_h = h - reserve_text;
    if (img_area_h < S(150.0f)) img_area_h = S(150.0f);

    // Fit the card art at true aspect (560:816) inside width × image area.
    float img_w = w;
    float img_h = img_w * (816.0f / 560.0f);
    if (img_h > img_area_h) { img_h = img_area_h; img_w = img_h * (560.0f / 816.0f); }
    if (img_w > w)          { img_w = w;          img_h = img_w * (816.0f / 560.0f); }
    // The gold trim is S(5) thick on every side. Size the frame HEIGHT so the art box
    // (frame minus 10px each axis) carries the true card aspect — the card image then
    // fills it top-to-bottom, with no panel background showing between trim and image.
    float trim = S(5.0f);
    img_h = (img_w - 2.0f * trim) * (816.0f / 560.0f) + 2.0f * trim;
    float ix = x + (w - img_w) * 0.5f;
    ImVec2 fmn(ix, y), fmx(ix + img_w, y + img_h);                       // frame
    ImVec2 amn(fmn.x+trim, fmn.y+trim), amx(fmx.x-trim, fmx.y-trim);     // art

    // Art → ornate gold frame. (Removed the pulsing ember bloom behind the art.)
    float ecx = (amn.x+amx.x)*0.5f, ecy = (amn.y+amx.y)*0.5f;
    dl->AddRectFilled(amn, amx, theme::U32(duelui::PANEL_BLK));
    if (c) {
        int tw=0, th=0; ImTextureID tex = textures::GetScaled(c->id, (int)(amx.y - amn.y), &tw, &th);
        g_card_foil = FoilAt(preview_ctl, preview_loc, preview_seq, preview_id);
        {
            // The one place in a duel a foil moves: the large preview never
            // carries the "can activate" sheen, so its pulse cannot be taken
            // for one.
            foils::MotionScope foil_moves(true);
            // A pixel under the trim all round: a shrunk copy's outermost pixel is faded.
            DrawCardFit(dl, tex, tw, th, ImVec2(amn.x - 1.0f, amn.y - 1.0f), ImVec2(amx.x + 1.0f, amx.y + 1.0f));
        }
        g_card_foil = 0;
    } else if (preview_id == kHoverCardBack) {
        // Tested against preview_id, not hover_card_: those two disagree whenever
        // effect-spotlight auto-focus has taken the panel over, and the branch
        // above already resolved `c` from preview_id. Keying the fallback off the
        // raw hover meant a spotlit card that simply isn't in the database drew a
        // CARD BACK — which reads as "you aren't allowed to see this" rather than
        // "we don't have this card's data."
        // Hovering a card you're not allowed to identify (an opponent's Set card, a
        // deck card). Show the CARD BACK — the chosen one, so it matches the board —
        // and leave the plaque blank below. Previously no hover was set at all, so
        // the panel kept displaying the LAST card you looked at, which is worse than
        // useless: it implies the Set card is something it isn't.
        int bw=0, bh=0;
        ImTextureID back = CardBack(amx.y - amn.y, &bw, &bh);
        if (back) DrawCardFit(dl, back, bw, bh, amn, amx);
        else      dl->AddRectFilled(amn, amx, theme::U32(theme::HEX_DEEP), S(3.0f));
    } else {
        const char* hh = "Card Previewer";
        ImFont* lf = fonts::Label ? fonts::Label : ImGui::GetFont();
        float fs = S(13.0f);
        ImVec2 hs = lf->CalcTextSizeA(fs, FLT_MAX, 0.0f, hh);
        duelui::GoldText(dl, lf, fs, ImVec2(ecx-hs.x*0.5f, ecy-hs.y*0.5f), hh,
                         duelui::GOLD, duelui::GOLD_INR);
    }
    duelui::GoldBorder(dl, fmn, fmx);

    // ── Info plaque below the card ────────────────────────────────────────────
    // Drawn whether or not there is a card to describe. It used to return above
    // this point when `c` was null, which meant the plaque BLINKED OUT every time
    // you touched a face-down card or a deck card — exactly the moments the panel
    // is showing a card back — and the board behind it came through the hole. The
    // previewer is a fixed piece of furniture in the sidebar; an empty plaque
    // reads as "nothing to tell you about this card", which is true, whereas a
    // missing one reads as the UI having fallen over.
    float info_y = y + img_h + S(8.0f);
    float info_h = h - img_h - S(10.0f);
    if (info_h < S(40.0f)) info_h = S(40.0f);
    ImVec2 pmn(x, info_y), pmx(x+w, info_y+info_h);
    duelui::Plaque(dl, pmn, pmx, duelui::GOLD_DEEP, S(7.0f));
    // Nothing to fill it with: the frame stands, empty. Bailing HERE rather than
    // earlier is the whole change — everything below reads *c.
    if (!c) return;

    ImGui::SetCursorScreenPos(ImVec2(x+S(10), info_y+S(8)));
    // Transparent child background so the gold/maroon plaque (the warm "bloom")
    // shows through behind the metadata text instead of the theme's flat gray panel.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    // Gold scrollbar over a transparent track, same as the log and the
    // restrictions panel — this is the "previewer" the user names when talking
    // about matching the gold. Popped after EndChild further down, NOT here.
    duelui::PushScroll();
    ImGui::BeginChild("##duel_info", ImVec2(w-S(20), info_h-S(15)), false);
    ImGui::PopStyleColor();
    ImDrawList* wdl = ImGui::GetWindowDrawList();
    float avail = ImGui::GetContentRegionAvail().x;
    std::string sub = card_decode::SubtypeString(*c);
    // No spaces around slashes: "Fiend/Pendulum/Effect", not "Fiend / Pendulum / Effect".
    for (size_t p; (p = sub.find(" / ")) != std::string::npos; ) sub.replace(p, 3, "/");
    // Tighten the vertical rhythm so the metadata header sits compactly under the
    // name and the rules text rides up right behind it.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(4.0f), S(1.0f)));

    // Name — Cinzel, bright gold, wrapped.
    if (fonts::Label) ImGui::PushFont(fonts::Label);
    ImGui::SetWindowFontScale(0.78f);
    ImGui::PushTextWrapPos(avail);
    ImGui::TextColored(theme::Col(duelui::GOLD_HI), "%s", c->name.c_str());
    ImGui::PopTextWrapPos();
    ImGui::SetWindowFontScale(1.0f);
    if (fonts::Label) ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, S(1.0f)));

    if (c->isMonster()) {
        bool islink = (c->type_raw & TYPE_LINK) != 0;
        // Row: level stars + level number (gilded). The attribute symbol now sits
        // on the type line below (in place of the attribute text), so the stars
        // begin at the left edge of the row.
        ImVec2 rp = ImGui::GetCursorScreenPos();
        float rowh = S(18.0f), cxp = rp.x;
        ImFont* cf = fonts::Caption ? fonts::Caption : ImGui::GetFont();
        if (islink) {
            char lvb[24]; std::snprintf(lvb, sizeof(lvb), "LINK-%d", c->level);
            duelui::GoldText(wdl, cf, S(13.0f), ImVec2(cxp, rp.y+S(2)), lvb);
        } else {
            int n = c->level; if (n < 0) n = 0; if (n > 13) n = 13;
            // XYZ monsters have a RANK, not a Level — use the distinct rank pip
            // (gold star on a black field) and label the hover "Rank".
            bool isxyz = (c->type_raw & TYPE_XYZ) != 0;
            const char* pip = isxyz ? "icons/rank_star" : "icons/level_star";
            // Lay all the stars out in a row, shrinking them only if the level is
            // high enough that the full-size row wouldn't fit the column.
            float room = (rp.x + avail) - cxp;
            float ss = S(15.0f);
            if (n > 0) { float fit = (room - (n - 1) * S(2.0f)) / (float)n;
                         if (fit < ss) ss = fit; }
            if (ss < S(7.0f)) ss = S(7.0f);
            const ImTextureID star = textures::GetUICrisp(pip, ss);
            float row_x0 = cxp;
            if (star && n > 0) {
                float sy = rp.y + (rowh - ss) * 0.5f;
                for (int s = 0; s < n; ++s) {
                    wdl->AddImage(star, ImVec2(cxp, sy), ImVec2(cxp + ss, sy + ss));
                    cxp += ss + S(2.0f);
                }
            } else {
                char lvb[24]; std::snprintf(lvb, sizeof(lvb), "%s %d",
                                            isxyz ? "Rank" : "Lv", n);
                duelui::GoldText(wdl, cf, S(13.0f), ImVec2(cxp, rp.y+S(2)), lvb);
            }
            // Hover the star row → a small tooltip naming it, mirroring the
            // attribute orb's hover ("RANK 4" / "LEVEL 8").
            if (n > 0) {
                ImGui::SetCursorScreenPos(ImVec2(row_x0, rp.y));
                ImGui::PushID("lvltip");
                ImGui::InvisibleButton("##lvl", ImVec2(std::max(cxp - row_x0, S(12.0f)), rowh));
                bool lvlhov = ImGui::IsItemHovered();
                ImGui::PopID();
                if (lvlhov) {
                    char tb[24]; std::snprintf(tb, sizeof(tb), "%s %d",
                                               isxyz ? "RANK" : "LEVEL", n);
                    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.28f, 0.28f, 0.28f, 0.45f));
                    ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(1.0f, 1.0f, 1.0f, 0.10f));
                    ImGui::PushStyleColor(ImGuiCol_Text,    ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(6.0f), S(3.0f)));
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(3.0f));
                    ImGui::BeginTooltip();
                    ImGui::SetWindowFontScale(0.85f);
                    ImGui::TextUnformatted(tb);
                    ImGui::EndTooltip();
                    ImGui::PopStyleVar(2);
                    ImGui::PopStyleColor(3);
                }
            }
        }
        // Restore the cursor to the row origin so the spacer below advances the
        // layout by exactly one row (the hover InvisibleButton moved it).
        ImGui::SetCursorScreenPos(rp);
        ImGui::Dummy(ImVec2(0, rowh));

        // ATK / DEF — gilded Cinzel numerals.
        ImVec2 sp = ImGui::GetCursorScreenPos();
        ImFont* nf = fonts::Numeral ? fonts::Numeral : ImGui::GetFont();
        char atkb[24]; std::snprintf(atkb, sizeof(atkb), "ATK %s", StatStr(c->atk).c_str());
        ImVec2 atksz = nf->CalcTextSizeA(S(14.0f), FLT_MAX, 0.0f, atkb);
        duelui::GoldText(wdl, nf, S(14.0f), sp, atkb);
        float nextx = sp.x + atksz.x + S(16);
        if (!islink) {
            char defb[24]; std::snprintf(defb, sizeof(defb), "DEF %s", StatStr(c->def).c_str());
            ImVec2 defsz = nf->CalcTextSizeA(S(14.0f), FLT_MAX, 0.0f, defb);
            duelui::GoldText(wdl, nf, S(14.0f), ImVec2(nextx, sp.y), defb);
            nextx += defsz.x + S(16);
        }
        // Pendulum monsters: show the scale as "L/R" (e.g. "8/8") to the right of ATK/DEF.
        if (c->type_raw & TYPE_PENDULUM) {
            char scb[16]; std::snprintf(scb, sizeof(scb), "%d/%d", c->scale, c->rscale);
            duelui::GoldText(wdl, nf, S(14.0f), ImVec2(nextx, sp.y), scb);
        }
        // GoldText draws to the draw list and does NOT move the ImGui cursor, so the
        // spacer advances the cursor by exactly the text's line height — making this
        // row behave like a normal text line, so the gap below it equals the gap
        // between every other line (e.g. attribute -> passcode).
        ImGui::Dummy(ImVec2(0, atksz.y));

        // Attribute SYMBOL (in place of the old "FIRE / WATER / …" text) + Race / Subtype.
        // ONE ICON PER ATTRIBUTE BIT, not one icon for the card.
        //
        // datas.attribute is a bitmask and the core keeps it that way: an effect
        // that grants an attribute ORs the bit in, so a LIGHT monster that gained
        // WIND is both. This panel is the only place that reports a monster's
        // CURRENT state, so showing whichever bit happened to be lowest was
        // actively misleading — the field it is answering is "what is this
        // monster right now", and the answer decides whether it is a legal
        // material or a legal target.
        static const struct { uint32_t bit; const char* icon; } kAttrIcons[] = {
            { 0x01, "icons/attr_earth"  }, { 0x02, "icons/attr_water" },
            { 0x04, "icons/attr_fire"   }, { 0x08, "icons/attr_wind"  },
            { 0x10, "icons/attr_light"  }, { 0x20, "icons/attr_dark"  },
            { 0x40, "icons/attr_divine" },
        };
        bool drew_attr = false;
        for (const auto& ae : kAttrIcons) {
            if (!(c->attr_raw & ae.bit)) continue;
            const ImTextureID ic = textures::GetUICrisp(ae.icon, S(13.0f));
            if (ic) {
                if (drew_attr) ImGui::SameLine(0, S(2.0f));
                ImGui::Image(ic, ImVec2(S(13.0f), S(13.0f)));
                // Hover the attribute orb → a small, mostly-transparent gray box
                // naming the attribute in white caps (the string is already caps).
                // The tooltip names EVERY attribute the monster has, whichever
                // orb you happen to be pointing at — the question a hover here
                // asks is about the monster, not about that one orb.
                if (ImGui::IsItemHovered()) {
                    std::string all = card_decode::AttributeAll(c->attr_raw);
                    const char* an = all.c_str();
                    if (an[0]) {
                        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.28f, 0.28f, 0.28f, 0.45f));
                        ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(1.0f, 1.0f, 1.0f, 0.10f));
                        ImGui::PushStyleColor(ImGuiCol_Text,    ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(6.0f), S(3.0f)));
                        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(3.0f));
                        ImGui::BeginTooltip();
                        ImGui::SetWindowFontScale(0.85f);
                        ImGui::TextUnformatted(an);
                        ImGui::EndTooltip();
                        ImGui::PopStyleVar(2);
                        ImGui::PopStyleColor(3);
                    }
                }
                drew_attr = true;
            }
        }
        if (drew_attr) ImGui::SameLine(0, S(3.0f));
        if (fonts::Serif) ImGui::PushFont(fonts::Serif);
        ImGui::SetWindowFontScale(0.74f);
        ImGui::PushTextWrapPos(avail);
        // RaceAll for the same reason as the orbs: a monster can be made to
        // gain a TYPE as well, and then it has two.
        if (drew_attr)
            ImGui::TextColored(theme::Col(duelui::PARCH), "%s/%s",
                               card_decode::RaceAll(c->race_raw).c_str(), sub.c_str());
        else
            ImGui::TextColored(theme::Col(duelui::PARCH), "%s/%s/%s",
                               card_decode::AttributeAll(c->attr_raw).c_str(),
                               card_decode::RaceAll(c->race_raw).c_str(), sub.c_str());
        ImGui::PopTextWrapPos();
        ImGui::SetWindowFontScale(1.0f);
        if (fonts::Serif) ImGui::PopFont();
    } else {
        if (fonts::Serif) ImGui::PushFont(fonts::Serif);
        ImGui::SetWindowFontScale(0.77f);
        ImGui::PushTextWrapPos(avail);
        ImGui::TextColored(theme::Col(duelui::PARCH), "%s", sub.c_str());
        ImGui::PopTextWrapPos();
        ImGui::SetWindowFontScale(1.0f);
        if (fonts::Serif) ImGui::PopFont();
    }

    // Passcode + archetype(s) — red. Resolved from the card's packed setcode
    // (up to 4 × 16-bit codes) against the loaded !setname strings, exactly like
    // the deck editor. Falls back to OCG/TCG legality only when the card has no
    // archetype at all.
    std::string meta;
    {
        uint64_t scode = (uint64_t)c->setcode;
        std::vector<std::string> names;
        for (int i = 0; i < 4; ++i) {
            uint16_t code = (uint16_t)((scode >> (i * 16)) & 0xFFFF);
            if (!code) continue;
            std::string nm = strings::GetSetName(code);
            if (nm.empty()) nm = strings::GetSetName((uint32_t)(code & 0x0FFF));
            if (!nm.empty() &&
                std::find(names.begin(), names.end(), nm) == names.end())
                names.push_back(nm);
        }
        if (!names.empty()) {
            for (size_t k = 0; k < names.size(); ++k) { if (k) meta += " / "; meta += names[k]; }
        } else {
            switch (c->ot & 0x3) {
                case 1:  meta = "OCG"; break;
                case 2:  meta = "TCG"; break;
                case 3:  meta = "OCG/TCG"; break;
                default: meta = "Unlisted"; break;
            }
        }
    }
    // Passcode [id] — CLICKABLE: clicking it opens the card's Lua script
    // (c<id>.lua) in your default editor, exactly like Deck Edit. The archetype /
    // legality meta trails to its right.
    if (fonts::Caption) ImGui::PushFont(fonts::Caption);
    {
        ImFont* cf  = fonts::Caption ? fonts::Caption : ImGui::GetFont();
        float   fsz = ImGui::GetFontSize();   // current (pushed) font size — ImGui
                                              // 1.92 removed ImFont::FontSize.
        char idtag[32]; std::snprintf(idtag, sizeof(idtag), "[%u]", c->id);
        ImVec2 cp  = ImGui::GetCursorScreenPos();
        float  idw = cf->CalcTextSizeA(fsz, FLT_MAX, 0.0f, idtag).x;

        // Hotspot over the [id] only.
        ImGui::InvisibleButton("##duel_open_script", ImVec2(idw, fsz));
        bool id_hov = ImGui::IsItemHovered();
        if (id_hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemClicked()) OpenCardScript(c->id);

        // [id] brightens to gold + underlines on hover, reading as a link.
        ImU32 idcol = id_hov ? theme::U32(duelui::GOLD_HI) : theme::U32(duelui::CRIMSON);
        wdl->AddText(cf, fsz, cp, idcol, idtag);
        if (id_hov)
            wdl->AddLine(ImVec2(cp.x, cp.y + fsz), ImVec2(cp.x + idw, cp.y + fsz),
                         idcol, S(1.0f));

        // Archetype / legality tail to the right of the id (not clickable).
        //
        // One line, shrinking rather than wrapping — same fix and same call as the
        // deck editor's copy of this panel. A card with three or four setcodes
        // wrapped the tail onto a second line, which shoved the divider ornament
        // and the rules box down and made the panel's height depend on which card
        // was hovered. Note the " / " separator above makes this string LONGER
        // than the deck editor's "/", so the duel trips it first.
        //
        // Straight to the draw list, so no SameLine and no cursor advance: the
        // InvisibleButton already claimed a line of height fsz and the tail rides
        // inside it. cp.x is the left content edge, so cp.x + avail is the right.
        if (!meta.empty()) {
            float tail_x = cp.x + idw + S(5.0f);
            float room   = (cp.x + avail) - tail_x;
            skin::FitTextOneLine(wdl, cf, fsz, ImVec2(tail_x, cp.y),
                                 theme::U32(duelui::CRIMSON), meta.c_str(), room);
        }
    }
    if (fonts::Caption) ImGui::PopFont();

    // Divider ornament + rules (EB Garamond, parchment-dim).
    ImGui::Dummy(ImVec2(0, S(5.0f)));
    {
        // This is the ornament the rest of the game now matches — it was already
        // ornaments/divider here, so the art is unchanged; it just goes through
        // the shared helper now so there is one copy of the drawing instead of
        // four. DiamondRule returns the thickness it drew, which is exactly what
        // the cursor has to step over.
        ImVec2 dp = ImGui::GetCursorScreenPos();
        float dhei = skin::DiamondRule(wdl, dp.x, dp.y, avail, 1.0f, S(10.0f));
        ImGui::Dummy(ImVec2(0, dhei));
    }
    ImGui::Dummy(ImVec2(0, S(4.0f)));
    // fonts::CAPTION, not Serif — the same font the deck editor's previewer uses.
    //
    // SetWindowFontScale scales the CURRENT font, so matching the 0.74 base was not
    // enough: the two panels were pushing different fonts. The deck editor uses
    // Caption (Cinzel 13px) while this used Serif (Garamond 17px — and Garamond is
    // missing, so it falls back to Body at 18px). 0.74 of 18 is 13.3px against the
    // editor's 9.6px: ~38% larger, from identical-looking code.
    //
    // Same font + same base = the same pixels, and it stays true if Garamond is
    // ever restored (which would otherwise have silently re-broken it).
    if (fonts::Caption) ImGui::PushFont(fonts::Caption);
    else if (fonts::Serif) ImGui::PushFont(fonts::Serif);
    ImGui::SetWindowFontScale(0.74f * settings::PreviewTextScale());
    ImGui::PushTextWrapPos(avail);
    {
        // Effect spotlight: when the card shown here is the one that just
        // activated, pulse the matched effect's own snippet within its full desc.
        // The ygopro aux.Stringid(code,n) convention (see EffectSpotlight's doc
        // comment, all_screens.hpp) means every standard-authored multi-effect
        // card's str_N text IS a literal substring of its desc, so a plain byte
        // range search is all that's needed — no card script changes required.
        //
        // preview_loc/seq/ctl (set above, alongside preview_id) identify the
        // EXACT physical card being shown here — from the auto-focus target
        // when that's driving the previewer, otherwise from hover_loc_/seq_/ctl_
        // (the hovered card's own instance, when the hover site populated it).
        // FindSpotlight uses that to pick the right entry when two copies of
        // the same card are spotlit independently (see FindSpotlight's comment).
        int hl_a = -1, hl_b = -1;
        EffectSpotlight* sp = FindSpotlight(c->id, preview_loc, preview_seq, preview_ctl);
        if (sp) {
            // Prefer the Kaidan-Text-Highlight.cdb overlay: text pasted verbatim
            // from the card's printed text, slot-aligned to the script's
            // aux.Stringid numbering (see strings::GetHighlight). This is how
            // ported cards — whose REAL str1..16 are short labels that don't
            // appear in the card text — get an exact-match span without anyone
            // editing their original .cdb. Falls back to the normal str_N text
            // when no overlay entry exists, which matches fine for cards
            // authored the standard way.
            std::string snippet = strings::GetHighlight(sp->desc);
            if (snippet.empty()) snippet = strings::GetDesc(sp->desc);
            // Strip a leading bullet/whitespace marker glyph. str_N snippets are
            // typically authored starting with "● " but SubstituteUnsupportedGlyphs
            // (card_db.cpp) only swaps desc's black-circle → bullet for the Cinzel
            // font — it does NOT touch str_N — so a raw substring search would
            // silently fail to match on that leading glyph alone. Both ● (U+25CF)
            // and • (U+2022) encode as 3-byte UTF-8 sequences starting with 0xE2,
            // so skip a whole such sequence at once rather than cutting it in half.
            size_t s0 = 0;
            while (s0 < snippet.size() &&
                   (snippet[s0] == ' ' ||
                    (unsigned char)snippet[s0] == 0xE2 ||
                    (unsigned char)snippet[s0] < 0x20)) {
                if ((unsigned char)snippet[s0] == 0xE2 && s0 + 3 <= snippet.size()) s0 += 3;
                else ++s0;
            }
            snippet = (s0 < snippet.size()) ? snippet.substr(s0) : std::string();
            while (!snippet.empty() &&
                   (snippet.back() == ' ' || snippet.back() == '\n' || snippet.back() == '\r'))
                snippet.pop_back();
            if (!snippet.empty()) {
                size_t pos = c->desc.find(snippet);
                if (pos != std::string::npos) {
                    hl_a = (int)pos;
                    hl_b = (int)(pos + snippet.size());
                }
            }

            // ── Fuzzy fallback ────────────────────────────────────────────────
            // The exact search above found nothing. That is the normal outcome
            // for an older ported card: its str_N slots hold short scripting
            // labels rather than printed text, so there is no substring to find
            // and, until now, no highlight at all. FuzzySentenceSpan scores each
            // sentence of the description by distinct shared words and lights the
            // best one when it clears four. See its comment above RenderInfoPanel
            // for why four, why distinct, and why a whole sentence.
            //
            // The snippet fed to it is deliberately NOT the one built above:
            // strings::GetDesc falls back to the card's NAME when the slot is
            // empty, which is harmless for an exact search (a card's own name
            // rarely appears verbatim mid-text) but actively wrong for a fuzzy
            // one — a self-referencing card would score its own title against
            // every sentence that names it. GetDescRaw returns an empty string
            // in that case instead, so an absent slot fuzzy-matches nothing.
            if (hl_a < 0) {
                std::string fz = strings::GetHighlight(sp->desc);
                if (fz.empty()) fz = strings::GetDescRaw(sp->desc);
                // Text of another card's (an effect given to this one) is not in here to be found,
                // and the nearest sentence to it would be a wrong one.
                const Card* whose = card_db::Find((uint32_t)(sp->desc >> 20));
                if (whose && whose->name != c->name) fz.clear();
                if (!fz.empty()) {
                    int fa = -1, fb = -1;
                    if (FuzzySentenceSpanMemo(c->desc, fz, fa, fb)) {
                        hl_a = fa;
                        hl_b = fb;
                    }
                }
            }

            // ── Description-less Spell/Trap activation ────────────────────────
            // Nothing above found anything, because there was nothing to find:
            // this activation carries no description string at all. That is the
            // normal shape for a Spell or Trap whose script never called
            // SetDescription on its activation effect, and it is common — those
            // cards used to swap into the previewer with the whole rules text
            // flat and unlit, which reads as the highlight being broken rather
            // than absent.
            //
            // Three conditions, all from the core's MSG_CHAINING flags byte, all
            // required (see ACT_FLAG_* in duel_engine.hpp):
            //
            //   * ACT_FLAG_ACTIVATE_EFFECT — this is the card's ACTIVATION
            //     effect, not an ignition or trigger effect that happens to
            //     live on it. A Spell's ignition effect firing later in the turn
            //     is a different thought and does not belong on line one.
            //   * ACT_FLAG_HAS_OPERATION — the effect actually does something.
            //     Continuous and Field Spells are routinely activated with an
            //     activation effect that has no operation function whatsoever;
            //     they simply arrive on the field. There is no "what just
            //     happened" to point at, so those must stay unlit.
            //   * ACT_FLAG_SPELL_TRAP — a monster's opening sentence is normally
            //     its summoning condition, so the first-sentence assumption is
            //     only sound for Spells and Traps.
            //
            // (sp->desc >> 20) == 0 is the "no string attached" test itself,
            // kept separate from hl_a < 0 on purpose: an activation that DOES
            // carry a description but failed to match is a matching problem, and
            // replacing its answer with a positional guess would hide it.
            //
            // It is the TOP half of the desc that decides this, not the whole
            // value. A desc is aux.Stringid(code, idx) == code << 20 | idx, so
            // `desc >> 20` is the passcode whose string table the text lives in;
            // zero there means the value is a plain system-string id and no CARD
            // string is bound to this effect at all. Round 47 tested `desc == 0`
            // and the feature never fired once in practice: the Ritual Spell that
            // prompted this arrives as desc=1171, a system id, because the core
            // hands the activation a generic prompt string when the script never
            // called SetDescription. Numerically non-zero, but exactly the "no
            // string attached to that effect" case this branch exists for — and
            // the reason the two stages above found nothing to highlight.
            //
            // Against a stock ocgcore every flag bit is 0 and this branch can
            // never be reached, so the old behaviour is exactly preserved.
            if (hl_a < 0 && (sp->desc >> 20) == 0 &&
                (sp->act_flags & engine::ACT_FLAG_ACTIVATE_EFFECT) &&
                (sp->act_flags & engine::ACT_FLAG_HAS_OPERATION) &&
                (sp->act_flags & engine::ACT_FLAG_SPELL_TRAP)) {
                int fa = -1, fb = -1;
                if (FuzzyFirstSentence(c->desc, fa, fb)) {
                    hl_a = fa;
                    hl_b = fb;
                }
            }

            // ── Grow the span to its whole sentence ───────────────────────────
            // Applied to BOTH paths above, not just the fuzzy one. The exact
            // search finds the effect's own words, and those words are routinely
            // a fragment of the sentence they live in — a Ritual monster whose
            // slot text is the bare phrase "Ritual Summon" lit exactly those two
            // words, floating mid-sentence, which tells you nothing about what
            // just happened. Lighting the sentence tells you.
            //
            // Safe to run unconditionally: a span that already spans a full
            // sentence sits between the very terminators this walks to, so it
            // comes back unchanged. That is why there is no "does this look like
            // a complete sentence" test — there doesn't need to be one, and any
            // such test would be a guess where this is an equality.
            if (hl_a >= 0 && hl_b > hl_a)
                FuzzyExpandToSentence(c->desc, hl_a, hl_b);
        }
        // Auto-scroll to the highlight exactly once per activation (not every
        // frame — that would fight the player's own manual scrolling once
        // they've read past it). Each entry's own ::scrolled flag defaults to
        // false and is left out of every Spotlight*Activation's brace-init, so
        // it's exactly "not scrolled yet" until this fires for it.
        bool want_scroll = (hl_a >= 0) && sp && !sp->scrolled;
        // Plain white, matching the deck editor's card-text previewer
        // (DrawCardTextSelectable's txt_col) — this was PARCH_DIM (a dim
        // parchment beige), which read as a noticeably different, duller color
        // than the deck editor's card text for the exact same field.
        DrawSpotlitCardText(c->desc, hl_a, hl_b, theme::U32(theme::HEX_WHITE),
                            (float)ImGui::GetTime(), want_scroll);
        if (want_scroll) sp->scrolled = true;
    }
    ImGui::PopTextWrapPos();
    ImGui::SetWindowFontScale(1.0f);
    // Must mirror the push above EXACTLY. This was `if (fonts::Serif) PopFont()`,
    // which no longer matches now that Caption is preferred — a push with no pop
    // leaks the ImGui font stack and every later panel would render in card-text
    // font until the frame ended.
    if (fonts::Caption || fonts::Serif) ImGui::PopFont();

    ImGui::PopStyleVar();   // ItemSpacing (tight metadata rhythm)
    ImGui::EndChild();
    duelui::PopScroll();
}

} // namespace kaidan
