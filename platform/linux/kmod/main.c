// SPDX-License-Identifier: MIT OR GPL-2.0
// AXIS Linux kernel data path, phase 1 (D009): an "axis" net device that seals and opens
// AXIS data packets with the core's dataplane.c. Session keys come from userspace over
// generic netlink (nl.c); the handshake stays there. Phase 1 limits: IPv4 inner and outer,
// up to AXIS_KPEERS peers, packets other than data are dropped.
//
// Send: each CPU seals on its own lane (cpu % AXIS_LANES), inline in ndo_start_xmit, so
// senders share no counter and need no reorder queue (D006 lanes, D009).
// Receive: inline in the UDP encap hook, then GRO through gro_cells.
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <linux/if_arp.h>
#include <net/udp_tunnel.h>
#include <net/gro_cells.h>
#include <net/dst_cache.h>
#include <net/route.h>
#include <net/gso.h>
#include <net/ip.h>
#include <net/rtnetlink.h>
#include <net/ip_tunnels.h>
#include <net/udp.h>

#include "axis_k.h"

#define AXIS_KMTU 1420 // inner MTU: same as WireGuard's default (outer IPv6 + UDP + 32 B overhead)
#ifndef AXIS_GSO_MAX
// datagrams per UDP GSO packet: one goes out as a line-rate burst, and 64 (~93 KB) from a 5G port
// overran the switch toward a 2.5G receiver (most of 85570 retransmissions in 8 s were real losses)
#define AXIS_GSO_MAX 16
#endif
#define AXIS_TXQ_MAX 256 // queued items per lane before the sender seals inline

static struct workqueue_struct *axis_wq;

// Configuration runs under RTNL (nl.c); the data path uses RCU only.

static void kp_free_rcu(struct rcu_head *h) {
    struct axis_kp *k = container_of(h, struct axis_kp, rcu);
    int c;
    for_each_possible_cpu(c) {
        axis_aead_wipe(per_cpu_ptr(k->tx, c));
        axis_aead_wipe(per_cpu_ptr(k->rx, c));
    }
    free_percpu(k->tx);
    free_percpu(k->rx);
    axis_keypair_wipe(&k->kp);
    kvfree(k);
}

void axis_kp_put(struct axis_kp *k) {
    if (k) call_rcu(&k->rcu, kp_free_rcu);
}

struct axis_kp *axis_kp_new(const u8 tx[AXIS_KEY_LEN], const u8 rx[AXIS_KEY_LEN], u32 lidx, u32 ridx, u64 seq) {
    struct axis_kp *k = kvzalloc(sizeof *k, GFP_KERNEL);
    int c, err;
    if (!k) return NULL;
    k->tx = alloc_percpu(axis_aead);
    k->rx = alloc_percpu(axis_aead);
    if (!k->tx || !k->rx) goto fail;
    AXIS_SIMD(err = axis_keypair_init(&k->kp, tx, rx, lidx, ridx, seq));
    if (err) goto fail;
    for_each_possible_cpu(c) {
        axis_aead_copy(per_cpu_ptr(k->tx, c), &k->kp.tx);
        axis_aead_copy(per_cpu_ptr(k->rx, c), &k->kp.rx);
    }
    return k;
fail:
    free_percpu(k->tx);
    free_percpu(k->rx);
    kvfree(k);
    return NULL;
}

static struct axis_peer *aip_lookup(struct axis_kdev *ad, __be32 dst) {
    u32 d = ntohl(dst);
    for (int i = 0; i < AXIS_KPEERS; i++) {
        struct axis_peer *p = &ad->peer[i];
        for (int j = 0; j < READ_ONCE(p->naip); j++) {
            u32 m = p->aip[j].cidr ? ~0U << (32 - p->aip[j].cidr) : 0;
            if (((d ^ ntohl(p->aip[j].addr)) & m) == 0) return p;
        }
    }
    return NULL;
}

static bool aip_allows(struct axis_peer *p, __be32 src) {
    u32 s = ntohl(src);
    for (int j = 0; j < READ_ONCE(p->naip); j++) {
        u32 m = p->aip[j].cidr ? ~0U << (32 - p->aip[j].cidr) : 0;
        if (((s ^ ntohl(p->aip[j].addr)) & m) == 0) return true;
    }
    return false;
}

