#include "ui/foils.hpp"
#include "ui/textures.hpp"
#include "../screens/screen_duel_zonefx.hpp"   // Multiply / Additive draw callbacks

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>

namespace kaidan::foils {

namespace {

std::vector<Foil> g_list;
bool g_loaded = false;

std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
}

// Same roots FindUIFile in textures.cpp searches: the working directory first,
// then next to the executable.
bool OpenCfg(std::ifstream& f) {
    f.open("assets/ui/foils/foils.cfg");
    if (f.is_open()) return true;
    if (char* base = SDL_GetBasePath()) {
        f.open(std::string(base) + "assets/ui/foils/foils.cfg");
        SDL_free(base);
    }
    return f.is_open();
}

void Load() {
    g_loaded = true;
    std::ifstream f;
    if (!OpenCfg(f)) return;
    std::string line;
    while (std::getline(f, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> part;
        size_t p = 0;
        for (;;) {
            size_t q = line.find('|', p);
            part.push_back(Trim(line.substr(p, q == std::string::npos ? std::string::npos : q - p)));
            if (q == std::string::npos) break;
            p = q + 1;
        }
        if (part[0].empty()) continue;
        Foil fo;
        fo.key  = part[0];
        fo.name = part.size() > 1 && !part[1].empty() ? part[1] : part[0];
        if (part.size() > 2) {
            if (part[2] == "add")       fo.mode = Mode::Add;
            else if (part[2] == "over") fo.mode = Mode::Over;
        }
        if (part.size() > 3) fo.strength = (float)std::atof(part[3].c_str());
        if (part.size() > 4) fo.glint    = (float)std::atof(part[4].c_str());
        // Optional motion columns; lines written before they existed keep the
        // default pulse and no gloss.
        if (part.size() > 5 && !part[5].empty()) fo.pulse = (float)std::atof(part[5].c_str());
        if (part.size() > 6 && !part[6].empty()) fo.gloss = (float)std::atof(part[6].c_str());
        if (Find(fo.key) == 0) g_list.push_back(fo);
    }
}

ImU32 Grey(float k) {
    k = k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
    const int v = (int)(k * 255.0f + 0.5f);
    return IM_COL32(v, v, v, v);
}

ImU32 White(float a) {
    a = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
    return IM_COL32(255, 255, 255, (int)(a * 255.0f + 0.5f));
}

ImU32 Tint(int r, int g, int b, float a) {
    a = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
    return IM_COL32(r, g, b, (int)(a * 255.0f + 0.5f));
}

// ── Motion ───────────────────────────────────────────────────────────────────
// A face is drawn by AddImageQuad as two flat triangles split along a-c, so the
// sheet is affine on each half and NOT bilinear over the whole quad. Anything
// laid on top of it has to be cut along that same diagonal and placed with the
// same two affine maps, or on a tilted duel card its glyphs would slide off the
// glyphs underneath. (s, t) is the card's own square: s runs a->b, t runs a->d.
struct QuadMap {
    ImVec2 p[4], uv[4];
    static ImVec2 Aff(const ImVec2 q[4], float s, float t) {
        if (s >= t)   // a-b-c half
            return ImVec2(q[0].x + (q[1].x - q[0].x) * s + (q[2].x - q[1].x) * t,
                          q[0].y + (q[1].y - q[0].y) * s + (q[2].y - q[1].y) * t);
        return ImVec2(q[0].x + (q[2].x - q[3].x) * s + (q[3].x - q[0].x) * t,   // a-c-d half
                      q[0].y + (q[2].y - q[3].y) * s + (q[3].y - q[0].y) * t);
    }
    void Vtx(ImDrawList* dl, float s, float t, ImU32 col) const {
        dl->PrimWriteVtx(Aff(p, s, t), Aff(uv, s, t), col);
    }
};

// Soft bump, 1 at x = 0 and 0 from |x| >= 1 on, flat at both ends.
float Bump(float x) {
    x = std::fabs(x);
    if (x >= 1.0f) return 0.0f;
    const float k = 1.0f - x * x;
    return k * k;
}

// The pulse band: a short bright front and a longer tail behind it, as if a
// light were passing over the card. Widths are fractions of the sweep, which
// runs from the top-left corner (u = 0) to the bottom-right one (u = 1).
constexpr float kLead = 0.08f, kTail = 0.24f;
float Band(float dt) { return dt >= 0.0f ? Bump(dt / kLead) : Bump(dt / kTail); }

// Sample points across the band, as fractions of the lead (positive) or tail
// (negative) width. The band is only drawn as rows between these, so the
// spacing is tighter near the peak where the profile bends most.
constexpr float kBandAt[] = { -1.0f, -0.78f, -0.58f, -0.40f, -0.25f, -0.12f, 0.0f,
                              0.35f, 0.68f, 1.0f };

// Per-foil offset into the cycle, from the key, so a duel with several sheets
// does not have every card pulse in lockstep.
float Phase01(const std::string& key) {
    uint32_t h = 2166136261u;
    for (char ch : key) { h ^= (uint8_t)ch; h *= 16777619u; }
    return (float)(h % 1000u) / 1000.0f;
}

// Pulse timing: one pass every kPulsePeriod seconds, taking kPulseTravel of
// them to cross the card, still in between.
constexpr float kPulsePeriod = 3.8f, kPulseTravel = 1.15f;
// Gloss: much slower, and on the diagonal.
constexpr float kGlossPeriod = 7.0f, kGlossTravel = 2.6f, kGlossHalf = 0.34f;

// Where the band's peak is along the sweep (u), or a value off the card when no
// pass is under way. Eased slightly so the light leaves the corner a little slower
// than it crosses the middle.
float PulseCentre(double now, float phase01) {
    const double c = std::fmod(now + (double)phase01 * kPulsePeriod, (double)kPulsePeriod);
    if (c >= kPulseTravel) return -10.0f;
    const float e = (float)(c / kPulseTravel);
    const float eased = 0.55f * e + 0.45f * e * e * (3.0f - 2.0f * e);
    return -kLead + (1.0f + kLead + kTail) * eased;
}

// The light is laid out in the CARD's own coordinates, read from the sheet UVs
// the caller passes (u across, v down, 0..1 over the whole face), not in the
// quad's: the main menu's ACE card is drawn as 28 thin strips so it can turn,
// and measured per quad every strip ran its own little sweep, which together
// read as one band falling straight down the card.
//
// f(s, t) is the quantity the light runs along: (u + v) / 2 for the pulse
// (0 at the top-left corner, 1 at the bottom-right) and u - v for the gloss.
// Both are affine on each of the face's two triangles, so each strip of light
// between two sample rows is the triangle clipped to f_lo <= f <= f_hi: a
// convex polygon whose edges follow the face's own triangles exactly, with its
// alpha taken linearly from the two rows.
struct LightPt { float s, t, f; };

float LightF(const QuadMap& m, int kind, float s, float t) {
    const ImVec2 uv = QuadMap::Aff(m.uv, s, t);
    return kind == 0 ? (uv.x + uv.y) * 0.5f : uv.x - uv.y;
}

// Keep the part of a convex polygon on one side of f = c (ge: f >= c).
int ClipLight(const LightPt* in, int n, LightPt* out, float c, bool ge) {
    int k = 0;
    for (int i = 0; i < n; ++i) {
        const LightPt& p = in[i];
        const LightPt& q = in[(i + 1) % n];
        const bool pin = ge ? p.f >= c : p.f <= c;
        const bool qin = ge ? q.f >= c : q.f <= c;
        if (pin) out[k++] = p;
        if (pin != qin) {
            const float w = (c - p.f) / (q.f - p.f);
            out[k++] = { p.s + (q.s - p.s) * w, p.t + (q.t - p.t) * w, c };
        }
    }
    return k;
}

// Rows fs[0..n) ascending with alphas al[]; colour (r, g, b).
void DrawLightRows(ImDrawList* dl, ImTextureID tex, const QuadMap& m, int kind,
                   const float* fs, const float* al, int n, int r, int g, int b) {
    if (n < 2) return;
    dl->PushTexture(ImTextureRef(tex));
    static const float kTri[2][3][2] = { { {0, 0}, {1, 0}, {1, 1} },     // a-b-c half
                                         { {0, 0}, {1, 1}, {0, 1} } };   // a-c-d half
    for (int h = 0; h < 2; ++h) {
        LightPt tri[3];
        for (int v = 0; v < 3; ++v)
            tri[v] = { kTri[h][v][0], kTri[h][v][1], LightF(m, kind, kTri[h][v][0], kTri[h][v][1]) };
        for (int i = 0; i + 1 < n; ++i) {
            LightPt a[8], c[8];
            int na = ClipLight(tri, 3, a, fs[i], true);
            if (na < 3) continue;
            int nc = ClipLight(a, na, c, fs[i + 1], false);
            if (nc < 3) continue;
            const float span = fs[i + 1] - fs[i];
            dl->PrimReserve((nc - 2) * 3, nc);
            const unsigned base = dl->_VtxCurrentIdx;
            for (int v = 0; v < nc; ++v) {
                const float w = span > 1e-6f ? (c[v].f - fs[i]) / span : 0.0f;
                m.Vtx(dl, c[v].s, c[v].t, Tint(r, g, b, al[i] + (al[i + 1] - al[i]) * w));
            }
            for (int v = 1; v + 1 < nc; ++v) {
                dl->PrimWriteIdx((ImDrawIdx)base);
                dl->PrimWriteIdx((ImDrawIdx)(base + v));
                dl->PrimWriteIdx((ImDrawIdx)(base + v + 1));
            }
        }
    }
    dl->PopTexture();
}

// The range of f over this quad (an affine map's extremes are at its corners).
void LightRange(const QuadMap& m, int kind, float& lo, float& hi) {
    lo = 1e9f; hi = -1e9f;
    const float c[4][2] = { {0, 0}, {1, 0}, {1, 1}, {0, 1} };
    for (const auto& p : c) {
        const float f = LightF(m, kind, p[0], p[1]);
        lo = std::fmin(lo, f); hi = std::fmax(hi, f);
    }
}

// Sample rows between lo and hi: the profile's own points plus the quad's ends.
int LightSamples(float* out, const float* at, int nat, float centre, float wneg, float wpos,
                 float lo, float hi) {
    int n = 0;
    auto add = [&](float f) {
        if (f < lo || f > hi) return;
        for (int i = 0; i < n; ++i) if (std::fabs(out[i] - f) < 1e-5f) return;
        out[n++] = f;
    };
    for (int i = 0; i < nat; ++i) add(centre + (at[i] < 0.0f ? at[i] * wneg : at[i] * wpos));
    add(lo); add(hi);
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && out[j - 1] > out[j]; --j) std::swap(out[j - 1], out[j]);
    return n;
}

// The pulse band, swept from the card's top-left corner to its bottom-right.
// `sharp` raises the profile to a power, narrowing it for the edge layer.
void DrawBand(ImDrawList* dl, ImTextureID tex, const QuadMap& m, float tc,
              float peak, float sharp) {
    float qlo, qhi;
    LightRange(m, 0, qlo, qhi);
    const float lo = std::fmax(qlo, tc - kTail), hi = std::fmin(qhi, tc + kLead);
    if (hi <= lo) return;
    float fs[16], al[16];
    const int n = LightSamples(fs, kBandAt, (int)(sizeof(kBandAt) / sizeof(kBandAt[0])),
                               tc, kTail, kLead, lo, hi);
    for (int i = 0; i < n; ++i) {
        const float bnd = Band(fs[i] - tc);
        al[i] = peak * (sharp != 1.0f ? std::pow(bnd, sharp) : bnd);
    }
    DrawLightRows(dl, tex, m, 0, fs, al, n, 255, 255, 255);
}

// The gloss: a soft sheen whose bands run along u - v, swept from the card's
// bottom-left corner (u - v = -1) to its top-right one (+1). A light, slightly
// warm sheen: the sheet itself added back, so it only shines where the foil has
// something to shine with.
void DrawGloss(ImDrawList* dl, ImTextureID tex, const QuadMap& m, float gc, float peak) {
    static const float kAt[] = { -1.0f, -0.7f, -0.45f, -0.22f, 0.0f, 0.22f, 0.45f, 0.7f, 1.0f };
    float qlo, qhi;
    LightRange(m, 1, qlo, qhi);
    const float lo = std::fmax(qlo, gc - kGlossHalf), hi = std::fmin(qhi, gc + kGlossHalf);
    if (hi <= lo) return;
    float fs[16], al[16];
    const int n = LightSamples(fs, kAt, 9, gc, kGlossHalf, kGlossHalf, lo, hi);
    for (int i = 0; i < n; ++i) al[i] = peak * Bump((fs[i] - gc) / kGlossHalf);
    DrawLightRows(dl, tex, m, 1, fs, al, n, 255, 240, 222);
}

bool g_motion = true;   // see SetMotion

// The outline sheet for a foil (see bake_foils.py), asked for off the render
// thread the first time the foil is drawn. 0 until it has arrived, or for good
// when the install has no such file; the pulse then lights the sheet alone.
std::vector<char> g_edge_asked;
ImTextureID EdgeTexture(int foil, const Foil& f) {
    const std::string name = "foils/" + f.key + "-edge";
    if ((size_t)foil >= g_edge_asked.size()) g_edge_asked.resize((size_t)foil + 1, 0);
    if (!g_edge_asked[(size_t)foil]) {
        g_edge_asked[(size_t)foil] = 1;
        textures::PreloadUIAsync(name.c_str());
        return ImTextureID{};
    }
    if (textures::UiLoading(name.c_str())) return ImTextureID{};
    return textures::GetUI(name.c_str());
}

// How hard each kind of sheet is lit at the peak of the pulse: (sheet, edges).
// Multiply sheets are bright, so a little of the sheet added back goes a long
// way; dark additive sparkle sheets are mostly speckle and their outline sheet
// is busy, so the edges stay low there; the glyph sheet's outlines are the
// point of the effect.
void PulseLevels(Mode mode, float& sheet, float& edge) {
    switch (mode) {
        case Mode::Multiply: sheet = 0.20f; edge = 0.50f; break;
        case Mode::Add:      sheet = 0.34f; edge = 0.26f; break;
        case Mode::Over:     sheet = 0.42f; edge = 0.62f; break;
    }
}

} // namespace

