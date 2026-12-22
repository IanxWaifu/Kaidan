// ─────────────────────────────────────────────────────────────────────────────
// sfx.cpp  —  SDL_mixer-backed one-shot sound effects for duel actions
// ─────────────────────────────────────────────────────────────────────────────

#include "audio/sfx.hpp"
#include "audio/music.hpp"   // Duck: stingers dip the soundtrack
#include "duel_engine.hpp"   // engine::DebugLog

#include <SDL.h>
#include <SDL_mixer.h>
#if defined(KAIDAN_HAVE_WAVPACK)
#include <wavpack.h>
#endif

#include "prefs.hpp"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstdint>
#include <cstring>

namespace fs = std::filesystem;

namespace kaidan::sfx {

namespace {

const int kCount = (int)Id::COUNT;

Mix_Chunk* g_chunks[kCount] = { nullptr };
bool       g_enabled = true;
// Scratch mute for covered frames. Deliberately NOT in SaveSettings/LoadSettings:
// it is a property of what is on screen this instant, not a preference.
bool       g_suspended = false;
// MDuel SFX — method-specific summon stingers in place of specialsummon.wav.
// Off unless the saved settings say otherwise: this is an opt-in flourish, and
// a fresh install should sound like it always has.
bool       g_mduel   = false;
int        g_volume  = 50;     // 0..100 (default; overridden by saved settings)
// Curb SFX output hard so it sits at a comfortable level: at slider 50% the
// level matches what used to be ~10%. The slider still spans 0–100 — only the
// delivered gain is scaled (output = pct% of kMixCeil out of 128).
constexpr int kMixCeil = 8;
// ATOMIC: Init() now runs on the audio worker thread (music::InitWorker calls it
// once Mix_OpenAudio succeeds — SFX can't load before a device exists), while
// Play() is called from the main thread every frame. Publishing g_ready LAST, with
// release/acquire semantics, is what guarantees the main thread never sees
// g_ready==true before g_chunks[] is fully populated.
std::atomic<bool> g_ready{false};

// Map each Id to its file name stem (no folder, no extension). Order MUST match
// the enum. See LoadSfx for the extensions tried.
const char* FileName(Id id) {
    switch (id) {
        case Id::Activate:      return "activate";
        case Id::AddCounter:    return "addcounter";
        case Id::Attack:        return "attack";
        case Id::ChatMessage:   return "chatmessage";
        case Id::CoinFlip:      return "coinflip";
        case Id::Damage:        return "damage";
        case Id::Destroyed:     return "destroyed";
        case Id::DiceRoll:      return "diceroll";
        case Id::Draw:          return "draw";
        case Id::Equip:         return "equip";
        case Id::Flip:          return "flip";
        case Id::GainLp:        return "gainlp";
        case Id::NextTurn:      return "nextturn";
        case Id::Phase:         return "phase";
        case Id::PlayerEnter:   return "playerenter";
        case Id::RemoveCounter: return "removecounter";
        case Id::Set:           return "set";
        case Id::Shuffle:       return "shuffle";
        case Id::SpecialSummon: return "specialsummon";
        case Id::Summon:        return "summon";
        case Id::Negate:        return "negate";
        case Id::MduelFusion:   return "mduel_fusion";
        case Id::MduelSynchro:  return "mduel_synchro";
        case Id::MduelXyz:      return "mduel_xyz";
        case Id::MduelRitual:   return "mduel_ritual";
        case Id::MduelLink:     return "mduel_link";
        case Id::MduelPendulum: return "mduel_pendulum";
        case Id::UiHover:       return "uiswipe";
        case Id::UiClick:       return "uiclick";
        case Id::BuffStat:      return "buff_stat";
        case Id::DebuffStat:    return "debuff_stat";
        case Id::MduelLpRecovery:   return "mduel_lp_recovery";
        case Id::MduelAttackDamage: return "mduel_attack_damage";
        case Id::MduelEffectDamage: return "mduel_effect_damage";
        case Id::TokenSummon:       return "token_summon";
        case Id::RpsCardSlide:      return "rps_card_slide";
        case Id::RpsCardFlip:       return "rps_card_flip";
        case Id::RpsRockWin:        return "rps_rock_win";
        case Id::RpsScissorsWin:    return "rps_scissors_win";
        case Id::RpsPaperWin:       return "rps_paper_win";
        case Id::RpsRockTie:        return "rps_rock_tie";
        case Id::RpsScissorsTie:    return "rps_scissors_tie";
        case Id::RpsPaperTie:       return "rps_paper_tie";
        case Id::SelectShineLoop:   return "select_shine_loop";
        case Id::MduelCoinThrow:    return "mduel_coin_throw";
        case Id::MduelCoinHeads:    return "mduel_coin_heads";
        case Id::MduelCoinTails:    return "mduel_coin_tails";
        case Id::MduelDiceRoll:     return "mduel_dice_roll";
        case Id::MduelDiceResult:   return "mduel_dice_result";
        case Id::MduelChainFirst:   return "mduel_chain_sfx_1";
        case Id::MduelChainStack:   return "mduel_chain_sfx_2";
        case Id::MduelChainCard2:   return "mduel_chain_card_2";
        case Id::MduelChainCard3:   return "mduel_chain_card_3";
        case Id::MduelChainCard4:   return "mduel_chain_card_4";
        case Id::MduelResolve2:     return "mduel_chain_resolve_2";
        case Id::MduelResolve3:     return "mduel_chain_resolve_3";
        case Id::MduelToGrave:      return "mduel_to_grave";
        case Id::MduelToBanish:     return "mduel_to_banish";
        case Id::MduelReturnDeck:   return "mduel_return_deck";
        default:                return nullptr;
    }
}

// Audible length of each loaded chunk, in seconds (0 = missing / unmeasurable).
// Filled once in Init(); read by Duration().
float g_dur[kCount] = { 0.0f };

// Where a chunk stops being HEARD, as a fraction of its own peak. -20 dB.
//
// This is the single knob for anything paced off a cue, and it has to be
// RELATIVE, not an absolute sample value: a quietly-mastered .wav measured
// against a fixed floor would report almost no length at all.
//
// The number matters more than it looks. A designed one-shot decays for a long
// time below the level at which you'd still call it "playing" — the two stat
// cues peak at full scale, are down to a tenth of that by ~1.0 s, and then trail
// another second of decay you cannot hear over a duel. Measured to a near-noise
// floor they read as ~1.93 s and ~2.00 s, which is why the first cut of the stat
// roll crawled: it was pacing a count against a second of silence. At -20 dB
// they read ~1.01 s and ~1.08 s, which is where the sound actually stops.
//
// Raise it (0.20f → ~0.75 s / 0.81 s) for a snappier, tighter-than-the-sound
// finish; lower it (0.05f → ~1.25 s / 1.29 s) to let the count ride further
// into the decay.
constexpr float kAudibleFloorFrac = 0.10f;

// Measure how long a chunk actually SOUNDS: the offset of the last sample above
// kAudibleFloorFrac of that chunk's own peak. Mix_LoadWAV has already converted
// the file to the mixer's output format, so the sample rate and channel count
// come from Mix_QuerySpec rather than the .wav header.
//
// Falling back to the full length when the format isn't 16-bit signed is safe:
// it only ever over-estimates, which is the harmless direction.
float ChunkAudibleSeconds(Mix_Chunk* c) {
    if (!c || !c->abuf || c->alen == 0) return 0.0f;
    int    freq = 0, chans = 0;
    Uint16 fmt  = 0;
    if (!Mix_QuerySpec(&freq, &fmt, &chans)) return 0.0f;
    if (freq <= 0 || chans <= 0) return 0.0f;
    int bytes = (int)SDL_AUDIO_BITSIZE(fmt) / 8;
    if (bytes <= 0) return 0.0f;
    double full = (double)c->alen / (double)(freq * chans * bytes);
    if (fmt != AUDIO_S16SYS) return (float)full;

    const Sint16* s = (const Sint16*)c->abuf;
    size_t n = (size_t)c->alen / sizeof(Sint16);

    // Pass 1: the chunk's own peak. Pass 2: the last sample that clears the
    // floor derived from it. Two passes over a few hundred KB, once, at load.
    int peak = 0;
    for (size_t i = 0; i < n; ++i) {
        int v = (int)s[i];
        if (v < 0) v = -v;
        if (v > peak) peak = v;
    }
    if (peak <= 0) return (float)full;          // digital silence

    int floor_amp = (int)((float)peak * kAudibleFloorFrac);
    if (floor_amp < 8) floor_amp = 8;           // never chase dither

    size_t last = 0;
    for (size_t i = 0; i < n; ++i) {
        int v = (int)s[i];
        if (v < 0) v = -v;
        if (v > floor_amp) last = i;
    }
    if (last == 0) return (float)full;
    double sec = (double)(last + 1) / (double)chans / (double)freq;
    return (float)sec;
}

// The stinger for a summon method, or Id::COUNT when the method has none.
// Returning COUNT rather than SpecialSummon keeps the "is there a stinger?"
// question separate from the "what do we fall back to?" answer, so the caller
// can apply the same fallback for a missing kind and a failed-to-load chunk.
Id MduelIdFor(SummonKind k) {
    switch (k) {
        case SummonKind::Fusion:   return Id::MduelFusion;
        case SummonKind::Synchro:  return Id::MduelSynchro;
        case SummonKind::Xyz:      return Id::MduelXyz;
        case SummonKind::Ritual:   return Id::MduelRitual;
        case SummonKind::Link:     return Id::MduelLink;
        case SummonKind::Pendulum: return Id::MduelPendulum;
        case SummonKind::Generic:
        default:                   return Id::COUNT;
    }
}

// Which chunk a life-point cue ACTUALLY resolves to right now. Both PlayLpCue
// and LpCueDuration go through this one function so the sound that plays and the
// length the LP count-up is paced against can never disagree — including in the
// case that matters most, an install missing one of the MDuel .wavs, where the
// cue falls back to the vanilla chunk and the pacing has to fall back with it or
// the digits finish somewhere the ear doesn't expect.
//
// Reading g_chunks here without waiting on g_ready is the same benign race
// PlaySpecialSummon already runs: the array starts all-null, so the only thing a
// pre-Init caller can get is the vanilla answer, and Play/Duration each re-check
// g_ready before touching anything themselves.
Id LpCueChunk(LpCue kind) {
    if (g_mduel) {
        Id mid = Id::COUNT;
        switch (kind) {
            case LpCue::AttackDamage: mid = Id::MduelAttackDamage; break;
            case LpCue::EffectDamage: mid = Id::MduelEffectDamage; break;
            case LpCue::Recover:      mid = Id::MduelLpRecovery;   break;
        }
        if (mid != Id::COUNT && g_chunks[(int)mid]) return mid;
    }
    // Vanilla: exactly the two chunks the engine used to name at these sites.
    return (kind == LpCue::Recover) ? Id::GainLp : Id::Damage;
}

const char* SfxDir() { return "assets/audio/sfx"; }

// ── Persisted settings (sfx on/off + volume) ─────────────────────────────────
// Stored in the shared settings.cfg alongside music settings. We read/write only
// our two keys and leave any other lines untouched.
// configs/settings.cfg. Resolved once (prefs::ConfigPath migrates a legacy
// root-level settings.cfg into configs/ on first call, so saved volume/track
// choices survive the move). NOTE music and sfx deliberately SHARE this file.
const char* SettingsFile() {
    static const std::string p = prefs::ConfigPath("settings.cfg");
    return p.c_str();
}

void SaveSettings() {
    // Read existing lines, drop our keys, re-append them.
    std::vector<std::string> lines;
    {
        std::ifstream f(SettingsFile());
        std::string line;
        while (std::getline(f, line)) {
            if (line.rfind("sfx=", 0) == 0)        continue;
            if (line.rfind("sfxvolume=", 0) == 0)  continue;
            if (line.rfind("mduelsfx=", 0) == 0)   continue;
            lines.push_back(line);
        }
    }
    std::ofstream f(SettingsFile(), std::ios::out | std::ios::trunc);
    if (!f.is_open()) return;
    for (auto& l : lines) f << l << "\n";
    f << "sfx="       << (g_enabled ? 1 : 0) << "\n";
    f << "sfxvolume=" << g_volume << "\n";
    f << "mduelsfx="  << (g_mduel ? 1 : 0) << "\n";
}

void LoadSettings() {
    std::ifstream f(SettingsFile());
    if (!f.is_open()) return;
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "sfx") {
            g_enabled = (std::atoi(v.c_str()) != 0);
        } else if (k == "sfxvolume") {
            int val = std::atoi(v.c_str());
            if (val < 0) val = 0; if (val > 100) val = 100;
            g_volume = val;
        } else if (k == "mduelsfx") {
            g_mduel = (std::atoi(v.c_str()) != 0);
        }
    }
}

