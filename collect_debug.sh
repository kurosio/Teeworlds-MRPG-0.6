#!/usr/bin/env bash
# collect_debug.sh — сбор полной диагностики сбоя MMO Tee Worlds.
#
# Назначение: за один запуск собрать всю информацию, нужную для быстрого
# исправления сбоя деплоя / сборки / сервиса — систему, git, сборку, сервисы,
# логи, конфиги (с маскированием секретов), процессы, сеть/БД и автоматические
# проверки PASS/FAIL/WARN.
#
# Использование:
#   ./collect_debug.sh                  # полный сбор в $LOG_DIR/crashes/<дата_время>/
#   ./collect_debug.sh --quick          # только быстрые разделы (без полных логов)
#   ./collect_debug.sh --tar            # + упаковать в .tar.gz
#   ./collect_debug.sh --output DIR     # заданный каталог результата
#   ./collect_debug.sh --since "2 hours ago"   # journalctl --since
#   ./collect_debug.sh --no-redact      # НЕ маскировать пароли (не рекомендуется)
#   ./collect_debug.sh --help
#
# Переменные окружения (те же имена, что в deploy.sh — скрипт самодостаточен
# и не требует запуска через deploy.sh):
#   PROJECT_DIR, BUILD_DIR, SCRIPT_DIR, LOG_DIR, GDB_LOG_DIR,
#   EXECUTABLE_NAME, RELAY_EXECUTABLE_NAME, SERVER_SERVICE_NAME,
#   RELAY_SERVICE_NAME, GUARD_SERVICE_NAME, SERVER_LOG_FILE, RELAY_LOG_FILE, ...
#
# Выход: каталог debug_bundle_<дата>_<время>/ с файлами 00_..10_*.txt,
# manifest.txt, checksums.txt и сводкой в stdout. Код возврата 0 — сбор
# удался (даже если проверки FAIL), 1 — сломался сам коллектор.
#
# Скрипт намеренно НЕ использует `set -e`: отсутствие systemd, cmake, gdb,
# прав root и т.п. не должно ронять сбор — вместо этого в файл пишется
# "NOT AVAILABLE: <причина>".
set -uo pipefail
umask 077

export LANG=C
export LC_ALL=C

# ============================================================
# 0. Аргументы и конфигурация
# ============================================================
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="${PROJECT_DIR:-}"
if [[ -z "$PROJECT_DIR" ]]; then
    if [[ -d "$SCRIPT_DIR/.git" ]]; then PROJECT_DIR="$SCRIPT_DIR";
    else PROJECT_DIR="/root/Teeworlds-MRPG-0.6"; fi
fi
BUILD_DIR="${BUILD_DIR:-$PROJECT_DIR/build}"
LOG_DIR="${LOG_DIR:-/root/mmorpg/mmoteeworlds}"
GDB_LOG_DIR="${GDB_LOG_DIR:-$LOG_DIR/gdb}"
EXECUTABLE_NAME="${EXECUTABLE_NAME:-mmoteeworlds_srv}"
RELAY_EXECUTABLE_NAME="${RELAY_EXECUTABLE_NAME:-mmoteeworlds_relay}"
TESTRUNNER_NAME="${TESTRUNNER_NAME:-testrunner}"
SERVER_SERVICE_NAME="${SERVER_SERVICE_NAME:-mmoteeworlds-server.service}"
RELAY_SERVICE_NAME="${RELAY_SERVICE_NAME:-mmoteeworlds-relay.service}"
GUARD_SERVICE_NAME="${GUARD_SERVICE_NAME:-mmoteeworlds-replication-guard.service}"
SERVER_LOG_FILE="${SERVER_LOG_FILE:-$LOG_DIR/server.log}"
SERVER_SUPERVISOR_LOG_FILE="${SERVER_SUPERVISOR_LOG_FILE:-$LOG_DIR/server_supervisor.log}"
RELAY_LOG_FILE="${RELAY_LOG_FILE:-$LOG_DIR/relay.log}"
RELAY_SUPERVISOR_LOG_FILE="${RELAY_SUPERVISOR_LOG_FILE:-$LOG_DIR/relay_supervisor.log}"
SERVER_SERVICE_UNIT_PATH="${SERVER_SERVICE_UNIT_PATH:-/etc/systemd/system/$SERVER_SERVICE_NAME}"
RELAY_SERVICE_UNIT_PATH="${RELAY_SERVICE_UNIT_PATH:-/etc/systemd/system/$RELAY_SERVICE_NAME}"
GUARD_UNIT_PATH="${GUARD_UNIT_PATH:-/etc/systemd/system/$GUARD_SERVICE_NAME}"
SERVER_LAUNCHER_SCRIPT="${SERVER_LAUNCHER_SCRIPT:-$SCRIPT_DIR/run_${EXECUTABLE_NAME}_server.sh}"
RELAY_LAUNCHER_SCRIPT="${RELAY_LAUNCHER_SCRIPT:-$SCRIPT_DIR/run_${RELAY_EXECUTABLE_NAME}_relay.sh}"
SERVER_PORT="${SERVER_PORT:-8310}"
DB_PORT="${DB_PORT:-3306}"

