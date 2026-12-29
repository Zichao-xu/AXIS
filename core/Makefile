# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# AXIS core (experimental, D001). Targets:
#   make / make test  native: macOS (AArch64 or x86_64), Linux AArch64 or Linux x86_64. The AEAD calls
#                     OpenSSL's assembly directly (arch/); OpenSSL itself is linked only by the
#                     tests that compare against it. test_hs checks ML-KEM against OpenSSL >= 3.5 only
#   make op           op (BPI-R4, aarch64-linux-musl via zig, static)
#   make win          build/axis.exe: the Windows engine over the kernel driver (D011; zig + nasm)
#   make win-arm64    build/arm64/axis.exe: the same for Windows ARM64 (D012; zig)
#   make linux-x86    x86_64 Linux tunnel binary into build/x86 (cross-platform checks)
CFLAGS ?= -O2 -Wall -Wextra -Wno-unused-parameter
INC := -Iinclude -Isrc -Iarch/aarch64 -Iarch/x86_64 -I../platform/kernel -I../platform/linux/kmod
SRC := src/allowedips.c src/aead_aarch64.c src/aead_x86_64.c src/dataplane.c src/offload.c src/pq.c src/handshake.c src/device.c
ASM_PQ := src/pq_asm.S
ASM_MAC := $(wildcard arch/aarch64/*-ios64.S)
ASM_LINUX := $(wildcard arch/aarch64/*-linux64.S)
ASM_X86 := $(wildcard arch/x86_64/*-elf.S)
OUT ?= build

# native build (make / make test): pick assembly and OpenSSL by platform
UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)
ifeq ($(UNAME_S),Darwin)
ifeq ($(UNAME_M),x86_64) # Intel Mac (D012): the x86-64 tiers in Mach-O form
OPENSSL ?= /usr/local/opt/openssl@3
ASM_NATIVE := $(wildcard arch/x86_64/*-macosx.S)
else
OPENSSL ?= /opt/homebrew/opt/openssl@3
ASM_NATIVE := $(ASM_MAC)
endif
SSL_INC := -I$(OPENSSL)/include
SSL_LIB := $(OPENSSL)/lib/libcrypto.a
LIBS :=
else
ASM_NATIVE := $(if $(filter aarch64 arm64,$(UNAME_M)),$(ASM_LINUX),$(ASM_X86))
SSL_INC :=
SSL_LIB := -lcrypto
LIBS :=
endif
PQ := -I../third_party/mldsa-native/mldsa
TUN_HEADERS := ../platform/kernel/axis_kif.h tools/engine.h tools/main.c tools/conf.h tools/capacity.h tools/kmode.h tools/kmode_core.h tools/status.h tools/edit.h include/axis/rtnl.h
OBJ := $(OUT)/obj
NATIVE := $(addprefix $(OBJ)/,$(SRC:.c=.o) $(ASM_PQ:.S=.o) $(ASM_NATIVE:.S=.o))
AUTH := $(OBJ)/src/auth.o
# Deterministic randomness belongs exclusively to the vector executable.
VECTORS := $(subst $(OBJ)/src/pq.o,$(OBJ)/src/pq-vectors.o,$(NATIVE))
TESTS := $(addprefix $(OUT)/test_,core offload hs device vectors auth path e047 continuity mutation compat)

all: $(filter-out $(addprefix $(OUT)/test_,auth path e047 continuity mutation compat),$(TESTS)) $(OUT)/axis

# Reuse objects only within the same native compiler configuration.
.PHONY: check-flags
$(OBJ)/flags: check-flags
	@mkdir -p $(@D)
	@printf '%s\n' '$(CC) $(CFLAGS) $(INC) $(PQ) $(SSL_INC) $(SSL_LIB) $(LIBS) $(ASM_NATIVE)' > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

$(OBJ)/src/pq-vectors.o: src/pq.c
$(OBJ)/src/pq-vectors.o: EXTRA := -DAXIS_TEST_RNG
$(AUTH): EXTRA := $(PQ)
$(addprefix $(OBJ)/,$(SRC:.c=.o)) $(AUTH): $(OBJ)/%.o: %.c
$(addprefix $(OBJ)/,$(ASM_PQ:.S=.o) $(ASM_NATIVE:.S=.o)): $(OBJ)/%.o: %.S
$(NATIVE) $(AUTH) $(OBJ)/src/pq-vectors.o: $(OBJ)/flags Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(INC) $(EXTRA) -pthread -MMD -MP -c $(firstword $(filter %.c %.S,$^)) -o $@

$(OUT)/test_vectors: tests/test_vectors.c $(VECTORS)
$(OUT)/test_vectors: TEST_FLAGS := -DAXIS_TEST_RNG
$(OUT)/test_device: tests/test_device.c $(NATIVE)
$(OUT)/test_hs: tests/test_hs.c $(NATIVE)
$(OUT)/test_e047: tests/test_e047.c $(VECTORS)
$(OUT)/test_e047: TEST_FLAGS := $(SSL_INC)
$(OUT)/test_continuity: tests/test_continuity.c $(filter-out $(OBJ)/src/device.o,$(NATIVE))
$(OUT)/test_mutation: tests/test_mutation.c $(NATIVE)
$(OUT)/test_compat: tests/test_compat.c $(NATIVE)
$(OUT)/test_compat: TEST_FLAGS := -Itests/host
$(OUT)/test_offload: tests/test_offload.c $(OBJ)/src/offload.o
$(OUT)/axis: tools/main.c $(NATIVE)
$(OUT)/fixture: tests/fixture.c $(NATIVE)
$(OUT)/test_core: tests/test_core.c $(NATIVE)
$(OUT)/test_auth: tests/test_auth.c $(AUTH) $(NATIVE)
$(OUT)/test_auth: TEST_FLAGS := $(SSL_INC) $(PQ)
$(OUT)/test_path: tests/test_path.c $(NATIVE)
$(OUT)/test_path: TEST_FLAGS := -Wno-unused-function
$(OUT)/test_hs $(OUT)/test_core: TEST_FLAGS := $(SSL_INC) -DAXIS_TEST_OPENSSL
$(OUT)/test_auth $(OUT)/test_hs $(OUT)/test_core $(OUT)/test_e047: TEST_LIBS := $(SSL_LIB)
$(TESTS) $(OUT)/axis $(OUT)/fixture:
	$(CC) $(CFLAGS) $(TEST_FLAGS) $(INC) -pthread -MMD -MP -MT $@ -MF $@.d -o $@ $(firstword $(filter %.c,$^)) $(filter %.o,$^) $(TEST_LIBS) $(LIBS)

-include $(addsuffix .d,$(TESTS) $(OUT)/axis $(OUT)/fixture) $(NATIVE:.o=.d) $(AUTH:.o=.d) $(OBJ)/src/pq-vectors.d

op: $(OUT)/op/test_core $(OUT)/op/test_hs $(OUT)/op/axis
$(OUT)/op/test_hs: $(SRC) $(ASM_PQ) $(ASM_LINUX) tests/test_hs.c
	mkdir -p $(OUT)/op
	zig cc -target aarch64-linux-musl -mcpu=cortex_a53 -static $(CFLAGS) $(INC) -o $@ $(SRC) $(ASM_PQ) $(ASM_LINUX) tests/test_hs.c
$(OUT)/op/axis: $(SRC) $(ASM_PQ) $(ASM_LINUX) tools/axis.c tools/pipe.h tools/prof.h $(TUN_HEADERS)
	mkdir -p $(OUT)/op
	zig cc -target aarch64-linux-musl -mcpu=cortex_a53 -static $(CFLAGS) $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_LINUX) tools/main.c
$(OUT)/op/test_core: $(SRC) $(ASM_PQ) $(ASM_LINUX) tests/test_core.c tests/kat.h
	mkdir -p $(OUT)/op
	zig cc -target aarch64-linux-musl -mcpu=cortex_a53 -static $(CFLAGS) $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_LINUX) tests/test_core.c

linux-x86: $(OUT)/x86/test_core $(OUT)/x86/test_vectors $(OUT)/x86/axis
$(OUT)/x86/axis: $(SRC) $(ASM_X86) tools/axis.c tools/pipe.h tools/prof.h $(TUN_HEADERS)
	mkdir -p $(OUT)/x86
	$(CC) $(CFLAGS) $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_X86) tools/main.c
$(OUT)/x86/bench: $(SRC) $(ASM_PQ) $(ASM_X86) tests/bench_x86.c
	mkdir -p $(@D)
	$(CC) -O2 $(INC) -o $@ $^ -lpthread
$(OUT)/x86/test_core: $(SRC) $(ASM_X86) tests/test_core.c tests/kat.h
	mkdir -p $(OUT)/x86
	$(CC) $(CFLAGS) $(INC) -DAXIS_TEST_OPENSSL -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_X86) tests/test_core.c -lcrypto
$(OUT)/x86/test_vectors: $(SRC) $(ASM_X86) tests/test_vectors.c
	mkdir -p $(OUT)/x86
	$(CC) $(CFLAGS) -DAXIS_TEST_RNG $(INC) -pthread -o $@ $(SRC) $(ASM_PQ) $(ASM_X86) tests/test_vectors.c

$(OUT)/test_roam: tests/test_roam.c $(NATIVE)
	$(CC) $(CFLAGS) -Itests/host $(INC) -pthread -MMD -MP -o $@ $< $(NATIVE) $(LIBS)
-include $(OUT)/test_roam.d

test: $(TESTS) $(OUT)/test_roam $(OUT)/axis $(OUT)/fixture
	sh tests/engine.sh $(OUT)/axis $(OUT)/fixture
	$(OUT)/test_roam
	$(OUT)/test_auth
	$(OUT)/test_path
	$(OUT)/test_core
	$(OUT)/test_offload
	$(OUT)/test_hs
	$(OUT)/test_device
	$(OUT)/test_e047
	$(OUT)/test_continuity
	$(OUT)/test_mutation
	$(OUT)/test_compat
	$(OUT)/test_vectors ../docs/spec/axis-e047-vectors.txt

clean:
	rm -rf $(OUT)
.PHONY: all op linux-x86 test clean

# Windows engine (D011): zig for x86_64-windows-gnu, the Win64 NASM AEAD as the driver uses it
WIN_ASM := $(wildcard arch/x86_64/*-win.asm)
WIN_OBJ := $(patsubst arch/x86_64/%.asm,build/win/%.obj,$(WIN_ASM))
build/win/%.obj: arch/x86_64/%.asm
	@mkdir -p build/win
	nasm -f win64 -Iarch/x86_64/ -o $@ $<
WT := build/sdk/wintun
$(WT)/include/wintun.h: Makefile
	@mkdir -p $(dir $(WT))
	@test -f $(WT).zip || curl -fsSLo $(WT).zip https://www.wintun.net/builds/wintun-0.14.1.zip
	@echo "07c256185d6ee3652e09fa55c0b673e2624b565e02c4b9091c79ca7d2f24ef51  $(WT).zip" | shasum -a 256 -c - >&2
	@unzip -qo $(WT).zip -d $(dir $(WT))
WIN_IO := tools/axis-win.c tools/wintun_io.h $(WT)/include/wintun.h
WIN_FLAGS := -isystem $(WT)/include -I../platform/windows/compat src/allowedips.c
# The core each CPU links, in the engine and in its pipe test.
WIN_CORE := src/device.c src/handshake.c src/pq.c src/dataplane.c src/aead_x86_64.c $(WIN_OBJ) -lws2_32 -liphlpapi -lbcrypt -ladvapi32
build/axis.exe: $(WIN_IO) $(TUN_HEADERS) tools/conf.h tools/status.h tools/status_win.h $(SRC) $(WIN_OBJ)
	zig cc -target x86_64-windows-gnu -O2 -Wall $(INC) $(WIN_FLAGS) -o $@ tools/main.c $(WIN_CORE)
# Windows ARM64 (D012): the same engine, the OpenSSL win64-flavour AArch64 assembly (GNU syntax, COFF)
WIN_ARM_ASM := $(wildcard arch/aarch64/*-win64.S)
WIN_ARM_CORE := src/device.c src/handshake.c src/pq.c src/dataplane.c src/aead_aarch64.c src/pq_asm.S $(WIN_ARM_ASM) -lws2_32 -liphlpapi -lbcrypt -ladvapi32
build/arm64/axis.exe: $(WIN_IO) $(TUN_HEADERS) tools/conf.h tools/status.h tools/status_win.h $(SRC) $(WIN_ARM_ASM)
	@mkdir -p build/arm64
	zig cc -target aarch64-windows-gnu -O2 -Wall $(INC) $(WIN_FLAGS) -o $@ tools/main.c $(WIN_ARM_CORE)
win: build/axis.exe
	cp $(WT)/bin/amd64/wintun.dll build/
	cp $(WT)/LICENSE.txt build/LICENSE-Wintun.txt
win-arm64: build/arm64/axis.exe
	cp $(WT)/bin/arm64/wintun.dll build/arm64/
	cp $(WT)/LICENSE.txt build/arm64/LICENSE-Wintun.txt
.PHONY: win win-arm64

# Run each fixture elevated on Windows with its matching axis.exe as argv[1].
win-status-test: win win-arm64
	zig cc -target x86_64-windows-gnu -O2 $(INC) $(WIN_FLAGS) -o build/status-x86_64.exe tests/status_win.c $(WIN_CORE)
	zig cc -target aarch64-windows-gnu -O2 $(INC) $(WIN_FLAGS) -o build/status-aarch64.exe tests/status_win.c $(WIN_ARM_CORE)
.PHONY: win-status-test
