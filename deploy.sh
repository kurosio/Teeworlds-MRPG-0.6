#!/usr/bin/env bash
# Deploy script of the MMO Tee Worlds server.
#
#   game server, relay, replication guard   native binaries, systemd units
#                                            mmoteeworlds-server / -relay / -replication-guard
#   every utility (Editor Studio, skins_api, Discord bridge, translation
#   editor)                                 Docker Compose (web-tools/docker-compose.yml),
#                                            systemd unit mmoteeworlds-tools, autostart
#
# Utilities on Ubuntu:
#   sudo ./deploy.sh service tools install   create the unit, enable it, build the images, start
#   sudo ./deploy.sh service tools doctor    check the whole stack and explain what to fix
#   sudo ./deploy.sh service tools logs      journal of the service and of the containers
#   sudo ./deploy.sh service tools <start|stop|restart|status|build>
#
# Contents
#    1. Configuration              every variable can be overridden from the environment
#    2. Common helpers             log/warn/die, run_sudo, validation, config summary
#    3. Dependency checks          what the chosen command needs
#    4. Bootstrap                  native launcher scripts, logrotate, runtime files
#    5. Tools stack (Docker)       .env, bridge.cfg, permissions, images, unit, doctor
#    6. Systemd units              server, relay, replication guard
#    7. Service lifecycle          relay and tools: create with autostart, or rebuild and restart
#    8. Build cleanup              9. Git              10. Build helpers
#   11. Debug / test helpers       12. Service management   13. Debug process management
#   14. CLI                        15. Menu             16. Main entry point
set -Eeuo pipefail

export LANG=C
export LC_ALL=C

# ============================================================
# 1. Configuration
# ============================================================
# Directory where this script lives — all artifacts are deployed here.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Directory of the repository: the directory of this script when it holds the
# repository (a git clone, or a copy with web-tools/), otherwise the path of
# the production server. PROJECT_DIR from the environment always wins.
PROJECT_DIR="${PROJECT_DIR:-}"
if [[ -z "$PROJECT_DIR" ]]; then
    if [[ -d "$SCRIPT_DIR/.git" || -f "$SCRIPT_DIR/web-tools/docker-compose.yml" ]]; then
        PROJECT_DIR="$SCRIPT_DIR"
    else
        PROJECT_DIR="/root/Teeworlds-MRPG-0.6"
    fi
fi
BUILD_DIR="${BUILD_DIR:-$PROJECT_DIR/build}"

EXECUTABLE_NAME="${EXECUTABLE_NAME:-mmoteeworlds_srv}"
TESTRUNNER_NAME="${TESTRUNNER_NAME:-testrunner}"
RELAY_EXECUTABLE_NAME="${RELAY_EXECUTABLE_NAME:-mmoteeworlds_relay}"

EXECUTABLE_IN_BUILD_DIR="${EXECUTABLE_IN_BUILD_DIR:-$BUILD_DIR/$EXECUTABLE_NAME}"
TESTRUNNER_IN_BUILD_DIR="${TESTRUNNER_IN_BUILD_DIR:-$BUILD_DIR/$TESTRUNNER_NAME}"
RELAY_IN_BUILD_DIR="${RELAY_IN_BUILD_DIR:-$BUILD_DIR/$RELAY_EXECUTABLE_NAME}"

DEPLOY_EXECUTABLE="${DEPLOY_EXECUTABLE:-$SCRIPT_DIR/$EXECUTABLE_NAME}"
DEPLOY_TESTRUNNER="${DEPLOY_TESTRUNNER:-$SCRIPT_DIR/$TESTRUNNER_NAME}"
DEPLOY_RELAY_EXECUTABLE="${DEPLOY_RELAY_EXECUTABLE:-$SCRIPT_DIR/$RELAY_EXECUTABLE_NAME}"

SERVER_SERVICE_NAME="${SERVER_SERVICE_NAME:-mmoteeworlds-server.service}"
TOOLS_SERVICE_NAME="${TOOLS_SERVICE_NAME:-mmoteeworlds-tools.service}"
GUARD_SERVICE_NAME="${GUARD_SERVICE_NAME:-mmoteeworlds-replication-guard.service}"
GUARD_UNIT_PATH="${GUARD_UNIT_PATH:-/etc/systemd/system/$GUARD_SERVICE_NAME}"
GUARD_SCRIPT="$PROJECT_DIR/other/sql_bridge/replication_guard.sh"
RELAY_SERVICE_NAME="${RELAY_SERVICE_NAME:-mmoteeworlds-relay.service}"
SERVER_SERVICE_UNIT_PATH="${SERVER_SERVICE_UNIT_PATH:-/etc/systemd/system/$SERVER_SERVICE_NAME}"
TOOLS_SERVICE_UNIT_PATH="${TOOLS_SERVICE_UNIT_PATH:-/etc/systemd/system/$TOOLS_SERVICE_NAME}"
RELAY_SERVICE_UNIT_PATH="${RELAY_SERVICE_UNIT_PATH:-/etc/systemd/system/$RELAY_SERVICE_NAME}"

SERVICE_USER="${SERVICE_USER:-root}"
SERVICE_GROUP="${SERVICE_GROUP:-root}"
SERVICE_WORKDIR="${SERVICE_WORKDIR:-$SCRIPT_DIR}"

LOG_DIR="${LOG_DIR:-/root/mmorpg/mmoteeworlds}"
SERVER_LOG_FILE="${SERVER_LOG_FILE:-$LOG_DIR/server.log}"
SERVER_SUPERVISOR_LOG_FILE="${SERVER_SUPERVISOR_LOG_FILE:-$LOG_DIR/server_supervisor.log}"
TOOLS_LOG_FILE="${TOOLS_LOG_FILE:-$LOG_DIR/tools.log}"
RELAY_LOG_FILE="${RELAY_LOG_FILE:-$LOG_DIR/relay.log}"
RELAY_SUPERVISOR_LOG_FILE="${RELAY_SUPERVISOR_LOG_FILE:-$LOG_DIR/relay_supervisor.log}"
LOGROTATE_FILE="${LOGROTATE_FILE:-/etc/logrotate.d/mmoteeworlds}"
SERVER_LAUNCHER_SCRIPT="${SERVER_LAUNCHER_SCRIPT:-$SCRIPT_DIR/run_${EXECUTABLE_NAME}_server.sh}"
RELAY_LAUNCHER_SCRIPT="${RELAY_LAUNCHER_SCRIPT:-$SCRIPT_DIR/run_${RELAY_EXECUTABLE_NAME}_relay.sh}"

# Tools stack: every utility (Editor Studio, skins_api, the Discord bridge and
# the web translation editor) runs in Docker: web-tools/docker-compose.yml.
WEB_TOOLS_DIR="${WEB_TOOLS_DIR:-$PROJECT_DIR/web-tools}"
TOOLS_COMPOSE_FILE="${TOOLS_COMPOSE_FILE:-$WEB_TOOLS_DIR/docker-compose.yml}"
TOOLS_ENV_FILE="${TOOLS_ENV_FILE:-$WEB_TOOLS_DIR/.env}"
TOOLS_ENV_EXAMPLE="${TOOLS_ENV_EXAMPLE:-$WEB_TOOLS_DIR/.env.example}"
BRIDGE_CFG="${BRIDGE_CFG:-$WEB_TOOLS_DIR/tools/discord/bridge.cfg}"
BRIDGE_CFG_EXAMPLE="${BRIDGE_CFG_EXAMPLE:-$WEB_TOOLS_DIR/tools/discord/bridge.cfg.example}"
DOCKER_BIN="${DOCKER_BIN:-}"
DOCKER_SERVICE="${DOCKER_SERVICE:-}"
# uid/gid of the containers that write into directories of the host
# (default: the owner of web-tools).
TOOLS_UID="${TOOLS_UID:-}"
TOOLS_GID="${TOOLS_GID:-}"
TOOLS_FIX_PERMISSIONS="${TOOLS_FIX_PERMISSIONS:-1}"
# 1 = install Docker (official repository) when it is missing; interactive runs
# ask instead (see install_docker).
INSTALL_DOCKER="${INSTALL_DOCKER:-0}"
# Launcher of the native tools stack (before Docker): removed on the first deploy.
LEGACY_TOOLS_LAUNCHER="${TOOLS_LAUNCHER_SCRIPT:-$SCRIPT_DIR/run_mmoteeworlds_tools.sh}"

GDB_LOG_DIR="${GDB_LOG_DIR:-/root/mmorpg/mmoteeworlds/gdb}"
ASAN_DEBUG_LOG_FILENAME="${ASAN_DEBUG_LOG_FILENAME:-asan_debug_output.log}"
LAST_BUILD_MODE_FILE="${LAST_BUILD_MODE_FILE:-$BUILD_DIR/.last_build_mode}"

AUTO_RESTART_SERVICE="${AUTO_RESTART_SERVICE:-1}"

# ============================================================
# 2. Common helpers
# ============================================================
print_header() {
    echo
    echo "============================================================"
    echo " $1"
    echo "============================================================"
}

log() {
    echo "[INFO] $(date '+%F %T') $*"
}

warn() {
    echo "[WARN] $*" >&2
}

die() {
    echo "[ERROR] $*" >&2
    exit 1
}

ensure_dir_exists() {
    local dir="$1"
    [[ -d "$dir" ]] || mkdir -p "$dir"
}

require_command() {
    command -v "$1" >/dev/null 2>&1 || die "Command not found: $1"
}

run_sudo() {
    if [[ $EUID -eq 0 ]]; then
        "$@"
    else
        sudo "$@"
    fi
}

show_config_summary() {
    print_header "CONFIG SUMMARY"
    cat <<EOF2
PROJECT_DIR=$PROJECT_DIR
BUILD_DIR=$BUILD_DIR
SCRIPT_DIR=$SCRIPT_DIR
EXECUTABLE_NAME=$EXECUTABLE_NAME
TESTRUNNER_NAME=$TESTRUNNER_NAME
RELAY_EXECUTABLE_NAME=$RELAY_EXECUTABLE_NAME
SERVER_SERVICE_NAME=$SERVER_SERVICE_NAME
TOOLS_SERVICE_NAME=$TOOLS_SERVICE_NAME
RELAY_SERVICE_NAME=$RELAY_SERVICE_NAME
SERVER_SERVICE_UNIT_PATH=$SERVER_SERVICE_UNIT_PATH
TOOLS_SERVICE_UNIT_PATH=$TOOLS_SERVICE_UNIT_PATH
RELAY_SERVICE_UNIT_PATH=$RELAY_SERVICE_UNIT_PATH
SERVER_LAUNCHER_SCRIPT=$SERVER_LAUNCHER_SCRIPT
RELAY_LAUNCHER_SCRIPT=$RELAY_LAUNCHER_SCRIPT
WEB_TOOLS_DIR=$WEB_TOOLS_DIR
TOOLS_COMPOSE_FILE=$TOOLS_COMPOSE_FILE
TOOLS_ENV_FILE=$TOOLS_ENV_FILE
BRIDGE_CFG=$BRIDGE_CFG
DOCKER_BIN=${DOCKER_BIN:-docker}
DOCKER_SERVICE=${DOCKER_SERVICE:-auto}
TOOLS_UID=${TOOLS_UID:-owner of web-tools}
TOOLS_GID=${TOOLS_GID:-owner of web-tools}
TOOLS_FIX_PERMISSIONS=$TOOLS_FIX_PERMISSIONS
INSTALL_DOCKER=$INSTALL_DOCKER
SERVER_LOG_FILE=$SERVER_LOG_FILE
SERVER_SUPERVISOR_LOG_FILE=$SERVER_SUPERVISOR_LOG_FILE
TOOLS_LOG_FILE=$TOOLS_LOG_FILE
RELAY_LOG_FILE=$RELAY_LOG_FILE
RELAY_SUPERVISOR_LOG_FILE=$RELAY_SUPERVISOR_LOG_FILE
GDB_LOG_DIR="${GDB_LOG_DIR:-/root/mmorpg/mmoteeworlds/gdb}"
EOF2
}