const std::vector<Foil>& List() {
    if (!g_loaded) Load();
    return g_list;
}

void SetMotion(bool on) { g_motion = on; }
bool Motion()            { return g_motion; }

int Find(const std::string& key) {
    if (key.empty()) return 0;
    const auto& l = g_loaded ? g_list : List();
    for (size_t i = 0; i < l.size(); ++i)
        if (l[i].key == key) return (int)i + 1;
    return 0;
}

const char* KeyOf(int foil) {
    const auto& l = List();
    return (foil >= 1 && foil <= (int)l.size()) ? l[(size_t)foil - 1].key.c_str() : "";
}

ImTextureID Texture(int foil, int px_h, int* w, int* h) {
    const auto& l = List();
    if (foil < 1 || foil > (int)l.size()) return ImTextureID{};
    // One texture per foil, for every size it is drawn at. GetUIScaled would
    // keep a pre-shrunk copy per 64px height bucket on top of the full sheet,
    // never freed, so a foil seen in the hand, on the field and in the Deck
    // Editor sat in memory three or four times over. The sheets are baked
    // small instead (384x560, tools/art/bake_foils.py): a foil is a soft
    // pattern, so that one size reads well both on a small field card and
    // blown up in the previewer.
    (void)px_h;
    const std::string name = "foils/" + l[(size_t)foil - 1].key;
    return textures::GetUI(name.c_str(), w, h);
}

