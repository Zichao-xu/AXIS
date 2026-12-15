#!/bin/bash
# Run once on an idle, disposable four-CPU kmode-netns pair. Teardown with kmode-netns.sh down.
set -euo pipefail
ka=$(wg genkey)
kb=$(wg genkey)
pa=$(wg pubkey <<<"$ka")
pb=$(wg pubkey <<<"$kb")
for i in a b; do
    if [[ $i == a ]]; then x=1; y=2; key=$ka; peer=$pb; else x=2; y=1; key=$kb; peer=$pa; fi
    ns=km$i
    ip -n "$ns" link add wg0 type wireguard
    ip -n "$ns" addr add 10.78.0.$x/24 dev wg0
    ip netns exec "$ns" wg set wg0 private-key <(echo "$key") listen-port 5200$x \
        peer "$peer" endpoint 192.0.2.$y:5200$y allowed-ips 10.78.0.$y/32
    ip -n "$ns" link set wg0 mtu 1420 up
    ip -n "$ns" link set axis0 mtu 1420
    ip -n "$ns" addr add 10.79.0.$x/32 dev v$i
    ip -n "$ns" route add 10.79.0.$y dev v$i src 10.79.0.$x mtu 1420
    ip netns exec "$ns" sh -c "echo c >/sys/class/net/v$i/queues/rx-0/rps_cpus"
done
for n in 77 78 79; do
    ip netns exec kma ping -q -c 3 -i .2 -W 1 10.$n.0.2 >&2
done
case ${1:-} in
    placement|rps) exec ip netns exec kma python3 test/placement.py "--$1" ;;
esac
ip netns exec kma python3 test/cross.py "${1:-5000}"
