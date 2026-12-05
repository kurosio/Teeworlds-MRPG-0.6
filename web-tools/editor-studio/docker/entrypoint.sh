#!/bin/sh
# Entry point of the Editor Studio image (php:8.2-apache).
#
#   1. EDITOR_STUDIO_UID / EDITOR_STUDIO_GID (set by deploy.sh on Linux) give
#      the Apache worker the ids of the owner of the project, so the mounted
#      data/, scenarios/ and maps/ stay writable for both sides;
#   2. PHP_* replace the limits written in apache-config.conf;
#   3. a mounted directory that is not writable is reported;
#   4. the database of the studio is prepared (EDITOR_STUDIO_INIT=0 skips it):
#      created on the first start, the password of the administrator is printed
#      to the log of the container; the settings of the environment are applied
#      on every start;
#   5. the entry point of the image (apache2-foreground) is started.
set -eu

APP_DIR=/var/www/html
VHOST=/etc/apache2/sites-available/editor-studio.conf
WORKER=www-data

log() { printf '[editor-studio] %s\n' "$*"; }

is_id() {
    case "$1" in
        '' | *[!0-9]*) return 1 ;;
    esac
    [ "$1" -gt 0 ]
}

# 1. uid/gid of the Apache worker.
remap_worker() {
    cur_uid=$(id -u "$WORKER")
    cur_gid=$(id -g "$WORKER")
    new_uid=${EDITOR_STUDIO_UID:-$cur_uid}
    new_gid=${EDITOR_STUDIO_GID:-$cur_gid}

    if ! is_id "$new_uid"; then
        log "WARNING: EDITOR_STUDIO_UID='$new_uid' is not a positive number, ignored"
        new_uid=$cur_uid
    fi
    if ! is_id "$new_gid"; then
        log "WARNING: EDITOR_STUDIO_GID='$new_gid' is not a positive number, ignored"
        new_gid=$cur_gid
    fi
    if [ "$new_uid" = "$cur_uid" ] && [ "$new_gid" = "$cur_gid" ]; then
        return 0
    fi

    # The ids must not already belong to another account of the image.
    other_user=$(getent passwd "$new_uid" | cut -d: -f1 || true)
    other_group=$(getent group "$new_gid" | cut -d: -f1 || true)
    if [ -n "$other_user" ] && [ "$other_user" != "$WORKER" ]; then
        log "WARNING: uid $new_uid already belongs to '$other_user' in the image; the Apache worker stays $cur_uid:$cur_gid"
        return 0
    fi
    if [ -n "$other_group" ] && [ "$other_group" != "$WORKER" ]; then
        log "WARNING: gid $new_gid already belongs to '$other_group' in the image; the Apache worker stays $cur_uid:$cur_gid"
        return 0
    fi

    # /etc/passwd: name:password:uid:gid:... — both ids of the worker change.
    sed -i "s/^${WORKER}:x:${cur_uid}:[0-9][0-9]*:/${WORKER}:x:${new_uid}:${new_gid}:/" /etc/passwd
    sed -i "s/^${WORKER}:x:${cur_gid}:/${WORKER}:x:${new_gid}:/" /etc/group
    if [ "$(id -u "$WORKER")" != "$new_uid" ] || [ "$(id -g "$WORKER")" != "$new_gid" ]; then
        log "WARNING: the ids of $WORKER are still $(id -u "$WORKER"):$(id -g "$WORKER"), expected $new_uid:$new_gid"
        return 0
    fi
    chown "$WORKER:$WORKER" "$APP_DIR"
    log "the Apache worker $WORKER runs as $new_uid:$new_gid"
}

# 2. PHP limits: php_value of the vhost wins over php.ini, so they are replaced there.
apply_php_limit() {
    name=$1
    directive=$2
    kind=$3
    value=$(printenv "$name" 2>/dev/null || true)
    [ -n "$value" ] || return 0

    case "$value" in
        [0-9]*) ;;
        *)
            log "WARNING: $name='$value' is not a number, ignored"
            return 0
            ;;
    esac
    if [ "$kind" = size ]; then
        case "$value" in
            *[!0-9KMGkmg]*)
                log "WARNING: $name='$value' is not a size like 512M, ignored"
                return 0
                ;;
        esac
    else
        case "$value" in
            *[!0-9]*)
                log "WARNING: $name='$value' is not a number of seconds, ignored"
                return 0
                ;;
        esac
    fi

    sed -i "s#^[[:space:]]*php_value ${directive} .*#        php_value ${directive} ${value}#" "$VHOST"
    log "PHP ${directive} = ${value}"
}

# 3. The directories mounted from the host must be writable by the worker.
check_writable() {
    dir=$1
    [ -d "$dir" ] || return 0
    if runuser -u "$WORKER" -- test -w "$dir" 2>/dev/null; then
        return 0
    fi
    log "WARNING: $dir is not writable by $WORKER ($(id -u "$WORKER"):$(id -g "$WORKER"))."
    log "         Start the stack with deploy.sh (it passes the ids of the owner of the project),"
    log "         set EDITOR_STUDIO_UID / EDITOR_STUDIO_GID in web-tools/.env, or chown the directory on the host."
}

if [ -n "${EDITOR_STUDIO_UID:-}" ] || [ -n "${EDITOR_STUDIO_GID:-}" ]; then
    remap_worker
fi

apply_php_limit PHP_MEMORY_LIMIT memory_limit size
apply_php_limit PHP_UPLOAD_MAX_FILESIZE upload_max_filesize size
apply_php_limit PHP_POST_MAX_SIZE post_max_size size
apply_php_limit PHP_MAX_EXECUTION_TIME max_execution_time seconds

if command -v runuser >/dev/null 2>&1; then
    for dir in "$APP_DIR/data" "$APP_DIR/scenarios" "$APP_DIR/maps"; do
        check_writable "$dir"
    done
fi

# 4. The database of the studio (docker/editor-studio-init -> tools/init-db.php).
# Without it nobody could log in, so a failure stops the container instead of
# starting a studio that cannot be used.
if [ "${EDITOR_STUDIO_INIT:-1}" != "0" ]; then
    if ! editor-studio-init; then
        log "ERROR: the database of the studio was not prepared (see the messages above)."
        log "         Fix the problem and start the stack again; EDITOR_STUDIO_INIT=0 skips this step."
        exit 1
    fi
fi

# 5. Apache.
exec docker-php-entrypoint "$@"