# $1 = the command that is run (build commands need a git checkout, the
# services can be installed from any directory that holds this script).
validate_config() {
    local command="${1:-menu}"
    print_header "VALIDATE CONFIG"

    [[ -n "$PROJECT_DIR" ]] || die "PROJECT_DIR is empty"
    [[ -n "$BUILD_DIR" ]] || die "BUILD_DIR is empty"
    [[ -n "$SCRIPT_DIR" ]] || die "SCRIPT_DIR is empty"
    [[ -n "$EXECUTABLE_NAME" ]] || die "EXECUTABLE_NAME is empty"
    [[ -n "$RELAY_EXECUTABLE_NAME" ]] || die "RELAY_EXECUTABLE_NAME is empty"
    [[ -n "$SERVER_SERVICE_NAME" ]] || die "SERVER_SERVICE_NAME is empty"
    [[ -n "$TOOLS_SERVICE_NAME" ]] || die "TOOLS_SERVICE_NAME is empty"
    [[ -n "$RELAY_SERVICE_NAME" ]] || die "RELAY_SERVICE_NAME is empty"
    [[ -n "$SERVER_SERVICE_UNIT_PATH" ]] || die "SERVER_SERVICE_UNIT_PATH is empty"
    [[ -n "$TOOLS_SERVICE_UNIT_PATH" ]] || die "TOOLS_SERVICE_UNIT_PATH is empty"
    [[ -n "$RELAY_SERVICE_UNIT_PATH" ]] || die "RELAY_SERVICE_UNIT_PATH is empty"
    [[ -n "$SERVER_LAUNCHER_SCRIPT" ]] || die "SERVER_LAUNCHER_SCRIPT is empty"
    [[ -n "$RELAY_LAUNCHER_SCRIPT" ]] || die "RELAY_LAUNCHER_SCRIPT is empty"

    [[ -d "$PROJECT_DIR" ]] || die "Project directory not found: $PROJECT_DIR"

    if [[ -d "$PROJECT_DIR/.git" ]]; then
        log "Git repository: $PROJECT_DIR"
    elif [[ "$command" == "build" || "$command" == "build-only" || "$command" == "build-relay" || "$command" == "menu" ]]; then
        die "Not a git repository: $PROJECT_DIR (updates and builds pull from git; set PROJECT_DIR). The services can still be installed: sudo $0 service tools install"
    else
        warn "Not a git repository: $PROJECT_DIR — updates and builds are not available, the services are."
    fi

    if [[ ! -f "$TOOLS_COMPOSE_FILE" ]]; then
        warn "Tools compose file not found: $TOOLS_COMPOSE_FILE (set WEB_TOOLS_DIR) — the tools service will be skipped."
    fi

    log "Configuration validation passed."
}

# ============================================================
# 3. Dependency checks
# ============================================================
# $1 = the command that is run. git and cmake are only needed to pull and
# build: "service tools install" works on a machine without a toolchain.
check_dependencies() {
    local command="${1:-menu}"
    local deps=(
        systemctl
        find
        grep
        sed
        awk
        date
        tee
        mktemp
    )

    case "$command" in
        build|build-only|build-relay|menu)
            deps+=(git cmake)
            ;;
    esac

    local cmd
    for cmd in "${deps[@]}"; do
        require_command "$cmd"
    done
}

check_optional_dependencies() {
    local optional=(
        curl
        gdb
        valgrind
        logrotate
        chmod
        docker
        stat
        readlink
        pgrep
        pkill
    )

    local cmd
    for cmd in "${optional[@]}"; do
        if ! command -v "$cmd" >/dev/null 2>&1; then
            warn "Optional command not found: $cmd"
        fi
    done
}

# ============================================================
# 4. Bootstrap: service, logger, runtime files
# ============================================================
# GDB commands from "run" to "quit": the state of the program, the backtrace of
# every thread, the registers, the shared libraries and the code at the crash
# point. Written to the crash log of the server launcher and to the log of an
# interactive "run with GDB".
GDB_CRASH_REPORT_COMMANDS='run
echo \n=== PROGRAM STATE ===\n
info program
if $_isvoid($_exitsignal)
  if $_isvoid($_exitcode)
    echo Program state is unavailable.\n
  else
    echo Program exited normally with code:\n
    print $_exitcode
  end
else
  echo Program terminated by signal:\n
  print $_exitsignal
  echo \n=== THREAD BACKTRACE ===\n
  thread apply all bt full
  echo \n=== REGISTERS ===\n
  info registers
  echo \n=== SHARED LIBRARIES ===\n
  info sharedlibrary
  echo \n=== DISASSEMBLY AT PC ===\n
  x/16i $pc
end
quit'

create_server_launcher_script() {
	pkill -9 -f "$DEPLOY_EXECUTABLE" 2>/dev/null || true
	pkill -9 -f "gdb .*${EXECUTABLE_NAME}" 2>/dev/null || true
	sleep 1

    print_header "CREATE SERVER LAUNCHER SCRIPT"
    ensure_dir_exists "$SCRIPT_DIR"

    cat > "$SERVER_LAUNCHER_SCRIPT" <<EOF2
#!/usr/bin/env bash
set -Eeuo pipefail

cd "$SERVICE_WORKDIR"
umask 027

LOG_DIR="$LOG_DIR"
SERVER_LOG_FILE="$SERVER_LOG_FILE"
SERVER_SUPERVISOR_LOG_FILE="$SERVER_SUPERVISOR_LOG_FILE"
GDB_LOG_DIR="$GDB_LOG_DIR"
DEPLOY_EXECUTABLE="$DEPLOY_EXECUTABLE"
EXECUTABLE_NAME="$EXECUTABLE_NAME"

mkdir -p "\$LOG_DIR" "\$GDB_LOG_DIR"
touch "\$SERVER_LOG_FILE" "\$SERVER_SUPERVISOR_LOG_FILE"

supervisor_log() {
    echo "[SERVER-SUPERVISOR] \$(date '+%F %T') \$*" | tee -a "\$SERVER_SUPERVISOR_LOG_FILE"
}

server_log() {
    echo "[SERVER] \$(date '+%F %T') \$*" >> "\$SERVER_LOG_FILE"
}

run_server_once() {
    local started_at
    local stamp
    local gdb_crash_log
    local gdb_commands_file
    local rc=0

    started_at="\$(date '+%F %T')"
    stamp="\$(date +%F_%H%M%S_%N)"
    gdb_crash_log="\$GDB_LOG_DIR/gdb_crash_\${stamp}_${EXECUTABLE_NAME}.log"

    [[ -x "\$DEPLOY_EXECUTABLE" ]] || {
        server_log "Executable not found or not executable: \$DEPLOY_EXECUTABLE"
        return 127
    }

    if ! command -v gdb >/dev/null 2>&1; then
        server_log "gdb not found, running directly without crash backtrace"
        "\$DEPLOY_EXECUTABLE" >> "\$SERVER_LOG_FILE" 2>&1
        return \$?
    fi

    gdb_commands_file="\$(mktemp /tmp/gdb_commands_${EXECUTABLE_NAME}.XXXXXX)"

    {
        printf '%s\n' 'set pagination off'
        printf '%s\n' 'set confirm off'
        printf '%s\n' 'set print thread-events off'
        printf '%s\n' 'set logging overwrite on'
        printf 'set logging file %s\n' "\$gdb_crash_log"
        printf '%s\n' 'set logging enabled on'
        printf '%s\n' 'handle SIGPIPE nostop noprint pass'
        printf '%s\n' '$GDB_CRASH_REPORT_COMMANDS'
    } > "\$gdb_commands_file"

    server_log "Starting server under gdb at \$started_at"
    set +e
    /usr/bin/gdb -q -batch -x "\$gdb_commands_file" --args "\$DEPLOY_EXECUTABLE" >> "\$SERVER_LOG_FILE" 2>&1
    rc=\$?
    set -e
    rm -f "\$gdb_commands_file"

    if [[ \$rc -eq 0 ]]; then
        server_log "Server process exited normally, gdb log: \$gdb_crash_log"
    else
        server_log "Server crashed or exited with rc=\$rc, detailed gdb log: \$gdb_crash_log"
    fi

    return \$rc
}

trap 'supervisor_log "Stop signal received"; exit 0' TERM INT

supervisor_log "Server launcher started"
set +e
run_server_once
rc=\$?
set -e
supervisor_log "Server run finished with rc=\$rc"
exit "\$rc"
EOF2

    chmod +x "$SERVER_LAUNCHER_SCRIPT"
    log "Server launcher created: $SERVER_LAUNCHER_SCRIPT"
}

# ============================================================
# 5. Tools stack (Docker Compose)
# ============================================================
# Every utility (Editor Studio, skins_api, the Discord bridge and the web
# translation editor) runs in web-tools/docker-compose.yml. The systemd unit
# mmoteeworlds-tools starts and stops the whole stack and is enabled for
# autostart; this section prepares the stack and creates that unit.
#
#   prepare_tools_stack        .env, bridge.cfg, uid/gid, directories, legacy processes, ports
#   build_tools_images         docker compose build
#   recreate_tools_service_unit  write the unit, enable it, build, start
#   tools_doctor               check everything and explain what to fix
docker_available() {
    local bin="${DOCKER_BIN:-$(command -v docker 2>/dev/null || true)}"
    [[ -n "$bin" ]] || return 1
    "$bin" info >/dev/null 2>&1
}

require_docker() {
    local bin="${DOCKER_BIN:-$(command -v docker 2>/dev/null || true)}"
    [[ -n "$bin" ]] || die "Docker not found. The tools stack runs in Docker ($TOOLS_COMPOSE_FILE): install it with 'sudo env INSTALL_DOCKER=1 $0 service tools install' or see https://docs.docker.com/engine/install/"
    if ! "$bin" info >/dev/null 2>&1; then
        if [[ $EUID -eq 0 ]]; then
            die "Docker is installed ($bin) but the daemon does not answer: check 'systemctl status ${DOCKER_SERVICE:-docker.service}' and 'journalctl -u ${DOCKER_SERVICE:-docker.service}'."
        fi
        die "Docker is installed ($bin) but not usable by $(id -un). Run 'sudo usermod -aG docker $(id -un)' and log in again, or run this script through sudo."
    fi
    DOCKER_BIN="$bin"

    local version
    version="$("$bin" compose version --short 2>/dev/null | head -n 1 || true)"
    version="${version#v}"
    [[ "$version" =~ ^([0-9]+)\.([0-9]+) ]] || die "'docker compose version' failed: Docker Compose v2 is required (https://docs.docker.com/compose/install/)."
    if (( BASH_REMATCH[1] < 2 || (BASH_REMATCH[1] == 2 && BASH_REMATCH[2] < 17) )); then
        die "Docker Compose $version is too old: 'docker compose up --wait' needs 2.17 or newer."
    fi
    log "Docker Compose $version ($bin)"
}

compose_tools() {
    ( cd "$WEB_TOOLS_DIR" && "${DOCKER_BIN:-docker}" compose "$@" )
}

# The compose file and .env must be valid before anything is built or started.
validate_tools_compose() {
    if ! compose_tools config -q; then
        warn "'docker compose config' failed in $WEB_TOOLS_DIR: check $TOOLS_COMPOSE_FILE and $TOOLS_ENV_FILE (see the messages above)."
        return 1
    fi
}