// room for the outer headers in front and the tag behind; linear, writable
static int make_room(struct sk_buff *skb, struct net_device *dev) {
    int head = AXIS_HDR_LEN + sizeof(struct udphdr) + sizeof(struct iphdr) + LL_RESERVED_SPACE(dev);
    int dh = max_t(int, head - (int)skb_headroom(skb), 0);
    int dt = max_t(int, AXIS_TAG_LEN - (int)skb_tailroom(skb), 0);
    if (skb_is_nonlinear(skb) && skb_linearize(skb)) return -ENOMEM;
    if ((dh || dt || skb_cloned(skb)) && pskb_expand_head(skb, ALIGN(dh, 32), dt + 32, GFP_ATOMIC)) return -ENOMEM;
    return 0;
}

static struct rtable *route(struct axis_kdev *ad, struct axis_peer *p, __be32 daddr, __be16 dport, __be32 *saddr) {
    struct rtable *rt = dst_cache_get_ip4(&p->dst, saddr);
    if (!rt) {
        struct flowi4 fl = { .daddr = daddr, .flowi4_proto = IPPROTO_UDP, .fl4_dport = dport,
                             .fl4_sport = htons(ad->port) };
        rt = ip_route_output_flow(sock_net(ad->sock->sk), &fl, ad->sock->sk);
        if (IS_ERR(rt)) {
            DEV_STATS_INC(ad->dev, tx_carrier_errors);
            return NULL;
        }
        *saddr = fl.saddr;
        dst_cache_set_ip4(&p->dst, &rt->dst, *saddr);
    }
    return rt;
}

static void udp_out(struct axis_kdev *ad, struct axis_peer *p, struct sk_buff *skb, __be16 sport) {
    __be32 saddr = 0, daddr = READ_ONCE(p->ep_addr);
    __be16 dport = READ_ONCE(p->ep_port);
    struct rtable *rt = route(ad, p, daddr, dport, &saddr);
    if (!rt) { kfree_skb(skb); return; }
    skb->ip_summed = CHECKSUM_NONE;
    skb->mark = 0;
    skb->dev = NULL; // counted in seal_send; iptunnel_xmit would count skb->dev again
    udp_tunnel_xmit_skb(rt, ad->sock->sk, skb, saddr, daddr, 0, ip4_dst_hoplimit(&rt->dst), 0, sport, dport,
                        false, false, 0);
}

// One UDP GSO packet of n sealed datagrams of w bytes (the last may be shorter): the stack
// below sees one packet instead of n, and segments it at the device (USO) or in software.
static void udp_out_gso(struct axis_kdev *ad, struct axis_peer *p, struct sk_buff *skb, unsigned w, unsigned n,
                        __be16 sport) {
    __be32 saddr = 0, daddr = READ_ONCE(p->ep_addr);
    __be16 dport = READ_ONCE(p->ep_port);
    struct rtable *rt = route(ad, p, daddr, dport, &saddr);
    struct udphdr *uh;
    if (!rt) { kfree_skb(skb); return; }
    uh = skb_push(skb, sizeof *uh);
    skb_reset_transport_header(skb);
    uh->source = sport, uh->dest = dport, uh->len = htons(skb->len), uh->check = 0;
    skb_shinfo(skb)->gso_size = w;
    skb_shinfo(skb)->gso_type = SKB_GSO_UDP_L4;
    skb_shinfo(skb)->gso_segs = n;
    skb->ip_summed = CHECKSUM_PARTIAL;
    udp4_hwcsum(skb, saddr, daddr);
    iptunnel_xmit(ad->sock->sk, rt, skb, saddr, daddr, IPPROTO_UDP, 0, ip4_dst_hoplimit(&rt->dst), 0, false, 0);
}

