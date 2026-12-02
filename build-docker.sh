#!/usr/bin/env bash
# Build Visincy.vpk with only Docker installed (Git Bash / WSL on Windows).
set -euo pipefail
docker run --rm -v "$PWD":/src -w /src vitasdk/vitasdk:latest bash -lc '
  export VITASDK=${VITASDK:-/usr/local/vitasdk}; export PATH=$VITASDK/bin:$PATH
  vdpm vita2d curl mbedtls libpng libjpeg-turbo freetype zlib
  SMB=ON; vdpm libsmb2 || SMB=OFF
  cmake -S . -B build -DVITASYNC_SMB=$SMB && cmake --build build -j$(nproc)
'
echo "Done: build/Visincy.vpk"
