// ui/signature_sibylonetter.cpp: Deathrall Sibylonetter, a machine on strings. He hangs limp in the dark, one finger
// twitching. The strings are pulled, one shoulder, the other, then all of him: he snaps upright and his eyes light.
// Both arms are winched open, notch by notch, mist welling up round him, and then the claws cross. Nothing he does is smooth: every joint jumps, rings and stands still. At the end the strings let go of him.
#include "signature_sibylonetter.hpp"
#include "signature_pen.hpp"
#include <algorithm>
#include <iterator>

namespace kaidan::signature_fx::sibylonetter {
namespace {
using namespace pen;
#include "sibylonetter_parts.inc"

constexpr float kPull[3] = { 0.42f, 0.60f, 0.80f };    // the strings are pulled
constexpr float kRise = kPull[2];
constexpr float kNotch[3] = { 1.20f, 1.38f, 1.56f };   // the arms are winched open
constexpr float kStrike = 1.92f;
constexpr float kCut[3] = { 2.76f, 2.84f, 2.90f };     // the strings let go
constexpr V2 kHang{ 850, 430 }, kElbow{ 1585, 648 }, kWrist[2] = { { 167, 827 }, { 1318, 892 } };     // left and right on the screen
constexpr V2 kEyes[3] = { { 773, 455 }, { 761, 502 }, { 689, 520 } }, kCrown{ 712, 333 };
constexpr Tint kWhite{ 1, 1, 1 }, kClaw{ 0.52f, 0.20f, 1.0f }, kHot{ 0.94f, 0.86f, 1.0f }, kRed{ 1.0f, 0.16f, 0.22f }, kBlue{ 0.30f, 0.42f, 1.0f }, kNight{ 0.09f, 0.05f, 0.20f }, kViolet{ 0.30f, 0.14f, 0.56f }, kMagenta{ 0.62f, 0.10f, 0.50f }, kVoid{ 0.012f, 0.007f, 0.028f };

// A pull on a string: it is there at once, rings, and stands still.
float Jerk(float x, float ring = 52.0f, float dead = 17.0f) { return x <= 0.0f ? 0.0f : 1.0f - std::exp(-x * dead) * std::cos(x * ring); }
// A joint that twitches: it holds still, jumps somewhere else, holds still. -1 to 1.
float Tick(float t, int seed, float rate) {
    const float at = t * rate + rnd(seed, 1), n = std::floor(at);
    const auto to = [&](int i) { return rnd(seed + 2, i) < 0.42f ? 0.0f : 2.0f * rnd(seed + 3, i) - 1.0f; };
    return mix(to((int)n - 1), to((int)n), Jerk((at - n) / rate, 88.0f, 34.0f));
}
float Bump(float x, float len) { return x <= 0.0f || x >= len ? 0.0f : std::sin(kPi * x / len); }

struct Pose {
    float t = 0;
    V2 off{};                                          // how far he hangs from where he is painted
    float turn = 0, swing = 0;                         // his turn on the strings; how far his robe trails behind
    float arm[2]{}, fore = 0;                          // the two hands; the rod that carries the right one
    float open[2]{}, curl[2]{}, twitch = 0;            // fingers: spread, bent, how wildly they jump
    float small = 0;
};

Pose PoseAt(float t) {
    Pose q;
    q.t = t;
    const float hit = t - kStrike, after = std::max(hit, 0.0f), strike = sm(-0.07f, 0.045f, hit), y1 = Jerk(t - kPull[0]), y2 = Jerk(t - kPull[1]), y3 = Jerk(t - kPull[2], 46.0f, 13.0f);
    const float open = (Jerk(t - kNotch[0]) + Jerk(t - kNotch[1]) + Jerk(t - kNotch[2])) / 3.0f * (1.0f - strike), ring = hit > 0.0f ? std::exp(-after * 9.0f) * std::cos(after * 44.0f) : strike;
    const float c1 = sm(0.0f, 0.16f, t - kCut[0]), c2 = sm(0.0f, 0.17f, t - kCut[1]), c3 = sm(0.0f, 0.30f, t - kCut[2]), sway = std::sin(t * 2.3f);
    const float slow = Tick(t, 71, 4.3f), calm = sm(0.0f, 0.3f, t - kRise);
    q.off = { 26.0f * (1.0f - y3) * sway - 34.0f * y1 * (1.0f - y2) + 30.0f * y2 * (1.0f - y3) - 26.0f * strike * (1.0f - sm(0.1f, 0.7f, hit)) + 5.0f * slow * calm,
              210.0f * (1.0f - y3) - 46.0f * y1 * (1.0f - y3) - 58.0f * y2 * (1.0f - y3) - 34.0f * open + 26.0f * ring + 4.0f * Tick(t, 74, 5.1f) * calm + 40.0f * c1 + 60.0f * c2 + 210.0f * c3 };
    q.turn = deg(11.0f) * (1.0f - y3) + deg(2.5f) * sway * (1.0f - y3) - deg(21.0f) * y1 * (1.0f - y3) + deg(17.0f) * y2 * (1.0f - y3) + deg(2.4f) * open - deg(3.4f) * ring + deg(0.9f) * slow * calm - deg(9.0f) * c1 + deg(17.0f) * c2 - deg(3.0f) * c3;
    // Hands: hanging; each thrown up as its string is pulled; winched out to the sides; then across.
    const float up1 = Bump(t - kPull[0], 0.30f), up2 = Bump(t - kPull[1], 0.32f), all = Bump(t - kPull[2], 0.40f);
    q.arm[0] = -deg(17.0f) * (1.0f - y1) + deg(46.0f) * up1 + deg(30.0f) * all + deg(116.0f) * open - deg(15.0f) * ring + deg(2.6f) * Tick(t, 81, 5.7f) * calm - deg(18.0f) * c1;
    q.fore = deg(9.0f) * (1.0f - y2) - deg(34.0f) * up2 - deg(20.0f) * all - deg(70.0f) * open + deg(9.0f) * ring + deg(1.6f) * Tick(t, 84, 4.9f) * calm - deg(12.0f) * c2;
    q.arm[1] = -deg(38.0f) * (1.0f - y2) - deg(20.0f) * up2 - deg(24.0f) * all - deg(72.0f) * open + deg(13.0f) * ring + deg(2.4f) * Tick(t, 87, 6.1f) * calm - deg(44.0f) * c2;
    for (int i = 0; i < 2; ++i) {
        const float cut = i ? c2 : c1, limp = 1.0f - (i ? y2 : y1);
        q.open[i] = -deg(5.0f) * limp + deg(17.0f) * open + deg(11.0f) * (i ? up2 : up1) + deg(8.0f) * all + deg(7.0f) * ring - deg(6.0f) * cut;
        q.curl[i] = deg(9.0f) * limp - deg(13.0f) * open * (1.0f - sm(-0.16f, -0.06f, hit)) + deg(15.0f) * open * sm(-0.16f, -0.06f, hit) - deg(6.0f) * ring + deg(12.0f) * cut;
    }
    q.twitch = 0.30f + 0.22f * y1 + 0.26f * y3 + 0.26f * open - 0.45f * strike * std::exp(-after * 5.0f) - 0.5f * c3;
    q.small = deg(16.0f) * (1.0f - y3) + deg(10.0f) * open - deg(8.0f) * ring + deg(14.0f) * c3;
    // The robe is a moment late in all of it.
    return q;
}

// Himself: one solid piece on his strings, only the robe, the tail and its fringe trail after him.
V2 Him(V2 p, const Pose& q) {
    const float low = sm(1120.0f, 1950.0f, p.y), side = sm(560.0f, 830.0f, std::fabs(p.x - 850.0f)) * sm(1000.0f, 1300.0f, p.y), at = p.x;
    p.x += low * (q.swing * 210.0f + 13.0f * std::sin(q.t * 2.1f + p.y * 0.0055f)) + side * 15.0f * std::sin(q.t * 3.1f - p.y * 0.007f);
    p.y += low * 12.0f * std::sin(q.t * 2.4f + at * 0.006f);
    p = Turn(p, kHang, q.turn);
    return { p.x + q.off.x, p.y + q.off.y };
}
V2 On(V2 p, V2 root, float turn, const Pose& q) {      // carried by him at `root`, turned about it
    const V2 o = Turn(root, kHang, q.turn);
    p = Turn(p, root, turn + q.turn);
    return { o.x + p.x - root.x + q.off.x, o.y + p.y - root.y + q.off.y };
}
V2 Rod(V2 p, const Pose& q) { return On(p, kElbow, q.fore, q); }
V2 Hand(V2 p, const Pose& q, int i) {
    if (!i) return On(p, kWrist[0], q.arm[0], q);
    return Rod(Turn(p, kWrist[1], q.arm[1]), q);
}
// A finger: its three hinges, its tip, which way it goes when the hand opens and when it closes.
struct Digit { int id, hand; V2 at[3], tip; float open, curl; int nx, ny; };
constexpr Digit kDigits[] = {
    { pLf5, 0, { { 127, 973 }, { 117, 1133 }, { 63, 1223 } }, { 238, 1320 }, 1.0f, -1.0f, 12, 18 }, { pLf4, 0, { { 160, 973 }, { 177, 1163 }, { 200, 1257 } }, { 430, 1347 }, 0.55f, -1.0f, 15, 18 }, { pLf3, 0, { { 207, 1013 }, { 247, 1110 }, { 310, 1227 } }, { 609, 1421 }, 0.12f, -1.0f, 18, 20 },
    { pLf2, 0, { { 267, 960 }, { 320, 987 }, { 380, 1057 } }, { 611, 1358 }, -0.40f, -1.0f, 18, 20 }, { pLf1, 0, { { 293, 853 }, { 373, 887 }, { 493, 920 } }, { 735, 1167 }, -1.0f, 1.0f, 20, 15 },
    { pRfb, 1, { { 1057, 800 }, { 879, 814 }, { 746, 833 } }, { 660, 900 }, 0.25f, -1.0f, 16, 6 }, { pRth, 1, { { 1168, 962 }, { 1020, 1051 }, { 909, 1125 } }, { 685, 1405 }, -1.0f, 1.0f, 20, 18 }, { pRf1, 1, { { 1005, 725 }, { 872, 633 }, { 746, 658 } }, { 595, 1150 }, 1.0f, -1.0f, 20, 20 },
    { pRf2, 1, { { 1057, 777 }, { 901, 770 }, { 746, 792 } }, { 446, 1084 }, 0.55f, -1.0f, 24, 12 }, { pRf3, 1, { { 1072, 866 }, { 953, 888 }, { 820, 888 } }, { 422, 1140 }, -0.10f, -1.0f, 24, 11 } };
struct Hinges { float turn[3]; };
Hinges Bent(int n, const Pose& q) {
    const Digit& d = kDigits[n];
    Hinges h;
    for (int i = 0; i < 3; ++i) h.turn[i] = (i ? 0.25f : 1.0f) * d.open * q.open[d.hand] + d.curl * q.curl[d.hand] * (i ? 0.9f : 0.6f) + q.twitch * deg(i == 0 ? 6.5f : i == 1 ? 9.0f : 11.0f) * Tick(q.t, 100 + n * 10 + i * 3, 5.0f + 2.6f * rnd(5, n * 3 + i));
    return h;
}
V2 Finger(V2 p, int n, const Hinges& h) {              // stiff between its hinges
    const Digit& d = kDigits[n];
    const V2 at = p;
    for (int i = 2; i >= 0; --i) {
        const V2 a = d.at[i ? i - 1 : 0], b = i < 2 ? d.at[i + 1] : d.tip;
        const float x = b.x - a.x, y = b.y - a.y;
        p = Turn(p, d.at[i], h.turn[i] * sm(-16.0f, 16.0f, ((at.x - d.at[i].x) * x + (at.y - d.at[i].y) * y) / std::hypot(x, y)));
    }
    return p;
}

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
        o.x += push * (o.x < 850.0f ? -1.0f : 1.0f);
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
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float rise = t - kRise, hit = t - kStrike, after = std::max(hit, 0.0f), out = cl((t - kCut[0]) / (kEnd - kCut[0]));
    const float vis = sm(0.0f, 0.20f, t) * (1.0f - sm(0.78f, 1.0f, out)), black = sm(0.30f, 0.72f, out), live = 1.0f - black;
    const float woken = sm(-0.02f, 0.05f, rise), blow = rise < 0.0f ? 0.0f : std::exp(-rise * 5.0f), flash = hit < 0.0f ? 0.0f : std::exp(-hit * 6.0f), blast = sm(-0.04f, 0.05f, hit) * std::exp(-after * 2.4f), over = sm(-0.02f, 0.05f, hit);
    float pull = 0.0f;                                                                                                   // the strings sing
    for (const float at : { kPull[0], kPull[1], kPull[2], kNotch[0], kNotch[1], kNotch[2] }) if (t > at) pull = std::max(pull, std::exp(-(t - at) * 9.0f));
    const float notch = t < kNotch[0] ? 0.0f : (sm(0, 0.05f, t - kNotch[0]) + sm(0, 0.05f, t - kNotch[1]) + sm(0, 0.05f, t - kNotch[2])) / 3.0f * (1.0f - over);