QUICK=0
DO_TAR=0
REDACT=1
JOURNAL_SINCE="${JOURNAL_SINCE:-2 hours ago}"
OUTPUT_DIR="${DEBUG_BUNDLE_DIR:-}"
DEPLOY_ARGS="${DEPLOY_ARGS:-}"

usage() {
    cat <<'EOF'
Usage: collect_debug.sh [options]

Options:
  --quick            быстрый сбор (без полных логов и diff)
  --tar              дополнительно упаковать результат в .tar.gz
  --output DIR       каталог результата (по умолчанию $LOG_DIR/crashes/<дата_время>/)
  --since TIME       journalctl --since (по умолчанию "2 hours ago")
  --no-redact        не маскировать пароли в конфигах (опасно для пересылки!)
  -h, --help         эта справка

Env: PROJECT_DIR, BUILD_DIR, LOG_DIR, GDB_LOG_DIR, EXECUTABLE_NAME,
     RELAY_EXECUTABLE_NAME, SERVER_SERVICE_NAME, RELAY_SERVICE_NAME,
     SERVER_LOG_FILE, RELAY_LOG_FILE, SERVER_PORT, DB_PORT, DEBUG_BUNDLE_DIR
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --quick) QUICK=1; shift ;;
        --tar) DO_TAR=1; shift ;;
        --output) [[ $# -ge 2 && -n "$2" ]] || { echo "--output requires a directory" >&2; exit 2; }; OUTPUT_DIR="$2"; shift 2 ;;
        --since) [[ $# -ge 2 && -n "$2" ]] || { echo "--since requires a value" >&2; exit 2; }; JOURNAL_SINCE="$2"; shift 2 ;;
        --no-redact) REDACT=0; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "[ERROR] Unknown argument: $1" >&2; exit 2 ;;
    esac
done

STAMP="$(date +%Y-%m-%d_%H-%M-%S)"
if [[ -n "$OUTPUT_DIR" ]]; then
    BUNDLE_DIR="$OUTPUT_DIR"
    mkdir -p "$BUNDLE_DIR" || { echo "[ERROR] Cannot create $BUNDLE_DIR" >&2; exit 1; }
else
    ROOT="${DEBUG_BUNDLE_ROOT:-$LOG_DIR/crashes}"
    mkdir -p "$ROOT" || { echo "[ERROR] Cannot create $ROOT" >&2; exit 1; }
    BUNDLE_DIR="$ROOT/$STAMP"
    n=0
    while ! mkdir "$BUNDLE_DIR" 2>/dev/null; do
        if [[ ! -e "$BUNDLE_DIR" ]]; then echo "[ERROR] Cannot create $BUNDLE_DIR" >&2; exit 1; fi
        n=$((n+1)); BUNDLE_DIR="$ROOT/${STAMP}_$n"
    done
fi
BUNDLE_DIR="$(cd "$BUNDLE_DIR" && pwd)"

CHECKS_FILE="$BUNDLE_DIR/09_checks.txt"
PASS_COUNT=0; FAIL_COUNT=0; WARN_COUNT=0

# ============================================================
# 1. Утилиты коллектора
# ============================================================
section_header() {
    local f="$1" title="$2"
    {
        echo "============================================================"
        echo " $title"
        echo " collected: $(date '+%F %T %Z')  host: $(hostname 2>/dev/null || echo '?')"
        echo "============================================================"
        echo
    } >> "$f"
}

# safe_run FILE "команда для записи в файл" — выполняет через bash -c,
# при отсутствии команды/ошибке пишет NOT AVAILABLE, никогда не падает.
safe_run() {
    local file="$1"; shift
    local desc="$1"; shift
    {
        echo "--- $desc ---"
        echo "\$ $*"
        if "$@" 2>&1; then :; else echo "[exit=$? — команда завершилась с ошибкой, см. вывод выше]"; fi
        echo
    } >> "$file" 2>&1 || true
}

# safe_sh FILE "описание" "shell-команда" — для пайпов/редиректов.
safe_sh() {
    local file="$1" desc="$2" cmd="$3"
    {
        echo "--- $desc ---"
        echo "\$ $cmd"
        bash -c "$cmd" 2>&1 || echo "[exit=$? — см. вывод выше]"
        echo
    } >> "$file" 2>&1 || true
}

# redact_stream — маскирует секреты на входе (пароли, токены, rcon).
# Применяется к конфигам перед записью в бандл.
redact_stream() {
    if [[ "$REDACT" -eq 1 ]]; then
        sed -E \
            -e 's/(password|passwd|pwd|secret|token|api[_-]?key|rcon[^ ]*password|sv_sql[^ ]*password|sv_rcon[^ ]*password)([[:space:]]+|=|:|")[[:space:]]*("[^"]*"|[^[:space:];#]+)/\1\2"***REDACTED***"/gi' \
            -e 's/(sv_sql_(local_)?(login|host|database))([[:space:]]+|=|:|")[[:space:]]*("[^"]*"|[^[:space:];#]+)/\1\2"***"/gi'
    else
        cat
    fi
}

# redact_file SRC DST — копия файла с маскированием (если файла нет — пометка).
redact_file() {
    local src="$1" dst="$2"
    {
        echo "--- $src ---"
        if [[ -f "$src" ]]; then
            redact_stream < "$src"
        else
            echo "NOT AVAILABLE: file not found: $src"
        fi
        echo
    } >> "$dst" 2>&1 || true
}

# check STATUS "описание" [деталь] — STATUS: PASS|FAIL|WARN
check() {
    local status="$1" desc="$2" detail="${3:-}"
    case "$status" in
        PASS) PASS_COUNT=$((PASS_COUNT+1)) ;;
        FAIL) FAIL_COUNT=$((FAIL_COUNT+1)) ;;
        WARN) WARN_COUNT=$((WARN_COUNT+1)) ;;
    esac
    printf '[%-4s] %s%s\n' "$status" "$desc" "${detail:+ — $detail}" >> "$CHECKS_FILE"
}

