/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
/* Generic netlink transport of the AXIS kernel control interface (D011, platform/kernel/axis_kif.h):
 * commands are the AXIS_KIF_* numbers, each with the interface index and one message struct;
 * events come back as AXIS_CMD_EVENT unicast to the port that sent SET_DEV. */
#pragma once
#define AXIS_GENL_NAME "axis"
#define AXIS_GENL_VERSION 2
#define AXIS_CMD_EVENT 16
enum { AXIS_A_UNSPEC, AXIS_A_IFINDEX /* u32 */, AXIS_A_MSG /* an axis_kif_* struct */, __AXIS_A_MAX };
#define AXIS_A_MAX (__AXIS_A_MAX - 1)
