// Native Direct3D 11 renderer. See include/native_gpu.hpp and NATIVE_RENDERER.md.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "gpu_backends.hpp"
#include "graphics.hpp"
#include "duel_engine.hpp"
#include "imgui_impl_dx11.h"
#include <SDL_syswm.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <wrl/client.h>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace kaidan::gpu::dx {
namespace {
using Microsoft::WRL::ComPtr;

struct Texture {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11RenderTargetView> rtv;   // TexCreateTarget's only
    size_t bytes = 0;
};

SDL_Window* window = nullptr;
ComPtr<ID3D11Device> device;
ComPtr<ID3D11DeviceContext> context;
ComPtr<IDXGISwapChain1> swapChain;
ComPtr<ID3D11RenderTargetView> target;
ComPtr<ID3D11Texture2D> staging;     // dev captures only, made on first use
ComPtr<IDXGIFactory2> factory;       // for the extra windows' swap chains
ComPtr<IDXGIDevice1> dxgiDevice;     // its frame latency follows the window count

// The card editor's and Artwork's own windows: a swap chain each, drawn with
// the same device (their ImGui contexts share the main font atlas).
struct Extra {
    SDL_Window* window = nullptr;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID3D11RenderTargetView> target;
    int width = 0, height = 0;
};
std::vector<std::unique_ptr<Extra>> extras;

// GPU frame timer: a ring of timestamp pairs, each inside a disjoint query
// that says whether the GPU clock stayed steady between them.
struct TimerSlot { ComPtr<ID3D11Query> disjoint, begin, end; };
std::vector<TimerSlot> timers;
int width = 0, height = 0;
bool active = false;
bool uiReady = false;
bool lost = false;

std::vector<Texture> textures(1);    // slot 0 is never used: id 0 means "none"
std::vector<unsigned> freeIds;
std::unordered_map<void*, unsigned> idOfView;
size_t textureBytes = 0;

void Log(const char* what, HRESULT hr) {
    engine::DebugLog("[d3d11] %s failed (0x%08lX)\n", what, (unsigned long)hr);
}

Extra* ExtraFor(SDL_Window* w) {
    for (auto& e : extras) if (e->window == w) return e.get();
    return nullptr;
}

bool MakeTarget() {
    target.Reset();
    ComPtr<ID3D11Texture2D> back;
    HRESULT hr = swapChain->GetBuffer(0, IID_PPV_ARGS(&back));
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(back.Get(), nullptr, &target);
    if (FAILED(hr)) { Log("render target", hr); return false; }
    return true;
}

// Follow the window's pixel size. Flip-model buffers must be released before
// ResizeBuffers, so the view goes first.
bool FitWindow() {
    int w = 0, h = 0;
    if (!gfx::DevPicture(&w, &h)) SDL_GetWindowSizeInPixels(window, &w, &h);
    if (w <= 0 || h <= 0) return false;            // minimized: nothing to draw into
    if (w == width && h == height && target) return true;
    target.Reset();
    staging.Reset();
    context->OMSetRenderTargets(0, nullptr, nullptr);
    context->Flush();
    const HRESULT hr = swapChain->ResizeBuffers(0, UINT(w), UINT(h), DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) { Log("ResizeBuffers", hr); return false; }
    width = w; height = h;
    return MakeTarget();
}
}

bool Active() { return active; }
ID3D11Device* Device() { return active ? device.Get() : nullptr; }
ID3D11DeviceContext* Context() { return active ? context.Get() : nullptr; }

