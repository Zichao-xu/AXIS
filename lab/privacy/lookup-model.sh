#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E034. Two fresh public transcripts, same vs different pair, passive observer.
set -eu
cd "$(dirname "$0")/../.."
pv=${1:-proverif}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/views.pvm" <<'PV'
free c:channel.
const first,second:bitstring.
fun mac(bitstring,bitstring):bitstring.
fun loc(bitstring,bitstring):bitstring.
fun filter(bitstring,bitstring):bitstring.
process
 new k:bitstring; new other:bitstring;
 new x:bitstring; new y:bitstring;
 let next=choice[k,other] in
 let a=mac(k,x) in let b=mac(next,y) in
#if CASE == 0
 out(c,(x,a,y,b))
#elif CASE == 1
 out(c,(x,a,loc(k,first),y,b,loc(next,first)))
#elif CASE == 2
 out(c,(x,a,filter(k,a),y,b,filter(next,b)))
#elif CASE == 3
 let u=loc(k,first) in let v=loc(next,choice[second,first]) in
 out(c,(x,mac(k,(x,u)),u,y,mac(next,(y,v)),v))
#elif CASE == 4
 let u=loc(k,first) in let v=loc(next,first) in
 out(c,(x,mac(k,(x,u)),u,y,mac(next,(y,v)),v))
#else
 out(c,(x,a,filter(k,a),x,mac(next,x),filter(next,mac(next,x))))
#endif
PV
for caseid in 0 1 2 3 4 5; do
    cc -E -x c -P -undef -DCASE=$caseid "$tmp/views.pvm" > "$tmp/view.pv"
    "$pv" "$tmp/view.pv" > "$tmp/log"
    echo "case=$caseid"
    grep '^RESULT ' "$tmp/log"
    case "$caseid" in
        0|2|3) grep -qx "RESULT Observational equivalence is true." "$tmp/log" ;;
        *) grep -qx "RESULT Observational equivalence cannot be proved." "$tmp/log" ;;
    esac
done
# Secrecy only. Expose even more public outputs than a passive observer gets.
sed '/^fun extract/i\
fun authView(bitstring,bitstring):bitstring.\
fun hint(bitstring,bitstring):bitstring.\
fun slot(bitstring,bitstring):bitstring.
 /(! Initiator(pkA, pkB, psk, true))/i\
    (! in(c,u:bitstring); out(c,(authView(psk,u),hint(psk,u),slot(psk,u)))) |
' formal/axis_v3.pvm > "$tmp/extended.pvm"
for mode in erased retained; do
    flags=-DFS
    if [ "$mode" = retained ]; then flags="$flags -DBISCUIT_LEAK"; fi
    cc -E -x c -P -undef $flags "$tmp/extended.pvm" > "$tmp/$mode.pv"
    grep -q 'hint(psk,u)' "$tmp/$mode.pv"
    "$pv" "$tmp/$mode.pv" > "$tmp/log"
    echo "$mode"
    grep '^RESULT ' "$tmp/log"
    expected=true.true.
    if [ "$mode" = retained ]; then expected=false.false.; fi
    test "$(awk '/^RESULT /{printf "%s",$NF}' "$tmp/log")" = "$expected"
done
