#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Write only self-generated traffic into a new private directory.
set -eu
umask 077
cd "$(dirname "$0")/../.."
root=$PWD
fixture=visibility
case ${2:-visibility} in metadata) fixture=metadata;; visibility) ;; *) exit 2;; esac
out=${1:?supply an absolute new output directory}
case "$out" in /*) ;; *) exit 2;; esac
mkdir "$out"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat >"$tmp/check.mk" <<'MAKE'
include Makefile
capture: $(NATIVE)
	$(CC) $(CFLAGS) -I. $(INC) -pthread -o $(OUT)/capture visibility.c $(NATIVE) $(LIBS) -lpcap
MAKE
for mode in v3 paired; do
    dest="$tmp/$mode"
    mkdir -p "$dest/core" "$out/$mode"
    cp -R core/Makefile core/src core/tools core/include core/arch core/tests "$dest/core/"
    cp "lab/privacy/$fixture.c" "$dest/core/visibility.c"
    ln -s "$root/third_party" "$dest/third_party"
    ln -s "$root/platform" "$dest/platform"
    if [ "$mode" = paired ]; then
        patch -s -d "$dest" -p1 <lab/privacy/footprint-scalar.patch
    fi
    make -s -C "$dest/core" -f "$tmp/check.mk" capture
    (cd "$out/$mode"; "$dest/core/build/capture")
done
