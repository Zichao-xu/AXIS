/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// AXIS macOS kernel data path (D012): device state. The protocol work is the shared kernel core
// (platform/kernel/kcore.c); this kext is its I/O: an ifnet, a UDP socket, a kernel control
// socket for the service, lane workers that seal and send, and a receiver that opens and delivers.
#pragma once
#include <mach/mach_types.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/socket.h>
#include <sys/sockio.h>
#include <sys/kpi_mbuf.h>
#include <sys/kpi_socket.h>
#include <sys/kern_control.h>
#include <net/if.h>
#include <net/if_types.h>
#include <net/kpi_interface.h>
#include <net/kpi_protocol.h>
#include <net/bpf.h>
#include <netinet/in.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <IOKit/IOLib.h>
#include "kcore.h"

#define AX_MTU 1420
#define AX_BUF 2048                // one datagram: header + packet + tag (no TSO on this interface)
#define AX_SLOTS (AXIS_LANES + 1)  // AEAD copies: lane workers use their lane, the receiver AXIS_LANES
#define AX_TXQ 1024                // packets queued per lane
#define AX_BATCH 32                // packets a worker or the receiver takes per round
#define AX_GAP_NS 1000000ULL       // a gap in a lane's sequence waits at most 1 ms (as Linux and Windows)

typedef struct ax_dev ax_dev;
typedef struct {
    lck_mtx_t *mu;
    uint32_t head, tail; // free-running
    mbuf_t m[AX_TXQ];
    uint8_t peer[AX_TXQ];
    ax_dev *d;
    uint8_t lane;
} ax_txq;

struct ax_dev {
    kc k;                // first: kc_os.h finds the device from it
    lck_rw_t *rw;        // the table: shared by readers, exclusive for kc_cmd
    lck_mtx_t *mu;       // threads, detach, receiver wakeups
    kern_ctl_ref ref;
    uint32_t unit;
    ifnet_t ifp;
    socket_t so;
    uint16_t port;
    volatile int dying, threads, detached, rxwake;
    ax_txq txq[AXIS_LANES];
    axis_reseq reseq[AXIS_LANES];
    void *rout[AX_BATCH + AXIS_RESEQ_WINDOW];
};

void ax_event(ax_dev *d, uint32_t kind, uint32_t lidx, const axis_kif_ep *from, const void *data, uint32_t len);
int ax_bind(ax_dev *d, uint16_t port);                                            // 0 or errno
int ax_send(ax_dev *d, const axis_kif_ep *to, const void *data, uint32_t len);   // 0 or errno
