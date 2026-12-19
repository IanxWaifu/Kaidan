#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// particles.hpp  —  Lightweight ink-particle field for the main menu.
// Mirrors the HTML <canvas> ambient drift + crimson hover bursts.
// ─────────────────────────────────────────────────────────────────────────────

struct ImDrawList;

namespace kaidan {

class ParticleField {
public:
    // Advance the simulation by dt seconds and spawn ambient drift near (cx,cy).
    void Update(float dt, float cx, float cy);

    // Emit a burst of `n` crimson-tinted particles at (x,y).
    void Burst(float x, float y, int n = 14);

    // The menu's hover sparks: thrown off a vertical edge at x, spanning
    // y-half..y+half, mostly to the right. Fast streaks that slow and cool
    // from hot red to crimson, and slower glowing embers that drift upward
    // (a few of them gold). `scale` is the UI scale, so they size with the
    // screen.
    void Sparks(float x, float y, float half, float scale);

    // Draw all live particles into the given draw list.
    void Draw(ImDrawList* dl) const;

private:
    struct P {
        float x, y, vx, vy;
        float life, decay, r;
        int   kind;   // 0 = ash, 1 = crimson, 2 = gold, 3 = spark streak, 4 = ember
        float drag = 0.0f;   // velocity lost per second (exponential)
        float lift = 0.0f;   // upward pull, px/s^2 (negative: a fall)
        float t0 = 0.0f;     // starting life, so a spark knows how far it has cooled
        bool  gold = false;  // an ember in gold rather than crimson
        bool  alive;
    };

    static constexpr int kMax = 400;
    P     pool_[kMax]{};
    int   count_ = 0;
    float spawn_accum_ = 0.0f;

    void spawn(float x, float y, bool burst);
    P*   claim();
};

} // namespace kaidan
