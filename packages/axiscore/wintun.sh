#!/bin/sh
# Run from core/. Verify the official Wintun distribution before extracting.
set -eu
mkdir -p build/sdk
wt=build/sdk/wintun
if [ ! -f "$wt.zip" ]; then
    curl -fsSLo "$wt.zip" https://www.wintun.net/builds/wintun-0.14.1.zip
fi
echo "07c256185d6ee3652e09fa55c0b673e2624b565e02c4b9091c79ca7d2f24ef51  $wt.zip" | shasum -a 256 -c -
unzip -qo "$wt.zip" -d build/sdk
