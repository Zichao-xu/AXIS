/* SPDX-License-Identifier: MIT OR GPL-2.0 */
/* Generic netlink interface of the AXIS kernel data path (D009 phase 1). Shared with userspace. */
#pragma once
#define AXIS_GENL_NAME "axis"
#define AXIS_GENL_VERSION 1

enum { AXIS_CMD_UNSPEC, AXIS_CMD_SET_DEV, AXIS_CMD_SET_PEER, AXIS_CMD_GET_PEER, __AXIS_CMD_MAX };

enum {
    AXIS_A_UNSPEC,
    AXIS_A_IFINDEX, /* u32 */
    AXIS_A_PORT,    /* u16: listening UDP port (SET_DEV) */
    AXIS_A_PEER,    /* u32: peer slot */
    AXIS_A_TXKEY,   /* 32 bytes: session send key (installing one rotates cur -> prev) */
    AXIS_A_RXKEY,   /* 32 bytes */
    AXIS_A_LIDX,    /* u32: local session index */
    AXIS_A_RIDX,    /* u32: remote session index */
    AXIS_A_EPADDR,  /* u32, network order */
    AXIS_A_EPPORT,  /* u16, network order */
    AXIS_A_AIPS,    /* array of {u32 addr (network order), u32 cidr} */
    AXIS_A_TXBYTES, /* u64 (GET_PEER reply) */
    AXIS_A_RXBYTES, /* u64 */
    AXIS_A_RXOTHER, /* u64: non-data messages dropped by the device */
    AXIS_A_RXCTL,   /* u64: keepalives and control frames */
    __AXIS_A_MAX
};
#define AXIS_A_MAX (__AXIS_A_MAX - 1)
