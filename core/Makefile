# AXIS core (experimental, D001). Targets:
#   make            macOS / AArch64 (clang): libaxis.a + tests
#   make op         op (BPI-R4, aarch64-linux-musl via zig, static)
#   make linux-x86  x86_64 Linux (gcc; AEAD via OpenSSL EVP fallback, -lcrypto)
CFLAGS ?= -O2 -Wall -Wextra -Wno-unused-parameter
INC := -Iinclude -Isrc -Iarch/aarch64
SRC := src/aead_aarch64.c src/aead_evp.c src/dataplane.c src/offload.c src/x25519.c src/pq.c src/handshake.c src/device.c
ASM_PQ := src/pq_asm.S
ASM_MAC := $(wildcard arch/aarch64/*-ios64.S)
ASM_LINUX := $(wildcard arch/aarch64/*-linux64.S)
OPENSSL ?= /opt/homebrew/opt/openssl@3
OUT ?= build

all: $(OUT)/test_core $(OUT)/test_offload $(OUT)/test_hs $(OUT)/test_device $(OUT)/axis-tun

$(OUT)/test_device: $(SRC) $(ASM_PQ) $(ASM_MAC) tests/test_device.c include/axis/device.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(INC) -o $@ $(SRC) $(ASM_PQ) $(ASM_MAC) tests/test_device.c

$(OUT)/test_hs: $(SRC) $(ASM_PQ) $(ASM_MAC) tests/test_hs.c include/axis/handshake.h include/axis/crypto.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(INC) -I$(OPENSSL)/include -DAXIS_TEST_OPENSSL -o $@ $(SRC) $(ASM_PQ) $(ASM_MAC) tests/test_hs.c $(OPENSSL)/lib/libcrypto.a

$(OUT)/test_offload: src/offload.c tests/test_offload.c include/axis/offload.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) -Iinclude -o $@ src/offload.c tests/test_offload.c

$(OUT)/axis-tun: $(SRC) $(ASM_PQ) $(ASM_MAC) tools/axis-tun.c
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_MAC) tools/axis-tun.c

$(OUT)/test_core: $(SRC) $(ASM_PQ) $(ASM_MAC) tests/test_core.c tests/kat.h
	mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(INC) -I$(OPENSSL)/include -DAXIS_TEST_OPENSSL -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_MAC) tests/test_core.c $(OPENSSL)/lib/libcrypto.a

op: $(OUT)/op/test_core $(OUT)/op/test_hs $(OUT)/op/axis-tun $(OUT)/op/axis-mt
$(OUT)/op/test_hs: $(SRC) $(ASM_PQ) $(ASM_LINUX) tests/test_hs.c
	mkdir -p $(OUT)/op
	zig cc -target aarch64-linux-musl -mcpu=cortex_a53 -static $(CFLAGS) $(INC) -o $@ $(SRC) $(ASM_PQ) $(ASM_LINUX) tests/test_hs.c
$(OUT)/op/axis-mt: $(SRC) $(ASM_PQ) $(ASM_LINUX) tools/axis-mt.c tools/pipe.h
	mkdir -p $(OUT)/op
	zig cc -target aarch64-linux-musl -mcpu=cortex_a53 -static $(CFLAGS) $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_LINUX) tools/axis-mt.c
$(OUT)/op/axis-tun: $(SRC) $(ASM_PQ) $(ASM_LINUX) tools/axis-tun.c tools/pipe.h
	mkdir -p $(OUT)/op
	zig cc -target aarch64-linux-musl -mcpu=cortex_a53 -static $(CFLAGS) $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_LINUX) tools/axis-tun.c
$(OUT)/op/test_core: $(SRC) $(ASM_PQ) $(ASM_LINUX) tests/test_core.c tests/kat.h
	mkdir -p $(OUT)/op
	zig cc -target aarch64-linux-musl -mcpu=cortex_a53 -static $(CFLAGS) $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_LINUX) tests/test_core.c

linux-x86: $(OUT)/x86/test_core $(OUT)/x86/axis-mt $(OUT)/x86/axis-tun
$(OUT)/x86/axis-tun: $(SRC) tools/axis-tun.c tools/pipe.h
	mkdir -p $(OUT)/x86
	$(CC) $(CFLAGS) $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) tools/axis-tun.c -lcrypto
$(OUT)/x86/axis-mt: $(SRC) tools/axis-mt.c tools/pipe.h
	mkdir -p $(OUT)/x86
	$(CC) $(CFLAGS) $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) tools/axis-mt.c -lcrypto
$(OUT)/x86/test_core: $(SRC) tests/test_core.c tests/kat.h
	mkdir -p $(OUT)/x86
	$(CC) $(CFLAGS) $(INC) -DAXIS_TEST_OPENSSL -pthread -o $@ $(SRC) $(ASM_PQ) tests/test_core.c -lcrypto

test: $(OUT)/test_core $(OUT)/test_offload $(OUT)/test_hs $(OUT)/test_device
	$(OUT)/test_core
	$(OUT)/test_offload
	$(OUT)/test_hs
	$(OUT)/test_device

clean:
	rm -rf $(OUT)
.PHONY: all op linux-x86 test clean
