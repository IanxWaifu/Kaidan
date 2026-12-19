# Native DirectX 11 and Vulkan (replacing ANGLE)

**Current state:** done. Settings → DirectX 11 and Vulkan select these
renderers, and ANGLE is no longer built, staged or shipped (Stage 4 below).

Goal: draw with Direct3D 11 and Vulkan directly instead of translating OpenGL ES
through ANGLE, keeping every frame visually identical, to remove ANGLE's
per-call CPU cost and its memory.

## What to expect (measured, RTX 3070 Ti, 2560x1440, 144 FPS cap)

| Duel | ANGLE D3D11 | ANGLE Vulkan | native OpenGL |
|---|---:|---:|---:|
| CPU per frame | 0.44 ms | 0.29 ms | 0.35 ms |
| Peak working set | ~195 MB | ~275 MB | ~215 MB |
| Board power (idle desktop 22 W) | ~24 W | ~27-36 W | ~42 W |

- D3D11 already runs the GPU at its idle clock, so native D3D11 mainly saves
  CPU (ANGLE's translation, ~0.1-0.15 ms a frame) and ANGLE's own memory.
- Native Vulkan should save the most memory (ANGLE's Vulkan pools are ~80 MB
  above D3D11) and keep Vulkan's low CPU cost.
- Stage 1 below measures native D3D11 on the UI before the effects are ported,
  so the gains are known early.

## What touches OpenGL today

| Module | GL calls | Needs natively |
|---|---:|---|
| ui/cutin_fx.cpp | 168 | 16-bit + float targets, texture arrays, instancing, 4 shaders, composite |
| video/video.cpp | 143 | YUV plane upload + conversion shader |
| ui/menu_bg.cpp | 127 | 3 shaders, instancing, index buffer, blend calibration readback |
| ui/textures.cpp | 122 | create / full and sliced uploads / mips / GPU downscale / delete |
| ui/card_editor.cpp | 43 | offscreen render-to-texture of text, readback for export |
| app.cpp, profile.cpp, aux/editor/crop windows | ~35 | clear, capture, swap, extra windows |
| screens/screen_duel_zonefx.cpp | 1 | additive blend inside the UI pass |

ImGui ships DX11 and Vulkan renderer backends (third_party/imgui/backends).
Textures reach the screens only as ImTextureID, so screens need no change.

## Stages

0. **Seams, on OpenGL first.** A texture layer inside textures.cpp with its own
   32-bit ids (caches store 32-bit ids; a D3D11 pointer does not fit), and a
   blend hook for UI callbacks. Must stay byte-identical on all three current
   renderers (deck, duel, effect captures).
1. **Native D3D11, UI slice.** Device + flip-model swap chain, ImGui DX11
   backend, the texture layer on D3D11, frame capture. GL-only modules are
   switched off in this mode (summon cut-ins off, background drawn
   plainly). Hidden behind `KAIDAN_DEV_NATIVE=d3d11`. Measure CPU, memory and
   power against ANGLE D3D11 on menu, deck and duel.
2. **Native D3D11, the rest.** menu_bg in HLSL, zone-FX blend, video YUV,
   card editor offscreen text, editor/crop windows, summons (cutin_fx).
   Each compared with OpenGL captures (the native-replay tolerances).
3. **Native Vulkan** on the same seams. Shaders compiled to SPIR-V.
4. Expose in Settings only when every module is native and verified. Done:
   ANGLE removed.

## Status

- Stage 0: done. textures.cpp creates, writes and deletes through one layer
  (`NewRgbaTexture`, `WriteRgbaRows`, `TexRef`, `TexDelete`); deck frames stay
  byte-identical on OpenGL, ANGLE D3D11 and ANGLE Vulkan.
- Stage 1: done (`src/native/d3d11_device.cpp`). Run with
  `KAIDAN_DEV_NATIVE=d3d11`; the benchmark and test scripts take `-Apis native`.
  The device is created with `PREVENT_INTERNAL_THREADING_OPTIMIZATIONS`: without
  it NVIDIA's driver thread made Present block ~0.5 ms and frame gaps jitter.
  Deck: 0.19 ms CPU a frame and 88 MB working set, against 0.23 ms / 132 MB on ANGLE D3D11.
- Stage 2, done so far:
  - menu_bg (`src/native/backdrop_d3d11.cpp`): matches ANGLE D3D11 to 1 pixel
    off by 1 level. Porting it found a bug on the OpenGL paths: ImGui's OpenGL
    backend binds its own sampler object (linear, clamped) to unit 0, which
    overrode the grain tile's repeat, so the grain showed only in the top-left
    corner. menu_bg now unbinds it for its draw; the ember sprite is one level
    on every renderer (its mip chain was never sampled).
  - cutin_fx (`src/native/cutin_d3d11.cpp`): the same recordings, played by
    HLSL ports of the four programs. Dev dumps of all five kinds at 0.8 / 2 /
    3.5 s match ANGLE D3D11 within 1 level (Synchro 0.8 s: 28 px up to 3).
  - zone FX additive blend.
  - video (`src/native/video_d3d11.cpp`): the decoder's Y, U and V planes are
    uploaded as three R8 textures and converted by an HLSL pass into the
    clip's texture, with the same coefficients the OpenGL shader latches.
    Odd-sized clips fall back to swscale RGBA. Menu with a 1280x720 30 fps
    clip: 0.8% CPU and 99 MB working set, against 6.2% and 157 MB on ANGLE
    D3D11; the frame differs from ANGLE's in 93 px (the clip advances).
  - the card editor and Artwork pop-out windows: a swap chain each on the
    same device, drawn by a second ImGui DX11 backend (their contexts share
    the main font atlas). The device's frame latency is raised by one per open
    window; with 1 the editor's present waited out the main window's (3.3 ms
    a frame at 144 Hz). The editor window matches ANGLE D3D11 apart from the
    random passcode and the text cursor.
  - the card editor's PNG export (`gpu::RenderOffscreen`). Porting it found a
    bug on every renderer: the export draws mid-frame at a larger text size,
    and when the font atlas grew for it, the new atlas texture was missing
    from ImGui's texture list (rebuilt only at the end of a frame), so every
    glyph drew from texture 0: black boxes on OpenGL and ANGLE. The export
    now hands the renderer the atlas's own texture list. Exports from all
    four renderers match apart from the random passcode.
  - avatar textures (profile.cpp) go through `gpu::TexCreate`.
  - GPU timer queries: timestamp pairs inside a disjoint query, the same
    4-slot ring as GL_TIME_ELAPSED, never waiting on a result. Deck: 1.63 ms
    on native against 1.54 ms on ANGLE D3D11 (both at the driver's chosen clock).
- Stage 2 measurement (all modules native; benchmark_graphics, 12 s a scene,
  144 FPS cap, VSync, RTX 3070 Ti at 2560x1440; every run PASS):

  | Scene | CPU ms/frame native / ANGLE D3D11 | Working set MB | 1% low FPS | GPU timer ms |
  |---|---|---|---|---|
  | deck  | 0.224 / 0.277 | 91 / 136  | 134.6 / 137.1 | 1.66 / 1.55 |
  | menu  | 0.117 / 0.148 | 92 / 141  | 139.8 / 140.1 | 1.86 / 1.68 |
  | duel  | 0.259 / 0.476 | 104 / 191 | 138.5 / 131.9 | 2.22 / 1.76 |
  | fx    | 0.559 / 0.811 | 104 / 192 | 137.1 / 115.3 | 2.16 / 1.61 |
  | video | 0.169 / 0.196 | 101 / 162 | 135.0 / 134.9 | 1.46 / 1.80 |

  GPU timer figures are at whatever clock the driver chose (OpenGL's 0.3 ms
  is the NVIDIA OpenGL driver holding its clocks high, see GRAPHICS.md), so
  the native duel/fx GPU time being higher than ANGLE's was checked with
  `-NvidiaTelemetry` (15 s runs): both sat at idle clocks (P8/P5, memory at
  405 MHz), native at P5 (405 MHz graphics) more often than ANGLE (240 MHz
  median), with median board power 24.5 W against 23.8 W (duel) and 25.4 W
  against 24.0 W (fx), and GPU time 2.05 against 1.82 ms. So native does
  somewhat more GPU work per frame in these scenes. Not yet traced; likely
  places to look are the cut-in R16 targets and composite, the backdrop pass,
  and the swap chain (ANGLE presents through DirectComposition; native uses a
  plain flip-model swap chain).
- Dev switches added for these checks: `KAIDAN_DEV_OPEN_EDITOR` opens the card
  editor's window once the game is up; `KAIDAN_DEV_AUX_SHOT=<bmp>` saves its
  60th frame; `KAIDAN_DEV_EXPORT=<png>` exports the open card 90 frames in.
- Not yet native: the `ui_*` draw counters in benchmark summaries (they come
  from the OpenGL backend) read 0. The metallic name-texture builder in
  card_editor.cpp is still OpenGL-only, but it is never called.

### Stage 3: native Vulkan

Run with `KAIDAN_DEV_NATIVE=vulkan`; the scripts take `-Apis nativevk`
(the log line is `[graphics] Native Vulkan on <GPU>`). Everything native on
Direct3D 11 is native on Vulkan too: the UI, textures, pop-out windows, card
export, GPU timers, the live backdrop, the summon cut-ins and video.

- **Dispatch.** `src/native/gpu.cpp` forwards every `gpu::` call (the list is
  `gpu_api.inc`) to `dx::` (d3d11_device.cpp) or `vk::` (vulkan_device.cpp).
  `gpu::Direct3D()` / `gpu::Vulkan()` say which. The effect modules keep one
  API each and dispatch in their callers (menu_bg, cutin_fx, video).
- **Build.** Uses the Vulkan-Headers and volk already used by the replay build
  (found under `build/` or via `KAIDAN_VK_HEADERS` / `KAIDAN_VOLK`); without
  them the Vulkan side compiles to stubs and only D3D11 is native. volk loads
  vulkan-1.dll at run time, so nothing new ships.
- **Shaders.** GLSL 450 in `src/native/shaders/*.glsl`, one stage per `#ifdef`
  section, line-for-line ports of the HLSL. `installer/compile_vk_shaders.py`
  compiles them with glslc and writes the SPIR-V as C arrays
  (`*_spv.inc`, checked in); the build needs no shader compiler. Run it after
  editing a shader (`--glslc <path>`, or `KAIDAN_GLSLC`, or `VULKAN_SDK`).
  The .inc files here were made with the Android NDK's glslc (shaderc 2018,
  SPIR-V 1.0). Vulkan's clip y points down and its gl_FragCoord is top-left,
  as on D3D, so positions are not negated and the dither flips y as on D3D.
- **Device** (`vulkan_device.cpp`). ImGui's Vulkan backend for the UI (the same
  one the replay build uses). The swapchain image for the next frame is
  acquired at the end of Present, where D3D waits too. Uploads are staged
  in 8 MB host chunks and recorded at the start of the frame; a chunk is reused
  once every submit that read it has finished (tracked by a token per
  recording, so a one-shot submit in between cannot release a chunk the frame
  still needs). Destruction is deferred to the frame being recorded
  (`vk::Defer`). Pop-out windows get their own surface and swapchain on the
  same device and a second ImGui backend, as on D3D11.
