#!/bin/sh
# Builds the model variants with cpp and runs ProVerif on each. Expected results in the table
# printed at the end (and in docs/kb/experiments/E014). Usage: formal/run.sh [proverif binary]
PV=${1:-proverif}
cd "$(dirname "$0")" && mkdir -p out
run() { # name, cpp flags, expectation
  cpp -P -undef $2 axis_hs.pvm > out/$1.pv 2>/dev/null || { echo "$1: cpp failed"; return; }
  r=$($PV out/$1.pv 2>&1 | grep -E "^RESULT" | sed 's/RESULT //')
  printf "== %-18s expect: %s\n%s\n" "$1" "$3" "$r"
}
run base         ""                       "all true"
run fs           "-DFS"                   "secrecy true (forward secrecy)"
run dh_hndl      "-DDH_HNDL"              "secrecy true (ML-KEM protects recorded traffic)"
run kem_broken   "-DKEM_BROKEN"           "all true (X25519 protects)"
run psk          "-DPSK"                  "all true"
run dh_broken_psk "-DDH_BROKEN -DPSK"     "secrecy and A<->B authentication true (PSK)"
run dh_broken    "-DDH_BROKEN"            "secrecy FALSE: classical authentication only (known limit)"
run both_hndl    "-DDH_HNDL -DKEM_BROKEN" "secrecy FALSE (sanity: the model is not vacuous)"