    Pose q = PoseAt(t);
    { const Pose b = PoseAt(t - 0.09f); q.swing = std::clamp((b.turn - q.turn) * 2.2f + (b.off.x - q.off.x) * 0.006f, -0.8f, 0.8f); }
    const float s = 7.0f * blow * blow + 17.0f * flash * flash + 3.0f * pull * pull;
    q.off.x += s * std::sin(t * 83.0f); q.off.y += s * std::sin(t * 97.0f + 1.0f);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.240f, 0.275f, sm(0.0f, 0.8f, t)) + 0.085f * sm(-0.02f, 0.06f, rise) + 0.016f * sm(0.25f, 0.5f, rise) + 0.010f * blow - 0.022f * notch + 0.070f * sm(-0.08f, 0.05f, hit) + 0.018f * flash + 0.008f * sm(0.0f, 0.9f, hit) - 0.026f * sm(0.0f, 0.8f, out);
    p.midx = 850.0f; p.midy = 1000.0f; p.ox = bx; p.oy = ds.y * mix(0.45f, 0.505f, sm(-0.05f, 0.1f, rise));
    dl->PushTexture(pic);
    const float dim = 0.95f * vis;
    p.dark(pRound, kVoid, dim);
    p.show = vis;
    const float ground = p.below(), top = p.above(), left = 850.0f - bx / (p.size * p.u), right = 850.0f + (ds.x - bx) / (p.size * p.u);

