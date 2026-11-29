@echo off
rem Installs the Dominion Wars Windows 10/11 fix. Optional: Install.cmd "C:\Path\To\DominionWars"
if "%~1"=="" (
  powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0patcher\DominionWarsFix.ps1"
) else (
  powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0patcher\DominionWarsFix.ps1" -GameDir "%~1"
)
pause
