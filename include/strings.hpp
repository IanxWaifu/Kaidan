// strings.hpp  —  game text / string database (EdoPro-style strings.conf + .cdb texts)
//
// Resolves the engine's string codes into displayable text so prompts can read
// "Select the card(s) to discard (2-2)" instead of nothing, and effect options
// show their real names instead of "Effect 1".
//
// Two kinds of text live here:
//   1. CONF strings  — parsed from strings.conf files:
//        !system <decimal>  <text>     system messages / HINTMSG ids
//        !setname <hex>      <text>     archetype (setcode) names
//        !counter <hex>      <text>     counter names
//      We load TWO of these: configs/strings.conf (the base engine strings) and
//      Expansions/strings.conf (custom-card strings). The expansions file is
//      loaded last so it can add to / override the base set.
//   2. CARD strings  — the per-card str1..str16 columns from the .cdb `texts`
//      table, used by card scripts via aux.Stringid(code, idx).
//
// The engine passes effect/hint text as a 64-bit `desc` value. Its encoding
// (matching EdoPro's aux.Stringid = code*0x100000 + idx) is:
//     code = desc >> 20
//     idx  = desc & 0xFFFFF
//   - code == 0  → `desc` is a system-string id            → GetSystem(desc)
//   - code != 0  → card `code`'s string number `idx`        → that card's str[idx]
// GetDesc() performs this decode.
#pragma once

#include <cstdint>
#include <string>

namespace kaidan::strings {

// Load every string source: configs/strings.conf, every strings.conf under
// Expansions/ and repositories/, and the effect-highlight overlays. (A card's
// own str1..str16 come from card_db::Text, read with the cards.) Missing files
// are skipped silently. Needs no card data, so it can run beside card_db::Load.
void Init();

// The same load, built on the calling (worker) thread into a separate set of
// tables that nothing reads yet; ApplyStaged() then swaps it in on the main
// thread in a moment. A repository change reloads strings this way, on the
// card reload's own thread, so the frame never waits for it. ApplyStaged
// returns false when nothing was staged.
void BuildStaged();
bool ApplyStaged();

// Parse a single strings.conf-format file (merges into the current tables).
void LoadConf(const std::string& path);

// Lookups. Each returns an empty string if the code is unknown.
std::string GetSystem(uint32_t id);       // !system <id>
std::string GetSetName(uint32_t code);    // !setname <hex>
std::string GetCounter(uint32_t code);    // !counter <hex>
std::string GetCardName(uint32_t code);   // texts.name for a passcode

// Resolve a 64-bit engine `desc` (system string OR card str[idx]) to text.
// Falls back to the card's name, then to an empty string, if nothing matches.
std::string GetDesc(uint64_t desc);

// Same decode as GetDesc(), but WITHOUT the "fall back to the card's name" step
// — this returns "" whenever the specific per-effect string simply isn't
// configured (a blank str[idx] slot in the .cdb, or an unconfigured system
// string id), even if a name fallback would otherwise produce text. Trimmed of
// surrounding whitespace, so a slot left holding only a stray space/newline
// (a common "left blank" artifact from .cdb editors) also reads as empty.
// Use this where the caller needs to know "was real per-effect text actually
// authored here" — e.g. deciding whether a menu button should show the card's
// own effect text or a generic "Use Effect"/"Activate" label instead.
std::string GetDescRaw(uint64_t desc);

// ── Effect-highlight overlay (Kaidan-Text-Highlight.cdb) ─────────────────────
// Resolve a `desc` against the OVERLAY databases: any file named
// "Kaidan-Text-Highlight.cdb" under Expansions/ or repositories/ (all of them
// are loaded; Expansions entries win over repositories on the same id/slot).
// Each row maps a card id to str1..str16 slots holding text COPIED VERBATIM
// from the card's printed text, aligned to the same aux.Stringid(code, n)
// numbering the card's script uses (slot n == str(n+1), same as GetDesc).
// The duel previewer prefers this text when picking the span to highlight, so
// ported cards whose real str1..16 are short labels ("Special Summon") can get
// exact-match highlight text WITHOUT touching their original .cdb at all.
// Returns "" when no overlay entry exists (caller falls back to GetDesc).
std::string GetHighlight(uint64_t desc);

} // namespace kaidan::strings