# Docker is missing: install Docker Engine + Compose v2 from the official
# repository of Docker (apt: Debian/Ubuntu, dnf/yum: Fedora/RHEL/CentOS).
# An interactive run asks; a non-interactive one needs INSTALL_DOCKER=1.
install_docker() {
    local answer="" pm="" distro="" codename="" arch=""

    if [[ "$INSTALL_DOCKER" != "1" ]]; then
        if [[ ! -t 0 ]]; then
            warn "Docker is not installed and this run is not interactive."
            warn "Install it (https://docs.docker.com/engine/install/) or run again with INSTALL_DOCKER=1."
            return 1
        fi
        read -r -p "Docker is not installed. Install Docker Engine + Compose v2 from the official Docker repository now? [Y/n] " answer || answer="n"
    fi
    case "${answer:-y}" in
        ""|[yY]|[yY][eE][sS]) ;;
        *)
            log "Docker installation skipped."
            return 1
            ;;
    esac

    for pm in apt-get dnf yum; do
        command -v "$pm" >/dev/null 2>&1 || pm=""
        [[ -n "$pm" ]] && break
    done
    if [[ -z "$pm" ]]; then
        warn "No supported package manager (apt-get, dnf, yum): install Docker manually, https://docs.docker.com/engine/install/"
        return 1
    fi

    print_header "INSTALL DOCKER"
    if [[ "$pm" == "apt-get" ]]; then
        # shellcheck disable=SC1091
        distro="$(. /etc/os-release && printf '%s' "${ID:-}")"
        # shellcheck disable=SC1091
        codename="$(. /etc/os-release && printf '%s' "${VERSION_CODENAME:-}")"
        if [[ "$distro" != "ubuntu" && "$distro" != "debian" ]] || [[ -z "$codename" ]]; then
            warn "Unsupported distribution for the automatic install ($distro $codename): https://docs.docker.com/engine/install/"
            return 1
        fi
        arch="$(dpkg --print-architecture)"
        if ! {
            run_sudo env DEBIAN_FRONTEND=noninteractive apt-get update &&
            run_sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y ca-certificates curl &&
            run_sudo install -m 0755 -d /etc/apt/keyrings &&
            run_sudo curl -fsSL "https://download.docker.com/linux/$distro/gpg" -o /etc/apt/keyrings/docker.asc &&
            run_sudo chmod a+r /etc/apt/keyrings/docker.asc &&
            printf 'deb [arch=%s signed-by=/etc/apt/keyrings/docker.asc] https://download.docker.com/linux/%s %s stable\n' \
                "$arch" "$distro" "$codename" | run_sudo tee /etc/apt/sources.list.d/docker.list >/dev/null &&
            run_sudo apt-get update &&
            run_sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y \
                docker-ce docker-ce-cli containerd.io docker-buildx-plugin docker-compose-plugin
        }; then
            warn "Docker installation failed (see the messages above)."
            return 1
        fi
    else
        if ! {
            run_sudo "$pm" install -y dnf-plugins-core &&
            run_sudo "$pm" config-manager --add-repo https://download.docker.com/linux/centos/docker-ce.repo &&
            run_sudo "$pm" install -y docker-ce docker-ce-cli containerd.io docker-buildx-plugin docker-compose-plugin
        }; then
            warn "Docker installation failed (see the messages above)."
            return 1
        fi
    fi

    detect_docker_service
    run_sudo systemctl enable --now "$DOCKER_SERVICE" || true
    local i
    for i in {1..30}; do
        if docker_available; then
            log "Docker installed and running."
            return 0
        fi
        sleep 1
    done
    warn "Docker was installed but does not answer: check 'systemctl status $DOCKER_SERVICE'."
    return 1
}

# Docker for the tools stack: use it when it runs, start a stopped daemon,
# install it when that is allowed. Returns 1 (with an explanation) when the
# stack cannot be managed; never aborts the script.
ensure_docker() {
    if docker_available; then
        return 0
    fi

    if [[ -z "$(command -v docker 2>/dev/null || true)" ]]; then
        install_docker
        return $?
    fi

    # installed, but the daemon does not answer: it may simply be stopped
    detect_docker_service
    warn "Docker is installed but does not answer: starting $DOCKER_SERVICE."
    if run_sudo systemctl start "$DOCKER_SERVICE" 2>/dev/null; then
        local i
        for i in {1..15}; do
            docker_available && return 0
            sleep 1
        done
    fi
    warn "Docker ($DOCKER_SERVICE) is not usable: check 'systemctl status $DOCKER_SERVICE' and 'journalctl -u $DOCKER_SERVICE'."
    if [[ $EUID -ne 0 ]]; then
        warn "A user needs the docker group for Docker: 'sudo usermod -aG docker $(id -un)' and log in again, or run this script through sudo."
    fi
    return 1
}

# True when the Discord bridge has a bot token (.env or [discord] of bridge.cfg).
bridge_token_is_set() {
    local token=""
    token="$(env_file_value DISCORD_BOT_TOKEN '')"
    [[ -n "$token" ]] && return 0
    [[ -f "$BRIDGE_CFG" ]] || return 1
    token="$(sed -n '/^[[:space:]]*\[discord\]/,/^[[:space:]]*\[/p' "$BRIDGE_CFG" \
             | sed -n 's/^[[:space:]]*token[[:space:]]*=[[:space:]]*//p' | tail -n 1)"
    token="$(printf '%s' "$token" | sed 's/^[[:space:]]*//; s/[[:space:]]*$//')"
    case "$token" in
        ""|"...."|YOUR_DISCORD_BOT_TOKEN) return 1 ;;
    esac
    return 0
}

# Ports of the stack that another process already listens on. Checked only when
# the stack is down: its own containers hold the ports while it runs.
check_tools_ports() {
    command -v ss >/dev/null 2>&1 || return 0
    if [[ -n "$(compose_tools ps -q 2>/dev/null)" ]]; then
        return 0
    fi

    local key port holders
    for key in STUDIO_PORT SKINS_API_PORT WEB_EDITOR_PORT; do
        port="$(env_file_value "$key" '')"
        [[ "$port" =~ ^[0-9]+$ ]] || continue
        holders="$(ss -ltnpH "sport = :$port" 2>/dev/null || true)"
        [[ -n "$holders" ]] || continue
        warn "Port $port ($key) is already in use: $(printf '%s' "$holders" | head -n 1)"
        warn "  Stop that process or change $key in $TOOLS_ENV_FILE."
    done
}

# Value of KEY in the .env of the stack (KEY=value lines; a comment, quotes and
# spaces around the value are dropped), or the default when it is absent/empty.
env_file_value() {
    local key="$1" default="${2:-}" value
    value="$(sed -n "s/^[[:space:]]*${key}[[:space:]]*=[[:space:]]*//p" "$TOOLS_ENV_FILE" 2>/dev/null | tail -n 1 || true)"
    value="$(printf '%s' "$value" | sed 's/[[:space:]]#.*$//; s/^[[:space:]]*//; s/[[:space:]]*$//')"
    value="${value%\"}"; value="${value#\"}"
    value="${value%\'}"; value="${value#\'}"
    printf '%s' "${value:-$default}"
}

# Sets KEY=value in the .env of the stack unless the key already has a value.
ensure_env_value() {
    local key="$1" value="$2"
    if [[ -n "$(env_file_value "$key" '')" ]]; then
        return 0
    fi
    if grep -Eq "^[[:space:]]*${key}[[:space:]]*=" "$TOOLS_ENV_FILE"; then
        sed -i -E "s|^[[:space:]]*${key}[[:space:]]*=.*$|${key}=${value}|" "$TOOLS_ENV_FILE"
    else
        printf '%s=%s\n' "$key" "$value" >> "$TOOLS_ENV_FILE"
    fi
    log "Set $key=$value in $TOOLS_ENV_FILE"
}