    Hinges hinge[std::size(kDigits)];
    V2 tip[std::size(kDigits)];
    for (int i = 0; i < (int)std::size(kDigits); ++i) { hinge[i] = Bent(i, q); tip[i] = Hand(Finger(kDigits[i].tip, i, hinge[i]), q, kDigits[i].hand); }
    const float hold = (0.10f * sm(0.2f, 0.5f, t) + 0.20f * woken + 0.62f * notch + 0.62f * over + 0.6f * flash) * (0.94f + 0.06f * std::sin(t * 33.0f)) * (1.0f - sm(0.05f, 0.55f, out));

    // ---- the hall behind him: a cold light from above, where the strings go, and violet haze
    const float storm = (0.26f * sm(0.05f, 0.4f, t) + 0.22f * pull * (1.0f - woken) + 0.44f * woken + 0.16f * blow + 0.30f * over) * (1.0f - 0.30f * notch) * live;
    Air(p, pRound, { 850, 900 }, 2500, 1750, mix({ 0.07f, 0.07f, 0.26f }, { 0.22f, 0.06f, 0.36f }, over), 0.95f * cl(storm * 1.7f));
    p.sprite(pShafts, { 850, top + 620 }, 1900, 1050, 0.03f * std::sin(t * 1.3f), mix(kBlue, { 0.62f, 0.50f, 1.0f }, 0.4f), (0.12f * sm(0.1f, 0.5f, t) + 0.12f * woken + 0.16f * pull) * live);
    Air(p, pRound, { 850, 1050 }, 1500, 1250, { 0.42f, 0.10f, 0.72f }, (0.50f * notch + 0.42f * over) * live);
    Haze(p, 5, 10, t * 0.8f, left + 300, right - 200, 1500, top + 100, 1000, 330, 3.2f, mix(kViolet, kBlue, 0.25f), mix(kNight, kMagenta, 0.35f + 0.35f * over), 0.92f * storm, 380.0f * blow + 520.0f * blast, true);
    if (hit > -0.01f) p.sprite(pRays, { 620, 1120 }, 2200, 2200, 0.10f * t, { 0.62f, 0.36f, 1.0f }, 0.50f * flash);