- **Effects inside the UI pass.** The backdrop's pipelines are made against the
  main render pass and drawn from its ImGui callback. A cut-in needs its own
  16-bit target mid-frame: its callback ends the main pass
  (`vk::SuspendPass`), plays the recording into the target, and resumes the
  main pass with a twin render pass that loads instead of clearing
  (`vk::ResumePass`), then composites. Their vertex streams and gradient rows
  come from the same staging chunks (`vk::Transient`). Outside a frame (the dev
  frame dump) playback is submitted on its own (`Standalone`).
- **Video.** `Convert` stages the three planes at once and queues the
  conversion pass (`vk::QueueWork`); it is recorded at the start of the next
  frame, in order with the texture uploads, ahead of anything that draws it.
- **Fixed while porting:** a deferred destroy no longer runs after the device
  is gone (the video player is torn down in static destruction, after
  Shutdown); this crashed the first native Vulkan video run on exit.
- **Checks** (720p unless noted):
  - Background: native Vulkan matches native D3D11 to 169 px off by 1 level,
    and ANGLE Vulkan as closely (both within 2 levels of OpenGL).
  - Cut-ins: dev dumps of all five kinds (16 frames) against native D3D11:
    9 identical; the rest differ in at most 0.13% of pixels by at most 8
    levels (Xyz 2.10 s, Ritual 1.2 s, Synchro 1.2 s). A duel shot taken
    mid-Fusion (`test_graphics -Duel -ShotAt 7.6`) shows the cut-in and the UI
    over it as on D3D11.
  - Video at 2446x1376: 82 of 3.4 million pixels differ from native D3D11.
  - Editor window and card export match D3D11 apart from the random passcode.
  - All of background, editor and duel pass on opengl, d3d11, vulkan, native
    and nativevk, and recovery passes.
