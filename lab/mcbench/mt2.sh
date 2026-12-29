# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
cd /root/axis-mc/core && make -s linux-x86 >/dev/null 2>&1 && make -s linux-x86 OUT=build64 CFLAGS="-O2 -DAXIS_REPLAY_BITS=65536" >/dev/null 2>&1 || { echo build failed; exit 1; }
ip netns del axa 2>/dev/null; ip netns del axb 2>/dev/null
ip netns add axa; ip netns add axb
ip link add va numtxqueues 16 numrxqueues 16 type veth peer vb numtxqueues 16 numrxqueues 16
ip link set va netns axa; ip link set vb netns axb
ip -n axa addr add 10.88.0.1/24 dev va; ip -n axb addr add 10.88.0.2/24 dev vb
for n in axa axb; do ip -n $n link set lo up; done; ip -n axa link set va up; ip -n axb link set vb up
ip netns exec axa ethtool -K va gro on >/dev/null; ip netns exec axb ethtool -K vb gro on >/dev/null
head -c 64 /dev/urandom | od -An -tx1 | tr -d ' \n' > /root/axis-mc/k; echo >> /root/axis-mc/k; chmod 600 /root/axis-mc/k
perf3() { # $1 dst, $2 flows -> "Gb/s retr"
  ip netns exec axa iperf3 -c $1 -t 5 -P $2 -J 2>/dev/null | python3 -c "import json,sys; d=json.load(sys.stdin)['end']; print('%.1f Gb/s retr %d' % (d['sum_received']['bits_per_second']/1e9, d['sum_sent'].get('retransmits',0)))"; }
echo "== baseline veth, no tunnel"
ip netns exec axb iperf3 -s -D -B 10.88.0.2 >/dev/null 2>&1; sleep 0.3
for f in 1 8; do echo "  flows=$f $(perf3 10.88.0.2 $f)"; done; pkill -f "iperf3 -s"; sleep 0.3
one() { # $1 binary dir, $2 knobs, $3 label
  B=/root/axis-mc/core/$1/x86/axis-mt
  ip netns exec axb $B -k /root/axis-mc/k -r r -l 51999 -a 10.79.0.2 -P 10.79.0.1 $2 2>/root/axis-mc/b.log &
  sleep 0.5
  ip netns exec axa $B -k /root/axis-mc/k -r i -p 10.88.0.2:51999 -a 10.79.0.1 -P 10.79.0.2 $2 2>/root/axis-mc/a.log &
  sleep 0.5; ip netns exec axa ping -c 2 -i 0.2 -W 1 10.79.0.2 >/dev/null || echo "  ping FAILED"
  ip netns exec axb iperf3 -s -D -B 10.79.0.2 >/dev/null 2>&1; sleep 0.3
  echo "== $3 [$1] ($2)"
  for f in 1 8; do
    (sleep 2; python3 /root/axis-mc/lab/mcbench/thr.py > /root/axis-mc/thr.txt) & sp=$!
    echo "  flows=$f $(perf3 10.79.0.2 $f)"; wait $sp; sleep 0.2; cat /root/axis-mc/thr.txt
  done
  pkill -f "iperf3 -s"; pkill -f axis-mt; sleep 0.5
  grep -h "rejected" /root/axis-mc/b.log | sed 's/.*| rx/  B rx/' | cut -c1-120
}
one build   "-n 1 -q 1 -c 0 -w 0" "lane L=1"
one build   "-n 4 -q 4 -c 0 -w 0" "lane L=4"
one build64 "-n 4 -q 4 -c 0 -w 0" "lane L=4, window 65536"
one build64 "-n 4 -q 8 -c 8 -w 8" "combo P4Q8C8W8, window 65536"
ip netns del axa; ip netns del axb; rm -f /root/axis-mc/k
