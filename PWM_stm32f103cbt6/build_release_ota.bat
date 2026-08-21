@echo off
cd /d "%~dp0"
echo ========================================
echo Building RELEASE profile (OTA, NO CLI, LOGS DISABLED)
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
echo Build Successful! Binary is at: build\Release\PWM_stm32f103cbt6.bin
pause
