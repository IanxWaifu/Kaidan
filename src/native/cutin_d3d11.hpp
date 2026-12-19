#pragma once
// The live summon cut-ins (ui/cutin_fx.cpp) played back natively with
// Direct3D 11. cutin_fx records each frame on the CPU exactly as for OpenGL
// and hands the streams over; the shaders here are line-for-line ports of its
// GLSL, so the two renderers draw the same pixels.
#include <cstdint>
#include <vector>

namespace kaidan::gpu::cutin {
struct Batch { int first, count, blend, type; };   // cutin_fx's Canvas::Batch
struct Streams {
    const void* verts = nullptr; int vertCount = 0;   // Vtx, 64 bytes
    const void* dots = nullptr;  int dotCount = 0;    // Dot, 32 bytes
    const void* segs = nullptr;  int segCount = 0;    // Seg, 48 bytes
    const Batch* batches = nullptr; int batchCount = 0;
    const float* grads = nullptr; int gradRows = 0;   // 8 RGBA32F texels a row
};
// sprites: `layers` 64x64 RGBA float layers, stored as 16-bit float as on OpenGL.
bool Setup(const float* sprites, int layers);
// Plays the streams into the 16-bit offscreen target (at least w x h, grown up
// to cap). Leaves the render target that was bound before.
bool Render(const Streams& s, int w, int h, int capW, int capH);
struct Composite {
    int rx0, ry0, rx1, ry1;        // the region, framebuffer pixels, top-left origin
    int fbw, fbh;
    bool keyed;
    float winX, winY, winW, winH;  // the stage, GL window coordinates (bottom-left origin)
    float edge;
};
// Draws the target onto the bound render target (premultiplied over, dithered).
void Draw(const Composite& c);
// Dev: the target's top-left w x h, 16-bit RGBA, top row first.
bool ReadBack(int w, int h, std::vector<uint16_t>& rgba);
bool HasTarget();
void FreeTarget();
void Shutdown();
}
