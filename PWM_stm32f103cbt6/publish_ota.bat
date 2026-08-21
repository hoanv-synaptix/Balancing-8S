@echo off
cd /d "%~dp0"
echo ========================================
echo PUBLISHING FIRMWARE OTA TO GITHUB
echo ========================================

powershell.exe -ExecutionPolicy Bypass -File publish_ota.ps1
pause
