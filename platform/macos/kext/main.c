// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// AXIS macOS kernel data path (D012): the I/O around the shared kernel core.
//   control  kernel control socket AXIS_KIF_KCTL (root only); a connection owns one interface
//            axis(N-1) and its UDP socket; the interface goes when the service disconnects
//   send     ifnet output -> the packet's lane queue -> that lane's worker seals a batch (one
//            peer per run) and sends it
//   receive  socket upcall -> the receiver opens a batch, resequences per lane, ifnet_input
#include <mach/kmod.h>
#include <libkern/OSAtomic.h>
#include "axis_xnu.h"

static lck_grp_t *ax_grp;
static kern_ctl_ref ax_ctl;

static uint64_t now_ns(void) {
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns;
}

// ---- events and the service's datagrams ----
void ax_event(ax_dev *d, uint32_t kind, uint32_t lidx, const axis_kif_ep *from, const void *data, uint32_t len) {
    axis_kif_event e;
    if (len > AXIS_KIF_DATA_MAX) return;
    bzero(&e, offsetof(axis_kif_event, data));
    e.kind = kind, e.local_index = lidx, e.len = len;
    e.from = *from;
    if (len) memcpy(e.data, data, len);
    ctl_enqueuedata(d->ref, d->unit, &e, offsetof(axis_kif_event, data) + len, CTL_DATA_EOR); // dropped when full
}

static int send_to(ax_dev *d, const axis_kif_ep *ep, void *data, size_t len) {
    struct sockaddr_in6 to = { .sin6_len = sizeof to, .sin6_family = AF_INET6, .sin6_port = ep->port, .sin6_scope_id = ep->scope };
    struct iovec iov = { .iov_base = data, .iov_len = len };
    struct msghdr msg = { .msg_name = &to, .msg_namelen = sizeof to, .msg_iov = &iov, .msg_iovlen = 1 };
    size_t sent = 0;
    memcpy(&to.sin6_addr, ep->addr, 16);
    return d->so ? sock_send(d->so, &msg, 0, &sent) : ENOTCONN;
}

int ax_send(ax_dev *d, const axis_kif_ep *to, const void *data, uint32_t len) {
    return send_to(d, to, (void *)(uintptr_t)data, len);
}

// ---- send ----
static errno_t ax_output(ifnet_t ifp, mbuf_t m) {
    ax_dev *d = ifnet_softc(ifp);
    size_t len = mbuf_pkthdr_len(m);
    uint8_t ip[44]; // the addresses and the ports of either family
    uint32_t af, n = len < sizeof ip ? (uint32_t)len : (uint32_t)sizeof ip;
    ax_txq *q;
    int pi = -1, ok = 0;
    if (!n || mbuf_copydata(m, 0, n, ip)) goto drop;
    af = ip[0] >> 4 == 6 ? AF_INET6 : AF_INET;
    bpf_tap_out(ifp, DLT_NULL, m, &af, 4);
    if (d->dying || len + AXIS_OVERHEAD > AX_BUF) goto drop;
    lck_rw_lock_shared(d->rw);
    pi = kc_peer_of(&d->k, ip, n);
    ok = pi >= 0 && kc_peer_ready(&d->k, pi); // no key yet: the service starts a handshake
    lck_rw_unlock_shared(d->rw);
    if (!ok) goto drop;
    q = &d->txq[kc_flow_lane(ip, n)];
    lck_mtx_lock(q->mu);
    if (q->head - q->tail < AX_TXQ) {
        q->m[q->head % AX_TXQ] = m, q->peer[q->head % AX_TXQ] = (uint8_t)pi, q->head++;
        m = NULL;
        if (q->head - q->tail == 1) wakeup(q);
    }
    lck_mtx_unlock(q->mu);
    if (!m) return 0;
drop:
    ifnet_stat_increment_out(ifp, 0, 0, 1);
    mbuf_freem(m);
    return 0;
}

