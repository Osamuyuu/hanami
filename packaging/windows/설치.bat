@echo off
setlocal
rem Hanami VST3 installer: copies the Hanami.vst3 folder next to this file into C:\Program Files\Common Files\VST3
set "SRC=%~dp0Hanami.vst3"
set "DST=%CommonProgramW6432%\VST3\Hanami.vst3"

if not exist "%SRC%\Contents\x86_64-win\Hanami.vst3" (
    echo [FAIL] Hanami.vst3 folder not found next to this file.
    goto :end
)

net session >nul 2>&1
if %errorlevel% neq 0 (
    echo Asking for administrator permission - click "Yes" in the Windows prompt...
    powershell -NoProfile -Command "try { Start-Process -FilePath '%~f0' -ArgumentList '/elevated' -Verb RunAs -Wait -ErrorAction Stop } catch { Write-Host ('  reason: ' + $_.Exception.Message); exit 1 }"
    if errorlevel 1 (
        echo [FAIL] Administrator permission was not granted. Nothing was installed.
        goto :end
    )
    goto :verify
)

if exist "%DST%" rmdir /s /q "%DST%"
xcopy "%SRC%" "%DST%\" /e /i /q /y >nul
if /i "%~1"=="/elevated" exit /b

:verify
if exist "%DST%\Contents\x86_64-win\Hanami.vst3" (
    echo [OK] Installed: %DST%
    echo Start or restart Studio One. Look for Hanami ^(vendor: Osamuyuu^).
) else (
    echo [FAIL] Not found after install: %DST%
)
:end
if /i not "%~1"=="/nopause" pause