bool Init(SDL_Window* w) {
    if (active) return true;
    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(w, &wm) || wm.subsystem != SDL_SYSWM_WINDOWS) return false;
    // Without this the NVIDIA driver hands our calls to a worker thread and
    // Present waits for it: ~0.5ms per present, and frame gaps that wandered
    // between 5.7 and 8.2ms at 144Hz. With it set, the deck screen presents in
    // 0.09ms with gaps of 6.75-7.12ms, as steady as ANGLE. This renderer makes
    // a few hundred calls a frame from one thread, so a driver thread has
    // nothing to overlap.
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
    if (std::getenv("KAIDAN_DEV_D3D_DEBUG")) flags |= D3D11_CREATE_DEVICE_DEBUG;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels,
        UINT(std::size(levels)), D3D11_SDK_VERSION, &device, nullptr, &context);
    if (FAILED(hr)) { Log("D3D11CreateDevice", hr); return false; }

    ComPtr<IDXGIDevice1> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    hr = device.As(&dxgi);
    if (SUCCEEDED(hr)) hr = dxgi->GetAdapter(&adapter);
    if (SUCCEEDED(hr)) hr = adapter->GetParent(IID_PPV_ARGS(&factory));
    if (FAILED(hr)) { Log("DXGI factory", hr); device.Reset(); context.Reset(); return false; }
    // One frame queued at most, the same latency the OpenGL path runs with.
    dxgi->SetMaximumFrameLatency(1);
    dxgiDevice = dxgi;

    if (!gfx::DevPicture(&width, &height)) SDL_GetWindowSizeInPixels(w, &width, &height);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = UINT(width > 0 ? width : 1);
    desc.Height = UINT(height > 0 ? height : 1);
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    hr = factory->CreateSwapChainForHwnd(device.Get(), wm.info.win.window, &desc, nullptr, nullptr, &swapChain);
    if (FAILED(hr)) { Log("CreateSwapChainForHwnd", hr); device.Reset(); context.Reset(); return false; }
    // SDL handles fullscreen itself; DXGI's Alt+Enter would fight it.
    factory->MakeWindowAssociation(wm.info.win.window, DXGI_MWA_NO_ALT_ENTER);
    width = int(desc.Width); height = int(desc.Height);
    window = w;
    if (!MakeTarget()) {
        target.Reset(); swapChain.Reset(); context.Reset(); device.Reset();
        return false;
    }
    active = true;
    D3D_FEATURE_LEVEL level = device->GetFeatureLevel();
    DXGI_ADAPTER_DESC ad{};
    adapter->GetDesc(&ad);
    char name[128] = {};
    WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, name, sizeof(name) - 1, nullptr, nullptr);
    engine::DebugLog("[graphics] Native Direct3D 11 (feature level %x.%x) on %s\n",
        (level >> 12) & 0xF, (level >> 8) & 0xF, name);
    return true;
}

bool InitUI() { return active && (uiReady = ImGui_ImplDX11_Init(device.Get(), context.Get())); }
void ShutdownUI() {
    if (uiReady) ImGui_ImplDX11_Shutdown();
    uiReady = false;
}

void Shutdown() {
    if (!active) return;
    ShutdownUI();
    extras.clear();
    timers.clear();
    factory.Reset();
    dxgiDevice.Reset();
    textures.assign(1, Texture{});
    freeIds.clear();
    idOfView.clear();
    textureBytes = 0;
    staging.Reset();
    target.Reset();
    if (context) { context->ClearState(); context->Flush(); }
    swapChain.Reset();
    context.Reset();
    device.Reset();
    window = nullptr;
    active = false;
}

void NewFrame() { if (uiReady) ImGui_ImplDX11_NewFrame(); }

void Render(ImDrawData* data, const float* clear) {
    if (!active || lost || !FitWindow()) return;
    ID3D11RenderTargetView* rtv = target.Get();
    context->OMSetRenderTargets(1, &rtv, nullptr);
    if (clear) context->ClearRenderTargetView(rtv, clear);
    if (data && uiReady) ImGui_ImplDX11_RenderDrawData(data);
}

bool Present(int interval) {
    if (!active || lost) return false;
    const HRESULT hr = swapChain->Present(UINT(interval > 0 ? 1 : 0), 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        Log("Present (device lost)", device->GetDeviceRemovedReason());
        lost = true;
        return false;
    }
    return SUCCEEDED(hr) || hr == DXGI_STATUS_OCCLUDED;
}

