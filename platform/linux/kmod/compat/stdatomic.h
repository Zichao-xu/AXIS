/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only */
/* C11 atomics as used by core/src/dataplane.c, on the compiler builtins. */
#pragma once
#define memory_order_relaxed __ATOMIC_RELAXED
#define memory_order_acquire __ATOMIC_ACQUIRE
#define memory_order_release __ATOMIC_RELEASE
typedef struct { unsigned char v; } atomic_flag;
#define atomic_init(p, x) (*(p) = (x))
#define atomic_load_explicit(p, o) __atomic_load_n(p, o)
#define atomic_fetch_add_explicit(p, x, o) __atomic_fetch_add(p, x, o)
#define atomic_flag_clear(f) __atomic_clear(&(f)->v, __ATOMIC_SEQ_CST)
#define atomic_flag_clear_explicit(f, o) __atomic_clear(&(f)->v, o)
#define atomic_flag_test_and_set_explicit(f, o) __atomic_test_and_set(&(f)->v, o)