// Resolve a path relative to the executable as well as the CWD (matches how the
// music manager finds its folders regardless of where the game is launched).
// Returns "" when the file is in neither place.
std::string Resolve(const std::string& rel) {
    std::error_code ec;
    if (fs::exists(rel, ec)) return rel;
    // Try next to the executable.
    char* base = SDL_GetBasePath();
    if (base) {
        std::string p = std::string(base) + rel;
        SDL_free(base);
        if (fs::exists(p, ec)) return p;
    }
    return std::string();
}

// The formats a sound effect may be in, in the order they are looked for. The
// game ships its own effects as lossless WavPack (.wv, about half the size of
// the .wav files they were made from, sample for sample the same), and that is
// LAST on purpose: a player who drops in their own draw.wav, draw.ogg or
// draw.mp3 next to the shipped draw.wv gets theirs. Everything listed here is
// a format SDL_mixer can decode into a chunk in this build.
const char* const kSfxExts[] = { ".wav", ".ogg", ".mp3", ".aiff", ".aif", ".voc", ".wv" };

#if defined(KAIDAN_HAVE_WAVPACK)
// Decode a .wv file completely and hand it to SDL_mixer as a WAV in memory.
//
// SDL_mixer can open .wv itself, but only through its streaming decoder, and
// that path converts sample rates differently from its WAV loader: measured on
// the shipped 48 kHz effects against a 44.1 kHz device, it ran about 0.03%
// fast and dropped the last ~12 ms. Going through the WAV loader instead gives
// exactly the chunk the original .wav produced.
Mix_Chunk* LoadWavPack(const std::string& path) {
    char err[80] = {};
    WavpackContext* wpc = WavpackOpenFileInput(path.c_str(), err, OPEN_FILE_UTF8, 0);
    if (!wpc) return nullptr;
    const int      ch    = WavpackGetNumChannels(wpc);
    const int      bps   = WavpackGetBytesPerSample(wpc);
    const uint32_t rate  = WavpackGetSampleRate(wpc);
    const int64_t  total = WavpackGetNumSamples64(wpc);
    const bool     isf   = (WavpackGetMode(wpc) & MODE_FLOAT) != 0;
    if (ch < 1 || ch > 8 || bps < 1 || bps > 4 || total <= 0 || total > (int64_t)rate * 600 ||
        (isf && bps != 4)) {
        WavpackCloseFile(wpc);
        return nullptr;
    }
    std::vector<int32_t> s((size_t)total * ch);
    const uint32_t got = WavpackUnpackSamples(wpc, s.data(), (uint32_t)total);
    WavpackCloseFile(wpc);
    if (got != (uint32_t)total) return nullptr;

    // WavPack hands back every sample right-justified in an int32 (float
    // samples as their raw bits); a WAV stores them in `bps` little-endian
    // bytes, and 8-bit PCM is unsigned.
    const uint32_t data_bytes = (uint32_t)(s.size() * bps);
    std::vector<unsigned char> wav(44 + (size_t)data_bytes);
    auto u16 = [&](size_t at, uint32_t v) { wav[at] = (unsigned char)v; wav[at + 1] = (unsigned char)(v >> 8); };
    auto u32 = [&](size_t at, uint32_t v) { u16(at, v & 0xFFFF); u16(at + 2, v >> 16); };
    std::memcpy(&wav[0], "RIFF", 4);  u32(4, 36 + data_bytes);
    std::memcpy(&wav[8], "WAVEfmt ", 8); u32(16, 16);
    u16(20, isf ? 3 : 1);  u16(22, (uint32_t)ch);  u32(24, rate);
    u32(28, rate * (uint32_t)(ch * bps));  u16(32, (uint32_t)(ch * bps));  u16(34, (uint32_t)(bps * 8));
    std::memcpy(&wav[36], "data", 4); u32(40, data_bytes);
    unsigned char* o = &wav[44];
    for (int32_t v : s) {
        if (bps == 1) v += 128;
        for (int b = 0; b < bps; ++b) *o++ = (unsigned char)(v >> (8 * b));
    }
    return Mix_LoadWAV_RW(SDL_RWFromConstMem(wav.data(), (int)wav.size()), 1);
}
#endif

