#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
# Load functions without executing main. Prevent the existing launcher-generation
# code from killing processes on the test host.
sed '$d' "$root/deploy.sh" > "$tmp/deploy-lib"
export PROJECT_DIR="$root" BUILD_DIR="$tmp/build" LOG_DIR="$tmp/log" GDB_LOG_DIR="$tmp/log/gdb"
export SERVICE_WORKDIR="$tmp" SERVER_LAUNCHER_SCRIPT="$tmp/server-launch" RELAY_LAUNCHER_SCRIPT="$tmp/relay-launch"
export DEPLOY_EXECUTABLE="$tmp/server-bin" DEPLOY_RELAY_EXECUTABLE="$tmp/relay-bin"
export COLLECT_SCRIPT="$root/collect_debug.sh" DEBUG_BUNDLE_ROOT="$tmp/crashes"
source "$tmp/deploy-lib"
pkill() { :; }; sleep() { :; }
create_server_launcher_script
create_relay_launcher_script
printf '#!/bin/sh\nexit 42\n' | tee "$tmp/server-bin" "$tmp/relay-bin" >/dev/null
chmod +x "$tmp/server-bin" "$tmp/relay-bin"
# Force the direct server path, independent of whether the host has gdb.
mkdir "$tmp/bin"
printf '#!/bin/sh\nexit 42\n' > "$tmp/bin/gdb"
chmod +x "$tmp/bin/gdb"
for component in server relay; do
    rc=0
    PATH="$tmp/bin:$PATH" "$tmp/$component-launch" >"$tmp/$component.out" 2>&1 || rc=$?
    [[ "$rc" == 42 ]]
    grep -q "failure_component=$component" "$tmp"/crashes/*/00_summary.txt
    grep -q 'failure_exit_code=42' "$tmp"/crashes/*/00_summary.txt
done
[[ $(find "$tmp/crashes" -mindepth 1 -maxdepth 1 -type d | wc -l) -eq 2 ]]
for bundle in "$tmp"/crashes/*; do (cd "$bundle" && sha256sum -c checksums.txt >/dev/null); done
# Normal completion must not generate a new report.
printf '#!/bin/sh\nexit 0\n' > "$tmp/relay-bin"
"$tmp/relay-launch" >/dev/null
[[ $(find "$tmp/crashes" -mindepth 1 -maxdepth 1 -type d | wc -l) -eq 2 ]]
echo 'Crash collection tests passed.'
