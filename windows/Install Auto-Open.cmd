@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Left-Field.ps1" -Mode Install
if errorlevel 1 pause
