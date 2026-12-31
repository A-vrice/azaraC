#!/usr/bin/env bash
# azaraC を wasm/dist/azarac.wasm へビルドする。
#   pip install -r wasm/requirements.txt
#   wasm/build.sh                         # 日本語ラベル
#   wasm/build.sh -DAZARAC_LANG_EN=1      # 日英併記（追加の引数はコンパイラへ渡す）
set -euo pipefail

cd "$(dirname "$0")/.."
out="${AZARAC_WASM_OUT:-wasm/dist/azarac.wasm}"
mkdir -p "$(dirname "$out")"

"${PYTHON:-python3}" -m ziglang c++ \
    -target wasm32-wasi -mexec-model=reactor \
    -std=c++17 -O3 -flto -fno-exceptions -fno-rtti -Wall -Wextra -Werror \
    -DARDUINO=0 -DAZARAC_EXTERNAL_CLOCK=1 "$@" -Isrc \
    wasm/azarac_wasm.cpp src/*.cpp src/*/*.cpp \
    -Wl,--gc-sections -Wl,-z,stack-size=65536 -s -o "$out"
