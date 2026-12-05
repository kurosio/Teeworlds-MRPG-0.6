# Utilities in Docker

Every utility of the repository — Editor Studio and everything in `web-tools/tools` — is packed
into one stack: `docker-compose.yml`.

| Ubuntu | Windows |
| --- | --- |
| `sudo ./deploy.sh service tools install` creates the systemd service `mmoteeworlds-tools`, enables autostart, builds the images and starts the stack | double-click `web-tools\run_docker_stack.bat` |

| service | what it is | port on the machine | data |
| --- | --- | --- | --- |
| `editor-studio` | the studio (PHP + Apache) | `8080` | `editor-studio/data`, `editor-studio/scenarios`, `maps`, `data/mapres` |
| `skins-api` | skin rendering (FastAPI) | `8000` | volume `skins-cache` |
| `web-translate-editor` | translation editor (Node.js) | `3001` | `server_lang` |
| `discord-bridge` | Discord ↔ game servers bridge | — | `tools/discord/bridge.cfg`, volume `discord-state` |

Only Docker and Compose v2 (2.17 or newer) are needed. Python, Node.js, PHP, `git` and `cmake`
are not required on the machine.

- Ubuntu/Debian: `sudo apt install docker.io docker-compose-v2`. If your release has no
  `docker-compose-v2`, install Docker CE as described in the
  [Docker instructions](https://docs.docker.com/engine/install/ubuntu/).
  `deploy.sh` can install Docker CE and Compose v2 from the official Docker repository itself:
  `sudo env INSTALL_DOCKER=1 ./deploy.sh service tools install` (an interactive run asks first).
  To run `docker` without `sudo`: `sudo usermod -aG docker "$USER"`, then log in again.
  The utilities service itself does not need the `docker` group — it runs as `root` (`SERVICE_USER`).
- Windows: [Docker Desktop](https://docs.docker.com/desktop/install/windows-install/).

## Quick start

### Ubuntu

```bash
cd /path/to/repository
sudo ./deploy.sh service tools install
```

The command works from any directory that holds `deploy.sh` next to `web-tools/`; it needs
neither `git` nor `cmake`.

One run:

1. creates `web-tools/.env` from `.env.example` and `web-tools/tools/discord/bridge.cfg`
   from `bridge.cfg.example` when they are missing;
2. writes the uid/gid of the owner of `web-tools` into `.env` — the containers write into the
   host directories as that user;
3. stops the native utility processes of an earlier installation (uvicorn, the bridge, the
   translation editor) and removes the old launcher `run_mmoteeworlds_tools.sh` if an earlier
   version of `deploy.sh` left it behind;
4. creates `/etc/systemd/system/mmoteeworlds-tools.service` and enables autostart
   (`systemctl enable`);
5. builds the images and starts the service; the studio prepares its own database when its
   container starts;
6. prints the addresses of the utilities and the studio administrator password if this run
   generated one.

If something did not start, `deploy.sh` prints the diagnostics at once: the service status,
the journal and the state of the containers.

Management:

```bash
sudo ./deploy.sh service tools doctor        # check the whole stack and learn what to fix
sudo ./deploy.sh service tools status        # service status
sudo ./deploy.sh service tools logs          # journal of the service and of the containers
sudo ./deploy.sh service tools build         # rebuild the images and restart
sudo ./deploy.sh service tools install       # recreate the service, rebuild the images and start
sudo systemctl start mmoteeworlds-tools      # stop | restart | status
```

`service tools doctor` checks Docker and Compose, `.env` and `bridge.cfg`, directory permissions,
the unit and autostart, the state and health of every container, the studio administrator
password, the reachability of the game database and of the console of the game servers (Econ)
for the bridge. Every problem is marked `[FAIL]` or `[WARN]` together with what to do.

- `stop` runs `docker compose down`: the containers are removed, the data (directories and
  volumes) stays.
- After a reboot the service starts by itself — it runs after `docker.service`.
- `deploy.sh build` (update and build of the game) also rebuilds the utility images and restarts
  the service.
- If Docker is not installed, `deploy.sh` prints a warning and leaves the utilities service
  alone; the game is updated as usual.
- The Discord bridge does not hold back the other utilities: if it fails to start, the service
  stays active and `doctor` reports it.

The studio administrator password after the first start:

```bash
sudo ./deploy.sh service tools logs
```

### Windows

Double-click `web-tools\run_docker_stack.bat`. One run:

1. creates `.env` and `bridge.cfg` from the examples;
2. builds the images when they are missing or out of date;
3. starts the containers and waits until they are healthy;
4. prints the last lines of the studio log (the administrator password is there on the first run);
5. opens the studio in the browser (`set NO_BROWSER=1` skips this).

Afterwards: `stop`, `restart`, `status`, `logs`.

## Settings: `.env`

The file `web-tools/.env` is created on the first run. Format: `KEY=value`, without quotes.

- Ports, paths and studio parameters are applied by a restart:
  `sudo systemctl restart mmoteeworlds-tools`.
- `VITE_ADMIN_*` are baked into the build of the translation editor: after changing them run
  `sudo ./deploy.sh service tools build` (Windows: `run_docker_stack.bat start`).

| key | default | meaning |
| --- | --- | --- |
| `BIND_ADDRESS` | `127.0.0.1` | address the ports are published on: `127.0.0.1` — this machine only, `0.0.0.0` — the whole network |
| `STUDIO_PORT`, `SKINS_API_PORT`, `WEB_EDITOR_PORT` | `8080`, `8000`, `3001` | ports on the machine |
| `EDITOR_DB_HOST` | `host.docker.internal` | host of the game MySQL/MariaDB database |
| `EDITOR_DB_PORT`, `EDITOR_DB_NAME`, `EDITOR_DB_USER`, `EDITOR_DB_PASSWORD` | `3306`, `mrpg_shared`, `mrpg_user`, empty | access to the game database |
| `EDITOR_ADMIN_USER` | `admin` | login of the studio administrator |
| `EDITOR_STUDIO_INIT` | `1` | `1` — the studio prepares its database on every container start; `0` — leave the database alone |
| `EDITOR_ALLOW_REMOTE` | `1` | `1` — apply `EDITOR_ALLOWED_IPS`; `0` — leave the network rules in the studio database alone |
| `EDITOR_ALLOWED_IPS` | `127.0.0.1,::1,172.16.0.0/12,10.0.0.0/8,192.168.0.0/16` | networks the studio API is open to |
| `EDITOR_SKINS_API` | `/skins-api/render?` | address of `skins_api` for the browser |
| `MAPS_DIR`, `MAPRES_DIR` | `../maps`, `../data/mapres` | directories of maps and textures (paths on the machine) |
| `EDITOR_STUDIO_TRUSTED_PROXIES` | empty | trusted reverse proxies in front of the studio (CIDR, comma-separated) |
| `PHP_MEMORY_LIMIT`, `PHP_UPLOAD_MAX_FILESIZE`, `PHP_POST_MAX_SIZE`, `PHP_MAX_EXECUTION_TIME` | empty | PHP limits; empty — the values of `apache-config.conf` |
| `TRANSLATION_ROOT` | `../server_lang` | the `server_lang` directory |
| `VITE_ADMIN_USERNAME`, `VITE_ADMIN_PASSWORD_HASH` | `admin`, SHA-256 of `admin` | access to the translation editor (baked into the build) |
| `HOST_UID`, `HOST_GID` | owner of `web-tools` | uid/gid of the translation editor (filled in by `deploy.sh`) |
| `EDITOR_STUDIO_UID`, `EDITOR_STUDIO_GID` | owner of `web-tools` | uid/gid of the Apache worker (filled in by `deploy.sh`) |
| `DISCORD_BOT_TOKEN`, `ECON_PASSWORD` | empty | bot token and econ password instead of `bridge.cfg` |
| `SKINS_PUBLIC_URL` | empty | public address of `skins_api` for Discord avatars, for example `http://203.0.113.10:8000/render` |

The studio administrator password is not stored in `.env`: it is generated on the first start.
Change it in the studio settings or with this command (from the `web-tools` directory):

```bash
docker compose exec editor-studio php tools/init-db.php --password=NEW_PASSWORD
```

## Database

The studio connects to the game MySQL/MariaDB database. **Inside a container `127.0.0.1` is the
container itself**, so the database host is set explicitly: `EDITOR_DB_HOST=host.docker.internal`
(the database on this machine) or the address of the database in the network.

- Windows and macOS (Docker Desktop): `host.docker.internal` works out of the box, including for
  a database on `localhost`.
- Linux: the database must accept connections from the addresses of the Docker network. For
  MariaDB on the same machine:

  ```ini
  # /etc/mysql/mariadb.conf.d/50-server.cnf
  bind-address = 0.0.0.0
  ```

  ```sql
  GRANT ALL PRIVILEGES ON mrpg_shared.* TO 'mrpg_user'@'172.%' IDENTIFIED BY 'password';
  FLUSH PRIVILEGES;
  ```

  ```bash
  sudo ufw allow from 172.16.0.0/12 to any port 3306   # if the firewall is enabled
  ```

  Then restart MariaDB and the utilities service. To check the connection use
  **Settings → Test connection** in the studio.

## Discord bridge

The bridge container starts together with the stack. Until a bot token is set it waits and does
nothing (its log explains how to set the token); the other utilities keep working.

The token is set in `web-tools/tools/discord/bridge.cfg` (`[discord] token`) or in
`DISCORD_BOT_TOKEN` in `.env`. After changing it restart the service:
`sudo systemctl restart mmoteeworlds-tools`.

Inside the container `127.0.0.1` is the container itself, so in `bridge.cfg`:

- `host = host.docker.internal` in the `[econ]` section (or `econ_host` of a single server) when
  the game server runs on this machine. The game server must then listen on more than
  `localhost` (`ec_bindaddr` in `autoexec_server.cfg`), otherwise the container cannot reach
  its console;
- `SKINS_PUBLIC_URL` in `.env` (or `skin_api_url` in the `[bridge]` section) — the public
  address of `skins_api` (for example `http://<ip>:8000/render`): Discord downloads the avatars
  itself and cannot reach an address of the local network.

Log: `sudo ./deploy.sh service tools logs`. The lists of muted players are stored in the volume
`discord-state`. To check the settings and the reachability of the game server consoles run
`sudo ./deploy.sh service tools doctor`.

## skins_api in the studio

By default the studio serves skins through its own proxy: `EDITOR_SKINS_API=/skins-api/render?`.
An address from the site root works on any port, and the **Check** button in the studio
settings passes as well. The variant `http://localhost:8000/render?` (direct) works in the
browser, but the test in the settings cannot see it.

## Network and security

- The ports are published on `127.0.0.1` — the stack is not reachable from outside. For access
  from the network set `BIND_ADDRESS=0.0.0.0` and restrict `EDITOR_ALLOWED_IPS` to your own
  addresses.
- The studio API cannot detect "localhost" inside the container: the request arrives from the
  gateway of the Docker network. The rule "localhost only" is therefore replaced with the list
  `EDITOR_ALLOWED_IPS` (the administrator password is required in any case).
  `EDITOR_ALLOW_REMOTE=0` disables this replacement.
- The translation editor is open with the login `admin` and the password `admin` by default.
  Before publishing it to the network set `VITE_ADMIN_USERNAME` and `VITE_ADMIN_PASSWORD_HASH`
  in `.env` (`echo -n "your_password" | sha256sum`) and run
  `sudo ./deploy.sh service tools build`.
- `.env` holds the database password and the bot token — the file is not committed
  (`.gitignore`); on Linux `deploy.sh` sets its mode to `600`.

## File permissions (Linux)

The studio and the translation editor write into directories of the machine, so `deploy.sh`
writes the uid/gid of the owner of `web-tools` into `.env`: `HOST_UID`, `HOST_GID` (translation
editor) and `EDITOR_STUDIO_UID`, `EDITOR_STUDIO_GID` (Apache worker of the studio). The files
stay yours.

If the project belongs to `root`, the studio stays on uid 33 (`www-data` — Apache does not run
as root) and the directories `editor-studio/data`, `editor-studio/scenarios` and `maps` get the
owner `33:33`. To disable this:
`sudo env TOOLS_FIX_PERMISSIONS=0 ./deploy.sh service tools install`.

To set other uid/gid: `sudo env TOOLS_UID=1000 TOOLS_GID=1000 ./deploy.sh service tools install`,
or write the values into `.env` by hand. If a directory is not writable, the studio container
writes about it in its log and stops: `sudo ./deploy.sh service tools logs`.

## Studio SSH keys

The tab `System → SSH servers` runs commands on the game servers over SSH. The key is created
by hand:

```bash
mkdir -p web-tools/editor-studio/ssh-keys
ssh-keygen -t ed25519 -N "" -f web-tools/editor-studio/ssh-keys/editor_studio_ed25519
```

To make the key visible to the studio:

1. uncomment the line `./editor-studio/ssh-keys:/run/editor-ssh-keys:ro` in
   `docker-compose.yml`;
2. restart the service;
3. enter the path inside the container in the settings of the server:
   `/run/editor-ssh-keys/editor_studio_ed25519`.

## Running without deploy.sh

```bash
cd web-tools
cp .env.example .env
cp tools/discord/bridge.cfg.example tools/discord/bridge.cfg
docker compose up -d --build --wait                        # the studio prepares its own database
docker compose logs editor-studio                          # administrator password on the first run
docker compose down                                        # stop everything
```

The Discord bridge is part of the stack like the others: without a token it waits and does
nothing.

## Where the data lives

| data | where |
| --- | --- |
| studio database, guests, requests | `web-tools/editor-studio/data/` (`editor-studio.sqlite`) |
| scenarios | `web-tools/editor-studio/scenarios/` |
| maps (read and write), textures (read only) | `MAPS_DIR`, `MAPRES_DIR` |
| skin cache | volume `teeworlds-tools_skins-cache` |
| bridge config and state | `web-tools/tools/discord/bridge.cfg`, volume `teeworlds-tools_discord-state` |
| translations | `TRANSLATION_ROOT` |

Docker volumes: `docker volume ls | grep teeworlds-tools`. Complete removal together with the
data: `docker compose down -v`.

## Troubleshooting

The first step is always the same: `sudo ./deploy.sh service tools doctor` — it shows what
exactly is broken.

| symptom | what to do |
| --- | --- |
| `mmoteeworlds-tools.service` not found | `sudo ./deploy.sh service tools install` |
| the service does not start | `sudo ./deploy.sh service tools doctor`, then `sudo ./deploy.sh service tools logs` |
| a port is busy | change `STUDIO_PORT`, `SKINS_API_PORT`, `WEB_EDITOR_PORT` in `.env` and restart the service; `deploy.sh` warns about a busy port in advance |
| `… is not writable by www-data` in the studio log | see "File permissions"; restart the service through `deploy.sh` |
| the studio does not start, the log shows a database preparation error | the container makes three attempts and stops; fix the permissions of `editor-studio/data` and run `sudo ./deploy.sh service tools install` |
| `The editor API is available from localhost only` | `EDITOR_ALLOW_REMOTE=1`, the needed networks in `EDITOR_ALLOWED_IPS`, then restart the service |
| `Could not connect: …` in the studio | see "Database"; check `EDITOR_DB_*` |
| 503 on `/skins-api/…` | the `skins-api` container is not running: `sudo ./deploy.sh service tools doctor` |
| the bridge does not connect to the game server | `econ_host = host.docker.internal` and `ec_bindaddr` not `localhost`; check with `doctor` |
| the bridge does nothing | no bot token in `bridge.cfg`; see "Discord bridge" |
| the bridge restarts all the time | invalid `bridge.cfg` or token: the container makes three attempts and stops, the reason is in its log |

## Without Docker

A native run without containers remains only on Windows and is described in `tools/README.md`:
`tools/run_bridge_stack.bat`, `tools/web-translate-editor/start-web-editor.cmd`,
`tools/skins_api/run_win.bat`. The studio image separately: `editor-studio/Dockerfile`
(examples: `editor-studio/docker-compose.example.yml`,
`editor-studio/deploy/docker-compose.production.yml`).
