// ui/signature_tenshin.cpp: Kyoshin - Ten'en no Tenshin. She sinks out of the dark, folded in on herself, her head bowed
// and her eyes shut, and her cloth fills with the air and stands up round her like wings. A feather falls into her hand
// and becomes a flame. Out of that flame a red mist opens behind her like a fan; it lights her from her hand outward, she
// spreads her arms, straightens and opens her eyes. Then the flame leaves her hand. She watches it go and shuts her eyes
// again. Where it went the sky opens: a halo, and wide soft shafts of light down out of it. She is drawn up into them,
// her cloth trailing below her, until the light has her. Nothing strikes: she is a quiet, sorrowing thing.
#include "signature_tenshin.hpp"
#include "signature_pen.hpp"

namespace kaidan::signature_fx::tenshin {
namespace {
using namespace pen;
#include "tenshin_parts.inc"

constexpr float kLand = 1.55f;                         // the feather is in her hand, and the mist opens
constexpr float kFree = 2.62f;                         // the flame leaves it
constexpr float kLeave = 3.98f;                        // the light takes her
constexpr V2 kHand{ 1862, 1478 }, kHeart{ 1290, 1240 };
constexpr Tint kWhite{ 1, 1, 1 };

// How she is at one moment.
struct Pose {
    float t = 0;
    float flow = 0, wind = 0;                          // how far the air has carried her cloth, and how much of it there is
    float fall = 0;                                    // her cloth is left behind above her as she comes down
    float wing = 0;                                    // her cloth: -1 folded down and in, 0 as painted, 1 standing up round her
    float lean = 0;                                    // of all of her
    float chest = 0;                                   // her shoulders, and her head with them: 1 bowed, 0 as painted, below 0 lifted
    float lids = 0;                                    // 1 shut
    float arm = 0;                                     // the arm she holds out: 0 hanging, 1 as painted, a little more at most
    float breath = 0;
    float up = 0, small = 1, trail = 0;                // how far she has risen, how small she has become, how her cloth hangs after her
};

// An eyelid comes down: the paint above the lash line stretches, what is under it closes up.
V2 Lid(V2 p, float mid, float half, float peak, float ends, float foot, float shut) {
    const float u = (p.x - mid) / half, w = shut * sm(1.22f, 0.86f, std::fabs(u));
    if (w <= 0.0f || p.y < peak - 18.0f || p.y > foot) return p;
    const float lash = mix(peak, ends, std::min(u * u, 1.0f)), to = mix(lash, foot - 2.0f - 3.0f * std::min(u * u, 1.0f), w), top = peak - 18.0f;
    return { p.x, p.y <= lash ? mix(top, to, (p.y - top) / (lash - top)) : mix(to, foot, (p.y - lash) / std::max(foot - lash, 1.0f)) };
}

// Where a point of the painting is at this moment. One rule for all of her, smooth everywhere.
V2 Bend(V2 p, const Pose& q) {
    const V2 at = p;
    const float f = q.flow, big = 0.40f + 0.60f * q.wind;

    if (q.lids > 0.0f && at.y > 680.0f && at.y < 735.0f) {
        p = Lid(p, 1326, 21, 712.0f, 721, 729.0f, q.lids);
        p = Lid(p, 1417, 31, 709.5f, 714, 727.0f, q.lids);
    }
    // Her face is always as it was painted. Head, neck and shoulders are one piece: nothing here may bend or slide them.
    const float horn = sm(620.0f, 420.0f, at.y);                                                            // only the fine tips of her crown are never quite still
    p.x += horn * 4.0f * std::sin(q.t * 2.6f + at.x * 0.01f);
    // she breathes
    const float upper = sm(1750.0f, 1100.0f, at.y);
    p.y -= upper * 6.0f * q.breath;
    p = Turn(p, { 1330, 1560 }, deg(1.2f) * q.chest * sm(1720.0f, 1040.0f, at.y));

    // the arm she holds out, from the shoulder; the sleeve follows less than the hand
    const float arm = sm(1500.0f, 1800.0f, at.x) * sm(1000.0f, 1330.0f, at.y) * sm(2150.0f, 1570.0f, at.y) * sm(2520.0f, 1930.0f, at.x);
    if (arm > 0.0f) {
        const V2 sh{ 1560, 1110 };
        p = Turn(p, sh, (deg(19.0f) * (1.0f - q.arm) + deg(0.9f) * std::sin(q.t * 1.7f + 0.6f)) * arm);
        p.x -= arm * 60.0f * (1.0f - q.arm);
        const float hand = sm(1775.0f, 1840.0f, at.x) * sm(1330.0f, 1410.0f, at.y) * sm(1760.0f, 1560.0f, at.y) * sm(2160.0f, 1930.0f, at.x);
        if (hand > 0.0f) p = Turn(p, Turn({ 1800, 1400 }, sh, deg(19.0f) * (1.0f - q.arm)), (deg(17.0f) * (1.0f - q.arm) + deg(2.6f) * std::sin(q.t * 1.9f)) * hand);
    }
    // the other sleeve
    const float sleeve = sm(960.0f, 640.0f, at.x) * sm(1080.0f, 1300.0f, at.y) * sm(1900.0f, 1600.0f, at.y) * sm(80.0f, 280.0f, at.x);
    if (sleeve > 0.0f) p = Turn(p, { 1080, 1120 }, (deg(-15.0f) * (1.0f - q.arm) + deg(1.1f) * std::sin(q.t * 1.5f + 2.2f)) * sleeve);

    // her cloth: held where she stands, and the further out the more the air has it
    const float dx = at.x - mix(1330.0f, 1180.0f, cl((at.y - 900.0f) / 1300.0f)), side = dx < 0.0f ? -1.0f : 1.0f, d = std::fabs(dx), lag = side < 0.0f ? 0.0f : 1.9f;
    const float w = sm(190.0f, 1350.0f, d) * sm(1020.0f, 1550.0f, at.y + 0.40f * d);
    p.y += w * big * (62.0f * std::sin(f - d * 0.0040f + lag) + 18.0f * std::sin(f * 2.0f - d * 0.0092f + lag));
    p.x += w * big * 34.0f * std::sin(f * 0.85f - d * 0.0034f - at.y * 0.0016f + lag + 1.1f);
    // the loose ribbons, high on both sides, run with it: waves go out along them
    const float ribbon = sm(620.0f, 1250.0f, d) * sm(1980.0f, 1720.0f, at.y);
    p.y += ribbon * big * (40.0f * std::sin(f * 1.7f - d * 0.0105f + lag) + 10.0f * std::sin(f * 2.9f - d * 0.0200f));
    p.x -= ribbon * big * side * 26.0f * (0.5f + 0.5f * std::sin(f * 1.1f - d * 0.0050f + lag));
    // the hem, before her
    const float hem = sm(1750.0f, 2750.0f, at.y) * sm(1000.0f, 350.0f, d);
    p.x += hem * big * (27.0f * std::sin(f * 1.05f - at.y * 0.0046f + at.x * 0.0022f) + 6.0f * std::sin(f * 2.1f - at.y * 0.0100f));
    // folded in or thrown up: all her cloth turns about her heart, the further out the more, each side its own way
    if (q.wing != 0.0f) {
        const float ex = at.x - kHeart.x, ey = at.y - kHeart.y, way = std::clamp(ex / 620.0f, -1.0f, 1.0f), far_k = sm(330.0f, 1650.0f, std::hypot(ex, ey)) * sm(900.0f, 1250.0f, at.y + 0.25f * std::fabs(ex))
                          * mix(1.0f, sm(140.0f, 760.0f, std::fabs(ex)), cl(-q.wing * 2.0f));                  // folding does not press her legs together
        p = Turn(p, kHeart, -deg(q.wing > 0.0f ? 25.0f : 30.0f) * q.wing * far_k * way * (1.5f - 0.5f * way * way));
        p.x += (p.x - kHeart.x) * (q.wing > 0.0f ? -0.03f : 0.13f) * q.wing * far_k;
    }
    // and all of it is late: it hangs in the air while she sinks, then comes down round her
    if (q.fall != 0.0f) {
        const float k = q.fall * sm(260.0f, 1450.0f, d) * sm(1000.0f, 1500.0f, at.y);
        p.y -= 190.0f * k; p.x -= side * 70.0f * k;
        p.y -= 90.0f * q.fall * hem;
    }
    p = Turn(p, { 1290, 1750 }, q.lean);
    p.y += q.trail * sm(1300.0f, 2900.0f, at.y);
    // her train is wider than the mat: what lies far out is drawn in
    const float out = std::fabs(p.x - 1272.0f) - 1000.0f;
    if (out > 0.0f) p.x -= (p.x < 1272.0f ? -1.0f : 1.0f) * out * 0.26f * sm(0.0f, 500.0f, out);
    return p;
}
// The same, but the gold plates that hang from her neck stay round: each goes where its middle goes, and swings a little.
V2 Whole(V2 p, const Pose& q) {
    constexpr struct { V2 mid; float r; } kPlate[] = { { { 989, 1567 }, 108 }, { { 1047, 1346 }, 68 }, { { 907, 1824 }, 80 } };
    const V2 to = Bend(p, q);
    for (const auto& k : kPlate) {
        const float d = std::hypot(p.x - k.mid.x, p.y - k.mid.y) / k.r;
        if (d >= 1.3f) continue;
        const V2 m = Bend(k.mid, q), o = Turn({ m.x + p.x - k.mid.x, m.y + p.y - k.mid.y }, m, q.lean + deg(2.5f) * std::sin(q.t * 2.0f + k.mid.y * 0.01f));
        const float w = sm(1.3f, 1.0f, d);
        return { mix(to.x, o.x, w), mix(to.y, o.y, w) };
    }
    return to;
}
// And all of her, on her way up.
V2 Her(V2 p, const Pose& q) {
    const V2 o = Whole(p, q);
    return { 1340.0f + (o.x - 1340.0f) * q.small, 1500.0f + (o.y - 1500.0f) * q.small - q.up };
}
} // namespace

float Draw(ImDrawList* dl, ImTextureID pic, float t, float bx, float /*by*/) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float out = cl((t - kLeave) / (kEnd - kLeave)), vis = sm(0.0f, 0.35f, t) * (1.0f - sm(0.66f, 1.0f, out));
    const float come = 1.0f - std::pow(1.0f - cl((t - 0.05f) / 1.9f), 2.4f);                        // she arrives quickly at first, then hardly at all
    const float since = t - kLand, land = sm(-0.05f, 0.45f, since), light = 0.50f * sm(0.05f, 1.1f, t) + 0.50f * land;
    const float bloom = 1.0f - std::pow(1.0f - cl((since - 0.06f) / 1.25f), 3.0f), gone1 = t - kFree, free = cl(gone1 / 1.30f), aura = bloom * (1.0f - sm(0.25f, 0.85f, out));
    const float glow = 1.0f + 0.04f * std::sin(t * 5.0f) + 0.03f * std::sin(t * 8.3f + 1.0f);

