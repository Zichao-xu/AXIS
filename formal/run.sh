#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Each negative control must produce an attack.
set -eu
pv=${1:-proverif}
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
check() {
    name=$1 expected=$2
    shift 2
    cc -E -x c -P -undef "$@" axis_v3.pvm > "$tmp/$name.pv"
    "$pv" "$tmp/$name.pv" > "$tmp/$name.log"
    echo "$name"
    grep '^RESULT ' "$tmp/$name.log"
    actual=$(awk '/^RESULT /{printf "%s", $NF}' "$tmp/$name.log")
    test "$actual" = "$expected"
}
check base true.true.
check forward_secrecy true.true. -DFS
check responder true. -DAUTH -DNO_SECRECY -DQ=1
check initiator true. -DAUTH -DNO_SECRECY -DQ=2
check early_data false.true. -DFS -DEARLY_DATA
check stolen_state false.false. -DFS -DBISCUIT_LEAK
check broken_kem false.false. -DKEM_BROKEN
