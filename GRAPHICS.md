# Kaidan graphics on Windows x64

Choose **Settings → Graphics → Graphics API**. The four options have separate buttons so they cannot cover the rows below. Choosing a different option opens a restart prompt. Yes saves the choice and launches a fresh instance after shutdown. No saves it for the next launch. Restarting during a duel leaves it. The first line tagged `[graphics]` in engine_log.txt identifies the actual renderer and driver.

| Choice | Behavior |
| --- | --- |
| Automatic | Tries OpenGL 3.3 first. If window or context creation fails, tries DirectX 11. |
| OpenGL | Uses the existing SDL desktop OpenGL path. |
| DirectX 11 | Draws with Direct3D 11 directly (src/native, see NATIVE_RENDERER.md). |
| Vulkan | Draws with Vulkan directly, through the driver's vulkan-1.dll. Offered only when the build found the Vulkan headers and volk. |

Automatic prioritizes the existing startup path. It does not run a benchmark. A DirectX 11 or Vulkan renderer that cannot start falls back to OpenGL and resets the saved preference. A startup marker lets the next run recover from an interrupted first presentation. If presentation fails during play (a lost device, for example after a driver reset), the client requests a normal exit with OpenGL selected for the next run. There is no mid-duel device migration.

No translation layer is involved: ANGLE was removed. DirectX 11 and Vulkan draw every part of the game themselves, including the live background, summon effects, video and the editor windows.

For manual recovery with the client closed, set `graphics_api=opengl` and `graphics_starting=0` in configs/settings.conf. Other API keys are `auto`, `d3d11` and `vulkan`.

## Build and package

Run from the project root in PowerShell with the existing MSVC and vcpkg setup.

```powershell
C:/vcpkg/vcpkg.exe install --triplet x64-windows vulkan-headers volk
cmake -S . -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release --parallel
```

DirectX 11 needs only the Windows SDK. Vulkan needs the Vulkan headers and volk at build time: vcpkg's `vulkan-headers` and `volk`, the Vulkan SDK, or the extracted Vulkan-Headers and volk sources (tag `vulkan-sdk-1.4.350.0`) as `deps/vulkan-headers` and `deps/volk`. Without them the build still succeeds and Settings offers no Vulkan; pass `-DKAIDAN_REQUIRE_VULKAN=ON` (as CI does) to make that an error instead. volk is used header-only and loads the driver's vulkan-1.dll at run time, so nothing extra is linked or shipped. The Vulkan shaders are checked in as SPIR-V (`src/native/shaders/*_spv.inc`); a shader compiler is needed only after editing a shader (see NATIVE_RENDERER.md).

For isolated builds, pass `-DKAIDAN_BIN=<absolute-output-directory>` with a separate build directory. The project shortcut is only generated for the normal bin output.

## Verification

```powershell
./installer/test_graphics.ps1
./installer/test_graphics.ps1 -Duel
```

The first command checks startup, the Graphics panel and interrupted startup recovery. The second requires a playable deck selected in decks/.lastdeck. It exercises a hand test and live fusion effect. Both require a GPU supporting all three paths and write captures and logs under build/graphics-tests. `-Resize '1:1600x900;2:min;3:fs;4:fs'` changes the window during the run (seconds:size; `fs` toggles borderless fullscreen; `min` minimizes for 0.7 s) to check that each renderer follows resizes, minimizing and fullscreen. The harness checks actual renderer strings, exit codes, startup markers, frame capture and reported GL errors. Compare captures visually. Use `-Client <path>` for a separate test executable.

Before distributing, test Intel and AMD hardware, legacy GPUs, VSync and uncapped frame pacing, video backgrounds, window resize, detached card editor and crop windows, and long multiplayer sessions. Measure cold and warm startup separately. Compare frame-time percentiles under the same deck, display refresh, frame cap and effect sequence.

## Maintenance

