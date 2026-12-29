#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# restart: BIN; ping every 10 ms for 25 s, restart B's process at 2 s
cd /tmp/axis-lab; BIN=$1
sh lab.sh heal 1; sh lab.sh heal 2
PATHS=1 sh lab.sh start $BIN >/dev/null
docker exec pa sh -c "ping -c 2500 -i 0.01 -W 1 10.97.0.1 > /w/rs.out 2>&1" &
sleep 2; sh lab.sh restartb $BIN; wait
# longest gap in icmp_seq
gap=$(grep -o "icmp_seq=[0-9]*" rs.out | cut -d= -f2 | awk 'NR>1 && $1-p-1>g {g=$1-p-1} {p=$1} END {print g+0}')
r=$(grep -o "[0-9]* received" rs.out | cut -d' ' -f1)
echo "$BIN: received $r/2500, longest gap $gap pings = $((gap * 10)) ms; resets sent by B: $(grep -o 'resets sent [0-9]*' b2.log 2>/dev/null || echo '(still running)')"