# have CMD — 0 если команда есть.
have() { command -v "$1" >/dev/null 2>&1; }

# file_tail FILE N — последние N строк или пометка.
file_tail() {
    local f="$1" n="${2:-200}"
    if [[ -f "$f" ]]; then tail -n "$n" "$f"; else echo "NOT AVAILABLE: $f not found"; fi
}

# ============================================================
# 2. Разделы сбора
# ============================================================
collect_summary() {
    local f="$BUNDLE_DIR/00_summary.txt"
    : > "$f"
    section_header "$f" "SUMMARY"
    cat >> "$f" <<EOF
bundle_dir=$BUNDLE_DIR
collected_at=$(date '+%F %T %Z')
hostname=$(hostname 2>/dev/null || echo '?')
user=$(id -un 2>/dev/null || echo '?') (uid=$(id -u 2>/dev/null || echo '?'))
script_dir=$SCRIPT_DIR
project_dir=$PROJECT_DIR
build_dir=$BUILD_DIR
log_dir=$LOG_DIR
quick=$QUICK tar=$DO_TAR redact=$REDACT journal_since="$JOURNAL_SINCE"
failure_component=${DEBUG_FAILURE_COMPONENT:-manual}
failure_exit_code=${DEBUG_FAILURE_EXIT_CODE:-unknown}
failure_details=${DEBUG_FAILURE_DETAILS:-not provided}
deploy_args="$DEPLOY_ARGS"
server_port=$SERVER_PORT db_port=$DB_PORT
EOF
    echo >> "$f"
    safe_run "$f" "git HEAD (проект)" git -C "$PROJECT_DIR" rev-parse HEAD
    safe_run "$f" "git branch" git -C "$PROJECT_DIR" branch --show-current
    safe_run "$f" "последний коммит" git -C "$PROJECT_DIR" log -1 --format='%H %ad %an %s' --date=iso
    safe_run "$f" "последний режим сборки" cat "$BUILD_DIR/.last_build_mode"
    echo "--- Вердикт (заполняется в конце) ---" >> "$f"
    echo "(см. 09_checks.txt для PASS/FAIL/WARN и 10_errors.txt для ошибок)" >> "$f"
}

collect_system() {
    local f="$BUNDLE_DIR/01_system.txt"
    : > "$f"
    section_header "$f" "SYSTEM"
    safe_run "$f" "uname" uname -a
    safe_run "$f" "os-release" cat /etc/os-release
    safe_run "$f" "hostname / uptime" hostname
    safe_sh "$f" "uptime" "uptime; cat /proc/uptime"
    safe_run "$f" "cpu" lscpu
    safe_run "$f" "nproc" nproc
    safe_run "$f" "memory" free -h
    safe_run "$f" "disk" df -h
    safe_run "$f" "inodes" df -i
    safe_run "$f" "ulimit" bash -c 'ulimit -a'
    safe_run "$f" "kernel cmdline" cat /proc/cmdline
    safe_run "$f" "systemd version" systemctl --version
    safe_run "$f" "failed units" systemctl --failed --no-pager
    safe_run "$f" "dmesg (последние 50)" dmesg
    safe_sh "$f" "dmesg tail" "dmesg 2>/dev/null | tail -n 50 || echo 'NOT AVAILABLE: dmesg (нужен root)'"
    safe_run "$f" "mount" mount
    safe_run "$f" "lsblk" lsblk
    safe_run "$f" "PATH" bash -c 'echo $PATH'
    safe_run "$f" "shell / bash" bash --version
}

collect_git() {
    local f="$BUNDLE_DIR/02_git.txt"
    : > "$f"
    section_header "$f" "GIT"
    if [[ ! -d "$PROJECT_DIR/.git" ]]; then
        echo "NOT AVAILABLE: $PROJECT_DIR is not a git repository" >> "$f"
        return
    fi
    safe_run "$f" "status --porcelain" git -C "$PROJECT_DIR" status --porcelain
    safe_run "$f" "status" git -C "$PROJECT_DIR" status
    safe_run "$f" "log -10" git -C "$PROJECT_DIR" log --oneline -10
    safe_run "$f" "branch -vv" git -C "$PROJECT_DIR" branch -vv
    safe_run "$f" "stash list" git -C "$PROJECT_DIR" stash list
    safe_run "$f" "submodule status" git -C "$PROJECT_DIR" submodule status
    safe_run "$f" "diff --stat" git -C "$PROJECT_DIR" diff --stat
    if [[ "$QUICK" -eq 0 ]]; then
        safe_run "$f" "diff --cached --stat" git -C "$PROJECT_DIR" diff --cached --stat
    else
        echo "--- diff пропущен (--quick) ---" >> "$f"
    fi
    safe_run "$f" "rev-parse HEAD / describe" git -C "$PROJECT_DIR" rev-parse HEAD
    safe_run "$f" "describe --tags" git -C "$PROJECT_DIR" describe --tags --always
}