Keep GL imports in include/graphics_calls.inc or resolve extensions through gfx::GetProcAddress. On DirectX 11 and Vulkan every one of those entry points is a stub, so OpenGL-only code must check `gfx::Native()` and take the native path (src/native) instead. A visual change to an effect needs the same change in its OpenGL shader, its HLSL (in the matching `*_d3d11.cpp`) and its GLSL for Vulkan (`src/native/shaders`, then `installer/compile_vk_shaders.py`). The vendored ImGui backends carry small Kaidan edits (OpenGL stream reuse, the additive blend callback for DirectX 11 and Vulkan); preserve them when updating ImGui.

## Frame pacing

Settings → Graphics → Display controls the frame limiter. The default Balanced mode adapts its short final busy wait to measured wake-up accuracy. Efficient limits busy waiting to save CPU time, and Precise reserves more CPU time near a deadline. None of these modes changes texture resolution, particle counts, animation speed, VSync or your chosen frame limits. When VSync alone supplies the requested rate or the limiter is off, there is no timed wait to tune. The 72 FPS option is available for half-rate operation on 144 Hz displays.

The Windows limiter uses a high-resolution waitable timer when supported, on every renderer. It falls back to SDL delays if creation or waiting fails. The menu's lower idle cap still applies only after input stops. Minimized windows retain the existing low activity path. The live menu and duel background animates continuously, so it still needs fresh frames even when the mouse is stationary.

## Performance regression checks

Run these in PowerShell from the project root with no other game instances running. Allow the automated game windows to finish before using the PC for other GPU-intensive tasks.

```powershell
./installer/benchmark_graphics.ps1
./installer/benchmark_graphics.ps1 -Scenes video,fx -Seconds 20
./installer/benchmark_graphics.ps1 -Scenes menu -Apis opengl -Pacing Efficient
```

The default run covers the menu, test duel and deck editor on all three renderers. Use -Client to compare a separate executable, -Pacing to select Efficient, Balanced or Precise, and -Seconds for 10–120 seconds per scene. The isolated profile requests 2560 × 1440 windowed, 120 FPS and VSync. Use -FrameCap 144 to measure a full 144 Hz refresh cycle. Check the log for actual drawable size. A selected playable deck is required for duel and fx. The video case requires main_menu_720p30.webm and uses a temporary filename to exercise the video decoder.

Results go to build/benchmarks under a fresh run ID. The script checks renderer selection, captured frames and logged graphics errors. Review summary.csv alongside frame-times.csv, gpu.csv, frame.bmp and engine_log.txt. Frame intervals measure completion of successive swap calls. They include queueing and driver waits. Physical display scanout is not measured. The summary drops the first five seconds and final 300 ms. OnePercentLowFPS is the reciprocal of the mean duration of the slowest 1% of frames. CPU work excludes limiter wait and presentation. SpinMs counts busy waiting. GPU percentages sample the Windows process 3D engine counters when available. Memory peaks are sampled process memory, not VRAM. Window/context creation and the first frame after initialization are separate timings.

For comparisons, repeat with the order reversed. Dynamic GPU clock speeds, other windows, OS scheduling and randomized hands can alter single-run results. Compare sustained intervals and visuals before accepting a change.


## Startup timings

`WindowContextMs` and `FirstFrameAfterInitMs` in summary.csv time window and device creation and the first frame after initialization. SwapOver16ms counts presentation calls exceeding 16.67 ms within the measurement window. Compare it with Over16ms to see how often presentation alone exceeded that threshold.

## Background and UI verification

Run the two commands below to capture the live backdrop at the same animation phase, with menu particles and controls hidden. Compare the SHA-256 values for each API on the same machine. The scene uses a 1280 × 720 window and a phase of 0.375. Regular gameplay always advances the animation unless a developer override is present.

```powershell
./installer/test_graphics.ps1 -Background
./installer/test_graphics.ps1 -Background -Client bin/kaidan-client.exe
./installer/benchmark_graphics.ps1 -Client bin/kaidan-client.exe -Apis vulkan -Scenes duel -Seconds 20 -NvidiaTelemetry
```

The optional -NvidiaTelemetry switch requires nvidia-smi. It samples GPU and memory clocks, power and performance state once per second into board.csv. These readings cover the entire graphics board. Compare them with gpu.csv for process activity and frame-times.csv for presentation delays. Only compare utilization at similar clock speeds, frame rates and resolutions.

