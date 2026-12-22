.PHONY: all client mesh test packages
all: client
ifeq ($(shell uname -s),Linux)
all: mesh
	mkdir -p core/build/lib
	case "$$(uname -m)" in aarch64|arm64) cpu=arm64 ;; x86_64) cpu=amd64 ;; *) exit 2 ;; esac; \
	tar -xzf mesh/native/build/pq/packages/axis-mesh-linux-$$cpu.tar.gz -C core/build/lib
endif
ifeq ($(shell uname -s),Darwin)
all:
	sh mesh/native/darwin.sh
endif
client:
	$(MAKE) -C core build/axis-tun
	sh app/build.sh core/build/axis
mesh:
	./mesh/package.sh
test:
	sh mesh/tests/exit-routes.sh
	python3 docs/check.py
	sh lab/privacy/e047-size.sh
	python3 core/tests/datapath.py
	$(MAKE) -C core test
	sh app/test.sh
	cd mesh && python3 -m unittest discover -s tests
RELEASE_DIR ?= packages/input
packages:
	python3 packages/scripts/build.py "$(RELEASE_DIR)"
	packages/scripts/check.sh "$(RELEASE_DIR)" packages/dist/$$(cat packages/VERSION)