    // ---- what light falls on him
    const V2 eye = Him(kEyes[0], q);
    const float seen = 0.10f + 0.09f * sm(0.1f, 0.4f, t) + 0.30f * pull * (1.0f - woken) + 0.62f * woken + 0.22f * blow - 0.16f * notch + 0.22f * over, wave = after * 4800.0f, him = 1.0f - sm(0.56f, 0.86f, out), dead = 1.0f - 0.55f * sm(0.05f, 0.4f, out);
    const auto shade = [&](V2 at, Tint& c, float far) {
        float glow = 0.0f;
        for (int i : { 1, 3, 6, 9 }) { const float d2 = (at.x - tip[i].x) * (at.x - tip[i].x) + (at.y - tip[i].y) * (at.y - tip[i].y); glow += std::exp(-d2 / (330.0f * 330.0f)); }
        const float de = std::hypot(at.x - eye.x, at.y - eye.y), red = 0.13f * std::exp(-de / 200.0f) * woken, high = sm(1300.0f, 100.0f, at.y), dw = std::hypot(at.x - 600.0f, at.y - 1150.0f), run = hit > 0.0f ? std::exp(-std::pow((dw - wave) / 460.0f, 2.0f)) * std::exp(-hit * 1.8f) : 0.0f;
        const float k = seen * mix(0.80f, 1.10f, high) * dead;
        glow *= 0.34f * hold * far;
        c = { cl((k * 0.98f + 0.62f * glow + red + 0.40f * run) * live), cl((k * 0.95f + 0.34f * glow + 0.05f * red + 0.28f * run) * live), cl((k * 1.08f + 1.05f * glow + 0.10f * red + 0.55f * run) * live) };
    };
    const auto body = [&](const Pen& w, int id, int nx, int ny, float dark, float alpha, auto&& move) {
        w.part(id, nx, ny, kWhite, him * alpha, [&](V2& o, float&, Tint& c) { o = move(o); shade(o, c, 1.0f); c = { c.r * dark, c.g * dark, c.b * dark }; });
    };

