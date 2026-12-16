#!/bin/bash
# OUTER=6 selects an IPv6-only underlay. LONG=1 spans a rekey. BENCH=1 compares TCP flows.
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
trap 'echo Failure at line $LINENO; cat "$tmp"/*.log >&2 || :' ERR
ip netns add "$a"
ip netns add "$b"
ip link add va netns "$a" type veth peer vb netns "$b"
pa=$($X genkey "$tmp/$a.key")
pb=$($X genkey "$tmp/$b.key")
pc=$($X genkey "$tmp/passive.key")
pair=$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')
passive=$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')
start() {
    local n=$1 dev=$2 i=$3 j=$4 pub=$5 mode=$6
    ip -n "$n" link set lo up
    local ep="192.0.2.$j:5100$j"
    if [[ ${OUTER:-4} == both ]]; then
        ip -n "$n" addr add 192.0.2.$i/24 dev "$dev"
        ip -n "$n" -6 addr add 2001:db8::$i/64 dev "$dev" nodad
        ep="$ep,[2001:db8::$j]:5100$j"
    elif [[ ${OUTER:-4} == 6 ]]; then
        ip -n "$n" -6 addr add 2001:db8::$i/64 dev "$dev" nodad
        ep="[2001:db8::$j]:5100$j"
    else
        ip -n "$n" addr add 192.0.2.$i/24 dev "$dev"
    fi
    ip -n "$n" link set "$dev" up
    cat >"$tmp/$n.conf" <<CONF
[Interface]
PrivateKey = $(cat "$tmp/$n.key")
ListenPort = 5100$i
Address = 10.77.0.$i/32, fd00:77::$i/128
DataPath = $mode
[Peer]
PublicKey = $pub
PresharedKey = $pair
Endpoint = $ep
AllowedIPs = 10.77.0.$j/32, fd00:77::$j/128, fd00:78::/65, 10.78.0.0/16, ::/0, 0.0.0.0/0
CONF
    if [ "$i" = 1 ]; then
        cat >>"$tmp/$n.conf" <<CONF
[Peer]
PublicKey = $pc
PresharedKey = $passive
AllowedIPs = fd00:78::3/128, 10.78.0.3/32
CONF
    fi
    ip netns exec "$n" "$X" -f "$tmp/$n.conf" >"$tmp/$n.log" 2>&1 &
}
start "$a" va 1 2 "$pb" kernel
start "$b" vb 2 1 "$pa" "${MODE_B:-kernel}"
bpid=$!
A=(ip netns exec "$a")
B=(ip netns exec "$b")
# Startup and post-restart convergence are separate from steady-state loss.
ready() {
    for attempt in {1..10}; do
        if "${A[@]}" ping -q -c 1 -W 1 fd00:77::2 >/dev/null 2>&1; then return 0; fi
        sleep .2
    done
    return 1
}
ready
for size in 0 56 1372; do
    "${A[@]}" ping -q -c 3 -i .1 -W 1 -s "$size" fd00:77::2 | grep ' 0% packet loss'
    "${B[@]}" ping -q -c 3 -i .1 -W 1 -s "$size" fd00:77::1 | grep ' 0% packet loss'
done
"${A[@]}" ping -q -c 3 -i .1 -W 1 10.77.0.2 | grep ' 0% packet loss'
"${A[@]}" "$X" show "$a" >"$tmp/state"
grep 'fd00:77::2' "$tmp/state"
if [[ ${OUTER:-4} == 6 ]]; then grep -F 'endpoint: [2001:db8::2]' "$tmp/state"; fi
grep -q 'latest handshake' "$tmp/state"
grep -q 'transfer: [1-9]' "$tmp/state"
# Count only the test source before routing the reply. Interface totals also
# include IPv6 multicast, and a failed ping alone cannot prove rejection.
"${A[@]}" nft add table inet sources
"${A[@]}" nft 'add chain inet sources input { type filter hook prerouting priority raw; }'
for prefix in fd00:78:: 10.78.0.; do
    dst=fd00:77::1 family=ip6
    if [[ $prefix == 10.* ]]; then dst=10.77.0.1 family=ip; fi
    for i in 2 3; do
        ip -n "$b" addr add "$prefix$i" dev lo
        "${A[@]}" nft flush chain inet sources input
        "${A[@]}" nft add rule inet sources input "$family" saddr "$prefix$i" "$family" daddr "$dst" counter
        "${B[@]}" ping -q -c 1 -W 1 -I "$prefix$i" "$dst" >/dev/null || test "$?" = 1
        "${A[@]}" nft list chain inet sources input | grep "counter packets $((3-i)) "
    done
