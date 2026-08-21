@echo off
cd /d "%~dp0\bootloader\Bootloader"
echo ========================================
echo Building BOOTLOADER
echo ========================================

cmake --preset Release
if errorlevel 1 (
    echo CMake Configure Failed!
    pause
    exit /b %errorlevel%
)

cmake --build --preset Release
if errorlevel 1 (
    echo Build Failed!
    pause
    exit /b %errorlevel%
)

echo.
echo Bootloader Build Successful! Binary is at: bootloader\Bootloader\build\Release\Bootloader.hex
pause
