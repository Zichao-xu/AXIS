#!/bin/bash
# Run as root from kmod with the current module loaded. MODE_B=userspace tests interop.
set -euo pipefail
X=${X:-../../../core/build/axis-tun}
umask 077
tmp=$(mktemp -d)
a=axa$$ b=axb$$
cleanup() {
    for n in "$a" "$b"; do
        ip netns pids "$n" 2>/dev/null | xargs -r kill || :
        ip netns del "$n" 2>/dev/null || :
    done
    wait || :
    rm -rf "$tmp"
}
trap cleanup EXIT
trap 'cat "$tmp"/*.log >&2 || :' ERR
ip netns add "$a"
ip netns add "$b"
ip link add va netns "$a" type veth peer vb netns "$b"
pa=$($X genkey "$tmp/$a.key")
pb=$($X genkey "$tmp/$b.key")
pc=$($X genkey "$tmp/passive.key")
start() {
    local n=$1 dev=$2 i=$3 j=$4 pub=$5 mode=$6
    ip -n "$n" link set lo up
    ip -n "$n" addr add 192.0.2.$i/24 dev "$dev"
    ip -n "$n" link set "$dev" up
    cat >"$tmp/$n.conf" <<CONF
[Interface]
PrivateKey = $(cat "$tmp/$n.key")
ListenPort = 5100$i
Address = 10.77.0.$i/32, fd00:77::$i/128
DataPath = $mode
[Peer]
PublicKey = $pub
Endpoint = 192.0.2.$j:5100$j
AllowedIPs = 10.77.0.$j/32, fd00:77::$j/128, fd00:78::/65, 10.78.0.0/16, ::/0, 0.0.0.0/0
CONF
    if [ "$i" = 1 ]; then
        cat >>"$tmp/$n.conf" <<CONF
[Peer]
PublicKey = $pc
AllowedIPs = fd00:78::3/128, 10.78.0.3/32
CONF
        sed 's/192.0.2.2:51002/[2001:db8::2]:51002/' "$tmp/$n.conf" >"$tmp/v6only.conf"
        if ip netns exec "$n" timeout 2 "$X" -f "$tmp/v6only.conf" 2>"$tmp/preflight.log"; then exit 1; fi
        grep -q "IPv4 kernel endpoint" "$tmp/preflight.log"
    fi
    ip netns exec "$n" "$X" -f "$tmp/$n.conf" >"$tmp/$n.log" 2>&1 &
}
start "$a" va 1 2 "$pb" kernel
start "$b" vb 2 1 "$pa" "${MODE_B:-kernel}"
bpid=$!
sleep 3
A=(ip netns exec "$a")
B=(ip netns exec "$b")
for size in 0 56 1372; do
    "${A[@]}" ping -q -c 3 -i .1 -W 1 -s "$size" fd00:77::2 | grep ' 0% packet loss'
    "${B[@]}" ping -q -c 3 -i .1 -W 1 -s "$size" fd00:77::1 | grep ' 0% packet loss'
done
"${A[@]}" ping -q -c 3 -i .1 -W 1 10.77.0.2 | grep ' 0% packet loss'
"${A[@]}" "$X" show "$a" >"$tmp/state"
grep 'fd00:77::2' "$tmp/state"
grep -q 'latest handshake' "$tmp/state"
grep -q 'transfer: [1-9]' "$tmp/state"
# Count packets at A before routing the reply. A failed ping alone cannot prove rejection.
rx() { "${A[@]}" cat "/sys/class/net/$a/statistics/rx_packets"; }
for prefix in fd00:78:: 10.78.0.; do
    dst=fd00:77::1
    if [[ $prefix == 10.* ]]; then dst=10.77.0.1; fi
    for i in 2 3; do
        ip -n "$b" addr add "$prefix$i" dev lo
        before=$(rx)
        "${B[@]}" ping -q -c 1 -W 1 -I "$prefix$i" "$dst" >/dev/null || :
        diff=$(( $(rx) - before ))
        test "$diff" = "$((3-i))"
    done
done
echo "IPv4 and IPv6 source ownership passed"
"${B[@]}" iperf3 -s -1 >"$tmp/server.log" &
sleep .3
"${A[@]}" iperf3 -6 -c fd00:77::2 -t 3 | grep receiver
# Restart the peer from the same configuration. Its interface must return with both families.
kill "$bpid"
wait "$bpid" || :
"${B[@]}" "$X" -f "$tmp/$b.conf" >"$tmp/restart.log" 2>&1 &
for attempt in {1..10}; do
    if "${A[@]}" ping -q -c 1 -W 1 fd00:77::2 >/dev/null; then break; fi
done
"${A[@]}" ping -q -c 3 -i .1 -W 1 fd00:77::2 | grep ' 0% packet loss'
"${A[@]}" ping -q -c 3 -i .1 -W 1 10.77.0.2 | grep ' 0% packet loss'
