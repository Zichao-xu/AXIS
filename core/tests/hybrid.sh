#!/bin/bash
# Disposable Linux VM. Pass the executable and the module built for this VM.
set -euo pipefail
X=$(realpath "$1")
[[ ! -d /sys/module/axis && -z $(ip netns list) ]]
umask 077
d=$(mktemp -d)
pids=()
stop() {
    for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null || true; wait "$pid" || true; done
    pids=()
}
cleanup() {
    set +e
    stop
    cat "$d"/*.log
    for i in 1 2; do ip netns del ac$i; done
    if [[ -d /sys/module/axis ]]; then rmmod axis; fi
    rm -rf "$d"
}
trap cleanup EXIT
cc -O2 -Wall -Wextra "$(dirname "$0")/switch.c" -o "$d/switch"
mkdir -p /run/axis
inner=([1]=10.77.0.1 [2]=10.77.0.2)
for i in 1 2; do
    ip netns add ac$i
    ip -n ac$i link set lo up
    "$X" init "$d/ac$i.conf" >/dev/null
done
ip link add v1 netns ac1 type veth peer v2 netns ac2
"$X" pair "$d/ac1.conf" "$d/ac2.conf.pub" "$d/link"
for i in 1 2; do
    j=$((3-i))
    ip -n ac$i addr add 192.0.2.$i/24 dev v$i
    ip -n ac$i link set v$i up
    f=$d/ac$i.conf
    mapfile -t k < <("$X" pq-import "$f" "$d/ac$j.conf.pub" "$d/link")
    cat >>"$f" <<PROFILE
Address = ${inner[i]}/32
ListenPort = 51000
[Peer]
PublicKey = ${k[0]}
PQPeer = ${k[1]}${k[2]}
Endpoint = 192.0.2.$j:51000
AllowedIPs = ${inner[j]}/32
PROFILE
done
start() {
    for i in 1 2; do
        ip netns exec ac$i sh -c 'mount -t tmpfs tmpfs /run/axis && exec "$@"' sh "$X" -f "$d/ac$i.conf" >"$d/$1-$i.log" 2>&1 &
        pids+=($!)
    done
}
check() {
    for i in 1 2; do
        kill -0 "${pids[i-1]}"
        ip netns exec ac$i ping -c 1 -w 8 "${inner[3-i]}" >/dev/null
        ip netns exec ac$i ping -c 5 -i .1 -W 1 "${inner[3-i]}" | grep '5 received'
    done
}
if "$X" -M invalid -f "$d/ac1.conf"; then exit 1; fi
if timeout 3 "$X" -M kernel -f "$d/ac1.conf"; then exit 1; else [[ $? = 1 ]]; fi
start missing
sleep 1
check
stop
modprobe udp_tunnel
modprobe ip6_udp_tunnel
insmod "$2"
start present
sleep 1
check
grep 'on the kernel data path' "$d/present-1.log"
grep 'on the kernel data path' "$d/present-2.log"
probe=("$d/switch" "${inner[1]}" "${inner[2]}" ip -n ac1 link del ac1)
if [[ -n ${AXIS_SWITCH_TRACE:-} ]]; then
    bash "$(dirname "$0")/switch-trace.sh" "${pids[0]}" "$X" "${probe[@]}"
else
    "${probe[@]}"
fi
grep -F 'userspace data path (no-driver)' "$d/present-1.log"
ip -n ac1 tuntap show | grep -F ': tun'
ip -n ac2 link show ac2
check