// A datagram from the service, sent as is from the listening port (handshakes, cookies, RESET,
// the device's sealed frames: D011).
int axis_kdev_send(struct axis_kdev *ad, __be32 daddr, __be16 dport, const void *data, u32 len) {
    struct sock *sk = ad->sock ? ad->sock->sk : NULL;
    struct flowi4 fl = { .daddr = daddr, .flowi4_proto = IPPROTO_UDP, .fl4_dport = dport };
    unsigned head = LL_MAX_HEADER + sizeof(struct iphdr) + sizeof(struct udphdr);
    struct sk_buff *skb;
    struct rtable *rt;
    if (!sk) return -ENOTCONN;
    fl.fl4_sport = htons(ad->port);
    rt = ip_route_output_flow(sock_net(sk), &fl, sk);
    if (IS_ERR(rt)) return PTR_ERR(rt);
    skb = alloc_skb(head + len, GFP_KERNEL);
    if (!skb) { ip_rt_put(rt); return -ENOMEM; }
    skb_reserve(skb, head);
    skb_put_data(skb, data, len);
    local_bh_disable();
    udp_tunnel_xmit_skb(rt, sk, skb, fl.saddr, daddr, 0, ip4_dst_hoplimit(&rt->dst), 0, htons(ad->port), dport, false, false, 0);
    local_bh_enable();
    return 0;
}

// SIMD sections in their own frames: the saved register state is 528 bytes on arm64
static noinline size_t seal_simd(struct axis_kp *k, unsigned lane, axis_buf *b, size_t n) {
    size_t r;
    AXIS_SIMD(r = axis_seal_batch_on(&k->kp, this_cpu_ptr(k->tx), lane, b, n));
    return r;
}

static noinline size_t open_simd(struct axis_kp *k, axis_buf *b, u8 *st) {
    size_t r;
    AXIS_SIMD(r = axis_open_batch_on(&k->kp, this_cpu_ptr(k->rx), b, 1, st));
    return r;
}

struct axis_txs { axis_buf b[AXIS_GSO_MAX]; };
static DEFINE_PER_CPU(struct axis_txs, axis_txs); // used with BH off: xmit and the lane workers

struct axis_cb { struct sk_buff *segs; u32 w; u16 n; u16 peer; };
#define ACB(skb) ((struct axis_cb *)(skb)->cb)

static __be16 lane_port(struct axis_kdev *ad, unsigned lane) { // lanes >= 1 leave from their own port (spec 8.5, D007)
    return htons((u16)(ad->port + lane) ?: ad->port);
}

// Seals one queued item (n datagrams of w bytes, the last may be shorter; n = 1: one packet)
// on lane and sends it. BH off.
static void seal_send(struct axis_kdev *ad, struct sk_buff *skb, unsigned lane) {
    struct axis_txs *t = this_cpu_ptr(&axis_txs);
    struct axis_cb c = *ACB(skb);
    struct axis_peer *p = &ad->peer[c.peer];
    struct axis_kp *k = rcu_dereference_bh(p->tx);
    unsigned i, len = skb->len;

    if (!k) goto drop;
    for (i = 0; i < c.n; i++) {
        unsigned seg = min(c.w, len - i * c.w);
        t->b[i].data = skb->data + i * c.w, t->b[i].len = seg - AXIS_OVERHEAD, t->b[i].cap = seg;
    }
    if (seal_simd(k, lane, t->b, c.n) < c.n) goto drop;
    dev_sw_netstats_tx_add(ad->dev, c.n, len);
    atomic64_add(len, &p->tx_bytes);
    atomic64_add(c.n, &p->tx_packets);
    if (c.n > 1) udp_out_gso(ad, p, skb, c.w, c.n, lane_port(ad, lane));
    else udp_out(ad, p, skb, lane_port(ad, lane));
    goto done;
drop:
    DEV_STATS_INC(ad->dev, tx_dropped);
    kfree_skb(skb);
done:
    while (c.segs) { // the plaintext segments still hold the sender's socket memory (TSQ) until now
        struct sk_buff *nx = c.segs->next;
        skb_mark_not_on_list(c.segs);
        consume_skb(c.segs);
        c.segs = nx;
    }
}

