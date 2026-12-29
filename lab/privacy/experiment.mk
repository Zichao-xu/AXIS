# SPDX-FileCopyrightText: 2026 NERV Systems Lab
# SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
# Run from the repository root with make -C core -f ../lab/privacy/experiment.mk research
include Makefile

.PHONY: research
research: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e021 ../lab/privacy/restart.c $(NATIVE) $(LIBS)
	$(OUT)/e021

.PHONY: silence
silence: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e022 ../lab/privacy/silence.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e022

.PHONY: standalone
standalone: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e023 ../lab/privacy/standalone.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e023

.PHONY: minimal
minimal: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e024 ../lab/privacy/minimal.c $(NATIVE) $(LIBS)
	$(OUT)/e024

.PHONY: mobility
mobility: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e025 ../lab/privacy/mobility.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e025

.PHONY: alternate
alternate: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e025-udp ../lab/privacy/alternate.c $(NATIVE) $(LIBS)
	$(OUT)/e025-udp

.PHONY: nat
nat: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e026 ../lab/privacy/nat.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e026

.PHONY: rebind
rebind: $(NATIVE)
	$(CC) $(CFLAGS) -Itests/host $(INC) -pthread -o $(OUT)/e026-udp ../lab/privacy/rebind.c $(NATIVE) $(LIBS)
	$(OUT)/e026-udp

.PHONY: deadline
deadline: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e027 ../lab/privacy/deadline.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e027

.PHONY: feedback
feedback: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e028 ../lab/privacy/feedback.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e028

.PHONY: recovery
recovery: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e029 ../lab/privacy/recovery.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e029

.PHONY: recovery-cost
recovery-cost: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e029-cost ../lab/privacy/recovery-cost.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e029-cost

.PHONY: ticket
ticket: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e030 ../lab/privacy/ticket.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e030

.PHONY: ticket-store
ticket-store: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e030-store ../lab/privacy/ticket-store.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e030-store

.PHONY: path-proof
path-proof: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e031 ../lab/privacy/path-proof.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e031

.PHONY: path-udp
path-udp: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e031-udp ../lab/privacy/path-udp.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e031-udp

.PHONY: boundary
boundary: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e032 ../lab/privacy/boundary.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e032

.PHONY: admission
admission: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e033 ../lab/privacy/admission.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e033

.PHONY: private-lookup
private-lookup: $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $(OUT)/e034 ../lab/privacy/private-lookup.c $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)
	$(OUT)/e034

$(OUT)/e035: ../lab/privacy/scale.c ../lab/privacy/private-lookup.c ../lab/privacy/admission.c $(NATIVE)
	$(CC) $(CFLAGS) $(INC) -pthread -o $@ $< $(filter-out $(OBJ)/src/device.o,$(NATIVE)) $(LIBS)

.PHONY: biscuit-lab
biscuit-lab: $(NATIVE)
	test -n "$(E037)"
	$(CC) $(CFLAGS) -I$(E037)/core/include $(INC) -Itools -pthread -o $(OUT)/e037 $(E037)/lab/privacy/biscuit.c $(E037)/core/src/handshake.c $(E037)/core/src/dataplane.c $(filter-out $(OBJ)/src/device.o $(OBJ)/src/handshake.o $(OBJ)/src/dataplane.o,$(NATIVE)) $(LIBS)
	$(OUT)/e037
