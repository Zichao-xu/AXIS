#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E030. Check a single-use grant, a rollback control and v3 secrecy.
set -eu
cd "$(dirname "$0")/../.."
pv=${1:-proverif}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
check() {
    echo "$1"
    "$pv" "$tmp/$1.pv" > "$tmp/$1.log"
    grep '^RESULT ' "$tmp/$1.log"
    test "$(awk '/^RESULT / && $2!="(but"{printf "%s",$NF}' "$tmp/$1.log")" = "$2"
}
cp lab/privacy/ticket.pv "$tmp/once.pv"
check once true.false.
# Model loss of the spent marker by allowing repeated redemption.
sed 's/^   in(net/   ! in(net/' lab/privacy/ticket.pv > "$tmp/rollback.pv"
check rollback false.false.
# Give the adversary the generation. No grant secrecy is required.
sed '/^fun extract/i\
const generation: bitstring.\
fun redeem(bitstring,bitstring,bitstring,bitstring,bitstring): bitstring.
 /if honest then out(c, aenc(Tir, secretAB/ c\
   if honest then let payload = aenc(Tir, secretAB, (tagd, sidr)) in out(c, (payload, redeem(pair,pkI,pkR,generation,payload)))
' formal/axis_v3.pvm > "$tmp/wrapped.pvm"
for mode in erased retained; do
    flags=-DFS
    if [ "$mode" = retained ]; then flags="$flags -DBISCUIT_LEAK"; fi
    cc -E -x c -P -undef $flags "$tmp/wrapped.pvm" > "$tmp/$mode.pv"
    grep -q 'redeem(pair,' "$tmp/$mode.pv"
    if [ "$mode" = retained ]; then check retained false.false.; else check erased true.true.; fi
done
