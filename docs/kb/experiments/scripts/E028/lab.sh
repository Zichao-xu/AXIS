#!/bin/bash
# Run from the repository root in a disposable, otherwise idle four-CPU VM.
set -euo pipefail
lab=$(realpath "$(dirname "$0")")
experiment=$lab
if (( $# > 2 )) || [[ $# == 2 && $2 != --balance ]]; then exit 2; fi
options=()
if [[ ${1:-} == --placement || ${1:-} == --fixed ]]; then
    experiment=$lab/../E029
    options=("$1")
elif [[ $# != 0 ]]; then
    exit 2
fi
k=$PWD/platform/linux/kmod
test "$(cat /sys/devices/system/cpu/possible)" = 0-3
test -x core/build/axis-tun
test ! -e /sys/module/axis
test -z "$(sudo ip netns)"
for f in /tmp/km{a,b}.{key,log}; do
    [[ ! -e $f && ! -L $f ]] || exit 1
done
out=$(mktemp -d)
echo "Saving measurements in $out"
make -C "$k"
patch -F0 -d "$k/build" -p1 <"$experiment/lab.patch"
if [[ ${2:-} == --balance && $experiment != "$lab" ]]; then
    patch -F0 -d "$k/build" -p1 <"$lab/../E030/balance.patch"
fi
make -C "/lib/modules/$(uname -r)/build" M="$k/build" modules

down() {
    sudo bash "$k/test/kmode-netns.sh" down
    sudo rm -f /tmp/km{a,b}.{key,log}
}
cleanup() {
    down
    if [[ -d /sys/module/axis ]]; then sudo rmmod axis; fi
}
trap cleanup EXIT
sudo env MODE_B=kernel bash -c 'umask 077; cd platform/linux/kmod; bash test/kmode-netns.sh'
for i in a b; do
    sudo ip -n "km$i" link set axis0 mtu 1420
    sudo ip netns exec "km$i" sh -c "echo c >/sys/class/net/v$i/queues/rx-0/rps_cpus"
done
if [[ ${1:-} == --fixed ]]; then
    sudo ip netns exec kma python3 -B "$lab/run.py" --fixed >"$out/fixed.jsonl"
    python3 "$experiment/report.py" "$out" --fixed
    exit
fi
for script in run small; do
    name=$script
    if [[ $script == run ]]; then name=rows; fi
    sudo ip netns exec kma python3 -B "$lab/$script.py" "${options[@]}" >"$out/$name.jsonl"
done
down
for outer in 4 6; do
    sudo env OUTER="$outer" CHECK="$lab/integrity.py" bash "$lab/verify.sh" >"$out/verify$outer.log"
    test "$(grep -c '^pass ' "$out/verify$outer.log")" = 24
done
python3 "$experiment/report.py" "$out"
