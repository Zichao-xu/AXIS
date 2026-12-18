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
printf 'E047 protocol=%d core=%d kernel=%d platforms=%d total=%d\n' "$count" "$core" "$shared" "$adapters" "$total"
test "$count" -le 1687 && test "$total" -le 9786
