// ─────────────────────────────────────────────────────────────────────────────
// particles.cpp
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/particles.hpp"
#include "ui/theme.hpp"
#include "ui/textures.hpp"
#include "imgui.h"

#include <cstdlib>
#include <cmath>

namespace kaidan {

// Small helper: random float in [0,1)
static inline float frand() {
    return (float)std::rand() / (float)RAND_MAX;
}

// A piece of the duel's own picture of light (assets/ui/fx/spark.png): the round glow on its
// left, a streak with its head to the right on its right. (ax,ay) = middle to head, (px,py) = middle to side.
static void Light(ImDrawList* dl, ImTextureID pic, float x, float y, float ax, float ay, float px, float py, float u0, ImU32 col) {
    const float ul = u0 + 0.5f / 512.0f, ur = u0 + 255.5f / 512.0f, v0 = 0.5f / 288.0f, v1 = 255.5f / 288.0f;
    dl->AddImageQuad(pic, ImVec2(x - ax - px, y - ay - py), ImVec2(x + ax - px, y + ay - py), ImVec2(x + ax + px, y + ay + py), ImVec2(x - ax + px, y - ay + py),
                     ImVec2(ul, v0), ImVec2(ur, v0), ImVec2(ur, v1), ImVec2(ul, v1), col);
}

ParticleField::P* ParticleField::claim() {
    for (int i = 0; i < kMax; ++i)
        if (!pool_[i].alive) { pool_[i] = P{}; pool_[i].alive = true; return &pool_[i]; }
    return nullptr;
}

void ParticleField::Sparks(float x, float y, float half, float k) {
    // Streaks: fast, short-lived, thrown into the row within about 50 degrees
    // of level and leaning slightly upward.
    for (int i = 0; i < 12; ++i) {
        P* p = claim(); if (!p) return;
        const float a = (frand() * 70.0f - 40.0f) * 0.0174533f;
        const float v = (frand() * 220.0f + 260.0f) * k;
        p->x = x + frand() * 2.0f * k;
        p->y = y + (frand() * 2.0f - 1.0f) * half * 0.85f;
        p->vx = std::cos(a) * v; p->vy = std::sin(a) * v;
        p->kind = 3;
        p->life = p->t0 = 1.0f;
        p->decay = frand() * 0.9f + 1.7f;          // gone in ~0.4-0.6 s
        p->drag = 4.0f;
        p->lift = -40.0f * k;                      // a slight fall as they slow
        p->r = (frand() * 0.5f + 0.6f) * k;
    }
    // Embers: slower, longer, rising; about one in four gold.
    for (int i = 0; i < 9; ++i) {
        P* p = claim(); if (!p) return;
        const float a = (frand() * 150.0f - 85.0f) * 0.0174533f;
        const float v = (frand() * 80.0f + 30.0f) * k;
        p->x = x + frand() * 3.0f * k;
        p->y = y + (frand() * 2.0f - 1.0f) * half * 0.9f;
        p->vx = std::cos(a) * v; p->vy = std::sin(a) * v;
        p->kind = 4;
        p->life = p->t0 = 1.0f;
        p->decay = frand() * 0.45f + 0.75f;        // ~0.9-1.3 s
        p->drag = 1.6f;
        p->lift = (frand() * 14.0f + 10.0f) * k;
        p->r = (frand() * 0.9f + 1.0f) * k;
        p->gold = frand() < 0.25f;
    }
}

void ParticleField::spawn(float x, float y, bool burst) {
    if (count_ >= kMax) {
        // Find a dead slot to reuse
        for (int i = 0; i < kMax; ++i) {
            if (!pool_[i].alive) { count_ = i; break; }
        }
        if (count_ >= kMax) return; // truly full
    }

    // Find first free slot
    int idx = -1;
    for (int i = 0; i < kMax; ++i) {
        if (!pool_[i].alive) { idx = i; break; }
    }
    if (idx < 0) return;

    P& p = pool_[idx];
    p.alive = true;

    float angle = frand() * 6.28318f;
    float speed = burst ? (frand() * 180.0f + 60.0f)   // px/sec
                        : (frand() * 24.0f + 3.0f);
    p.x  = x;
    p.y  = y;
    p.vx = std::cos(angle) * speed;
    p.vy = std::sin(angle) * speed;
    p.life  = 1.0f;
    p.decay = burst ? (frand() * 0.7f + 0.5f)   // life/sec
                    : (frand() * 0.25f + 0.06f);
    p.r = burst ? (frand() * 2.0f + 0.5f)
                : (frand() * 1.2f + 0.2f);

    float roll = frand();
    if (burst)      p.kind = (roll < 0.5f) ? 1 : 0;
    else if (roll < 0.12f) p.kind = 1;
    else if (roll < 0.18f) p.kind = 2;
    else                   p.kind = 0;
}

void ParticleField::Update(float dt, float cx, float cy) {
    if (dt > 0.05f) dt = 0.05f; // clamp big frame gaps

    // Ambient spawn — roughly a handful per second near centre
    spawn_accum_ += dt;
    while (spawn_accum_ > 0.05f) {
        spawn_accum_ -= 0.05f;
        if (frand() < 0.5f) {
            spawn(cx + (frand() - 0.5f) * 240.0f,
                  cy + (frand() - 0.5f) * 160.0f,
                  false);
        }
    }

    // Advance
    int live = 0;
    for (int i = 0; i < kMax; ++i) {
        P& p = pool_[i];
        if (!p.alive) continue;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        if (p.kind >= 3) {
            const float keep = std::exp(-p.drag * dt);
            p.vx *= keep; p.vy *= keep;
            p.vy -= p.lift * dt;
        } else {
            p.vy += 14.0f * dt;   // slight gravity
        }
        p.life -= p.decay * dt;
        if (p.life <= 0.0f) { p.alive = false; continue; }
        ++live;
    }
    count_ = live;
}

void ParticleField::Burst(float x, float y, int n) {
    for (int i = 0; i < n; ++i) spawn(x, y, true);
}

void ParticleField::Draw(ImDrawList* dl) const {
    if (count_ <= 0) return;
    const ImTextureID pic = textures::GetUI("fx/spark");
    for (int i = 0; i < kMax; ++i) {
        const P& p = pool_[i];
        if (!p.alive) continue;
        if (p.kind == 3) {
            // A streak along its own motion: a white-hot head and a tail that
            // thins and fades behind it, the whole spark cooling from orange
            // to crimson as it dies.
            const float l = p.life;
            const float hot = l * l;
            const int r = 192 + (int)(63 * hot), g = 24 + (int)(160 * hot), b = 44 + (int)(80 * hot);
            const ImVec2 head(p.x, p.y);
            const float sp = std::sqrt(p.vx * p.vx + p.vy * p.vy);
            if (pic) {
                const float dx = sp > 0.01f ? p.vx / sp : 1.0f, dy = sp > 0.01f ? p.vy / sp : 0.0f;
                const float half = (sp * 0.045f + p.r) * 1.0625f, w = p.r * 3.0f;
                const float mx = p.x - dx * half * 0.6f, my = p.y - dy * half * 0.6f;
                Light(dl, pic, mx, my, dx * half, dy * half, -dy * w, dx * w, 0.5f, IM_COL32(r, g, b, (int)(235.0f * l)));
                Light(dl, pic, p.x, p.y, p.r * 1.9f, 0.0f, 0.0f, p.r * 1.9f, 0.0f, IM_COL32(255, 232, 210, (int)(240.0f * l)));
                continue;
            }
            const ImVec2 tail(p.x - p.vx * 0.045f, p.y - p.vy * 0.045f);
            constexpr int kSeg = 5;
            for (int j = 0; j < kSeg; ++j) {
                const float f0 = (float)j / kSeg, f1 = (float)(j + 1) / kSeg;
                const ImVec2 a(tail.x + (head.x - tail.x) * f0, tail.y + (head.y - tail.y) * f0);
                const ImVec2 b2(tail.x + (head.x - tail.x) * f1, tail.y + (head.y - tail.y) * f1);
                dl->AddLine(a, b2, IM_COL32(r, g, b, (int)(220.0f * l * f1 * f1)),
                            p.r * (0.45f + 0.55f * f1));
            }
            dl->AddCircleFilled(head, p.r * 0.75f, IM_COL32(255, 232, 210, (int)(240 * l)), 8);
            continue;
        }
        if (p.kind == 4) {
            // A soft glow around a small bright core, twinkling slightly.
            const float l = p.life;
            const float tw = 0.85f + 0.15f * std::sin((p.x + p.y) * 0.21f + l * 19.0f);
            const uint32_t hex = p.gold ? theme::HEX_GOLD : theme::HEX_CRIMSON;
            if (pic) {
                Light(dl, pic, p.x, p.y, p.r * 5.2f, 0.0f, 0.0f, p.r * 5.2f, 0.0f, theme::U32(hex, 0.60f * l * tw));
                Light(dl, pic, p.x, p.y, p.r * 1.9f, 0.0f, 0.0f, p.r * 1.9f, 0.0f,
                      p.gold ? IM_COL32(255, 236, 180, (int)(245 * l * tw)) : IM_COL32(255, 150, 130, (int)(245 * l * tw)));
                continue;
            }
            dl->AddCircleFilled(ImVec2(p.x, p.y), p.r * 3.2f, theme::U32(hex, 0.10f * l * tw), 16);
            dl->AddCircleFilled(ImVec2(p.x, p.y), p.r * 1.8f, theme::U32(hex, 0.22f * l * tw), 12);
            dl->AddCircleFilled(ImVec2(p.x, p.y), p.r * 0.8f,
                                p.gold ? IM_COL32(255, 236, 180, (int)(230 * l * tw))
                                       : IM_COL32(255, 140, 120, (int)(230 * l * tw)), 8);
            continue;
        }
        float a = p.life * 0.6f;
        ImU32 col;
        switch (p.kind) {
            case 1:  col = theme::U32(theme::HEX_CRIMSON,   a);        break;
            case 2:  col = theme::U32(theme::HEX_GOLD,      a * 0.7f); break;
            default: col = theme::U32(theme::HEX_MIST,      a * 0.5f); break;
        }
        dl->AddCircleFilled(ImVec2(p.x, p.y), p.r, col);
    }
}

} // namespace kaidan
