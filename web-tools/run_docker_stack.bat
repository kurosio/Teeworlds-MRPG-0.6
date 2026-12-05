@echo off
rem Quick start of every utility in Docker: Editor Studio, skins_api, the Discord
rem bridge and the web translation editor.
rem
rem   run_docker_stack.bat              start everything (the images are built on the first run)
rem   run_docker_stack.bat stop         stop the containers (the data is kept)
rem   run_docker_stack.bat restart      restart the containers (the images are not rebuilt)
rem   run_docker_stack.bat status       show the containers
rem   run_docker_stack.bat logs         follow the logs
rem
rem Settings: .env next to docker-compose.yml (created from .env.example on the
rem first run). Every setting is described in DOCKER.md.
setlocal EnableExtensions

rem When the file was opened with a double click, keep the window open at the end.
set "PAUSE_ON_EXIT="
echo "%cmdcmdline%" | find /i "%~nx0" >nul 2>nul && set "PAUSE_ON_EXIT=1"

rem The containers print UTF-8 (init-db.php writes Russian text).
chcp 65001 >nul 2>nul

rem Every command works in the directory of this file (docker-compose.yml, .env).
set "EXIT_CODE=0"
pushd "%~dp0"
if errorlevel 1 (
    echo [docker] ERROR: cannot open the directory of this file.
    set "EXIT_CODE=1"
    goto :done
)
set "PUSHED=1"

set "ACTION=%~1"
if not defined ACTION set "ACTION=start"

if /i "%ACTION%"=="start" goto :start
if /i "%ACTION%"=="up" goto :start
if /i "%ACTION%"=="stop" goto :simple
if /i "%ACTION%"=="down" goto :simple
if /i "%ACTION%"=="restart" goto :simple
if /i "%ACTION%"=="status" goto :simple
if /i "%ACTION%"=="ps" goto :simple
if /i "%ACTION%"=="logs" goto :simple
if /i "%ACTION%"=="help" goto :help
if /i "%ACTION%"=="-h" goto :help
if /i "%ACTION%"=="--help" goto :help

echo [docker] ERROR: unknown action "%ACTION%".
echo.
call :usage
set "EXIT_CODE=1"
goto :done

:help
call :usage
goto :done

:simple
call :require_docker
if errorlevel 1 goto :fail
if /i "%ACTION%"=="stop" docker compose down
if /i "%ACTION%"=="down" docker compose down
if /i "%ACTION%"=="restart" docker compose restart
if /i "%ACTION%"=="status" docker compose ps
if /i "%ACTION%"=="ps" docker compose ps
if /i "%ACTION%"=="logs" docker compose logs -f --tail=200
if errorlevel 1 goto :fail
goto :done

:start
call :require_docker
if errorlevel 1 goto :fail

if not exist ".env" (
    copy /y ".env.example" ".env" >nul
    echo [docker] created .env from .env.example
)

rem Settings used by this script (KEY=value lines of .env, without quotes).
call :read_env BIND_ADDRESS 127.0.0.1
call :read_env STUDIO_PORT 8080
call :read_env SKINS_API_PORT 8000
call :read_env WEB_EDITOR_PORT 3001
call :read_env TRANSLATION_ROOT ../server_lang
call :read_env MAPS_DIR ../maps
call :read_env MAPRES_DIR ../data/mapres
call :read_env DISCORD_BOT_TOKEN

rem Directories mounted from the host.
if not exist "%TRANSLATION_ROOT%" (
    mkdir "%TRANSLATION_ROOT%"
    if errorlevel 1 (
        echo [docker] ERROR: cannot create "%TRANSLATION_ROOT%"
        goto :fail
    )
    echo [docker] created "%TRANSLATION_ROOT%"
)
if not exist "%MAPS_DIR%" echo [docker] WARNING: MAPS_DIR="%MAPS_DIR%" does not exist: the studio will not see the maps
if not exist "%MAPRES_DIR%" echo [docker] WARNING: MAPRES_DIR="%MAPRES_DIR%" does not exist: the studio will not see the textures

rem The Discord bridge is part of the stack like the other containers; without
rem a bot token it stays idle.
set "BRIDGE_CFG=tools\discord\bridge.cfg"
set "BRIDGE_EXAMPLE=tools\discord\bridge.cfg.example"
if not exist "%BRIDGE_CFG%" (
    copy /y "%BRIDGE_EXAMPLE%" "%BRIDGE_CFG%" >nul
    echo [docker] created %BRIDGE_CFG% from %BRIDGE_EXAMPLE%
)
call :read_token

set "BRIDGE_STATE=idle - no bot token in %BRIDGE_CFG% or .env"
if defined DISCORD_BOT_TOKEN goto :discord_on
if not defined TOKEN goto :discord_ready
if /i "%TOKEN%"=="YOUR_DISCORD_BOT_TOKEN" goto :discord_ready
if "%TOKEN%"=="...." goto :discord_ready
:discord_on
set "BRIDGE_STATE=started - logs: run_docker_stack.bat logs"
:discord_ready

rem Editor Studio prepares its database on every start: the password of the
rem administrator is printed in its log on the first start.
echo [docker] starting the containers (the first run builds the images and can take a few minutes)...
docker compose up -d --build --wait skins-api editor-studio web-translate-editor
if errorlevel 1 goto :start_failed