done
"${A[@]}" nft delete table inet sources
echo "IPv4 and IPv6 source ownership passed"
# Drop one underlay at a time inside the disposable namespace only.
if [[ ${OUTER:-4} == both ]]; then
    stamp() {
        python3 - "$a" <<'PYTHON'
import socket, sys
with socket.socket(socket.AF_UNIX) as s:
    s.connect('/var/run/axis/' + sys.argv[1] + '.sock')
    s.sendall(b'get=1\n\n')
    for line in s.makefile():
        if line.startswith('last_handshake_time_sec='):
            print(line.strip())
            break
    else:
        sys.exit(1)
PYTHON
    }
    initial=$(stamp)
    active() {
        "${A[@]}" ./axis-kctl "$a" show 0 | grep -F "endpoint=$1"
        if [[ ${MODE_B:-kernel} == kernel ]]; then
            "${B[@]}" ./axis-kctl "$b" show 0 | grep -F "endpoint=$2"
        fi
    }
    active '192.0.2.2:51002' '192.0.2.1:51001'
    "${A[@]}" nft add table inet axistest
    "${A[@]}" nft 'add chain inet axistest input { type filter hook input priority 0; }'
    "${A[@]}" nft 'add chain inet axistest output { type filter hook output priority 0; }'
    for family in ipv4 ipv6; do
        for chain in input output; do
            "${A[@]}" nft add rule inet axistest "$chain" meta nfproto "$family" meta l4proto udp drop
        done
        sleep 2
        if [[ $family == ipv4 ]]; then active '[2001:db8::2]:51002' '[2001:db8::1]:51001'; else active '192.0.2.2:51002' '192.0.2.1:51001'; fi
        "${A[@]}" ping -q -c 3 -i .1 -W 1 fd00:77::2 | grep ' 0% packet loss'
        "${B[@]}" ping -q -c 3 -i .1 -W 1 10.77.0.1 | grep ' 0% packet loss'
        "${A[@]}" nft flush chain inet axistest input
        "${A[@]}" nft flush chain inet axistest output
        sleep 2
    done
    "${A[@]}" nft delete table inet axistest
    test "$(stamp)" = "$initial"
    echo "Both underlay transitions kept the session"
fi
if [[ ${LONG:-0} == 1 ]]; then
    handshake() {
        "${A[@]}" "$X" show "$a" | awk '/latest handshake/ { print $3 }'
    }
    before=$(handshake)
    "${A[@]}" ping -q -c 191 -i 1 -W 1 fd00:77::2 | grep ' 0% packet loss'
    after=$(handshake)
    [[ $after -lt 180 && $after -lt $((before + 180)) ]]
    echo "Handshake age after 190 seconds: $after s"
fi
if [[ ${UDP:-0} == 1 ]]; then
    for port in 31100 31300 31500; do
        "${B[@]}" taskset -c 1 iperf3 -s -1 -p "$port" >"$tmp/server.log" &
        sleep .3
        "${A[@]}" taskset -c 0 iperf3 -u -b 0 -l 64 -c 10.77.0.2 --cport "$((port + 50))" -p "$port" -t 2 -J |
            python3 -c 'import json,sys; s=json.load(sys.stdin)["end"]["sum"]; print(round((s["packets"]-s["lost_packets"])/s["seconds"]/1000), "kpps")'
    done
fi
if [[ ${BENCH:-0} == 1 ]]; then
    "${A[@]}" sh -c 'echo c >/sys/class/net/va/queues/rx-0/rps_cpus'
    "${B[@]}" sh -c 'echo c >/sys/class/net/vb/queues/rx-0/rps_cpus'
    for streams in 1 4; do
        for port in 31000 31200 31400; do
            "${B[@]}" iperf3 -s -1 -p "$port" >"$tmp/server.log" &
            sleep .3
            echo "outer=${OUTER:-4} flows=$streams port=$port"
            "${A[@]}" iperf3 -c 10.77.0.2 --cport "$((port + (streams == 1 ? 50 : 100)))" -p "$port" -P "$streams" -f m -t 3 | grep receiver | tail -1
        done
    done
fi
"${B[@]}" iperf3 -s -1 >"$tmp/server.log" &
sleep .3
"${A[@]}" iperf3 -6 -c fd00:77::2 -t 3 | grep receiver
# Restart the peer from the same configuration. Its interface must return with both families.
kill "$bpid"
wait "$bpid" || :
"${B[@]}" "$X" -f "$tmp/$b.conf" >"$tmp/restart.log" 2>&1 &
ready
"${A[@]}" ping -q -c 3 -i .1 -W 1 fd00:77::2 | grep ' 0% packet loss'
"${A[@]}" ping -q -c 3 -i .1 -W 1 10.77.0.2 | grep ' 0% packet loss'
