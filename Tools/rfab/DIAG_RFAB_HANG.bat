@echo off
chcp 65001 >nul
title RFAB Online - hang diagnostics (thread stacks + minidump)
set "PS1=%~dp0Capture-RfabHang.ps1"
if not exist "%PS1%" set "PS1=%~dp0Tools\rfab\Capture-RfabHang.ps1"
if not exist "%PS1%" (
  echo Capture-RfabHang.ps1 not found next to this file or in Tools\rfab
  pause
  exit /b 1
)
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%PS1%" %*
echo.
pause