    // ---- mist that wells up behind him and rolls off his shoulders
    const float well = (0.35f * sm(0.1f, 0.6f, t) + 0.45f * woken + 0.35f * notch + 0.30f * over) * live;
    Haze(p, 13, 9, t * 0.9f, 60, 1640, 1750, 420, 760, 260, 2.4f, { 0.34f, 0.22f, 0.74f }, { 0.50f, 0.14f, 0.52f }, 0.55f * well, 260.0f * blow + 420.0f * blast, true);

    // ---- the strings. They come down out of the dark, sing when they are pulled, and drop when they let go
    const auto thread = [&](V2 o, float slant, int seed, float cut, float strong) {
        constexpr int kN = 14;
        const float gone = sm(0.0f, 0.34f, t - cut), e = strong * (0.20f * sm(0.05f, 0.4f, t) + 0.55f * pull + 0.22f * woken) * (1.0f - gone) * (1.0f - 0.5f * over);
        if (e <= 0.01f) return;
        V2 v[kN];
        const V2 z{ o.x + slant * (o.y - top + 60.0f), top - 60.0f };
        const float shiver = (5.0f + 26.0f * pull) * std::sin(t * 120.0f + seed);
        for (int i = 0; i < kN; ++i) {
            const float k = (float)i / (kN - 1), mid = std::sin(kPi * k);
            v[i] = { mix(o.x, z.x, k) + mid * (shiver + 190.0f * gone * std::sin(k * 7.0f + seed + t * 9.0f)), mix(o.y, z.y, k) + 520.0f * gone * gone * k };
        }
        Strip(p, pThread, v, kN, e * live, [&](float k, float& w, float& a) { w = 10.0f + 6.0f * pull; a = mix(1.0f, 0.25f, k); return Tint{ 0.80f, 0.80f, 1.0f }; });
    };
    thread(On({ 215, 480 }, { 400, 700 }, q.small, q), -0.10f, 1, kCut[0], 0.7f); thread(On({ 1600, 455 }, { 1400, 610 }, -q.small, q), 0.12f, 2, kCut[1], 0.7f);
    thread(Him({ 470, 300 }, q), -0.16f, 3, kCut[0], 0.8f); thread(Him({ 1190, 250 }, q), 0.13f, 4, kCut[1], 0.8f); thread(Him({ 910, 170 }, q), 0.02f, 5, kCut[2], 0.8f);

