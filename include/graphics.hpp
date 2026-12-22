#pragma once
#include <SDL.h>
#include <SDL_opengl.h>
#include "graphics_choice.hpp"

namespace kaidan::gfx {
void Begin(bool retryWithD3D = false);
void Fallback();
void ConfirmStartup();
inline Uint32 WindowFlag() { return Native() ? 0u : Uint32(SDL_WINDOW_OPENGL); }
inline const char* ShaderVersion() { return "#version 330"; }

SDL_GLContext CreateContext(SDL_Window*);
void DeleteContext(SDL_GLContext);
int MakeCurrent(SDL_Window*, SDL_GLContext);
SDL_Window* GetCurrentWindow();
SDL_GLContext GetCurrentContext();
void GetDrawableSize(SDL_Window*, int*, int*);
bool NativeD3D11();
// Test captures (KAIDAN_DEV_SHOT, DirectX 11): the window is a small one out of the
// way, and the picture inside it keeps the size the capture asks for.
void SetDevPicture(int w, int h);
bool DevPicture(int* w, int* h);
void SwapWindow(SDL_Window*);
int SetSwapInterval(int);
int GetSwapInterval();
void* GetProcAddress(const char*);
using SourceFn = void (APIENTRY*)(GLuint, GLsizei, const char* const*, const GLint*);
void ShaderSource(SourceFn, GLuint, const char*);

#define KAIDAN_GL(name) extern decltype(&::name) name;
#include "graphics_calls.inc"
#undef KAIDAN_GL
}
