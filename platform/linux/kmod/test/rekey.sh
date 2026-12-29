#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# Issue 20: both peers on the kernel data path start together, so they rekey together every
# REKEY_AFTER_TIME. A flow every 10 ms each way over 40 ms RTT must cross every rekey without loss.
# Disposable Linux VM, as root: rekey.sh AXIS AXIS.KO [SECONDS]
set -euo pipefail
X=$(realpath "$1") KO=$(realpath "$2") T=${3:-400}
[[ ! -d /sys/module/axis && -z $(ip netns list) ]]
umask 077
d=$(mktemp -d)
pids=()
cleanup() {
    set +e
    for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; done
    for i in 1 2; do ip netns del rk$i; done
    [[ -d /sys/module/axis ]] && rmmod axis
    rm -rf "$d"
}
trap cleanup EXIT
mkdir -p /run/axis
for i in 1 2; do
    ip netns add rk$i
    ip -n rk$i link set lo up
    "$X" init "$d/rk$i.conf" >/dev/null
done
ip link add v1 netns rk1 type veth peer v2 netns rk2
"$X" pair "$d/rk1.conf" "$d/rk2.conf.pub" "$d/link"
for i in 1 2; do
    j=$((3-i))
    ip -n rk$i addr add 192.0.2.$i/24 dev v$i
    ip -n rk$i link set v$i up
    ip netns exec rk$i tc qdisc add dev v$i root netem delay 20ms
    mapfile -t k < <("$X" pq-import "$d/rk$i.conf" "$d/rk$j.conf.pub" "$d/link")
    printf 'Address = 10.77.0.%s/32\nListenPort = 51000\n[Peer]\nPublicKey = %s\nPQPeer = %s%s\nEndpoint = 192.0.2.%s:51000\nAllowedIPs = 10.77.0.%s/32\n' \
        $i "${k[0]}" "${k[1]}" "${k[2]}" $j $j >>"$d/rk$i.conf"
done
modprobe udp_tunnel
modprobe ip6_udp_tunnel
insmod "$KO"
for i in 1 2; do
    ip netns exec rk$i sh -c 'mount -t tmpfs tmpfs /run/axis && exec "$@"' sh "$X" -M kernel -f "$d/rk$i.conf" >"$d/e$i.log" 2>&1 &
    pids+=($!)
done
sleep 1
for i in 1 2; do ip netns exec rk$i ping -c 1 -w 10 10.77.0.$((3-i)) >/dev/null || { cat "$d"/e*.log; exit 1; }; done
grep -q 'on the kernel data path' "$d/e1.log" && grep -q 'on the kernel data path' "$d/e2.log"
flow='
import socket, sys, time
me, peer, t = sys.argv[1], sys.argv[2], float(sys.argv[3])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind((me, 9000)); s.setblocking(False)
got, n, start = set(), 0, time.monotonic()
while time.monotonic() - start < t + 2:
    now = time.monotonic() - start
    if n < t * 100 and now >= n * 0.01:  # a late sender still sends them all
        s.sendto(n.to_bytes(4, "big"), (peer, 9000)); n += 1
    try:
        while True: got.add(int.from_bytes(s.recv(64), "big"))
    except BlockingIOError: pass
    time.sleep(0.002)
sent = int(t * 100)
lost = [i for i in range(sent) if i not in got]
print(me, "received", len(got), "of", sent, "lost", len(lost), "at s", sorted({round(i / 100) for i in lost}))
'
fl=()
for i in 1 2; do
    ip netns exec rk$i python3 -c "$flow" 10.77.0.$i 10.77.0.$((3-i)) "$T" >"$d/f$i.log" &
    fl+=($!)
done
age() { nsenter -t "${pids[$1-1]}" -m -n "$X" show rk$1 | sed -n 's/.*latest handshake: \([0-9]*\).*/\1/p'; }
last=(9999 9999) keys=(0 0)
while kill -0 "${fl[0]}" 2>/dev/null; do
    for i in 1 2; do
        a=$(age $i); [[ -n $a ]] || continue
        if (( a < last[i-1] )); then keys[i-1]=$((keys[i-1] + 1)); fi
        last[i-1]=$a
    done
    sleep 5
done
wait "${fl[@]}"
echo "sessions seen: ${keys[*]} (the first is the start)"
cat "$d/f1.log" "$d/f2.log"
! grep -q ' lost [1-9]' "$d/f1.log" "$d/f2.log"
