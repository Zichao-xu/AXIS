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
    # v3, then the current wire: admission and the sealed receipt change no outcome.
    for wire in v3 e047; do
        def=
        if [ $wire = e047 ]; then def=-DE047; fi
        cc -E -x c -P -undef $def "$@" axis_v3.pvm > "$tmp/$name.pv"
        "$pv" "$tmp/$name.pv" > "$tmp/$name.log" || { cat "$tmp/$name.log"; exit 1; }
        echo "$name $wire"
        grep '^RESULT ' "$tmp/$name.log"
        actual=$(awk '/^RESULT /{printf "%s", $NF}' "$tmp/$name.log")
        test "$actual" = "$expected"
    done
}
check base true.true.
check forward_secrecy true.true. -DFS
check responder true. -DAUTH -DNO_SECRECY -DQ=1
check initiator true. -DAUTH -DNO_SECRECY -DQ=2
check early_data false.true. -DFS -DEARLY_DATA
check stolen_state false.false. -DFS -DBISCUIT_LEAK
check broken_kem false.false. -DKEM_BROKEN

# What a passive observer can link in E047 (E037, E046). The other cases are negative controls.
view() {
    cc -E -P -x c -undef "-D$1" e047_views.pvm > "$tmp/$1.pv"
    "$pv" "$tmp/$1.pv" > "$tmp/$1.log" || { cat "$tmp/$1.log"; exit 1; }
    printf '%s ' "$1"
    grep '^RESULT ' "$tmp/$1.log"
    grep -Fqx "RESULT Observational equivalence $2." "$tmp/$1.log"
    if [ "$2" != "is true" ]; then grep -Fqx 'A trace has been found.' "$tmp/$1.log"; fi
}
for case in NUMBER PAIR_RELEASE FILLED_FIELD SCOPED_FLIGHT SLOT; do view $case "is true"; done
for case in LOCAL_RELEASE PLAIN_NUMBER EMPTY_FIELD COMPACT CACHE_FLIGHT COOKIE_RELEASE PLAIN_SLOT; do view $case "cannot be proved"; done
