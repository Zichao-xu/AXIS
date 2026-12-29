#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# loss: BIN SIZE PATHS [AFLAGS]; 5 % loss each way on path 1, 2000 pings every 10 ms
cd /tmp/axis-lab; BIN=$1; SZ=$2; P=$3; shift 3
sh lab.sh heal 1; sh lab.sh heal 2
PATHS=$P sh lab.sh start $BIN "$@" >/dev/null
sh lab.sh loss 1 5
echo "$BIN ${SZ}B paths=$P flags='$*': $(docker exec pa ping -q -c 2000 -i 0.01 -s $SZ -W 1 10.97.0.1 | grep -o '[0-9.]*% packet loss')"
sh lab.sh heal 1