// Load the effect called `stem` from whichever supported file is there first.
// `found` gets the extension of the file used (nullptr when there was none).
Mix_Chunk* LoadSfx(const char* stem, const char*& found) {
    found = nullptr;
    for (const char* ext : kSfxExts) {
        const std::string path = Resolve(std::string(SfxDir()) + "/" + stem + ext);
        if (path.empty()) continue;
        found = ext;
#if defined(KAIDAN_HAVE_WAVPACK)
        if (std::strcmp(ext, ".wv") == 0) return LoadWavPack(path);
#endif
        return Mix_LoadWAV(path.c_str());   // nullptr if it cannot be decoded
    }
    return nullptr;                         // missing — the effect is simply silent
}

} // namespace

void Init() {
    LoadSettings();
    // SDL_mixer is already opened by music::Init(). Reserve enough channels so
    // several effects can overlap (e.g. summon + LP change).
    Mix_AllocateChannels(16);
    // One summary line, so a player who swapped in their own sounds can see in
    // the log which ones were picked up and which failed. KAIDAN_DEV_SFX_LOG
    // adds a line per sound with a checksum of the decoded audio, which is how
    // a re-encode is checked against the files it replaced.
    static const bool s_dev_log = std::getenv("KAIDAN_DEV_SFX_LOG") != nullptr;
    int n_shipped = 0, n_custom = 0;
    std::string missing, failed;
    size_t bytes = 0;
    for (int i = 0; i < kCount; ++i) {
        const char* stem = FileName((Id)i);
        const char* ext = nullptr;
        g_chunks[i] = stem ? LoadSfx(stem, ext) : nullptr;
        g_dur[i]    = ChunkAudibleSeconds(g_chunks[i]);
        if (!stem) continue;
        if (!ext)              missing += std::string(missing.empty() ? "" : ", ") + stem;
        else if (!g_chunks[i]) failed  += std::string(failed.empty()  ? "" : ", ") + stem + ext;
        else {
            (std::strcmp(ext, ".wv") == 0 ? n_shipped : n_custom)++;
            bytes += g_chunks[i]->alen;
        }
        if (s_dev_log && g_chunks[i]) {
            uint64_t h = 1469598103934665603ull;   // FNV-1a over the decoded chunk
            for (Uint32 k = 0; k < g_chunks[i]->alen; ++k) h = (h ^ g_chunks[i]->abuf[k]) * 1099511628211ull;
            engine::DebugLog("[sfx]   %s%s %u bytes fnv %016llx\n", stem, ext, (unsigned)g_chunks[i]->alen,
                             (unsigned long long)h);
        }
    }
    engine::DebugLog("[sfx] loaded %d shipped + %d custom sounds (%.1f MB decoded)%s%s%s%s\n",
                     n_shipped, n_custom, (double)bytes / (1024.0 * 1024.0),
                     missing.empty() ? "" : "; missing: ", missing.c_str(),
                     failed.empty() ? "" : "; failed to decode: ", failed.c_str());
    g_ready = true;
}

