#!/usr/bin/env bash
# Build and run the kjv_core host tests (PC, no ESP-IDF needed).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build_host
g++ -std=c++17 -O2 -Wall -Wextra -Werror \
    -I components/kjv_core/include \
    components/kjv_core/*.cpp host_test/main.cpp \
    -o build_host/kjv_core_test
./build_host/kjv_core_test data/kjv.bin data/golden.tsv
