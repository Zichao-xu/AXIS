#!/bin/bash
set -euo pipefail
D=$(pwd)
test -z "$(ip netns)"
test ! -e /sys/module/axis
for f in /tmp/km{a,b}.{key,log}; do
    test ! -e "$f" && test ! -L "$f" || exit 1
done
umask 077
k=$D/platform/linux/kmod
cd "$k"
cleanup(){
 bash test/kmode-netns.sh down
 sleep .5
 rmmod axis
 rm -f /tmp/km{a,b}.{key,log}
}
trap cleanup EXIT
MODE_B=kernel bash test/kmode-netns.sh
for i in a b;do
 ip -n km$i link set axis0 mtu 1420
 ip netns exec km$i sh -c "echo c >/sys/class/net/v$i/queues/rx-0/rps_cpus"
done
ip netns exec kma python3 "$D/paired.py" "$k/test" >"$D/pairs.jsonl"
ip netns exec kma ping -q -c 20 -i .02 -W 1 10.77.0.2
for i in a b;do ip -n km$i -s link show axis0; done
