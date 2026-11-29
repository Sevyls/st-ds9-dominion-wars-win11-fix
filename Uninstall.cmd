@echo off
rem Removes the Dominion Wars Windows 10/11 fix and restores the backup.
if "%~1"=="" (
  powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0patcher\DominionWarsFix.ps1" -Uninstall
) else (
  powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0patcher\DominionWarsFix.ps1" -GameDir "%~1" -Uninstall
)
pause
