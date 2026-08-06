@echo off
cd /d "%~dp0"
echo ========================================
echo Flashing STM32 via STM32CubeProgrammer
echo ========================================

set "PROGRAMMER_CLI=C:\ST\STM32CubeCLT_1.16.0\STM32CubeProgrammer\bin\STM32_Programmer_CLI.exe"
set "ELF_FILE=build\Debug\PWM_stm32f103cbt6.elf"

if not exist "%PROGRAMMER_CLI%" (
    echo Error: STM32_Programmer_CLI.exe not found at %PROGRAMMER_CLI%
    pause
    exit /b 1
)

if not exist "%ELF_FILE%" (
    echo Error: Compiled ELF file not found. Please run build.bat first.
    pause
    exit /b 1
)

"%PROGRAMMER_CLI%" -c port=SWD -w "%ELF_FILE%" -v -rst
if errorlevel 1 (
    echo.
    echo Flash Failed! Please check your ST-Link connection.
    pause
    exit /b %errorlevel%
)

echo.
echo Flash Successful!
pause
