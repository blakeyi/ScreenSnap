@echo off
setlocal
set "ROOT=%~dp0"
cd /d "%ROOT%"

if defined MINGW_BIN if exist "%MINGW_BIN%\g++.exe" set "PATH=%MINGW_BIN%;%PATH%"
if exist "C:\mingw64\bin\g++.exe" set "PATH=C:\mingw64\bin;%PATH%"

if /i "%~1"=="clean" (
    if exist "ScreenSnap.exe" del /f /q "ScreenSnap.exe"
    if exist "resources.o" del /f /q "resources.o"
    exit /b 0
)

where mingw32-make >nul 2>&1
if errorlevel 1 (
    echo [ScreenSnap] mingw32-make not found. Set MINGW_BIN or install MinGW-w64 to C:\mingw64.
    exit /b 1
)

mingw32-make -f Makefile %*
exit /b %errorlevel%
