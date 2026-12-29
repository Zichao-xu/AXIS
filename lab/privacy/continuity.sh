#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
set -eu
cd "$(dirname "$0")/../.."
root=$PWD
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
cat > "$tmp/lab.mk" <<'MAKE'
include Makefile
continuity layout-udp: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -I. -pthread -o $(OUT)/$@ $@.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
audit: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/audit audit.c $(NATIVE) $(LIBS)
MAKE
case ${1:-matrix} in
    matrix) modes='stock paired private scoped';;
    udp) modes='private scoped compact variable';;
    *) exit 2;;
esac
for mode in $modes; do
    dest="$tmp/$mode"
    mkdir -p "$dest/core"
    cp -R core/Makefile core/src core/tools core/include core/arch core/tests "$dest/core/"
    cp lab/privacy/continuity.c "$dest/core/"
    ln -s "$root/third_party" "$dest/third_party"
    ln -s "$root/platform" "$dest/platform"
    if [ "$mode" != stock ]; then
        patch -s -d "$dest" -p1 <lab/privacy/footprint-scalar.patch
    fi
    if [ "$mode" != stock ] && [ "$mode" != paired ]; then
        patch -s -d "$dest" -p1 <lab/privacy/metadata-private.patch
        if [ "$mode" != private ]; then
            patch -s -d "$dest" -p1 <lab/privacy/metadata-scoped.patch
        fi
        sed 's/k.len==64/k.len==AXIS_COOKIE_LEN/g;s/1232+64+/1232+AXIS_COOKIE_LEN+/' lab/privacy/footprint.c >"$dest/core/audit.c"
    fi
    if [ "${1:-matrix}" = udp ]; then
        cp lab/privacy/layout-udp.c "$dest/core/"
        sed 's/now(), 0, buf, size/now(), type==AXIS_MSG_CONF \&\& confirm_busy, buf, size/' lab/privacy/minimal.c >"$dest/core/minimal.c"
        if [ "$mode" = compact ] || [ "$mode" = variable ]; then
            (cd "$dest/core"
             for f in src/device.c src/handshake.c include/axis/dataplane.h; do
                 sed 's/AXIS E047/AXIS E048/g;s/VERSION 247/VERSION 248/;s/else return axis_randombytes(msg + mac2_off, 16);/else if (msg[0] == AXIS_MSG_HELLO) memset(msg + mac2_off, 0, 16); else return axis_randombytes(msg + mac2_off, 16);/' "$f" >"$f.new"
                 mv "$f.new" "$f"
                 if [ "$mode" = variable ]; then
                     sed 's/AXIS E048/AXIS E049/g;s/VERSION 248/VERSION 249/' "$f" >"$f.new"
                     mv "$f.new" "$f"
                 fi
             done)
        fi
        (cd "$dest/core"; make -s -f "$tmp/lab.mk" layout-udp; build/layout-udp)
        continue
    fi
    (cd "$dest/core"
     make -s -f "$tmp/lab.mk" continuity
     build/continuity
     if [ "$mode" = private ] || [ "$mode" = scoped ]; then
         make -s -f "$tmp/lab.mk" build/test_device build/test_hs build/test_core audit
         for x in device hs core; do
             build/test_$x > "$tmp/log"
             tail -1 "$tmp/log"
         done
         build/audit >"$tmp/log"
         sed -E '1d;s/ rejected_us=[^ ]+//' "$tmp/log"
     fi)
done
