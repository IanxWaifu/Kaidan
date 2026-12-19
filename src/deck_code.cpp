#include "deck_code.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

namespace kaidan::deck_code {

namespace {

constexpr const char* kPrefix  = "KD1";
constexpr uint8_t     kVersion = 1;
// Bounds on what a decoded code may claim. Generous for any real format; they
// only exist so a hostile or mangled code cannot ask for millions of cards.
constexpr uint32_t kMaxDistinct = 400;   // per section
constexpr uint32_t kMaxCopies   = 99;    // per card
constexpr size_t   kMaxCards    = 1000;  // whole deck

const char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

void PutVarint(std::vector<uint8_t>& out, uint64_t v) {
    while (v >= 0x80) { out.push_back((uint8_t)(v | 0x80)); v >>= 7; }
    out.push_back((uint8_t)v);
}

bool GetVarint(const std::vector<uint8_t>& in, size_t& pos, size_t end, uint64_t& v) {
    v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (pos >= end) return false;
        const uint8_t b = in[pos++];
        v |= (uint64_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) return true;
    }
    return false;
}

// 24-bit check value (FNV-1a folded). Not security — just "is this the code
// that was copied".
uint32_t Check24(const uint8_t* p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 16777619u; }
    return (h ^ (h >> 24)) & 0xFFFFFFu;
}

std::string ToBase64(const std::vector<uint8_t>& b) {
    std::string s;
    s.reserve((b.size() * 4 + 2) / 3);
    size_t i = 0;
    for (; i + 2 < b.size(); i += 3) {
        const uint32_t v = ((uint32_t)b[i] << 16) | ((uint32_t)b[i + 1] << 8) | b[i + 2];
        s += kAlphabet[(v >> 18) & 63]; s += kAlphabet[(v >> 12) & 63];
        s += kAlphabet[(v >> 6) & 63];  s += kAlphabet[v & 63];
    }
    if (i + 1 == b.size()) {
        const uint32_t v = (uint32_t)b[i] << 16;
        s += kAlphabet[(v >> 18) & 63]; s += kAlphabet[(v >> 12) & 63];
    } else if (i + 2 == b.size()) {
        const uint32_t v = ((uint32_t)b[i] << 16) | ((uint32_t)b[i + 1] << 8);
        s += kAlphabet[(v >> 18) & 63]; s += kAlphabet[(v >> 12) & 63];
        s += kAlphabet[(v >> 6) & 63];
    }
    return s;
}

int B64Val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-' || c == '+') return 62;     // '+' / '/' too, in case a chat app
    if (c == '_' || c == '/') return 63;     // or a person "fixes" the alphabet
    return -1;
}

bool FromBase64(const std::string& s, std::vector<uint8_t>& out) {
    out.clear();
    uint32_t acc = 0;
    int bits = 0;
    for (char c : s) {
        const int v = B64Val(c);
        if (v < 0) return false;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((uint8_t)((acc >> bits) & 0xFF));
        }
    }
    return true;
}

// Strip whitespace and anything a chat app wraps around a pasted code.
std::string Clean(const std::string& text) {
    std::string s;
    s.reserve(text.size());
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '`' || c == '"' || c == '\'')
            continue;
        s += c;
    }
    return s;
}

} // namespace

std::string Encode(const DeckData& deck) {
    std::vector<uint8_t> b;
    b.push_back(kVersion);
    const std::vector<uint32_t>* secs[3] = { &deck.main, &deck.extra, &deck.side };
    for (const auto* sec : secs) {
        std::map<uint32_t, uint32_t> counts;            // ascending id order
        for (uint32_t id : *sec) ++counts[id];
        PutVarint(b, counts.size());
        uint32_t prev = 0;
        for (const auto& [id, n] : counts) {
            const uint64_t delta = (uint64_t)(id - prev);
            prev = id;
            if (n >= 1 && n <= 3) {
                PutVarint(b, (delta << 2) | (uint64_t)(n - 1));
            } else {
                PutVarint(b, (delta << 2) | 3u);
                PutVarint(b, n);
            }
        }
    }
    const uint32_t chk = Check24(b.data(), b.size());
    b.push_back((uint8_t)(chk >> 16));
    b.push_back((uint8_t)(chk >> 8));
    b.push_back((uint8_t)chk);
    return std::string(kPrefix) + ToBase64(b);
}

bool LooksLikeCode(const std::string& text) {
    const std::string s = Clean(text);
    if (s.size() < 8 || s.compare(0, 3, kPrefix) != 0) return false;
    for (size_t i = 3; i < s.size(); ++i) if (B64Val(s[i]) < 0) return false;
    return true;
}

bool Decode(const std::string& text, DeckData& out, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    const std::string s = Clean(text);
    if (s.empty()) return fail("Paste a deck share code first.");
    if (s.compare(0, 3, kPrefix) != 0) return fail("That is not a Kaidan deck code (they start with KD1).");
    if (s.size() > 20000) return fail("That code is far too long to be a deck.");

    std::vector<uint8_t> b;
    if (!FromBase64(s.substr(3), b)) return fail("The code contains characters that do not belong in it.");
    if (b.size() < 1 + 3 + 3) return fail("The code is incomplete - check it was copied in full.");
    const size_t body = b.size() - 3;
    const uint32_t want = ((uint32_t)b[body] << 16) | ((uint32_t)b[body + 1] << 8) | b[body + 2];
    if (Check24(b.data(), body) != want)
        return fail("The code is damaged or incomplete - check it was copied in full.");
    if (b[0] != kVersion) return fail("This code was made by a newer version of Kaidan.");

    DeckData d;
    std::vector<uint32_t>* secs[3] = { &d.main, &d.extra, &d.side };
    size_t pos = 1, total = 0;
    for (auto* sec : secs) {
        uint64_t distinct = 0;
        if (!GetVarint(b, pos, body, distinct) || distinct > kMaxDistinct)
            return fail("The code is damaged - its card list does not read correctly.");
        uint64_t prev = 0;
        for (uint64_t k = 0; k < distinct; ++k) {
            uint64_t v = 0;
            if (!GetVarint(b, pos, body, v)) return fail("The code is damaged - it ends part-way through a card.");
            uint64_t copies = (v & 3u) + 1;
            const uint64_t delta = v >> 2;
            if (copies == 4) {
                if (!GetVarint(b, pos, body, copies)) return fail("The code is damaged - it ends part-way through a card.");
            }
            if (k > 0 && delta == 0) return fail("The code is damaged - it lists a card twice.");
            const uint64_t id = prev + delta;
            if (id == 0 || id > 0xFFFFFFFFull) return fail("The code is damaged - it names an impossible card.");
            if (copies < 1 || copies > kMaxCopies) return fail("The code is damaged - it asks for an impossible number of copies.");
            prev = id;
            total += (size_t)copies;
            if (total > kMaxCards) return fail("That code holds far more cards than any deck.");
            for (uint64_t c = 0; c < copies; ++c) sec->push_back((uint32_t)id);
        }
    }
    if (pos != body) return fail("The code is damaged - it has extra data at the end.");
    if (total == 0) return fail("That code is for an empty deck.");
    out = std::move(d);
    return true;
}

} // namespace kaidan::deck_code
