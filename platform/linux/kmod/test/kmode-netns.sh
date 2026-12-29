#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# D011 acceptance in two network namespaces: axis on the kernel data path (kma) against
# axis in userspace (kmb; MODE_B=kernel puts kmb on the kernel path too). Real handshakes:
# fresh test pairs, no session keys given. Run as root from the kmod directory after make
# and `make -C ../../../core build/fixture`. "kmode-netns.sh down" removes everything.
X=${X:-../../../core/build/fixture}
pkill -f "fixture .*-f /tmp/axis-km[.]" 2>/dev/null; sleep 0.5
ip netns del kma 2>/dev/null; ip netns del kmb 2>/dev/null
[ "$1" = down ] && exit 0
set -e
lsmod | grep -q '^axis ' || { modprobe udp_tunnel; modprobe ip6_udp_tunnel; insmod build/axis.ko; }
ip netns add kma; ip netns add kmb
ip link add va netns kma type veth peer vb netns kmb
ip -n kma addr add 192.0.2.1/24 dev va; ip -n kmb addr add 192.0.2.2/24 dev vb
for n in kma kmb; do ip -n $n link set lo up; done
ip -n kma link set va up; ip -n kmb link set vb up
source "$(dirname "$0")/paired.sh" km
setsid ip netns exec kma sh -c "$start" sh "$X" -M kernel -f "$profiles/1/axis0.conf" >/tmp/kma.log 2>&1 &
a=$!
setsid ip netns exec kmb sh -c "$start" sh "$X" ${MODE_B:+-M $MODE_B} -f "$profiles/2/axis0.conf" >/tmp/kmb.log 2>&1 &
b=$!
sleep 2
ip netns exec kma ping -c 5 -i 0.2 -W 1 10.77.0.2
for pid in "$a" "$b"; do
    nsenter -t "$pid" -m -- "$X" show axis0 | grep 'latest handshake'
done
