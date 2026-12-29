#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Installs the AXIS kext (D012, experimental) next to this script into /Library/Extensions and
# loads it. Needs Apple silicon with Reduced Security ("allow user management of kernel extensions")
# and SIP off, set in recoveryOS: the kext is ad-hoc signed. Run with sudo.
set -e
d=$(cd "$(dirname "$0")" && pwd)
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
[ "$(uname -m)" = arm64 ] || { echo "Apple silicon only"; exit 1; }
if ! csrutil status | grep -q disabled; then
    echo "SIP is on. In recoveryOS: Startup Security Utility -> Reduced Security, allow user management"
    echo "of kernel extensions; then in Terminal: csrutil disable. Reboot and run this again."
    exit 1
fi
rm -rf /Library/Extensions/axis.kext
cp -R "$d/axis.kext" /Library/Extensions/
chown -R root:wheel /Library/Extensions/axis.kext
chmod -R go-w /Library/Extensions/axis.kext
# the first load adds it to the auxiliary kernel collection: approve it in System Settings >
# Privacy & Security if asked, then reboot; later boots load it as needed
kmutil load -p /Library/Extensions/axis.kext && echo "loaded: $(kmutil showloaded --bundle-identifier org.axis.kext 2>/dev/null | tail -1)"
