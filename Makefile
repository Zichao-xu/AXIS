# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
.PHONY: all check ci-check test mac
PYTHON ?= python3

# The engine for this system: core/build/axis
all:
	$(MAKE) -C core build/axis

check:
	$(PYTHON) docs/check.py
	sh core/tests/e047-size.sh
	$(PYTHON) core/tests/datapath.py

ci-check: check
	$(PYTHON) .github/ci-triggers.py
	$(PYTHON) .github/gate.py --self-test

test: check
	$(MAKE) -C core test

# Before merging, on an Apple silicon Mac: GitHub runs only the Intel engine by itself.
mac: test
	$(MAKE) -C platform/macos/kext -B all >core/build/kext.log 2>&1 || { cat core/build/kext.log; exit 1; }
	! grep -E '(main|kcore|dataplane|aead_aarch64)\.c:[0-9]+:[0-9]+: (warning|error)' core/build/kext.log
	$(MAKE) -C platform/macos/kext check