rem The bridge is optional: a problem there does not stop the other utilities.
docker compose up -d --no-deps discord-bridge
if errorlevel 1 echo [docker] WARNING: the Discord bridge did not start. Read its log: run_docker_stack.bat logs

set "URL_HOST=localhost"
if defined BIND_ADDRESS if not "%BIND_ADDRESS%"=="" if /i not "%BIND_ADDRESS%"=="127.0.0.1" if /i not "%BIND_ADDRESS%"=="0.0.0.0" if not "%BIND_ADDRESS%"=="::" set "URL_HOST=%BIND_ADDRESS%"

echo.
echo [docker] Editor Studio:        http://%URL_HOST%:%STUDIO_PORT%/
echo [docker] skins_api:            http://%URL_HOST%:%SKINS_API_PORT%/health
echo [docker] Web translate editor: http://%URL_HOST%:%WEB_EDITOR_PORT%/
echo [docker] Discord bridge:       %BRIDGE_STATE%
echo.
echo [docker] Editor Studio log ^(the password of the administrator is printed on the first start^):
docker compose logs --tail=15 editor-studio

if not defined NO_BROWSER start "" "http://%URL_HOST%:%STUDIO_PORT%/"
goto :done

:start_failed
echo [docker] ERROR: the containers did not start. Check that the ports of .env are free ^(STUDIO_PORT, SKINS_API_PORT, WEB_EDITOR_PORT^).
echo [docker] The state of the containers and the last lines of their logs:
docker compose ps -a
docker compose logs --tail=30
goto :fail

:require_docker
where docker >nul 2>nul
if errorlevel 1 (
    echo [docker] ERROR: docker not found. Install Docker Desktop: https://docs.docker.com/desktop/install/windows-install/
    exit /b 1
)
docker info >nul 2>nul
if errorlevel 1 (
    echo [docker] ERROR: Docker is not running. Start Docker Desktop and run this file again.
    exit /b 1
)
docker compose version >nul 2>nul
if errorlevel 1 (
    echo [docker] ERROR: "docker compose" ^(Compose v2^) not found. Update Docker Desktop.
    exit /b 1
)
exit /b 0

:usage
echo Usage: run_docker_stack.bat [action]
echo.
echo   start (default)   build the images if needed, start every container, wait
echo                     until they are healthy and open Editor Studio in the browser
echo   stop              stop and remove the containers (the data is kept)
echo   restart           restart the containers (the images are not rebuilt)
echo   status            show the containers
echo   logs              follow the logs of every container
echo.
echo Settings: .env next to docker-compose.yml ^(see DOCKER.md^).
exit /b 0

rem Usage: call :read_env NAME [DEFAULT]
rem Sets NAME to the value of the NAME=value line of .env (the last one wins), or to
rem DEFAULT when there is none. A comment (" # ..."), quotes and spaces around the
rem value are removed. The value must not contain "!" (ports, addresses and paths).
rem FOR /F reads .env: empty lines are skipped, the line ending (CRLF or LF) is dropped.
:read_env
setlocal EnableDelayedExpansion
set "V="
set "PREFIX=%~1="
for /f "usebackq delims=" %%L in (".env") do (
    set "LINE=%%L"
    if not "!LINE!"=="!LINE:%PREFIX%!" (
        set "REST=!LINE:*%PREFIX%=!"
        if "!LINE!"=="!PREFIX!!REST!" set "V=!REST!"
    )
)
if not defined V set "V=%~2"
if not defined V goto :read_env_end
if not "!V:#=!"=="!V!" call :read_env_comment
:read_env_ltrim
if "!V:~0,1!"==" " set "V=!V:~1!" & goto :read_env_ltrim
:read_env_rtrim
if "!V:~-1!"==" " set "V=!V:~0,-1!" & goto :read_env_rtrim
set "V=!V:"=!"
:read_env_end
endlocal & set "%~1=%V%"
exit /b 0

rem Usage: call :read_env_comment   (V = value, may contain " # comment")
:read_env_comment
set "T=!V!"
set "KEEP="
:read_env_comment_loop
if "!T:~0,2!"==" #" goto :read_env_comment_end
if "!T:~0,1!"=="" goto :read_env_comment_end
set "KEEP=!KEEP!!T:~0,1!"
set "T=!T:~1!"
goto :read_env_comment_loop
:read_env_comment_end
set "V=!KEEP!"
exit /b 0

rem Usage: call :read_token
rem Sets TOKEN to the value of the first "token = ..." line of bridge.cfg.
:read_token
setlocal EnableDelayedExpansion
set "TOKEN="
for /f "usebackq tokens=1,* delims== " %%A in ("%BRIDGE_CFG%") do (
    if /i "%%A"=="token" if not defined TOKEN call :read_token_take "%%B"
)
endlocal & set "TOKEN=%TOKEN%"
exit /b 0

:read_token_take
set "T=%~1"
if not defined T exit /b 0
:read_token_take_ltrim
if "!T:~0,1!"==" " set "T=!T:~1!" & goto :read_token_take_ltrim
:read_token_take_rtrim
if "!T:~-1!"==" " set "T=!T:~0,-1!" & goto :read_token_take_rtrim
set "T=!T:"=!"
set "TOKEN=!T!"
exit /b 0

:fail
set "EXIT_CODE=1"

:done
if defined PUSHED popd
if defined PAUSE_ON_EXIT pause
exit /b %EXIT_CODE%
