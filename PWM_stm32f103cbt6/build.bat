@echo off
cd /d "%~dp0"
echo ========================================
echo Building PWM_stm32f103cbt6 with CMake...
echo ========================================

cmake -B build/Debug -G Ninja
if errorlevel 1 (
    echo CMake Configure Failed!
    pause
    exit /b %errorlevel%
)

cmake --build build/Debug
if errorlevel 1 (
    echo Build Failed!
    pause
    exit /b %errorlevel%
)

echo.
echo Build Successful!
pause
