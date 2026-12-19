#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// replay.hpp — duel replays: record every duel, watch saved ones back.
//
// A replay is "be a LAN guest whose stream comes from a file". The host relays
// every core message buffer to a guest verbatim, and the guest rebuilds the whole
// duel from those bytes without running a rules core. So a recording is exactly
// that stream — each message buffer the engine was about to parse, plus the
// field-state (ATK/DEF/negation) buffers a guest is sent alongside — with a
// millisecond offset on every line. Playback seeds the same mirror board a guest
// gets (engine::StartGuestDuel) and feeds the lines back through the guest's own
// entry points (engine::FeedRelayedLine / engine::ApplyFieldStateLine) on the
// recorded clock. No second parser, and no rules core, is involved.
//
// The file is plain text and append-only, flushed after every line, so a crash
// mid-duel (or quitting the game in the middle of one) leaves a file that is
// simply shorter: it has no R line, and playback runs out where the recording
// did. A last line with no line break was cut mid-write and is ignored.
//
// THE LAST ONE IS ALWAYS KEPT. A real duel records straight into
// replays/LastDuel.kdr and a test duel (deck editor test / hand test) into
// replays/LastTestHand.kdr; each is overwritten when the next duel of its kind
// begins and by nothing else. Saving under a name — from the result screen, the
// Replays window, or automatically with "Always save" on — COPIES that file to
// replays/<name>.kdr and leaves the original where it is.
//
//   KDR 1
//   date 2026-11-27 14:03:22
//   me <local player>
//   opp <opponent, or "test">
//   role 0|1|2          (solo / host / guest when it was recorded)
//   test 0|1
//   seat 0|1            (the CORE seat the local player held)
//   tag <0|1> <team> <duelist>
//   lp 8000
//   hand 5
//   d0m <ids...>        (core seat 0 main / extra, then seat 1 — as the engine
//   d0e <ids...>         was handed them, which is what seeds the mirror board)
//   d1m <ids...>
//   d1e <ids...>
//   begin
//   B <ms> <prompt serial> <hex>     one core message buffer
//   Q <ms> <M|S><player> <hex>       one field-state buffer (only when changed)
//   T <ms> <n>                       turn n began (for the browser's turn count)
//   R <ms> <1|-1|0>                  the result from the local chair, once known
// ─────────────────────────────────────────────────────────────────────────────
#include <cstdint>
#include <string>
#include <vector>

