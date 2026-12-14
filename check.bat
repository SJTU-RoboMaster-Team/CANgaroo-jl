@echo off
rem One-click local verification gate for CANgaroo-jl:
rem   1. Release app build (skipped with --tests-only)
rem   2. Build and run full QtTest suite (including offscreen GUI smoke test)
rem   3. Verify Chinese translation (lrelease: 0 untranslated & .qm in sync)
rem Usage:
rem   check.bat
rem   check.bat --tests-only

setlocal
set "REPO=%~dp0"
set "REPO=%REPO:~0,-1%"
set "TESTS_ONLY=0"

if /I "%~1"=="--tests-only" set "TESTS_ONLY=1"
if not "%~1"=="" if "%TESTS_ONLY%"=="0" (
    echo [ERROR] Unknown option: %~1
    echo Usage: check.bat [--tests-only]
    exit /b 1
)

set "MSYS="
if defined MSYS2_ROOT if exist "%MSYS2_ROOT%\usr\bin\bash.exe" set "MSYS=%MSYS2_ROOT%"
if not defined MSYS if exist "D:\msys64\usr\bin\bash.exe" set "MSYS=D:\msys64"
if not defined MSYS if exist "C:\msys64\usr\bin\bash.exe" set "MSYS=C:\msys64"
if not defined MSYS (
    echo [ERROR] MSYS2 not found. Set MSYS2_ROOT or install MSYS2 at D:\msys64 / C:\msys64.
    exit /b 1
)

if "%TESTS_ONLY%"=="0" (
    tasklist /FI "IMAGENAME eq cangaroo.exe" 2>nul | find /I "cangaroo.exe" >nul
    if not errorlevel 1 (
        echo [ERROR] cangaroo.exe is running. Close it before full build, or run "check.bat --tests-only".
        exit /b 1
    )
)

echo [CHECK] Repo: %REPO% (MSYS2: %MSYS%)
if not exist "%REPO%\build\tmp" mkdir "%REPO%\build\tmp"
"%MSYS%\usr\bin\bash.exe" -lc "set -euo pipefail; export PATH=/ucrt64/bin:$PATH; REPO_U=\"$(cygpath -u '%REPO%')\"; cd \"$REPO_U\"; mkdir -p build/tmp; export TEMP=\"$(cygpath -w \"$REPO_U/build/tmp\")\"; export TMP=\"$TEMP\"; if [ '%TESTS_ONLY%' = '0' ]; then echo '=== [1/3] Build release app ==='; (cd src && qmake6 CONFIG+=release && mingw32-make -j$(nproc)); else echo '=== [1/3] Skipped app build (--tests-only) ==='; fi; echo '=== [2/3] Build and run tests (offscreen) ==='; (cd tests && qmake6 && mingw32-make -j$(nproc)); export QT_QPA_PLATFORM=offscreen; status=0; for t in build/tests/*_test.exe; do name=$(basename \"$t\"); log=\"build/tmp/${name}.log\"; if \"$t\" -o \"$log,txt\" >/dev/null 2>&1; then echo \"PASS  $name\"; else echo \"FAIL  $name\"; cat \"$log\" 2>/dev/null || true; status=1; fi; done; [ $status -eq 0 ]; echo '=== [3/3] Verify i18n (lrelease) ==='; out=$(lrelease src/translations/i18n_zh_cn.ts -qm build/tmp/i18n_zh_cn.check.qm 2>&1); echo \"$out\"; if echo \"$out\" | grep -qiE '([1-9][0-9]* unfinished|Ignored [1-9][0-9]* untranslated)' || ! echo \"$out\" | grep -q '0 unfinished'; then echo '[ERROR] Incomplete translations found in i18n_zh_cn.ts'; exit 1; fi; h1=$(sha256sum build/tmp/i18n_zh_cn.check.qm | cut -d' ' -f1); h2=$(sha256sum src/translations/i18n_zh_cn.qm | cut -d' ' -f1); if [ $h1 != $h2 ]; then echo '[ERROR] src/translations/i18n_zh_cn.qm is out of sync with .ts. Run lrelease.'; exit 1; fi; rm -f build/tmp/i18n_zh_cn.check.qm"
if errorlevel 1 (
    echo.
    echo [CHECK FAILED]
    exit /b 1
)

echo.
echo [CHECK PASSED]
endlocal
