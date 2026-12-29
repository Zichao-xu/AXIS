#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# Userspace axis (core/build/fixture) in the same topology (namespaces usa / usb), for comparison.
set -e
X=${X:-../../../core/build/fixture}
if [ "$1" = down ]; then pkill -f "fixture .*-f /tmp/axis-us[.]" || true; ip netns del usa 2>/dev/null; ip netns del usb 2>/dev/null; exit 0; fi
pkill -f "fixture .*-f /tmp/axis-us[.]" || true; sleep 0.3
ip netns del usa 2>/dev/null || true; ip netns del usb 2>/dev/null || true
ip netns add usa; ip netns add usb
ip link add va netns usa type veth peer vb netns usb
ip -n usa addr add 192.0.2.1/24 dev va; ip -n usb addr add 192.0.2.2/24 dev vb
ip -n usa link set va up; ip -n usb link set vb up; ip -n usa link set lo up; ip -n usb link set lo up
source "$(dirname "$0")/paired.sh" us
setsid ip netns exec usa sh -c "$start" sh "$X" $OPTS -f "$profiles/1/axis0.conf" >/tmp/usa.log 2>&1 &
setsid ip netns exec usb sh -c "$start" sh "$X" $OPTS -f "$profiles/2/axis0.conf" >/tmp/usb.log 2>&1 &
sleep 1.5
ip netns exec usa ping -c 2 -i 0.2 -W 1 10.77.0.2 >/dev/null && echo userspace up
