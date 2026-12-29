#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# E042. Passive views only. No private inputs from outside the model.
set -eu
pv=${1:-proverif}
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
cat >"$tmp/view.pvm" <<'PV'
free c:channel.
const a,b:bitstring.
fun tagged(bitstring,bitstring):bitstring.
fun sealed(bitstring,bitstring,bitstring):bitstring.
reduc forall k:bitstring,n:bitstring,m:bitstring; unseal(k,n,sealed(k,n,m))=m.
process
 new pair:bitstring; new other:bitstring; new localkey:bitstring;
 new x:bitstring; new y:bitstring;
#if MODE == 1
 let second=choice[pair,other] in
 out(c,(x,tagged(pair,x),y,tagged(second,y)))
#else
 let label=choice[a,b] in
#if MODE == 2
 let key=pair in
#else
 let key=localkey in
#endif
 out(c,(x,sealed(key,x,a),y,sealed(key,y,label)))
#endif
#if RELEASE == 1
 ; out(c,pair)
#elif RELEASE == 2
 ; out(c,localkey)
#endif
PV
check() {
    cc -E -x c -P -undef -DMODE="$1" -DRELEASE="$2" "$tmp/view.pvm" >"$tmp/view.pv"
    "$pv" "$tmp/view.pv" >"$tmp/result" || { cat "$tmp/result"; exit 1; }
    printf '%s %s ' "$3" "$4"
    grep '^RESULT ' "$tmp/result"
    grep -Fq "RESULT Observational equivalence $5." "$tmp/result"
    if [ "$5" = "cannot be proved" ]; then
        grep -Fx "A trace has been found." "$tmp/result"
    fi
}
for mode in 1 2 3; do
    case $mode in 1) item=pair_proof;; 2) item=pair_sealed_label;; 3) item=local_sealed_label;; esac
    check "$mode" 0 "$item" intact 'is true'
    if [ "$mode" = 3 ]; then
        check 3 1 "$item" pair_disclosed 'is true'
        check 3 2 "$item" local_disclosed 'cannot be proved'
    else
        check "$mode" 1 "$item" pair_disclosed 'cannot be proved'
    fi
done
