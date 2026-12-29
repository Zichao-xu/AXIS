/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only */
// Shared state of the AXIS kernel data path (D009 phase 1).
#pragma once
#include <linux/netdevice.h>
#include <net/gro_cells.h>
#include <net/dst_cache.h>
#include "axis/dataplane.h"
#include "axis_uapi.h"
#include "axis_kif.h"

#include "kcore.h"

struct axis_kdev;
struct axis_txq {              // one lane's send queue, drained in order by one work item
    struct sk_buff_head q;
    struct work_struct work;
    struct axis_kdev *ad;
    unsigned lane;
};

// One lane's resequencer on receive (core axis_reseq): packets of one flow can arrive reordered
// (measured: thousands of out-of-order TCP segments per 6 s from a Windows sender), and TCP takes
// reordering for loss. A gap waits at most AXIS_GAP_NS (hrtimer), as in the Windows driver.
struct axis_rxl {
    spinlock_t lock;
    struct hrtimer timer;
    struct axis_kdev *ad;
    axis_reseq r;
    void *out[AXIS_RESEQ_WINDOW + 1];
};

struct axis_kdev {
    kc k;                 // the shared kernel core (platform/kernel/kcore.c): peers, keys, seal / open
    struct dst_cache dst[KC_PEERS][2]; // per peer: the route to its endpoint, IPv4 and IPv6 apart
    struct axis_rxl *rxl; // AXIS_LANES
    u32 listener;         // generic netlink port of the service (0: events dropped)
    struct net_device *dev;
    struct socket *sock;
    u16 port;
    struct gro_cells gro;
    struct axis_txq txq[AXIS_LANES];
};

// SIMD sections around every AEAD use: arm64 saves the FP/SIMD registers in a scoped section,
// x86-64 brackets with kernel_fpu_begin / end (allowed in softirq context on both).
#if defined(CONFIG_ARM64)
#include <asm/simd.h>
#define AXIS_SIMD(stmt) do { scoped_ksimd() { stmt; } } while (0)
#else
#include <asm/fpu/api.h>
#define AXIS_SIMD(stmt) do { kernel_fpu_begin(); stmt; kernel_fpu_end(); } while (0)
#endif
struct axis_kdev *axis_kdev_get(struct net *net, int ifindex);
int axis_kdev_bind(struct axis_kdev *ad, u16 port);
int axis_nl_init(void);
void axis_nl_event(struct axis_kdev *ad, u32 kind, u32 lidx, const axis_kif_ep *from, const void *data, u32 len);
int axis_kdev_send(struct axis_kdev *ad, const axis_kif_ep *to, const void *data, u32 len);
void axis_nl_exit(void);
