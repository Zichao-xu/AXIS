#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E033. Ideal pair gate, then conservative extra observations of v3.
set -eu
cd "$(dirname "$0")/../.."
pv=${1:-proverif}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
check() {
    echo "$1"
    "$pv" "$tmp/$1.pv" > "$tmp/$1.log"
    grep '^RESULT ' "$tmp/$1.log"
    test "$(awk '/^RESULT / && $2!="(but" && $2!="(even"{printf "%s",$NF}' "$tmp/$1.log")" = "$2"
}
cat > "$tmp/pair.pv" <<'PV'
free c:channel.
free pair:bitstring [private].
const a,b:bitstring.
fun gate(bitstring,bitstring,bitstring,bitstring):bitstring.
fun lookup(bitstring,bitstring,bitstring):bitstring.
event sent(bitstring).
event reply(bitstring).
query m:bitstring; event(reply(m)) ==> event(sent(m)).
query m:bitstring; inj-event(reply(m)) ==> inj-event(sent(m)).
process
  out(c,lookup(pair,a,b));
  ((! new x:bitstring; event sent(x); out(c,(x,gate(pair,a,b,x)))) |
   (! in(c,(m:bitstring,t:bitstring)); if t=gate(pair,a,b,m) then event reply(m)))
PV
check pair true.false.
sed 's/gate(pair,a,b,/gate(b,a,b,/g' "$tmp/pair.pv" > "$tmp/public.pv"
check public false.false.
# Overapproximate observations with a public signing interface for opaque
# handshake messages. The original v3 receiver checks are unchanged.
sed '/^fun extract/i\
fun gate(bitstring,bitstring,bitstring,bitstring):bitstring.\
fun lookup(bitstring,bitstring,bitstring):bitstring.
 /(! Initiator(pkA, pkB, psk, true))/i\
    out(c,(lookup(psk,pkA,pkB),lookup(psk,pkB,pkA))) |\
    (! in(c,u:bitstring); out(c,(gate(psk,pkA,pkB,u),gate(psk,pkB,pkA,u)))) |
' formal/axis_v3.pvm > "$tmp/extended.pvm"
for mode in erased retained; do
    flags=-DFS
    if [ "$mode" = retained ]; then flags="$flags -DBISCUIT_LEAK"; fi
    cc -E -x c -P -undef $flags "$tmp/extended.pvm" > "$tmp/$mode.pv"
    grep -q 'gate(psk,pkA,pkB,u)' "$tmp/$mode.pv"
    if [ "$mode" = retained ]; then check retained false.false.; else check erased true.true.; fi
done