namespace kaidan::replay {

// ── Recording ────────────────────────────────────────────────────────────────

// What the engine knows at the moment a duel starts. Decks are in CORE seat
// order (index 0 takes turn 1), exactly as they were given to the engine.
struct StartInfo {
    std::vector<uint32_t> main[2];
    std::vector<uint32_t> extra[2];
    int  start_lp      = 8000;
    int  starting_hand = 5;
    bool is_test       = false;
};

// ENGINE HOOK. A duel is starting: remember its header. Nothing is written yet —
// the file is created by the first RecordBuffer, because a guest's seat is only
// set AFTER engine::StartGuestDuel returns and the header has to name it.
// Settles the recording before it first (DuelLeft), which is what covers a test
// duel's Restart. Ignored while a replay is being played.
void BeginRecording(const StartInfo& info);

// ENGINE HOOK. One core message buffer, about to be parsed locally (host, solo
// and guest alike). `prompt_serial` is the engine's prompt counter as it stood
// before this buffer — the same number a host stamps on the wire for a guest.
// A no-op unless BeginRecording armed a recording.
void RecordBuffer(const void* msg, uint32_t len, uint16_t prompt_serial);

// ENGINE HOOK. One field-state buffer being applied locally. kind is 'M'
// (monster zones) or 'S' (spell/trap zones). The host applies these every frame,
// so a buffer identical to the last one for that zone row is not written again.
void RecordFieldState(char kind, int player, const uint8_t* buf, uint32_t len);

// The duel's result from the local chair: > 0 win, < 0 loss, 0 draw. Written
// once per recording; later calls are ignored.
void NoteResult(int outcome);

// Close the open recording's file handle, if any. Safe to call at any time; the
// file stays on disk. Also the game's shutdown call (App::Run's cleanup).
void FinishRecording();

// ── Keeping the duel that was just recorded ──────────────────────────────────

// The "Always save" preference (prefs key "replay_always_save", default off).
bool AlwaysSave();
void SetAlwaysSave(bool on);

// The two recordings that are always kept.
enum class Kind { Duel = 0, Test = 1 };
// "LastDuel.kdr" / "LastTestHand.kdr".
const char* LastFileName(Kind kind);
// True when `path` (or a bare file name) is one of those two files.
bool IsLastFile(const std::string& path);
// True when that file is on disk — from this session or an earlier one.
bool HasLast(Kind kind);
// True while the duel recorded most recently IN THIS SESSION has not been
// copied to a name yet; UnsavedKind says which of the two files it is in. This
// is what the result screen's SAVE REPLAY row and Always save go by, so a
// LastDuel.kdr left by an earlier session is never offered as "this duel".
bool HasUnsaved();
Kind UnsavedKind();
// "replay<MM>-<DD>-<YY>-<N>" for today, N the smallest number from 1 that is
// not already a saved replay.
std::string NextAutoName();
// Copy the Last* file of that kind to replays/<name>.kdr. The recording is
// closed first if it is the one still being written. The name is made safe for
// the file system (separators and characters Windows forbids are dropped, it is
// trimmed and capped at about 60 characters); an empty name becomes
// NextAutoName(), and a name that is taken gets -2, -3 ... appended. Returns
// false with a sentence in *err when there is no such file or the copy failed.
// Prunes the NAMED replays to the newest 50 afterwards (never the Last* two).
bool SaveLastAs(Kind kind, const std::string& name, std::string* err = nullptr);
// The name the last successful SaveLastAs or Rename ended up using (no
// extension): the typed name after it was made safe.
const std::string& LastSavedName();
// Every way out of a duel calls this. The recording is closed; with Always save
// on, and unless this duel was already saved, it is copied under an auto name.
// Nothing is ever deleted here. A no-op when nothing was recorded.
void DuelLeft();

// Optional: the opponent's name for the NEXT recording's header and file name.
// Without it the name is taken from the LAN link on a best-effort basis.
void SetOpponentName(const std::string& name);

// ── The saved replays ────────────────────────────────────────────────────────

struct Entry {
    std::string path;        // replays/<file>.kdr
    std::string file;        // the file name alone
    std::string name;        // the file name without its extension: the saved name
    std::string date;        // "2026-11-27 14:03:22"
    std::string me;
    std::string opponent;
    bool        is_test  = false;
    int         role     = 0;     // 0 solo / 1 host / 2 guest when it was recorded
    bool        has_result = false;
    int         result   = 0;     // 1 / -1 / 0, valid when has_result
    int         turns    = 0;
    // How long it PLAYS, on the action-paced scale playback uses (a fixed beat
    // per action), not how long the duel took: idle time is not replayed.
    uint32_t    total_ms = 0;
    bool        is_last  = false;  // LastDuel.kdr / LastTestHand.kdr: pinned, never deleted
};

// The folder replays live in (relative to the working directory, like decks/).
const char* Dir();
// Every readable replay: LastDuel and LastTestHand first (is_last), then the
// named ones, newest first.
std::vector<Entry> List();
// Refuses the two Last* files.
bool Delete(const std::string& path);
// Give a replay another name (sanitised like SaveLastAs). Refused, with a
// sentence in *err, when the name is empty, reserved or already taken. For the
// two Last* files this makes a named COPY and leaves the original.
bool Rename(const std::string& path, const std::string& new_name, std::string* err = nullptr);
// Bumped whenever this game creates, saves, renames or deletes a replay file.
uint32_t Revision();
// A cheap fingerprint of the folder (file count, names, newest write time and
// sizes; no file is opened). A list is stale when this or Revision() changed.
uint64_t FolderStamp();

// ── Playback ─────────────────────────────────────────────────────────────────

// True from StartPlayback until StopPlayback. While it is true the engine
// reports itself as Solo to the screens (so nothing is pumped, sent, scored or
// recorded) and treats no prompt as the local player's.
bool Playing();

// Load `path` and put the engine into the guest mirror it describes. Call it
// where a duel is normally started (inside an App::RequestTransition action),
// then GoTo(Screen::Duel). Returns false, with a sentence in *err, if the file
// cannot be read or this build has no rules core to parse with.
bool StartPlayback(const std::string& path, std::string* err = nullptr);
// Leave replay mode and hand the engine back as it was found.
void StopPlayback();

// Once per rendered frame while playing (not behind the entry curtain): advance
// the replay clock, feed every line that has come due, and pump the engine.
void Tick(float dt);

bool     Paused();
void     SetPaused(bool paused);
int      Speed();                 // 1, 2 or 4
void     SetSpeed(int speed);
uint32_t ElapsedMs();
uint32_t TotalMs();
bool     Finished();              // every recorded line has been fed
// The header of the replay being played (empty Entry when none).
const Entry& Current();

// ── Stepping and seeking ─────────────────────────────────────────────────────
//
// The recorded lines are grouped into STEPS, one per player-meaningful action: a
// message buffer that carries a move, draw, summon, set, chain link, chain
// resolution, position change, attack, battle, damage, recovery, new turn, new
// phase or the win starts a new step, and every other line rides with the step
// in progress. The table is built once, when the replay is loaded.
//
// All five requests below are QUEUED and carried out by the next Tick, so they
// are safe to call from anywhere in a frame (the board is never rebuilt under
// code that is half way through drawing it).
int  StepCount();
// The step the playback is in (the one holding the last line fed); 0 at the start.
int  CurrentStep();
// Pause, then feed the rest of the current step — or the whole next one when the
// current one is complete — at once. The duel screen animates it as usual.
void StepForward();
// Pause, then go back to the end of the previous step. There is no rewind in the
// engine, so the mirror is rebuilt from the first line; see TakeSeekFlag.
void StepBack();
// Jump to the end of `step` (clamped), by the same rebuild. Does not pause.
void SeekToStep(int step);
// The step that was playing at `ms` on the recording's clock.
int  StepAtMs(uint32_t ms);
// True ONCE after a rebuild: the board on screen is a different one from last
// frame's, reached without any of the moves in between having been shown. The
// duel screen snaps its animation trackers to it instead of flying every card.
bool TakeSeekFlag();

// ── Which chair the replay is watched from ───────────────────────────────────
//
// The recording is the raw stream, with both players' cards in it; which hand is
// face-up is decided by the mirror's local seat. Switching rebuilds the mirror
// with the other seat (the other TEAM in a tag duel) at the same moment.
void SetViewOpponent(bool on);
bool ViewOpponent();
// False, with the reason in *why, when this replay has no other side to sit on.
bool CanViewOpponent(const char** why = nullptr);
// The player shown at the bottom of the board, and the one at the top, in the
// current view. Empty when no replay is playing.
const std::string& NearName();
const std::string& FarName();

} // namespace kaidan::replay