collect_build() {
    local f="$BUNDLE_DIR/03_build.txt"
    : > "$f"
    section_header "$f" "BUILD / TOOLCHAIN"
    safe_run "$f" "cmake --version" cmake --version
    safe_run "$f" "gcc --version" gcc --version
    safe_run "$f" "g++ --version" g++ --version
    safe_run "$f" "make --version" make --version
    safe_run "$f" "ninja --version" ninja --version
    safe_run "$f" "python3 --version" python3 --version
    safe_run "$f" "git --version" git --version
    safe_run "$f" "gdb --version" gdb --version
    safe_run "$f" "valgrind --version" valgrind --version
    safe_run "$f" "pkg-config --list-all" pkg-config --list-all
    safe_run "$f" "mariadb_config" mariadb_config
    safe_run "$f" "sqlite3 --version" sqlite3 --version
    safe_run "$f" "curl --version" curl --version
    safe_run "$f" "openssl version" openssl version
    safe_run "$f" "ls build dir" ls -lah "$BUILD_DIR"
    safe_run "$f" "last build mode" cat "$BUILD_DIR/.last_build_mode"
    safe_run "$f" "CMakeCache (ключевое)" grep -E '^(CMAKE_BUILD_TYPE|CMAKE_CXX_COMPILER:|CMAKE_C_COMPILER:|CMAKE_MAKE_PROGRAM|CMAKE_GENERATOR:|SERVER_COMPILE|CMAKE_CXX_FLAGS|CMAKE_C_FLAGS)' "$BUILD_DIR/CMakeCache.txt"
    safe_run "$f" "CMakeCache full (первые 100 строк)" head -n 100 "$BUILD_DIR/CMakeCache.txt"
    # Бинарники: где лежат, права, зависимости, контрольные суммы.
    for bin in "$BUILD_DIR/$EXECUTABLE_NAME" "$SCRIPT_DIR/$EXECUTABLE_NAME" \
               "$BUILD_DIR/$RELAY_EXECUTABLE_NAME" "$SCRIPT_DIR/$RELAY_EXECUTABLE_NAME" \
               "$BUILD_DIR/$TESTRUNNER_NAME" "$SCRIPT_DIR/$TESTRUNNER_NAME"; do
        safe_sh "$f" "binary: $bin" "ls -lh '$bin' 2>&1; file '$bin' 2>&1; sha256sum '$bin' 2>&1; ldd '$bin' 2>&1 | head -n 40"
    done
    # Последние build-логи deploy.sh.
    safe_sh "$f" "последние build-логи" "ls -lt '$BUILD_DIR'/deploy_build*.log '$SCRIPT_DIR'/deploy_build*.log 2>/dev/null | head -n 5; echo; for l in \$(ls -t '$BUILD_DIR'/deploy_build*.log '$SCRIPT_DIR'/deploy_build*.log 2>/dev/null | head -n 2); do echo \"===== \$l (последние 100 строк) =====\"; tail -n 100 \"\$l\"; echo; done"
    safe_run "$f" "cmake configure log (CMakeFiles/CMakeOutput.log tail)" tail -n 50 "$BUILD_DIR/CMakeFiles/CMakeOutput.log"
    safe_run "$f" "cmake error log (CMakeFiles/CMakeError.log tail)" tail -n 50 "$BUILD_DIR/CMakeFiles/CMakeError.log"
}

collect_services() {
    local f="$BUNDLE_DIR/04_services.txt"
    : > "$f"
    section_header "$f" "SYSTEMD SERVICES"
    for svc in "$SERVER_SERVICE_NAME" "$RELAY_SERVICE_NAME" "$GUARD_SERVICE_NAME"; do
        safe_run "$f" "systemctl status $svc" systemctl status "$svc" --no-pager
        safe_run "$f" "systemctl is-active $svc" systemctl is-active "$svc"
        safe_run "$f" "systemctl is-enabled $svc" systemctl is-enabled "$svc"
        safe_run "$f" "systemctl show $svc (ключевое)" systemctl show "$svc" --property=ActiveState,SubState,ExecStart,MainPID,Result,NRestarts,MemoryCurrent
        safe_run "$f" "journalctl -u $svc (последние 100)" journalctl -u "$svc" -n 100 --no-pager
        safe_run "$f" "journalctl -u $svc --since" journalctl -u "$svc" --since "$JOURNAL_SINCE" --no-pager
    done
    safe_run "$f" "list-unit-files (mmo)" systemctl list-unit-files
    safe_run "$f" "systemd-analyze verify (server)" systemd-analyze verify "$SERVER_SERVICE_UNIT_PATH"
    safe_run "$f" "systemd-analyze verify (relay)" systemd-analyze verify "$RELAY_SERVICE_UNIT_PATH"
    redact_file "$SERVER_SERVICE_UNIT_PATH" "$f"
    redact_file "$RELAY_SERVICE_UNIT_PATH" "$f"
    redact_file "$GUARD_UNIT_PATH" "$f"
    safe_run "$f" "journalctl -p err (последние 50)" journalctl -p err -n 50 --no-pager
    safe_run "$f" "journalctl --disk-usage" journalctl --disk-usage
}

