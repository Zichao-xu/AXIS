/* SPDX-License-Identifier: MIT OR GPL-2.0 */
/* Control interface between axis-tun (kernel mode) and the kernel data paths (D011): the same
 * messages on Linux (generic netlink, one binary attribute), Windows (IOCTL buffers) and macOS (kernel control).
 * Fixed layouts, little-endian hosts, no pointers. */
#pragma once
#if defined(__KERNEL__)
#include <linux/types.h>
typedef __u8 axis_u8; typedef __u16 axis_u16; typedef __u32 axis_u32; typedef __u64 axis_u64;
#elif defined(_MSC_VER) && defined(AXIS_NT_KERNEL)
typedef unsigned __int8 axis_u8; typedef unsigned __int16 axis_u16; typedef unsigned __int32 axis_u32; typedef unsigned __int64 axis_u64;
#else
#include <stdint.h>
typedef uint8_t axis_u8; typedef uint16_t axis_u16; typedef uint32_t axis_u32; typedef uint64_t axis_u64;
#endif

#define AXIS_KIF_VERSION 2
#define AXIS_KIF_AIPS 16
#define AXIS_KIF_DATA_MAX 1600 /* SEND and RAW / FRAME events: handshake messages are 1224 bytes at most */

/* macOS: a kernel control socket (PF_SYSTEM, SYSPROTO_CONTROL) of this name; commands are
 * setsockopt(SYSPROTO_CONTROL, cmd, body), GET_PEER is getsockopt(AXIS_KIF_GETOPT(GET_PEER, peer)),
 * events are the socket's datagrams. The interface is axis(N-1) for the connection's unit N. */
#define AXIS_KIF_KCTL "org.axis.kif"
#define AXIS_KIF_GETOPT(cmd, peer) ((int)((cmd) | (peer) << 8))

/* down: service to kernel */
/* Retire SET_DEV 1. Old drivers ignored the version field. Command 8 is reserved for peer edits. */
enum { AXIS_KIF_SET_DEV = 9, AXIS_KIF_SET_PEER = 2, AXIS_KIF_ADD_KEY, AXIS_KIF_SET_TX, AXIS_KIF_DEL_KEY, AXIS_KIF_SEND,
       AXIS_KIF_GET_PEER, AXIS_KIF_EDIT_PEER };
/* up: kernel to service */
enum { AXIS_KIF_EV_RAW = 1, AXIS_KIF_EV_FRAME, AXIS_KIF_EV_KEY_USED, AXIS_KIF_EV_ROAM };

typedef struct { /* an IPv4 or IPv6 address and port, network order */
    axis_u16 family; /* 4 or 6; 0 = none */
    axis_u16 port;
    axis_u8 addr[16]; /* IPv4 in the first 4 bytes */
} axis_kif_ep;

/* Dual-stack sockets use mapped IPv4. Keep exactly one KIF representation. */
static inline void axis_ep_pack(axis_kif_ep *ep, const void *addr, axis_u16 port) {
    const axis_u8 *a = (const axis_u8 *)addr;
    unsigned i = 0;
    while (i < 10 && !a[i]) i++;
    ep->family = i == 10 && a[10] == 255 && a[11] == 255 ? 4 : 6;
    ep->port = port;
    for (i = 0; i < 16; i++) ep->addr[i] = ep->family == 6 ? a[i] : i < 4 ? a[12+i] : 0;
}
static inline void axis_ep_unpack(void *addr, const axis_kif_ep *ep) {
    axis_u8 *a = (axis_u8 *)addr;
    for (unsigned i = 0; i < 16; i++)
        a[i] = ep->family == 6 ? ep->addr[i] : i < 10 ? 0 : i < 12 ? 255 : ep->addr[i-12];
}

typedef struct { axis_u16 port; axis_u16 pad; axis_u32 version; } axis_kif_dev;

typedef struct { axis_u8 addr[16]; axis_u32 cidr; axis_u16 family; axis_u16 pad; } axis_kif_prefix;

typedef struct {
    axis_u32 peer; /* slot, 0 .. 15 */
    axis_u32 naip;
    axis_kif_prefix aip[AXIS_KIF_AIPS];
    axis_kif_ep ep[2]; /* data endpoints: primary, secondary (duplicated small packets) */
} axis_kif_peer;

typedef struct {
    axis_u32 peer, local_index, remote_index, pad;
    axis_u8 tx[32], rx[32];
} axis_kif_key;

typedef struct { axis_u32 peer, local_index; } axis_kif_txkey; /* SET_TX; DEL_KEY uses local_index */

typedef struct {
    axis_kif_ep to;
    axis_u32 len;
    axis_u8 data[AXIS_KIF_DATA_MAX];
} axis_kif_send;

typedef struct {
    axis_u32 kind;        /* AXIS_KIF_EV_* */
    axis_u32 local_index; /* FRAME, KEY_USED */
    axis_kif_ep from;
    axis_u32 len;         /* RAW: the datagram; FRAME: the opened payload */
    axis_u8 data[AXIS_KIF_DATA_MAX];
} axis_kif_event;

typedef struct {
    axis_u64 tx_packets, tx_bytes, rx_packets, rx_bytes;
    axis_u64 tx_nokey;   /* packets that found no send key (the service starts a handshake) */
    axis_u64 rx_data;    /* opened packets that were not frames */
    axis_kif_ep ep;      /* where data goes now (roaming follows lane 0) */
} axis_kif_stats;
