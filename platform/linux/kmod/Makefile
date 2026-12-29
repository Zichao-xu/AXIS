# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# Builds axis.ko against the running kernel: make [KDIR=...]; tool: make axis-kctl
KDIR ?= /lib/modules/$(shell uname -r)/build
CORE := $(abspath ../../../core)
B := $(CURDIR)/build

all: axis-kctl
	rm -rf $(B) && mkdir -p $(B)/include
	cp Kbuild *.c *.h ../../kernel/axis_kif.h ../../kernel/kcore.h ../../kernel/kcore.c $(B)/ && cp -r compat $(B)/ && cp -r $(CORE)/include/axis $(B)/include/
	cp $(CORE)/src/dataplane.c $(CORE)/src/aead_aarch64.c $(CORE)/src/aead_x86_64.c $(B)/
	cp $(CORE)/arch/aarch64/*-linux64.S $(CORE)/arch/aarch64/arm_arch.h $(B)/
	mkdir -p $(B)/x86 && cp -r $(CORE)/arch/x86_64/openssl $(B)/x86/
	# objtool (mandatory for modules) wants calls into another function's body annotated;
	# the generated files stay as they are in core/, the copies get the kernel's own macro
	# (its encoding changed in 6.15), and returns go through RET (return thunks under
	# Retbleed / SRSO mitigations; 'repz ret' is emitted as .byte 0xf3,0xc3)
	for f in $(CORE)/arch/x86_64/*-elf.S; do \
		{ echo '#include <linux/objtool.h>'; echo '#include <linux/linkage.h>'; \
		  sed -e 's/^\(\t*\)call\t\(\.L[A-Za-z0-9_]*\)$$/\1ANNOTATE_INTRA_FUNCTION_CALL\n\1call\t\2/' \
		      -e 's/^\t\.byte\t0xf3,0xc3$$/\tRET/' -e 's/^\tret$$/\tRET/' $$f; } > $(B)/$$(basename $$f); \
	done
	$(MAKE) -C $(KDIR) M=$(B) modules

axis-kctl: kctl/axis-kctl.c axis_uapi.h ../../kernel/axis_kif.h
	$(CC) -O2 -Wall -I. -I../../kernel -o $@ kctl/axis-kctl.c

clean:
	rm -rf $(B) axis-kctl

.PHONY: all clean
