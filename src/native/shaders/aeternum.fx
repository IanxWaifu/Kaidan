// Azhimaou - Aeternum's cut-in, one pixel at a time, over the whole duel.
// One text for OpenGL, Direct3D 11 and Vulkan: it is written in what GLSL and
// HLSL share (signature_fx.cpp and aeternum.glsl name the rest: vec2, mix, T,
// ATAN2). After editing it, run installer/compile_vk_shaders.py: that writes
// both the text the program compiles and Vulkan's SPIR-V.
//
// Units: "art" pixels are those of the 848 x 1024 painting; "board" pixels are
// those of a 1920 x 1080 duel, measured from the spot the staff's aura rises
// from (his foot, 425,812 in the painting). V[] is filled by signature_fx.cpp.
// All light is worked out in the same 0..1 the picture is stored in.

#define tT      V[2].w
#define SC      V[3].x
#define AP      V[3].y
#define EYE_U   V[3].z
#define OUT_    V[3].w
#define LIFT    V[4].x
#define HIT     V[4].y
#define KK      V[4].z
#define DIP     V[4].w
#define RISE    V[5].x
#define CHARGE  V[5].y
#define VIS     V[5].z
#define MOOD    V[5].w
#define FRONT   V[6].x
#define FORM    V[6].y
#define SWIRL   V[6].z
#define THROW   V[6].w
#define EYE_K   V[7].x
#define EYE_POP V[7].y
#define DIM     V[7].z
#define ELL     V[2].z

float ss(float a, float b, float x) { float k = clamp((x - a) / (b - a), 0.0, 1.0); return k * k * (3.0 - 2.0 * k); }
float sq(float x) { return x * x; }

// The picture's tiles: where it is, the art pixel its corner stands for, texels per art pixel, size.
vec4 tile(vec2 p, vec2 at, vec2 from, float k, vec2 size) {
    return T((at + clamp((p - from) * k, vec2(0.5, 0.5), size - vec2(0.5, 0.5))) / vec2(2324.0, 2376.0));
}
vec4 tStream(vec2 p) { return tile(p, vec2(0.0, 0.0), vec2(0.0, 160.0), 1.5, vec2(1272.0, 990.0)); }
vec4 tArms(vec2 p)   { return tile(p, vec2(0.0, 994.0), vec2(0.0, 4.0), 1.5, vec2(1272.0, 1158.0)); }
vec4 tBody(vec2 p)   { return tile(p, vec2(1276.0, 0.0), vec2(76.0, 8.0), 1.5, vec2(1044.0, 534.0)); }
vec4 tHotArm(vec2 p) { return tile(p, vec2(1276.0, 538.0), vec2(76.0, 8.0), 1.5, vec2(1044.0, 534.0)); }
vec4 tHotTip(vec2 p) {
    return p.x < 425.0 ? tile(p, vec2(1276.0, 1076.0), vec2(0.0, 4.0), 1.5, vec2(450.0, 486.0))
                       : tile(p, vec2(1730.0, 1076.0), vec2(548.0, 4.0), 1.5, vec2(450.0, 486.0));
}
vec4 tFlow(vec2 p)   { return tile(p, vec2(1276.0, 1566.0), vec2(0.0, 0.0), 0.5, vec2(424.0, 416.0)); }
vec4 tSoft(vec2 p)   { return tile(p, vec2(1704.0, 1566.0), vec2(0.0, 0.0), 0.5, vec2(424.0, 416.0)); }
vec3 tGlow(vec2 p, float n) { return tile(p, vec2(2132.0, 1566.0 + 152.0 * n), vec2(-132.0, -80.0), 0.125, vec2(139.0, 148.0)).rgb; }
vec4 tNoise(vec2 uv) { return T((vec2(1277.0, 1987.0) + fract(uv) * 384.0) / vec2(2324.0, 2376.0)); }

// How far a point moves when what is round c turns by deg.
vec2 turn(vec2 p, float deg, vec2 c) {
    float a = deg * 0.0174532925, s = sin(a), k = cos(a);
    vec2 d = p - c;
    return vec2(d.x * k + d.y * s, d.y * k - d.x * s) - d;
}
float ring(float pa, float pr, float n, float out_, float tw) {
    return tNoise(vec2((pa + tw + pr * 0.00022) * n, out_ / 512.0)).b;
}