// Lane worker: one lane's queue in order, on a CPU other than the sender's, so a bulk flow
// pipelines (sender: TCP and copy; worker: seal and UDP) as userspace does with threads.
static void lane_work(struct work_struct *w) {
    struct axis_txq *q = container_of(w, struct axis_txq, work);
    struct sk_buff *skb;
    int budget = 16; // items per run with BH off (each up to 64 datagrams)
    rcu_read_lock_bh();
    while (budget-- && (skb = skb_dequeue(&q->q))) seal_send(q->ad, skb, q->lane);
    rcu_read_unlock_bh();
    if (!skb_queue_empty(&q->q)) queue_work(axis_wq, &q->work);
}

// Lane l works on online CPU l mod n, or the next one if that is the sender's own CPU, so the
// lanes of different flows land on different CPUs. Moving a lane's work item between CPUs keeps
// its order: a work item never runs on two CPUs at once and drains one queue.
static void lane_kick(struct axis_txq *q) {
    unsigned n = num_online_cpus(), self = smp_processor_id();
    int cpu = cpumask_nth(q->lane % n, cpu_online_mask);
    if (cpu == self && n > 1) cpu = cpumask_nth((q->lane + 1) % n, cpu_online_mask);
    if (cpu >= nr_cpu_ids) cpu = self;
    queue_work_on(cpu, axis_wq, &q->work);
}

// Segments of one GSO packet copied into one buffer, as the plaintext of one UDP GSO packet.
// NULL if they do not fit that shape (equal sizes, the last may be shorter).
static struct sk_buff *gather(struct net_device *dev, struct sk_buff *segs, unsigned *w, unsigned *n) {
    struct sk_buff *s, *next, *big;
    unsigned total = 0, head, i = 0;
    *w = segs->len + AXIS_OVERHEAD;
    skb_list_walk_safe(segs, s, next) {
        if (i == AXIS_GSO_MAX || (next && s->len + AXIS_OVERHEAD != *w) || s->len + AXIS_OVERHEAD > *w) return NULL;
        i++, total += s->len + AXIS_OVERHEAD;
    }
    if (i < 2) return NULL;
    head = LL_RESERVED_SPACE(dev) + sizeof(struct iphdr) + sizeof(struct udphdr) + 32;
    big = alloc_skb(head + total, GFP_ATOMIC);
    if (!big) return NULL;
    skb_reserve(big, head);
    skb_list_walk_safe(segs, s, next) {
        u8 *at = skb_put(big, s->len + AXIS_OVERHEAD);
        if (s->ip_summed == CHECKSUM_PARTIAL && skb_checksum_help(s)) { kfree_skb(big); return NULL; }
        skb_copy_bits(s, 0, at + AXIS_HDR_LEN, s->len);
    }
    *n = i;
    return big;
}

// single packets (and runs that do not fit one UDP GSO packet): inline on this CPU unless the
// lane has queued work, which they must not overtake
static void xmit_list(struct axis_kdev *ad, struct axis_peer *p, struct axis_txq *q, unsigned lane, struct sk_buff *segs) {
    struct net_device *dev = ad->dev;
    struct sk_buff *s, *next;
    skb_list_walk_safe(segs, s, next) {
        skb_mark_not_on_list(s);
        if ((s->ip_summed == CHECKSUM_PARTIAL && skb_checksum_help(s)) || make_room(s, dev)) {
            DEV_STATS_INC(dev, tx_dropped);
            kfree_skb(s);
            continue;
        }
        skb_push(s, AXIS_HDR_LEN);
        skb_put(s, AXIS_TAG_LEN);
        *ACB(s) = (struct axis_cb){ .w = s->len, .n = 1, .peer = p - ad->peer };
        if (!skb_queue_empty(&q->q) && skb_queue_len(&q->q) < AXIS_TXQ_MAX) {
            skb_queue_tail(&q->q, s);
            lane_kick(q);
        } else seal_send(ad, s, lane);
    }
}

