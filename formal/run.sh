#!/bin/sh
# Builds the model variants with cpp and runs ProVerif on each, printing results next to the
# expectation. Usage: formal/run.sh [proverif binary]
PV=${1:-proverif}
cd "$(dirname "$0")" && mkdir -p out
run() { # model, name, cpp flags, expectation
  cpp -P -undef $3 $1.pvm > out/$1-$2.pv 2>/dev/null || { echo "$1/$2: cpp failed"; return; }
  r=$(timeout 1800 $PV out/$1-$2.pv 2>&1 | grep -E "^RESULT|Error|error" | sed 's/RESULT //')
  printf "== %s / %-14s expect: %s\n%s\n" "$1" "$2" "$4" "$r"
}
for m in axis_hs axis_hs3; do
  run $m base          ""                       "all true"
  run $m fs            "-DFS"                   "secrecy true (forward secrecy)"
  run $m dh_hndl       "-DDH_HNDL"              "secrecy true (ML-KEM protects recorded traffic)"
  run $m kem_broken    "-DKEM_BROKEN"           "all true (X25519 protects)"
  run $m psk           "-DPSK"                  "all true"
  run $m dh_broken_psk "-DDH_BROKEN -DPSK"      "secrecy and A<->B authentication true (PSK)"
  run $m dh_broken     "-DDH_BROKEN"            "secrecy FALSE: classical authentication only (known limit)"
  run $m both_hndl     "-DDH_HNDL -DKEM_BROKEN" "secrecy FALSE (sanity: the model is not vacuous)"
done
run axis_hs3 biscuit_leak "-DFS -DBISCUIT_LEAK" "secrecy true (biscuit holds no long-term secret)"
