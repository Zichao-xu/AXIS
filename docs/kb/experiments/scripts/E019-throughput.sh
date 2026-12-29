#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# throughput: BIN PATHS [DELAY2_MS]; iperf3 TCP A->B 5 s, 4 streams and 1 stream
cd /tmp/axis-lab; BIN=$1; P=$2; D=${3:-0}
sh lab.sh heal 1; sh lab.sh heal 2
if [ $D != 0 ]; then for c in pa pb; do d=$(docker exec $c sh -c "ip -o -4 addr show | grep ' 172.23.' | awk '{print \$2}'"); docker exec $c tc qdisc add dev $d root netem delay ${D}ms; done; fi
PATHS=$P sh lab.sh start $BIN >/dev/null
docker exec -d pb iperf3 -s -1 -B 10.97.0.1; sleep 0.5
a=$(docker exec pa iperf3 -c 10.97.0.1 -t 5 -P 4 | grep -E "SUM.*sender" | awk '{print $6, $7, "retr", $9}')
docker exec -d pb iperf3 -s -1 -B 10.97.0.1; sleep 0.5
b=$(docker exec pa iperf3 -c 10.97.0.1 -t 5 | grep -E "sender" | awk '{print $7, $8, "retr", $9}')
echo "$BIN paths=$P delay2=${D}ms: P4 $a | P1 $b"
sh lab.sh heal 2
