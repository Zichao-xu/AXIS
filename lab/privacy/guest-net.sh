#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E035. Disposable Linux VM only. Run as root after guest-build.sh.
set -euo pipefail
X=$PWD/gate/axis
[[ -x $X && ! -e .git && ! -d /sys/module/axis && -z $(ip netns list) ]]
umask 077
d=$(mktemp -d)
nodes=()
jobs35=()
loaded=0
stop35() {
    for p in "${jobs35[@]}"; do kill "$p" 2>/dev/null || true; done
    for p in "${jobs35[@]}"; do wait "$p" || true; done
    jobs35=()
}
cleanup() {
    set +e
    stop35
    for ns in "${nodes[@]}"; do ip netns del "$ns"; done
    if ((loaded)); then rmmod axis; fi
    rm -rf "$d"
}
trap cleanup EXIT
modprobe udp_tunnel
modprobe ip6_udp_tunnel
insmod platform/linux/kmod/build/axis.ko
loaded=1
mkdir -p /run/axis
for i in {1..17}; do
    ip netns add e35$i
    nodes+=(e35$i)
    ip -n e35$i link set lo up
    mkdir "$d/$i"
    "$X" init "$d/$i/axis0.conf" >/dev/null
    printf 'Address = 10.77.0.%d/32\nListenPort = 51000\n' "$i" >>"$d/$i/axis0.conf"
done
ip -n e351 link add br35 type bridge
ip -n e351 addr add 192.0.2.1/24 dev br35
ip -n e351 link set br35 up
for i in {2..17}; do
    ip link add v$i netns e351 type veth peer eth0 netns e35$i
    ip -n e351 link set v$i master br35
    ip -n e351 link set v$i up
    ip -n e35$i addr add 192.0.2.$i/24 dev eth0
    ip -n e35$i link set eth0 up
    "$X" pair "$d/$i/axis0.conf" "$d/1/axis0.conf.pub" "$d/link$i" >/dev/null
    for a in 1 $i; do
        b=$((1+i-a))
        f=$d/$a/axis0.conf
        mapfile -t keys < <("$X" pq-import "$f" "$d/$b/axis0.conf.pub" "$d/link$i")
        [[ ${#keys[@]} == 3 ]]
        cat >>"$f" <<PROFILE
[Peer]
PublicKey = ${keys[0]}
PQPeer = ${keys[1]}${keys[2]}
Endpoint = 192.0.2.$b:51000
AllowedIPs = 10.77.0.$b/32
PersistentKeepalive = 25
PROFILE
    done
done
for i in {1..17}; do "$X" check "$d/$i/axis0.conf" >/dev/null; done
for mode in A B C; do
    echo "mode=$mode"
    for i in {1..17}; do
        env LAB_GATE=$mode ip netns exec e35$i sh -c 'mount -t tmpfs tmpfs /run/axis && exec "$@"' sh "$X" -M kernel -f "$d/$i/axis0.conf" >"node-$mode-$i.log" 2>&1 &
        jobs35+=($!)
    done
    sleep 3
    for p in "${jobs35[@]}"; do kill -0 "$p"; done
    for i in {2..17}; do ip netns exec e35$i ping -c 3 -i .1 -W 1 10.77.0.1 >/dev/null; done
    probes=()
    for i in {2..17}; do
        ip netns exec e35$i ping -s 1000 -c 400 -i .025 -W 1 10.77.0.1 >"$d/out$i" &
        probes+=($!)
        ip netns exec e351 ping -s 1000 -c 400 -i .025 -W 1 10.77.0.$i >"$d/in$i" &
        probes+=($!)
    done
    for p in "${probes[@]}"; do wait "$p"; done
    for dir in in out; do
        awk -v dir="$dir" '/packets transmitted/{n++;s+=$1;r+=$4} END{print dir,n,s,r;exit(n!=16 || s!=6400 || r!=s)}' "$d/$dir"*
    done
    grep -h "^gate=$mode peers=16 " "node-$mode-1.log" | awk '{n[$3" "$4]++} END{for(i in n)print i,n[i]}'
    stop35
done