    // the sky opens where the flame went; she floats up under it, then into it
    const float sky = sm(0.55f, 1.35f, gone1), lift = sm(0.70f, 1.65f, gone1), taken = cl((gone1 - 1.22f) / 0.86f);

    Pose q;
    q.t = t;
    q.small = 1.0f - 0.30f * lift - 0.10f * taken * taken;
    q.up = 130.0f * lift + 1500.0f * taken * taken * (0.35f + 0.65f * taken);
    q.trail = 130.0f * lift + 360.0f * taken * taken;
    q.wind = 0.85f + 0.45f * sm(0.0f, 0.6f, since);
    q.flow = 1.4f + t * 2.6f + 1.5f * bloom;
    q.wing = -1.05f + 1.95f * sm(0.22f, 1.05f, t) - 1.12f * sm(0.90f, 1.68f, t)                     // folded; the air takes it as she sinks; it comes down round her
           + 0.92f * sm(0.04f, 0.72f, since) - 0.75f * sm(0.60f, 1.25f, since)                 // the mist throws it up, it sinks
           + 0.62f * sm(0.05f, 0.62f, gone1) - 1.35f * sm(0.62f, 1.75f, gone1) - 0.12f * taken;                    // it goes up after the flame; then she draws it in round her
    q.fall = std::pow(1.0f - cl((t - 0.05f) / 1.5f), 1.6f);
    q.lean = deg(-3.6f) * (1.0f - sm(0.4f, 1.7f, t)) + deg(2.4f) * std::sin(kPi * cl((since - 0.05f) / 1.7f)) + deg(1.8f) * std::sin(kPi * cl(gone1 / 1.0f)) - deg(2.8f) * sm(0.6f, 1.7f, gone1);
    q.chest = 1.0f - 1.35f * sm(0.05f, 1.10f, since) - 0.25f * sm(0.0f, 0.60f, gone1) + 1.50f * sm(0.55f, 1.25f, gone1) - 1.20f * sm(1.20f, 1.90f, gone1);     // bowed; she straightens, and more after the flame; bowed again; lifted into the light
    q.lids = 1.0f - sm(0.25f, 0.62f, since) + 1.0f * sm(0.70f, 1.10f, gone1);
    q.arm = 0.95f * sm(0.60f, kLand - 0.05f, t) - 0.10f * std::sin(kPi * cl(since / 0.32f))                      // it gives a little as the feather lands
          + 0.36f * sm(0.15f, 0.95f, since) + 0.38f * sm(0.0f, 0.55f, gone1) - 1.30f * sm(0.62f, 1.40f, gone1) + 0.75f * sm(1.20f, 1.80f, gone1);
    q.breath = std::sin(t * 1.8f - 0.6f) + 1.6f * sm(0.05f, 0.7f, since) + 0.8f * sm(0.0f, 0.5f, gone1) - 2.6f * sm(0.65f, 1.4f, gone1);

