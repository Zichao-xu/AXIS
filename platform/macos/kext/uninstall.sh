#!/bin/sh
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Unloads and removes the AXIS kext. Stop axis first (a connected service keeps it loaded).
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
kmutil unload -b org.axis.kext 2>/dev/null
rm -rf /Library/Extensions/axis.kext
kmutil clear-staging >/dev/null 2>&1
echo "removed; it leaves the auxiliary kernel collection at the next reboot"
