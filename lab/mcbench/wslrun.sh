#!/bin/bash
# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# usage: wslrun.sh script.sh [files...]  -> runs script as root in WSL, files unpacked in /root/axis-mc
S=$1; shift
{ echo 'mkdir -p /root/axis-mc && cd /root/axis-mc && base64 -d <<"B64" | tar xzf -'
  tar czf - -C ~/code/axis "$@" 2>/dev/null | base64
  echo 'B64'
  echo 'cat > /root/axis-mc/run.sh <<"EOS"'
  cat "$S"
  echo 'EOS'
  echo 'bash /root/axis-mc/run.sh </dev/null 2>&1'; } | ssh "${WIN_HOST:?set WIN_HOST}" 'wsl -d Ubuntu-24.04 -u root -e bash -s' 2>&1 | grep -v "UtilTranslatePathList"
true
