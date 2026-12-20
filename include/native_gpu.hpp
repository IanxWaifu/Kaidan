#pragma once
// Native renderer: draws the game with Direct3D 11 or Vulkan directly, with no
// OpenGL and no ANGLE in between. Chosen at startup (gfx::Native(), and
// gfx::NativeVulkan() for which); every function here is a no-op returning
// failure when it is not active. Device(), Context() and the render-target
// textures are Direct3D 11 only (null / 0 on Vulkan).
// See NATIVE_RENDERER.md.
#include <SDL.h>
#include <vector>
#include "imgui.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;

namespace kaidan::gpu {
bool Active();
// Which native backend is drawing (both false when neither is active).
bool Direct3D();
bool Vulkan();
// Whether this build includes the Vulkan backend (Vulkan headers and volk found).
bool VulkanBuilt();
// For the Direct3D ports of the GPU effects (backdrop, cut-ins, video).
ID3D11Device* Device();
ID3D11DeviceContext* Context();
bool Init(SDL_Window* window);   // device and flip-model swap chain
bool InitUI();                   // ImGui renderer backend, once ImGui exists
void ShutdownUI();               // before ImGui::DestroyContext
void Shutdown();                 // device last
void NewFrame();
// Draw the UI into the back buffer, cleared first unless `clear` is null.
void Render(ImDrawData* data, const float* clear);
bool Present(int interval);
// Copy of the frame just rendered, top-down RGBA, opaque. For dev captures.
bool Capture(std::vector<unsigned char>& rgba, int& w, int& h);
// The card editor's and Artwork's own windows: a swap chain each on the same
// device. Their ImGui contexts init/shut down/new-frame the renderer with the
// *WindowUI calls while current.
bool OpenWindow(SDL_Window* window);
void CloseWindow(SDL_Window* window);
bool InitWindowUI();
void ShutdownWindowUI();
void WindowNewFrame();
void RenderWindow(SDL_Window* window, ImDrawData* data, const float* clear);
bool PresentWindow(SDL_Window* window, int interval);
// GPU frame timing (the native counterpart of the GL_TIME_ELAPSED ring in
// app.cpp): `slots` timestamp pairs. TimerResult never waits: 1 with the
// span in ns, 0 not ready yet, -1 void (the GPU clock changed mid-span).
bool TimerInit(int slots);
void TimerBegin(int slot);
void TimerEnd(int slot);
int TimerResult(int slot, unsigned long long& ns);
void TimerShutdown();
// Draw `data` with the current ImGui context's renderer into a w x h
// transparent target and read it back, top row first, straight RGBA (the Card
// Editor's PNG export). Leaves the frame's own target and viewport bound.
bool RenderOffscreen(ImDrawData* data, int w, int h, std::vector<unsigned char>& rgba);
// Dev: the extra window's frame just drawn, top-down RGBA.
bool CaptureWindow(SDL_Window* window, std::vector<unsigned char>& rgba, int& w, int& h);
// Draw callback: additive blending until the next render-state reset.
void SetAdditive(const ImDrawList*, const ImDrawCmd*);
// Draw callback: multiply blending (dst * (1 - a + src)) until the next reset.
void SetMultiply(const ImDrawList*, const ImDrawCmd*);

// RGBA8 textures, linear filtering, clamped: the only kind the UI uses.
// Ids are small non-zero integers so they fit the texture caches' 32 bits.
unsigned TexCreate(int w, int h, const void* rgba);   // rgba may be null
bool TexWrite(unsigned id, int x, int y, int w, int h, const void* rgba);  // tightly packed rows
void TexDestroy(unsigned id);
ImTextureID TexRef(unsigned id);
unsigned TexId(ImTextureID ref);
// An RGBA8 texture the GPU draws into (the video's converted frame), in the
// same table: drawn, deferred and destroyed like any other id.
unsigned TexCreateTarget(int w, int h);
ID3D11RenderTargetView* TexTarget(unsigned id);
size_t TexBytes();   // resident texture memory created through this API
}