// Him: tot is his colour over what is behind (cover: how much of it he hides), lit the light he gives off.
void figure(vec2 p, out vec3 tot, out float cover, out vec3 lit) {
    float t = tT, ap = AP, ax = abs(p.x - 425.0);
    vec4 nn = tNoise(p / 864.0);
    float nz = nn.r, n2 = nn.g;
    vec4 f0 = tFlow(p);
    vec2 v0 = f0.rg * 2.0 - 1.0;

    // The streams, carried along their own strokes.
    float dist = length(vec2((p.x - 470.0) * 0.9, p.y - 812.0));
    float flame = 1.0 - ss(285.0, 315.0, p.y);
    float wf = max(ss(335.0, 470.0, p.y), max(ss(110.0, 190.0, ax) * ss(300.0, 340.0, p.y), flame * 0.45));
    float side = ss(80.0, 190.0, abs(p.x - 428.0)) * ss(330.0, 420.0, p.y);
    float sw = sin(dist * 0.017 - t * 6.0 + n2 * 3.0) * (2.5 + 9.0 * side * ss(150.0, 480.0, dist)) * (1.0 + 1.1 * HIT);
    vec2 bend = vec2(v0.y * sw + flame * sin(p.y * 0.05 + t * 9.0 + p.x * 0.03) * 4.0, -v0.x * sw);
    vec4 acc = vec4(0.0, 0.0, 0.0, 0.0);
    for (int i = 0; i < 2; ++i) {
        float ph = fract(t * 2.0 + float(i) * 0.5 + n2 * 0.9), s = (ph - 0.5) * 46.0 * wf;
        vec2 v1 = tFlow(p - v0 * s * 0.5).rg * 2.0 - 1.0;
        vec4 c = tStream(p - v1 * s + bend);
        acc += vec4(c.rgb * c.a, c.a) * (1.0 - abs(2.0 * ph - 1.0));
    }
    // They climb from the altar; he takes shape in them, from the middle out.
    float dv = FORM * 1.6 - (length(vec2(p.x - 425.0, (p.y - 330.0) * 0.9)) / 520.0 * 0.75 + nz * 0.45);
    float gate = ss(0.0, 0.2, dv), rev = ss(0.0, 120.0, FRONT - dist - nz * 150.0);
    float held = max(flame, min(1.0, f0.a * 1.6) * 0.95 * (1.0 - ss(400.0, 460.0, p.y)));
    rev *= (1.0 - (1.0 - gate) * held) * (1.0 - (1.0 - ss(-0.10, 0.12, dv)) * (1.0 - ss(300.0, 390.0, p.y + nz * 70.0)));
    float edge = t < 0.45 ? rev * (1.0 - rev) * 4.0 : 0.0;
    float runs = ap > 0.0 ? exp(-sq((ap * 1500.0 - length(p - vec2(272.0, 772.0))) / 130.0)) * exp(-ap * 2.2) : 0.0;
    float A = acc.a * rev;
    vec3 C = acc.rgb * rev * (1.0 + 0.10 * ss(0.4, 1.0, sin(dist * 0.021 - t * 10.0 + n2 * 5.0)) * wf)
           + vec3(1.0, 0.745, 0.51) * (A * (edge * 0.35 + runs * 0.42));

    // Body and top arms.
    float wul = 1.0 - ss(205.0, 300.0, p.x), wur = ss(552.0, 645.0, p.x);
    vec2 pu = p + turn(p, wul * (-20.0 * RISE - 1.5 * sin(t * 3.0 - 0.5) + 3.5 * LIFT - 7.0 * HIT), vec2(300.0, 262.0))
                + turn(p, wur * (20.0 * RISE + 1.5 * sin(t * 3.0 - 0.2) - 3.5 * LIFT + 7.0 * HIT), vec2(552.0, 262.0));
    pu.x += sin(t * 4.0 + p.y * 0.022 + p.x * 0.012) * 4.0 * (1.0 - ss(70.0, 190.0, p.y)) * (wul + wur)
          - (p.x - 425.0) * 0.010 * (LIFT * 0.8 - HIT) * (1.0 - ss(120.0, 330.0, p.y));
    float bry = DIP * (1.0 - ss(150.0, 345.0, p.y));
    pu.y += bry;
    vec4 U = tBody(pu);
    vec3 cu = U.rgb;
    float ba = ss(0.0, 0.12, dv), be = ss(-0.02, 0.04, dv) * (1.0 - ss(0.05, 0.17, dv));
    float pastArm = (ap - 0.07) * 1740.0 - 40.0, pastTip = (ap - 0.05) * 1520.0 - 30.0;
    if (ap > 0.05) {
        // The strike's light climbs into them and stays: the lower pair's colour, beating.
        vec4 h = tHotArm(pu);
        float sarm = pu.x < 425.0 ? max(0.0, 300.0 - pu.x) * 0.9 + max(0.0, 315.0 - pu.y) * (1.0 - ss(215.0, 265.0, pu.x))
                                  : max(0.0, pu.x - 560.0) * 0.9 + max(0.0, 325.0 - pu.y) * ss(590.0, 645.0, pu.x);
        float top = h.a * ss(-10.0, 60.0, sarm), k = ss(0.0, 70.0, pastArm - sarm + (nz - 0.5) * 70.0) * top;
        float lip = exp(-sq((pastArm - sarm - 25.0) / 46.0)) * top;
        float beat = sq(max(0.0, sin(sarm * 0.016 - (ap - 0.37) * 8.5))) * k * ss(0.35, 0.52, ap);
        cu = mix(cu, h.rgb, k) * (1.0 + 0.26 * beat) + vec3(1.0, 0.686, 0.47) * (lip * 0.62 + beat * 0.10);
    }
    float ua = U.a * ba;
    vec3 fig = cu * ua + vec3(1.0, 0.51, 0.275) * (ua * be * 0.7);

    // Lower arms, the staff and the sword.
    vec2 pl = p + turn(p, (1.0 - ss(235.0, 335.0, p.x)) * (10.0 * RISE - 4.0 * LIFT), vec2(338.0, 300.0))
                + turn(p, ss(515.0, 615.0, p.x) * (-10.0 * RISE + 5.0 * LIFT - 6.0 * HIT), vec2(508.0, 305.0));
    pl.y += bry * 0.4 + LIFT * (74.0 * (1.0 - ss(226.0, 336.0, p.x)) + 30.0 * ss(520.0, 622.0, p.x));
    vec4 R = tArms(pl);
    vec3 cl = R.rgb;
    if (ap > 0.03) {
        vec4 h = tHotTip(pl);
        float up_ = max(0.0, 325.0 - pl.y), k = ss(0.0, 60.0, pastTip - up_ + (nz - 0.5) * 50.0) * h.a;
        float lip = exp(-sq((pastTip - up_ - 22.0) / 42.0)) * h.a;
        float beat = sq(max(0.0, sin(up_ * 0.018 - (ap - 0.33) * 8.5))) * k * ss(0.31, 0.48, ap);
        cl = mix(cl, h.rgb, k) * (1.0 + 0.10 * k + 0.34 * beat) + vec3(1.0, 0.725, 0.49) * (lip * 0.80 + beat * 0.20 + k * 0.06);
    }
    vec2 h1 = p - vec2(140.0, 388.0 - 74.0 * LIFT), h2 = p - vec2(716.0, 396.0 - 30.0 * LIFT);
    float ra = R.a * ba, hd = min(length(h1), length(h2));
    cl = cl * ra + vec3(1.0, 0.51, 0.275) * (ra * be * 0.7) + vec3(1.0, 0.784, 0.588) * (ra * (runs * 0.85 + 0.30 * CHARGE * exp(-hd / 130.0)));
    fig = fig * (1.0 - ra) + cl;
    float fa = ua * (1.0 - ra) + ra;

    tot = C * (1.0 - fa) + fig;
    cover = A * (1.0 - fa) + fa;

    // Light round him: his rim, his streams' glow, the lit arms and weapons, his hands, his eye.
    float round_ = (1.0 - (1.0 - tFlow(pu).b) * (1.0 - tFlow(pl).a)) * ba;
    lit = vec3(0.47, 0.667, 0.92) * (0.75 * max(0.0, round_ - fa) * (1.0 - ss(300.0, 360.0, p.y) * 0.7));
    vec3 glow = tGlow(p, 0.0) * (0.133 * ss(-100.0, 260.0, FRONT - dist));
    if (ap > 0.05) glow += (tGlow(pu, 1.0) * ss(0.0, 330.0, pastArm) + 1.7 * tGlow(pl, 2.0) * ss(0.0, 260.0, pastTip)) * (0.13 + 0.08 * HIT);
    lit += glow * (1.0 - cover * 0.85);
    float hr = 30.0 + 26.0 * CHARGE;
    lit += vec3(1.0, 0.745, 0.55) * ((exp(-dot(h1, h1) / (hr * hr)) + exp(-dot(h2, h2) / (hr * hr))) * (0.16 + 0.42 * CHARGE));
    vec2 e = p - vec2(425.0, 121.0 - DIP);
    float ee = dot(e, e), ey = ss(0.30, 0.42, t);
    lit += vec3(0.804, 0.941, 1.0) * (0.9 * ey * exp(-ee / 100.0)) + vec3(0.47, 0.745, 1.0) * ((0.20 + 0.35 * CHARGE) * ey * exp(-ee / 2116.0));

    // He leaves upwards, thinning from his edges.
    if (OUT_ > 0.0) {
        float k = (1.0 - ss(0.05, 1.0, OUT_)) * ss(-0.25, 0.25, 1.1 - OUT_ * 1.3 + (nz - 0.5) * 0.3);
        tot *= k; cover *= k; lit *= 1.0 - ss(0.0, 0.85, OUT_);
    }
}

