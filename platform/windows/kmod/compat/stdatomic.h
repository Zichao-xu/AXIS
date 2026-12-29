/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
/* C11 atomics as core/src/dataplane.c uses them, on MSVC kernel-mode intrinsics (D010). */
#pragma once
#include <intrin.h>
#define _Atomic volatile
#define memory_order_relaxed 0
#define memory_order_acquire 2
#define memory_order_release 3
typedef struct { volatile long v; } atomic_flag;
#define atomic_init(p, x) (*(p) = (x))
#define atomic_load_explicit(p, o) (*(p))
#define atomic_fetch_add_explicit(p, x, o) ((unsigned __int64)_InterlockedExchangeAdd64((volatile __int64 *)(p), (__int64)(x)))
#define atomic_flag_clear(f) ((void)_InterlockedExchange(&(f)->v, 0))
#define atomic_flag_clear_explicit(f, o) ((void)_InterlockedExchange(&(f)->v, 0))
#define atomic_flag_test_and_set_explicit(f, o) (_InterlockedExchange(&(f)->v, 1) != 0)
