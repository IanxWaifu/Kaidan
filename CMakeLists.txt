cmake_minimum_required(VERSION 3.20)
project(KaidanTCG VERSION 0.1.0 LANGUAGES CXX)

# ── C++20 required ────────────────────────────────────────────────────────────
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Silence MSVC's "use strcpy_s" deprecation warnings for standard C functions
add_compile_definitions(_CRT_SECURE_NO_WARNINGS)

# ── The executable is built DIRECTLY into the project root ────────────────────
# The project root is also the game's content root (assets/ Expansions/ configs/
# repositories/ all live here). The EXE and its ~25 runtime DLLs live in bin/ so
# the root stays readable — content folders and docs, not a wall of .dll.
#
# The game still RUNS with the root as its working directory: Windows searches the
# exe's own folder for DLLs (so bin/ is exactly where they belong), while
# EnsureContentRoot() in main.cpp hops the CWD up to the root if the exe is
# launched directly. The shortcut and VS both set the root explicitly too.
# Build intermediates still live in build/. Set per-config so VS doesn't append
# Release/ or Debug/.
set(KAIDAN_BIN "${CMAKE_SOURCE_DIR}/bin" CACHE PATH "Client output directory")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${KAIDAN_BIN})
foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_cfg} ${KAIDAN_BIN})
endforeach()

# ── Find SDL2 (installed via vcpkg or manually) ───────────────────────────────
find_package(SDL2 REQUIRED)

# ── Find SDL2_mixer for background music ──────────────────────────────────────
find_package(SDL2_mixer CONFIG REQUIRED)

# ── Find SQLite3 for reading .cdb card databases ──────────────────────────────
find_package(unofficial-sqlite3 CONFIG REQUIRED)

# ── Find SDL2_image for loading card-art PNG/JPG ──────────────────────────────
find_package(SDL2_image CONFIG REQUIRED)

# ── zlib, for the on-disk pixel cache and the updater (optional) ─────────────
# QUIET, not REQUIRED, and the code is #ifdef'd on it: zlib is already in the
# graph (SDL2_image -> libpng -> zlib) so this normally resolves, but a miss must
# degrade to storing the cache raw rather than failing to configure.
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
    message(STATUS "zlib found - pixel cache will be compressed")
else()
    message(STATUS "zlib NOT found - pixel cache will be stored raw")
endif()

# ── Find FFmpeg for WebM video backgrounds (optional) ─────────────────────────
# Provides VP8/VP9 decode + demux for looping menu/background videos. Installed
# via `vcpkg install ffmpeg`. If it isn't present the engine still builds; video
# backgrounds simply fall back to the static background (KAIDAN_HAVE_FFMPEG off).
option(KAIDAN_ENABLE_VIDEO "Enable WebM video backgrounds (requires FFmpeg)" ON)
set(KAIDAN_HAVE_FFMPEG OFF)
if(KAIDAN_ENABLE_VIDEO)
    find_package(FFMPEG QUIET)
    if(FFMPEG_FOUND)
        set(KAIDAN_HAVE_FFMPEG ON)
        message(STATUS "FFmpeg found — WebM video backgrounds ENABLED.")
    else()
        message(STATUS "FFmpeg NOT found — video backgrounds disabled "
                       "(run 'vcpkg install ffmpeg' to enable). Static fallback in use.")
    endif()
endif()

