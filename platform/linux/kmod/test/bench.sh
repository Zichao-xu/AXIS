#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# bench.sh NS_A NS_B: latency, TCP and UDP through the tunnel from NS_A to NS_B (10.77.0.2).
# Fixed CPUs so runs repeat: client on CPU 0, server on CPU 1, receive processing of both veths
# spread by flow hash over CPUs 2-3 (RPSA / RPSB masks), as RSS would. TCP P4 is not pinned.
# Each load runs R times (default 3); the median is printed, with whole-VM CPU busy %.
A="ip netns exec $1" B="ip netns exec $2" T=${T:-8} R=${R:-3}
$A sh -c 'echo ${RPSA:-c} > /sys/class/net/va/queues/rx-0/rps_cpus'; $B sh -c 'echo ${RPSB:-c} > /sys/class/net/vb/queues/rx-0/rps_cpus'
busy() { awk '/^cpu /{print $2+$3+$4+$7+$8, $2+$3+$4+$5+$6+$7+$8}' /proc/stat; }
med() { sort -n | awk '{a[NR]=$0} END{print a[int((NR+1)/2)]}'; }
run() { # label value-command: prints "label median-value (all) cpu median%"
    local l=$1 c=$2 vals="" cpus=""
    for i in $(seq $R); do
        $B taskset -c 1 iperf3 -s -D -1 >/dev/null 2>&1; sleep 0.3
        read b0 t0 < <(busy); v=$(bash -c "$c"); read b1 t1 < <(busy)
        vals="$vals $v"; cpus="$cpus $(( 100 * (b1 - b0) / (t1 - t0) ))"
    done
    printf "%-9s %8s  (%s )  cpu %s%%\n" "$l" "$(echo $vals | tr ' ' '\n' | med)" "$vals" "$(echo $cpus | tr ' ' '\n' | med)"
}
echo "ping      $($A taskset -c 0 ping -q -c 2000 -i 0.002 10.77.0.2 | tail -1 | cut -d= -f2)"
TCP="| grep receiver | tail -1 | awk '{print \$(NF-2)}'"
run "tcp1 Mb/s" "$A taskset -c 0 iperf3 -c 10.77.0.2 -t $T -f m $TCP"
run "tcp4 Mb/s" "$A iperf3 -c 10.77.0.2 -t $T -P 4 -f m $TCP"
for L in 64 1400; do
    run "udp$L kpps" "$A taskset -c 0 iperf3 -u -c 10.77.0.2 -t $T -l $L -b 0 -J | python3 -c 'import json,sys; e=json.load(sys.stdin)[\"end\"][\"sum\"]; print(\"%.0f\" % (e[\"packets\"]*(1-e[\"lost_percent\"]/100)/e[\"seconds\"]/1e3))'"
done
