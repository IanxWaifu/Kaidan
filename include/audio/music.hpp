#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// music.hpp  —  Background music manager (SDL_mixer).
//
// Three playlists, one per screen group:
//   Menu      → Main Menu + Multiplayer + LAN  (shared; no restart between them)
//   DeckEdit  → Deck Editor
//   TestDuel  → DEPRECATED alias of Duel (test duels use the duel playlist)
//   Duel      → regular Dueling
//
// ── LIBRARY + MEMBERSHIP ─────────────────────────────────────────────────────
// A playlist used to BE its folder: assets/audio/music/menu was the menu list,
// full stop. Putting a song in two places meant putting the FILE in two places,
// which is why menu/ and deckedit/ shipped as near-duplicate folders — the same
// songs, stored twice, scanned twice, held in memory twice.
//
// Now the three folders are scanned into ONE deduplicated LIBRARY (deduped by
// filename stem, so a song sitting in both menu/ and deckedit/ becomes a single
// library entry pointing at one file), and each group holds a MEMBERSHIP list of
// library indices. A song can belong to any number of groups at once, and which
// groups it belongs to is a user choice rather than a fact about the filesystem.
//
// First run reproduces the old behaviour exactly: each group is seeded with
// every library entry that was found in THAT group's folder, so a song present
// in both menu/ and deckedit/ is seeded into both. Nothing about what plays
// changes until the arranger is touched. The membership lists are then persisted
// under tracks_menu / tracks_deckedit / tracks_duel on the very first launch,
// before the arranger is ever opened; once those keys exist they are
// authoritative and the folders only supply files, not playlists. Deleting a
// duplicate audio file afterwards is therefore safe and loses nothing.
//
// One thing the folders keep: DROPPING IN A NEW SONG STILL WORKS. A companion
// key, songs_seen, records every name the library has ever held, so a file that
// appears in menu/ and isn't in that ledger is understood as newly added and
// joins the Menu group automatically — while a song that IS in the ledger and
// absent from a group's list stays out, because that absence was a choice.
//
// Playback is either RANDOM (no-repeat until the cycle exhausts) or SEQUENTIAL,
// controlled by a persisted "randomized" flag (defaults ON). Individual tracks
// can be enabled/disabled and a specific track can be started on demand — both
// surfaced in the Settings overlay's "Arrange Soundtracks" panel. All of these
// choices persist in settings.cfg so they survive a relaunch.
// ─────────────────────────────────────────────────────────────────────────────

#include <string>
#include <vector>

namespace kaidan::music {

// TestDuel is kept only as a back-compat alias — it maps to the Duel playlist.
enum class Group { None, Menu, DeckEdit, TestDuel, Duel };

// Initialise SDL_mixer and scan the music folders. Safe to call once at startup.
// Returns false if audio couldn't be opened (game still runs, just silent).
bool Init();

// Wait for the audio start-up worker to finish (it is what loads the sound
// effects). Call before sfx::Shutdown at exit, so effects cannot load AFTER
// their own shutdown and stay allocated.
void WaitForInit();
// Shut down SDL_mixer. Call at exit.
void Shutdown();

// Switch the active playlist. If 'g' is already active, does nothing (so moving
// between Main Menu / Multiplayer / LAN keeps the same song playing).
// Starts a track if music is enabled and the group changed.
void SetGroup(Group g);

// Call once per frame. Detects track-end and advances to the next track.
void Update();

// Master on/off. Disabling stops playback; enabling (re)starts the active group.
void SetEnabled(bool on);
bool IsEnabled();

// Volume 0..100 (mapped internally to SDL_mixer's 0..128, then curbed).
void SetVolume(int pct);
int  GetVolume();

// Dip the music under a big sound for `seconds`, then let it swell back. The
// summon stingers call this so they land on top of the soundtrack rather than
// competing with it. Safe to call before audio is ready (it does nothing).
void Duck(float seconds);

// ── Soundtrack arrangement (used by the Settings overlay) ────────────────────

// Selectable groups in the UI and their display labels.
//   0 → Menu     "Main Screens"
//   1 → DeckEdit "Deck Edit"
//   2 → Duel "Dueling"
//   3 → Duel     "Regular Dueling"
int         GroupCount();
const char* GroupLabel(int gi);     // gi in [0, GroupCount)
Group       GroupAt(int gi);

// Tracks within a group. `i` is a position in the group's MEMBERSHIP list, not
// a library index — these four signatures are unchanged from the folder-bound
// version so existing callers keep working.
int         TrackCount(Group g);
const char* TrackName(Group g, int i);   // display name (filename, no extension)
bool        IsTrackEnabled(Group g, int i);
void        SetTrackEnabled(Group g, int i, bool on);

// ── The library ──────────────────────────────────────────────────────────────
// Every distinct song found across all three folders, sorted by name. This is
// the pool the arranger drags FROM; a library entry may appear in zero, one or
// all three groups.
int         LibraryCount();
const char* LibraryName(int lib);            // "" if out of range

// Which library entry a group slot refers to, or -1. Lets the UI carry a stable
// identity in a drag payload instead of a per-group row number.
int         TrackLibraryIndex(Group g, int i);

// Is this library entry already in this group? (Used to grey out a drag source
// and to make a drop idempotent.)
bool        GroupHasTrack(Group g, int lib);

// Membership editing. Adding is a COPY, not a move — the song stays wherever
// else it already is, which is exactly what "Main Screens and Deck Edit share a
// soundtrack" means. Adding a library entry a group already has is a no-op.
// Both persist immediately.
void        AddTrackToGroup(Group g, int lib);
void        RemoveTrackFromGroup(Group g, int i);   // by membership position

// Reorder within a group (drag a row above/below its neighbours). Sequential
// playback follows this order.
void        MoveTrackInGroup(Group g, int from, int to);

// Randomized vs sequential playback (persisted; defaults ON at first launch).
bool        IsRandomized();
void        SetRandomized(bool on);

// Immediately play a specific track (also makes its group the active one).
void        PlayTrack(Group g, int i);

// The track index currently playing in a group, or -1. Lets the UI highlight it.
int         CurrentTrack(Group g);

} // namespace kaidan::music