static void lane_worker(void *arg, wait_result_t wr) {
    ax_txq *q = arg;
    ax_dev *d = q->d;
    uint8_t *mem = IOMalloc((size_t)AX_BATCH * AX_BUF);
    axis_buf b[AX_BATCH];
    uint8_t peer[AX_BATCH];
    (void)wr;
    while (mem) {
        uint32_t n = 0, i, j;
        lck_mtx_lock(q->mu);
        while (q->head == q->tail && !d->dying) msleep(q, q->mu, PZERO, "axis_tx", NULL);
        if (d->dying) { lck_mtx_unlock(q->mu); break; }
        for (; n < AX_BATCH && q->tail != q->head; n++, q->tail++) {
            mbuf_t m = q->m[q->tail % AX_TXQ];
            size_t len = mbuf_pkthdr_len(m);
            b[n].data = mem + (size_t)n * AX_BUF, b[n].len = (uint32_t)len, b[n].cap = (uint32_t)len + AXIS_OVERHEAD;
            peer[n] = q->peer[q->tail % AX_TXQ];
            mbuf_copydata(m, 0, len, b[n].data + AXIS_HDR_LEN);
            mbuf_freem(m);
        }
        lck_mtx_unlock(q->mu);
        for (i = 0; i < n; i = j) { // runs of one peer: one key and one destination per seal call
            axis_kif_ep to;
            size_t sealed, bytes = 0, k, errs = 0;
            for (j = i + 1; j < n && peer[j] == peer[i]; j++) {}
            lck_rw_lock_shared(d->rw);
            sealed = kc_seal(&d->k, q->lane, peer[i], q->lane, b + i, j - i, &to);
            lck_rw_unlock_shared(d->rw);
            for (k = 0; k < sealed; k++) {
                if (send_to(d, &to, b[i + k].data, b[i + k].len)) errs++;
                else bytes += b[i + k].len;
            }
            ifnet_stat_increment_out(d->ifp, (uint32_t)(sealed - errs), (uint32_t)bytes, (uint32_t)(j - i - sealed + errs));
        }
    }
    if (mem) IOFree(mem, (size_t)AX_BATCH * AX_BUF);
    lck_mtx_lock(d->mu);
    if (--d->threads == 0) wakeup((void *)&d->threads);
    lck_mtx_unlock(d->mu);
    thread_terminate(current_thread());
}

// ax_demux reads the first mbuf. With an empty chain, mbuf_copyback grows only the last one.
static void deliver(ax_dev *d, void **w, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint8_t *ip = (uint8_t *)w[i] + AXIS_HDR_LEN;
        uint32_t pl = kc_ip_len(ip, AX_BUF), af = htonl(ip[0] >> 4 == 6 ? AF_INET6 : AF_INET); // kc_open checked it
        struct ifnet_stat_increment_param st = { .packets_in = 1, .bytes_in = pl };
        mbuf_t m = NULL;
        if (mbuf_allocpacket(MBUF_WAITOK, 4 + pl, &(unsigned int){1}, &m) || mbuf_copyback(m, 0, 4, &af, MBUF_WAITOK) ||
            mbuf_copyback(m, 4, pl, ip, MBUF_WAITOK)) {
            if (m) mbuf_freem(m);
            ifnet_stat_increment_in(d->ifp, 0, 0, 1);
        } else {
            mbuf_pkthdr_setrcvif(m, d->ifp);
            mbuf_pkthdr_setheader(m, mbuf_data(m));
            // authenticated end to end: no checksum check in the stack
            mbuf_set_csum_performed(m, MBUF_CSUM_DID_IP | MBUF_CSUM_IP_GOOD | MBUF_CSUM_DID_DATA | MBUF_CSUM_PSEUDO_HDR, 0xffff);
            bpf_tap_in(d->ifp, DLT_NULL, m, NULL, 0);
            ifnet_input(d->ifp, m, &st);
        }
        IOFree(w[i], AX_BUF);
    }
}

static void ax_upcall(socket_t so, void *cookie, int waitf) {
    ax_dev *d = cookie;
    (void)so, (void)waitf;
    lck_mtx_lock(d->mu);
    d->rxwake = 1;
    wakeup((void *)&d->rxwake);
    lck_mtx_unlock(d->mu);
}

