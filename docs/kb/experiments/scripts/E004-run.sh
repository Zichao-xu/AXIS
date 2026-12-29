#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E004: 同一内核、同一 veth 拓扑，只换 AEAD：ESP(AES-256-GCM) vs ESP(ChaCha20-Poly1305) vs 内核 WireGuard。
# 用来回答"隧道换成 AES-GCM 能快多少"。一次性特权容器内运行。
set -u
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq >/dev/null && apt-get install -y -qq iproute2 iperf3 wireguard-tools python3-minimal iputils-ping linux-tools-$(uname -r) linux-tools-common >/dev/null 2>&1
PERF=$(ls /usr/lib/linux-tools/*/perf 2>/dev/null | head -1)
T=${T:-10}
ip netns add a; ip netns add b
ip link add va type veth peer name vb; ip link set va netns a; ip link set vb netns b
ip -n a addr add 192.168.77.1/24 dev va; ip -n b addr add 192.168.77.2/24 dev vb
for n in a b; do ip -n $n link set lo up; done; ip -n a link set va up; ip -n b link set vb up
# 与 WireGuard 相同的内层 MTU，避免 MTU 差异混入
ip -n a link set va mtu 1500; ip -n b link set vb mtu 1500

run() { # $1 label $2 server_ip $3 extra
  ip netns exec b iperf3 -s -D -1 >/dev/null; sleep 0.5
  ip netns exec a iperf3 -c $2 -t $T -O 2 $3 -J > /tmp/i.json 2>/dev/null
  python3 - "$1" <<'PY'
import json,sys
d=json.load(open('/tmp/i.json'))
if 'error' in d: print(sys.argv[1], 'ERROR', d['error']); sys.exit()
e=d['end']
r=e.get('sum_received') or e.get('sum')
print(f"{sys.argv[1]:<22} {r['bits_per_second']/1e9:6.2f} Gbit/s")
PY
}
prof() { # $1 label $2 ip
  [ -n "$PERF" ] || return
  ip netns exec b iperf3 -s -D -1 >/dev/null; sleep 0.5
  ip netns exec a iperf3 -c $2 -t 8 >/dev/null & CL=$!
  sleep 2; $PERF record -a -o /tmp/p.$1 -- sleep 4 >/dev/null 2>&1; wait $CL
  echo "== top: $1"
  $PERF report -i /tmp/p.$1 --no-children --sort symbol --stdio 2>/dev/null | grep -E "^ +[0-9]" | head -8
}
esp() { # $1 aead-name $2 keyhex
  for n in a b; do ip -n $n xfrm state flush; ip -n $n xfrm policy flush; done
  for n in a b; do
    ip -n $n xfrm state add src 192.168.77.1 dst 192.168.77.2 proto esp spi 0x101 reqid 1 mode transport aead "$1" $2 128
    ip -n $n xfrm state add src 192.168.77.2 dst 192.168.77.1 proto esp spi 0x102 reqid 1 mode transport aead "$1" $2 128
  done
  ip -n a xfrm policy add src 192.168.77.1 dst 192.168.77.2 dir out tmpl proto esp reqid 1 mode transport
  ip -n a xfrm policy add src 192.168.77.2 dst 192.168.77.1 dir in  tmpl proto esp reqid 1 mode transport
  ip -n b xfrm policy add src 192.168.77.2 dst 192.168.77.1 dir out tmpl proto esp reqid 1 mode transport
  ip -n b xfrm policy add src 192.168.77.1 dst 192.168.77.2 dir in  tmpl proto esp reqid 1 mode transport
}
K36=0x$(head -c 36 /dev/urandom | od -An -tx1 | tr -d ' \n')

echo "kernel=$(uname -r) cpus=$(nproc)"
grep -m1 Features /proc/cpuinfo
run veth-plain 192.168.77.2 ""
esp 'rfc4106(gcm(aes))' $K36
ip netns exec a ping -c1 -W2 192.168.77.2 >/dev/null && run esp-aes256gcm 192.168.77.2 ""
prof esp-aes 192.168.77.2
grep -A3 "rfc4106(gcm(aes))" /proc/crypto | grep driver | head -2
esp 'rfc7539esp(chacha20,poly1305)' $K36
ip netns exec a ping -c1 -W2 192.168.77.2 >/dev/null && run esp-chacha20poly1305 192.168.77.2 ""
prof esp-chacha 192.168.77.2
for n in a b; do ip -n $n xfrm state flush; ip -n $n xfrm policy flush; done

# 内核 WireGuard 对照（同一拓扑）
for n in a b; do wg genkey | tee /tmp/$n.key | wg pubkey > /tmp/$n.pub; ip -n $n link add wg0 type wireguard; done
ip netns exec a wg set wg0 private-key /tmp/a.key listen-port 51820 peer "$(cat /tmp/b.pub)" allowed-ips 10.9.0.0/24 endpoint 192.168.77.2:51820
ip netns exec b wg set wg0 private-key /tmp/b.key listen-port 51820 peer "$(cat /tmp/a.pub)" allowed-ips 10.9.0.0/24 endpoint 192.168.77.1:51820
ip -n a addr add 10.9.0.1/24 dev wg0; ip -n b addr add 10.9.0.2/24 dev wg0
ip -n a link set wg0 mtu 1420 up; ip -n b link set wg0 mtu 1420 up
ip netns exec a ping -c1 -W2 10.9.0.2 >/dev/null && run kernel-wg 10.9.0.2 ""
# 小包：UDP 64 字节载荷，看包率
run kernel-wg-udp64 10.9.0.2 "-u -b 0 -l 64"
for n in a b; do ip -n $n link del wg0; done
esp 'rfc4106(gcm(aes))' $K36
run esp-aes-udp64 192.168.77.2 "-u -b 0 -l 64"
esp 'rfc7539esp(chacha20,poly1305)' $K36
run esp-chacha-udp64 192.168.77.2 "-u -b 0 -l 64"
