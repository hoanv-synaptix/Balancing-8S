@echo off
cd /d "%~dp0"
set CLI="C:\ST\STM32CubeCLT_1.16.0\STM32CubeProgrammer\bin\STM32_Programmer_CLI.exe"
set BIN_FILE="build\Debug\PWM_stm32f103cbt6.bin"

echo ========================================
echo Flashing DEBUG Firmware (Standalone, no Bootloader)
echo ========================================
if not exist %BIN_FILE% (
    echo Error: Debug binary not found. Please run build_debug.bat first.
    pause
    exit /b 1
)

%CLI% -c port=SWD -w %BIN_FILE% 0x08000000 -v -rst
pause
