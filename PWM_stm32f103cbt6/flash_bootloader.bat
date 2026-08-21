@echo off
cd /d "%~dp0"
set CLI="C:\ST\STM32CubeCLT_1.16.0\STM32CubeProgrammer\bin\STM32_Programmer_CLI.exe"
set BOOT_FILE="bootloader\Bootloader\build\Release\Bootloader.hex"

echo ========================================
echo Flashing BOOTLOADER ONLY
echo ========================================
if not exist %BOOT_FILE% (
    echo Error: Bootloader hex not found. Please run build_bootloader.bat first.
    pause
    exit /b 1
)

%CLI% -c port=SWD -w %BOOT_FILE% -v -rst
pause
