#pragma once
// ── Updates ──────────────────────────────────────────────────────────────────
// How an installed game moves to a newer release without the full installer.
//
//   1. Check   — fetch the newest release's manifest.txt and verify its
//                signature against the public key built into the game. An
//                unsigned or wrongly signed manifest is ignored outright.
//   2. Download— the update packs (.kpk) between this version and the newest,
//                each checked against the SHA-256 the signed manifest gives.
//   3. Stage   — unpack them into update/staging/, checking every file again.
//   4. Apply   — at the next start, before anything is loaded: the staged files
//                replace the old ones (the running .exe/.dlls are renamed aside,
//                which Windows allows), and the new game is started.
//
// A file the player changed themselves (a card edited in the card editor) is
// copied to update/backup-<version>/ before an update overwrites it.
// Everything runs on a worker thread; the screens only read State().

#include <string>

namespace kaidan::updater {

enum class Phase {
    Idle,          // nothing asked yet
    Checking,
    UpToDate,
    Available,     // a newer version exists and can be patched to
    NeedsInstaller,// a newer version exists but is too far ahead to patch
    Downloading,
    Ready,         // downloaded and staged: restart to apply
    Error
};

struct Status {
    Phase       phase = Phase::Idle;
    std::string latest;        // newest version, when known
    std::string notes;         // its one-line release note
    long long   bytes_total = 0;
    long long   bytes_done  = 0;
    std::string error;         // when phase == Error
};

const char* CurrentVersion();

// Background work. Safe to call any time; a call while busy is ignored.
void StartCheck();
void StartDownload();      // only from Phase::Available
Status State();

// Call FIRST in main(), once the working directory is the game folder. When a
// staged update is waiting it is applied and the updated game is launched, and
// this returns true — the caller must exit at once. Also tidies up after the
// last update (the renamed-aside old binaries).
bool ApplyPendingAtStartup();

// "Restart to update": start a fresh copy of the game (which applies the update
// as it starts) — the caller then quits.
bool RestartToApply();

// Preference: check automatically when the game starts (default on).
bool AutoCheck();
void SetAutoCheck(bool on);

} // namespace kaidan::updater