bool OpenWindow(SDL_Window* w) {
    if (!active || lost || !factory || ExtraFor(w)) return false;
    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(w, &wm) || wm.subsystem != SDL_SYSWM_WINDOWS) return false;
    auto e = std::make_unique<Extra>();
    e->window = w;
    SDL_GetWindowSizeInPixels(w, &e->width, &e->height);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = UINT(e->width > 0 ? e->width : 1);
    desc.Height = UINT(e->height > 0 ? e->height : 1);
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    HRESULT hr = factory->CreateSwapChainForHwnd(device.Get(), wm.info.win.window, &desc, nullptr, nullptr, &e->chain);
    if (FAILED(hr)) { Log("CreateSwapChainForHwnd (extra window)", hr); return false; }
    factory->MakeWindowAssociation(wm.info.win.window, DXGI_MWA_NO_ALT_ENTER);
    e->width = int(desc.Width); e->height = int(desc.Height);
    ComPtr<ID3D11Texture2D> back;
    hr = e->chain->GetBuffer(0, IID_PPV_ARGS(&back));
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(back.Get(), nullptr, &e->target);
    if (FAILED(hr)) { Log("render target (extra window)", hr); return false; }
    extras.push_back(std::move(e));
    // The latency limit counts presents on the whole device, and each window
    // presents once a frame: allow one per window, so the main window keeps
    // its one frame and the editor's present does not wait out the main
    // window's (3.3ms a frame at 144Hz before, measured).
    if (dxgiDevice) dxgiDevice->SetMaximumFrameLatency(UINT(1 + extras.size()));
    return true;
}

void CloseWindow(SDL_Window* w) {
    for (size_t i = 0; i < extras.size(); ++i) {
        if (extras[i]->window != w) continue;
        if (context) { context->OMSetRenderTargets(0, nullptr, nullptr); context->Flush(); }
        extras.erase(extras.begin() + std::ptrdiff_t(i));
        if (dxgiDevice) dxgiDevice->SetMaximumFrameLatency(UINT(1 + extras.size()));
        return;
    }
}

bool InitWindowUI() { return active && ImGui_ImplDX11_Init(device.Get(), context.Get()); }
void ShutdownWindowUI() { if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplDX11_Shutdown(); }
void WindowNewFrame() { if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplDX11_NewFrame(); }

void RenderWindow(SDL_Window* w, ImDrawData* data, const float* clear) {
    Extra* e = ExtraFor(w);
    if (!active || lost || !e) return;
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(w, &pw, &ph);
    if (pw <= 0 || ph <= 0) return;
    if (pw != e->width || ph != e->height || !e->target) {
        e->target.Reset();
        context->OMSetRenderTargets(0, nullptr, nullptr);
        context->Flush();
        HRESULT hr = e->chain->ResizeBuffers(0, UINT(pw), UINT(ph), DXGI_FORMAT_UNKNOWN, 0);
        ComPtr<ID3D11Texture2D> back;
        if (SUCCEEDED(hr)) hr = e->chain->GetBuffer(0, IID_PPV_ARGS(&back));
        if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(back.Get(), nullptr, &e->target);
        if (FAILED(hr)) { Log("ResizeBuffers (extra window)", hr); return; }
        e->width = pw; e->height = ph;
    }
    ID3D11RenderTargetView* rtv = e->target.Get();
    context->OMSetRenderTargets(1, &rtv, nullptr);
    if (clear) context->ClearRenderTargetView(rtv, clear);
    if (data && ImGui::GetIO().BackendRendererUserData) ImGui_ImplDX11_RenderDrawData(data);
}

bool PresentWindow(SDL_Window* w, int interval) {
    Extra* e = ExtraFor(w);
    if (!active || lost || !e) return false;
    const HRESULT hr = e->chain->Present(UINT(interval > 0 ? 1 : 0), 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        Log("Present (device lost)", device->GetDeviceRemovedReason());
        lost = true;
        return false;
    }
    return SUCCEEDED(hr) || hr == DXGI_STATUS_OCCLUDED;
}