static void receiver(void *arg, wait_result_t wr) {
    ax_dev *d = arg;
    kc_rx r[AX_BATCH];
    (void)wr;
    while (!d->dying) {
        size_t n = 0, held = 0;
        while (n < AX_BATCH && d->so) {
            struct sockaddr_in6 from;
            struct msghdr msg = { .msg_name = &from, .msg_namelen = sizeof from };
            mbuf_t m = NULL;
            size_t len = AX_BUF;
            uint8_t *w;
            if (sock_receivembuf(d->so, &msg, &m, MSG_DONTWAIT, &len) || !m) break;
            len = mbuf_pkthdr_len(m);
            w = len && len <= AX_BUF ? IOMalloc(AX_BUF) : NULL;
            if (w && !mbuf_copydata(m, 0, len, w)) {
                r[n] = (kc_rx){ .w = w, .len = (uint32_t)len, .from = { .port = from.sin6_port, .scope = from.sin6_scope_id } };
                memcpy(r[n++].from.addr, &from.sin6_addr, 16);
            } else if (w) IOFree(w, AX_BUF);
            mbuf_freem(m);
        }
        if (n) {
            lck_rw_lock_shared(d->rw);
            kc_open(&d->k, AXIS_LANES, r, n);
            lck_rw_unlock_shared(d->rw);
        }
        uint64_t now = now_ns();
        for (size_t i = 0; i < n; i++) {
            void *w = r[i].w;
            if (r[i].verdict != KC_RX_DELIVER) {
                if (r[i].verdict != KC_RX_TAKEN) ifnet_stat_increment_in(d->ifp, 0, 0, 1);
                IOFree(w, AX_BUF);
                continue;
            }
            deliver(d, d->rout, axis_reseq_push(&d->reseq[r[i].lane], &w, &r[i].seq, 1, now, AX_GAP_NS, d->rout));
        }
        for (int l = 0; l < AXIS_LANES; l++) {
            if (!d->reseq[l].held) continue;
            deliver(d, d->rout, axis_reseq_flush(&d->reseq[l], now, AX_GAP_NS, 0, d->rout));
            held += d->reseq[l].held;
        }
        if (n == AX_BATCH) continue;
        lck_mtx_lock(d->mu);
        if (!d->rxwake && !d->dying) { // a held gap ends by time, even if nothing else arrives
            struct timespec ts = { 0, (long)AX_GAP_NS };
            msleep((void *)&d->rxwake, d->mu, PZERO, "axis_rx", held ? &ts : NULL);
        }
        d->rxwake = 0;
        lck_mtx_unlock(d->mu);
    }
    for (int l = 0; l < AXIS_LANES; l++) { // nothing more is delivered: free what the resequencers hold
        size_t k = axis_reseq_flush(&d->reseq[l], 0, 0, 1, d->rout);
        while (k) IOFree(d->rout[--k], AX_BUF);
    }
    lck_mtx_lock(d->mu);
    if (--d->threads == 0) wakeup((void *)&d->threads);
    lck_mtx_unlock(d->mu);
    thread_terminate(current_thread());
}

