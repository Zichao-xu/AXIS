#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# D016 mid-session: when the kernel path stops during a session, the engine says why. Node 1's kernel
# interface is deleted under a live session. auto must print the cause, restart in userspace as
# no-driver and carry traffic again; kernel must print the cause and exit non-zero.
# Disposable Linux VM, as root: midfail.sh AXIS AXIS.KO [MODE]   (MODE = node 1's data path, default auto)
set -euo pipefail
X=$(realpath "$1") KO=$(realpath "$2") MODE=${3:-auto}
[[ ! -d /sys/module/axis && -z $(ip netns list) ]]
umask 077
d=$(mktemp -d)
pids=()
cleanup() {
    set +e
    for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; done
    for i in 1 2; do ip netns del mf$i; done
    [[ -d /sys/module/axis ]] && rmmod axis
    rm -rf "$d"
}
trap cleanup EXIT
mkdir -p /run/axis
for i in 1 2; do
    ip netns add mf$i
    ip -n mf$i link set lo up
    "$X" init "$d/axis$i.conf" >/dev/null
done
ip link add va netns mf1 type veth peer vb netns mf2
ip -n mf1 addr add 192.0.2.1/24 dev va && ip -n mf1 link set va up
ip -n mf2 addr add 192.0.2.2/24 dev vb && ip -n mf2 link set vb up
"$X" pair "$d/axis1.conf" "$d/axis2.conf.pub" "$d/link"
peer() { # node, other node
    mapfile -t k < <("$X" pq-import "$d/axis$1.conf" "$d/axis$2.conf.pub" "$d/link")
    printf 'Address = 10.77.0.%s/32\nListenPort = 51000\n[Peer]\nPublicKey = %s\nPQPeer = %s%s\nEndpoint = 192.0.2.%s:51000\nAllowedIPs = 10.77.0.%s/32\n' \
        "$1" "${k[0]}" "${k[1]}" "${k[2]}" "$2" "$2" >>"$d/axis$1.conf"
}
peer 2 1
peer 1 2
modprobe udp_tunnel
modprobe ip6_udp_tunnel
insmod "$KO"
for i in 1 2; do
    m=kernel; [[ $i = 1 ]] && m=$MODE
    ip netns exec mf$i sh -c 'mount -t tmpfs tmpfs /run/axis && exec "$@"' sh "$X" -M "$m" -f "$d/axis$i.conf" >"$d/e$i.log" 2>&1 &
    pids+=($!)
done
sleep 1
ip netns exec mf1 ping -c 1 -w 10 10.77.0.2 >/dev/null || { cat "$d"/e*.log; exit 1; }
fail=0
check() { if [[ $2 = "$3" ]]; then echo "ok   $1"; else echo "FAIL $1: got $2, want $3"; fail=1; fi; }
check "node 1 on the kernel path" "$(grep -c 'on the kernel data path' "$d/e1.log")" 1
ip -n mf1 -o link | awk -F': ' '/axis/ {print $2}' | xargs -r -n1 ip -n mf1 link del
sleep 3
check "cause stated" "$(grep -c 'kernel data path stopped: ' "$d/e1.log")" 1
if [[ $MODE = auto ]]; then
    check "engine running" "$(kill -0 "${pids[0]}" 2>/dev/null && echo 1 || echo 0)" 1
    check "restarted in userspace as no-driver" "$(grep -c 'userspace data path (no-driver)' "$d/e1.log")" 1
    check "traffic after the restart" "$(ip netns exec mf1 ping -c 2 -w 10 10.77.0.2 >/dev/null && echo 1 || echo 0)" 1
else
    rc=0; wait "${pids[0]}" || rc=$?
    check "engine exited non-zero" $(( rc != 0 )) 1
fi
[[ $fail = 0 ]] || cat "$d/e1.log"
exit $fail
