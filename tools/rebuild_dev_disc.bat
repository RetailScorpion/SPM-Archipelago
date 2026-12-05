@echo off
rem Builds the mod, then updates the dev disc (build/devdisc) for Dolphin (tools/rebuild_dev_disc.py).
rem Double-click it, or run it from the desktop shortcut. Then reboot Dolphin on
rem build/devdisc/sys/main.dol to load the new build.
title Rebuild SPM dev disc
cd /d "%~dp0.."

py -3.14 -E tools\rebuild_dev_disc.py || goto failed

echo.
echo Done. Reboot Dolphin on build\devdisc\sys\main.dol to load it.
"%SystemRoot%\System32\timeout.exe" /t 5
exit /b 0

:failed
echo.
echo *** The rebuild failed: see the errors above. ***
pause
exit /b 1
