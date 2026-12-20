#!/bin/sh
# Check the integrated implementation against the approved limits: the last entry of each column in the D014 ledger.
set -eu
cd "$(dirname "$0")/../.."
lines() { awk 'END {print NR}' "$@"; }
protocol() {
    (cd "$1/core" && lines src/handshake.c src/device.c src/dataplane.c src/allowedips.c \
        include/axis/handshake.h include/axis/device.h include/axis/dataplane.h include/axis/allowedips.h)
}
# Include untracked source. Ignore build products and test harnesses.
sources() {
    find "$@" -type d \( -name build -o -name test -o -name tests \) -prune -o \
        -type f \( -name '*.c' -o -name '*.h' -o -name '*.S' -o -name '*.asm' \
        -o -name '*.sh' -o -name '*.init' -o -name '*.ps1' \) -exec awk 'END {print NR}' {} + |
        awk '{n+=$1} END {print n+0}'
}
count=$(protocol .)
core=$(sources core/src core/include core/tools)
shared=$(sources platform/kernel)
adapters=$(sources platform/linux platform/macos platform/windows platform/openwrt)
total=$((core+shared+adapters))
# The five-line iOS SDK fallback is already included in core. Count it once.
ios_rng=0
if grep -q SecRandomCopyBytes core/src/pq.c; then ios_rng=5; fi
base=$((total-ios_rng))
# The Network Extension provider and its status transport are Objective-C.
ios=$((ios_rng+$(sources platform/ios)+$(lines platform/ios/AxisTunnel.m)))
set -- $(awk -F'|' '$2 ~ /^ [0-9]{4}-/ { for (i = 4; i <= 6; i++) { v = $i; gsub(/[ ,]/, "", v); if (v ~ /^[0-9]+$/) l[i] = v } }
    END { print l[4], l[5], l[6] }' docs/kb/decisions/D014-size-budget.md)
test $# -eq 3 || { echo "e047-size: cannot read the limits from D014" >&2; exit 1; }
printf 'E047 protocol=%d/%d core=%d kernel=%d platforms=%d base=%d/%d ios=%d/%d total=%d\n' \
    "$count" "$1" "$core" "$shared" "$adapters" "$base" "$2" "$ios" "$3" "$((base+ios))"
test "$count" -le "$1" && test "$base" -le "$2" && test "$ios" -le "$3"
