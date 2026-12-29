// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// mlkem-native native backends (AArch64 / x86-64 AVX2), same configuration as pq.c
#define MLK_CONFIG_FILE "mlkem_config.h"
#include "../../third_party/mlkem-native/mlkem/mlkem_native_asm.S"

#if defined(__ELF__)
.section .note.GNU-stack,"",%progbits
#endif
