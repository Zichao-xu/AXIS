#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# IPv6 on both data paths (issue 23): both families inside, over IPv4 and over IPv6 outside, full
# MTU and bulk TCP; then a flow that crosses IPv4 -> IPv6 -> IPv4 outside in one session.
# n1 is a member, n2 the exit, n3 a host behind the exit. Disposable Linux VM, as root: ipv6.sh AXIS AXIS.KO [pairs|moves]
set -euo pipefail
X=$(realpath "$1") KO=$(realpath "$2") PART=${3:-all}
[[ ! -d /sys/module/axis && -z $(ip netns list) ]]
umask 077
d=$(mktemp -d)
pids=() failed=0
stop() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null || true; wait "$p" 2>/dev/null || true; done; pids=(); }
cleanup() {
    [[ $? = 0 ]] || tail -n 20 "$d"/e?.log
    set +e
    stop
    for i in 1 2 3; do ip netns del n$i; done 2>/dev/null
    [[ -d /sys/module/axis ]] && rmmod axis
    rm -rf "$d"
}
trap cleanup EXIT
echo "ipv6.sh starts" >/dev/kmsg
# Not for background jobs: $! would be the shell around the program.
n() { local i=$1; shift; ip netns exec "n$i" "$@"; }
ok() { local what=$1; shift; if "$@" >"$d/out" 2>&1; then echo "ok   $what"; else echo "FAIL $what"; tail -5 "$d/out"; failed=1; fi; }
mkdir -p /run/axis
for i in 1 2 3; do
    ip netns add n$i
    n $i sysctl -qw net.ipv6.conf.all.accept_dad=0 net.ipv6.conf.default.accept_dad=0
    ip -n n$i link set lo up
done
ip link add v1 netns n1 type veth peer v2 netns n2
ip link add w2 netns n2 type veth peer w3 netns n3
for i in 1 2; do
    ip -n n$i addr add 192.0.2.$i/24 dev v$i
    ip -n n$i addr add 2001:db8::$i/64 dev v$i
    ip -n n$i link set v$i up
    "$X" init "$d/n$i" >/dev/null
done
for i in 2 3; do
    ip -n n$i addr add 198.51.100.$i/24 dev w$i
    ip -n n$i addr add 2001:db8:3::$i/64 dev w$i
    ip -n n$i link set w$i up
done
n 2 sysctl -qw net.ipv4.ip_forward=1 net.ipv6.conf.all.forwarding=1
ip -n n3 route add 10.77.0.0/24 via 198.51.100.2
ip -n n3 route add fd77::/64 via 2001:db8:3::2
"$X" pair "$d/n1" "$d/n2.pub" "$d/link"
modprobe udp_tunnel
modprobe ip6_udp_tunnel
insmod "$KO"
inner=([1]="10.77.0.1/32, fd77::1/128" [2]="0.0.0.0/0, ::/0")
start() { # DATAPATH-1 DATAPATH-2 ENDPOINTS-1 ENDPOINTS-2: where 1 finds 2, and 2 finds 1
    local path=("" "$1" "$2") ep=("" "$3" "$4") i k a
    for i in 1 2; do
        mapfile -t k < <("$X" pq-import "$d/n$i" "$d/n$((3-i)).pub" "$d/link")
        { cat "$d/n$i"; printf 'Address = 10.77.0.%s/32, fd77::%s/128\nListenPort = 51000\n[Peer]\nPublicKey = %s\nPQPeer = %s%s\nEndpoint = %s\nAllowedIPs = %s\n' \
            $i $i "${k[0]}" "${k[1]}" "${k[2]}" "${ep[i]}" "${inner[3-i]}"; } >"$d/axis$i.conf"
        ip netns exec n$i sh -c 'mount -t tmpfs tmpfs /run/axis && exec "$@"' sh "$X" -M "${path[i]}" -f "$d/axis$i.conf" >"$d/e$i.log" 2>&1 &
        pids+=($!)
    done
    sleep 1
    dev=$(ip -n n1 -o -4 addr show | awk '/10\.77\.0\.1/ {print $2}') # a TUN device has a name of its own
    for a in 10.77.0.2 198.51.100.0/24; do ip -n n1 route replace $a dev $dev; done
    for a in fd77::2 2001:db8:3::/64; do ip -n n1 -6 route replace $a dev $dev; done
    for i in 1 2; do ok "peer $i runs on the ${path[i]} path" grep -q "${path[i]} data path" "$d/e$i.log"; done
    n 1 ping -c 1 -w 8 10.77.0.2 >/dev/null || true
}
bulk() { # TARGET, both directions; every byte arrives or iperf3 fails
    n 3 iperf3 -s -1 -B "$1" >/dev/null 2>&1 & local s=$!
    sleep .3
    n 1 iperf3 -c "$1" -t 1 $2 && wait $s
}
age() { nsenter -t "${pids[0]}" -m -n "$X" show $dev | sed -n 's/.*latest handshake: \([0-9]*\).*/\1/p'; }
[[ $PART = moves ]] || for paths in "kernel kernel" "userspace userspace" "kernel userspace"; do
    read -r a b <<<"$paths"
    for out in 4 6; do
        echo "== $a - $b over IPv$out"
        if [[ $out = 4 ]]; then start $a $b 192.0.2.2:51000 192.0.2.1:51000; else start $a $b "[2001:db8::2]:51000" "[2001:db8::1]:51000"; fi
        for t in 10.77.0.2 198.51.100.3; do ok "IPv4 inside to $t, full MTU" n 1 ping -q -c 5 -i .05 -W 1 -M do -s 1392 -I 10.77.0.1 $t; done
        for t in fd77::2 2001:db8:3::3; do ok "IPv6 inside to $t, full MTU" n 1 ping -q -c 5 -i .05 -W 1 -M do -s 1372 -I fd77::1 $t; done
        ok "from behind the exit" n 3 ping -q -c 3 -i .05 -W 1 fd77::1
        for t in 198.51.100.3 2001:db8:3::3; do
            ok "TCP out to $t" bulk $t ""
            ok "TCP in from $t" bulk $t -R
        done
        # Spec 7.6: the member may not send as anybody else.
        ip -n n1 addr add fd77::66/128 dev $dev
        if n 1 ping -q -c 2 -i .05 -W 1 -I fd77::66 fd77::2 >/dev/null; then echo "FAIL a foreign IPv6 source got through"; failed=1; else echo "ok   a foreign IPv6 source is dropped"; fi
        stop
    done
