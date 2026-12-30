#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// net/repo_sync.hpp  —  Auto-download friend/community card repos from GitHub.
//
// Reads repositories/sync.cfg (one line per repo: owner|repo|branch|folder) and,
// for each one, pulls the current file tree from GitHub's API and downloads any
// .cdb / .lua / card-art file (.png/.jpg/.jpeg/.bmp) / strings.conf that's new or
// changed (tracked via a small per-repo manifest of blob SHAs, so unchanged
// files aren't re-fetched every time). Files land in repositories/<folder>/...,
// which is exactly where card_db::Load(), the duel engine's script loader, the
// texture loader, AND strings::Init() all already scan — so a sync + a reload of
// those is all it takes for a friend's new/updated cards (art + archetype/
// setname strings included) to show up, no other wiring needed.
//
// Windows-only (uses WinHTTP, which ships with the OS — no extra dependency).
// Runs synchronously on a background thread; poll IsBusy()/TakeResult() from the
// UI thread to show progress without blocking rendering.
// ─────────────────────────────────────────────────────────────────────────────
#include <string>
#include <vector>
#include <cstdint>

namespace kaidan::net::repo_sync {

struct RepoConfig {
    std::string owner;    // GitHub user/org
    std::string repo;     // repository name
    std::string branch;   // branch to track (e.g. "main")
    std::string folder;   // destination under repositories/ (e.g. "spagroll")
    // Turned off in Settings: its files stay on disk, but the game neither syncs
    // nor loads them (cards, scripts, pictures, strings). Stored as a fifth
    // "|off" field in sync.cfg, so older builds simply ignore it.
    bool        enabled = true;
    // Checked for new and changed files when the game syncs. Turned off, the
    // repository keeps what it has downloaded (and stays loaded if enabled)
    // but is never updated. Stored as a "|noupdate" field after the folder (and
    // after "|off", when both apply); older builds ignore it.
    bool        auto_update = true;
};

// Reads repositories/sync.cfg. Missing file or unreadable lines are skipped
// silently (this is a best-effort convenience feature, not a hard requirement).
std::vector<RepoConfig> LoadConfig();
// Its name as the player sees it.
std::string DisplayName(const RepoConfig& rc);

// Adds a repo to repositories/sync.cfg (creating it if needed) and re-saves.
// Returns false if a repo with the same owner+repo already exists (no dupes).
bool AddRepoToConfig(const RepoConfig& rc);

// ── For the in-game repository manager (Settings → Advanced) ─────────────────
// What a player typed — a GitHub link ("https://github.com/owner/repo",
// ".../tree/branch") or plain "owner/repo" — as a config entry. The folder is
// the repository's name, made unique among those already tracked. False, with a
// reason, when it is not something that can be synced.
bool ParseRepoInput(const std::string& text, RepoConfig& out, std::string* error);
// Stop tracking a repository. With delete_files, its downloaded folder under
// repositories/ goes too. False when it was not in the list.
bool RemoveRepo(const std::string& folder, bool delete_files);
// A deleted repository whose folder Windows would not fully remove at the time
// (a file was open) is marked pending and never loaded. Call once at start-up,
// before anything reads repositories/, to finish those deletes.
void RetryPendingDeletes();
// Turn a tracked repository on or off (see RepoConfig::enabled). Queues a
// reload of everything the game reads from repositories/.
bool SetRepoEnabled(const std::string& folder, bool on);
// Turn a repository's auto-update on or off (see RepoConfig::auto_update).
// Nothing is reloaded: what is on disk is unchanged.
bool SetRepoAutoUpdate(const std::string& folder, bool on);
// True when `path` lies inside repositories/<folder>/ for a folder that is
// turned off. Every loader that walks repositories/ asks this. Thread-safe.
bool PathInDisabledRepo(const std::string& path);

// ── Individual card databases inside a repository ────────────────────────────
// Every .cdb in repositories/<folder>/ (searched recursively; the effect-text
// overlay "Kaidan-Text-Highlight.cdb" is not a card database and is left out),
// as paths relative to that folder with '/' separators, sorted.
std::vector<std::string> RepoCdbFiles(const std::string& folder);
// A single .cdb can be switched off while the rest of its repository stays on.
// Stored in sync.cfg as "!cdb|<folder>|<relative path>" lines, which older builds
// skip. Switching one queues the same reload as SetRepoEnabled.
bool CdbEnabled(const std::string& folder, const std::string& rel);
bool SetCdbEnabled(const std::string& folder, const std::string& rel, bool on);
// True when `path` is a .cdb that is switched off on its own. Thread-safe.
bool PathIsDisabledCdb(const std::string& path);

// The folders currently turned on — for a future check that two players in a
// room have the same card sources active.
std::vector<std::string> ActiveRepoFolders();
// One-shot: something changed which repositories are active; the app reloads
// the card database, strings, script index and picture index.
void RequestReload();
bool TakeReloadRequest();
// The results of the most recent finished sync (kept; TakeResult is the app's
// one-shot copy), and when it finished (seconds since the app started; < 0 =
// no sync has finished yet).

// One card a sync brought or changed, and what about it.
enum : uint8_t { kCardNew = 1, kCardText = 2, kCardStats = 4, kCardEffect = 8, kCardArt = 16, kCardCutIn = 32 };      // kCardCutIn: a cut-in of its own it did not have before
// was / now: the card as the database had it before and has it since, when that differs:
// name \x1f type,atk,def,level,race,attribute,setcode \x1f text (the numbers as stored).
struct CardChange { uint32_t id = 0; uint8_t what = 0; std::string name, was, now; };

struct SyncStats {
    std::string folder;
    std::string name;            // as the player sees it
    bool fresh = false;          // nothing of it was on disk before
    int  total = 0;              // cards in its databases, for a fresh one
    int  removed = 0;            // cards its databases no longer have
    std::vector<CardChange> cards;     // new and changed ones; empty for a fresh one
    int checked   = 0;   // .cdb/.lua files seen in the repo's tree
    int updated   = 0;   // files actually (re)downloaded this pass
    int failed    = 0;   // changed files that could not be fetched or written (retried next sync)
    bool ok       = false;
    std::string error;   // human-readable failure reason, if !ok
};

// Kicks off a sync of every repo in the config on a background thread. Safe to
// call again while already running — it's ignored (check IsBusy() first if you
// want to avoid that silently). Non-blocking.
void StartSyncAll();

// True while a background sync is in progress.
bool IsBusy();

// Once a sync finishes, this returns true ONE TIME with the results (one entry
// per repo attempted) and clears the pending result — call it every frame from
// the UI while IsBusy() was true, so you don't miss the completion.
bool TakeResult(std::vector<SyncStats>& out);

std::vector<SyncStats> LastResults();
double LastSyncTime();

// ── The standard repositories ────────────────────────────────────────────────
// The community card repositories most players use, offered by the first-launch
// prompt and its install page. Each installs WHOLE (the same as pasting its link
// into Settings -> Advanced -> Card Repositories); there is no picking parts.
struct StandardRepo {
    const char* name;      // what the player sees ("Spagrolls")
    RepoConfig  cfg;       // owner/repo/branch, and the folder it prefers
};
const std::vector<StandardRepo>& StandardRepos();
// True when owner/repo is in sync.cfg (turned on or off), case ignored.
bool IsTracked(const std::string& owner, const std::string& repo);
// True when every standard repository is tracked: the prompt is not shown.
bool AllStandardTracked();
// Standard repositories first, in StandardRepos() order; any others after them
// in the order sync.cfg has them. Only the order shown changes, not the file.
void SortStandardFirst(std::vector<RepoConfig>& repos);
// Adds standard repository i to sync.cfg (its preferred folder, or a free one
// when that is taken) and, with start_sync, starts a sync. False when it was
// already tracked. Installing several: add each with start_sync false, then
// StartSyncAll() once, so a single pass (and the download box) covers them all.
bool InstallStandard(size_t i, bool start_sync = true);

// ── Live progress, for the main menu's download box ──────────────────────────
// One row per repository in the running (or most recent) sync. `total` is the
// number of files this pass has to download, known once the repository's file
// list has arrived (`listed`); `done` counts those attempted. A repository with
// nothing new has total 0 and is finished almost at once.
struct Progress {
    std::string folder;
    std::string name;       // the standard name, else the repository's name
    int  done     = 0;
    int  total    = 0;
    bool listed   = false;  // the file list has arrived
    bool fresh    = false;  // nothing of it on this PC yet: a first download
    bool finished = false;
    bool ok       = false;
};
std::vector<Progress> SyncProgress();

} // namespace kaidan::net::repo_sync
