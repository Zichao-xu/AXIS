#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Disposable source and build tree. Never patch the checkout.
set -eu
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/core/tests" "$tmp/lab/privacy"
mkdir -p "$tmp/platform/kernel"
cp platform/kernel/kcore.c "$tmp/platform/kernel/"
cp -R core/include core/src "$tmp/core/"
cp core/tests/test_device.c "$tmp/core/tests/"
mkdir -p "$tmp/core/tools"
cp core/tools/axis.c "$tmp/core/tools/"
cp lab/privacy/guest-net.sh lab/privacy/guest-build.sh "$tmp/lab/privacy/"
cp lab/privacy/*.[ch] "$tmp/lab/privacy/"
patch -s -d "$tmp" -p1 < lab/privacy/biscuit.patch
if [ "${1:-}" = predict ]; then
    # E038 uses E037's isolated peers and CONF path with another protocol label.
    sed 's/AXIS E037 ML/AXIS E038 ML/' "$tmp/core/src/handshake.c" > "$tmp/hs"
    mv "$tmp/hs" "$tmp/core/src/handshake.c"
    sed 's/AXIS_PROTOCOL_VERSION 237/AXIS_PROTOCOL_VERSION 238/' "$tmp/core/include/axis/dataplane.h" > "$tmp/dp"
    mv "$tmp/dp" "$tmp/core/include/axis/dataplane.h"
    sed 's/AXIS_PROTOCOL_VERSION==237/AXIS_PROTOCOL_VERSION==238/
         /static entry tx37,rx37,back37;/a\
#include "predict.h"
         s/envelope(\&h,\&tx37,\&sender,FILTER);/emit38(\&h,\&sender,i);/
         s/int slot=select_peer(\&h,n,FILTER);/int slot=route38(\&h,n);/
         /h.len-=8;/i\
    if (pressure38) challenge38(\&h,\&server,i,n);
         s/^int main(void)/int previous37(void)/' "$tmp/lab/privacy/biscuit.c" > "$tmp/test"
    cat "$tmp/test" "$tmp/lab/privacy/predict.c" > "$tmp/lab/privacy/biscuit.c"
fi
make -s -C core -f ../lab/privacy/experiment.mk OUT="$tmp/out" E037="$tmp" biscuit-lab
