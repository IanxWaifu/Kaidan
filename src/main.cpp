// ─────────────────────────────────────────────────────────────────────────────
// main.cpp  —  Kaidan TCG entry point
// WIN32 subsystem: no console window on Windows release builds.
// ─────────────────────────────────────────────────────────────────────────────

#include "app.hpp"
#include "updater.hpp"

#include <SDL.h>
#include <filesystem>
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

// ─────────────────────────────────────────────────────────────────────────────
// The game reads all of its content through RELATIVE paths — assets/, expansions/,
// configs/, decks/, repositories/ — so the working directory MUST be the project
// root. The exe now lives in bin/ alongside its DLLs (to keep the root tidy), which
// means double-clicking it directly would leave the CWD at bin/ and every one of
// those lookups would quietly fail.
//
// So: find the content root and move to it. Checks, in order —
//   1. the CWD            (a shortcut or VS already set it right → nothing to do)
//   2. the exe's folder   (exe sitting in the root — the old, pre-bin/ layout)
//   3. the exe's parent   (exe in bin/ → the root is one level up)
//
// `assets` is the marker: it is required, never generated, and always at the root.
static void EnsureContentRoot() {
    std::error_code ec;
    if (fs::exists("assets", ec)) return;             // already in the right place

    char* base = SDL_GetBasePath();                   // folder containing the exe
    if (!base) return;
    fs::path exe_dir = fs::path(base);
    SDL_free(base);

    // SDL_GetBasePath() ALWAYS returns a trailing separator ("...\bin\"), and for
    // such a path std::filesystem treats the filename component as EMPTY — so
    //     fs::path("C:/kaidan-tcg/bin/").parent_path() == "C:/kaidan-tcg/bin"
    // i.e. parent_path() strips the empty name and hands back bin/ AGAIN, never the
    // root. Drop the trailing separator first so it actually ascends.
    if (exe_dir.filename().empty()) exe_dir = exe_dir.parent_path();

    for (const fs::path& p : { exe_dir, exe_dir.parent_path() }) {
        if (fs::exists(p / "assets", ec)) {
            fs::current_path(p, ec);
            return;
        }
    }
    // Nothing found — leave the CWD alone and let the game report its own missing
    // content, which is a clearer failure than silently chdir'ing somewhere odd.
}

#ifdef _WIN32
// WinMain is the entry point when CMAKE uses WIN32 executable (no console window)
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
#if defined(_MSC_VER)
    if (std::getenv("KAIDAN_DEV_SHOT")) _set_error_mode(_OUT_TO_STDERR);
#endif
#else
int main(int, char**) {
#endif
    EnsureContentRoot();

    // A downloaded update waiting to be applied: apply it, start the updated
    // game, and get out of its way (see updater.hpp).
    if (kaidan::updater::ApplyPendingAtStartup()) return 0;

    kaidan::App app;

    if (!app.Init()) {
        return 1;
    }

    app.Run();
    return 0;
}
