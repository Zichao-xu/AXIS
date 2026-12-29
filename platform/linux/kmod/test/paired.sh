# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# Shared by the namespace tests. Remove private files once both nodes start.
profiles=$(mktemp -d "/tmp/axis-$1.XXXXXXXX")
trap 'rm -rf "$profiles"' EXIT
mkdir "$profiles/1" "$profiles/2"
"$X" init "$profiles/1/axis0.conf" >/dev/null
"$X" init "$profiles/2/axis0.conf" >/dev/null
"$X" pair "$profiles/1/axis0.conf" "$profiles/2/axis0.conf.pub" "$profiles/link"
for i in 1 2; do
    j=$((3-i))
    f=$profiles/$i/axis0.conf
    mapfile -t fields < <("$X" pq-import "$f" "$profiles/$j/axis0.conf.pub" "$profiles/link")
    [ "${#fields[@]}" = 3 ] || exit 1
    cat >>"$f" <<PROFILE
Address = 10.77.0.$i/32
ListenPort = 5100$i
[Peer]
PublicKey = ${fields[0]}
PQPeer = ${fields[1]}${fields[2]}
Endpoint = 192.0.2.$j:5100$j
AllowedIPs = 10.77.0.$j/32
PersistentKeepalive = 25
PROFILE
    "$X" check "$f"
done
mkdir -p /run/axis
start='mount -t tmpfs tmpfs /run/axis && exec "$@"'
