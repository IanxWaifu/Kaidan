# Integrating the EdoPro Rules Core (ygopro-core)

Kaidan can drive real Yu-Gi-Oh rules — summons, effects, chains — by linking the
**ygopro-core** engine (the same core Project Ignis / EdoPro use) through its
modern OCGAPI. This document is the step-by-step to enable it.

Until you complete these steps the project still builds and runs: the duel screen
uses the existing static hand-test board, and `engine::CoreAvailable()` returns
false.

---

## 1. Clone the core

From the project root (`kaidan-tcg/`):

```
git clone https://github.com/edo9300/ygopro-core third_party/ygopro-core
```

CMake auto-detects it by looking for `third_party/ygopro-core/ocgapi.h`. When
found, it compiles the core's `.cpp` files directly into an `ocgcore` static
library and links it, then defines `KAIDAN_HAVE_OCGCORE`.

> **Important:** ygopro-core does NOT ship a CMakeLists — its own build uses
> premake5 + `generate.bat`. We bypass that entirely by compiling its sources in
> our CMake. You do **not** need to run `generate.bat`.

## 1b. Lua — MUST be compiled from source as C++

ygopro-core compiles Lua **as C++**, so every `lua_*` symbol is C++-mangled.
vcpkg's Lua (and any normal Lua build) is compiled as **C**, producing plain
C symbol names that will NOT link against the core (you'll see dozens of
`unresolved external symbol "... lua_xxx"` with a "Hint: lua_xxx is defined"
note — that's the C-vs-C++ name mismatch). There is no vcpkg triplet that fixes
this; the Lua source itself must be compiled as C++.

So: download the Lua source and drop it in `third_party/lua/`.

1. Get Lua 5.4.x source from https://www.lua.org/ftp/ (e.g. `lua-5.4.7.tar.gz`).
2. Extract it so the `.c`/`.h` files live at **`third_party/lua/src/`**
   (that's how the tarball is laid out — `lua-5.4.7/src/*.c`). Either copy the
   `src` folder to `third_party/lua/src`, or put the files directly in
   `third_party/lua/`. CMake checks both.

CMake then compiles Lua's own source **as C++** into a `kaidan_lua` static lib
and links it to the core. You'll see:
```
-- Kaidan: compiling Lua FROM SOURCE as C++ at .../third_party/lua/src
```
You do NOT need vcpkg's lua package anymore (you can leave it installed; it's
just unused).

## 2. Get the card scripts (constant.lua, utility.lua, c<passcode>.lua, ...)

The core runs each card's Lua script, and those scripts depend on the shared
library (`constant.lua`, `utility.lua`, `proc_*.lua`, etc.).

```
git clone https://github.com/ProjectIgnis/CardScripts Expansions/scripts
```

This populates `Expansions/scripts/` with `constant.lua`, `utility.lua`, and
thousands of `official/`, `pre-release/` card scripts. Kaidan's `scriptReader`
searches `Expansions/scripts/` (and recursively under `Expansions/`) by filename,
so both the shared library and the per-card scripts are found.

> For your CUSTOM Kaidan cards, drop their `c<passcode>.lua` files into
> `Expansions/scripts/` (or any subfolder under `Expansions/`).

## 3. Reconfigure + build

```
rmdir /s /q build && mkdir build && cd build
cmake .. -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build . --config Release
```

Watch the configure output for:

```
-- Kaidan: found ygopro-core at .../third_party/ygopro-core
```

If you instead see the `ygopro-core NOT found` warning, the clone path is wrong.

---

## What's implemented vs. what's next

**Done (this commit):**
- `engine::` host wrapper (`duel_engine.hpp/.cpp`)
- `cardReader` — feeds the core card data straight from Kaidan's `card_db`
- `scriptReader` — loads Lua from `Expansions/scripts/`
- `OCG_CreateDuel` / deck loading / `OCG_StartDuel` plumbing
- CMake auto-detect + conditional link (safe fallback when absent)

**Next (the message loop):**
The core communicates by returning a buffer of `MSG_*` messages
(MSG_DRAW, MSG_MOVE, MSG_SUMMONING, MSG_SELECT_CARD, MSG_SELECT_IDLECMD, ...).
The `engine::Process()` function currently fetches that buffer but does not yet
parse it. The next milestone is the **message parser**: translate each MSG into
updates to `duel_state` (so the board reflects the real game) and into input
requests (so clicking a card sends `OCG_DuelSetResponse` back). That's what turns
this from "core linked" into "playable duel".

---

## Licensing note

ygopro-core is **AGPL-3.0**. The Project Ignis CardScripts repo has its own
terms. If you distribute Kaidan as a binary, AGPL obligates you to make the
corresponding source of the whole linked work available to users. Make sure
you're comfortable with that before shipping. This is a deliberate choice, not a
detail to gloss over.
