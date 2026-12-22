#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// sfx.hpp  —  Sound-effect manager (SDL_mixer chunks).
//
// Short one-shot sounds tied to duel actions (summon, set, draw, activate, …),
// mirroring EdoPro's audio feedback. Each effect is a file in assets/audio/sfx/
// (.wav, .ogg, .mp3, .aiff, .voc, or the shipped lossless .wv).
// Played on SDL_mixer channels, independent of the background music volume.
// ─────────────────────────────────────────────────────────────────────────────

#include <cstddef>   // size_t — MemoryBytes

namespace kaidan::sfx {

// Logical sound effects. Each maps to a <name>.<ext> in assets/audio/sfx/.
enum class Id {
    Activate,        // activate a card / effect
    AddCounter,
    Attack,
    ChatMessage,
    CoinFlip,
    Damage,
    Destroyed,
    DiceRoll,
    Draw,
    Equip,
    Flip,            // flip summon / face-down flips face-up
    GainLp,
    NextTurn,        // turn change
    Phase,           // phase change
    PlayerEnter,
    RemoveCounter,
    Set,             // set a monster / spell / trap face-down
    Shuffle,
    SpecialSummon,
    Summon,          // normal summon
    Negate,          // a card's effects get negated (disabled) — spark
    // ── MDuel special-summon stingers ────────────────────────────────────────
    // Method-specific summon cues. These stand in for SpecialSummon when the
    // "MDuel SFX" setting is on; when it's off they're loaded but never played,
    // which costs six chunks of RAM and keeps the toggle instant either way.
    MduelFusion,
    MduelSynchro,
    MduelXyz,
    MduelRitual,
    MduelLink,
    MduelPendulum,
    // ── UI feedback (home screen menu) ───────────────────────────────────────
    // These are the only two entries that aren't tied to a duel action. They're
    // loaded by the same Init() as everything else, so they inherit the master
    // SFX toggle and the volume slider for free — which is the behaviour you
    // want: someone who turns sound effects off means all of them.
    UiHover,         // cursor moves ONTO a menu option (hover-enter edge only)
    UiClick,         // a menu option is clicked
    // ── Stat changes (field ATK/DEF roll) ────────────────────────────────────
    // Played once per burst while a monster's ATK/DEF counts toward its new
    // value. The COUNT ANIMATION IS PACED FROM THESE FILES (see Duration), so
    // dropping in a longer or shorter .wav re-times the roll automatically —
    // there is no duration constant to keep in sync.
    BuffStat,        // a stat went UP
    DebuffStat,      // a stat went DOWN
    // ── MDuel life-point cues ────────────────────────────────────────────────
    // Like the summon stingers above, these only ever sound with the "MDuel SFX"
    // setting ON; with it off the LP cues are exactly what they always were
    // (Damage / GainLp). They're split three ways because Master Duel splits
    // them three ways — being hit by an attack, being burned or paying a cost,
    // and gaining life are three different events and shouldn't share a sound.
    //
    // The LP COUNT ANIMATION IS PACED FROM THESE FILES, same as BuffStat above
    // (see Duration and LpCueDuration). All three carry a silent tail — 0.50 s
    // on attack damage, 0.65 s on effect damage, 1.01 s on recovery — which is
    // why the pacing goes through the measured audible span and never through
    // the file length.
    MduelLpRecovery,   // a player GAINED life points
    MduelAttackDamage, // damage from an attack, including a direct attack
    MduelEffectDamage, // burn damage, or life paid as an activation cost
    // ── Token creation ───────────────────────────────────────────────────────
    // A token is created in its zone rather than moved into it, and the duel
    // screen now shows that literally — it materialises in place instead of
    // flying out of a hand it was never in. This is the cue for that moment.
    // Not gated on the MDuel toggle: it is the ONLY sound a token creation makes,
    // so gating it would mean silence for a visible board change.
    TokenSummon,
    // (There is deliberately no "card lands in a zone" sound. A synthesised tap
    // and thump were tried on the frame a flying card touched down and removed:
    // the summon / set cues already say it, and the extra slap was disliked.)
    // ── Rock-paper-scissors: The Clash ───────────────────────────────────────
    // The pre-duel roll's reveal: a slide as the cards come in, a flip as both
    // turn, then ONE outcome sound at contact (no separate hit or jingle).
    // Timed by rps::clash::Cues, which owns the animation's timeline, so sound
    // and motion cannot drift apart.
    RpsCardSlide,
    RpsCardFlip,
    RpsRockWin,      // the winner's hand: rock beats scissors
    RpsScissorsWin,  //                   scissors beats paper
    RpsPaperWin,     //                   paper beats rock
    RpsRockTie,      // both threw the same
    RpsScissorsTie,
    RpsPaperTie,
    // ── Picking summon materials ─────────────────────────────────────────────
    // A seamless loop that runs while materials are being chosen: restarted
    // from the top by each new pick, stopped when the selection ends (the
    // summon begins, or it is cancelled). Played with RestartLoop / StopLoop.
    SelectShineLoop,
    // ── Coins and dice (MDuel) ───────────────────────────────────────────────
    // Played by the throw itself (dfx::DrawToss), whose bounces are timed to the
    // hits in these files. With MDuel SFX off: CoinFlip / DiceRoll, as ever.
    MduelCoinThrow,
    MduelCoinHeads,
    MduelCoinTails,
    MduelDiceRoll,
    MduelDiceResult,
    // ── The chain (MDuel) ────────────────────────────────────────────────────
    // A rattle on the heels of every Activate, as the link takes its number: one
    // sound for Chain Link 1, another for every link after it.
    MduelChainFirst,
    MduelChainStack,
    // The link's card landing on the stack at the side: Chain Link 2, 3, and 4 or more.
    MduelChainCard2,
    MduelChainCard3,
    MduelChainCard4,
    // The word RESOLVE, as a chain of 2, or of 3 or more, links starts to resolve.
    MduelResolve2,
    MduelResolve3,
    // Cards drawn into the Graveyard, or into the banished pile.
    MduelToGrave,
    MduelToBanish,
    MduelReturnDeck,   // back into the Deck or Extra Deck
    COUNT
};

// How a monster arrived, for the purpose of picking a summon cue. Deliberately
// SEPARATE from duel_engine's SummonKindFromType, which drives the summon bloom
// COLOUR — that mapping has no Pendulum entry on purpose and must not gain one.
enum class SummonKind {
    Generic,    // plain special summon: no dedicated stinger, use SpecialSummon
    Fusion,
    Synchro,
    Xyz,
    Ritual,
    Link,
    Pendulum
};

// Why a player's life total moved. Damage is split by SOURCE rather than by
// amount because that's the only thing that distinguishes the two damage cues:
// 3000 off the top from a Blue-Eyes swinging in and 3000 off the top from a
// burn effect are the same number and want different sounds.
enum class LpCue {
    AttackDamage,   // battle damage, or a direct attack
    EffectDamage,   // burn / effect damage, or life paid as an activation cost
    Recover         // life points gained
};

// Load all sound effects from assets/audio/sfx/. SDL_mixer must already be
// initialised (music::Init does this). Safe to call once at startup.
void Init();

// Free all loaded chunks. Call at exit (before music::Shutdown).
void Shutdown();

// Play a one-shot effect (no-op if SFX disabled or the file is missing).
void Play(Id id);

// A looping effect: RestartLoop starts `id` from its beginning on a loop (if it
// is already playing, it cuts back to the top), StopLoop fades it out. One
// instance per id. Gated like Play(); muting or suspending effects stops it.
void RestartLoop(Id id);
void StopLoop(Id id, int fade_ms = 150);   // fade_ms: how long it takes to die away

// Play the cue for a special summon of the given method. With MDuel SFX off
// (the default) this is exactly Play(Id::SpecialSummon) no matter the kind, so
// the vanilla soundscape is bit-for-bit unchanged. With it on, a kind that has
// a stinger plays that instead; Generic — and any kind whose .wav failed to
// load — still falls back to SpecialSummon rather than going silent.
void PlaySpecialSummon(SummonKind kind);

// Play the cue for a life-point change. Same contract as PlaySpecialSummon:
// with MDuel SFX off this is exactly the old Play(Id::Damage) / Play(Id::GainLp)
// the engine used to call at these sites, so the vanilla soundscape is unchanged
// down to which chunk gets mixed. With it on, each kind gets its own cue — and a
// kind whose .wav is missing from the install still falls back to the vanilla
// one rather than going silent, because silence at these moments reads as the LP
// change itself having failed.
void PlayLpCue(LpCue kind);

// A coin or dice throw, and what it came to. The results only have a sound of their own
// with MDuel SFX on; the throws fall back to CoinFlip / DiceRoll.
enum class TossCue { CoinThrow, CoinHeads, CoinTails, DiceThrow, DiceResult };
void PlayTossCue(TossCue kind);

// A link takes its number on the chain. Silent with MDuel SFX off.
void PlayChainCue(int link);
// Its card lands on the stack at the side. The first has no sound of its own.
void PlayChainCardCue(int link);
// The word RESOLVE, once for the whole chain. `links` = how long the chain is.
void PlayResolveCue(int links);
// A link has resolved and its card at the side goes to light. `last` = Chain Link 1, the
// one that ends the chain. Shares the sounds of the rattle and of the two-link RESOLVE.
void PlayLinkDoneCue(bool last);
// A card, or a group of them, is taken in by the Graveyard or the banished pile. It swells
// for a while first, so start it that long before they arrive. The banished pile's is made
// from the Graveyard's by tools/audio/make_banish.py, and draws in for longer.
constexpr float kGraveCueSwell = 0.26f, kBanishCueSwell = 0.46f;
void PlayPileCue(bool banished);
// The same for cards put back into the Deck. It is the Graveyard's, quicker and softer, closing on a
// card tap (tools/audio/rework_return.py).
constexpr float kReturnCueSwell = 0.27f;
void PlayReturnCue();

// Audible length, in seconds, of the cue PlayLpCue(kind) would actually play
// right now — which depends on the MDuel toggle, so this must be asked rather
// than derived from the kind alone. This is what the duel screen paces its LP
// count-up against. Returns 0 if that cue is missing or unmeasurable.
float LpCueDuration(LpCue kind);

// Master on/off for sound effects.
void SetEnabled(bool on);
bool IsEnabled();

// Scratch mute, held for as long as something is covering the screen.
//
// Distinct from SetEnabled on purpose, and NOT interchangeable with it: that one
// is the player's own choice and writes configs/settings.cfg every time it moves,
// so borrowing it to silence half a second of a transition would rewrite their
// settings file twice per screen change and — if the app died in between — leave
// their SFX switched off with no explanation. This one is pure memory and is
// never persisted.
//
// It exists because a cue played into a black screen is worse than no cue: the
// duel's opening fanfare, the shuffle, and the deal all used to fire while the
// transition curtain was still fully opaque, so the player heard the duel start
// and then watched it appear already underway. Suspending across the curtain
// moves those sounds to the moment there is something to hear them against.
//
// Asserted by LEVEL from App::UpdateTransition, once per presented frame — the
// same stuck-proof discipline as engine::SetChainHold. Nothing edge-driven, so a
// dropped frame, an alt-tab, or an aborted transition cannot strand it on.
void SetSuspended(bool suspended);
bool Suspended();

// MDuel SFX: swap the method-specific summon stingers in for the generic one.
// Off by default; persisted to configs/settings.cfg the moment it's changed, so
// the choice survives a restart without the caller doing anything.
void SetMduelEnabled(bool on);
bool MduelEnabled();

// How long this effect actually SOUNDS, in seconds — measured from the loaded
// chunk, not hard-coded, so swapping the .wav is enough to re-time anything
// driven by it. This is the AUDIBLE span — up to the last sample within 20 dB
// of the chunk's own peak — deliberately NOT the file length and not the last
// non-zero sample either. These files carry roughly a second of decay below the
// level you'd still call "playing"; an animation stretched over that tail is
// still visibly moving long after the sound has gone. Returns 0 when the effect
// is missing or couldn't be measured — callers should have a fallback.
float Duration(Id id);

// Volume 0..100 (independent of music volume).
void SetVolume(int pct);
int  GetVolume();

// Total decoded PCM bytes held by the loaded one-shots.
//
// Mix_LoadWAV converts every file to the mixer's output format and keeps it in
// RAM for the life of the process, so a folder of long .wav cues is a fixed
// resident cost that no texture number will ever show. Reported in the [perf]
// mem line so it can be ruled in or out with a measurement.
size_t MemoryBytes();

} // namespace kaidan::sfx
