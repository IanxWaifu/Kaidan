// ui/signature_finalwill.cpp: Final Will of the Overseer. A woman stands on the mist with a blue spark on her staff.
// Rings of script turn out of the dark round her and close in while the staff goes up; they snap out into one great
// wheel in the sky above her. Out of it beams of magic slam down, one after another, almost straight, and stay: the ground
// burns blue where they stand. The last and greatest comes down behind her and everything goes white for an instant. The wheel closes into the spark, and that is the last of it.
#include "signature_finalwill.hpp"
#include "signature_pen.hpp"
#include <algorithm>

namespace kaidan::signature_fx::finalwill {
namespace {
using namespace pen;
#include "finalwill_parts.inc"

constexpr float kOpen = 1.16f, kLeave = 2.88f;
constexpr Tint kWhite{ 1, 1, 1 }, kCyan{ 0.24f, 0.78f, 1.0f }, kBlue{ 0.08f, 0.30f, 0.92f }, kHot{ 0.86f, 0.98f, 1.0f }, kEmber{ 1.0f, 0.50f, 0.20f }, kVoid{ 0.004f, 0.008f, 0.022f };
constexpr V2 kHer{ 540, 400 }, kWheel{ 610, 60 }, kGem{ 806, 182 };

// Wide light that is gone before it reaches the sides of the screen.
void Air(const Pen& p, int id, V2 o, float rx, float ry, Tint c, float alpha, float turn = 0.0f, float flip = 1.0f) {
    const float *m = kPart[id], w = ImGui::GetIO().DisplaySize.x, ca = std::cos(turn), sa = std::sin(turn);
    p.part(id, 14, 10, c, alpha, [&](V2& v, float& a, Tint&) {
        const float x = ((v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f) * flip, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
        v = { o.x + (x * ca - y * sa) * rx, o.y + (x * sa + y * ca) * ry };
        const float at = p.at(v).x;
        a = sm(0.0f, 0.16f * w, at) * sm(w, 0.84f * w, at);
    });
}
// Mist: wide soft banks that drift sideways, swell, thin out and are followed by others. `push` throws them aside.
void Haze(const Pen& p, int seed, int count, float t, float x0, float x1, float y0, float y1, float wide, float tall, float life, Tint a, Tint b, float alpha, float push = 0.0f, bool head = false) {
    if (alpha <= 0.003f) return;
    for (int i = 0; i < count; ++i) {
        const float ph = t / life + (float)i / count + 0.2f * rnd(seed, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 29 + i;
        const float k = rnd(seed + 1, n), g = rnd(seed + 2, n), way = i & 1 ? 1.0f : -1.0f, w = wide * (0.75f + 0.5f * k) * (0.85f + 0.35f * f), h = tall * (0.75f + 0.5f * g) * (0.80f + 0.45f * f);
        V2 o{ mix(x0, x1, (i + rnd(seed + 3, n)) / count) + way * 170.0f * (f - 0.5f), mix(y0, y1, rnd(seed + 4, n)) - 70.0f * f };
        o.x += push * (o.x < 520.0f ? -1.0f : 1.0f);
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 7, 4, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, head);
        });
    }
}

// A strip of the picture laid along the n points of `v`. tint(k, width, strength) gives how it looks there.
template <class F>
void Strip(const Pen& p, int id, const V2* v, int n, float alpha, F&& tint, bool fade = true, const V2* before = nullptr, const V2* behind = nullptr) {
    alpha *= p.show;
    if (alpha <= 0.004f) return;
    const float* s = kPart[id];
    const float v0 = (s[1] + 0.5f) / kAtlasH, v1 = (s[1] + s[3] - 0.5f) / kAtlasH;
    p.dl->PrimReserve((n - 1) * 6, n * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i + 1 < n; ++i) { const unsigned q = base + i * 2; for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k); }
    for (int i = 0; i < n; ++i) {
        const V2 a = i ? v[i - 1] : before ? *before : v[0], z = i + 1 < n ? v[i + 1] : behind ? *behind : v[n - 1];
        const float dx = z.x - a.x, dy = z.y - a.y, d = std::max(std::hypot(dx, dy), 0.001f), k = (float)i / (n - 1);
        float w = 1.0f, e = 1.0f;
        const Tint c = tint(k, w, e);
        const ImU32 col = IM_COL32(Pen::byte(c.r), Pen::byte(c.g), Pen::byte(c.b), Pen::byte(alpha * e * (fade ? p.inside(v[i], true) : 1.0f)));
        const float u = (s[0] + 0.5f + (s[2] - 1.0f) * k) / kAtlasW;
        w *= 0.5f;
        p.dl->PrimWriteVtx(p.at({ v[i].x + dy / d * w, v[i].y - dx / d * w }), { u, v0 }, col);
        p.dl->PrimWriteVtx(p.at({ v[i].x - dy / d * w, v[i].y + dx / d * w }), { u, v1 }, col);
    }
}
struct V3 { float x = 0, y = 0, z = 0; };
// A ring about `o`: `lean` tips it, `yaw` swings it round, `roll` turns it in the picture. +z is toward us.
struct Hoop { V2 o{}; float r = 0, lean = 0, yaw = 0, roll = 0; };
V3 On(const Hoop& h, float a) {
    const float x = std::cos(a) * h.r, d = std::sin(a) * h.r;
    const float y1 = d * std::sin(h.lean), z1 = d * std::cos(h.lean);
    const float x2 = x * std::cos(h.yaw) + z1 * std::sin(h.yaw), z2 = -x * std::sin(h.yaw) + z1 * std::cos(h.yaw);
    const float ca = std::cos(h.roll), sa = std::sin(h.roll);
    return { x2 * ca - y1 * sa, x2 * sa + y1 * ca, z2 };
}
// `front` draws what is before her, otherwise what is behind.
void Band(const Pen& p, int id, const Hoop& h, float phase, int pieces, float wide, Tint c, float alpha, bool front) {
    constexpr int kSeg = 18;
    if (alpha <= 0.004f || h.r < 12.0f) return;
    for (int s = 0; s < pieces; ++s) {
        V2 v[kSeg + 1];
        float big[kSeg + 1], z[kSeg + 1], flat[kSeg + 1];
        bool any = false;
        const float step = 2.0f * kPi / pieces / kSeg;
        const auto seen = [&](float a, float& b, float& zz) { const V3 o = On(h, a); b = 1350.0f / std::max(1350.0f - o.z, 270.0f); zz = o.z; return V2{ h.o.x + o.x * b, h.o.y + o.y * b }; };
        float skip0, skip1;
        const V2 before = seen(phase + (s * kSeg - 1) * step, skip0, skip1), behind = seen(phase + ((s + 1) * kSeg + 1) * step, skip0, skip1);
        for (int i = 0; i <= kSeg; ++i) v[i] = seen(phase + (s * kSeg + i) * step, big[i], z[i]);
        for (int i = 0; i <= kSeg; ++i) {
            const V2 a = i ? v[i - 1] : before, b = i < kSeg ? v[i + 1] : behind;
            flat[i] = std::hypot(b.x - a.x, b.y - a.y) / (2.0f * step * h.r * big[i]);                                     // small where it turns away from us
            const struct { float z; } o{ z[i] };
            any |= front ? o.z > -20.0f : o.z < 20.0f;
        }
        if (!any) continue;
        Strip(p, id, v, kSeg + 1, alpha, [&](float k, float& w, float& e) {
            const int i = std::min((int)(k * kSeg + 0.5f), kSeg);
            w = wide * big[i] * mix(0.30f, 1.0f, sm(0.05f, 0.55f, flat[i]));
            e = (front ? sm(-18.0f, 18.0f, z[i]) : 1.0f - sm(-18.0f, 18.0f, z[i])) * (z[i] < 0.0f ? 0.70f : 1.0f) * (1.0f - 0.35f * sm(1.8f, 3.6f, big[i])) * sm(0.04f, wide > 120.0f ? 0.75f : 0.40f, flat[i]);
            return mix(c, kHot, (id == pStreamscript ? 0.30f : 0.10f) + 0.35f * sm(0.0f, 500.0f, z[i]));
        }, false, &before, &behind);
    }
}
// The beams: when each comes down, where it strikes, how thick it is. The far ones stand behind her.
struct Shot { float at; V2 to; float wide; bool front; };
constexpr int kShots = 6;
constexpr Shot kShot[kShots] = { { 1.30f, { -300, 865 }, 165, true }, { 1.43f, { 1000, 870 }, 165, true }, { 1.55f, { -600, 800 }, 135, false }, { 1.66f, { 868, 785 }, 105, false }, { 1.78f, { -95, 900 }, 185, true }, { 2.04f, { 500, 850 }, 520, false } };
float Struck(float t, float fall) { float a = 0.0f; for (const Shot& s : kShot) if (t > s.at + 0.06f) a += std::min(s.wide / 130.0f, 2.6f) * std::exp(-(t - s.at - 0.06f) * fall); return a; }
struct Ring { float r, wide, close, from, lean, yaw, roll, spin; bool script; };       // on the wheel: r, wide. Before: how close it is about her, when it comes, how it tumbles
constexpr Ring kRing[7] = {
    { 300, 15, 250, 0.42f, 0.3f, 2.4f, 0.3f, 0.9f, false }, { 385, 50, 330, 0.50f, 1.2f, -2.9f, -0.5f, -0.6f, true }, { 480, 16, 300, 0.60f, 2.1f, 3.4f, 0.9f, 0.7f, false },
    { 600, 66, 420, 0.56f, 0.7f, 2.2f, -0.2f, 0.42f, true }, { 690, 14, 380, 0.72f, 2.7f, -3.1f, 0.5f, -0.5f, false }, { 830, 40, 500, 0.66f, 1.7f, 2.6f, -0.8f, -0.34f, true }, { 1010, 18, 460, 0.80f, 0.1f, -2.5f, 0.2f, 0.3f, false } };
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float hit = t - kOpen, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.18f, t) * (1.0f - sm(0.82f, 1.0f, out)), black = sm(0.40f, 0.80f, out), live = 1.0f - black;
    const float flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.0f), over = sm(-0.03f, 0.07f, hit), blast = over * std::exp(-after * 2.0f);
    const float woken = sm(0.15f, 0.70f, t), gather = sm(0.70f, kOpen - 0.05f, t) * (1.0f - over), quake = std::min(Struck(t, 8.0f), 1.9f), gust = std::min(Struck(t, 3.2f), 1.6f);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float s = 7.0f * flash * flash + 2.5f * gather * gather + 11.0f * quake + 2.2f * sm(1.40f, 1.90f, t) * (1.0f - sm(0.0f, 0.5f, out));
    p.size = mix(0.74f, 0.98f, sm(0.0f, 0.95f, t)) + 0.05f * gather + 0.055f * over + 0.012f * quake + 0.03f * sm(0.2f, 1.6f, hit) - 0.05f * sm(0.0f, 0.9f, out);
    p.midx = 505.0f - s * std::sin(t * 83.0f); p.midy = mix(490.0f, 436.0f, sm(0.0f, 0.95f, t)) - 12.0f * over - s * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * 0.50f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis * (1.0f - sm(0.76f, 0.90f, out));
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u);

    // ---- her staff: low at her side, then up
    const float rise = sm(0.62f, kOpen - 0.04f, t), breath = std::sin(t * 2.2f);
    const auto stand = [&](V2 v) { v.y += 2.0f * breath * sm(760.0f, 300.0f, v.y) - 6.0f * gather + 4.0f * blast; return v; };
    const auto held = [&](V2 v) { v = Turn(v, { 660, 560 }, deg(7.0f) * (1.0f - rise) - deg(2.0f) * over + deg(0.7f) * std::sin(t * 1.9f)); return stand({ v.x, v.y + 62.0f * (1.0f - rise) - 26.0f * over * (0.6f + 0.4f * std::exp(-after * 3.0f)) + 4.0f * std::sin(t * 1.7f) }); };
    const V2 gem = held(kGem);

    // ---- the night and the light behind the clouds, where the wheel will stand
    const float storm = (0.16f + 0.26f * woken + 0.12f * gather + 0.46f * over) * sm(0.05f, 0.4f, t) * live * (1.0f - 0.6f * sm(0.0f, 0.5f, out));
    Air(p, pRound, { 560, 330 }, 1500, 1000, mix({ 0.02f, 0.07f, 0.20f }, { 0.04f, 0.19f, 0.46f }, over), 0.95f * cl(storm * 1.6f));
    Air(p, pRound, { 700, 30 }, 760, 460, { 0.30f, 0.72f, 1.0f }, (0.06f * woken + 0.10f * gather + 0.40f * over + 0.30f * flash) * live);
    if (over > 0.0f) p.sprite(pRays, { 690, 40 }, 1000 + 300 * flash, 1000 + 300 * flash, 0.07f * t, { 0.45f, 0.80f, 1.0f }, (0.24f + 0.40f * flash) * over * live);
    Haze(p, 5, 9, t * 0.8f, wideL + 150, wideR - 150, 760, ceil_ + 80, 640, 210, 3.0f, { 0.05f, 0.13f, 0.30f }, { 0.16f, 0.36f, 0.62f }, 0.58f * storm, 240.0f * blast, true);

    // ---- beams that slam down out of the wheel and stand there, and what they do where they strike
    const int beat = (int)std::floor(t * 24.0f);          // their lightning has a new shape every two or three frames
    const auto beam = [&](const Shot& b, bool glow) {                 // `glow`: only the wide light round it, which lies behind all of them
        const float x = t - b.at;
        if (x <= -0.10f || live <= 0.0f) return;
        const bool great = b.wide > 300.0f;
        const int seed = (int)(b.at * 100.0f);
        const V2 from{ great ? 520.0f : b.to.x + (kWheel.x - b.to.x) * 0.13f, great ? -190.0f : b.front ? -34.0f : 70.0f };
        const float reach = cl(x / 0.060f), full = great ? sm(0.75f, 1.0f, reach) : 1.0f, end = 1.0f - sm(kLeave - 0.20f + 0.03f * (seed % 5), kLeave + 0.10f, t), kick = std::exp(-std::max(x, 0.0f) * 7.0f);
        const float flick = 0.95f + 0.05f * std::sin(t * 71.0f + seed), thick = b.wide * (0.92f + (great ? 0.16f : 0.42f) * kick) * flick * mix(0.55f, 1.0f, end), dx = b.to.x - from.x, dy = b.to.y - from.y, len = std::hypot(dx, dy);
        const auto on = [&](float k, float aside = 0.0f) { return V2{ from.x + dx * k - dy / len * aside, from.y + dy * k + dx / len * aside }; };
        const float mouth = (x < 0.0f ? sm(-0.10f, 0.0f, x) : 0.55f + 0.45f * kick) * end * live;                     // the light at the ring where it leaves
        if (!great && !glow) { p.sprite(pRound, from, 1.55f * b.wide, 0.42f * b.wide, 0, kCyan, 0.90f * mouth); p.sprite(pRound, from, 0.95f * b.wide, 0.22f * b.wide, 0, kHot, mouth); }
        if (x <= 0.0f) return;
        if (end > 0.0f) {
            constexpr int kN = 14;
            V2 v[kN];
            for (int i = 0; i < kN; ++i) v[i] = on(reach * i / (kN - 1.0f));
            if (glow) Strip(p, pStreamtrail, v, kN, 0.70f * full * end * live, [&](float k, float& w, float& e) { w = thick * (great ? 4.6f : 7.0f); e = sm(0.0f, 0.10f, k) * sm(1.0f, 0.80f, k); return kBlue; }, false);
            Strip(p, pStreamtrail, v, kN, (glow ? 0.60f : 0.30f) * full * end * live, [&](float k, float& w, float& e) { w = thick * 3.3f; e = sm(0.0f, 0.06f, k) * sm(1.0f, 0.86f, k); return kCyan; }, false);
            if (glow) return;
            // the beam itself, twice: a wider veil of its fire, then the hard body; it runs down faster than the eye
            for (int n = 0; n < 2; ++n) {
                const float wide = thick * (n ? 1.55f : 2.15f), tile = 3.0f * wide * (n ? 1.0f : 1.25f), run = t * (n ? 6100.0f : 4300.0f) / tile, off = run - std::floor(run);
                const int tiles = std::min((int)(len / tile) + 2, 8);
                for (int j = 0; j < tiles; ++j) {
                    constexpr int kT = 9;
                    V2 q[kT];
                    float at[kT];
                    for (int i = 0; i < kT; ++i) { at[i] = (j - 1 + off + i / (kT - 1.0f)) * tile / len; q[i] = on(at[i]); }
                    Strip(p, pStreambeam, q, kT, (n ? 1.0f : 0.42f) * end * live, [&](float k, float& w, float& e) { const float g = at[std::min((int)(k * (kT - 1) + 0.5f), kT - 1)]; w = wide; e = sm(-0.005f, 0.035f, g) * sm(reach + 0.005f, reach - 0.07f, g); return n ? kWhite : Tint{ 0.35f, 0.62f, 1.0f }; }, false);
                }
            }
            // lightning crawls round it, downward
            if (reach >= 1.0f) for (int i = 0; i < (great ? 4 : 3); ++i) {
                if (rnd(seed + 11 + i, beat) < 0.22f) continue;
                constexpr int kL = 15;
                V2 q[kL];
                const float ph = t * 1.9f + rnd(seed + 12, i), k0 = (ph - std::floor(ph)) * 0.85f - 0.10f, span = 0.34f, turn = 6.28f * rnd(seed + 13, i);
                for (int m = 0; m < kL; ++m) { const float g = m / (kL - 1.0f); q[m] = on(std::clamp(k0 + span * g, 0.02f, 0.97f), thick * (0.80f * std::sin(turn + 5.2f * g + t * 7.0f) + 0.0f) + std::min(thick, 190.0f) * 0.36f * (rnd(seed + 20 + i * 31 + m, beat) - 0.5f)); }
                const float size = great ? 13.0f : 9.0f;
                Strip(p, pStreamtrail, q, kL, 0.75f * end * live, [&](float k, float& w, float& e) { w = size * 6.0f; e = std::sin(kPi * k); return kBlue; });
                Strip(p, pStreamtrail, q, kL, end * live, [&](float k, float& w, float& e) { w = size * 2.0f * (0.4f + 0.6f * std::sin(kPi * k)); e = sm(0.0f, 0.1f, k) * sm(1.0f, 0.9f, k); return Tint{ 0.80f, 0.95f, 1.0f }; });
            }
        }
        if (glow) return;
        // ---- it strikes
        const float y = x - 0.055f, big = std::min(b.wide / 120.0f, 2.6f), sq = std::sqrt(big);
        if (y <= 0.0f) return;
        const float burst = std::exp(-y * 6.0f), stay = end * (0.80f + 0.20f * std::sin(t * 37.0f + seed));
        const int puffs = great ? 24 : 16;
        if (y < 1.2f) for (int i = 0; i < puffs; ++i) {                                                                   // mist thrown up high and out, lit, then falling dark
            const float side = (i + rnd(seed, i)) / puffs * 2.0f - 1.0f, k = rnd(seed + 1, i), fast = 1.0f - std::exp(-y * 5.0f), up = (0.30f + 0.70f * k) * (1.0f - 0.65f * std::fabs(side));
            const V2 o{ b.to.x + side * (300.0f + 190.0f * k) * sq * fast, b.to.y - 700.0f * up * sq * fast + 330.0f * y * y };
            const float rr = (90.0f + 200.0f * fast * (0.6f + 0.6f * k)) * sq;
            p.sprite(pSmoke0 + (i & 1), o, rr, rr * 1.15f, k * 6.3f + side * 1.5f * y, mix({ 0.18f, 0.34f, 0.84f }, { 0.90f, 1.16f, 1.42f }, std::exp(-y * 3.4f)), std::exp(-y * (great ? 6.0f : 1.9f)) * sm(0.0f, 0.04f, y) * live * p.inside(o, true));
        }
        // the ground burns on, blue, as long as it stands and a little after
        for (int i = 0; i < 9; ++i) {
            const float ph = t / 0.62f + rnd(seed + 3, i), f = ph - std::floor(ph), k = rnd(seed + 4, (int)std::floor(ph) * 31 + i), side = 2.0f * k - 1.0f, rr = (70.0f + 90.0f * f) * sq;
            const V2 o{ b.to.x + side * 1.25f * b.wide * (1.0f - 0.4f * f), b.to.y + 10.0f - 300.0f * f * sq * (1.0f - 0.5f * std::fabs(side)) };
            p.sprite(pSmoke0 + (i & 1), o, rr, rr * 1.5f, k * 6.3f, mix({ 0.55f, 1.0f, 1.42f }, { 0.10f, 0.34f, 1.10f }, f), 0.85f * sm(0.0f, 0.12f, y) * std::sin(kPi * std::pow(f, 0.7f)) * mix(0.25f, 1.0f, end) * live * p.inside(o, true));
        }
        p.sprite(pRound, { b.to.x, b.to.y - 10.0f }, 520.0f * sq, 190.0f * sq, 0, kBlue, (0.55f * stay + 0.40f * burst) * live);
        p.sprite(pRound, { b.to.x, b.to.y - 260.0f * sq * (1.0f - burst) }, (110.0f + 80.0f * burst) * sq, 620.0f * sq, 0, kHot, 0.85f * std::exp(-y * 8.0f) * live);      // the tall burst of light
        p.sprite(pRays, { b.to.x, b.to.y - 10.0f }, (320.0f + 460.0f * (1.0f - burst)) * sq, (320.0f + 460.0f * (1.0f - burst)) * sq, b.at * 5.0f, kCyan, burst * live);
        p.sprite(pRound, { b.to.x, b.to.y - 8.0f }, 1.9f * b.wide, 0.62f * b.wide, 0, kCyan, 0.85f * stay * live); p.sprite(pRound, { b.to.x, b.to.y - 8.0f }, (1.25f + 0.9f * burst) * b.wide, (0.36f + 0.5f * burst) * b.wide, 0, kHot, std::min(1.0f, 0.9f * stay + burst) * live);
        if (y < 1.1f) for (int j = 0; j < 2; ++j) {                                                                       // the ground wave
            constexpr int kN = 33;
            const float z = y - 0.05f * j, rr = 900.0f * sq * (1.0f - std::exp(-z * 4.6f)), e = std::exp(-z * 4.2f);
            if (z <= 0.0f || e < 0.03f) continue;
            V2 v[kN];
            for (int i = 0; i < kN; ++i) { const float c = 2.0f * kPi * i / (kN - 1); v[i] = { b.to.x + std::cos(c) * rr, b.to.y + std::sin(c) * rr * 0.19f }; }
            Strip(p, pStreamtrail, v, kN, 0.95f * e * live, [&](float k, float& w, float& al) { w = 60.0f + 220.0f * z; al = sm(0.12f, 0.65f, std::fabs(std::sin(k * 2.0f * kPi))); return mix(kHot, kCyan, 0.3f + 0.5f * j); });
        }
        if (y < 1.0f) for (int i = 0; i < puffs * 2; ++i) {                                                               // embers and sparks
            const float d = deg(205.0f + 130.0f * rnd(seed + 5, i)), sp = (500.0f + 1100.0f * rnd(seed + 6, i)) * sq, z = 3.5f + 5.0f * rnd(seed + 7, i), f = (1.0f - std::exp(-y * 2.6f)) / 2.6f;
            const V2 o{ b.to.x + std::cos(d) * sp * f * 1.2f, b.to.y + std::sin(d) * sp * f * 1.6f + 560.0f * y * y };
            p.sprite(pRound, o, z, z * 1.25f, 0, i % 3 ? kEmber : kHot, 0.95f * sm(0.02f, 0.10f, y) * (1.0f - sm(0.35f, 0.95f, y)) * live * p.inside(o, true));
        }
    };
    const auto beams = [&](bool front) { for (const Shot& b : kShot) if (b.front == front) beam(b, false); };

    // ---- the rings: they tumble about her, close in, and snap out into the wheel
    const float snap = hit < 0.0f ? 0.0f : 1.0f - std::exp(-hit * 11.0f) * std::cos(hit * 15.0f), shut = 1.0f - sm(0.0f, 0.72f, out);
    const auto rings = [&](bool front) {
        for (int i = 0; i < 7; ++i) {
            const Ring& g = kRing[i];
            const float in = sm(g.from - 0.26f, g.from + 0.12f, t), run = 0.8f * t + 1.9f * std::pow(cl((t - 0.1f) / 1.05f), 2.0f), on = sm(0.0f, 0.10f, hit);
            if (in <= 0.0f) continue;
            const float near0 = g.close * in * (1.0f - 0.46f * gather);
            Hoop h{ { mix(mix(kHer.x, gem.x, 0.4f * (1.0f - in)), kWheel.x, on), mix(kHer.y - 40.0f * gather, kWheel.y, on) }, mix(near0, g.r, snap) * shut,
                mix(g.lean + 0.8f * g.yaw * run * 0.5f, deg(-23.0f) - deg(1.5f) * i, on), mix(g.yaw * run, 0.0f, on), mix(g.roll, deg(-9.0f) + deg(1.4f) * std::sin(t * 1.1f), on) };
            if (out > 0.0f) { const float k = sm(0.0f, 0.72f, out); h.o = { mix(h.o.x, gem.x, k), mix(h.o.y, gem.y, k) }; }
            const float grown = h.r / g.r, wide = g.wide * mix(0.55f + 0.45f * grown, 1.0f, on) * (0.4f + 0.6f * shut);
            const int pieces = g.script ? std::max(3, (int)(2.0f * kPi * g.r / (g.wide * 14.2f) + 0.5f)) : 6;
            const float beat = std::fmod(after + 0.02f, 0.42f) - 0.045f * i, wave = over * std::exp(-beat * beat / 0.0022f);                 // light runs out over the wheel, ring after ring
            const float a = in * live * (0.62f + 0.14f * gather + 0.20f * over + 0.30f * flash + 0.30f * wave + 0.32f * std::min(quake, 1.2f)) * (0.93f + 0.07f * std::sin(t * 13.0f + i * 2.0f)), phase = g.spin * (1.2f * t + 2.6f * over * (1.0f - std::exp(-after * 1.6f)));
            if (g.script) Band(p, pStreamscript, h, phase, pieces, wide, kCyan, 1.15f * a, front);
            else { Band(p, pStreamtrail, h, phase, pieces, wide * 0.55f, kCyan, a, front); Hoop q = h; q.r *= 1.035f; Band(p, pStreamtrail, q, phase, pieces, wide * 0.32f, kCyan, 0.7f * a, front); }
            Band(p, pStreamtrail, h, phase, pieces, wide * 3.8f, kBlue, 0.34f * a, front);                                      // its glow
        }
    };
    rings(false);

    // ---- she
    const float seen = 0.10f + 0.10f * sm(0.1f, 0.6f, t) + 0.40f * woken + 0.06f * gather + 0.32f * over, gone = 1.0f - 0.62f * sm(0.10f, 0.70f, out), gemlit = (0.25f * sm(0.05f, 0.35f, t) + 0.35f * woken + 0.35f * gather + 0.25f * over + 0.5f * flash);
    const auto struck = [&](V2 at) {                                                                                      // how the beams light her, each from its own side
        float a = 0.0f;
        for (const Shot& b : kShot) { const float x = t - b.at - 0.04f; if (x > 0.0f) a += (0.32f * (1.0f - sm(0.0f, 0.4f, out)) + 0.68f * std::exp(-x * 4.6f)) * 1.0f * std::exp(-std::fabs(at.x - b.to.x) / 420.0f) * std::min(b.wide / 130.0f, 2.0f); }
        return std::min(a, 1.4f);
    };
    const auto lit = [&](V2 at) {
        const float d = std::hypot(at.x - gem.x, at.y - gem.y), glow = gemlit * std::exp(-d / 330.0f) * 0.42f, k = seen * (1.0f - 0.30f * sm(500.0f, 850.0f, at.y)) * gone + 0.20f * flash, h = struck(at);
        return Tint{ cl((k + 0.35f * glow + 0.22f * h) * live), cl((k * 1.02f + 0.85f * glow + 0.46f * h) * live), cl((k * 1.10f + 1.15f * glow + 0.66f * h) * live) };
    };
    const float wind = 0.70f + 0.45f * woken + 0.25f * over + 0.50f * blast + 0.55f * gust;
    const auto halo = [&](Tint c, float grow, float alpha, float ph) {
        p.part(pHalo, 10, 12, c, alpha * live, [&](V2& v, float& a, Tint&) {
            const float up = sm(850.0f, 0.0f, v.y), y0 = v.y;
            v = stand({ 520.0f + (v.x - 520.0f) * grow + 12.0f * up * std::sin(t * 4.6f + y0 * 0.013f + ph), 850.0f + (v.y - 850.0f) * grow + 9.0f * up * std::sin(t * 6.1f + v.x * 0.014f + ph) });
            a = 1.0f - sm(720.0f, 860.0f, y0);
        });
    };
    const float power = (0.14f * woken + 0.36f * gather + 0.28f * over) * (1.0f - sm(0.0f, 0.6f, out));
    halo(kBlue, 1.12f, 0.70f * power, 0.0f); halo(kCyan, 1.03f, 0.50f * power, 2.0f);
    for (int i = 0; i < 16; ++i) {                                                                                        // and smoke of it that goes up
        const float ph = t / 1.15f + rnd(71, i), f = ph - std::floor(ph), k = rnd(72, (int)std::floor(ph) * 37 + i), side = 2.0f * k - 1.0f, rr = 100.0f + 190.0f * std::sqrt(f);
        const V2 o{ 520.0f + side * 470.0f * (1.0f - 0.3f * f) + 30.0f * std::sin(t * 1.7f + i), 860.0f - 820.0f * f };
        p.sprite(pSmoke0 + (i & 1), o, rr, rr * 1.35f, k * 6.3f + side * f, mix({ 0.06f, 0.22f, 0.62f }, { 0.26f, 0.58f, 0.86f }, k), 0.55f * power * std::sin(kPi * std::pow(f, 0.75f)) * live * p.inside(o, true));
    }
    for (const Shot& b : kShot) beam(b, true);
    beams(false);
    p.part(pFigure, 18, 18, kWhite, 1.0f, [&](V2& v, float& a, Tint& c) {
        const float k = sm(480.0f, 50.0f, v.x), hem = sm(560.0f, 860.0f, v.y), ph = t * 6.2f - (480.0f - v.x) * 0.0125f + v.y * 0.0045f, x0 = v.x, y0 = v.y;
        c = lit(v); a = 1.0f - sm(790.0f, 885.0f, y0);
        const float light = 1.0f + 0.16f * k * wind * std::cos(ph);
        c = { cl(c.r * light), cl(c.g * light), cl(c.b * light) };
        v.y += wind * (30.0f * k + 10.0f * k * k) * std::sin(ph) - 26.0f * k * (blast + 0.6f * gust) + 20.0f * k * gather;
        v.x += wind * 12.0f * k * std::cos(ph * 0.9f) - 34.0f * k * (blast + 0.6f * gust) + 24.0f * k * gather + 9.0f * hem * wind * std::sin(t * 4.4f + x0 * 0.011f);
        v = stand(v);
    });
    p.part(pStaff, 2, 4, kWhite, 1.0f, [&](V2& v, float&, Tint& c) { c = lit(v); const float g = 0.35f * gemlit * sm(330.0f, 120.0f, v.y) * live; c = { cl(c.r + 0.5f * g), cl(c.g + g), cl(c.b + 1.2f * g) }; v = held(v); });
    // the crystal burns; it is the first light and the last
    const float burn = std::max(gemlit * (1.0f - sm(0.55f, 0.95f, out)), 0.75f * sm(0.2f, 0.6f, out)) * (0.94f + 0.06f * std::sin(t * 21.0f));
    p.sprite(pRound, gem, 175 + 90 * flash, 175 + 90 * flash, 0, kBlue, 0.62f * burn); p.sprite(pRound, gem, 74 + 60 * flash, 88 + 60 * flash, 0.2f, kCyan, 0.50f * burn); p.sprite(pRound, gem, 24, 34, 0.2f, kHot, 0.55f * burn);
    // light drawn to it while the rings close in
    if (gather > 0.01f) for (int i = 0; i < 34; ++i) {
        const float f = t * 1.9f + rnd(51, i), g = f - std::floor(f), r = (90.0f + 520.0f * rnd(52, i)) * (1.0f - g) * (1.0f - g), b = 6.28f * rnd(53, i) + 2.6f * g, z = 4.0f + 4.0f * rnd(54, i);
        p.sprite(pRound, { gem.x + std::cos(b) * r, gem.y + std::sin(b) * r }, z, z, 0, i % 4 ? kCyan : kHot, 0.85f * gather * sm(0.0f, 0.3f, g));
    }
    // the painting's embers, a few, going up
    for (int i = 0; i < 26; ++i) {
        const float f = t * (0.22f + 0.14f * rnd(61, i)) + rnd(62, i), g = f - std::floor(f), z = 3.0f + 4.5f * rnd(63, i);
        const V2 o{ mix(wideL, wideR, rnd(64, i)) + 40.0f * std::sin(t * 1.4f + i), 860.0f - 720.0f * g - 60.0f * blast };
        p.sprite(pRound, o, z, z * 1.2f, 0, kEmber, 0.70f * std::sin(kPi * g) * (0.25f + 0.5f * woken + 0.25f * over) * live * p.inside(o, true));
    }

    // ---- mist she stands in
    const float glow = 0.24f + 0.20f * woken + 0.18f * over + 0.24f * std::min(quake, 1.2f);
    const Tint m0{ 0.26f * glow, 0.48f * glow, 0.86f * glow }, m1{ 0.52f * glow, 0.80f * glow, 1.16f * glow };
    Haze(p, 23, 9, t * 0.9f, wideL, wideR, 800, 690, 560, 105, 2.8f, m0, m1, (0.42f + 0.22f * over) * sm(0.0f, 0.3f, t) * live, 200.0f * gust);
    Haze(p, 31, 13, t, -80, 1120, 890, 775, 470, 115, 2.6f, m0, m1, 1.0f * sm(0.0f, 0.3f, t) * live, 110.0f * gust);
    Haze(p, 37, 9, t * 0.9f, wideL, wideR, std::max(ground, 940.0f) + 20, 880, 640, 145, 2.8f, m0, m1, 0.90f * sm(0.0f, 0.3f, t) * live, 190.0f * gust);

    // ---- what is before her: the near half of the rings, and the beams that come down on this side
    rings(true);
    beams(true);
    {   // the last strike: for an instant everything goes white towards it
        const float x = t - kShot[kShots - 1].at - 0.045f, f = x > 0.0f ? std::exp(-x * 17.0f) : 0.0f;
        if (f > 0.01f) for (int i = 0; i < 2; ++i) p.sprite(pRound, { 505, 430 }, 2900, 1900, 0, kWhite, (i ? f * f : f) * live);
    }
    if (flash > 0.01f) p.sprite(pRound, { 640, 160 }, 1100, 850, 0, { 0.45f, 0.80f, 1.0f }, 0.36f * flash * flash * live);
    const float close = sm(0.05f, 0.55f, out);
    if (close > 0.0f) Haze(p, 57, 11, t * 1.3f, wideL + 120, wideR - 120, ground - 60, ceil_ + 150, 620, 250, 1.6f, { 0.02f, 0.05f, 0.14f }, { 0.05f, 0.11f, 0.24f }, 0.70f * close * (1.0f - 0.6f * black), 0.0f, true);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::finalwill
