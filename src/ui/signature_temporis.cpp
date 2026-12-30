// ui/signature_temporis.cpp: Revelatia - Sidereum Temporis. A clock of the heavens stands in the night and ticks: once, twice.
// Then its hands run away with it, its rings swing round, the largest by close before us, the stars are drawn into
// circles, and two lights race on their paths toward each other. Both hands strike twelve, the lights are one, and time
// stands still. It ticks on, the dial goes dark, its moon last.
#include "signature_temporis.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::temporis {
namespace {
using namespace pen;
#include "temporis_parts.inc"

constexpr float kTick[3] = { 0.18f, 0.40f, 0.62f };
constexpr float kRun = 0.72f;                          // its hands run away
constexpr float kTwelve = 1.88f;
constexpr float kLeave = 2.74f;
constexpr V2 kDial{ 851, 1207 }, kMoon{ 800, 1215 }, kMid{ 830, 1300 };
constexpr Tint kWhite{ 1, 1, 1 }, kIce{ 0.42f, 0.78f, 1.0f }, kHot{ 0.92f, 0.98f, 1.0f }, kGold{ 1.0f, 0.76f, 0.40f }, kNight{ 0.03f, 0.10f, 0.34f }, kDusk{ 0.16f, 0.10f, 0.38f }, kVoid{ 0.004f, 0.008f, 0.030f };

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
        V2 o{ mix(x0, x1, (i + rnd(seed + 3, n)) / count) + way * 260.0f * (f - 0.5f), mix(y0, y1, rnd(seed + 4, n)) - 110.0f * f };
        o.x += push * (o.x < 820.0f ? -1.0f : 1.0f);
        const float* m = kPart[pMist0 + n % 3];
        p.part(pMist0 + n % 3, 7, 4, mix(a, b, k), alpha * std::pow(std::sin(kPi * f), 1.2f), [&](V2& v, float& e, Tint&) {
            const float x = (v.x - m[4]) / (m[2] * m[6]) * 2.0f - 1.0f, y = (v.y - m[5]) / (m[3] * m[6]) * 2.0f - 1.0f;
            v = { o.x + x * w * (k < 0.5f ? -1.0f : 1.0f) + 0.05f * w * std::sin(t * 1.1f + y * 2.4f + i), o.y + y * h + 0.16f * h * std::sin(t * 1.3f + x * 2.6f + i * 1.9f) };
            e = p.inside(v, head);
        });
    }
}