static netdev_tx_t axis_xmit(struct sk_buff *skb, struct net_device *dev) {
    struct axis_kdev *ad = netdev_priv(dev);
    struct sk_buff *segs;
    struct axis_peer *p;
    struct axis_txq *q;
    unsigned lane, w, n;

    if (skb->protocol != htons(ETH_P_IP) || !pskb_network_may_pull(skb, sizeof(struct iphdr)) || !ad->sock)
        goto drop;
    p = aip_lookup(ad, ip_hdr(skb)->daddr);
    if (!p) goto drop;
    if (!READ_ONCE(p->ep_addr) || !rcu_access_pointer(p->tx)) { // the service starts a handshake (D011)
        atomic64_inc(&p->tx_nokey);
        goto drop;
    }
    // one inner flow, one lane, on both ends: no reordering inside a flow, and the lanes'
    // outer ports spread flows over the receiver's queues (D007)
    // lanes 1..15: lane 0 is the service's, which seals its control frames there (D011)
    lane = 1 + skb_get_hash(skb) % (AXIS_LANES - 1);
    q = &ad->txq[lane];

    if (!skb_is_gso(skb)) {
        skb_mark_not_on_list(skb);
        xmit_list(ad, p, q, lane, skb);
        return NETDEV_TX_OK;
    }
    segs = skb_gso_segment(skb, 0);
    if (IS_ERR_OR_NULL(segs)) goto drop;
    consume_skb(skb);
    while (segs) { // runs of at most AXIS_GSO_MAX segments, each one UDP GSO packet
        struct sk_buff *run = segs, *last = segs, *big;
        unsigned k = 1;
        while (k < AXIS_GSO_MAX && last->next) last = last->next, k++;
        segs = last->next, last->next = NULL;
        big = gather(dev, run, &w, &n);
        if (!big) {
            xmit_list(ad, p, q, lane, run);
            continue;
        }
        *ACB(big) = (struct axis_cb){ .segs = run, .w = w, .n = n, .peer = p - ad->peer };
        if (skb_queue_len(&q->q) < AXIS_TXQ_MAX) {
            skb_queue_tail(&q->q, big);
            lane_kick(q);
        } else seal_send(ad, big, lane); // the worker is behind: the sender does the work
    }
    return NETDEV_TX_OK;
drop:
    DEV_STATS_INC(dev, tx_dropped);
    kfree_skb(skb);
    return NETDEV_TX_OK;
}

struct axis_kp *axis_kp_find(struct axis_peer *p, u32 lidx) {
    for (int j = 0; j < AXIS_KKEYS; j++) {
        struct axis_kp *k = rcu_dereference_check(p->key[j], lockdep_rtnl_is_held());
        if (k && k->kp.local_index == lidx) return k;
    }
    return NULL;
}

static struct axis_kp *kp_by_index(struct axis_kdev *ad, u32 idx, struct axis_peer **pp) {
    for (int i = 0; i < AXIS_KPEERS; i++) {
        struct axis_kp *k = axis_kp_find(&ad->peer[i], idx);
        if (k) return *pp = &ad->peer[i], k;
    }
    return NULL;
}

#define AXIS_GAP_NS 1000000 // a gap in a lane's sequence waits at most 1 ms (as the Windows driver)

static void rx_up(struct axis_kdev *ad, void **out, size_t n) {
    for (size_t i = 0; i < n; i++) gro_cells_receive(&ad->gro, out[i]);
}

static void rx_deliver(struct axis_kdev *ad, unsigned lane, struct sk_buff *skb, u64 seq) {
    struct axis_rxl *l = &ad->rxl[lane];
    void *in = skb;
    size_t n;
    spin_lock(&l->lock);
    n = axis_reseq_push(&l->r, &in, &seq, 1, ktime_get_ns(), AXIS_GAP_NS, l->out);
    rx_up(ad, l->out, n);
    if (l->r.held && !hrtimer_active(&l->timer))
        hrtimer_start(&l->timer, ns_to_ktime(AXIS_GAP_NS), HRTIMER_MODE_REL_SOFT);
    spin_unlock(&l->lock);
}

