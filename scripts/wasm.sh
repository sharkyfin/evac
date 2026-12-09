#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
if ! command -v emcmake >/dev/null; then
    unity_sdk=/Applications/Unity/Hub/Editor/6000.6.8f1/PlaybackEngines/WebGLSupport/BuildTools/Emscripten
    export EM_CONFIG="$unity_sdk/.emscripten"
    export PATH="$unity_sdk/emscripten:$PATH"
fi
wasm_build="${EVAC_WASM_BUILD:-${TMPDIR:-/tmp}/evac-wasm}"
emcmake cmake -S . -B "$wasm_build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$wasm_build" --parallel 4
