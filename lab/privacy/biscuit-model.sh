#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E037. Model an immutable slot as its peer identity. No cookie or lifecycle model.
set -eu
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed 's:> "$tmp/$name.log":> "$tmp/$name.log" || { cat "$tmp/$name.log"; exit 1; }:' formal/run.sh > "$tmp/run.sh"
sed '
/^fun hash/i\
fun pairgate(bitstring,bitstring,bitstring,bitstring):bitstring.
s/out(c, (tag1, sidi, EK));/out(c, (tag1, sidi, EK, pairgate(pair,pkI,pkR,(tag1,sidi,EK))));/
s/in(c, (=tag1, sidi: bitstring, EK: bitstring));/in(c, (=tag1, sidi: bitstring, EK: bitstring, gate:bitstring));\
  get peers(=pkR, slot, key) suchthat gate = pairgate(key,slot,pkR,(tag1,sidi,EK)) in/
s/aenc(bkey, ck3,/aenc(bkey, (ck3,slot),/
s/let ck3 = adec/let (ck3:bitstring,pkI:bitstring) = adec/
s/get peers(=pkR, pkI, pair)/get peers(=pkR, =pkI, pair)/
s/out(c, (tag3, sidi, sidr, bis, auth));/out(c, (tag3, sidi, sidr, bis, auth, pairgate(pair,pkI,pkR,(tag3,sidi,sidr,bis,auth))));/
s/bis: bitstring, auth: bitstring));/bis: bitstring, auth: bitstring, outer:bitstring));/
 /get peers(=pkR, =pkI, pair) in/a\
  if outer = pairgate(pair,pkI,pkR,(tag3,sidi,sidr,bis,auth)) then
' formal/axis_v3.pvm > "$tmp/axis_v3.pvm"
grep -q 'aenc(bkey, (ck3,slot)' "$tmp/axis_v3.pvm"
grep -q 'if outer = pairgate' "$tmp/axis_v3.pvm"
sh "$tmp/run.sh" "${1:-proverif}"
# Isolate the extra reference in two fresh encrypted receipts.
cat > "$tmp/views.pvm" <<'PV'
free c:channel.
fun seal(bitstring, bitstring, bitstring):bitstring.
reduc forall k:bitstring, m:bitstring, n:bitstring; openbox(k,seal(k,m,n),n)=m.
const a,b:bitstring.
process
 new key:bitstring; new x:bitstring; new y:bitstring;
 new first:bitstring; new second:bitstring;
 let next=choice[a,b] in
 out(c,(first,seal(key,(x,a),first),second,seal(key,(y,next),second)))
#ifdef CLEAR
 ; out(c,(a,next))
#endif
PV
for mode in SEALED CLEAR; do
    cc -E -x c -P -undef -D"$mode" "$tmp/views.pvm" > "$tmp/view.pv"
    "${1:-proverif}" "$tmp/view.pv" > "$tmp/view.log"
    echo "$mode"
    grep '^RESULT ' "$tmp/view.log"
    case "$mode" in
        SEALED) grep -q '^RESULT Observational equivalence is true' "$tmp/view.log";;
        CLEAR) grep -q '^RESULT Observational equivalence cannot be proved' "$tmp/view.log";;
    esac
done