static enum hrtimer_restart rx_gap(struct hrtimer *t) { // a gap waited long enough: skip it
    struct axis_rxl *l = container_of(t, struct axis_rxl, timer);
    enum hrtimer_restart r = HRTIMER_NORESTART;
    spin_lock(&l->lock);
    rx_up(l->ad, l->out, axis_reseq_flush(&l->r, ktime_get_ns(), AXIS_GAP_NS, 0, l->out));
    if (l->r.held) hrtimer_forward_now(t, ns_to_ktime(AXIS_GAP_NS)), r = HRTIMER_RESTART;
    spin_unlock(&l->lock);
    return r;
}

// UDP encap hook: skb->data is the UDP header. 0 = consumed.
static int axis_udp_recv(struct sock *sk, struct sk_buff *skb) {
    struct axis_kdev *ad = rcu_dereference_sk_user_data(sk);
    unsigned lane;
    u64 seq;
    struct net_device *dev;
    struct axis_peer *p;
    struct axis_kp *k;
    struct iphdr *ip;
    axis_buf b;
    __be32 src;
    __be16 sport;
    u8 st, *h;
    u32 idx;
    size_t ok;
    p = NULL;

    if (!ad) goto drop;
    dev = ad->dev;
    if (skb_linearize(skb) || skb->len < sizeof(struct udphdr) + 1) goto drop;
    h = skb->data + sizeof(struct udphdr);
    src = ip_hdr(skb)->saddr;
    sport = udp_hdr(skb)->source;
    // handshakes, cookies, RESET, and data for an index we do not hold go to the service (D011)
    k = h[0] == AXIS_MSG_DATA && skb->len >= sizeof(struct udphdr) + AXIS_OVERHEAD
            ? kp_by_index(ad, get_unaligned_le32(h + 4), &p) : NULL;
    if (!k) {
        atomic64_inc(&ad->rx_other);
        axis_nl_event(ad, AXIS_KIF_EV_RAW, 0, src, sport, h, skb->len - sizeof(struct udphdr));
        goto drop;
    }
    idx = k->kp.local_index;
    lane = h[15] % AXIS_LANES;
    seq = get_unaligned_le64(h + 8) & AXIS_SEQ_MASK; // in the clear; trusted only once the packet opens
    __skb_pull(skb, sizeof(struct udphdr));
    b.data = skb->data, b.len = skb->len, b.cap = skb->len;
    ok = open_simd(k, &b, &st);
    if (!ok) { DEV_STATS_INC(dev, rx_crc_errors); goto drop; }
    if (!atomic_xchg(&k->used, 1)) axis_nl_event(ad, AXIS_KIF_EV_KEY_USED, idx, src, sport, NULL, 0); // key confirmation
    atomic64_inc(&p->rx_packets);
    // the peer's address follows lane 0 (spec 8.5: other lanes leave from ephemeral ports)
    if (h[15] == 0 && (src != READ_ONCE(p->ep_addr) || sport != READ_ONCE(p->ep_port))) {
        WRITE_ONCE(p->ep_addr, src);
        WRITE_ONCE(p->ep_port, sport);
        dst_cache_reset(&p->dst);
    }
    __skb_pull(skb, AXIS_HDR_LEN);
    skb_trim(skb, b.len);
    if (b.len == 0 || skb->data[0] == 0x00) { // keepalive or control frame: the service's
        atomic64_inc(&ad->rx_ctl);
        axis_nl_event(ad, AXIS_KIF_EV_FRAME, idx, src, sport, skb->data, b.len);
        consume_skb(skb);
        return 0;
    }
    atomic64_inc(&p->rx_data);
    if (b.len < sizeof(struct iphdr)) goto drop;
    ip = (struct iphdr *)skb->data;
    if (ip->version != 4 || ntohs(ip->tot_len) > b.len || !aip_allows(p, ip->saddr)) {
        DEV_STATS_INC(dev, rx_errors);
        goto drop;
    }
    skb_trim(skb, ntohs(ip->tot_len));
    atomic64_add(b.len + AXIS_OVERHEAD, &p->rx_bytes);
    skb_scrub_packet(skb, true);
    skb->dev = dev;
    skb->protocol = htons(ETH_P_IP);
    skb->pkt_type = PACKET_HOST;
    skb->ip_summed = CHECKSUM_UNNECESSARY; // authenticated end to end
    skb->csum_level = ~0;
    skb_reset_mac_header(skb);
    skb_reset_network_header(skb);
    skb_probe_transport_header(skb);
    dev_sw_netstats_rx_add(dev, skb->len);
    rx_deliver(ad, lane, skb, seq);
    return 0;
drop:
    kfree_skb(skb);
    return 0;
}