void DrawQuad(ImDrawList* dl, int foil,
              const ImVec2& a, const ImVec2& b, const ImVec2& c, const ImVec2& d,
              const ImVec2& uva, const ImVec2& uvb, const ImVec2& uvc, const ImVec2& uvd,
              float alpha, float px_h) {
    if (!dl || foil <= 0 || alpha <= 0.004f) return;
    const auto& l = List();
    if (foil > (int)l.size()) return;
    const Foil& f = l[(size_t)foil - 1];
    if (px_h <= 0.0f) {
        const float h1 = std::fabs(d.y - a.y), h2 = std::fabs(c.y - b.y);
        const float w1 = std::fabs(b.x - a.x);
        px_h = std::fmax(std::fmax(h1, h2), w1 * 1.457f);   // a sideways card
    }
    ImTextureID t = Texture(foil, (int)px_h);
    if (!t) return;

    // Where the pulse and the gloss are on this frame. Between passes neither
    // draws anything, so an idle foil costs what it always did.
    const double now = ImGui::GetTime();
    const float phase = Phase01(f.key);
    float tc = -10.0f, gc = -10.0f;
    if (f.pulse > 0.0f && g_motion) tc = PulseCentre(now, phase);
    if (f.gloss > 0.0f && g_motion) {
        const double cyc = std::fmod(now + (double)phase * kGlossPeriod * 0.61, (double)kGlossPeriod);
        if (cyc < kGlossTravel)
            gc = -1.0f - kGlossHalf + (2.0f + 2.0f * kGlossHalf) * (float)(cyc / kGlossTravel);
    }
    const bool pulsing = tc - kTail < 1.0f && tc + kLead > 0.0f;
    const bool glossing = gc > -1.0f - kGlossHalf && gc < 1.0f + kGlossHalf;
    // The outline sheet is asked for on the foil's first frame on screen, not
    // its first pulse, so it has arrived by the time the band needs it.
    ImTextureID edge{};
    if (f.pulse > 0.0f) {
        const bool asked = (size_t)foil < g_edge_asked.size() && g_edge_asked[(size_t)foil];
        if (pulsing || !asked) edge = EdgeTexture(foil, f);
    }
    const QuadMap m{ { a, b, c, d }, { uva, uvb, uvc, uvd } };

    // Everything the motion adds is light, drawn inside whichever additive
    // block the mode already has (or one of its own for Over).
    auto motion = [&]() {
        if (pulsing) {
            float ks, ke;
            PulseLevels(f.mode, ks, ke);
            if (!edge) ks *= 1.35f;        // no outline sheet: lean on the sheet
            DrawBand(dl, t, m, tc, ks * f.pulse * alpha, 1.0f);
            if (edge) DrawBand(dl, edge, m, tc, ke * f.pulse * alpha, 1.6f);
        }
        if (glossing) DrawGloss(dl, t, m, gc, f.gloss * alpha);
    };

    switch (f.mode) {
        case Mode::Multiply:
            zonefx::Multiply(dl, true);
            dl->AddImageQuad(t, a, b, c, d, uva, uvb, uvc, uvd, Grey(f.strength * alpha));
            zonefx::Multiply(dl, false);
            if (f.glint > 0.0f || pulsing || glossing) {
                zonefx::Additive(dl, true);
                if (f.glint > 0.0f)
                    dl->AddImageQuad(t, a, b, c, d, uva, uvb, uvc, uvd, White(f.glint * alpha));
                motion();
                zonefx::Additive(dl, false);
            }
            break;
        case Mode::Add:
            zonefx::Additive(dl, true);
            dl->AddImageQuad(t, a, b, c, d, uva, uvb, uvc, uvd, White(f.strength * alpha));
            motion();
            zonefx::Additive(dl, false);
            break;
        case Mode::Over:
            dl->AddImageQuad(t, a, b, c, d, uva, uvb, uvc, uvd, White(f.strength * alpha));
            if (pulsing || glossing) {
                zonefx::Additive(dl, true);
                motion();
                zonefx::Additive(dl, false);
            }
            break;
    }
}

void DrawRect(ImDrawList* dl, int foil, const ImVec2& mn, const ImVec2& mx,
              float alpha, bool flip180) {
    if (foil <= 0) return;
    const ImVec2 u0 = flip180 ? ImVec2(1, 1) : ImVec2(0, 0);
    const ImVec2 u1 = flip180 ? ImVec2(0, 0) : ImVec2(1, 1);
    DrawQuad(dl, foil, mn, ImVec2(mx.x, mn.y), mx, ImVec2(mn.x, mx.y),
             u0, ImVec2(u1.x, u0.y), u1, ImVec2(u0.x, u1.y), alpha, mx.y - mn.y);
}

} // namespace kaidan::foils
