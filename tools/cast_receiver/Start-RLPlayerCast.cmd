@echo off
powershell.exe -NoProfile -File "%~dp0Start-RLPlayerCast.ps1" %*
if errorlevel 1 pause
