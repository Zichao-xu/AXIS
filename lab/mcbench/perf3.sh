# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
cd /root/axis-mc/core && make -s linux-x86 >/dev/null 2>&1 && make -s linux-x86 OUT=build64 CFLAGS="-O2 -DAXIS_REPLAY_BITS=65536" >/dev/null 2>&1 && make -s linux-x86 OUT=buildrj2 CFLAGS="-O2 -DAXIS_REPLAY_BITS=65536 -DRJ=2" >/dev/null 2>&1 || { echo build failed; exit 1; }
ip netns del axa 2>/dev/null; ip netns del axb 2>/dev/null
ip netns add axa; ip netns add axb
ip link add va numtxqueues 16 numrxqueues 16 type veth peer vb numtxqueues 16 numrxqueues 16
ip link set va netns axa; ip link set vb netns axb
ip -n axa addr add 10.88.0.1/24 dev va; ip -n axb addr add 10.88.0.2/24 dev vb
for n in axa axb; do ip -n $n link set lo up; done; ip -n axa link set va up; ip -n axb link set vb up
ip netns exec axa ethtool -K va gro on >/dev/null; ip netns exec axb ethtool -K vb gro on >/dev/null
head -c 64 /dev/urandom | od -An -tx1 | tr -d ' \n' > /root/axis-mc/k; echo >> /root/axis-mc/k; chmod 600 /root/axis-mc/k
perf3() { # $1 dst, $2 flows -> "Gb/s retr"
  $T ip netns exec axa iperf3 -c $1 -t 5 -P $2 -J 2>/dev/null | python3 -c "import json,sys; d=json.load(sys.stdin)['end']; print('%.1f Gb/s retr %d' % (d['sum_received']['bits_per_second']/1e9, d['sum_sent'].get('retransmits',0)))"; }
one() { # $1 knobs $2 flows $3 label $4 build $5 cpus
  T="taskset -c $5"
  B=/root/axis-mc/core/$4/x86/axis-mt; PERF=$(ls -d /usr/lib/linux-tools/*/perf | tail -1)
  $T ip netns exec axb $B -k /root/axis-mc/k -r r -l 51999 -a 10.79.0.2 -P 10.79.0.1 $1 2>/root/axis-mc/b.log &
  sleep 0.5
  $T ip netns exec axa $B -k /root/axis-mc/k -r i -p 10.88.0.2:51999 -a 10.79.0.1 -P 10.79.0.2 $1 2>/root/axis-mc/a.log &
  sleep 0.5; ip netns exec axa ping -c 2 -i 0.2 -W 1 10.79.0.2 >/dev/null || echo "  ping FAILED"
  $T ip netns exec axb iperf3 -s -D -B 10.79.0.2 >/dev/null 2>&1; sleep 0.3
  echo "== $3 ($1) flows=$2"
  (sleep 2; $PERF record -a -g -e cpu-clock -F 999 -o /root/axis-mc/perf.data -- sleep 2 >/dev/null 2>&1) & sp=$!
  echo "  $(T="$T" perf3 10.79.0.2 $2)"; wait $sp
  echo "  -- copy_user by thread:"; $PERF report -i /root/axis-mc/perf.data --no-children --sort comm,sym --stdio -g none 2>/dev/null | grep copy_user_enh | head -8
  echo "  -- copy_user callers (top):"; $PERF report -i /root/axis-mc/perf.data --no-children --sort sym --stdio -g caller,0.5,callee,function --symbol-filter=copy_user_enhanced_fast_string 2>/dev/null | grep -E "[0-9.]+%.*(sys_|tun_|udp|tcp|skb_|sock_)" | head -14
  pkill -f "iperf3 -s"; pkill -f axis-mt; sleep 0.5
}
one "-n 4 -q 4 -c 0 -w 0" 8 "L=4" buildrj2 0-31
one "-n 1 -q 1 -c 0 -w 0" 1 "L=1" buildrj2 0-31
ip netns del axa; ip netns del axb; rm -f /root/axis-mc/k
