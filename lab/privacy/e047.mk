# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
include Makefile
link: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/link link.c $(NATIVE) $(LIBS)
router:
	zig cc -target aarch64-linux-musl -mcpu=cortex_a53 -static -O2 $(INC) -o $(OUT)/router $(SRC) $(ASM_PQ) $(ASM_LINUX) link.c
desktop: $(WIN_OBJ)
	zig cc -target x86_64-windows-gnu -O2 $(INC) -o $(OUT)/desktop.exe link.c src/device.c src/handshake.c src/pq.c src/dataplane.c src/aead_x86_64.c $(WIN_OBJ) -lws2_32 -lbcrypt
review: $(VECTORS)
	$(CC) $(CFLAGS) $(INC) $(SSL_INC) -o $(OUT)/review review.c $(VECTORS) $(SSL_LIB) $(LIBS)
continuity: $(NATIVE)
	$(CC) $(CFLAGS) -I. $(INC) -pthread -o $(OUT)/continuity continuity.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
audit: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/audit audit.c $(NATIVE) $(LIBS)
.PHONY: review link router desktop continuity audit
