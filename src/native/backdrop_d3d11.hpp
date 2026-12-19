#pragma once
// The live menu/duel backdrop (ui/menu_bg.cpp) drawn natively with Direct3D 11.
// menu_bg builds the geometry, noise tile and sprite exactly as for OpenGL and
// hands them over; the shaders here are line-for-line ports of its GLSL.
#include <cstdint>

namespace kaidan::gpu::backdrop {
struct Data {
    const void* crackVerts = nullptr;   // menu_bg's CrackVert, 32 bytes each
    unsigned crackVertCount = 0;
    const uint32_t* indices = nullptr;
    unsigned indexCount = 0;
    const float* embers = nullptr;      // 4 corners (8 floats), then 16 floats per ember
    unsigned emberCount = 0;
    const uint8_t* noise = nullptr;     // 128x128, one byte per texel
    const uint8_t* sprite = nullptr;    // 128x128 RGBA, premultiplied
};
bool Setup(const Data& data);
// What one blended level of 0.6/255 is stored as: 0 on a GPU that truncates.
int CalibrateLevel();
struct Frame {
    float x0, y0, x1, y1, dispW, dispH, gp;
    float crackBias, emberBias;
    bool cracks, embers;
};
// Draws inside ImGui's renderer; ImGui's reset callback restores its state.
void Render(const Frame& f);
void Shutdown();
}
