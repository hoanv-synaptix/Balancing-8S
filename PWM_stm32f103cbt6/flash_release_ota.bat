@echo off
cd /d "%~dp0"
set CLI="C:\ST\STM32CubeCLT_1.16.0\STM32CubeProgrammer\bin\STM32_Programmer_CLI.exe"
set BOOT_FILE="bootloader\Bootloader\build\Release\Bootloader.hex"
set APP_FILE="build\Release\PWM_stm32f103cbt6.bin"

echo ========================================
echo Flashing Bootloader...
echo ========================================
if not exist %BOOT_FILE% (
    echo Error: Bootloader hex not found.
    pause
    exit /b 1
)
%CLI% -c port=SWD -w %BOOT_FILE% -v

echo ========================================
echo Flashing RELEASE OTA App...
echo ========================================
if not exist %APP_FILE% (
    echo Error: Release binary not found. Please run build_release_ota.bat first.
    pause
    exit /b 1
)
%CLI% -c port=SWD -w %APP_FILE% 0x08004000 -v -rst
pause
