#!/usr/bin/env bash
# Extract web-tools/ into its own repository and re-add it as a git submodule.
# Full manual procedure: docs/WEB_TOOLS_SUBMODULE.md
#
#   scripts/extract-web-tools-submodule.sh <new-repo-url>
#       dry run: print the commands, change nothing
#   scripts/extract-web-tools-submodule.sh <new-repo-url> --execute
#       split the web-tools history (git subtree split) and push it to <new-repo-url>
#   scripts/extract-web-tools-submodule.sh <new-repo-url> --execute --add-submodule
#       additionally replace web-tools/ in this repository with the submodule
#       (two commits here; pushing this repository stays manual)
#
# The new repository must exist and be empty (no README/license commits).
set -Eeuo pipefail

export LANG=C
export LC_ALL=C

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SPLIT_BRANCH="web-tools-split"

log() { echo "[INFO] $*"; }
warn() { echo "[WARN] $*" >&2; }
die() { echo "[ERROR] $*" >&2; exit 1; }

URL="${1:-}"
MODE="dry-run"
case "${2:-}" in
    "") ;;
    --execute) MODE="execute" ;;
    *) die "Usage: $0 <new-repo-url> [--execute [--add-submodule]]" ;;
esac
ADD_SUBMODULE=0
if [[ "${3:-}" == "--add-submodule" ]]; then
    [[ "$MODE" == "execute" ]] || die "--add-submodule requires --execute"
    ADD_SUBMODULE=1
elif [[ -n "${3:-}" ]]; then
    die "Usage: $0 <new-repo-url> [--execute [--add-submodule]]"
fi

[[ -n "$URL" ]] || die "New repository URL is required (an existing, empty GitHub repository)."

cd "$REPO_DIR"
[[ -d .git ]] || die "Not a git repository: $REPO_DIR"
[[ -d web-tools ]] || die "web-tools/ not found in $REPO_DIR — already extracted?"

print_plan() {
    cat <<EOF2
Plan (repository: $REPO_DIR):
  1. git subtree split --prefix=web-tools -b $SPLIT_BRANCH
  2. git push $URL $SPLIT_BRANCH:main
  3. git branch -D $SPLIT_BRANCH
EOF2
    if [[ "$ADD_SUBMODULE" == "1" ]]; then
        cat <<EOF2
  4. git rm -r web-tools
  5. git commit -m "Remove web-tools (moved to its own repository)"
  6. rm -rf web-tools   (ignored leftovers: __pycache__, editor-studio/data/*.sqlite, ...)
  7. git submodule add $URL web-tools
  8. git commit -m "Add web-tools as a submodule"
EOF2
    fi
    cat <<EOF2
Manual afterwards:
  - git push (this repository — the script never pushes it for you).
  (.gitignore rules already live in web-tools/.gitignore — nothing to move.)
EOF2
}

if [[ "$MODE" == "dry-run" ]]; then
    print_plan
    log "Dry run: nothing was changed. Re-run with --execute to do steps 1-3$([[ "$ADD_SUBMODULE" == "1" ]] && echo " + submodule replacement")."
    exit 0
fi

# ── execute ──
[[ -z "$(git status --porcelain)" ]] || die "Working tree is not clean: commit or stash your changes first."
if [[ "$ADD_SUBMODULE" == "1" ]] && grep -Eq '^[[:space:]]*path[[:space:]]*=[[:space:]]*web-tools[[:space:]]*$' .gitmodules 2>/dev/null; then
    die "web-tools is already a submodule in this repository."
fi
[[ -x "$(git --exec-path)/git-subtree" ]] || die "git-subtree not found (install git with the subtree component)."

print_plan

if git rev-parse --verify --quiet "refs/heads/$SPLIT_BRANCH" >/dev/null; then
    die "Branch $SPLIT_BRANCH already exists: delete it (git branch -D $SPLIT_BRANCH) or push it manually."
fi

log "Splitting the web-tools history into branch $SPLIT_BRANCH..."
git subtree split --prefix=web-tools -b "$SPLIT_BRANCH"

log "Pushing $SPLIT_BRANCH to $URL (as main)..."
git push "$URL" "$SPLIT_BRANCH:main"

git branch -D "$SPLIT_BRANCH"
log "New repository ready: $URL"

if [[ "$ADD_SUBMODULE" == "1" ]]; then
    log "Replacing web-tools/ with the submodule (two commits, no push)..."
    # Ignored runtime files (__pycache__, editor-studio/data/*.sqlite,
    # node_modules) survive "git rm" and make "git submodule add" refuse the
    # directory ("already exists and is not a valid git repo"), so they are
    # removed with the directory below. Warn first: the data is not in git.
    if [[ -n "$(git status --porcelain --ignored -- web-tools)" ]]; then
        warn "Ignored/untracked files under web-tools/ will be removed with the directory."
        warn "Back up runtime data you need first (editor-studio/data/*.sqlite, db-sync-config.json, ...):"
        git status --porcelain --ignored -- web-tools | head -n 20 || true
    fi
    git rm -r web-tools
    git commit -m "Remove web-tools (moved to its own repository)"
    rm -rf web-tools
    # A local path URL needs protocol.file.allow for the child clone git
    # spawns; remote URLs (https://, git@host:) do not.
    SUBMODULE_ADD=(git submodule add)
    case "$URL" in
        *://*|*@*:*) ;;
        *) SUBMODULE_ADD=(git -c protocol.file.allow=always submodule add) ;;
    esac
    "${SUBMODULE_ADD[@]}" "$URL" web-tools \
        || die "git submodule add failed: fix the error above, then finish manually: git submodule add $URL web-tools && git commit -m 'Add web-tools as a submodule' && git push"
    git commit -m "Add web-tools as a submodule"
    log "Done. Next: git push (this repository). The .gitignore rules already live in web-tools/.gitignore."
else
    log "Split and push done. To also replace web-tools/ here, re-run with --execute --add-submodule."
fi