done
flow='
import socket, sys, time
s = [socket.socket(f, socket.SOCK_DGRAM) for f in (socket.AF_INET, socket.AF_INET6)]
to = [("198.51.100.3", 9000), ("2001:db8:3::3", 9000)]
got, n, start, t = [{}, {}], 0, time.monotonic(), float(sys.argv[1])
for x in s: x.setblocking(False)
while (now := time.monotonic() - start) < t + 1:
    if now < t and now >= n * 0.01:
        for x, a in zip(s, to): x.sendto(n.to_bytes(4, "big"), a)
        n += 1
    for x, g in zip(s, got):
        try:
            while True:
                i = int.from_bytes(x.recv(64), "big"); g[i] = g.get(i, 0) + 1
        except BlockingIOError: pass
    time.sleep(0.002)
for name, g in zip(("IPv4", "IPv6"), got):
    lost = [i for i in range(n) if i not in g]
    print(f"{name} inside: {n} sent, {len(lost)} lost, {sum(v - 1 for v in g.values())} delivered twice; longest gap {max([0] + [b - a for a, b in zip(sorted(g), sorted(g)[1:])]) * 10} ms")
sys.exit(any(v > 1 for g in got for v in g.values()) or any(n - 1 not in g for g in got))
'
echo_all='
import socket, select
s = [socket.socket(f, socket.SOCK_DGRAM) for f in (socket.AF_INET, socket.AF_INET6)]
s[0].bind(("198.51.100.3", 9000)); s[1].bind(("2001:db8:3::3", 9000))
while True:
    for x in select.select(s, [], [])[0]: b, a = x.recvfrom(2048); x.sendto(b, a)
'
[[ $PART = pairs ]] || for a in kernel userspace; do
    echo "== $a: one session across IPv4 -> IPv6 -> IPv4 outside"
    start $a $a "192.0.2.2:51000, [2001:db8::2]:51000" "192.0.2.1:51000, [2001:db8::1]:51000"
    ip netns exec n3 python3 -c "$echo_all" & pids+=($!)
    sleep 6 # past REKEY_TIMEOUT: a side that started first has finished its second attempt
    n 1 python3 -c "$flow" 12 >"$d/flow" & f=$!
    octets() { n 1 awk '/^Ip6OutOctets/ {print $2}' /proc/net/snmp6; }
    a0=$(age); t0=$SECONDS
    sleep 3; c0=$(octets)
    n 1 iptables -I OUTPUT -o v1 -j DROP; n 2 iptables -I OUTPUT -o v2 -j DROP   # IPv4 dies outside
    sleep 4; c1=$(octets)
    n 1 iptables -D OUTPUT -o v1 -j DROP; n 2 iptables -D OUTPUT -o v2 -j DROP
    sleep 1 # probes find IPv4 again
    n 1 ip6tables -I OUTPUT -o v1 -j DROP; n 2 ip6tables -I OUTPUT -o v2 -j DROP # then IPv6
    ok "the flow goes on, nothing twice" wait $f
    cat "$d/flow"
    a1=$(age); t1=$SECONDS
    n 1 ip6tables -D OUTPUT -o v1 -j DROP; n 2 ip6tables -D OUTPUT -o v2 -j DROP
    echo "     IPv6 octets sent while IPv4 was down: $((c1 - c0)); session age $a0 s, then $a1 s after $((t1 - t0)) s"
    ok "the same session throughout" test $((a1 - a0)) -ge $((t1 - t0 - 1))
    ok "IPv6 carried it meanwhile" test $((c1 - c0)) -gt 20000
    grep -v 'data path' "$d"/e?.log || true
    stop
done
dmesg | sed '1,/ipv6.sh starts/d' | grep -E 'BUG|WARNING|Oops|Call Trace' && failed=1
[[ $failed = 0 ]] && echo "ipv6: all passed"
exit $failed
