#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E016 on one Linux 6.2+ host: two privileged containers a (inner sender) and b (inner receiver) on one bridge.
# Copy main/uso (+ -prof builds) axis-tun and E016-udpb.c (static x86) to /tmp/axis-lab as udpb. GSO=1: sender uses UDP GSO.
# BINB: receiver binary if it differs (checksum cross-check).
# usage: E016-run.sh BIN SIZE PPS FLOWS [SECS]
set -u
W=/tmp/axis-lab; BIN=$1; SIZE=$2; PPS=$3; FLOWS=$4; T=${5:-5}
ensure() {
  docker network inspect axisbench >/dev/null 2>&1 || docker network create axisbench >/dev/null
  for c in axa axb; do
    docker inspect $c >/dev/null 2>&1 || docker run -d --name $c --privileged --network axisbench -v $W:/w alpine:3 sleep 86400 >/dev/null
  done
}
ensure
BIP=$(docker inspect -f '{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}' axb)
[ -f $W/a.key ] || { docker exec axa /w/main genkey /w/a.key >$W/a.pub; docker exec axb /w/main genkey /w/b.key >$W/b.pub; }
PA=$(cat $W/a.pub); PB=$(cat $W/b.pub)
docker exec axa pkill -f /w/ 2>/dev/null; docker exec axb pkill -f /w/ 2>/dev/null; sleep 0.3
docker exec -d axb sh -c "/w/${BINB:-$BIN} -k /w/b.key -K $PA=10.97.0.2/32 -l 51990 -a 10.97.0.1 -P 10.97.0.2 -j 1 -c 0 >/w/b.log 2>&1"
sleep 0.3
docker exec -d axa sh -c "/w/$BIN -k /w/a.key -K $PB@$BIP:51990=10.97.0.1/32 -l 51991 -a 10.97.0.2 -P 10.97.0.1 -j 1 -c 0 >/w/a.log 2>&1"
sleep 1
docker exec axa ping -c 2 -W 1 10.97.0.1 >/dev/null || echo "ping FAILED"
docker exec -d axb sh -c "/w/udpb sink 5001 $((T + 2)) >/w/sink.out"
sleep 0.3
SEND=$(docker exec -e GSO=${GSO:-} axa /w/udpb send 10.97.0.1 5001 $SIZE $PPS $T $FLOWS)
sleep 2.2
docker exec axa pkill -f /w/$BIN; docker exec axb pkill -f /w/${BINB:-$BIN}; sleep 0.5
echo "$BIN ${SIZE}B pps=$PPS flows=$FLOWS | $SEND | $(cat $W/sink.out)"
grep -h "offload" $W/b.log | sed 's/.*tun offload/  b: tun offload/;s/, udp gro.*//' | head -1
grep -h "^prof" $W/b.log | sed 's/^/  b /'
grep -h "rejected\|rx " $W/b.log | tail -2 | sed 's/^/  b /'