- **Measuring CPU across paths:** ANGLE submits its GPU work inside the swap,
  so compare `CpuWorkMs + SwapMs`, not `CpuWorkMs` alone.
- **Measurement** (run `a4b1d767…`, all 25 PASS; 12 s a scene, 144 FPS cap,
  VSync, RTX 3070 Ti at 2446x1376). CPU+swap ms / peak working set MB /
  1% low FPS:

  | Scene | native Vulkan | ANGLE Vulkan | native D3D11 | ANGLE D3D11 | OpenGL |
  |---|---|---|---|---|---|
  | deck  | 0.335 / 185 / 135.5 | 0.489 / 229 / 134.9 | 0.310 / 90 / 138.8  | 0.284 / 136 / 139.1 | 0.279 / 164 / 135.8 |
  | menu  | 0.278 / 183 / 136.7 | 0.374 / 217 / 137.5 | 0.221 / 92 / 139.7  | 0.214 / 140 / 139.0 | 0.182 / 180 / 139.8 |
  | duel  | 0.393 / 204 / 136.3 | 0.503 / 275 / 136.8 | 0.316 / 104 / 139.1 | 0.423 / 190 / 138.2 | 0.333 / 225 / 139.5 |
  | fx    | 0.664 / 222 / 135.2 | 0.809 / 276 / 133.6 | 0.622 / 104 / 138.2 | 0.743 / 193 / 136.8 | 0.664 / 226 / 138.1 |
  | video | 0.281 / 191 / 135.1 | 0.388 / 230 / 133.9 | 0.237 / 99 / 135.1  | 0.217 / 170 / 135.8 | 0.221 / 188 / 134.1 |

  Native Vulkan beats ANGLE Vulkan on CPU in every scene (0.1-0.15 ms a
  frame) and uses 35-70 MB less memory; its GPU timer reads 0.8-1.4 ms
  against ANGLE Vulkan's 1.1-1.8 ms. Native D3D11 remains the lightest
  overall. Earlier shorter runs showed native Vulkan's 1% low down to ~126
  on the menu (frames alternating 6/8 ms around a steady 144 FPS); this run
  did not. Worth re-measuring before deciding anything on it.

