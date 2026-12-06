#!/usr/bin/env bash

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

IMAGE="luceos-builder:latest"
CACHE_DIR="${HOME}/.cache/luceos"

cd "$ROOT_DIR"

if ! command -v docker >/dev/null 2>&1; then
    echo "Docker non installato."
    exit 1
fi

if ! docker info >/dev/null 2>&1; then
    echo "Avvia Docker Desktop oppure OrbStack."
    exit 1
fi

mkdir -p \
    "$ROOT_DIR/build" \
    "$CACHE_DIR/ccache" \
    "$CACHE_DIR/downloads"

echo "=== Preparazione ambiente LuceOS ==="

docker build \
    -t "$IMAGE" \
    -f "$ROOT_DIR/Dockerfile" \
    "$ROOT_DIR"

echo "=== Compilazione incrementale LuceOS ==="

container_name="luceos-build-$$-$RANDOM"
build_pid=
interrupt_build() {
    trap '' INT
    if [[ -n "$build_pid" ]]; then
        kill -TERM "$build_pid" 2>/dev/null || true
    fi
    docker rm -f "$container_name" >/dev/null 2>&1 || true
    if [[ -n "$build_pid" ]]; then
        wait "$build_pid" 2>/dev/null || true
    fi
    exit 130
}

trap interrupt_build INT
# Finish creating the named container before handling an interrupt, so
# cleanup cannot race with Docker creating it.
(
    trap '' INT
    docker create --rm --name "$container_name" \
        -v "$ROOT_DIR:/src" \
        -v "$CACHE_DIR/ccache:/root/.ccache" \
        -v "$CACHE_DIR/downloads:/root/.cache/novaos" \
        -w /src \
        "$IMAGE" \
        bash -c '
            set -e
            ccache -z
            bash scripts/build.sh "$@"
            ccache -s
        ' bash "$@" >/dev/null
)

# Waiting on a background client lets Bash handle Ctrl+C during the build.
docker start --attach "$container_name" &
build_pid=$!
wait "$build_pid" || {
    status=$?
    docker rm -f "$container_name" >/dev/null 2>&1 || true
    exit "$status"
}
trap - INT

echo "=== Artefatti disponibili ==="

ls -lh build/kernel.elf build/bootx64.efi
if [[ -f build/nova.img && " $* " != *" --no-disk "* ]]; then
    ls -lh build/nova.img
fi

echo "=== Build completata ==="
