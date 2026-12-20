// ─────────────────────────────────────────────────────────────────────────────
// dev_net.cpp — DEV ONLY: see dev_net.hpp. Nothing here runs unless both
// KAIDAN_DEV_SHOT and KAIDAN_DEV_NET are set.
// ─────────────────────────────────────────────────────────────────────────────
#include "dev_net.hpp"
#include "duel_engine.hpp"
#include "duel_state.hpp"
#include "deck_store.hpp"
#include "net/lan.hpp"
#include "imgui.h"
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>

namespace kaidan::devnet {

namespace {
Config g_cfg;
bool   g_checked = false;

void Parse() {
    if (g_checked) return;
    g_checked = true;
    const char* shot = std::getenv("KAIDAN_DEV_SHOT");
    const char* e    = std::getenv("KAIDAN_DEV_NET");
    if (!shot || !*shot || !e || !*e) return;
    std::string s = e;
    size_t a = 0;
    bool first = true;
    while (a <= s.size()) {
        size_t b = s.find(';', a);
        if (b == std::string::npos) b = s.size();
        const std::string item = s.substr(a, b - a);
        a = b + 1;
        if (item.empty()) continue;
        if (first) { first = false; g_cfg.host = (item == "host"); continue; }
        const size_t eq = item.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = item.substr(0, eq), v = item.substr(eq + 1);
        if      (k == "ip")   g_cfg.ip   = v;
        else if (k == "port") g_cfg.port = std::atoi(v.c_str());
        else if (k == "seat") g_cfg.seat = std::atoi(v.c_str());
        else if (k == "deck") g_cfg.deck = v;
        else if (k == "nick") g_cfg.nick = v;
        else if (k == "mode") g_cfg.mode = (v == "single" || v == "0") ? 0 : 1;
        else if (k == "lp")   g_cfg.lp   = std::atoi(v.c_str());
        else if (k == "ban")  g_cfg.ban  = std::atoi(v.c_str());
        else if (k == "bo")   g_cfg.bo   = std::atoi(v.c_str());
        else if (k == "tl")   g_cfg.tl   = std::atoi(v.c_str());
        else if (k == "pace") g_cfg.pace = (float)std::atof(v.c_str());
        else if (k == "nocheck") g_cfg.nocheck = (v == "1");
        else if (k == "chain" && v.rfind("always:", 0) == 0)
            g_cfg.chain_always = (float)std::atof(v.c_str() + 7);
    }
    g_cfg.on = true;
    engine::DebugLog("[devnet] config %s seat=%d deck=%s nick=%s mode=%d port=%d\n",
                     g_cfg.host ? "host" : "join", g_cfg.seat, g_cfg.deck.c_str(),
                     g_cfg.nick.c_str(), g_cfg.mode, g_cfg.port);
}

// ── Per-duel bookkeeping ─────────────────────────────────────────────────────
struct DuelWatch {
    uint64_t epoch = 0;
    bool     started = false;
    bool     finished = false;
    bool     result_logged = false;
    int      lp[2] = { -1, -1 };
    int      turn = -1, active = -1;
    int      tag_active[2] = { -1, -1 };
    std::map<uint32_t, int> my_deck;          // code -> copies, main + extra
    std::set<uint64_t> seen;                  // (team << 32 | code) already logged
    double   next_act = 0.0;
    int      idle_acts = 0;                   // actions taken in this idle window
    int      acts_total = 0;
    int      sel_serial = -1, sel_tries = 0;
    // frames
    double   max_dt = 0.0;
    int      frames = 0, hitch_100 = 0, hitch_250 = 0;
    double   time_in_duel = 0.0;
    double   last_progress = 0.0;
    std::string sig;
    bool     link_up = true;
    double   next_report = 10.0;
    bool     stall_logged = false;
    int      hand_bad = 0;
    int      foe_known_max = 0, partner_known_max = 0;
};
DuelWatch g_w;

uint64_t Fnv(uint64_t h, uint32_t v) {
    for (int i = 0; i < 4; ++i) { h ^= (v >> (i * 8)) & 0xFF; h *= 1099511628211ull; }
    return h;
}

void LoadMyDeck() {
    g_w.my_deck.clear();
    DeckData d;
    if (!deck_store::Load(g_cfg.deck, d)) {
        engine::DebugLog("[devnet] !! could not load my deck %s\n", g_cfg.deck.c_str());
        return;
    }
    for (uint32_t c : d.main)  ++g_w.my_deck[c];
    for (uint32_t c : d.extra) ++g_w.my_deck[c];
    engine::DebugLog("[devnet] my deck %s main=%zu extra=%zu hash=%016llx\n", g_cfg.deck.c_str(),
                     d.main.size(), d.extra.size(),
                     (unsigned long long)DeckHash(d.main, d.extra));
}

bool IAmActive() {
    if (!engine::IsTagDuel()) return true;
    return engine::TagActive(engine::TagTeam()) == engine::TagDuelist();
}

void Note(const char* what) {
    ++g_w.acts_total;
    const duel::State& st = duel::Current();
    engine::DebugLog("[devnet] act turn=%d team=%d duelist=%d active=%d: %s\n", st.turn,
                     engine::IsTagDuel() ? engine::TagTeam() : engine::LocalSeat(),
                     engine::IsTagDuel() ? engine::TagDuelist() : 0,
                     engine::IsTagDuel() ? engine::TagActive(engine::TagTeam()) : 0, what);
}

// Answer whatever this client is being asked. One answer per call.
bool Answer() {
    char b[160];
    if (engine::AwaitingChain()) {
        if (engine::ChainForced() && !engine::ChainOptions().empty()) {
            const auto& o = engine::ChainOptions().front();
            std::snprintf(b, sizeof(b), "forced chain %u", o.code);
            Note(b);
            engine::ActivateChainByIndex(o.index);
        } else {
            Note("pass chain");
            engine::DeclineChain();
        }
        return true;
    }
    if (engine::AwaitingPlace()) {
        for (uint8_t con : { (uint8_t)0, (uint8_t)1 })
            for (uint8_t loc : { (uint8_t)0x04, (uint8_t)0x08 })
                for (uint32_t sq = 0; sq < 7; ++sq)
                    if (engine::IsPlaceableZone(loc, sq, con)) {
                        std::snprintf(b, sizeof(b), "place %02X/%u/%u", loc, sq, con);
                        Note(b);
                        engine::ChoosePlacement(loc, sq, con);
                        return true;
                    }
        return false;
    }
    if (engine::AwaitingPosition()) {
        const uint8_t m = engine::PositionMask();
        for (uint8_t bit = 1; bit <= 8; bit <<= 1)
            if (m & bit) {
                std::snprintf(b, sizeof(b), "position %u", bit);
                Note(b);
                engine::ChoosePosition(bit);
                return true;
            }
        return false;
    }
    if (engine::AwaitingEffectYN()) { Note("effect yes/no: no"); engine::AnswerEffectYN(false); return true; }
    if (engine::AwaitingOption())   { Note("option 0"); engine::ChooseOption(0); return true; }
    if (engine::AwaitingNumber())   { Note("number 0"); engine::ChooseNumber(0); return true; }
    if (engine::AwaitingAttribute()) {
        uint32_t av = engine::AttributeAvailable(), pick = 0;
        int need = engine::AttributeCount();
        for (uint32_t bit = 1; bit && need > 0; bit <<= 1) if (av & bit) { pick |= bit; --need; }
        Note("attribute"); engine::AnnounceAttribute(pick); return true;
    }
    if (engine::AwaitingRace()) {
        uint64_t av = engine::RaceAvailable(), pick = 0;
        int need = engine::RaceCount();
        for (uint64_t bit = 1; bit && need > 0; bit <<= 1) if (av & bit) { pick |= bit; --need; }
        Note("race"); engine::AnnounceRace(pick); return true;
    }
    if (engine::AwaitingDeclare()) {
        // Any card in my own deck is a real card the core will accept.
        const uint32_t code = g_w.my_deck.empty() ? 89631139u : g_w.my_deck.begin()->first;
        std::snprintf(b, sizeof(b), "declare %u", code);
        Note(b); engine::DeclareCard(code); return true;
    }
    if (engine::AwaitingSort()) { Note("sort keep"); engine::ChooseSortOrder({}); return true; }
    if (engine::AwaitingCardSelect()) {
        const int serial = engine::CardSelectSerial();
        if (serial != g_w.sel_serial) { g_w.sel_serial = serial; g_w.sel_tries = 0; }
        ++g_w.sel_tries;
        const auto& ch = engine::CardChoices();
        const int picked = engine::CardSelectedCount();
        if (engine::CardSelectFinishable() &&
            (picked >= engine::CardSelectMin() || g_w.sel_tries > 12) && picked > 0) {
            Note("finish selection");
            engine::FinishCardSelection();
            return true;
        }
        // The first candidate not already picked; after a few rounds with no
        // progress, the Nth one, so a sum that the first cards cannot make moves on.
        int skip = (g_w.sel_tries > 6) ? (g_w.sel_tries - 6) : 0;
        for (const auto& c : ch) {
            if (c.selected) continue;
            if (skip-- > 0) continue;
            std::snprintf(b, sizeof(b), "select %u at %02X/%u/%u (min %d max %d)", c.code,
                          c.location, c.sequence, c.controller,
                          engine::CardSelectMin(), engine::CardSelectMax());
            Note(b);
            engine::SelectCardAt(c.location, c.sequence, c.controller);
            return true;
        }
        if (engine::CardSelectFinishable()) { Note("finish selection"); engine::FinishCardSelection(); return true; }
        return false;
    }
    if (engine::AwaitingBattle()) {
        g_w.idle_acts = 0;
        for (const auto& a : engine::BattleActions())
            if (a.kind == engine::BattleKind::Attack) {
                std::snprintf(b, sizeof(b), "attack with %u%s", a.code, a.can_direct ? " (direct ok)" : "");
                Note(b);
                const engine::BattleAction pick = a;
                engine::DeclareAttack(pick);
                return true;
            }
        if (engine::CanEndFromBattle()) { Note("battle -> end phase"); engine::ChooseEndPhaseFromBattle(); return true; }
        if (engine::CanGoMain2())       { Note("battle -> main 2");    engine::ChooseMain2(); return true; }
        return false;
    }
    if (engine::AwaitingIdle()) {
        const auto& acts = engine::IdleActions();
        if (g_w.idle_acts < 4) {
            const engine::IdleKind order[] = { engine::IdleKind::Summon, engine::IdleKind::SpSummon,
                                               engine::IdleKind::MonsterSet, engine::IdleKind::SpellSet,
                                               engine::IdleKind::Activate };
            for (engine::IdleKind k : order) {
                for (const auto& a : acts) {
                    if (a.kind != k) continue;
                    // Activations from the hand or spell zones only: a monster's
                    // repeatable ignition effect is how an autoplayer loops.
                    if (k == engine::IdleKind::Activate && a.location != 0x02 && a.location != 0x08) continue;
                    // A field Special Summon from the Extra Deck goes through
                    // materials; keep to hand summons to stay predictable.
                    if (k == engine::IdleKind::SpSummon && a.location != 0x02) continue;
                    ++g_w.idle_acts;
                    std::snprintf(b, sizeof(b), "idle kind %d code %u from %02X", (int)a.kind, a.code, a.location);
                    Note(b);
                    const engine::IdleAction pick = a;
                    engine::ChooseIdleAction(pick);
                    return true;
                }
            }
        }
        g_w.idle_acts = 0;
        if (engine::CanEnterBattle())   { Note("idle -> battle"); engine::ChooseBattlePhase(); return true; }
        if (engine::CanEnterEndPhase()) { Note("idle -> end phase"); engine::ChooseEndPhase(); return true; }
        return false;
    }
    return false;
}

std::string Signature() {
    const duel::State& st = duel::Current();
    char b[256];
    std::snprintf(b, sizeof(b), "%d/%d/%d|%d/%d|%zu/%zu|%zu/%zu|%d%d%d%d%d|%d",
                  st.turn, st.active, st.phase, st.players[0].life, st.players[1].life,
                  st.players[0].hand.size(), st.players[1].hand.size(),
                  st.players[0].grave.size(), st.players[1].grave.size(),
                  engine::AwaitingIdle(), engine::AwaitingBattle(), engine::AwaitingChain(),
                  engine::AwaitingCardSelect(), engine::AwaitingOpponentIdle(), g_w.acts_total);
    return b;
}

void ReportFrames(const char* when) {
    engine::DebugLog("[devnet] frames %s: %d frames in %.1fs (%.0f fps avg), max %.0f ms, "
                     ">100ms %d, >250ms %d\n", when, g_w.frames, g_w.time_in_duel,
                     g_w.time_in_duel > 0 ? g_w.frames / g_w.time_in_duel : 0.0,
                     g_w.max_dt * 1000.0, g_w.hitch_100, g_w.hitch_250);
}

void WatchBoard() {
    const duel::State& st = duel::Current();
    // Life points, as every client sees them.
    if (st.players[0].life != g_w.lp[0] || st.players[1].life != g_w.lp[1]) {
        g_w.lp[0] = st.players[0].life; g_w.lp[1] = st.players[1].life;
        engine::DebugLog("[devnet] lp turn=%d core0=%d core1=%d\n", st.turn, g_w.lp[0], g_w.lp[1]);
    }
    const int ta0 = engine::IsTagDuel() ? engine::TagActive(0) : 0;
    const int ta1 = engine::IsTagDuel() ? engine::TagActive(1) : 0;
    if (st.turn != g_w.turn || st.active != g_w.active || ta0 != g_w.tag_active[0] ||
        ta1 != g_w.tag_active[1]) {
        g_w.turn = st.turn; g_w.active = st.active;
        g_w.tag_active[0] = ta0; g_w.tag_active[1] = ta1;
        engine::DebugLog("[devnet] turn %d active_core=%d tag_active=[%d,%d] i_am_active=%d\n",
                         st.turn, st.active, ta0, ta1, IAmActive() ? 1 : 0);
    }
    // Cards seen face-up on each core side's field, once each. The log reader
    // checks every one against the decks of the players on that side.
    auto see = [&](int side, const duel::CardInst& c, const char* where) {
        if (!c.id || !c.face_up) return;
        const uint64_t key = ((uint64_t)side << 32) | c.id;
        if (!g_w.seen.insert(key).second) return;
        engine::DebugLog("[devnet] seen side=%d code=%u in %s\n", side, c.id, where);
    };
    for (int p = 0; p < 2; ++p) {
        const duel::Board& bd = st.players[p];
        for (const auto& c : bd.monster)   see(p, c, "mzone");
        for (const auto& c : bd.spell)     see(p, c, "szone");
        for (const auto& c : bd.extra_mon) see(p, c, "emz");
        for (const auto& c : bd.pzone)     see(p, c, "pzone");
        see(p, bd.field, "fzone");
    }
    // My own hand, while it is mine: every card in it must be from my deck.
    const int me = engine::LocalSeat();
    if (IAmActive()) {
        std::map<uint32_t, int> cnt;
        for (const auto& c : st.players[me & 1].hand) if (c.id) ++cnt[c.id];
        for (const auto& kv : cnt) {
            auto it = g_w.my_deck.find(kv.first);
            // A card that was on this team's field (a partner's monster bounced
            // back to the hand) is legitimately in it.
            if (g_w.seen.count(((uint64_t)(me & 1) << 32) | kv.first)) continue;
            if (it == g_w.my_deck.end() || kv.second > it->second) {
                if (g_w.hand_bad < 20)
                    engine::DebugLog("[devnet] !! hand holds %u x%d, my deck has %d\n", kv.first,
                                     kv.second, it == g_w.my_deck.end() ? 0 : it->second);
                ++g_w.hand_bad;
            }
        }
    } else {
        // My partner's turn: how much of THEIR hand does my screen know?
        int known = 0;
        for (const auto& c : st.players[me & 1].hand) if (c.id && c.known && !c.pub) ++known;
        if (known > g_w.partner_known_max) {
            g_w.partner_known_max = known;
            engine::DebugLog("[devnet] partner hand: %d private cards known to this screen\n", known);
        }
    }
    int foe_known = 0;
    for (const auto& c : st.players[(me + 1) & 1].hand) if (c.id && c.known && !c.pub) ++foe_known;
    if (foe_known > g_w.foe_known_max) {
        g_w.foe_known_max = foe_known;
        engine::DebugLog("[devnet] !! opponent hand: %d private cards known to this screen\n", foe_known);
    }
}
} // namespace

const Config& Get() { Parse(); return g_cfg; }
bool On() { Parse(); return g_cfg.on; }

uint64_t DeckHash(const std::vector<uint32_t>& main, const std::vector<uint32_t>& extra) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t c : main)  h = Fnv(h, c);
    h = Fnv(h, 0xFFFFFFFFu);
    for (uint32_t c : extra) h = Fnv(h, c);
    return h;
}

