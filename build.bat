@echo off
rem Builds Kaidan TCG into bin\. Configures build\ first if it does not exist yet.
cd /d "%~dp0"
if not exist build\CMakeCache.txt (
    cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DKAIDAN_REQUIRE_VULKAN=ON || exit /b 1
)
cmake --build build --config Release --parallel