The UI renderer combines multi-list frames into one vertex upload and one index upload. It keeps each command's original list, clipping and texture order. Single lists and frames above 131,072 vertices or 393,216 indices use individual uploads to bound staging memory. Both paths upload in whole 16 KiB steps (never past the source allocation), so a stream that grows or shrinks by a few vertices keeps its buffer size. Re-specifying the buffer at a new size every frame made the former ANGLE Direct3D 11 path reallocate storage (15-22 hitch frames per 20 s in the main menu). The stepping is kept; it costs OpenGL nothing. On updates to Dear ImGui, preserve the list offsets and vertex base reset handling in imgui_impl_opengl3.cpp and repeat the deck, settings, duel and fusion tests.

## Presentation and scene checks

DirectX 11 presents through a flip-model swap chain (two buffers, maximum frame latency one) and draws straight into its back buffer. Vulkan uses a FIFO swapchain. The editor and crop windows each get their own swap chain on the same device.

The animated background uses three instances of the same crack mesh, plus one shared quad instanced for all 260 embers. Both effects retain their original precision and motion. Compare the fixed-phase background hashes and run the editor and duel tests after any shader or UI renderer changes.

```powershell
./installer/test_graphics.ps1 -Client bin/kaidan-client.exe -Editor
./installer/test_graphics.ps1 -Client bin/kaidan-client.exe -Duel
./installer/benchmark_graphics.ps1 -Client bin/kaidan-client.exe -Scenes duel -FrameCap 144 -NvidiaTelemetry
```

The editor smoke test opens the embedded editor. It does not drive separate editor or crop windows.

## High refresh rate checks

With V-Sync enabled and the frame cap equal to the display rate at 120 Hz or above, the main Windows window can wait for the selected monitor's vertical blank before rendering. See [IDXGIOutput::WaitForVBlank](https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgioutput-waitforvblank). The engine log identifies this path as `mode=display-clock`. It replaces the extra pre-render sleep. DirectX 11 and windowed OpenGL with desktop composition use swap interval zero to avoid a second wait. Vulkan keeps interval one. F11 mode retains native synchronization. A failed display wait or 24 consecutive intervals outside the accepted range trigger a return to native synchronization.

Run the full sequence with the same monitor, resolution and pacing settings for each API.

```powershell
$preview = "bin/kaidan-client.exe"
./installer/benchmark_graphics.ps1 -Client $preview -Scenes fx -Effect all -FrameCap 144
```

The sequence takes at least 24 seconds per API. Each scene directory contains `effects.csv` with separate measurements for Fusion, Ritual, Xyz, Synchro and Link. A long frame exceeds 1.5 target periods (10.42 ms at 144 FPS). In `frame-times.csv`, `cutin` is zero outside live playback. IDs 1 through 5 represent Ritual, Fusion, Xyz, Synchro and Link respectively.

Compare `gap_ms` across runs. It includes the refresh wait and the swap. Moving a wait from one to the other can reduce `swap_ms` without improving frame cadence. These figures measure application submissions and cannot verify physical scanout or tearing. The UI counters exclude custom shader callbacks. Use `-NoVsync` for an isolated comparison with the same frame cap. It leaves the player's settings untouched.

### GPU workload and visual checks

The summary's `LongFrames` includes the intervals between effects. If any frame exceeds 1.5 target periods within the measurement window, `long-frames.csv` contains its full timing row. Check the refresh wait, swap and CPU columns together to locate the delay.

`gpu_ms` records elapsed GPU time for the frame before presentation: timer queries on OpenGL, timestamp queries on DirectX 11 and Vulkan. The client collects results asynchronously and leaves unavailable samples blank; a sample that straddled a clock change is dropped. Timings run at whatever clock the driver chose, which on NVIDIA is often the idle clock for DirectX 11, so compare each API only with itself and compare board power (below) for efficiency. Check `GpuTimerSamples` alongside `GpuTimerAvgMs` and `GpuTimerP99Ms`. GPU time can change with clock speed. Use `-NvidiaTelemetry` on supported machines to compare clock and memory states in `board.csv` with the one-second process utilization samples in `gpu.csv`.

