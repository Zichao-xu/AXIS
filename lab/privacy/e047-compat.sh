#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
set -eu
cd "$(dirname "$0")/../.."
root=$PWD
umask 077
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
for v in v3 e047; do
    d=$tmp/$v
    mkdir -p "$d/core" "$d/platform"
    if [ "$v" = v3 ]; then
        # Only the negative control needs the historical sources.
        git archive c2ee76a core platform/kernel >"$tmp/control.tar"
        tar xf "$tmp/control.tar" -C "$d"
        mkdir -p "$d/core/tests/host" # with the adapter that fits their IPv4-only interface
        git show 7d28ca0:core/tests/host/kc_os.h >"$d/core/tests/host/kc_os.h"
    else
        cp -R core/Makefile core/src core/tools core/include core/arch core/tests "$d/core/"
        cp -R platform/kernel "$d/platform/"
    fi
    ln -s "$root/third_party" "$d/third_party"
    cat >"$d/core/e047.mk" <<'MAKE'
include Makefile
compat: $(VECTORS)
	$(CC) $(CFLAGS) -Itests/host $(INC) -pthread -o $(OUT)/compat compat.c $(VECTORS) $(LIBS)
.PHONY: compat
MAKE
    cp lab/privacy/e047-compat.c "$d/core/compat.c"
    make -s -C "$d/core" -f e047.mk compat
    if [ "$v" = e047 ]; then
        make -s -C "$d/core" build/test_roam
        "$d/core/build/test_roam"
    fi
    "$d/core/build/compat" >"$tmp/$v.bin"
done
cd "$tmp"
for v in v3 e047; do
    for input in v3 e047; do
        mode=mixed
        if [ "$v" = "$input" ]; then mode=same; fi
        "$v/core/build/compat" "$mode" <"$input.bin"
    done
done
shasum -a 256 -c "$root/lab/privacy/e047-vectors.sha256"
