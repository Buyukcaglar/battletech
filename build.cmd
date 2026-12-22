@echo off
rem Builds the games from your own files: put them into the folder "games" beside this file, then start this.
setlocal
cd /d "%~dp0"
where python >nul 2>nul
if errorlevel 1 (
  echo Python 3.11 or later is needed: https://www.python.org/downloads/
  pause
  exit /b 1
)
if not exist games mkdir games
python tools\fetch.py || goto bad
python tools\build.py %* || goto bad
echo.
echo Done. The programs are in build\bin.
pause
exit /b 0
:bad
echo.
echo The build did not finish.
pause
exit /b 1