int axis_kdev_bind(struct axis_kdev *ad, u16 port) {
    struct udp_port_cfg pc = { .family = AF_INET, .local_ip.s_addr = htonl(INADDR_ANY),
                               .local_udp_port = htons(port) };
    struct udp_tunnel_sock_cfg tc = { .sk_user_data = ad, .encap_type = 1, .encap_rcv = axis_udp_recv };
    struct socket *sock;
    int err = udp_sock_create(dev_net(ad->dev), &pc, &sock);
    if (err) return err;
    if (ad->sock) {
        udp_tunnel_sock_release(ad->sock);
        synchronize_net();
    }
    // the second parameter became struct sock * in later 7.0 builds: pick by the function's type
    setup_udp_tunnel_sock(dev_net(ad->dev),
                          _Generic(&setup_udp_tunnel_sock,
                                   void (*)(struct net *, struct socket *, struct udp_tunnel_sock_cfg *): sock,
                                   default: sock->sk),
                          &tc);
    ad->sock = sock;
    ad->port = port;
    return 0;
}

static void axis_free_res(struct axis_kdev *ad) {
    if (ad->rxl) { // no receive any more: drop what the resequencers hold
        for (int l = 0; l < AXIS_LANES; l++) {
            hrtimer_cancel(&ad->rxl[l].timer);
            for (int k = 0; k < AXIS_RESEQ_WINDOW; k++)
                if (ad->rxl[l].r.hold[k]) kfree_skb(ad->rxl[l].r.hold[k]);
        }
        kvfree(ad->rxl);
        ad->rxl = NULL;
    }
    for (int i = 0; i < AXIS_KPEERS; i++) {
        for (int j = 0; j < AXIS_KKEYS; j++) {
            axis_kp_put(rcu_dereference_protected(ad->peer[i].key[j], 1));
            RCU_INIT_POINTER(ad->peer[i].key[j], NULL);
        }
        RCU_INIT_POINTER(ad->peer[i].tx, NULL);
        dst_cache_destroy(&ad->peer[i].dst);
    }
    gro_cells_destroy(&ad->gro);
}

static int axis_dev_init(struct net_device *dev) {
    struct axis_kdev *ad = netdev_priv(dev);
    ad->dev = dev;
    ad->rxl = kvzalloc(AXIS_LANES * sizeof(*ad->rxl), GFP_KERNEL);
    if (!ad->rxl) return -ENOMEM;
    for (int l = 0; l < AXIS_LANES; l++) {
        spin_lock_init(&ad->rxl[l].lock);
        ad->rxl[l].ad = ad;
        hrtimer_setup(&ad->rxl[l].timer, rx_gap, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);
    }
    for (int i = 0; i < AXIS_KPEERS; i++)
        if (dst_cache_init(&ad->peer[i].dst, GFP_KERNEL)) goto fail;
    if (gro_cells_init(&ad->gro, dev)) goto fail;
    for (int l = 0; l < AXIS_LANES; l++) {
        skb_queue_head_init(&ad->txq[l].q);
        INIT_WORK(&ad->txq[l].work, lane_work);
        ad->txq[l].ad = ad, ad->txq[l].lane = l;
    }
    return 0;
fail:
    axis_free_res(ad);
    return -ENOMEM;
}

static void axis_uninit(struct net_device *dev) {
    struct axis_kdev *ad = netdev_priv(dev);
    for (int l = 0; l < AXIS_LANES; l++) {
        struct sk_buff *skb;
        cancel_work_sync(&ad->txq[l].work);
        while ((skb = skb_dequeue(&ad->txq[l].q))) {
            kfree_skb_list(ACB(skb)->segs);
            kfree_skb(skb);
        }
    }
    if (ad->sock) udp_tunnel_sock_release(ad->sock), ad->sock = NULL;
    synchronize_net();
    axis_free_res(ad);
}

