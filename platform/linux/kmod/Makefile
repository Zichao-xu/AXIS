# Builds axis.ko against the running kernel: make [KDIR=...]; tool: make axis-kctl
KDIR ?= /lib/modules/$(shell uname -r)/build
CORE := $(abspath ../../../core)
B := $(CURDIR)/build

all: axis-kctl
	rm -rf $(B) && mkdir -p $(B)/include
	cp Kbuild *.c *.h $(B)/ && cp -r compat $(B)/ && cp -r $(CORE)/include/axis $(B)/include/
	cp $(CORE)/src/dataplane.c $(CORE)/src/aead_aarch64.c $(CORE)/src/aead_x86_64.c $(B)/
	cp $(CORE)/arch/aarch64/*-linux64.S $(CORE)/arch/aarch64/arm_arch.h $(B)/
	mkdir -p $(B)/x86 && cp -r $(CORE)/arch/x86_64/openssl $(B)/x86/
	# objtool (mandatory for modules) wants calls into another function's body annotated;
	# the generated files stay as they are in core/, the copies get the kernel's own macro
	# (its encoding changed in 6.15)
	for f in $(CORE)/arch/x86_64/*-elf.S; do \
		{ echo '#include <linux/objtool.h>'; \
		  sed 's/^\(\t*\)call\t\(\.L[A-Za-z0-9_]*\)$$/\1ANNOTATE_INTRA_FUNCTION_CALL\n\1call\t\2/' $$f; } > $(B)/$$(basename $$f); \
	done
	$(MAKE) -C $(KDIR) M=$(B) modules

axis-kctl: kctl/axis-kctl.c axis_uapi.h
	$(CC) -O2 -Wall -I. -o $@ kctl/axis-kctl.c

clean:
	rm -rf $(B) axis-kctl

.PHONY: all clean
