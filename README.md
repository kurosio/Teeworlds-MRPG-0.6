# Teeworlds MRPG 0.6

This repository contains the **server-only** MRPG modification based on Teeworlds 0.6/DDNet. It is not the upstream `teeworlds/teeworlds` repository: use this repository URL when cloning and use the `mmoteeworlds_srv` executable for the game server. Cross-server synchronization is provided by the separate `mmoteeworlds_relay` executable.

Development is currently infrequent. The project is not frozen, but this repository does not promise compatibility with every current Teeworlds client or operating-system release. The build configuration currently supports Linux and Windows; macOS configuration is explicitly rejected by CMake. The old upstream client, CircleCI/AppVeyor badges, and instructions for building the client have been removed because they do not describe this fork.

## Clone

The `libraries` submodule is required. Initialize it when cloning, or update submodules after an existing clone:

```sh
git clone --recurse-submodules https://github.com/kurosio/Teeworlds-MRPG-0.6.git
cd Teeworlds-MRPG-0.6

# For an existing checkout:
git submodule update --init --recursive
```

## Build on Linux

Requirements: CMake 3.16 or newer, a C/C++ compiler and build tools, Git, Python 3, MariaDB Connector/C development files, SQLite development files for the Editor Studio API, and libcurl development files. OpenSSL development files are optional (they enable TLS support where configured). On Debian/Ubuntu:

```sh
sudo apt update
sudo apt install build-essential cmake git python3 libmariadb-dev libsqlite3-dev libcurl4-openssl-dev libssl-dev
```

Configure and build the server:

```sh
cmake -S . -B build -DSERVER_COMPILE=ON
cmake --build build --target mmoteeworlds_srv --parallel
```

The executable is `build/mmoteeworlds_srv` (or `build/mmoteeworlds_srv.exe` on Windows). The build does not start the server. To build the optional relay separately, use `cmake --build build --target mmoteeworlds_relay --parallel`.

The server uses both MariaDB Connector/C and Connector/C++. The pinned
`libraries` submodule supplies the C++ connector when it is missing from the
system. A separate checkout of the libraries' main branch can have different
contents.

## Build on Windows x64

Install the Desktop development with C++ workload, Python 3 and the pinned
submodule. The bundled Connector/C++ uses the MSVC ABI.

Generate a solution with the generator for your installed Visual Studio version.
For Visual Studio 2026, use CMake 4.2 or newer.

```powershell
cmake -S . -B build-vs2026 -G "Visual Studio 18 2026" -A x64 -DSERVER_COMPILE=ON
cmake --build build-vs2026 --config Release --target mmoteeworlds_srv --parallel
```

For Visual Studio 2022, select its generator and a separate build directory.

```powershell
cmake -S . -B build-vs2022 -G "Visual Studio 17 2022" -A x64 -DSERVER_COMPILE=ON
cmake --build build-vs2022 --config Release --target mmoteeworlds_srv --parallel
```

Open the generated solution with `cmake --open build-vs2026` or
`cmake --open build-vs2022`. Both commands open `mmoteeworlds.sln` from the
respective build directory. The
`Server` folder in Solution Explorer contains `mmoteeworlds_srv` and
`mmoteeworlds_relay`. A new solution selects the server as the startup project.

The executable and bundled runtime DLLs are in the build directory's `Release`
subdirectory. CMake copies the configuration and game data to the build
directory itself, which is also the server's debugger working directory. To run tests
on either platform with GoogleTest available, build the `testrunner` target
first and run `ctest -C Release --output-on-failure` from the build directory.

## Server setup

