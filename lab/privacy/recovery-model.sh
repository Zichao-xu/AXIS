#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E029. Extend the checked-out v3 model in a temporary directory.
set -eu
cd "$(dirname "$0")/../.."
pv=${1:-proverif}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# An abstract separate MAC of the already public encrypted packet.
sed '/^fun extract/i\
fun recover(bitstring,bitstring,bitstring,bitstring,bitstring): bitstring.
 /if honest then out(c, aenc(Tir, secretAB/ c\
   if honest then new stamp: bitstring; let payload = aenc(Tir, secretAB, (tagd, sidr)) in out(c, (payload, stamp, recover(pair,pkI,pkR,stamp,payload)))
' formal/axis_v3.pvm > "$tmp/wrapped.pvm"
run() {
    name=$1
    expected=$2
    shift 2
    "$pv" "$tmp/$name.pv" > "$tmp/$name.log"
    echo "$name"
    grep '^RESULT ' "$tmp/$name.log"
    test "$(awk '/^RESULT / && $2!="(but"{printf "%s",$NF}' "$tmp/$name.log")" = "$expected"
}
for mode in normal leak; do
    flags=-DFS
    if [ "$mode" = leak ]; then flags="$flags -DBISCUIT_LEAK"; fi
    cc -E -x c -P -undef $flags "$tmp/wrapped.pvm" > "$tmp/$mode.pv"
    grep -q 'recover(pair,' "$tmp/$mode.pv"
    if [ "$mode" = leak ]; then run leak false.false.; else run normal true.true.; fi
done
cat > "$tmp/origin.pv" <<'PV'
free c: channel.
free pair: bitstring [private].
const a,b: bitstring.
fun recover(bitstring,bitstring,bitstring,bitstring,bitstring): bitstring.
event sent(bitstring,bitstring).
event replied(bitstring,bitstring).
query t:bitstring,x:bitstring; event(replied(t,x)) ==> event(sent(t,x)).
query t:bitstring,x:bitstring; inj-event(replied(t,x)) ==> inj-event(sent(t,x)).
process
  (! new t:bitstring; new x:bitstring; event sent(t,x);
     out(c,(t,x,recover(pair,a,b,t,x)))) |
  (! in(c,(u:bitstring,y:bitstring,z:bitstring));
     if z=recover(pair,a,b,u,y) then event replied(u,y))
PV
run origin true.false.
