@echo off
rem Runs skins_api alone on Windows (run_bridge_stack.bat starts it together with the other services).
rem Uses the virtualenv of the stack (..\.venv) when it exists, otherwise py -3 or python.
rem
rem   run_win.bat                       127.0.0.1:8000
rem   set RELOAD=1 ^&^& run_win.bat     auto-reload on code changes (needs uvicorn[standard])
rem   set HOST=0.0.0.0 ^&^& set PORT=9000 ^&^& run_win.bat
setlocal
cd /d "%~dp0"

if not defined HOST set "HOST=127.0.0.1"
if not defined PORT set "PORT=8000"
if not defined RELOAD set "RELOAD=0"

set "PYTHON="
set "PYTHON_ARGS="
if exist "%~dp0..\.venv\Scripts\python.exe" set "PYTHON=%~dp0..\.venv\Scripts\python.exe"

if not defined PYTHON (
  py -3 -c "import sys" >nul 2>nul
  if not errorlevel 1 (
    set "PYTHON=py"
    set "PYTHON_ARGS=-3"
  )
)
if not defined PYTHON (
  python -c "import sys" >nul 2>nul
  if not errorlevel 1 set "PYTHON=python"
)
if not defined PYTHON (
  echo [skins_api] ERROR: Python not found. Install Python 3 from https://www.python.org/ and enable "Add python.exe to PATH".
  exit /b 1
)

"%PYTHON%" %PYTHON_ARGS% -c "import uvicorn" >nul 2>nul
if errorlevel 1 (
  echo [skins_api] ERROR: uvicorn is not installed for "%PYTHON% %PYTHON_ARGS%"
  echo [skins_api] Install the dependencies: "%PYTHON% %PYTHON_ARGS%" -m pip install -r requires.txt
  exit /b 1
)

if "%RELOAD%"=="1" (
  "%PYTHON%" %PYTHON_ARGS% -m uvicorn main:app --reload --host %HOST% --port %PORT%
) else (
  "%PYTHON%" %PYTHON_ARGS% -m uvicorn main:app --host %HOST% --port %PORT%
)
set "EXIT_CODE=%errorlevel%"
if not "%EXIT_CODE%"=="0" pause
exit /b %EXIT_CODE%