collect_logs() {
    local f="$BUNDLE_DIR/05_logs.txt"
    : > "$f"
    section_header "$f" "LOG FILES"
    safe_run "$f" "ls log dir" ls -lah "$LOG_DIR"
    safe_run "$f" "ls gdb dir" ls -lah "$GDB_LOG_DIR"
    safe_run "$f" "logrotate config" cat /etc/logrotate.d/mmoteeworlds
    for lf in "$SERVER_LOG_FILE" "$SERVER_SUPERVISOR_LOG_FILE" "$RELAY_LOG_FILE" "$RELAY_SUPERVISOR_LOG_FILE"; do
        {
            echo "--- $lf (последние ${QUICK:+100} строк) ---"
            if [[ -f "$lf" ]]; then
                if [[ "$QUICK" -eq 1 ]]; then tail -n 100 "$lf"; else tail -n 300 "$lf"; fi
            else
                echo "NOT AVAILABLE: $lf not found"
            fi
            echo
        } >> "$f" 2>&1 || true
    done
    safe_sh "$f" "последние gdb crash-логи" "ls -lt '$GDB_LOG_DIR'/*.log 2>/dev/null | head -n 5; echo; for l in \$(ls -t '$GDB_LOG_DIR'/*.log 2>/dev/null | head -n 2); do echo \"===== \$l =====\"; tail -n 150 \"\$l\"; echo; done"
    safe_sh "$f" "asan / valgrind логи рядом с бинарником" "ls -lt '$SCRIPT_DIR'/asan_debug_output.log* '$SCRIPT_DIR'/valgrind_report_*.txt 2>/dev/null | head; for l in '$SCRIPT_DIR'/asan_debug_output.log* '$SCRIPT_DIR'/valgrind_report_*.txt; do [ -f \"\$l\" ] && { echo \"===== \$l =====\"; tail -n 100 \"\$l\"; echo; }; done"
}

collect_config() {
    local f="$BUNDLE_DIR/06_config.txt"
    : > "$f"
    section_header "$f" "CONFIG (секреты замаскированы)"
    echo "--- deploy.sh config summary (env) ---" >> "$f"
    {
        echo "PROJECT_DIR=$PROJECT_DIR"
        echo "BUILD_DIR=$BUILD_DIR"
        echo "SCRIPT_DIR=$SCRIPT_DIR"
        echo "EXECUTABLE_NAME=$EXECUTABLE_NAME"
        echo "RELAY_EXECUTABLE_NAME=$RELAY_EXECUTABLE_NAME"
        echo "SERVER_SERVICE_NAME=$SERVER_SERVICE_NAME"
        echo "RELAY_SERVICE_NAME=$RELAY_SERVICE_NAME"
        echo "SERVER_LOG_FILE=$SERVER_LOG_FILE"
        echo "RELAY_LOG_FILE=$RELAY_LOG_FILE"
        echo "GDB_LOG_DIR=$GDB_LOG_DIR"
        echo "SERVER_PORT=$SERVER_PORT DB_PORT=$DB_PORT"
    } >> "$f"
    echo >> "$f"
    redact_file "$PROJECT_DIR/autoexec_server.cfg" "$f"
    redact_file "$PROJECT_DIR/storage.cfg" "$f"
    redact_file "$PROJECT_DIR/relay.cfg" "$f"
    redact_file "$PROJECT_DIR/access.cfg" "$f"
    redact_file "/etc/mrpg/replication-guard.conf" "$f"
    redact_file "$SERVER_LAUNCHER_SCRIPT" "$f"
    redact_file "$RELAY_LAUNCHER_SCRIPT" "$f"
    safe_run "$f" "ls -la deploy dir" ls -la "$SCRIPT_DIR"
    safe_run "$f" "ls -la project dir (верх)" ls -la "$PROJECT_DIR"
}

collect_processes() {
    local f="$BUNDLE_DIR/07_processes.txt"
    : > "$f"
    section_header "$f" "PROCESSES / CORES"
    safe_run "$f" "ps aux" ps aux
    safe_run "$f" "ps auxf" ps auxf
    safe_run "$f" "pgrep server" pgrep -af "$EXECUTABLE_NAME"
    safe_run "$f" "pgrep relay" pgrep -af "$RELAY_EXECUTABLE_NAME"
    safe_run "$f" "pgrep gdb" pgrep -af "gdb.*$EXECUTABLE_NAME"
    safe_run "$f" "pgrep valgrind" pgrep -af "valgrind.*$EXECUTABLE_NAME"
    safe_run "$f" "pstree" pstree -p
    safe_run "$f" "coredumpctl list" coredumpctl list
    safe_run "$f" "core pattern" cat /proc/sys/kernel/core_pattern
    safe_sh "$f" "core files" "ls -lh core* '$SCRIPT_DIR'/core* '$PROJECT_DIR'/core* /var/crash/* 2>/dev/null || echo 'no core files found'"
    # /proc/<pid> для каждого живого процесса сервера/релея.
    for pid in $(pgrep -f "$EXECUTABLE_NAME" 2>/dev/null | head -n 3); do
        safe_sh "$f" "proc $pid" "echo '--- /proc/$pid/status ---'; cat /proc/$pid/status 2>&1 | head -n 30; echo '--- /proc/$pid/cmdline ---'; tr '\\0' ' ' < /proc/$pid/cmdline 2>&1; echo; echo '--- /proc/$pid/limits ---'; cat /proc/$pid/limits 2>&1 | head -n 20"
    done
    safe_run "$f" "lsof (если есть)" lsof
}

