@echo off
echo ========================================
echo BMS Serial Link - Automation Test
echo ========================================
set PYTHON=C:\Users\bongd\AppData\Local\Programs\Python\Python313\python.exe
if "%1"=="" (
    echo Usage: test_bms_serial_link.bat COM19 [--verbose]
    pause
    exit /b 1
)
"%PYTHON%" test_bms_serial_link.py %*
pause
