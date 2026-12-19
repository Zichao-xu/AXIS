#!/bin/sh
# Check the integrated implementation against the approved limits in docs/PRINCIPLES.md.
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
host=app/gui/ios
bridge=$(grep -h -E 'AxisRegister|#import <Flutter/Flutter.h>' "$host/Runner/AppDelegate.swift" \
    "$host/Runner/Runner-Bridging-Header.h" | awk 'END {print NR}')
native=$(lines "$host/Runner/AxisBridge.m" "$host/Tunnel/AxisTunnel.m" "$host/Tunnel/AxisStatus.h" "$host/export.sh")
ios=$((ios_rng+bridge+native+$(sources platform/ios)))
printf 'E047 protocol=%d core=%d kernel=%d platforms=%d base=%d ios=%d total=%d\n' \
    "$count" "$core" "$shared" "$adapters" "$base" "$ios" "$((base+ios))"
test "$count" -le 1687 && test "$base" -le 9786 && test "$ios" -le 761
