#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E003: veth 基线 vs 内核 WireGuard vs wireguard-go，单机两个网络命名空间之间。
# 只在一次性的特权容器里运行，容器退出即全部清理。
set -u
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq >/dev/null && apt-get install -y -qq iproute2 iperf3 wireguard-tools linux-tools-$(uname -r) linux-tools-common procps python3-minimal iputils-ping ethtool >/dev/null 2>&1
PERF=$(ls /usr/lib/linux-tools/*/perf 2>/dev/null | head -1)
echo "kernel=$(uname -r) perf=${PERF:-none} cpus=$(nproc)"
T=${T:-10}

setup_ns() {
  ip netns add a; ip netns add b
  ip link add va type veth peer name vb
  ip link set va netns a; ip link set vb netns b
  ip -n a addr add 192.168.77.1/24 dev va; ip -n b addr add 192.168.77.2/24 dev vb
  ip -n a link set va up; ip -n b link set vb up; ip -n a link set lo up; ip -n b link set lo up
}
keys() { wg genkey | tee /tmp/$1.key | wg pubkey > /tmp/$1.pub; }
conf_wg() { # $1=ns $2=ifname $3=tunaddr $4=peer $5=peer_ip
  ip netns exec $1 wg set $2 private-key /tmp/$1.key listen-port 51820 \
    peer "$(cat /tmp/$4.pub)" allowed-ips 10.9.0.0/24 endpoint $5:51820
  ip -n $1 addr add $3/24 dev $2; ip -n $1 link set $2 mtu 1420 up
}
iperf() { # $1=server_ip label
  ip netns exec b iperf3 -s -D -1 >/dev/null
  sleep 0.5
  ip netns exec a iperf3 -c $1 -t $T -O 2 -J > /tmp/iperf.json
  python3 - "$2" <<'PY'
import json,sys
d=json.load(open('/tmp/iperf.json'))
e=d['end']; s=e['sum_received']['bits_per_second']/1e9
cpu=e.get('cpu_utilization_percent',{})
print(f"{sys.argv[1]:<14} {s:6.2f} Gbit/s  host_cpu={cpu.get('host_total',0):.0f}% remote_cpu={cpu.get('remote_total',0):.0f}%")
PY
}
profile() { # $1=label $2=server_ip
  [ -n "$PERF" ] || return
  ip netns exec b iperf3 -s -D -1 >/dev/null; sleep 0.5
  ip netns exec a iperf3 -c $2 -t 8 >/dev/null & CL=$!
  sleep 2
  $PERF record -a -g -o /tmp/perf.$1 -- sleep 4 >/dev/null 2>&1
  wait $CL
  echo "== perf top symbols: $1"
  $PERF report -i /tmp/perf.$1 --no-children --sort symbol --stdio 2>/dev/null | grep -E "^ +[0-9]" | head -25
}

setup_ns
iperf 192.168.77.2 veth
keys a; keys b

# 内核 WireGuard
ip -n a link add wg0 type wireguard; ip -n b link add wg0 type wireguard
conf_wg a wg0 10.9.0.1 b 192.168.77.2; conf_wg b wg0 10.9.0.2 a 192.168.77.1
ip netns exec a ping -c1 -W2 10.9.0.2 >/dev/null && iperf 10.9.0.2 kernel-wg
profile kernel 10.9.0.2
ip -n a link del wg0; ip -n b link del wg0

# wireguard-go（用户态）
mkdir -p /dev/net; [ -c /dev/net/tun ] || mknod /dev/net/tun c 10 200
ip netns exec a env WG_PROCESS_FOREGROUND=1 /e003/wireguard-go wga >/tmp/wgga.log 2>&1 &
ip netns exec b env WG_PROCESS_FOREGROUND=1 /e003/wireguard-go wgb >/tmp/wggb.log 2>&1 &
sleep 1
conf_wg a wga 10.9.0.1 b 192.168.77.2; conf_wg b wgb 10.9.0.2 a 192.168.77.1
ip netns exec a ping -c1 -W2 10.9.0.2 >/dev/null && iperf 10.9.0.2 wireguard-go
profile wggo 10.9.0.2
ip netns exec a ethtool -k wga 2>/dev/null | grep -E "segmentation|generic-receive" | head -4
echo "== wireguard-go log (a)"; head -5 /tmp/wgga.log
