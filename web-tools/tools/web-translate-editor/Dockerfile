# Web translation editor: the built Vite frontend and the Node.js API for the
# server_lang files.
#
#   docker build -t teeworlds-tools/web-translate-editor .
#   docker run --rm -p 3001:3001 -v "$PWD/../../server_lang:/data/server_lang" teeworlds-tools/web-translate-editor
#
# The stack of all utilities: web-tools/docker-compose.yml (see web-tools/DOCKER.md).

# ── build ────────────────────────────────────────────────────────────────────
FROM node:22-alpine AS build

WORKDIR /app

COPY package.json package-lock.json ./
RUN npm ci --no-audit --no-fund

COPY . .

# The admin credentials are inlined into the bundle by Vite. They come from the
# build arguments (VITE_ADMIN_USERNAME / VITE_ADMIN_PASSWORD_HASH in
# web-tools/.env); the defaults are the ones of the .env file in the repository
# (login admin, password admin).
ARG VITE_ADMIN_USERNAME=admin
ARG VITE_ADMIN_PASSWORD_HASH=8c6976e5b5410415bde908bd4dee15dfb167a9c873fc4bb8a81f6f2ab448a918
ENV VITE_ADMIN_USERNAME=$VITE_ADMIN_USERNAME \
    VITE_ADMIN_PASSWORD_HASH=$VITE_ADMIN_PASSWORD_HASH

RUN npm run build

# ── runtime ──────────────────────────────────────────────────────────────────
FROM node:22-alpine AS runtime

ENV NODE_ENV=production \
    HOST=0.0.0.0 \
    PORT=3001 \
    TRANSLATION_ROOT=/data/server_lang

WORKDIR /app

# server/index.mjs uses only Node.js built-ins: no node_modules at run time.
COPY --from=build /app/dist ./dist
COPY --from=build /app/server ./server
COPY --from=build /app/package.json ./package.json

# The translations are mounted at /data/server_lang (web-tools/docker-compose.yml);
# this directory is only the fallback for a run without a mount.
RUN mkdir -p /data/server_lang && chown -R node:node /data

USER node

EXPOSE 3001

HEALTHCHECK --interval=30s --timeout=10s --start-period=20s --retries=3 \
    CMD node -e "fetch('http://127.0.0.1:3001/api/health').then(r => process.exit(r.ok ? 0 : 1)).catch(() => process.exit(1))"

CMD ["node", "server/index.mjs"]
