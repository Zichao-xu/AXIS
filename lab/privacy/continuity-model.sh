#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E046/E047. Test passive disclosures and the E037 proof with an opaque number.
set -eu
cd "$(dirname "$0")/../.."
pv=${1:-proverif}
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
# Reuse the exact E037 admission and sealed-slot transformation.
sed '/^sh "\$tmp\/run.sh"/,$d' lab/privacy/biscuit-model.sh >"$tmp/generate"
# The producer normally uses paths relative to its own script.
sed '1,/^sed .*formal\/run.sh/d' "$tmp/generate" >"$tmp/generator"
. "$tmp/generator"
sed '
/^fun aenc/i\
fun encKey(bitstring):bitstring.\
fun numKey(bitstring):bitstring.\
fun hide(bitstring,bitstring,bitstring):bitstring.\
reduc forall k:bitstring,x:bitstring,n:bitstring; reveal(k,x,hide(k,x,n))=n.
s/let bis = (no, aenc(bkey, (ck3,slot), (no, sidr, sidi))) in/let box = aenc(encKey(bkey), (ck3,slot), (no,sidr,sidi)) in\
  let bis = (hide(numKey(bkey),box,no),box) in/
s/let (no: bitstring, box: bitstring) = bis in/let (field:bitstring,box:bitstring) = bis in\
  let no = reveal(numKey(bkey),box,field) in/
s/adec(bkey, box/adec(encKey(bkey), box/
' "$tmp/axis_v3.pvm" >"$tmp/new"
grep -q 'let bis = (hide' "$tmp/new"
grep -q 'let no = reveal' "$tmp/new"
mv "$tmp/new" "$tmp/axis_v3.pvm"
cp formal/run.sh "$tmp/run.sh"
sh "$tmp/run.sh" "$pv"

cat >"$tmp/views.pvm" <<'PV'
free c:channel.
const zero,one,two,shortform,longform,normal,retry:bitstring.
fun hide(bitstring,bitstring,bitstring):bitstring.
reduc forall k:bitstring,x:bitstring,n:bitstring; reveal(k,x,hide(k,x,n))=n.
fun tag(bitstring,bitstring):bitstring.
process
 new localkey:bitstring; new pair:bitstring; new cookie:bitstring;
 new x:bitstring; new y:bitstring; new pad:bitstring;
#if CASE <= 3
 let n=choice[one,two] in
 out(c,(x,hide(localkey,x,zero),y,hide(localkey,y,n)))
#if CASE == 1
 ; out(c,pair)
#elif CASE == 2
 ; out(c,localkey)
#elif CASE == 3
 ; out(c,n)
#endif
#else
#if CASE == 4
 let f=choice[zero,tag(cookie,x)] in
#else
 let f=choice[pad,tag(cookie,x)] in
#endif
 out(c,(x,f,tag(pair,(x,f))))
#if CASE == 6
 ; out(c,choice[shortform,longform])
#elif CASE == 7
 ; out(c,choice[retry,normal])
#elif CASE == 8
 ; out(c,retry)
#elif CASE == 9
 ; out(c,cookie)
#endif
#endif
PV
i=0
for name in number pair_release local_release plain_number empty_field filled_field compact cache_flight scoped_flight cookie_release; do
    cc -E -P -x c -undef -DCASE=$i "$tmp/views.pvm" >"$tmp/views.pv"
    "$pv" "$tmp/views.pv" >"$tmp/result" || { cat "$tmp/result"; exit 1; }
    printf '%s ' "$name"
    grep '^RESULT ' "$tmp/result"
    case "$i" in
        0|1|5|8) grep -Fqx 'RESULT Observational equivalence is true.' "$tmp/result";;
        *) grep -Fqx 'RESULT Observational equivalence cannot be proved.' "$tmp/result"
           grep -Fqx 'A trace has been found.' "$tmp/result";;
    esac
    i=$((i+1))
done
