# Kaidan TCG

Kaidan TCG is a trading card game client for Windows. It is written in C++20
with SDL2 and Dear ImGui, and runs the duel rules on
[ygopro-core](https://github.com/edo9300/ygopro-core), the rules engine used by
Project Ignis / EdoPro. The interface can be drawn with Direct3D 11, Vulkan or
OpenGL.

Features include:

- duels against other players over LAN or a relay server, and against
  [WindBot](https://github.com/ProjectIgnis/windbot) AI opponents;
- a deck editor that reads EdoPro-format card databases (`.cdb`);
- a card editor for custom cards;
- replays, summon cut-ins, music and video backgrounds.

**Card assets are not included.** This repository holds only the source code and
docs. Card art, card databases, card scripts, audio and video are not part of it
and must be supplied separately (see `CDB_SETUP.txt` and `AUDIO_SETUP.txt`).

## Building

Kaidan TCG builds on Windows with CMake 3.20+ and Visual Studio 2022 (x64).
Libraries come from [vcpkg](https://github.com/microsoft/vcpkg).

1. Install the libraries:

   ```
   vcpkg install --triplet x64-windows sdl2 "sdl2-image[libjpeg-turbo]" "sdl2-mixer[mpg123,wavpack]" "sqlite3[json1]" "ffmpeg[core,avcodec,avformat,swresample,swscale]" vulkan-headers volk zlib
   ```

2. Configure and build (replace `C:/vcpkg` with your vcpkg folder):

   ```
   cmake -S . -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DKAIDAN_REQUIRE_VULKAN=ON
   cmake --build build --config Release --parallel
   ```

   `build.bat` does both steps, assuming vcpkg lives in `C:\vcpkg`.

The game is built to `bin\kaidan-client.exe`, with its runtime DLLs beside it.
It runs with the project root as its working directory, where it looks for its
content folders (`assets/`, `Expansions/`, `configs/`, `repositories/`).

CMake options:

| Option | Default | What it does |
|---|---|---|
| `KAIDAN_ENABLE_VIDEO` | `ON` | WebM video backgrounds (needs FFmpeg) |
| `KAIDAN_REQUIRE_VULKAN` | `OFF` | Fail to configure if the Vulkan renderer cannot be built |
| `KAIDAN_NATIVE_REPLAY` | `OFF` | Native renderer validation in the test client |

The GitHub Actions workflow in `.github/workflows/build.yml` runs the same build
with vcpkg pinned to a fixed version.

WindBot is a separate C# (.NET) project in `third_party/windbot`; build it with
its own solution and copy the result to `bin/windbot`.

More detail: `ENGINE_SETUP.md` (rules engine and Lua), `GRAPHICS.md` and
`NATIVE_RENDERER.md` (renderers), `CARD_EDITOR.md` (card editor).

## Third-party code

The `third_party/` folder holds copies of these projects, some with Kaidan's own
changes. `third_party/UPSTREAM.md` records the upstream commit each is based on.

| Project | License |
|---|---|
| [ygopro-core](https://github.com/edo9300/ygopro-core) by Edoardo Lolletti (edo9300) and contributors | AGPL-3.0 |
| [WindBot Ignite](https://github.com/ProjectIgnis/windbot) by Edoardo Lolletti (edo9300), Kevin Lu, Gareth Jones and contributors | AGPL-3.0 |
| [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut | MIT |
| [Lua 5.4](https://www.lua.org/) by Lua.org, PUC-Rio | MIT |

Each folder keeps its own license file.

## License

Kaidan TCG is licensed under the GNU Affero General Public License v3.0. See
[LICENSE](LICENSE).

Yu-Gi-Oh! is a trademark of Konami. This project is not affiliated with or
endorsed by Konami.