// uv: across the duel, from its top left corner. px: the pixel on the screen, for the grain that hides steps.
vec4 cutin(vec2 uv, vec2 px) {
    float t = tT, ap = AP;
    vec2 q = (uv * V[1].xy - V[1].zw) * V[2].x;
    q.y -= V[2].y;
    float jolt = ap >= 0.0 ? 5.0 * exp(-ap * 11.0) * cos(ap * 70.0) : 0.0;
    q -= vec2(jolt * 0.3, jolt);

    // The board goes dark, with a wine and violet mood behind him.
    vec3 c = vec3(0.0, 0.0, 0.0);
    float keep = 1.0 - DIM;
    float gr = 430.0 + 150.0 * (1.0 - exp(-max(ap, 0.0) * 5.0));
    vec2 gq = (q - vec2(0.0, -482.0 * SC)) * vec2(0.86, 1.0) / gr;
    float gd = dot(gq, gq);
    c += (vec3(0.290, 0.055, 0.275) * exp(-gd) + vec3(0.282, 0.061, 0.094) * exp(-gd * 3.61)) * MOOD;

    // His own aura, large and soft, thrown outwards.
    for (int i = 0; i < 2; ++i) {
        float n = float(i), z = SC * (1.10 + 0.12 * n + 0.10 * t + (0.62 + 0.2 * n) * THROW);
        float a = (i == 0 ? -5.0 : 6.0) * (1.0 + t + 2.0 * THROW) * 0.0174532925, ca = cos(a), sa = sin(a);
        vec2 d = (q - vec2(0.0, -150.0 * SC)) / z;
        d = vec2((d.x * ca + d.y * sa) * (i == 0 ? 1.0 : -1.0), d.y * ca - d.x * sa);
        d.x += sin(d.y * 0.02 + t * 4.0 + n * 2.0) * 7.0;
        vec4 b = tSoft(d + vec2(425.0, 662.0));
        float k = 1.0 - b.a * SWIRL * 0.8;
        c = c * k + b.rgb * vec3(0.66, 0.30, 0.62) * SWIRL;
        keep *= k;
    }

    // The wave the staff sends over the field.
    if (ap > 0.0 && ap < 0.80) {
        float u = ap / 0.80, rr = 1750.0 * (1.0 - pow(1.0 - u, 2.3));
        vec2 w = vec2(q.x, (q.y + 14.0) / ELL);
        float pr = length(w), pa = ATAN2(w.y, w.x) / 6.2831853;
        float n = ring(pa, pr, 1.0, pr * 0.16 - t * 120.0, u * 0.05) * 0.62 + ring(pa, pr, 2.0, pr * 0.42 - t * 260.0, u * 0.09) * 0.38;
        float r = pr + (n - 0.5) * 300.0;
        float band = exp(-sq(r > rr ? (r - rr) / 62.0 : (rr - r) / (150.0 + 330.0 * u))) * (0.22 + ss(0.34, 0.72, n))
                   * pow(1.0 - u, 1.15) * ss(0.0, 0.07, ap);
        float core = exp(-sq((r - rr) / (60.0 + 70.0 * u))) * pow(1.0 - u, 1.6) * ss(0.02, 0.12, ap);
        vec2 s = q - vec2(-153.0, -20.0) * SC;                                   // where the staff comes down
        float fd = dot(vec2(s.x, s.y / ELL), vec2(s.x, s.y / ELL)) / sq(70.0 + 260.0 * u);
        c += (vec3(0.804, 0.204, 0.463) * (band * 0.80) + vec3(0.941, 0.529, 0.529) * (core * 0.36)) * VIS
           + vec3(1.0, 0.784, 0.667) * (exp(-fd) * exp(-ap * 8.0) * 0.95);
    }
    vec2 g = (q - vec2(59.0, -6.0) * SC) / vec2(125.0, 104.5 * ELL);
    c += vec3(0.941, 0.627, 0.510) * (exp(-dot(g, g)) * VIS * (0.50 + 0.12 * HIT));

    // Him.
    float cover = 0.0;
    vec2 p = vec2(q.x, q.y + 34.0 * OUT_ * OUT_) / SC + vec2(425.0, 812.0);
    if (p.x > -130.0 && p.x < 978.0 && p.y > -80.0 && p.y < 1080.0) {
        vec3 tot, lit;
        figure(p, tot, cover, lit);
        c = min(c * (1.0 - cover) + tot, vec3(1.0, 1.0, 1.0));
        keep *= 1.0 - cover;
        lit = clamp(lit, vec3(0.0, 0.0, 0.0), vec3(1.0, 1.0, 1.0));
        c = c + lit * (1.0 - c);
        keep *= 1.0 - dot(lit, vec3(0.34, 0.33, 0.33));
    }

    // The glint in his eye, and the rays it throws.
    if (EYE_K > 0.0) {
        vec2 d = q - vec2(0.0, -(691.0 + DIP) * SC);
        float rd = length(d), an = ATAN2(d.y, d.x), u = max(EYE_U, 0.0), ray = 0.0;
        if (rd < 1100.0) {
            float reach = 0.25 + 0.75 * (1.0 - exp(-u * 7.0));
            for (int m = 0; m < 13; ++m) {                                       // soft shafts, uneven, two sets turning against each other
                float mm = float(m), r1 = fract(mm * 0.618), r2 = fract(mm * 0.377 + 0.2), r3 = fract(mm * 0.731 + 0.5);
                float a0 = (mm + 0.55 * (r2 - 0.5)) * 0.483321947 + EYE_U * (m - (m / 2) * 2 == 1 ? 0.20 : -0.13);
                float da = (fract((an - a0) / 6.2831853 + 0.5) - 0.5) * 6.2831853 / (0.0453786 + 0.0733038 * r1);
                ray += exp(-da * da - pow(rd / ((260.0 + 420.0 * r3) * reach), 1.7)) * (0.50 + 0.50 * r3) * (0.82 + 0.18 * sin(t * (4.0 + 3.0 * r2) + mm * 2.0));
            }
            ray = min(ray, 1.0) * ss(4.0, 46.0, rd) * EYE_K * (0.60 + 0.50 * EYE_POP) * (1.0 - 0.70 * cover);
        }
        float halo = exp(-sq(rd / (120.0 + 90.0 * EYE_POP))) * (0.20 + 0.50 * EYE_POP) * EYE_K * (1.0 - 0.55 * cover);
        float spark = exp(-sq(rd / (20.0 + 13.0 * EYE_POP))) * (0.55 + 0.9 * EYE_POP)
                    + (exp(-abs(d.x) / (37.4 + 44.2 * EYE_POP) - sq(d.y / (4.5 + 5.0 * EYE_POP)))
                     + exp(-abs(d.y) / (27.2 + 37.4 * EYE_POP) - sq(d.x / (4.0 + 4.0 * EYE_POP)))) * (0.30 + 0.85 * EYE_POP);
        vec3 li = min(vec3(1.0, 0.769, 0.737) * (ray * 0.92) + vec3(0.686, 0.745, 0.882) * halo + vec3(0.910, 0.965, 1.0) * (spark * EYE_K), vec3(0.988, 0.988, 0.988));
        c = min(c, vec3(1.0, 1.0, 1.0));
        c = c + li * (1.0 - c);
        keep *= 1.0 - dot(li, vec3(0.34, 0.33, 0.33));
    }
    float n = fract(sin(dot(px, vec2(12.9898, 78.233))) * 43758.5453) + fract(sin(dot(px + vec2(17.31, 5.77), vec2(12.9898, 78.233))) * 43758.5453) - 1.0;
    c = max(c + vec3(n, n, n) / 255.0 * min(1.0, VIS * 8.0), vec3(0.0, 0.0, 0.0));
    return vec4(c, 1.0 - clamp(keep, 0.0, 1.0));
}
