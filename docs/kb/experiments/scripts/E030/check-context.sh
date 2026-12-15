#!/bin/bash
# Disposable guest only. No counters or mode switches in this build.
set -euo pipefail
lab=$(realpath "$(dirname "$0")")
test -x core/build/axis-tun
test ! -e /sys/module/axis
test -z "$(sudo ip netns)"
cd platform/linux/kmod
make
patch -F0 -p1 -d build <"$lab/context-only.patch"
make -C "/lib/modules/$(uname -r)/build" M="$PWD/build" modules
sudo modprobe udp_tunnel
sudo modprobe ip6_udp_tunnel
sudo insmod build/axis.ko
trap 'sudo rmmod axis' EXIT
test ! -e /sys/module/axis/parameters/mode
for outer in 4 6; do
    sudo env OUTER="$outer" BENCH=1 bash test/dual-stack.sh
done
