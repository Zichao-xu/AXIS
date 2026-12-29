#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Run on an idle Mac with the test kext loaded. No DNS or default route changes.
set -eu
[ "$(id -u)" = 0 ] && [ "$(uname)" = Darwin ]
x=$(realpath "${1:?pass core/build/fixture}")
src=$(dirname "$0")/sizes.c
umask 077
tmp=$(mktemp -d)
pids=
cleanup() {
    for p in $pids; do kill "$p" 2>/dev/null || :; done
    wait
    rm -rf "$tmp"
}
trap cleanup EXIT
cc -Wall -Wextra -Werror "$src" -o "$tmp/sizes"
cd "$tmp"
"$x" generate .
for i in 1 2; do
    j=$((3-i))
    cp "node$i" "$i.conf"
    cat >> "$i.conf" <<CONF
Table = off
DataPath = kernel
ListenPort = 5248$i
[Peer]
$(cat "peer$i$j")
Endpoint = 127.0.0.1:5248$j
AllowedIPs = 192.0.2.0/24,198.51.100.0/24
PersistentKeepalive = 1
CONF
    "$x" -f "$PWD/$i.conf" >"$i.log" 2>&1 &
    pids="$pids $!"
    sleep 1
    dev=$(awk '/on the kernel data path/{print $2}' "$i.log")
    [ -n "$dev" ] || { cat "$i.log"; exit 1; }
    if [ "$i" = 1 ]; then net=192.0.2; sender=$dev; else net=198.51.100; fi
    ifconfig "$dev" inet "$net.1" "$net.2" netmask 255.255.255.255 up
done
[ "$(route -n get 192.0.2.2 | awk '/interface:/{print $2}')" = "$sender" ]
tcpdump -lni "droptap,$dev" -k A > drops 2>capture &
watch=$!
pids="$pids $watch"
sleep 1
grep -q 'listening on' capture || { cat capture; exit 1; }
./sizes "$sender" "$dev"
kill -INT "$watch"
wait "$watch"
grep -q '^0 packets dropped by kernel' capture || { cat capture; exit 1; }
drops=$(grep -c "($dev, .*DROP_REASON_DLIL_NO_PROTO" drops || :)
echo "DLIL protocol drops: $drops"
[ "$drops" = 0 ]
