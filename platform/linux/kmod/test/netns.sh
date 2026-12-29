#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# Two network namespaces joined by a veth pair, an AXIS kernel device in each (D009 phase 1),
# after WireGuard's tools/testing/selftests/wireguard/netns.sh. Run as root from the kmod
# directory after make. Leaves the namespaces up for measurements; "netns.sh down" removes them.
set -e
A="ip netns exec axa" B="ip netns exec axb"
if [ "$1" = down ]; then ip netns del axa 2>/dev/null; ip netns del axb 2>/dev/null; exit 0; fi
lsmod | grep -q '^axis ' || { modprobe udp_tunnel; modprobe ip6_udp_tunnel; insmod build/axis.ko; }
ip netns del axa 2>/dev/null || true; ip netns del axb 2>/dev/null || true
ip netns add axa; ip netns add axb
ip link add va netns axa type veth peer vb netns axb
ip -n axa addr add 192.0.2.1/24 dev va; ip -n axb addr add 192.0.2.2/24 dev vb
ip -n axa link set va up; ip -n axb link set vb up; ip -n axa link set lo up; ip -n axb link set lo up
k1=$(head -c 32 /dev/urandom | od -An -tx1 | tr -d ' \n'); k2=$(head -c 32 /dev/urandom | od -An -tx1 | tr -d ' \n')
for n in axa axb; do ip -n $n link add axis0 type axis; done
ip -n axa addr add 10.77.0.1 peer 10.77.0.2 dev axis0; ip -n axb addr add 10.77.0.2 peer 10.77.0.1 dev axis0
$A ./axis-kctl axis0 port 51001; $B ./axis-kctl axis0 port 51002
$A ./axis-kctl axis0 peer 0 tx $k1 rx $k2 lidx 11 ridx 22 ep 192.0.2.2:51002 aip 10.77.0.2/32
$B ./axis-kctl axis0 peer 0 tx $k2 rx $k1 lidx 22 ridx 11 ep 192.0.2.1:51001 aip 10.77.0.1/32
ip -n axa link set axis0 up; ip -n axb link set axis0 up
echo "keys: a->b $k1 b->a $k2"
$A ping -c 3 -i 0.2 -W 1 10.77.0.2