static void StopAllLoops();   // with the loops, below

void Shutdown() {
    StopAllLoops();
    for (int i = 0; i < kCount; ++i) {
        if (g_chunks[i]) { Mix_FreeChunk(g_chunks[i]); g_chunks[i] = nullptr; }
        g_dur[i] = 0.0f;
    }
    g_ready = false;
}

float Duration(Id id) {
    // NOTE: deliberately NOT gated on g_enabled. A caller pacing an animation
    // off this still wants the right timing when sound effects are muted.
    if (!g_ready) return 0.0f;
    int idx = (int)id;
    if (idx < 0 || idx >= kCount) return 0.0f;
    return g_dur[idx];
}

// The channel each looping effect is on, -1 when it is not playing.
static int g_loop_ch[kCount];
static bool g_loop_ch_init = false;

static int MixVol() {
    int vol = (g_volume <= 0) ? 0 : (g_volume * kMixCeil + 50) / 100;
    if (g_volume > 0 && vol < 1) vol = 1;
    if (vol < 0) vol = 0; if (vol > 128) vol = 128;
    return vol;
}

static void StopAllLoops() {
    if (!g_loop_ch_init) return;
    for (int i = 0; i < kCount; ++i) StopLoop((Id)i);
}

void RestartLoop(Id id) {
    if (!g_loop_ch_init) { for (int& c : g_loop_ch) c = -1; g_loop_ch_init = true; }
    if (!g_ready || !g_enabled || g_suspended) return;
    const int idx = (int)id;
    if (idx < 0 || idx >= kCount) return;
    Mix_Chunk* c = g_chunks[idx];
    if (!c) return;
    Mix_VolumeChunk(c, MixVol());
    int& ch = g_loop_ch[idx];
    int target = -1;                    // a free channel, unless it is already playing
    if (ch >= 0 && Mix_Playing(ch) && Mix_GetChunk(ch) == c) {
        Mix_HaltChannel(ch);            // back to the top, on the same channel
        target = ch;
    }
    ch = Mix_PlayChannel(target, c, -1);
}

