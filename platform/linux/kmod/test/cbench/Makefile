# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only
# Crypto microbenchmark module (measurement only): make; sudo insmod build/axis_cbench.ko; dmesg | grep cbench
KDIR ?= /lib/modules/$(shell uname -r)/build
CORE := $(abspath ../../../../../core)
B := $(CURDIR)/build
all:
	rm -rf $(B) && mkdir -p $(B)/include && cp Kbuild cbench.c $(B)/ && cp -r ../../compat $(B)/
	cp -r $(CORE)/include/axis $(B)/include/ && cp $(CORE)/src/aead_aarch64.c $(B)/
	cp $(CORE)/arch/aarch64/*-linux64.S $(CORE)/arch/aarch64/arm_arch.h $(B)/
	$(MAKE) -C $(KDIR) M=$(B) modules
