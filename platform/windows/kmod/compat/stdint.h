/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
/* Kernel-mode stdint for the core headers (D010): the WDK's kernel CRT has none, and the
 * user-mode one conflicts with the kernel headers. MSVC C17 in kernel mode also lacks _Alignas and _Static_assert. */
#pragma once
typedef signed __int8 int8_t;
typedef signed __int16 int16_t;
typedef signed __int32 int32_t;
typedef signed __int64 int64_t;
typedef unsigned __int8 uint8_t;
typedef unsigned __int16 uint16_t;
typedef unsigned __int32 uint32_t;
typedef unsigned __int64 uint64_t;
#ifndef SIZE_MAX
#define SIZE_MAX 0xffffffffffffffffui64
#endif
#ifndef _Alignas
#define _Alignas(n) __declspec(align(n))
#endif
#ifndef _Static_assert
#define AXIS_CAT2_(a, b) a##b
#define AXIS_CAT_(a, b) AXIS_CAT2_(a, b)
#define _Static_assert(e, m) typedef char AXIS_CAT_(axis_static_assert_, __LINE__)[(e) ? 1 : -1]
#endif