void StopLoop(Id id, int fade_ms) {
    if (!g_loop_ch_init) return;
    const int idx = (int)id;
    if (idx < 0 || idx >= kCount) return;
    int& ch = g_loop_ch[idx];
    if (ch >= 0 && Mix_Playing(ch) && Mix_GetChunk(ch) == g_chunks[idx])
        Mix_FadeOutChannel(ch, fade_ms > 0 ? fade_ms : 1);
    ch = -1;
}

void Play(Id id) {
    // g_suspended is checked here rather than in each caller because there are
    // dozens of call sites across the engine and the duel screen, and every one
    // of them would have had to remember. One gate, and PlaySpecialSummon and
    // PlayLpCue inherit it for free by routing through this function.
    if (!g_ready || !g_enabled || g_suspended) return;
    int idx = (int)id;
    if (idx < 0 || idx >= kCount) return;
    Mix_Chunk* c = g_chunks[idx];
    if (!c) return;
    static const bool s_dev_log = std::getenv("KAIDAN_DEV_SFX_LOG") != nullptr;
    if (s_dev_log) engine::DebugLog("[sfx] play %s\n", FileName(id));
    // Map 0..100 → the curbed SDL_mixer scale, floored at 1 for any non-zero
    // slider position. Rounding was supposed to keep low values audible and
    // doesn't: kMixCeil is 8, so 6 * 8 + 50 = 98, which integer-divides to 0 —
    // the bottom six positions of the slider were silent rather than quiet.
    // Same arithmetic, same fix, same nine-level coarseness caveat as
    // music::MixVol(); see the long note there.
    Mix_VolumeChunk(c, MixVol());
    Mix_PlayChannel(-1, c, 0);   // first free channel, no loop
}

