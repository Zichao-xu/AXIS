#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E015: per-stage cost of the axis-tun data path (H-DP-09). Linux, as root, from a checkout in $PWD
# (lab/mcbench/wslrun.sh unpacks one to /root/axis-mc). Two namespaces over veth, one lane, no
# crypto workers; inner UDP from iperf3 at 64 / 256 / 1420 B, offered at a sweep of rates (an
# overloaded receiver inflates per-packet kernel cost by lock contention, so the operating point is
# the highest rate with < 1 % loss). Each point runs a plain build and an AXIS_PROF build.
set -u
cd core && make -s linux-x86 >/dev/null && make -s linux-x86 OUT=buildprof CFLAGS="-O2 -DAXIS_PROF" >/dev/null || { echo build failed; exit 1; }
cd ..
W=$PWD/e015; rm -rf $W; mkdir -p $W
echo "== env"; uname -r; nproc; grep -m1 'model name' /proc/cpuinfo; cat /sys/devices/system/clocksource/clocksource0/current_clocksource
ip netns del axa 2>/dev/null; ip netns del axb 2>/dev/null
ip netns add axa; ip netns add axb
ip link add va type veth peer vb; ip link set va netns axa; ip link set vb netns axb
ip -n axa addr add 10.88.0.1/24 dev va; ip -n axb addr add 10.88.0.2/24 dev vb
for n in axa axb; do ip -n $n link set lo up; done; ip -n axa link set va up; ip -n axb link set vb up
PA=$(core/build/x86/axis-tun genkey $W/a.key); PB=$(core/build/x86/axis-tun genkey $W/b.key)

busy() { awk '/^cpu /{print $2+$3+$4+$7+$8+$9, $2+$3+$4+$5+$6+$7+$8+$9}' /proc/stat; } # busy, total jiffies

one() { # $1 build dir, $2 inner packet size, $3 offered pps in total (0: unlimited) -> one line; logs in $W
  B=core/$1/x86/axis-tun
  ip netns exec axb $B -k $W/b.key -K $PA=10.79.0.1/32 -l 51830 -a 10.79.0.2 -P 10.79.0.1 -j 1 -c 0 2>$W/b.log &
  sleep 0.3
  ip netns exec axa $B -k $W/a.key -K $PB@10.88.0.2:51830=10.79.0.2/32 -a 10.79.0.1 -P 10.79.0.2 -j 1 -c 0 2>$W/a.log &
  sleep 0.5; ip netns exec axa ping -c 2 -i 0.2 -W 1 10.79.0.2 >/dev/null || echo "  ping FAILED"
  ip netns exec axb iperf3 -s -D -1 -B 10.79.0.2 >/dev/null 2>&1; sleep 0.3
  (sleep 1.5; busy > $W/s0; sleep 3; busy > $W/s1) & sp=$!
  ip netns exec axa iperf3 -c 10.79.0.2 -u -b $(($3 / 4 * ($2 - 28) * 8)) -l $(($2 - 28)) -P 4 -t 5 -J > $W/i.json 2>/dev/null; wait $sp; sleep 0.2
  pkill -TERM -f "axis-tun -k $W" ; sleep 0.5
  python3 - $W $2 $1 "$(nproc)" $3 <<'PY'
import json, sys
W, size, build, ncpu, off = sys.argv[1], int(sys.argv[2]), sys.argv[3], int(sys.argv[4]), int(sys.argv[5])
e = json.load(open(W + '/i.json'))['end']
s = e['sum']; dur = s['seconds']
rx = s['packets'] - s['lost_packets']
b0, t0 = map(int, open(W + '/s0').read().split()); b1, t1 = map(int, open(W + '/s1').read().split())
cores = (b1 - b0) / (t1 - t0) * ncpu
pps = rx / dur
print(f"  {build:9s} {size:5d} B @ {off/1e3 if off else 0:4.0f} kpps: sent {s['packets']/dur/1e6:.3f} Mpps, delivered {pps/1e6:.3f} Mpps (lost {s['lost_percent']:.1f} %), "
      f"machine {cores:.2f} cores busy = {cores*1e9/pps:.0f} ns/delivered pkt")
PY
  { grep -h "^prof tx0" $W/a.log; grep -h "^prof rx0\|rejected [1-9]" $W/b.log; } | sed 's/^/    /'
  grep -h "^axis-tun: tx" $W/a.log | sed 's/(.*//; s/^axis-tun:/    A/'
}
for size in 64 256 1420; do
  echo "== $size B"
  for r in 100000 200000 400000 800000 0; do for b in build buildprof; do one $b $size $r; done; done
done
ip netns del axa; ip netns del axb