collect_network_db() {
    local f="$BUNDLE_DIR/08_network_db.txt"
    : > "$f"
    section_header "$f" "NETWORK / DATABASE"
    safe_run "$f" "ss -tlnp" ss -tlnp
    safe_run "$f" "ss -tnp" ss -tnp
    safe_run "$f" "ss -ulnp (UDP)" ss -ulnp
    safe_run "$f" "mariadb --version" mariadb --version
    safe_run "$f" "mysql --version" mysql --version
    safe_run "$f" "systemctl status mariadb" systemctl status mariadb --no-pager
    safe_run "$f" "systemctl status mysql" systemctl status mysql --no-pager
    safe_run "$f" "journalctl mariadb" journalctl -u mariadb -n 50 --no-pager
    safe_run "$f" "mariadb server_id (без пароля, socket)" mariadb --protocol=socket --connect-timeout=5 -N -e 'SELECT @@global.server_id, @@global.version'
    safe_run "$f" "mysql server_id (без пароля, socket)" mysql --protocol=socket --connect-timeout=5 -N -e 'SELECT @@global.server_id, @@global.version'
    safe_run "$f" "netstat (fallback)" netstat -tlnp
    safe_run "$f" "cat /etc/hosts" cat /etc/hosts
    safe_run "$f" "resolv.conf" cat /etc/resolv.conf
}