void PlaySpecialSummon(SummonKind kind) {
    // (A Pendulum Summon's beam between the scales is driven by the engine —
    // engine::PendulumAuraId — once per summon, not from this cue.)
    // Three ways to land on the generic cue, all of them deliberate: the setting
    // is off, the method has no stinger (a plain special summon by card effect),
    // or the stinger's .wav is missing from the install. The last one matters —
    // a half-populated assets folder should degrade to the old sound, never to
    // silence, because silence reads as a bug in the summon itself.
    if (g_mduel) {
        Id mid = MduelIdFor(kind);
        if (mid != Id::COUNT && g_chunks[(int)mid]) {
            Play(mid);
            if (g_enabled) music::Duck(1.5f);   // the soundtrack makes room for the stinger
            return;
        }
    }
    Play(Id::SpecialSummon);
}

void PlayLpCue(LpCue kind)      { Play(LpCueChunk(kind)); }
void PlayTossCue(TossCue kind) {
    Id mid = Id::COUNT, plain = Id::COUNT;
    switch (kind) {
        case TossCue::CoinThrow:  mid = Id::MduelCoinThrow; plain = Id::CoinFlip; break;
        case TossCue::CoinHeads:  mid = Id::MduelCoinHeads;  break;
        case TossCue::CoinTails:  mid = Id::MduelCoinTails;  break;
        case TossCue::DiceThrow:  mid = Id::MduelDiceRoll;  plain = Id::DiceRoll; break;
        case TossCue::DiceResult: mid = Id::MduelDiceResult; break;
    }
    Play(g_mduel && mid != Id::COUNT && g_chunks[(int)mid] ? mid : plain);   // COUNT plays nothing
}
void PlayChainCue(int link) { if (g_mduel) Play(link <= 1 ? Id::MduelChainFirst : Id::MduelChainStack); }
void PlayChainCardCue(int link) {
    if (g_mduel && link > 1) Play(link == 2 ? Id::MduelChainCard2 : link == 3 ? Id::MduelChainCard3 : Id::MduelChainCard4);
}
void PlayResolveCue(int links) {
    if (g_mduel && links > 1) Play(links == 2 ? Id::MduelResolve2 : Id::MduelResolve3);
}
void PlayLinkDoneCue(bool last) { if (g_mduel) Play(last ? Id::MduelResolve2 : Id::MduelChainStack); }
void PlayPileCue(bool banished) { if (g_mduel) Play(banished ? Id::MduelToBanish : Id::MduelToGrave); }
void PlayReturnCue() { if (g_mduel) Play(Id::MduelReturnDeck); }
float LpCueDuration(LpCue kind) { return Duration(LpCueChunk(kind)); }

void SetEnabled(bool on) {
    if (!on) StopAllLoops();
    g_enabled = on;
    SaveSettings();
}

void SetSuspended(bool suspended) {
    if (suspended) StopAllLoops();
    g_suspended = suspended;
}
bool Suspended()                  { return g_suspended; }
bool IsEnabled() { return g_enabled; }

void SetMduelEnabled(bool on) {
    g_mduel = on;
    SaveSettings();
}
bool MduelEnabled() { return g_mduel; }

void SetVolume(int pct) {
    if (pct < 0) pct = 0; if (pct > 100) pct = 100;
    g_volume = pct;
    SaveSettings();
}
int GetVolume() { return g_volume; }

// Sum of every loaded chunk's decoded PCM. Reads g_chunks only after the
// acquire on g_ready, for the same reason Play() does: the array is populated on
// the audio worker and publishing g_ready is what makes that write visible.
size_t MemoryBytes() {
    if (!g_ready.load(std::memory_order_acquire)) return 0;
    size_t total = 0;
    for (int i = 0; i < kCount; ++i)
        if (g_chunks[i]) total += (size_t)g_chunks[i]->alen;
    return total;
}

} // namespace kaidan::sfx
