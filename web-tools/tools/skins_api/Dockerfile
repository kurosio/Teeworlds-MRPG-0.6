# skins_api: renders Teeworlds skins (FastAPI + uvicorn).
#
#   docker build -t teeworlds-tools/skins-api .
#   docker run --rm -p 8000:8000 teeworlds-tools/skins-api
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

COPY main.py ./
COPY skins ./skins

# /app/skins is the cache of the downloaded sheets (a volume in compose) and
# holds default.png, the sheet used for unknown skins. The process runs as an
# unprivileged user without a passwd entry; the volume is created with this
# ownership when the stack starts for the first time.
RUN chown -R 10001:10001 /app

USER 10001:10001

EXPOSE 8000

HEALTHCHECK --interval=30s --timeout=10s --start-period=20s --retries=3 \
    CMD python -c "import sys, urllib.request; sys.exit(0 if urllib.request.urlopen('http://127.0.0.1:8000/health', timeout=5).status == 200 else 1)"

CMD ["python", "-m", "uvicorn", "main:app", "--host", "0.0.0.0", "--port", "8000"]
