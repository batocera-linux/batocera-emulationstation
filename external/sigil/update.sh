#!/bin/sh
# Usage: update.sh <sigil checkout, cloned with --recursive>; then update VERSION and CMakeLists.txt's sources
# libchdr is external/libchdr's (its own update.sh)
set -e
S=${1:?sigil checkout}; D=$(dirname "$0")

rm -rf "$D/include" "$D/src" "$D/licenses" "$D/third_party"
cp -r "$S/include" "$S/src" "$S/licenses" "$S/LICENSE" "$D/"

mkdir -p "$D/third_party/tiny-AES-c"
cp "$S"/third_party/tiny-AES-c/aes.c "$S"/third_party/tiny-AES-c/aes.h "$S"/third_party/tiny-AES-c/unlicense.txt "$D/third_party/tiny-AES-c/"

echo "sigil $(git -C "$S" rev-parse HEAD), tiny-AES-c $(git -C "$S/third_party/tiny-AES-c" rev-parse HEAD)"
