#!/usr/bin/env bash
# Builds and runs src/test_pmove.cpp. Needs hop (github.com/alanfischer/hop, header-only):
# HOP=/path/to/hop ./src/run_tests.sh, or with no HOP a shallow clone into src/.hop.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
hop="${HOP:-$here/.hop}"
if [ ! -f "$hop/include/hop/lite.h" ]; then
	git clone --depth 1 https://github.com/alanfischer/hop "$hop"
fi
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
"${CXX:-g++}" -O2 -std=c++17 -Wall -Wextra -Werror -isystem "$hop/include" "$here/test_pmove.cpp" -o "$out/test_pmove"
"$out/test_pmove" "$here/../tests/ladder_cases.csv" "$here/../tests/carry_cases.csv"
