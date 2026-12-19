#pragma once
#include "imgui.h"
#include <stdexcept>
struct SDL_Window;

namespace kaidan::native {
inline void Require(bool ok, const char* operation) {
    if (!ok) throw std::runtime_error(operation);
}
void Replay(ImDrawData* data, int width, int height, const unsigned char* rgba);
void Save(const char* file, void* bgra, int width, int height, int pitch);
void DirectX(SDL_Window*, ImDrawData&, int width, int height);
void Vulkan(SDL_Window*, ImDrawData&, int width, int height);
}
