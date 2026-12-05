@echo off
rem Starts/stops the translation web editor in the background (Windows entry point).
rem The logic lives in web-editor-control.mjs, so Linux and Windows behave the same.
rem
rem   start-web-editor.cmd {start^|stop^|restart^|status^|logs^|rebuild^|dev}
rem
rem Env: TRANSLATION_ROOT=<dir> HOST=0.0.0.0 PORT=3001
setlocal

where node >nul 2>nul
if errorlevel 1 (
  echo [web-editor] ERROR: node not found. Install Node.js 20.19 or newer: https://nodejs.org/
  exit /b 1
)

node "%~dp0web-editor-control.mjs" %*
exit /b %errorlevel%
