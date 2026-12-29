#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Passive, public previous receipt tags. Fresh tags, one use. No cache timing.
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat >"$tmp/input.pvm" <<'PV'
free c:channel.
fun prediction(bitstring):bitstring.
fun aes(bitstring,bitstring):bitstring.
reduc forall k:bitstring,m:bitstring; decrypt(k,aes(k,m))=m.
fun mac(bitstring,bitstring):bitstring.
fun hint(bitstring,bitstring):bitstring.
process
 new a:bitstring; new b:bitstring;
 new x:bitstring; new y:bitstring;
 new r:bitstring; new s:bitstring; new random:bitstring;
 let one=aes(prediction(a),r) in
#if CASE == 1
 let k=choice[a,b] in
 let two=aes(prediction(k),s) in
#elif CASE == 2
 let k=a in
 let two=choice[aes(prediction(k),s),random] in
#else
 let k=a in
 let two=choice[one,aes(prediction(k),s)] in
#endif
 let first=mac(a,(x,one)) in
 let second=mac(k,(y,two)) in
 out(c,(r,s,x,one,first,hint(a,first),y,two,second,hint(k,second)))
PV
for i in 1 2 3; do
    cc -E -x c -P -undef -DCASE=$i "$tmp/input.pvm" >"$tmp/input.pv"
    "${1:-proverif}" "$tmp/input.pv" >"$tmp/output"
    echo "case=$i"
    grep '^RESULT ' "$tmp/output"
    if [ "$i" = 3 ]; then
        grep -q '^RESULT Observational equivalence cannot be proved' "$tmp/output"
    else
        grep -q '^RESULT Observational equivalence is true' "$tmp/output"
    fi
done
