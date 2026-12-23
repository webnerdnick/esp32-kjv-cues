#!/usr/bin/env bash
# Build for one board: ./board.sh 1.8|2.06 <idf.py arguments>
#   ./board.sh 2.06 build
#   ./board.sh 2.06 -p /dev/ttyACM0 flash
set -euo pipefail
cd "$(dirname "$0")"
board="${1:?board: 1.8 or 2.06}"; shift
case "$board" in
    1.8)  exec idf.py -D KJV_BOARD=1.8 "$@" ;;
    2.06) exec idf.py -B build_2_06 -D KJV_BOARD=2.06 "$@" ;;
    *) echo "board must be 1.8 or 2.06" >&2; exit 1 ;;
esac
