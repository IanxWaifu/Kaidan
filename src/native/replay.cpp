#include "replay.hpp"
#include "duel_engine.hpp"
#include "../screens/screen_duel_zonefx.hpp"
#include "imgui_impl_dx11.h"
#include "imgui_impl_vulkan.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include <memory>
#include <unordered_map>
#include <cstdlib>
#include <cstring>
#include <cmath>

namespace kaidan::native {
void Save(const char* file, void* pixels, int width, int height, int pitch) {
    auto* image = SDL_CreateRGBSurfaceWithFormatFrom(pixels, width, height, 32, pitch, SDL_PIXELFORMAT_BGRX32);
    Require(image != nullptr, SDL_GetError());
    int result = SDL_SaveBMP(image, file);
    SDL_FreeSurface(image);
    Require(result == 0, SDL_GetError());
}

namespace {
// Test-only snapshot. The production renderer never reads textures back.
struct Snapshot {
    ImDrawData frame;
    std::unordered_map<GLuint, ImTextureData> images;
    ImVector<ImTextureData*> textures;
    ~Snapshot() { for (auto* list : frame.CmdLists) IM_DELETE(list); }

    void Capture(const ImDrawData& source, int height, ImDrawCallback reset) {
        frame.Valid = true;
        frame.DisplayPos = source.DisplayPos;
        frame.DisplaySize = source.DisplaySize;
        frame.FramebufferScale = source.FramebufferScale;
        frame.Textures = &textures;
        for (auto* input : source.CmdLists) {
            auto* list = input->CloneOutput();
            frame.CmdLists.push_back(list);
            frame.TotalIdxCount += list->IdxBuffer.Size;
            frame.TotalVtxCount += list->VtxBuffer.Size;
            for (auto& cmd : list->CmdBuffer) {
                if (cmd.UserCallback) {
                    Require(cmd.UserCallback == reset || cmd.UserCallback == ImDrawCallback_ResetRenderState ||
                            cmd.UserCallback == zonefx::BlendAdd || cmd.UserCallback == zonefx::BlendMul,
                            "custom draw callback needs a native implementation");
                    continue;
                }
                if (!cmd.ElemCount) continue;
                // Match the client GL scissor exactly. GL truncates the bottom
                // and height separately before reflecting to top-down coordinates.
                const auto origin = frame.DisplayPos;
                const auto scale = frame.FramebufferScale;
                auto& clip = cmd.ClipRect;
                float x0 = (clip.x - origin.x) * scale.x;
                float y0 = (clip.y - origin.y) * scale.y;
                float x1 = (clip.z - origin.x) * scale.x;
                float y1 = (clip.w - origin.y) * scale.y;
                int left = int(x0), right = left + int(x1 - x0);
                int bottom = height - int(float(height) - y1), top = bottom - int(y1 - y0);
                clip = ImVec4(origin.x + left / scale.x, origin.y + top / scale.y,
                              origin.x + right / scale.x, origin.y + bottom / scale.y);
                // Resolve the opposite horizontal edge tie rule only for
                // untextured fills. Preserve all glyph and artwork sampling.
                auto adjust = [&](ImDrawVert& v) {
                    float y = (v.pos.y - origin.y) * scale.y;
                    if (std::fabs(y - std::floor(y) - 0.5f) < 1.0f / 512.0f)
                        v.pos.y += (std::floor(y) + 0.5f + 1.0f / 256.0f - y) / scale.y;
                };
                const auto* indices = list->IdxBuffer.Data + cmd.IdxOffset;
                auto* vertices = list->VtxBuffer.Data + cmd.VtxOffset;
                for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
                    auto& a = vertices[indices[i]];
                    auto& b = vertices[indices[i + 1]];
                    auto& c = vertices[indices[i + 2]];
                    if (a.uv.x != b.uv.x || b.uv.x != c.uv.x || a.uv.y != b.uv.y || b.uv.y != c.uv.y)
                        continue;
                    // A full-width gradient edge can fade to zero alpha at
                    // one end. Skip the short edges of AA outlines.
                    const bool opaqueEdge = (a.col & IM_COL32_A_MASK) && (b.col & IM_COL32_A_MASK) && (c.col & IM_COL32_A_MASK);
                    auto edge = [&](ImDrawVert& first, ImDrawVert& second) {
                        if (first.pos.y == second.pos.y &&
                            (opaqueEdge || std::fabs(first.pos.x - second.pos.x) * scale.x >= 8.0f)) {
                            adjust(first);
                            adjust(second);
                        }
                    };
                    edge(a, b);
                    edge(b, c);
                    edge(c, a);
                }
                GLuint id = (GLuint)cmd.GetTexID();
                Require(id && glIsTexture(id), "missing texture");
                auto [it, created] = images.try_emplace(id);
                auto& image = it->second;
                if (created) {
                    glBindTexture(GL_TEXTURE_2D, id);
                    GLint w = 0, h = 0;
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
                    Require(w > 0 && h > 0 && w <= 16384 && h <= 16384, "invalid texture dimensions");
                    image.Create(ImTextureFormat_RGBA32, w, h);
                    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.Pixels);
                    Require(glGetError() == GL_NO_ERROR, "texture readback failed");
                    textures.push_back(&image);
                }
                cmd.TexRef = image.GetTexRef();
            }
        }
        frame.CmdListsCount = frame.CmdLists.Size;
    }
};
}

