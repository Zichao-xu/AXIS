#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# usage: sweep.sh <dpbench binary> <max threads list>
B=${1:-./dpbench}; TH=${2:-"1 2 4 8"}; D=${D:-1}
echo "mode,alg,size,batch,threads,secs,Mpps,Gbps,ns_per_pkt_thread,fails"
for m in seal open; do for a in aes256gcm chacha20poly1305 aegis256 aegis256x2 aegis256x4; do for s in 64 256 512 1420; do
  $B -m $m -a $a -s $s -b 32 -t 1 -d $D; done; done; done
for s in 64 1420; do for b in 1 4 16 64 256; do $B -m seal -a aes256gcm -s $s -b $b -t 1 -d $D; done; done
for a in aes256gcm chacha20poly1305 aegis256; do for s in 64 1420; do for t in $TH; do
  $B -m seal -a $a -s $s -b 32 -t $t -d $D; done; done; done
for t in $TH; do for b in 1 32; do $B -m replay -s 64 -b $b -t $t -d $D; done; done