// A point on the smooth line through n points, k from 0 to 1.
V2 Along(const V2* c, int n, float k) {
    const float at = cl(k) * (n - 1);
    const int i = std::min((int)at, n - 2);
    const float f = at - i;
    const V2 a = c[std::max(i - 1, 0)], b = c[i], d = c[i + 1], e = c[std::min(i + 2, n - 1)];
    const auto one = [f](float a, float b, float c, float d) { return 0.5f * (2 * b + (c - a) * f + (2 * a - 5 * b + 4 * c - d) * f * f + (3 * b - a - 3 * c + d) * f * f * f); };
    return { one(a.x, b.x, d.x, e.x), one(a.y, b.y, d.y, e.y) };
}
// A strip of the picture laid along the n points of `v`. tint(k, width, strength) gives how it looks there.
template <class F>
void Strip(const Pen& p, int id, const V2* v, int n, float alpha, F&& tint, bool fade = true) {
    alpha *= p.show;
    if (alpha <= 0.004f) return;
    const float* s = kPart[id];
    const float v0 = (s[1] + 0.5f) / kAtlasH, v1 = (s[1] + s[3] - 0.5f) / kAtlasH;
    p.dl->PrimReserve((n - 1) * 6, n * 2);
    const unsigned base = p.dl->_VtxCurrentIdx;
    for (int i = 0; i + 1 < n; ++i) { const unsigned q = base + i * 2; for (unsigned k : { q, q + 1, q + 3, q, q + 3, q + 2 }) p.dl->PrimWriteIdx((ImDrawIdx)k); }
    for (int i = 0; i < n; ++i) {
        const V2 a = v[std::max(i - 1, 0)], z = v[std::min(i + 1, n - 1)];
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
template <class F>
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha, int nx, int ny, F&& bend) {
    const float ca = std::cos(turn) * size, sa = std::sin(turn) * size;
    p.part(id, nx, ny, c, alpha, [&](V2& v, float& a, Tint& s) { v = bend(v); v = { o.x + v.x * ca - v.y * sa, o.y + v.x * sa + v.y * ca }; (void)a; (void)s; });
}
void Set(const Pen& p, int id, V2 o, float turn, float size, Tint c, float alpha) { Set(p, id, o, turn, size, c, alpha, 1, 1, [](V2 v) { return v; }); }
struct V3 { float x = 0, y = 0, z = 0; };
// A ring about `o`: `lean` tips its far side up, `yaw` swings it round, `roll` turns it in the picture. +z is toward us.
struct Hoop { V2 o{}; float r = 0, lean = 0, yaw = 0, roll = 0; };
V3 On(const Hoop& h, float a) {
    const float x = std::cos(a) * h.r, d = std::sin(a) * h.r;
    const float y1 = d * std::sin(h.lean), z1 = d * std::cos(h.lean);
    const float x2 = x * std::cos(h.yaw) + z1 * std::sin(h.yaw), z2 = -x * std::sin(h.yaw) + z1 * std::cos(h.yaw);
    const float ca = std::cos(h.roll), sa = std::sin(h.roll);
    return { x2 * ca - y1 * sa, x2 * sa + y1 * ca, z2 };
}
V2 Seen(const Hoop& h, const V3& v, float& big) { big = 1700.0f / std::max(1700.0f - v.z, 330.0f); return { h.o.x + v.x * big, h.o.y + v.y * big }; }
// `half` > 0 draws what is before the clock, < 0 what is behind it.
template <class F>
void Band(const Pen& p, int id, const Hoop& h, float phase, int pieces, float wide, float alpha, int half, F&& shade) {
    constexpr int kSeg = 14;
    for (int s = 0; s < pieces; ++s) {
        V2 v[kSeg + 1];
        float b_[kSeg + 1], z_[kSeg + 1];
        bool any = false;
        for (int i = 0; i <= kSeg; ++i) {
            const V3 o = On(h, phase + (s + (float)i / kSeg) * 2.0f * kPi / pieces);
            v[i] = Seen(h, o, b_[i]); z_[i] = o.z;
            any |= half > 0 ? o.z > -30.0f : o.z < 30.0f;
        }
        if (!any) continue;
        Strip(p, id, v, kSeg + 1, alpha, [&](float k, float& w, float& e) {
            const int i = std::min((int)(k * kSeg + 0.5f), kSeg);
            w = wide * b_[i]; e = half > 0 ? sm(-26.0f, 6.0f, z_[i]) : sm(26.0f, -6.0f, z_[i]) + sm(-6.0f, 26.0f, z_[i]) * 0.0f;
            return shade(v[i], z_[i], b_[i]);
        }, false);
    }
}
float Turned(float t) {                                // how far the great hand has gone, in rounds, 0 = twelve
    float a = -0.36f;
    for (const float at : kTick) if (t > at) { const float x = t - at; a += 0.02f * (1.0f - std::exp(-x * 60.0f) * std::cos(x * 95.0f)); }
    const float u = cl((t - kRun) / (kTwelve - kRun));
    a += 5.30f * std::pow(u, 2.7f);                    // -0.30 + 5.30 = five rounds and at twelve
    if (t > kTwelve) { const float x = t - kTwelve; a += 0.010f * std::exp(-x * 14.0f) * std::sin(x * 90.0f); }
    if (t > kLeave + 0.10f) { const float x = t - kLeave - 0.10f; a += (1.0f / 60.0f) * (1.0f - std::exp(-x * 60.0f) * std::cos(x * 95.0f)); }
    return a;
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float run = cl((t - kRun) / (kTwelve - kRun)), hit = t - kTwelve, after = std::max(hit, 0.0f), out = cl((t - kLeave) / (kEnd - kLeave));
    const float vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.80f, 1.0f, out)), black = sm(0.40f, 0.80f, out), live = 1.0f - black;
    const float flash = hit < 0.0f ? 0.0f : std::exp(-hit * 5.5f), blast = sm(-0.02f, 0.05f, hit) * std::exp(-after * 2.2f), over = sm(-0.01f, 0.05f, hit), sunk = 1.0f - sm(0.10f, 0.72f, out);
    const float woken = sm(kRun, kRun + 0.35f, t), gather = sm(1.44f, 1.84f, t) * (1.0f - over);
    float tick = 0.0f;
    for (const float at : kTick) if (t > at) tick = std::max(tick, std::exp(-(t - at) * 9.0f));
    // its own time: slow, then away with it, then none at all for a moment
    const float hours = Turned(t), mech = 0.55f * t + 3.4f * std::pow(run, 2.2f) + 0.22f * std::max(after - 0.28f, 0.0f);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    const float s = 3.0f * tick * (t < kRun ? 1.0f : 0.0f) + 17.0f * flash * flash + 5.0f * gather * gather;
    p.size = mix(0.300f, 0.345f, sm(0.0f, 0.9f, t)) + 0.050f * sm(kRun, 1.5f, t) - 0.022f * gather + 0.072f * sm(-0.04f, 0.05f, hit) + 0.016f * flash + 0.008f * sm(0.0f, 0.9f, hit) - 0.045f * sm(0.0f, 0.95f, out);
    p.midx = kMid.x - s * std::sin(t * 83.0f); p.midy = kMid.y - 40.0f - s * std::sin(t * 97.0f + 1.0f); p.ox = bx; p.oy = ds.y * 0.50f;
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), ceil_ = p.above(), wideL = p.midx - bx / (p.size * p.u), wideR = p.midx + (ds.x - bx) / (p.size * p.u);
    const float pulse = 0.95f + 0.05f * std::sin(t * 23.0f), sway = deg(1.2f) * std::sin(t * 1.4f) + deg(1.6f) * std::exp(-after * 7.0f) * std::sin(after * 34.0f);
    const auto hung = [&](V2 o) { o = Turn(o, { 838, 300 }, sway); return V2{ o.x, o.y + 9.0f * std::sin(t * 1.8f) }; };
    const V2 dial = hung(kDial);

    // ---- the night, and its stars: they stand, then are drawn into circles about the clock
    const float storm = (0.26f * sm(0.05f, 0.4f, t) + 0.12f * tick + 0.30f * woken + 0.36f * over) * (1.0f - 0.25f * gather) * live;
    Air(p, pRound, { 830, 1250 }, 2700, 2000, mix({ 0.03f, 0.09f, 0.30f }, { 0.07f, 0.20f, 0.46f }, over), 0.95f * cl(storm * 1.7f));
    Air(p, pRound, dial, 1150, 1100, mix(kIce, kGold, 0.25f * over), (0.07f * tick + 0.10f * woken + 0.24f * over + 0.10f * gather) * sunk);
    Haze(p, 5, 9, t * 0.8f, wideL + 300, wideR - 200, 1900, ceil_ + 100, 1100, 360, 3.2f, mix(kDusk, kNight, 0.25f), mix(kIce, kNight, 0.80f), 0.62f * storm, 420.0f * blast, true);
    const float drawn = sm(0.18f, 0.80f, run) * (1.0f - over) + 0.0f * after, trail = 0.05f + 1.15f * drawn * run;
    for (int i = 0; i < 64; ++i) {
        const float r = 420.0f + 2100.0f * std::sqrt(rnd(71, i)), a = rnd(72, i) * 2 * kPi + 0.9f * mech * (0.6f + 0.6f * rnd(73, i)), z = 5.0f + 6.0f * rnd(74, i), tw = 0.6f + 0.4f * std::sin(t * (3.0f + 4.0f * rnd(75, i)) + i);
        const V2 o{ dial.x + std::cos(a) * r, dial.y + std::sin(a) * r };
        const Tint c = i % 5 ? kIce : kGold;
        const float e = (0.55f + 0.35f * over) * sm(0.0f, 0.3f, t) * live;
        p.sprite(pRound, o, z * 1.7f, z * 1.7f, 0, c, 0.85f * tw * e * p.inside(o, true));
        if (drawn > 0.02f) {
            constexpr int kT = 9;
            V2 v[kT];
            for (int j = 0; j < kT; ++j) { const float b = a - trail * j / (kT - 1.0f); v[j] = { dial.x + std::cos(b) * r, dial.y + std::sin(b) * r }; }
            Strip(p, pTrail, v, kT, 0.62f * drawn * e, [&](float k, float& w, float& al) { w = z * 2.6f; al = (1.0f - k) * (1.0f - k); return c; });
        }
    }
    if (over > 0.0f) p.sprite(pRays, dial, 1700 + 700 * flash, 1700 + 700 * flash, 0.08f * t, { 0.80f, 0.92f, 1.0f }, (0.30f + 0.45f * flash) * over * sunk);

    // ---- light on things: dim, a breath with every tick, then the dial shines by itself
    const float seen = 0.13f + 0.08f * sm(0.1f, 0.4f, t) + 0.16f * tick * (t < kRun ? 1.0f : 0.0f) + 0.42f * woken + 0.10f * gather + 0.26f * over, him = 1.0f - sm(0.62f, 0.90f, out);
    const auto shade = [&](V2 at) {
        const float d = std::hypot(at.x - dial.x, at.y - dial.y), wave = hit > 0.0f ? std::exp(-std::pow((d - after * 3600.0f) / 330.0f, 2.0f)) * std::exp(-hit * 2.0f) : 0.0f, glow = (0.10f * woken + 0.30f * over * sunk) * std::exp(-d / 700.0f) + 0.24f * flash, k = seen * (1.0f - 0.6f * sm(0.05f, 0.65f, out));
        return Tint{ cl((k + 0.80f * glow + 0.55f * wave) * live), cl((k + 0.95f * glow + 0.50f * wave) * live), cl((k * 1.04f + 1.05f * glow + 0.40f * wave) * live) };
    };
    const auto metal = [&](V2 at, float z, float big) {
        const Tint c = shade(at);
        const float b = (z < 0.0f ? 0.62f : 0.95f) * (1.0f - 0.55f * sm(1.5f, 2.6f, big));                                // dark where it goes by us
        return Tint{ cl(c.r * b), cl(c.g * b), cl(c.b * b) };
    };

    // ---- its rings. One lies as painted, two swing round the clock and come by before us
    const float swing = 0.9f * t + 5.9f * std::pow(run, 1.7f) + 0.10f * std::max(after - 0.28f, 0.0f), settle = sm(1.30f, 1.88f, t);
    Hoop flat{ { 800, 1420 }, 860.0f, deg(27.0f), 0.0f, deg(-1.0f) + 0.6f * sway }, one{ dial, 800.0f, deg(90.0f), 0.55f + swing, deg(17.0f) }, two{ dial, 890.0f, deg(90.0f), 2.1f - 0.8f * swing, deg(-34.0f) };
    one.yaw = mix(one.yaw, 0.48f + 2.0f * kPi, settle * settle); two.yaw = mix(two.yaw, -2.0f * kPi * 0.5f - 0.52f, settle * settle);
    const float near_ = std::exp(-std::pow((t - 1.45f) / 0.13f, 2.0f));             // once it comes right by before us
    two.r *= 1.0f + 0.95f * near_;
    const float thick = 30.0f + 26.0f * near_;
    {
        const int half = -1;
        Band(p, pRod, two, 0.3f, 6, thick, him, half, metal);
        Band(p, pRod, one, 0.0f, 6, 36.0f, him, half, metal);
        Band(p, pRail, flat, 0.30f * mech, 5, 92.0f, him, half, metal);
    }

    // ---- two lights on the rings: they race and meet at twelve
    const float race = sm(0.55f, 0.80f, t) * (1.0f - over);
    const auto runner = [&](int which, float at, float& z) {
        const float u = cl((at - 0.60f) / (kTwelve - 0.60f)), in = 1.0f - std::pow(u, 5.0f), a = (which ? -1.0f : 1.0f) * (2.0f * kPi * 2.15f * std::pow(u, 1.8f)) + (which ? 2.7f : 0.4f), tip = which ? 0.42f : -0.42f;
        const float x = std::cos(a) * 1000.0f * in, d = std::sin(a) * 1000.0f * in;
        z = d; const float big = 1700.0f / std::max(1700.0f - d * 0.9f, 500.0f);
        return V2{ dial.x + (x * std::cos(tip) - d * 0.30f * std::sin(tip)) * big, dial.y + (x * std::sin(tip) + d * 0.30f * std::cos(tip)) * big };
    };
    const auto lights = [&](int half) {
        if (race <= 0.01f) return;
        for (int w = 0; w < 2; ++w) {
            constexpr int kT = 22;
            V2 v[kT];
            float z_[kT];
            for (int j = 0; j < kT; ++j) v[j] = runner(w, t - 0.012f * j, z_[j]);
            const Tint c = w ? kGold : kIce;
            Strip(p, pTrail, v, kT, 0.95f * race, [&](float k, float& wd, float& e) { const int i = (int)(k * (kT - 1) + 0.5f); wd = 78.0f * (1.0f - 0.7f * k); e = (1.0f - k) * ((z_[i] >= 0.0f) == (half > 0) ? 1.0f : 0.0f); return mix(kHot, c, sm(0.0f, 0.4f, k)); });
            if ((z_[0] >= 0.0f) != (half > 0)) continue;
            p.sprite(pRound, v[0], 190, 190, 0, c, 0.75f * race); p.sprite(pRound, v[0], 58, 58, 0, kHot, race);
        }
    };
    lights(-1);

    // ---- the clock itself
    const auto body = [&](int id, int nx, int ny) { p.part(id, nx, ny, kWhite, him, [&](V2& o, float&, Tint& c) { o = hung(o); c = shade(o); }); };
    body(pClock, 7, 9);
    const float shine = (0.10f * sm(0.1f, 0.4f, t) + 0.20f * tick + 0.32f * woken + 0.30f * gather + 0.40f * over) * pulse * sunk;
    p.sprite(pRound, hung({ 960, 1330 }), 360, 300, 0.4f, { 1.0f, 0.86f, 0.56f }, 0.42f * shine);
    p.sprite(pRound, hung({ 800, 940 }), 520, 330, 0, kIce, 0.26f * shine);
    for (const V2 o : { V2{ 1030, 735 }, V2{ 1282, 760 }, V2{ 1068, 1802 }, V2{ 480, 760 } }) {                           // the soft lights that float before it in the painting
        const V2 at = hung({ o.x + 10.0f * std::sin(t * 1.3f + o.x), o.y + 12.0f * std::sin(t * 1.1f + o.y) });
        p.sprite(pRound, at, 74, 74, 0, kIce, 0.55f * (0.25f + 0.75f * cl(shine * 1.4f)) * him); p.sprite(pRound, at, 36, 36, 0, kHot, 0.90f * (0.22f + 0.78f * cl(shine * 1.4f)) * him);
    }
    // the hours light up as the hand goes over them, and all at twelve
    for (int i = 0; i < 12; ++i) {
        const float a = i / 12.0f, gone = hours - a - std::floor(hours - a), fast = 0.10f + 0.55f * sm(0.1f, 0.7f, run), e = i > 3 && i < 9 ? 0.0f : 1.0f;
        const float lit = std::max(woken * std::exp(-gone / fast) * (1.0f - over), over * sunk * (0.55f + 0.45f * std::exp(-std::max(after - 0.03f * i, 0.0f) * 4.0f)));
        const V2 o = hung({ kDial.x + std::sin(a * 2 * kPi) * 535.0f, kDial.y - std::cos(a * 2 * kPi) * 525.0f });
        p.sprite(pRound, o, 120, 120, 0, kGold, 0.62f * lit * e); p.sprite(pRound, o, 46, 46, 0, { 1.0f, 0.93f, 0.78f }, 0.38f * lit * e);
    }
    // its hands, of silver, with the painting's spearhead at their ends; quick, they leave a fan of light behind them
    const float speed = run > 0.0f && run < 1.0f ? std::pow(run, 1.7f) : 0.0f;
    const auto hand = [&](float turn, float len, float wide, float head, float alpha, bool ghost) {
        const float a = (turn - 0.25f) * 2.0f * kPi + sway, ca = std::cos(a), sa = std::sin(a);
        V2 v[4];
        for (int i = 0; i < 4; ++i) { const float r = mix(-110.0f, len, i / 3.0f); v[i] = { dial.x + ca * r, dial.y + sa * r }; }
        const Tint c = shade(dial);
        const Tint lit_{ cl(c.r * 1.15f + 0.20f * shine), cl(c.g * 1.15f + 0.20f * shine), cl(c.b * 1.15f + 0.24f * shine) };
        Strip(p, pRod, v, 4, alpha * him, [&](float, float& w, float&) { w = wide; return ghost ? kIce : lit_; });
        Set(p, pSpade, v[3], a, head, ghost ? kIce : lit_, alpha * him);
    };
    for (int i = 5; i > 0 && speed > 0.05f; --i) hand(Turned(t - 0.006f * i), 400.0f, 20.0f, 0.62f, 0.26f * speed * (1.0f - i / 6.0f), true);
    hand(hours / 12.0f + (t < kTwelve ? -0.02f * (1.0f - run) : 0.0f) + (5.0f / 12.0f) * (run < 1.0f ? 1.0f - run : 0.0f) - (5.0f / 12.0f) * cl(run) , 215.0f, 32.0f, 0.60f, 1.0f, false);
    hand(hours, 400.0f, 24.0f, 0.62f, 1.0f, false);
    p.sprite(pRound, dial, 44, 44, 0, kWhite, 0.8f * cl(seen * 1.2f) * him * live); p.sprite(pRound, dial, 150, 150, 0, kIce, 0.7f * shine);

    lights(1);
    Band(p, pRail, flat, 0.30f * mech, 5, 92.0f, him, 1, metal);
    body(pCat, 2, 3);
    // moons on the flat ring
    for (int i = 0; i < 2; ++i) {
        const V3 v = On(flat, (i ? 2.75f : 0.35f) + 0.30f * mech);
        float big = 1.0f;
        const V2 o = Seen(flat, v, big);
        Set(p, i ? pMoon2 : pMoon, { o.x, o.y - 62.0f * big }, 0.0f, (i ? 0.95f : 1.35f) * big, metal(o, v.z, 1.0f), him);
    }
    Band(p, pRod, one, 0.0f, 6, 36.0f, him, 1, metal);
    Band(p, pRod, two, 0.3f, 6, thick, him, 1, metal);

    // ---- twelve
    if (hit > -0.03f) {
        const float a = sm(-0.03f, 0.02f, hit) * live;
        p.sprite(pRound, dial, 1900, 1800, 0, { 0.55f, 0.80f, 1.0f }, 0.62f * flash * flash * a); p.sprite(pRound, dial, 620, 620, 0, { 1.0f, 0.95f, 0.84f }, 0.90f * flash * flash * a);
        const float r = 5000.0f * after, e = std::exp(-after * 4.2f);
        if (e > 0.03f) { constexpr int kN = 49; V2 v[kN]; for (int i = 0; i < kN; ++i) { const float b = i * 2 * kPi / (kN - 1); v[i] = { dial.x + std::cos(b) * r, dial.y + std::sin(b) * r }; } Strip(p, pTrail, v, kN, 0.75f * e, [&](float, float& w, float&) { w = 60.0f + 420.0f * after * 2.0f; return Tint{ 1.0f, 0.90f, 0.72f }; }); }
        for (int i = 0; i < 42; ++i) {                                                                                    // sparks that fly out, stand in the air while time stands, and sink
            const float b = rnd(61, i) * 2 * kPi, far = 330.0f + 1150.0f * rnd(62, i), x = after, k = 1.0f - std::exp(-x * 9.0f), z = 14.0f * (0.5f + rnd(64, i));
            const V2 o{ dial.x + std::cos(b) * far * k, dial.y + std::sin(b) * far * k + 330.0f * std::pow(std::max(x - 0.30f, 0.0f), 2.0f) };
            p.sprite(pRound, o, z, z, 0, i % 3 ? kGold : kHot, 0.9f * (1.0f - sm(0.65f, 1.35f, x)) * live * p.inside(o, true));
        }
    }

    // ---- mist under it, thrown aside, and over all of it at the end
    const float lit = 0.34f + 0.34f * woken + 0.30f * over;
    Haze(p, 31, 9, t, wideL, wideR, ground + 30, ground - 330, 950, 230, 2.8f, { 0.10f * lit, 0.34f * lit, 0.78f * lit }, { 0.30f * lit, 0.22f * lit, 0.66f * lit }, 0.80f * sm(0.0f, 0.3f, t) * live, 420.0f * blast);
    const float close = sm(0.10f, 0.62f, out);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, wideL + 200, wideR - 200, ground - 100, ceil_ + 250, 1000, 420, 1.6f, { 0.03f, 0.06f, 0.20f }, { 0.08f, 0.05f, 0.20f }, 0.70f * close * (1.0f - 0.6f * black), 0.0f, true);
    const float last = sm(0.25f, 0.55f, out) * (1.0f - sm(0.82f, 0.99f, out));
    p.sprite(pRound, hung(kMoon), 260, 210, 0, { 1.0f, 0.86f, 0.56f }, 0.5f * last); p.sprite(pRound, hung(kMoon), 100, 84, 0, { 1.0f, 0.95f, 0.82f }, 0.6f * last);
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::temporis
