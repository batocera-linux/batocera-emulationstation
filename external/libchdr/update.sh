#!/bin/sh
# Usage: update.sh <libchdr checkout>; then update VERSION and CMakeLists.txt (sources, deps folders)
set -e
S=${1:?libchdr checkout}; D=$(dirname "$0")

L=$(basename "$S"/deps/lzma-*); Z=$(basename "$S"/deps/zstd-*)

rm -rf "$D/include" "$D/src" "$D/deps"
mkdir -p "$D/src" "$D/deps/$L" "$D/deps/$Z"
cp -r "$S/include" "$S/LICENSE.txt" "$D/"
cp "$S"/src/*.c "$S"/src/*.h "$D/src/"
cp -r "$S/deps/$L/include" "$S/deps/$L/src" "$S/deps/$L/LICENSE" "$D/deps/$L/"
cp "$S/deps/$Z/zstd.h" "$S/deps/$Z/zstd_errors.h" "$S/deps/$Z/zstddeclib.c" "$D/deps/$Z/"

# some upstream files are CRLF: LF like the rest of ES, so patches survive copies
grep -rlI "$(printf '\r')" "$D/include" "$D/src" "$D/deps" | xargs -r sed -i 's/\r$//'

echo "libchdr $(git -C "$S" rev-parse HEAD)"
