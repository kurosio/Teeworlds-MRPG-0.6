#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
sed '$d' "$root/deploy.sh" > "$tmp/deploy-lib"
export PROJECT_DIR="$root" BUILD_DIR="$tmp/build"
unset BUILD_JOBS
source "$tmp/deploy-lib"

mkdir -p "$tmp/proc/self" "$tmp/cg/slice/job"
fixture_jobs() { default_build_jobs "$1" "$tmp/proc" "$tmp/cg"; }
[[ "$(fixture_jobs 8)" == 1 ]]
echo 'MemAvailable:  4194304 kB' > "$tmp/proc/meminfo"
[[ "$(fixture_jobs 4)" == 1 ]]
echo 'MemAvailable:  16777216 kB' > "$tmp/proc/meminfo"
[[ "$(fixture_jobs 4)" == 4 ]]
echo '0::/slice/job' > "$tmp/proc/self/cgroup"
echo max > "$tmp/cg/slice/job/memory.max"
echo 6442450944 > "$tmp/cg/slice/memory.max"
echo 1073741824 > "$tmp/cg/slice/memory.current"
[[ "$(fixture_jobs 8)" == 2 ]]
echo 6442450944 > "$tmp/cg/slice/memory.current"
[[ "$(fixture_jobs 8)" == 1 ]]

cmake() {
    echo "$*" >> "$tmp/calls"
    if [[ "$failure" == killed ]]; then
        [[ "${!#}" == 1 ]] && return 0
        echo 'c++: fatal error: Killed signal terminated program cc1plus' >&2
    fi
    return 2
}
failure=killed
BUILD_JOBS=4
run_cmake_build --config Debug --target relay
[[ "$BUILD_JOBS" == 1 ]]
[[ "$(cat "$tmp/calls")" == $'--build . --config Debug --target relay --parallel 4\n--build . --config Debug --target relay --parallel 1' ]]

failure=syntax
BUILD_JOBS=4
rc=0
run_cmake_build --config Debug || rc=$?
[[ "$rc" == 2 && "$(wc -l < "$tmp/calls")" == 3 ]]
failure=killed
BUILD_JOBS=3
source "$tmp/deploy-lib"
[[ "$BUILD_JOBS_AUTO" == 0 && "$BUILD_JOBS" == 3 ]]
rc=0
run_cmake_build --config Debug || rc=$?
[[ "$rc" == 2 && "$(wc -l < "$tmp/calls")" == 4 ]]
echo "Deploy job selection and retry OK"