    Pen p;
    p.dl = dl; p.parts = kPart; p.aw = kAtlasW; p.ah = kAtlasH; p.u = ds.y / 1080.0f; p.bottom = ds.y;
    p.size = mix(0.290f, 0.392f, come) + 0.014f * sm(0.0f, 1.3f, since) + 0.004f * std::max(t - 2.0f, 0.0f);
    p.midx = 1272.0f; p.midy = 1580.0f;
    p.ox = bx + p.u * 7.0f * std::sin(t * 0.9f); p.oy = ds.y * 0.5f + p.u * 16.0f - p.u * (175.0f * (1.0f - come) + 10.0f * std::sin(kPi * cl(since / 1.6f)));
    dl->PushTexture(pic);
    const float dim = 0.92f * vis;
    p.dark(pRound, { 0.036f, 0.020f, 0.028f }, dim);
    p.show = vis;

    constexpr Tint kDusk{ 0.26f, 0.11f, 0.12f }, kRose{ 0.86f, 0.45f, 0.36f }, kPale{ 1.0f, 0.88f, 0.70f }, kFlame{ 1.0f, 0.58f, 0.24f }, kBlood{ 0.78f, 0.12f, 0.11f }, kHeaven{ 1.0f, 0.95f, 0.84f };
    const float ground = p.below(), top = p.above();