int ax_bind(ax_dev *d, uint16_t port) {
    struct sockaddr_in6 a = { .sin6_len = sizeof a, .sin6_family = AF_INET6, .sin6_port = htons(port) }; // [::], IPv4 too
    int rcv = 4 << 20, off = 0, err;
    thread_t t;
    socket_t so = NULL;
    if (d->so) return d->port == port ? 0 : EBUSY; // one socket per connection
    err = sock_socket(PF_INET6, SOCK_DGRAM, IPPROTO_UDP, ax_upcall, d, &so);
    if (!err) err = sock_setsockopt(so, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
    if (!err) sock_setsockopt(so, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof rcv);
    if (!err) err = sock_bind(so, (struct sockaddr *)&a);
    if (err) {
        if (so) sock_close(so);
        return err;
    }
    d->so = so, d->port = port;
    lck_mtx_lock(d->mu);
    d->threads++;
    lck_mtx_unlock(d->mu);
    if (kernel_thread_start(receiver, d, &t) == KERN_SUCCESS) thread_deallocate(t);
    else {
        lck_mtx_lock(d->mu);
        d->threads--;
        lck_mtx_unlock(d->mu);
        return ENOMEM;
    }
    return 0;
}

// ---- the interface ----
static errno_t ax_demux(ifnet_t ifp, mbuf_t m, char *frame, protocol_family_t *pf) {
    uint32_t af;
    (void)ifp, (void)frame;
    if (mbuf_len(m) < 4) return ENOENT;
    memcpy(&af, mbuf_data(m), 4);
    *pf = ntohl(af);
    return 0;
}
static errno_t ax_add_proto(ifnet_t ifp, protocol_family_t pf, const struct ifnet_demux_desc *dd, uint32_t n) {
    (void)ifp, (void)dd, (void)n;
    return pf == PF_INET || pf == PF_INET6 ? 0 : EPROTONOSUPPORT;
}
static errno_t ax_del_proto(ifnet_t ifp, protocol_family_t pf) { (void)ifp, (void)pf; return 0; }
static errno_t ax_ioctl(ifnet_t ifp, unsigned long cmd, void *data) {
    switch (cmd) {
    case SIOCSIFMTU: return ifnet_set_mtu(ifp, (uint32_t)((struct ifreq *)data)->ifr_mtu);
    case SIOCSIFFLAGS: case SIOCAIFADDR: case SIOCSIFADDR: case SIOCADDMULTI: case SIOCDELMULTI: return 0;
    default: return EOPNOTSUPP;
    }
}
static void ax_detached(ifnet_t ifp) {
    ax_dev *d = ifnet_softc(ifp);
    lck_mtx_lock(d->mu);
    d->detached = 1;
    wakeup((void *)&d->detached);
    lck_mtx_unlock(d->mu);
}

static errno_t ax_proto_input(ifnet_t ifp, protocol_family_t pf, mbuf_t m, char *hdr) {
    (void)ifp, (void)hdr;
    mbuf_adj(m, 4); // the family word ax_demux read
    return proto_input(pf, m);
}
static errno_t ax_pre_output(ifnet_t ifp, protocol_family_t pf, mbuf_t *m, const struct sockaddr *dest, void *route,
                             char *type, char *lladdr) {
    (void)ifp, (void)pf, (void)m, (void)dest, (void)route, (void)type, (void)lladdr;
    return 0;
}
static errno_t ax_plumb(ifnet_t ifp, protocol_family_t pf) {
    // v1: the running kernel exports no ifnet_attach_protocol_v2 to third-party kexts (kmutil, macOS 27.2)
    struct ifnet_attach_proto_param p = { .input = ax_proto_input, .pre_output = ax_pre_output };
    return ifnet_attach_protocol(ifp, pf, &p);
}
static void ax_unplumb(ifnet_t ifp, protocol_family_t pf) { ifnet_detach_protocol(ifp, pf); }
static errno_t plumbers(int on) { // for both families, or for neither
    errno_t err = on ? proto_register_plumber(PF_INET, IFNET_FAMILY_TUN, ax_plumb, ax_unplumb) : 0;
    if (err) return err;
    if (on && !(err = proto_register_plumber(PF_INET6, IFNET_FAMILY_TUN, ax_plumb, ax_unplumb))) return 0;
    if (!on) proto_unregister_plumber(PF_INET6, IFNET_FAMILY_TUN);
    proto_unregister_plumber(PF_INET, IFNET_FAMILY_TUN);
    return err;
}

// ---- a connection: one device ----
static void dev_free(ax_dev *d) {
    for (int l = 0; l < AXIS_LANES; l++) {
        ax_txq *q = &d->txq[l];
        if (!q->mu) continue;
        for (; q->tail != q->head; q->tail++) mbuf_freem(q->m[q->tail % AX_TXQ]);
        lck_mtx_free(q->mu, ax_grp);
    }
    kc_reset(&d->k);
    if (d->rw) lck_rw_free(d->rw, ax_grp);
    if (d->mu) lck_mtx_free(d->mu, ax_grp);
    IOFree(d, sizeof *d);
}

static void dev_stop(ax_dev *d) { // the workers end; then the socket, then the interface
    lck_mtx_lock(d->mu);
    d->dying = 1;
    wakeup((void *)&d->rxwake);
    lck_mtx_unlock(d->mu);
    for (int l = 0; l < AXIS_LANES; l++) {
        lck_mtx_lock(d->txq[l].mu);
        wakeup(&d->txq[l]);
        lck_mtx_unlock(d->txq[l].mu);
    }
    lck_mtx_lock(d->mu);
    while (d->threads) msleep((void *)&d->threads, d->mu, PZERO, "axis_stop", NULL);
    lck_mtx_unlock(d->mu);
    if (d->so) sock_close(d->so), d->so = NULL;
    if (d->ifp) {
        ifnet_detach(d->ifp);
        lck_mtx_lock(d->mu);
        while (!d->detached) msleep((void *)&d->detached, d->mu, PZERO, "axis_detach", NULL);
        lck_mtx_unlock(d->mu);
        ifnet_release(d->ifp), d->ifp = NULL;
    }
}

static errno_t ctl_connect(kern_ctl_ref ref, struct sockaddr_ctl *sac, void **unitinfo) {
    ax_dev *d = IOMalloc(sizeof *d);
    struct ifnet_init_params p = { 0 };
    thread_t t;
    errno_t err;
    if (!d) return ENOMEM;
    bzero(d, sizeof *d);
    d->ref = ref, d->unit = sac->sc_unit;
    d->rw = lck_rw_alloc_init(ax_grp, LCK_ATTR_NULL);
    d->mu = lck_mtx_alloc_init(ax_grp, LCK_ATTR_NULL);
    for (int l = 0; l < AXIS_LANES; l++) {
        d->txq[l].mu = lck_mtx_alloc_init(ax_grp, LCK_ATTR_NULL);
        d->txq[l].d = d, d->txq[l].lane = (uint8_t)l;
        if (!d->txq[l].mu) { dev_free(d); return ENOMEM; }
    }
    if (!d->rw || !d->mu) { dev_free(d); return ENOMEM; }
    p.name = "axis", p.unit = sac->sc_unit - 1, p.family = IFNET_FAMILY_TUN, p.type = IFT_OTHER;
    p.output = ax_output, p.demux = ax_demux, p.add_proto = ax_add_proto, p.del_proto = ax_del_proto;
    p.softc = d, p.ioctl = ax_ioctl, p.detach = ax_detached;
    err = ifnet_allocate(&p, &d->ifp);
    if (err) { dev_free(d); return err; }
    ifnet_set_mtu(d->ifp, AX_MTU);
    ifnet_set_flags(d->ifp, IFF_POINTOPOINT | IFF_MULTICAST | IFF_RUNNING, 0xffff);
    err = ifnet_attach(d->ifp, NULL);
    if (err) { ifnet_release(d->ifp); d->ifp = NULL; dev_free(d); return err; }
    bpfattach(d->ifp, DLT_NULL, 4);
    for (int l = 1; l < AXIS_LANES; l++) { // lanes 1-15: lane 0 is the service's (D011)
        lck_mtx_lock(d->mu);
        d->threads++;
        lck_mtx_unlock(d->mu);
        if (kernel_thread_start(lane_worker, &d->txq[l], &t) == KERN_SUCCESS) thread_deallocate(t);
        else {
            lck_mtx_lock(d->mu);
            d->threads--;
            lck_mtx_unlock(d->mu);
        }
    }
    *unitinfo = d;
    return 0;
}

static errno_t ctl_disconnect(kern_ctl_ref ref, uint32_t unit, void *unitinfo) {
    ax_dev *d = unitinfo;
    (void)ref, (void)unit;
    if (!d) return 0;
    dev_stop(d);
    dev_free(d);
    return 0;
}

static errno_t ctl_setopt(kern_ctl_ref ref, uint32_t unit, void *unitinfo, int opt, void *data, size_t len) {
    (void)ref, (void)unit;
    if (!unitinfo || !data || len > 0xffff) return EINVAL;
    return -kc_cmd(&((ax_dev *)unitinfo)->k, opt, data, (uint32_t)len, NULL, NULL);
}

static errno_t ctl_getopt(kern_ctl_ref ref, uint32_t unit, void *unitinfo, int opt, void *data, size_t *len) {
    axis_kif_txkey m = { .peer = (uint32_t)opt >> 8 };
    uint32_t rl = (uint32_t)*len;
    int err;
    (void)ref, (void)unit;
    if (!unitinfo || (opt & 0xff) != AXIS_KIF_GET_PEER) return EINVAL;
    if (!data) { *len = sizeof(axis_kif_stats); return 0; }
    err = kc_cmd(&((ax_dev *)unitinfo)->k, AXIS_KIF_GET_PEER, &m, sizeof m, data, &rl);
    *len = rl;
    return -err;
}

static errno_t ctl_send(kern_ctl_ref ref, uint32_t unit, void *unitinfo, mbuf_t m, int flags) {
    (void)ref, (void)unit, (void)unitinfo, (void)flags;
    mbuf_freem(m);
    return EOPNOTSUPP; // commands are socket options
}

// ---- load and unload ----
kern_return_t axis_start(kmod_info_t *ki, void *data);
kern_return_t axis_stop(kmod_info_t *ki, void *data);

kern_return_t axis_start(kmod_info_t *ki, void *data) {
    struct kern_ctl_reg r = { .ctl_flags = CTL_FLAG_PRIVILEGED, .ctl_sendsize = 64 << 10, .ctl_recvsize = 1 << 20,
                              .ctl_connect = ctl_connect, .ctl_disconnect = ctl_disconnect, .ctl_send = ctl_send,
                              .ctl_setopt = ctl_setopt, .ctl_getopt = ctl_getopt };
    uint8_t *scratch;
    int bad = 1;
    (void)ki, (void)data;
    axis_aead_setup();
    scratch = IOMalloc(AXIS_SELFTEST_SCRATCH); // the core's known-answer test (D009, D010)
    if (scratch) bad = axis_aead_selftest(scratch), IOFree(scratch, AXIS_SELFTEST_SCRATCH);
    if (bad) {
        printf("axis: AEAD self-test failed (%s)\n", axis_aead_impl());
        return KERN_FAILURE;
    }
    ax_grp = lck_grp_alloc_init("axis", LCK_GRP_ATTR_NULL);
    if (plumbers(1)) {
        printf("axis: a plumber for tunnel interfaces is taken\n");
        lck_grp_free(ax_grp);
        return KERN_FAILURE;
    }
    strlcpy(r.ctl_name, AXIS_KIF_KCTL, sizeof r.ctl_name);
    if (ctl_register(&r, &ax_ctl)) {
        plumbers(0);
        lck_grp_free(ax_grp);
        return KERN_FAILURE;
    }
    printf("axis: kernel data path (D012), aead %s, self-test passed\n", axis_aead_impl());
    return KERN_SUCCESS;
}

kern_return_t axis_stop(kmod_info_t *ki, void *data) {
    (void)ki, (void)data;
    if (ctl_deregister(ax_ctl)) return KERN_FAILURE; // a service is connected
    plumbers(0);
    lck_grp_free(ax_grp);
    return KERN_SUCCESS;
}

extern kern_return_t _start(kmod_info_t *ki, void *data); // libkmod: calls _realmain
extern kern_return_t _stop(kmod_info_t *ki, void *data);
KMOD_EXPLICIT_DECL(org.axis.kext, "0.1", _start, _stop)
__private_extern__ kmod_start_func_t *_realmain = axis_start;
__private_extern__ kmod_stop_func_t *_antimain = axis_stop;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
