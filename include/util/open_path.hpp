#pragma once
#include <string>

namespace kaidan::platform {

// Opens a file (or folder) with the operating system's default handler — e.g. a
// .lua script opens in the user's configured script editor. Returns true if the
// open request was dispatched successfully.
bool OpenWithDefaultApp(const std::string& path);

} // namespace kaidan::platform
