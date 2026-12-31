#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="localhost/sicily4-mingw:latest"

if ! podman image exists "$IMAGE"; then
    echo "[build] Building MinGW-w64 cross-compile image ($IMAGE)..."
    podman build -t "$IMAGE" -f "$ROOT/native/Containerfile" "$ROOT/native"
fi

echo "[build] Cross-compiling native/ -> payload/dxgi.dll..."
podman run --rm \
    -v "$ROOT:/work:Z" \
    -w /work/native \
    "$IMAGE" \
    bash -c '
        set -euo pipefail
        mkdir -p build-mingw
        x86_64-w64-mingw32-g++ \
            -std=c++17 -O2 -Wall -Wextra -fno-exceptions -fno-rtti \
            -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_CRT_SECURE_NO_WARNINGS \
            -shared \
            -Isrc \
            src/dllmain.cpp \
            src/log.cpp \
            src/pattern.cpp \
            src/dxgi_proxy.cpp \
            src/udp_bridge.cpp \
            src/remote_player.cpp \
            src/engine.cpp \
            dxgi.def \
            -o build-mingw/dxgi.dll \
            -lws2_32 -lkernel32 -luser32 \
            -static -static-libgcc -static-libstdc++ \
            -Wl,--enable-stdcall-fixup -s
        cp build-mingw/dxgi.dll /work/payload/dxgi.dll
    '

echo "[verify] Checking PE imports & exports of payload/dxgi.dll..."
if command -v objdump >/dev/null 2>&1; then
    echo "--- DLL Imports ---"
    objdump -p "$ROOT/payload/dxgi.dll" | grep "DLL Name:"
    echo "--- Export Count ---"
    objdump -p "$ROOT/payload/dxgi.dll" | grep -A 30 "Export Address Table" | head -n 30
    if objdump -p "$ROOT/payload/dxgi.dll" | grep -qi "GLOBALROOT"; then
        echo "ERROR: Found GLOBALROOT forwarder in dxgi.dll!" >&2
        exit 1
    fi
fi

echo "[done] Built $ROOT/payload/dxgi.dll ($(stat -c%s "$ROOT/payload/dxgi.dll") bytes)"