# A directory of the host from .env: relative paths are relative to web-tools.
tools_host_path() {
    case "$1" in
        /*) printf '%s' "$1" ;;
        *)  printf '%s/%s' "$WEB_TOOLS_DIR" "$1" ;;
    esac
}

# The native stack of an earlier deploy (uvicorn, the venv bridge, the Node
# editor) must not keep the ports the containers publish.
legacy_tools_patterns() {
    printf '%s\n' \
        'uvicorn main:app' \
        '\.venv/bin/python .*discord/main\.py' \
        'run_bridge_stack' \
        'web-editor-control.mjs' \
        'web-translate-editor/server/index.mjs'
}

# Prints the PIDs of the native tools stack that run on the host (one per line).
#
# The same command lines run inside the containers ("python -m uvicorn
# main:app", "node server/index.mjs"): those live in another PID namespace and
# must never be signalled. Only the interpreters of the stack are listed, so a
# file with such a name open in an editor or shown by grep stays untouched.
legacy_tools_pids() {
    local pattern pid comm self_ns
    self_ns="$(readlink /proc/self/ns/pid 2>/dev/null || true)"
    [[ -n "$self_ns" ]] || return 0
    while read -r pattern; do
        [[ -n "$pattern" ]] || continue
        while read -r pid; do
            [[ -n "$pid" ]] || continue
            comm="$(cat "/proc/$pid/comm" 2>/dev/null || true)"
            [[ "$comm" =~ ^(python[0-9.]*|uvicorn|node)$ ]] || continue
            [[ "$(run_sudo readlink "/proc/$pid/ns/pid" 2>/dev/null || true)" == "$self_ns" ]] || continue
            printf '%s\n' "$pid"
        done < <(run_sudo pgrep -f "$pattern" 2>/dev/null || true)
    done < <(legacy_tools_patterns)
}

stop_legacy_tools_processes() {
    local signal pid
    for signal in TERM KILL; do
        while read -r pid; do
            [[ -n "$pid" ]] || continue
            run_sudo kill "-$signal" "$pid" 2>/dev/null || true
        done < <(legacy_tools_pids | sort -u)
        if [[ "$signal" == TERM ]]; then
            sleep 1
        fi
    done
}

# Settings, config and permissions of the stack; idempotent.
prepare_tools_stack() {
    print_header "PREPARE TOOLS STACK (DOCKER)"

    if [[ ! -f "$TOOLS_COMPOSE_FILE" ]]; then
        warn "Compose file not found: $TOOLS_COMPOSE_FILE — the tools service is skipped (set WEB_TOOLS_DIR)."
        return 1
    fi

    ensure_dir_exists "$WEB_TOOLS_DIR"

    # The containers write into directories of the host as the owner of the project.
    local owner_uid owner_gid
    owner_uid="$(stat -c %u "$WEB_TOOLS_DIR")"
    owner_gid="$(stat -c %g "$WEB_TOOLS_DIR")"
    TOOLS_UID="${TOOLS_UID:-$owner_uid}"
    TOOLS_GID="${TOOLS_GID:-$owner_gid}"

    if [[ ! -f "$TOOLS_ENV_FILE" ]]; then
        [[ -f "$TOOLS_ENV_EXAMPLE" ]] || die "Neither $TOOLS_ENV_FILE nor its example $TOOLS_ENV_EXAMPLE exists."
        cp "$TOOLS_ENV_EXAMPLE" "$TOOLS_ENV_FILE"
        chmod 600 "$TOOLS_ENV_FILE" 2>/dev/null || true
        log "Created $TOOLS_ENV_FILE from $TOOLS_ENV_EXAMPLE"
    fi
    if [[ ! -f "$BRIDGE_CFG" ]]; then
        [[ -f "$BRIDGE_CFG_EXAMPLE" ]] || die "Neither $BRIDGE_CFG nor its example $BRIDGE_CFG_EXAMPLE exists."
        cp "$BRIDGE_CFG_EXAMPLE" "$BRIDGE_CFG"
        chmod 600 "$BRIDGE_CFG" 2>/dev/null || true
        log "Created $BRIDGE_CFG from $BRIDGE_CFG_EXAMPLE"
    fi
    if [[ $EUID -eq 0 && "$TOOLS_UID" != "0" ]]; then
        # created by root: the owner of the project must be able to edit them
        chown "$TOOLS_UID:$TOOLS_GID" "$TOOLS_ENV_FILE" "$BRIDGE_CFG" 2>/dev/null || true
    fi

    ensure_env_value HOST_UID "$TOOLS_UID"
    ensure_env_value HOST_GID "$TOOLS_GID"
    if [[ "$TOOLS_UID" != "0" ]]; then
        ensure_env_value EDITOR_STUDIO_UID "$TOOLS_UID"
        ensure_env_value EDITOR_STUDIO_GID "$TOOLS_GID"
    elif [[ "$TOOLS_FIX_PERMISSIONS" == "1" ]]; then
        # Apache of the studio image does not run as root: it keeps uid 33
        # (www-data) and gets the directories it writes.
        local dir
        for dir in "$WEB_TOOLS_DIR/editor-studio/data" "$WEB_TOOLS_DIR/editor-studio/scenarios" \
                   "$(tools_host_path "$(env_file_value MAPS_DIR ../maps)")"; do
            if [[ -d "$dir" ]]; then
                run_sudo chown -R 33:33 "$dir"
                log "Owner of $dir set to 33:33 (the user of the studio container)."
            else
                warn "Directory not found: $dir"
            fi
        done
    fi

    local translation_root maps_dir mapres_dir
    translation_root="$(tools_host_path "$(env_file_value TRANSLATION_ROOT ../server_lang)")"
    maps_dir="$(tools_host_path "$(env_file_value MAPS_DIR ../maps)")"
    mapres_dir="$(tools_host_path "$(env_file_value MAPRES_DIR ../data/mapres)")"
    if [[ ! -d "$translation_root" ]]; then
        if run_sudo mkdir -p "$translation_root"; then
            run_sudo chown "$TOOLS_UID:$TOOLS_GID" "$translation_root" 2>/dev/null || true
            log "Created $translation_root"
        else
            warn "Cannot create $translation_root"
        fi
    fi
    [[ -d "$maps_dir" ]] || warn "MAPS_DIR=$maps_dir does not exist: the studio will not see the maps."
    [[ -d "$mapres_dir" ]] || warn "MAPRES_DIR=$mapres_dir does not exist: the studio will not see the textures."

    stop_legacy_tools_processes
    check_tools_ports

    if [[ -f "$LEGACY_TOOLS_LAUNCHER" ]] && grep -q 'TOOLS-SUPERVISOR' "$LEGACY_TOOLS_LAUNCHER" 2>/dev/null; then
        rm -f "$LEGACY_TOOLS_LAUNCHER"
        log "Removed the launcher of the native tools stack: $LEGACY_TOOLS_LAUNCHER"
    fi

    log "Tools stack prepared: $TOOLS_COMPOSE_FILE"
}

detect_docker_service() {
    if [[ -n "$DOCKER_SERVICE" ]]; then
        return 0
    fi
    local unit unit_files
    unit_files="$(run_sudo systemctl list-unit-files 2>/dev/null || true)"
    for unit in docker.service snap.docker.docker.service; do
        if grep -Eq "^${unit//./\\.}[[:space:]]" <<<"$unit_files"; then
            DOCKER_SERVICE="$unit"
            return 0
        fi
    done
    DOCKER_SERVICE=docker.service
}

# Builds the four images. Returns 1 when the compose file is invalid or a
# build fails; the caller decides whether that is fatal.
build_tools_images() {
    print_header "BUILD TOOLS DOCKER IMAGES"
    require_docker
    validate_tools_compose || return 1
    if ! compose_tools build; then
        warn "Failed to build the images of the tools stack ($TOOLS_COMPOSE_FILE)."
        return 1
    fi
}

# Why did the stack not start? Everything that helps, in one place.
tools_diagnostics() {
    print_header "TOOLS SERVICE DIAGNOSTICS"
    run_sudo systemctl status "$TOOLS_SERVICE_NAME" --no-pager -n 20 2>&1 || true
    echo
    echo "--- $TOOLS_LOG_FILE (last 30 lines) ---"
    run_sudo tail -n 30 "$TOOLS_LOG_FILE" 2>/dev/null || true
    if docker_available; then
        echo
        echo "--- containers ---"
        compose_tools ps -a 2>&1 || true
        echo
        echo "--- container logs (last 30 lines) ---"
        compose_tools logs --tail=30 2>&1 || true
    fi
    echo
    echo "What to check: free ports (STUDIO_PORT, SKINS_API_PORT, WEB_EDITOR_PORT in $TOOLS_ENV_FILE),"
    echo "the permissions of the mounted directories, 'docker compose config' in $WEB_TOOLS_DIR."
    echo "Then run: sudo $0 service tools install"
}

# Printed after a successful start: where the utilities are, the password of the
# administrator of the studio (only when it was just created) and the state of
# the Discord bridge.
tools_service_report() {
    local bind host password_line
    bind="$(env_file_value BIND_ADDRESS 127.0.0.1)"
    case "$bind" in
        127.0.0.1|localhost|::1|"") host="127.0.0.1" ;;
        0.0.0.0|::|"*")
            host="$(hostname -I 2>/dev/null | awk '{print $1}')"
            host="${host:-127.0.0.1}"
            ;;
        *) host="$bind" ;;
    esac

    echo
    log "The tools stack is running:"
    echo "  Editor Studio:        http://$host:$(env_file_value STUDIO_PORT 8080)/"
    echo "  skins_api:            http://$host:$(env_file_value SKINS_API_PORT 8000)/health"
    echo "  Web translate editor: http://$host:$(env_file_value WEB_EDITOR_PORT 3001)/"
    if [[ "$bind" == "127.0.0.1" ]]; then
        log "The ports are published on 127.0.0.1 only: set BIND_ADDRESS=0.0.0.0 in $TOOLS_ENV_FILE to reach them from another machine."
    fi

    # the studio prints the password when it creates the database
    password_line="$(compose_tools logs --no-log-prefix editor-studio 2>/dev/null \
                     | grep -F 'Пароль администратора: ' | grep -vF 'без изменений' | tail -n 1 || true)"
    if [[ -n "$password_line" ]]; then
        log "Editor Studio — ${password_line#"${password_line%%[![:space:]]*}"}"
    fi

    if [[ -z "$(compose_tools ps -q --status running discord-bridge 2>/dev/null)" ]]; then
        warn "The Discord bridge container is not running: 'sudo $0 service tools logs'."
    elif ! bridge_token_is_set; then
        log "Discord bridge: idle until a bot token is set in $BRIDGE_CFG ([discord] token) or DISCORD_BOT_TOKEN in $TOOLS_ENV_FILE."
    fi
    log "Check everything: sudo $0 service tools doctor"
}

# Result lines of the doctor: [ OK ] / [INFO] / [WARN] / [FAIL] and the counters.
DOCTOR_FAILURES=0
DOCTOR_WARNINGS=0
doctor_ok()   { printf '[ OK ] %s\n' "$*"; }
doctor_info() { printf '[INFO] %s\n' "$*"; }
doctor_warn() { printf '[WARN] %s\n' "$*"; DOCTOR_WARNINGS=$((DOCTOR_WARNINGS + 1)); }
doctor_fail() { printf '[FAIL] %s\n' "$*"; DOCTOR_FAILURES=$((DOCTOR_FAILURES + 1)); }

# doctor_check_dir LABEL DIR [EXPECTED_UID]
# The directory must exist; with EXPECTED_UID it must also belong to the user
# the container writes as.
doctor_check_dir() {
    local label="$1" dir="$2" expected="${3:-}" dir_owner=""
    if [[ ! -d "$dir" ]]; then
        doctor_warn "$label: $dir does not exist"
        return 0
    fi
    if [[ -z "$expected" ]]; then
        doctor_ok "$label: $dir"
        return 0
    fi
    dir_owner="$(stat -c %u "$dir" 2>/dev/null || true)"
    if [[ "$dir_owner" == "$expected" ]]; then
        doctor_ok "$label: $dir (owner $expected)"
    else
        doctor_warn "$label: $dir is owned by ${dir_owner:-unknown}, the container writes as $expected: chown -R $expected:$expected '$dir' or set the uid in $TOOLS_ENV_FILE"
    fi
}

# Checks the whole tools stack and explains every problem. Returns 1 when
# something is broken.
tools_doctor() {
    print_header "TOOLS STACK DOCTOR"
    DOCTOR_FAILURES=0
    DOCTOR_WARNINGS=0

    local version="" mode="" service="" state="" output=""
    local studio_uid="" host_uid=""

    # ── Docker ──
    if ! docker_available; then
        doctor_fail "Docker is not available: 'sudo env INSTALL_DOCKER=1 $0 service tools install' installs it, 'systemctl status docker' shows the daemon"
        printf '\nDoctor: %d problem(s), %d warning(s).\n' "$DOCTOR_FAILURES" "$DOCTOR_WARNINGS"
        return 1
    fi
    DOCKER_BIN="${DOCKER_BIN:-$(command -v docker)}"
    doctor_ok "Docker: $DOCKER_BIN"
    version="$("$DOCKER_BIN" compose version --short 2>/dev/null | head -n 1 || true)"
    version="${version#v}"
    if [[ "$version" =~ ^([0-9]+)\.([0-9]+) ]] && (( BASH_REMATCH[1] > 2 || (BASH_REMATCH[1] == 2 && BASH_REMATCH[2] >= 17) )); then
        doctor_ok "Docker Compose $version"
    else
        doctor_fail "Docker Compose v2.17 or newer is required (found: ${version:-none})"
    fi

    # ── files of the stack ──
    if [[ ! -f "$TOOLS_COMPOSE_FILE" ]]; then
        doctor_fail "Compose file not found: $TOOLS_COMPOSE_FILE (set WEB_TOOLS_DIR)"
    elif compose_tools config -q >/dev/null 2>&1; then
        doctor_ok "Compose file and .env are valid"
    else
        doctor_fail "'docker compose config' fails in $WEB_TOOLS_DIR: check $TOOLS_COMPOSE_FILE and $TOOLS_ENV_FILE"
    fi
    for service in "$TOOLS_ENV_FILE:600:.env" "$BRIDGE_CFG:600:bridge.cfg"; do
        mode=""
        if [[ -f "${service%%:*}" ]]; then
            mode="$(stat -c %a "${service%%:*}" 2>/dev/null || true)"
            if [[ "$mode" == "600" || "$mode" == "400" ]]; then
                doctor_ok "${service##*:}: ${service%%:*} (mode $mode)"
            else
                doctor_warn "${service##*:} is readable by other users (mode ${mode:-unknown}): chmod 600 '${service%%:*}'"
            fi
        elif [[ "${service##*:}" == ".env" ]]; then
            doctor_warn ".env not found: it is created from $TOOLS_ENV_EXAMPLE on the next start"
        else
            doctor_warn "bridge.cfg not found: the Discord bridge stays idle (created from $BRIDGE_CFG_EXAMPLE on the next start)"
        fi
    done

    # ── directories of the host ──
    studio_uid="$(env_file_value EDITOR_STUDIO_UID 33)"
    host_uid="$(env_file_value HOST_UID 1000)"
    doctor_check_dir "Maps" "$(tools_host_path "$(env_file_value MAPS_DIR ../maps)")" "$studio_uid"
    doctor_check_dir "Textures (read only)" "$(tools_host_path "$(env_file_value MAPRES_DIR ../data/mapres)")"
    doctor_check_dir "Translations" "$(tools_host_path "$(env_file_value TRANSLATION_ROOT ../server_lang)")" "$host_uid"
    doctor_check_dir "Studio data" "$WEB_TOOLS_DIR/editor-studio/data" "$studio_uid"
    doctor_check_dir "Studio scenarios" "$WEB_TOOLS_DIR/editor-studio/scenarios" "$studio_uid"

    # ── systemd ──
    if [[ ! -f "$TOOLS_SERVICE_UNIT_PATH" ]]; then
        doctor_warn "Systemd unit not found ($TOOLS_SERVICE_UNIT_PATH): 'sudo $0 service tools install'"
    else
        doctor_ok "Unit: $TOOLS_SERVICE_UNIT_PATH"
        if run_sudo systemctl is-enabled "$TOOLS_SERVICE_NAME" >/dev/null 2>&1; then
            doctor_ok "Autostart: enabled"
        else
            doctor_warn "Autostart is off: 'sudo systemctl enable $TOOLS_SERVICE_NAME'"
        fi
        if run_sudo systemctl is-active "$TOOLS_SERVICE_NAME" >/dev/null 2>&1; then
            doctor_ok "Service: active"
        else
            doctor_warn "Service is not active: 'sudo systemctl start $TOOLS_SERVICE_NAME'"
        fi
    fi

    # ── containers ──
    for service in skins-api editor-studio web-translate-editor discord-bridge; do
        if [[ -n "$(compose_tools ps -q --status running "$service" 2>/dev/null)" ]]; then
            state="$(compose_tools ps --format '{{.Status}}' "$service" 2>/dev/null | head -n 1 || true)"
            case "$state" in
                *unhealthy*) doctor_fail "$service: $state" ;;
                "")          doctor_ok "$service: running" ;;
                *)           doctor_ok "$service: $state" ;;
            esac
        else
            doctor_fail "$service: not running ('sudo $0 service tools restart')"
        fi
    done

    # ── inside the containers ──
    local studio_up=0 bridge_up=0
    [[ -n "$(compose_tools ps -q --status running editor-studio 2>/dev/null)" ]] && studio_up=1
    [[ -n "$(compose_tools ps -q --status running discord-bridge 2>/dev/null)" ]] && bridge_up=1

    if (( studio_up )); then
        # "Пароль администратора: задан" / "НЕ ЗАДАН — вход невозможен"
        if output="$(compose_tools exec -T editor-studio php tools/init-db.php --describe 2>&1)"; then
            if grep -Fq 'НЕ ЗАДАН' <<<"$output"; then
                doctor_fail "Editor Studio: no administrator password — set one: 'docker compose exec editor-studio php tools/init-db.php --password=NEW_PASSWORD'"
            else
                doctor_ok "Editor Studio: the administrator password is set"
            fi
        else
            output="$(printf '%s\n' "$output" | tail -n 1)"
            doctor_fail "Editor Studio: 'init-db.php --describe' failed ($output)"
        fi

        # the game database (MySQL) the studio edits
        if output="$(compose_tools exec -T editor-studio php -r \
            '$p=getenv("EDITOR_DB_PORT");$c=@mysqli_connect(getenv("EDITOR_DB_HOST"),getenv("EDITOR_DB_USER"),getenv("EDITOR_DB_PASSWORD"),getenv("EDITOR_DB_NAME"),($p===false||$p==="")?null:(int)$p);if(!$c){fwrite(STDERR,mysqli_connect_error()."\n");exit(1);}echo "ok\n";' 2>&1)"; then
            doctor_ok "Editor Studio: the game database answers"
        else
            output="$(printf '%s\n' "$output" | tail -n 1)"
            doctor_warn "Editor Studio: the game database is not reachable ($output) — see DOCKER.md, \"Database\""
        fi
    fi

    if bridge_token_is_set; then
        if (( bridge_up )); then
            if compose_tools exec -T discord-bridge python main.py --check-config >/dev/null 2>&1; then
                doctor_ok "Discord bridge: the configuration is valid"
            else
                doctor_fail "Discord bridge: invalid configuration ('docker compose exec discord-bridge python main.py --check-config' explains why)"
            fi
            if output="$(compose_tools exec -T discord-bridge python main.py --check-connections 2>&1)"; then
                doctor_ok "Discord bridge: every Econ endpoint is reachable"
            else
                doctor_warn "Discord bridge: $(awk '/NOT reachable/ && n++ < 2 { printf "%s ", $0 }' <<<"$output")"
            fi
        fi
        if [[ -z "$(env_file_value SKINS_PUBLIC_URL '')" ]]; then
            doctor_warn "SKINS_PUBLIC_URL is empty: the Discord avatars will not load (set it in $TOOLS_ENV_FILE)"
        else
            doctor_ok "Discord avatars: $(env_file_value SKINS_PUBLIC_URL '')"
        fi
    elif (( bridge_up )); then
        doctor_info "Discord bridge: idle (no bot token in $BRIDGE_CFG or $TOOLS_ENV_FILE)"
    fi

    # ── native processes of an earlier deploy ──
    if [[ -n "$(legacy_tools_pids | sort -u | head -n 1)" ]]; then
        doctor_warn "Native processes of an earlier deploy are still running: the next start stops them"
    fi

    echo
    if (( DOCTOR_FAILURES > 0 )); then
        log "Doctor: $DOCTOR_FAILURES problem(s), $DOCTOR_WARNINGS warning(s)."
        return 1
    fi
    log "Doctor: no problems, $DOCTOR_WARNINGS warning(s)."
    return 0
}

create_relay_launcher_script() {
	pkill -9 -f "$DEPLOY_RELAY_EXECUTABLE" 2>/dev/null || true
	sleep 1

    print_header "CREATE RELAY LAUNCHER SCRIPT"
    ensure_dir_exists "$SCRIPT_DIR"

    cat > "$RELAY_LAUNCHER_SCRIPT" <<EOF2
#!/usr/bin/env bash
set -Eeuo pipefail

cd "$SERVICE_WORKDIR"
umask 027

LOG_DIR="$LOG_DIR"
RELAY_LOG_FILE="$RELAY_LOG_FILE"
RELAY_SUPERVISOR_LOG_FILE="$RELAY_SUPERVISOR_LOG_FILE"
DEPLOY_RELAY_EXECUTABLE="$DEPLOY_RELAY_EXECUTABLE"
RELAY_EXECUTABLE_NAME="$RELAY_EXECUTABLE_NAME"

mkdir -p "\$LOG_DIR"
touch "\$RELAY_LOG_FILE" "\$RELAY_SUPERVISOR_LOG_FILE"

relay_supervisor_log() {
    echo "[RELAY-SUPERVISOR] \$(date '+%F %T') \$*" | tee -a "\$RELAY_SUPERVISOR_LOG_FILE"
}

relay_log() {
    echo "[RELAY] \$(date '+%F %T') \$*" >> "\$RELAY_LOG_FILE"
}

trap 'relay_supervisor_log "Stop signal received"; exit 0' TERM INT

relay_supervisor_log "Relay launcher started"

if [[ ! -x "\$DEPLOY_RELAY_EXECUTABLE" ]]; then
    relay_log "Executable not found or not executable: \$DEPLOY_RELAY_EXECUTABLE"
    exit 127
fi

relay_log "Starting relay at \$(date '+%F %T')"
set +e
"\$DEPLOY_RELAY_EXECUTABLE" >> "\$RELAY_LOG_FILE" 2>&1
rc=\$?
set -e
relay_log "Relay run finished with rc=\$rc"
exit "\$rc"
EOF2

    chmod +x "$RELAY_LAUNCHER_SCRIPT"
    log "Relay launcher created: $RELAY_LAUNCHER_SCRIPT"
}

create_logrotate_config() {
    print_header "CREATE LOGROTATE CONFIG"

    install_root_file "$LOGROTATE_FILE" 0600 <<EOF2
$SERVER_LOG_FILE $SERVER_SUPERVISOR_LOG_FILE $TOOLS_LOG_FILE $RELAY_LOG_FILE $RELAY_SUPERVISOR_LOG_FILE $GDB_LOG_DIR/*.log {
    daily
    rotate 14
    compress
    delaycompress
    missingok
    notifempty
    copytruncate
    create 0640 $SERVICE_USER $SERVICE_GROUP
}
EOF2

    log "Logrotate config installed: $LOGROTATE_FILE"
}

# ============================================================
# 6. Systemd units (server, relay, replication guard)
# ============================================================
# Stops, disables and resets a unit that systemd still knows, so that the next
# start uses the new unit file.
stop_and_disable_unit() {
    local service_name="$1"
    local unit_files
    unit_files="$(run_sudo systemctl list-unit-files 2>/dev/null || true)"
    if grep -Fq "$service_name" <<<"$unit_files"; then
        run_sudo systemctl stop "$service_name" || true
        run_sudo systemctl disable "$service_name" || true
        run_sudo systemctl reset-failed "$service_name" || true
    fi
}

# install_root_file PATH MODE < file text
# Installs the file read from stdin as root with the given mode.
install_root_file() {
    local target="$1" mode="$2" tmpfile
    tmpfile="$(mktemp)"
    cat > "$tmpfile"
    run_sudo install -m "$mode" "$tmpfile" "$target"
    rm -f "$tmpfile"
}

# write_unit_file UNIT_PATH < unit text
write_unit_file() {
    install_root_file "$1" 0644
}

recreate_server_service_unit() {
    print_header "RECREATE SERVER SYSTEMD SERVICE"

    stop_and_disable_unit "$SERVER_SERVICE_NAME"

    write_unit_file "$SERVER_SERVICE_UNIT_PATH" <<EOF2
[Unit]
Description=MMO Tee Worlds dedicated server with gdb crash logging
After=network-online.target
Wants=network-online.target $GUARD_SERVICE_NAME

[Service]
Type=simple
User=$SERVICE_USER
Group=$SERVICE_GROUP
WorkingDirectory=$SERVICE_WORKDIR
ExecStartPre=/usr/bin/mkdir -p $LOG_DIR $GDB_LOG_DIR
ExecStartPre=/usr/bin/touch $SERVER_LOG_FILE $SERVER_SUPERVISOR_LOG_FILE
ExecStartPre=/usr/bin/chmod +x $SERVER_LAUNCHER_SCRIPT
ExecStart=$SERVER_LAUNCHER_SCRIPT
Restart=always
RestartSec=5
KillMode=control-group
TimeoutStopSec=45
StandardOutput=append:$SERVER_SUPERVISOR_LOG_FILE
StandardError=append:$SERVER_SUPERVISOR_LOG_FILE

[Install]
WantedBy=multi-user.target
EOF2

    log "Server service unit recreated: $SERVER_SERVICE_UNIT_PATH"
}

# Creates (or recreates) the systemd unit of the tools stack, enables it for
# autostart, builds the images and starts the stack.
#   $1 = 1: the tools are the point of the command — without Docker, without
#           images or when the start fails the command fails;
#        0: the tools are skipped with a warning (default: the game server is
#           deployed as well and must not depend on Docker).
recreate_tools_service_unit() {
    local required="${1:-0}"
    print_header "RECREATE TOOLS SYSTEMD SERVICE (DOCKER)"

    if ! ensure_docker; then
        if [[ "$required" == "1" ]]; then
            die "Docker is required for the tools stack ($TOOLS_COMPOSE_FILE): nothing was installed."
        fi
        warn "The tools service ($TOOLS_SERVICE_NAME) is NOT installed; the other services are not affected."
        return 0
    fi
    require_docker
    prepare_tools_stack || return 0
    detect_docker_service

    if [[ "$SERVICE_USER" != "root" && $EUID -ne 0 ]] && ! sudo -u "$SERVICE_USER" "$DOCKER_BIN" info >/dev/null 2>&1; then
        warn "User '$SERVICE_USER' cannot use Docker: the service will fail. Add it to the docker group or set SERVICE_USER=root."
    fi

    stop_and_disable_unit "$TOOLS_SERVICE_NAME"

    # % is a specifier in unit files.
    local docker_bin="${DOCKER_BIN//%/%%}"
    local workdir="${WEB_TOOLS_DIR//%/%%}"
    local log_dir="${LOG_DIR//%/%%}"
    local log_file="${TOOLS_LOG_FILE//%/%%}"
    local docker_service="${DOCKER_SERVICE//%/%%}"

    write_unit_file "$TOOLS_SERVICE_UNIT_PATH" <<EOF2
[Unit]
Description=MMO Tee Worlds tools stack (Docker Compose: Editor Studio, skins_api, Discord bridge, translation editor)
After=network-online.target $docker_service
Wants=network-online.target
Requires=$docker_service

[Service]
Type=oneshot
RemainAfterExit=yes
User=$SERVICE_USER
Group=$SERVICE_GROUP
WorkingDirectory=$workdir
ExecStartPre=/usr/bin/mkdir -p "$log_dir"
ExecStartPre=/usr/bin/touch "$log_file"
# The three core services must be healthy. The Discord bridge is optional
# (it idles without a bot token): it is started afterwards and a failure
# there does not fail the unit — "service tools doctor" reports it.
ExecStart="$docker_bin" compose up -d --wait skins-api editor-studio web-translate-editor
ExecStartPost=-"$docker_bin" compose up -d --no-deps discord-bridge
ExecStop="$docker_bin" compose down --remove-orphans
TimeoutStartSec=1800
TimeoutStopSec=120
StandardOutput=append:$log_file
StandardError=append:$log_file

[Install]
WantedBy=multi-user.target
EOF2

    run_sudo systemctl daemon-reload
    run_sudo systemctl enable "$TOOLS_SERVICE_NAME"
    log "Tools service unit recreated and enabled for autostart: $TOOLS_SERVICE_UNIT_PATH"

    if ! build_tools_images; then
        if [[ "$required" == "1" ]]; then
            die "The images of the tools stack were not built (see the messages above)."
        fi
        warn "The tools service was installed but not started: fix the problem and run 'sudo $0 service tools start'."
        return 0
    fi

    if run_sudo systemctl start "$TOOLS_SERVICE_NAME"; then
        log "Tools service started."
        tools_service_report
        return 0
    fi

    warn "Tools service did not start."
    tools_diagnostics
    if [[ "$required" == "1" ]]; then
        die "The tools service did not start (see the diagnostics above)."
    fi
}

recreate_relay_service_unit() {
    print_header "RECREATE RELAY SYSTEMD SERVICE"

    stop_and_disable_unit "$RELAY_SERVICE_NAME"

    write_unit_file "$RELAY_SERVICE_UNIT_PATH" <<EOF2
[Unit]
Description=MMO Tee Worlds relay server
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=$SERVICE_USER
Group=$SERVICE_GROUP
WorkingDirectory=$SERVICE_WORKDIR
ExecStartPre=/usr/bin/mkdir -p $LOG_DIR
ExecStartPre=/usr/bin/touch $RELAY_LOG_FILE $RELAY_SUPERVISOR_LOG_FILE
ExecStartPre=/usr/bin/chmod +x $RELAY_LAUNCHER_SCRIPT
ExecStart=$RELAY_LAUNCHER_SCRIPT
Restart=always
RestartSec=5
KillMode=control-group
TimeoutStopSec=45
StandardOutput=append:$RELAY_SUPERVISOR_LOG_FILE
StandardError=append:$RELAY_SUPERVISOR_LOG_FILE

[Install]
WantedBy=multi-user.target
EOF2

    log "Relay service unit recreated: $RELAY_SERVICE_UNIT_PATH"
}

bootstrap_runtime() {
    print_header "BOOTSTRAP RUNTIME"

    ensure_dir_exists "$PROJECT_DIR"
    ensure_dir_exists "$BUILD_DIR"
    ensure_dir_exists "$SCRIPT_DIR"
    ensure_dir_exists "$GDB_LOG_DIR"

    run_sudo mkdir -p "$LOG_DIR"
    run_sudo touch "$SERVER_LOG_FILE" "$SERVER_SUPERVISOR_LOG_FILE" "$RELAY_LOG_FILE" "$RELAY_SUPERVISOR_LOG_FILE"
    run_sudo chmod 0640 "$SERVER_LOG_FILE" "$SERVER_SUPERVISOR_LOG_FILE" "$RELAY_LOG_FILE" "$RELAY_SUPERVISOR_LOG_FILE" || true

    create_server_launcher_script
    create_relay_launcher_script
    create_logrotate_config

    log "Bootstrap completed."
}

recreate_replication_guard_unit() {
    [[ -f "$GUARD_SCRIPT" ]] || die "Replication guard not found: $GUARD_SCRIPT"
    write_unit_file "$GUARD_UNIT_PATH" <<EOF2
[Unit]
Description=MMO replication guard
BindsTo=$SERVER_SERVICE_NAME
After=$SERVER_SERVICE_NAME network-online.target

[Service]
Type=simple
User=root
ExecStart=/bin/sh $GUARD_SCRIPT
Restart=always
RestartSec=10
StandardOutput=journal
StandardError=journal
EOF2
    # Never overwrite an operator's topology mapping.
    if ! run_sudo test -e /etc/mrpg/replication-guard.conf; then
        run_sudo install -d -m 700 /etc/mrpg
        local primary_ids="" replica_ids="" local_id=""
        case "${GUARD_ROLE:-}" in
            primary|replica)
                local_id="$(run_sudo timeout -k 2 10 mariadb --protocol=socket --connect-timeout=5 -N -e 'SELECT @@global.server_id' 2>/dev/null)" || die "Cannot read local MariaDB server_id for GUARD_ROLE"
                [[ "$local_id" =~ ^[1-9][0-9]*$ ]] || die "Invalid local MariaDB server_id"
                if [[ "$GUARD_ROLE" == primary ]]; then primary_ids="$local_id"; else replica_ids="$local_id"; fi
                ;;
            "") ;;
            *) die "GUARD_ROLE must be primary or replica" ;;
        esac
        run_sudo sh -c 'umask 077; printf "# Root-owned trusted shell configuration.\nPRIMARY_IDS=%s\nREPLICA_IDS=%s\n" "$1" "$2" > /etc/mrpg/replication-guard.conf' sh "$primary_ids" "$replica_ids"
        if [[ -z "$primary_ids$replica_ids" ]]; then
            warn "Configure /etc/mrpg/replication-guard.conf with actual server IDs before starting the server."
        fi
    fi
}

install_or_reinstall_services() {
    print_header "INSTALL OR REINSTALL SERVICES"
    bootstrap_runtime
    recreate_server_service_unit
    recreate_replication_guard_unit
    recreate_tools_service_unit
    recreate_relay_service_unit
    run_sudo systemctl daemon-reload
    run_sudo systemctl enable "$SERVER_SERVICE_NAME"
    run_sudo systemctl enable "$RELAY_SERVICE_NAME"
    run_sudo systemctl reset-failed "$SERVER_SERVICE_NAME" || true
    run_sudo systemctl reset-failed "$TOOLS_SERVICE_NAME" || true
    run_sudo systemctl reset-failed "$RELAY_SERVICE_NAME" || true
    log "Services installation completed."
}

# ============================================================
# 7. Service lifecycle (relay, tools)
# ============================================================
ensure_relay_service() {
    print_header "ENSURE RELAY SERVICE"

    if [[ ! -f "$RELAY_SERVICE_UNIT_PATH" ]]; then
        log "Relay service unit not found: $RELAY_SERVICE_UNIT_PATH — creating."
        recreate_relay_service_unit
        run_sudo systemctl daemon-reload
        run_sudo systemctl enable "$RELAY_SERVICE_NAME"
        run_sudo systemctl start "$RELAY_SERVICE_NAME"
        log "Relay service installed, enabled for autostart and started."
    else
        log "Relay service unit already exists: $RELAY_SERVICE_UNIT_PATH — restarting."
        run_sudo systemctl enable "$RELAY_SERVICE_NAME" || true
        run_sudo systemctl daemon-reload || true
        if ! run_sudo systemctl restart "$RELAY_SERVICE_NAME"; then
            warn "Relay service restart failed, trying plain start."
            run_sudo systemctl start "$RELAY_SERVICE_NAME" || die "Failed to start relay service: $RELAY_SERVICE_NAME"
        fi
        log "Relay service restarted and enabled for autostart."
    fi
}

# Called by "deploy.sh build": the unit is created when it is missing, otherwise
# the images are rebuilt and the stack is restarted. A problem with Docker never
# stops the update of the game server.
ensure_tools_service() {
    print_header "ENSURE TOOLS SERVICE (DOCKER)"

    if ! ensure_docker; then
        warn "Docker is not available: the tools stack is not updated."
        return 0
    fi

    if [[ ! -f "$TOOLS_SERVICE_UNIT_PATH" ]]; then
        log "Tools service unit not found: $TOOLS_SERVICE_UNIT_PATH — creating."
        recreate_tools_service_unit
        return 0
    fi

    prepare_tools_stack || return 0
    if ! build_tools_images; then
        warn "The tools stack was not updated."
        return 0
    fi
    run_sudo systemctl daemon-reload || true
    run_sudo systemctl enable "$TOOLS_SERVICE_NAME" || true
    if run_sudo systemctl restart "$TOOLS_SERVICE_NAME"; then
        log "Tools service rebuilt, restarted and enabled for autostart."
        tools_service_report
    else
        warn "Tools service restart failed."
        tools_diagnostics
    fi
}

# ============================================================
# 8. Build cleanup
# ============================================================
clear_build_dir() {
    print_header "CLEAR BUILD DIRECTORY"

    [[ -d "$PROJECT_DIR" ]] || die "Project directory not found: $PROJECT_DIR"

    if [[ -d "$BUILD_DIR" ]]; then
        find "$BUILD_DIR" -mindepth 1 -delete
        log "Build directory cleared: $BUILD_DIR"
    else
        log "Build directory does not exist, nothing to clear."
    fi
}

validate_boolean_flag() {
    local name="$1"
    local value="$2"

    case "$value" in
        0|1) ;;
        *)
            die "$name must be 0 or 1, got: $value"
            ;;
    esac
}

# ============================================================
# 9. Git
# ============================================================
git_update() {
    print_header "UPDATE GIT REPOSITORY" >&2

    [[ -d "$PROJECT_DIR/.git" ]] || die "Not a git repository: $PROJECT_DIR"

    cd "$PROJECT_DIR"

    local old_head=""
    local new_head=""

    old_head="$(git rev-parse HEAD 2>/dev/null || true)"
    git pull --ff-only >&2
    new_head="$(git rev-parse HEAD)"

    log "Git repository updated." >&2

    if [[ -n "$old_head" && "$old_head" != "$new_head" ]]; then
        printf '%s|%s\n' "$old_head" "$new_head"
    fi
}

# ============================================================
# 10. Build helpers
# ============================================================
get_cmake_build_type() {
    case "$1" in
        debug|asan) echo "Debug" ;;
        release) echo "Release" ;;
        *) return 1 ;;
    esac
}

needs_reconfigure() {
    local build_mode="$1"
    local previous_mode=""

    [[ -f "$LAST_BUILD_MODE_FILE" ]] && previous_mode="$(cat "$LAST_BUILD_MODE_FILE")"

    [[ ! -f "$BUILD_DIR/CMakeCache.txt" ]] && return 0
    [[ "$previous_mode" != "$build_mode" ]] && return 0

    return 1
}

configure_build() {
    local build_mode="$1"

    ensure_dir_exists "$BUILD_DIR"
    cd "$BUILD_DIR"

    if ! needs_reconfigure "$build_mode"; then
        log "CMake configuration is current. Reconfigure skipped."
        return 0
    fi

    log "Reconfiguring CMake for mode: $build_mode"
    rm -f CMakeCache.txt

    case "$build_mode" in
        debug)
            cmake "$PROJECT_DIR" -DCMAKE_BUILD_TYPE=Debug
            ;;
        asan)
            cmake "$PROJECT_DIR" \
                -DCMAKE_BUILD_TYPE=Debug \
                -DCMAKE_C_FLAGS="-fsanitize=address -g -fno-omit-frame-pointer" \
                -DCMAKE_CXX_FLAGS="-fsanitize=address -g -fno-omit-frame-pointer" \
                -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address" \
                -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address"
            ;;
        release)
            cmake "$PROJECT_DIR" -DCMAKE_BUILD_TYPE=Release
            ;;
        *)
            die "Unknown build mode: $build_mode"
            ;;
    esac

    echo "$build_mode" > "$LAST_BUILD_MODE_FILE"
    log "CMake configured successfully."
}

build_project() {
    local build_mode="$1"
    local build_type
    build_type="$(get_cmake_build_type "$build_mode")"

    cd "$BUILD_DIR"

    rm -f "$EXECUTABLE_IN_BUILD_DIR" "$TESTRUNNER_IN_BUILD_DIR" || true

    log "Building server..."
    cmake --build . --config "$build_type"
    log "Server build completed successfully."
}

build_relay() {
    local build_mode="$1"
    local build_type
    build_type="$(get_cmake_build_type "$build_mode")"

    cd "$BUILD_DIR"

    rm -f "$RELAY_IN_BUILD_DIR" || true

    log "Building relay ($RELAY_EXECUTABLE_NAME)..."
    cmake --build . --config "$build_type" --target "$RELAY_EXECUTABLE_NAME"
    log "Relay build completed successfully."
}

# copy_executable SOURCE TARGET LABEL
# A build artifact is copied next to the other deployed binaries and made executable.
copy_executable() {
    local source="$1" target="$2" label="$3"
    if [[ -f "$source" ]]; then
        cp -f "$source" "$target"
        chmod +x "$target"
        log "Copied $label: $target"
    else
        warn "$label not found after build: $source"
    fi
}

copy_artifacts() {
    print_header "COPY BUILD ARTIFACTS"

    ensure_dir_exists "$SCRIPT_DIR"

    copy_executable "$EXECUTABLE_IN_BUILD_DIR" "$DEPLOY_EXECUTABLE" "executable"
    copy_executable "$TESTRUNNER_IN_BUILD_DIR" "$DEPLOY_TESTRUNNER" "test runner"
    copy_executable "$RELAY_IN_BUILD_DIR" "$DEPLOY_RELAY_EXECUTABLE" "relay executable"
}

# Common start of every build command: the project must exist, the code is
# updated from git and CMake is configured for the mode.
update_and_configure() {
    local build_mode="$1"

    [[ -d "$PROJECT_DIR" ]] || die "Project directory not found: $PROJECT_DIR"

    # --- Обновление кода из git ---
    git_update >/dev/null

    # --- Конфигурация CMake ---
    configure_build "$build_mode"
}

# Everything a full build produces: server, test runner and relay.
build_all_artifacts() {
    local build_mode="$1"

    build_project "$build_mode"
    build_relay "$build_mode"
    copy_artifacts
}

update_and_build() {
    local build_mode="$1"

    print_header "UPDATE AND BUILD: $build_mode"

    update_and_configure "$build_mode"
    build_all_artifacts "$build_mode"
    bootstrap_runtime

    # --- Сервис релея: создать при отсутствии (с автозапуском), иначе перезапустить ---
    ensure_relay_service

    # --- Утилиты в Docker: создать сервис при отсутствии (с автозапуском), иначе пересобрать образы и перезапустить ---
    ensure_tools_service

    if [[ "$AUTO_RESTART_SERVICE" == "1" && -f "$SERVER_SERVICE_UNIT_PATH" ]]; then
        print_header "AUTO RESTART SERVER SERVICE"
        run_sudo systemctl daemon-reload || true
        run_sudo systemctl reset-failed "$SERVER_SERVICE_NAME" || true
        if run_sudo systemctl restart "$SERVER_SERVICE_NAME"; then
            log "Server service restarted automatically after build."
        else
            warn "Automatic restart failed for server service."
        fi
    fi

    log "Update and build completed for mode: $build_mode"
}

build_only_no_restart() {
    local build_mode="$1"

    print_header "BUILD ONLY (NO RESTART): $build_mode"

    update_and_configure "$build_mode"
    build_all_artifacts "$build_mode"

    log "Build only completed for mode: $build_mode (no service restart, no notifications)"
}

update_relay_only() {
    local build_mode="$1"

    print_header "UPDATE AND BUILD RELAY: $build_mode"

    update_and_configure "$build_mode"

    # --- Сборка релея ---
    build_relay "$build_mode"

    ensure_dir_exists "$SCRIPT_DIR"
    copy_executable "$RELAY_IN_BUILD_DIR" "$DEPLOY_RELAY_EXECUTABLE" "relay executable"

    bootstrap_runtime

    # --- Сервис релея: создать при отсутствии (с автозапуском), иначе перезапустить ---
    ensure_relay_service

    log "Relay update and build completed for mode: $build_mode"
}

# ============================================================
# 11. Debug / test helpers
# ============================================================
prepare_for_debug_run() {
    local tool_name="$1"
    local target_path="$2"
    local hint="$3"

    if [[ ! -f "$target_path" ]]; then
        echo "[ERROR] Executable not found for $tool_name: $target_path"
        echo "[HINT] Build first: $hint"
        return 1
    fi

    cd "$(dirname "$target_path")" || {
        echo "[ERROR] Failed to change directory to $(dirname "$target_path")"
        return 1
    }
}

run_with_asan_deploy() {
    print_header "RUN WITH ASAN"

    prepare_for_debug_run "ASan" "$DEPLOY_EXECUTABLE" "build mode ASan" || return 1

    local asan_log_file="$ASAN_DEBUG_LOG_FILENAME"
    rm -f "$asan_log_file" || true

    export ASAN_OPTIONS="abort_on_error=0:halt_on_error=0:verbosity=1:print_stats=1:log_path=${asan_log_file}:symbolize=1:external_symbolizer_path=/usr/bin/llvm-symbolizer:alloc_dealloc_mismatch=0"

    "./$EXECUTABLE_NAME"

    if compgen -G "${asan_log_file}*" > /dev/null; then
        log "ASan log found near: $(pwd)/$asan_log_file*"
    else
        warn "ASan log file not found."
    fi
}

run_with_valgrind_deploy() {
    print_header "RUN WITH VALGRIND"

    require_command valgrind
    prepare_for_debug_run "Valgrind" "$DEPLOY_EXECUTABLE" "build mode Debug or ASan" || return 1

    local report
    report="valgrind_report_${EXECUTABLE_NAME}_$(date +%F_%H%M%S).txt"

    valgrind \
        --tool=memcheck \
        --leak-check=full \
        --show-leak-kinds=all \
        --track-origins=yes \
        --log-file="$report" \
        "./$EXECUTABLE_NAME"

    log "Valgrind report saved to: $(pwd)/$report"
}

run_with_gdb_deploy() {
    print_header "RUN WITH GDB"

    require_command gdb
    prepare_for_debug_run "GDB" "$DEPLOY_EXECUTABLE" "build mode Debug or ASan" || return 1

    ensure_dir_exists "$GDB_LOG_DIR"

    local stamp
    local gdb_log_file
    local gdb_commands_file

    stamp="$(date +%F_%H%M%S_%N)"
    gdb_log_file="$GDB_LOG_DIR/gdb_log_${stamp}_${EXECUTABLE_NAME}_deploy.log"
    gdb_commands_file="$(mktemp /tmp/gdb_commands.XXXXXX)"

    cat > "$gdb_commands_file" <<EOF2
set pagination off
set logging overwrite on
set logging file $gdb_log_file
set logging enabled on
$GDB_CRASH_REPORT_COMMANDS
EOF2

    gdb -q --command="$gdb_commands_file" --args "./$EXECUTABLE_NAME"
    rm -f "$gdb_commands_file"

    log "GDB session ended. Log file: $gdb_log_file"
}

run_tests_from_deploy_dir() {
    print_header "RUN TESTS"

    if [[ ! -f "$DEPLOY_TESTRUNNER" ]]; then
        echo "[ERROR] Test runner not found: $DEPLOY_TESTRUNNER"
        echo "[HINT] Build project first and ensure tests are copied."
        return 1
    fi

    cd "$SCRIPT_DIR" || die "Failed to change directory to $SCRIPT_DIR"

    if "./$TESTRUNNER_NAME"; then
        log "Tests completed successfully."
    else
        warn "Tests failed or were interrupted."
    fi
}

# ============================================================
# 12. Service management
# ============================================================
service_is_active() {
    local service_name="$1"
    run_sudo systemctl is-active --quiet "$service_name"
}

get_service_toggle_action() {
    local service_name="$1"
    if service_is_active "$service_name"; then
        echo "stop"
    else
        echo "start"
    fi
}

show_service_toggle_status() {
    local label="$1"
    local service_name="$2"
    local next_action

    next_action="$(get_service_toggle_action "$service_name")"
    if [[ "$next_action" == "stop" ]]; then
        echo "$label: RUNNING (available action: stop)"
    else
        echo "$label: STOPPED (available action: start)"
    fi
}

show_service_status() {
    local service_name="$1"
    print_header "SERVICE STATUS: $service_name"
    run_sudo systemctl status "$service_name" --no-pager || true
}

control_service() {
    local service_name="$1"
    local action="$2"

    case "$action" in
        start|stop|restart)
            ;;
        *)
            die "Unknown service action: $action"
            ;;
    esac

    print_header "SERVICE ACTION: $service_name $action"
    if run_sudo systemctl "$action" "$service_name"; then
        log "Service action completed: $service_name $action"
    else
        warn "Service action failed: $service_name $action"
    fi

    show_service_status "$service_name"
}

show_service_logs() {
    local service_name="$1"
    print_header "SERVICE LOGS: $service_name"
    run_sudo journalctl -u "$service_name" -n 50 --no-pager || true
    if [[ "$service_name" == "$TOOLS_SERVICE_NAME" ]]; then
        print_header "TOOLS SERVICE LOG FILE"
        run_sudo tail -n 50 "$TOOLS_LOG_FILE" 2>/dev/null || true
        print_header "TOOLS CONTAINERS"
        if docker_available; then
            compose_tools logs --tail=50 || true
        else
            echo "Docker is not available."
        fi
    fi
}

show_all_logs_summary() {
    print_header "LOG FILES"
    echo "Server supervisor log: $SERVER_SUPERVISOR_LOG_FILE"
    echo "Server runtime log:    $SERVER_LOG_FILE"
    echo "Tools service log:     $TOOLS_LOG_FILE"
    echo "Relay supervisor log:  $RELAY_SUPERVISOR_LOG_FILE"
    echo "Relay runtime log:     $RELAY_LOG_FILE"
    echo "GDB crash logs dir:    $GDB_LOG_DIR"
}

# ============================================================
# 13. Debug process management
# ============================================================
show_debug_processes() {
    print_header "DEBUG PROCESSES"

    echo "--- GDB ---"
    pgrep -af "gdb .*$EXECUTABLE_NAME" || echo "No GDB processes found."

    echo "--- Valgrind ---"
    pgrep -af "valgrind.*$EXECUTABLE_NAME" || echo "No Valgrind processes found."

    echo "--- Direct executable runs ---"
    pgrep -af "$EXECUTABLE_NAME" | grep -Ev '(gdb|valgrind|systemctl)' || echo "No direct executable processes found."

    echo "--- Relay ---"
    pgrep -af "$RELAY_EXECUTABLE_NAME" | grep -Ev '(gdb|valgrind|systemctl)' || echo "No relay processes found."

    echo "--- Tools (native processes of an earlier deploy) ---"
    local pid found=0
    while read -r pid; do
        [[ -n "$pid" ]] || continue
        found=1
        tr '\0' ' ' < "/proc/$pid/cmdline" 2>/dev/null || true
        echo
    done < <(legacy_tools_pids | sort -u)
    [[ "$found" == 1 ]] || echo "No native tools processes found (the tools run in Docker)."
}

kill_debug_processes() {
    print_header "KILL DEBUG PROCESSES"

    pkill -TERM -f "gdb .*$EXECUTABLE_NAME" 2>/dev/null || true
    pkill -TERM -f "valgrind.*$EXECUTABLE_NAME" 2>/dev/null || true
    pkill -TERM -f "$DEPLOY_EXECUTABLE" 2>/dev/null || true
    pkill -TERM -f "$DEPLOY_RELAY_EXECUTABLE" 2>/dev/null || true
    stop_legacy_tools_processes

    sleep 2

    pkill -KILL -f "gdb .*$EXECUTABLE_NAME" 2>/dev/null || true
    pkill -KILL -f "valgrind.*$EXECUTABLE_NAME" 2>/dev/null || true
    pkill -KILL -f "$DEPLOY_EXECUTABLE" 2>/dev/null || true
    pkill -KILL -f "$DEPLOY_RELAY_EXECUTABLE" 2>/dev/null || true

    log "Kill requests sent for debug processes."
}

# ============================================================
# 14. CLI
# ============================================================
print_usage() {
    cat <<EOF2
Usage:
  $0 menu
  $0 config
  $0 build <debug|asan|release>
  $0 build-only <debug|asan|release>  # сборка без перезапуска сервисов и уведомлений
  $0 build-relay <debug|asan|release> # обновление и сборка только релея с запуском через сервис
  $0 service <install|reinstall|server|tools|relay|all>
  $0 service tools <install|start|stop|restart|status|logs|build|doctor>
      install  создать сервис mmoteeworlds-tools, включить автозапуск, собрать образы и запустить
               (git и cmake не нужны; без Docker: INSTALL_DOCKER=1 ставит Docker CE)
      doctor   проверить весь стек утилит и подсказать, что исправить
      build    пересобрать образы и перезапустить стек
  $0 run <gdb|valgrind|asan>
  $0 test
  $0 clean
  $0 bootstrap
  $0 debug <ps|kill>
EOF2
}

handle_cli() {
    local command="${1:-menu}"

    case "$command" in
        menu)
            main_menu
            ;;
        config)
            show_config_summary
            ;;
        build)
            local mode="${2:-}"
            [[ -n "$mode" ]] || die "Build mode is required: debug | asan | release"
            update_and_build "$mode"
            ;;
        build-only)
            local mode="${2:-}"
            [[ -n "$mode" ]] || die "Build mode is required: debug | asan | release"
            build_only_no_restart "$mode"
            ;;
        build-relay)
            local mode="${2:-}"
            [[ -n "$mode" ]] || die "Build mode is required: debug | asan | release"
            update_relay_only "$mode"
            ;;
        service)
            local target="${2:-all}"
            local action="${3:-}"
            case "$target" in
                install|reinstall|recreate)
                    install_or_reinstall_services
                    ;;
                server)
                    case "$action" in
                        toggle|"") control_service "$SERVER_SERVICE_NAME" "$(get_service_toggle_action "$SERVER_SERVICE_NAME")" ;;
                        start|stop|restart) control_service "$SERVER_SERVICE_NAME" "$action" ;;
                        status) show_service_status "$SERVER_SERVICE_NAME" ;;
                        logs) show_service_logs "$SERVER_SERVICE_NAME"; show_all_logs_summary ;;
                        *) die "Unknown server service action: $action" ;;
                    esac
                    ;;
                tools)
                    case "$action" in
                        toggle|"") control_service "$TOOLS_SERVICE_NAME" "$(get_service_toggle_action "$TOOLS_SERVICE_NAME")" ;;
                        start|stop|restart)
                            control_service "$TOOLS_SERVICE_NAME" "$action"
                            if [[ "$action" != "stop" ]] && ! service_is_active "$TOOLS_SERVICE_NAME"; then
                                tools_diagnostics
                                die "The tools service did not $action (see the diagnostics above)."
                            fi
                            ;;
                        status) show_service_status "$TOOLS_SERVICE_NAME" ;;
                        logs) show_service_logs "$TOOLS_SERVICE_NAME"; show_all_logs_summary ;;
                        install) recreate_tools_service_unit 1 ;;
                        build)
                            if [[ ! -f "$TOOLS_SERVICE_UNIT_PATH" ]]; then
                                log "Tools service unit not found: $TOOLS_SERVICE_UNIT_PATH — creating."
                                recreate_tools_service_unit 1
                            elif ! build_tools_images; then
                                die "The images of the tools stack were not built (see the messages above)."
                            else
                                control_service "$TOOLS_SERVICE_NAME" restart
                                if service_is_active "$TOOLS_SERVICE_NAME"; then
                                    tools_service_report
                                else
                                    tools_diagnostics
                                    die "The tools service did not restart (see the diagnostics above)."
                                fi
                            fi
                            ;;
                        doctor|check) tools_doctor ;;
                        *) die "Unknown tools service action: $action" ;;
                    esac
                    ;;
                relay)
                    case "$action" in
                        toggle|"") control_service "$RELAY_SERVICE_NAME" "$(get_service_toggle_action "$RELAY_SERVICE_NAME")" ;;
                        start|stop|restart) control_service "$RELAY_SERVICE_NAME" "$action" ;;
                        status) show_service_status "$RELAY_SERVICE_NAME" ;;
                        logs) show_service_logs "$RELAY_SERVICE_NAME"; show_all_logs_summary ;;
                        *) die "Unknown relay service action: $action" ;;
                    esac
                    ;;
                all)
                    case "$action" in
                        start)
                            control_service "$SERVER_SERVICE_NAME" start
                            control_service "$TOOLS_SERVICE_NAME" start
                            [[ -f "$RELAY_SERVICE_UNIT_PATH" ]] && control_service "$RELAY_SERVICE_NAME" start
                            ;;
                        stop)
                            [[ -f "$RELAY_SERVICE_UNIT_PATH" ]] && control_service "$RELAY_SERVICE_NAME" stop
                            control_service "$TOOLS_SERVICE_NAME" stop
                            control_service "$SERVER_SERVICE_NAME" stop
                            ;;
                        restart)
                            control_service "$SERVER_SERVICE_NAME" restart
                            [[ -f "$RELAY_SERVICE_UNIT_PATH" ]] && control_service "$RELAY_SERVICE_NAME" restart
                            control_service "$TOOLS_SERVICE_NAME" restart
                            ;;
                        status)
                            show_service_toggle_status "Server" "$SERVER_SERVICE_NAME"
                            show_service_status "$SERVER_SERVICE_NAME"
                            echo
                            show_service_toggle_status "Tools" "$TOOLS_SERVICE_NAME"
                            show_service_status "$TOOLS_SERVICE_NAME"
                            echo
                            show_service_toggle_status "Relay" "$RELAY_SERVICE_NAME"
                            show_service_status "$RELAY_SERVICE_NAME"
                            show_all_logs_summary
                            ;;
                        logs)
                            show_service_logs "$SERVER_SERVICE_NAME"
                            show_service_logs "$TOOLS_SERVICE_NAME"
                            [[ -f "$RELAY_SERVICE_UNIT_PATH" ]] && show_service_logs "$RELAY_SERVICE_NAME"
                            show_all_logs_summary
                            ;;
                        *) die "Unknown all-services action: $action" ;;
                    esac
                    ;;
                *)
                    die "Unknown service target: $target"
                    ;;
            esac
            ;;
        run)
            local tool="${2:-}"
            case "$tool" in
                gdb) run_with_gdb_deploy ;;
                valgrind) run_with_valgrind_deploy ;;
                asan) run_with_asan_deploy ;;
                *) die "Unknown run target: $tool" ;;
            esac
            ;;
        test)
            run_tests_from_deploy_dir
            ;;
        clean)
            clear_build_dir
            ;;
        bootstrap)
            bootstrap_runtime
            ;;
        debug)
            local action="${2:-ps}"
            case "$action" in
                ps) show_debug_processes ;;
                kill) kill_debug_processes ;;
                *) die "Unknown debug action: $action" ;;
            esac
            ;;
        help|-h|--help)
            print_usage
            ;;
        *)
            die "Unknown command: $command"
            ;;
    esac
}

# ============================================================
# 15. Menu
# ============================================================
main_menu() {
    while true; do
        print_header "MAIN MENU"

        echo "--- Build ---"
        echo "1.  Update and build (Debug)"
        echo "2.  Update and build (ASan)"
        echo "3.  Update and build (Release)"
        echo "4.  Build only (no restart)"
        echo "5.  Update and build relay (Debug)"
        echo "6.  Update and build relay (ASan)"
        echo "7.  Update and build relay (Release)"

        echo "--- Run / Debug ---"
        echo "8.  Run with GDB"
        echo "9.  Run with Valgrind"
        echo "10. Run with ASan"

        echo "--- Tests ---"
        echo "11. Run tests"

        echo "--- Services ---"
        echo "12. Show all service status"
        echo "13. Toggle server service ($(get_service_toggle_action "$SERVER_SERVICE_NAME"))"
        echo "14. Restart server service"
        echo "15. Toggle tools service ($(get_service_toggle_action "$TOOLS_SERVICE_NAME"))"
        echo "16. Restart tools service"
        echo "17. Toggle relay service ($(get_service_toggle_action "$RELAY_SERVICE_NAME"))"
        echo "18. Restart relay service"
        echo "19. Show all service logs"

        echo "--- Debug processes ---"
        echo "20. Show debug processes"
        echo "21. Kill debug processes"

        echo "--- Other ---"
        echo "22. Clear build directory"
        echo "23. Reinstall services and logger"
        echo "24. Show config summary"
        echo "25. Tools: check the stack (doctor)"
        echo "26. Tools: install or reinstall the service (autostart)"
        echo "0.  Exit"

        read -r -p "Enter your choice: " choice

        case "$choice" in
            1) update_and_build "debug" ;;
            2) update_and_build "asan" ;;
            3) update_and_build "release" ;;
            4) prompt_build_only_mode ;;
            5) update_relay_only "debug" ;;
            6) update_relay_only "asan" ;;
            7) update_relay_only "release" ;;
            8) run_with_gdb_deploy ;;
            9) run_with_valgrind_deploy ;;
            10) run_with_asan_deploy ;;
            11) run_tests_from_deploy_dir ;;
            12) show_service_toggle_status "Server" "$SERVER_SERVICE_NAME"; show_service_status "$SERVER_SERVICE_NAME"; echo; show_service_toggle_status "Tools" "$TOOLS_SERVICE_NAME"; show_service_status "$TOOLS_SERVICE_NAME"; echo; show_service_toggle_status "Relay" "$RELAY_SERVICE_NAME"; show_service_status "$RELAY_SERVICE_NAME"; show_all_logs_summary ;;
            13) control_service "$SERVER_SERVICE_NAME" "$(get_service_toggle_action "$SERVER_SERVICE_NAME")" ;;
            14) control_service "$SERVER_SERVICE_NAME" "restart" ;;
            15) control_service "$TOOLS_SERVICE_NAME" "$(get_service_toggle_action "$TOOLS_SERVICE_NAME")" ;;
            16) control_service "$TOOLS_SERVICE_NAME" "restart" ;;
            17) control_service "$RELAY_SERVICE_NAME" "$(get_service_toggle_action "$RELAY_SERVICE_NAME")" ;;
            18) control_service "$RELAY_SERVICE_NAME" "restart" ;;
            19) show_service_logs "$SERVER_SERVICE_NAME"; show_service_logs "$TOOLS_SERVICE_NAME"; show_service_logs "$RELAY_SERVICE_NAME"; show_all_logs_summary ;;
            20) show_debug_processes ;;
            21) kill_debug_processes ;;
            22) clear_build_dir ;;
            23) install_or_reinstall_services ;;
            24) show_config_summary ;;
            25) tools_doctor || true ;;
            26) recreate_tools_service_unit || true ;;
            0)
                echo "Goodbye."
                break
                ;;
            *)
                echo "[ERROR] Invalid choice: $choice"
                ;;
        esac
    done
}

prompt_build_only_mode() {
    local build_mode=""
    read -r -p "Enter build mode (debug/asan/release): " build_mode

    case "$build_mode" in
        debug|asan|release)
            build_only_no_restart "$build_mode"
            ;;
        *)
            echo "[ERROR] Invalid build mode: $build_mode"
            ;;
    esac
}

# ============================================================
# 16. Main entry point
# ============================================================
main() {
    local command="${1:-menu}"

    case "$command" in
        help|-h|--help)
            print_usage
            exit 0
            ;;
    esac

    check_dependencies "$command"
    check_optional_dependencies
    validate_config "$command"

    validate_boolean_flag "AUTO_RESTART_SERVICE" "$AUTO_RESTART_SERVICE"
    validate_boolean_flag "TOOLS_FIX_PERMISSIONS" "$TOOLS_FIX_PERMISSIONS"
    validate_boolean_flag "INSTALL_DOCKER" "$INSTALL_DOCKER"

    # bootstrap_runtime is called by the commands that need it (bootstrap, build,
    # build-relay), after the new binaries exist.
    handle_cli "$@"
}

main "$@"