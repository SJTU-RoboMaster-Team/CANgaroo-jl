@echo off
rem One-click release build for CANgaroo-jl.
rem Requires MSYS2 with the UCRT64 toolchain and Qt 6 (qmake6) installed.
rem Usage: double-click, or run "build.bat" / "build.bat clean" from a terminal.

setlocal
set "REPO=%~dp0"
set "REPO=%REPO:~0,-1%"
set "MSYS=D:\msys64"

if not exist "%MSYS%\usr\bin\bash.exe" (
    echo [ERROR] MSYS2 not found at "%MSYS%". Edit MSYS in this script.
    exit /b 1
)

tasklist /FI "IMAGENAME eq cangaroo.exe" 2>nul | find /I "cangaroo.exe" >nul
if not errorlevel 1 (
    echo [ERROR] cangaroo.exe is running. Close it before building.
    exit /b 1
)

echo Building %REPO% ...
"%MSYS%\usr\bin\bash.exe" -lc "export PATH=/ucrt64/bin:$PATH; cd \"$(cygpath -u '%REPO%')\"/src && qmake6 CONFIG+=release && { [ \"%1\" = clean ] && mingw32-make clean; } ; mingw32-make -j$(nproc)"
if errorlevel 1 (
    echo.
    echo [BUILD FAILED]
    exit /b 1
)

echo.
echo [BUILD OK] "%REPO%\bin\cangaroo.exe"
endlocal
