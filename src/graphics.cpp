#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "graphics.hpp"
#include "prefs.hpp"
#include <SDL_syswm.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <cstring>
#include "native_gpu.hpp"

namespace kaidan::engine { void DebugLog(const char* fmt, ...); }

namespace kaidan::gfx {
#define KAIDAN_GL(name) decltype(&::name) name = &::name;
#include "graphics_calls.inc"
#undef KAIDAN_GL

namespace {
enum Api { Auto, Desktop, D3D11, Vulkan };
constexpr const char* keys[] = {"auto","opengl","d3d11","vulkan"};
constexpr const char* labels[] = {"Automatic","OpenGL","DirectX 11","Vulkan"};
Api active = Desktop;
bool automatic = false;
bool failed = false;
bool pending = false;
// KAIDAN_DEV_NATIVE picked the renderer, not the player: a failure then
// leaves the stored choice alone.
bool developer = false;
Microsoft::WRL::ComPtr<IDXGIOutput> refreshOutput;
SDL_GLContext refreshContext = nullptr;
Uint64 refreshStart = 0;
unsigned refreshCount = 0;
int refreshHz = 0;
// The DXGI output last found for a monitor. ConfigureRefreshWait runs every
// time the frame target changes - in the menu that is each time interaction
// starts or stops - and enumerating every adapter and output on the render
// thread each time was a hitch risk at exactly that moment. Outputs only move
// when the display layout changes, so one lookup per monitor is enough; a
// stale entry fails its WaitForVBlank and is simply looked up again.
Microsoft::WRL::ComPtr<IDXGIOutput> cachedOutput;
Microsoft::WRL::ComPtr<IDXGIFactory1> cachedFactory;   // IsCurrent() says the layout is unchanged
HMONITOR cachedMonitor = nullptr;
// When the last present began: the frame's own work ends here, before any
// wait the driver adds inside Present (see WaitForRefresh).
Uint64 swapStart = 0;
bool presentFailed = false;
// DirectX 11 and Vulkan are drawn natively (src/native, NATIVE_RENDERER.md):
// no OpenGL context exists at all. Every OpenGL entry point is then pointed at
// a stub that does nothing, so OpenGL-only code fails its own setup instead of
// calling into opengl32 with no context.
bool native = false;
bool nativeVulkan = false;   // native, drawn by Vulkan rather than Direct3D 11
template<class F> struct Stub;
template<class R, class... A> struct Stub<R (APIENTRY*)(A...)> {
    static R APIENTRY call(A...) { return R(); }
};
void APIENTRY noTextures(GLsizei n, GLuint* ids) { for (GLsizei i = 0; i < n; ++i) ids[i] = 0; }
void APIENTRY noIntegers(GLenum, GLint* out) { if (out) *out = 0; }
void stubOpenGL() {
#define KAIDAN_GL(name) name = &Stub<decltype(&::name)>::call;
#include "graphics_calls.inc"
#undef KAIDAN_GL
    glGenTextures = noTextures;
    glGetIntegerv = noIntegers;
}
void restoreOpenGL() {
#define KAIDAN_GL(name) name = &::name;
#include "graphics_calls.inc"
#undef KAIDAN_GL
}

// One per window on the native renderers (the main window owns the device;
// the editor and crop windows each get a swap chain on it).
struct Context {
    SDL_Window* window;
    int interval = 1;
};
Context* current = nullptr;
Context* mainContext = nullptr;
}

int ChoiceCount() { return gpu::VulkanBuilt() ? 4 : 3; }
int Preference() {
    auto key = prefs::GetStr("graphics_api", "auto");
    for (int i = Auto; i <= Vulkan; ++i) if (key == keys[i]) return i;
    return Auto;
}
void Select(int i) {
    if (i < Auto || i > Vulkan) return;
    prefs::SetStr("graphics_api",keys[i]);
    failed = false;
}
const char* Status() {
    if (failed) return "OpenGL fallback";
    int next = Preference();
    if (next != Auto && next != active) return "Restart to apply";
    if (next == Auto) return automatic || active == Desktop ? labels[active] : "Restart for Auto";
    return "Active";
}
bool TopDownSurface() { return native && current; }
bool UsingD3D11() { return native && !nativeVulkan; }
bool Native() { return native; }
bool NativeVulkan() { return native && nativeVulkan; }
bool NativeD3D11() { return native && !nativeVulkan; }
void Begin(bool retryWithD3D) {
    automatic = Preference() == Auto;
    developer = false;
    Api want = retryWithD3D ? D3D11 : static_cast<Api>(Preference());
    if (!retryWithD3D) {
        const char* dev = SDL_getenv("KAIDAN_DEV_NATIVE");
        if (dev && !std::strcmp(dev, "d3d11")) { want = D3D11; developer = true; }
        else if (dev && !std::strcmp(dev, "vulkan")) { want = Vulkan; developer = true; }
    }
    if (want == Auto) want = Desktop;
    if (want == Vulkan && !gpu::VulkanBuilt()) want = Desktop;
    active = want;
    native = want == D3D11 || want == Vulkan;
    nativeVulkan = want == Vulkan;
    if (!native) { restoreOpenGL(); return; }
    stubOpenGL();
    if (developer) return;
    // Recover from driver crashes before the first successful presentation.
    if (prefs::GetBool("graphics_starting",false)) { Fallback(); return; }
    pending = true;
    prefs::SetBool("graphics_starting",true);
    prefs::Flush();
}
void ConfirmStartup() {
    if (!pending) return;
    pending = false;
    prefs::SetBool("graphics_starting",false);
    // Written now, once per launch. Left to the next deferred save, a crash
    // later in the session - for any reason at all - left the marker set on
    // disk, and the next launch read that as this renderer failing to start
    // and silently switched the player to OpenGL.
    prefs::Flush();
}
void Fallback() {
    SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "%s unavailable, using OpenGL", labels[active]);
    native = false;
    nativeVulkan = false;
    restoreOpenGL();
    active = Desktop;
    failed = true;
    pending = false;
    if (developer) return;
    prefs::SetStr("graphics_api","opengl");
    prefs::SetBool("graphics_starting",false);
    prefs::Flush();
}

