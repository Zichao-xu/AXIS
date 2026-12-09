# Experimental benchmark build. Not the AXIS build system.
AEGIS := ../../third_party/libaegis
AEGIS_SRC := $(filter-out %/test/%,$(wildcard $(AEGIS)/src/*/*.c))
CFLAGS ?= -O3 -Wall -Wextra -Wno-unused-parameter
CPPFLAGS += -I$(AEGIS)/src/include

# macOS (Homebrew OpenSSL 3)
OPENSSL ?= /opt/homebrew/opt/openssl@3
dpbench: dpbench.c own_gcm.c $(AEGIS_SRC)
	$(CC) $(CFLAGS) $(CPPFLAGS) -I$(OPENSSL)/include -o $@ $^ $(OPENSSL)/lib/libcrypto.a -lpthread

# op (aarch64 OpenWrt, musl): links against a stub libcrypto.so.3 (sysroot/stub.c, soname only);
# at run time the router's own OpenSSL 3.5 libcrypto is used (same asm as experiment E002).
dpbench-op: dpbench.c own_gcm.c $(AEGIS_SRC) sysroot/libcrypto.so.3
	zig cc -target aarch64-linux-musl -mcpu=cortex_a73 $(CFLAGS) $(CPPFLAGS) -I$(OPENSSL)/include -o $@ $^ sysroot/libcrypto.so.3 -lpthread

# soname-only stub so the cross link needs no copy of the router's libcrypto
sysroot/libcrypto.so.3: sysroot-stub.c
	mkdir -p sysroot && zig cc -target aarch64-linux-musl -shared -Wl,-soname,libcrypto.so.3 -o $@ $<

clean:
	rm -f dpbench dpbench-op