    // ---- behind her: the light she comes down in. Wide and soft, from far above, and wider lower down.
    p.sprite(pRound, { 1272, 1650 }, 1900, 1650, 0, kDusk, 0.70f * sm(0.0f, 0.8f, t));
    for (int i = 0; i < 3; ++i) {
        const float a = deg((i - 1) * 7.0f + 1.6f * std::sin(t * 0.5f + i * 2.0f)), l = 2500.0f;
        const V2 from{ 1390, 100 };
        p.sprite(pRound, { from.x - std::sin(a) * l * 0.32f, from.y + std::cos(a) * l * 0.32f }, i == 1 ? 560.0f : 330.0f, l, a, i == 1 ? kPale : kRose, (i == 1 ? 0.26f : 0.20f * sm(0.45f, 0.0f, out)) * light * (0.88f + 0.12f * std::sin(t * 1.3f + i * 1.7f)));
    }
    const V2 crown = Her({ 1400, 660 }, q);
    // The red mist. A little of it always stands low in the dark; out of the flame it opens behind her like a fan.
    {
        const float low = sm(0.10f, 1.0f, t) * (1.0f - sm(0.2f, 0.8f, out));
        for (int i = 0; i < 5; ++i)                                                                    // broad and low, one lost in the next, their bright feet under the screen
            p.breath(pAura0, 4, 600 + i * 7, 3, { p.midx + (i - 2) * 780.0f, ground + 420.0f }, 700, 2300, 1350.0f + 450.0f * bloom, deg(7.0f) * (i - 2), 3.1f, t * 0.9f, kWhite, (0.24f + 0.12f * bloom) * low);
        p.mist(pSmoke0, 77, 10, t, p.midx - 2300, p.midx + 2300, ground - 500, ground, 380, 420, 820, 3.0f, { 0.30f, 0.05f, 0.07f }, { 0.62f, 0.13f, 0.13f }, (0.20f + 0.22f * bloom) * low);
        if (aura > 0.004f) {
            const V2 root{ mix(kHand.x, 1330.0f, sm(0.0f, 0.55f, bloom)), mix(kHand.y, 1330.0f, sm(0.0f, 0.55f, bloom)) - 260.0f * sm(0.0f, 1.0f, out) };
            p.sprite(pRound, { root.x, root.y - 150.0f }, 2300.0f * bloom, 1750.0f * bloom, 0, kBlood, 0.50f * aura * glow);
            for (int i = 0; i < 11; ++i) {
                const float k = (i - 5) / 5.0f, reach = (2050.0f - 260.0f * std::fabs(k)) * mix(0.25f, 1.0f, bloom), lag = cl(bloom * 1.25f - 0.25f * std::fabs(k));
                p.breath(pAura0, 4, 700 + i * 7, 2, { root.x + 190.0f * k, root.y + 60.0f }, 160, 1250.0f * mix(0.4f, 1.0f, bloom), reach, deg(104.0f) * k * lag + deg(3.0f) * std::sin(t * 1.1f + i), 2.1f, t, kWhite, 0.60f * aura);
            }
        }
    }
    p.sprite(pRays, crown, 1750, 1750, t * 0.10f, kPale, 0.62f * light * glow * sm(0.55f, 0.0f, out));
    p.sprite(pRays, crown, 1400.0f + 700.0f * bloom, 1400.0f + 700.0f * bloom, 1.0f - t * 0.13f, kRose, 0.60f * light * sm(0.55f, 0.0f, out));
    p.sprite(pRound, crown, 1250, 1250, 0, kRose, 0.26f * light);
    p.sprite(pRound, crown, 700, 700, 0, kPale, 0.50f * light * glow);
    p.mist(pSmoke0, 11, 8, t, -500, 3000, 1500, 2700, 190, 460, 800, 3.4f, { 0.13f, 0.06f, 0.075f }, { 0.40f, 0.19f, 0.17f }, 0.42f * sm(0.0f, 0.8f, t));

