@echo off
rem Starts the whole bridge stack (skins_api, web translate editor, discord bridge) on Windows.
rem The logic lives in run_bridge_stack.mjs, so Linux and Windows behave the same.
rem
rem   run_bridge_stack.bat [start^|stop^|status]
rem
rem Settings are environment variables, for example:
rem   set BRIDGE_HOST=127.0.0.1
rem   set TRANSLATION_ROOT=C:\teeworlds\server_lang
rem   run_bridge_stack.bat
rem See "node run_bridge_stack.mjs help" for the full list.
setlocal

where node >nul 2>nul
if errorlevel 1 (
  echo [bridge] ERROR: node not found. The web translate editor needs Node.js 20.19 or newer: https://nodejs.org/
  exit /b 1
)

node -e "process.exit(Math.max(0, 18 - parseInt(process.versions.node, 10)))" >nul 2>nul
if errorlevel 1 (
  echo [bridge] ERROR: Node.js 18 or newer is required.
  exit /b 1
)

rem When the file was opened with a double click, keep the window open after an error.
set "PAUSE_ON_EXIT="
echo "%cmdcmdline%" | find /i "%~nx0" >nul 2>nul && set "PAUSE_ON_EXIT=1"

node "%~dp0run_bridge_stack.mjs" %*
set "BRIDGE_EXIT=%errorlevel%"

if defined PAUSE_ON_EXIT if not "%BRIDGE_EXIT%"=="0" pause
exit /b %BRIDGE_EXIT%
