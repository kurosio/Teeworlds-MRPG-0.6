#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
sed '$d' "$root/deploy.sh" > "$tmp/deploy-lib"
export PROJECT_DIR="$root" BUILD_DIR="$tmp" AUTO_RESTART_SERVICE=0
source "$tmp/deploy-lib"

run_sudo() { echo "$*" >> "$tmp/commands"; }
write_unit_file() {
    [[ "$1" == /etc/systemd/system/mrpg-balance.service ]] || exit 1
    cat > "$tmp/unit"
}
update_and_configure() { :; }
build_all_artifacts() { :; }
bootstrap_runtime() { :; }
ensure_relay_service() { :; }

if handle_cli service balance install; then exit 1; fi
[[ ! -e "$tmp/commands" ]]
touch "$tmp/mrpg-balance"
chmod +x "$tmp/mrpg-balance"
handle_cli build-only debug
[[ ! -e "$tmp/commands" ]]
handle_cli service balance install
grep -Fxq 'ExecStart=/usr/bin/python3 -I /usr/local/lib/mrpg-balance/balance_http.py' "$tmp/unit"
[[ "$(grep '^systemctl ' "$tmp/commands")" == $'systemctl daemon-reload\nsystemctl enable mrpg-balance.service\nsystemctl restart mrpg-balance.service' ]]
handle_cli build debug
[[ "$(grep -c '^systemctl restart mrpg-balance.service$' "$tmp/commands")" == 2 ]]
echo "Balance service installation OK"
