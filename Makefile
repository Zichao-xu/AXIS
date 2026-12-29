# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
.PHONY: all check ci-check test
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