void Replay(ImDrawData* source, int width, int height, const unsigned char* rgba) {
    const char* api = std::getenv("KAIDAN_DEV_NATIVE_REPLAY");
    bool vk = !std::strcmp(api, "vulkan");
    if (!vk && std::strcmp(api, "d3d11")) return;
    auto* previous = ImGui::GetCurrentContext();
    GLint binding = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
    GLint rowLength = 0, alignment = 0;
    glGetIntegerv(GL_PACK_ROW_LENGTH, &rowLength);
    glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    try {
        Snapshot snapshot;
        auto reset = ImGui::GetPlatformIO().DrawCallback_ResetRenderState;
        snapshot.Capture(*source, height, reset);
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
            SDL_CreateWindow("Kaidan native replay", 0, 0, width, height,
                SDL_WINDOW_HIDDEN), SDL_DestroyWindow);
        Require(window != nullptr, SDL_GetError());
        auto* context = ImGui::CreateContext();
        ImGui::SetCurrentContext(context);
        ImGui::GetIO().IniFilename = nullptr;
        for (auto* list : snapshot.frame.CmdLists) {
            for (auto& cmd : list->CmdBuffer) {
                // Each renderer maps the reset marker to its own callback before recording.
                if (cmd.UserCallback == reset && reset) cmd.UserCallback = ImDrawCallback_ResetRenderState;
                if (cmd.UserCallback == zonefx::BlendAdd)
                    cmd.UserCallback = vk ? ImGui_ImplVulkan_SetAdditive : ImGui_ImplDX11_SetAdditive;
                else if (cmd.UserCallback == zonefx::BlendMul)
                    cmd.UserCallback = vk ? ImGui_ImplVulkan_SetMultiply : ImGui_ImplDX11_SetMultiply;
            }
        }
        (vk ? Vulkan : DirectX)(window.get(), snapshot.frame, width, height);
        using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
        Surface bmp(SDL_LoadBMP(vk ? "native-vulkan.bmp" : "native-d3d11.bmp"), SDL_FreeSurface);
        Require(bmp && bmp->w == width && bmp->h == height, "readback dimensions");
        Surface rgb(SDL_ConvertSurfaceFormat(bmp.get(), SDL_PIXELFORMAT_RGBA32, 0), SDL_FreeSurface);
        Require(rgb != nullptr, "readback conversion");
        unsigned changed = 0, aboveOne = 0, peak = 0;
        for (int y = 0; y < height; ++y) {
            auto* row = static_cast<const unsigned char*>(rgb->pixels) + y * rgb->pitch;
            for (int x = 0; x < width; ++x) {
                auto* expected = rgba + 4 * (y * width + x);
                auto* actual = row + 4 * x;
                if (!std::memcmp(actual, expected, 3)) continue;
                ++changed;
                unsigned pixelDelta = 0;
                for (int c = 0; c < 3; ++c) {
                    unsigned delta = std::abs(int(actual[c]) - int(expected[c]));
                    if (delta > pixelDelta) pixelDelta = delta;
                }
                if (pixelDelta > 1) ++aboveOne;
                if (pixelDelta > peak) peak = pixelDelta;
            }
        }
        engine::DebugLog("[native] %s changed pixels %u, max channel difference %u, pixels above one %u\n",
            api, changed, peak, aboveOne);
        // Permit a few pixels where blending and raster rounding compound.
        const auto pixelCount = unsigned(width) * unsigned(height);
        Require(peak <= 2 && aboveOne <= pixelCount / 100000 &&
                changed <= pixelCount / 1000, "RGB comparison");
        engine::DebugLog("[native] %s replay passed: %d vertices, %d textures\n",
            api, snapshot.frame.TotalVtxCount, snapshot.textures.Size);
    } catch (const std::exception& e) {
        engine::DebugLog("[native] %s failed: %s\n", api, e.what());
    }
    if (ImGui::GetCurrentContext() != previous) ImGui::DestroyContext();
    ImGui::SetCurrentContext(previous);
    glBindTexture(GL_TEXTURE_2D, binding);
    glPixelStorei(GL_PACK_ROW_LENGTH, rowLength);
    glPixelStorei(GL_PACK_ALIGNMENT, alignment);
}
}
