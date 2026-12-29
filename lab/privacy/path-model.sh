#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E031. Isolate address authorization from origin freshness.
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
cat > "$tmp/path.pv" <<'PV'
free net:channel.
free pair:bitstring [private].
const route,alternative:bitstring.
fun bindPath(bitstring,bitstring,bitstring):bitstring.
event sent(bitstring,bitstring).
event reply(bitstring,bitstring).
query m:bitstring,r:bitstring; event(reply(m,r)) ==> event(sent(m,r)).
query m:bitstring,r:bitstring; inj-event(reply(m,r)) ==> inj-event(sent(m,r)).
process
 (! new msg:bitstring; event sent(msg,route);
    out(net,(msg,route,bindPath(pair,route,msg)))) |
 (! in(net,(m:bitstring,r:bitstring,tag:bitstring));
    if tag=bindPath(pair,r,m) then event reply(m,r))
PV
check path true.false.
sed 's/tag=bindPath(pair,r,m)/tag=bindPath(pair,route,m)/' "$tmp/path.pv" > "$tmp/unbound.pv"
check unbound false.false.
# Additional public observations. Preserve all original v3 inputs/outputs.
sed '/^fun extract/i\
const route: bitstring.\
fun bound(bitstring,bitstring,bitstring,bitstring,bitstring): bitstring.
 /out(c, (tag1, sidi, EK));/a\
  out(c,bound(pair,pkI,pkR,route,(tag1,sidi,EK)));
 /out(c, (tag3, sidi, sidr, bis, auth));/a\
  out(c,bound(pair,pkI,pkR,route,(tag3,sidi,sidr,bis,auth)));
' formal/axis_v3.pvm > "$tmp/extended.pvm"
for mode in erased retained; do
    flags=-DFS
    if [ "$mode" = retained ]; then flags="$flags -DBISCUIT_LEAK"; fi
    cc -E -x c -P -undef $flags "$tmp/extended.pvm" > "$tmp/$mode.pv"
    test "$(grep -c 'out(c,bound(pair' "$tmp/$mode.pv")" = 2
    if [ "$mode" = retained ]; then check retained false.false.; else check erased true.true.; fi
done
