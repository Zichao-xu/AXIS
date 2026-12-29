#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# D008 testbed on one host: containers pa (A) and pb (B), two bridges (paths 1 and 2).
# usage: lab.sh up | start BIN [AFLAGS] | cut N | heal N | loss N PCT | ping COUNT INTERVAL | down
W=/tmp/axis-lab
ex() { docker exec "$@"; }
ipof() { docker inspect -f "{{(index .NetworkSettings.Networks \"$2\").IPAddress}}" $1; }
devof() { ex $1 sh -c "ip -o -4 addr show | grep ' $2/' | awk '{print \$2}'" | head -1; }  # iface carrying address $2
case $1 in
up)
  for n in axp1 axp2; do docker network inspect $n >/dev/null 2>&1 || docker network create $n >/dev/null; done
  for c in pa pb; do
    docker inspect $c >/dev/null 2>&1 || { docker run -d --name $c --privileged --network axp1 -v $W:/w alpine:3 sleep 86400 >/dev/null; docker network connect axp2 $c; }
    ex $c apk add -q iproute2 iperf3 iputils >/dev/null 2>&1
  done
  [ -f $W/a.key ] || { ex pa /w/ps genkey /w/a.key > $W/a.pub; ex pb /w/ps genkey /w/b.key > $W/b.pub; }
  echo "B: $(ipof pb axp1) $(ipof pb axp2)  A: $(ipof pa axp1) $(ipof pa axp2)";;
start) # BIN, extra flags for A; B always on both addresses
  B1=$(ipof pb axp1); B2=$(ipof pb axp2); PA=$(cat $W/a.pub); PB=$(cat $W/b.pub); BIN=$2; shift 2
  ex pa pkill -f /w/; ex pb pkill -f /w/; sleep 0.5
  ex -d pb sh -c "/w/$BIN -k /w/b.key -K $PA=10.97.0.2/32 -l 51990 -a 10.97.0.1 -P 10.97.0.2 >/w/b.log 2>&1"
  sleep 0.3
  EPS="$B1:51990"; [ "${PATHS:-2}" = 2 ] && EPS="$B1:51990,$B2:51990"
  ex -d pa sh -c "/w/$BIN -k /w/a.key -K $PB@$EPS=10.97.0.1/32 -l 51991 -a 10.97.0.2 -P 10.97.0.1 $* >/w/a.log 2>&1"
  sleep 3; ex pa ping -c 2 -W 1 10.97.0.1 >/dev/null && echo started || echo "start: ping FAILED";;
restartb) BIN=$2; PA=$(cat $W/a.pub); ex pb pkill -f /w/; sleep 0.2
  ex -d pb sh -c "/w/$BIN -k /w/b.key -K $PA=10.97.0.2/32 -l 51990 -a 10.97.0.1 -P 10.97.0.2 >/w/b2.log 2>&1";;
cut|heal|loss) # path N on both containers
  for c in pa pb; do d=$(devof $c $(ipof $c axp$2)); ex $c tc qdisc del dev $d root 2>/dev/null
    [ $1 = cut ] && ex $c tc qdisc add dev $d root netem loss 100%
    [ $1 = loss ] && ex $c tc qdisc add dev $d root netem loss $3%
  done; true;;
ping) ex pa ping -q -c $2 -i $3 -W 1 10.97.0.1 | tail -2;;
down) docker rm -f pa pb >/dev/null; docker network rm axp1 axp2 >/dev/null;;
esac
