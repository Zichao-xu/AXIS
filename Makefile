.PHONY: all client mesh test packages
all: client
ifeq ($(shell uname -s),Linux)
all: mesh
	mkdir -p core/build/lib
	case "$$(uname -m)" in aarch64|arm64) cpu=arm64 ;; x86_64) cpu=amd64 ;; *) exit 2 ;; esac; \
	tar -xzf mesh/native/build/pq/packages/axis-mesh-linux-$$cpu.tar.gz -C core/build/lib
endif
client:
	$(MAKE) -C core build/axis-tun
	cd app && go build -trimpath -ldflags="-s -w" -o ../core/build/axis .
mesh:
	./mesh/package.sh
test:
	$(MAKE) -C core test
	cd app && go test ./...
	cd mesh && python3 -m unittest discover -s tests
packages: mesh
	python3 packages/scripts/build.py mesh/native/build/pq/packages
	packages/scripts/check.sh mesh/native/build/pq/packages packages/dist/$$(cat packages/VERSION)