    // ---- ribbons and the two small hands, behind him
    for (int i = 0; i < 2; ++i) body(p, i ? pRibR : pRibL, 5, 14, 0.80f, 0.96f, [&](V2 o) {
        const float far = i ? sm(1240.0f, 1640.0f, o.x) : sm(460.0f, 40.0f, o.x);
        o.y += far * (26.0f * std::sin(t * 3.0f - far * 3.0f + i) - 60.0f * q.swing); o.x += far * 16.0f * std::sin(t * 2.3f + o.y * 0.006f);
        return Him(o, q);
    });
    for (int i = 0; i < 2; ++i) {
        const V2 root = i ? V2{ 1400, 610 } : V2{ 400, 700 }, wrist = i ? V2{ 1500, 505 } : V2{ 262, 560 };
        const float turn = (i ? -1.0f : 1.0f) * q.small + deg(3.5f) * Tick(t, 131 + i * 7, 5.0f), flick = deg(8.0f) * Tick(t, 141 + i * 7, 7.0f), grab = deg(6.0f) * Tick(t, 151 + i * 7, 9.0f);
        body(p, i ? pSmallR : pSmallL, 12, 10, 0.82f, 1.0f, [&](V2 o) {
            const float d = i ? o.x - wrist.x : wrist.x - o.x;
            o = Turn(o, wrist, flick * sm(-14.0f, 14.0f, d) + grab * sm(90.0f, 130.0f, d));
            return On(o, root, turn, q);
        });
    }

    // ---- himself
    body(p, pBody, 20, 26, 1.0f, 1.0f, [&](V2 o) { return Him(o, q); });
    if (woken > 0.0f || t > 0.2f) {
        const float blink = t < kRise ? 0.22f * (Tick(t, 161, 9.0f) > 0.25f ? 1.0f : 0.0f) * sm(0.15f, 0.3f, t) : 1.0f, stare = (0.62f + 0.38f * blow + 0.25f * notch + 0.30f * flash) * blink * (1.0f - sm(0.80f, 0.97f, out)) * (out > 0.25f && Tick(t, 163, 17.0f) > 0.35f ? 0.35f : 1.0f);
        for (int i = 0; i < 3; ++i) {
            const V2 e = Him(kEyes[i], q);
            const float n = i ? 0.56f : 1.0f;
            p.sprite(pRound, e, 62 * n, 58 * n, 0, kRed, 0.72f * stare); p.sprite(pRound, e, 24 * n, 27 * n, 0, { 1.0f, 0.80f, 0.78f }, 0.92f * stare);
        }
        p.sprite(pRound, Him(kCrown, q), 95, 70, 0, kRed, 0.20f * stare);
    }

    // ---- his hands. A finger lies over or under the next as painted
    const auto hand = [&](const Pen& w, int side, float bright, auto&& place, auto&& colour) {
        for (int i = 0; i < (int)std::size(kDigits); ++i) if (kDigits[i].hand == side)
            w.part(kDigits[i].id, kDigits[i].nx, kDigits[i].ny, kWhite, him, [&](V2& o, float&, Tint& c) {
                const float claw = sm(230.0f, 90.0f, std::hypot(o.x - kDigits[i].tip.x, o.y - kDigits[i].tip.y));
                o = place(Finger(o, i, hinge[i])); colour(o, c); const float g = claw * bright; c = { cl(c.r + 0.55f * g), cl(c.g + 0.45f * g), cl(c.b + 0.9f * g) };
            });
        w.part(side ? pPalmR : pPalmL, 5, 5, kWhite, him, [&](V2& o, float&, Tint& c) { o = place(o); colour(o, c); });
    };
    const auto lit = [&](V2 o, Tint& c) { shade(o, c, 1.0f); };
    body(p, pFore, 4, 4, 1.0f, 1.0f, [&](V2 o) { return Rod(o, q); });
    for (int i = 0; i < (int)std::size(kDigits); ++i) if (i != 5) {
        const Digit& d = kDigits[i];
        const V2 mid = Hand(Finger({ mix(d.at[2].x, d.tip.x, 0.62f), mix(d.at[2].y, d.tip.y, 0.62f) }, i, hinge[i]), q, d.hand);
        p.sprite(pRound, mid, 0.62f * std::hypot(tip[i].x - mid.x, tip[i].y - mid.y) + 90.0f, 74.0f, std::atan2(tip[i].y - mid.y, tip[i].x - mid.x), kClaw, 0.46f * cl(hold) * live);
    }
    hand(p, 0, 0.55f * cl(hold) * live, [&](V2 o) { return Hand(o, q, 0); }, lit);
    hand(p, 1, 0.55f * cl(hold) * live, [&](V2 o) { return Hand(o, q, 1); }, lit);
    thread(Hand({ 165, 668 }, q, 0), -0.05f, 6, kCut[0], 1.0f); thread(Rod({ 1592, 628 }, q), 0.06f, 7, kCut[1], 1.0f); thread(Hand({ 1330, 790 }, q, 1), 0.03f, 8, kCut[1], 1.0f);

