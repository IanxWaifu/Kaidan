#include "replay.hpp"
#include "imgui_impl_dx11.h"
#include <SDL.h>
#include <SDL_syswm.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

namespace kaidan::native {
using Microsoft::WRL::ComPtr;

void DirectX(SDL_Window* window, ImDrawData& frame, int width, int height) {
    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    Require(SDL_GetWindowWMInfo(window, &wm) == SDL_TRUE, "SDL window handle");
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    Require(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)), "D3D11 device");
    ComPtr<IDXGIDevice1> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    Require(SUCCEEDED(device.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
        SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(&factory))), "DXGI factory");
    Require(SUCCEEDED(dxgi->SetMaximumFrameLatency(1)), "DXGI frame latency");
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> swap;
    Require(SUCCEEDED(factory->CreateSwapChainForHwnd(device.Get(), wm.info.win.window,
        &desc, nullptr, nullptr, &swap)), "DXGI flip swapchain");
    ComPtr<ID3D11Texture2D> back, staging;
    ComPtr<ID3D11RenderTargetView> view;
    Require(SUCCEEDED(swap->GetBuffer(0, IID_PPV_ARGS(&back))) &&
        SUCCEEDED(device->CreateRenderTargetView(back.Get(), nullptr, &view)), "D3D11 render target");
    D3D11_TEXTURE2D_DESC copy{};
    back->GetDesc(&copy);
    copy.Usage = D3D11_USAGE_STAGING;
    copy.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    copy.BindFlags = copy.MiscFlags = 0;
    Require(SUCCEEDED(device->CreateTexture2D(&copy, nullptr, &staging)), "D3D11 staging");
    Require(ImGui_ImplDX11_Init(device.Get(), context.Get()), "D3D11 UI");
    struct Cleanup {
        ImDrawData& data;
        ~Cleanup() {
            for (auto* tex : *data.Textures) if (tex->BackendUserData) {
                tex->UnusedFrames = 1;
                tex->SetStatus(ImTextureStatus_WantDestroy);
                ImGui_ImplDX11_UpdateTexture(tex);
            }
            ImGui_ImplDX11_Shutdown();
        }
    } cleanup{frame};
    for (int i = 0; i < 8; ++i) {
        ImGui_ImplDX11_NewFrame();
        context->OMSetRenderTargets(1, view.GetAddressOf(), nullptr);
        const float black[] = {0, 0, 0, 1};
        context->ClearRenderTargetView(view.Get(), black);
        ImGui_ImplDX11_RenderDrawData(&frame);
        if (i == 7) context->CopyResource(staging.Get(), back.Get());
        Require(SUCCEEDED(swap->Present(1, 0)), "DXGI presentation");
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    Require(SUCCEEDED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)), "D3D11 readback");
    Save("native-d3d11.bmp", mapped.pData, width, height, mapped.RowPitch);
    context->Unmap(staging.Get(), 0);
}
}
