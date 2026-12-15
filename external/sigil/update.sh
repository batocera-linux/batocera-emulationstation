#!/bin/sh
# Usage: update.sh <sigil checkout, cloned with --recursive>; then update VERSION and CMakeLists.txt's sources
set -e
S=${1:?sigil checkout}; D=$(dirname "$0")
C=$S/third_party/libchdr; Z=$C/deps/zstd-1.5.6/lib; L=$C/deps/lzma-24.05

rm -rf "$D/include" "$D/src" "$D/licenses" "$D/third_party"
cp -r "$S/include" "$S/src" "$S/licenses" "$S/LICENSE" "$D/"

mkdir -p "$D/third_party/libchdr/deps/zstd/lib" "$D/third_party/libchdr/deps/lzma/src" "$D/third_party/tiny-AES-c"
cp -r "$C/include" "$C/src" "$C/LICENSE.txt" "$D/third_party/libchdr/"
cp -r "$Z/common" "$Z/decompress" "$Z/zstd.h" "$Z/zstd_errors.h" "$Z/zdict.h" "$D/third_party/libchdr/deps/zstd/lib/"
rm -f "$D"/third_party/libchdr/deps/zstd/lib/decompress/*.S
cp "$Z/../LICENSE" "$D/third_party/libchdr/deps/zstd/"
cp -r "$L/include" "$L/LICENSE" "$D/third_party/libchdr/deps/lzma/"
for f in Alloc Bra86 BraIA64 CpuArch Delta LzFind Lzma86Dec LzmaDec Sort; do cp "$L/src/$f.c" "$D/third_party/libchdr/deps/lzma/src/"; done
cp "$S"/third_party/tiny-AES-c/aes.c "$S"/third_party/tiny-AES-c/aes.h "$S"/third_party/tiny-AES-c/unlicense.txt "$D/third_party/tiny-AES-c/"

echo "sigil $(git -C "$S" rev-parse HEAD), libchdr $(git -C "$C" rev-parse HEAD), tiny-AES-c $(git -C "$S/third_party/tiny-AES-c" rev-parse HEAD)"