    // ---- what the claws cut: each tip leaves its way through the air, which stays a moment and thins
    if (hit > -0.07f && hit < 0.75f) {
        constexpr int kN = 26;
        const float from = kStrike - 0.075f, to = std::min(t, kStrike + 0.022f), thin = 1.0f - sm(0.04f, 0.56f, hit), e = std::pow(thin, 0.7f) * live;
        V2 v[std::size(kDigits)][kN];
        for (int j = 0; j < kN; ++j) {
            const Pose b = PoseAt(mix(from, to, (float)j / (kN - 1)));
            for (int i = 0; i < (int)std::size(kDigits); ++i) if (i != 5) v[i][j] = Hand(Finger(kDigits[i].tip, i, Bent(i, b)), b, kDigits[i].hand);
        }
        for (int i = 0; i < (int)std::size(kDigits); ++i) if (i != 5 && i != 1 && i != 8) {
            const float n = 0.72f + 0.45f * rnd(9, i);
            Strip(p, pRibbon, v[i], kN, 0.24f * e, [&](float k, float& w, float& a) { w = 120.0f * n * std::pow(std::sin(kPi * mix(0.02f, 0.93f, k)), 0.8f) * (0.4f + 0.6f * thin); a = sm(0.0f, 0.3f, k); return Tint{ 0.55f, 0.24f, 1.0f }; });
            Strip(p, pRibbon, v[i], kN, 0.95f * e, [&](float k, float& w, float& a) { w = 30.0f * n * std::pow(std::sin(kPi * mix(0.02f, 0.94f, k)), 1.2f) * thin; a = sm(0.05f, 0.65f, k); return kWhite; });
        }
        p.sprite(pRound, { 620, 1130 }, 1700, 1500, 0, { 0.62f, 0.46f, 1.0f }, 0.62f * flash * flash * live);
        p.sprite(pRound, { 620, 1130 }, 520, 520, 0, kHot, 0.75f * flash * flash * live);
    }

    // ---- mist before him: it creeps up his robe, is drawn to the claws while the arms go out, and is torn open by the blow
    Haze(p, 17, 8, t + 5.0f, 40, 1660, 2080, 1420, 620, 190, 2.0f, { 0.30f, 0.20f, 0.70f }, { 0.44f, 0.12f, 0.50f }, 0.46f * well * (1.0f - 0.7f * flash), 200.0f * blow + 460.0f * blast, true);
    if (hold > 0.05f) for (int i = 0; i < 12; ++i) {
        const int d = i < 6 ? 1 + i % 3 : 6 + i % 4;
        const float ph = t / 0.95f + i / 12.0f, f = ph - std::floor(ph), k = rnd(23, (int)std::floor(ph) * 13 + i);
        const V2 o{ tip[d].x + (k - 0.5f) * 170.0f + 60.0f * std::sin(t * 1.7f + i), tip[d].y + 50.0f - 260.0f * f };
        p.sprite(pMist0 + i % 3, o, mix(110.0f, 330.0f, f), mix(50.0f, 130.0f, f), 0.6f * std::sin(t + i * 1.7f), mix(kClaw, kMagenta, k), 0.42f * cl(hold) * std::sin(kPi * f) * live * p.inside(o, true));
    }

    // ---- mist round the hem of his robe, thrown aside by pull and blow, over all of him at the end
    const float haze = 0.32f + 0.42f * woken + 0.26f * over;
    Haze(p, 31, 9, t, left, right, ground + 30, ground - 330, 900, 210, 2.8f, { 0.26f * haze, 0.18f * haze, 0.62f * haze }, { kMagenta.r * haze * 0.42f, kMagenta.g * haze * 0.8f, kMagenta.b * haze * 0.8f }, 0.95f * sm(0.0f, 0.3f, t) * live, 340.0f * blow + 420.0f * blast);
    const float close = sm(0.10f, 0.62f, out);
    if (close > 0.0f) Haze(p, 57, 12, t * 1.3f, left + 200, right - 200, ground - 100, top + 250, 900, 380, 1.6f, { 0.07f, 0.04f, 0.17f }, { 0.13f, 0.04f, 0.19f }, 0.70f * close * (1.0f - 0.6f * black), 0.0f, true);

    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::sibylonetter