### Stage 4: in Settings, ANGLE removed

- `src/graphics.cpp` no longer loads EGL. Settings → DirectX 11 starts the
  native Direct3D 11 renderer and Vulkan the native Vulkan one (offered only
  when the build has the Vulkan backend, `gpu::VulkanBuilt()`). Automatic is
  unchanged: OpenGL first, DirectX 11 if OpenGL cannot open a window.
- Kept from the ANGLE path: the `graphics_starting` marker (a launch that never
  presented falls back to OpenGL next time), the fallback to OpenGL when the
  device cannot be created, and on a failed present (device lost) a clean exit
  with OpenGL stored. `KAIDAN_DEV_NATIVE` still forces a renderer for tests and
  then leaves the stored choice alone.
- Removed: `src/angle_cache.hpp`, `installer/prepare_angle.ps1`, the CMake
  staging of `bin/angle`, its installer and update-manifest entries, the CI
  staging step, the ImGui OpenGL backend's EGL loader hook, the ES shader
  rewrite, the GL ES timer path and the DirectComposition / shader-cache
  columns and `-BufferedPresent` in the benchmark. ANGLE had never been
  committed or released, so no installed copy needs cleaning up.
- CI installs `vulkan-headers` and `volk` from vcpkg and configures with
  `-DKAIDAN_REQUIRE_VULKAN=ON`, so a release cannot silently lose Vulkan.
  (Not yet run in CI: needs a push.)
- Window changes: `test_graphics.ps1 -Resize` drives `KAIDAN_DEV_RESIZE`
  (resize, minimize, borderless fullscreen and back). Background and duel pass
  on OpenGL, DirectX 11 and Vulkan; after 1600x900 → minimized → fullscreen
  2560x1441 the background matches OpenGL within 2 levels on both.
- Still untested here: AMD and Intel GPUs, and a real device loss (driver
  reset).

#### Native D3D11 GPU time (traced)

Native D3D11's GPU timer reads ~0.2-0.3 ms a frame more than ANGLE D3D11, and
Windows' GPU utilization a few points higher, at the same idle clock (210 MHz).
Board power differs by only 0.2-0.3 W (duel 23.8 vs 23.6 W, summons 23.9 vs
23.7 W). Per-draw timestamps on a duel frame: the GPU is at idle clock and
bandwidth-bound; two full-screen layers are most of the frame (the board image
2766x1543 0.45 ms, a full-screen fill 0.26 ms), the rest are small. The live
background is not the cause (the gap is the same with a plain background).
Drawing into an offscreen texture and copying at present, as ANGLE does, made
it worse (+1 W, higher clocks) and was dropped. Left as is: about 1% of board
power.

#### Video background CPU (traced)

The "13% of a core" was the ANGLE path. Software VP9 decoding of the 1280x720
30 fps menu clip costs 0.5-0.7 ms of CPU a frame, about 2% of one core
(measured standalone against the bundled FFmpeg; two slice threads cost more
CPU than one, as the clip has a single tile column). The rest was ANGLE taking
the three planes through its pixel-buffer path. Whole process with the video
background: ANGLE D3D11 14.0% of a core, native D3D11 5.3% (plain menu 2.0%).
The bundled FFmpeg already includes D3D11VA (VP9 included); hardware decoding
measured 0.1-0.14 ms of CPU a frame, but only pays off if the decoded frame is
used on the GPU directly (downloading it back costs 1.1 ms), so it was not
added.
