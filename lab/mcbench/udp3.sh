# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
cd /root/axis-mc && gcc -O2 -pthread -o udpbench lab/mcbench/udpbench.c || exit 1
run() { ip netns exec axb ./udpbench recv -l 9000 -t 7 $1 & sleep 0.5
  ip netns exec axa ./udpbench send -d 10.88.0.2 -l 9000 -t 7 $2; wait; }
run "-P 1 -R 1 -g" "-P 1 -S 12"
run "-P 1 -R 1"    "-P 1 -S 12"
run "-P 4 -R 1 -g" "-P 4 -S 12"
run "-P 4 -R 1"    "-P 4 -S 12"