bool Finished() { return g_w.finished; }

void NoteResultScreen(int outcome, const char* title) {
    if (!On() || g_w.result_logged) return;
    g_w.result_logged = true;
    const engine::DuelEndInfo& de = engine::DuelEnd();
    const duel::State& st = duel::Current();
    engine::DebugLog("[devnet] RESULT screen=\"%s\" outcome=%d my_core_side=%d core_winner=%d "
                     "reason=%d lp core0=%d core1=%d turn=%d\n", title, outcome,
                     engine::LocalSeat(), de.over ? de.winner : -9, de.reason,
                     st.players[0].life, st.players[1].life, st.turn);
    ReportFrames("at result");
    g_w.finished = true;
}

void Tick(bool on_duel_screen) {
    if (!On()) return;
    const double now = ImGui::GetTime();
    const bool net = engine::GetNetRole() != 0;
    if (!on_duel_screen || !net) return;
    const uint64_t ep = engine::DuelEpoch();
    if (ep != g_w.epoch) {
        g_w = DuelWatch{};
        g_w.epoch = ep;
        g_w.started = true;
        g_w.last_progress = now;
        g_w.next_report = 10.0;
        LoadMyDeck();
        const duel::State& st = duel::Current();
        engine::DebugLog("[devnet] duel start role=%d tag=%d team=%d duelist=%d local_seat=%d "
                         "lp=%d/%d seat=%d deck=%s\n", engine::GetNetRole(), engine::IsTagDuel(),
                         engine::TagTeam(), engine::TagDuelist(), engine::LocalSeat(),
                         st.players[0].life, st.players[1].life, g_cfg.seat, g_cfg.deck.c_str());
    }
    // Frame pacing while the duel is on screen.
    const double dt = ImGui::GetIO().DeltaTime;
    ++g_w.frames;
    g_w.time_in_duel += dt;
    if (g_w.frames > 30) {                       // the first frames load art; not a hitch
        if (dt > g_w.max_dt) g_w.max_dt = dt;
        if (dt > 0.100) ++g_w.hitch_100;
        if (dt > 0.250) ++g_w.hitch_250;
    }
    if (g_w.time_in_duel >= g_w.next_report) { g_w.next_report += 30.0; ReportFrames("so far"); }
    // chain=always:<s> — a player who used Always Pause and then left it, which
    // latches a guest into answering its empty chain windows for the duel.
    if (g_cfg.chain_always > 0.0f) {
        const engine::ChainMode want = g_w.time_in_duel < g_cfg.chain_always
                                     ? engine::ChainMode::Always : engine::ChainMode::OnAvail;
        if (engine::GetChainMode() != want) {
            engine::SetChainMode(want);
            engine::DebugLog("[devnet] chain mode -> %s\n",
                             want == engine::ChainMode::Always ? "Always" : "OnAvail");
        }
    }

    // The link.
    const bool up = net::lan::IsMultiHost() ? (net::lan::GuestCount() > 0) : net::lan::DuelLinkUp();
    if (up != g_w.link_up) {
        g_w.link_up = up;
        engine::DebugLog("[devnet] %s link %s (guests=%d)\n", up ? "" : "!!", up ? "up" : "DOWN",
                         net::lan::IsMultiHost() ? net::lan::GuestCount() : -1);
    }

    WatchBoard();
    if (engine::DuelEnd().over || g_w.result_logged) return;

    const std::string sig = Signature();
    if (sig != g_w.sig) { g_w.sig = sig; g_w.last_progress = now; g_w.stall_logged = false; }
    else if (!g_w.stall_logged && now - g_w.last_progress > 45.0) {
        g_w.stall_logged = true;
        engine::DebugLog("[devnet] !! STALL 45s: %s oppIdle=%d oppBattle=%d oppChain=%d inbox=%d\n",
                         sig.c_str(), engine::AwaitingOpponentIdle(), engine::AwaitingOpponentBattle(),
                         engine::AwaitingOpponentChain(), engine::RelayInboxEmpty() ? 0 : 1);
    }

    if (now < g_w.next_act || engine::PaceActive()) return;
    if (Answer()) g_w.next_act = now + g_cfg.pace;
}

} // namespace kaidan::devnet
