@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not defined MINGW_BIN if exist "build\mingw-bin.txt" set /p "MINGW_BIN="<"build\mingw-bin.txt"
if defined MINGW_BIN set "PATH=%MINGW_BIN%;%PATH%"
for %%T in (mingw32-make g++ windres) do (
    where %%T.exe >nul 2>&1 || (
        echo [ScreenSnap] %%T.exe missing. Set MINGW_BIN or add MinGW-w64 to PATH.
        exit /b 1
    )
)
if /i "%~1"=="package" goto package
mingw32-make -j4 -f Makefile %*
exit /b %errorlevel%

:package
mingw32-make -j4 -f Makefile release || exit /b 1
if not defined ISCC if exist "build\inno\ISCC.exe" set "ISCC=%CD%\build\inno\ISCC.exe"
if not defined ISCC if exist "%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not defined ISCC set "ISCC=ISCC.exe"
"%ISCC%" /Qp packaging\ScreenSnap.iss
exit /b %errorlevel%