`SkippedClearPct` counts frames where the first opaque live background pass covers the drawable and replaces the color clear. A zero is expected when that pass is absent. To check pixels after background changes, run the same command before and after building and compare each API's `frame.bmp` against its own baseline.

```powershell
./installer/test_graphics.ps1 -Client $preview -Background -Size 1920x1080 -BackgroundPhase 0.82
```

`ui_reused_bytes` is the combined size of unchanged vertex and index streams that stayed resident for this frame. The backend compares each stream separately with the last complete batch in the same context. A one-list render, an oversized frame or buffer recreation invalidates reuse. Draw commands, scissors, blend order and texture updates still run each frame.

## Native renderer validation on Windows

The optional `KAIDAN_NATIVE_REPLAY` build replays captured OpenGL frames through Direct3D 11 and Vulkan. It requires the Windows SDK, Vulkan headers and the source distribution of volk. The tested versions of Vulkan-Headers and volk both use the tag `vulkan-sdk-1.4.350.0`. Either put their extracted source folders at `deps/vulkan-headers` and `deps/volk` or set `KAIDAN_VK_HEADERS` to the Vulkan include directory and `KAIDAN_VOLK` to the directory containing volk.c and volk.h. Use a separate build and output directory.

```powershell
cmake -S . -B build/native-test -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DKAIDAN_NATIVE_REPLAY=ON "-DKAIDAN_BIN=$pwd/build/native-preview"
cmake --build build/native-test --config Release --target kaidan-client --parallel 4
foreach ($size in '1280x720','1920x1080','2560x1440') {
    foreach ($api in 'd3d11','vulkan') {
        ./installer/test_graphics.ps1 -Client build/native-preview/kaidan-client.exe -NativeReplay $api -Size $size
    }
}
```

Add `-Duel` to capture the test duel's board and HUD with a plain background. The test also checks additive blending and the return to normal blending using a small overlay in the capture build.

The test draws the captured geometry and textures eight times in a hidden native window and compares the last framebuffer with the OpenGL RGB pixels. It allows up to 0.1% differing pixels, at most one pixel in 100,000 with a two-level difference, and a maximum difference of two levels per channel. Use the regular preview for timing because replay reads textures back synchronously.

The replay build is a separate test harness. The live renderers are what Settings → DirectX 11 and Vulkan select (`-Apis d3d11,vulkan` in both scripts; `native` and `nativevk` force the same through `KAIDAN_DEV_NATIVE`). See NATIVE_RENDERER.md for the design, the checks and the measurements.

## Board power by renderer

Measured on an RTX 3070 Ti at 2560 x 1440, 144 Hz, 144 FPS cap, VSync on, with `-NvidiaTelemetry` (board.csv, average after the first five samples). The idle desktop draws about 22 W at 210 MHz. The DirectX 11 and Vulkan columns were measured through ANGLE. The native renderers that replaced it measure 23.6-23.8 W (DirectX 11) and 26.5 W (Vulkan) in the duel and with summons playing (median of board.csv, NATIVE_RENDERER.md).

| Scene | DirectX 11 | Vulkan | OpenGL |
|---|---:|---:|---:|
| Duel | 23.7-26.8 W in four runs, 35.5 W in one where the memory clock had stepped up to 2.4 GHz (otherwise graphics about 240-400 MHz, memory 405-650 MHz) | 29.8-35.6 W | 41.7-43.8 W (graphics about 900-1000 MHz, memory 3.9-4.3 GHz) |
| Menu | 23.4 W | 28.6 W | 38.9 W |
| All five summons | 25.1 W | - | 44.0 W |

The OpenGL figure does not depend on anything the game draws: it was the same with GPU timer queries off, with native swap-interval VSync instead of the display clock, with VSync off and the limiter pacing, and in F11 fullscreen. The NVIDIA OpenGL driver holds the memory clock high for this window. The Windows `% utilization` counter in gpu.csv is relative to the current clock, which is why OpenGL looks cheapest there while drawing the most power. Compare board.csv, not gpu.csv, when the question is power.

Automatic still tries OpenGL first. On NVIDIA hardware Direct3D 11 renders the same frames for about 2 W over idle instead of about 20 W. Changing Automatic's order is a product decision that needs testing on AMD and Intel first.
