// ─────────────────────────────────────────────────────────────────────────────
// duel_engine.cpp — host glue for ygopro-core (OCGAPI).
//
// Guarded by KAIDAN_HAVE_OCGCORE: when the core isn't present (you haven't cloned
// it yet, or CMake didn't find it), this compiles to safe stubs so the rest of
// Kaidan keeps building and running on the existing static board.
// ─────────────────────────────────────────────────────────────────────────────
#include "duel_engine.hpp"
#include "net/repo_sync.hpp"
#include "card_db.hpp"
#include "file_scan.hpp"
#include "strings.hpp"
#include "audio/sfx.hpp"
#include "card.hpp"
#include "duel_state.hpp"
#include "replay.hpp"        // recording / playback hooks only — see replay.hpp

#include <cstdio>
#include <mutex>      // g_log_mtx: the log is written from worker threads too
#include <thread>     // the main-thread check for the Console list
#include <cstdarg>
#include <cstring>
#include <cstddef>
#include <fstream>
#include <unordered_map>
#include <sstream>
#include <deque>
#include <functional>
#include <random>
#include <algorithm>
#include <chrono>
#include <filesystem>

#if defined(KAIDAN_HAVE_OCGCORE)
  #include "ocgapi.h"
  #include "common.h"   // MSG_*, LOCATION_*, POS_* enums from the core
  // Battle-phase message ids. common.h (#define-based) already defines these in
  // every ygopro-core; the #ifndef guards are a no-op when present and only act
  // as a safety net so this translation unit can't fail to compile if a header
  // variant omits one. Values are the canonical ygopro-core constants.
  #ifndef MSG_BATTLE
    #define MSG_BATTLE            111
  #endif
  #ifndef MSG_ATTACK_DISABLED
    #define MSG_ATTACK_DISABLED   112
  #endif
  #ifndef MSG_DAMAGE_STEP_START
    #define MSG_DAMAGE_STEP_START 113
  #endif
  #ifndef MSG_DAMAGE_STEP_END
    #define MSG_DAMAGE_STEP_END   114
  #endif
  #ifndef MSG_TOSS_COIN
    #define MSG_TOSS_COIN         130
  #endif
  #ifndef MSG_TOSS_DICE
    #define MSG_TOSS_DICE         131
  #endif
  #ifndef MSG_ANNOUNCE_RACE
    #define MSG_ANNOUNCE_RACE     140
  #endif
  #ifndef MSG_ANNOUNCE_ATTRIB
    #define MSG_ANNOUNCE_ATTRIB   141
  #endif
  #ifndef MSG_ANNOUNCE_CARD
    #define MSG_ANNOUNCE_CARD     142
  #endif
  #ifndef MSG_ANNOUNCE_NUMBER
    #define MSG_ANNOUNCE_NUMBER   143
  #endif
  #ifndef MSG_SORT_CARD
    #define MSG_SORT_CARD         25
  #endif
  #ifndef MSG_SORT_CHAIN
    #define MSG_SORT_CHAIN        21
  #endif
  #ifndef MSG_EQUIP
    #define MSG_EQUIP             93
  #endif
  #ifndef MSG_ADD_COUNTER
    #define MSG_ADD_COUNTER       101
  #endif
  #ifndef MSG_REMOVE_COUNTER
    #define MSG_REMOVE_COUNTER    102
  #endif
  #ifndef MSG_CHAIN_NEGATED
    #define MSG_CHAIN_NEGATED     75
  #endif
  #ifndef MSG_CHAIN_DISABLED
    #define MSG_CHAIN_DISABLED    76
  #endif
  #ifndef REASON_DESTROY
    #define REASON_DESTROY        0x1
  #endif
  // Set by the core alongside REASON_DESTROY when the destruction came out of the
  // damage step (a monster that lost a battle), as opposed to an effect, a
  // tribute, a cost, or a rule check. The UI needs to tell those apart: only a
  // BATTLE destruction plays the card-crack animation over the vacated zone.
  #ifndef REASON_BATTLE
    #define REASON_BATTLE         0x20
  #endif
  #ifndef HINT_MESSAGE
    #define HINT_MESSAGE          2
  #endif
  // Player-scoped client hints (restrictions the PLAYER is under, not a card).
  // ocgapi_constants.h defines all three; the guards only exist so a header
  // variant that omits them can't fail this translation unit. Values are the
  // canonical ygopro-core constants, and PHINT_* deliberately share numbering
  // with CHINT_DESC_ADD / CHINT_DESC_REMOVE — that's how the core defines them.
  #ifndef MSG_PLAYER_HINT
    #define MSG_PLAYER_HINT       165
  #endif
  #ifndef PHINT_DESC_ADD
    #define PHINT_DESC_ADD        6
  #endif
  #ifndef PHINT_DESC_REMOVE
    #define PHINT_DESC_REMOVE     7
  #endif
  // Query flags for OCG_DuelQueryLocation (live ATK/DEF). #ifndef-guarded so this
  // compiles whether or not ocgapi_constants.h is already in scope.
  #ifndef QUERY_CODE
    #define QUERY_CODE         0x1
  #endif
  #ifndef QUERY_ALIAS
    #define QUERY_ALIAS        0x4
  #endif
  #ifndef QUERY_TYPE
    #define QUERY_TYPE         0x8
  #endif
  #ifndef QUERY_LEVEL
    #define QUERY_LEVEL        0x10
  #endif
  #ifndef QUERY_RANK
    #define QUERY_RANK         0x20
  #endif
  #ifndef QUERY_ATTRIBUTE
    #define QUERY_ATTRIBUTE    0x40
  #endif
  #ifndef QUERY_RACE
    #define QUERY_RACE         0x80
  #endif
  #ifndef QUERY_ATTACK
    #define QUERY_ATTACK       0x100
  #endif
  #ifndef QUERY_DEFENSE
    #define QUERY_DEFENSE      0x200
  #endif
  #ifndef QUERY_BASE_ATTACK
    #define QUERY_BASE_ATTACK  0x400
  #endif
  #ifndef QUERY_BASE_DEFENSE
    #define QUERY_BASE_DEFENSE 0x800
  #endif
  #ifndef QUERY_LINK
    #define QUERY_LINK         0x800000
  #endif
  #ifndef QUERY_LSCALE
    #define QUERY_LSCALE       0x200000
  #endif
  #ifndef QUERY_RSCALE
    #define QUERY_RSCALE       0x400000
  #endif
  #ifndef QUERY_END
    #define QUERY_END          0x80000000
  #endif
  #ifndef QUERY_OWNER
    #define QUERY_OWNER        0x40000
  #endif
  #ifndef QUERY_STATUS
    #define QUERY_STATUS       0x80000
  #endif
  #ifndef STATUS_DISABLED
    #define STATUS_DISABLED    0x1
  #endif
  #ifndef STATUS_FORBIDDEN
    #define STATUS_FORBIDDEN   0x4000000
  #endif
  // Kaidan extension to ygopro-core (see third_party/ygopro-core/card.cpp and
  // ocgapi_constants.h). The core reports, per card, WHY it cannot act — the
  // half of the question a client cannot answer for itself. #ifndef-guarded like
  // everything else here so this still builds against a stock core header, in
  // which case the flag is simply never set and the UI falls back to drawing
  // nothing rather than drawing something wrong.
  #ifndef QUERY_KAIDAN_ACT
    #define QUERY_KAIDAN_ACT   0x4000000
  #endif
  #ifndef KACT_SET_TURN_LOCK
    #define KACT_SET_TURN_LOCK 0x1
  #endif
  #ifndef KACT_CANNOT_ACT
    #define KACT_CANNOT_ACT    0x2
  #endif
  #ifndef KACT_FLIP_OK
    #define KACT_FLIP_OK       0x4
  #endif
  #ifndef KACT_SET_TURN
    #define KACT_SET_TURN      0x8
  #endif
  #ifndef KACT_PRESENT
    #define KACT_PRESENT       0x8000
  #endif
  #ifndef KACT_SAFE_BATTLE
    #define KACT_SAFE_BATTLE    0x10
    #define KACT_SAFE_EFFECT    0x20
    #define KACT_SAFE_BATTLE_IF 0x40
    #define KACT_SAFE_EFFECT_IF 0x80
  #endif
  #ifndef KACT_IMMUNE
    #define KACT_IMMUNE         0x100
    #define KACT_IMMUNE_IF      0x200
    #define KACT_NO_ATTACK      0x400
    #define KACT_NO_EFFECTS     0x800
  #endif
  #ifndef HINT_KAIDAN_SAVED
    #define HINT_KAIDAN_SAVED   75
  #endif
  #ifndef HINT_KAIDAN_FORCED
    #define HINT_KAIDAN_FORCED  76
  #endif
  #ifndef LOCATION_MZONE
    #define LOCATION_MZONE     0x04
  #endif
  #ifndef LOCATION_SZONE
    #define LOCATION_SZONE     0x08
  #endif
  // ── Newly-handled message ids (Tier 1 + Tier 2). #ifndef-guarded like the
  // block above so this compiles against any ygopro-core header variant.
  #ifndef MSG_SWAP
    #define MSG_SWAP              55
  #endif
  #ifndef MSG_FIELD_DISABLED
    #define MSG_FIELD_DISABLED    56
  #endif
  #ifndef MSG_FLIPSUMMONED
    #define MSG_FLIPSUMMONED      65
  #endif
  #ifndef MSG_SELECT_TRIBUTE
    #define MSG_SELECT_TRIBUTE    20
  #endif
  #ifndef MSG_SELECT_COUNTER
    #define MSG_SELECT_COUNTER    22
  #endif
  #ifndef MSG_SELECT_SUM
    #define MSG_SELECT_SUM        23
  #endif
  #ifndef MSG_SELECT_DISFIELD
    #define MSG_SELECT_DISFIELD   24
  #endif
  #ifndef MSG_CARD_SELECTED
    #define MSG_CARD_SELECTED     80
  #endif
  #ifndef MSG_RANDOM_SELECTED
    #define MSG_RANDOM_SELECTED   81
  #endif
  #ifndef MSG_UNEQUIP
    #define MSG_UNEQUIP           95
  #endif
  #ifndef MSG_CARD_TARGET
    #define MSG_CARD_TARGET       96
  #endif
  #ifndef MSG_CANCEL_TARGET
    #define MSG_CANCEL_TARGET     97
  #endif
  #ifndef MSG_PAY_LPCOST
    #define MSG_PAY_LPCOST        100
  #endif
  #ifndef MSG_MISSED_EFFECT
    #define MSG_MISSED_EFFECT     120
  #endif
  #ifndef MSG_REMOVE_CARDS
    #define MSG_REMOVE_CARDS      190
  #endif
  #ifndef HINT_CARD
    #define HINT_CARD            10
  #endif
  #ifndef HINT_SELECTMSG
    #define HINT_SELECTMSG        3
  #endif
  #ifndef MSG_REFRESH_DECK
    #define MSG_REFRESH_DECK      34
  #endif
  #ifndef MSG_SWAP_GRAVE_DECK
    #define MSG_SWAP_GRAVE_DECK   35
  #endif
  #ifndef MSG_SHUFFLE_SET_CARD
    #define MSG_SHUFFLE_SET_CARD  36
  #endif
  #ifndef MSG_REVERSE_DECK
    #define MSG_REVERSE_DECK      37
  #endif
  #ifndef MSG_DECK_TOP
    #define MSG_DECK_TOP          38
  #endif
  #ifndef MSG_SHUFFLE_EXTRA
    #define MSG_SHUFFLE_EXTRA     39
  #endif
  #ifndef MSG_CONFIRM_DECKTOP
    #define MSG_CONFIRM_DECKTOP   30
  #endif
  #ifndef MSG_CONFIRM_CARDS
    #define MSG_CONFIRM_CARDS     31
  #endif
  #ifndef MSG_CONFIRM_EXTRATOP
    #define MSG_CONFIRM_EXTRATOP  42
  #endif
  #ifndef MSG_TAG_SWAP
    #define MSG_TAG_SWAP          161
  #endif
  #ifndef MSG_MATCH_KILL
    #define MSG_MATCH_KILL        170
  #endif
#endif

namespace fs = std::filesystem;

namespace kaidan::engine {

// ── Diagnostic logging ───────────────────────────────────────────────────────
// The app is a WIN32 GUI binary with no console, so stderr is invisible. During
// the bring-up phase we also append to engine_log.txt next to the exe so we can
// actually read what the core is doing. ELOG(...) works like printf.
namespace {
std::FILE* g_log = nullptr;
const char* g_log_path = "engine_log.txt";
// DebugLog is called from worker threads too (the card-list reload, repo sync),
// while the main thread may close and reopen the file (RetargetLog, at the start
// of a LAN duel). Every touch of g_log goes through this lock; without it a
// worker could fputs into a FILE the main thread had just fclose'd.
std::mutex g_log_mtx;
// The in-game Console list is read while the duel screen draws, on the main
// thread, so only the main thread adds to it. Initialised during static
// initialisation, which runs on the main thread.
const std::thread::id g_log_main_thread = std::this_thread::get_id();
// Truncate a given path only the FIRST time this process writes to it; append
// afterwards. Without that, leaving a LAN duel (SetNetRole(0)) and starting
// another one reopens engine_log_host.txt with "w" and destroys the log of the
// duel you were trying to report.
bool g_log_used_main = false, g_log_used_host = false, g_log_used_guest = false;
// Replay catch-up mute (SetLogMuted). Off by default; while it is off every
// logging path below behaves exactly as it did before the flag existed.
bool g_log_muted = false;
bool* LogUsedFlag(const char* path) {
    if (std::strcmp(path, "engine_log_host.txt")  == 0) return &g_log_used_host;
    if (std::strcmp(path, "engine_log_guest.txt") == 0) return &g_log_used_guest;
    return &g_log_used_main;
}
void EnsureLog() {
    if (!g_log) {
        bool* used = LogUsedFlag(g_log_path);
        g_log = std::fopen(g_log_path, *used ? "a" : "w");
        if (g_log) *used = true;
    }
}
// Switch the log to a role-specific file. Called from SetNetRole the moment a
// LAN duel begins, because both clients are usually started from the SAME folder
// and therefore both open "engine_log.txt" with mode "w": their writes interleave
// mid-line (the torn "[net[net]" / "[p[perf]" prefixes seen in LAN logs) and the
// two duels' messages are shuffled together, which makes it impossible to tell
// which client emitted a RETRY. From here on the host writes engine_log_host.txt
// and the guest engine_log_guest.txt, so a LAN report is two separable files.
void RetargetLog(const char* path) {
    std::lock_guard<std::mutex> lk(g_log_mtx);
    if (!path || std::strcmp(path, g_log_path) == 0) return;
    if (g_log) { std::fclose(g_log); g_log = nullptr; }
    g_log_path = path;
    EnsureLog();
}
} // namespace

// Forward decl: ELOG mirrors each formatted line into the in-game Console ring
// buffer (defined just below). Declared before the macro so every ELOG expansion
// downstream can call it.
static void KaidanConsolePush(const char* line);

#define ELOG(...)                                                        \
    do {                                                                 \
        if (g_log_muted) break;                                          \
        char _elog_buf[2048];                                            \
        std::snprintf(_elog_buf, sizeof(_elog_buf), __VA_ARGS__);        \
        {                                                                \
            std::lock_guard<std::mutex> _elog_lk(g_log_mtx);             \
            EnsureLog();                                                 \
            if (g_log) { std::fputs(_elog_buf, g_log); std::fflush(g_log); } \
        }                                                                \
        std::fputs(_elog_buf, stderr);                                   \
        if (std::this_thread::get_id() == g_log_main_thread)             \
            KaidanConsolePush(_elog_buf);                                \
    } while (0)

// ── In-game Console ring buffer ──────────────────────────────────────────────
// A capped mirror of the engine_log stream so the duel screen's Console tab can
// show recent output (and flag errors) live. Single-threaded: the core runs on
// the UI thread, so no locking is needed.
namespace {
std::deque<kaidan::engine::ConsoleLine> g_console;
int          g_console_errors = 0;
const size_t kConsoleMax = 600;

bool ConsoleLineIsError(const char* s) {
    if (!s) return false;
    // [ocgcore] is the core's script channel — Lua errors land here (the kind that
    // silently fizzle an effect). Plus a few generic error markers.
    return std::strstr(s, "[ocgcore]") ||
           std::strstr(s, "error") || std::strstr(s, "Error") || std::strstr(s, "ERROR") ||
           std::strstr(s, "failed") || std::strstr(s, "Failed") ||
           std::strstr(s, "!!")     || std::strstr(s, "overflow");
}
} // namespace

static void KaidanConsolePush(const char* line) {
    if (!line || !*line) return;
    if (!ConsoleLineIsError(line)) return;   // Console shows ERRORS ONLY — skip routine output
    std::string t(line);
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
    if (t.empty()) return;
    g_console.push_back({ std::move(t), true });
    ++g_console_errors;
    while (g_console.size() > kConsoleMax) {
        if (g_console_errors > 0) --g_console_errors;   // every retained line is an error now
        g_console.pop_front();
    }
}


namespace {

// Remembers the options of the most recent StartDuel so RESTART can replay them.
// Kept outside the OCGCORE guard so the stub build still compiles cleanly.
StartOptions g_last_opts;
bool         g_have_opts = false;

// ── Idle-action state (MSG_SELECT_IDLECMD) ───────────────────────────────────
bool                     g_awaiting_idle = false;
std::vector<IdleAction>  g_idle_actions;
// Script-driven zone animations (HINT_ZONE). Declared HERE, beside the other duel
// state, because StartDuel() clears it long before the ZoneFX code further down —
// it was originally declared next to that code and used ~250 lines earlier, which
// simply didn't compile.
std::vector<ZoneFX>      g_zone_fx;
// One column strike, drawn live: a flash, then about a second of fade.
constexpr float          kColumnZapLen = 1.0f;
bool                     g_can_bp = false;
bool                     g_can_ep = false;
bool                     g_can_shuffle = false;   // core offers hand-shuffle this idle
// Which seat (0/1) the current idle prompt actually belongs to. In a Test Duel
// this is always 0 (the opponent auto-plays, so their prompt never reaches
// here). In a REAL duel it can legitimately be 1 — the UI uses this to show
// "waiting for opponent" instead of letting the local player answer for the
// other seat (there's no live relay to a second screen yet).
int                      g_idle_seat = -1;

// ── Battle-command state (MSG_SELECT_BATTLECMD) ──────────────────────────────
// The Battle-Phase analogue of the idle prompt: which monsters can attack, which
// effects can be activated, and whether you may go to Main Phase 2 / End Phase.
bool                       g_awaiting_battle = false;
std::vector<BattleAction>  g_battle_actions;
bool                       g_can_m2    = false;
bool                       g_can_bp_ep = false;   // End Phase legal from battle
// Which seat (0/1) the current Battle-Phase prompt belongs to — same purpose as
// g_idle_seat above.
int                        g_battle_seat = -1;

// ── Attack announcement (MSG_ATTACK) ─────────────────────────────────────────
// The current attack being shown (attacker → target, or direct). g_attack_active
// is true from MSG_ATTACK until the damage step ends; g_attack_id bumps per attack
// so the UI can restart its arrow animation.
bool      g_attack_active = false;
uint32_t  g_attack_id     = 0;
uint32_t  g_attack_stop_id = 0;      // the last attack that was negated
AnimHolds g_holds;
// How far the current attack has progressed through the battle: 0 = just
// declared, 1 = battle step, 2 = damage step. See AttackStage() in the header.
// Advanced by MSG_BATTLE / MSG_DAMAGE_STEP_START, whichever order they arrive
// in, and clamped at 2 so a third battle marker can't run it off the end.
uint8_t   g_atk_stage     = 0;
bool      g_atk_waits     = false;      // see AttackWaits()
uint8_t   g_atk_a_con = 0, g_atk_a_loc = 0; uint32_t g_atk_a_seq = 0;
bool      g_atk_direct = false;
uint8_t   g_atk_t_con = 0, g_atk_t_loc = 0; uint32_t g_atk_t_seq = 0;
// Open between MSG_DAMAGE_STEP_START and MSG_DAMAGE_STEP_END. This is the ONLY
// thing that separates battle damage from effect damage: MSG_DAMAGE carries a
// player and an amount and nothing about where the hit came from, so the source
// has to be read off the core's own battle markers instead.
//
// Kept SEPARATE from g_atk_stage even though the two move together, because
// g_atk_stage only ever advances within an attack (deliberately — see its
// comment) and what's wanted here is a window that genuinely closes.
bool      g_in_damage_step = false;

// ── Life-point change bookkeeping ────────────────────────────────────────────
// Why each player's life total last moved, and a serial that bumps every time it
// does. The duel screen paces its LP count-up off the cue that plays alongside
// the change, and only this layer knows which cue that was — by the time the new
// total reaches the UI it's just a number that got smaller.
//
// LpChange::None covers MSG_LPUPDATE, the core's authoritative absolute set. It
// has no sound of its own and generally just restates a total some earlier
// message already applied, so there's nothing to pace against and the screen
// falls back to its own default.
LpChange  g_lp_change[2]        = { LpChange::None, LpChange::None };
uint32_t  g_lp_change_serial[2] = { 0, 0 };

void NoteLpChange(int player, LpChange why) {
    int p = player & 1;
    g_lp_change[p] = why;
    g_lp_change_serial[p]++;
}
// Set when we auto-answer a SELECT_PLACE/POSITION mid-loop, so Process() knows
// to keep driving the core forward instead of stopping at AWAITING.
bool                     g_handled_response = false;
// ── Action pacing (EdoPro-style) ─────────────────────────────────────────────
// The core resolves whole sequences synchronously, so without pacing the board
// flashes through phases, summons, chain links, moves, draws, etc. instantly.
// Mirroring EdoPro's gframe/duelclient.cpp (which calls WaitFrameSignal(frames)
// after each such message), we hold Process() for a short, per-action time after
// a buffer that contained a "watchable" action. The UI ticks the timer each frame
// and resumes when it expires. Durations below are EdoPro's frame counts / 60.
bool                     g_pace_paused = false;
// The material hold: a summon-material pick has been answered, and the core is
// left waiting a moment so the chosen cards are still seen lit (beam, shine)
// before they leave the field. g_mat_hold_choices is the prompt as it stood,
// with every chosen card flagged, for the screen to draw from meanwhile.
bool                     g_mat_hold = false;
float                    g_pace_timer  = 0.0f;
bool                     g_pace_armed  = false;   // a watchable action wants a pause
float                    g_pace_dur    = 0.0f;    // longest hold requested this buffer

// Hold time (seconds) for a given message type, or 0 if it shouldn't pause.
// Values track EdoPro's WaitFrameSignal(frames) at 60fps (frames / 60).
#if defined(KAIDAN_HAVE_OCGCORE)
static float PaceSeconds(uint8_t type) {
    switch (type) {
        case MSG_NEW_TURN:      return 40.0f / 60.0f;  // ~0.67s
        case MSG_NEW_PHASE:     return 40.0f / 60.0f;
        case MSG_SUMMONING:     return 30.0f / 60.0f;  // ~0.50s — summon announce
        case MSG_SPSUMMONING:   return 30.0f / 60.0f;
        case MSG_FLIPSUMMONING: return 30.0f / 60.0f;
        case MSG_SET:           return 20.0f / 60.0f;  // ~0.33s
        case MSG_CHAINING:      return 30.0f / 60.0f;  // ~0.50s — effect activates
        case MSG_BECOME_TARGET: return 30.0f / 60.0f;  // ~0.50s — targets blink
        case MSG_CHAIN_SOLVING: return 20.0f / 60.0f;  // ~0.33s — effect resolving
        case MSG_CHAIN_SOLVED:  return 20.0f / 60.0f;
        case MSG_MOVE:          return 20.0f / 60.0f;  // ~0.33s — card sent somewhere
        case MSG_POS_CHANGE:    return 12.0f / 60.0f;  // ~0.20s
        case MSG_ATTACK:        return 40.0f / 60.0f;  // ~0.67s
        // The damage step gets a hold of its own so the card-swing animation's
        // STRIKE (which is pinned to this marker — see AttackStage) has room to
        // travel and land before the damage numbers and destruction messages
        // start arriving. In Arrow mode this just holds the arrow a beat longer.
        case MSG_DAMAGE_STEP_START: return 22.0f / 60.0f;  // ~0.37s
        case MSG_DAMAGE:        return 27.0f / 60.0f;  // ~0.45s
        case MSG_RECOVER:       return 27.0f / 60.0f;
        case MSG_DRAW:          return 16.0f / 60.0f;  // ~0.27s — the draw step
        case MSG_TOSS_COIN:     return 153.0f / 60.0f; // 2.55s: it bounces, lands and is shown
        case MSG_TOSS_DICE:     return 108.0f / 60.0f; // 1.8s: they stop rolling and are read
        default:                return 0.0f;
    }
}
#endif // KAIDAN_HAVE_OCGCORE
// ── Destroyed together ───────────────────────────────────────────────────────
// The core tells of the cards one effect destroys one at a time, a buffer each. With a
// hold after every one they would go one by one; taken as a run they go in the same
// frame, as one event. What comes after the run is set aside until the run has been seen.
#if defined(KAIDAN_HAVE_OCGCORE)
// A card sent from a Deck or the Extra Deck to a Graveyard or banished pile, and not as material.
static bool OffTheDeck(uint8_t from, uint8_t to, uint32_t why) {
    return (from == LOCATION_DECK || from == LOCATION_EXTRA) && (to == LOCATION_GRAVE || to == LOCATION_REMOVED) && !(why & REASON_MATERIAL);
}
// Off the field to a hand, or from anywhere in sight into a Deck.
static bool GoesBack(uint8_t from, uint8_t to, uint32_t why) {
    if (to == LOCATION_HAND) return from == LOCATION_MZONE || from == LOCATION_SZONE;
    return (from == LOCATION_MZONE || from == LOCATION_SZONE || from == LOCATION_HAND || from == LOCATION_GRAVE || from == LOCATION_REMOVED) &&
           (to == LOCATION_DECK || (to == LOCATION_EXTRA && (why & 0x9u) == 0));
}
static float HomeTime(int n, bool deck) { return deck ? g_holds.home * 1.25f + 0.07f * (float)std::min(n - 1, 8) : g_holds.home + 0.08f * (float)(n - 1); }
struct NextBuffer { bool full = false; int status = 0; std::vector<uint8_t> bytes; };
NextBuffer               g_set_aside;
int                      g_run_count = 0;                // cards in the run so far, 0 = none under way
std::chrono::steady_clock::time_point g_run_at{};        // when its last one went
int                      g_run_kind = 0;                 // see RunKind
// Nothing worth watching in it but cards that go together, all for the same reason.
static int RunKindOf(const uint8_t* m, uint32_t len, int* cards) {
    int kind = 0, n_cards = 0;
    auto u32 = [](const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; };
    for (uint32_t at = 0; at + 5 <= len; ) {
        const uint32_t n = u32(m + at);
        if (n == 0 || n > len - at - 4) return 0;
        const uint8_t* b = m + at + 4;                       // type, code 4, from: con loc seq4 pos4, to: con loc seq4 pos4, reason 4
        at += 4 + n;
        if (b[0] == MSG_MOVE) {
            if (n < 29) return 0;
            const uint8_t from = b[6], to = b[16];
            const uint32_t why = u32(b + 25);
            int k = 0;
            if ((from == LOCATION_MZONE || from == LOCATION_SZONE) && to != LOCATION_MZONE && to != LOCATION_SZONE && !(to & 0x80) &&
                (why & REASON_DESTROY) && (why & REASON_EFFECT) && !(why & REASON_BATTLE)) k = 1;
            else if (OffTheDeck(from, to, why)) k = 2;
            else if (GoesBack(from, to, why)) k = to == LOCATION_HAND ? 3 : 4;
            else if (from == LOCATION_DECK && to == LOCATION_HAND) k = 5;
            if (!k || (kind && kind != k)) return 0;
            kind = k; ++n_cards;
        } else if (PaceSeconds(b[0]) > 0.0f || (b[0] >= 10 && b[0] <= 26) || (b[0] >= MSG_ANNOUNCE_RACE && b[0] <= MSG_ANNOUNCE_NUMBER)) return 0;
    }
    if (cards) *cards = n_cards;
    return kind;
}
static float FindTime(int n) { return g_holds.find * (1.0f + 0.30f * (float)std::min(n - 1, 5)); }
static float RunHold(int n, int kind) { return kind == 5 ? FindTime(n) : kind == 2 ? MillTime(n) * g_holds.mill : kind > 2 ? HomeTime(n, kind == 4) : n < 2 ? PaceSeconds(MSG_MOVE) : n == 2 ? 0.50f : 0.80f; }
#endif
// Hold the duel at least this long after the messages at hand.
static void HoldFor(float s) {
    if (s <= 0.0f) return;
    g_pace_armed = true;
    g_pace_dur = std::max(g_pace_dur, s);
}
// The hold on an activation while the chain's cards are shown at the side: the card lands
// 0.73s in, and the later links, which land harder, are given longer to settle.
bool                     g_chain_card_pace = false;
static float ChainCardHold(int link) { return link <= 1 ? 0.85f : link == 2 ? 1.05f : link == 3 ? 1.12f : 1.20f; }
// The word RESOLVE: once for a chain, as its last link starts, when it has two or more.
bool                     g_resolve_pace = false;
bool                     g_resolve_called = false;       // this chain has started to resolve
uint32_t                 g_resolve_serial = 0;
int                      g_resolve_links = 0;
static void NoteSolving(int link) {
    if (g_resolve_called) return;
    g_resolve_called = true;
    if (link < 2) return;
    ++g_resolve_serial; g_resolve_links = link;
    if (g_resolve_pace) g_pace_dur = std::max(g_pace_dur, 1.40f);
}
bool                     g_pending_place = false;
int                      g_place_player = 0;
// ── Manual zone placement (MSG_SELECT_PLACE) ─────────────────────────────────
// When YOU place a summoned/set/activated card, we stop and let you click an
// open zone. g_place_flag is the core's bitmask (a CLEARED bit = open zone).
bool                     g_awaiting_place = false;
uint32_t                 g_place_flag = 0;

// ── Yes/No effect prompt (MSG_SELECT_EFFECTYN / MSG_SELECT_YESNO) ─────────────
// "Do you want to activate this effect?" — was auto-declined; now the player
// answers. We remember the prompting card so the UI can name it.
bool                     g_awaiting_effyn = false;
uint32_t                 g_effyn_code = 0;
uint64_t                 g_effyn_desc = 0;

// ── Battle-position prompt (MSG_SELECT_POSITION) ─────────────────────────────
// When an effect (or summon) lets YOU choose the battle position, the core asks
// which of the allowed positions to use. This was auto-answered to face-up
// attack; now the player picks. g_position_mask is the bitmask of allowed
// positions (POS_FACEUP_ATTACK 0x1, POS_FACEDOWN_ATTACK 0x2, POS_FACEUP_DEFENSE
// 0x4, POS_FACEDOWN_DEFENSE 0x8).
bool                     g_awaiting_position = false;
uint32_t                 g_position_code = 0;
uint8_t                  g_position_mask = 0;

// ── Multi-option prompt (MSG_SELECT_OPTION) ──────────────────────────────────
bool                     g_awaiting_option = false;
std::vector<uint64_t>    g_option_descs;   // one desc per option

// ── Announce / declare prompts (MSG_ANNOUNCE_*) ──────────────────────────────
// AnnounceNumber/Level (143): pick one of a list of numbers (response = index).
// AnnounceAttribute (141): pick `count` attributes from a bitmask (response = u32).
// AnnounceRace (140): pick `count` races from a bitmask (response = u64).
// AnnounceCard (142): declare a card by passcode (response = i32 code; core validates).
// On an invalid answer the core replies MSG_RETRY and we re-open the same prompt.
enum class Prompt { None, Number, Attrib, Race, Declare, Sort, CardSel };
Prompt                   g_last_prompt = Prompt::None;
// Snapshot of the active card-selection prompt, kept so a MSG_RETRY (the core's
// "your last pick was invalid, choose again") can re-open the SAME prompt. The
// core does NOT re-emit the SELECT message on retry — it just re-reads the next
// response — so without this cache the player would be stuck after a bad pick
// (only really reachable for SELECT_SUM's free selection).
std::vector<CardChoice>  g_retry_choices;
int                      g_retry_min = 1, g_retry_max = 1, g_retry_mode = 0;
uint32_t                 g_retry_sum_acc = 0;
uint8_t                  g_retry_sum_mode = 0;
std::vector<CardChoice>  g_retry_sum_must;
uint16_t                 g_retry_counter_type = 0;
int                      g_retry_counter_goal = 0;
bool                     g_awaiting_number  = false;
std::vector<uint64_t>    g_number_opts;
bool                     g_awaiting_attrib  = false;
int                      g_attrib_count = 0;        // at least
int                      g_attrib_max = 0;          // at most
uint32_t                 g_attrib_avail = 0;
bool                     g_awaiting_race    = false;
int                      g_race_count = 0;
uint64_t                 g_race_avail = 0;
bool                     g_awaiting_declare = false;
std::vector<uint64_t>    g_declare_ops;             // which names it accepts, as the core sent it
bool                     g_declare_refused = false;
std::vector<Declared>    g_declared;                // announced, not yet shown
std::vector<uint32_t>    g_start_deck[2][2];        // [seat][tag partner]: Main then Extra. Only this player's is ever read back
struct Seen { uint32_t code; uint8_t con; uint8_t to; };   // to: seats that were shown it (bit 0, bit 1)
std::vector<Seen>        g_seen;

// `con` held `code` when the seats in `to` got to see it.
void NoteSeen(uint32_t code, unsigned con, unsigned to = 3u) {
    if (!code) return;
    con &= 1u;
    for (size_t i = g_seen.size(); i-- > 0; )
        if (g_seen[i].code == code && g_seen[i].con == con) {
            to |= g_seen[i].to;
            g_seen.erase(g_seen.begin() + (long)i);
            break;
        }
    g_seen.push_back({ code, (uint8_t)con, (uint8_t)to });
}
void SetStartDeck(int seat, int who, const std::vector<uint32_t>& main, const std::vector<uint32_t>& extra) {
    std::vector<uint32_t>& d = g_start_deck[seat & 1][who & 1];
    d = main;
    d.insert(d.end(), extra.begin(), extra.end());
}

// ── Card-order prompt (MSG_SORT_CARD) ────────────────────────────────────────
// The core asks the player to set the order of a group of cards (e.g. cards put
// back on top of / bottom of the deck). The response is one byte per card giving
// that card's destination rank; sending byte[0] = -1 keeps the current order.
struct SortCardEntry { uint32_t code; uint8_t controller; uint32_t location; uint32_t sequence; };
bool                          g_awaiting_sort = false;
std::vector<SortCardEntry>    g_sort_cards;
bool                          g_sort_chain = false;      // MSG_SORT_CHAIN

// ── Coin / dice toss results (MSG_TOSS_COIN / MSG_TOSS_DICE) ──────────────────
// Display-only: the core emits the results and continues. We record them and the
// UI shows a brief result window; a pace-hold keeps it on screen. g_toss_gen
// bumps on each toss so the UI can detect a fresh result and time its own fade.
bool                     g_toss_is_dice = false;
int                      g_toss_player  = 0;
std::vector<int>         g_toss_values;     // coins 0/1, dice 1-6
int                      g_toss_gen = 0;

// Caption for the current card-selection prompt, set from MSG_HINT/SELECTMSG
// (e.g. "Select the card(s) to discard"). Shown as a banner during SELECT_CARD /
// SELECT_UNSELECT. Cleared when the selection is answered or the duel resets.
std::string              g_select_hint;
uint64_t                 g_select_hint_desc = 0;   // the hint's string id (500, 511, ...)
int                      g_last_select_type = 0;   // type of the last AWAITING prompt
// Count of response-requiring prompts seen so far this duel, low byte only.
// Host and guest parse the SAME message stream in the SAME order (the host relays
// every buffer verbatim), so this counter advances in lockstep on both sides and
// identifies a prompt uniquely — which the message TYPE alone cannot, since two
// consecutive chain windows are both MSG_SELECT_CHAIN and a duplicate answer for
// the first would sail straight into the second. A MSG_RETRY does not re-emit the
// prompt, so it correctly leaves the counter alone and the re-sent answer still
// matches. Reset per duel.
// 16-bit, not 8: the policy below distinguishes a peer that is BEHIND (a stale
// duplicate, discard) from one that is AHEAD (impossible under lockstep, so a
// corrupt tag), and a byte that wraps every 256 prompts cannot tell those apart.
uint16_t                 g_prompt_serial = 0;
int                      g_turn_player = 0;        // whose turn it is (MSG_NEW_TURN)
// The command last fed to a command window. Declared up here (rather than beside
// the other retry-snapshot state further down) because the send helpers that
// write it sit above that block. Read on MSG_RETRY so a rejection can switch OFF
// the exact capability the core refused instead of re-lighting the same illegal
// button — see RestoreIdleFromRetry / RestoreBattleFromRetry.
#if defined(KAIDAN_HAVE_OCGCORE)
static int               g_retry_last_idle_cmd   = -1;
static int32_t           g_retry_last_battle_cmd = -1;
#endif

// ── Chain-window state (MSG_SELECT_CHAIN) ────────────────────────────────────
bool                        g_awaiting_chain = false;
bool                        g_chain_forced   = false;
// "The OTHER seat just did something you are allowed to answer" — a Summon, Flip
// Summon or attack declaration, none of which puts a link on the chain or names
// a target, and all of which Chain: Triggers was previously blind to. That
// blindness is what auto-passed the exact windows a hand trap exists for.
//
// Indexed by the seat that MAY RESPOND (so seat A acting sets slot 1-A), rather
// than being one bool compared against LocalSeat(). Two reasons: in a test duel
// LocalSeat() is hardcoded 0 while the player drives BOTH seats, so a single bool
// inverted its own polarity for every seat-1 window; and the host judges the
// guest's windows as well as its own, so the answer has to be per-seat or one
// window consumes the other's.
//
// Consumed only by a window that actually OFFERED that seat something (ccount>0)
// — the core emits count==0 windows between the action and the real one, and
// clearing on those ate the flag before it could ever be read. Also cleared at
// phase/turn boundaries and at CHAIN_END so it can never strand.
bool                        g_opp_act_for[2] = { false, false };
std::vector<ChainOption>    g_chain_options;
// Which seat (0/1) the current chain window belongs to — same purpose as
// g_idle_seat / g_battle_seat above.
int                         g_chain_seat = -1;

// LAN host only: set when the core emits a prompt for the OTHER seat that this
// client does not answer locally (a remote SELECT_*/ANNOUNCE that arms no local
// flag — e.g. the guest choosing a zone for their summon). It tells Process() the
// core is waiting for the guest's relayed answer so it must NOT re-enter the core
// (doing so corrupts the response buffer → MSG_RETRY storm). Cleared when the
// relayed answer is fed. idle/battle/chain track their own seats and don't need it.
bool                        g_remote_prompt = false;

// EdoPro-style chain auto-response toggle (see duel_engine.hpp ChainMode). Governs
// whether OUR OWN chain windows prompt us or auto-pass. Default: prompt only when a
// card is actually activatable.
ChainMode                   g_chain_mode = ChainMode::OnAvail;

// Momentary chain-off, held down by the right mouse button in the duel screen
// (see duel_engine.hpp). Plain bool, matching g_chain_mode: the core is pumped
// entirely from Process(), which only ever runs on the thread that renders the
// duel, so there is no second reader to synchronise with.
bool                        g_chain_hold = false;
bool                        g_chain_stop_hold = false;   // hold LEFT: stop at every window

// What each REMOTE CLIENT asked for, host side only: [core seat][duelist within
// that seat]. -1 = never announced, which behaves exactly as this did before
// there was such a thing. See the note on SetPeerChainMode in duel_engine.hpp
// for why it is keyed per duelist and why no acknowledgement is needed.
int                         g_peer_chain_mode[2][2] = { { -1, -1 }, { -1, -1 } };

// Guest side: might the host be holding one of OUR empty windows open? Level-set
// from the duel screen each frame (see SetChainRelayAll in the header).
bool                        g_chain_relay_all = false;

// Host side: the serials of the guest's EMPTY chain windows this core passed
// for them, newest last (the last 64 are plenty: an answer is never more than a
// few prompts late). A guest that has used Always Pause keeps answering those
// windows for the rest of the duel (SetChainRelayAll), so its pass for one of
// these arrives after the core has moved on. That is expected and harmless, and
// TakeRelayedResponse logs it quietly instead of as a dropped response.
std::deque<uint16_t>        g_host_passed_empty;

// Whose Deck this client was actually given at duel start.
//
// A 1v1 guest is seeded with BOTH decks — it learns the opponent's from the
// lobby's DECK line — so its board can be read for a deck-out. A TAG guest is
// seeded with its own team only; the other team's deck vector is empty from the
// first frame and stays that way, so "deck.empty()" there means "I was never
// told", not "they ran out". Reading it anyway had a tag guest announce
// "Opponent out of cards - you win the duel" for an Exodia win the host was
// correctly calling a card effect.
//
// Life points need no such flag: MSG_DAMAGE and MSG_LPUPDATE are relayed, so
// g_life is identical everywhere.
bool                        g_deck_known[2] = { true, true };

// How the duel ended, once the CORE ends it. Declared out here with the rest of
// the role-independent state because the UI reads it on both sides and the
// core-less build still has to link.
DuelEndInfo                 g_duel_end;

// What the chain logic should actually obey RIGHT NOW. The hold outranks the
// mode because it is a physical button the player is holding down this instant,
// and it can only ever make us pass MORE, never less — a forced window is
// answered before this is consulted at all, so nothing mandatory can be skipped
// by leaning on the mouse.
ChainMode EffectiveChainMode() {
    if (g_chain_hold) return ChainMode::Ignore;
    // Holding LEFT is the opposite override: stop at every window of ours, empty
    // ones included, exactly as Always Pause does — so the player can take their
    // time to look at piles and the board when they have nothing to chain. It
    // can only make us stop MORE, and the right-hold outranks it.
    if (g_chain_stop_hold) return ChainMode::Always;
    return g_chain_mode;
}
// Purely for the log. Which mode was in force is the first thing worth knowing
// about any "it passed my window for me" report, and guessing it from behaviour
// costs a whole round trip.
const char* ChainModeName(ChainMode m) {
    switch (m) {
        case ChainMode::OnAvail:  return "ON";
        case ChainMode::Ignore:   return "OFF";
        case ChainMode::Always:   return "ALWAYS";
        case ChainMode::Triggers: return "TRIGGERS";
    }
    return "?";   // no default: a new mode should break the switch, not log as ON
}
// ── Active chain links (MSG_CHAINING → MSG_CHAINED → MSG_CHAIN_SOLVED) ────────
// Each entry is a card currently on the chain with its link number, so the UI
// can overlay the chain image + number on that card until the chain resolves.
std::vector<ChainLink>      g_chain_links;
std::vector<ChainLink>      g_forced;           // see ForcedActivations
std::vector<ChainLink>      g_turned_up;        // Spell & Trap Zone cards the resolving link has turned face-up or put there
uint32_t                    g_link_uid = 0;     // the last one given out; never starts over
int                         g_chain_solving = 0;       // the link resolving now, 0 = none
// A card the resolving link turned up, and then the script names it: it has activated that card
// itself. Naming a card without that (a Continuous effect applying, say) is nothing to show.
// A card with a cut-in of its own has been activated or is being Summoned: whether it has one for this.
uint32_t                    g_own_id = 0;
OwnCutin                    g_own;
static bool NoteOwnCutin(const signature_fx::Moment& m) {
    const OwnCutin c = g_holds.own && m.code ? g_holds.own(m) : OwnCutin{};
    if (!c.which) return false;
    ++g_own_id;
    g_own = c;
    HoldFor(c.wait);
    ELOG("[engine]     OWN CUT-IN: code=%u kind=%d from=%02X e%u summon=%08X -> cut-in %d\n", m.code, (int)m.kind, m.from, m.line, m.summon, c.which);
    return true;
}
// Which effect of the card is run. The script ties it to the card just after naming it, or just before.
int64_t                     g_forced_desc = -1;        // said before the card was named; -1 = nothing
static void NoteForcedDesc(uint64_t desc) {
    if (!g_chain_solving) return;
    if (!g_forced.empty() && !g_forced.back().told && g_forced.back().link == g_chain_solving) { g_forced.back().desc = desc; g_forced.back().told = true; }
    else g_forced_desc = (int64_t)desc;
    ELOG("[engine]     FORCED EFFECT: desc=%llu (card %llu, text %llu)\n", (unsigned long long)desc, (unsigned long long)(desc >> 20), (unsigned long long)(desc & 0xFFFFF));
}
static void NoteTurnedUp(uint32_t code, uint8_t con, uint32_t seq) {
    if (!g_chain_solving) return;
    ChainLink c{};
    c.code = code; c.controller = con & 1; c.location = 0x08; c.sequence = seq; c.link = g_chain_solving; c.forced = true;
    g_turned_up.push_back(c);
}
static void NoteForced(uint32_t code) {
    if (!g_chain_solving) return;
    for (size_t k = g_turned_up.size(); k-- > 0; ) {
        if (g_turned_up[k].code != code) continue;
        ChainLink c = g_turned_up[k];
        g_turned_up.erase(g_turned_up.begin() + (long)k);
        const Card* cd = card_db::Find(code);
        c.act_flags = cd && (cd->type_raw & (TYPE_SPELL | TYPE_TRAP)) ? ACT_FLAG_ACTIVATE_EFFECT | ACT_FLAG_HAS_OPERATION | ACT_FLAG_SPELL_TRAP : ACT_FLAG_ACTIVATE_EFFECT;
        c.uid = ++g_link_uid;
        if (g_forced_desc >= 0) { c.desc = (uint64_t)g_forced_desc; c.told = true; g_forced_desc = -1; }
        g_forced.push_back(c);
        sfx::Play(sfx::Id::Activate);
        HoldFor(g_chain_card_pace ? ChainCardHold(2) : 0.5f);
        NoteOwnCutin({ code, signature_fx::Moment::Card, 0x08 });
        ELOG("[engine]     FORCED: code=%u by link %d, con%u 08[seq%u]\n", code, c.link, c.controller, c.sequence);
        return;
    }
}
bool                        g_ritual_picked = false;   // it has had a Ritual Monster picked to Summon
// ── Player restrictions (MSG_PLAYER_HINT) ────────────────────────────────────
// Indexed by CORE seat. Declared out here beside g_chain_links — i.e. OUTSIDE
// the KAIDAN_HAVE_OCGCORE block — for the same reason g_duel_epoch is: the UI
// reads PlayerHints() unconditionally, so it has to link in a build with no
// core, where the list is simply always empty.
std::vector<PlayerHint>     g_player_hints[2];
std::vector<MoveRecord>     g_recent_moves;   // recent MOVEs (for animation sourcing)
static void KeepMove(MoveRecord mr) {
    static uint32_t last = 0;
    mr.uid = ++last;
    if (mr.to_loc == 0x02) {
        const uint8_t from = mr.from_loc;
        if ((from & 0x80) || from == 0x10 || ((from == 0x04 || from == 0x08 || from == 0x20 || from == 0x40) && (mr.from_pos & 0x05u))) mr.seen = 3;
    }
    g_recent_moves.push_back(mr);
    if (g_recent_moves.size() > 64) g_recent_moves.erase(g_recent_moves.begin());
}
// A card in a hand was shown to the seats in `who`.
static void NoteHandShown(uint32_t code, uint8_t con, uint8_t who) {
    for (auto it = g_recent_moves.rbegin(); it != g_recent_moves.rend(); ++it)
        if (it->to_loc == 0x02 && it->to_con == con && it->code == code && !it->shut && (it->seen & who) != who) { it->seen |= who; return; }
}
std::vector<NegatePulse>    g_negate_pulses;  // activations negated this step (UI flash)
std::vector<CardSave>       g_card_saves;     // cards their protection just kept on the field

// ── Card-selection state (MSG_SELECT_CARD) ───────────────────────────────────
bool                        g_awaiting_cardsel = false;
int                         g_cardsel_min = 1;
int                         g_cardsel_max = 1;
std::vector<CardChoice>     g_card_choices;
std::vector<CardChoice>     g_mat_hold_choices;   // see g_mat_hold
int                         g_hold_mode = 0;      // and what was asked, for its window to stay up
bool                        g_hold_unselect = false;
std::string                 g_hold_hint;
std::vector<int>            g_card_selected;   // indices the player has clicked
// SELECT_UNSELECT_CARD (type 26) uses a different, INCREMENTAL response: you send
// one card index at a time and the core re-prompts. This flag tells the send path
// to use that format instead of the batch SELECT_CARD format.
bool                        g_cardsel_unselect = false;
int                         g_cardsel_wanted = 1;   // unselect: the most cards the script says it takes
bool                        g_cardsel_finishable = false;
bool                        g_cardsel_cancelable = false;
// Bumped each time a NEW SELECT_CARD / SELECT_UNSELECT prompt is opened. The UI
// watches this so back-to-back prompts (e.g. a reveal-from-Extra immediately
// followed by a send-from-Deck, both resolved inside one Process() with no idle
// frame between) re-sync the card browser to the new location/candidates instead
// of leaving the first prompt's pile on screen.
int                         g_cardsel_serial = 0;
// Selection MODE. The core has several card-selection prompts that share the same
// "pick card(s) from a candidate list" UI but differ in the completion rule and
// wire response. We route them all through g_card_choices so the existing browser
// / hand-highlight UI works unchanged, and branch only where the rules differ:
//   0 Normal   — SELECT_CARD: send once `count` reaches min.
//   1 Tribute  — SELECT_TRIBUTE: each card is worth CardChoice.weight tributes;
//                send once the summed weight reaches min (card-count capped at max).
//   2 Sum      — SELECT_SUM: pick cards whose weights (+ forced must-cards) hit a
//                target; player right-clicks to confirm, the core validates.
//   3 Counter  — SELECT_COUNTER: each click marks ONE counter on a card for removal
//                (up to that card's cap); send once the removed total hits the goal.
enum { SELMODE_NORMAL = 0, SELMODE_TRIBUTE = 1, SELMODE_SUM = 2, SELMODE_COUNTER = 3 };
int                         g_cardsel_mode = SELMODE_NORMAL;
// SELECT_SUM extras: the target accumulated value, the mode byte (0 = has an upper
// bound, 1 = "at least"), and the forced must-select cards (always part of the
// response set — shown as locked-in, never toggled by the player).
uint32_t                    g_sum_acc  = 0;
uint8_t                     g_sum_mode = 0;
std::vector<CardChoice>     g_sum_must;
// SELECT_COUNTER extras: the counter type + total to remove, and a parallel-to-
// g_card_choices tally of how many counters the player has marked on each choice.
uint16_t                    g_counter_type  = 0;
int                         g_counter_goal  = 0;
std::vector<int>            g_counter_marks;   // one entry per g_card_choices entry
// Monotonic counter bumped on every StartDuel (initial start AND restart). The UI
// reads it (DuelEpoch) to detect a duel change and wipe the battle log before
// diffing, so no entry from the previous duel can survive a fast restart. Defined
// outside the OCGCORE block so DuelEpoch() links in every build configuration.
uint64_t                    g_duel_epoch = 0;

#if defined(KAIDAN_HAVE_OCGCORE)
OCG_Duel g_duel = nullptr;
int g_turn_counter = 0;   // increments on each MSG_NEW_TURN, reset per duel

// ── Summon cut-ins ───────────────────────────────────────────────────────────
// One counter per method that has a full-screen summon cut-in. Bumped when a
// monster is Special Summoned BY THAT METHOD (keyed on the summon method the core
// reports, not the monster's card type — so a GY-revived Fusion/Synchro/etc. plays
// no cut-in). The duel screen watches each counter and plays the matching cut-in.
uint32_t g_ritual_code = 0;
uint32_t g_ritual_id   = 0;
uint32_t g_fusion_code = 0;
uint32_t g_fusion_id   = 0;
uint32_t g_synchro_code = 0;
uint32_t g_synchro_id   = 0;
uint32_t g_link_code = 0;
uint32_t g_link_id   = 0;
uint32_t g_xyz_code = 0;
uint32_t g_xyz_id   = 0;

// ── Summon flash ─────────────────────────────────────────────────────────────
// Bumped each time a monster is Normal/Special Summoned. The duel screen watches
// the counter and plays a particle + bloom glow ON the actual summoned card in
// its zone (location/sequence/controller tell the UI which cell to ignite).
uint32_t g_summon_flash_id  = 0;
uint32_t g_summon_flash_code = 0;
uint8_t  g_summon_flash_con = 0;
uint8_t  g_summon_flash_loc = 0;
uint32_t g_summon_flash_seq = 0;
uint8_t  g_summon_flash_type = 0;   // 0 normal, 1 fusion, 2 synchro, 3 xyz, 4 ritual, 5 link

// ── Pendulum Summon aura ─────────────────────────────────────────────────────
// The beam between the two scales, and the pendulum summon cue, play ONCE per
// Pendulum Summon, as it gets under way. For your own: the moment you confirm
// which monsters to summon — the first placement or position prompt after the
// pick (or the first monster, if nothing asks) — and the placement prompt is
// then held a beat so the aura plays before you place. For anyone else's, or a
// replay: on its first monster. It used to come from the summon cue, once per
// monster and only as each one landed on the field.
//   g_pend_state: 0 idle · 1 your Pendulum Summon chosen, monsters being
//   picked · 2 under way (aura shown) until MSG_SPSUMMONED or the next idle.
static int      g_pend_state    = 0;
static uint32_t g_pend_aura_id  = 0;   // bumped once per summon; never reset (the UI compares it)
static uint8_t  g_pend_aura_con = 0;
static std::chrono::steady_clock::time_point g_pend_hold_until{};
static void FirePendAura(uint8_t con) {
    g_pend_state = 2;
    if (sfx::Suspended()) return;      // behind the curtain, or a replay rebuilt silently
    g_pend_aura_con = (uint8_t)(con & 1);
    ++g_pend_aura_id;
    ELOG("[engine]   PENDULUM aura #%u (con=%u)\n", g_pend_aura_id, (unsigned)(con & 1));
    // The beam's rise (~0.34 s) and a beat for it to read, before you place.
    g_pend_hold_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(950);
    // The Pendulum stinger goes with the aura, once. Only the stinger: each
    // monster still gets the ordinary special summon cue as it lands (see
    // MSG_SPSUMMONING), so with the Master Duel set off nothing plays here.
    if (sfx::MduelEnabled()) sfx::PlaySpecialSummon(sfx::SummonKind::Pendulum);
}
static bool PendHeld() { return std::chrono::steady_clock::now() < g_pend_hold_until; }

// Map the core's SUMMON_TYPE_* (the sumtype that flowed into the summon — e.g.
// Duel.SpecialSummon(g, SUMMON_TYPE_XYZ, ...)) to a bloom colour kind. This is the
// ACTUAL summon method, not the monster's card type, so a Synchro monster revived
// from the GY (a plain Special Summon) correctly gets the normal bloom. The high
// byte of summon.type identifies the method (0x4X......): anything that isn't one
// of the five listed falls through to 0 → the default warm-gold bloom.
static uint8_t SummonKindFromType(uint32_t st) {
    switch (st & 0xFF000000u) {
        case 0x43000000u: return 1;   // SUMMON_TYPE_FUSION
        case 0x46000000u: return 2;   // SUMMON_TYPE_SYNCHRO
        case 0x49000000u: return 3;   // SUMMON_TYPE_XYZ
        case 0x45000000u: return 4;   // SUMMON_TYPE_RITUAL
        case 0x4C000000u: return 5;   // SUMMON_TYPE_LINK
        default:          return 0;   // normal / advance / flip / pendulum / plain special
    }
}

// The same SUMMON_TYPE_* high byte, mapped for AUDIO. Deliberately a SECOND
// mapping rather than a reuse of SummonKindFromType: that one feeds the summon
// bloom colour and has no Pendulum entry ON PURPOSE (a Pendulum Summon gets the
// default warm-gold bloom), whereas the MDuel sound set does ship a pendulum
// stinger. Folding the two together would mean either losing that stinger or
// inventing a sixth bloom colour nobody asked for, so they stay independent.
static sfx::SummonKind SummonSfxKind(uint32_t st) {
    switch (st & 0xFF000000u) {
        case 0x43000000u: return sfx::SummonKind::Fusion;
        case 0x46000000u: return sfx::SummonKind::Synchro;
        case 0x49000000u: return sfx::SummonKind::Xyz;
        case 0x45000000u: return sfx::SummonKind::Ritual;
        case 0x4C000000u: return sfx::SummonKind::Link;
        case 0x4A000000u: return sfx::SummonKind::Pendulum;
        default:          return sfx::SummonKind::Generic;
    }
}

// ── Become-target ────────────────────────────────────────────────────────────
// MSG_BECOME_TARGET reports the cards an effect just targeted. We stash them and
// bump a counter; the duel screen blinks those field cards (EdoPro is_highlighting
// + 3× fade). Cleared/replaced each MSG_BECOME_TARGET.
std::vector<TargetRef> g_target_cards;
uint32_t g_target_id = 0;
int g_life[2] = { 8000, 8000 };   // engine-tracked LP, updated by LP messages

// ── Persistent targeting relationships (MSG_CARD_TARGET / MSG_CANCEL_TARGET) ──
// A card that continuously targets another (e.g. an equip-like "this card targets
// that monster"). We keep the live set of (source → target) board pairs; the duel
// screen draws an arrow between them. CANCEL_TARGET removes a pair.
std::vector<TargetPair> g_card_targets;
// ── Equip relationships (MSG_EQUIP / MSG_UNEQUIP) ────────────────────────────
// Which equip card is attached to which monster. The core has always announced
// these; the client only played a sound for them, so an Equip Spell or a Call of
// the Haunted sat in its zone with nothing tying it to the monster it was holding.
std::vector<TargetPair> g_equips;
std::vector<TargetPair> g_new_equips;    // made since the UI last looked
// Cards that changed zones and stayed on the field take their links along: at[i] is
// from (1) -> to (2). All at once, so that two trading places do not catch each other's.
void MoveLinks(const TargetPair* at, int n) {
    auto go = [&](uint8_t& c, uint8_t& l, uint32_t& s) {
        for (int i = 0; i < n; ++i)
            if (at[i].c1 == c && at[i].l1 == (l & 0x7F) && at[i].s1 == s) { c = at[i].c2; l = at[i].l2; s = at[i].s2; return; }
    };
    for (auto* L : { &g_equips, &g_card_targets })
        for (TargetPair& t : *L) { go(t.c1, t.l1, t.s1); go(t.c2, t.l2, t.s2); }
}
// ── Disabled field zones (MSG_FIELD_DISABLED) ────────────────────────────────
// Bitmask of zones the core has turned off (same bit layout as SELECT_PLACE:
// bits 0-4 your MZONE, 8-12 your SZONE, 16-20 opp MZONE, 24-28 opp SZONE, plus
// pendulum/EMZ bits). The UI greys these zones so you can see they're unusable.
uint32_t g_field_disabled = 0;
// Transient "these cards were just (randomly) selected" flash, reusing the same
// pulse channel as BECOME_TARGET so no new UI is needed.

// ── Card reveals (MSG_CONFIRM_DECKTOP / CONFIRM_EXTRATOP / CONFIRM_CARDS) ─────
// Cards the core briefly shows to the players (e.g. Pot of Duality reveals three
// from the top of the Deck). We stash the codes + a title and bump a serial; the
// duel screen shows a timed reveal strip, mirroring EdoPro's confirm viewer.
std::vector<uint32_t> g_reveal_codes;
uint32_t              g_reveal_id = 0;
std::string           g_reveal_title;
// Which pile the reveal anchors on (so the cards flip up FROM the deck rather than a
// centre-screen strip): controller + base location (0x01 Deck, 0x40 Extra Deck).
uint8_t               g_reveal_con = 0;
uint8_t               g_reveal_loc = 0x01;
// ── Confirm reveal (MSG_CONFIRM_CARDS on field cards) ────────────────────────
// When a face-down card on the field is confirmed / made public, the duel screen
// briefly flips it face-up then sets it back down. We record each such card's
// zone + code (ConfirmReveal is declared in the header) and bump a serial.
std::vector<ConfirmReveal> g_confirm_reveals;
uint32_t                   g_confirm_id = 0;
// ── Deck-top reveal (MSG_DECK_TOP) + reversed deck (MSG_REVERSE_DECK) ─────────
// A publicly-known top-of-Deck card (Convulsion of Nature, etc.); 0 when hidden.
uint32_t g_deck_top_code[2] = { 0, 0 };
bool     g_deck_reversed = false;
// ── Match (best-of-3) ────────────────────────────────────────────────────────
// Set by MSG_MATCH_KILL: the code of a card that wins the whole MATCH (e.g.
// Victory Dragon), not just the current duel. The match orchestrator checks it
// after the duel's MSG_WIN to end the match rather than starting another game.
uint32_t g_match_kill_code = 0;
// ── Flip Summon (MSG_FLIPSUMMONING → MSG_FLIPSUMMONED) ────────────────────────
// The core sends no POS_CHANGE for a Flip Summon, and the confirming FLIPSUMMONED
// carries no location — so we remember the target from FLIPSUMMONING and turn it
// face-up only once FLIPSUMMONED confirms (a negated flip sends no FLIPSUMMONED,
// leaving the card correctly face-down).
bool     g_flip_pending = false;
uint8_t  g_flip_con = 0, g_flip_loc = 0;
uint32_t g_flip_seq = 0;

// The core asks for a card's data by passcode; we pull it from our card_db.
void KaidanCardReader(void* /*payload*/, uint32_t code, OCG_CardData* out) {
    std::memset(out, 0, sizeof(*out));
    out->code = code;
    const Card* c = card_db::Find(code);
    if (!c) return;
    out->alias     = c->alias;   // "treated as" the aliased card for name/code checks
    out->type      = c->type_raw;
    out->level     = (uint32_t)c->level;
    out->attribute = c->attr_raw;
    out->race      = c->race_raw;
    out->attack    = c->atk;
    out->defense   = c->def;
    out->lscale    = (uint32_t)c->scale;
    out->rscale    = (uint32_t)c->rscale;
    out->link_marker = c->link_markers;
    // setcodes: the .cdb packs up to four 16-bit archetype setcodes into one
    // 64-bit value. The core wants a 0-terminated uint16_t array. We unpack into
    // a per-card static buffer. (Card data is read synchronously by the core, so
    // a function-local static reused per call is fine — the core copies what it
    // needs before the next read.) Archetype-based effects (IsSetCard) depend on
    // this; without it, no card belongs to any archetype.
    static thread_local uint16_t setbuf[5];
    int n = 0;
    uint64_t sc = (uint64_t)c->setcode;
    for (int i = 0; i < 4; ++i) {
        uint16_t part = (uint16_t)((sc >> (i * 16)) & 0xFFFF);
        if (part != 0) setbuf[n++] = part;
    }
    setbuf[n] = 0;   // terminator
    out->setcodes = setbuf;
}

// The core releases any data the reader allocated. We allocate nothing.
void KaidanCardReaderDone(void* /*payload*/, OCG_CardData* /*data*/) {}

// ── Lua script location index ────────────────────────────────────────────────
// filename -> full path, for the recursive fallback in KaidanScriptReader. See
// the long note at its use site for why this exists.
std::unordered_map<std::string, fs::path> g_script_index;
bool g_script_index_ready = false;
// Set at each duel start: the map is still usable, but a MISS should trigger one
// rebuild before we conclude a script really is absent. See MarkScriptIndexStale.
bool g_script_index_stale = false;

// Walk the search roots ONCE and record where every .lua lives. Bases are visited
// in the same order the old per-request scan used, and emplace keeps the FIRST
// hit, so a filename that appears in two trees still resolves to the same file it
// always did.
void BuildScriptIndexOnce(bool force = false) {
    if (g_script_index_ready && !force) return;
    if (force) g_script_index.clear();
    g_script_index_ready = true;
    g_script_index_stale = false;
    // std::chrono, not SDL_GetPerformanceCounter: this file deliberately does not
    // include SDL, and the engine layer has no reason to start depending on it for
    // a log line.
    const auto t0 = std::chrono::steady_clock::now();
    std::error_code ec;
    size_t seen = 0;
    // expansions/ and repositories/ at the install root come from the shared
    // walk (file_scan) — the same files, in the same order, as walking them
    // here. A forced rebuild means a script may have appeared since that
    // snapshot, so it asks for a fresh one.
    if (force) file_scan::Invalidate();
    {
        const std::shared_ptr<const file_scan::Tree> tree = file_scan::Get();
        const std::vector<char> dis = file_scan::DisabledFolders(*tree);
        seen += tree->exp.size() + tree->repo.size();
        for (const file_scan::Entry& e : tree->exp)
            if (e.kind == file_scan::Kind::Lua) g_script_index.emplace(e.Name(), fs::path(e.path));
        for (const file_scan::Entry& e : tree->repo)
            if (e.kind == file_scan::Kind::Lua && !file_scan::IsOff(dis, e))
                g_script_index.emplace(e.Name(), fs::path(e.path));
    }
    // Copies further up (only when the game runs from a build folder) are
    // walked as before. On Windows "expansions" and "Expansions" are the SAME
    // folder, and walking it twice doubled the cost of this index for nothing,
    // so each folder is walked once — and never one the shared walk covered.
    std::vector<fs::path> walked;
    for (const char* b : { "expansions", "Expansions", "repositories" })
        if (fs::exists(b, ec)) walked.emplace_back(b);
    for (const char* base : { "../expansions", "../Expansions",
                              "../../Expansions", "../../../Expansions",
                              "../repositories",
                              "../../repositories", "../../../repositories" }) {
        if (!fs::exists(base, ec)) continue;
        bool dup = false;
        for (const fs::path& w : walked) {
            std::error_code eqc;
            if (fs::equivalent(w, base, eqc)) { dup = true; break; }
        }
        if (dup) continue;
        walked.emplace_back(base);
        for (auto& e : fs::recursive_directory_iterator(
                 base, fs::directory_options::skip_permission_denied, ec)) {
            ++seen;
            if (!e.is_regular_file(ec)) continue;
            const fs::path& pth = e.path();
            if (pth.extension() != ".lua") continue;
            if (net::repo_sync::PathInDisabledRepo(pth.string())) continue;   // turned off
            g_script_index.emplace(pth.filename().string(), pth);
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0).count();
    ELOG("[engine] script index: %zu scripts from %zu files in %.1fms\n",
         g_script_index.size(), seen, ms);
}

// Called at the start of every duel. Marks the index as possibly out of date
// WITHOUT throwing it away.
//
// Clearing outright was the first version and it was too blunt: Aimer's tree is
// 49,769 entries and the walk costs ~41 ms, so every duel after the first paid
// that again for a tree that had almost certainly not changed. Now the existing
// map keeps answering, and a rebuild happens only if some lookup actually MISSES
// while stale — which is exactly the case where a script might have been added
// since. A duel where every script resolves never rebuilds at all.
// ── The direct script folders ────────────────────────────────────────────────
// The reader below tries a script in these folders FIRST, in this order, and
// that order is what lets a script dropped into expansions/script override a
// repository's copy. It used to probe all eight for every script — five of
// them do not exist on a normal install (and "Expansions/script" is the same
// folder as "expansions/script" on Windows), so a repository card's script paid
// eight failed probes before reaching the index.
//
// Now the folders that exist, each once, are worked out at the start of each
// duel, and only those are probed. A folder created between duels is picked
// up at the next duel, the same moment the old probes would have found it.
// (A table of each folder's files was tried and measured slower: listing
// expansions/script/official's 13,000 scripts costs more than every probe it
// saves.)
const char* const kScriptRoots[] = {
    // EdoPro layout FIRST (expansions/ + script/, both lowercase, "script"
    // singular); the old Kaidan layout is kept after it as a fallback so an
    // un-migrated install keeps working. Windows is case-insensitive, so the
    // case change alone is a no-op there — "scripts" -> "script" is the real one.
    "expansions/script",
    "expansions/script/official",
    "Expansions/scripts",
    "Expansions/scripts/official",
    "Expansions/script",
    "script", "scripts",
    // Community/friend cards live under repositories/<name>/...
    "repositories",
    // EdoPro's third script folder. Every duel loads proc_unofficial.lua from
    // here, and with the folder missing from this list that one file sent each
    // session's first duel through a full walk of expansions/ and repositories/
    // (~25 ms) to build the index. Last, so every folder above still wins.
    // The one ordering change: a script found BOTH here and in another
    // expansions/script subfolder that is not listed above (pre-errata/,
    // pre-release/, ...) now comes from here, where the index used to take
    // whichever its walk met first. Checked on Aimer's install: the only names
    // shared with unofficial/ are four in official/, which still wins.
    "expansions/script/unofficial",
};
std::vector<fs::path> g_direct_roots;   // the folders above that exist, each once, in order
bool g_direct_built = false;           // cleared at each duel start

void BuildDirectRoots() {
    g_direct_roots.clear();
    g_direct_built = true;
    for (const char* root : kScriptRoots) {
        std::error_code ec;
        if (!fs::is_directory(root, ec)) continue;
        bool dup = false;   // the same folder by another spelling
        for (const fs::path& d : g_direct_roots) {
            std::error_code e2;
            if (fs::equivalent(d, root, e2)) { dup = true; break; }
        }
        if (!dup) g_direct_roots.emplace_back(root);
    }
}

void MarkScriptIndexStale() { g_script_index_stale = true; g_direct_built = false; }

// The core asks for a Lua script by name (e.g. "constant.lua", "c12345678.lua").
// We search several roots, then fall back to a recursive scan. Return 1 if found.
int KaidanScriptReader(void* /*payload*/, OCG_Duel duel, const char* name) {
    // ── Security: what a script name may be ──────────────────────────────────
    // A name reaches here from the core, and through Duel.LoadScript from ANY
    // card script — including a custom card someone else wrote. The core already
    // refuses '/' and '\\'; on Windows a drive prefix ("C:foo.lua") or a ".."
    // would still step outside the script folders, so a name must be a plain
    // file name ending in .lua and nothing else.
    {
        if (!name || !*name) return 0;
        const size_t nlen = std::strlen(name);
        if (nlen > 200 || nlen < 5 || std::strcmp(name + nlen - 4, ".lua") != 0) {
            ELOG("[engine] refused script name: %s\n", name ? name : "");
            return 0;
        }
        for (size_t i = 0; i < nlen; ++i) {
            const unsigned char ch = (unsigned char)name[i];
            if (ch < 32 || ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' ||
                ch == '"' || ch == '<' || ch == '>' || ch == '|') {
                ELOG("[engine] refused script name: %s\n", name);
                return 0;
            }
        }
        if (std::strstr(name, "..")) { ELOG("[engine] refused script name: %s\n", name); return 0; }
    }
    auto try_load = [&](const fs::path& path) -> bool {
        std::error_code ec;
        // One status call answers both "exists" and "is a regular file".
        if (!fs::is_regular_file(fs::status(path, ec))) return false;
        // No real card script is anywhere near this; a bigger file is not one.
        const auto fsz = fs::file_size(path, ec);
        if (ec || fsz > 4u * 1024u * 1024u) {
            ELOG("[engine] refused oversized script: %s\n", path.string().c_str());
            return false;
        }
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        std::stringstream ss; ss << f.rdbuf();
        std::string buf = ss.str();
        if (buf.empty()) return false;
        // Security: scripts are SOURCE only. Precompiled Lua (a file starting
        // with ESC "Lua") skips the compiler's checks, and crafted bytecode can
        // break out of the Lua sandbox entirely — so it is never loaded, from
        // any folder. A real card script is always plain text.
        if ((unsigned char)buf[0] == 0x1B) {
            ELOG("[engine] refused precompiled (bytecode) script: %s\n", path.string().c_str());
            return false;
        }
        OCG_LoadScript(duel, buf.data(), (uint32_t)buf.size(), name);
        ELOG("[engine] loaded script: %s  (from %s)\n",
             name, path.string().c_str());
        return true;
    };

    // The core's scratch card is not a card, and c0.lua is not missing.
    //
    // ygopro-core's duel::duel() ends with `game_field->temp_card = new_card(0)`,
    // and duel::new_card() registers EVERY card with Lua — so a card whose code is
    // 0 makes the core ask for "c0.lua". temp_card is an internal dummy: the field
    // substitutes it whenever it has to answer a hypothetical with no real card
    // (get_useable_count_fromex / get_spsummonable_count_fromex when passed null,
    // and is_player_can_spsummon, which stuffs candidate data into it). Note the
    // core itself guards the CARD DATABASE lookup with `if(code)` but does not
    // guard the script registration the same way.
    //
    // So no distribution ships c0.lua, nothing needs it, and the miss is expected
    // and harmless. Answering here matters because this was the single most
    // expensive request the reader could get: it matched none of the roots below
    // and then walked every search base to the very end to find nothing — twice
    // per process, since duel.cpp creates a temp_card again on field reset.
    if (std::strcmp(name, "c0.lua") == 0) return 0;

    // 1) Direct paths relative to the working dir (next to the exe): the
    //    folders in kScriptRoots that exist, in that order.
    if (!g_direct_built) BuildDirectRoots();
    for (const fs::path& root : g_direct_roots)
        if (try_load(root / name)) return 1;

    // 2) The indexed fallback.
    //
    // This used to be a fresh recursive_directory_iterator walk over all ten
    // bases, PER SCRIPT REQUEST. Measured on Aimer's install that is ~2,000
    // directory entries examined every time — and it is not the rare path it
    // looks like: `expansions/script` is flat, so its ~940 scripts are found by
    // the direct roots above in one exists() call, but every card that lives in a
    // repository is NESTED (repositories/<repo>/script/<set>/cNNN.lua), so it
    // misses all eight direct roots and walks. A script that does not exist at
    // all (the core asks for c0.lua at least once per duel) walks EVERY base to
    // the end and finds nothing.
    //
    // That is what the 140 ms frame at duel start was: twelve scripts loaded in
    // one frame, each paying its own full-tree walk on the render thread.
    //
    // So walk once, keep filename -> path, and answer from the map. Bases are
    // indexed in the SAME order as the old loop and only the first occurrence of
    // a filename is kept, so which file wins for a duplicated name is unchanged.
    //
    // The index is cleared at the start of every duel (see ClearScriptIndex), so
    // a script ADDED between duels is still picked up. Only the path is cached —
    // try_load always re-reads the bytes — so editing a script's contents and
    // starting a new duel picks up the edit exactly as before.
    BuildScriptIndexOnce();
    auto indexed = [&]() -> bool {
        auto it = g_script_index.find(name);
        return it != g_script_index.end() && try_load(it->second);
    };
    if (indexed()) return 1;

    // A miss while the index is stale (a new duel has begun since it was built)
    // is the one case where the tree really might have changed under us — a
    // script added, moved or deleted between duels. Rebuild ONCE and retry;
    // BuildScriptIndexOnce clears the stale flag, so this cannot loop and costs
    // at most one walk per duel, only when something is actually missing.
    if (g_script_index_stale) {
        BuildScriptIndexOnce(/*force=*/true);
        if (indexed()) return 1;
    }

    ELOG("[engine] script not found: %s\n", name);
    return 0;
}

void KaidanLogHandler(void* /*payload*/, const char* msg, int /*type*/) {
    ELOG("[ocgcore] %s\n", msg ? msg : "");
}
#endif // KAIDAN_HAVE_OCGCORE

} // namespace

// A repository was turned on or off: walk the script folders again on the next
// lookup (outside the unnamed namespace so the app can call it).
#if defined(KAIDAN_HAVE_OCGCORE)
// The map is CLEARED, not just marked: an unforced build keeps whatever is
// already in it (emplace keeps the first hit), so a turned-off repository's
// scripts would otherwise still answer lookups — and win over another repo's
// file of the same name.
void ForceScriptIndexRebuild() {
    g_script_index.clear();
    g_script_index_ready = false;
    g_direct_built = false;   // and the direct folders' table, for good measure
}
#else
void ForceScriptIndexRebuild() {}
#endif

#if defined(KAIDAN_HAVE_OCGCORE)
// ── Tag (2v2) seat identity + active-sub-player tracking ─────────────────────
// In a tag duel the core still prompts a TEAM (seat 0/1), but each team has two
// players. This client's identity within the duel is (g_tag_team, g_tag_duelist),
// both 0/1, derived from its lobby roster slot: slot 0->{t0,d0}, 1->{t0,d1},
// 2->{t1,d0}, 3->{t1,d1}. g_is_tag marks tag mode is active.
//
// g_tag_active[team] is which duelist (0/1) currently holds that team's active
// deck — i.e. who should answer that team's prompts. It starts at 0 and flips for
// a team whenever that team tag-swaps. Both host and guests track it (guests via
// the relayed MSG_TAG_SWAP) so their prompt gating stays in sync.
static bool g_is_tag       = false;
static int  g_tag_team     = 0;   // this client's team (0/1)
static int  g_tag_duelist  = 0;   // this client's sub-player within the team (0/1)
static int  g_tag_active[2] = { 0, 0 };

// ── LAN networking: who runs the real core, and which seat is "you" ──────────
// Solo: single-process (Test Duel or offline) — g_duel is the one true core.
// Host: LAN host — g_duel is the real, authoritative core; its messages are
//       relayed out to the guest, and the guest's responses are relayed in.
// Guest: LAN guest — g_duel stays null; the board is built ENTIRELY from
//       messages relayed by the host, fed through the exact same per-message
//       parsing this file already has. Local UI input for the guest's own seat
//       is serialized and sent to the host instead of calling the OCG API.
enum class NetRole { Solo, Host, Guest };
static NetRole g_net_role = NetRole::Solo;
static int g_host_seat = 0;       // which core seat the host holds, see SetHostSeat
void SetNetRole(int role) {
    g_net_role = (NetRole)role;
    // ── Leaving a networked duel ends TAG mode ──────────────────────────────
    //
    // g_is_tag was set true by SetTagSeat and never once set back, for the life
    // of the process. Tag only exists inside a networked duel, so role 0 — which
    // LeaveDuelNow sets on every way out of one — is exactly when it stops being
    // true, and it is the one place that cannot interfere with a start: the host
    // configures its tag seat BEFORE StartDuel and the guest AFTER
    // StartGuestDuel, so no per-duel reset could serve both.
    //
    // Left standing it was not cosmetic. PromptIsLocal takes its tag branch on
    // this flag, so a 1v1 duel played after a Double one compared the stale
    // g_tag_duelist against a stale g_tag_active — and for a player who had been
    // slot 1 or 3, that is false for EVERY prompt: the client answers nothing and
    // the duel hangs on its first window.
    if (role == 0) {
        g_is_tag      = false;
        g_tag_team    = 0;
        g_tag_duelist = 0;
        g_tag_active[0] = g_tag_active[1] = 0;
        // Nor does the seat outlast it: whoever had gone second online would sit
        // second in their next Test Hand, watching the other side draw and play.
        g_host_seat = 0;
    }
    // Split the log per role BEFORE the first line is written below, so the whole
    // LAN duel lands in its own file (see RetargetLog).
    if (role == 1)      RetargetLog("engine_log_host.txt");
    else if (role == 2) RetargetLog("engine_log_guest.txt");
    else                RetargetLog("engine_log.txt");
    // BUILD MARKER + seat report. If this line is ABSENT from a fresh engine_log
    // the running binary predates the LAN seat-gating fix (the changed
    // duel_engine.cpp did not get merged). role: 0=Solo 1=Host 2=Guest.
    ELOG("[net] SetNetRole role=%d LocalSeat=%d [build:kaidan-lan-r91]\n",
         role, LocalSeat());
}
// REPLAY HOOK. A replay is played through the guest path, so g_net_role is Guest
// while one runs — but there is no network behind it, and every screen asks this
// to decide whether to pump a socket, send a line or score a result. Reporting
// Solo is the truth they need. Inside this file g_net_role is read directly, so
// the parse path is unaffected. False whenever no replay is playing.
static bool g_spectator = false;   // see SetSpectator
int  GetNetRole() { return replay::Playing() ? 0 : (int)g_net_role; }
void SetSpectator(bool on) { g_spectator = on; }
bool IsSpectator() { return g_spectator; }
// Which seat (0/1) is answered by THIS client's local UI. The host is always
// seat 0 (matches every existing "you" assumption in the board renderer); the
// guest is always seat 1 — its own board is NOT flipped to the bottom yet (a
// known follow-up), but its OWN prompts are correctly the ones it can answer.

// Which core seat the host holds; the guest holds the other one. Set from the
// lobby's rock-paper-scissors result before StartDuel — see duel_engine.hpp.
void SetHostSeat(int seat) {
    g_host_seat = seat & 1;
    ELOG("[net] SetHostSeat %d (core seat 0 takes turn 1)\n", g_host_seat);
}
int HostSeat() { return g_host_seat; }

int LocalSeat() {
    // In a tag duel this client's "seat" is its TEAM (0/1) — that's the field it
    // owns and renders at the bottom. Without this, every guest fell back to seat 1
    // and all of them rendered as (and acted as) the same single opponent.
    // SetTagSeat is given the CORE team, so the going-first decision is already
    // baked in here and nothing below needs to know about it.
    if (g_is_tag) return g_tag_team;
    return (g_net_role == NetRole::Guest) ? (1 - g_host_seat) : g_host_seat;
}

void SetTagSeat(int team, int duelist) {
    g_is_tag = true;
    g_tag_team = team & 1;
    g_tag_duelist = duelist & 1;
    g_tag_active[0] = g_tag_active[1] = 0;
    ELOG("[net] SetTagSeat team=%d duelist=%d\n", g_tag_team, g_tag_duelist);
}
bool IsTagDuel() { return g_is_tag; }
int  TagTeam()    { return g_tag_team; }
int  TagDuelist() { return g_tag_duelist; }
int  TagActive(int team) { return g_tag_active[team & 1]; }
// Called by the host's MSG_TAG_SWAP handler: that team's active duelist flips.
void TagSwapActive(int team) {
    g_tag_active[team & 1] ^= 1;
    ELOG("[net] TagSwapActive team=%d -> duelist %d\n", team & 1, g_tag_active[team & 1]);
}

// ── Prompt ownership (seat routing) ──────────────────────────────────────────
// Every SELECT_*/ANNOUNCE_*/SORT message names the seat (0/1) it is addressed to.
// These helpers decide, for THIS client, what to do with such a prompt — the one
// thing that makes a networked duel behave: each machine must answer ONLY its own
// seat and stay completely silent on the other seat's prompts.
//
//   PromptIsLocal(p) — the prompt is ours to drive with the local UI.
//       * Test Duel : only seat 0 is human, so only p==0 is local.
//       * Real (LAN): each client owns exactly its own seat (LocalSeat() — 0 for
//                     the Host, 1 for the Guest).
//   PromptIsAuto(p)  — auto-resolve on a driverless seat's behalf. TRUE only for
//       the dummy opponent in a Test Duel; a real duel has a human on both sides
//       and must NEVER auto-answer the other seat (that seat's own client sends
//       the response, which the relay carries back to the host's core).
//   PromptIsMine(p)  — this client is responsible for answering at all (our own
//       seat, or the test dummy we auto-pilot). When FALSE the prompt belongs to
//       the REMOTE player in a real duel: do NOT arm the UI and do NOT send a
//       response — just wait for their answer to arrive over the relay.
static inline bool PromptIsLocal(unsigned p) {
    // A spectator answers nothing: every prompt takes the remote player's path.
    if (g_spectator) return false;
    // REPLAY HOOK. Nobody answers anything in a replay: the recorded stream
    // already holds every outcome. With no prompt local, each one takes the path
    // a guest takes for the OTHER seat's prompt — nothing armed, nothing sent.
    if (replay::Playing()) return false;
    if (duel::Current().active_test) return (p == 0u);
    if (g_is_tag) {
        // Tag: a prompt for team p is mine only if I'm on team p AND I'm that
        // team's currently active sub-player. My partner (same team, other duelist)
        // and the whole other team stay silent and wait for the relay.
        return ((int)p == g_tag_team) && (g_tag_duelist == g_tag_active[p & 1]);
    }
    return ((int)p == LocalSeat());
}
static inline bool PromptIsAuto(unsigned p) {
    return duel::Current().active_test && (p != 0u);
}
static inline bool PromptIsMine(unsigned p) {
    return PromptIsLocal(p) || PromptIsAuto(p);
}

// Messages relayed from the host, queued for the guest to feed through the
// normal per-message parsing (see the Process() loop below). Each entry is one
// raw OCG message buffer (the same bytes OCG_DuelGetMessage would have handed
// back on the host).
static std::deque<std::vector<uint8_t>> g_net_inbox;
static void PushRelayedMessage(const uint8_t* data, size_t len) {
    g_net_inbox.emplace_back(data, data + len);
    // REPLAY HOOK (guest / spectator): record the buffer as it ARRIVES, not when
    // Process() gets to it after pacing. Field-state lines are recorded on
    // arrival too, and the replay player applies each one once every buffer
    // before it in the file has been parsed — so both must be in arrival order,
    // the order the host produced them in.
    if (g_net_role == NetRole::Guest) {
        if (len >= 2)
            replay::RecordBuffer(data + 2, (uint32_t)(len - 2),
                                 (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8)));
        else if (len)
            replay::RecordBuffer(data, (uint32_t)len, 0);
    }
}
// Responses relayed from the guest, queued for the host to feed to the real
// core via OCG_DuelSetResponse. Each entry is one raw response buffer (the same
// bytes the local UI would otherwise have handed straight to the API).
static std::deque<std::vector<uint8_t>> g_net_response_inbox;
static void PushRelayedResponse(const uint8_t* data, size_t len) {
    g_net_response_inbox.emplace_back(data, data + len);
}
// Defined further down, next to the parser — and inside the file's UNNAMED
// namespace, which this declaration must re-open. Declaring it at kaidan::engine
// scope instead silently makes a DIFFERENT function: unresolved at every call
// above the definition, and an ambiguous overload at every call below it.
namespace { const char* MsgName(uint8_t t); }

// Every relayed response carries a 5-byte header: 'K','R',<type>,<serial:16le>,
// naming the SELECT_*/ANNOUNCE_* message the sender was answering and which
// occurrence of it. The host checks both against the prompt its own core is
// actually sitting on and DROPS a mismatch instead of feeding it.
//
// This is not belt-and-braces. Responses are bare integers with no self-describing
// shape, so a relayed answer that arrives one prompt out of step is not rejected
// by the core — it is EXECUTED as whatever it happens to mean at the prompt it
// lands on. A 4-byte 0 sent as "No" to an effect prompt is a perfectly legal idle
// command 0 = NORMAL SUMMON; a chain pass (-1) lands as command 0xFFFF and only
// then draws a MSG_RETRY. That is the difference between "the duel errored" and
// "I clicked Set and it Normal Summoned my monster instead".
static const uint8_t kRespTag0 = 'K';
static const uint8_t kRespTag1 = 'R';
static const uint8_t kRespTagBot = 'B';   // the same tag, from a WindBot seat
static const size_t  kRespTagLen = 5;   // 'K','R', type, serial-lo, serial-hi

// Pop the relayed response that actually answers the prompt this core is on.
//
// Policy — deliberately strict, because the failure it prevents is silent:
//   • exact (type, serial)        → feed it. The only healthy outcome.
//   • same type, serial BEHIND    → a stale duplicate for a window already
//                                   answered. Discard. This is the case a
//                                   type-only check would wave through, and two
//                                   consecutive chain windows are both
//                                   MSG_SELECT_CHAIN, so type alone protects
//                                   nothing exactly where desync is likeliest.
//   • serial AHEAD, or a different type → impossible under lockstep (the host
//                                   emits every prompt before the guest can see
//                                   it), so the tag is corrupt or the streams
//                                   have diverged. Discard and say so loudly.
//   • untagged                    → a peer built from older source. Fed
//                                   unchecked, with a warning.
//
// Returning false means "nothing here answers this prompt", and the caller waits.
// A genuine divergence therefore STALLS with both prompts named in the log, on
// both clients, instead of executing a wrong move — which is the whole point:
// responses are bare integers, so an answer that lands one prompt out of step
// isn't rejected, it's obeyed. A 4-byte 0 meant as "No" is a legal idle command
// 0 = NORMAL SUMMON.
static bool TakeRelayedResponse(std::vector<uint8_t>& out) {
    // 'K','R' from a human guest; 'K','B' from the bot bridge (net/bot_bridge.cpp).
    // Checked identically — only the log line for a late one differs, below.
    auto tagged = [](const std::vector<uint8_t>& r) {
        return r.size() >= kRespTagLen && r[0] == kRespTag0 &&
               (r[1] == kRespTag1 || r[1] == kRespTagBot);
    };
    auto serial_of = [](const std::vector<uint8_t>& r) -> uint16_t {
        return (uint16_t)((uint16_t)r[3] | ((uint16_t)r[4] << 8));
    };
    auto describe_drop = [&](const std::vector<uint8_t>& d, const char* why) {
        // A bot answers every window it is shown, including the empty chain
        // windows the host has already passed for it; those answers land here
        // late as a matter of course. Routine, so logged without the "!!" that
        // puts a line in the in-game Console.
        if (tagged(d) && d[1] == kRespTagBot)
            ELOG("[net] late bot answer for MSG_%s #%u set aside (%s); the host moved on\n",
                 MsgName(d[2]), (unsigned)serial_of(d), why);
        else if (tagged(d) && d[2] == MSG_SELECT_CHAIN &&
                 std::find(g_host_passed_empty.begin(), g_host_passed_empty.end(),
                           serial_of(d)) != g_host_passed_empty.end())
            // The guest's own pass for an empty chain window this host already
            // passed for them (see g_host_passed_empty). Routine, so no "!!".
            ELOG("[net] guest's pass for empty chain window #%u arrived after the host "
                 "passed it; set aside\n", (unsigned)serial_of(d));
        else if (tagged(d))
            ELOG("[net] !! DROPPED relayed response (%s): answers MSG_%s(%d) #%u, this "
                 "core is on MSG_%s(%d) #%u\n",
                 why, MsgName(d[2]), (int)d[2], (unsigned)serial_of(d),
                 MsgName((uint8_t)g_last_select_type), g_last_select_type,
                 (unsigned)g_prompt_serial);
        else
            ELOG("[net] !! DROPPED untagged relayed response (%s, %u bytes)\n",
                 why, (unsigned)d.size());
    };
    // Scan for the one entry we can legitimately use. Everything BEFORE it is by
    // definition older and gets discarded with it; entries after it are left for a
    // later prompt (they cannot be ahead of the core in a healthy stream, but
    // erasing them here would be guessing).
    size_t take = (size_t)-1;
    const char* how = "";
    for (size_t i = 0; i < g_net_response_inbox.size(); ++i) {
        const std::vector<uint8_t>& r = g_net_response_inbox[i];
        if (!tagged(r)) { take = i; how = "untagged"; break; }
        if ((int)r[2] == g_last_select_type && serial_of(r) == g_prompt_serial) {
            take = i; how = "exact"; break;
        }
    }
    if (take == (size_t)-1) {
        // Nothing usable. Discard every entry that is provably behind the core —
        // those windows are gone and can never be answered again — and keep the
        // rest rather than clearing blind.
        std::deque<std::vector<uint8_t>> keep;
        for (auto& r : g_net_response_inbox) {
            bool stale = tagged(r) &&
                         (serial_of(r) < g_prompt_serial ||
                          ((int)r[2] != g_last_select_type &&
                           serial_of(r) <= g_prompt_serial));
            if (stale) describe_drop(r, "stale");
            else       keep.push_back(std::move(r));
        }
        g_net_response_inbox.swap(keep);
        return false;
    }
    const std::vector<uint8_t>& r = g_net_response_inbox[take];
    if (tagged(r)) {
        ELOG("[net] feeding relayed response for MSG_%s #%u (%u bytes, %s)\n",
             MsgName(r[2]), (unsigned)serial_of(r),
             (unsigned)(r.size() - kRespTagLen), how);
        out.assign(r.begin() + (std::ptrdiff_t)kRespTagLen, r.end());
    } else {
        ELOG("[net] !! relayed response carries NO prompt tag (%u bytes) — peer is an "
             "older build; feeding it unchecked\n", (unsigned)r.size());
        out.assign(r.begin(), r.end());
    }
    for (size_t k = 0; k < take; ++k) describe_drop(g_net_response_inbox[k], "superseded");
    g_net_response_inbox.erase(
        g_net_response_inbox.begin(),
        g_net_response_inbox.begin() + (std::ptrdiff_t)(take + 1));
    return true;
}
// Set by the host/guest glue (screen_lan.cpp) to actually move bytes over the
// wire — kept as callbacks so duel_engine.cpp doesn't need to depend on
// net/lan.hpp directly. Both take a hex-encoded string (text-safe over the
// existing line-framed LAN transport).
static std::function<void(const std::string&)> g_net_send_message;
static std::function<void(const std::string&)> g_net_send_response;
// Host->guest field-state sync. RefreshFieldStats() reads live ATK/DEF/etc from
// the host's core via queries — but the guest has no core, so it can't run those
// queries and never saw stat changes (boosts, position, negation). The host now
// relays each raw query buffer through this channel; the guest applies it with
// the same parser. Only the host sets this (broadcasts "Q ..."); the guest feeds
// received "Q" lines to ApplyFieldStateLine().
static std::function<void(const std::string&)> g_net_send_state;
void SetNetSendCallbacks(std::function<void(const std::string&)> send_message,
                         std::function<void(const std::string&)> send_response) {
    g_net_send_message  = std::move(send_message);
    g_net_send_response = std::move(send_response);
}
void SetNetStateCallback(std::function<void(const std::string&)> send_state) {
    g_net_send_state = std::move(send_state);
}
static std::string HexEncode(const uint8_t* data, size_t len) {
    static const char* hex = "0123456789ABCDEF";
    std::string out; out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(hex[(data[i] >> 4) & 0xF]);
        out.push_back(hex[data[i] & 0xF]);
    }
    return out;
}
static std::vector<uint8_t> HexDecode(const std::string& s) {
    std::vector<uint8_t> out; out.reserve(s.size() / 2);
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    for (size_t i = 0; i + 1 < s.size(); i += 2) {
        int hi = nib(s[i]), lo = nib(s[i+1]);
        if (hi < 0 || lo < 0) break;
        out.push_back((uint8_t)((hi << 4) | lo));
    }
    return out;
}
// Called every frame by the guest (from ScreenDuel) with any newly-arrived
// "M <hex>"/"R <hex>" lines already stripped of their tag — feeds the decoded
// bytes into the inbox for Process() to consume on its next pass. Called with
// is_response=true for the HOST consuming a guest response instead.
void FeedRelayedLine(const std::string& hex, bool is_response) {
    std::vector<uint8_t> bytes = HexDecode(hex);
    if (bytes.empty()) return;
    if (is_response) PushRelayedResponse(bytes.data(), bytes.size());
    else             PushRelayedMessage(bytes.data(), bytes.size());
}

// Every response call site in this file goes through here instead of calling
// OCG_DuelSetResponse directly. On Solo/Host it's the same real call as always
// (g_duel is the authoritative core there). On Guest, g_duel is null — there is
// no local core to answer — so the response bytes are hex-encoded and relayed
// to the host instead, who feeds them to ITS real core via the inbox below.
// This one indirection is what lets all ~40 existing response call sites work
// unmodified for a networked guest.
//  Saved boards 
// Everything the core is told in a Test Duel is kept, with what it had asked, so that the
// same duel can be played to it again (see boards.hpp).
static bool                 g_board_log = false;     // this duel is being kept
static boards::Board        g_board;                 // it, so far
static std::vector<uint8_t> g_ask;                   // the last thing the core asked
static boards::Step         g_parked;                // "Summon to the field", waiting for its command to go
static struct { const boards::Board* from = nullptr; size_t next = 0; bool on = false; } g_again;    // one being played again
static int FindCoreSeqByCode(uint8_t con, uint16_t location, uint32_t code);

static void ParkSummon(uint8_t con, uint16_t loc, uint16_t seq, uint8_t pos, uint32_t zone, uint32_t code) {
    OCG_KaidanSetDebugSummon(g_duel, con, loc, seq, pos, zone);
    g_parked = boards::Step{};
    g_parked.summon = true; g_parked.con = con; g_parked.loc = loc; g_parked.seq = seq; g_parked.pos = pos; g_parked.zone = zone; g_parked.code = code;
}
static uint32_t Le32(const std::vector<uint8_t>& v, size_t at) {
    return at + 4 <= v.size() ? (uint32_t)v[at] | (uint32_t)v[at + 1] << 8 | (uint32_t)v[at + 2] << 16 | (uint32_t)v[at + 3] << 24 : 0u;
}
// Where the entries of a question's list start, how many there are and how long each is. For
// a phase's commands `list` is the command. Each entry starts with the card: code, side, place, number.
static bool AskRows(const std::vector<uint8_t>& q, int list, size_t& at, uint32_t& n, size_t& size) {
    static const size_t idle[6] = { 10, 10, 7, 10, 10, 19 }, battle[2] = { 19, 8 };
    if (q.empty()) return false;
    if (q[0] == MSG_SELECT_IDLECMD || q[0] == MSG_SELECT_BATTLECMD) {
        const bool main = q[0] == MSG_SELECT_IDLECMD;
        if (list < 0 || list >= (main ? 6 : 2)) return false;
        at = 2;
        for (int k = 0; ; ++k) {
            n = Le32(q, at); at += 4; size = main ? idle[k] : battle[k];
            if (at + (size_t)n * size > q.size()) return false;
            if (k == list) return true;
            at += n * size;
        }
    }
    const size_t head = q[0] == MSG_SELECT_CHAIN ? 12 : q[0] == MSG_SELECT_CARD ? 11 : 0;
    if (!head || q.size() < head + 4) return false;
    n = Le32(q, head); at = head + 4;
    size = n ? (q.size() - at) / n : 0;
    return n == 0 || size >= 10;
}
// The entry of `now` that is the one numbered `ix` in `was`: the same card in the same place
// with the same effect, or the nearest to it. -1 = that card is not in it.
static int AskMatch(const std::vector<uint8_t>& was, const std::vector<uint8_t>& now, int list, uint32_t ix, const std::vector<uint32_t>& taken = {}) {
    size_t a0, as, b0, bs; uint32_t an, bn;
    if (!AskRows(was, list, a0, an, as) || !AskRows(now, list, b0, bn, bs) || ix >= an || as != bs) return -1;
    const uint8_t* a = was.data() + a0 + ix * as;
    const size_t desc = was[0] == MSG_SELECT_CHAIN ? 14 : as == 19 ? 10 : 0;
    int best = -1, score = -1;
    for (uint32_t k = 0; k < bn; ++k) {
        const uint8_t* b = now.data() + b0 + k * bs;
        if (std::memcmp(a, b, 4) != 0 || std::find(taken.begin(), taken.end(), k) != taken.end()) continue;
        int s = 0;
        if (std::memcmp(a + 4, b + 4, 2) == 0) s += 8;
        if (desc && as >= desc + 8 && std::memcmp(a + desc, b + desc, 8) == 0) s += 4;
        if (as >= 10 ? std::memcmp(a + 6, b + 6, 4) == 0 : a[6] == b[6]) s += 2;
        if (k == ix) s += 1;
        if (s > score) { score = s; best = (int)k; }
    }
    return best;
}
static std::vector<uint8_t> AnswerInt(int32_t v) { const uint8_t* p = (const uint8_t*)&v; return std::vector<uint8_t>(p, p + 4); }
// That step's answer to what is being asked now. The same question gets the same answer; one
// that has changed since (the card's script was edited) gets the same card.
static bool StepAnswer(const boards::Step& s, std::vector<uint8_t>& out) {
    if (s.ask.empty() || g_ask.empty() || s.ask[0] != g_ask[0]) return false;
    out = s.ans;
    if (s.ask == g_ask) return true;
    if (s.ask.size() < 2 || g_ask.size() < 2 || s.ask[1] != g_ask[1]) return false;      // the other player is asked
    const int32_t v = (int32_t)Le32(s.ans, 0);
    switch (s.ask[0]) {
        case MSG_SELECT_IDLECMD: case MSG_SELECT_BATTLECMD: {
            const int cmd = v & 0xFFFF;
            if (cmd >= (s.ask[0] == MSG_SELECT_IDLECMD ? 6 : 2)) return true;            // a phase, a draw, a shuffle
            const int k = AskMatch(s.ask, g_ask, cmd, (uint32_t)v >> 16);
            if (k < 0) return false;
            out = AnswerInt(k << 16 | cmd);
            return true;
        }
        case MSG_SELECT_CHAIN: {
            if (v < 0) return g_ask.size() > 3 && !g_ask[3];
            const int k = AskMatch(s.ask, g_ask, 0, (uint32_t)v);
            if (k < 0) return false;
            out = AnswerInt(k);
            return true;
        }
        case MSG_SELECT_CARD: {
            if (v != 0 || s.ans.size() < 8) return true;
            const uint32_t n = Le32(s.ans, 4);
            if (s.ans.size() != 8 + (size_t)n * 4) return false;
            std::vector<uint32_t> got;
            for (uint32_t i = 0; i < n; ++i) {
                const int k = AskMatch(s.ask, g_ask, 0, Le32(s.ans, 8 + i * 4), got);
                if (k < 0) return false;
                got.push_back((uint32_t)k);
                std::memcpy(out.data() + 8 + i * 4, &got.back(), 4);
            }
            return true;
        }
        case MSG_SELECT_OPTION: {
            for (int k = 0; 3 + (size_t)k * 8 + 8 <= g_ask.size(); ++k)
                if (v >= 0 && 3 + (size_t)v * 8 + 8 <= s.ask.size() && std::memcmp(&s.ask[3 + (size_t)v * 8], &g_ask[3 + (size_t)k * 8], 8) == 0) { out = AnswerInt(k); return true; }
            return s.ask.size() == g_ask.size();
        }
        default: return s.ask.size() == g_ask.size();
    }
}
static bool NextAnswer(std::vector<uint8_t>& out) {
    while (g_again.next < g_again.from->steps.size()) {
        const boards::Step& s = g_again.from->steps[g_again.next];
        if (StepAnswer(s, out)) {
            ++g_again.next;
            if (s.summon) {
                const int at = s.ask == g_ask ? -1 : FindCoreSeqByCode(s.con, s.loc, s.code);
                ParkSummon(s.con, s.loc, at >= 0 ? (uint16_t)at : s.seq, s.pos, s.zone, s.code);
            }
            return true;
        }
        // A chance to respond that only one of the two has is passed over.
        if (s.ask[0] == MSG_SELECT_CHAIN && (int32_t)Le32(s.ans, 0) < 0) { ++g_again.next; continue; }
        if (g_ask.size() > 3 && g_ask[0] == MSG_SELECT_CHAIN && !g_ask[3]) { out = AnswerInt(-1); return true; }
        return false;
    }
    return false;
}

static void EngineSetResponse(const void* buffer, uint32_t length) {
    std::vector<uint8_t> again;
    if (g_again.on && g_net_role == NetRole::Solo) {
        // Whatever this client would answer by itself, the board's own answer goes.
        if (NextAnswer(again)) { buffer = again.data(); length = (uint32_t)again.size(); }
        else                   g_again.on = false;
    }
    if (!buffer) return;
    if (g_net_role == NetRole::Guest) {
        if (g_net_send_response) {
            std::vector<uint8_t> tagged;
            tagged.reserve(length + kRespTagLen);
            tagged.push_back(kRespTag0);
            tagged.push_back(kRespTag1);
            tagged.push_back((uint8_t)(g_last_select_type & 0xFF));
            tagged.push_back((uint8_t)(g_prompt_serial & 0xFF));
            tagged.push_back((uint8_t)((g_prompt_serial >> 8) & 0xFF));
            const uint8_t* b = (const uint8_t*)buffer;
            tagged.insert(tagged.end(), b, b + length);
            g_net_send_response(HexEncode(tagged.data(), (uint32_t)tagged.size()));
            ELOG("[net] relaying response for MSG_%s #%u (%u bytes)\n",
                 MsgName((uint8_t)g_last_select_type), (unsigned)g_prompt_serial,
                 length);
        }
        return;
    }
    if (!g_duel) return;
    if (g_board_log) {
        boards::Step s = std::move(g_parked);
        s.ask = g_ask;
        s.ans.assign((const uint8_t*)buffer, (const uint8_t*)buffer + length);
        g_board.steps.push_back(std::move(s));
    }
    g_parked = boards::Step{};
    OCG_DuelSetResponse(g_duel, buffer, length);
    // A response is now queued on our core for the CURRENT window — whoever it
    // belonged to. Clear the "waiting on the guest" flag so Process()'s entry
    // guard consumes this answer instead of returning early to wait for a relayed
    // one that will never come. (Only one window is ever open at a time, so if we
    // just answered locally, no remote window is genuinely pending.) Without this,
    // a local chain pass that follows the guest's own replay window deadlocks.
    g_remote_prompt = false;
}
#else  // !KAIDAN_HAVE_OCGCORE — stubs so callers still link without the core
void SetNetRole(int role) {
    // Same log split as the real one below — also keeps RetargetLog referenced in
    // a core-less build (it lives outside the KAIDAN_HAVE_OCGCORE guard).
    if (role == 1)      RetargetLog("engine_log_host.txt");
    else if (role == 2) RetargetLog("engine_log_guest.txt");
    else                RetargetLog("engine_log.txt");
}
int  GetNetRole() { return 0; }
void SetSpectator(bool) {}
bool IsSpectator() { return false; }
void SetHostSeat(int)   {}
int  HostSeat()         { return 0; }
int  LocalSeat() { return 0; }
void SetTagSeat(int, int) {}
bool IsTagDuel() { return false; }
int  TagTeam() { return 0; }
int  TagDuelist() { return 0; }
int  TagActive(int) { return 0; }
void SetNetSendCallbacks(std::function<void(const std::string&)>,
                         std::function<void(const std::string&)>) {}
void SetNetStateCallback(std::function<void(const std::string&)>) {}
void ApplyFieldStateLine(const std::string&) {}
void FeedRelayedLine(const std::string&, bool) {}
#endif // KAIDAN_HAVE_OCGCORE


// ── Public API ────────────────────────────────────────────────────────────────

bool CoreAvailable() {
#if defined(KAIDAN_HAVE_OCGCORE)
    return true;
#else
    return false;
#endif
}

static bool g_lan_guest_placeholder = false;
void SetLanGuestPlaceholder(bool waiting) { g_lan_guest_placeholder = waiting; }
bool LanGuestPlaceholder() { return g_lan_guest_placeholder; }

// ── The turn clock's limit ───────────────────────────────────────────────────
//
// Seconds per player per turn for THIS duel, 0 for no clock. Set by the two
// start paths from their options and read by the duel screen, which owns the
// countdown — the engine has no frame to tick on and no business knowing what a
// second looks like.
//
// OUTSIDE the core guard, deliberately. Everything from the #if a few lines down
// to its #else is core-only, and this is a UI property of the duel that the
// screen reads whether or not this build has a rules core — put it in there and
// a core-less build has no TurnClockSeconds() to link against at all.
//
// Assigned unconditionally by both start paths rather than only when a clock is
// wanted, so a Test Duel started after a timed LAN duel cannot inherit its clock.
static int g_turn_seconds = 0;
int TurnClockSeconds() { return g_turn_seconds; }

std::string CoreVersion() {
#if defined(KAIDAN_HAVE_OCGCORE)
    int major = 0, minor = 0;
    OCG_GetVersion(&major, &minor);
    char b[64]; std::snprintf(b, sizeof(b), "ygopro-core %d.%d", major, minor);
    return b;
#else
    return "unavailable";
#endif
}

#if defined(KAIDAN_HAVE_OCGCORE)
// Defined further down, next to the snapshots themselves. Declared here so a new
// duel can drop the COMMAND-window retry snapshots (idle / battle / chain) left
// over from the previous one — otherwise a stray RETRY early in duel N+1 could
// re-open duel N's command window. The card-selection snapshot needs no reset:
// it is gated on g_last_prompt == Prompt::CardSel, which this same function
// clears and which is only ever set alongside a fresh snapshot.
static void ClearRetrySnapshots();

static void ResetEngineRuntimeState(int start_lp) {
    g_turn_counter = 0;   // reset turn numbering for this new duel
    g_life[0] = g_life[1] = start_lp > 0 ? start_lp : 8000;
    // Push the starting LP into the BOARD DISPLAY too. EngineReset defaults the
    // rendered life to 8000; without this the UI shows 8000 until the first LP
    // message arrives, so a 16000-LP tag duel visually started at 8000.
    duel::EngineSetLife(0, g_life[0]);
    duel::EngineSetLife(1, g_life[1]);
    g_awaiting_idle = false;
    g_zone_fx.clear();
    g_equips.clear();
    g_new_equips.clear();
    g_card_targets.clear();
    g_idle_actions.clear();
    g_idle_seat = -1;
    g_turn_player = 0;
    g_awaiting_battle = false;
    g_battle_actions.clear();
    g_battle_seat = -1;
    g_can_m2 = false;
    g_can_bp_ep = false;
    g_attack_active = false;
    g_attack_id = 0;
    g_attack_stop_id = 0;
    g_atk_stage = 0;
    g_atk_waits = false;
    g_awaiting_chain = false;
    g_chain_seat = -1;
    g_chain_options.clear();
    g_opp_act_for[0] = g_opp_act_for[1] = false;
    ClearRetrySnapshots();
    g_last_select_type = 0;
    g_prompt_serial = 0;
    g_host_passed_empty.clear();
    // Both relay queues too. The serial restarts at 0 here, so an answer left over
    // from the PREVIOUS duel would line up against the new duel's first prompt and
    // be executed. (StartGuestDuel already cleared these; StartDuel did not.)
    g_net_inbox.clear();
    g_net_response_inbox.clear();
    g_remote_prompt = false;   // a duel that ended with this set deadlocked the next
    g_chain_links.clear(); g_forced.clear(); g_turned_up.clear(); g_chain_solving = 0; g_ritual_picked = false; g_resolve_called = false;
    // Player restrictions are refcounted by ADD/REMOVE pairs from the core, and a
    // fresh duel never sends the REMOVEs for the old one — so the counts have to
    // be dropped here or a restriction from last duel would sit in the panel
    // forever, with no effect alive to ever retire it.
    g_player_hints[0].clear();
    g_player_hints[1].clear();
    g_recent_moves.clear();
    g_negate_pulses.clear();
    g_ritual_code = 0;
    g_ritual_id   = 0;
    g_own_id      = 0;
    g_fusion_code = 0;
    g_fusion_id   = 0;
    g_synchro_code = 0;
    g_synchro_id   = 0;
    g_link_code = 0;
    g_link_id   = 0;
    g_xyz_code = 0;
    g_xyz_id   = 0;
    g_summon_flash_id   = 0;
    g_summon_flash_code = 0;
    g_summon_flash_con  = 0;
    g_summon_flash_loc  = 0;
    g_summon_flash_seq  = 0;
    g_summon_flash_type = 0;
    g_pend_state = 0;                  // (g_pend_aura_id is never reset: see its note)
    g_pend_hold_until = {};
    g_target_cards.clear();
    g_target_id   = 0;
    g_card_targets.clear();
    g_field_disabled = 0;
    g_reveal_codes.clear(); g_reveal_id = 0; g_reveal_title.clear();
    g_confirm_reveals.clear(); g_confirm_id = 0;
    g_deck_top_code[0] = g_deck_top_code[1] = 0;
    g_deck_reversed = false;
    g_match_kill_code = 0;
    g_duel_end = DuelEndInfo{};
    // Whoever runs the core holds every deck; StartGuestDuel narrows this after.
    g_deck_known[0] = g_deck_known[1] = true;
    // A guest that announced Always Pause last duel has announced nothing about
    // this one yet, and the announcement is cheap and repeated — so the state to
    // start from is "not heard from", which behaves as this always did until the
    // guest speaks up.
    g_peer_chain_mode[0][0] = g_peer_chain_mode[0][1] = -1;
    g_peer_chain_mode[1][0] = g_peer_chain_mode[1][1] = -1;
    g_flip_pending = false; g_flip_con = 0; g_flip_loc = 0; g_flip_seq = 0;
    g_pace_paused = false;
    g_pace_armed  = false;
#if defined(KAIDAN_HAVE_OCGCORE)
    g_set_aside = {}; g_run_count = 0;
#endif
    g_pace_timer  = 0.0f;
    g_pace_dur    = 0.0f;
    g_mat_hold    = false;
    g_mat_hold_choices.clear();
    g_awaiting_place = false;
    g_place_flag  = 0;
    g_awaiting_effyn = false;
    g_awaiting_option = false;
    g_awaiting_position = false;
    g_position_code = 0;
    g_position_mask = 0;
    g_option_descs.clear();
    g_last_prompt = Prompt::None;
    g_awaiting_number = false;  g_number_opts.clear();
    g_awaiting_attrib = false;  g_attrib_count = 0; g_attrib_max = 0; g_attrib_avail = 0;
    g_awaiting_race   = false;  g_race_count = 0;   g_race_avail = 0;
    g_awaiting_declare = false; g_declare_ops.clear(); g_declare_refused = false;
    g_declared.clear();         g_seen.clear();
    g_awaiting_sort = false;    g_sort_cards.clear();
    g_toss_values.clear();      g_toss_gen = 0;
    g_awaiting_cardsel = false;
    g_cardsel_unselect = false;
    g_cardsel_finishable = false;
    g_cardsel_cancelable = false;
    g_cardsel_mode = SELMODE_NORMAL;
    g_sum_acc = 0; g_sum_mode = 0; g_sum_must.clear();
    g_counter_type = 0; g_counter_goal = 0; g_counter_marks.clear();
    g_card_choices.clear();
    g_card_selected.clear();
    g_select_hint.clear(); g_select_hint_desc = 0;
}

bool StartDuel(const StartOptions& opts) {
    g_spectator = false;
    // OUTSIDE the core guard on purpose: the clock is a UI property of the duel
    // and the screen reads it whether or not this build has a rules core.
    g_turn_seconds = (opts.turn_seconds > 0) ? opts.turn_seconds : 0;
#if defined(KAIDAN_HAVE_OCGCORE)
    EndDuel();

    g_last_opts = opts;   // remember for RESTART
    g_have_opts = true;
    ++g_duel_epoch;       // a new duel is beginning → UI resets its battle log

    OCG_DuelOptions options{};   // zero-init everything
    std::random_device rd;
    uint64_t seed = opts.seed ? opts.seed : (((uint64_t)rd() << 32) | rd());
    const boards::Board* const again = g_again.on ? g_again.from : nullptr;       // a saved board: just as it was dealt
    if (again) seed = again->seed;
    options.seed[0] = seed;
    options.seed[1] = seed ^ 0x9E3779B97F4A7C15ull;
    options.seed[2] = seed * 6364136223846793005ull;
    options.seed[3] = ~seed;
    // Master Rule 5 ZONE flag bundle. With flags=0 the core ran in a legacy mode
    // where Extra-Deck monsters never used the Extra Monster Zones. We use the
    // core's OWN canonical MR5 definition (common.h) verbatim so our rule mode can
    // never drift from the engine's. DUEL_MODE_MR5 expands to:
    //   DUEL_PZONE | DUEL_EMZONE | DUEL_FSX_MMZONE |
    //   DUEL_TRAP_MONSTERS_NOT_USE_ZONE | DUEL_TRIGGER_ONLY_IN_LOCATION
    // (Note: this intentionally does NOT include DUEL_SEPARATE_PZONE, which is an
    // MR3/MR4 flag giving dedicated Pendulum zones; under true MR5 the Pendulum
    // scales are the leftmost/rightmost S/T zones.) The macro comes from the
    // core's headers, so we use it directly rather than re-listing flag values.
    options.flags = DUEL_MODE_MR5;
    options.team1.startingLP        = (uint32_t)opts.start_lp;
    options.team1.startingDrawCount = (uint32_t)opts.starting_hand;
    options.team1.drawCountPerTurn  = 1;
    options.team2.startingLP        = (uint32_t)opts.start_lp;
    options.team2.startingDrawCount = (uint32_t)opts.starting_hand;
    options.team2.drawCountPerTurn  = 1;
    options.cardReader   = &KaidanCardReader;
    options.scriptReader = &KaidanScriptReader;
    options.logHandler   = &KaidanLogHandler;
    options.cardReaderDone = &KaidanCardReaderDone;

    // Let the PREVIOUS duel go first.
    //
    // This overwrote g_duel without destroying what was in it. For most of this
    // project's life that was invisible, because the only road out of a duel was
    // LeaveDuelNow -> EndDuel() -> OCG_DestroyDuel, and the next duel therefore
    // always started from null. Best-of-3 added a road that deliberately does NOT
    // tear down — ToNextDuel keeps the room, the roster and the socket alive — so
    // from duel two onward each new core orphaned the last one: its Lua
    // interpreter, its card objects, all of it, with the only handle to it gone.
    // Aimer's host log shows the duel screen arriving 128 MB heavier each time.
    //
    // OCG_DestroyDuel on a core that is mid-battle-step is exactly what it is for;
    // this is the same call EndDuel makes on the way out of a duel nobody finished.
    if (g_duel) {
        ELOG("[engine] releasing the previous duel's core before creating a new one\n");
        OCG_DestroyDuel(g_duel);
        g_duel = nullptr;
    }
    if (OCG_CreateDuel(&g_duel, &options) != OCG_DUEL_CREATION_SUCCESS || !g_duel) {
        ELOG("[engine] OCG_CreateDuel failed\n");
        g_duel = nullptr;
        return false;
    }

    // A new duel may see scripts added since the last one; mark the index stale
    // so a MISS triggers one rebuild. The map itself is kept — rebuilding it
    // unconditionally cost ~41ms per duel for a tree that rarely changes.
    MarkScriptIndexStale();

    // Load the global support scripts first (constant.lua / utility.lua).
    KaidanScriptReader(nullptr, g_duel, "constant.lua");
    KaidanScriptReader(nullptr, g_duel, "utility.lua");

    // ── Security: close the last door out of the Lua sandbox ─────────────────
    // The core never opens io, os, package or debug (enableUnsafeLibraries is
    // 0), so a card script cannot touch files or start programs. What remains
    // is Lua's own `load`, which by default also accepts PRECOMPILED chunks —
    // and crafted bytecode can corrupt memory and escape the sandbox. Every
    // script after this point (every card, every Duel.LoadScript) sees a `load`
    // that only takes source text; the original is held in a local nothing can
    // reach without the debug library. string.dump goes too: it only exists to
    // make bytecode. Run after the support scripts, before any card script.
    {
        static const char kSandbox[] =
            "do\n"
            "  local raw_load = load\n"
            // The environment is passed on ONLY when the caller gave one. Lua's
            // load tells "no env" from "env = nil" by the argument count, and
            // always passing it handed every plain load(s) a nil _ENV — which
            // broke deprecated_functions.lua's aliases (aux.DiscardCost & co.).
            "  load = function(chunk, chunkname, mode, ...)\n"
            "    if select('#', ...) > 0 then\n"
            "      return raw_load(chunk, chunkname, 't', (...))\n"
            "    end\n"
            "    return raw_load(chunk, chunkname, 't')\n"
            "  end\n"
            "  if string then string.dump = nil end\n"
            "end\n";
        OCG_LoadScript(g_duel, kSandbox, (uint32_t)(sizeof(kSandbox) - 1), "kaidan_sandbox.lua");
    }

    // Build the per-player card order. Unless the test asks for no shuffle, we
    // randomize the main + extra deck ourselves before handing them to the core,
    // so draws come out in a random order (the core keeps our add-order).
    std::vector<uint32_t> p0_main = opts.main_deck, p0_extra = opts.extra_deck;
    std::vector<uint32_t> p1_main = opts.opp_main,  p1_extra = opts.opp_extra;
    if (again) {
        p0_main = again->dealt[0]; p0_extra = again->dealt[1]; p1_main = again->dealt[2]; p1_extra = again->dealt[3];
    } else if (!opts.no_shuffle) {
        std::mt19937 shuf{ std::random_device{}() };
        std::shuffle(p0_main.begin(),  p0_main.end(),  shuf);
        std::shuffle(p1_main.begin(),  p1_main.end(),  shuf);
        std::shuffle(p0_extra.begin(), p0_extra.end(), shuf);
        std::shuffle(p1_extra.begin(), p1_extra.end(), shuf);
        ELOG("[engine] decks shuffled (no_shuffle=false)\n");
    } else {
        // No shuffle: the player expects the TOP card in the deck editor to be
        // the FIRST card drawn. The core draws from the opposite end of our
        // add-order, so we reverse the list to line editor-top up with draw-first.
        std::reverse(p0_main.begin(),  p0_main.end());
        std::reverse(p1_main.begin(),  p1_main.end());
        ELOG("[engine] decks NOT shuffled (no_shuffle=true, order = editor top-first)\n");
    }

    // Add player main + extra deck cards to the core (in deck / extra zone).
    auto add_cards = [&](int player, const std::vector<uint32_t>& main,
                         const std::vector<uint32_t>& extra) {
        for (uint32_t code : main) {
            OCG_NewCardInfo info{};
            info.code = code; info.con = player; info.team = player;
            info.duelist = 0;
            info.loc = LOCATION_DECK; info.seq = 0; info.pos = POS_FACEDOWN_DEFENSE;
            OCG_DuelNewCard(g_duel, &info);
        }
        for (uint32_t code : extra) {
            OCG_NewCardInfo info{};
            info.code = code; info.con = player; info.team = player;
            info.duelist = 0;
            info.loc = LOCATION_EXTRA; info.seq = 0; info.pos = POS_FACEDOWN_DEFENSE;
            OCG_DuelNewCard(g_duel, &info);
        }
    };
    // Tag partner deck (duelist 1): loaded into the team's extra_lists so the core
    // can tag_swap it in. Only DECK/EXTRA are valid for a partner deck.
    auto add_partner = [&](int team, const std::vector<uint32_t>& main,
                           const std::vector<uint32_t>& extra) {
        for (uint32_t code : main) {
            OCG_NewCardInfo info{};
            info.code = code; info.con = team; info.team = team;
            info.duelist = 1;
            info.loc = LOCATION_DECK; info.seq = 0; info.pos = POS_FACEDOWN_DEFENSE;
            OCG_DuelNewCard(g_duel, &info);
        }
        for (uint32_t code : extra) {
            OCG_NewCardInfo info{};
            info.code = code; info.con = team; info.team = team;
            info.duelist = 1;
            info.loc = LOCATION_EXTRA; info.seq = 0; info.pos = POS_FACEDOWN_DEFENSE;
            OCG_DuelNewCard(g_duel, &info);
        }
    };
    add_cards(0, p0_main, p0_extra);
    if (!opts.no_opponent)
        add_cards(1, p1_main, p1_extra);
    if (opts.is_tag) {
        // Partner decks shuffle the same way as the active decks.
        std::vector<uint32_t> t0m = opts.tag0_main, t0e = opts.tag0_extra;
        std::vector<uint32_t> t1m = opts.tag1_main, t1e = opts.tag1_extra;
        if (!opts.no_shuffle) {
            std::mt19937 shuf{ std::random_device{}() };
            std::shuffle(t0m.begin(), t0m.end(), shuf);
            std::shuffle(t1m.begin(), t1m.end(), shuf);
            std::shuffle(t0e.begin(), t0e.end(), shuf);
            std::shuffle(t1e.begin(), t1e.end(), shuf);
        } else {
            std::reverse(t0m.begin(), t0m.end());
            std::reverse(t1m.begin(), t1m.end());
        }
        add_partner(0, t0m, t0e);
        add_partner(1, t1m, t1e);
        ELOG("[engine] tag partner decks added (team0=%zu/%zu, team1=%zu/%zu)\n",
             t0m.size(), t0e.size(), t1m.size(), t1e.size());
    }

    // Hand the board over to the engine: clear the static simulation and seed
    // the deck/extra piles (in the SAME shuffled order) so counts + draws stay
    // consistent. The engine is now the single source of truth for the render.
    duel::EngineReset(opts.no_opponent, p0_main, p0_extra, p1_main, p1_extra, opts.is_test);
    ResetEngineRuntimeState(opts.start_lp);
    SetStartDeck(0, 0, opts.main_deck, opts.extra_deck);  SetStartDeck(0, 1, opts.tag0_main, opts.tag0_extra);
    SetStartDeck(1, 0, opts.opp_main, opts.opp_extra);    SetStartDeck(1, 1, opts.tag1_main, opts.tag1_extra);

    // REPLAY HOOK: arm a recording of this duel. It only remembers the header;
    // the file is created by the first RecordBuffer in the Process() below.
    {
        replay::StartInfo ri;
        ri.main[0] = p0_main;  ri.extra[0] = p0_extra;
        if (!opts.no_opponent) { ri.main[1] = p1_main; ri.extra[1] = p1_extra; }
        ri.start_lp      = opts.start_lp;
        ri.starting_hand = opts.starting_hand;
        ri.is_test       = opts.is_test;
        replay::BeginRecording(ri);
    }

    g_board = boards::Board{};
    g_ask.clear(); g_parked = boards::Step{};
    g_board_log = opts.is_test && !opts.is_tag && g_net_role == NetRole::Solo;
    if (g_board_log) {
        g_board.seed = seed; g_board.lp = opts.start_lp; g_board.hand = opts.starting_hand; g_board.no_opponent = opts.no_opponent;
        g_board.dealt[0] = p0_main; g_board.dealt[1] = p0_extra; g_board.dealt[2] = p1_main; g_board.dealt[3] = p1_extra;
        g_board.built[0] = opts.main_deck; g_board.built[1] = opts.extra_deck; g_board.built[2] = opts.opp_main; g_board.built[3] = opts.opp_extra;
    }

    OCG_StartDuel(g_duel);
    // The "match begins" cue is NOT played here anymore. StartDuel runs on the
    // transition curtain's Raised frame — behind full black, deliberately, since
    // that is the whole point of the curtain — so a cue fired from this line was
    // spent into a screen the player could not see. The duel screen plays it on
    // the first UNCOVERED frame instead, which is also the frame the opening deal
    // begins on, so the fanfare and the cards arrive together.
    Process();
    return true;
#else
    (void)opts;
    return false;
#endif
}

// LAN GUEST: seed a local mirror board from both decks, WITHOUT creating a real
// OCG core (only the host runs one — see NetRole::Guest above). Order doesn't
// need to match the host's actual shuffle: every subsequent MOVE/DRAW message
// specifies the exact card id, and EngineDraw/EngineRemoveAt match by id, not
// position, so any consistent seed order works. con=0 is always the HOST's
// deck and con=1 is always OUR OWN, matching LocalSeat()'s fixed seat 1 for a
// guest — the two decks must line up with the real duel's actual seats.
bool StartGuestDuel(const std::vector<uint32_t>& host_main,
                    const std::vector<uint32_t>& host_extra,
                    const std::vector<uint32_t>& my_main,
                    const std::vector<uint32_t>& my_extra,
                    int start_lp, int turn_seconds) {
    g_turn_seconds = (turn_seconds > 0) ? turn_seconds : 0;
    ++g_duel_epoch;
    g_spectator = false;          // a spectator's start path sets it again after this
    // A guest runs no core, so there is normally nothing here — but if this
    // client ever held one (it hosted earlier, or a duel was started locally), it
    // is dead weight from this point on and nothing else would ever free it.
    // Same release as StartDuel's, for the same reason.
    if (g_duel) { OCG_DestroyDuel(g_duel); g_duel = nullptr; }
    // Which sides we were actually handed — see g_deck_known. A tag guest passes
    // an empty list for the other team because it has never been told that deck.
    g_deck_known[0] = !host_main.empty();
    g_deck_known[1] = !my_main.empty();
    duel::EngineReset(false, host_main, host_extra, my_main, my_extra, false);
    ResetEngineRuntimeState(start_lp);
    // A tag guest hands over its own deck alone, whichever partner it is.
    for (int who = 0; who < 2; ++who) { SetStartDeck(0, who, host_main, host_extra); SetStartDeck(1, who, my_main, my_extra); }
    g_net_inbox.clear();
    g_net_response_inbox.clear();
    // REPLAY HOOK: arm a recording of this duel (ignored when this mirror IS a
    // replay being played). The seat is not known yet — the caller sets it after
    // this returns — so the header is written with the first recorded buffer.
    {
        replay::StartInfo ri;
        ri.main[0] = host_main;  ri.extra[0] = host_extra;
        ri.main[1] = my_main;    ri.extra[1] = my_extra;
        ri.start_lp = start_lp;
        replay::BeginRecording(ri);
    }
    return true;
}
#else
bool StartGuestDuel(const std::vector<uint32_t>&, const std::vector<uint32_t>&,
                    const std::vector<uint32_t>&, const std::vector<uint32_t>&,
                    int, int turn_seconds) {
    g_turn_seconds = (turn_seconds > 0) ? turn_seconds : 0;
    return false;
}
#endif // KAIDAN_HAVE_OCGCORE


bool RestartDuel() {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!g_have_opts) return false;
    // Re-run from the stored options. StartDuel calls EndDuel() first, which
    // OCG_DestroyDuel()s the current duel — including its Lua interpreter — then
    // OCG_CreateDuel() makes a fresh one. Because the interpreter is brand new, the
    // core re-invokes KaidanScriptReader for every card as it's used, and that
    // reader reads each .lua straight off disk (no in-memory cache). So a restart
    // always picks up card scripts edited since the last run. constant.lua and
    // utility.lua are likewise re-read from disk by StartDuel. It re-shuffles
    // (unless no_shuffle), re-seeds the piles, and re-deals the opening hand — a
    // true reset. The UI notices the bumped duel epoch and snaps to the fresh board
    // instantly (SnapToCurrentDuel), so no cards animate in from the old duel.
    return StartDuel(g_last_opts);
#else
    return false;
#endif
}

bool DuelActive() {
#if defined(KAIDAN_HAVE_OCGCORE)
    return g_duel != nullptr;
#else
    return false;
#endif
}

// Identity of the current duel; changes whenever a duel is (re)started. The UI
// watches this to reset per-duel state (e.g. the battle log) exactly when the
// duel changes, immune to frame-timing races.
uint64_t DuelEpoch() { return g_duel_epoch; }

// ── Turn actions: accessors + responses ──────────────────────────────────────

// True while the idle prompt is genuinely pending AND it's actually ours to
// answer from this screen: always true in a Test Duel (the opponent seat's
// prompt never reaches here, per the auto-pilot above); in a REAL duel, only
// true when the prompt is for THIS client's own seat (LocalSeat() — 0 for
// Solo/Host, 1 for a LAN Guest). The other seat's prompt is relayed to (or
// answered by) the OTHER machine instead.
static bool IdleIsLocal() {
    // PromptIsLocal encodes the tag active-sub-player rule: in a tag duel a team's
    // INACTIVE partner must NOT be able to act on the shared field, only the player
    // whose turn it currently is. In 1v1 it reduces to g_idle_seat == LocalSeat().
    return g_awaiting_idle && (duel::Current().active_test || PromptIsLocal((unsigned)g_idle_seat));
}

bool AwaitingIdle() { return IdleIsLocal(); }
// Which seat (0/1) the current idle prompt belongs to; -1 if none is pending.
int  IdlePromptSeat() { return g_awaiting_idle ? g_idle_seat : -1; }
// True while the idle prompt is genuinely pending but for a seat this client does
// NOT drive (the other team, OR — in tag — our own team while our PARTNER is the
// active player). Now that responses relay over the network, this only fires when
// there's truly nobody local to answer yet.
bool AwaitingOpponentIdle() {
    return g_awaiting_idle && !duel::Current().active_test && !PromptIsLocal((unsigned)g_idle_seat);
}
// ── Zone FX ──────────────────────────────────────────────────────────────────
const std::vector<ZoneFX>& ZoneFXList() { return g_zone_fx; }
float ColumnZapLength() { return kColumnZapLen; }

namespace {
// State-driven zone FX. Everything here is DERIVED from what the core reports —
// the negated flag on each card and the disabled-zone mask — so its lifetime is
// the core's: nothing needs clearing by hand, and no script has to ask.
uint16_t g_neg_prev[2]  = { 0, 0 };   // last frame's negated zones, per player
uint16_t g_auto_wash[2] = { 0, 0 };   // zones under a state-driven wash
uint16_t g_neg_pend[2]  = { 0, 0 };   // fresh negations waiting to be grouped
float    g_neg_pend_t   = -1.0f;      // grouping window still to run (<0: none open)
uint32_t g_dis_prev     = 0;          // last frame's disabled-zone mask
uint64_t g_fx_epoch     = ~0ull;      // duel the snapshot above belongs to
float    g_fx_quiet     = 0.0f;       // settle time after a new duel: snapshot only
uint32_t g_fx_seed      = 0x9E3779B9u;

// The core applies a column or area negation to every card it covers in one
// adjust, but the client hears about it through separate MZONE / SZONE updates.
// Negations that arrive within this window of each other count as one hit.
constexpr float kNegGroupWindow = 0.12f;

uint32_t NextFxSeed() {
    g_fx_seed ^= g_fx_seed << 13; g_fx_seed ^= g_fx_seed >> 17; g_fx_seed ^= g_fx_seed << 5;
    return g_fx_seed;
}

// Face-up cards the core currently has negated, as a per-player zone mask.
uint16_t NegatedZones(int p) {
    const duel::Board& b = duel::Current().players[p];
    auto on = [](const duel::CardInst& c) { return c.id != 0 && c.face_up && c.negated; };
    uint16_t m = 0;
    for (int s = 0; s < duel::Board::kMonsterZones; ++s) if (on(b.monster[s]))   m |= (uint16_t)(1u << s);
    for (int s = 0; s < duel::Board::kExtraMonster; ++s) if (on(b.extra_mon[s])) m |= (uint16_t)(1u << (5 + s));
    for (int s = 0; s < duel::Board::kSpellZones; ++s)   if (on(b.spell[s]))     m |= (uint16_t)(1u << (8 + s));
    return m;
}

// The mat column a zone bit sits in, counted from player 0's left, or -1. The
// opponent's sequences run mirrored, and the two Extra Monster Zones are shared:
// player 0's seq 5 is player 1's seq 6.
int PhysColumn(int p, int bit) {
    int c;
    if (bit < 5)                     c = bit;
    else if (bit == 5 || bit == 6)   { c = (bit == 5) ? 1 : 3; }
    else if (bit >= 8 && bit <= 12)  c = bit - 8;
    else                             return -1;
    return p == 0 ? c : 4 - c;
}

// One column strike on player p's half of column `seq` (that player's own
// sequence, 0-4). `emz` runs it on through the Extra Monster Zone that sits in
// that column (seq 1 -> their EMZ seq 5, seq 3 -> seq 6), recorded as mzone
// bit 5 / 6 — the same shape a script uses to name an EMZ. A strike already
// running there is left alone (only gaining the EMZ if this one has it), so a
// script's zap and the state-driven one never double up.
void FireColumnZap(int p, int seq, bool emz) {
    if (seq < 0 || seq > 4) return;
    const uint16_t bit  = (uint16_t)(1u << seq);
    const uint16_t ebit = (uint16_t)(emz ? (seq == 1 ? 0x20u : (seq == 3 ? 0x40u : 0u)) : 0u);
    for (ZoneFX& fx : g_zone_fx)
        if (fx.kind == ZoneFXKind::ColumnZap && fx.player == p &&
            ((fx.mzone | fx.szone) & bit) && fx.t < kColumnZapLen * 0.5f) {
            fx.mzone |= ebit;
            return;
        }
    ZoneFX fx; fx.player = (uint8_t)p; fx.mzone = (uint16_t)(bit | ebit);
    fx.kind = ZoneFXKind::ColumnZap; fx.t = 0.0f; fx.seed = NextFxSeed();
    g_zone_fx.push_back(fx);
}

void ResolveNegationGroup(const uint16_t neg[2]) {
    uint16_t hit[2] = { (uint16_t)(g_neg_pend[0] & neg[0]), (uint16_t)(g_neg_pend[1] & neg[1]) };
    g_neg_pend[0] = g_neg_pend[1] = 0;
    g_neg_pend_t = -1.0f;
    int count = 0, col_hits[5] = { 0, 0, 0, 0, 0 };
    for (int p = 0; p < 2; ++p)
        for (int bit = 0; bit < 13; ++bit)
            if (hit[p] & (1u << bit)) {
                ++count;
                const int c = PhysColumn(p, bit);
                if (c >= 0) ++col_hits[c];
            }
    if (count == 0) return;
    if (count == 1) {
        // A lone negation is a targeted one (Effect Veiler and the like) and keeps
        // just the card's own stamp — unless its column is already under a wash,
        // which is a column effect catching a card that arrived later.
        for (int p = 0; p < 2; ++p)
            for (int bit = 0; bit < 13; ++bit) {
                if (!(hit[p] & (1u << bit))) continue;
                const int c = PhysColumn(p, bit);
                for (int q = 0; q < 2 && c >= 0; ++q)
                    for (int b2 = 0; b2 < 13; ++b2)
                        if ((g_auto_wash[q] & (1u << b2)) && PhysColumn(q, b2) == c) {
                            g_auto_wash[p] |= (uint16_t)(1u << bit);
                            ELOG("[engine]     ZONEFX: lone negation p%d bit%d joins washed column %d\n", p, bit, c);
                            return;
                        }
            }
        return;
    }
    g_auto_wash[0] |= hit[0];
    g_auto_wash[1] |= hit[1];
    // Zap every column the hit ran down: two or more of its cards in one column.
    for (int c = 0; c < 5; ++c) {
        if (col_hits[c] < 2) continue;
        for (int p = 0; p < 2; ++p) {
            bool here = false, emz = false;
            for (int bit = 0; bit < 13; ++bit)
                if ((hit[p] & (1u << bit)) && PhysColumn(p, bit) == c) {
                    here = true;
                    if (bit == 5 || bit == 6) emz = true;
                }
            if (here) FireColumnZap(p, p == 0 ? c : 4 - c, emz);
        }
    }
    ELOG("[engine]     ZONEFX: negation group of %d (p0=%04X p1=%04X) -> wash\n",
         count, hit[0], hit[1]);
}
} // namespace

uint16_t AutoWashMask(int player) { return g_auto_wash[player & 1]; }

void UpdateZoneFX(float dt) {
    for (auto& fx : g_zone_fx) fx.t += dt;
    // Retire finished strikes. A scripted Negated lingers until the script clears it.
    g_zone_fx.erase(std::remove_if(g_zone_fx.begin(), g_zone_fx.end(),
        [](const ZoneFX& fx) {
            return fx.kind == ZoneFXKind::ColumnZap && fx.t >= kColumnZapLen;
        }), g_zone_fx.end());

    const uint16_t neg[2] = { NegatedZones(0), NegatedZones(1) };
    const uint32_t dis    = g_field_disabled;

    // A new duel (or a replay restarting) starts from whatever the board already
    // shows, silently: a test hand that loads with negated cards on it is not a
    // negation happening in front of the player.
    if (g_fx_epoch != g_duel_epoch) {
        g_fx_epoch = g_duel_epoch;
        g_fx_quiet = 0.5f;
        g_auto_wash[0] = g_auto_wash[1] = 0;
        g_neg_pend[0] = g_neg_pend[1] = 0;
        g_neg_pend_t = -1.0f;
    }
    if (g_fx_quiet > 0.0f) {
        g_fx_quiet -= dt;
        g_neg_prev[0] = neg[0]; g_neg_prev[1] = neg[1];
        g_dis_prev = dis;
        return;
    }

    // A wash lasts exactly as long as the core keeps the card under it negated.
    g_auto_wash[0] &= neg[0];
    g_auto_wash[1] &= neg[1];

    for (int p = 0; p < 2; ++p) {
        const uint16_t fresh = (uint16_t)(neg[p] & ~g_neg_prev[p]);
        if (fresh) { g_neg_pend[p] |= fresh; g_neg_pend_t = kNegGroupWindow; }
        g_neg_prev[p] = neg[p];
    }
    if (g_neg_pend_t >= 0.0f) {
        g_neg_pend_t -= dt;
        if (g_neg_pend_t < 0.0f) ResolveNegationGroup(neg);
    }

    // A zone switching off zaps its column on its owner's half. Main zones only:
    // the shared Extra Monster Zones have no column of their own to strike.
    const uint32_t newly_off = dis & ~g_dis_prev;
    g_dis_prev = dis;
    if (newly_off) {
        for (int p = 0; p < 2; ++p) {
            const uint32_t half = (newly_off >> (16 * p)) & 0xFFFFu;
            for (int s = 0; s < 5; ++s)
                if (half & ((1u << s) | (1u << (8 + s)))) FireColumnZap(p, s, false);
        }
        ELOG("[engine]     ZONEFX: zones switched off %08X -> zap\n", newly_off);
    }
}

// Bit 40 of the desc marks a hint as Kaidan's ZoneFX() — see constant.lua. The
// stock HINT_ZONE that official scripts send to show which zone was chosen has
// no such bit and is not a zone-FX request at all; before the tag existed it
// decoded as ZONEFX_CLEAR and could wipe a scripted wash on the same zones.
constexpr uint64_t kZoneFxTag = 1ull << 40;

// Apply one HINT_ZONE from a script.
static void ApplyZoneFXHint(uint8_t player, uint64_t desc) {
    if (!(desc & kZoneFxTag)) return;                  // a stock zone highlight
    uint16_t mask = (uint16_t)(desc & 0xFFFFu);
    int      kind = (int)((desc >> 32) & 0xFu);
    uint16_t mz   = (uint16_t)(mask & 0x7Fu);          // bits 0-6  monster zones
    uint16_t sz   = (uint16_t)((mask >> 8) & 0x1Fu);   // bits 8-12 spell/trap zones

    if (kind == (int)ZoneFXKind::Clear) {
        // Clear only the zones named, and only for that player — another column
        // negated at the same time must keep its FX.
        for (auto& fx : g_zone_fx) {
            if (fx.player != player) continue;
            fx.mzone &= (uint16_t)~mz;
            fx.szone &= (uint16_t)~sz;
        }
        g_zone_fx.erase(std::remove_if(g_zone_fx.begin(), g_zone_fx.end(),
            [](const ZoneFX& fx) { return fx.mzone == 0 && fx.szone == 0; }),
            g_zone_fx.end());
        ELOG("[engine]     HINT_ZONE: CLEAR player=%u mask=%04X\n", player, mask);
        return;
    }
    if (kind != (int)ZoneFXKind::ColumnZap && kind != (int)ZoneFXKind::Negated) return;
    if (mz == 0 && sz == 0) return;                    // nothing to light up

    // Re-hinting the same kind on the same side restarts it rather than stacking
    // a second copy on top of itself.
    for (auto& fx : g_zone_fx) {
        if (fx.player == player && (int)fx.kind == kind) {
            fx.mzone |= mz; fx.szone |= sz; fx.t = 0.0f; fx.seed = NextFxSeed();
            return;
        }
    }
    ZoneFX fx; fx.player = player; fx.mzone = mz; fx.szone = sz;
    fx.kind = (ZoneFXKind)kind; fx.t = 0.0f; fx.seed = NextFxSeed();
    g_zone_fx.push_back(fx);
    ELOG("[engine]     HINT_ZONE: kind=%d player=%u mz=%02X sz=%02X\n",
         kind, player, mz, sz);
}

const std::vector<IdleAction>& IdleActions() { return g_idle_actions; }

const IdleAction* ActivatableAt(uint32_t location, uint32_t sequence, uint8_t controller) {
    if (!IdleIsLocal()) return nullptr;
    uint8_t loc8 = (uint8_t)(location & 0xFF);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::Activate &&
            a.location == loc8 && a.sequence == sequence &&
            (controller == 0xFF || a.controller == controller))
            return &a;
    return nullptr;
}

// Fallback matcher: find an activatable effect for the card with this passcode at
// this location, ignoring the exact sequence. Used when the zone-sequence the UI
// computes might not line up with the core's reported sequence (e.g. a monster in
// a zone whose index differs from the core's seq numbering).
const IdleAction* ActivatableByCodeAt(uint32_t code, uint32_t location, uint8_t controller) {
    if (!IdleIsLocal()) return nullptr;
    uint8_t loc8 = (uint8_t)(location & 0xFF);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::Activate &&
            a.code == code && a.location == loc8 &&
            (controller == 0xFF || a.controller == controller))
            return &a;
    return nullptr;
}

// Idle equivalent of ChainOptionMaterialOn: an Xyz material with an IGNITION
// effect is activated through its host monster (the material has no cell of its
// own). The core flags these with the overlay bit (0x80) on the location. If the
// core reports the effect on the host's own zone instead (no overlay bit), the
// plain ActivatableAt match already covers it — so this only fills the gap and
// never double-fires. Returns the material's idle action, if any.
const IdleAction* ActivatableMaterialOn(uint32_t host_location, uint32_t host_sequence) {
    if (!IdleIsLocal()) return nullptr;
    uint8_t hloc = (uint8_t)(host_location & 0xFF);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::Activate &&
            (a.location & 0x80) &&
            (uint8_t)(a.location & 0x7F) == hloc &&
            a.sequence == host_sequence)
            return &a;
    return nullptr;
}

// ── Battle-position changes (ATK↔DEF, flip-summon a set monster) ──────────────
// During your Main Phase the core lists monsters that may change position via the
// repositionable idle list (parsed into IdleKind::Reposition). These accessors let
// the field UI offer a "Change Position" command on a monster the same way it
// offers "Use Effect". Choosing one sends idle command 2 for that card.
const IdleAction* RepositionableAt(uint32_t location, uint32_t sequence) {
    if (!IdleIsLocal()) return nullptr;
    uint8_t loc8 = (uint8_t)(location & 0xFF);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::Reposition &&
            a.location == loc8 && a.sequence == sequence)
            return &a;
    return nullptr;
}
const IdleAction* RepositionableByCodeAt(uint32_t code, uint32_t location) {
    if (!IdleIsLocal()) return nullptr;
    uint8_t loc8 = (uint8_t)(location & 0xFF);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::Reposition &&
            a.code == code && a.location == loc8)
            return &a;
    return nullptr;
}

// A Normal Summon offered on a card ALREADY ON THE FIELD — i.e. a face-up Gemini
// monster re-Normal-Summoned to gain its effects. The core lists these in the idle
// summonable set with location = LOCATION_MZONE (not HAND), so the field UI needs
// to look them up by zone to add a "Summon" command on the monster itself.
const IdleAction* SummonableAt(uint32_t location, uint32_t sequence) {
    if (!IdleIsLocal()) return nullptr;
    uint8_t loc8 = (uint8_t)(location & 0xFF);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::Summon &&
            a.location == loc8 && a.sequence == sequence)
            return &a;
    return nullptr;
}
const IdleAction* SummonableByCodeAt(uint32_t code, uint32_t location) {
    if (!IdleIsLocal()) return nullptr;
    uint8_t loc8 = (uint8_t)(location & 0xFF);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::Summon &&
            a.code == code && a.location == loc8)
            return &a;
    return nullptr;
}

// ── Pendulum Summon (and any field-anchored special summon) ───────────────────
// EFFECT_SPSUMMON_PROC_G (Pendulum.AddProcedure) makes the SCALE card itself a
// special-summonable entry in the idle command, located in the S/T zone. These
// accessors let the field UI offer a "Pendulum Summon" command on a face-up scale.
// (Extra-Deck special summons live at loc 0x40 and are handled separately, so a
// caller passing the S/T-zone location won't pick those up.)
const IdleAction* SpSummonableAt(uint32_t location, uint32_t sequence) {
    if (!IdleIsLocal()) return nullptr;
    uint8_t loc8 = (uint8_t)(location & 0xFF);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::SpSummon &&
            (a.location & 0x7F) == loc8 && a.sequence == sequence)
            return &a;
    return nullptr;
}
const IdleAction* SpSummonableByCodeAt(uint32_t code, uint32_t location) {
    if (!IdleIsLocal()) return nullptr;
    uint8_t loc8 = (uint8_t)(location & 0xFF);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::SpSummon &&
            a.code == code && (a.location & 0x7F) == loc8)
            return &a;
    return nullptr;
}

// ── Special summons from any pile (Extra / Deck / GY / Banished / …) ──────────
// The idle command lists every card the active player can special-summon right
// now, each tagged with the LOCATION it summons FROM. These location-agnostic
// accessors let the UI glow any pile that has a pending summon and drive a picker
// for it, instead of hard-coding the Extra Deck. `location` is an ELOC_* byte.
bool SpSummonsAvailableFrom(uint8_t location) {
    if (!IdleIsLocal()) return false;
    uint8_t loc8 = (uint8_t)(location & 0x7F);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::SpSummon && (a.location & 0x7F) == loc8)
            return true;
    return false;
}
std::vector<uint32_t> SpSummonCodesFrom(uint8_t location) {
    std::vector<uint32_t> out;
    if (!IdleIsLocal()) return out;
    uint8_t loc8 = (uint8_t)(location & 0x7F);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::SpSummon && (a.location & 0x7F) == loc8)
            out.push_back(a.code);
    return out;
}
void SpSummonByCode(uint32_t code, uint8_t location) {
    uint8_t loc8 = (uint8_t)(location & 0x7F);
    for (auto& a : g_idle_actions)
        if (a.kind == IdleKind::SpSummon && (a.location & 0x7F) == loc8 && a.code == code) {
            ChooseIdleAction(a);
            return;
        }
}

// ── Extra Deck special summons (thin wrappers over the generic accessors) ─────
bool ExtraDeckSummonsAvailable() {
    if (SpSummonsAvailableFrom(0x40)) return true;
    // Kaidan custom: a QPROC window (an event-driven Special Summon procedure) is
    // an open card-select whose candidates all sit in the Extra Deck. It isn't an
    // idle-menu summon, so SpSummonsAvailableFrom can't see it — light the spiral
    // over the Extra Deck for it too, for the duration the window is up.
    if (g_awaiting_cardsel && !g_card_choices.empty()) {
        for (const auto& c : g_card_choices)
            if ((c.location & 0x7F) != 0x40) return false;
        return true;
    }
    return false;
}
std::vector<uint32_t> ExtraDeckSummonCodes(){ return SpSummonCodesFrom(0x40); }
void SpSummonExtraByCode(uint32_t code)     { SpSummonByCode(code, 0x40); }

bool CanEnterBattle()   { return g_can_bp; }
bool CanEnterEndPhase() { return g_can_ep; }
bool CanShuffleHand()   { return g_can_shuffle; }

#if defined(KAIDAN_HAVE_OCGCORE)
// Encode an idle response and resume the core. The IDLECMD response integer is
// (index << 16) | command, where command selects the action category.
static void SendIdleResponse(int command, int index) {
    if (g_net_role != NetRole::Guest && !g_duel) return;
    int32_t resp = (index << 16) | (command & 0xFFFF);
    // Modern OCGAPI takes a raw buffer + length (not the old set_responsei).
    const uint8_t* rb = (const uint8_t*)&resp;
    ELOG("[engine] >> SetResponse cmd=%d index=%d  int=0x%08X  bytes=%02X %02X %02X %02X\n",
         command, index, (unsigned)resp, rb[0], rb[1], rb[2], rb[3]);
    EngineSetResponse( &resp, sizeof(resp));
    g_retry_last_idle_cmd = command;   // so a rejection can disarm THIS button
    g_awaiting_idle = false;
    g_idle_actions.clear();
    Process();   // run the core forward with our choice
}
#endif

void ChooseIdleAction(const IdleAction& a) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!IdleIsLocal()) return;   // not our seat's prompt — never answer for it
    int command = 0;
    switch (a.kind) {
        case IdleKind::Summon:      command = 0; break;
        case IdleKind::SpSummon:    command = 1; break;
        case IdleKind::Reposition:  command = 2; break;
        case IdleKind::MonsterSet:  command = 3; break;
        case IdleKind::SpellSet:    command = 4; break;
        case IdleKind::Activate:    command = 5; break;
    }
    ELOG("[engine] idle choice: cmd=%d index=%d code=%u\n", command, a.index, a.code);
    // A Pendulum Summon is offered on a scale: a special summon whose entry sits
    // in a Pendulum Zone (S/T 0 or 4; 6/7 under the older master rules). The
    // monster pick comes next; the aura fires once it is confirmed.
    if (a.kind == IdleKind::SpSummon && (a.location & 0x7F) == 0x08 &&
        (a.sequence == 0 || a.sequence == 4 || a.sequence == 6 || a.sequence == 7))
        g_pend_state = 1;
    SendIdleResponse(command, a.index);
#else
    (void)a;
#endif
}

void ChooseBattlePhase() {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!IdleIsLocal()) return;
    // Command 6 = to Battle Phase (index ignored).
    ELOG("[engine] idle choice: BATTLE PHASE\n");
    SendIdleResponse(6, 0);
#endif
}

void ChooseEndPhase() {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!IdleIsLocal()) return;
    // Command 7 = to End Phase.
    ELOG("[engine] idle choice: END PHASE\n");
    SendIdleResponse(7, 0);
#endif
}

// Command 8 = shuffle your hand. This is the CORE's own hand shuffle: it reorders
// the core's hand, re-numbers its sequences, and emits MSG_SHUFFLE_HAND, which the
// client mirrors — so activation/selection stay in sync. This is the ONLY correct
// way to shuffle a live hand (a client-side std::shuffle desyncs the sequences the
// core keys activate options to). Only valid while the core offers it (g_can_shuffle).
void ShuffleHandIdle() {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!IdleIsLocal() || !g_can_shuffle) return;
    ELOG("[engine] idle choice: SHUFFLE HAND\n");
    SendIdleResponse(8, 0);
#endif
}

// Command 9 = TEST-DUEL draw a card. A real core draw (dispatched inside the idle
// processor, so it's fully registered with a proper sequence and is activatable) —
// unlike a client-side hand push, which the core never sees. Only meaningful at
// your own idle Main Phase; the button that calls it is test-duel-only.
void DrawCardIdle() {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!IdleIsLocal()) return;
    ELOG("[engine] idle choice: TEST DRAW\n");
    SendIdleResponse(9, 0);
#endif
}

// TEST-DUEL: summon a card already somewhere in the duel to the field, as the
// summon type its card type implies. Parks the request in the core (non-yielding),
// then sends idle command 10, whose in-processor handler performs the summon.
// con/location/sequence identify the source card; position is POS_*; zone is the
// allowed target-zone bitmask (0xff = any open zone).
void SummonToFieldIdle(uint8_t con, uint16_t location, uint16_t sequence,
                       uint8_t position, uint32_t zone) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!IdleIsLocal() || !g_duel) return;
    ParkSummon(con, location, sequence, position, zone, 0);
    ELOG("[engine] idle choice: TEST SUMMON con=%u loc=%u seq=%u pos=%u zone=0x%X\n",
         con, location, sequence, position, zone);
    SendIdleResponse(10, 0);
#endif
}

// ── Raw location query, for the bot bridge ───────────────────────────────────
// The OCG_DuelQueryLocation buffer exactly as the core writes it — a u32 size,
// then one record per slot — which is the very payload an EdoPro server puts in
// MSG_UPDATE_DATA, so the bridge can hand it to WindBot untouched. Host only:
// a guest has no core to ask.
#if defined(KAIDAN_HAVE_OCGCORE)
bool QueryLocationRaw(int con, uint32_t loc, uint32_t flags, std::vector<uint8_t>& out) {
    out.clear();
    if (!g_duel || g_net_role == NetRole::Guest) return false;
    OCG_QueryInfo qi; std::memset(&qi, 0, sizeof(qi));
    qi.flags = flags;
    qi.con   = (uint8_t)(con & 1);
    qi.loc   = loc;
    uint32_t len = 0;
    const uint8_t* b = (const uint8_t*)OCG_DuelQueryLocation(g_duel, &len, &qi);
    if (!b || len == 0) return false;
    out.assign(b, b + len);
    return true;
}
#else
bool QueryLocationRaw(int, uint32_t, uint32_t, std::vector<uint8_t>& out) { out.clear(); return false; }
#endif

#if defined(KAIDAN_HAVE_OCGCORE)
// Resolve the LIVE core sequence of a card by its passcode within a location. The
// board's pile vectors are tracked by CODE (EngineDraw/EngineRemoveAt match by id),
// so after draws their index no longer equals the core's sequence — using the board
// index as a summon sequence therefore picked a neighbouring card. Query the core
// for the location (cards come back in sequence order) and return the slot whose
// code (or alias) matches. -1 if not present.
static int FindCoreSeqByCode(uint8_t con, uint16_t location, uint32_t code) {
    if (!g_duel) return -1;
    OCG_QueryInfo qi; std::memset(&qi, 0, sizeof(qi));
    qi.flags = QUERY_CODE | QUERY_ALIAS;
    qi.con   = (uint8_t)(con & 1);
    qi.loc   = location;
    uint32_t len = 0;
    const uint8_t* b = (const uint8_t*)OCG_DuelQueryLocation(g_duel, &len, &qi);
    if (!b || len == 0) return -1;
    auto rd16 = [&](uint32_t o) -> uint16_t { return (uint16_t)(b[o] | (b[o+1] << 8)); };
    auto rd32 = [&](uint32_t o) -> uint32_t {
        return (uint32_t)(b[o] | (b[o+1]<<8) | (b[o+2]<<16) | ((uint32_t)b[o+3]<<24));
    };
    uint32_t off = (len >= 4) ? 4u : 0u;   // skip the total-length header
    int slot = 0;
    while (off + 2 <= len) {
        uint16_t size = rd16(off); off += 2;
        if (size == 0) { slot++; continue; }              // empty slot (zones only)
        uint32_t ccode = 0, calias = 0;
        for (;;) {
            if (off + 4 > len) { off = len; break; }
            uint32_t flag = rd32(off); off += 4;
            uint32_t vlen = (size >= 4) ? (uint32_t)(size - 4) : 0u;
            if (flag == (uint32_t)QUERY_END) break;
            if (off + vlen > len) { off = len; break; }
            if      (flag == QUERY_CODE  && vlen >= 4) ccode  = rd32(off);
            else if (flag == QUERY_ALIAS && vlen >= 4) calias = rd32(off);
            off += vlen;
            if (off + 2 > len) { off = len; break; }
            size = rd16(off); off += 2;
        }
        if (ccode == code || calias == code) return slot;
        slot++;
    }
    return -1;
}
#endif

// Test-summon a card identified by CODE (not a board index). Looks up the card's
// real, live core sequence in `location` and summons that — so the summon always
// matches the card the picker showed, regardless of draws/duplicates reordering the
// board's pile vectors. Falls back to `fallback_seq` if the core lookup fails.
void SummonToFieldIdleByCode(uint8_t con, uint16_t location, uint32_t code,
                             uint8_t position, uint32_t zone, uint16_t fallback_seq) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!IdleIsLocal() || !g_duel) return;
    int seq = FindCoreSeqByCode(con, location, code);
    uint16_t use_seq = (seq >= 0) ? (uint16_t)seq : fallback_seq;
    ParkSummon((uint8_t)con, location, use_seq, position, zone, code);
    ELOG("[engine] idle choice: TEST SUMMON BYCODE code=%u con=%u loc=%u seq=%u"
         " (resolved=%d) pos=%u zone=0x%X\n",
         code, con, location, use_seq, seq, position, zone);
    SendIdleResponse(10, 0);
#else
    (void)con; (void)location; (void)code; (void)position; (void)zone; (void)fallback_seq;
#endif
}

// ── Battle-command accessors / actions ───────────────────────────────────────
// Battle-phase analogue of IdleIsLocal() above.
static bool BattleIsLocal() {
    return g_awaiting_battle && (duel::Current().active_test || PromptIsLocal((unsigned)g_battle_seat));
}

bool AwaitingBattle() { return BattleIsLocal(); }
int  BattlePromptSeat() { return g_awaiting_battle ? g_battle_seat : -1; }
bool AwaitingOpponentBattle() {
    return g_awaiting_battle && !duel::Current().active_test && !PromptIsLocal((unsigned)g_battle_seat);
}
const std::vector<BattleAction>& BattleActions() { return g_battle_actions; }
bool CanGoMain2()      { return g_can_m2; }
bool CanEndFromBattle(){ return g_can_bp_ep; }

const BattleAction* AttackableAt(uint8_t location, uint32_t sequence, uint8_t controller) {
    if (!BattleIsLocal()) return nullptr;
    for (auto& a : g_battle_actions)
        if (a.kind == BattleKind::Attack &&
            a.location == location && a.sequence == sequence &&
            a.controller == (controller & 1))
            return &a;
    return nullptr;
}
const BattleAction* AttackableByCodeAt(uint32_t code, uint8_t location) {
    if (!BattleIsLocal()) return nullptr;
    for (auto& a : g_battle_actions)
        if (a.kind == BattleKind::Attack && a.code == code && a.location == location)
            return &a;
    return nullptr;
}
bool IsAttackable(uint8_t location, uint32_t sequence, uint8_t controller) {
    return AttackableAt(location, sequence, controller) != nullptr;
}
const BattleAction* BattleActivatableAt(uint8_t location, uint32_t sequence, uint8_t controller) {
    if (!BattleIsLocal()) return nullptr;
    for (auto& a : g_battle_actions)
        if (a.kind == BattleKind::Activate &&
            a.location == location && a.sequence == sequence &&
            a.controller == (controller & 1))
            return &a;
    return nullptr;
}
const BattleAction* BattleActivatableByCodeAt(uint32_t code, uint8_t location) {
    if (!BattleIsLocal()) return nullptr;
    for (auto& a : g_battle_actions)
        if (a.kind == BattleKind::Activate && a.code == code && a.location == location)
            return &a;
    return nullptr;
}

#if defined(KAIDAN_HAVE_OCGCORE)
// Send a Battle-Phase command response and resume the core. Encoding mirrors
// ygopro-core: attack=(index<<16)|1, activate=(index<<16)|0, M2=2, EP=3.
static void SendBattleResponse(int32_t resp) {
    if (g_net_role != NetRole::Guest && !g_duel) return;
    if (!BattleIsLocal()) return;   // not our seat's prompt — never answer for it
    ELOG("[engine] >> BATTLE SetResponse int=0x%08X\n", (unsigned)resp);
    EngineSetResponse( &resp, sizeof(resp));
    g_retry_last_battle_cmd = resp & 0xFFFF;   // command field only
    g_awaiting_battle = false;
    g_battle_actions.clear();
    Process();
}
#endif

void DeclareAttack(const BattleAction& a) {
#if defined(KAIDAN_HAVE_OCGCORE)
    ELOG("[engine] battle: ATTACK index=%d code=%u direct=%d\n",
         a.index, a.code, a.can_direct ? 1 : 0);
    SendBattleResponse((a.index << 16) | 1);
#else
    (void)a;
#endif
}
void ActivateBattle(const BattleAction& a) {
#if defined(KAIDAN_HAVE_OCGCORE)
    ELOG("[engine] battle: ACTIVATE index=%d code=%u\n", a.index, a.code);
    SendBattleResponse((a.index << 16) | 0);
#else
    (void)a;
#endif
}
void ChooseMain2() {
#if defined(KAIDAN_HAVE_OCGCORE)
    ELOG("[engine] battle: MAIN PHASE 2\n");
    SendBattleResponse(2);
#endif
}
void ChooseEndPhaseFromBattle() {
#if defined(KAIDAN_HAVE_OCGCORE)
    ELOG("[engine] battle: END PHASE (from BP)\n");
    SendBattleResponse(3);
#endif
}

// ── Attack-announcement accessors ────────────────────────────────────────────
uint32_t AttackAnimId() { return g_attack_id; }
uint8_t  AttackStage()  { return g_atk_stage; }
bool     AttackWaits()  { return g_atk_waits; }
uint32_t AttackStoppedId() { return g_attack_stop_id; }
void     SetAnimHolds(const AnimHolds& h) { g_holds = h; }
int      RunKind(const uint8_t* bytes, uint32_t len, int* cards) {
#if defined(KAIDAN_HAVE_OCGCORE)
    return RunKindOf(bytes, len, cards);
#else
    (void)bytes; (void)len; (void)cards; return 0;
#endif
}
bool CurrentAttack(AttackAnim& out) {
    if (!g_attack_active) return false;
    out.a_controller = g_atk_a_con; out.a_location = g_atk_a_loc; out.a_sequence = g_atk_a_seq;
    out.direct       = g_atk_direct;
    out.t_controller = g_atk_t_con; out.t_location = g_atk_t_loc; out.t_sequence = g_atk_t_seq;
    return true;
}

// ── Life-point change accessors ──────────────────────────────────────────────
LpChange LastLpChange(int player) {
    if (player < 0 || player > 1) return LpChange::None;
    return g_lp_change[player];
}
uint32_t LpChangeSerial(int player) {
    if (player < 0 || player > 1) return 0;
    return g_lp_change_serial[player];
}

// ── Admin (test-duel) effects ────────────────────────────────────────────────
// The hidden admin token exposes three ignition effects in the idle command list,
// each tagged by aux.Stringid(code,n) so its low nibble identifies the effect
// activates it through the normal idle/activate flow, so real messages are emitted
// and "when summoned" triggers fire.

// ── Chain-window accessors / actions ─────────────────────────────────────────
// Chain-phase analogue of IdleIsLocal()/BattleIsLocal() above.
static bool ChainIsLocal() {
    return g_awaiting_chain && (duel::Current().active_test || PromptIsLocal((unsigned)g_chain_seat));
}

bool AwaitingChain() { return ChainIsLocal(); }
int  ChainPromptSeat() { return g_awaiting_chain ? g_chain_seat : -1; }
bool ChainForced()   { return ChainIsLocal() && g_chain_forced; }
const std::vector<ChainOption>& ChainOptions() { return g_chain_options; }
// True while a chain window is genuinely pending but for the OTHER seat.
bool AwaitingOpponentChain() {
    return g_awaiting_chain && !duel::Current().active_test && !PromptIsLocal((unsigned)g_chain_seat);
}

bool IsChainable(uint32_t code) {
    if (!ChainIsLocal()) return false;
    for (auto& c : g_chain_options) if (c.code == code) return true;
    return false;
}

// Exact chain matcher: the option whose card sits at EXACTLY this location +
// sequence + controller. Use this (not IsChainable, which matches by passcode
// alone) so a chain window lights up the one physical card that actually holds
// the effect — never a same-named copy elsewhere (hand, another zone, the GY).
const ChainOption* ChainOptionAt(uint8_t location, uint32_t sequence, uint8_t controller) {
    if (!ChainIsLocal()) return nullptr;
    for (auto& c : g_chain_options)
        if (c.location == location && c.sequence == sequence && c.controller == controller)
            return &c;
    return nullptr;
}

// Overlay-material matcher: an Xyz material isn't its own clickable cell, so its
// chainable effect has to be reachable through the monster it's attached to.
// The core reports such an option with the OVERLAY bit (0x80) set on its
// location and the host monster's zone in the low bits + sequence. Returns the
// material's option if the monster at (host_location, host_sequence, controller)
// is carrying one whose effect can chain right now.
const ChainOption* ChainOptionMaterialOn(uint8_t host_location, uint32_t host_sequence,
                                         uint8_t controller) {
    if (!ChainIsLocal()) return nullptr;
    for (auto& c : g_chain_options)
        if ((c.location & 0x80) &&
            (uint8_t)(c.location & 0x7F) == host_location &&
            c.sequence == host_sequence &&
            c.controller == controller)
            return &c;
    return nullptr;
}

// Code-in-location chain matcher. The hand is matched this way (rather than by
// exact sequence) because hand copies of the same card are interchangeable for a
// chain and the UI's slot order isn't guaranteed to equal the core's hand
// sequence. Still location-scoped, so a field/overlay copy of the same passcode
// can't satisfy a hand match (its location differs).
//
// ALSO controller-scoped: in a test duel (or any mirror-decklist matchup) both
// seats can hold an identically-coded, independently-chainable copy at once, so
// two DISTINCT ChainOptions can share the same (code, location) — one per
// controller. Matching by code+location alone returned whichever one the core
// happened to list first, regardless of which player's hand the click actually
// came from — a click on YOUR OWN hand card could silently activate the
// OPPONENT's copy instead. The caller always knows whose hand it's reading,
// so require that seat to match too.
const ChainOption* ChainOptionInLocation(uint32_t code, uint8_t location, uint8_t controller) {
    if (!ChainIsLocal()) return nullptr;
    for (auto& c : g_chain_options)
        if (c.code == code && c.location == location && c.controller == controller)
            return &c;
    return nullptr;
}

// Send a specific chain option by its index (the value the core expects back).
// Preferred over ActivateChainByCode so the exact card the player clicked is the
// one activated, even amid same-named copies.
void ActivateChainByIndex(int index) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !ChainIsLocal()) return;
    if (index < 0) return;
    // Which physical card `index` actually names, looked up BEFORE the option
    // list below is cleared. Added alongside the per-option "CHAIN option[]"
    // trace above for the same bug report (a deck-triggered effect's chain UI
    // reportedly showed the wrong card): the raw index alone doesn't say
    // whether the card the player believed they were sending is the one this
    // number still points to in the CURRENT list. Matched by the option's own
    // .index field, not by vector position — nothing guarantees those are the
    // same, and assuming so here would silently paper over the exact
    // desync this line exists to catch.
    const ChainOption* sent = nullptr;
    for (auto& c : g_chain_options) if (c.index == index) { sent = &c; break; }
    if (sent) {
        ELOG("[engine] chain: ACTIVATE index=%d (exact) -> code=%u loc=%02X seq=%u con=%u\n",
             index, sent->code, sent->location, sent->sequence, sent->controller);
    } else {
        ELOG("[engine] chain: ACTIVATE index=%d (exact) -- NO OPTION IN THE CURRENT LIST "
             "HAS THIS INDEX (stale index / option-list desync)\n", index);
    }
    int32_t resp = index;
    EngineSetResponse( &resp, sizeof(resp));
    g_awaiting_chain = false;
    g_chain_options.clear();
    Process();
#else
    (void)index;
#endif
}

void ActivateChainByCode(uint32_t code) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !ChainIsLocal()) return;
    int idx = -1;
    for (auto& c : g_chain_options) if (c.code == code) { idx = c.index; break; }
    if (idx < 0) return;
    int32_t resp = idx;
    EngineSetResponse( &resp, sizeof(resp));
    ELOG("[engine] chain: ACTIVATE index=%d code=%u\n", idx, code);
    g_awaiting_chain = false;
    g_chain_options.clear();
    Process();
#else
    (void)code;
#endif
}

void DeclineChain() {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !ChainIsLocal()) return;
    // A FORCED window (mandatory end-phase / lingering trigger) cannot be passed:
    // the core rejects -1 with MSG_RETRY and re-asks forever. Ignore the pass so
    // the duel can't freeze — the player must pick one of the listed effects.
    if (g_chain_forced) {
        ELOG("[engine] chain: DECLINE ignored (window is forced)\n");
        return;
    }
    int32_t resp = -1;
    EngineSetResponse( &resp, sizeof(resp));
    ELOG("[engine] chain: DECLINE (pass)\n");
    g_awaiting_chain = false;
    g_chain_options.clear();
    Process();
#endif
}

const std::vector<ChainLink>& ChainLinks() { return g_chain_links; }
const std::vector<ChainLink>& ForcedActivations() { return g_forced; }

const std::vector<PlayerHint>& PlayerHints(int player) {
    static const std::vector<PlayerHint> kNone;
    if (player < 0 || player > 1) return kNone;
    return g_player_hints[player];
}

ChainMode GetChainMode() { return g_chain_mode; }
void SetChainMode(ChainMode m) { g_chain_mode = m; }

// GetChainMode() deliberately does NOT fold the hold in. Its callers are the
// toggle buttons, which need to show and edit the setting the player chose —
// if it reported Ignore while the mouse was down, clicking Chain: OFF mid-hold
// would read as "deselect" and silently flip the persistent mode to OnAvail.
void SetChainHold(bool held) { g_chain_hold = held; }
bool ChainHeld() { return g_chain_hold; }
void SetChainStopHold(bool held) { g_chain_stop_hold = held; }
bool ChainStopHeld() { return g_chain_stop_hold; }

void SetPeerChainMode(int core_seat, int duelist, int mode) {
    if (core_seat != 0 && core_seat != 1) return;
    if (duelist   != 0 && duelist   != 1) return;
    if (g_peer_chain_mode[core_seat][duelist] == mode) return;   // nothing new to say
    g_peer_chain_mode[core_seat][duelist] = mode;
    ELOG("[net] peer chain mode: seat %d duelist %d -> %d\n", core_seat, duelist, mode);
}

void SetChainRelayAll(bool on) { g_chain_relay_all = on; }

const DuelEndInfo& DuelEnd() { return g_duel_end; }
void ClearDuelEnd()          { g_duel_end = DuelEndInfo{}; }

void TakeNegatePulses(std::vector<NegatePulse>& out) {
    out.swap(g_negate_pulses);
    g_negate_pulses.clear();
}
void TakeCardSaves(std::vector<CardSave>& out) {
    out.swap(g_card_saves);
    g_card_saves.clear();
}
uint32_t RitualCutinId()   { return g_ritual_id; }
uint32_t OwnCutinId()      { return g_own_id; }
OwnCutin LastOwnCutin()    { return g_own; }
uint32_t RitualCutinCode() { return g_ritual_code; }
uint32_t FusionCutinId()   { return g_fusion_id; }
uint32_t FusionCutinCode() { return g_fusion_code; }
uint32_t SynchroCutinId()   { return g_synchro_id; }
uint32_t SynchroCutinCode() { return g_synchro_code; }
uint32_t LinkCutinId()   { return g_link_id; }
uint32_t LinkCutinCode() { return g_link_code; }
uint32_t XyzCutinId()   { return g_xyz_id; }
uint32_t XyzCutinCode() { return g_xyz_code; }
uint32_t SummonFlashId()         { return g_summon_flash_id; }
uint32_t SummonFlashCode()       { return g_summon_flash_code; }
uint8_t  SummonFlashController() { return g_summon_flash_con; }
uint32_t PendulumAuraId()         { return g_pend_aura_id; }
uint8_t  PendulumAuraController() { return g_pend_aura_con; }
bool     PendulumSummonUnderway() { return g_pend_state == 2; }
uint8_t  SummonFlashLocation()   { return g_summon_flash_loc; }
uint32_t SummonFlashSequence()   { return g_summon_flash_seq; }
uint8_t  SummonFlashType()       { return g_summon_flash_type; }
uint32_t TargetAnimId() { return g_target_id; }
const std::vector<TargetRef>& TargetedCards() { return g_target_cards; }

#if defined(KAIDAN_HAVE_OCGCORE)
// Guarded to match its ONLY caller (the MSG_SELECT_CHAIN handler, which lives
// inside this same guard). Left unguarded it is a defined-but-unreferenced
// static in a no-core build — MSVC C4505.
//
// Is the response window currently on the table worth stopping the duel for?
// Only consulted by ChainMode::Triggers, and only once the caller has already
// established that the local player HAS something they could activate.
//
// Three reasons to stop, in the order a player would think of them:
//
//   1. One of the options is a TRIGGER effect. A trigger has a window — miss it
//      and it is gone — which is exactly the thing an auto-pass must not eat.
//      Quick effects are deliberately NOT enough on their own: a deck holding
//      hand traps would otherwise stop at nearly every window in the game, which
//      is the problem this mode exists to solve.
//   2. Something in the window is mandatory. Note the caller already prompts
//      unconditionally on a core-forced window; this catches an option the core
//      marked must-resolve inside an otherwise optional window.
//   3. The opponent is doing something you may answer — putting a card on the
//      chain, Summoning, Flip Summoning, declaring an attack, or naming one of
//      your cards as a target.
//
// (3) used to mean only the last of those: an opposing chain LINK **and** a
// target naming one of your cards. That reads "interacting with your cards"
// far more narrowly than the moments the mode exists for. Most effects target
// nothing — a Counter Trap negating your activation, a destroy-all, a Solemn —
// and a Summon or an attack puts no link on the chain at all, so the windows a
// hand trap is held for were passed automatically while five live options sat in
// hand. Any action of theirs now counts.
//
// The trade this makes, stated plainly: on the OPPONENT'S turn, Triggers is now
// close to OnAvail — nearly everything they do stops you if you hold anything
// chainable. What it still saves is your OWN turn, where your own activations no
// longer interrupt you, and the quiet phase-priority windows on both turns.
// Should Chain: Triggers stop `askseat` at this window?
//
// askseat, not LocalSeat(): in a test duel LocalSeat() is hardcoded 0 while the
// player pilots BOTH seats, and on a LAN host this runs for the guest's windows
// as well as its own. Asking "whose window is this" is the only version that is
// right in all three cases.
static bool ChainWindowWorthStopping(unsigned askseat) {
    const unsigned mine = askseat & 1u;
    for (const auto& co : g_chain_options) {
        if (co.shape & CHAIN_SHAPE_TRIGGER)   return true;
        if (co.shape & CHAIN_SHAPE_MANDATORY) return true;
        if (!co.optional)                     return true;   // must-resolve
    }
    // Is the other seat ACTIVATING something? A link of theirs on the chain is
    // the whole of the test.
    //
    // It used to be only half: a link of theirs AND a target naming one of your
    // cards. That reading of "interacting with your cards" excludes most of the
    // moments the mode exists for, because g_target_cards is filled only by an
    // explicitly TARGETING effect. A Counter Trap negating your activation
    // targets nothing. Neither does a destroy-all, a banish-all, or a Solemn.
    // Every one of those left you holding five live options and passed the
    // window for you — the logged `count=5 -> auto (resp=-1)` sitting directly
    // under their CHAINING line. Them putting a card on the chain IS them
    // interacting with you.
    for (const auto& cl : g_chain_links)
        if ((unsigned)(cl.controller & 1) != mine) return true;
    // Not activating — but a Summon, Flip Summon or attack declaration opens a
    // response window just as legitimately and puts nothing on the chain to
    // notice. This slot is what makes a hand trap possible in this mode at all.
    if (g_opp_act_for[mine]) return true;
    // Their effect explicitly named one of your cards. Kept as its own test
    // because it can be true before any link of theirs is on the chain, and
    // location is deliberately NOT filtered: the brief is "your cards, anywhere"
    // — field, hand, Deck, GY, banishment — and TargetRef carries whichever the
    // core named.
    for (const auto& t : g_target_cards)
        if ((unsigned)(t.controller & 1) == mine) return true;
    // Nothing of theirs is in flight, so this window came from your own play, and
    // stopping you inside your own turn for your own effect is what OnAvail is for.
    return false;
}
#endif  // KAIDAN_HAVE_OCGCORE
const std::vector<TargetPair>& CardTargets() { return g_card_targets; }
const std::vector<TargetPair>& EquipLinks()  { return g_equips; }
void TakeNewEquips(std::vector<TargetPair>& out) { out.clear(); out.swap(g_new_equips); }
uint32_t DisabledFieldMask() { return g_field_disabled; }
int ChainSolvingLink() { return g_chain_solving; }
uint32_t RevealSerial() { return g_reveal_id; }
const std::vector<uint32_t>& RevealedCodes() { return g_reveal_codes; }
std::string RevealTitle() { return g_reveal_title; }
uint8_t RevealController() { return g_reveal_con; }
uint8_t RevealLocation() { return g_reveal_loc; }
uint32_t ConfirmRevealSerial() { return g_confirm_id; }
const std::vector<ConfirmReveal>& ConfirmReveals() { return g_confirm_reveals; }
uint32_t DeckTopReveal(int player) { return g_deck_top_code[player & 1]; }
uint32_t MatchKillCode() { return g_match_kill_code; }

static double MoveClock();
void DevFxMove(const MoveRecord& mr) { KeepMove(mr); g_recent_moves.back().at = MoveClock(); }
void DevFxLp(int player, LpChange why) { NoteLpChange(player, why); }
void DevFxAttack(int con, int seq, int target_seq) {
    g_attack_active = true; ++g_attack_id; g_atk_stage = 0;
    g_atk_a_con = (uint8_t)con; g_atk_a_loc = 0x04; g_atk_a_seq = (uint32_t)seq;
    g_atk_direct = target_seq < 0;
    g_atk_t_con = (uint8_t)(1 - con); g_atk_t_loc = 0x04; g_atk_t_seq = target_seq < 0 ? 0u : (uint32_t)target_seq;
}
void DevFxReveal(int con, int loc, const std::vector<uint32_t>& codes) { g_reveal_codes = codes; g_reveal_con = (uint8_t)con; g_reveal_loc = (uint8_t)loc; ++g_reveal_id; }
void DevFxConfirm(int con, int loc, int seq, uint32_t code) { g_confirm_reveals.assign(1, { (uint8_t)con, (uint8_t)loc, (uint32_t)seq, code }); ++g_confirm_id; }
void DevFxDeckTop(int con, uint32_t code) { g_deck_top_code[con & 1] = code; }
void DevFxAttackStep() { g_atk_waits = false; g_atk_stage = 1; g_attack_active = false; }
void DevFxAttackStop() { g_atk_stage = 0; g_attack_active = false; g_attack_stop_id = g_attack_id; }
void DevFxEquip(const TargetPair& p) { g_equips.push_back(p); g_new_equips.push_back(p); }
void DevFxTarget(const std::vector<TargetRef>& t) { g_target_cards = t; ++g_target_id; }
void DevFxSave(int con, int loc, int seq, int kind) { g_card_saves.push_back({ (uint8_t)con, (uint8_t)loc, (uint32_t)seq, kind }); }
void DevFxNegate(int con, int loc, int seq) { g_negate_pulses.push_back({ (uint8_t)con, (uint8_t)loc, (uint32_t)seq }); }
void DevFxChain(int con, uint32_t code, int loc, int seq) {
    ChainLink cl{};
    cl.code = code; cl.controller = (uint8_t)con; cl.location = (uint8_t)loc; cl.sequence = (uint32_t)seq;
    cl.link = (int)g_chain_links.size() + 1; cl.uid = ++g_link_uid;
    if (cl.link == 1) g_resolve_called = false;
    g_chain_links.push_back(cl);
}
void DevFxSolve(int link, int stage) {
    for (size_t k = 0; k < g_chain_links.size(); ++k) {
        if (g_chain_links[k].link != link) continue;
        if (stage == 0) g_chain_links[k].negated = true;
        if (stage == 1) { g_chain_solving = link; NoteSolving(link); g_pace_dur = 0.0f; }
        if (stage == 2) { g_chain_solving = 0; g_chain_links.erase(g_chain_links.begin() + (long)k); }
        return;
    }
}
void DevFxToss(bool dice, int player, const std::vector<int>& v) { g_toss_is_dice = dice; g_toss_player = player; g_toss_values = v; ++g_toss_gen; }
void DevFxWin(int winner) {
    g_duel_end = DuelEndInfo{};
    g_duel_end.over = true; g_duel_end.winner = winner; g_duel_end.reason = DuelEndInfo::LifePoints;
}

void DevFxPick(uint64_t desc, uint32_t code, uint8_t con, uint8_t loc, uint32_t seq) {
    CardChoice cc;
    cc.code = code; cc.controller = con; cc.location = loc; cc.sequence = seq;
    cc.index = 0; cc.selected = true;
    g_card_selected.clear();
    if (desc == 0) { g_card_choices.clear(); g_awaiting_cardsel = g_cardsel_unselect = false; g_select_hint_desc = 0; return; }
    // 5000 = a Ritual's 500, as if its spell were resolving.
    g_chain_solving = desc == 5000 ? 1 : 0; g_ritual_picked = desc == 5000;
    if (desc == 5000) desc = 500;
    g_select_hint = strings::GetDesc(desc);
    if (!g_awaiting_cardsel || g_select_hint_desc != desc) g_card_choices.clear();   // the same prompt again: one more card
    cc.index = (int)g_card_choices.size();
    g_card_choices.push_back(cc);
    g_select_hint_desc = desc;
    g_cardsel_unselect = true;
    g_awaiting_cardsel = true;
}

const std::vector<MoveRecord>& RecentMoves() { return g_recent_moves; }
bool HandMoveSeen(const MoveRecord& r) {
    if (r.code == 0) return false;
    if (IsSpectator()) return r.seen == 3;
    return r.to_con == LocalSeat() || (r.seen & (1u << LocalSeat())) != 0;
}
bool FindRecentMove(uint32_t code, uint8_t to_location, MoveRecord& out) {
    for (auto it = g_recent_moves.rbegin(); it != g_recent_moves.rend(); ++it)
        if (it->code == code && it->to_loc == to_location) { out = *it; return true; }
    return false;
}
static double MoveClock() { return 1.0 + std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
bool TakeHandMove(uint32_t code, uint8_t to_con, MoveRecord& out) {
    const double now = MoveClock();
    for (MoveRecord& r : g_recent_moves)
        if (r.at > 0.0 && now - r.at < 3.0 && r.to_loc == 0x02 && r.to_con == to_con && (r.code == code || !code || !r.code)) { out = r; r.at = 0.0; return true; }
    return false;
}
bool FindRecentMove(uint32_t code, uint8_t to_location, uint8_t to_con, int skip, MoveRecord& out) {
    bool found = false;
    for (auto it = g_recent_moves.rbegin(); it != g_recent_moves.rend(); ++it)
        if (it->code == code && it->to_loc == to_location && it->to_con == to_con) {
            if (!found || skip >= 0) out = *it;
            found = true;
            if (skip-- <= 0) break;
        }
    return found;
}

// ── Manual zone placement ────────────────────────────────────────────────────
bool AwaitingPlace() {
#if defined(KAIDAN_HAVE_OCGCORE)
    // Held while a Pendulum Summon's aura plays (FirePendAura).
    return g_awaiting_place && !PendHeld();
#else
    return false;
#endif
}

// Is the given zone open for placing the pending card? location is a board ELOC
// (0x04 monster, 0x08 spell/field), seq 0..4 (or 5 for the field zone). controller
// is the side (0 = you, 1 = opponent). Effects can summon/place onto EITHER field,
// so both sides are honored — whichever zones the core left open in the flag.
bool IsPlaceableZone(uint8_t location, uint32_t seq, uint8_t controller) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!g_awaiting_place) return false;
    // The place flag's low 16 bits cover the asked player's own zones; the high
    // 16 bits cover the opponent's. controller maps directly to the core player id
    // here, so a zone on the side that ISN'T the asked player sits in the high
    // half (+16).
    int side = (controller == (uint8_t)g_place_player) ? 0 : 16;
    int base;
    if (location == 0x04)      base = side + 0;    // monster zones (bits 0-4 / 16-20)
    else if (location == 0x08) base = side + 8;    // spell zones   (bits 8-12 / 24-28)
    else return false;
    // Monster zones: seq 0-4 are the main zones; seq 5,6 are the two Extra
    // Monster Zones (EMZ). The core's place flag uses bits 5,6 for the EMZ, so a
    // cleared bit there means the engine is offering an EMZ — allow the click.
    if (location == 0x04) { if (seq > 6) return false; }
    else                  { if (seq > 5) return false; }     // 5 = the Field Zone, closed unless it is being offered
    return (g_place_flag & (1u << (base + seq))) == 0;   // cleared bit = open
#else
    (void)location; (void)seq; (void)controller; return false;
#endif
}

// Place the pending card in the chosen zone and resume the core. controller is the
// side of the chosen zone (0 = you, 1 = opponent) — sent back as the response's
// player byte so effects that place onto the opponent's field resolve correctly.
void ChoosePlacement(uint8_t location, uint32_t seq, uint8_t controller) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_place) return;
    if (!IsPlaceableZone(location, seq, controller)) return;   // ignore illegal clicks
    uint8_t resp[3] = { (uint8_t)(controller & 1), location, (uint8_t)seq };
    EngineSetResponse( resp, sizeof(resp));
    ELOG("[engine]   SELECT_PLACE -> chosen con=%u loc=%02X seq=%u (manual)\n",
         controller & 1, location, seq);
    g_awaiting_place = false;
    g_place_flag = 0;
    Process();
#else
    (void)location; (void)seq; (void)controller;
#endif
}

// ── Yes/No effect prompt ─────────────────────────────────────────────────────
bool AwaitingEffectYN() {
#if defined(KAIDAN_HAVE_OCGCORE)
    return g_awaiting_effyn;
#else
    return false;
#endif
}
uint32_t EffectYNCode() { return g_effyn_code; }
// The effect-description desc for the current Yes/No prompt (0 if none). The UI
// resolves it to text via strings::GetDesc to show the specific effect.
uint64_t EffectYNDesc() { return g_effyn_desc; }

void AnswerEffectYN(bool yes) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_effyn) return;
    int32_t resp = yes ? 1 : 0;
    EngineSetResponse( &resp, sizeof(resp));
    ELOG("[engine]   SELECT_EFFECTYN -> %s\n", yes ? "Yes" : "No");
    g_awaiting_effyn = false;
    Process();
#else
    (void)yes;
#endif
}

// ── Battle-position prompt ───────────────────────────────────────────────────
bool AwaitingPosition() {
#if defined(KAIDAN_HAVE_OCGCORE)
    return g_awaiting_position && !PendHeld();   // held like AwaitingPlace
#else
    return false;
#endif
}
uint32_t PositionCode() { return g_position_code; }
uint8_t  PositionMask() { return g_position_mask; }

void ChoosePosition(uint8_t pos) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_position) return;
    // Only allow a position the core actually offered; ignore stray clicks.
    if (!(g_position_mask & pos)) return;
    uint32_t resp = pos;
    EngineSetResponse( &resp, sizeof(resp));
    ELOG("[engine]   SELECT_POSITION -> %u (player)\n", (unsigned)pos);
    g_awaiting_position = false;
    g_position_code = 0;
    g_position_mask = 0;
    Process();
#else
    (void)pos;
#endif
}

// ── Multi-option prompt ──────────────────────────────────────────────────────
bool AwaitingOption() {
#if defined(KAIDAN_HAVE_OCGCORE)
    return g_awaiting_option;
#else
    return false;
#endif
}
int OptionCount() { return (int)g_option_descs.size(); }
// The desc for option `i` (0 if out of range), resolved to text by the UI.
uint64_t OptionDesc(int i) {
    if (i < 0 || i >= (int)g_option_descs.size()) return 0;
    return g_option_descs[(size_t)i];
}
// Caption for the current card-selection prompt (empty if none was given).
std::string SelectHintText() { return g_mat_hold ? g_hold_hint : g_select_hint; }
uint64_t SelectHintDesc() { return g_select_hint_desc; }
int SelectSummonKind() {
    // HINTMSG_RELEASE 500, F/S/X MATERIAL 511-513, TRIBUTE 531, LMATERIAL 533.
    switch (g_select_hint_desc) {
        case 500: case 531: {
            // A Ritual asks for its tributes with the same hint a Tribute Summon
            // does. It is one when a Ritual card's effect is resolving, or when that
            // effect has just had a Ritual Monster picked to be Summoned.
            if (g_chain_solving == 0) return 0;
            if (g_ritual_picked) return 5;
            for (const auto& cl : g_chain_links)
                if (cl.link == g_chain_solving) {
                    const Card* c = card_db::Find(cl.code);
                    return c && (c->type_raw & TYPE_RITUAL) ? 5 : 0;
                }
            return 0;
        }
        case 533: return 1;
        case 512: return 2;
        case 513: return 3;
        case 511: return 4;
        default:  return -1;
    }
}
bool SelectIsSummonMaterial() { return SelectSummonKind() >= 0; }

void ChooseOption(int index) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_option) return;
    if (index < 0 || index >= (int)g_option_descs.size()) return;
    int32_t resp = index;
    EngineSetResponse( &resp, sizeof(resp));
    ELOG("[engine]   SELECT_OPTION -> %d\n", index);
    g_awaiting_option = false;
    g_option_descs.clear();
    Process();
#else
    (void)index;
#endif
}

// ── Announce / declare prompts ───────────────────────────────────────────────
bool     AwaitingNumber() { return g_awaiting_number; }
int      NumberCount()    { return (int)g_number_opts.size(); }
uint64_t NumberOption(int i) {
    if (i < 0 || i >= (int)g_number_opts.size()) return 0;
    return g_number_opts[(size_t)i];
}
void ChooseNumber(int index) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_number) return;
    if (index < 0 || index >= (int)g_number_opts.size()) return;
    int32_t resp = index;
    EngineSetResponse( &resp, sizeof(resp));
    ELOG("[engine]   ANNOUNCE_NUMBER -> idx %d (val %llu)\n",
         index, (unsigned long long)g_number_opts[(size_t)index]);
    g_awaiting_number = false;
    Process();
#else
    (void)index;
#endif
}

bool     AwaitingAttribute()  { return g_awaiting_attrib; }
int      AttributeCount()     { return g_attrib_count; }
int      AttributeMax()       { return g_attrib_max; }
uint32_t AttributeAvailable() { return g_attrib_avail; }
void AnnounceAttribute(uint32_t mask) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_attrib) return;
    EngineSetResponse( &mask, sizeof(mask));
    ELOG("[engine]   ANNOUNCE_ATTRIB -> 0x%X\n", mask);
    g_awaiting_attrib = false;
    Process();
#else
    (void)mask;
#endif
}

bool     AwaitingRace()  { return g_awaiting_race; }
int      RaceCount()     { return g_race_count; }
uint64_t RaceAvailable() { return g_race_avail; }
void AnnounceRace(uint64_t mask) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_race) return;
    EngineSetResponse( &mask, sizeof(mask));
    ELOG("[engine]   ANNOUNCE_RACE -> 0x%llX\n", (unsigned long long)mask);
    g_awaiting_race = false;
    Process();
#else
    (void)mask;
#endif
}

bool AwaitingDeclare() { return g_awaiting_declare; }
void DeclareCard(uint32_t code) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_declare) return;
    int32_t resp = (int32_t)code;
    EngineSetResponse( &resp, sizeof(resp));
    ELOG("[engine]   ANNOUNCE_CARD -> code %u\n", code);
    g_awaiting_declare = g_declare_refused = false;
    Process();
#else
    (void)code;
#endif
}
bool DeclareRefused() { return g_awaiting_declare && g_declare_refused; }

// is_declarable() in the core (playerop.cpp), step for step.
bool Declarable(uint32_t code) {
    const Card* c = card_db::Find(code);
    if (!c) return false;
    enum : uint64_t {
        OP_ADD = 0x4000000000000000, OP_SUB = 0x4000000100000000, OP_MUL = 0x4000000200000000, OP_DIV = 0x4000000300000000,
        OP_AND = 0x4000000400000000, OP_OR = 0x4000000500000000, OP_NEG = 0x4000000600000000, OP_NOT = 0x4000000700000000,
        OP_BAND = 0x4000000800000000, OP_BOR = 0x4000000900000000, OP_BNOT = 0x4000001000000000, OP_BXOR = 0x4000001100000000,
        OP_LSHIFT = 0x4000001200000000, OP_RSHIFT = 0x4000001300000000, OP_ALIASES = 0x4000001400000000, OP_TOKENS = 0x4000001500000000,
        OP_ISCODE = 0x4000010000000000, OP_ISSETCARD = 0x4000010100000000, OP_ISTYPE = 0x4000010200000000, OP_ISRACE = 0x4000010300000000,
        OP_ISATTR = 0x4000010400000000, OP_GETCODE = 0x4000010500000000, OP_GETTYPE = 0x4000010700000000, OP_GETRACE = 0x4000010800000000,
        OP_GETATTR = 0x4000010900000000 };
    int64_t st[260]; int n = 0;                    // the core sends at most 255 steps
    bool alias = false, token = false;
    for (uint64_t op : g_declare_ops) {
        const int64_t top = n > 0 ? st[n - 1] : 0, under = n > 1 ? st[n - 2] : 0;
        switch (op) {
            case OP_ADD:    if (n > 1) { st[--n - 1] = (int64_t)((uint64_t)under + (uint64_t)top); } break;
            case OP_SUB:    if (n > 1) { st[--n - 1] = (int64_t)((uint64_t)under - (uint64_t)top); } break;
            case OP_MUL:    if (n > 1) { st[--n - 1] = (int64_t)((uint64_t)under * (uint64_t)top); } break;
            case OP_DIV:    if (n > 1) { st[--n - 1] = top == 0 || top == -1 ? 0 : under / top; } break;
            case OP_AND:    if (n > 1) { st[--n - 1] = under && top; } break;
            case OP_OR:     if (n > 1) { st[--n - 1] = under || top; } break;
            case OP_BAND:   if (n > 1) { st[--n - 1] = under & top; } break;
            case OP_BOR:    if (n > 1) { st[--n - 1] = under | top; } break;
            case OP_BXOR:   if (n > 1) { st[--n - 1] = under ^ top; } break;
            case OP_LSHIFT: if (n > 1) { st[--n - 1] = (int64_t)((uint64_t)under << (top & 63)); } break;
            case OP_RSHIFT: if (n > 1) { st[--n - 1] = under >> (top & 63); } break;
            case OP_NEG:    if (n > 0) st[n - 1] = (int64_t)(0 - (uint64_t)top); break;
            case OP_NOT:    if (n > 0) st[n - 1] = !top; break;
            case OP_BNOT:   if (n > 0) st[n - 1] = ~top; break;
            case OP_ISCODE: if (n > 0) st[n - 1] = code == (uint32_t)top; break;
            case OP_ISTYPE: if (n > 0) st[n - 1] = (int64_t)c->type_raw & top; break;
            case OP_ISRACE: if (n > 0) st[n - 1] = (int64_t)c->race_raw & top; break;
            case OP_ISATTR: if (n > 0) st[n - 1] = (int64_t)c->attr_raw & top; break;
            case OP_ISSETCARD: if (n > 0) {
                const uint16_t want = (uint16_t)top;
                bool in = false;
                for (int i = 0; i < 4; ++i) {
                    const uint16_t s = (uint16_t)((uint64_t)c->setcode >> (i * 16));
                    if (s && (s & 0xFFF) == (want & 0xFFF) && (s & 0xF000 & (want & 0xF000)) == (want & 0xF000)) in = true;
                }
                st[n - 1] = in;
            } break;
            case OP_GETCODE: st[n++] = code; break;
            case OP_GETTYPE: st[n++] = c->type_raw; break;
            case OP_GETRACE: st[n++] = c->race_raw; break;
            case OP_GETATTR: st[n++] = c->attr_raw; break;
            case OP_ALIASES: alias = true; break;
            case OP_TOKENS:  token = true; break;
            default:         st[n++] = (int64_t)op; break;
        }
        if (n > 257) return false;
    }
    if (!g_declare_ops.empty() && (n != 1 || st[0] == 0)) return false;
    if (code == 78734254u || code == 13857930u) return true;    // Neo-Spacian Marine Dolphin, Neo-Spacian Twinkle Moss
    return (alias || !c->alias) && (token || (c->type_raw & (TYPE_MONSTER | TYPE_TOKEN)) != (TYPE_MONSTER | TYPE_TOKEN));
}

uint32_t AskingCard() {
    if (g_chain_links.empty()) return 0;
    if (g_chain_solving > 0) {
        for (const auto& cl : g_chain_links) if (cl.link == g_chain_solving) return cl.code;
        return 0;
    }
    return g_resolve_called ? 0 : g_chain_links.back().code;    // declared as it is activated
}

std::vector<SeenCard> SeenCards() {
    const uint8_t me = (uint8_t)(1u << (LocalSeat() & 1));
    std::vector<SeenCard> out;
    for (size_t i = g_seen.size(); i-- > 0; )
        if (g_seen[i].to & me) out.push_back({ g_seen[i].code, g_seen[i].con });
    return out;
}
std::vector<uint32_t> OwnDeckCards() {
    std::vector<uint32_t> out;
    for (uint32_t c : g_start_deck[LocalSeat() & 1][IsTagDuel() ? (TagDuelist() & 1) : 0])
        if (c && std::find(out.begin(), out.end(), c) == out.end()) out.push_back(c);
    return out;
}
std::vector<Declared> TakeDeclared() { std::vector<Declared> v; v.swap(g_declared); return v; }

// ── Card-order prompt (MSG_SORT_CARD) ────────────────────────────────────────
bool     AwaitingSort()    { return g_awaiting_sort; }
int      SortCount()       { return (int)g_sort_cards.size(); }
uint32_t SortCardCode(int i) {
    if (i < 0 || i >= (int)g_sort_cards.size()) return 0;
    return g_sort_cards[(size_t)i].code;
}
uint32_t SortCardSequence(int i) { return i < 0 || i >= (int)g_sort_cards.size() ? 0 : g_sort_cards[(size_t)i].sequence; }
bool     SortIsChain() { return g_sort_chain; }
// order[i] = the destination rank (0-based) for the i-th presented card. Must be a
// permutation of 0..count-1. Pass an empty vector to keep the current order.
void ChooseSortOrder(const std::vector<int>& order) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_sort) return;
    int n = (int)g_sort_cards.size();
    if (order.empty() || (int)order.size() != n) {
        int8_t cancel = -1;                       // keep current order
        EngineSetResponse( &cancel, sizeof(cancel));
        ELOG("[engine]   SORT_CARD -> keep order\n");
    } else {
        std::vector<int8_t> buf((size_t)n);
        for (int i = 0; i < n; ++i) buf[(size_t)i] = (int8_t)order[(size_t)i];
        EngineSetResponse( buf.data(), (int)(buf.size() * sizeof(int8_t)));
        ELOG("[engine]   SORT_CARD -> %d ranks\n", n);
    }
    g_awaiting_sort = false;
    g_sort_cards.clear();
    Process();
#else
    (void)order;
#endif
}

// ── Toss results (display-only) ──────────────────────────────────────────────
int  TossGeneration() { return g_toss_gen; }
bool TossIsDice()     { return g_toss_is_dice; }
int  TossPlayer()     { return g_toss_player; }
const std::vector<int>& TossValues() { return g_toss_values; }

// ── Shuffle pulses ───────────────────────────────────────────────────────────
// A counter per player, bumped every time the core reports that pile shuffled.
// The duel screen keeps the last value it saw and starts its animation when the
// two differ.
//
// A counter rather than a bool the screen clears: nothing here has to know when
// the screen has finished with it, two shuffles in quick succession are two
// distinct values rather than one flag set twice, and a screen that was not
// rendering (mid-transition, or the window hidden) simply resyncs on its next
// frame instead of playing a stale animation. Same level-driven reasoning as
// DuelEpoch.
namespace { uint32_t g_hand_shuffle_gen[2] = {0, 0};
            uint32_t g_deck_shuffle_gen[2] = {0, 0};
            uint32_t g_set_shuffle_gen[2]  = {0, 0}; }

uint32_t HandShuffleGen(int player) { return g_hand_shuffle_gen[player & 1]; }
uint32_t DeckShuffleGen(int player) { return g_deck_shuffle_gen[player & 1]; }
static bool g_quiet_shuffle[2] = {};
bool TakeQuietShuffle(int player) { const bool q = g_quiet_shuffle[player & 1]; g_quiet_shuffle[player & 1] = false; return q; }
uint32_t SetShuffleGen(int player)  { return g_set_shuffle_gen[player & 1]; }


// Zone ids and KACT_* bit values are named locally here rather than taken from
// the core's headers. ActivationBlockedAt below sits OUTSIDE the
// KAIDAN_HAVE_OCGCORE guard — the duel screen calls it whether or not a rules
// core was compiled in — and LOCATION_* / KACT_* only exist inside that guard.
// duel_state.hpp's ELOC_* mirror the core's location values and are always
// available; the KACT_* values are restated, with static_asserts that fail the
// build the moment they drift from the core's, in any build that HAS the core.
namespace {
constexpr uint32_t kActSetTurnLock = 0x1;      // KACT_SET_TURN_LOCK
constexpr uint32_t kActCannotAct   = 0x2;      // KACT_CANNOT_ACT
constexpr uint32_t kActFlipOk      = 0x4;      // KACT_FLIP_OK
constexpr uint32_t kActPresent     = 0x8000;   // KACT_PRESENT
constexpr uint32_t kActSafeBattle  = 0x10, kActSafeBattleIf = 0x40;   // KACT_SAFE_BATTLE(_IF)
constexpr uint32_t kActSafeEffect  = 0x20, kActSafeEffectIf = 0x80;   // KACT_SAFE_EFFECT(_IF)
constexpr uint32_t kActImmune      = 0x100, kActImmuneIf = 0x200;     // KACT_IMMUNE(_IF)
constexpr uint32_t kActNoAttack    = 0x400, kActNoEffects = 0x800;    // KACT_NO_ATTACK, KACT_NO_EFFECTS
constexpr uint32_t kActPierce      = 0x1000, kActOddDamage = 0x2000;  // KACT_PIERCE, KACT_ODD_DAMAGE
#if defined(KAIDAN_HAVE_OCGCORE)
static_assert(kActSetTurnLock == KACT_SET_TURN_LOCK, "KACT_SET_TURN_LOCK drifted from the core");
static_assert(kActCannotAct   == KACT_CANNOT_ACT,    "KACT_CANNOT_ACT drifted from the core");
static_assert(kActFlipOk      == KACT_FLIP_OK,       "KACT_FLIP_OK drifted from the core");
static_assert(kActPresent     == KACT_PRESENT,       "KACT_PRESENT drifted from the core");
static_assert(kActSafeBattle  == KACT_SAFE_BATTLE && kActSafeBattleIf == KACT_SAFE_BATTLE_IF, "KACT_SAFE_BATTLE drifted from the core");
static_assert(kActSafeEffect  == KACT_SAFE_EFFECT && kActSafeEffectIf == KACT_SAFE_EFFECT_IF, "KACT_SAFE_EFFECT drifted from the core");
static_assert(kActImmune      == KACT_IMMUNE && kActImmuneIf == KACT_IMMUNE_IF, "KACT_IMMUNE drifted from the core");
static_assert(kActPierce      == KACT_PIERCE && kActOddDamage == KACT_ODD_DAMAGE, "KACT_PIERCE drifted from the core");
static_assert(kActNoAttack    == KACT_NO_ATTACK && kActNoEffects == KACT_NO_EFFECTS, "KACT_NO_ATTACK drifted from the core");
static_assert((int)duel::ELOC_MZONE == LOCATION_MZONE, "ELOC_MZONE drifted from the core");
static_assert((int)duel::ELOC_SZONE == LOCATION_SZONE, "ELOC_SZONE drifted from the core");
#endif
} // namespace

// ── "This card provably cannot act right now" ────────────────────────────────
// Answers the question the face-down "asleep" wash needs and that the idle
// action list cannot: is this zone's card barred from activating (or, for a
// face-down monster, from being Flip Summoned) — asked at any moment, prompt
// open or not.
//
// Everything here now comes from the CORE, via the QUERY_KAIDAN_ACT extension
// (see third_party/ygopro-core/card.cpp). Two earlier attempts got this wrong in
// opposite directions and are worth remembering:
//
//   1. Scanning IdleActions(). That list only exists while a prompt is open, so
//      the wash blinked off at every phase transition and back on at the next
//      prompt.
//   2. Reimplementing the timing rules client-side. That flickered less but was
//      simply WRONG: it dimmed every Set Spell outside its owner's Main Phase,
//      when in fact a Set Normal / Continuous / Equip / Field Spell may be
//      activated the very turn it is Set, and it had no way to see a Trap whose
//      own effect lets it be used the turn it was Set (Trap Trick and friends),
//      so it dimmed cards the player could legally activate.
//
// The core knows all of it and now says so directly. No phase or turn-player
// term appears below, which is what keeps the wash stable: it changes when the
// game changes, not when the phase does.
int SafeFromBattle(uint32_t k)  { return (k & kActSafeBattle) ? 2 : (k & kActSafeBattleIf) ? 1 : 0; }
int SafeFromEffects(uint32_t k) { return (k & kActSafeEffect) ? 2 : (k & kActSafeEffectIf) ? 1 : 0; }
int UnaffectedByEffects(uint32_t k) { return (k & kActImmune) ? 2 : (k & kActImmuneIf) ? 1 : 0; }
bool Pierces(uint32_t k)            { return (k & kActPierce) != 0; }
bool OddBattleDamage(uint32_t k)    { return (k & kActOddDamage) != 0; }
bool HeldFromAttacking(uint32_t k)  { return (k & kActNoAttack) != 0; }
bool HeldFromEffects(uint32_t k)    { return (k & kActNoEffects) != 0; }
bool ActivationBlockedAt(uint8_t location, uint32_t sequence, uint8_t controller) {
    const uint8_t l7 = (uint8_t)(location & 0x7F);
    if (l7 != (uint8_t)duel::ELOC_MZONE && l7 != (uint8_t)duel::ELOC_SZONE) return false;

    const int p = controller & 1;
    duel::State& st = duel::Current();
    duel::Board& b  = st.players[p];

    const duel::CardInst* c = nullptr;
    if (l7 == (uint8_t)duel::ELOC_MZONE) {
        if (sequence < (uint32_t)duel::Board::kMonsterZones) c = &b.monster[sequence];
        else if (sequence >= 5 && sequence < 7)              c = &b.extra_mon[sequence - 5];
    } else {
        if (sequence < (uint32_t)duel::Board::kSpellZones)   c = &b.spell[sequence];
        else if (sequence == 5)                              c = &b.field;
        else if (sequence == 6 || sequence == 7)             c = &b.pzone[sequence - 6];
    }
    if (!c || c->id == 0) return false;

    // A face-up card with nothing to do right now is not asleep — it simply has
    // no trigger this instant — so it never answers true. Only a face-down card
    // can wear the wash.
    if (c->face_up) return false;

    // STATUS_DISABLED / STATUS_FORBIDDEN, already parsed out of QUERY_STATUS.
    if (c->negated) return true;

    const uint32_t k = c->kact_flags;

    // Nothing has been reported for this zone yet — either the very first frames
    // of a duel before the first RefreshFieldStats, or a stock ygopro-core built
    // without the QUERY_KAIDAN_ACT extension. Either way the honest answer is
    // "no idea", and the honest DRAWING of "no idea" is to leave the card alone.
    // This has to be a positive presence bit rather than a zero test, because
    // zero is also a perfectly meaningful answer: a face-down monster reports no
    // KACT_FLIP_OK precisely when it CANNOT be Flip Summoned, which is exactly
    // the case the wash exists for.
    if (!(k & kActPresent)) return false;

    // Something is actively forbidding activation (EFFECT_CANNOT_ACTIVATE /
    // EFFECT_CANNOT_TRIGGER). This is the case the previous version could not
    // see at all, because those are field effects with no card-status bit.
    if (k & kActCannotAct) return true;

    // Face-down monster: the only question is whether it is ELIGIBLE to be Flip
    // Summoned. The core answers ignoring phase and turn player, so this is
    // stable all game, and false exactly when the monster was Set this turn, has
    // already been summoned/flipped/repositioned this turn, or is under a
    // position lock.
    if (l7 == (uint8_t)duel::ELOC_MZONE) return (k & kActFlipOk) == 0;

    // Face-down Spell/Trap: asleep only if the core says the turn it was Set
    // actually restricts it. A Set Normal Spell does not earn this bit (it may
    // be activated the same turn), and neither does a Trap carrying a usable
    // EFFECT_TRAP_ACT_IN_SET_TURN.
    return (k & kActSetTurnLock) != 0;
}

// A replay stepping backwards re-feeds the whole recorded stream in one call;
// every buffer of it was logged when it was first played, and writing (and
// flushing) those lines again is most of what that rebuild would cost.
void SetLogMuted(bool muted) { g_log_muted = muted; }

void DebugLog(const char* fmt, ...) {
    if (g_log_muted) return;
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    {
        std::lock_guard<std::mutex> lk(g_log_mtx);   // see g_log_mtx
        EnsureLog();
        if (g_log) { std::fputs(buf, g_log); std::fputc('\n', g_log); std::fflush(g_log); }
    }
    // Surface UI-side diagnostics in the Console tab too — from the main thread
    // only, since the Console list is read while drawing.
    if (std::this_thread::get_id() == g_log_main_thread) KaidanConsolePush(buf);
}

// ── In-game Console accessors ────────────────────────────────────────────────
const std::deque<ConsoleLine>& ConsoleLog() { return g_console; }
void ClearConsoleLog() { g_console.clear(); g_console_errors = 0; }
int  ConsoleErrorCount() { return g_console_errors; }

// ── Card-selection accessors / actions ───────────────────────────────────────
bool AwaitingCardSelect() { return g_awaiting_cardsel; }
const std::vector<CardChoice>& CardChoices() { return g_card_choices; }
// The kind of selection waiting, or the one just answered while its picks are held in sight.
static int SelMode() { return g_mat_hold ? g_hold_mode : g_awaiting_cardsel ? (int)g_cardsel_mode : -1; }
int  CardSelectMin() { return g_cardsel_min; }
int  CardSelectMax() { return g_cardsel_max; }
int  CardSelectSumTarget() {
    return SelMode() == SELMODE_SUM ? (int)g_sum_acc : -1;
}
bool CardSelectIsCounter() {
    return g_awaiting_cardsel && g_cardsel_mode == SELMODE_COUNTER;
}
int  CardSelectCounterGoal() { return CardSelectIsCounter() ? g_counter_goal : 0; }
int  CardSelectCounterMarked() {
    int s = 0;
    if (CardSelectIsCounter())
        for (int m : g_counter_marks) s += m;
    return s;
}
int  CardSelectCounterMarkAt(uint8_t location, uint32_t sequence, uint8_t controller) {
    if (!CardSelectIsCounter()) return 0;
    for (size_t i = 0; i < g_card_choices.size() && i < g_counter_marks.size(); ++i) {
        const CardChoice& c = g_card_choices[i];
        if (c.controller == controller && (c.location & 0x7F) == (location & 0x7F) &&
            c.sequence == sequence)
            return g_counter_marks[i];
    }
    return 0;
}
int  CardSelectedCount() { return (int)g_card_selected.size(); }
int  CardPickedCount() {
    if (!g_awaiting_cardsel) return 0;
    if (!g_cardsel_unselect) return (int)g_card_selected.size();
    // Incremental picks: the core re-asks after each one and flags the cards
    // already chosen, so the count carries across those re-asks.
    int n = 0;
    for (auto& c : g_card_choices) if (c.selected) ++n;
    return n;
}

// Defined further down; forward-declared so the selectability gates below can
// share the exact same SUM / count logic the field and hand paths use.
static bool CanAddMore();
static bool SumCandidateSelectable(const CardChoice& cand);

bool IsSelectableCard(uint32_t code) {
    if (!g_awaiting_cardsel) return false;
    // Core-driven incremental (unselect) mode: the core validates each pick, so
    // any listed candidate is clickable.
    if (g_cardsel_unselect) {
        for (auto& c : g_card_choices) if (c.code == code) return true;
        return false;
    }
    // Otherwise apply the SAME gate the field/hand paths use, so the pile
    // browser / preview list doesn't re-offer cards the no-waste rule forbids.
    // Duplicates share a passcode: an already-picked copy stays clickable (to
    // unpick); an unpicked copy is gated by the mode. (Without this, a SUM
    // prompt such as a Level-8 ritual would wrongly re-list a Level 2 whenever
    // the candidates were shown through the browser rather than in-hand.)
    const CardChoice* match = nullptr;
    for (auto& c : g_card_choices) {
        if (c.code != code) continue;
        bool picked = false;
        for (int idx : g_card_selected) if (idx == c.index) { picked = true; break; }
        if (picked) return true;         // already chosen — allow unpick
        if (!match) match = &c;          // first unpicked copy of this code
    }
    if (!match) return false;
    if (g_cardsel_mode == SELMODE_SUM) return SumCandidateSelectable(*match);
    return CanAddMore();
}




// ── On-field selection (effect targets on the board) ─────────────────────────
#if defined(KAIDAN_HAVE_OCGCORE)
static void SendCardSelection();   // defined below

// Weight of a single choice for weighted prompts (tribute value / sum param).
// Plain candidates report weight 0, counted as 1 wherever a weight is needed.
static int ChoiceWeight(int idx) {
    for (auto& c : g_card_choices)
        if (c.index == idx) return c.weight > 0 ? c.weight : 1;
    return 1;
}
// Summed weight of the cards the player has picked so far (tribute / sum modes).
static int SelectedWeightSum() {
    int s = 0;
    for (int idx : g_card_selected) s += ChoiceWeight(idx);
    return s;
}
// True once the current picks satisfy the prompt and should be sent to the core.
// The rule depends on the mode: a plain pick sends at min COUNT, a tribute pick
// sends once the summed tribute VALUE reaches min, and sum/counter prompts are
// finished explicitly (right-click / reaching the counter goal) rather than here.
static bool SelectionMeetsMin() {
    if (g_cardsel_mode == SELMODE_TRIBUTE)
        return SelectedWeightSum() >= g_cardsel_min;
    if (g_cardsel_mode == SELMODE_SUM || g_cardsel_mode == SELMODE_COUNTER)
        return false;   // finished explicitly (right-click confirm / counter goal)
    // NORMAL: only auto-send once no further card may be added. When min < max the
    // player finishes explicitly with a right-click, so an optional pick (min 0) can
    // be declined and a range pick (e.g. 1-2) can actually reach more than the
    // minimum. Exact prompts (min == max) still fire the moment they're satisfied.
    return (int)g_card_selected.size() >= g_cardsel_max;
}
// True while the player may still add another card. Every mode caps the number of
// cards at max. SUM mode (ritual tributes, Synchro-style level sums) ALSO caps by
// value: once the picked levels reach the target you can't add more, so you can't
// tribute past the required Level. The "must" cards count toward the target, so the
// selectable picks only need to cover the remainder (acc − must total).
static bool CanAddMore() {
    if ((int)g_card_selected.size() >= g_cardsel_max) return false;
    if (g_cardsel_mode == SELMODE_SUM) {
        int must_sum = 0;
        for (auto& c : g_sum_must) must_sum += (c.weight > 0 ? c.weight : 1);
        int target = (int)g_sum_acc - must_sum;
        if (target < 0) target = 0;
        return SelectedWeightSum() < target;   // stop once the levels reach the target
    }
    return true;
}

// ── SELECT_SUM no-waste selectability (ports EdoPro's check) ──────────────────
// A card's two possible values (some tributes "count as Level X or Y").
static int SumOpMin(const CardChoice& c) {
    int o1 = c.weight, o2 = c.weight2;
    return (o2 > 0 && o1 > o2) ? o2 : o1;
}
#endif

bool CardSelectOneByOne() { return g_mat_hold ? g_hold_unselect : g_awaiting_cardsel && g_cardsel_unselect; }
int  CardSelectWanted() { return CardSelectOneByOne() ? g_cardsel_wanted : g_cardsel_max; }
bool CardSelectIsTribute() { return SelMode() == SELMODE_TRIBUTE; }
// Each card picked, those of the held prompt included.
template <class F> static void EachPicked(F&& f) {
    if (g_mat_hold) { for (auto& c : g_mat_hold_choices) if (c.selected) f(c); return; }
    for (auto& c : g_card_choices)
        if (g_cardsel_unselect ? c.selected : std::find(g_card_selected.begin(), g_card_selected.end(), c.index) != g_card_selected.end()) f(c);
}
int  CardSelectProgress() {
    if (SelMode() < 0) return 0;
    const bool worth = CardSelectIsTribute();
    int n = 0;
    EachPicked([&](const CardChoice& c) { n += worth && c.weight > 0 ? c.weight : 1; });
    return n;
}
int  CardSelectSumPicked() {
    // A card may count as either of two values: read the picks as the target when they can
    // make it, else by their first value.
    std::vector<int> sums(1, 0);
    int first = 0;
    auto add = [&](const CardChoice& c) {
        const int v = c.weight > 0 ? c.weight : 1;
        first += v;
        const size_t n = sums.size();
        if (c.weight2 > 0 && c.weight2 != v && n <= 256)
            for (size_t i = 0; i < n; ++i) sums.push_back(sums[i] + c.weight2);
        for (size_t i = 0; i < n; ++i) sums[i] += v;
    };
    for (auto& c : g_sum_must) add(c);
    EachPicked(add);
    for (int t : sums) if (t == (int)g_sum_acc) return t;
    return first;
}

#if defined(KAIDAN_HAVE_OCGCORE)
// Is there a subset of `vals` (from idx) whose min-values sum S lands in [lo,hi]?
// Used to decide whether a partial pick can still be completed WITHOUT waste — the
// [lo,hi] window is exactly "enough to reach the target, but not so much that the
// smallest card becomes removable".
// Memoised on (idx, lo), which is the whole state.
//
// `hi - lo` is invariant down the recursion — both branches subtract the same `m`
// from each — so `hi` is a function of `lo` and carries no information of its own.
// And `lo` only ever shrinks, and only on the branch guarded by `lo > m`, so it
// stays within [1, lo0]. That makes the reachable state space (idx x lo0) rather
// than the 2^idx the plain recursion explores.
//
// This matters because of where it is called from: the grouped selection browser
// asks IsSelectableAt about every candidate, every frame, for as long as the
// player is looking at the prompt — and ritual tributes are exactly a SELECT_SUM
// with a dozen candidates spanning hand and field. The early return on success
// hides it; the expensive answer is "no", which is precisely the one the no-waste
// filter exists to compute. Unmemoised, 16 candidates is on the order of a million
// nodes per frame, with a heap allocation per node's parent. Memoised it is a few
// hundred, and lo0 is a level total so the table is a few dozen bytes.
//
// -1 = not yet computed, 0 = false, 1 = true.
static bool SumCheckMinMemo(const std::vector<int>& vals, size_t idx, int lo, int hi,
                            std::vector<int8_t>& memo, int lo0) {
    if (idx >= vals.size()) return false;
    const size_t slot = idx * (size_t)(lo0 + 1) + (size_t)lo;
    if (memo[slot] >= 0) return memo[slot] != 0;
    const int m = vals[idx];
    bool r;
    if (m >= lo && m <= hi)                                                  r = true;
    else if (lo > m && SumCheckMinMemo(vals, idx+1, lo-m, hi-m, memo, lo0))  r = true;
    else                                                                     r =
        SumCheckMinMemo(vals, idx+1, lo, hi, memo, lo0);
    memo[slot] = r ? (int8_t)1 : (int8_t)0;
    return r;
}

static bool SumCheckMin(const std::vector<int>& vals, size_t idx, int lo, int hi) {
    if (idx >= vals.size() || lo < 1) return false;
    // The table is (vals.size() x lo+1) bytes. A pathological `lo` — a card with an
    // absurd level total, or a malformed script — would make that large for no
    // benefit, so above a sane ceiling fall back to the plain recursion, which is
    // what this was before and is still correct.
    if (lo > 512) {
        const int m = vals[idx];
        if (m >= lo && m <= hi) return true;
        if (lo > m && SumCheckMin(vals, idx + 1, lo - m, hi - m)) return true;
        return SumCheckMin(vals, idx + 1, lo, hi);
    }
    std::vector<int8_t> memo(vals.size() * (size_t)(lo + 1), (int8_t)-1);
    return SumCheckMinMemo(vals, idx, lo, hi, memo, lo);
}
// For a SELECT_SUM prompt in "at least / no waste" mode (g_sum_mode != 0), decide
// whether an unpicked candidate could belong to SOME valid final selection given
// what's already picked. Mirrors EdoPro so cards that can only ever be wasteful
// (e.g. a Level 2 when the target is 8 and only Level 4s exist) are never offered.
static bool SumCandidateSelectable(const CardChoice& cand) {
    // g_sum_mode == 0 is the exact-sum / count-bounded variant (a different rule);
    // fall back to the simple growth cap there. The no-waste logic below is for the
    // "at least" mode (g_sum_mode != 0), which is what ritual tributes use.
    if (g_sum_mode == 0) return CanAddMore();
    // Accumulate the picked set (must cards are always included).
    int sumc = 0, mm = -1;
    auto acc_card = [&](const CardChoice& c) {
        int om = SumOpMin(c);
        sumc += om;
        if (mm < 0 || om < mm) mm = om;
    };
    for (auto& mc : g_sum_must) acc_card(mc);
    for (int idx : g_card_selected)
        for (auto& c : g_card_choices) if (c.index == idx) { acc_card(c); break; }

    const int acc = (int)g_sum_acc;
    if (acc <= sumc) return false;   // already satisfied — nothing more to add

    // Min-values of the OTHER unpicked candidates (the pool available to finish).
    auto build_left = [&](const CardChoice& exclude) {
        std::vector<int> left;
        for (auto& c : g_card_choices) {
            if (&c == &exclude) continue;
            bool picked = false;
            for (int idx : g_card_selected) if (c.index == idx) { picked = true; break; }
            if (!picked) left.push_back(SumOpMin(c));
        }
        return left;
    };

    // Try each of the candidate's possible values (o1, and o2 if present).
    int vals[2] = { cand.weight, cand.weight2 };
    for (int vi = 0; vi < 2; ++vi) {
        int m = vals[vi];
        if (vi == 1 && m <= 0) break;      // no second value
        if (m <= 0) continue;
        int sums = sumc + m;
        int ms   = (mm < 0 || m < mm) ? m : mm;
        if (sums >= acc) {
            if (sums - ms < acc) return true;   // reaches target, not wasteful
        } else {
            std::vector<int> left = build_left(cand);
            if (SumCheckMin(left, 0, acc - sums, acc - sums + ms - 1)) return true;
        }
    }
    return false;
}
// ── Retry snapshots for the COMMAND prompts ──────────────────────────────────
// Same contract as the card-selection pair below, and it was missing here, which
// is what turned one rejected answer into a hard lock.
//
// The sequence that froze a duel: the player picks an idle action →
// SendIdleResponse feeds the core and clears g_awaiting_idle AND g_idle_actions
// (correct — the window is answered) → the core REJECTS the answer and replies
// MSG_RETRY. The core does not re-send MSG_SELECT_IDLECMD; it simply sits at the
// same step waiting to re-read a response. So the client is left with no
// awaiting flag and an empty action list — the board shows nothing clickable,
// there is no way to send a valid answer, and every Process() pass draws another
// MSG_RETRY forever. That is the "options vanished and the game froze" report.
//
// Snapshotting on the way in and restoring on RETRY re-opens exactly the window
// the core is still sitting on, so the player can answer it again.
static std::vector<IdleAction>   g_retry_idle_actions;
static int                       g_retry_idle_seat = -1;
static bool                      g_retry_can_bp = false, g_retry_can_ep = false,
                                 g_retry_can_shuffle = false;
// A snapshot is only good for a RETRY that arrives with NOTHING in between —
// exactly the lifetime g_last_prompt already uses for the small prompts. Any
// other message means our answer was ACCEPTED and the core has moved on, so the
// window we saved is no longer the one it is sitting on; restoring it then would
// re-open a dead menu on top of whatever the core really wants (and, on a LAN
// host, make LocalPromptPending() true forever so the peer's answer is discarded
// every pass). Set when a snapshot is taken, cleared by the next non-RETRY
// message in the parse loop.
static int                       g_retry_valid_type = 0;   // 0 = no live snapshot
// (g_retry_last_idle_cmd / g_retry_last_battle_cmd live near the top of the file,
//  above the send helpers that write them.)
static std::vector<ChainOption>  g_retry_chain_options;
static int                       g_retry_chain_seat = -1;
static bool                      g_retry_chain_forced = false;
static std::vector<BattleAction> g_retry_battle_actions;
static int                       g_retry_battle_seat = -1;
static bool                      g_retry_can_m2 = false, g_retry_can_bp_ep = false;

static void SnapshotIdleForRetry() {
    g_retry_valid_type   = MSG_SELECT_IDLECMD;
    g_retry_idle_actions = g_idle_actions;
    g_retry_idle_seat    = g_idle_seat;
    g_retry_can_bp       = g_can_bp;
    g_retry_can_ep       = g_can_ep;
    g_retry_can_shuffle  = g_can_shuffle;
}
static void RestoreIdleFromRetry() {
    if (g_retry_idle_seat < 0) return;   // never snapshotted — nothing to re-open
    g_idle_actions  = g_retry_idle_actions;
    g_idle_seat     = g_retry_idle_seat;
    g_can_bp        = g_retry_can_bp;
    g_can_ep        = g_retry_can_ep;
    g_can_shuffle   = g_retry_can_shuffle;
    // The phase buttons are armed optimistically when the window is parsed, so a
    // rejection here means the core does NOT actually allow that transition. Take
    // it off the board — otherwise the player clicks the same lit button, gets the
    // same RETRY, and the duel still looks frozen even though it recovered.
    if (g_retry_last_idle_cmd == 6) g_can_bp      = false;
    if (g_retry_last_idle_cmd == 7) g_can_ep      = false;
    if (g_retry_last_idle_cmd == 8) g_can_shuffle = false;
    g_retry_last_idle_cmd = -1;   // consumed: never disarm a later window with it
    g_awaiting_idle   = true;
    g_awaiting_battle = false;   // exactly one command window may be live
    g_awaiting_chain  = false;
    g_remote_prompt   = false;
}
static void SnapshotChainForRetry() {
    g_retry_valid_type    = MSG_SELECT_CHAIN;
    g_retry_chain_options = g_chain_options;
    g_retry_chain_seat    = g_chain_seat;
    g_retry_chain_forced  = g_chain_forced;
}
static void RestoreChainFromRetry() {
    if (g_retry_chain_seat < 0) return;
    g_chain_options  = g_retry_chain_options;
    g_chain_seat     = g_retry_chain_seat;
    g_chain_forced   = g_retry_chain_forced;
    g_awaiting_chain  = true;
    g_awaiting_idle   = false;
    g_awaiting_battle = false;
    g_remote_prompt   = false;
}
static void SnapshotBattleForRetry() {
    g_retry_valid_type     = MSG_SELECT_BATTLECMD;
    g_retry_battle_actions = g_battle_actions;
    g_retry_battle_seat    = g_battle_seat;
    g_retry_can_m2         = g_can_m2;
    g_retry_can_bp_ep      = g_can_bp_ep;
}
static void RestoreBattleFromRetry() {
    if (g_retry_battle_seat < 0) return;
    g_battle_actions  = g_retry_battle_actions;
    g_battle_seat     = g_retry_battle_seat;
    g_can_m2          = g_retry_can_m2;
    g_can_bp_ep       = g_retry_can_bp_ep;
    if (g_retry_last_battle_cmd == 2) g_can_m2    = false;
    if (g_retry_last_battle_cmd == 3) g_can_bp_ep = false;
    g_retry_last_battle_cmd = -1;   // consumed
    g_awaiting_battle = true;
    g_awaiting_idle   = false;
    g_awaiting_chain  = false;
    g_remote_prompt   = false;
}
static void ClearRetrySnapshots() {
    g_retry_valid_type      = 0;
    g_retry_last_idle_cmd   = -1;
    g_retry_last_battle_cmd = -1;
    g_retry_chain_options.clear();
    g_retry_chain_seat = -1;
    g_retry_chain_forced = false;
    g_retry_idle_actions.clear();
    g_retry_idle_seat = -1;
    g_retry_can_bp = g_retry_can_ep = g_retry_can_shuffle = false;
    g_retry_battle_actions.clear();
    g_retry_battle_seat = -1;
    g_retry_can_m2 = g_retry_can_bp_ep = false;
}

// Save / restore the active card-selection prompt so a MSG_RETRY can re-open it
// (the core re-reads the next response rather than re-sending the prompt).
static void SnapshotCardSelForRetry() {
    g_retry_choices      = g_card_choices;
    g_retry_min          = g_cardsel_min;
    g_retry_max          = g_cardsel_max;
    g_retry_mode         = g_cardsel_mode;
    g_retry_sum_acc      = g_sum_acc;
    g_retry_sum_mode     = g_sum_mode;
    g_retry_sum_must     = g_sum_must;
    g_retry_counter_type = g_counter_type;
    g_retry_counter_goal = g_counter_goal;
}
static void RestoreCardSelFromRetry() {
    g_card_choices  = g_retry_choices;
    g_card_selected.clear();
    g_cardsel_min   = g_retry_min;
    g_cardsel_max   = g_retry_max;
    g_cardsel_mode  = g_retry_mode;
    g_sum_acc       = g_retry_sum_acc;
    g_sum_mode      = g_retry_sum_mode;
    g_sum_must      = g_retry_sum_must;
    g_counter_type  = g_retry_counter_type;
    g_counter_goal  = g_retry_counter_goal;
    g_counter_marks.assign(g_card_choices.size(), 0);
    g_awaiting_cardsel = true;
    g_cardsel_unselect = false;
    g_cardsel_serial++;
}
// SELECT_COUNTER response: a raw int16 per selectable card (in order) = how many
// counters to pull off that card. Their sum must equal the requested total.
static void SendCounterSelection() {
    std::vector<int16_t> resp(g_card_choices.size(), 0);
    for (size_t i = 0; i < g_card_choices.size() && i < g_counter_marks.size(); ++i)
        resp[i] = (int16_t)g_counter_marks[i];
    EngineSetResponse( resp.data(),
                        (int)(resp.size() * sizeof(int16_t)));
    ELOG("[engine] counter-select: SEND %zu card(s), goal=%d\n",
         resp.size(), g_counter_goal);
    g_awaiting_cardsel = false;
    g_cardsel_mode = SELMODE_NORMAL;
    g_card_choices.clear();
    g_card_selected.clear();
    g_counter_marks.clear();
    g_select_hint.clear(); g_select_hint_desc = 0;
    Process();
}
// Click handling for SELECT_COUNTER: bump the counters marked on one card, capped
// both by that card's counter total and by what's still needed to reach the goal.
// Clicking a card already at that ceiling wraps it back to 0 so a misclick can be
// corrected. Sends automatically once the grand total equals the goal.
static void MarkCounterAt(int choice_idx) {
    if (choice_idx < 0 || choice_idx >= (int)g_card_choices.size()) return;
    if ((int)g_counter_marks.size() != (int)g_card_choices.size())
        g_counter_marks.assign(g_card_choices.size(), 0);
    int cap = g_card_choices[choice_idx].weight;      // counters currently on the card
    int others = 0;
    for (int i = 0; i < (int)g_counter_marks.size(); ++i)
        if (i != choice_idx) others += g_counter_marks[i];
    int room = g_counter_goal - others;               // headroom toward the goal
    if (room > cap) room = cap;
    if (room < 0)  room = 0;
    int next = g_counter_marks[choice_idx] + 1;
    if (next > room) next = 0;                         // wrap past the useful ceiling
    g_counter_marks[choice_idx] = next;
    ELOG("[engine] counter-mark: card#%d -> %d (goal=%d, others=%d)\n",
         choice_idx, next, g_counter_goal, others);
    if (others + next == g_counter_goal) SendCounterSelection();
}
#endif
// Match a candidate by its board position. Handles both normal field cards (the
// candidate's location is exactly the clicked zone) AND Xyz materials (overlay
// units), whose location has the OVERLAY bit (0x80) set and whose sequence is the
// HOST monster's zone — so clicking the host monster targets its material.
static bool choice_at(const CardChoice& c, uint8_t location, uint32_t sequence,
                      uint8_t controller) {
    if (c.controller != controller) return false;
    // Exact zone match (normal monster/spell target).
    if (c.location == location && c.sequence == sequence) return true;
    // Overlay material: location is (0x80 | host-location), sequence = host zone.
    if ((c.location & 0x80) && (c.location & 0x7F) == (location & 0x7F) &&
        c.sequence == sequence)
        return true;
    return false;
}
bool IsSelectableAt(uint8_t location, uint32_t sequence, uint8_t controller, uint32_t code) {
    if (!g_awaiting_cardsel) return false;
    (void)code;
    for (auto& c : g_card_choices)
        if (choice_at(c, location, sequence, controller)) {
            if (g_cardsel_unselect) return true;   // core-driven incremental mode
            // Already-picked cards stay clickable (to unpick).
            for (int idx : g_card_selected) if (idx == c.index) return true;
            // SUM prompts: only offer cards that can still be part of a valid,
            // non-wasteful selection (a Level 2 with an 8 target and only 4s is not).
            if (g_cardsel_mode == SELMODE_SUM) return SumCandidateSelectable(c);
            return CanAddMore();
        }
    return false;
}
bool IsSelectedAt(uint8_t location, uint32_t sequence, uint8_t controller) {
    if (!g_awaiting_cardsel) return false;
    // In incremental (unselect) mode the core tells us which cards are already
    // chosen via their `selected` flag — render those as picked.
    if (g_cardsel_unselect) {
        for (auto& c : g_card_choices)
            if (c.selected && choice_at(c, location, sequence, controller)) return true;
        return false;
    }
    for (int idx : g_card_selected)
        for (auto& c : g_card_choices)
            if (c.index == idx && choice_at(c, location, sequence, controller))
                return true;
    return false;
}
void SelectCardAt(uint8_t location, uint32_t sequence, uint8_t controller) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_cardsel) return;
    int idx = -1;
    for (auto& c : g_card_choices)
        if (choice_at(c, location, sequence, controller)) { idx = c.index; break; }
    if (idx < 0) return;
    if (g_cardsel_mode == SELMODE_COUNTER) {
        // Clicking a card marks another of its counters for removal (SELECT_COUNTER).
        MarkCounterAt(idx);
        return;
    }
    if (g_cardsel_unselect) {
        // One toggle per prompt: send the clicked card's combined index. The core
        // ADDS it if it was selectable, or REMOVES it if it was already selected
        // (the index encodes which), then re-prompts with the updated state.
        g_card_selected.clear();
        g_card_selected.push_back(idx);
        SendCardSelection();
        return;
    }
    bool already = false;
    for (size_t k = 0; k < g_card_selected.size(); ++k)
        if (g_card_selected[k] == idx) {
            g_card_selected.erase(g_card_selected.begin() + k);
            already = true; break;
        }
    if (!already && CanAddMore())
        g_card_selected.push_back(idx);
    ELOG("[engine] card-select(field): loc=%02X seq=%u con=%u -> %d/%d (min=%d)\n",
         location, sequence, controller, (int)g_card_selected.size(),
         g_cardsel_max, g_cardsel_min);
    if (SelectionMeetsMin())
        SendCardSelection();
#else
    (void)location; (void)sequence; (void)controller;
#endif
}

#if defined(KAIDAN_HAVE_OCGCORE)
// Hold the core's next step for a moment (the pacing pause does the waiting
// and PaceTick resumes it), with the answered prompt kept for drawing.
static void BeginMaterialHold() {
    g_mat_hold    = true;
    g_pace_paused = true;
    g_pace_timer  = 0.45f;
    ELOG("[engine] card-select: material hold (%.2fs)\n", g_pace_timer);
}
#endif
bool MaterialHoldActive() { return g_mat_hold; }
int  MaterialHoldPicked() {
    if (!g_mat_hold) return 0;
    int n = 0;
    for (const auto& c : g_mat_hold_choices) if (c.selected) ++n;
    return n;
}
bool MaterialHoldAt(uint8_t location, uint32_t sequence, uint8_t controller) {
    if (!g_mat_hold) return false;
    for (const auto& c : g_mat_hold_choices)
        if (c.selected && choice_at(c, location, sequence, controller)) return true;
    return false;
}

#if defined(KAIDAN_HAVE_OCGCORE)
static void SendCardSelection() {
    uint8_t buf[512]; int bp = 0;
    g_hold_mode = (int)g_cardsel_mode; g_hold_unselect = g_cardsel_unselect; g_hold_hint = g_select_hint;
    auto put32 = [&](uint32_t v){
        if (bp + 4 <= (int)sizeof(buf)) { std::memcpy(buf+bp, &v, 4); bp += 4; }
    };
    if (g_cardsel_unselect) {
        // SELECT_UNSELECT_CARD: send ONE chosen card; the core re-prompts for the
        // next one. Format: int32(count=1), int32(index). (No leading type field.)
        int idx = g_card_selected.empty() ? 0 : g_card_selected.back();
        put32((uint32_t)1);
        put32((uint32_t)idx);
        // A material ADDED (not one clicked off again) is held a moment: this
        // may be the last one, and the core gives no word of that in advance.
        bool adds = false;
        for (const auto& c : g_card_choices) if (c.index == idx) { adds = !c.selected; break; }
        const bool hold = adds && SelectIsSummonMaterial();
        if (hold) {
            g_mat_hold_choices = g_card_choices;
            for (auto& c : g_mat_hold_choices) if (c.index == idx) c.selected = true;
        }
        EngineSetResponse( buf, bp);
        ELOG("[engine] card-select(unselect): SEND idx=%d\n", idx);
        g_awaiting_cardsel = false;
        g_cardsel_unselect = false;
        g_card_choices.clear();
        g_card_selected.clear();
        if (hold) BeginMaterialHold();
        else      Process();
        return;
    }
    // EXACT format the core's parse_response_cards expects (playerop.cpp:237):
    //   int32 type (0 = uint32-index list), uint32 count, uint32 index×count.
    std::sort(g_card_selected.begin(), g_card_selected.end());
    if (g_select_hint_desc == 509 && g_chain_solving != 0 && g_card_selected.size() == 1)
        for (const auto& c : g_card_choices)
            if (c.index == g_card_selected[0]) {
                const Card* cd = card_db::Find(c.code);
                g_ritual_picked = cd && (cd->type_raw & TYPE_RITUAL) && (cd->type_raw & TYPE_MONSTER);
            }
    const bool hold = SelectIsSummonMaterial() && !g_card_selected.empty();
    if (hold) {
        g_mat_hold_choices = g_card_choices;
        for (auto& c : g_mat_hold_choices)
            c.selected = std::find(g_card_selected.begin(), g_card_selected.end(), c.index) != g_card_selected.end();
    }
    int n = (int)g_card_selected.size();
    put32((uint32_t)0);          // type = 0  → uint32-index list mode
    put32((uint32_t)n);          // count
    for (int i = 0; i < n; ++i)  // each selected index
        put32((uint32_t)g_card_selected[i]);
    EngineSetResponse( buf, bp);
    char hx[256]; int hp = 0;
    for (int i = 0; i < bp && hp < 246; ++i)
        hp += std::snprintf(hx+hp, sizeof(hx)-hp, "%02X ", buf[i]);
    ELOG("[engine] card-select: SEND %d card(s)  bytes=%s\n", n, hx);
    g_awaiting_cardsel = false;
    g_card_choices.clear();
    g_card_selected.clear();
    g_select_hint.clear(); g_select_hint_desc = 0;   // caption applied to this prompt only
    g_cardsel_mode = SELMODE_NORMAL;   // next prompt sets its own mode
    if (hold) BeginMaterialHold();
    else      Process();
}
#endif





// Sequence-aware variant of IsCodeSelectedInLocation. Matching by code alone lit
// the "selected" rim on EVERY hand copy of a card when only one physical copy was
// actually chosen (multiple identical passcodes in hand share a code but not a
// sequence). This pins the check to the ONE candidate whose hand SEQUENCE matches,
// so exactly the clicked copy shows the chosen highlight. Falls back to code-only
// behaviour if no candidate carries this sequence (e.g. a prompt that doesn't
// report per-copy sequence), so nothing regresses for single-copy cases.
bool IsCardSelectedAt(uint32_t code, uint8_t location, uint32_t sequence,
                      uint8_t controller) {
    if (!g_awaiting_cardsel) return false;
    if (g_cardsel_unselect) {
        for (auto& c : g_card_choices)
            if (c.selected && c.code == code &&
                (c.location & 0x7F) == (location & 0x7F) &&
                c.sequence == sequence && c.controller == controller)
                return true;
        return false;
    }
    for (int idx : g_card_selected)
        for (auto& c : g_card_choices)
            if (c.index == idx && c.code == code &&
                (c.location & 0x7F) == (location & 0x7F) &&
                c.sequence == sequence && c.controller == controller)
                return true;
    return false;
}

// Sequence-aware companion to IsSelectableInLocation, same rationale: only the
// physical copy at this hand sequence should read as a valid, clickable target,
// not every copy sharing the passcode. Controller-matched too, so a test duel
// (where both players' hands are on screen) can't confuse the two seats' copies.
bool IsCardSelectableAt(uint32_t code, uint8_t location, uint32_t sequence,
                        uint8_t controller) {
    if (!g_awaiting_cardsel) return false;
    for (auto& c : g_card_choices)
        if (c.code == code && (c.location & 0x7F) == (location & 0x7F) &&
            c.sequence == sequence && c.controller == controller) {
            if (g_cardsel_unselect) return true;
            for (int idx : g_card_selected) if (idx == c.index) return true;
            if (g_cardsel_mode == SELMODE_SUM) return SumCandidateSelectable(c);
            return CanAddMore();
        }
    return false;
}

int CardSelectLocation() {
    if (!g_awaiting_cardsel || g_card_choices.empty()) return 0;
    return (int)g_card_choices.front().location;
}

// Bumps every time a new SELECT_CARD/UNSELECT prompt opens; the UI compares it to
// detect a prompt change and re-sync its card browser.
int CardSelectSerial() { return g_cardsel_serial; }

// Passcodes of the current SELECT_CARD candidates that are overlay materials.
// Used to build a filtered material viewer for detach selections.
std::vector<uint32_t> CardSelectOverlayCodes() {
    std::vector<uint32_t> out;
    if (!g_awaiting_cardsel) return out;
    for (auto& c : g_card_choices)
        if (c.location & 0x80) out.push_back(c.code);
    return out;
}


// Select the Nth overlay-material candidate (by its position among overlay
// candidates) — used by the material viewer where order matches the viewer list.
void SelectOverlayCandidate(int viewer_index) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_cardsel) return;
    int seen = 0;
    for (auto& c : g_card_choices) {
        if (!(c.location & 0x80)) continue;
        if (seen == viewer_index) {
            g_card_selected.clear();
            g_card_selected.push_back(c.index);
            SendCardSelection();
            return;
        }
        ++seen;
    }
#else
    (void)viewer_index;
#endif
}

// End an incremental (SELECT_UNSELECT) pick via right-click: sends the core's -1
// response, which CONFIRMS the current selection when finishable, or CANCELS the
// procedure when nothing's been chosen yet (cancelable). The core decides which
// based on what's been selected, so we just send -1 when either flag is set.
void FinishCardSelection() {
#if defined(KAIDAN_HAVE_OCGCORE)
    if ((g_net_role != NetRole::Guest && !g_duel) || !g_awaiting_cardsel) return;
    if (g_cardsel_mode == SELMODE_SUM) {
        // Right-click CONFIRMS the current SELECT_SUM pick. The core validates the
        // running total against the target (and re-prompts via MSG_RETRY, which we
        // re-open, if it doesn't add up), so we can just send what's picked.
        SendCardSelection();
        return;
    }
    // The incremental SELECT_UNSELECT protocol must be handled BEFORE the
    // SELMODE_NORMAL branch below: its parser sets SELMODE_NORMAL *and*
    // g_cardsel_unselect=true, but its response is the core's single combined -1
    // (confirm-if-finishable / cancel-if-empty), NOT a card list. Falling into the
    // NORMAL branch made a right-click check g_card_selected (the pending single
    // pick, empty at confirm time) against the minimum -> the confirm silently did
    // nothing once a valid selection was reached (this is exactly why materials
    // couldn't be confirmed at 2 or 3 once the loop stopped auto-finishing at max).
    if (g_cardsel_unselect) {
        if (!g_cardsel_finishable && !g_cardsel_cancelable) return;  // core would just MSG_RETRY
        int32_t fin = -1;
        EngineSetResponse(&fin, sizeof(fin));
        ELOG("[engine] card-select(unselect): right-click -> -1 (confirm/cancel)\n");
        g_awaiting_cardsel   = false;
        g_cardsel_unselect   = false;
        g_cardsel_finishable = false;
        g_cardsel_cancelable = false;
        g_card_choices.clear();
        g_card_selected.clear();
        Process();
        return;
    }
    if (g_cardsel_mode == SELMODE_NORMAL) {
        // A CANCELABLE prompt with too few picked → DECLINE. The core accepts a
        // response of -1 for a cancelable SELECT_CARD (parse_response_cards sets
        // return_cards.canceled), which is how a QPROC window is refused. Sending
        // the (short) selection instead would just bounce back as MSG_RETRY.
        if (g_cardsel_cancelable && (int)g_card_selected.size() < g_cardsel_min) {
            int32_t cancel = -1;
            EngineSetResponse(&cancel, sizeof(cancel));
            ELOG("[engine] card-select(normal): right-click -> -1 (decline)\n");
            g_awaiting_cardsel   = false;
            g_cardsel_unselect   = false;
            g_cardsel_finishable = false;
            g_cardsel_cancelable = false;
            g_card_choices.clear();
            g_card_selected.clear();
            Process();
            return;
        }
        // Otherwise right-click SENDS the current pick once it satisfies the
        // prompt's minimum. With min 0 that means sending an EMPTY selection — i.e.
        // declining an optional pick (the Astral "additional connection", say).
        if ((int)g_card_selected.size() >= g_cardsel_min) {
            ELOG("[engine] card-select(normal): right-click -> send %d card(s)\n",
                 (int)g_card_selected.size());
            SendCardSelection();
        }
        return;
    }
    // (The incremental SELECT_UNSELECT case is handled earlier, before the
    // SELMODE_NORMAL branch — see the note there.)
#endif
}
// True when a right-click is meaningful on the active selection — a SELECT_SUM
// pick can always be confirmed, and an incremental selection can be confirmed or
// cancelled.
bool CardSelectFinishable() {
    if (g_awaiting_cardsel && g_cardsel_mode == SELMODE_SUM) return true;
    // The incremental SELECT_UNSELECT protocol must be checked BEFORE SELMODE_NORMAL:
    // its parser sets SELMODE_NORMAL *and* g_cardsel_unselect=true. Whether it can
    // finish is the core's own finishable/cancelable flag (fin=1 once minc is met) --
    // NOT g_card_selected.size() >= min, because in the unselect protocol
    // g_card_selected holds only the pending single click (empty), while the real
    // materials live in g_card_choices. Checking the NORMAL branch first made a
    // Rank-7 "2+" Xyz never expose "finish" (0 >= 2 is false), so the player could
    // never stop and was forced to keep selecting until the auto-proceed at max.
    if (g_awaiting_cardsel && g_cardsel_unselect)
        return g_cardsel_finishable || g_cardsel_cancelable;
    // A normal pick can be finished by right-click once it meets the minimum —
    // which for an optional pick (min 0) is immediately. A CANCELABLE prompt can
    // ALWAYS be finished, because right-click declines it outright (this is what
    // let a QPROC window be refused; previously min=1 made it unfinishable and the
    // right-click handler never even ran).
    if (g_awaiting_cardsel && g_cardsel_mode == SELMODE_NORMAL)
        return g_cardsel_cancelable || (int)g_card_selected.size() >= g_cardsel_min;
    return false;
}
// True if a right-click will CONFIRM (vs cancel). SELECT_SUM always confirms; an
// incremental selection confirms once at least one card is picked.
bool CardSelectAnyPicked() {
    if (g_awaiting_cardsel && g_cardsel_mode == SELMODE_SUM) return true;
    // The incremental SELECT_UNSELECT protocol must be checked BEFORE SELMODE_NORMAL:
    // its parser sets SELMODE_NORMAL *and* g_cardsel_unselect=true, but the picked
    // materials live in g_card_choices (selected=true), NOT in g_card_selected (which
    // holds only the pending single click, empty between picks). Checking the NORMAL
    // branch first made this report "nothing picked" even with materials selected, so
    // the finish button read "Decline" instead of "Confirm/Done".
    if (g_awaiting_cardsel && g_cardsel_unselect) {
        for (auto& c : g_card_choices) if (c.selected) return true;
        return false;
    }
    if (g_awaiting_cardsel && g_cardsel_mode == SELMODE_NORMAL)
        return !g_card_selected.empty();
    return false;
}

// ── Message buffer reader helpers ────────────────────────────────────────────
#if defined(KAIDAN_HAVE_OCGCORE)
namespace {
// A tiny cursor over the core's binary message buffer.
struct MsgReader {
    const uint8_t* p;
    const uint8_t* end;
    MsgReader(const void* buf, uint32_t len)
        : p((const uint8_t*)buf), end((const uint8_t*)buf + len) {}
    bool done() const { return p >= end; }
    size_t remaining() const { return (p < end) ? (size_t)(end - p) : 0; }
    uint8_t  u8()  { uint8_t v = (p<end)?*p:0; p+=1; return v; }
    uint16_t u16() { uint16_t v=0; if(p+2<=end) std::memcpy(&v,p,2); p+=2; return v; }
    uint32_t u32() { uint32_t v=0; if(p+4<=end) std::memcpy(&v,p,4); p+=4; return v; }
    uint64_t u64() { uint64_t v=0; if(p+8<=end) std::memcpy(&v,p,8); p+=8; return v; }
    void skip(size_t n) { p += n; }
};

// Map a MSG_* type byte to a readable name for logging.
const char* MsgName(uint8_t t) {
    switch (t) {
        case MSG_RETRY:            return "RETRY";
        case MSG_HINT:             return "HINT";
        case MSG_SELECT_IDLECMD:   return "SELECT_IDLECMD";
        case MSG_SELECT_BATTLECMD: return "SELECT_BATTLECMD";
        case MSG_SELECT_CARD:      return "SELECT_CARD";
        case MSG_SELECT_CHAIN:     return "SELECT_CHAIN";
        case MSG_SELECT_PLACE:     return "SELECT_PLACE";
        case MSG_SELECT_POSITION:  return "SELECT_POSITION";
        case MSG_SELECT_OPTION:    return "SELECT_OPTION";
        case MSG_SELECT_EFFECTYN:  return "SELECT_EFFECTYN";
        case MSG_SELECT_YESNO:     return "SELECT_YESNO";
        // The rest of the prompt family, so a log line about one of them names
        // it instead of printing MSG_?(25). Numbers, not the macros: several of
        // these are #ifndef-guarded fallbacks above and not all are defined.
        case 21:                   return "SORT_CHAIN";
        case 23:                   return "SELECT_SUM";
        case 24:                   return "SELECT_DISFIELD";
        case 25:                   return "SORT_CARD";
        case 26:                   return "SELECT_UNSELECT_CARD";
        case MSG_SHUFFLE_DECK:     return "SHUFFLE_DECK";
        case MSG_SHUFFLE_HAND:     return "SHUFFLE_HAND";
        case MSG_NEW_TURN:         return "NEW_TURN";
        case MSG_NEW_PHASE:        return "NEW_PHASE";
        case MSG_DRAW:             return "DRAW";
        case MSG_MOVE:             return "MOVE";
        case MSG_SUMMONING:        return "SUMMONING";
        case MSG_SUMMONED:         return "SUMMONED";
        case MSG_SPSUMMONING:      return "SPSUMMONING";
        case MSG_SPSUMMONED:       return "SPSUMMONED";
        case MSG_FLIPSUMMONING:    return "FLIPSUMMONING";
        case MSG_SET:              return "SET";
        case MSG_CHAINING:         return "CHAINING";
        case MSG_CHAINED:          return "CHAINED";
        case MSG_CHAIN_SOLVED:     return "CHAIN_SOLVED";
        case MSG_CHAIN_SOLVING:    return "CHAIN_SOLVING";
        case MSG_CHAIN_END:        return "CHAIN_END";
        case MSG_DAMAGE:           return "DAMAGE";
        case MSG_RECOVER:          return "RECOVER";
        case MSG_ATTACK:           return "ATTACK";
        case MSG_BATTLE:           return "BATTLE";
        case MSG_ATTACK_DISABLED:  return "ATTACK_DISABLED";
        case MSG_DAMAGE_STEP_START:return "DAMAGE_STEP_START";
        case MSG_DAMAGE_STEP_END:  return "DAMAGE_STEP_END";
        case MSG_LPUPDATE:         return "LPUPDATE";
        case MSG_WIN:              return "WIN";
        default:                   return "?";
    }
}
} // namespace
#endif

#if defined(KAIDAN_HAVE_OCGCORE)
// Parse one MZONE query buffer (for player p) and push live stats into the board.
// Shared by the host (buffer from OCG_DuelQueryLocation) and the guest (buffer
// relayed from the host), so both apply identical stat updates.
static void ApplyMZoneBuffer(int p, const uint8_t* b, uint32_t len) {
    if (!b || len == 0) return;
    replay::RecordFieldState('M', p, b, len);   // REPLAY HOOK; no-op unless recording
    auto rd16 = [&](uint32_t o) -> uint16_t { return (uint16_t)(b[o] | (b[o+1] << 8)); };
    auto rd32 = [&](uint32_t o) -> uint32_t {
        return (uint32_t)(b[o] | (b[o+1]<<8) | (b[o+2]<<16) | ((uint32_t)b[o+3]<<24));
    };
    uint32_t off = (len >= 4) ? 4u : 0u;
    int slot = 0;
    while (off + 2 <= len) {
        uint16_t size = rd16(off); off += 2;
        // A zero-length record is the core saying "this zone is EMPTY". We used to
        // just skip it, which made this refresh a write-only channel: it could
        // correct a zone's stats but never correct the fact that a zone still held
        // a card the core had already let go of. Combined with EngineRemoveAt's
        // (now fixed) silent no-op on a sequence/id mismatch, a single missed move
        // left a card stranded in a zone permanently, still drawing and still
        // answering hover with its own name. Clearing here makes the board
        // self-healing: whatever the core says is empty becomes empty on the very
        // next refresh, so a stale zone can survive at most one frame.
        //
        // This cannot mis-fire on a truncated buffer — a slot is only cleared when
        // the core explicitly encoded a record for it, and the loop simply stops
        // (touching nothing further) if the bytes run out.
        if (size == 0) { duel::EngineClearZone(p, LOCATION_MZONE, slot); slot++; continue; }
        uint32_t code = 0, alias = 0, type = 0, attr = 0, race = 0, status = 0;
        uint32_t kact = 0;
        int      owner = -1;
        int32_t  level = -1, rank = -1, link = -1, marks = -1;
        int32_t  atk = -1, def = -1, batk = -1, bdef = -1;
        std::vector<std::pair<uint16_t, uint16_t>> ctrs;
        for (;;) {
            if (off + 4 > len) { off = len; break; }
            uint32_t flag = rd32(off); off += 4;
            uint32_t vlen = (size >= 4) ? (uint32_t)(size - 4) : 0u;
            if (flag == (uint32_t)QUERY_END) break;
            if (off + vlen > len) { off = len; break; }
            if      (flag == QUERY_CODE         && vlen >= 4) code  = rd32(off);
            else if (flag == QUERY_ALIAS        && vlen >= 4) alias = rd32(off);
            else if (flag == QUERY_TYPE         && vlen >= 4) type  = rd32(off);
            else if (flag == QUERY_LEVEL        && vlen >= 4) level = (int32_t)rd32(off);
            else if (flag == QUERY_RANK         && vlen >= 4) rank  = (int32_t)rd32(off);
            else if (flag == QUERY_ATTRIBUTE    && vlen >= 4) attr  = rd32(off);
            else if (flag == QUERY_RACE         && vlen >= 4) race  = rd32(off);
            else if (flag == QUERY_ATTACK       && vlen >= 4) atk   = (int32_t)rd32(off);
            else if (flag == QUERY_DEFENSE      && vlen >= 4) def   = (int32_t)rd32(off);
            else if (flag == QUERY_BASE_ATTACK  && vlen >= 4) batk  = (int32_t)rd32(off);
            else if (flag == QUERY_BASE_DEFENSE && vlen >= 4) bdef  = (int32_t)rd32(off);
            else if (flag == QUERY_LINK         && vlen >= 4) { link = (int32_t)rd32(off); if (vlen >= 8) marks = (int32_t)rd32(off + 4); }
            else if (flag == QUERY_COUNTERS && vlen >= 4)
                for (uint32_t k = 0, n = rd32(off); k < n && 8 + k * 4 <= vlen; ++k)
                    { const uint32_t e = rd32(off + 4 + k * 4); if (e >> 16) ctrs.emplace_back((uint16_t)e, (uint16_t)(e >> 16)); }
            else if (flag == QUERY_STATUS       && vlen >= 4) status= rd32(off);
            else if (flag == QUERY_KAIDAN_ACT   && vlen >= 4) kact  = rd32(off);
            else if (flag == QUERY_OWNER        && vlen >= 1) owner = b[off];
            off += vlen;
            if (off + 2 > len) { off = len; break; }
            size = rd16(off); off += 2;
        }
        uint32_t eff_code = code ? code : alias;
        int eff_level = (rank > 0) ? rank : level;
        duel::EngineSetMonsterLive(p, slot, eff_code, type, attr, race,
                                   eff_level, link, atk, def, batk, bdef);
        bool neg_m = (status & (STATUS_DISABLED | STATUS_FORBIDDEN)) != 0;
        duel::EngineSetNegated(p, LOCATION_MZONE, slot, neg_m);
        duel::EngineSetActFlags(p, LOCATION_MZONE, slot, kact);
        duel::EngineSetOwner(p, LOCATION_MZONE, slot, owner);
        duel::EngineSetLinkMarks(p, LOCATION_MZONE, slot, marks);
        duel::EngineSetCounters(p, LOCATION_MZONE, slot, ctrs);
        slot++;
    }
}

// Parse one SZONE query buffer (for player p): live name / type / scales.
static void ApplySZoneBuffer(int p, const uint8_t* b, uint32_t len) {
    if (!b || len == 0) return;
    replay::RecordFieldState('S', p, b, len);   // REPLAY HOOK; no-op unless recording
    auto rd16 = [&](uint32_t o) -> uint16_t { return (uint16_t)(b[o] | (b[o+1] << 8)); };
    auto rd32 = [&](uint32_t o) -> uint32_t {
        return (uint32_t)(b[o] | (b[o+1]<<8) | (b[o+2]<<16) | ((uint32_t)b[o+3]<<24));
    };
    uint32_t off = (len >= 4) ? 4u : 0u;
    int slot = 0;
    while (off + 2 <= len) {
        uint16_t size = rd16(off); off += 2;
        // Empty zone → clear it locally. Same reasoning as ApplyMZoneBuffer above.
        if (size == 0) { duel::EngineClearZone(p, LOCATION_SZONE, slot); slot++; continue; }
        uint32_t code = 0, alias = 0, type = 0, status = 0, kact = 0;
        int      owner = -1;
        int32_t  lscale = -1, rscale = -1, marks = -1;
        std::vector<std::pair<uint16_t, uint16_t>> ctrs;
        for (;;) {
            if (off + 4 > len) { off = len; break; }
            uint32_t flag = rd32(off); off += 4;
            uint32_t vlen = (size >= 4) ? (uint32_t)(size - 4) : 0u;
            if (flag == (uint32_t)QUERY_END) break;
            if (off + vlen > len) { off = len; break; }
            if      (flag == QUERY_CODE   && vlen >= 4) code   = rd32(off);
            else if (flag == QUERY_ALIAS  && vlen >= 4) alias  = rd32(off);
            else if (flag == QUERY_TYPE   && vlen >= 4) type   = rd32(off);
            else if (flag == QUERY_LSCALE && vlen >= 4) lscale = (int32_t)rd32(off);
            else if (flag == QUERY_RSCALE && vlen >= 4) rscale = (int32_t)rd32(off);
            else if (flag == QUERY_LINK   && vlen >= 8) marks  = (int32_t)rd32(off + 4);
            else if (flag == QUERY_COUNTERS && vlen >= 4)
                for (uint32_t k = 0, n = rd32(off); k < n && 8 + k * 4 <= vlen; ++k)
                    { const uint32_t e = rd32(off + 4 + k * 4); if (e >> 16) ctrs.emplace_back((uint16_t)e, (uint16_t)(e >> 16)); }
            else if (flag == QUERY_STATUS && vlen >= 4) status = rd32(off);
            else if (flag == QUERY_KAIDAN_ACT && vlen >= 4) kact = rd32(off);
            else if (flag == QUERY_OWNER && vlen >= 1) owner = b[off];
            off += vlen;
            if (off + 2 > len) { off = len; break; }
            size = rd16(off); off += 2;
        }
        uint32_t eff_code = code ? code : alias;
        duel::EngineSetSpellLive(p, slot, eff_code, type, lscale, rscale);
        bool neg_s = (status & (STATUS_DISABLED | STATUS_FORBIDDEN)) != 0;
        duel::EngineSetNegated(p, LOCATION_SZONE, slot, neg_s);
        duel::EngineSetActFlags(p, LOCATION_SZONE, slot, kact);
        duel::EngineSetOwner(p, LOCATION_SZONE, slot, owner);
        duel::EngineSetLinkMarks(p, LOCATION_SZONE, slot, marks);
        duel::EngineSetCounters(p, LOCATION_SZONE, slot, ctrs);
        slot++;
    }
}

// Guest entry: apply a relayed field-state line "<kind><player> <hex>" where
// kind 'M' = monster zone, 'S' = spell/trap zone. Produced by the host in
// RefreshFieldStats() from its live queries.
void ApplyFieldStateLine(const std::string& line) {
    if (line.size() < 4) return;
    char kind = line[0];
    int  p    = (line[1] == '1') ? 1 : 0;
    size_t sp = line.find(' ');
    if (sp == std::string::npos) return;
    std::vector<uint8_t> buf = HexDecode(line.substr(sp + 1));
    if (buf.empty()) return;
    if (kind == 'M') ApplyMZoneBuffer(p, buf.data(), (uint32_t)buf.size());
    else if (kind == 'S') ApplySZoneBuffer(p, buf.data(), (uint32_t)buf.size());
}

// Pull live ATK/DEF for both players' monster + S/T zones from the core and push
// them into the board. On the host this ALSO relays each raw query buffer to the
// guests (which have no core to query) via g_net_send_state, so they see the same
// live stats.
static void RefreshFieldStats() {
    if (!g_duel) return;
    const bool relay = (g_net_role == NetRole::Host) && (bool)g_net_send_state;
    for (int p = 0; p < 2; ++p) {
        OCG_QueryInfo qi;
        std::memset(&qi, 0, sizeof(qi));
        qi.flags = QUERY_CODE | QUERY_ALIAS | QUERY_TYPE | QUERY_LEVEL | QUERY_RANK |
                   QUERY_ATTRIBUTE | QUERY_RACE | QUERY_ATTACK | QUERY_DEFENSE |
                   QUERY_BASE_ATTACK | QUERY_BASE_DEFENSE | QUERY_LINK | QUERY_STATUS |
                   QUERY_COUNTERS | QUERY_KAIDAN_ACT | QUERY_OWNER;
        qi.con = (uint8_t)p;
        qi.loc = LOCATION_MZONE;
        uint32_t len = 0;
        const uint8_t* b = (const uint8_t*)OCG_DuelQueryLocation(g_duel, &len, &qi);
        ApplyMZoneBuffer(p, b, len);
        if (relay && b && len) {
            std::string ln = "M"; ln += (char)('0' + p); ln += ' ';
            ln += HexEncode(b, len);
            g_net_send_state(ln);
        }
    }
    for (int p = 0; p < 2; ++p) {
        OCG_QueryInfo qi;
        std::memset(&qi, 0, sizeof(qi));
        qi.flags = QUERY_CODE | QUERY_ALIAS | QUERY_TYPE | QUERY_LSCALE | QUERY_RSCALE | QUERY_LINK |
                   QUERY_STATUS | QUERY_COUNTERS | QUERY_KAIDAN_ACT | QUERY_OWNER;
        qi.con = (uint8_t)p;
        qi.loc = LOCATION_SZONE;
        uint32_t len = 0;
        const uint8_t* b = (const uint8_t*)OCG_DuelQueryLocation(g_duel, &len, &qi);
        ApplySZoneBuffer(p, b, len);
        if (relay && b && len) {
            std::string ln = "S"; ln += (char)('0' + p); ln += ' ';
            ln += HexEncode(b, len);
            g_net_send_state(ln);
        }
    }
}
void DevFxScript(const char* lua) {
    if (!g_duel || !lua) return;
    const int ok = OCG_LoadScript(g_duel, lua, (uint32_t)std::strlen(lua), "dev");
    DebugLog("[dev] core script -> %d\n", ok);
    RefreshFieldStats();
}
#else
void DevFxScript(const char*) {}
#endif

// A hand-rolled RefreshFieldStats_OLD() lived here behind a
// KAIDAN_OLD_REFRESH_DISABLED guard that was defined nowhere in the project, so it
// had not compiled since the day it was superseded. It was a stale copy of the
// query parsing ApplyMZoneBuffer/ApplySZoneBuffer now own, and had already drifted
// from them: it skipped empty zones instead of clearing them, missing the
// self-healing fix those two carry. Deleted rather than left to rot as a second,
// wrong answer to a question the shared helpers already answer.

// True when THIS client has a prompt its OWN seat's UI must answer. The host
// consults this before feeding a relayed GUEST response into the core: if the
// pending prompt is actually the host's own (e.g. its Main-Phase idle), feeding
// the guest's response hands the core the wrong answer, it rejects it with
// MSG_RETRY, and the per-frame Process() pump re-feeds forever — the exact
// unrecoverable RETRY storm / "both stuck, can't click" deadlock. The SELECT_*/
// ANNOUNCE_* flags are only ARMED for the local seat (see PromptIsLocal gating),
// so any of them being set already means "mine"; idle/battle/chain store an
// explicit seat we compare against LocalSeat().
static bool LocalPromptPending() {
    // The same seat rule the UI uses (IdleIsLocal / BattleIsLocal / ChainIsLocal),
    // NOT bare PromptIsLocal. In a TEST duel you drive both seats, so those three
    // report a seat-1 window as yours and render it clickable — while
    // PromptIsLocal alone answers "seat 0 only" and said no. The two disagreeing
    // is how a clickable window could still be judged "nobody local is waiting"
    // and get run over.
    const bool test_both = duel::Current().active_test;
    if (g_awaiting_idle   && (test_both || PromptIsLocal((unsigned)g_idle_seat)))   return true;
    if (g_awaiting_battle && (test_both || PromptIsLocal((unsigned)g_battle_seat))) return true;
    if (g_awaiting_chain  && (test_both || PromptIsLocal((unsigned)g_chain_seat)))  return true;
    if (g_awaiting_place || g_awaiting_effyn || g_awaiting_position ||
        g_awaiting_option || g_awaiting_number || g_awaiting_attrib ||
        g_awaiting_race   || g_awaiting_declare || g_awaiting_sort  ||
        g_awaiting_cardsel) return true;
    return false;
}

// True when the core has emitted a prompt and is now waiting for a response —
// whether it's OURS to answer (LocalPromptPending) or the OTHER seat's (a relayed
// answer we'll feed once it arrives). idle/battle/chain arm their seat regardless
// of who owns the window, so this catches remote idle/battle/chain too. Used to
// stop the host from re-entering the core while an answer is outstanding: this
// core corrupts its response buffer (→ MSG_RETRY storm) if OCG_DuelProcess is
// called again before OCG_DuelSetResponse.
static bool CoreAwaitingAnswer() {
    if (g_awaiting_idle || g_awaiting_battle || g_awaiting_chain) return true;
    if (g_remote_prompt) return true;   // a remote SELECT_*/ANNOUNCE we must relay-feed
    if (g_awaiting_place || g_awaiting_effyn || g_awaiting_position ||
        g_awaiting_option || g_awaiting_number || g_awaiting_attrib ||
        g_awaiting_race   || g_awaiting_declare || g_awaiting_sort  ||
        g_awaiting_cardsel) return true;
    return false;
}

void Process() {
#if defined(KAIDAN_HAVE_OCGCORE)
    // A LAN guest has no local core (g_duel stays null — only the host runs the
    // real rules engine) and instead drains messages relayed from the host, so
    // it must NOT bail out here just because g_duel is null.
    if (g_net_role != NetRole::Guest && !g_duel) return;
    // The duel is decided. Nothing after MSG_WIN can change the result, and both
    // roles have something to stop doing: the host would re-enter a core that has
    // already returned STATUS_END, and the guest would keep draining an inbox and
    // animating a board the player has just been told is finished. The UI clears
    // this once it has shown the result, and every duel start clears it too.
    if (g_duel_end.over) return;
    if (g_pace_paused) return;   // a chain step is being held for pacing

    // ENTRY GUARD (host/solo). If the core already emitted a prompt and is waiting
    // for its answer, do NOT re-enter OCG_DuelProcess speculatively — this core
    // advances the select and reads a stale/empty response buffer, which it
    // rejects as MSG_RETRY, and the per-frame pump then spins that rejection
    // forever (both clients stuck on "waiting for opponent"). Instead:
    //   • our own prompt  → wait; the UI answer clears the flag and re-enters us.
    //   • the guest's prompt → wait until their relayed answer is in hand, then
    //     feed it and fall through to consume it. (g_handled_response means we just
    //     set an answer ourselves and SHOULD re-enter to consume it.)
    if (g_net_role == NetRole::Host && !g_handled_response && CoreAwaitingAnswer()) {
        if (LocalPromptPending()) return;            // ours — wait for local UI
        std::vector<uint8_t> resp;
        // Nothing that answers THIS prompt (queue empty, or everything in it was
        // stale and got dropped) — keep waiting. Never feed a mismatched answer.
        if (!TakeRelayedResponse(resp)) return;
        // Clear the remote window we're answering so it can't be fed twice.
        g_awaiting_idle = g_awaiting_battle = g_awaiting_chain = false;
        g_idle_seat = g_battle_seat = g_chain_seat = -1;
        g_remote_prompt = false;
        EngineSetResponse(resp.data(), (uint32_t)resp.size());
        g_handled_response = true;   // re-enter below to consume it
    }

    // OCG status codes (from ocgapi_types.h):
    //   0 = OCG_DUEL_STATUS_END      (duel over)
    //   1 = OCG_DUEL_STATUS_AWAITING (needs a player response — stop and wait)
    //   2 = OCG_DUEL_STATUS_CONTINUE (more to process — call again)
    // A single OCG_DuelProcess only advances to the next yield point, so we loop
    // while it returns CONTINUE, draining the message buffer each iteration.
    const int STATUS_END = 0, STATUS_AWAITING = 1, STATUS_CONTINUE = 2;

    int safety = 0;
    std::vector<uint8_t> net_msg_buf;   // keeps a guest-sourced buffer alive this iteration
    for (;;) {
        int status;
        uint32_t len = 0;
        void* msg = nullptr;
        std::vector<uint8_t> again;             // what was set aside, now that its turn has come

        if (g_set_aside.full) {
            again  = std::move(g_set_aside.bytes);
            status = g_set_aside.status;
            msg = again.data(); len = (uint32_t)again.size();
            g_set_aside = {};
        } else if (g_net_role == NetRole::Guest) {
            // No local core: pull the next message the host already relayed,
            // instead of calling OCG_DuelProcess/OCG_DuelGetMessage.
            if (!g_net_inbox.empty()) {
                net_msg_buf = std::move(g_net_inbox.front());
                g_net_inbox.pop_front();
                // A newly relayed message proves the host's core advanced past
                // whatever it was last blocked on. If we were parked on the OTHER
                // seat's prompt (idle/battle/chain armed for a seat that isn't ours),
                // it has since been answered on the host — clear it so the
                // "Waiting for opponent..." banner can't linger into our own turn or
                // outlive a prompt nobody is on. Without this, an opponent chain/battle
                // window stays armed (only a same-type select ever reset it) and then
                // ORs into the banner during our own idle. The !PromptIsLocal guard
                // leaves our OWN open prompt untouched — and by protocol that prompt
                // never coincides with an incoming message, since the host blocks on
                // our relayed answer before sending anything more.
                if (g_awaiting_idle   && !PromptIsLocal((unsigned)g_idle_seat))   { g_awaiting_idle   = false; g_idle_seat   = -1; }
                if (g_awaiting_battle && !PromptIsLocal((unsigned)g_battle_seat)) { g_awaiting_battle = false; g_battle_seat = -1; }
                if (g_awaiting_chain  && !PromptIsLocal((unsigned)g_chain_seat))  { g_awaiting_chain  = false; g_chain_seat  = -1; }
                // Adopt the host's prompt serial (see the stamp at the relay site).
                // The value is what the host's counter read BEFORE it parsed these
                // same bytes, so setting it here and then incrementing per prompt
                // below reproduces the host's numbering exactly — even if we missed
                // an earlier buffer entirely.
                if (net_msg_buf.size() >= 2) {
                    uint16_t base = (uint16_t)((uint16_t)net_msg_buf[0] |
                                               ((uint16_t)net_msg_buf[1] << 8));
                    if (base != g_prompt_serial) {
                        ELOG("[net] prompt serial resync %u -> %u (host authoritative)\n",
                             (unsigned)g_prompt_serial, (unsigned)base);
                        g_prompt_serial = base;
                    }
                    msg = net_msg_buf.data() + 2;
                    len = (uint32_t)(net_msg_buf.size() - 2);
                } else {
                    msg = net_msg_buf.data();
                    len = (uint32_t)net_msg_buf.size();
                }
                status = STATUS_CONTINUE;   // there may be more queued right now
            } else {
                status = STATUS_AWAITING;   // nothing new this pass — wait for the
            }                                // next relayed message to arrive
        } else {
            status = OCG_DuelProcess(g_duel);
            msg = OCG_DuelGetMessage(g_duel, &len);
        }
        int run_cards = 0;
        const int  run_kind = msg && len ? RunKindOf((const uint8_t*)msg, len, &run_cards) : 0;
        const bool in_run = (run_kind == 1 && g_holds.together) || (run_kind == 2 && g_holds.mill > 0.0f) || ((run_kind == 3 || run_kind == 4) && g_holds.home > 0.0f) || (run_kind == 5 && g_holds.find > 0.0f);
        if (msg && len && g_run_count > 0 && (!in_run || run_kind != g_run_kind)) {
            // The run is over: let it be seen before going on.
            const float left = RunHold(g_run_count, g_run_kind) - std::chrono::duration<float>(std::chrono::steady_clock::now() - g_run_at).count();
            g_run_count = 0;
            if (left > 0.02f) {
                g_set_aside.bytes.assign((const uint8_t*)msg, (const uint8_t*)msg + len);
                g_set_aside.status = status;
                g_set_aside.full = true;
                g_pace_paused = true; g_pace_timer = left; g_pace_armed = false; g_pace_dur = 0.0f;
                return;
            }
        }
        if (g_net_role != NetRole::Guest) {
            // HOST ONLY: relay every real message out to the guest, verbatim, so
            // their screen can render the exact same duel from the exact same
            // bytes — fed through this identical parsing chain on their side.
            if (msg && len && g_net_role == NetRole::Host && g_net_send_message) {
                // Prefix the host's prompt serial AS IT STANDS BEFORE this buffer is
                // parsed, so the guest can set its own counter from it rather than
                // trying to arrive at the same number independently.
                //
                // Counting in parallel does not survive first contact: if the guest
                // misses even one early buffer — it joins a beat late, its inbox is
                // cleared during setup, a relayed line is truncated — its counter is
                // permanently N behind and EVERY later response then tags a prompt
                // the host has already passed. That is exactly the reported
                // "answers MSG_SELECT_CHAIN #45, this core is on #47": not a stale
                // answer at all, a counter two prompts adrift since the opening Draw
                // and Standby chain windows. Stamping it makes the host
                // authoritative and re-syncs on every single buffer.
                std::vector<uint8_t> framed;
                framed.reserve((size_t)len + 2u);
                framed.push_back((uint8_t)(g_prompt_serial & 0xFF));
                framed.push_back((uint8_t)((g_prompt_serial >> 8) & 0xFF));
                const uint8_t* mb = (const uint8_t*)msg;
                framed.insert(framed.end(), mb, mb + len);
                g_net_send_message(HexEncode(framed.data(), (uint32_t)framed.size()));
            }
        }

        if (msg && len) {
            // REPLAY HOOK: the one point every buffer passes on its way to the
            // parser — the host's and solo's straight from the core, a guest's
            // from the relay — so this is what a spectator of this client saw.
            // A no-op unless a recording is armed.
            // (A guest's buffers were recorded on arrival: PushRelayedMessage.)
            if (g_net_role != NetRole::Guest)
                replay::RecordBuffer(msg, len, g_prompt_serial);
            ELOG("[engine] --- message buffer: %u bytes (status=%d) ---\n",
                 len, status);
            // Whether a response was already outstanding when this buffer began (set
            // by the entry-guard feed or a prior auto-answer). Used below so that a
            // prompt emitted in THIS buffer is judged "auto-answered here" only if
            // the flag flips during this buffer — not because an earlier fed answer
            // is still being consumed.
            bool ghr_at_start = g_handled_response;
            // Framing: each message is [4-byte length][1-byte type][payload],
            // where length counts the type byte.
            MsgReader r(msg, len);
            int count = 0;
            // Play the "destroyed" cue at most once per message buffer so a board
            // wipe (many MSG_MOVE in one buffer) doesn't stack overlapping copies.
            bool sfx_destroyed = run_kind == 1 && in_run && g_run_count > 0;      // ...and once for cards destroyed together
            // Play the "set" cue at most once per buffer, whether it came via MSG_SET
            // (hand Set) or a face-down MoveToField (which only sends MSG_MOVE).
            bool sfx_set = false;
            int  milled = 0; int homed = 0; int added = 0;                                     // cards this buffer has sent off a Deck
            // Bitmask of MDuel summon stingers already fired in this buffer, one
            // bit per sfx::SummonKind. A Pendulum Summon emits one MSG_SPSUMMONING
            // PER monster in a single buffer, so up to five copies of the ~1.7s
            // pendulum cue would pile on top of each other. Guarding per KIND (not
            // per buffer) keeps a genuine two-method chain — say a Synchro whose
            // effect immediately Fusion Summons — sounding like two summons.
            //
            // Scoped to the MDuel path ONLY: the vanilla specialsummon.wav cue is
            // left stacking exactly as it always has, so turning the setting off
            // gets you the old behaviour down to the last overlapping copy rather
            // than a quieter "fixed" version nobody asked for.
            uint32_t sfx_mduel_played = 0;
            // Type of the message processed just before the current one, so that a
            // run of back-to-back MSG_CARD_SELECTED (e.g. the pendulum procedure's
            // two Duel.HintSelection calls, one per scale) accumulate into ONE flash
            // set instead of overwriting each other. Reset per message buffer.
            uint8_t prev_msg_type = 0xFF;
            // Set if this buffer carries a message the core will wait on for a
            // response (a SELECT_*/SORT_*/ANNOUNCE_* prompt). Used after the loop to
            // notice a prompt aimed at the OTHER seat that armed no local flag, so
            // the host waits for the guest's relayed answer instead of spinning.
            bool prompt_emitted = false;
            // Set true when a prompt in THIS buffer was answered locally without a
            // network round-trip (a count=0 forced chain pass, an auto placement,
            // etc.). Distinguishes "we handled it" from "the guest must answer",
            // which the g_handled_response flag can't do alone once a prior fed
            // answer is still being consumed (it stays set across buffers).
            bool auto_handled_prompt = false;
            while (r.p + 5 <= r.end) {
                uint32_t mlen = r.u32();
                if (mlen == 0) break;
                const uint8_t* msg_start = r.p;     // at the type byte
                uint8_t type = r.u8();
                ELOG("[engine]   MSG_%s (type=%u, payload=%u bytes)\n",
                     MsgName(type), type, mlen ? mlen - 1 : 0);
                // Response-requiring prompt types: SELECT/SORT family (10-26) and
                // ANNOUNCE family (140-143). Confirm/informational messages (27-31)
                // need no response, so they're excluded.
                if ((type >= 10 && type <= 26) ||
                    (type >= MSG_ANNOUNCE_RACE && type <= MSG_ANNOUNCE_NUMBER)) {
                    prompt_emitted = true;
                    ++g_prompt_serial;   // identifies THIS prompt on both clients
                    if (g_board_log) g_ask.assign(msg_start, msg_start + std::min<size_t>(mlen, (size_t)(r.end - msg_start)));
                }
                // Remember any SELECT_* message so if we stall on AWAITING we can
                // report which prompt we failed to handle. (Types 10-21 are the
                // SELECT_* family in this core.)
                // ANNOUNCE_* (140-143) is included so the relayed-response tag can
                // name it too — an untracked prompt type would tag as whatever
                // SELECT_* came before it and defeat the whole check.
                // Exactly the response-requiring set the serial counts above —
                // NOT 10..30, which also swept in the confirm-only messages
                // (MSG_CONFIRM_DECKTOP is 30). A type that needs no answer must
                // never become the tag, or the check compares equal on both sides
                // while naming something that was never a prompt.
                if ((type >= 10 && type <= 26) ||
                    (type >= MSG_ANNOUNCE_RACE && type <= MSG_ANNOUNCE_NUMBER))
                    g_last_select_type = type;
                // Track the most recent ANNOUNCE prompt so a following MSG_RETRY can
                // re-open the right window. Any other (non-retry) message means the
                // last announce prompt is no longer the one being answered.
                if (type != MSG_RETRY && !(type >= MSG_ANNOUNCE_RACE && type <= MSG_ANNOUNCE_NUMBER))
                    g_last_prompt = Prompt::None;
                // Same lifetime rule for the COMMAND-window snapshots: any message
                // other than the RETRY itself means the core accepted our answer and
                // has moved on, so the saved window is stale. The prompt handlers
                // below re-stamp it when they arm a new window, and this line runs
                // BEFORE them, so a fresh prompt is never invalidated by itself.
                if (type != MSG_RETRY) g_retry_valid_type = 0;
                else if (g_board_log) {              // refused: it was never answered
                    if (!g_board.steps.empty()) g_board.steps.pop_back();
                    g_again.on = false;
                }

                // ── Sound effects keyed off the message type ─────────────────
                // These are one-shot audio cues (EdoPro-style). The board parse
                // below is unaffected; this only triggers a sound.
                switch (type) {
                    case MSG_SUMMONING:     sfx::Play(sfx::Id::Summon);        break;
                    case MSG_SPSUMMONING:   /* no SFX here — the cue depends on the
                                                summon METHOD, which lives in the
                                                payload. Fired from the parse branch
                                                below, once `stype` is in hand. */ break;
                    case MSG_FLIPSUMMONING: sfx::Play(sfx::Id::Flip);          break;
                    case MSG_SET:           /* no SFX here — the MOVE handler below
                                                already cues every Set uniformly */ break;
                    case MSG_CHAINING:      sfx::Play(sfx::Id::Activate);      break;
                    case MSG_SHUFFLE_DECK:  if (!homed) sfx::Play(sfx::Id::Shuffle); break;      // else once the cards going back are in it (TakeQuietShuffle)
                    case MSG_SHUFFLE_HAND:
                        // NO sound. The core auto-shuffles a hand whenever a card in
                        // it was revealed (core.shuffle_hand_check → shuffle(p,
                        // LOCATION_HAND) once the cost/effect resolves), so the
                        // opponent can't track where the revealed card went. That's
                        // correct rules behaviour, but it's bookkeeping, not an
                        // action — cueing the shuffle SFX made every reveal (any
                        // Cost.SelfReveal, any hand ConfirmCards) sound like a
                        // deliberate shuffle. An explicit "shuffle your hand" effect
                        // emits this SAME message, so the two can't be told apart
                        // here; the reveal case is overwhelmingly the common one.
                        break;
                    case MSG_EQUIP:         sfx::Play(sfx::Id::Equip);         break;
                    case MSG_ADD_COUNTER:   sfx::Play(sfx::Id::AddCounter);    break;
                    case MSG_REMOVE_COUNTER:sfx::Play(sfx::Id::RemoveCounter); break;
                    case MSG_TOSS_COIN:
                    case MSG_TOSS_DICE:     /* no SFX here - the throw on the board plays
                                                its own, in time with its bounces */ break;
                    default: break;
                }

                // ── Action pacing (EdoPro-style) ─────────────────────────────
                // If this message is a watchable action, request a hold once the
                // buffer is drained. We keep the LONGEST hold any message in the
                // buffer asked for, so e.g. a phase change holds longer than a move.
                {
                    float pd = PaceSeconds(type);
                    if (type == MSG_DAMAGE_STEP_START) {
                        const auto* tc = g_attack_active && !g_atk_direct && g_holds.set_first ? duel::FieldCard(g_atk_t_con, g_atk_t_loc & 0x7F, (int)g_atk_t_seq) : nullptr;
                        g_atk_waits = tc && tc->id && !tc->face_up;
                        if (g_atk_waits) pd = 0.0f;                  // the room is given when it is struck
                    }
                    if (pd > 0.0f) {
                        g_pace_armed = true;
                        if (pd > g_pace_dur) g_pace_dur = pd;
                    }
                }

                // ── Parse the payloads we understand into the visible board ──
                // A reader positioned just past the type byte, bounded to this
                // message so we never read into the next one.
                MsgReader pr(r.p, (uint32_t)(msg_start + mlen - r.p));

                if (type == MSG_SHUFFLE_HAND) {
                    // The core reordered this player's hand (a card in it was revealed,
                    // or an explicit shuffle-hand effect fired). The payload carries the
                    // NEW hand order as a code list; we must reorder our hand[] to match
                    // so that a card's render slot equals its core hand SEQUENCE again.
                    // If we don't, a later MSG_SELECT_CARD offers candidates by the
                    // core's post-shuffle sequence while the client still sends the old
                    // slot index -> no match -> the click never resolves and the summon
                    // prompt freezes (exactly the "can't summon, no selection" bug).
                    // Layout: player(1), count(4), count×code(4).
                    uint8_t  shp   = pr.u8();
                    uint32_t scnt  = pr.u32();
                    std::vector<uint32_t> order;
                    for (uint32_t k = 0; k < scnt && pr.remaining() >= 4; ++k)
                        order.push_back(pr.u32());
                    auto& sh = duel::Current().players[shp & 1].hand;
                    for (MoveRecord& hm : g_recent_moves) if (hm.to_loc == 0x02 && hm.to_con == (shp & 1)) hm.shut = true;
                    // Greedily rebuild the hand in the core's order, moving each existing
                    // CardInst (preserving its overlays/known/stat data) into its new
                    // slot. Same-code copies are consumed in first-available order, which
                    // is all the core's code-only shuffle list lets us disambiguate --
                    // and is sufficient, since identical copies are interchangeable.
                    // Shuffled: which slot holds which card is hidden again, so a
                    // card that was public in this hand (revealed, or added from
                    // the Graveyard) goes back to a card back for spectators.
                    for (auto& hc : sh) hc.pub = false;
                    if (!order.empty() && order.size() == sh.size()) {
                        std::vector<duel::CardInst> rebuilt;
                        rebuilt.reserve(sh.size());
                        std::vector<bool> used(sh.size(), false);
                        for (uint32_t code : order) {
                            int take = -1;
                            for (size_t j = 0; j < sh.size(); ++j)
                                if (!used[j] && sh[j].id == code) { take = (int)j; break; }
                            if (take < 0) { rebuilt.clear(); break; }   // mismatch: leave hand as-is
                            used[take] = true;
                            rebuilt.push_back(sh[take]);
                        }
                        if (rebuilt.size() == sh.size()) sh = std::move(rebuilt);
                    }
                    // The hand[] above is ALREADY in the core's new order by the
                    // time this fires, so the screen's shuffle animation is purely
                    // a visual gather-and-spread over a list it never reorders
                    // itself. Nothing about card sequencing depends on it.
                    g_hand_shuffle_gen[shp & 1]++;
                    ELOG("[engine]     SHUFFLE_HAND: player %u reordered %u card(s)\n",
                         shp, scnt);
                }
                else if (type == MSG_DRAW) {
                    // Layout: player(1), count(4), then count × [code(4), pos(4)].
                    uint8_t  player = pr.u8();
                    uint32_t n      = pr.u32();
                    // A count can be anything in a doctored message (a hostile
                    // host, or an edited replay): never loop past the bytes.
                    if (n > (uint32_t)(pr.remaining() / 8)) n = (uint32_t)(pr.remaining() / 8);
                    ELOG("[engine]     DRAW: player %u draws %u\n", player, n);
                    // A drawn card leaves the top of the Deck, so any prior top reveal
                    // is stale (the core re-sends MSG_DECK_TOP if the deck is reversed).
                    g_deck_top_code[player & 1] = 0;
                    for (uint32_t i = 0; i < n; ++i) {
                        uint32_t code = pr.u32();
                        (void)pr.u32();            // position flags (unused here)
                        duel::EngineDraw(player, code);
                        ELOG("[engine]       + card %u to hand\n", code);
                    }
                } else if (type == MSG_NEW_TURN) {
                    // Layout: turn_player(1). Turn count we track ourselves.
                    uint8_t tp = pr.u8();
                    g_turn_counter++;
                    g_turn_player = tp & 1;
                    g_attack_active = false;   // never carry an attack arrow across turns
                    // A response window never outlives the turn its action was in.
                    // Belt-and-braces against a slot stranding on a client that
                    // judges no windows of its own — a benched tag partner, whose
                    // PromptIsLocal is false for every seat until it swaps in.
                    g_opp_act_for[0] = g_opp_act_for[1] = false;
                    duel::EngineSetTurn(tp, g_turn_counter);
                    sfx::Play(sfx::Id::NextTurn);
                    ELOG("[engine]     NEW_TURN: player %u (turn %d)\n", tp, g_turn_counter);
                } else if (type == MSG_NEW_PHASE) {
                    // Layout: phase(2). The PHASE_* bitflag of the new phase.
                    uint16_t phase = pr.u16();
                    duel::EngineSetPhase((int)phase);
                    const char* pname = "?";
                    switch (phase) {
                        case 0x01: pname = "DRAW";    break;
                        case 0x02: pname = "STANDBY"; break;
                        case 0x04: pname = "MAIN1";   break;
                        case 0x08: pname = "BATTLE_START"; break;
                        case 0x10: pname = "BATTLE_STEP";  break;
                        case 0x20: pname = "DAMAGE";  break;
                        case 0x40: pname = "DAMAGE_CAL"; break;
                        case 0x80: pname = "BATTLE";  break;
                        case 0x100: pname = "MAIN2";  break;
                        case 0x200: pname = "END";    break;
                    }
                    ELOG("[engine]     NEW_PHASE: 0x%X (%s)\n", phase, pname);
                    // Play a phase sound on the major, player-visible phases only
                    // (the core blows through DRAW/STANDBY instantly, which would
                    // otherwise stack three phase blips at once).
                    if (phase == 0x04 || phase == 0x08 || phase == 0x80 ||
                        phase == 0x100 || phase == 0x200)
                        sfx::Play(sfx::Id::Phase);
                } else if (type == MSG_SUMMONING) {
                    // A monster is being Normal/Tribute Summoned. Layout:
                    //   code(4), controller(1), location(1), sequence(4), position(4).
                    // Stash its identity + bump the summon-flash counter so the UI
                    // can bloom the actual card in its zone.
                    uint32_t code = pr.u32();
                    uint8_t  scon = pr.u8();
                    uint8_t  sloc = pr.u8();
                    uint32_t sseq = pr.u32();
                    (void)pr.u32();   // position (unused)
                    g_summon_flash_code = code;
                    g_summon_flash_con  = (uint8_t)(scon & 1);
                    g_summon_flash_loc  = sloc;
                    g_summon_flash_seq  = sseq;
                    const uint32_t ntype = pr.remaining() >= 5 ? pr.u32() : 0x10000000u;
                    NoteOwnCutin({ code, signature_fx::Moment::Summon, pr.remaining() >= 1 ? pr.u8() : (uint8_t)0x02, 0, ntype });
                    g_summon_flash_type = 0;   // Normal/Tribute Summon → default bloom
                    g_summon_flash_id++;
                    g_opp_act_for[1u - ((unsigned)scon & 1u)] = true;   // their summon, your window
                    ELOG("[engine]     SUMMONING: code=%u con=%u loc=%02X seq=%u (flash #%u)\n",
                         code, scon, sloc, sseq, g_summon_flash_id);
                } else if (type == MSG_SPSUMMONING) {
                    // A monster is being Special Summoned. Same layout as SUMMONING:
                    //   code(4), controller(1), location(1), sequence(4), position(4).
                    // Bump the summon flash, and fire the method's full-screen cut-in
                    // (Fusion/Synchro/Ritual/Link) — the UI watches those counters
                    // separately.
                    uint32_t code = pr.u32();
                    uint8_t  scon = pr.u8();
                    uint8_t  sloc = pr.u8();
                    uint32_t sseq = pr.u32();
                    (void)pr.u32();   // position (unused)
                    // The core appends summon.type after the location (the sumtype
                    // that flowed into Duel.SpecialSummon — Synchro/Xyz/Fusion/etc.).
                    // Read it only if present, so an unpatched core just yields the
                    // default bloom instead of misreading.
                    uint32_t stype = (pr.remaining() >= 4) ? pr.u32() : 0;
                    const uint8_t came = (pr.remaining() >= 1) ? pr.u8() : (uint8_t)0;         // where from
                    g_summon_flash_code = code;
                    g_summon_flash_con  = (uint8_t)(scon & 1);
                    g_summon_flash_loc  = sloc;
                    g_summon_flash_seq  = sseq;
                    g_summon_flash_type = SummonKindFromType(stype);
                    g_summon_flash_id++;
                    g_opp_act_for[1u - ((unsigned)scon & 1u)] = true;
                    ELOG("[engine]     SPSUMMONING: code=%u con=%u loc=%02X seq=%u stype=0x%08X kind=%u (flash #%u)\n",
                         code, scon, sloc, sseq, stype, g_summon_flash_type, g_summon_flash_id);
                    // Fire the matching full-screen cut-in based on the actual
                    // summon METHOD the core reported (g_summon_flash_type), not the
                    // monster's card type. This means a Fusion/Synchro/Ritual/Link
                    // monster brought back by a plain Special Summon (e.g. revived
                    // from the GY) plays NO cut-in — only a genuine Fusion/Synchro/
                    // Ritual/Link Summon does. Each method has its own sheet + counter
                    // that the duel screen watches independently.
                    // One of the card's own takes its place.
                    if (!NoteOwnCutin({ code, signature_fx::Moment::Summon, came, 0, stype ? stype : 0x40000000u })) switch (g_summon_flash_type) {
                        case 1: g_fusion_code  = code; g_fusion_id++;
                                ELOG("[engine]     SPSUMMONING fusion: code=%u (cut-in #%u)\n", code, g_fusion_id);
                                break;
                        case 2: g_synchro_code = code; g_synchro_id++;
                                ELOG("[engine]     SPSUMMONING synchro: code=%u (cut-in #%u)\n", code, g_synchro_id);
                                break;
                        case 4: g_ritual_code  = code; g_ritual_id++;
                                ELOG("[engine]     SPSUMMONING ritual: code=%u (cut-in #%u)\n", code, g_ritual_id);
                                break;
                        case 5: g_link_code    = code; g_link_id++;
                                ELOG("[engine]     SPSUMMONING link: code=%u (cut-in #%u)\n", code, g_link_id);
                                break;
                        // 3 = Xyz.
                        case 3: g_xyz_code     = code; g_xyz_id++;
                                ELOG("[engine]     SPSUMMONING xyz: code=%u (cut-in #%u)\n", code, g_xyz_id);
                                break;
                        default: break;   // normal / pendulum / etc.
                    }
                    // The summon cue. It lives HERE rather than in the message-type
                    // switch above because the sound depends on the method, and the
                    // method only exists once `stype` has been parsed out of this
                    // payload. Both blocks run for every message in the buffer, so
                    // this still fires exactly once per MSG_SPSUMMONING.
                    if (SummonSfxKind(stype) == sfx::SummonKind::Pendulum) {
                        // One aura (and one Pendulum stinger) per Pendulum Summon,
                        // not per monster: already fired when the pick was
                        // confirmed, or fired here by the first monster (someone
                        // else's summon, a replay, or a pick that needed no
                        // placement). Each monster itself still lands with the
                        // ordinary special summon cue.
                        if (g_pend_state != 2) FirePendAura(scon);
                        sfx::Play(sfx::Id::SpecialSummon);
                    } else {
                        sfx::SummonKind skind = SummonSfxKind(stype);
                        uint32_t kbit = 1u << (uint32_t)skind;
                        // De-dup only applies when a stinger is actually in play —
                        // see sfx_mduel_played's declaration for why the vanilla cue
                        // is deliberately left un-guarded.
                        bool dup = sfx::MduelEnabled() &&
                                   skind != sfx::SummonKind::Generic &&
                                   (sfx_mduel_played & kbit) != 0;
                        if (!dup) {
                            sfx_mduel_played |= kbit;
                            sfx::PlaySpecialSummon(skind);
                        }
                    }
                } else if (type == MSG_BECOME_TARGET) {
                    // The cards an effect just targeted. Layout: count(4), then for
                    // each: controller(1), location(1), sequence(4), position(4).
                    uint32_t cnt = pr.u32();
                    if (cnt > (uint32_t)(pr.remaining() / 10)) cnt = (uint32_t)(pr.remaining() / 10);
                    g_target_cards.clear();
                    for (uint32_t i = 0; i < cnt; ++i) {
                        uint8_t  tcon = pr.u8();
                        uint8_t  tloc = pr.u8();
                        uint32_t tseq = pr.u32();
                        (void)pr.u32();   // position (unused)
                        g_target_cards.push_back({ (uint8_t)(tcon & 1), tloc, tseq });
                    }
                    if (!g_target_cards.empty()) g_target_id++;
                    ELOG("[engine]     BECOME_TARGET: %u card(s) (anim #%u)\n",
                         cnt, g_target_id);
                } else if (type == MSG_DAMAGE) {
                    // Layout: player(1), amount(4). Player LOSES amount LP.
                    uint8_t  player = pr.u8();
                    uint32_t amount = pr.u32();
                    g_life[player & 1] -= (int)amount;
                    if (g_life[player & 1] < 0) g_life[player & 1] = 0;
                    duel::EngineSetLife(player & 1, g_life[player & 1]);
                    // Attack damage or effect damage? MSG_DAMAGE itself won't say
                    // — it's a player and an amount — so the source is read off
                    // the damage-step window the core opens around battle damage.
                    // A burn effect that resolves INSIDE the damage step (a trap
                    // flipped in response to an attack, say) will read as attack
                    // damage; that's the one wrong case, it's rare, and the
                    // alternative is guessing from the amount, which is worse.
                    bool from_attack = g_attack_active && g_in_damage_step;
                    sfx::PlayLpCue(from_attack ? sfx::LpCue::AttackDamage
                                               : sfx::LpCue::EffectDamage);
                    NoteLpChange(player, from_attack ? LpChange::AttackDamage
                                                     : LpChange::EffectDamage);
                    ELOG("[engine]     DAMAGE: player %u -%u -> %d (%s)\n",
                         player, amount, g_life[player & 1],
                         from_attack ? "attack" : "effect");
                } else if (type == MSG_ATTACK) {
                    // An attack is declared. Layout: attacker loc_info(10) +
                    // target loc_info(10), each = con(1),loc(1),seq(4),pos(4). A
                    // target whose location byte is 0 means a direct attack. We
                    // stash both so the duel screen can draw the attack arrow.
                    uint8_t  acon = pr.u8();
                    uint8_t  aloc = pr.u8();
                    uint32_t aseq = pr.u32();
                    pr.u32();                       // attacker position (unused)
                    uint8_t  tcon = pr.u8();
                    uint8_t  tloc = pr.u8();
                    uint32_t tseq = pr.u32();
                    pr.u32();                       // target position (unused)
                    g_atk_a_con = (uint8_t)(acon & 1); g_atk_a_loc = aloc; g_atk_a_seq = aseq;
                    g_atk_direct = (tloc == 0);
                    g_atk_t_con = (uint8_t)(tcon & 1); g_atk_t_loc = tloc; g_atk_t_seq = tseq;
                    g_attack_active = true;
                    g_attack_id++;
                    g_opp_act_for[1u - ((unsigned)acon & 1u)] = true;   // their attack, your window
                    g_atk_stage = 0;          // declared — battle hasn't stepped yet
                    g_atk_waits = false;
                    g_in_damage_step = false; // ...and no damage window open yet
                    sfx::Play(sfx::Id::Attack);
                    ELOG("[engine]     ATTACK: con%u %02X[seq%u] -> %s con%u %02X[seq%u] (anim #%u)\n",
                         acon, aloc, aseq, g_atk_direct ? "DIRECT" : "target",
                         tcon, tloc, tseq, g_attack_id);
                } else if (type == MSG_BATTLE || type == MSG_DAMAGE_STEP_START) {
                    // The battle is stepping forward. These two are the core's
                    // markers between "an attack was declared" and "damage is being
                    // calculated", and their ORDER is a core implementation detail
                    // we deliberately don't depend on: whichever lands first opens
                    // the battle step (the attacker starts its lunge), the second
                    // opens the damage step (contact). MSG_BATTLE also says what
                    // the two are fighting with, which nothing else has told us yet
                    // of a monster that has only just been turned up.
                    if (g_attack_active && g_atk_stage < 2) g_atk_stage++;
                    // The damage window keys off the NAMED marker rather than off
                    // g_atk_stage, because a direct attack never sends MSG_BATTLE
                    // — there's no monster-vs-monster battle to report — so its
                    // stage only ever reaches 1 while damage is very much being
                    // dealt. MSG_DAMAGE_STEP_START means the damage step either
                    // way, whichever order the two markers arrive in.
                    if (type == MSG_DAMAGE_STEP_START) g_in_damage_step = true;
                    if (type == (g_atk_waits ? MSG_BATTLE : MSG_DAMAGE_STEP_START) && (g_atk_waits || g_holds.blow > 0.0f)) HoldFor(PaceSeconds(MSG_DAMAGE_STEP_START) + g_holds.blow);     // the winning blow waits a beat before it falls
                    if (type == MSG_BATTLE)
                        for (int k = 0; k < 2; ++k) {            // attacker, then target: place(10), ATK, DEF, destroyed
                            const uint8_t  con = pr.u8(), loc = pr.u8();
                            const uint32_t seq = pr.u32();
                            pr.u32();
                            const uint32_t atk = pr.u32(), def = pr.u32();
                            pr.u8();
                            if ((loc & 0x7F) == 0x04) duel::EngineSetBattleStats(con & 1, (int)seq, (int)atk, (int)def);
                        }
                    ELOG("[engine]     %s: attack stage -> %u\n",
                         type == MSG_BATTLE ? "BATTLE" : "DAMAGE_STEP_START",
                         (unsigned)g_atk_stage);
                } else if (type == MSG_ATTACK_DISABLED) {
                    // The declared attack was negated. Drop the arrow; no damage
                    // step follows for this attack.
                    g_attack_active = false;
                    g_atk_stage = 0;
                    g_in_damage_step = false;
                    g_attack_stop_id = g_attack_id;
                    HoldFor(g_holds.stop);
                    ELOG("[engine]     ATTACK_DISABLED\n");
                } else if (type == MSG_DAMAGE_STEP_END) {
                    // End of the damage step — the attack resolved; clear the arrow.
                    g_attack_active = false;
                    g_in_damage_step = false;
                    ELOG("[engine]     DAMAGE_STEP_END\n");
                } else if (type == MSG_RECOVER) {
                    // Layout: player(1), amount(4). Player GAINS amount LP.
                    uint8_t  player = pr.u8();
                    uint32_t amount = pr.u32();
                    g_life[player & 1] += (int)amount;
                    duel::EngineSetLife(player & 1, g_life[player & 1]);
                    sfx::PlayLpCue(sfx::LpCue::Recover);
                    NoteLpChange(player, LpChange::Recover);
                    HoldFor(g_holds.life);
                    ELOG("[engine]     RECOVER: player %u +%u -> %d\n",
                         player, amount, g_life[player & 1]);
                } else if (type == MSG_LPUPDATE) {
                    // Layout: player(1), lp(4). Authoritative absolute LP value.
                    uint8_t  player = pr.u8();
                    uint32_t lp     = pr.u32();
                    g_life[player & 1] = (int)lp;
                    duel::EngineSetLife(player & 1, g_life[player & 1]);
                    // Deliberately NOT noted as an LP change: this message is
                    // silent and usually just restates a total MSG_DAMAGE or
                    // MSG_RECOVER already applied. Noting it would overwrite the
                    // real reason with "None" and cost the count-up its pacing.
                    ELOG("[engine]     LPUPDATE: player %u = %u\n", player, lp);
                } else if (type == MSG_HINT) {
                    // Layout: hint_type(1), player(1), desc(8). HINT_SELECTMSG (3)
                    // carries the caption for the card-selection prompt that
                    // immediately follows (e.g. "Select the card(s) to discard").
                    // We resolve the desc to text and stash it as the banner caption.
                    uint8_t  htype = pr.u8();
                    uint8_t  hpl   = pr.u8();
                    uint64_t hdesc = pr.u64();
                    if (htype == HINT_SELECTMSG) {
                        std::string txt = strings::GetDesc(hdesc);
                        g_select_hint = txt;
                        g_select_hint_desc = hdesc;
                        ELOG("[engine]     HINT SELECTMSG desc=%llu -> \"%s\"\n",
                             (unsigned long long)hdesc, txt.c_str());
                    } else if (htype >= 6 && htype <= 9) {
                        // HINT_RACE, HINT_ATTRIB, HINT_CODE, HINT_NUMBER: what a player
                        // just declared. Both sides are told. The caption it was asked
                        // with says whether a number was a Level, and is used up.
                        static const Declared::Kind kKind[4] = { Declared::Type, Declared::Attribute, Declared::Name, Declared::Number };
                        Declared dd{ kKind[htype - 6], (int)(hpl & 1), hdesc };
                        if (dd.kind == Declared::Number && g_select_hint_desc == 567) dd.kind = Declared::Level;
                        if (g_declared.size() < 8) g_declared.push_back(dd);
                        g_select_hint.clear(); g_select_hint_desc = 0;
                        HoldFor(0.55f);
                        ELOG("[engine]     HINT DECLARED p%d kind=%d value=%llu\n", dd.seat, (int)dd.kind, (unsigned long long)dd.value);
                    } else if (htype == HINT_CARD) {
                        NoteForced((uint32_t)hdesc);
                    } else if (htype == HINT_ZONE) {
                        // Kaidan custom: a script asking for a zone animation.
                        // Cosmetic only — see ZONEFX_* in constant.lua.
                        ApplyZoneFXHint(hpl, hdesc);
                    } else if (htype == HINT_KAIDAN_FORCED) {
                        NoteForcedDesc(hdesc);
                    } else if (htype == HINT_KAIDAN_SAVED) {
                        if (g_card_saves.size() < 32)
                            g_card_saves.push_back({ (uint8_t)(hpl & 1), (uint8_t)((hdesc >> 8) & 0x7F), (uint32_t)(hdesc & 0xFF), (int)((hdesc >> 16) & 0xFF) });
                        ELOG("[engine]     HINT SAVED p%d loc=%02X seq=%u kind=%d\n", (int)(hpl & 1), (unsigned)((hdesc >> 8) & 0x7F), (unsigned)(hdesc & 0xFF), (int)((hdesc >> 16) & 0xFF));
                    } else if (htype == HINT_MESSAGE) {
                        // A text message addressed to a player (the core's chat-like
                        // notice) — give it the message chime.
                        sfx::Play(sfx::Id::ChatMessage);
                    }
                } else if (type == MSG_MOVE) {
                    // EdoPro layout: code(4),
                    //   previous: controller(1), location(1), sequence(4), position(4)
                    //   current:  controller(1), location(1), sequence(4), position(4)
                    //   reason(4)
                    uint32_t code      = pr.u32();
                    uint8_t  pcon      = pr.u8();
                    uint8_t  ploc      = pr.u8();
                    uint32_t pseq      = pr.u32();
                    uint32_t ppos      = pr.u32();
                    uint8_t  ccon      = pr.u8();
                    uint8_t  cloc      = pr.u8();
                    uint32_t cseq      = pr.u32();
                    // A card leaving the Deck (searched to hand, milled, banished,
                    // etc.) means whatever the core previously told us was the public
                    // "known top card" (MSG_DECK_TOP) is no longer necessarily on top —
                    // that exact card is gone. Clear it so the pile shows a fresh card
                    // back until the core reveals the NEW top again.
                    if ((ploc & 0x7F) == LOCATION_DECK)
                        g_deck_top_code[pcon & 1] = 0;
                    uint32_t cpos      = pr.u32();
                    uint32_t reason    = (pr.remaining() >= 4) ? pr.u32() : 0;
                    // Everyone sees a card that lands face-up, in a Graveyard or under a
                    // monster. The hand, the Deck and anything face-down tell nobody.
                    if (cloc && !(cloc & (LOCATION_HAND | LOCATION_DECK)) &&
                        ((cloc & (LOCATION_GRAVE | 0x80)) || (cpos & 0x05u))) {
                        NoteSeen(code, ccon);
                        if ((pcon & 1) != (ccon & 1) && ploc) NoteSeen(code, pcon);
                    }
                    if (cloc == LOCATION_SZONE && ploc != LOCATION_SZONE && (cpos & 0x05u)) NoteTurnedUp(code, ccon, cseq);

                    // ── Prune stale equip / target links ─────────────────────
                    // A card leaving its zone ends any link naming that zone, and the
                    // CORE WILL NOT TELL US:
                    //   • MSG_UNEQUIP is defined but NEVER emitted — card::unequip()
                    //     silently drops its pointers.
                    //   • MSG_CANCEL_TARGET is only emitted by cancel_card_target(),
                    //     which is reachable ONLY from Lua. When a card simply leaves
                    //     the field the core calls clear_card_target() instead, which
                    //     sends nothing at all.
                    // So MSG_MOVE is the only place the client can find out.
                    //
                    // Without this, flipping a monster face-down (which sends its
                    // equips to the Graveyard) left the equip badge sitting in the
                    // now-empty S/T zone AND on the face-down monster: the link still
                    // named zones neither card occupied any more.
                    //
                    // Drop any link naming the card's PREVIOUS zone, when that zone was
                    // on the field and the card actually went somewhere else. A card
                    // that merely flips or changes position reports the SAME zone
                    // twice, so its link correctly survives.
                    {
                        uint8_t pl8 = (uint8_t)(ploc & 0x7F);
                        // The OVERLAY bit again, and here it MATTERS. A detached Xyz
                        // material reports its previous location as the HOST's zone
                        // with 0x80 set — controller, location and sequence all
                        // describe the monster it was attached to, not the material.
                        // Masking that to 0x04 makes this read "a card left the host's
                        // Monster Zone" and erase every equip and target link naming
                        // that zone: detach one material to pay a cost and the Equip
                        // Spell on your Xyz monster silently loses its badge and its
                        // link while the card is still equipped. Nothing left that
                        // zone at all — the material was never in it.
                        bool from_overlay = (ploc & 0x80) != 0;
                        bool was_on_field = !from_overlay &&
                                            (pl8 == LOCATION_MZONE || pl8 == LOCATION_SZONE);
                        bool same_zone = ((ccon & 1) == (pcon & 1)) &&
                                         ((cloc & 0x7F) == pl8) && (cseq == pseq);
                        if (was_on_field && !same_zone && (ccon & 1) != (pcon & 1) && !(cloc & 0x80) &&
                            ((cloc & 0x7F) == LOCATION_MZONE || (cloc & 0x7F) == LOCATION_SZONE)) HoldFor(g_holds.control);
                        if (was_on_field && !same_zone && pl8 == LOCATION_MZONE && (cloc & 0xFF) == LOCATION_MZONE) {
                            // It only stands somewhere else now (or on the other side):
                            // what it is equipped with goes along.
                            const TargetPair at{ (uint8_t)(pcon & 1), pl8, pseq, (uint8_t)(ccon & 1), LOCATION_MZONE, cseq };
                            MoveLinks(&at, 1);
                        } else if (was_on_field && !same_zone) {
                            for (auto* L : { &g_equips, &g_card_targets }) {
                                for (size_t i = 0; i < L->size(); ) {
                                    const TargetPair& t = (*L)[i];
                                    bool hit = (t.c1 == (pcon & 1) && (t.l1 & 0x7F) == pl8 && t.s1 == pseq)
                                            || (t.c2 == (pcon & 1) && (t.l2 & 0x7F) == pl8 && t.s2 == pseq);
                                    if (hit) L->erase(L->begin() + i);
                                    else ++i;
                                }
                            }
                        }
                    }
                    // Destruction cue: the core flags a destroyed card in the move
                    // reason. Play once per buffer (guarded above) to avoid a stack
                    // of overlapping plays when several cards are destroyed at once.
                    //
                    // Not when the card is being PUT on the field. The core never
                    // refreshes the reason for that move, so it repeats whatever sent
                    // the card away last time: a Trap destroyed earlier and now Set
                    // from the Graveyard still says "destroyed". The one real case is
                    // a destroyed monster that stays on as a Spell/Trap.
                    const uint8_t dfrom = (uint8_t)(ploc & 0x7F), dto = (uint8_t)(cloc & 0x7F);
                    const bool put_on_field = !(cloc & 0x80) && (dto == LOCATION_MZONE || dto == LOCATION_SZONE);
                    const bool stays_as_spell = !(ploc & 0x80) && dfrom == LOCATION_MZONE && dto == LOCATION_SZONE;
                    if ((reason & REASON_DESTROY) && (!put_on_field || stays_as_spell) && !sfx_destroyed) {
                        sfx::Play(sfx::Id::Destroyed);
                        sfx_destroyed = true;
                    }
                    // ── Battle destruction: hold the core a beat longer ──────
                    // A monster that loses a battle now shatters on the board
                    // before it flies to the graveyard: the client greys the card
                    // out in the zone it just vacated and plays the card-crack
                    // sheet over it (see kCardCrackDur in screen_duel.cpp, 0.55s).
                    // The generic MSG_MOVE hold is 20/60 ≈ 0.33s, which would let
                    // the core start the NEXT attack — or the next damage step —
                    // while the card was still visibly cracking apart, so the
                    // shatter got trampled by whatever came next.
                    //
                    // 38/60 ≈ 0.63s covers the crack plus a short beat, which is
                    // the "ever so slightly slower" the animation needs and no
                    // more. The flight to the graveyard is deliberately NOT
                    // covered: it takes 0.8s and, like every other move, it's fine
                    // for the core to carry on while a card is still travelling.
                    //
                    // Only from a monster zone: REASON_BATTLE is also set on the
                    // damage-step destruction of things that were never on the
                    // board as monsters, and those have no zone to crack.
                    if ((reason & REASON_DESTROY) && (reason & REASON_BATTLE) &&
                        !(ploc & 0x80) && (ploc & 0x7F) == LOCATION_MZONE) {
                        const float kBattleDestroyHold = 38.0f / 60.0f;
                        g_pace_armed = true;
                        if (kBattleDestroyHold > g_pace_dur) g_pace_dur = kBattleDestroyHold;
                    }
                    if (ploc == LOCATION_DECK && cloc == LOCATION_HAND) HoldFor(FindTime(++added));
                    if (OffTheDeck(ploc, cloc, reason)) HoldFor(MillTime(++milled) * g_holds.mill);
                    // Back to the hand off the field: it is let go up before the duel goes on.
                    if (g_holds.home > 0.0f && GoesBack(ploc, cloc, reason)) HoldFor(HomeTime(++homed, cloc != LOCATION_HAND));
                    // A face-down card landing on the field from OFF the field is a Set.
                    // MSG_SET already covers hand Sets; effect MoveToField only emits this
                    // MOVE, so cue the "set" sound here too (once per buffer, and never
                    // twice with MSG_SET thanks to the shared guard).
                    {
                        // The OVERLAY bit has to be excluded before anything else is
                        // read. A card ATTACHED as Xyz material arrives with
                        // location 0x84 — overlay | monster zone — so masking with
                        // 0x7F leaves 0x04 and it looks like it landed in a Monster
                        // Zone. Worse, `position` on an overlay unit is not a
                        // position at all: it carries the material's index in the
                        // pile (the log shows pos0, pos1, pos2 for three materials
                        // on one host), and index 2 collides with
                        // POS_FACEDOWN_ATTACK while 8 collides with
                        // POS_FACEDOWN_DEFENSE. So attaching material read as
                        // "a face-down card just landed on the field" and cued the
                        // Set sound. Attaching is not Setting and has no cue.
                        bool overlay    = ((cloc & 0x80) != 0) || ((ploc & 0x80) != 0);
                        bool to_field   = ((cloc & 0x7F) == 0x04) || ((cloc & 0x7F) == 0x08);
                        bool from_field = ((ploc & 0x7F) == 0x04) || ((ploc & 0x7F) == 0x08);
                        bool facedown   = (cpos & (POS_FACEDOWN_ATTACK | POS_FACEDOWN_DEFENSE)) != 0;
                        if (!overlay && to_field && !from_field && facedown && !sfx_set) {
                            sfx::Play(sfx::Id::Set);
                            sfx_set = true;
                        }
                    }
                    ELOG("[engine]     MOVE: card %u  %02X[seq%u] -> con%u %02X[seq%u] pos%u\n",
                         code, ploc, pseq, ccon, cloc, cseq, cpos);
                    if (!((cloc | ploc) & 0x80) && ((cloc & 0x7F) == LOCATION_MZONE || (cloc & 0x7F) == LOCATION_SZONE)) {
                        if ((ploc & 0x7F) == LOCATION_GRAVE && (cloc & 0x7F) == LOCATION_MZONE) HoldFor(g_holds.revive);
                        if ((ploc & 0x7F) == LOCATION_REMOVED) HoldFor(g_holds.rift);
                    }
                    // Record this move so the UI can animate it from the right
                    // source (e.g. a detached material flies off its host monster,
                    // not from the hand). Kept small; consumed by the UI per frame.
                    {
                        MoveRecord mr;
                        mr.code = code;
                        mr.from_con = pcon & 1; mr.from_loc = ploc; mr.from_seq = pseq;
                        mr.to_con   = ccon & 1; mr.to_loc   = cloc; mr.to_seq   = cseq;
                        // Why it moved — lets the UI single out a battle destruction
                        // (REASON_DESTROY | REASON_BATTLE) and crack the card in its
                        // zone instead of flying it straight to the graveyard.
                        mr.reason   = reason;
                        // ...and how it was sitting, so the crack ghost can be
                        // drawn sideways for a defender / face-down for a set.
                        mr.from_pos = ppos;
                        mr.at       = MoveClock();
                        KeepMove(mr);
                    }
                    // ── Xyz material (overlay) handling ──────────────────────
                    // An overlay location has the 0x80 bit. The base bits tell us
                    // WHICH overlay it is:
                    //   0xC0 (0x80|0x40 EXTRA) = an overlay GROUP collecting
                    //         materials while the Xyz host is still being summoned;
                    //         cseq is the group id (host source seq), not a field
                    //         zone — park as pending.
                    //   0x84 (0x80|0x04 MZONE) = an overlay on a monster already on
                    //         the field at cseq — attach directly.
                    // Moving OUT of an overlay detaches it.
                    bool to_overlay       = (cloc & 0x80) != 0;
                    bool to_overlay_group = to_overlay && ((cloc & 0x7F) != 0x04);
                    bool from_overlay     = (ploc & 0x80) != 0;
                    // Kaidan custom: an Astralay material carries the top bit of its
                    // position field (set by the core's get_info_location). Same
                    // OVERLAY location byte, but it belongs in the separate Astralay
                    // pile, not the Xyz overlay list.
                    bool to_astralay      = to_overlay && (cpos & 0x80000000u);
                    bool from_astralay    = from_overlay && (ppos & 0x80000000u);
                    if (from_overlay) {
                        if (from_astralay)
                            duel::EngineDetachAstralay(pcon & 1, (int)pseq, code);
                        else
                            duel::EngineDetachMaterial(pcon & 1, (int)pseq, code);
                    }
                    int moved_foil = -1;
                    duel::EngineBeginMove();
                    if (!from_overlay)
                        moved_foil = duel::EngineRemoveAt(pcon & 1, ploc, (int)pseq, code);
                    if (to_overlay) {
                        if (to_astralay)
                            duel::EngineAttachAstralay(ccon & 1, (int)cseq, code);
                        else
                            duel::EngineAttachMaterial(ccon & 1, (int)cseq, code, to_overlay_group);
                    } else {
                        duel::EnginePlaceCard(ccon & 1, code, cloc, (int)cseq, (int)cpos, moved_foil);
                        // A card reaching the hand from somewhere everybody could
                        // see it (the Graveyard, an Xyz pile, or face-up on the
                        // field / banished / Extra Deck) is public: a spectator
                        // may see it. From the Deck, or face-down, it is not.
                        if ((cloc & 0x7F) == LOCATION_HAND) {
                            const uint8_t pb = (uint8_t)(ploc & 0x7F);
                            const bool from_public =
                                from_overlay || pb == LOCATION_GRAVE ||
                                ((pb == LOCATION_MZONE || pb == LOCATION_SZONE ||
                                  pb == LOCATION_REMOVED || pb == LOCATION_EXTRA) &&
                                 (ppos & 0x5) != 0);
                            if (from_public) duel::EngineMarkHandPublic(ccon & 1, -1);
                        }
                        // If a monster just landed in a zone, flush any Xyz
                        // materials that were parked under its overlay group. The
                        // overlay group id equals the monster's PREVIOUS sequence
                        // (its extra-deck/source seq) in this core, so try that.
                        if ((cloc & 0x7F) == 0x04) {
                            duel::EngineFlushPendingMaterials(ccon & 1, (int)pseq, (int)cseq);
                            // Some flows use the destination seq as the group id.
                            duel::EngineFlushPendingMaterials(ccon & 1, (int)cseq, (int)cseq);
                        }
                    }
                } else if (type == MSG_POS_CHANGE) {
                    // code(4), controller(1), location(1), sequence(1),
                    // previous_position(1), current_position(1) = 9 bytes.
                    // Without this the board kept the old orientation, so a monster
                    // switched to Defense (or flip-summoned) never rotated on-field.
                    uint32_t code = pr.u32();
                    uint8_t  con  = pr.u8();
                    uint8_t  loc  = pr.u8();
                    uint8_t  seq  = pr.u8();
                    uint8_t  ppos = pr.u8();
                    uint8_t  cpos = pr.u8();
                    (void)ppos;
                    ELOG("[engine]     POS_CHANGE: card %u con%u %02X[seq%u] pos %u->%u\n",
                         code, con, loc, seq, ppos, cpos);
                    duel::EngineSetPosition(con & 1, loc, (int)seq, (int)cpos);
                    if (cpos & 0x05u) NoteSeen(code, con);
                    if ((ppos & 0x0Au) && (cpos & 0x05u) && (loc & 0x7F) == LOCATION_SZONE) NoteTurnedUp(code, con, seq);
                    HoldFor((ppos & 0x0Au) && (cpos & 0x05u) ? (loc & 0x7F) == LOCATION_SZONE ? g_holds.unset : std::max(g_holds.turn, g_holds.flip) : g_holds.turn);
                } else if (type == MSG_FLIPSUMMONING) {
                    // A monster is being Flip Summoned. Payload: code(4) +
                    // loc_info(con(1),loc(1),seq(4),pos(4)) = 14 bytes. The core sends
                    // NO POS_CHANGE for a flip, so we capture the target here and turn
                    // it face-up when FLIPSUMMONED confirms below (SFX fires separately
                    // in the audio pass).
                    const uint32_t flip_code = pr.u32();
                    g_flip_con = pr.u8();
                    NoteSeen(flip_code, g_flip_con);
                    g_flip_loc = pr.u8();
                    g_flip_seq = pr.u32();
                    (void)pr.u32();               // pos (flip → face-up attack by rule)
                    g_flip_pending = true;
                    NoteOwnCutin({ flip_code, signature_fx::Moment::Summon, 0x04, 0, 0x20000000u });
                    g_opp_act_for[1u - ((unsigned)g_flip_con & 1u)] = true;
                    ELOG("[engine]     FLIPSUMMONING: con%u %02X[seq%u]\n",
                         g_flip_con, g_flip_loc, g_flip_seq);
                } else if (type == MSG_CARD_HINT) {
                    // loc_info(controler u8, location u8, sequence u32, position u32)
                    // + chint_type(u8) + value(u64). CHINT_DESC_ADD/REMOVE carry an
                    // effect description (EFFECT_FLAG_CLIENT_HINT, additive aux
                    // strings) we surface in the card's hover panel.
                    uint8_t  con  = pr.u8();
                    uint8_t  loc  = pr.u8();
                    uint32_t seq  = pr.u32();
                    uint32_t pos  = pr.u32();
                    uint8_t  ctyp = pr.u8();
                    uint64_t val  = pr.u64();
                    (void)pos;
                    if (ctyp == CHINT_DESC_ADD)
                        duel::EngineAddCardHint(con & 1, loc, (int)seq, val);
                    else if (ctyp == CHINT_DESC_REMOVE)
                        duel::EngineRemoveCardHint(con & 1, loc, (int)seq, val);
                    // Other CHINT_* kinds (turn counter, race/attribute overrides)
                    // are ignored for now — live stats already cover those.
                } else if (type == MSG_PLAYER_HINT) {
                    // player(u8) + phint_type(u8) + desc(u64) = 10 bytes.
                    //
                    // The PLAYER-scoped sibling of MSG_CARD_HINT above. The core
                    // emits these from field::add_effect / field::remove_effect for
                    // any effect flagged EFFECT_FLAG_PLAYER_TARGET|CLIENT_HINT —
                    // i.e. exactly what aux.RegisterClientHint(c,nil,tp,...) builds
                    // — which is how a script says "this player cannot Special
                    // Summon this turn" in a way a client can actually display.
                    //
                    // Note there is NO location info and NO card code here: the
                    // description is the entire payload. The applying card is still
                    // recoverable, because a description IS a packed
                    // aux.Stringid(code, idx) — see strings::GetDesc. That's what
                    // lets the Player Restrictions panel print the card's name in
                    // front of the string and make it clickable.
                    //
                    // ADD/REMOVE are the core's own bookkeeping, which is why we
                    // never expire an entry ourselves: the effect's reset flags
                    // (end of turn, end of chain, while-face-up, …) decide when
                    // remove_effect runs, so honouring the pair reproduces the
                    // script's intended lifetime exactly.
                    uint8_t  plr  = pr.u8();
                    uint8_t  ptyp = pr.u8();
                    uint64_t val  = pr.u64();
                    int      seat = plr & 1;
                    if (val != 0 && ptyp == PHINT_DESC_ADD) {
                        auto& v = g_player_hints[seat];
                        bool bumped = false;
                        for (auto& ph : v)
                            if (ph.desc == val) { ++ph.count; bumped = true; break; }
                        if (!bumped) v.push_back(PlayerHint{ val, 1 });
                        ELOG("[engine]     PLAYER_HINT: +p%d desc=%llu (n=%zu)\n",
                             seat, (unsigned long long)val, v.size());
                    } else if (val != 0 && ptyp == PHINT_DESC_REMOVE) {
                        auto& v = g_player_hints[seat];
                        for (size_t i = 0; i < v.size(); ++i) {
                            if (v[i].desc != val) continue;
                            // Drop ONE assertion, not the entry — a second copy of
                            // the same restriction has to survive the first reset.
                            if (--v[i].count <= 0) v.erase(v.begin() + (ptrdiff_t)i);
                            break;
                        }
                        ELOG("[engine]     PLAYER_HINT: -p%d desc=%llu (n=%zu)\n",
                             seat, (unsigned long long)val, v.size());
                    }
                } else if (type == MSG_SPSUMMONED) {
                    // The summon is complete: a Pendulum Summon's aura may close.
                    if (g_pend_state == 2) g_pend_state = 0;
                } else if (type == MSG_SELECT_IDLECMD) {
                    // Back to idle: a Pendulum Summon picked and then cancelled, or
                    // one that has finished, leaves nothing armed.
                    g_pend_state = 0;
                    // DIAGNOSTIC: dump the raw payload so we can see the true
                    // entry layout for this core version.
                    {
                        const uint8_t* dbg = msg_start + 1;  // skip type byte
                        uint32_t dbglen = (mlen > 0) ? mlen - 1 : 0;
                        char hex[600]; int hp = 0;
                        for (uint32_t b = 0; b < dbglen && hp < 560; ++b)
                            hp += std::snprintf(hex+hp, sizeof(hex)-hp, "%02X ", dbg[b]);
                        ELOG("[engine]   IDLECMD raw (%u bytes): %s\n", dbglen, hex);
                    }
                    // The active player's Main-Phase menu. Layout (EdoPro):
                    //   player(1)
                    //   summonable:     count(4) + count×[code(4),con(1),loc(1),seq(4)]
                    //   spsummonable:   same entry shape
                    //   repositionable: same
                    //   monster_set:    same
                    //   spell_set:      same
                    //   activatable:    count(4) + count×[code(4),con(1),loc(1),seq(4),desc(8)]
                    //   to_bp(1), to_ep(1), can_shuffle(1)
                    g_idle_actions.clear();
                    g_can_bp = g_can_ep = false;

                    uint8_t idle_player = pr.u8();

                    auto read_simple = [&](IdleKind kind){
                        uint32_t cnt = pr.u32();
                        // Guard against a misaligned parse: each entry is 10 bytes,
                        // so a count that can't fit in the remaining buffer means
                        // we've desynced. Clamp to what fits to avoid a crash.
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 10);
                        if (cnt > maxfit) {
                            ELOG("[engine]   !! idle list overflow: cnt=%u max=%u (clamped)\n",
                                 cnt, maxfit);
                            cnt = maxfit;
                        }
                        for (uint32_t i = 0; i < cnt; ++i) {
                            uint32_t code = pr.u32();
                            uint8_t  con  = pr.u8();
                            uint8_t  loc  = pr.u8();
                            uint32_t seq  = pr.u32();
                            IdleAction a; a.kind = kind; a.code = code; a.index = (int)i;
                            a.location = loc; a.sequence = seq; a.controller = con & 1;
                            g_idle_actions.push_back(a);
                        }
                        return cnt;
                    };
                    // Repositionable entries are SHORTER: code(4)+con(1)+loc(1)+
                    // seq(1) = 7 bytes (the card is already on the field, so its
                    // sequence fits in one byte). Reading them as 10 bytes desyncs
                    // the whole rest of the message — this was the crash cause.
                    auto read_repos = [&](){
                        uint32_t cnt = pr.u32();
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 7);
                        if (cnt > maxfit) {
                            ELOG("[engine]   !! repos overflow: cnt=%u max=%u (clamped)\n",
                                 cnt, maxfit);
                            cnt = maxfit;
                        }
                        for (uint32_t i = 0; i < cnt; ++i) {
                            uint32_t code = pr.u32();
                            uint8_t  con  = pr.u8();
                            uint8_t  loc  = pr.u8();
                            uint8_t  seq  = pr.u8();
                            IdleAction a; a.kind = IdleKind::Reposition;
                            a.code = code; a.index = (int)i;
                            a.location = loc; a.sequence = seq; a.controller = con & 1;
                            g_idle_actions.push_back(a);
                        }
                        return cnt;
                    };
                    uint32_t n_sum  = read_simple(IdleKind::Summon);
                    uint32_t n_sp   = read_simple(IdleKind::SpSummon);
                    uint32_t n_rep  = read_repos();
                    uint32_t n_mset = read_simple(IdleKind::MonsterSet);
                    uint32_t n_sset = read_simple(IdleKind::SpellSet);

                    // Activatable entries (modern non-compat core): each is
                    //   code(4),con(1),loc(1),seq(4),desc(8),flag(1) = 19 bytes.
                    // The trailing EFFECT_CLIENT_MODE flag is present after EVERY
                    // entry (EdoPro reads it unconditionally in non-compat). The
                    // old code skipped it only BETWEEN entries, leaving the last
                    // entry's flag in the buffer — which then got read as to_bp,
                    // so the Battle Phase looked illegal whenever you had any
                    // activatable effect. Read the flag after every entry so the
                    // to_bp / to_ep bytes that follow land at the right offset.
                    uint32_t n_act = pr.u32();
                    {
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 10);
                        if (n_act > maxfit) {
                            ELOG("[engine]   !! activatable overflow: cnt=%u max=%u (clamped)\n",
                                 n_act, maxfit);
                            n_act = maxfit;
                        }
                    }
                    for (uint32_t i = 0; i < n_act; ++i) {
                        if (pr.remaining() < 10) break;
                        uint32_t code = pr.u32();
                        uint8_t  con  = pr.u8();
                        uint8_t  loc  = pr.u8();
                        uint32_t seq  = pr.u32();
                        uint64_t desc = 0;
                        if (pr.remaining() >= 8) desc = pr.u64();
                        // EFFECT_CLIENT_MODE byte — always present per entry. Its
                        // enum only uses 0..2, and the core sets the spare TOP BIT
                        // when the effect carries EFFECT_FLAG2_MANIFEST: "label this
                        // option Activate regardless of the card's kind". That's how
                        // a monster/Continuous-Spell hybrid tells its spell
                        // activation apart from its monster effects — both otherwise
                        // read "Use Effect".
                        uint8_t cmode = 0;
                        if (pr.remaining() >= 1) cmode = pr.u8();
                        IdleAction a; a.kind = IdleKind::Activate; a.code = code;
                        // Keep the FULL 64-bit desc (aux.Stringid(code,n) packs a
                        // card passcode into its high bits — truncating to 32 here
                        // used to silently corrupt it for almost every real card).
                        a.index = (int)i; a.desc = desc;
                        a.manifest = (cmode & 0x80) != 0;
                        a.location = loc; a.sequence = seq; a.controller = con & 1;
                        g_idle_actions.push_back(a);
                        ELOG("[engine]     ACTIVATE option: code=%u loc=%02X seq=%u con=%u desc=%llu\n",
                             code, loc, seq, con, (unsigned long long)desc);
                    }

                    uint8_t to_bp = pr.u8();
                    uint8_t to_ep = pr.u8();
                    g_can_bp = (to_bp != 0);
                    // End Phase is ALWAYS legal during your Main Phase in YGO, so
                    // we enable it regardless of the parsed flag (which can be
                    // misread if an entry size is off). This guarantees the player
                    // can always pass the turn.
                    g_can_ep = true;
                    (void)to_ep;
                    // Trailing can_shuffle byte: the core sets this when a hand
                    // shuffle is allowed this idle (hand size > 1, once-per-turn gate
                    // handled core-side). Read defensively — an unpatched/short
                    // message just leaves it false.
                    g_can_shuffle = (pr.remaining() >= 1) ? (pr.u8() != 0) : false;

                    ELOG("[engine]   IDLECMD: player=%u sum=%u sp=%u rep=%u mset=%u sset=%u act=%u bp=%u ep=%u(forced on)\n",
                         idle_player, n_sum, n_sp, n_rep, n_mset, n_sset, n_act, to_bp, to_ep);

                    // ── Opponent auto-pilot (TEST DUEL ONLY) ─────────────────
                    // In a hand-test the opponent has no human driver, so we
                    // auto-pass their turn to End Phase to keep testing moving.
                    // A real duel (LAN, etc.) has an actual player on both sides —
                    // gate this whole behavior behind active_test so it can never
                    // fire in a real match and silently skip a real player's turn.
                    bool opp_turn = duel::Current().active_test &&
                                    ((g_turn_player == 1) || (idle_player == 1));
                    if (opp_turn) {
                        // Snapshot BEFORE answering. g_can_ep is armed optimistically
                        // above, but the core refuses command 7 when it has no End
                        // Phase to go to (a monster with EFFECT_MUST_ATTACK in Main1,
                        // say). That draws a MSG_RETRY, and with no snapshot there was
                        // no window left to re-open and no UI to recover from — the
                        // test duel just spun. Restoring re-opens it with End Phase
                        // switched off, so YOU can drive the dummy seat out of it.
                        g_idle_seat = (int)idle_player;
                        SnapshotIdleForRetry();
                        int32_t resp = (0 << 16) | 7;   // command 7 = End Phase
                        EngineSetResponse( &resp, sizeof(resp));
                        g_retry_last_idle_cmd = 7;
                        g_handled_response = true;
                        auto_handled_prompt = true;
                        g_awaiting_idle = false;
                        g_idle_actions.clear();
                        ELOG("[engine]   (opponent auto-pass: END PHASE; turn_player=%d idle_player=%u)\n",
                             g_turn_player, idle_player);
                    } else {
                        g_awaiting_idle = true;
                        g_idle_seat = (int)idle_player;
                        SnapshotIdleForRetry();   // so a MSG_RETRY can re-open this
                        ELOG("[net] IDLE for seat %u  LocalSeat=%d -> %s\n",
                             idle_player, LocalSeat(),
                             ((int)idle_player == LocalSeat())
                                 ? "LOCAL (I answer)" : "REMOTE (I wait)");
                    }
                } else if (type == MSG_SELECT_BATTLECMD) {
                    // The active player's Battle-Phase menu. Layout (EdoPro,
                    // non-compat / modern core):
                    //   player(1)
                    //   activatable: count(4) +
                    //       count×[code(4),con(1),loc(1),seq(4),desc(8),flag(1)]   (19)
                    //   attackable:  count(4) +
                    //       count×[code(4),con(1),loc(1),seq(1),diratt(1)]         (8)
                    //   to_m2(1), to_ep(1)
                    // Response: attack=(idx<<16)|1, activate=(idx<<16)|0, M2=2, EP=3.
                    {
                        const uint8_t* dbg = msg_start + 1;
                        uint32_t dbglen = (mlen > 0) ? mlen - 1 : 0;
                        char hex[600]; int hp = 0;
                        for (uint32_t b = 0; b < dbglen && hp < 560; ++b)
                            hp += std::snprintf(hex+hp, sizeof(hex)-hp, "%02X ", dbg[b]);
                        ELOG("[engine]   BATTLECMD raw (%u bytes): %s\n", dbglen, hex);
                    }
                    g_battle_actions.clear();
                    g_can_m2 = false;
                    g_can_bp_ep = false;
                    g_attack_active = false;   // previous attack (if any) is done

                    uint8_t bplayer = pr.u8();

                    // Activatable effects (each entry is 19 bytes; the trailing
                    // 1-byte EFFECT_CLIENT_MODE flag is always present in the
                    // modern non-compat core).
                    uint32_t n_act = pr.u32();
                    {
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 19);
                        if (n_act > maxfit) {
                            ELOG("[engine]   !! battle activatable overflow: cnt=%u max=%u (clamped)\n",
                                 n_act, maxfit);
                            n_act = maxfit;
                        }
                    }
                    for (uint32_t i = 0; i < n_act; ++i) {
                        if (pr.remaining() < 19) break;
                        uint32_t code = pr.u32();
                        uint8_t  con  = pr.u8();
                        uint8_t  loc  = pr.u8();
                        uint32_t seq  = pr.u32();
                        uint64_t desc = pr.u64();
                        pr.u8();                     // EFFECT_CLIENT_MODE flag (unused)
                        BattleAction a; a.kind = BattleKind::Activate;
                        // Full 64-bit desc — see the IdleAction parsing above for
                        // why truncating to 32 bits corrupts it.
                        a.code = code; a.index = (int)i; a.desc = desc;
                        a.controller = (uint8_t)(con & 1); a.location = loc; a.sequence = seq;
                        g_battle_actions.push_back(a);
                        ELOG("[engine]     BP ACTIVATE: code=%u loc=%02X seq=%u con=%u desc=%llu\n",
                             code, loc, seq, con, (unsigned long long)desc);
                    }

                    // Attackable monsters (each entry is 8 bytes: seq is 1 byte
                    // here — the card is already on the field — plus a 1-byte
                    // "can attack directly" flag).
                    uint32_t n_atk = pr.u32();
                    {
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 8);
                        if (n_atk > maxfit) {
                            ELOG("[engine]   !! attackable overflow: cnt=%u max=%u (clamped)\n",
                                 n_atk, maxfit);
                            n_atk = maxfit;
                        }
                    }
                    for (uint32_t i = 0; i < n_atk; ++i) {
                        if (pr.remaining() < 8) break;
                        uint32_t code = pr.u32();
                        uint8_t  con  = pr.u8();
                        uint8_t  loc  = pr.u8();
                        uint8_t  seq  = pr.u8();
                        uint8_t  diratt = pr.u8();
                        BattleAction a; a.kind = BattleKind::Attack;
                        a.code = code; a.index = (int)i;
                        a.controller = (uint8_t)(con & 1); a.location = loc; a.sequence = seq;
                        a.can_direct = (diratt != 0);
                        g_battle_actions.push_back(a);
                        ELOG("[engine]     BP ATTACK: code=%u loc=%02X seq=%u con=%u direct=%u\n",
                             code, loc, seq, con, diratt);
                    }

                    uint8_t to_m2 = pr.u8();
                    uint8_t to_ep = pr.u8();
                    g_can_m2 = (to_m2 != 0);
                    // End Phase is always legal from the Battle Phase; force it on
                    // (same guard rationale as the idle prompt) so the turn can
                    // always be passed even if a count byte is misread.
                    g_can_bp_ep = true;
                    (void)to_ep;

                    ELOG("[engine]   BATTLECMD: player=%u act=%u atk=%u m2=%u ep=%u(forced on)\n",
                         bplayer, n_act, n_atk, to_m2, to_ep);

                    // Opponent auto-pilot (TEST DUEL ONLY): on the dummy opponent's
                    // Battle Phase, pass straight to End Phase so the turn returns.
                    // Gated behind active_test — a real duel never auto-passes.
                    bool opp_turn = duel::Current().active_test &&
                                    ((g_turn_player == 1) || (bplayer == 1));
                    if (opp_turn) {
                        // Snapshot first — same reason as the idle auto-pass above:
                        // g_can_bp_ep is forced on, but the core rejects command 3
                        // when to_ep is genuinely 0 (a must-attack monster in BP).
                        g_battle_seat = (int)bplayer;
                        SnapshotBattleForRetry();
                        int32_t resp = 3;   // to End Phase
                        EngineSetResponse( &resp, sizeof(resp));
                        g_retry_last_battle_cmd = 3;
                        g_handled_response = true;
                        auto_handled_prompt = true;
                        g_awaiting_battle = false;
                        g_battle_actions.clear();
                        ELOG("[engine]   (opponent auto-pass: END PHASE; turn_player=%d bplayer=%u)\n",
                             g_turn_player, bplayer);
                    } else {
                        g_awaiting_battle = true;
                        g_battle_seat = (int)bplayer;
                        SnapshotBattleForRetry();   // so a MSG_RETRY can re-open this
                    }
                } else if (type == MSG_SELECT_PLACE || type == MSG_SELECT_DISFIELD) {
                    // The core asks WHERE to place a card (SELECT_PLACE) or which
                    // field zone to pick (SELECT_DISFIELD — e.g. a zone to disable or
                    // a restricted summon location). Both are byte-identical:
                    //   player(1), count(1), flag(4), where a CLEARED bit = a
                    // selectable zone, and the response is the same per-zone triple
                    // [player(1), loc(1), seq(1)]. We reuse one code path so the same
                    // highlight-and-click UI serves both.
                    uint8_t  splayer = pr.u8();
                    uint8_t  place_count = pr.u8(); (void)place_count;
                    uint32_t flag    = pr.u32();
                    // In a TEST duel you pilot BOTH seats — exactly the rule
                    // IdleIsLocal() already uses — so a placement aimed at the dummy
                    // seat is still YOUR decision. Auto-picking it took real choices
                    // away: a card that places into the OPPONENT'S Pendulum Zone asks
                    // seat 1, and the auto-pick just grabbed the first open zone
                    // instead of letting you pick between the two.
                    //
                    // The UI needs no changes for this: the highlight/click test runs
                    // over BOTH sides' zones and IsPlaceableZone() derives its flag
                    // base from (controller == g_place_player), so an opponent-side
                    // zone is matched correctly once the prompt is armed.
                    //
                    // A REAL duel is untouched: active_test is false, so a remote
                    // player's prompt still falls through to neither branch and we
                    // wait for their answer over the relay.
                    bool place_manual = PromptIsLocal(splayer) || duel::Current().active_test;
                    // The first placement after your Pendulum Summon pick: the
                    // pick is confirmed, so the aura plays now (and holds this).
                    if (g_pend_state == 1 && type == MSG_SELECT_PLACE) FirePendAura(splayer);
                    if (place_manual) {
                        // YOUR placement → hand control to the UI: highlight the
                        // open zones and wait for a click (manual zone placement).
                        g_awaiting_place = true;
                        g_place_player   = splayer;
                        g_place_flag     = flag;
                        ELOG("[engine]   SELECT_PLACE flag=%08X -> awaiting player choice\n", flag);
                    } else if (PromptIsAuto(splayer)) {
                        // Opponent (no human) → auto-pick the first OPEN zone.
                        //
                        // The flag's LOW 16 bits are the asked player's own zones and
                        // the HIGH 16 the other side's, in both cases monsters at +0
                        // and spell/traps at +8 — the same mapping IsPlaceableZone()
                        // uses for the manual path.
                        //
                        // This previously searched only bits 16(opp MZONE), 24(opp
                        // S/T) and 0(own MZONE) — it NEVER looked at bit 8, the asked
                        // player's own SPELL/TRAP zones. A prompt offering only those
                        // (a Pendulum scale placement offers exactly S/T seq 0 and 4)
                        // therefore found nothing, fell through to the default
                        // loc=0x04 seq=0 — a zone the flag had explicitly disallowed —
                        // and the core answered MSG_RETRY forever.
                        //
                        // It also always answered with `splayer`, even when the zone
                        // it picked was in the high half, i.e. the OTHER player's
                        // side. The response's player byte must be the side the zone
                        // is actually on.
                        g_pending_place = true;
                        g_place_player  = splayer;
                        uint8_t chosen_pl = splayer, chosen_loc = 0x04, chosen_seq = 0;
                        bool found = false;
                        auto try_group = [&](int base, uint8_t loc, uint8_t pl, int nseq) {
                            for (int s = 0; s < nseq && !found; ++s)
                                if (!(flag & (1u << (base + s)))) {
                                    chosen_pl = pl; chosen_loc = loc;
                                    chosen_seq = (uint8_t)s; found = true;
                                }
                        };
                        uint8_t other = (uint8_t)(1u - (splayer & 1u));
                        // Own zones first (monsters, then S/T incl. the pendulum
                        // zones at seq 0/4), then the opponent's.
                        try_group(0,  0x04, splayer, 7);   // own MZONE (0-4 MMZ, 5-6 EMZ)
                        try_group(8,  0x08, splayer, 5);   // own S/T   (0-4)
                        try_group(16, 0x04, other,   7);   // other MZONE
                        try_group(24, 0x08, other,   5);   // other S/T
                        if (!found) {
                            // Nothing legal anywhere. Answering anyway just earns a
                            // MSG_RETRY loop, so say so loudly instead of guessing.
                            ELOG("[engine]   SELECT_PLACE flag=%08X -> NO legal zone for auto-pick!\n",
                                 flag);
                        }
                        uint8_t resp[3] = { (uint8_t)(chosen_pl & 1), chosen_loc, chosen_seq };
                        EngineSetResponse( resp, sizeof(resp));
                        ELOG("[engine]   SELECT_PLACE flag=%08X -> pl=%u loc=%02X seq=%u (opp auto)\n",
                             flag, chosen_pl & 1, chosen_loc, chosen_seq);
                        g_handled_response = true;
                        auto_handled_prompt = true;
                    }
                } else if (type == MSG_SELECT_POSITION) {
                    // The core asks which battle position. Payload: player(1),
                    // code(4), positions(1 bitmask). Bits: 0x1 face-up attack,
                    // 0x2 face-down attack, 0x4 face-up defense, 0x8 face-down
                    // defense. Response: position(4) = the single chosen bit.
                    uint8_t  pplayer   = pr.u8();
                    uint32_t code      = pr.u32();
                    uint8_t  positions = pr.u8();
                    if (g_pend_state == 1) FirePendAura(pplayer);   // as for SELECT_PLACE
                    // Count the allowed positions.
                    int nopt = 0;
                    for (uint32_t b = 0x1; b <= 0x8; b <<= 1) if (positions & b) ++nopt;
                    if (PromptIsLocal(pplayer) && nopt > 1) {
                        // Real choice for you → hand it to the UI and stop.
                        g_awaiting_position = true;
                        g_position_code = code;
                        g_position_mask = positions;
                        ELOG("[engine]   SELECT_POSITION code=%u mask=%02X -> awaiting player\n",
                             code, positions);
                    } else if (PromptIsMine(pplayer)) {
                        // Single option or opponent → auto-pick (face-up attack
                        // first, else the lowest allowed bit).
                        uint32_t chosen = 0x1;
                        if (!(positions & 0x1)) {
                            for (uint32_t b = 0x1; b <= 0x8; b <<= 1)
                                if (positions & b) { chosen = b; break; }
                        }
                        EngineSetResponse( &chosen, sizeof(chosen));
                        ELOG("[engine]   SELECT_POSITION mask=%02X -> %u (auto)\n",
                             positions, chosen);
                        g_handled_response = true;
                        auto_handled_prompt = true;
                    }
                } else if (type == MSG_CHAINING) {
                    // A card/effect is being put onto the chain. Layout (EdoPro):
                    //   code(4), loc_info{con(1),loc(1),seq(4),pos(4)} of the card,
                    //   triggering: con(1),loc(1),seq(4), description(8),
                    //   chain_size(4) = this card's chain-link number.
                    // Kaidan appends one more byte after that: the activation-
                    // shape flags (see ACT_FLAG_* in duel_engine.hpp). Read
                    // defensively, exactly like MSG_SELECT_CHAIN's per-option
                    // `optional` byte and MSG_SELECT_IDLECMD's trailing
                    // `can_shuffle` — a stock ocgcore just doesn't send it and
                    // every bit stays clear. `pr` is bounded to THIS message
                    // (see its construction above), so remaining()==0 here is a
                    // reliable "the core didn't send it" and can never read into
                    // whatever message follows in the same buffer.
                    uint32_t code = pr.u32();
                    uint8_t  con  = pr.u8();
                    uint8_t  loc  = pr.u8();
                    uint32_t seq  = pr.u32();
                    uint32_t pos  = pr.u32(); (void)pos;
                    uint8_t  tcon = pr.u8(); (void)tcon;
                    uint8_t  tloc = pr.u8(); (void)tloc;
                    uint32_t tseq = pr.u32(); (void)tseq;
                    uint64_t desc = pr.u64();
                    uint32_t link = pr.u32();
                    uint8_t  aflags = (pr.remaining() >= 1) ? pr.u8() : (uint8_t)0;
                    uint8_t  eline  = (pr.remaining() >= 1) ? pr.u8() : (uint8_t)0;      // which effect of its script: e1 = 1
                    ChainLink cl;
                    cl.code = code; cl.controller = con & 1;
                    cl.location = loc; cl.sequence = seq;
                    cl.link = (int)link;
                    cl.desc = desc;   // effect text id — drives the previewer highlight
                    cl.act_flags = aflags;
                    cl.uid = ++g_link_uid;
                    g_chain_links.push_back(cl);
                    NoteSeen(code, con);
                    if (link <= 1) g_resolve_called = false;
                    if (g_chain_card_pace) g_pace_dur = std::max(g_pace_dur, ChainCardHold((int)link));
                    if (!(aflags & ACT_FLAG_NOT_ITS_OWN))
                    NoteOwnCutin({ code, (aflags & ACT_FLAG_ACTIVATE_EFFECT) ? signature_fx::Moment::Card : signature_fx::Moment::Effect,
                                   (uint8_t)(loc & 0x7F), eline });
                    // A Set spell/trap being activated flips face-up. The core may
                    // not send a separate MOVE for the flip, so flip it here so its
                    // art shows instead of the card back while it's on the chain.
                    // A face-down MONSTER activating an effect (e.g. via
                    // EFFECT_FLAG_SET_AVAILABLE) must STAY face-down — the core
                    // drives any genuine monster flip with its own POS_CHANGE — so
                    // only reveal spell/trap-zone cards here, never Monster-Zone ones.
                    if ((loc & 0x7F) == 0x08)
                        duel::EngineFlipFaceUp(con & 1, loc, (int)seq);
                    ELOG("[engine]     CHAINING: code=%u link=%u loc=%02X seq=%u con=%u aflags=%02X e%u\n",
                         code, link, loc, seq, con, aflags, eline);
                } else if (type == MSG_CHAIN_SOLVING) {
                    g_chain_solving = (int)pr.u8(); g_turned_up.clear(); g_forced_desc = -1;
                    NoteSolving(g_chain_solving);
                    g_ritual_picked = false;
                } else if (type == MSG_CHAIN_SOLVED) {
                    g_chain_solving = 0; g_ritual_picked = false;
                    // A chain link finished resolving. The link number is a single
                    // byte here (payload is 1 byte).
                    uint8_t link = pr.u8();
                    g_forced.erase(std::remove_if(g_forced.begin(), g_forced.end(), [&](const ChainLink& f) { return f.link == (int)link; }), g_forced.end());
                    g_turned_up.clear();
                    for (size_t k = 0; k < g_chain_links.size(); ++k)
                        if (g_chain_links[k].link == (int)link) {
                            g_chain_links.erase(g_chain_links.begin() + k);
                            break;
                        }
                    ELOG("[engine]     CHAIN_SOLVED: link=%u (remaining %zu)\n",
                         link, g_chain_links.size());
                } else if (type == MSG_CHAIN_END) {
                    // Whole chain finished — clear any stragglers.
                    g_chain_links.clear(); g_forced.clear(); g_turned_up.clear();
                    g_chain_solving = 0; g_ritual_picked = false; g_resolve_called = false;
                    // …and the targets that chain named. They used to outlive it:
                    // g_target_cards was only ever overwritten by the NEXT
                    // MSG_BECOME_TARGET, so a set from one chain sat there for
                    // turns. Harmless while its only reader was the one-shot blink
                    // (which snapshots on TargetAnimId), but ChainMode::Triggers
                    // asks "is the opponent targeting MY cards" at every window —
                    // and a leftover entry made it answer yes for the rest of the
                    // game, pausing on exactly the windows this mode exists to skip.
                    //
                    // Cleared WITHOUT bumping g_target_id, so no blink is armed for
                    // the empty set and the screen's existing snapshot is untouched.
                    g_target_cards.clear();
                    // The chain that answered the action is over; anything it was
                    // opened for has had its windows.
                    g_opp_act_for[0] = g_opp_act_for[1] = false;
                    ELOG("[engine]     CHAIN_END (cleared)\n");
                } else if (type == MSG_CHAIN_NEGATED || type == MSG_CHAIN_DISABLED) {
                    // An activation on the chain was negated/disabled (a one-shot
                    // event, NOT a lingering STATUS_DISABLED). Payload is a single
                    // 1-based chain index. Resolve it to the card's field zone so
                    // the UI can flash the negate stamp + shake + spark there.
                    uint8_t ct = pr.u8();
                    for (auto& cl : g_chain_links) {
                        if (cl.link != (int)ct) continue;
                        cl.negated = true;
                        if (cl.location == 0x04 || cl.location == 0x08) {   // M/ST zone
                            g_negate_pulses.push_back(
                                { cl.controller, cl.location, cl.sequence });
                            ELOG("[engine]     CHAIN_NEGATED link=%u -> con%u %02X[seq%u]\n",
                                 ct, cl.controller, cl.location, cl.sequence);
                        } else {
                            ELOG("[engine]     CHAIN_NEGATED link=%u (off-field loc=%02X)\n",
                                 ct, cl.location);
                        }
                        break;
                    }
                } else if (type == MSG_SELECT_CHAIN) {
                    // The core asks if the player wants to activate a card in
                    // response (start/extend a chain). Layout (modern OCGAPI):
                    //   player(1), spe_count(1), forced(1),
                    //   hint0(4), hint1(4), count(4),
                    //   count × [ code(4), con(1),loc(1),seq(4),pos(4), desc(8), flag(1) ]
                    // If count == 0 there's nothing to chain (a forced trigger
                    // window) — decline automatically. Otherwise we expose the
                    // options to the UI and STOP so the player can left-click a
                    // card to activate or right-click to pass.
                    g_chain_options.clear();
                    uint8_t  cplayer  = pr.u8();
                    uint8_t  spcount  = pr.u8(); (void)spcount;
                    uint8_t  forced   = pr.u8();
                    uint32_t hint0    = pr.u32(); (void)hint0;
                    uint32_t hint1    = pr.u32(); (void)hint1;
                    uint32_t ccount   = pr.u32();
                    // Each option is well over 8 bytes; never loop past the buffer.
                    if (ccount > (uint32_t)(pr.remaining() / 8)) ccount = (uint32_t)(pr.remaining() / 8);
                    for (uint32_t i = 0; i < ccount; ++i) {
                        ChainOption co;
                        co.code     = pr.u32();
                        co.controller = pr.u8();
                        co.location = pr.u8();
                        co.sequence = pr.u32();
                        uint32_t pos = pr.u32(); (void)pos;
                        uint64_t desc = pr.u64();
                        uint8_t  flag = pr.u8(); (void)flag;
                        // The (Kaidan-patched) core appends a per-option "optional"
                        // byte: 1 = optional response (quick/optional trigger/activate),
                        // 0 = must-resolve. Read in lockstep with the writer in
                        // playerop.cpp's SelectChain — both are rebuilt together.
                        uint8_t opt = pr.u8();
                        // Kaidan extension #2 (see playerop.cpp): the effect's
                        // shape. Guarded on remaining() rather than read blind, so
                        // a core built without the patch leaves it 0 and the
                        // Triggers mode simply never volunteers a window instead
                        // of reading the next option's code as a shape byte.
                        uint8_t shp = (pr.remaining() >= 1) ? pr.u8() : (uint8_t)0;
                        co.shape = shp;
                        co.index = (int)i;
                        // Full 64-bit desc — see the IdleAction parsing above for
                        // why truncating to 32 bits corrupts it.
                        co.desc  = desc;
                        co.optional = (opt != 0);
                        g_chain_options.push_back(co);
                        // Per-option trace, mirroring "ACTIVATE option:" above for
                        // MSG_SELECT_IDLECMD. Added for a specific bug report: a
                        // deck-triggered effect's chain-selection UI reportedly
                        // showed the wrong card/sequence. Without this, the log
                        // only ever said "12 option(s)" — enough to see THAT a
                        // window happened, nothing about what was actually in it,
                        // so a display bug and an engine-side bug looked identical
                        // from the log alone. code/loc/seq/con here is the ground
                        // truth the UI's pile-browser and matching code are
                        // supposed to reproduce exactly; a future log with the
                        // matching UI-side trace (see the pile browser's
                        // "Use Effect" confirm) can be diffed against this line.
                        ELOG("[engine]     CHAIN option[%u]: code=%u loc=%02X seq=%u con=%u "
                             "desc=%llu opt=%d shape=%02X\n",
                             i, co.code, co.location, co.sequence, co.controller,
                             (unsigned long long)co.desc, (int)co.optional, co.shape);
                    }
                    g_chain_forced = (forced != 0);

                    // ── Chain auto-response toggle (EdoPro-style) ───────────────
                    // The toggle governs OUR OWN windows: whether we're prompted or
                    // the engine passes for us. A FORCED window always prompts.
                    //   Chain OFF (Ignore) → auto-pass every optional window.
                    //   Chain ON  (OnAvail, default) → prompt when a card is up.
                    //   Always pause → prompt at every window.
                    // count==0 windows (nothing to activate) stay auto-resolved by
                    // whoever holds the core, to keep the LAN relay stable — the one
                    // exception is our OWN empty window in Always mode on the core
                    // side (host/solo), which pauses locally with no round-trip.
                    bool test_dummy = duel::Current().active_test && cplayer != 0;
                    bool is_mine    = PromptIsMine((unsigned)cplayer);
                    bool forced_win = (forced != 0);

                    bool prompt_mine = false;
                    if (is_mine) {
                        if (forced_win) prompt_mine = true;
                        // EffectiveChainMode(), not g_chain_mode: this is the one
                        // place the decision is made, so routing it through the
                        // override is all that hold-right-mouse-to-not-chain
                        // requires. Note it sits UNDER the forced_win branch above
                        // — mandatory windows still prompt no matter what is held.
                        else switch (EffectiveChainMode()) {
                            case ChainMode::Ignore: prompt_mine = false; break;
                            // Always means always, on BOTH roles now.
                            //
                            // This used to read `(ccount > 0) || (role != Guest)`,
                            // which is Always Pause for a host and plain Chain: ON
                            // for a guest — Aimer: "the Always Pause functionality
                            // for chains isnt working for the non-host but works
                            // perfectly for the host." An empty window is most of
                            // them, so the mode looked like it did nothing.
                            //
                            // It was not an oversight. The host resolves the
                            // guest's empty windows without a round trip, which is
                            // what keeps a relayed duel from paying one network
                            // latency per action — so a guest pausing on one was
                            // pausing on a window the host had already answered.
                            // The host now WAITS on those, but only for a seat that
                            // has announced this mode (SetPeerChainMode), so every
                            // other mode keeps the round trip it never needed.
                            case ChainMode::Always: prompt_mine = true; break;
                            case ChainMode::Triggers:
                                // Never pause on a window you could not answer:
                                // ccount == 0 means nothing of yours can activate,
                                // so there is nothing to decide. Everything below
                                // is a filter ON TOP of having an option.
                                prompt_mine = (ccount > 0) &&
                                              ChainWindowWorthStopping((unsigned)cplayer);
                                break;
                            default:                prompt_mine = (ccount > 0); break;
                        }
                    }
                    // This seat's window has now been judged, so the opponent's
                    // action must not arm the NEXT one as well.
                    //
                    // Gated on ccount > 0, and that gate is the whole point. The
                    // core emits an EMPTY (count==0) window for your own seat
                    // BETWEEN the opponent's Summon and the window that actually
                    // carries your options — QuickEffect emplaces SelectChain
                    // unconditionally, unlike the phase and trigger paths. Clearing
                    // on those ate the flag one message before the only code that
                    // reads it, which is why the mode still passed hand traps
                    // intermittently: it worked only when the first window after
                    // the action happened to be the one with the options.
                    if (ccount > 0) g_opp_act_for[(unsigned)cplayer & 1u] = false;

                    // Opponent's window. Arm the "Waiting for opponent..." banner so
                    // the guest can SEE the other seat's core is sitting here.
                    //   • ccount>0: a real choice on the other seat — host and guest
                    //     both arm and wait for the relayed answer (their own toggle,
                    //     Chain-OFF or Always-pause, decides how long).
                    //   • ccount==0: only the GUEST arms it (display-only). With
                    //     Always-pause the host stops on its OWN empty windows and the
                    //     guest otherwise showed nothing there. If the host instead
                    //     auto-passes, the next relayed message clears this flag in the
                    //     SAME Process pass (before the frame renders), so there's no
                    //     flicker in normal play. Host/solo still auto-resolves its
                    //     opponent's empty windows via the else branch (never arms).
                    //   • ccount==0 on a seat that announced Always Pause: the
                    //     host stops and waits for their answer like any other
                    //     window. Without this the host resolved it for them and
                    //     moved on, and their pause was a pause over a duel that
                    //     had already carried on without them.
                    // The seat's ACTIVE duelist, because that is the only client
                    // that can answer this window — honouring anyone else's
                    // setting means holding it open for someone who is not going
                    // to reply. The benched partner's Always Pause is ignored on
                    // purpose: Aimer, "the other two who arent currently playing and
                    // idling with each other cannot pause the game." In 1v1 the
                    // index is always 0 and this is exactly what it was.
                    const unsigned cseat = (unsigned)cplayer & 1u;
                    const int      cdue  = g_is_tag ? g_tag_active[cseat] : 0;
                    const bool peer_wants_stop =
                        (g_net_role == NetRole::Host) &&
                        (g_peer_chain_mode[cseat][cdue] == (int)ChainMode::Always);
                    if (!is_mine && !test_dummy &&
                        (ccount > 0 || g_net_role == NetRole::Guest || peer_wants_stop)) {
                        g_awaiting_chain = true;
                        g_chain_seat = (int)cplayer;
                        // Snapshot the REMOTE window too. If the relayed answer the
                        // host feeds here is rejected, nothing else re-arms it: the
                        // entry guard already cleared every awaiting flag to feed it,
                        // a RETRY-only buffer never re-sets g_remote_prompt, and both
                        // inbox feed sites require CoreAwaitingAnswer(). Without this
                        // the host spins on the stale response forever and the guest's
                        // corrected answer is never consumed. The snapshot carries
                        // g_chain_seat, so restoring re-arms it as a REMOTE window
                        // (LocalPromptPending stays false) and the host waits properly.
                        SnapshotChainForRetry();
                    } else if (is_mine && prompt_mine) {
                        // Ours to answer: glow + click to activate, right-click to
                        // pass. Stop the loop here (AWAITING).
                        g_awaiting_chain = true;
                        g_chain_seat = (int)cplayer;
                        SnapshotChainForRetry();   // so a MSG_RETRY can re-open this
                        ELOG("[engine]   SELECT_CHAIN: %u option(s) forced=%u mode=%s -> awaiting player\n",
                             ccount, forced, ChainModeName(EffectiveChainMode()));
                    } else {
                        // Auto-pass (-1), no prompt. Cases: the other seat's count==0
                        // window (host resolves; guest lets it), a test dummy, or OUR
                        // window the toggle skips (Chain OFF, or ON with nothing up).
                        // A guest passing its OWN count>0 window (Chain OFF) still
                        // relays -1 so the host can feed it; count==0 on either seat
                        // is resolved by whoever holds the core.
                        // Every window of our own seat that the host COULD be
                        // holding open: the ones with options in them, plus the
                        // empty ones while it believes we are on Always Pause.
                        //
                        // The host decides to wait from an announcement that can be
                        // a second out of date, so there is a gap in which it waits
                        // on a guest that has already switched modes. Answering
                        // through that gap is what makes the wait safe with no
                        // acknowledgement handshake — g_chain_relay_all is held up
                        // across it by the screen, which is the side that knows when
                        // the player changed their mind.
                        //
                        // This was briefly `is_mine` alone, which is also correct
                        // and much too broad: a surplus answer is harmless (the
                        // prompt tag makes the far end discard anything the core has
                        // passed) but it is not free, and in one real duel it meant
                        // 42 of 51 relayed responses existed only to be thrown away
                        // — and to be logged as dropped, which reads as a fault.
                        bool guest_relays = is_mine && (ccount > 0 || g_chain_relay_all);
                        // A FORCED window cannot be passed — the core rejects -1 and
                        // re-asks forever (see DeclineChain, which refuses for the
                        // same reason). Only the test-duel dummy seat can reach here
                        // with forced set, and auto-passing it hung the duel with no
                        // UI to recover from. Resolve the first mandatory effect
                        // instead: "forced" only means AT LEAST ONE option is
                        // mandatory, so index 0 may be an optional effect — but the
                        // core validates the answer purely as a range check
                        // (0 <= ret < count), so index 0 is always accepted and the
                        // window re-asks until the mandatory ones are consumed.
                        int32_t auto_resp = (forced_win && ccount > 0) ? 0 : -1;
                        if (g_net_role != NetRole::Guest) {   // host or solo: has the core
                            int32_t resp = auto_resp;
                            EngineSetResponse(&resp, sizeof(resp));
                            g_handled_response = true;
                            auto_handled_prompt = true;
                            // The guest's empty window, passed here for them: their
                            // own pass for it may still arrive (TakeRelayedResponse).
                            if (g_net_role == NetRole::Host && !is_mine && ccount == 0) {
                                g_host_passed_empty.push_back(g_prompt_serial);
                                if (g_host_passed_empty.size() > 64) g_host_passed_empty.pop_front();
                            }
                        } else if (guest_relays) {
                            int32_t resp = auto_resp;
                            EngineSetResponse(&resp, sizeof(resp));   // relay to host
                        }
                        g_awaiting_chain = false;
                        g_chain_seat = -1;
                        g_chain_options.clear();
                        ELOG("[engine]   SELECT_CHAIN: player=%u count=%u forced=%u mode=%s%s "
                             "-> auto (resp=%d)\n",
                             cplayer, ccount, forced, ChainModeName(EffectiveChainMode()),
                             g_chain_hold ? "(RMB held)" : "", (int)auto_resp);
                    }
                } else if (type == MSG_SELECT_EFFECTYN) {
                    // "Activate this effect?" (optional trigger / ignition). Was
                    // auto-declined; now we hand it to the player. Layout (EdoPro):
                    //   player(1), code(4), con(1),loc(1),seq(4),pos(4), desc(8)
                    uint8_t  eplayer = pr.u8();
                    uint32_t ecode   = pr.u32();
                    pr.u8(); pr.u8(); pr.u32(); pr.u32();   // loc info (unused)
                    uint64_t edesc   = pr.u64();
                    if (PromptIsLocal(eplayer)) {
                        g_awaiting_effyn = true;
                        g_effyn_code = ecode;
                        g_effyn_desc = edesc;
                        ELOG("[engine]   SELECT_EFFECTYN code=%u -> awaiting player\n", ecode);
                    } else if (PromptIsAuto(eplayer)) {
                        int32_t resp = 0;   // opponent: decline
                        EngineSetResponse( &resp, sizeof(resp));
                        g_handled_response = true;
                        auto_handled_prompt = true;
                    }
                } else if (type == MSG_SELECT_YESNO) {
                    // Generic yes/no (e.g. "destroy this?"). Hand to the player.
                    uint8_t  yplayer = pr.u8();
                    uint64_t ydesc   = pr.u64();
                    if (PromptIsLocal(yplayer)) {
                        g_awaiting_effyn = true;
                        g_effyn_code = 0;
                        g_effyn_desc = ydesc;
                        ELOG("[engine]   SELECT_YESNO -> awaiting player\n");
                    } else if (PromptIsAuto(yplayer)) {
                        int32_t resp = 0;
                        EngineSetResponse( &resp, sizeof(resp));
                        g_handled_response = true;
                        auto_handled_prompt = true;
                    }
                } else if (type == MSG_SELECT_OPTION) {
                    // A card with several effects to choose between. Layout:
                    //   player(1), count(1), count×desc(8)
                    uint8_t  oplayer = pr.u8();
                    uint8_t  ocount  = pr.u8();
                    g_option_descs.clear();
                    for (uint8_t k = 0; k < ocount; ++k) g_option_descs.push_back(pr.u64());
                    if (PromptIsLocal(oplayer) && ocount > 1) {
                        g_awaiting_option = true;
                        ELOG("[engine]   SELECT_OPTION count=%u -> awaiting player\n", ocount);
                    } else if (PromptIsMine(oplayer)) {
                        int32_t resp = 0;   // single option or opponent → first
                        EngineSetResponse( &resp, sizeof(resp));
                        g_handled_response = true;
                        auto_handled_prompt = true;
                    }
                } else if (type == MSG_ANNOUNCE_NUMBER) {
                    // Pick one of a list of numbers (e.g. declare a Level). Layout:
                    //   player(1), count(1), count×number(8). Response = index (i32).
                    uint8_t  aplayer = pr.u8();
                    uint8_t  acount  = pr.u8();
                    g_number_opts.clear();
                    for (uint8_t k = 0; k < acount; ++k) g_number_opts.push_back(pr.u64());
                    if (PromptIsLocal(aplayer) && acount > 0) {
                        g_awaiting_number = true;
                        g_last_prompt = Prompt::Number;
                        ELOG("[engine]   ANNOUNCE_NUMBER count=%u -> awaiting player\n", acount);
                    } else if (PromptIsMine(aplayer)) {
                        int32_t resp = 0;
                        EngineSetResponse( &resp, sizeof(resp));
                        g_handled_response = true;
                        auto_handled_prompt = true;
                    }
                } else if (type == MSG_ANNOUNCE_ATTRIB) {
                    // Pick `count` attributes from a bitmask. Layout:
                    //   player(1), count(1), available(4), and for a range the most
                    //   that may be picked(1). Response = u32 bitmask.
                    uint8_t  aplayer = pr.u8();
                    uint8_t  acount  = pr.u8();
                    uint32_t avail   = pr.u32();
                    const uint8_t amax = pr.done() ? acount : pr.u8();
                    if (PromptIsLocal(aplayer)) {
                        g_awaiting_attrib = true;
                        g_attrib_count = acount;
                        g_attrib_max = amax;
                        g_attrib_avail = avail;
                        g_last_prompt = Prompt::Attrib;
                        ELOG("[engine]   ANNOUNCE_ATTRIB count=%u-%u avail=0x%X\n", acount, amax, avail);
                    } else if (PromptIsAuto(aplayer)) {
                        uint32_t pick = 0; int got = 0;
                        for (int b = 0; b < 32 && got < acount; ++b)
                            if (avail & (1u << b)) { pick |= (1u << b); ++got; }
                        EngineSetResponse( &pick, sizeof(pick));
                        g_handled_response = true;
                        auto_handled_prompt = true;
                    }
                } else if (type == MSG_ANNOUNCE_RACE) {
                    // Pick `count` races from a bitmask. Layout:
                    //   player(1), count(1), available(8). Response = u64 bitmask.
                    uint8_t  aplayer = pr.u8();
                    uint8_t  acount  = pr.u8();
                    uint64_t avail   = pr.u64();
                    if (PromptIsLocal(aplayer)) {
                        g_awaiting_race = true;
                        g_race_count = acount;
                        g_race_avail = avail;
                        g_last_prompt = Prompt::Race;
                        ELOG("[engine]   ANNOUNCE_RACE count=%u\n", acount);
                    } else if (PromptIsAuto(aplayer)) {
                        uint64_t pick = 0; int got = 0;
                        for (int b = 0; b < 64 && got < acount; ++b)
                            if (avail & (1ull << b)) { pick |= (1ull << b); ++got; }
                        EngineSetResponse( &pick, sizeof(pick));
                        g_handled_response = true;
                        auto_handled_prompt = true;
                    }
                } else if (type == MSG_ANNOUNCE_CARD) {
                    // Declare a card by name. Layout: player(1), count(1), count×opcode(8).
                    // The opcodes say which names are allowed: Declarable() reads them for
                    // the list, and the core still has the last word (MSG_RETRY).
                    uint8_t  aplayer = pr.u8();
                    uint8_t  acount  = pr.u8();
                    g_declare_ops.clear();
                    for (uint8_t k = 0; k < acount; ++k) g_declare_ops.push_back(pr.u64());
                    if (PromptIsLocal(aplayer)) {
                        g_awaiting_declare = true;
                        g_declare_refused = false;
                        g_last_prompt = Prompt::Declare;
                        ELOG("[engine]   ANNOUNCE_CARD -> awaiting player declare\n");
                    } else if (PromptIsAuto(aplayer)) {
                        int32_t resp = 0;   // dummy opponent rarely declares
                        EngineSetResponse( &resp, sizeof(resp));
                        g_handled_response = true;
                        auto_handled_prompt = true;
                    }
                } else if (type == MSG_TOSS_COIN || type == MSG_TOSS_DICE) {
                    // Display-only result; the core continues. Layout:
                    //   player(1), count(1), count×u8 (coin 0/1, dice 1-6).
                    uint8_t  tplayer = pr.u8();
                    uint8_t  tcount  = pr.u8();
                    g_toss_is_dice = (type == MSG_TOSS_DICE);
                    g_toss_player  = tplayer;
                    g_toss_values.clear();
                    for (uint8_t k = 0; k < tcount; ++k) g_toss_values.push_back((int)pr.u8());
                    ++g_toss_gen;
                    ELOG("[engine]   TOSS_%s player=%u count=%u\n",
                         g_toss_is_dice ? "DICE" : "COIN", tplayer, tcount);
                } else if (type == MSG_RETRY) {
                    // The core rejected our last response — re-open the same prompt.
                    switch (g_last_prompt) {
                        case Prompt::Number:  g_awaiting_number  = true; break;
                        case Prompt::Attrib:  g_awaiting_attrib  = true; break;
                        case Prompt::Race:    g_awaiting_race    = true; break;
                        case Prompt::Declare: g_awaiting_declare = g_declare_refused = true; break;
                        case Prompt::Sort:    g_awaiting_sort    = true; break;
                        case Prompt::CardSel: RestoreCardSelFromRetry();  break;
                        default: break;
                    }
                    // g_last_prompt only tracks the "small" prompts (number,
                    // attribute, declare, card-select…). The COMMAND windows —
                    // idle, battle and chain — were never represented in it, so a
                    // rejected idle answer restored nothing at all: the board was
                    // left with no awaiting flag and an empty action list, which is
                    // a hard lock, because the only thing that can clear a RETRY is
                    // a valid answer and there was no longer any way to give one.
                    // Re-open the window the core is actually sitting on, under
                    // THREE conditions, all of which matter:
                    //   • g_last_prompt named nothing — if it DID name a small
                    //     prompt, that one is the window being answered and
                    //     re-opening a command window on top of it would leave two
                    //     live prompts fighting over the same response slot;
                    //   • g_last_select_type says which window the core last
                    //     announced;
                    //   • g_retry_valid_type says our snapshot is still the one
                    //     being answered (no message has intervened since). Without
                    //     it, a rejected answer on the OTHER seat would re-open our
                    //     own long-finished idle menu, which on a LAN host makes
                    //     LocalPromptPending() true forever and eats the peer's
                    //     corrected answer on every pass — worse than the freeze.
                    if (g_last_prompt == Prompt::None &&
                        g_retry_valid_type == g_last_select_type) {
                        if (g_last_select_type == MSG_SELECT_IDLECMD)        RestoreIdleFromRetry();
                        else if (g_last_select_type == MSG_SELECT_BATTLECMD) RestoreBattleFromRetry();
                        else if (g_last_select_type == MSG_SELECT_CHAIN)     RestoreChainFromRetry();
                    }
                    ELOG("[engine]   RETRY -> re-await prompt=%d select=%d (idle=%d battle=%d chain=%d)\n",
                         (int)g_last_prompt, (int)g_last_select_type,
                         g_awaiting_idle ? 1 : 0, g_awaiting_battle ? 1 : 0,
                         g_awaiting_chain ? 1 : 0);
                    // LAN HOST recovery. A RETRY means the core REJECTED the last
                    // response we fed it. On the host that response was either
                    // local (already gated by the UI) or pulled from the relayed
                    // queue; a rejection means a queued relayed response is
                    // misaligned with the core's current prompt — classically a
                    // guest chain "pass" (-1) landing on an idle/battle command,
                    // which the core rejects because its command field reads as
                    // 0xFFFF (> 8). Left alone, the per-frame Process() pump keeps
                    // feeding that same stale queue and RETRYs forever, so both
                    // clients freeze on "waiting for opponent". Dropping the queue
                    // is safe under our lockstep relay (the guest can only have
                    // answered prompts at or before the current one), and lets the
                    // right answer arrive fresh: locally if this prompt is ours, or
                    // via a re-sent relay for the guest's.
                    if (g_net_role == NetRole::Host && !g_net_response_inbox.empty()) {
                        ELOG("[net] RETRY: dropped %zu stale relayed response(s)\n",
                             g_net_response_inbox.size());
                        g_net_response_inbox.clear();
                    }
                } else if (type == MSG_SORT_CARD || type == MSG_SORT_CHAIN) {
                    // Set the order of a group of cards (e.g. cards returned to the
                    // top/bottom of the deck). Layout:
                    //   player(1), count(4), count×[code(4),con(1),loc(4),seq(4)]
                    // SORT_CHAIN (simultaneous trigger ordering) is rarer; we present
                    // the same window for it. Response: one byte per card = its rank.
                    uint8_t  splayer = pr.u8();
                    uint32_t scount  = pr.u32();
                    g_sort_cards.clear();
                    g_sort_chain = type == MSG_SORT_CHAIN;
                    uint32_t maxfit = (uint32_t)(pr.remaining() / 13);   // 4+1+4+4
                    if (scount > maxfit) scount = maxfit;
                    for (uint32_t k = 0; k < scount; ++k) {
                        SortCardEntry e;
                        e.code       = pr.u32();
                        e.controller = pr.u8();
                        e.location   = pr.u32();
                        e.sequence   = pr.u32();
                        g_sort_cards.push_back(e);
                    }
                    if (PromptIsLocal(splayer) && scount > 0) {
                        g_awaiting_sort = true;
                        g_last_prompt = Prompt::Sort;
                        ELOG("[engine]   SORT_CARD count=%u -> awaiting player\n", scount);
                    } else if (PromptIsMine(splayer)) {
                        // Opponent or nothing to order: keep the current order (-1).
                        int8_t resp = -1;
                        EngineSetResponse( &resp, sizeof(resp));
                        g_handled_response = true;
                        auto_handled_prompt = true;
                        g_sort_cards.clear();
                    }
                } else if (type == MSG_SELECT_CARD) {
                    // The core asks the player to pick card(s). The most common
                    // case here is the forced End-Phase discard when over the
                    // hand-size limit (reason RULE). Layout (EdoPro):
                    //   player(1), cancelable(1), min(4), max(4),
                    //   count(4), then count×[code(4),con(1),loc(1),seq(4),pos(4)]
                    // DIAGNOSTIC raw dump so we can confirm the exact format.
                    {
                        const uint8_t* dbg = msg_start + 1;
                        uint32_t dbglen = (mlen > 0) ? mlen - 1 : 0;
                        char hex[640]; int hp = 0;
                        for (uint32_t b = 0; b < dbglen && hp < 600; ++b)
                            hp += std::snprintf(hex+hp, sizeof(hex)-hp, "%02X ", dbg[b]);
                        ELOG("[engine]   SELECT_CARD raw (%u bytes): %s\n", dbglen, hex);
                    }
                    g_card_choices.clear();
                    g_card_selected.clear();
                    g_cardsel_mode = SELMODE_NORMAL;   // plain pick (not weighted)
                    // Reset the incremental-select flag too: only the SELECT_UNSELECT
                    // parser sets it, and it was never cleared here — so it could leak
                    // in from an earlier prompt.
                    g_cardsel_unselect = false;
                    uint8_t  cs_player  = pr.u8();
                    // The core sets this for a cancellable prompt (a QPROC summon
                    // window, say) — it was previously parsed and DISCARDED, so
                    // g_cardsel_cancelable stayed false for plain SELECT_CARD and the
                    // prompt could be neither right-click declined nor shown a
                    // Decline button. Only the SELECT_UNSELECT parser ever set it.
                    uint8_t  cancelable = pr.u8();
                    g_cardsel_cancelable = (cancelable != 0);
                    g_cardsel_finishable = false;
                    uint32_t cmin = pr.u32();
                    uint32_t cmax = pr.u32();
                    uint32_t avail = pr.u32();
                    // Each entry is code(4)+con(1)+loc(1)+seq(4)+pos(4) = 14 bytes.
                    uint32_t maxfit = (uint32_t)(pr.remaining() / 14);
                    if (avail > maxfit) { avail = maxfit; }
                    for (uint32_t i = 0; i < avail; ++i) {
                        CardChoice cc;
                        cc.code       = pr.u32();
                        cc.controller = pr.u8();
                        cc.location   = pr.u8();
                        cc.sequence   = pr.u32();
                        uint32_t pos  = pr.u32(); (void)pos;
                        cc.index = (int)i;
                        g_card_choices.push_back(cc);
                    }
                    g_cardsel_min = (int)cmin;
                    g_cardsel_max = (int)cmax;
                    ELOG("[engine]   SELECT_CARD player=%u min=%u max=%u avail=%u\n",
                         cs_player, cmin, cmax, avail);

                    // A prompt with exactly ONE possible answer is not a choice,
                    // and presenting it as one is worse than not showing it at all:
                    // the selection browser opened, flashed its single candidate
                    // green, and closed itself again a couple of frames later when
                    // the response went through. That flash is the "second window
                    // that opens and instantly closes" — most often an equip spell
                    // resolving with only one legal target on the board
                    // (SELECT_CARD min=1 max=1 avail=1 in the log).
                    //
                    // The answer is unique exactly when the player must take `min`,
                    // `min` equals `max`, and there are precisely that many
                    // candidates: every valid response is then the same set, so
                    // there is nothing to decide. Anything else — a range, or more
                    // candidates than picks — is a real choice and still prompts.
                    //
                    // A cancelable prompt is deliberately excluded: there, declining
                    // is a genuine second answer, so the window has to be shown even
                    // with one candidate.
                    const bool forced_pick = !g_cardsel_cancelable &&
                                             cmin == cmax && avail == cmax && avail > 0;

                    // If it's the opponent (player 1, the dummy), there's nothing
                    // to choose, or the pick is forced, auto-answer so play flows.
                    if (!PromptIsMine(cs_player)) {
                        // Remote seat's prompt in a real duel — its own client
                        // answers and the relay carries it back; we stay silent.
                        g_awaiting_cardsel = false;
                        g_card_choices.clear();
                    } else if (PromptIsAuto(cs_player) || avail == 0 || forced_pick) {
                        uint32_t pick = cmin < 1 ? 1 : cmin;
                        if (pick > avail) pick = avail;
                        // Same format as SendCardSelection: int32 type=0, uint32
                        // count, uint32 indices.
                        uint8_t buf[512]; int bp = 0;
                        auto put32 = [&](uint32_t v){
                            if (bp+4 <= (int)sizeof(buf)) { std::memcpy(buf+bp,&v,4); bp+=4; }
                        };
                        put32(0);          // type = 0
                        put32(pick);       // count
                        for (uint32_t i = 0; i < pick; ++i) put32(i);
                        EngineSetResponse( buf, bp);
                        ELOG("[engine]   SELECT_CARD -> auto-pick %u (player %u)%s\n",
                             pick, cs_player,
                             forced_pick ? " [forced: min==max==avail, no choice to make]" : "");
                        g_handled_response = true;
                        auto_handled_prompt = true;
                        g_awaiting_cardsel = false;
                        g_card_choices.clear();
                    } else {
                        // Hand control to the player: they click cards to select
                        // (up to `max`); once `min` is met the picks are sent.
                        g_awaiting_cardsel = true;
                        g_cardsel_serial++;   // new prompt → UI re-syncs its browser
                        SnapshotCardSelForRetry();
                        g_last_prompt = Prompt::CardSel;
                    }
                } else if (type == 26 /* MSG_SELECT_UNSELECT_CARD */) {
                    // Incremental selection (Xyz materials, etc.). Layout:
                    //   player(1), finishable(1), cancelable(1), min(4), max(4),
                    //   sel_count(4), sel_count×[code(4),con,loc,seq(4),pos(4)]=14,
                    //   unsel_count(4), unsel_count×[...]=14
                    // The core re-prompts after each pick; the response is a single
                    // card: int32(1), int32(index). Send int32(-1) to finish.
                    {
                        const uint8_t* dbg = msg_start + 1;
                        uint32_t dbglen = (mlen > 0) ? mlen - 1 : 0;
                        char hex[640]; int hp = 0;
                        for (uint32_t b = 0; b < dbglen && hp < 600; ++b)
                            hp += std::snprintf(hex+hp, sizeof(hex)-hp, "%02X ", dbg[b]);
                        ELOG("[engine]   SELECT_UNSELECT raw (%u bytes): %s\n", dbglen, hex);
                    }
                    g_card_choices.clear();
                    g_card_selected.clear();
                    g_cardsel_mode = SELMODE_NORMAL;   // plain incremental pick
                    uint8_t  us_player    = pr.u8();
                    uint8_t  finishable   = pr.u8();
                    uint8_t  cancelable   = pr.u8();
                    uint32_t umin = pr.u32();
                    uint32_t umax = pr.u32();
                    uint32_t sel_count = pr.u32();
                    {
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 14);
                        if (sel_count > maxfit) sel_count = maxfit;
                    }
                    for (uint32_t i = 0; i < sel_count; ++i) {
                        CardChoice cc;
                        cc.code       = pr.u32();
                        cc.controller = pr.u8();
                        cc.location   = pr.u8();
                        cc.sequence   = pr.u32();
                        uint32_t pos  = pr.u32(); (void)pos;
                        cc.index = (int)i;        // selectable → response index i (adds)
                        cc.selected = false;
                        g_card_choices.push_back(cc);
                    }
                    // The already-SELECTED list: these cards can be clicked to REMOVE
                    // them (undo a misclick). Their response index continues past the
                    // selectable count (the core reads one combined index, where
                    // [0..sel) selects and [sel..) unselects).
                    uint32_t unsel_count = pr.remaining() >= 4 ? pr.u32() : 0;
                    {
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 14);
                        if (unsel_count > maxfit) unsel_count = maxfit;
                    }
                    for (uint32_t j = 0; j < unsel_count; ++j) {
                        CardChoice cc;
                        cc.code       = pr.u32();
                        cc.controller = pr.u8();
                        cc.location   = pr.u8();
                        cc.sequence   = pr.u32();
                        uint32_t pos  = pr.u32(); (void)pos;
                        cc.index = (int)(sel_count + j);   // unselect → removes
                        cc.selected = true;
                        g_card_choices.push_back(cc);
                    }
                    g_cardsel_min = (int)umin;
                    g_cardsel_max = 1;            // we send one pick per prompt
                    g_cardsel_wanted = (int)umax;
                    g_cardsel_unselect = true;
                    g_cardsel_finishable = (finishable != 0);
                    g_cardsel_cancelable = (cancelable != 0);
                    ELOG("[engine]   SELECT_UNSELECT player=%u min=%u sel=%u unsel=%u fin=%u canc=%u\n",
                         us_player, umin, sel_count, unsel_count, finishable, cancelable);
                    if (!PromptIsMine(us_player)) {
                        // Remote seat — its own client answers; we wait.
                        g_awaiting_cardsel = false;
                        g_cardsel_unselect = false;
                        g_card_choices.clear();
                    } else if (PromptIsAuto(us_player) ||
                        (sel_count == 0 && unsel_count == 0)) {
                        // Opponent or nothing to pick: pick first if required, else finish.
                        int32_t buf[2];
                        if (sel_count > 0 && umin > 0) { buf[0] = 1; buf[1] = 0;
                            EngineSetResponse( buf, sizeof(buf)); }
                        else { int32_t fin = -1; EngineSetResponse( &fin, sizeof(fin)); }
                        g_handled_response = true;
                        auto_handled_prompt = true;
                        g_awaiting_cardsel = false;
                        g_cardsel_unselect = false;
                        g_card_choices.clear();
                    } else {
                        g_awaiting_cardsel = true;
                        g_cardsel_serial++;   // new prompt → UI re-syncs its browser
                    }
                } else if (type == MSG_SELECT_TRIBUTE) {
                    // Pick monsters to release for a Tribute Summon. Layout (core
                    // SelectTributeP, playerop.cpp:665):
                    //   player(1), cancelable(1), min(4), max(4),
                    //   count(4), then count×[code(4),con(1),loc(1),seq(4),weight(1)]
                    // where `weight` (release_param) is how many tributes that card is
                    // worth. NOTE entries are 11 bytes (a 1-byte weight), NOT the
                    // 14-byte SELECT_CARD entry. min/max are TRIBUTE-VALUE bounds: the
                    // core accepts the set when the summed weight ≥ min and the card
                    // COUNT ≤ max. The response is identical to SELECT_CARD
                    // (parse_response_cards): int32(0), count, uint32 indices.
                    g_card_choices.clear();
                    g_card_selected.clear();
                    g_cardsel_mode = SELMODE_TRIBUTE;
                    uint8_t  ts_player  = pr.u8();
                    uint8_t  cancelable = pr.u8(); (void)cancelable;
                    uint32_t tmin = pr.u32();
                    uint32_t tmax = pr.u32();
                    uint32_t avail = pr.u32();
                    uint32_t maxfit = (uint32_t)(pr.remaining() / 11);   // 11-byte rows
                    if (avail > maxfit) avail = maxfit;
                    for (uint32_t i = 0; i < avail; ++i) {
                        CardChoice cc;
                        cc.code       = pr.u32();
                        cc.controller = pr.u8();
                        cc.location   = pr.u8();
                        cc.sequence   = pr.u32();
                        cc.weight     = (int)pr.u8();   // release_param (tribute value)
                        cc.index      = (int)i;
                        g_card_choices.push_back(cc);
                    }
                    g_cardsel_min = (int)tmin;   // required tribute VALUE (weight sum)
                    g_cardsel_max = (int)tmax;   // card-count cap
                    ELOG("[engine]   SELECT_TRIBUTE player=%u min=%u max=%u avail=%u\n",
                         ts_player, tmin, tmax, avail);
                    if (!PromptIsMine(ts_player)) {
                        // Remote seat — its own client answers; we wait.
                        g_awaiting_cardsel = false;
                        g_card_choices.clear();
                        g_cardsel_mode = SELMODE_NORMAL;
                    } else if (PromptIsAuto(ts_player) || avail == 0) {
                        // Opponent (dummy) or nothing to release → auto-pick greedily
                        // until the summed tribute weight covers `min` (capped at max
                        // cards), then send the same index-list response as SELECT_CARD.
                        uint8_t buf[512]; int bp = 0;
                        auto put32 = [&](uint32_t v){
                            if (bp+4 <= (int)sizeof(buf)) { std::memcpy(buf+bp,&v,4); bp+=4; }
                        };
                        std::vector<uint32_t> pick;
                        int wsum = 0;
                        for (uint32_t i = 0; i < avail && wsum < (int)tmin
                                             && pick.size() < tmax; ++i) {
                            pick.push_back(i);
                            int w = g_card_choices[i].weight;
                            wsum += (w > 0 ? w : 1);
                        }
                        put32(0);
                        put32((uint32_t)pick.size());
                        for (uint32_t idx : pick) put32(idx);
                        EngineSetResponse( buf, bp);
                        ELOG("[engine]   SELECT_TRIBUTE -> auto-pick %zu (wsum=%d, player %u)\n",
                             pick.size(), wsum, ts_player);
                        g_handled_response = true;
                        auto_handled_prompt = true;
                        g_awaiting_cardsel = false;
                        g_card_choices.clear();
                        g_cardsel_mode = SELMODE_NORMAL;
                    } else {
                        g_awaiting_cardsel = true;
                        g_cardsel_serial++;
                        SnapshotCardSelForRetry();
                        g_last_prompt = Prompt::CardSel;
                    }
                } else if (type == MSG_SELECT_SUM) {
                    // Pick cards whose values (plus forced "must" cards) add up to a
                    // target — e.g. tribute/Synchro-style level sums. Layout (core
                    // SelectSum, playerop.cpp:796):
                    //   player(1), mode(1) [0 = bounded, 1 = "at least"],
                    //   acc(4) target, min(4) count, max(4) count,
                    //   must_count(4),  must×[code(4),loc_info(10),sum_param(4)]=18,
                    //   select_count(4), select×[code(4),loc_info(10),sum_param(4)]=18
                    // The response (parse_response_cards) lists indices into the
                    // SELECTABLE set only; the must cards are always included by the
                    // core. The player picks freely and right-clicks to confirm — the
                    // core validates the total and re-prompts (MSG_RETRY) if it's off.
                    g_card_choices.clear();
                    g_card_selected.clear();
                    g_sum_must.clear();
                    g_cardsel_mode = SELMODE_SUM;
                    uint8_t  ss_player = pr.u8();
                    g_sum_mode = pr.u8();
                    g_sum_acc  = pr.u32();
                    uint32_t smin = pr.u32();
                    uint32_t smax = pr.u32();
                    uint32_t must_count = pr.u32();
                    auto read_row = [&](bool selectable, uint32_t i) {
                        CardChoice cc;
                        cc.code       = pr.u32();
                        cc.controller = pr.u8();
                        cc.location   = pr.u8();
                        cc.sequence   = pr.u32();
                        uint32_t pos  = pr.u32(); (void)pos;
                        uint32_t sp   = pr.u32();
                        cc.weight     = (int)(sp & 0xffff);   // display value (o1)
                        cc.weight2    = (int)(sp >> 16);      // second value (o2), 0 if none
                        cc.index      = selectable ? (int)i : -1;
                        return cc;
                    };
                    {
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 18);
                        if (must_count > maxfit) must_count = maxfit;
                    }
                    for (uint32_t i = 0; i < must_count; ++i)
                        g_sum_must.push_back(read_row(false, i));
                    uint32_t sel_count = pr.remaining() >= 4 ? pr.u32() : 0;
                    {
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 18);
                        if (sel_count > maxfit) sel_count = maxfit;
                    }
                    for (uint32_t i = 0; i < sel_count; ++i)
                        g_card_choices.push_back(read_row(true, i));
                    g_cardsel_min = (int)smin;
                    g_cardsel_max = (sel_count > 0) ? (int)sel_count : (int)smax;
                    ELOG("[engine]   SELECT_SUM player=%u mode=%u acc=%u must=%u sel=%u\n",
                         ss_player, g_sum_mode, g_sum_acc, must_count, sel_count);
                    if (!PromptIsMine(ss_player)) {
                        // Remote seat — its own client answers; we wait.
                        g_awaiting_cardsel = false;
                        g_card_choices.clear();
                        g_cardsel_mode = SELMODE_NORMAL;
                    } else if (PromptIsAuto(ss_player) || sel_count == 0) {
                        // Opponent (dummy), or the must-cards already cover it → send
                        // an empty selectable set and let the core resolve/validate.
                        uint8_t buf[16]; int bp = 0;
                        auto put32 = [&](uint32_t v){
                            if (bp+4 <= (int)sizeof(buf)) { std::memcpy(buf+bp,&v,4); bp+=4; }
                        };
                        put32(0); put32(0);
                        EngineSetResponse( buf, bp);
                        ELOG("[engine]   SELECT_SUM -> auto empty pick (player %u)\n", ss_player);
                        g_handled_response = true;
                        auto_handled_prompt = true;
                        g_awaiting_cardsel = false;
                        g_card_choices.clear();
                        g_cardsel_mode = SELMODE_NORMAL;
                    } else {
                        g_awaiting_cardsel = true;
                        g_cardsel_serial++;
                        SnapshotCardSelForRetry();
                        g_last_prompt = Prompt::CardSel;
                    }
                } else if (type == MSG_SELECT_COUNTER) {
                    // Remove a set number of counters, distributed across cards.
                    // Layout (core playerop.cpp:741):
                    //   player(1), countertype(2), count(2), select_count(4),
                    //   then select×[code(4),con(1),loc(1),seq(1),on_card(2)] = 9 bytes
                    // NOTE seq is a SINGLE byte here (not 4), and on_card is how many
                    // of this counter the card holds. The response is a raw int16 per
                    // card (in order) = counters to pull off it; the sum must equal
                    // `count`, each ≤ the card's total.
                    g_card_choices.clear();
                    g_card_selected.clear();
                    g_counter_marks.clear();
                    g_cardsel_mode = SELMODE_COUNTER;
                    uint8_t  sc_player = pr.u8();
                    g_counter_type = pr.u16();
                    g_counter_goal = (int)pr.u16();
                    uint32_t cnt = pr.u32();
                    {
                        uint32_t maxfit = (uint32_t)(pr.remaining() / 9);   // 9-byte rows
                        if (cnt > maxfit) cnt = maxfit;
                    }
                    int total_avail = 0;
                    for (uint32_t i = 0; i < cnt; ++i) {
                        CardChoice cc;
                        cc.code       = pr.u32();
                        cc.controller = pr.u8();
                        cc.location   = pr.u8();
                        cc.sequence   = (uint32_t)pr.u8();   // 1-byte seq in this message
                        cc.weight     = (int)pr.u16();       // counters currently on card
                        cc.index      = (int)i;
                        total_avail  += cc.weight;
                        g_card_choices.push_back(cc);
                    }
                    g_counter_marks.assign(g_card_choices.size(), 0);
                    g_cardsel_min = g_counter_goal;
                    g_cardsel_max = (int)cnt;
                    ELOG("[engine]   SELECT_COUNTER player=%u type=%u goal=%d cards=%u avail=%d\n",
                         sc_player, g_counter_type, g_counter_goal, cnt, total_avail);
                    // Forced (only exactly enough counters exist) or the opponent →
                    // remove greedily from the front until the goal is met and send
                    // the response inline (no re-entrant Process(); the outer loop
                    // continues, exactly like the SELECT_CARD auto-pick path).
                    if (!PromptIsMine(sc_player)) {
                        // Remote seat — its own client answers; we wait.
                        g_awaiting_cardsel = false;
                        g_card_choices.clear();
                        g_counter_marks.clear();
                        g_cardsel_mode = SELMODE_NORMAL;
                    } else if (PromptIsAuto(sc_player) || total_avail <= g_counter_goal || cnt == 0) {
                        int need = g_counter_goal;
                        std::vector<int16_t> resp(g_card_choices.size(), 0);
                        for (size_t i = 0; i < g_card_choices.size() && need > 0; ++i) {
                            int take = g_card_choices[i].weight;
                            if (take > need) take = need;
                            resp[i] = (int16_t)take;
                            need -= take;
                        }
                        EngineSetResponse( resp.data(),
                                            (int)(resp.size() * sizeof(int16_t)));
                        ELOG("[engine]   SELECT_COUNTER -> auto-remove (goal=%d, player %u)\n",
                             g_counter_goal, sc_player);
                        g_handled_response = true;
                        auto_handled_prompt = true;
                        g_awaiting_cardsel = false;
                        g_card_choices.clear();
                        g_counter_marks.clear();
                        g_cardsel_mode = SELMODE_NORMAL;
                    } else {
                        g_awaiting_cardsel = true;
                        g_cardsel_serial++;
                        SnapshotCardSelForRetry();
                        g_last_prompt = Prompt::CardSel;
                    }
                } else if (type == MSG_PAY_LPCOST) {
                    // A card's activation COST paid in life points. Layout:
                    //   player(1), cost(4). The core subtracts the cost itself and
                    // does NOT follow with an LPUPDATE, so we mirror it here (clamped
                    // at 0) and play the damage cue like EdoPro.
                    uint8_t  player = pr.u8();
                    uint32_t cost   = pr.u32();
                    int nl = g_life[player & 1] - (int)cost;
                    if (nl < 0) nl = 0;
                    g_life[player & 1] = nl;
                    duel::EngineSetLife(player & 1, nl);
                    // Life paid as a COST is effect damage for cue purposes —
                    // the user's own framing, and the right one: nothing hit you.
                    sfx::PlayLpCue(sfx::LpCue::EffectDamage);
                    NoteLpChange(player, LpChange::EffectDamage);
                    ELOG("[engine]     PAY_LPCOST: player %u -%u -> %d\n", player, cost, nl);
                } else if (type == MSG_CARD_SELECTED || type == MSG_RANDOM_SELECTED) {
                    // Cards the effect (or a random pick) just chose. Layouts differ:
                    //   CARD_SELECTED  : count(4), count×loc_info
                    //   RANDOM_SELECTED: player(1), count(4), count×loc_info
                    // (loc_info = con(1),loc(1),seq(4),pos(4)). Purely informational —
                    // we flash them using the same pulse channel as BECOME_TARGET.
                    if (type == MSG_RANDOM_SELECTED) pr.u8();   // leading player byte
                    uint32_t cnt = pr.u32();
                    uint32_t maxfit = (uint32_t)(pr.remaining() / 10);
                    if (cnt > maxfit) cnt = maxfit;
                    // Effects that highlight several cards do so with a RUN of these
                    // messages, one per card/group (the pendulum procedure hints each
                    // scale separately, so a Pendulum Summon sends CARD_SELECTED for
                    // the left scale then the right). Only clear when this run STARTS
                    // — i.e. the previous message wasn't itself a selection — so every
                    // hinted card in the run flashes, not just the last one.
                    bool run_continues = (prev_msg_type == MSG_CARD_SELECTED ||
                                          prev_msg_type == MSG_RANDOM_SELECTED);
                    if (!run_continues) g_target_cards.clear();
                    for (uint32_t i = 0; i < cnt; ++i) {
                        uint8_t  tcon = pr.u8();
                        uint8_t  tloc = pr.u8();
                        uint32_t tseq = pr.u32();
                        (void)pr.u32();   // position
                        // Only field cards can be flashed on the board.
                        if (tloc == LOCATION_MZONE || tloc == LOCATION_SZONE)
                            g_target_cards.push_back({ (uint8_t)(tcon & 1), tloc, tseq });
                    }
                    if (!g_target_cards.empty()) g_target_id++;
                    ELOG("[engine]     %s: %u card(s)\n",
                         type == MSG_RANDOM_SELECTED ? "RANDOM_SELECTED" : "CARD_SELECTED", cnt);
                } else if (type == MSG_CARD_TARGET || type == MSG_CANCEL_TARGET ||
                           type == MSG_EQUIP || type == MSG_UNEQUIP) {
                    // A persistent link between two cards forms or breaks.
                    //   CARD_TARGET / CANCEL_TARGET — "card A continuously targets B"
                    //   EQUIP / UNEQUIP           — "card A is equipped to B"
                    // All four carry the SAME payload: two info_locations. Equips
                    // were previously parsed by nobody (only a sound played), so an
                    // Equip Spell or a Call of the Haunted had nothing on screen
                    // tying it to the monster it was holding.
                    //
                    // NOTE MSG_UNEQUIP is DEAD in this core — it's defined but never
                    // emitted (card::unequip() sends nothing). Kept for completeness
                    // in case a future core starts sending it; the real cleanup runs
                    // off MSG_MOVE. It names only the EQUIP card, so its second
                    // info_location may be absent — read defensively.
                    uint8_t  c1 = pr.u8(); uint8_t l1 = pr.u8();
                    uint32_t s1 = pr.u32(); (void)pr.u32();
                    uint8_t  c2 = 0, l2 = 0; uint32_t s2 = 0;
                    bool have_b = pr.remaining() >= 10;
                    if (have_b) { c2 = pr.u8(); l2 = pr.u8(); s2 = pr.u32(); (void)pr.u32(); }

                    bool is_equip = (type == MSG_EQUIP || type == MSG_UNEQUIP);
                    auto& list = is_equip ? g_equips : g_card_targets;
                    if (type == MSG_CARD_TARGET || type == MSG_EQUIP) {
                        if (have_b)
                            list.push_back({ (uint8_t)(c1&1), l1, s1,
                                             (uint8_t)(c2&1), l2, s2 });
                        if (have_b && is_equip) { g_new_equips.push_back(list.back()); HoldFor(g_holds.equip); }
                    } else if (type == MSG_UNEQUIP) {
                        // Drop every link whose EQUIP card is this one: a card can
                        // only be equipped to one thing, and the message names only
                        // the equip card, not the target.
                        //
                        // BOTH lists: this used to be handled by a separate branch
                        // further down that cleared g_card_targets, because some
                        // cards record their equip-like hold there rather than via
                        // MSG_EQUIP. That branch is now unreachable (this one matches
                        // first), so its work has to happen here or a stale arrow
                        // would linger after an equip fell off.
                        for (auto* L : { &g_equips, &g_card_targets }) {
                            for (size_t i = 0; i < L->size(); ) {
                                const TargetPair& t = (*L)[i];
                                if (t.c1==(c1&1) && t.l1==l1 && t.s1==s1) L->erase(L->begin()+i);
                                else ++i;
                            }
                        }
                    } else {
                        for (size_t i = 0; i < list.size(); ++i) {
                            const TargetPair& t = list[i];
                            if (t.c1==(c1&1)&&t.l1==l1&&t.s1==s1 &&
                                t.c2==(c2&1)&&t.l2==l2&&t.s2==s2) {
                                list.erase(list.begin()+i); break;
                            }
                        }
                    }
                    ELOG("[engine]     %s: %u:%02X[%u] -> %u:%02X[%u]\n",
                         type==MSG_CARD_TARGET?"CARD_TARGET":
                         type==MSG_CANCEL_TARGET?"CANCEL_TARGET":
                         type==MSG_EQUIP?"EQUIP":"UNEQUIP",
                         c1,l1,s1,c2,l2,s2);
                } else if (type == MSG_FIELD_DISABLED) {
                    // Bitmask of zones the core disabled. Layout: disabled(4).
                    g_field_disabled = pr.u32();
                    ELOG("[engine]     FIELD_DISABLED: mask=%08X\n", g_field_disabled);
                } else if (type == MSG_FLIPSUMMONED) {
                    // The Flip Summon resolved (it wasn't negated — a negated flip
                    // sends no FLIPSUMMONED). Turn the remembered card face-up. A flip
                    // summon always yields face-up ATTACK, so pos 0x1 clears the old
                    // face-down-defense orientation.
                    if (g_flip_pending) {
                        duel::EngineSetPosition(g_flip_con & 1, g_flip_loc,
                                                (int)g_flip_seq, 0x1 /*POS_FACEUP_ATTACK*/);
                        ELOG("[engine]     FLIPSUMMONED -> face-up con%u %02X[seq%u]\n",
                             g_flip_con, g_flip_loc, g_flip_seq);
                        g_flip_pending = false;
                        HoldFor(g_holds.flip);
                    } else {
                        ELOG("[engine]     FLIPSUMMONED (no pending target)\n");
                    }
                } else if (type == MSG_SWAP) {
                    // Two on-field cards exchange zones — this is what our
                    // SwapControlST (Field / S-T / Pendulum control swap) emits.
                    // Layout: code1(4), loc_info1(10), code2(4), loc_info2(10),
                    // loc_info = con(1) loc(1) seq(4) pos(4). BOTH infos are the
                    // cards' ORIGINAL spots, so card1 moves into card2's zone and
                    // vice-versa. The core sends ONLY this message for the swap, so
                    // the board change has to happen HERE (the old stub just played
                    // a "set" cue and left the cards where they were — hence the
                    // stray sound and no visual swap). We also record BOTH moves so
                    // each card animates flying from the other's old zone.
                    uint32_t code1 = pr.u32();
                    uint8_t  con1  = pr.u8();  uint8_t  loc1 = pr.u8();
                    uint32_t seq1  = pr.u32(); uint32_t pos1 = pr.u32();
                    uint32_t code2 = pr.u32();
                    uint8_t  con2  = pr.u8();  uint8_t  loc2 = pr.u8();
                    uint32_t seq2  = pr.u32(); uint32_t pos2 = pr.u32();
                    ELOG("[engine]     SWAP: %u con%u %02X[seq%u] <-> %u con%u %02X[seq%u]\n",
                         code1, con1, loc1, seq1, code2, con2, loc2, seq2);
                    {
                        MoveRecord m1; m1.code = code1; m1.from_pos = pos1;
                        m1.from_con = con1 & 1; m1.from_loc = loc1; m1.from_seq = seq1;
                        m1.to_con   = con2 & 1; m1.to_loc   = loc2; m1.to_seq   = seq2;
                        MoveRecord m2; m2.code = code2; m2.from_pos = pos2;
                        m2.from_con = con2 & 1; m2.from_loc = loc2; m2.from_seq = seq2;
                        m2.to_con   = con1 & 1; m2.to_loc   = loc1; m2.to_seq   = seq1;
                        if ((con1 ^ con2) & 1) HoldFor(g_holds.control);
                        g_recent_moves.push_back(m1);
                        g_recent_moves.push_back(m2);
                        while (g_recent_moves.size() > 64)
                            g_recent_moves.erase(g_recent_moves.begin());
                    }
                    // Remove BOTH before placing EITHER — card1's destination is
                    // card2's source and vice-versa, so one-at-a-time would clobber.
                    // Each card keeps its own position (pos1/pos2) into the new zone.
                    {
                        const TargetPair at[2] = { { (uint8_t)(con1 & 1), loc1, seq1, (uint8_t)(con2 & 1), loc2, seq2 },
                                                   { (uint8_t)(con2 & 1), loc2, seq2, (uint8_t)(con1 & 1), loc1, seq1 } };
                        MoveLinks(at, 2);
                    }
                    duel::EngineBeginMove();
                    const int foil1 = duel::EngineRemoveAt(con1 & 1, loc1, (int)seq1, code1);
                    const int foil2 = duel::EngineRemoveAt(con2 & 1, loc2, (int)seq2, code2);
                    duel::EnginePlaceCard(con2 & 1, code1, loc2, (int)seq2, (int)pos1, foil1);
                    duel::EnginePlaceCard(con1 & 1, code2, loc1, (int)seq1, (int)pos2, foil2);
                    // DIAGNOSTIC: dump the resulting field-zone slots so a guest-side
                    // log tells us whether the swap actually landed in b.field (the
                    // hover reads field.id, so if this shows the OLD codes the state
                    // update didn't take on this instance).
                    {
                        const auto& d = duel::Current();
                        ELOG("[engine]     SWAP applied: p0.field=%u(fu=%d) p1.field=%u(fu=%d) role=%d\n",
                             d.players[0].field.id, (int)d.players[0].field.face_up,
                             d.players[1].field.id, (int)d.players[1].field.face_up,
                             (int)g_net_role);
                    }
                } else if (type == MSG_MISSED_EFFECT) {
                    // An optional trigger "missed the timing". Layout: loc_info, code.
                    // No board change; log it for diagnostics.
                    (void)pr.u8(); (void)pr.u8(); (void)pr.u32(); (void)pr.u32();
                    uint32_t code = pr.u32();
                    ELOG("[engine]     MISSED_EFFECT: code=%u\n", code);
                } else if (type == MSG_REMOVE_CARDS) {
                    // Cards removed from play outside a normal MOVE (e.g. Xyz material
                    // that ceases to exist). Layout: count(4), count×loc_info. The
                    // board refresh reconciles the piles; we just consume the payload
                    // so it can't desync the reader.
                    uint32_t cnt = pr.u32();
                    uint32_t maxfit = (uint32_t)(pr.remaining() / 10);
                    if (cnt > maxfit) cnt = maxfit;
                    for (uint32_t i = 0; i < cnt; ++i) {
                        (void)pr.u8(); (void)pr.u8(); (void)pr.u32(); (void)pr.u32();
                    }
                    ELOG("[engine]     REMOVE_CARDS: %u\n", cnt);
                } else if (type == MSG_CONFIRM_DECKTOP || type == MSG_CONFIRM_EXTRATOP) {
                    // Deck / Extra-Deck top reveals (Pot of Duality and friends). These
                    // flip up FROM the pile itself, one by one, rather than a strip.
                    //   player(1), count(4), count×[code(4),con(1),loc(1),seq(4)].
                    uint8_t  rvplayer = pr.u8();
                    uint32_t rvcount  = pr.u32();
                    uint32_t maxfit = (uint32_t)(pr.remaining() / 10);
                    if (rvcount > maxfit) rvcount = maxfit;
                    g_reveal_codes.clear();
                    for (uint32_t i = 0; i < rvcount; ++i) {
                        uint32_t code = pr.u32();
                        (void)pr.u8(); (void)pr.u8(); (void)pr.u32();   // con, loc, seq
                        if (code) g_reveal_codes.push_back(code);
                        NoteSeen(code, rvplayer);
                    }
                    g_reveal_con = (uint8_t)(rvplayer & 1);
                    g_reveal_loc = (type == MSG_CONFIRM_EXTRATOP) ? 0x40 : 0x01;
                    g_reveal_title = (type == MSG_CONFIRM_DECKTOP) ? "Revealed from Deck"
                                                                   : "Revealed from Extra Deck";
                    if (!g_reveal_codes.empty()) { g_reveal_id++; HoldFor(RevealTime(std::min((int)g_reveal_codes.size(), kRevealMax)) * g_holds.show); }
                    ELOG("[engine]     %s: %u card(s)\n",
                         type==MSG_CONFIRM_DECKTOP?"CONFIRM_DECKTOP":"CONFIRM_EXTRATOP", rvcount);
                } else if (type == MSG_CONFIRM_CARDS) {
                    // A batch of cards is confirmed / made public. Split by where they
                    // actually are:
                    //   - ON THE FIELD (MZONE/SZONE): a Set becoming public — flip up
                    //     in place.
                    //   - IN THE DECK/EXTRA DECK: an excavation/search-style reveal —
                    //     flip up from that pile, one by one.
                    //   - ANYWHERE ELSE (hand, GY, banished, overlay, ...): there is no
                    //     sensible place to animate this, and it is NOT physically on
                    //     the deck, so it must NOT be shown flipping there. Skip the
                    //     visual entirely rather than mis-anchoring it — this was the
                    //     cause of searched/hand/GY cards randomly appearing to flip up
                    //     on top of the deck.
                    //   player(1), count(4), count×[code(4),con(1),loc(1),seq(4)].
                    uint8_t  rvplayer = pr.u8(); (void)rvplayer;
                    uint32_t rvcount  = pr.u32();
                    uint32_t maxfit = (uint32_t)(pr.remaining() / 10);
                    if (rvcount > maxfit) rvcount = maxfit;
                    g_confirm_reveals.clear();
                    g_reveal_codes.clear();
                    bool got_anchor = false;
                    uint32_t skipped = 0;
                    for (uint32_t i = 0; i < rvcount; ++i) {
                        uint32_t code = pr.u32();
                        uint8_t  tcon = pr.u8();
                        uint8_t  tloc = pr.u8();
                        uint32_t tseq = pr.u32();
                        if (!code) continue;
                        uint8_t base = tloc & 0x7F;
                        // Shown to one player, who may be the one holding it: a look at
                        // your own cards tells the other side nothing.
                        NoteSeen(code, tcon, (rvplayer < 2 ? 1u << rvplayer : 3u) | (1u << (tcon & 1)));
                        // A card revealed from the hand is public from then on.
                        if (base == LOCATION_HAND) {
                            duel::EngineMarkHandPublic((int)(tcon & 1), (int)tseq);
                            NoteHandShown(code, (uint8_t)(tcon & 1), (uint8_t)((rvplayer < 2 ? 1u << rvplayer : 3u) | (1u << (tcon & 1))));
                        }
                        if (base == LOCATION_MZONE || base == LOCATION_SZONE) {
                            g_confirm_reveals.push_back({ (uint8_t)(tcon & 1), tloc, tseq, code });
                            // ...and make it PUBLIC KNOWLEDGE, not just animated.
                            //
                            // Round 252. This branch used to queue the flip-up
                            // animation and stop there, so a reveal was pure
                            // theatre: the card spun up, showed its face, spun
                            // back down, and LocalCanSee immediately went back to
                            // "you are not allowed to know what that is". An
                            // opponent who Set a Spell from their Deck with an
                            // effect that confirms it — which is the normal way
                            // those cards are written — showed you the card and
                            // then took the knowledge away again the moment the
                            // animation ended.
                            //
                            // MarkKnown, NOT FlipFaceUp: the card is still Set and
                            // must keep drawing its back. Only its identity became
                            // public. The knowledge then lives as long as the card
                            // instance does — so it survives being flipped down
                            // again and the per-frame field query, and it dies when
                            // the card changes zone or MSG_SHUFFLE_SET_CARD rebinds
                            // the slot, which is exactly the rule.
                            duel::EngineMarkKnown((int)(tcon & 1), (int)base, (int)tseq);
                        } else if (base == LOCATION_DECK || base == LOCATION_EXTRA) {
                            g_reveal_codes.push_back(code);
                            if (!got_anchor) {                 // anchor the flip-up on this pile
                                g_reveal_con = (uint8_t)(tcon & 1);
                                g_reveal_loc = (base == LOCATION_EXTRA) ? 0x40 : 0x01;
                                got_anchor = true;
                            }
                        } else if (base == LOCATION_HAND && g_spectator) {
                            // A spectator sees nobody's hand, so a reveal from one
                            // is the only time they see that card: flip it up at
                            // its owner's side of the board (RenderCardReveal).
                            g_reveal_codes.push_back(code);
                            if (!got_anchor) {
                                g_reveal_con = (uint8_t)(tcon & 1);
                                g_reveal_loc = 0x02;
                                got_anchor = true;
                            }
                        } else {
                            ++skipped;   // hand/GY/banished/etc. — no visual, by design
                        }
                    }
                    if (!g_confirm_reveals.empty()) { g_confirm_id++; HoldFor(kConfirmTime * g_holds.show); }     // in-place flip
                    if (!g_reveal_codes.empty()) {                    // one-by-one from the pile
                        g_reveal_title = "Revealed Cards";
                        g_reveal_id++;
                        HoldFor(RevealTime(std::min((int)g_reveal_codes.size(), kRevealMax)) * g_holds.show);
                    }
                    ELOG("[engine]     CONFIRM_CARDS: %u card(s) (%zu flip, %zu strip, %u skipped)\n",
                         rvcount, g_confirm_reveals.size(), g_reveal_codes.size(), skipped);
                } else if (type == MSG_SHUFFLE_DECK) {
                    // Layout: player(1). Shuffling randomizes the order, so any
                    // previously-known top-of-Deck reveal (MSG_DECK_TOP) is stale.
                    uint8_t sdplayer = pr.u8();
                    g_deck_top_code[sdplayer & 1] = 0;
                    g_deck_shuffle_gen[sdplayer & 1]++;
                    if (homed) g_quiet_shuffle[sdplayer & 1] = true;
                    ELOG("[engine]     SHUFFLE_DECK: player %u\n", sdplayer);
                } else if (type == MSG_DECK_TOP) {
                    // The identity of a specific top-of-Deck card becomes public
                    // (Convulsion of Nature, some search effects). Layout:
                    //   player(1), seq(4), code(4), position(4). We remember the code
                    // so the deck pile can show that card face-up.
                    uint8_t  dtplayer = pr.u8();
                    (void)pr.u32();                 // seq (offset from the top)
                    uint32_t dtcode = pr.u32();
                    (void)pr.u32();                 // position
                    g_deck_top_code[dtplayer & 1] = dtcode;
                    NoteSeen(dtcode, dtplayer);
                    ELOG("[engine]     DECK_TOP: player %u code=%u\n", dtplayer, dtcode);
                } else if (type == MSG_REVERSE_DECK) {
                    // Every deck flips face-up / face-down (Convulsion of Nature on
                    // and off). No payload. When it turns OFF, the revealed tops are
                    // hidden again.
                    g_deck_reversed = !g_deck_reversed;
                    if (!g_deck_reversed) { g_deck_top_code[0] = g_deck_top_code[1] = 0; }
                    ELOG("[engine]     REVERSE_DECK -> %d\n", g_deck_reversed ? 1 : 0);
                } else if (type == MSG_SHUFFLE_SET_CARD) {
                    // The core internally reshuffled WHICH physical zone holds which
                    // face-down Set card (so a later chain-activation can't leak "this
                    // was set first/second" information) — this is correct, intentional
                    // Yu-Gi-Oh behavior. Layout: location(1), count(4/actually 1 per the
                    // writer — see below), count×[old loc_info(10)], count×[blank
                    // loc_info(10)]. Critically, the message carries NO new-mapping
                    // info (the trailing entries are zeroed placeholders), so the only
                    // way to learn the TRUE post-shuffle identities is to ask the core
                    // directly. Without this, Kaidan kept showing each zone's PRE-shuffle
                    // card, so a click on what looked like card A actually activated
                    // whatever the core really put there (card B) — the exact "set two
                    // cards, activate one, the other's effect fires instead" bug.
                    uint8_t  sloc = pr.u8();
                    uint8_t  scount = pr.u8();
                    uint8_t  splayer = 0xFF;
                    uint32_t maxfit = (uint32_t)(pr.remaining() / 10);
                    if (scount > maxfit) scount = (uint8_t)maxfit;
                    for (uint8_t i = 0; i < scount; ++i) {
                        uint8_t  con = pr.u8();
                        (void)pr.u8();            // location (matches sloc)
                        (void)pr.u32();            // old sequence — stale, not used
                        (void)pr.u32();            // old position
                        if (splayer == 0xFF) splayer = con;   // owner of the shuffle
                    }
                    // Skip the trailing blank placeholder entries.
                    for (uint8_t i = 0; i < scount && pr.remaining() >= 10; ++i) pr.skip(10);
                    // NO sound. Setting 2+ cards at once makes the core randomise
                    // their ORDER (MSG_SHUFFLE_SET_CARD) so the opponent can't tell
                    // which Set card is which. Like the post-reveal hand shuffle,
                    // that's hidden-information bookkeeping rather than an action the
                    // player took, so cueing the shuffle SFX made every multi-Set
                    // sound like a deliberate shuffle. The re-query below is the part
                    // that matters.
                    ELOG("[engine]     SHUFFLE_SET_CARD: loc=%02X count=%u player=%u\n",
                         sloc, scount, splayer);
                    // Re-query every standard S/T zone (seq 0..4) for the affected
                    // player directly from the core and push the TRUE current code
                    // back into the board — this is the actual fix, not just a cue.
                    if (splayer <= 1 && g_duel) {
                        // Tell the field pass the mapping changed BEFORE the codes
                        // land, so the frame that sees the new ids also sees the
                        // generation move. A Set-card shuffle is a RE-LABELLING —
                        // no card physically moved — but the screen detects
                        // arrivals by diffing each zone's passcode against last
                        // frame's, so a permutation reads as "a new card appeared
                        // here" and it spawns a fly-in animation. FindRecentMove
                        // then sources that flight from the card's last recorded
                        // move, which for cards Set out of the Deck is the DECK:
                        // "i set 3 cards due to an effect ... the cards visually
                        // teleport to the deck and back to their field positions
                        // for a frame or 2." See screen_duel.cpp's field pass.
                        g_set_shuffle_gen[splayer & 1]++;

                        // The row the message NAMES, not always the S/T row.
                        // MSG_SHUFFLE_SET_CARD carries its location in `sloc`, and
                        // Setting several monsters face-down at once shuffles the
                        // MONSTER row exactly the same way. Hard-coding SZONE meant
                        // that case re-queried five spell zones that had not
                        // changed and left the monster zones showing their
                        // pre-shuffle identities — the same "click card A, card B
                        // activates" bug this handler exists to prevent, just in
                        // the row nobody had tested.
                        //
                        // ONE constant serves the query and the board write: the
                        // ELOC_* values mirror the core's LOCATION_* ones by
                        // construction (duel_state.hpp says so where it defines
                        // them, and 0x04/0x08 agree either side). The first draft
                        // mapped sloc -> ELOC and then mapped straight back to
                        // LOCATION inside the loop, which was two branches to
                        // express one fact.
                        const int eloc = ((sloc & 0x7F) == LOCATION_MZONE)
                                       ? duel::ELOC_MZONE : duel::ELOC_SZONE;
                        auto rd32 = [](const uint8_t* p) -> uint32_t {
                            return (uint32_t)(p[0] | (p[1]<<8) | (p[2]<<16) | ((uint32_t)p[3]<<24));
                        };
                        // Everything but the sequence is the same for all five
                        // queries, so it is built once instead of memset and
                        // refilled per zone.
                        OCG_QueryInfo qi;
                        std::memset(&qi, 0, sizeof(qi));
                        qi.flags = QUERY_CODE;
                        qi.con   = splayer;
                        qi.loc   = (uint32_t)eloc;
                        for (uint32_t seq = 0; seq < 5; ++seq) {
                            qi.seq = seq;
                            uint32_t qlen = 0;
                            const uint8_t* b = (const uint8_t*)OCG_DuelQuery(g_duel, &qlen, &qi);
                            // OCG_DuelQuery (single card, unlike OCG_DuelQueryLocation)
                            // has NO length-header prefix — straight to [size(2)]
                            // [flag(4)][value(4)] for a single QUERY_CODE request.
                            if (!b || qlen < 10) continue;      // empty zone / no card
                            uint32_t qflag = rd32(b + 2);
                            if (qflag != (uint32_t)QUERY_CODE) continue;
                            uint32_t truecode = rd32(b + 6);
                            duel::EngineSetCardCode(splayer, eloc, (int)seq, truecode);
                        }
                    }
                } else if (type == MSG_SHUFFLE_EXTRA) {
                    // Extra Deck shuffled. Layout: player(1), count(4), count×code(4).
                    // (Not emitted by every core build; handled defensively.)
                    sfx::Play(sfx::Id::Shuffle);
                    ELOG("[engine]     SHUFFLE_EXTRA\n");
                } else if (type == MSG_REFRESH_DECK) {
                    // A deck view refresh (e.g. GY shuffled back in). No board change
                    // beyond what the pile refresh already shows.
                    g_deck_top_code[0] = g_deck_top_code[1] = 0;
                    ELOG("[engine]     REFRESH_DECK\n");
                } else if (type == MSG_SWAP_GRAVE_DECK) {
                    // Graveyard and Deck trade places (Exchange of the Spirit). The
                    // pile refresh carries the actual swap; we just cue it and drop a
                    // now-meaningless deck-top reveal. (The trailing bitmask/extra-card
                    // payload isn't needed here — the reader is bounded and discarded.)
                    uint8_t sgplayer = pr.u8();
                    g_deck_top_code[sgplayer & 1] = 0;
                    sfx::Play(sfx::Id::Shuffle);
                    ELOG("[engine]     SWAP_GRAVE_DECK: player %u\n", sgplayer);
                } else if (type == MSG_TAG_SWAP) {
                    // Tag-duel partner change: the incoming partner's Deck / Extra /
                    // hand replace the outgoing one's for this player. Layout:
                    //   player(1), main_count(4), extra_count(4), extra_pendulum(4),
                    //   hand_count(4), deck_top_code(4),
                    //   hand[hand_count]×[code(4),pos(4)],
                    //   extra[extra_count]×[code(4),pos(4)].
                    // The Deck is face-down so only its size travels. MANDATORY for
                    // tag play — the whole hand/Extra swap arrives with no per-card
                    // MOVE messages, and Kaidan builds the hand incrementally.
                    uint8_t  tsplayer = pr.u8();
                    uint32_t mcount   = pr.u32();
                    uint32_t ecount   = pr.u32();
                    uint32_t pcount   = pr.u32(); (void)pcount;
                    uint32_t hcount   = pr.u32();
                    uint32_t topcode  = pr.u32();
                    std::vector<duel::CardInst> new_hand, new_extra;
                    for (uint32_t i = 0; i < hcount && pr.remaining() >= 8; ++i) {
                        uint32_t code = pr.u32(); (void)pr.u32();   // pos
                        duel::CardInst c; c.id = code; c.face_up = true; c.known = true;  // owner sees hand
                        new_hand.push_back(c);
                    }
                    for (uint32_t i = 0; i < ecount && pr.remaining() >= 8; ++i) {
                        uint32_t code = pr.u32(); uint32_t pos = pr.u32();
                        duel::CardInst c; c.id = code;
                        c.face_up = (pos & 0x5) != 0;   // face-up pendulum monsters
                        if (c.face_up) c.known = true;
                        c.defense = (pos & 0xC) != 0;
                        new_extra.push_back(c);
                    }
                    duel::EngineTagSwap(tsplayer & 1, new_hand, new_extra, (int)mcount);
                    if (g_is_tag) TagSwapActive(tsplayer & 1);   // route future prompts to the new active player
                    g_deck_top_code[tsplayer & 1] = topcode;   // reversed-deck reveal
                    // NO sound. The Shuffle SFX is reserved for cards being shuffled
                    // INTO the Deck or Extra Deck (MSG_SHUFFLE_DECK / _EXTRA, and the
                    // GY→Deck swap). A tag-partner change swaps a whole hand/Extra/Deck
                    // in wholesale — nothing is being shuffled into anything.
                    ELOG("[engine]     TAG_SWAP: player %u main=%u extra=%u hand=%u\n",
                         tsplayer, mcount, ecount, hcount);
                } else if (type == MSG_WIN) {
                    // ── The core ended the duel ──────────────────────────────
                    // Layout: winner(1), reason(1). `winner` is the CORE seat
                    // that took it; the core sends 2 for a draw.
                    //
                    // This message had NO handler at all. Life points to zero and
                    // drawing from an empty Deck are both the core's own rules and
                    // it has always enforced them — it announced the result here,
                    // every time, and nobody was listening. So a duel won on the
                    // board just stopped: the next OCG_DuelProcess returned
                    // STATUS_END, Process() logged "duel ended normally" and broke,
                    // and the board sat there. Concession and the turn clock were
                    // the only two endings the UI had.
                    //
                    // Nothing is sent over the wire for this. The host relays every
                    // core buffer verbatim and the guest parses it through this
                    // same loop, so both machines reach this line from the same
                    // bytes at the same point in the duel and cannot disagree —
                    // a stronger guarantee than FF/FFD/CLKOUT get, since those
                    // describe things the core never said.
                    uint8_t wp = pr.u8();
                    uint8_t wr = (pr.remaining() >= 1) ? pr.u8() : (uint8_t)0;
                    // ── A hand test has no opponent to lose ──────────────────
                    //
                    // StartDuel skips `add_cards(1, ...)` when no_opponent is
                    // set, so seat 1 owns no cards at all — and the core deals
                    // BOTH opening hands, so it decks seat 1 out before the
                    // player has seen a single frame and announces a win for
                    // seat 0. Aimer, opening a Test Duel: "the game instantly says
                    // enemy forfeit. this shouldnt even be happening."
                    //
                    // This has been true for as long as the mode has existed.
                    // What changed is that MSG_WIN had no handler until round
                    // 240, so the announcement fell on the floor; now it is
                    // listened to, and a mode whose whole premise is that there
                    // is no opponent was being ended by the opponent losing.
                    //
                    // So the duel simply does not end in this mode — in either
                    // direction. Decking YOURSELF out in a hand test is not a
                    // loss either; it is the end of the cards you were testing
                    // with, and the Exit and Restart buttons are right there.
                    if (duel::Current().no_opponent) {
                        ELOG("[engine]     WIN: player=%u reason=%u — ignored, "
                             "this is a hand test with no opponent\n", wp, wr);
                        r.p = msg_start + mlen;
                        prev_msg_type = type;
                        continue;
                    }
                    g_duel_end.over   = true;
                    g_duel_end.winner = (wp == 0 || wp == 1) ? (int)wp : -1;
                    g_duel_end.raw    = wr;
                    g_duel_end.reason = DuelEndInfo::Unknown;
                    // Read off the board, not decoded from `wr`. The core's
                    // win-reason constants live in a header this build does not
                    // include, and a table of values written from memory is the
                    // kind of thing that stays quietly wrong for a year. What the
                    // loser's life points and Deck actually say is not a guess.
                    //
                    // Two of Aimer's logs have now CORROBORATED the derivation
                    // against the core's own byte, which is worth having on
                    // record: `raw_reason=1` arrived with a life-points loss and
                    // `raw_reason=2` with a deck-out, and the board agreed both
                    // times. That is evidence, not yet a table — two points do not
                    // give the effect or match-kill values — so the derivation
                    // stays the source of truth and `wr` stays logged for whoever
                    // gets the third.
                    //
                    // Order matters: LP is clamped at zero by the damage handler,
                    // so "lost on life points" is exactly life == 0, and a player
                    // who decked out still has life to spare. A loser who is BOTH
                    // at zero and out of cards lost to the damage that took them
                    // there, which is what a player would say happened.
                    if (g_duel_end.winner >= 0) {
                        const int lose = 1 - g_duel_end.winner;
                        if (g_life[lose] <= 0)
                            g_duel_end.reason = DuelEndInfo::LifePoints;
                        else if (!g_deck_known[lose])
                            // We hold no Deck for that side, so we cannot tell a
                            // deck-out from a card effect and must not guess. The
                            // notice falls back to a plain "you win/lose the
                            // duel", which is true on every machine — better than
                            // a detail that contradicts the host's. See
                            // g_deck_known: today this is a TAG guest looking at
                            // the other team.
                            g_duel_end.reason = DuelEndInfo::Unknown;
                        else if (duel::Current().players[lose].deck.empty())
                            g_duel_end.reason = DuelEndInfo::DeckOut;
                        else
                            // Life left and cards left: a card said so. Exodia,
                            // Destiny Board, Final Countdown — the win-condition
                            // effects. Nothing else in this build ends a duel with
                            // a loser who could still have played on.
                            g_duel_end.reason = DuelEndInfo::Effect;
                    }
                    // A card that takes the MATCH announces itself with
                    // MSG_MATCH_KILL immediately before this message, so the code
                    // is already sitting in g_match_kill_code. Carried on the
                    // result rather than read separately by the UI, because the
                    // two belong to the same event and reading them apart is how
                    // one of them ends up applied to the wrong duel.
                    g_duel_end.match_kill = (g_match_kill_code != 0);
                    g_duel_end.kill_code  = g_match_kill_code;
                    ELOG("[engine]     WIN: player=%u raw_reason=%u -> winner=%d (%s)%s\n",
                         wp, wr, g_duel_end.winner,
                         g_duel_end.reason == DuelEndInfo::LifePoints ? "life points"
                         : g_duel_end.reason == DuelEndInfo::DeckOut  ? "deck out"
                         : g_duel_end.reason == DuelEndInfo::Effect   ? "card effect"
                                                                      : "other",
                         g_duel_end.match_kill ? " [MATCH KILL]" : "");
                } else if (type == MSG_MATCH_KILL) {
                    // A card won the whole MATCH (e.g. Victory Dragon), not just this
                    // duel. Layout: code(4). Recorded for the match orchestrator to
                    // read after the coming MSG_WIN.
                    g_match_kill_code = pr.u32();
                    ELOG("[engine]     MATCH_KILL: code=%u\n", g_match_kill_code);
                }

                r.p = msg_start + mlen;
                prev_msg_type = type;   // for the CARD_SELECTED run-accumulation above
                // The duel has a winner. STOP — mid-buffer if need be.
                //
                // MSG_WIN does NOT end this core. It comes back with status
                // CONTINUE and the core carries on unwinding whatever it was in
                // the middle of. From Aimer's host log, one damage step:
                //
                //   DAMAGE: player 1 -3000 -> 0
                //   MSG_WIN winner=0   (x3, status=2 each)
                //   MSG_HINT, SELECT_CHAIN p0, SELECT_CHAIN p1
                //   MSG_WIN, MSG_HINT, SELECT_CHAIN x2, DAMAGE_STEP_END, MSG_WIN
                //   MSG_SELECT_BATTLECMD          <- and now it wants a move
                //
                // Five MSG_WINs for one win, two more chain windows on a duel that
                // was already decided, and the host left parked on a battle command
                // prompt UNDERNEATH the "you win" notice. That is the shape a real
                // client avoids by treating the first MSG_WIN as the end and simply
                // stopping, which is what this does.
                //
                // The relay is unaffected: the host sends each buffer BEFORE it
                // parses it, so the guest gets the one carrying MSG_WIN and reaches
                // the same conclusion from the same bytes. What it no longer gets is
                // four more of them.
                if (g_duel_end.over) break;
                if (++count > 4096) { ELOG("[engine]   (too many)\n"); break; }
            }

            // HOST: if this buffer emitted a prompt that we did NOT auto-answer in
            // this buffer and that isn't ours to answer locally, it belongs to the
            // guest's seat (a remote SELECT_*/ANNOUNCE — e.g. choosing a zone for
            // their summon — that arms no local flag). Record that so Process()
            // waits for their relayed answer instead of re-entering the core and
            // RETRY-storming. "Auto-answered here" = the handled flag flipped on
            // during this buffer, not one still being consumed from a prior feed.
            if (g_net_role == NetRole::Host && prompt_emitted &&
                !auto_handled_prompt && !LocalPromptPending())
                g_remote_prompt = true;
            (void)ghr_at_start;
        }

        // Decided. Leave before the status dispatch can ask the core for more:
        // this is the same stop as the guard at the top of Process(), placed where
        // it can take effect within the call that learned the result rather than
        // only on the next one. Without it, everything above happened inside ONE
        // Process() — the early guard never got a chance.
        if (g_duel_end.over) {
            g_pace_armed = false;
            g_pace_dur   = 0.0f;
            ELOG("[engine] Process: duel decided — stopping here.\n");
            break;
        }

        // ── Action pacing ────────────────────────────────────────────────────
        // If a watchable action was processed in this buffer, hold for the longest
        // hold it requested (EdoPro-style) so the player can see it before the next
        // step. The UI ticks EnginePaceTick() and resumes when the timer expires.
        // Only hold when the core has more AUTOMATIC work to do (CONTINUE): if the
        // action led straight into a player prompt (AWAITING) the prompt is itself
        // the pause, and re-entering the core before the player responds is unsafe.
        if (in_run) {                           // no hold yet: more may be going with it
            g_run_count += run_cards; g_run_kind = run_kind; g_run_at = std::chrono::steady_clock::now();
            g_pace_armed = false; g_pace_dur = 0.0f;
        }
        if (g_pace_armed) {
            g_pace_armed = false;
            if (status == STATUS_CONTINUE) {
                g_pace_paused = true;
                g_pace_timer  = (g_pace_dur > 0.0f) ? g_pace_dur : 0.4f;
                ELOG("[engine] Process: PACED PAUSE (%.2fs)\n", g_pace_timer);
                g_pace_dur    = 0.0f;
                return;
            }
            g_pace_dur = 0.0f;   // action ended in a prompt / duel end — no hold
        }

        if (status == STATUS_CONTINUE) {
            // ROOT GUARD for the LAN RETRY storm. When the core emits a prompt this
            // client must answer locally (idle / battle / any SELECT for our seat),
            // the buffer that carries it comes back as CONTINUE, not AWAITING. If we
            // blindly `continue` we re-enter OCG_DuelProcess while no response is
            // set yet; the core advances the select to its validation step, reads an
            // empty/stale `returns` buffer (a chain "pass" reads as 0xFFFF, an empty
            // buffer as garbage — both > 8), and rejects it with MSG_RETRY. The
            // per-frame pump then repeats that rejection forever and BOTH clients sit
            // on "waiting for opponent". So the moment a local prompt is armed, stop
            // draining and wait: the answer arrives via ChooseIdleAction/Send*Response,
            // which clears the awaiting flag and re-enters Process() to consume it.
            // (g_handled_response means we just auto-answered a SELECT_PLACE/POSITION
            // and this CONTINUE is the core consuming it, so it's excluded — but we
            // then clear the flag right away: reaching CONTINUE proves the response
            // was taken, and leaving it set would let the NEXT buffer in this same
            // drain arm a fresh local prompt that the guard would wrongly skip,
            // re-opening the exact spin we're preventing.)
            // If we just consumed an auto/relayed answer, clear the flag — but then
            // STILL check whether consuming it produced the NEXT prompt in this same
            // buffer (ours to answer, or the guest's). If so, stop draining now;
            // re-entering the core before that new prompt is answered is exactly what
            // triggers the MSG_RETRY storm.
            if (g_handled_response) g_handled_response = false;
            if (g_net_role != NetRole::Guest && CoreAwaitingAnswer()) {
                break;
            }
            if (++safety > 10000) {   // never spin forever
                ELOG("[engine] Process: safety stop (status stuck on CONTINUE)\n");
                break;
            }
            continue;                 // more automatic processing to do
        }
        if (status == STATUS_AWAITING) {
            if (g_handled_response) {
                // We auto-answered something this pass (a placement, a position, a
                // chain pass) — or fed the peer's relayed answer — and the core is
                // still AWAITING with that response queued. Normally: re-run it to
                // consume the answer and carry on with the summon.
                //
                // NOT when the core has since put up a window that is still waiting
                // on somebody. Re-entering there calls OCG_DuelProcess over an
                // unanswered prompt, and this core then re-reads its previous
                // response buffer as the answer — the corruption the entry guard at
                // the top of Process() exists to prevent. The prompt is consumed
                // before any human or any relay can reach it.
                //
                // From a real host log: the guest's chain answer is fed, the core
                // comes back with OUR OWN chain window — "SELECT_CHAIN: 2 option(s)
                // -> awaiting player" — and the very next line is already the
                // guest's next idle prompt. The player then clicks their Set card
                // NINE times into a window that no longer exists. That is the
                // "I click Activate and nothing happens" report, and it was this
                // early `continue` sitting above every guard that would have caught
                // it.
                //
                // CoreAwaitingAnswer(), not LocalPromptPending(): the same thing
                // happens to the GUEST'S windows on the host — their SELECT_PLACE
                // arms no local flag, so a local-only test still continued and ate
                // their prompt too. Falling through instead of continuing hands the
                // decision to the branches below, which already know how to wait for
                // a local answer (dropping any stale queue) and how to feed a
                // relayed one. Every auto-answer path clears its own flag before we
                // get here, so the legitimate re-entry cases still read false.
                g_handled_response = false;
                if (CoreAwaitingAnswer()) {
                    ELOG("[engine] Process: prompt armed while consuming a fed "
                         "response (select=%d, local=%d) — not re-entering\n",
                         g_last_select_type, LocalPromptPending() ? 1 : 0);
                    // deliberately no `continue` — fall through to the waiters below
                } else {
                    if (++safety > 10000) { ELOG("[engine] safety stop\n"); break; }
                    continue;
                }
            }
            // HOST: if the core is awaiting OUR OWN seat's input, never feed a
            // relayed (guest) response into it. Anything queued here is stale (the
            // guest answering its own past window); feeding it into our idle/battle
            // prompt draws a MSG_RETRY. Drop the stale queue and wait for local UI.
            if (g_net_role == NetRole::Host && LocalPromptPending()) {
                if (!g_net_response_inbox.empty()) {
                    ELOG("[net] dropped %zu stale relayed response(s) at local prompt\n",
                         g_net_response_inbox.size());
                    g_net_response_inbox.clear();
                }
                break;   // wait for this client's own input
            }
            // HOST ONLY: the pending prompt belongs to the guest's seat, and
            // they've since answered it over the network — feed that response to
            // OUR real core (EngineSetResponse calls the actual API for Host,
            // same as any local response) and resume.
            if (g_net_role == NetRole::Host && !g_net_response_inbox.empty() &&
                !LocalPromptPending()) {
                std::vector<uint8_t> resp;
                if (!TakeRelayedResponse(resp)) break;   // all stale — keep waiting
                // Clear the remote window we're answering — exactly as the entry
                // guard does. Leaving g_remote_prompt (or a stale seat flag) set
                // would make CoreAwaitingAnswer() keep reporting a pending prompt a
                // couple of steps later, so the host would break and wait forever
                // for an answer that already arrived — a hard deadlock (seen after a
                // battle-replay chain the guest passes).
                g_awaiting_idle = g_awaiting_battle = g_awaiting_chain = false;
                g_idle_seat = g_battle_seat = g_chain_seat = -1;
                g_remote_prompt = false;
                EngineSetResponse(resp.data(), (uint32_t)resp.size());
                if (++safety > 10000) { ELOG("[engine] safety stop\n"); break; }
                continue;
            }
            // GUEST: no local core to be "awaiting" on — this just means there's
            // no new relayed message queued up right now. Stop for this frame;
            // Process() runs again once the next one arrives (or next frame).
            if (g_net_role == NetRole::Guest) break;
            ELOG("[engine] Process: AWAITING — unhandled prompt type=%d (MSG_%s)\n",
                 g_last_select_type, MsgName((uint8_t)g_last_select_type));
            break;
        }
        // STATUS_END or anything else: duel finished / fatal.
        if (status == STATUS_END)
            ELOG("[engine] Process: duel ended normally.\n");
        else
            ELOG("[engine] Process: stopped (status=%d).\n", status);
        break;
    }
    // Whenever we stop processing, pull fresh live ATK/DEF for both fields so the
    // UI reflects any boosts/reductions the just-processed messages applied.
    RefreshFieldStats();
#endif
}

//  Saved boards: taking one, and putting it back 
#if defined(KAIDAN_HAVE_OCGCORE)
// Everything of the board that can be seen, in words. Two boards that say the same are the same.
static std::string BoardSays() {
    std::ostringstream o;
    const duel::State& st = duel::Current();
    o << "turn " << st.turn << ' ' << st.active << ' ' << st.phase << '\n';
    for (int p = 0; p < 2; ++p) {
        const duel::Board& b = st.players[p];
        o << "life " << p << ' ' << b.life << " deck " << b.deck.size() << " extra " << b.extra.size() << '\n';
        auto one = [&](const char* where, int k, const duel::CardInst& c) {
            if (!c.id) return;
            o << where << p << ' ' << k << ' ' << c.id << ' ' << (c.face_up ? 1 : 0) << (c.defense ? 1 : 0) << (c.negated ? 1 : 0) << ' ' << c.cur_atk << ' ' << c.cur_def;
            for (uint32_t m : c.overlays) o << " x" << m;
            for (uint32_t m : c.astralay) o << " a" << m;
            for (const auto& n : c.counters) o << " c" << n.first << '=' << n.second;
            o << '\n';
        };
        for (int k = 0; k < duel::Board::kMonsterZones; ++k) one("monster ", k, b.monster[k]);
        for (int k = 0; k < duel::Board::kExtraMonster; ++k) one("monster ", 5 + k, b.extra_mon[k]);
        for (int k = 0; k < duel::Board::kSpellZones; ++k)   one("spell ", k, b.spell[k]);
        one("spell ", 5, b.field);
        for (int k = 0; k < 2; ++k)                          one("spell ", 6 + k, b.pzone[k]);
        auto pile = [&](const char* where, const std::vector<duel::CardInst>& v) { o << where << p; for (const auto& c : v) o << ' ' << c.id; o << '\n'; };
        pile("hand ", b.hand); pile("grave ", b.grave); pile("banish ", b.banish);
    }
    return o.str();
}
const char* WhyNoBoard() {
    if (!g_duel || !g_board_log || g_duel_end.over) return "Only a Test Duel that is still going can be saved.";
    if (g_pace_paused || g_set_aside.full || !(g_awaiting_idle || g_awaiting_battle)) return "Finish what is going on first, then save it from a Main Phase or a Battle Phase.";
    return nullptr;
}
bool TakeBoard(boards::Board& out) {
    if (WhyNoBoard()) return false;
    out = g_board;
    const duel::State& st = duel::Current();
    out.turn = st.turn;
    for (int p = 0; p < 2; ++p) {
        const duel::Board& b = st.players[p];
        out.life[p] = b.life;
        out.shown[p].clear();
        auto add = [&](const duel::CardInst& c) { if (c.id) out.shown[p].push_back(c.id); };
        for (const auto& c : b.extra_mon) add(c);
        for (const auto& c : b.monster)   add(c);
        add(b.field);
        for (const auto& c : b.spell)     add(c);
        for (const auto& c : b.pzone)     add(c);
    }
    out.digest = BoardSays();
    return true;
}
BoardLoad PutBoard(const boards::Board& from) {
    BoardLoad r;
    if (g_net_role != NetRole::Solo) return r;
    const boards::Board b = from;                 // it may be the one in play
    r.total = (int)b.steps.size();
    StartOptions o;
    o.main_deck = b.built[0]; o.extra_deck = b.built[1]; o.opp_main = b.built[2]; o.opp_extra = b.built[3];
    o.starting_hand = b.hand; o.start_lp = b.lp; o.no_opponent = b.no_opponent; o.is_test = true;
    o.no_shuffle = g_have_opts && g_last_opts.no_shuffle;             // for a Restart after it
    const bool quiet = sfx::Suspended();
    sfx::SetSuspended(true);
    SetLogMuted(true);
    g_again.from = &b; g_again.next = 0; g_again.on = true;
    r.ok = StartDuel(o);
    for (int spin = 0; r.ok && g_again.on && !g_duel_end.over && spin < 200000; ++spin) {
        if (g_pace_paused) { PaceTick(3600.0f); continue; }
        if (g_again.next >= b.steps.size()) break;
        if (!CoreAwaitingAnswer()) { const size_t was = g_board.steps.size(); Process(); if (!g_pace_paused && !CoreAwaitingAnswer() && g_board.steps.size() == was) break; continue; }
        std::vector<uint8_t> ans;
        const size_t was = g_again.next;
        if (!NextAnswer(ans)) break;
        g_again.next = was;                       // EngineSetResponse takes it
        g_awaiting_idle = g_awaiting_battle = g_awaiting_chain = g_awaiting_place = g_awaiting_effyn = g_awaiting_position = g_awaiting_option = false;
        g_awaiting_number = g_awaiting_attrib = g_awaiting_race = g_awaiting_declare = g_declare_refused = g_awaiting_sort = g_awaiting_cardsel = false;
        g_cardsel_unselect = g_cardsel_finishable = g_cardsel_cancelable = false;
        g_cardsel_mode = SELMODE_NORMAL;
        g_card_choices.clear(); g_card_selected.clear();
        g_select_hint.clear(); g_select_hint_desc = 0;
        const uint8_t none = 0;
        EngineSetResponse(&none, 1);
        Process();
    }
    r.done = (int)std::min(g_again.next, b.steps.size());
    g_again.on = false; g_again.from = nullptr; g_again.next = 0;
    while (g_pace_paused) PaceTick(3600.0f);
    RefreshFieldStats();
    SetLogMuted(false);
    sfx::SetSuspended(quiet);
    r.same = r.ok && r.done == r.total && BoardSays() == b.digest;
    DebugLog("[board] %s: %d of %d steps, %s\n", b.name.c_str(), r.done, r.total, r.same ? "the same" : "not the same");
    if (r.ok && !r.same) DebugLog("[board] was:\n%s[board] is:\n%s", b.digest.c_str(), BoardSays().c_str());
    return r;
}
#else
const char* WhyNoBoard() { return "This build has no rules core."; }
bool TakeBoard(boards::Board&) { return false; }
BoardLoad PutBoard(const boards::Board&) { return {}; }
#endif

void EndDuel() {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (g_duel) { OCG_DestroyDuel(g_duel); g_duel = nullptr; }
#endif
}

// Called once per frame by the UI. While a paced chain pause is active, counts
// down the timer; when it expires, resumes processing the rest of the chain.
void SetChainCardPace(bool on) { g_chain_card_pace = on; }
void SetResolveCallPace(bool on) { g_resolve_pace = on; }
uint32_t ResolveCallSerial() { return g_resolve_serial; }
int ResolveCallLinks() { return g_resolve_links; }
void PaceTick(float dt) {
#if defined(KAIDAN_HAVE_OCGCORE)
    if (!g_pace_paused) return;
    g_pace_timer -= dt;
    if (g_pace_timer <= 0.0f) {
        g_pace_paused = false;
        g_pace_timer  = 0.0f;
        g_mat_hold    = false;          // the materials may go now
        g_mat_hold_choices.clear();
        Process();   // continue draining the chain from where we paused
    }
#else
    (void)dt;
#endif
}

// True while a chain step is being held for visual pacing.
bool PaceActive() {
#if defined(KAIDAN_HAVE_OCGCORE)
    return g_pace_paused;
#else
    return false;
#endif
}

// True when every relayed message buffer fed so far has been parsed (a pacing
// hold may still be up: it only delays the NEXT buffer). The replay player
// applies a field-state line at exactly this point — the board then holds every
// move recorded before the line and none recorded after it.
bool RelayInboxEmpty() {
#if defined(KAIDAN_HAVE_OCGCORE)
    return g_net_inbox.empty() && !g_set_aside.full;
#else
    return true;
#endif
}

} // namespace kaidan::engine
