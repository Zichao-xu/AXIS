#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Build one SDK on macOS with Xcode, Zig and NASM.
set -euo pipefail
cd "$(dirname "$0")/../../core"
v=$(cat ../packages/axiscore/VERSION)
os=$1 arch=$2
case "$os" in darwin|windows|linux|openwrt) ;; *) exit 2;; esac
case "$arch" in arm64|amd64) ;; *) exit 2;; esac
out=build/sdk/axiscore-v$v-$os-$arch
obj=build/sdk/obj-$os-$arch
rm -rf "$obj" "$out"
mkdir -p "$out/lib" "$out/bin" "$obj"
cp -R include "$out/"
cp -R arch/licenses "$out/notices"
cp -R ../LICENSES "$out/"
cp ../LICENSE ../LICENSE-MIT ../LICENSE-GPL-2.0 ../LICENSING.md "$out/"
for p in mlkem-native mldsa-native; do cp ../third_party/$p/LICENSE "$out/notices/$p"; done
cc=(zig cc)
src=(src/*.c src/pq_asm.S)
flags=(-O2 -g0 -Iinclude -Isrc -Iarch/aarch64 -Iarch/x86_64 -I../platform/kernel -I../platform/linux/kmod -I../third_party/mldsa-native/mldsa "-DAXISCORE_VERSION=\"$v\"")
lib=libaxiscore.so
tool=tools/axis.c
bin=axiscore
link=(-pthread)
shared=(-shared)
cpu=x86_64
if [[ $arch = arm64 ]]; then cpu=aarch64; else [[ $arch = amd64 ]]; fi
case $os in
darwin)
  cc=(clang -mmacosx-version-min=12.0 -arch "${cpu/aarch64/arm64}")
  if [[ $arch = arm64 ]]; then src+=(arch/aarch64/*-ios64.S); else src+=(arch/x86_64/*-macosx.S); fi
  lib=libaxiscore.dylib
  shared=(-dynamiclib -install_name @rpath/$lib);;
linux|openwrt)
  abi=gnu
  if [[ $os = openwrt ]]; then abi=musl; fi
  cc+=(-target "$cpu-linux-$abi")
  flags+=(-fPIC)
  shared+=(-Wl,-soname,$lib)
  link+=(-s)
  if [[ $arch = arm64 ]]; then src+=(arch/aarch64/*-linux64.S); else src+=(arch/x86_64/*-elf.S); fi;;
windows)
  cc+=(-target "$cpu-windows-gnu")
  bin=axiscore.exe lib=axiscore.dll tool=tools/axis-win.c
  link=(-s -lws2_32 -liphlpapi -lbcrypt -ladvapi32)
  shared+=(-Wl,--export-all-symbols)
  wt=$(make -s --no-print-directory wintun)
  cp "$wt/bin/$arch/wintun.dll" "$out/bin/"
  cp "$wt/LICENSE.txt" "$out/notices/Wintun.txt"
  flags+=(-I$wt/include -I../platform/windows/compat)
  if [[ $arch = arm64 ]]; then src+=(arch/aarch64/*-win64.S); else
    for f in arch/x86_64/*-win.asm; do nasm -f win64 -Iarch/x86_64/ -o "$obj/${f##*/}.o" "$f"; done
  fi;;
*) exit 2;;
esac
for f in "${src[@]}"; do
  "${cc[@]}" "${flags[@]}" -c "$f" -o "$obj/${f##*/}.o"
done
zig ar rcs "$out/lib/libaxiscore.a" "$obj"/*.o
"${cc[@]}" -g0 "${shared[@]}" "$obj"/*.o "${link[@]}" -o "$out/lib/$lib"
"${cc[@]}" "${flags[@]}" "$tool" "$out/lib/libaxiscore.a" "${link[@]}" -o "$out/bin/$bin"
if [[ $os = windows ]]; then
  mv "$out/lib/"*.lib "$out/lib/axiscore.lib"
  lib=axiscore.lib
fi

for kind in static dynamic; do
  target=$out/lib/$lib
  if [[ $kind = static ]]; then target=$out/lib/libaxiscore.a; fi
  "${cc[@]}" -O2 -g0 -I"$out/include" tests/sdk.c "$target" "${link[@]}" -o "$obj/test-$kind"
done
