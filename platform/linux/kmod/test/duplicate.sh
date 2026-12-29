#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# Spec 7.6 on the kernel data path: node 1 lists 10.77.9.9 for both peers, node 3 last, so node 3
# owns it. Node 1 must stay on the kernel path, send 10.77.9.9 to node 3 only, and accept that
# source from node 3 only. Disposable Linux VM, as root: duplicate.sh AXIS AXIS.KO [MODE]
# MODE is node 1's data path (default auto); MODE=kernel shows what an older build does.
set -euo pipefail
X=$(realpath "$1") KO=$(realpath "$2") MODE=${3:-auto}
[[ ! -d /sys/module/axis && -z $(ip netns list) ]]
umask 077
d=$(mktemp -d)
pids=()
cleanup() {
    set +e
    for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; done
    for i in 1 2 3; do ip netns del dp$i; done
    [[ -d /sys/module/axis ]] && rmmod axis
    rm -rf "$d"
}
trap cleanup EXIT
mkdir -p /run/axis
for i in 1 2 3; do
    ip netns add dp$i
    ip -n dp$i link set lo up
    mkdir "$d/$i"
    "$X" init "$d/$i/axis0.conf" >/dev/null
done
net=(x 192.0.2 198.51.100)
peer() { # profile, peer node, its endpoint, its prefixes
    mapfile -t k < <("$X" pq-import "$d/$1/axis0.conf" "$d/$2/axis0.conf.pub" "$d/link$(( $1 * $2 ))")
    printf '[Peer]\nPublicKey = %s\nPQPeer = %s%s\nEndpoint = %s:51000\nAllowedIPs = %s\n' "${k[0]}" "${k[1]}" "${k[2]}" "$3" "$4" >>"$d/$1/axis0.conf"
}
printf 'Address = 10.77.0.1/32\nListenPort = 51000\n' >>"$d/1/axis0.conf"
for j in 2 3; do
    ip link add a$j netns dp1 type veth peer b$j netns dp$j
    ip -n dp1 addr add ${net[j-1]}.1/24 dev a$j && ip -n dp1 link set a$j up
    ip -n dp$j addr add ${net[j-1]}.$j/24 dev b$j && ip -n dp$j link set b$j up
    "$X" pair "$d/1/axis0.conf" "$d/$j/axis0.conf.pub" "$d/link$j"
    printf 'Address = 10.77.0.%s/32, 10.77.9.9/32\nListenPort = 51000\n' $j >>"$d/$j/axis0.conf"
    peer $j 1 ${net[j-1]}.1 10.77.0.1/32
done
peer 1 2 192.0.2.2 "10.77.0.2/32, 10.77.9.9/32"
peer 1 3 198.51.100.3 "10.77.9.9/32, 10.77.0.3/32"
modprobe udp_tunnel
modprobe ip6_udp_tunnel
insmod "$KO"
for i in 1 2 3; do
    m=kernel; [[ $i = 1 ]] && m=$MODE
    ip netns exec dp$i sh -c 'mount -t tmpfs tmpfs /run/axis && exec "$@"' sh "$X" -M "$m" -f "$d/$i/axis0.conf" >"$d/e$i.log" 2>&1 &
    pids+=($!)
done
sleep 1
for j in 2 3; do ip netns exec dp1 ping -c 1 -w 10 10.77.0.$j >/dev/null || { cat "$d"/e*.log; exit 1; }; done
head -n 3 "$d/e1.log"
rx() { ip netns exec dp$1 cat /sys/class/net/axis0/statistics/rx_packets; }
fail=0
check() { if [[ $2 = "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: got $2, want $3"; fail=1; fi; }
check "node 1 on the kernel path" "$(grep -c 'on the kernel data path' "$d/e1.log")" 1
b=$(rx 2) c=$(rx 3)
ip netns exec dp1 ping -c 5 -i 0.2 -W 1 10.77.9.9 >/dev/null || true
check "10.77.9.9 sent to node 3" $(( $(rx 3) - c >= 5 )) 1
check "nothing sent to node 2" $(( $(rx 2) - b )) 0
ok() { ip netns exec dp$1 ping -c 3 -i 0.2 -W 1 -I 10.77.9.9 10.77.0.1 >/dev/null && echo 1 || echo 0; }
check "source 10.77.9.9 accepted from node 3" "$(ok 3)" 1
check "source 10.77.9.9 dropped from node 2" "$(ok 2)" 0
exit $fail
