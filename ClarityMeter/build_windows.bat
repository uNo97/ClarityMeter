@echo off
setlocal
echo ============================================
echo   ClarityMeter VST3 - Windows Build Script
echo ============================================
echo.

where cmake >nul 2>nul
if %errorlevel% neq 0 (
    echo [Error] CMake not found in PATH.
    echo Please install CMake ^(https://cmake.org/download/^) and Visual Studio 2022 ^(Desktop development with C++^).
    pause
    exit /b 1
)

echo [1/2] Configuring CMake ^(first run will download JUCE 8.0.4^)...
cmake -B build -A x64
if %errorlevel% neq 0 (
    echo [Error] CMake configuration failed.
    pause
    exit /b 1
)

echo.
echo [2/2] Building ClarityMeter VST3 ^(Release^)...
cmake --build build --config Release --target ClarityMeter_VST3 ClarityMeter_Standalone --parallel
if %errorlevel% neq 0 (
    echo [Error] Build failed.
    pause
    exit /b 1
)

echo.
echo ============================================
echo   Build Succeeded!
echo   VST3 location:
echo   build\ClarityMeter_artefacts\Release\VST3\ClarityMeter.vst3
echo.
echo   Copy that folder to:
echo   C:\Program Files\Common Files\VST3\
echo   Then scan plugins in FL Studio.
echo ============================================
pause
