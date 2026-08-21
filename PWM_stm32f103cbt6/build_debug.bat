@echo off
cd /d "%~dp0"
echo ========================================
echo Building DEBUG profile (Local ST-Link, ALL LOGS ENABLED)
echo ========================================

cmake --preset Debug
if errorlevel 1 (
    echo CMake Configure Failed!
    pause
    exit /b %errorlevel%
)

cmake --build --preset Debug
if errorlevel 1 (
    echo Build Failed!
    pause
    exit /b %errorlevel%
)

echo.
echo Build Successful! Binary is at: build\Debug\PWM_stm32f103cbt6.bin
pause
