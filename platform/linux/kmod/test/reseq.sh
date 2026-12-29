#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# The kernel resequencer across a rekey. Each new key restarts every lane at sequence 0; the
# resequencer must keep ordering after that, not pass every packet as late. The path reorders
# within the 1 ms gap wait (netem jitter); one TCP flow runs across the 120 s rekey. Fails if
# the receiving TCP sees much more reordering after the rekey than before it, or an engine ends.
# Disposable Linux VM, as root, iperf3 installed: reseq.sh AXIS AXIS.KO [SECONDS] [JITTER_US]
set -euo pipefail
X=$(realpath "$1") KO=$(realpath "$2") T=${3:-200} J=${4:-200}
[[ ! -d /sys/module/axis && -z $(ip netns list) ]]
umask 077
d=$(mktemp -d)
pids=()
cleanup() {
    set +e
    for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; done
    for i in 1 2; do ip netns del rs$i; done
    [[ -d /sys/module/axis ]] && rmmod axis
    rm -rf "$d"
}
trap cleanup EXIT
mkdir -p /run/axis
for i in 1 2; do
    ip netns add rs$i
    ip -n rs$i link set lo up
    "$X" init "$d/rs$i.conf" >/dev/null
done
ip link add v1 netns rs1 type veth peer v2 netns rs2
"$X" pair "$d/rs1.conf" "$d/rs2.conf.pub" "$d/link"
for i in 1 2; do
    j=$((3-i))
    ip -n rs$i addr add 192.0.2.$i/24 dev v$i
    ip -n rs$i link set v$i up
    mapfile -t k < <("$X" pq-import "$d/rs$i.conf" "$d/rs$j.conf.pub" "$d/link")
    printf 'Address = 10.77.0.%s/32\nListenPort = 51000\n[Peer]\nPublicKey = %s\nPQPeer = %s%s\nEndpoint = 192.0.2.%s:51000\nAllowedIPs = 10.77.0.%s/32\n' \
        $i "${k[0]}" "${k[1]}" "${k[2]}" $j $j >>"$d/rs$i.conf"
done
ip netns exec rs1 tc qdisc add dev v1 root netem delay 10ms "${J}us" limit 100000 # reorders the data
ip netns exec rs2 tc qdisc add dev v2 root netem delay 10ms limit 100000
modprobe udp_tunnel
modprobe ip6_udp_tunnel
insmod "$KO"
for i in 1 2; do
    ip netns exec rs$i sh -c 'mount -t tmpfs tmpfs /run/axis && exec "$@"' sh "$X" -M kernel -f "$d/rs$i.conf" >"$d/e$i.log" 2>&1 &
    pids+=($!)
done
sleep 1
for i in 1 2; do ip netns exec rs$i ping -c 1 -w 10 10.77.0.$((3-i)) >/dev/null || { cat "$d"/e*.log; exit 1; }; done
grep -q 'on the kernel data path' "$d/e1.log" && grep -q 'on the kernel data path' "$d/e2.log"
ip netns exec rs2 iperf3 -s -1 -B 10.77.0.2 >/dev/null &
pids+=($!)
sleep 1
ip netns exec rs1 iperf3 -c 10.77.0.2 -t "$T" -b 200M >/dev/null &
pids+=($!)
# Out-of-order segments the receiving TCP queued, per 10 s: what the tunnel failed to put in order.
for ((t = 10; t <= T; t += 10)); do
    sleep 10
    o=$(ip netns exec rs2 nstat -az TcpExtTCPOFOQueue | awk '/OFOQueue/ { print $2 }')
    printf '%4d s  out of order %s\n' "$t" "$((o - ${p:-o}))"
    p=$o
done | tee "$d/ofo"
for i in 1 2; do kill -0 "${pids[i-1]}" || { echo "engine $i ended"; cat "$d/e$i.log"; exit 1; }; done
awk '$1 <= 110 { b += $NF; nb++ } $1 >= 140 { a += $NF; na++ }
    END { printf "out of order per 10 s: %.0f before the rekey, %.0f after\n", b / nb, a / na; exit !(a / na <= 2 * b / nb + 10) }' "$d/ofo"
