#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Package the eight tested build directories, without rebuilding them.
set -euo pipefail
cd "$(dirname "$0")/../.."
v=$(cat packages/axiscore/VERSION)
root=core/build/sdk
dest=$root/release-$v
mkdir -p "$dest"
files=()
for os in darwin linux openwrt windows; do
  for arch in amd64 arm64; do
    name=axiscore-v$v-$os-$arch
    d=$root/$name
    test -s "$d/include/axis/core.h" && test -s "$d/lib/libaxiscore.a" || exit 1
    for notice in LICENSE LICENSE-MIT LICENSE-GPL-2.0 LICENSING.md LICENSES/*.txt; do cmp "$notice" "$d/$notice"; done
    for notice in core/arch/licenses/*; do cmp "$notice" "$d/notices/${notice##*/}"; done
    for dep in mlkem-native mldsa-native; do cmp "third_party/$dep/LICENSE" "$d/notices/$dep"; done
    case $os in
      windows) test -s "$d/notices/Wintun.txt"; test -s "$d/bin/axiscore.exe"; test -s "$d/bin/wintun.dll"
        test -s "$d/lib/axiscore.dll"; test -s "$d/lib/axiscore.lib";;
      darwin) test -x "$d/bin/axiscore"; test -s "$d/lib/libaxiscore.dylib";;
      *) test -x "$d/bin/axiscore"; test -s "$d/lib/libaxiscore.so";;
    esac
    cp packages/axiscore/{VERSION,README.md} "$d/"
    cp core/tests/sdk.c "$d/example.c"
    rm -f "$dest/$name.zip"
    (cd "$root" && zip -Xqr "release-$v/$name.zip" "$name")
    unzip -tq "$dest/$name.zip"
    files+=("$name.zip")
  done
done
(cd "$dest" && shasum -a 256 "${files[@]}" >SHA256SUMS && shasum -a 256 -c SHA256SUMS)