bool TimerInit(int slots) {
    timers.clear();
    if (!active || slots <= 0) return false;
    D3D11_QUERY_DESC dj{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
    D3D11_QUERY_DESC ts{ D3D11_QUERY_TIMESTAMP, 0 };
    timers.resize(size_t(slots));
    for (auto& t : timers) {
        if (FAILED(device->CreateQuery(&dj, &t.disjoint)) || FAILED(device->CreateQuery(&ts, &t.begin)) ||
            FAILED(device->CreateQuery(&ts, &t.end))) {
            timers.clear();
            return false;
        }
    }
    return true;
}

void TimerBegin(int slot) {
    if (!active || slot < 0 || size_t(slot) >= timers.size()) return;
    context->Begin(timers[size_t(slot)].disjoint.Get());
    context->End(timers[size_t(slot)].begin.Get());
}

void TimerEnd(int slot) {
    if (!active || slot < 0 || size_t(slot) >= timers.size()) return;
    context->End(timers[size_t(slot)].end.Get());
    context->End(timers[size_t(slot)].disjoint.Get());
}

int TimerResult(int slot, unsigned long long& ns) {
    if (!active || slot < 0 || size_t(slot) >= timers.size()) return -1;
    TimerSlot& t = timers[size_t(slot)];
    // Never waits: DONOTFLUSH, and S_FALSE simply means "not yet".
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
    HRESULT hr = context->GetData(t.disjoint.Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (hr == S_FALSE) return 0;
    if (FAILED(hr) || dj.Disjoint || dj.Frequency == 0) return -1;
    UINT64 a = 0, b = 0;
    if (context->GetData(t.begin.Get(), &a, sizeof(a), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
        context->GetData(t.end.Get(), &b, sizeof(b), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK || b < a)
        return -1;
    ns = (unsigned long long)((double)(b - a) * 1.0e9 / (double)dj.Frequency);
    return 1;
}

void TimerShutdown() { timers.clear(); }

bool RenderOffscreen(ImDrawData* data, int w, int h, std::vector<unsigned char>& rgba) {
    if (!active || lost || !data || w <= 0 || h <= 0 || !ImGui::GetIO().BackendRendererUserData) return false;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = UINT(w); d.Height = UINT(h);
    d.MipLevels = 1; d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> tex, copy;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &tex))) return false;
    if (FAILED(device->CreateRenderTargetView(tex.Get(), nullptr, &rtv))) return false;
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &copy))) return false;

    // Whatever the frame in progress has bound goes back afterwards.
    ComPtr<ID3D11RenderTargetView> prevRtv;
    ComPtr<ID3D11DepthStencilView> prevDsv;
    context->OMGetRenderTargets(1, &prevRtv, &prevDsv);
    UINT nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT vps[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    context->RSGetViewports(&nvp, vps);

    ID3D11RenderTargetView* view = rtv.Get();
    context->OMSetRenderTargets(1, &view, nullptr);
    const float clear[4] = { 0, 0, 0, 0 };
    context->ClearRenderTargetView(view, clear);
    ImGui_ImplDX11_RenderDrawData(data);   // sets its own viewport from DisplaySize

    ID3D11RenderTargetView* prev = prevRtv.Get();
    context->OMSetRenderTargets(prev ? 1 : 0, prev ? &prev : nullptr, prevDsv.Get());
    if (nvp) context->RSSetViewports(nvp, vps);

    context->CopyResource(copy.Get(), tex.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    rgba.resize(size_t(w) * h * 4);
    for (int y = 0; y < h; ++y)
        std::memcpy(rgba.data() + size_t(y) * w * 4,
                    static_cast<const unsigned char*>(m.pData) + size_t(y) * m.RowPitch, size_t(w) * 4);
    context->Unmap(copy.Get(), 0);
    return true;
}

bool CaptureWindow(SDL_Window* win, std::vector<unsigned char>& rgba, int& w, int& h) {
    Extra* e = ExtraFor(win);
    if (!active || !e || !e->chain || e->width <= 0 || e->height <= 0) return false;
    ComPtr<ID3D11Texture2D> back, copy;
    if (FAILED(e->chain->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    D3D11_TEXTURE2D_DESC d{};
    back->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &copy))) return false;
    context->CopyResource(copy.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    w = int(d.Width); h = int(d.Height);
    rgba.resize(size_t(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const unsigned char* src = static_cast<const unsigned char*>(m.pData) + size_t(y) * m.RowPitch;
        unsigned char* dst = rgba.data() + size_t(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            dst[x * 4 + 0] = src[x * 4 + 2];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 0];
            dst[x * 4 + 3] = 255;
        }
    }
    context->Unmap(copy.Get(), 0);
    return true;
}

bool Capture(std::vector<unsigned char>& rgba, int& w, int& h) {
    if (!active || !target || width <= 0 || height <= 0) return false;
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    if (!staging) {
        D3D11_TEXTURE2D_DESC d{};
        back->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d.BindFlags = 0;
        d.MiscFlags = 0;
        if (FAILED(device->CreateTexture2D(&d, nullptr, &staging))) return false;
    }
    context->CopyResource(staging.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    w = width; h = height;
    rgba.resize(size_t(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const auto* src = static_cast<const unsigned char*>(m.pData) + size_t(y) * m.RowPitch;
        auto* dst = rgba.data() + size_t(y) * w * 4;
        for (int x = 0; x < w; ++x) {          // BGRA -> RGBA, opaque
            dst[4 * x + 0] = src[4 * x + 2];
            dst[4 * x + 1] = src[4 * x + 1];
            dst[4 * x + 2] = src[4 * x + 0];
            dst[4 * x + 3] = 255;
        }
    }
    context->Unmap(staging.Get(), 0);
    return true;
}

void SetAdditive(const ImDrawList* list, const ImDrawCmd* cmd) {
    if (active) ImGui_ImplDX11_SetAdditive(list, cmd);
}

void SetMultiply(const ImDrawList* list, const ImDrawCmd* cmd) {
    if (active) ImGui_ImplDX11_SetMultiply(list, cmd);
}

namespace {
unsigned Register(Texture&& t) {
    textureBytes += t.bytes;
    unsigned id;
    if (!freeIds.empty()) { id = freeIds.back(); freeIds.pop_back(); }
    else { id = unsigned(textures.size()); textures.emplace_back(); }
    idOfView[t.view.Get()] = id;
    textures[id] = std::move(t);
    return id;
}
}

unsigned TexCreateTarget(int w, int h) {
    if (!active || lost || w <= 0 || h <= 0 || w > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        h > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) return 0;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = UINT(w);
    d.Height = UINT(h);
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    Texture t;
    HRESULT hr = device->CreateTexture2D(&d, nullptr, &t.tex);
    if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(t.tex.Get(), nullptr, &t.view);
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(t.tex.Get(), nullptr, &t.rtv);
    if (FAILED(hr)) {
        engine::DebugLog("[tex] render target failed d3d11 (%dx%d) 0x%08lX\n", w, h, (unsigned long)hr);
        return 0;
    }
    t.bytes = size_t(w) * h * 4;
    return Register(std::move(t));
}

ID3D11RenderTargetView* TexTarget(unsigned id) {
    if (id == 0 || id >= textures.size()) return nullptr;
    return textures[id].rtv.Get();
}

unsigned TexCreate(int w, int h, const void* rgba) {
    if (!active || lost || w <= 0 || h <= 0 || w > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        h > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) return 0;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = UINT(w);
    d.Height = UINT(h);
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{rgba, UINT(w) * 4, 0};
    Texture t;
    HRESULT hr = device->CreateTexture2D(&d, rgba ? &init : nullptr, &t.tex);
    if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(t.tex.Get(), nullptr, &t.view);
    if (FAILED(hr)) {
        engine::DebugLog("[tex] UPLOAD FAILED d3d11 (%dx%d, %.1fMB) 0x%08lX\n", w, h,
            double(size_t(w) * h * 4) / (1024.0 * 1024.0), (unsigned long)hr);
        return 0;
    }
    t.bytes = size_t(w) * h * 4;
    return Register(std::move(t));
}

bool TexWrite(unsigned id, int x, int y, int w, int h, const void* rgba) {
    if (!active || id == 0 || id >= textures.size() || !textures[id].tex || !rgba || w <= 0 || h <= 0)
        return false;
    const D3D11_BOX box{UINT(x), UINT(y), 0, UINT(x + w), UINT(y + h), 1};
    context->UpdateSubresource(textures[id].tex.Get(), 0, &box, rgba, UINT(w) * 4, 0);
    return true;
}

void TexDestroy(unsigned id) {
    if (id == 0 || id >= textures.size() || !textures[id].tex) return;
    idOfView.erase(textures[id].view.Get());
    textureBytes -= textures[id].bytes;
    textures[id] = Texture{};
    freeIds.push_back(id);
}

ImTextureID TexRef(unsigned id) {
    if (id == 0 || id >= textures.size()) return ImTextureID_Invalid;
    return (ImTextureID)(intptr_t)textures[id].view.Get();
}

unsigned TexId(ImTextureID ref) {
    auto it = idOfView.find((void*)(intptr_t)ref);
    return it == idOfView.end() ? 0 : it->second;
}

size_t TexBytes() { return textureBytes; }
}
