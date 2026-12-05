# tools

Three services that work together:

| service | what it does | runs on |
| --- | --- | --- |
| `skins_api/` | renders the Teeworlds skins used as Discord avatars | Python (FastAPI + uvicorn) |
| `web-translate-editor/` | web editor for the `server_lang` files | Node.js |
| `discord/` | chat and announcements between the game servers and Discord | Python (discord.py) |

## Docker

The three services and Editor Studio run in Docker: Python, Node.js and PHP are not needed on
the machine, only Docker and Compose v2.

Ubuntu — `deploy.sh` in the root of the repository installs the systemd service
`mmoteeworlds-tools`, adds it to autostart, builds the images and starts the stack:

```bash
sudo ./deploy.sh service tools install
sudo ./deploy.sh service tools doctor     # checks the whole stack and says what to fix
sudo systemctl status mmoteeworlds-tools
```

Windows — `run_docker_stack.bat` in `web-tools`:

```bat
cd ..
run_docker_stack.bat
```

The settings are in `web-tools/.env` (created from `.env.example` on the first run). Everything
else — images, ports, the database of Editor Studio, the Discord bridge — is described in
[`../DOCKER.md`](../DOCKER.md).

## Without Docker (Windows)

`run_bridge_stack.bat` starts the three services directly. Requirements:

- Python 3.8 or newer with `venv`
- Node.js 20.19 or newer (the editor is built with Vite 7) — <https://nodejs.org/>
- the config of the discord bridge: `discord/bridge.cfg`
  (copy `discord/bridge.cfg.example` and fill in the token, the Econ passwords and the channels)

```bat
run_bridge_stack.bat
```

The wrapper calls `run_bridge_stack.mjs`. Both launchers — `run_bridge_stack.mjs` and
`web-translate-editor/web-editor-control.mjs` — use the helpers in `lib/launcher-utils.mjs`
(Node.js built-ins only), so that file has to stay next to them. The launcher

1. stops the services of an earlier start;
2. creates `.venv` and installs the `requires.txt` of `skins_api` and `discord`
   (`set SKIP_INSTALL=1` skips this step);
3. checks the config of the discord bridge before anything is started;
4. starts `skins_api` and waits until it answers;
5. starts the web editor (`npm install` and `npm run build` on the first start), waits until it
   answers and checks that it is bound to the requested address;
6. starts the discord bridge and waits for it.

`Ctrl+C` stops the three services. From another terminal:

```bat
run_bridge_stack.bat stop
run_bridge_stack.bat status
```

Logs are written next to the launcher: `skins_api.log`, `discord_bridge.log`,
`web_translate_editor.log` and `web-translate-editor/web-editor.log`.
The pid files are in `.run/`.

### Settings

Environment variables (`set BRIDGE_HOST=127.0.0.1` before `run_bridge_stack.bat`):

| variable | default | meaning |
| --- | --- | --- |
| `BRIDGE_HOST` | `192.124.189.87`, on other machines `127.0.0.1` | address `skins_api` binds to |
| `BRIDGE_PORT` | `8000` | port of `skins_api` |
| `BRIDGE_HEALTH_HOST` | `BRIDGE_HOST` | address used by the health checks |
| `BRIDGE_PUBLIC_HOST` | first network address | address printed for remote access |
| `WEB_EDITOR_TRANSLATE_HOST` | `0.0.0.0` | address the web editor binds to |
| `WEB_EDITOR_TRANSLATE_PORT` | `3001` | port of the web editor (the next free port is used when it is busy) |
| `WEB_EDITOR_TRANSLATE_WAIT` | `300` | seconds the editor may take on the first start |
| `TRANSLATION_ROOT` | `/root/mmorpg/server_lang` when it exists, otherwise `<repo>/server_lang` | directory with the language files |
| `SKIP_INSTALL` | `0` | `1` = do not run `pip install` |
| `VENV_DIR` | `<tools>/.venv` | virtualenv of the Python services |
| `RUN_DIR` | `<tools>/.run` | pid files |
| `SKINS_LOG_FILE`, `DISCORD_LOG_FILE`, `WEB_EDITOR_TRANSLATE_LOG_FILE` | see above | log files |
| `DISCORD_BRIDGE_CONFIG` | `discord/bridge.cfg` | config of the discord bridge |

### Run one service alone

```bat
skins_api\run_win.bat
web-translate-editor\start-web-editor.cmd start
cd discord && ..\.venv\Scripts\python main.py
```

The web editor can also be controlled with npm from its directory:
`npm run web`, `npm run web:stop`, `npm run web:restart`, `npm run web:logs`, `npm run dev:full`.