1. Set up MariaDB in this order, as described in [docs/mariadb.md](docs/mariadb.md): install MariaDB (10.6 or newer, 11.4 LTS recommended), apply the game-server `60-mrpg.cnf`, create the schemas and accounts, import `mrpg_shared.sql` and `mrpg_local.sql`, then configure both endpoints in `autoexec_server.cfg` — `sv_sql_*` for the remote shared database and `sv_sql_local_*` for this server's local database. Both are required; the server refuses to start without them. In production `mrpg_shared` lives on the central server, which is set up with the recommendations of the [Teeworlds-MRPG-0.6-Web README, section 3](https://github.com/kurosio/Teeworlds-MRPG-0.6-Web#3-mariadb-for-the-game-database).
2. Review `autoexec_server.cfg`. It is an example configuration, **not a production-ready secure configuration**: change the RCON passwords, database credentials, server name, map, and other values for your deployment. Do not expose database or RCON passwords in public repositories or logs.
3. Place the required game data and map files in the paths expected by `storage.cfg`. The default server configuration uses `maps/main.map`.
4. Start the server from its deployment directory so that it can find its configuration, data, and maps. The server reads `autoexec_server.cfg` and accepts console command lines as command-line arguments; it does not use the relay's `-f <config>` option.

For optional cross-server event synchronization, build and configure `mmoteeworlds_relay` and set the `sv_sync_*` options on each game server. Read [docs/server_sync.md](docs/server_sync.md) before enabling it. Synchronization is disabled by default.

## Project documentation

- [MariaDB setup and schema layout](docs/mariadb.md)
- [Cross-server synchronization relay](docs/server_sync.md)
- [Asynchronous database API and two-endpoint routing](docs/database.md)
- [Multiworld map notes](maps/README.md)
- [Translations](server_lang/README.txt)

## Web utilities (Editor Studio)

The web utilities — Editor Studio (the scenario, quest, item, mob and other web editors), the AI/MCP API, the Docker tooling (`tools.sh`), the Discord bridge and the translation editor — live in the separate [Teeworlds-MRPG-0.6-Web](https://github.com/kurosio/Teeworlds-MRPG-0.6-Web) repository. They are an important part of the game: scenario authors and administrators use them to create content and to run the server's supporting services. They are developed and deployed independently of the game server.

## License and history

This project is distributed under the terms in [license.txt](license.txt). The code is derived from Teeworlds; see the license file for the applicable copyright and license notices.

### Automatic crash diagnostics

`deploy.sh` creates launcher scripts for the server and relay. When a process
exits with a nonzero status, its launcher runs `collect_debug.sh` before exiting,
after which systemd can restart the service. Failures in `deploy.sh` also trigger
diagnostic collection. Normal exits and an ordinary `systemctl stop` are not
considered crashes. To enable this for an existing service after updating the
files, run `./deploy.sh bootstrap`. This recreates the launcher scripts and
stops existing processes, so run it during a maintenance window.

Each report is created in its own `$LOG_DIR/crashes/YYYY-MM-DD_HH-MM-SS`
directory (default: `/root/mmorpg/mmoteeworlds/crashes/`). A numeric suffix is
added when timestamps collide. Set `DEBUG_BUNDLE_ROOT` when running bootstrap
to change the location. The service user must have write access to that
directory. Collection runs with the service user's permissions; unavailable
information is noted in the report.

`00_summary.txt` identifies the component and exit status; `09_checks.txt`
contains checks, `10_errors.txt` contains extracted errors, `04_services.txt`
contains service status, and `03_build.txt` contains build information. The
report includes logs and available system, process, GDB, and ASan information.
A backtrace requires GDB and preferably a Debug build; without them, diagnostics
are limited. The build log is `$BUILD_DIR/deploy_build.log`. Collection itself
does not start or modify the server.

For manual collection, run `./deploy.sh diagnostics --quick` or
`./collect_debug.sh --tar`. `./deploy.sh --debug build debug` runs a Debug
build with automatic diagnostics on failure. To disable automatic collection
for a particular deploy invocation, set `DEPLOY_COLLECT_ON_FAIL=0`.
Collection is not guaranteed if the launcher is killed with SIGKILL, the disk
fails, or the directory or script is inaccessible. Secret redaction is
best-effort: logs, arguments, and backtraces may contain personal data or
passwords. Directories are created with restricted permissions; review reports
before sharing them with third parties.

## Economy and combat tuning

See [Настройка экономики и боя](docs/tuning.md) for the shared database migration, runtime commands and Editor Studio previews.