static const struct net_device_ops axis_ops = {
    .ndo_init = axis_dev_init,
    .ndo_uninit = axis_uninit,
    .ndo_start_xmit = axis_xmit,
    .ndo_get_stats64 = dev_get_tstats64,
};

#define AXIS_FEATURES (NETIF_F_HW_CSUM | NETIF_F_RXCSUM | NETIF_F_SG | NETIF_F_GSO | NETIF_F_GSO_SOFTWARE | NETIF_F_HIGHDMA)

static void axis_setup(struct net_device *dev) {
    dev->netdev_ops = &axis_ops;
    dev->header_ops = NULL;
    dev->hard_header_len = 0;
    dev->addr_len = 0;
    dev->needed_headroom = AXIS_HDR_LEN + sizeof(struct udphdr) + sizeof(struct iphdr) + 32;
    dev->needed_tailroom = AXIS_TAG_LEN;
    dev->type = ARPHRD_NONE;
    dev->flags = IFF_POINTOPOINT | IFF_NOARP;
    dev->priv_flags |= IFF_NO_QUEUE;
    dev->lltx = true;
    dev->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS;
    dev->features |= AXIS_FEATURES;
    dev->hw_features |= AXIS_FEATURES;
    dev->hw_enc_features |= AXIS_FEATURES;
    dev->mtu = AXIS_KMTU;
    dev->min_mtu = 576;
    dev->max_mtu = 65535 - AXIS_OVERHEAD - sizeof(struct udphdr) - sizeof(struct iphdr);
    dev->needs_free_netdev = true;
}

static int axis_newlink(struct net_device *dev, struct rtnl_newlink_params *params, struct netlink_ext_ack *extack) {
    return register_netdevice(dev);
}

static struct rtnl_link_ops axis_link_ops __read_mostly = {
    .kind = "axis",
    .priv_size = sizeof(struct axis_kdev),
    .setup = axis_setup,
    .newlink = axis_newlink,
};

struct axis_kdev *axis_kdev_get(struct net *net, int ifindex) { // under RTNL
    struct net_device *dev = __dev_get_by_index(net, ifindex);
    return dev && dev->rtnl_link_ops == &axis_link_ops ? netdev_priv(dev) : NULL;
}

static int __init axis_init(void) {
    int err;
    u8 *scratch;
    int bad = 1;
    axis_aead_setup();
    if (axis_aead_impl()[0] == 'n') return -ENODEV; // "none (needs AES-NI and PCLMULQDQ)"
#if defined(CONFIG_ARM64)
    if (!cpu_have_named_feature(AES) || !cpu_have_named_feature(PMULL)) return -ENODEV;
#endif
    scratch = kmalloc(AXIS_SELFTEST_SCRATCH, GFP_KERNEL); // the core's known-answer test (D009, D010)
    if (scratch) AXIS_SIMD(bad = axis_aead_selftest(scratch));
    kfree(scratch);
    if (bad) {
        pr_err("axis: AEAD self-test failed (%s)\n", axis_aead_impl());
        return -ENODEV;
    }
    axis_wq = alloc_workqueue("axis_tx", WQ_HIGHPRI | WQ_MEM_RECLAIM, 0);
    if (!axis_wq) return -ENOMEM;
    err = axis_nl_init();
    if (err) { destroy_workqueue(axis_wq); return err; }
    err = rtnl_link_register(&axis_link_ops);
    if (err) axis_nl_exit(), destroy_workqueue(axis_wq);
    else pr_info("axis: kernel data path (D009 phase 1), aead %s, self-test passed\n", axis_aead_impl());
    return err;
}

static void __exit axis_exit(void) {
    rtnl_link_unregister(&axis_link_ops);
    axis_nl_exit();
    destroy_workqueue(axis_wq);
    rcu_barrier();
}

module_init(axis_init);
module_exit(axis_exit);
MODULE_LICENSE("Dual MIT/GPL");
MODULE_DESCRIPTION("AXIS secure tunnel: kernel data path (prototype)");
MODULE_ALIAS_RTNL_LINK("axis");
