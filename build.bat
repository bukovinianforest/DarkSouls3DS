@echo off
rem DarkSouls3DS build for Command Prompt. Runs build.ps1 (the same pipeline as build.sh).
rem   build.bat "D:\SteamLibrary\steamapps\common\DARK SOULS REMASTERED"
setlocal
set "DS3DS_ROOT=%~dp0"
where pwsh >nul 2>nul
if %ERRORLEVEL%==0 (
    pwsh -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%DS3DS_ROOT%build.ps1" %*
) else (
    powershell -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%DS3DS_ROOT%build.ps1" %*
)
exit /b %ERRORLEVEL%
