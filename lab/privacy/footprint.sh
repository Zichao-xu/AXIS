#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E039 isolated build. No source file in the checkout is patched.
set -eu
cd "$(dirname "$0")/../.."
root=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/lab.mk" <<'MAKE'
include Makefile
footprint: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/footprint footprint.c $(NATIVE) $(LIBS)
MAKE
for trial in stock scalar parallel; do
    dest="$tmp/$trial"
    mkdir -p "$dest/core"
    cp -R core/Makefile core/src core/tools core/include core/arch core/tests "$dest/core/"
    cp lab/privacy/footprint.c "$dest/core/"
    ln -s "$root/third_party" "$dest/third_party"
    ln -s "$root/platform" "$dest/platform"
    if [ "$trial" != stock ]; then
        patch -s -d "$dest" -p1 < lab/privacy/footprint-scalar.patch
    fi
    if [ "$trial" = parallel ]; then
        patch -s -d "$dest" -p1 < lab/privacy/footprint-parallel.patch
    fi
    (
        cd "$dest/core"
        echo "$trial"
        wc -l src/*.c include/axis/*.h tools/*.[ch] | tail -1
        wc -l src/handshake.c src/device.c src/dataplane.c src/allowedips.c \
          include/axis/handshake.h include/axis/device.h include/axis/dataplane.h include/axis/allowedips.h | tail -1
        make -s -f "$tmp/lab.mk" build/test_core build/test_hs build/test_device build/axis
        for t in test_core test_hs test_device; do
            "build/$t" > "$tmp/result"
            tail -1 "$tmp/result"
        done
        if [ "$(uname -s)" = Darwin ]; then
            size -m build/axis | grep 'Section __text:'
            stat -f 'bytes=%z' build/axis
        fi
        if [ "$trial" != stock ]; then make -s -f "$tmp/lab.mk" footprint; fi
    )
done
for j in 1 2 3; do
    for trial in scalar parallel; do
        echo "$trial $j"
        "$tmp/$trial/core/build/footprint"
    done
done
