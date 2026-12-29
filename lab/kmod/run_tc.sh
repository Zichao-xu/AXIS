# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# usage: sh run_tc.sh <mode> <drv> [num_mb]
cd /tmp/axis-lab
busy() { awk '/^cpu /{print $2+$3+$4+$7+$8+$9, $2+$3+$4+$5+$6+$7+$8+$9}' /proc/stat; }
irq() { awk '/crypto/{s+=$2+$3+$4+$5} END{print s+0}' /proc/interrupts; }
set -- $1 $2 ${3:-8}
b0=$(busy); i0=$(irq); t0=$(date +%s)
dmesg -c > /dev/null
insmod ./axis_tcrypt.ko mode=$1 sec=1 drv=$2 num_mb=$3 2>/dev/null
b1=$(busy); i1=$(irq); t1=$(date +%s)
dmesg | grep -v "^$" | sed 's/^\[[^]]*\] //'
echo "$b0 $b1" | awk '{printf "system busy cores avg: %.2f of 4\n", 4*($3-$1)/($4-$2)}'
echo "crypto irqs: $((i1-i0)), wall $((t1-t0)) s"
uptime
