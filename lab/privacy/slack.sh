#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
set -eu
cd "$(dirname "$0")/../.."
root=$PWD
target=${1:-slack}
case "$target" in slack|flights) ;; *) exit 2;; esac
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
cat > "$tmp/build.mk" <<'MAKE'
include Makefile
slack flights: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/$@ ../lab/privacy/$@.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
MAKE
for mode in stock paired; do
    dest="$tmp/$mode"
    mkdir -p "$dest/core" "$dest/lab/privacy"
    cp -R core/Makefile core/src core/tools core/include core/arch core/tests "$dest/core/"
    cp "lab/privacy/$target.c" lab/privacy/feedback.c lab/privacy/timed.h "$dest/lab/privacy/"
    ln -s "$root/third_party" "$dest/third_party"
    ln -s "$root/platform" "$dest/platform"
    if [ "$mode" = paired ]; then
        patch -s -d "$dest" -p1 <lab/privacy/footprint-scalar.patch
    fi
    make -s -C "$dest/core" -f "$tmp/build.mk" "$target"
    "$dest/core/build/$target" > "$tmp/$mode.txt" &
    if [ "$mode" = stock ]; then stock=$!; else paired=$!; fi
done
wait "$stock"
wait "$paired"
if [ "$target" = flights ]; then
    cat "$tmp/stock.txt"
    tail -n +2 "$tmp/paired.txt"
    exit 0
fi
cmp "$tmp/stock.txt" "$tmp/paired.txt"
awk -f lab/privacy/slack.awk "$tmp/stock.txt"
