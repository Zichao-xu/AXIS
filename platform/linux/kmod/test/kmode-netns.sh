#!/bin/bash
# D011 acceptance in two network namespaces: axis-tun on the kernel data path (kma) against
# axis-tun in userspace (kmb; MODE_B=kernel puts kmb on the kernel path too). Real handshakes:
# identities from genkey, no session keys given. Run as root from the kmod directory after make
# and `make -C ../../../core build/axis-tun`. "kmode-netns.sh down" removes everything.
X=${X:-../../../core/build/axis-tun}
pkill -f "axis-tun .*-k /tmp/km[ab].key" 2>/dev/null; sleep 0.5
ip netns del kma 2>/dev/null; ip netns del kmb 2>/dev/null
[ "$1" = down ] && exit 0
set -e
lsmod | grep -q '^axis ' || { modprobe udp_tunnel; modprobe ip6_udp_tunnel; insmod build/axis.ko; }
ip netns add kma; ip netns add kmb
ip link add va netns kma type veth peer vb netns kmb
ip -n kma addr add 192.0.2.1/24 dev va; ip -n kmb addr add 192.0.2.2/24 dev vb
for n in kma kmb; do ip -n $n link set lo up; done
ip -n kma link set va up; ip -n kmb link set vb up
pair=$(mktemp)
trap 'rm -f "$pair"' EXIT
od -An -N32 -tx1 /dev/urandom | tr -d ' \n' >"$pair"
rm -f /tmp/kma.key /tmp/kmb.key
pa=$($X genkey /tmp/kma.key); pb=$($X genkey /tmp/kmb.key)
setsid ip netns exec kma $X -M kernel -k /tmp/kma.key -s "$pair" -K $pb@192.0.2.2:51002=10.77.0.2/32 -l 51001 -a 10.77.0.1 -P 10.77.0.2 -A 25 >/tmp/kma.log 2>&1 &
setsid ip netns exec kmb $X ${MODE_B:+-M $MODE_B} -k /tmp/kmb.key -s "$pair" -K $pa@192.0.2.1:51001=10.77.0.1/32 -l 51002 -a 10.77.0.2 -P 10.77.0.1 -A 25 >/tmp/kmb.log 2>&1 &
sleep 2
ip netns exec kma ping -c 5 -i 0.2 -W 1 10.77.0.2
