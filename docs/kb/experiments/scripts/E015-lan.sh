#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E015 across machines: per-stage cost on a router and a Mac, each against a Linux peer (N) on the LAN.
# Run from the Mac. Environment (placeholders, no real hosts in the repository):
#   NSSH="user@n-host"  NIP=n-lan-address   ND=/tmp/axis-lab   (N: Linux x86, passwordless sudo)
#   OSSH="-p PORT root@router"              OD=/tmp/axis-lab   (router: aarch64 Linux, root)
#   BIN=dir with {plain,prof}-x86/x86/axis-tun, {plain,prof}-op/op/axis-tun, {plain,prof}-mac/axis-tun
#   WHO="op mac" (which machines to measure)
# Each point: both ends start (-j 1 -c 0), iperf3 server on N, client on the measured machine X,
# 4 UDP streams, 5 s; forward = X sends (X tx, N rx), reverse (-R) = N sends (N tx, X rx).
set -u
: "${NSSH:?}" "${NIP:?}" "${OSSH:?}" "${BIN:?}"; ND=${ND:-/tmp/axis-lab}; OD=${OD:-/tmp/axis-lab}; WHO=${WHO:-op mac}
MD=$BIN/mac-run; mkdir -p $MD
ns() { ssh $NSSH "$@"; }
os() { ssh $OSSH "$@"; }
xs() { if [ $X = op ]; then os "$@"; else sudo bash -c "$*"; fi; }

ns "sudo pkill -x prof; sudo pkill -x plain; rm -rf $ND; mkdir -p $ND"
for v in plain prof; do ns "cat > $ND/$v; chmod +x $ND/$v" < $BIN/$v-x86/x86/axis-tun; done
os "killall prof plain 2>/dev/null; rm -rf $OD; mkdir -p $OD"
for v in plain prof; do os "cat > $OD/$v; chmod +x $OD/$v" < $BIN/$v-op/op/axis-tun; done
cp $BIN/plain-mac/axis-tun $MD/plain; cp $BIN/prof-mac/axis-tun $MD/prof; rm -f $MD/x.key
PN=$(ns "$ND/plain genkey $ND/n.key"); PO=$(os "$OD/plain genkey $OD/x.key"); PM=$($MD/plain genkey $MD/x.key)
echo "== env"; ns "uname -r; grep -m1 'model name' /proc/cpuinfo"; os "uname -r; cat /proc/loadavg"; sw_vers -productVersion; sysctl -n machdep.cpu.brand_string

keep() { awk -v t=$1 '/^prof/ && /pkts,/ {k = ($3 + 0 >= 20000)} /^prof/ && k {print "    " t " " $0}'; }
one() { # $1 build, $2 size, $3 offered total pps (0 = unlimited), $4 "" or -R
  if [ $X = op ]; then XD=$OD; PX=$PO; NH=; else XD=$MD; PX=$PM; NH=nohup; fi # busybox has no nohup; no tty, so none needed
  ns "sudo nohup $ND/$1 -k $ND/n.key -K $PX=10.97.0.2/32 -l 51990 -a 10.97.0.1 -P 10.97.0.2 -j 1 -c 0 >$ND/n.log 2>&1 </dev/null &"
  sleep 0.3
  xs "$NH $XD/$1 -k $XD/x.key -K $PN@$NIP:51990=10.97.0.1/32 -l 51991 -a 10.97.0.2 -P 10.97.0.1 -j 1 -c 0 >$XD/x.log 2>&1 </dev/null &"
  sleep 1; xs "ping -c 2 10.97.0.1 >/dev/null" || echo "  ping FAILED"
  ns "iperf3 -s -1 -D -B 10.97.0.1 >/dev/null 2>&1"; sleep 0.3
  local IP=iperf3; [ $X = mac ] && IP=/opt/homebrew/bin/iperf3
  xs "$IP -c 10.97.0.1 -B 10.97.0.2 -u -b $(($3 / 4 * ($2 - 28) * 8)) -l $(($2 - 28)) -P 4 -t 5 -J $4" > $MD/i.json 2>/dev/null
  ns "sudo pkill -x $1"; if [ $X = op ]; then os "killall $1"; else sudo pkill -x $1; fi; sleep 0.8
  python3 - $MD/i.json "$X $1 $2 $3 ${4:-fwd}" <<'PY'
import json, sys
try:
    s = json.load(open(sys.argv[1]))['end']['sum']
    print(f"  {sys.argv[2]}: sent {s['packets']/s['seconds']/1e6:.3f} Mpps, delivered {(s['packets']-s['lost_packets'])/s['seconds']/1e6:.3f} Mpps (lost {s['lost_percent']:.1f} %)")
except Exception as e: print(f"  {sys.argv[2]}: iperf3 failed ({e})")
PY
  xs "cat $XD/x.log" | keep $X; ns "cat $ND/n.log" | keep N
  { xs "cat $XD/x.log"; ns "cat $ND/n.log"; } | grep -h "rejected [1-9]" | sed 's/^/    !! /'
}
if [ -n "${SMOKE:-}" ]; then X=$SMOKE; one prof 64 50000 ""; one prof 64 50000 -R; exit; fi
for X in $WHO; do for size in 64 256 1420; do for dir in "" -R; do
  echo "== $X $size B ${dir:-fwd}"
  for r in 50000 100000 200000 0; do for b in plain prof; do one $b $size $r "$dir"; done; done
done; done; done
ns "rm -rf $ND"; os "rm -rf $OD"
