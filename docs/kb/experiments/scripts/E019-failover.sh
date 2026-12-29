#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# failover: BIN SIZE [AFLAGS]; ping every 10 ms for 8 s, cut path 1 at 2 s
cd /tmp/axis-lab; BIN=$1; SZ=$2; shift 2
sh lab.sh heal 1; sh lab.sh heal 2
sh lab.sh start $BIN "$@" >/dev/null
docker exec pa sh -c "ping -q -c 800 -i 0.01 -s $SZ -W 1 10.97.0.1 > /w/fo.out 2>&1" &
sleep 2; sh lab.sh cut 1; sleep 7; wait
r=$(grep -o "[0-9]* received" fo.out | cut -d' ' -f1)
echo "$BIN ${SZ}B flags='$*': received $r/800, lost $((800 - r)) = $(( (800 - r) * 10 )) ms outage"
grep -h "path to" a.log b.log | sed 's/^/   /'
sh lab.sh heal 1
