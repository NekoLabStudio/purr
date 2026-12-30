#!/bin/sh
# Link only Purr's version of meshoptimizer. The sampling process uses
# the game's older map compiler and writes a little-endian local fixture.
set -eu
test "$#" = 1 || { echo "Usage: sh $0 /tmp/geometry_probe" >&2; exit 1; }
here=$(CDPATH='' cd "$(dirname "$0")" && pwd)
meshopt="$here/../../../../godot/thirdparty/meshoptimizer"
"${CXX:-c++}" -std=c++17 -O3 -ffp-contract=off -Wall -Wextra -I"$meshopt" \
 "$here/geometry_probe.cpp" "$meshopt/allocator.cpp" "$meshopt/clusterizer.cpp" \
 "$meshopt/indexgenerator.cpp" "$meshopt/partition.cpp" "$meshopt/simplifier.cpp" \
 "$meshopt/vertexcodec.cpp" "$meshopt/indexcodec.cpp" "$meshopt/vcacheoptimizer.cpp" "$meshopt/meshletutils.cpp" -o "$1"