SDL_GLContext CreateContext(SDL_Window* w) {
    if (!native) return SDL_GL_CreateContext(w);
    if (!mainContext) {
        if (!gpu::Init(w)) return nullptr;
        current = mainContext = new Context{w};
    } else {
        if (!gpu::OpenWindow(w)) return nullptr;
        current = new Context{w};
    }
    return current;
}
int MakeCurrent(SDL_Window* w, SDL_GLContext ctx) {
    if (!native) return SDL_GL_MakeCurrent(w,ctx);
    auto c = static_cast<Context*>(ctx);
    if (!c || c->window != w) return -1;
    current = c;
    return 0;
}
void DeleteContext(SDL_GLContext ctx) {
    if (ctx == refreshContext) {
        refreshOutput.Reset();
        refreshContext = nullptr;
    }
    if (!native) { SDL_GL_DeleteContext(ctx); return; }
    auto c = static_cast<Context*>(ctx);
    if (!c) return;
    if (c != mainContext) {
        gpu::CloseWindow(c->window);
        if (current == c) current = nullptr;
        delete c;
        return;
    }
    gpu::Shutdown();
    if (current == c) current = nullptr;
    mainContext = nullptr;
    delete c;
}
SDL_Window* GetCurrentWindow() {
    return native ? (current ? current->window : nullptr) : SDL_GL_GetCurrentWindow();
}
SDL_GLContext GetCurrentContext() { return native ? current : SDL_GL_GetCurrentContext(); }
static int devW = 0, devH = 0;
void SetDevPicture(int w, int h) { devW = w; devH = h; }
bool DevPicture(int* w, int* h) {
    if (devW <= 0) return false;
    *w = devW; *h = devH;
    return true;
}
void GetDrawableSize(SDL_Window* w, int* x, int* y) {
    if (DevPicture(x, y)) return;
    if (native) SDL_GetWindowSizeInPixels(w,x,y);
    else SDL_GL_GetDrawableSize(w,x,y);
}
void SwapWindow(SDL_Window* w) {
    swapStart = SDL_GetPerformanceCounter();
    if (!native) { SDL_GL_SwapWindow(w); return; }
    if (current && current != mainContext) {
        // An editor window: a failed present only loses that window's frame.
        if (w == current->window) gpu::PresentWindow(w, current->interval);
        return;
    }
    if (current && w == current->window && gpu::Present(current->interval)) return;
    // The device was lost or the swap chain broke. Never destroy the device
    // underneath live ImGui textures: quit, and start on OpenGL next time.
    // Once: the loop keeps presenting until the quit is processed.
    if (presentFailed) return;
    presentFailed = true;
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "%s presentation failed", labels[active]);
    if (!developer) {
        prefs::SetStr("graphics_api","opengl");
        prefs::Flush();
    }
    SDL_Event quit{};
    quit.type = SDL_QUIT;
    SDL_PushEvent(&quit);
}
int SetSwapInterval(int n) {
    if (!native) return SDL_GL_SetSwapInterval(n);
    if (!current || n < 0 || n > 1) return -1;
    current->interval = n;
    return 0;
}
int GetSwapInterval() { return native ? (current ? current->interval : 0) : SDL_GL_GetSwapInterval(); }
// Pace the main window from the output it actually occupies. Never change
// the user's stored preference. A zero rate selects native pacing.
bool ConfigureRefreshWait(int hz) {
    refreshOutput.Reset();
    refreshContext = nullptr;
    if (hz <= 0 || GetSwapInterval() != 1) return false;
    if (native && (!current || current != mainContext)) return false;
    SDL_Window* window = GetCurrentWindow();
    if (!window || (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) return false;
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_WINDOWS) return false;
    {
        // Keep the driver's own synchronization on desktops without composition.
        static HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        using CompositionEnabled = HRESULT (WINAPI*)(BOOL*);
        auto enabled = dwm ? reinterpret_cast<CompositionEnabled>(
            ::GetProcAddress(dwm, "DwmIsCompositionEnabled")) : nullptr;
        BOOL on = FALSE;
        if (!enabled || FAILED(enabled(&on)) || !on) return false;
    }
    HMONITOR monitor = MonitorFromWindow(info.info.win.window, MONITOR_DEFAULTTONULL);
    // Reuse only while the display layout is the one the output was found in:
    // after a change Windows can hand out the same HMONITOR for another screen.
    if (monitor && cachedOutput && cachedMonitor == monitor && cachedFactory &&
        cachedFactory->IsCurrent()) {
        if (!NativeVulkan() && SetSwapInterval(0) != 0) return false;
        refreshOutput = cachedOutput;
        refreshContext = GetCurrentContext();
        refreshHz = hz;
        refreshStart = refreshCount = 0;
        return true;
    }
    static HMODULE dxgi = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!monitor || !dxgi) return false;
    auto makeFactory = reinterpret_cast<decltype(&CreateDXGIFactory1)>(
        ::GetProcAddress(dxgi, "CreateDXGIFactory1"));
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (!makeFactory || FAILED(makeFactory(IID_PPV_ARGS(&factory)))) return false;
    for (UINT a = 0; ; ++a) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(a, &adapter))) break;
        for (UINT i = 0; ; ++i) {
            Microsoft::WRL::ComPtr<IDXGIOutput> output;
            if (FAILED(adapter->EnumOutputs(i, &output))) break;
            DXGI_OUTPUT_DESC desc{};
            if (FAILED(output->GetDesc(&desc)) || !desc.AttachedToDesktop ||
                desc.Monitor != monitor) continue;
            // Vulkan keeps FIFO presentation. A D3D11 flip-model swap chain
            // and windowed WGL can block a second time if the driver also
            // waits for sync.
            if (!NativeVulkan() && SetSwapInterval(0) != 0) return false;
            refreshOutput = output;
            cachedOutput = output;
            cachedFactory = factory;
            cachedMonitor = monitor;
            refreshContext = GetCurrentContext();
            refreshHz = hz;
            refreshStart = refreshCount = 0;
            engine::DebugLog("[graphics] VSync via DXGI output, swap interval %d\n", GetSwapInterval());
            return true;
        }
    }
    return false;
}

