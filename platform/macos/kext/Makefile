# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# AXIS macOS kernel data path (D012): an arm64e kext built with Xcode's clang and the SDK's
# Kernel.framework. The core sources are compiled in place, as the Linux module copies them.
CORE := ../../../core
SDK := $(shell xcrun --sdk macosx --show-sdk-path)
CC := xcrun clang
OUT := build
KEXT := $(OUT)/axis.kext
CFLAGS := -target arm64e-apple-macos14 -mkernel -fno-builtin -nostdinc -O2 -Wall -Wno-deprecated-declarations \
	-DAXIS_XNU -I$(SDK)/System/Library/Frameworks/Kernel.framework/Headers \
	-isystem $(shell $(CC) -print-resource-dir)/include \
	-I. -I$(CORE)/include -I../../kernel -I$(CORE)/arch/aarch64
ASM := aesv8-armx ghashv8-armx aes-gcm-armv8_64 aes-gcm-armv8-unroll8_64
OBJ := $(OUT)/main.o $(OUT)/kcore.o $(OUT)/dataplane.o $(OUT)/aead_aarch64.o $(ASM:%=$(OUT)/%.o)

all: $(KEXT)

$(OUT)/%.o: %.c axis_xnu.h kc_os.h ../../kernel/axis_kif.h ../../kernel/kcore.h | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/kcore.o: ../../kernel/kcore.c ../../kernel/kcore.h kc_os.h axis_xnu.h | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/%.o: $(CORE)/src/%.c | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT)/%.o: $(CORE)/arch/aarch64/%-ios64.S | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@
$(OUT):
	mkdir -p $@

$(KEXT): $(OBJ) Info.plist
	mkdir -p $@/Contents/MacOS
	$(CC) -target arm64e-apple-macos14 -nostdlib -Xlinker -kext -lkmod $(shell $(CC) -print-resource-dir)/lib/darwin/libclang_rt.cc_kext.a $(OBJ) -o $@/Contents/MacOS/axis
	cp Info.plist $@/Contents/Info.plist
	codesign -f -s - $@

# links the kext against this machine's kernel without loading it (works with SIP on)
check: $(KEXT) # every undefined symbol must resolve against the running kernel (kmutil lists only those that do)
	@kmutil libraries -p $(KEXT) --undef-symbols 2>/dev/null | grep ' in /' | awk '{print $$1}' | sort > $(OUT)/resolved.txt
	@nm -u $(KEXT)/Contents/MacOS/axis | awk '{print $$1}' | sort | comm -23 - $(OUT)/resolved.txt > $(OUT)/unresolved.txt
	@if [ -s $(OUT)/unresolved.txt ]; then echo "unresolved against the running kernel:"; cat $(OUT)/unresolved.txt; exit 1; fi
	@echo "all $$(wc -l < $(OUT)/resolved.txt | tr -d ' ') undefined symbols resolve against the running kernel"

# release package: the kext, the scripts and the README
package: $(KEXT)
	rm -rf $(OUT)/axis-kext-darwin-arm64 && mkdir -p $(OUT)/axis-kext-darwin-arm64
	cp -R $(KEXT) install.sh uninstall.sh README.md ../../../LICENSE ../../../LICENSE-MIT ../../../LICENSE-GPL-2.0 ../../../LICENSING.md ../../../LICENSES $(OUT)/axis-kext-darwin-arm64/
	cp -R $(CORE)/arch/licenses $(OUT)/axis-kext-darwin-arm64/notices
	cd $(OUT) && ditto -c -k --keepParent axis-kext-darwin-arm64 axis-kext-darwin-arm64.zip

clean:
	rm -rf $(OUT)
.PHONY: all check package clean
