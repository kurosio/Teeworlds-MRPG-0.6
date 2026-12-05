# Server-side translation loading/saving

The browser cannot read or write `/root/mmorpg/server_lang` directly. This project includes a Node.js server that serves both:

- the built Vite frontend from `dist/`
- the API for reading/writing translation files from `TRANSLATION_ROOT`

## Docker (Ubuntu and Windows)

The editor runs in the Docker stack of the utilities — see [`../../DOCKER.md`](../../DOCKER.md):
`deploy.sh` (systemd service `mmoteeworlds-tools`) on Ubuntu, `run_docker_stack.bat` on Windows.
The container needs neither Node.js nor a build on the machine.

## Fast start without Docker (Windows)

From the project directory (Node.js 20.19 or newer is required):

```bat
start-web-editor.cmd start
```

`start-web-editor.cmd` is a thin wrapper around `web-editor-control.mjs`. The script imports the
shared launcher helpers from `../lib/launcher-utils.mjs`, so it has to stay inside `web-tools/tools`.
The script will:

1. install npm dependencies if `node_modules` is missing;
2. build the frontend if `dist` is missing;
3. start the Node server in the background;
4. bind to `0.0.0.0`, so the editor is reachable from another machine;
5. use port `3001`, or the next free port if `3001` is already busy.

`TRANSLATION_ROOT` defaults to `/root/mmorpg/server_lang` when that directory exists and to
`server_lang` in the root of the repository otherwise.

Useful commands:

```bat
start-web-editor.cmd status
start-web-editor.cmd logs
start-web-editor.cmd restart
start-web-editor.cmd stop
```

The same commands exist as npm scripts: `npm run web`, `npm run web:stop`, `npm run web:restart`
and `npm run web:logs`.

Custom port and bind host:

```bat
set HOST=0.0.0.0
set PORT=3010
set TRANSLATION_ROOT=C:\teeworlds\server_lang
start-web-editor.cmd start
```

Open in browser:

```txt
http://YOUR_SERVER_IP:3001
```

If the script selected another port because `3001` was busy, use the port printed by the script.

## Manual production start

```bash
npm install
npm run build
HOST=0.0.0.0 PORT=3001 TRANSLATION_ROOT=/root/mmorpg/server_lang npm run start
```

On Windows (`cmd`):

```bat
npm install
npm run build
set HOST=0.0.0.0
set PORT=3001
set TRANSLATION_ROOT=C:\teeworlds\server_lang
npm run start
```

For development, `npm run dev:full` starts the API server and the Vite dev server together
(the Vite server proxies `/api` to port `3001`).

Do not use `npm run preview` for this workflow. `vite preview` does not provide `/api/translations`.

## Fix for `EADDRINUSE :::3001`

`EADDRINUSE` means another process already listens on port `3001`.

Use one of these options:

```bash
PORT=3002 TRANSLATION_ROOT=/root/mmorpg/server_lang npm run start
```

or use the fast-start script on Windows, which automatically selects the next free port:

```bat
set TRANSLATION_ROOT=C:\teeworlds\server_lang
start-web-editor.cmd start
```

To find the old process:

```bash
ss -ltnp | grep ':3001'
```

```bat
netstat -ano | findstr :3001
```

Then stop it if needed (`npm run web:stop` stops the editor started by the script).

## Firewall / remote access

The server binds to `0.0.0.0` by default. If you cannot open the editor remotely, open the selected port in your firewall or hosting panel.

Examples:

```bash
ufw allow 3001/tcp
```

or, if the script selected `3002`:

```bash
ufw allow 3002/tcp
```

## API

- `GET /api/health` checks the server.
- `GET /api/translations` loads `index.json` and all listed `*.txt` files.
- `POST /api/translations/:file` saves one translation file, for example `ru.txt`.

The backend only allows safe file names: letters, digits, `_`, and `-`.