    // the sky, open: shafts down out of a halo. They breathe against each other.
    const V2 gate{ 1372.0f, top + 215.0f };
    auto shafts = [&](float alpha) {
        const float y = top - 40.0f, l = 1560.0f * mix(0.55f, 1.0f, sky);
        p.sprite(pShafts, { gate.x, y + l * 0.90f }, 2150.0f * mix(0.6f, 1.0f, sky), l, deg(1.6f) * std::sin(t * 0.9f), kPale, alpha * (0.90f + 0.10f * std::sin(t * 2.3f)));
        p.sprite(pShafts, { gate.x, y + l * 0.80f }, -1500.0f, l * 0.9f, deg(-2.2f) * std::sin(t * 1.2f + 1.0f), kHeaven, alpha * 0.85f * (0.86f + 0.14f * std::sin(t * 3.1f + 2.0f)));
    };
    if (sky > 0.004f) {
        shafts(0.95f * sky);
        p.sprite(pRound, gate, 1500, 640, 0, kPale, 0.50f * sky * glow);
        p.sprite(pHalo, gate, 1080.0f * mix(0.35f, 1.0f, sky), 270.0f * mix(0.35f, 1.0f, sky), deg(-3.0f), kHeaven, 0.85f * sky * glow);
    }

    // Feathers. Each one rocks from side to side as it sinks. `near`: before her.
    auto feathers = [&](int seed, int count, float size0, float size1, float alpha, bool near) {
        for (int i = 0; i < count; ++i) {
            const float life = mix(3.4f, 5.2f, rnd(seed, i)), ph = t / life + rnd(seed + 1, i), f = ph - std::floor(ph);
            const int n = (int)std::floor(ph) * 37 + i;
            const float sw = t * mix(1.5f, 2.3f, rnd(seed + 2, i)) + i * 2.4f, size = mix(size0, size1, rnd(seed + 3, i));
            const float x = p.midx + (((i + rnd(seed + 4, n)) / count) * 2.0f - 1.0f) * 1750.0f;
            if (near && std::fabs(x - 1380.0f) < 330.0f) continue;                                         // never over her face
            const float e = sm(0.0f, 0.16f, f) * sm(1.0f, 0.78f, f) * sm(0.2f, 1.1f, t), l = mix(0.42f, 0.96f, light);
            p.sprite(pFeather0 + (i & 1), { x + 95.0f * std::sin(sw) + (x - p.midx) * 0.16f * bloom, mix(top + 60.0f, ground - 60.0f, f) - 26.0f * std::cos(sw * 2.0f) - (120.0f + 200.0f * rnd(seed + 5, i)) * bloom - 900.0f * taken * taken }, size * mix(0.24f, 0.42f, 0.5f + 0.5f * std::sin(sw * 0.7f + i)), size,
                     deg(68.0f) * std::sin(sw + 0.5f) + (i & 2 ? 1.6f : -1.6f), { l, mix(0.93f, 0.56f, bloom - 0.9f * sky * bloom) * l, mix(0.86f, 0.46f, bloom - 0.9f * sky * bloom) * l }, alpha * e);
        }
    };
    feathers(300, 9, 44, 66, 0.62f, false);

