# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Experimental benchmark build. Not the AXIS build system.
AEGIS := ../../third_party/libaegis
AEGIS_SRC := $(filter-out %/test/%,$(wildcard $(AEGIS)/src/*/*.c))
CFLAGS ?= -O3 -Wall -Wextra -Wno-unused-parameter
CPPFLAGS += -I$(AEGIS)/src/include

# macOS (Homebrew OpenSSL 3)
OPENSSL ?= /opt/homebrew/opt/openssl@3
dpbench: dpbench.c own_gcm.c ilv_gcm.c osslk_gcm.c $(AEGIS_SRC)
	$(CC) $(CFLAGS) $(CPPFLAGS) -I$(OPENSSL)/include -o $@ $^ $(OPENSSL)/lib/libcrypto.a -lpthread

# op (aarch64 OpenWrt, musl): links against a stub libcrypto.so.3 (sysroot/stub.c, soname only);
# at run time the router's own OpenSSL 3.5 libcrypto is used (same asm as experiment E002).
dpbench-op: ossl-asm/aes-gcm-armv8_64-linux64.S ossl-asm/ghashv8-armx-linux64.S ossl-asm/aesv8-armx-linux64.S dpbench.c own_gcm.c ilv_gcm.c osslk_gcm.c $(AEGIS_SRC) sysroot/libcrypto.so.3
	zig cc -target aarch64-linux-musl -mcpu=cortex_a73 -DOSSLK_ASM -Iossl-asm $(CFLAGS) $(CPPFLAGS) -I$(OPENSSL)/include -o $@ $(filter %.c %.S,$^) sysroot/libcrypto.so.3 -lpthread

# soname-only stub so the cross link needs no copy of the router's libcrypto
sysroot/libcrypto.so.3: sysroot-stub.c
	mkdir -p sysroot && zig cc -target aarch64-linux-musl -shared -Wl,-soname,libcrypto.so.3 -o $@ $<

clean:
	rm -f dpbench dpbench-op