# ── EdoPro rules core (ygopro-core via OCGAPI) — optional ─────────────────────
# Clone https://github.com/edo9300/ygopro-core into third_party/ygopro-core.
# That repo has NO root CMakeLists (it uses premake5), so we compile its .cpp
# files directly into our own `ocgcore` static library and supply Lua via vcpkg.
# If the core isn't present, the project still builds and falls back to the
# static hand-test board.
set(YGOPRO_CORE_DIR ${CMAKE_SOURCE_DIR}/third_party/ygopro-core)
set(KAIDAN_HAVE_CORE OFF)
if(EXISTS ${YGOPRO_CORE_DIR}/ocgapi.h)
    message(STATUS "Kaidan: found ygopro-core at ${YGOPRO_CORE_DIR}")

    # ── Lua: MUST be compiled as C++ to match ygopro-core ────────────────────
    # ygopro-core compiles Lua as C++ (so every lua_* symbol is C++-mangled, e.g.
    # ?lua_close@@YA...). vcpkg's Lua is compiled as C (plain 'lua_close'), so the
    # names never match — that's the LNK2019 "unresolved external" with the
    # "Hint: lua_close is defined" message. The ONLY fix is to compile Lua's own
    # source as C++ ourselves. Drop the Lua 5.4.x source into third_party/lua/
    # (the src/ folder with lua .c/.h files). See ENGINE_SETUP.md.
    set(KAIDAN_LUA_OK OFF)
    set(LUA_SRC_DIR "${CMAKE_SOURCE_DIR}/third_party/lua")
    # Lua's source may be at third_party/lua/ or third_party/lua/src/.
    if(EXISTS ${LUA_SRC_DIR}/src/lua.h)
        set(LUA_SRC_DIR ${LUA_SRC_DIR}/src)
    endif()
    if(EXISTS ${LUA_SRC_DIR}/lua.h)
        message(STATUS "Kaidan: compiling Lua FROM SOURCE as C++ at ${LUA_SRC_DIR}")
        # All Lua core .c files EXCEPT the standalone interpreter/compiler mains.
        file(GLOB LUA_C_SOURCES ${LUA_SRC_DIR}/*.c)
        list(FILTER LUA_C_SOURCES EXCLUDE REGEX "/(lua|luac)\\.c$")
        add_library(kaidan_lua STATIC ${LUA_C_SOURCES})
        # THE KEY LINE: force the .c files to compile as C++ (matches the core).
        set_source_files_properties(${LUA_C_SOURCES} PROPERTIES LANGUAGE CXX)
        target_include_directories(kaidan_lua PUBLIC ${LUA_SRC_DIR})
        if(MSVC)
            # /W0 (not /w): both mean "no warnings", but the Visual Studio
            # generator writes a <WarningLevel> MSBuild property (defaulting to
            # Level1) and only maps flags it RECOGNISES — /W0../W4 — onto it.
            # /w isn't in that table, so it went to <AdditionalOptions> verbatim
            # and cl saw BOTH: warning D9025: overriding '/W1' with '/w'.
            # /W0 replaces the property outright, so only one level is ever passed.
            target_compile_options(kaidan_lua PRIVATE /W0 /EHsc)
            # Lua's .c compiled as C++ needs this to avoid C4576 / treat as C++.
            target_compile_definitions(kaidan_lua PRIVATE _CRT_SECURE_NO_WARNINGS)
        endif()
        set(KAIDAN_LUA_OK ON)
        set(KAIDAN_LUA_TARGET kaidan_lua)
        set(LUA_INCLUDE_DIR ${LUA_SRC_DIR})
    else()
        message(WARNING "Kaidan: Lua SOURCE not found at third_party/lua/. "
                        "ygopro-core needs Lua compiled AS C++, which vcpkg cannot "
                        "provide. Download lua-5.4.x source into third_party/lua/. "
                        "Building WITHOUT the engine for now.")
    endif()

    # Gather all core translation units (they live flat in the repo root).
    file(GLOB OCGCORE_SOURCES CONFIGURE_DEPENDS ${YGOPRO_CORE_DIR}/*.cpp)

    if(OCGCORE_SOURCES AND KAIDAN_LUA_OK)
        add_library(ocgcore STATIC ${OCGCORE_SOURCES})
        target_compile_features(ocgcore PUBLIC cxx_std_17)
        target_include_directories(ocgcore PUBLIC ${YGOPRO_CORE_DIR})

        # Link our C++-compiled Lua PUBLICLY so it propagates to the exe.
        target_include_directories(ocgcore PUBLIC ${LUA_INCLUDE_DIR})
        target_link_libraries(ocgcore PUBLIC ${KAIDAN_LUA_TARGET})

        if(MSVC)
            # /W0 not /w — see the note on kaidan_lua above (D9025).
            target_compile_options(ocgcore PRIVATE /W0 /EHsc)
        endif()
        set(KAIDAN_HAVE_CORE ON)
    else()
        message(WARNING "Kaidan: ygopro-core found but Lua is missing. "
                        "Run 'vcpkg install lua:x64-windows' and reconfigure. "
                        "Building WITHOUT the rules engine for now.")
    endif()
else()
    message(WARNING "Kaidan: ygopro-core NOT found at ${YGOPRO_CORE_DIR} — "
                    "building WITHOUT the rules engine (static board fallback). "
                    "Clone edo9300/ygopro-core there to enable real dueling.")
endif()

# ── ImGui source files (vendored in third_party/imgui) ───────────────────────
set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/third_party/imgui)

set(IMGUI_SOURCES
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
)

# ── Kaidan client executable ──────────────────────────────────────────────────
add_executable(kaidan-client WIN32
    src/main.cpp
    src/app.cpp
    src/graphics.cpp
    src/deck_store.cpp
    src/deck_code.cpp
    src/updater.cpp
    src/deck_check.cpp
    src/card.cpp
    src/card_db.cpp
    src/strings.cpp
    src/file_scan.cpp
    src/prefs.cpp
    src/profile.cpp
    src/boards.cpp
    src/replay.cpp
    src/dev_net.cpp
    src/duel_state.cpp
    src/duel_engine.cpp
    src/screens/screen_main_menu.cpp
    src/screens/screen_multiplayer.cpp
    src/screens/screen_lan.cpp
    src/screens/screen_deck_editor.cpp
    src/screens/screen_duel.cpp
    src/screens/screen_duel_cutins.cpp
    src/screens/screen_duel_declare.cpp
    src/screens/screen_duel_prompts.cpp
    src/screens/screen_duel_fx.cpp
    src/screens/screen_duel_props.cpp
    src/screens/screen_duel_zonefx.cpp
    src/screens/screen_duel_browsers.cpp
    src/screens/screen_duel_hud.cpp
    src/ui/theme.cpp
    src/ui/fonts.cpp
    src/ui/particles.cpp
    src/ui/chrome.cpp
    src/ui/settings_overlay.cpp
    src/ui/textures.cpp
    src/ui/menu_bg.cpp
    src/ui/cutin_fx.cpp
    src/ui/signature_fx.cpp
    src/ui/signature_vobingo.cpp
    src/ui/signature_geas.cpp
    src/ui/signature_zorga.cpp
    src/ui/signature_accursed.cpp
    src/ui/signature_velitrus.cpp
    src/ui/signature_angramalog.cpp
    src/ui/signature_hotaru.cpp
    src/ui/signature_tenshin.cpp
    src/ui/signature_amakagami.cpp
    src/ui/signature_malbriva.cpp
    src/ui/signature_plagrixva.cpp
    src/ui/signature_belial.cpp
    src/ui/signature_astaroth.cpp
    src/ui/signature_grimalsveil.cpp
    src/ui/signature_nihilazanthis.cpp
    src/ui/signature_divineeye.cpp
    src/ui/signature_akumanohinoo.cpp
    src/ui/signature_naturanthis.cpp
    src/ui/signature_sibylonetter.cpp
    src/ui/signature_draganthis.cpp
    src/ui/signature_hakkai.cpp
    src/ui/signature_wraithlord.cpp
    src/ui/signature_ledger.cpp
    src/ui/signature_tennohinojoo.cpp
    src/ui/signature_crux.cpp
    src/ui/signature_castigation.cpp
    src/ui/signature_conduit.cpp
    src/ui/signature_verdantine.cpp
    src/ui/signature_castigationalt.cpp
    src/ui/signature_liasboar.cpp
    src/ui/signature_armanent.cpp
    src/ui/signature_zorgaalt.cpp
    src/ui/signature_kokuka.cpp
    src/ui/signature_entrophyra.cpp
    src/ui/signature_temporis.cpp
    src/ui/signature_anomalith.cpp
    src/ui/signature_gaiaranthis.cpp
    src/ui/signature_garupegrim.cpp
    src/ui/signature_yosai.cpp
    src/ui/signature_phases.cpp
    src/ui/signature_gilgamesh.cpp
    src/ui/signature_miasma.cpp
    src/ui/signature_andrometeor.cpp
    src/ui/signature_crystalgon.cpp
    src/ui/signature_finalwill.cpp
    src/ui/signature_tetraannexed.cpp
    src/ui/signature_library.cpp
    src/ui/signature_voldragocyene.cpp
    src/ui/signature_amalgamation.cpp
    src/ui/signature_rules.cpp
    src/ui/skin.cpp
    src/ui/rps.cpp
    src/ui/rps_clash.cpp
    src/ui/gold_glyph.cpp
    src/ui/repo_install.cpp
    src/ui/whats_new.cpp
    src/ui/host_dialog.cpp
    src/ui/card_editor.cpp
    src/ui/aux_window.cpp
    src/ui/editor_window.cpp
    src/ui/crop_window.cpp
    src/ui/foils.cpp
    src/video/video.cpp
    src/util/open_path.cpp
    src/net/lan.cpp
    src/net/bot_bridge.cpp
    src/net/ping.cpp
    src/net/repo_sync.cpp
    src/audio/music.cpp
    src/audio/sfx.cpp
    ${IMGUI_SOURCES}
)

option(KAIDAN_NATIVE_REPLAY "Build Windows native UI renderer validation into the test client" OFF)
if(KAIDAN_NATIVE_REPLAY)
    if(NOT WIN32)
        message(FATAL_ERROR "Native replay currently requires Windows")
    endif()
    find_path(KAIDAN_VK_HEADERS vulkan/vulkan.h HINTS "$ENV{VULKAN_SDK}/Include"
        "${CMAKE_SOURCE_DIR}/build/Vulkan-Headers-vulkan-sdk-1.4.350.0/include" REQUIRED)
    find_path(KAIDAN_VOLK volk.c HINTS "${CMAKE_SOURCE_DIR}/build/volk-vulkan-sdk-1.4.350.0" REQUIRED)
    target_sources(kaidan-client PRIVATE src/native/replay.cpp src/native/dx11.cpp src/native/vulkan.cpp
        ${IMGUI_DIR}/backends/imgui_impl_vulkan.cpp)
    target_include_directories(kaidan-client PRIVATE ${KAIDAN_VK_HEADERS} ${KAIDAN_VOLK})
    target_compile_definitions(kaidan-client PRIVATE KAIDAN_NATIVE_REPLAY IMGUI_IMPL_VULKAN_USE_VOLK)
endif()
# DirectX 11 and Vulkan renderers (see NATIVE_RENDERER.md).
option(KAIDAN_REQUIRE_VULKAN "Fail to configure if the Vulkan renderer cannot be built" OFF)
if(WIN32)
    target_sources(kaidan-client PRIVATE src/native/gpu.cpp src/native/d3d11_device.cpp src/native/vulkan_device.cpp src/native/backdrop_d3d11.cpp src/native/backdrop_vulkan.cpp src/native/cutin_d3d11.cpp src/native/cutin_vulkan.cpp src/native/signature_d3d11.cpp src/native/signature_vulkan.cpp src/native/video_d3d11.cpp src/native/video_vulkan.cpp ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp)
    target_link_libraries(kaidan-client PRIVATE d3d11 dxgi d3dcompiler)
    # Vulkan when the Vulkan headers and volk are present (vcpkg's
    # vulkan-headers and volk, the SDK, or extracted sources under deps/ —
    # deps/vulkan-headers and deps/volk, kept out of build/ so deleting the
    # build folder to reconfigure does not take them with it); without them
    # vulkan_device.cpp builds a backend that is never available and Settings
    # offers no Vulkan. volk is used header-only and loads the driver's
    # vulkan-1.dll at run time: nothing to link or ship.
    find_path(KAIDAN_NATIVE_VK_HEADERS vulkan/vulkan.h HINTS "$ENV{VULKAN_SDK}/Include"
        "${CMAKE_SOURCE_DIR}/deps/vulkan-headers/include")
    find_path(KAIDAN_NATIVE_VOLK volk.h HINTS "${CMAKE_SOURCE_DIR}/deps/volk")
    if(KAIDAN_NATIVE_VK_HEADERS AND KAIDAN_NATIVE_VOLK)
        target_include_directories(kaidan-client PRIVATE ${KAIDAN_NATIVE_VK_HEADERS} ${KAIDAN_NATIVE_VOLK})
        target_compile_definitions(kaidan-client PRIVATE KAIDAN_NATIVE_VULKAN IMGUI_IMPL_VULKAN_USE_VOLK)
        if(NOT KAIDAN_NATIVE_REPLAY)
            target_sources(kaidan-client PRIVATE ${IMGUI_DIR}/backends/imgui_impl_vulkan.cpp)
        endif()
    else()
        if(KAIDAN_REQUIRE_VULKAN)
            message(FATAL_ERROR "Vulkan renderer required but the Vulkan headers or volk were not found")
        endif()
        message(STATUS "Vulkan renderer off: Vulkan headers or volk not found")
    endif()
endif()

target_include_directories(kaidan-client PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    ${SDL2_INCLUDE_DIRS}
)

target_link_libraries(kaidan-client PRIVATE
    ${SDL2_LIBRARIES}
    $<IF:$<TARGET_EXISTS:SDL2_mixer::SDL2_mixer>,SDL2_mixer::SDL2_mixer,SDL2_mixer::SDL2_mixer-static>
    unofficial::sqlite3::sqlite3
    $<IF:$<TARGET_EXISTS:SDL2_image::SDL2_image>,SDL2_image::SDL2_image,SDL2_image::SDL2_image-static>
    opengl32      # Windows OpenGL
)

if(ZLIB_FOUND)
    target_link_libraries(kaidan-client PRIVATE ZLIB::ZLIB)
    target_compile_definitions(kaidan-client PRIVATE KAIDAN_HAVE_ZLIB=1)
endif()

# WavPack: the shipped sound effects are lossless .wv files, decoded by the game
# itself (src/audio/sfx.cpp) so they take SDL_mixer's exact WAV path. The same
# library SDL_mixer already uses for .wv (sdl2-mixer[wavpack]), so nothing new
# ships. Optional: without it SDL_mixer still plays .wv through its own decoder.
find_package(wavpack CONFIG QUIET)
if(TARGET WavPack::WavPack)
    target_link_libraries(kaidan-client PRIVATE WavPack::WavPack)
    target_compile_definitions(kaidan-client PRIVATE KAIDAN_HAVE_WAVPACK=1)
    message(STATUS "WavPack found - sound effects decoded by the game")
else()
    message(STATUS "WavPack NOT found - SDL_mixer decodes the .wv sound effects")
endif()

# Winsock for LAN networking (host discovery / TCP connect) on Windows.
# WinHTTP for the friend-repo auto-sync feature (GitHub API + raw file fetch) —
# ships with Windows, no extra dependency to install.
if(WIN32)
    target_link_libraries(kaidan-client PRIVATE ws2_32 winhttp bcrypt)
endif()

# Link the rules core + expose its headers + define the build flag, only if found.
if(KAIDAN_HAVE_CORE)
    target_link_libraries(kaidan-client PRIVATE ocgcore)
    target_include_directories(kaidan-client PRIVATE ${YGOPRO_CORE_DIR})
    target_compile_definitions(kaidan-client PRIVATE KAIDAN_HAVE_OCGCORE=1)
    # ALSO link our C++-compiled Lua directly onto the exe (belt-and-suspenders).
    if(KAIDAN_LUA_TARGET)
        target_link_libraries(kaidan-client PRIVATE ${KAIDAN_LUA_TARGET})
        target_include_directories(kaidan-client PRIVATE ${LUA_INCLUDE_DIR})
    endif()
endif()

# Link FFmpeg for video backgrounds, only if it was found. vcpkg's FindFFMPEG
# provides FFMPEG_INCLUDE_DIRS / FFMPEG_LIBRARY_DIRS / FFMPEG_LIBRARIES; its DLLs
# are picked up automatically by the TARGET_RUNTIME_DLLS copy step below.
if(KAIDAN_HAVE_FFMPEG)
    target_compile_definitions(kaidan-client PRIVATE KAIDAN_HAVE_FFMPEG=1)
    target_include_directories(kaidan-client PRIVATE ${FFMPEG_INCLUDE_DIRS})
    target_link_directories(kaidan-client PRIVATE ${FFMPEG_LIBRARY_DIRS})
    target_link_libraries(kaidan-client PRIVATE ${FFMPEG_LIBRARIES})
endif()

# ── Windows: embed icon + hide console window ─────────────────────────────────
if(WIN32)
    target_sources(kaidan-client PRIVATE assets/kaidan.rc)
    # WIN32 in add_executable already hides the console window (WinMain entry)
endif()

# ── Compiler warnings ─────────────────────────────────────────────────────────
if(MSVC)
    target_compile_options(kaidan-client PRIVATE /W4 /WX- /utf-8)
else()
    target_compile_options(kaidan-client PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ── Runtime content lives at the project root (= exe location) ────────────────
# assets/ Expansions/ configs/ repositories/ are read in place from the root, so
# there are NO copy steps for them anymore — a single authoritative copy of each.
# Edit a .cdb / pic / asset and it takes effect on the next run with no rebuild,
# and there's no stale duplicate next to a buried exe to conflict with.

# ── Copy runtime DLLs (SDL2, FFmpeg, lua, ...) next to the exe (= bin/) ──────
# These come from vcpkg, not the source tree, so they're not "doubled" content —
# they just need to sit beside the exe, which is what Windows searches first.
# TARGET_RUNTIME_DLLS resolves them; $<TARGET_FILE_DIR:> follows the exe into
# bin/ automatically, so this needed no change.
if(WIN32)
    add_custom_command(TARGET kaidan-client POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:kaidan-client>
            $<TARGET_FILE_DIR:kaidan-client>
        COMMAND_EXPAND_LISTS
        COMMENT "Copying runtime DLLs (SDL2, FFmpeg, ...) next to the executable"
    )
endif()

# Run with the project root as the working directory when launched from Visual
# Studio (F5), matching how it behaves when double-clicked from the root.
set_target_properties(kaidan-client PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# ── Create a shortcut to the .exe in the project root (Windows only) ──────────
# Drops "Kaidan TCG.lnk" in the top-level kaidan-tcg folder pointing at the
# freshly-built exe in bin/, with the ROOT as its working directory (that's
# where the content lives). This is the intended way to launch the game.
# Uses PowerShell's WScript.Shell COM object to author a real .lnk file.
if(WIN32 AND KAIDAN_BIN STREQUAL "${CMAKE_SOURCE_DIR}/bin")
    add_custom_command(TARGET kaidan-client POST_BUILD
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -Command
            "$ws = New-Object -ComObject WScript.Shell; \
             $sc = $ws.CreateShortcut('${CMAKE_SOURCE_DIR}/Kaidan TCG.lnk'); \
             $sc.TargetPath = '$<TARGET_FILE:kaidan-client>'; \
             $sc.WorkingDirectory = '${CMAKE_SOURCE_DIR}'; \
             $sc.Description = 'Project Kaidan TCG'; \
             $sc.IconLocation = '$<TARGET_FILE:kaidan-client>,0'; \
             $sc.Save()"
        COMMENT "Creating Kaidan TCG.lnk shortcut in the project root"
        VERBATIM
    )
endif()

message(STATUS "Kaidan TCG client configured. Build with: cmake --build . --config Release")
