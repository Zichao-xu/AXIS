#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# Kernel WireGuard in the same topology as netns.sh (namespaces wga / wgb), for comparison.
set -e
if [ "$1" = down ]; then ip netns del wga 2>/dev/null; ip netns del wgb 2>/dev/null; exit 0; fi
ip netns del wga 2>/dev/null || true; ip netns del wgb 2>/dev/null || true
ip netns add wga; ip netns add wgb
ip link add va netns wga type veth peer vb netns wgb
ip -n wga addr add 192.0.2.1/24 dev va; ip -n wgb addr add 192.0.2.2/24 dev vb
ip -n wga link set va up; ip -n wgb link set vb up; ip -n wga link set lo up; ip -n wgb link set lo up
ka=$(wg genkey); kb=$(wg genkey); pa=$(echo $ka | wg pubkey); pb=$(echo $kb | wg pubkey)
for n in wga wgb; do ip -n $n link add wg0 type wireguard; done
ip -n wga addr add 10.77.0.1 peer 10.77.0.2 dev wg0; ip -n wgb addr add 10.77.0.2 peer 10.77.0.1 dev wg0
ip netns exec wga wg set wg0 private-key <(echo $ka) listen-port 51001 peer $pb endpoint 192.0.2.2:51002 allowed-ips 10.77.0.2/32
ip netns exec wgb wg set wg0 private-key <(echo $kb) listen-port 51002 peer $pa endpoint 192.0.2.1:51001 allowed-ips 10.77.0.1/32
ip -n wga link set wg0 up; ip -n wgb link set wg0 up
ip netns exec wga ping -c 2 -i 0.2 -W 1 10.77.0.2 >/dev/null && echo wg up