    // ---- her. The light runs down from her crown; as she goes, she fades from the hem up.
    const float front = mix(-100.0f, 3500.0f, sm(0.0f, 1.65f, t)), her = sm(0.05f, 0.60f, t);
    const V2 palm = Her(kHand, q);
    const float wave = mix(-100.0f, 3700.0f, sm(0.02f, 1.15f, since)), live = sm(0.0f, 0.42f, since) * sm(1.0f, 0.55f, free);     // how far the light of the flame has come; how much of it is left
    // The sharper copies of her bust and eyes lie on the whole of her. Half seen through, two layers would show where
    // they meet, so they hand over before she starts to fade. The mesh of the whole is finer at her eyes, for their lids.
    constexpr Fine kEyes{ { 1288, 676 }, { 1470, 740 }, 36, 18 };
    const float sharp = 1.0f - sm(0.02f, 0.12f, taken);
    auto draw = [&](int id, int nx, int ny) {
        p.part(id, nx, ny, kWhite, her, [&](V2& v, float& a, Tint& s) {
            const V2 o = v;
            v = Her(o, q);
            const float lit = sm(front, front - 1100.0f, o.y + 0.16f * std::fabs(o.x - 1300.0f)), near = std::hypot(o.x - kHand.x, (o.y - kHand.y) * 0.9f);
            const float warm = sm(wave, wave - 900.0f, near), crest = std::exp(-std::pow((near - wave + 420.0f) / 330.0f, 2.0f)) * sm(0.0f, 0.15f, since) * sm(1.3f, 0.5f, since);
            const float l = cl(mix(0.23f, 0.62f, lit) + 0.30f * warm + 0.16f * crest + 0.14f * live * glow * sm(900.0f, 80.0f, near));
            const float g0 = mix(0.86f, 0.95f, lit), b0 = mix(0.95f, 1.06f, lit);                              // grey and cool until the fire has reached her
            const float edge = sky * sm(gate.y + mix(420.0f, 1150.0f, taken), gate.y + 60.0f, v.y), high = sky * sm(2300.0f, 700.0f, o.y);     // what comes near the halo is all light, and then is gone
            s = { cl(l + 0.06f * high + 0.3f * edge), cl(l * mix(g0, 0.95f, warm) + 0.08f * high + 0.28f * edge), cl(l * mix(b0, 0.92f, warm) + 0.07f * high + 0.24f * edge) };
            a = mix(1.0f, sm(gate.y - 120.0f, gate.y + mix(160.0f, 620.0f, taken), v.y), sm(0.10f, 0.55f, taken)) * sm(2862.0f, 2560.0f - 620.0f * lift, o.y) * sm(0.0f, 60.0f * p.u, p.bottom - p.at(v).y) * p.inside(v, false);
            if (id != pAll) a *= sharp;
        }, id == pAll ? &kEyes : nullptr);
    };
    draw(pAll, 120, 62);
    if (sharp > 0.004f) { draw(pBust, 32, 28); draw(pFace, 60, 26); }