bool WaitForRefresh() {
    if (!refreshOutput) return false;
    const Uint64 entered = SDL_GetPerformanceCounter();
    if (SUCCEEDED(refreshOutput->WaitForVBlank())) {
        // Some drivers return immediately or impose another full refresh
        // inside Present. Reject sustained mismatches, ignoring single hitches.
        const Uint64 now = SDL_GetPerformanceCounter();
        const double freq = (double)SDL_GetPerformanceFrequency();
        const double periods = double(now - refreshStart) * refreshHz / freq;
        // How much of that interval was our own frame's WORK: up to the start
        // of the present, not past it. A driver that blocks inside Present for
        // a second refresh (the mismatch this check exists to catch) must not
        // have that wait counted as our own slowness. A frame that ran past most of a refresh
        // lands on the vblank after next as a matter of course; that is a slow
        // frame, not a driver adding a refresh. Counting those turned the
        // display clock off for good after any 24-frame slow stretch (a duel
        // loading). They neither count nor clear the run.
        const Uint64 workEnd = (swapStart > refreshStart && swapStart <= entered) ? swapStart : entered;
        const double ownPeriods = double(workEnd - refreshStart) * refreshHz / freq;
        const bool ourSlowFrame = refreshStart != 0 && periods > 1.65 && ownPeriods > 0.6;
        refreshStart = now;
        if (ourSlowFrame) {
            // neither a match nor a mismatch
        } else if (periods >= 0.70 && periods <= 1.65) refreshCount = 0;
        else if (++refreshCount >= 24) {
            engine::DebugLog("[graphics] DXGI cadence mismatch %.2f periods/frame\n", periods);
        }
        if (refreshCount < 24) return true;
    }
    refreshOutput.Reset();
    cachedOutput.Reset();          // a failed or mismatched output is looked up afresh
    cachedFactory.Reset();
    cachedMonitor = nullptr;
    refreshContext = nullptr;
    engine::DebugLog("[graphics] DXGI wait unavailable, native VSync restore %s\n",
                     SetSwapInterval(1) == 0 ? "succeeded" : "failed");
    return false;
}

void* GetProcAddress(const char* name) {
    return native ? nullptr : SDL_GL_GetProcAddress(name);
}
void ShaderSource(SourceFn fn, GLuint id, const char* src) { fn(id,1,&src,nullptr); }
} // namespace kaidan::gfx
