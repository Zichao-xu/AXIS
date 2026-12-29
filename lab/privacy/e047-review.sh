#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E050. Test the integrated core without changing the working tree.
set -eu
cd "$(dirname "$0")/../.."
root=$PWD
umask 077
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
mkdir "$tmp/core"
cp -R core/Makefile core/src core/tools core/include core/arch core/tests "$tmp/core/"
ln -s "$root/third_party" "$tmp/third_party"
ln -s "$root/platform" "$tmp/platform"
cp lab/privacy/e047.mk "$tmp/core/"
cp lab/privacy/e047-link.c "$tmp/core/link.c"
cp lab/privacy/e047-review.c "$tmp/core/review.c"
cp lab/privacy/continuity.c "$tmp/core/"
sed 's/k.len==64/k.len==AXIS_COOKIE_LEN/g;s/1232+64+/1232+AXIS_COOKIE_LEN+/' lab/privacy/footprint.c >"$tmp/core/audit.c"
cd "$tmp/core"
make -s -f e047.mk review link continuity audit build/test_core build/test_hs build/test_device
for x in review continuity audit test_core test_hs test_device; do "build/$x"; done
wc -l src/handshake.c src/device.c src/dataplane.c src/allowedips.c include/axis/handshake.h include/axis/device.h include/axis/dataplane.h include/axis/allowedips.h | tail -1
if [ "$#" -gt 0 ]; then
    # Explicit output path must be new, outside the repository.
    case "$1" in "$root"/*) exit 2;; /*) ;; *) exit 2;; esac
    make -s -f e047.mk router desktop
    mkdir "$1"
    cp build/link build/router build/desktop.exe "$1/"
fi