    // ---- the feather that finds her hand, and what it becomes.
    {
        const float f = cl((t - 0.55f) / (kLand - 0.55f)), up = 1.0f - f, sw = up * 7.4f;
        const V2 o{ palm.x + 10.0f + 250.0f * up * std::sin(sw), palm.y - 14.0f - 1180.0f * std::pow(up, 1.12f) - 40.0f * up * std::cos(sw * 2.0f) };
        const float burn = sm(0.0f, 0.30f, since);
        const float e = sm(0.55f, 0.85f, t) * (1.0f - burn);
        p.sprite(pRound, o, 130, 130, 0, kPale, 0.42f * e);
        p.sprite(pFeather0, o, 62.0f * mix(0.42f, 0.30f, f), 62, deg(62.0f) * std::sin(sw + 0.7f) * (0.25f + up) - 1.35f, { 1.0f, 0.95f, 0.88f }, e);
        if (live > 0.004f) {
            const float up2 = free * free * (3.0f - 2.0f * free) * 0.6f + free * 0.4f, leap = 1.0f + 0.55f * std::sin(kPi * cl(since / 0.75f));
            const V2 root{ palm.x + 8.0f - 400.0f * up2 * up2 + 110.0f * free * std::sin(free * 5.5f), palm.y + 14.0f - 1150.0f * up2 };
            for (int i = 0; i < 3; ++i) p.veil(pAura0 + i, { root.x, root.y + 30.0f }, 420, (560.0f + 90.0f * i) * mix(0.5f, 1.0f, live), deg(9.0f) * (i - 1), t * 1.5f, i * 1.3f, { 1.0f, 0.95f, 0.9f }, 0.42f * live);
            p.sprite(pRound, { root.x, root.y - 60.0f }, 720, 720, 0, kFlame, 0.40f * live * glow);
            p.sprite(pRound, { root.x, root.y - 70.0f }, 190, 230, 0, kPale, 0.62f * live * glow);
            for (int i = 0; i < 2; ++i) {
                const float* fp = kPart[pFlame0 + i];
                const float tall = (i ? 215.0f : 315.0f) * leap * mix(0.35f, 1.0f, live) * (1.0f + 0.07f * std::sin(t * 9.0f + i * 2.0f)), wide = (i ? 96.0f : 150.0f) * mix(0.6f, 1.0f, live);
                p.part(pFlame0 + i, 4, 10, kWhite, live, [&](V2& v, float&, Tint&) {
                    const float k = 1.0f - (v.y - fp[5]) / (fp[3] * fp[6]), x = (v.x - fp[4]) / (fp[2] * fp[6]) - 0.5f;
                    v = { root.x + (i ? 13.0f : 0.0f) + (i ? -x : x) * wide + k * (15.0f * std::sin(t * 6.0f - k * 4.4f + i * 2.0f) + 6.0f * std::sin(t * 11.0f - k * 8.0f)), root.y + 14.0f - k * tall };
                });
            }
            for (int i = 0; i < 18; ++i) {                                                                 // what it gives off drifts up past her
                const float life = mix(1.1f, 1.9f, rnd(400, i)), ph = (t - kLand) / life + rnd(401, i), g = ph - std::floor(ph);
                if (ph < 1.0f && ph - rnd(401, i) < g * 0.2f) continue;
                const int n = (int)std::floor(ph) * 29 + i;
                const float r = mix(3.5f, 7.0f, rnd(403, n)) * (1.0f - 0.5f * g), s = std::sin(kPi * std::pow(g, 0.6f)) * live;
                const V2 e2{ root.x + (rnd(402, n) - 0.5f) * 90.0f + 120.0f * g * (rnd(404, n) - 0.35f) + 26.0f * std::sin(t * 2.0f + i), root.y - 90.0f - 560.0f * g };
                p.sprite(pRound, e2, r * 3.4f, r * 3.4f, 0, kFlame, 0.45f * s); p.sprite(pRound, e2, r, r, 0, kPale, 0.9f * s);
            }
        }
    }
    // the light falls before her as well, very thin, and brightest where she is leaving
    p.sprite(pRound, { 1330, 900 }, 760, 1700, 0, kPale, 0.07f * light);
    if (sky > 0.004f) {                                                                                    // and the open sky lies on her
        shafts(0.34f * sky + 0.16f * taken);
        p.sprite(pRound, gate, 900.0f + 500.0f * taken, 420.0f + 260.0f * taken, 0, kHeaven, (0.22f + 0.60f * sm(0.1f, 0.8f, taken)) * sky);
        p.sprite(pHalo, { gate.x, gate.y }, 1080.0f * mix(0.35f, 1.0f, sky), 270.0f * mix(0.35f, 1.0f, sky), deg(-3.0f), kHeaven, 0.30f * sky);
    }
    feathers(340, 8, 58, 92, 0.80f, true);
    // sparks of the mist, going up without hurry
    for (int i = 0; i < 40; ++i) {
        const float life = mix(1.9f, 3.4f, rnd(800, i)), ph = t / life + rnd(801, i), f = ph - std::floor(ph);
        const int n = (int)std::floor(ph) * 41 + i;
        const float x = p.midx + (rnd(802, n) * 2.0f - 1.0f) * 1500.0f + 60.0f * std::sin(t * 1.2f + i), y = mix(ground - 100.0f, 900.0f, rnd(803, n)) - f * mix(420.0f, 900.0f, rnd(804, n)), r = mix(4.5f, 9.5f, rnd(805, n)) * (1.0f - 0.4f * f);
        const float e = std::sin(kPi * std::pow(f, 0.7f)) * (i < 9 ? 0.6f * sm(0.3f, 1.0f, t) : bloom) * (1.0f - sm(0.4f, 0.95f, out)) * (std::hypot(x - 1390.0f, y - 720.0f) < 230.0f ? 0.0f : 1.0f) * (0.75f + 0.25f * std::sin(t * 5.0f + i * 2.0f));
        p.sprite(pRound, { x, y }, r * 3.6f, r * 3.6f, 0, { 1.0f, 0.36f, 0.20f }, 0.42f * e); p.sprite(pRound, { x, y }, r, r, 0, kPale, 0.85f * e);
    }

    // ---- the mist under her
    for (int i = 0; i < 12; ++i) {
        const float way = i & 1 ? 1.0f : -1.0f, x = p.midx + (std::fmod(rnd(81, i) + i / 12.0f + way * t * 0.014f + 2.0f, 1.0f) * 2.0f - 1.0f) * 2300.0f, live = 0.8f + 0.2f * std::sin(t * 0.9f + i * 2.0f);
        p.sprite(pRound, { x, ground + 60.0f }, 720.0f, 330.0f, 0, { 0.20f, 0.10f, 0.11f }, 0.60f * live * sm(0.0f, 0.7f, t));
        p.sprite(pRound, { x + 60.0f, ground + 60.0f }, 460.0f, 170.0f, 0, kRose, 0.24f * light * live);
    }
    p.mist(pSmoke0, 47, 12, t, p.midx - 2300, p.midx + 2300, ground - 90, ground + 90, 170, 300, 520, 3.0f, { 0.24f, 0.13f, 0.14f }, { 0.68f, 0.43f, 0.36f }, 0.44f * sm(0.0f, 0.7f, t));
    dl->PopTexture();
    return dim;
}
} // namespace kaidan::signature_fx::tenshin
