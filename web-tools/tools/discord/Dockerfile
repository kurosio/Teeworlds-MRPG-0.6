# Discord bridge: chat and announcements between the game servers and Discord.
#
#   docker build -t teeworlds-tools/discord-bridge .
#   docker run --rm -v "$PWD/bridge.cfg:/app/bridge.cfg:ro" teeworlds-tools/discord-bridge python main.py --check-config
#   docker run --rm -v "$PWD/bridge.cfg:/app/bridge.cfg:ro" teeworlds-tools/discord-bridge python main.py --check-connections
#
# The stack of all utilities: web-tools/docker-compose.yml (see web-tools/DOCKER.md).
FROM python:3.11-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    PIP_NO_CACHE_DIR=1 \
    PIP_DISABLE_PIP_VERSION_CHECK=1

WORKDIR /app

COPY requires.txt ./
RUN pip install --no-cache-dir -r requires.txt

COPY . /app

# The config is mounted at run time (/app/bridge.cfg, read-only) and never baked
# into the image. /app/state is a volume: muted_players.json and
# bridge_disabled.json (DISCORD_BRIDGE_STATE_DIR). The process runs as an
# unprivileged user without a passwd entry; /app is writable for bridge.log.
RUN mkdir -p /app/state && chown -R 10001:10001 /app

USER 10001:10001

ENV DISCORD_BRIDGE_CONFIG=/app/bridge.cfg \
    DISCORD_BRIDGE_STATE_DIR=/app/state

# Without a bot token the bridge cannot log in: the container stays idle (and
# does not restart in a loop) until the token is set in bridge.cfg or
# $DISCORD_BOT_TOKEN and the container is restarted.
CMD ["python", "main.py", "--idle-if-unconfigured"]
