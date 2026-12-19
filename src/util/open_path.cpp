#include "util/open_path.hpp"

// windows.h is isolated to this translation unit (with NOMINMAX / lean headers)
// so its macros never leak into the rest of the codebase.
#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
  #define NOMINMAX
  #endif
  #include <windows.h>
  #include <shellapi.h>
#else
  #include <cstdlib>
#endif

namespace kaidan::platform {

bool OpenWithDefaultApp(const std::string& path) {
    if (path.empty()) return false;
#ifdef _WIN32
    // ShellExecute "open" launches the file in whatever app is registered for the
    // extension (the user's script editor for .lua). Return value > 32 == success.
    HINSTANCE r = ShellExecuteA(nullptr, "open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(r) > 32;
#elif defined(__APPLE__)
    std::string cmd = "open \"" + path + "\" >/dev/null 2>&1 &";
    return std::system(cmd.c_str()) == 0;
#else
    std::string cmd = "xdg-open \"" + path + "\" >/dev/null 2>&1 &";
    return std::system(cmd.c_str()) == 0;
#endif
}

} // namespace kaidan::platform
