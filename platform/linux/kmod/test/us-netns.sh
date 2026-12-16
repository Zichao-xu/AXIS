#!/bin/bash
# Userspace axis-tun (core/build/axis-tun) in the same topology (namespaces usa / usb), for comparison.
set -e
X=${X:-../../../core/build/axis-tun}
if [ "$1" = down ]; then pkill -f "axis-tun -k /tmp/us" || true; ip netns del usa 2>/dev/null; ip netns del usb 2>/dev/null; exit 0; fi
pkill -f "axis-tun -k /tmp/us" || true; sleep 0.3
ip netns del usa 2>/dev/null || true; ip netns del usb 2>/dev/null || true
ip netns add usa; ip netns add usb
ip link add va netns usa type veth peer vb netns usb
ip -n usa addr add 192.0.2.1/24 dev va; ip -n usb addr add 192.0.2.2/24 dev vb
ip -n usa link set va up; ip -n usb link set vb up; ip -n usa link set lo up; ip -n usb link set lo up
pair=$(mktemp)
trap 'rm -f "$pair"' EXIT
od -An -N32 -tx1 /dev/urandom | tr -d ' \n' >"$pair"
rm -f /tmp/usa.key /tmp/usb.key; pa=$($X genkey /tmp/usa.key); pb=$($X genkey /tmp/usb.key)
setsid ip netns exec usa $X -k /tmp/usa.key -s "$pair" -K $pb@192.0.2.2:51002=10.77.0.2/32 -l 51001 -a 10.77.0.1 -P 10.77.0.2 $OPTS >/tmp/usa.log 2>&1 &
setsid ip netns exec usb $X -k /tmp/usb.key -s "$pair" -K $pa@192.0.2.1:51001=10.77.0.1/32 -l 51002 -a 10.77.0.2 -P 10.77.0.1 $OPTS >/tmp/usb.log 2>&1 &
sleep 1.5
ip netns exec usa ping -c 2 -i 0.2 -W 1 10.77.0.2 >/dev/null && echo userspace up
