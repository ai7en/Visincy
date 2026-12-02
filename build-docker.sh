#!/usr/bin/env bash
# Build Visincy.vpk with only Docker installed (Git Bash / WSL on Windows).
set -euo pipefail
docker run --rm -v "$PWD":/src -w /src vitasdk/vitasdk:latest bash -lc '
  export VITASDK=${VITASDK:-/usr/local/vitasdk}; export PATH=$VITASDK/bin:$PATH
  cmake -S . -B build -DVITASYNC_SMB=ON && cmake --build build -j$(nproc)
'
echo "Done: build/Visincy.vpk"
