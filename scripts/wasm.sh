#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
if ! command -v emcmake >/dev/null; then
    echo 'Активируйте Emscripten SDK, чтобы команда emcmake была доступна в PATH.' >&2
    exit 1
fi
wasm_build="${EVAC_WASM_BUILD:-${TMPDIR:-/tmp}/evac-wasm}"
emcmake cmake -S . -B "$wasm_build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$wasm_build" --parallel 4
