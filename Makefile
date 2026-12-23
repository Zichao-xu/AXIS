.PHONY: all test
# The engine for this system: core/build/axis
all:
	$(MAKE) -C core build/axis
test:
	python3 docs/check.py
	sh lab/privacy/e047-size.sh
	python3 core/tests/datapath.py
	$(MAKE) -C core test
