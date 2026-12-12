// SPDX-License-Identifier: MIT OR GPL-2.0
// Shared state of the AXIS kernel data path (D009 phase 1).
#pragma once
#include <linux/netdevice.h>
#include <net/gro_cells.h>
#include <net/dst_cache.h>
#include "axis/dataplane.h"
#include "axis_uapi.h"
#include "axis_kif.h"

#define AXIS_KPEERS 16
#define AXIS_KAIPS AXIS_KIF_AIPS
#define AXIS_KKEYS 3 // keypairs a peer holds: the sending one and the ones around a rekey

struct axis_kp {               // one session's keypair and per-CPU AEAD copies
    struct axis_keypair kp;
    atomic_t used;             // KEY_USED reported
    axis_aead __percpu *tx, *rx;
    struct rcu_head rcu;
};

struct axis_peer {
    struct axis_kp __rcu *key[AXIS_KKEYS]; // received under any of them (D011)
    struct axis_kp __rcu *tx;              // data is sealed under this one (SET_TX)
    __be32 ep_addr;
    __be16 ep_port;
    struct dst_cache dst;
    int naip;
    struct { __be32 addr; u8 cidr; } aip[AXIS_KAIPS];
    atomic64_t tx_bytes, rx_bytes, tx_packets, rx_packets, tx_nokey, rx_data;
};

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
    struct axis_rxl *rxl; // AXIS_LANES
    u32 listener;         // generic netlink port of the service (0: events dropped)
    struct net_device *dev;
    struct socket *sock;
    u16 port;
    struct gro_cells gro;
    atomic64_t rx_other, rx_ctl; // non-data messages dropped; keepalives and control frames
    struct axis_peer peer[AXIS_KPEERS];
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
struct axis_kp *axis_kp_new(const u8 tx[AXIS_KEY_LEN], const u8 rx[AXIS_KEY_LEN], u32 lidx, u32 ridx, u64 seq);
void axis_kp_put(struct axis_kp *k);
struct axis_kdev *axis_kdev_get(struct net *net, int ifindex);
int axis_kdev_bind(struct axis_kdev *ad, u16 port);
int axis_nl_init(void);
void axis_nl_event(struct axis_kdev *ad, u32 kind, u32 lidx, __be32 src, __be16 sport, const void *data, u32 len);
int axis_kdev_send(struct axis_kdev *ad, __be32 daddr, __be16 dport, const void *data, u32 len);
struct axis_kp *axis_kp_find(struct axis_peer *p, u32 lidx); // under RTNL or RCU
void axis_nl_exit(void);
