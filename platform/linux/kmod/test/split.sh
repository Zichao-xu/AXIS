#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# split.sh NS_A NS_B DEV: one pinned load (TCP 1 flow by default, or LOAD="udp64" / "tcp4"),
# recording CPU, the tunnel device's packets and bytes on both ends, and a perf profile.
# Prints raw numbers for the crypto / architecture split (D009; costs from cbench).
A="ip netns exec $1" B="ip netns exec $2" D=$3 T=${T:-8} LOAD=${LOAD:-tcp1}
$A sh -c 'echo c > /sys/class/net/va/queues/rx-0/rps_cpus'; $B sh -c 'echo c > /sys/class/net/vb/queues/rx-0/rps_cpus'
st() { $1 cat /sys/class/net/$D/statistics/tx_packets /sys/class/net/$D/statistics/tx_bytes | tr '\n' ' '; }
busy() { awk '/^cpu /{print $2+$3+$4+$7+$8, $2+$3+$4+$5+$6+$7+$8}' /proc/stat; }
$B taskset -c 1 iperf3 -s -D -1 >/dev/null 2>&1; sleep 0.3
case $LOAD in
tcp1) C="$A taskset -c 0 iperf3 -c 10.77.0.2 -t $T -f m" ;;
tcp4) C="$A iperf3 -c 10.77.0.2 -t $T -P 4 -f m" ;;
udp64) C="$A taskset -c 0 iperf3 -u -c 10.77.0.2 -t $T -l 64 -b 0 -f m" ;;
esac
read pa ba < <(st "$A"); read pb bb < <(st "$B"); read b0 t0 < <(busy)
$C >/tmp/split.out 2>&1 &
sleep 2; perf record -a -o /tmp/split.data -- sleep 4 >/dev/null 2>&1; wait
read b1 t1 < <(busy); read pa2 ba2 < <(st "$A"); read pb2 bb2 < <(st "$B")
echo "load=$LOAD rate_Mbps=$(grep receiver /tmp/split.out | tail -1 | awk '{print $(NF-2)}') secs=$T"
echo "cpu_cores=$(awk "BEGIN{print 4*($b1-$b0)/($t1-$t0)}")"
echo "a_tx_pkts=$((pa2-pa)) a_tx_bytes=$((ba2-ba)) b_tx_pkts=$((pb2-pb)) b_tx_bytes=$((bb2-bb))"
perf report -i /tmp/split.data --no-children --sort sym --stdio -g none 2>/dev/null | grep -E '^ +[0-9]' > /tmp/split.syms
idle=$(grep -E 'cpuidle|default_idle|cpu_do_idle' /tmp/split.syms | awk '{s+=$1} END{print s+0}')
cry=$(grep -E 'aes_gcm|eor3|gcm_ghash|gcm_init|aes_v8|axis_aead|\] core$|chacha|poly1305|hchacha' /tmp/split.syms | awk '{s+=$1} END{print s+0}')
echo "perf_busy_pct=$(awk "BEGIN{print 100-$idle}") perf_crypto_pct=$cry crypto_share_of_busy=$(awk "BEGIN{printf \"%.1f\", 100*$cry/(100-$idle)}")%"
grep -E 'aes_gcm|eor3|gcm_ghash|aes_v8|axis_aead|\] core$|chacha|poly1305' /tmp/split.syms | head -6