collect_checks() {
    : > "$CHECKS_FILE"
    section_header "$CHECKS_FILE" "AUTOMATED CHECKS (PASS/FAIL/WARN)"
    echo "Сгенерировано collect_debug.sh $(date '+%F %T')" >> "$CHECKS_FILE"
    echo >> "$CHECKS_FILE"

    # --- Инструменты ---
    for c in bash git cmake gcc g++ make python3 systemctl journalctl gdb valgrind flock sha256sum timeout df free ss ldd curl mariadb mysql sqlite3 pkg-config coredumpctl; do
        if have "$c"; then check PASS "tool: $c" "$(command -v "$c")";
        else check WARN "tool missing: $c" "установите или проверьте PATH"; fi
    done

    # --- Диск / память ---
    if have df; then
        local df_target="$BUILD_DIR"
        [[ -d "$df_target" ]] || df_target="$PROJECT_DIR"
        [[ -d "$df_target" ]] || df_target="$SCRIPT_DIR"
        local avail_kb
        avail_kb="$(df --output=avail "$df_target" 2>/dev/null | tail -n 1 | tr -d ' ' || echo 0)"
        if [[ "$avail_kb" =~ ^[0-9]+$ ]] && [[ "$avail_kb" -gt 1048576 ]]; then
            check PASS "disk free in $df_target" "$((avail_kb/1024)) MB free"
        else
            check FAIL "disk free in $df_target" "avail=${avail_kb}KB (нужно >1GB)"
        fi
    else
        check WARN "df missing" "нельзя проверить свободное место"
    fi
    if have free; then
        local mem_avail
        mem_avail="$(free -m 2>/dev/null | awk '/^Mem:/ {print $7}')"
        if [[ -n "$mem_avail" ]] && [[ "$mem_avail" -gt 256 ]]; then
            check PASS "memory available" "${mem_avail} MB"
        else
            check WARN "memory available" "${mem_avail:-?} MB"
        fi
    fi

    # --- Пути ---
    [[ -d "$PROJECT_DIR" ]] && check PASS "PROJECT_DIR exists" "$PROJECT_DIR" || check FAIL "PROJECT_DIR missing" "$PROJECT_DIR"
    [[ -d "$PROJECT_DIR/.git" ]] && check PASS "git repo" "$PROJECT_DIR" || check FAIL "not a git repo" "$PROJECT_DIR"
    if [[ -d "$BUILD_DIR" ]]; then
        check PASS "BUILD_DIR exists" "$BUILD_DIR"
        [[ -w "$BUILD_DIR" ]] && check PASS "BUILD_DIR writable" || check FAIL "BUILD_DIR not writable" "$BUILD_DIR"
    else
        check WARN "BUILD_DIR missing" "$BUILD_DIR (ещё не собирали — будет создан)"
    fi
    [[ -w "$SCRIPT_DIR" ]] && check PASS "SCRIPT_DIR writable" || check FAIL "SCRIPT_DIR not writable" "$SCRIPT_DIR"
    [[ -d "$LOG_DIR" ]] && check PASS "LOG_DIR exists" "$LOG_DIR" || check WARN "LOG_DIR missing" "$LOG_DIR"

    # --- Бинарники ---
    for bin in "$SCRIPT_DIR/$EXECUTABLE_NAME" "$SCRIPT_DIR/$RELAY_EXECUTABLE_NAME" "$BUILD_DIR/$EXECUTABLE_NAME" "$BUILD_DIR/$RELAY_EXECUTABLE_NAME"; do
        if [[ -f "$bin" ]]; then
            check PASS "binary exists" "$bin"
            [[ -x "$bin" ]] && check PASS "binary executable" "$bin" || check FAIL "binary not executable" "$bin"
            if have ldd; then
                if ldd "$bin" 2>&1 | grep -q "not found"; then
                    check FAIL "ldd unresolved libs" "$bin: $(ldd "$bin" 2>&1 | grep 'not found' | head -n 3)"
                else
                    check PASS "ldd resolves" "$bin"
                fi
            fi

        else
            check WARN "binary missing" "$bin (ещё не собран/не задеплоен)"
        fi
    done

    # --- Git чистота ---
    if [[ -d "$PROJECT_DIR/.git" ]]; then
        local dirty
        dirty="$(git -C "$PROJECT_DIR" status --porcelain 2>/dev/null | head -n 5)"
        if [[ -z "$dirty" ]]; then check PASS "git tree clean";
        else check WARN "git tree dirty" "$(echo "$dirty" | head -n 3 | tr '\n' ';')"; fi
        local head
        head="$(git -C "$PROJECT_DIR" rev-parse HEAD 2>/dev/null || echo '?')"
        check PASS "git HEAD" "$head"
    fi

    # --- Сервисы ---
    if have systemctl; then
        for svc in "$SERVER_SERVICE_NAME" "$RELAY_SERVICE_NAME"; do
            local st
            st="$(systemctl is-active "$svc" 2>/dev/null || echo 'unknown')"
            case "$st" in
                active) check PASS "service active" "$svc" ;;
                failed) check FAIL "service failed" "$svc (см. 04_services.txt)" ;;
                inactive) check WARN "service inactive" "$svc" ;;
                *) check WARN "service state unknown" "$svc: $st (нет systemd?)" ;;
            esac
        done
        if systemctl --failed --no-pager 2>/dev/null | grep -q "0 loaded units"; then
            check PASS "no failed systemd units"
        else
            check WARN "failed systemd units exist" "см. 01_system.txt"
        fi
    else
        check WARN "systemctl missing" "нельзя проверить сервисы"
    fi

    # --- Порты ---
    if have ss; then
        if ss -tln 2>/dev/null | grep -q ":$SERVER_PORT "; then
            check PASS "server port listening" ":$SERVER_PORT"
        else
            check WARN "server port not listening" ":$SERVER_PORT (сервер не запущен?)"
        fi
        if ss -tln 2>/dev/null | grep -q ":$DB_PORT "; then
            check PASS "db port listening" ":$DB_PORT"
        else
            check WARN "db port not listening" ":$DB_PORT (MariaDB не запущен?)"
        fi
    fi

    # --- CMake ---
    if [[ -f "$BUILD_DIR/CMakeCache.txt" ]]; then
        check PASS "CMakeCache exists" "$BUILD_DIR/CMakeCache.txt"
        local bt
        bt="$(grep '^CMAKE_BUILD_TYPE' "$BUILD_DIR/CMakeCache.txt" 2>/dev/null | head -n 1 || echo '?')"
        check PASS "CMAKE_BUILD_TYPE" "$bt"
    else
        check WARN "CMakeCache missing" "$BUILD_DIR/CMakeCache.txt (ещё не конфигурировали)"
    fi

    # --- Логи ---
    for lf in "$SERVER_LOG_FILE" "$RELAY_LOG_FILE"; do
        [[ -f "$lf" ]] && check PASS "log exists" "$lf" || check WARN "log missing" "$lf"
    done

    # --- Core dumps ---
    if have coredumpctl; then
        if coredumpctl list 2>/dev/null | grep -q "$EXECUTABLE_NAME"; then
            check FAIL "core dump found" "$EXECUTABLE_NAME (см. 07_processes.txt)"
        else
            check PASS "no core dumps for server"
        fi
    fi

    echo >> "$CHECKS_FILE"
    echo "Итого: PASS=$PASS_COUNT FAIL=$FAIL_COUNT WARN=$WARN_COUNT" >> "$CHECKS_FILE"
}

