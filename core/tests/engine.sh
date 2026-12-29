#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
set -eu
engine=$1
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
"$2" generate "$d"
for i in 1 2; do
    { cat "$d/node$i"; echo '[Peer]'; cat "$d/peer$i$((3-i))"; } >"$d/$i"
    "$2" check "$d/$i"
done
test "$(tail -1 "$d/peer12")" = "$(tail -1 "$d/peer21")"
test "$(tail -1 "$d/peer12")" != "$(tail -1 "$d/peer13")"
key=$(cat "$d/node1")
printf '[Interface]\nPrivateKey = %s\nDataPath = userspace configured\n\n' "$key" | "$2" controller
if printf '[Interface]\nPrivateKey = %s\n[Peer]\n\n' "$key" | "$2" controller; then exit 1; fi
if printf '[Interface]\nPrivateKey = %s\nDataPath = userspace unknown\n\n' "$key" | "$2" controller; then exit 1; fi
# A refused interface names the line, never its text.
bad() { # line, input
    if printf "$2" | "$engine" -f - 2>"$d/err"; then exit 1; fi
    grep -q "line $1:" "$d/err"
    if grep -q "$key" "$d/err"; then exit 1; fi
}
bad 2 '[Interface]\nPrivateKey = zz\n\n'
bad 3 "[Interface]\nPrivateKey = $key\nUnknown = 1\n\n"
bad 3 "[Interface]\nPrivateKey = $key\nPrivateKey = $key\n\n"
bad 2 "[Interface]\nPrivateKey = $key\n"
bad 2 '[Interface]\n\n'
for cmd in init genkey check -f; do
    if "$1" "$cmd" "$d/new" 2>/dev/null; then exit 1; fi
    test ! -e "$d/new"
done
if "$1" -f "$d/1" 2>/dev/null; then exit 1; fi
echo "engine: controller and fixture isolation passed"
