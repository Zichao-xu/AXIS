#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E035. Only run in a disposable guest copy with a built core and module.
set -eu
test -f platform/linux/kmod/build/axis.ko
test -f core/build/axis
test -z "$(find . -maxdepth 1 -name .git)"
mkdir -p gate
cp core/tools/*.[ch] gate/
sed -i '
/^static void km_send/i void lab35_tx(axis_device *,axis_dpeer *,uint8_t *,uint32_t *);\nvoid lab35_rx(axis_device *,uint64_t,const uint8_t *,uint32_t,const axis_endpoint *,axis_out *,int *);\nvoid lab35_wipe(void);
 /memcpy(s.data, o->msg, o->len)/a\    lab35_tx(k->dev,o->peer,s.data,\&s.len);
s/axis_kif_send, data) + o->len/axis_kif_send, data) + s.len/
s/axis_device_control(k->dev, now, 0, e->data/lab35_rx(k->dev, now, e->data/
' gate/kmode_core.h
sed -i '/^    km_start(\&k, now);/a\    atexit(lab35_wipe);' gate/kmode.h
cd core
cc -O2 -march=armv8-a+crypto -pthread -Iinclude -Isrc -Iarch/aarch64 -I../platform/kernel -I../platform/linux/kmod -I../third_party/mldsa-native/mldsa -o ../gate/axis ../gate/axis.c ../lab/privacy/kernel-gate.c $(find build/obj -name '*.o' ! -name device.o ! -name pq-vectors.o)
