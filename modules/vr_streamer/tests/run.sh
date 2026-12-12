#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
out="${TMPDIR:-/tmp}/purr_psvr2_tests"
c++ -std=c++17 -O1 -Wall -Wextra -I../../godot/thirdparty/openxr/include tests/psvr2_test.cpp -o "$out"
"$out"