collect_errors() {
    local f="$BUNDLE_DIR/10_errors.txt"
    : > "$f"
    section_header "$f" "EXTRACTED ERRORS (для быстрого поиска причины)"
    safe_sh "$f" "grep errors in server log" "grep -iE 'error|failed|exception|segfault|assert|fatal|abort|panic|denied|refused|timeout' '$SERVER_LOG_FILE' 2>/dev/null | tail -n 100 || echo 'no matches / no log'"
    safe_sh "$f" "grep errors in relay log" "grep -iE 'error|failed|exception|segfault|assert|fatal|abort|panic|denied|refused|timeout' '$RELAY_LOG_FILE' 2>/dev/null | tail -n 100 || echo 'no matches / no log'"
    safe_sh "$f" "grep errors in supervisor logs" "grep -iE 'error|failed|exception|segfault|assert|fatal' '$SERVER_SUPERVISOR_LOG_FILE' '$RELAY_SUPERVISOR_LOG_FILE' 2>/dev/null | tail -n 50 || echo 'no matches'"
    safe_run "$f" "journalctl -p err" journalctl -p err -n 100 --no-pager
    safe_run "$f" "journalctl -p warning (server)" journalctl -u "$SERVER_SERVICE_NAME" -p warning -n 50 --no-pager
    safe_sh "$f" "gdb backtraces (последние)" "for l in \$(ls -t '$GDB_LOG_DIR'/*.log 2>/dev/null | head -n 2); do echo \"===== \$l =====\"; grep -A 30 -iE 'SIGSEGV|SIGABRT|SIGBUS|Program terminated|Thread .* received signal' \"\$l\" | head -n 80; echo; done"
    safe_sh "$f" "asan errors" "grep -iE 'ERROR: AddressSanitizer|SUMMARY: AddressSanitizer' '$SCRIPT_DIR'/asan_debug_output.log* 2>/dev/null | head -n 20 || echo 'no asan logs'"
    safe_run "$f" "coredumpctl" coredumpctl list
    safe_sh "$f" "dmesg errors" "dmesg 2>/dev/null | grep -iE 'error|segfault|oom|killed process' | tail -n 30 || echo 'no dmesg access'"
}

finalize() {
    # Вердикт в summary.
    {
        echo
        echo "checks: PASS=$PASS_COUNT FAIL=$FAIL_COUNT WARN=$WARN_COUNT"
        echo "bundle: $BUNDLE_DIR"
        echo "size: $(du -sh "$BUNDLE_DIR" 2>/dev/null | cut -f1)"
        echo "files: $(find "$BUNDLE_DIR" -type f | wc -l)"
    } >> "$BUNDLE_DIR/00_summary.txt"

    # Logs, backtraces and command output may also contain credentials.
    # Redaction is best-effort: inspect the bundle before sharing it.
    if [[ "$REDACT" -eq 1 ]]; then
        local section tmp
        for section in "$BUNDLE_DIR"/*.txt; do
            [[ -f "$section" ]] || continue
            tmp="${section}.redacted"
            redact_stream < "$section" > "$tmp" && mv -f "$tmp" "$section"
        done
    fi

    # Manifest + checksums.
    {
        echo "# manifest: $(date '+%F %T')"
        echo "# bundle: $BUNDLE_DIR"
        find "$BUNDLE_DIR" -type f -printf '%s\t%p\n' 2>/dev/null | sort -k2 || find "$BUNDLE_DIR" -type f -exec ls -l {} \;
    } > "$BUNDLE_DIR/manifest.txt"
    (cd "$BUNDLE_DIR" && sha256sum ./*.txt 2>/dev/null | grep -v "./checksums.txt$" > checksums.tmp && mv checksums.tmp checksums.txt) || true

    if [[ "$DO_TAR" -eq 1 ]]; then
        local tarfile="${BUNDLE_DIR}.tar.gz"
        tar -czf "$tarfile" -C "$(dirname "$BUNDLE_DIR")" "$(basename "$BUNDLE_DIR")" 2>/dev/null \
            && echo "Archive: $tarfile" \
            || echo "[WARN] Archive creation failed" >&2
    fi

    # Сводка в stdout.
    echo
    echo "============================================================"
    echo " Диагностика собрана: $BUNDLE_DIR"
    echo " Проверки: PASS=$PASS_COUNT FAIL=$FAIL_COUNT WARN=$WARN_COUNT"
    echo "============================================================"
    echo "--- FAIL ---"
    grep '^\[FAIL\]' "$CHECKS_FILE" 2>/dev/null || echo "(нет FAIL)"
    echo "--- WARN (первые 10) ---"
    grep '^\[WARN\]' "$CHECKS_FILE" 2>/dev/null | head -n 10 || echo "(нет WARN)"
    echo
    echo "--- Топ ошибок (10_errors.txt, первые 15 строк с error) ---"
    grep -iE 'error|failed|fatal|segfault|assert' "$BUNDLE_DIR/10_errors.txt" 2>/dev/null \
        | grep -vE '^\$ |^--- ' | head -n 15 || echo "(ошибок не найдено — см. логи вручную)"
    echo
    echo "Следующие шаги:"
    echo "  1. Откройте $BUNDLE_DIR/09_checks.txt — все FAIL/WARN с подсказками."
    echo "  2. Откройте $BUNDLE_DIR/10_errors.txt — извлечённые ошибки и backtrace."
    echo "  3. Откройте $BUNDLE_DIR/04_services.txt — systemctl/journalctl по сервисам."
    echo "  4. Откройте $BUNDLE_DIR/03_build.txt — toolchain, CMakeCache, ldd, build-логи."
    if [[ "$DO_TAR" -eq 1 ]]; then echo "  Архив: ${BUNDLE_DIR}.tar.gz"; fi
}

# ============================================================
# 3. Main
# ============================================================
main() {
    echo "[collect_debug] Собираю диагностику в $BUNDLE_DIR ..."
    collect_summary
    collect_system
    collect_git
    collect_build
    collect_services
    collect_logs
    collect_config
    collect_processes
    collect_network_db
    collect_checks
    collect_errors
    finalize
    echo "[collect_debug] Готово. Перед отправкой проверьте файлы: маскирование секретов не гарантировано."
}

main "$@"
