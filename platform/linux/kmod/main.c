// SPDX-License-Identifier: MIT OR GPL-2.0
// AXIS IPv4/IPv6 net device. The service supplies session keys over
// generic netlink. Flow lanes send UDP batches, receive uses GRO cells.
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
#include <net/ip6_route.h>
#include <net/ip6_checksum.h>
#include <net/ip6_tunnel.h>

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

// room for the outer headers in front and the tag behind; linear, writable
static int make_room(struct sk_buff *skb, struct net_device *dev) {
    int head = AXIS_HDR_LEN + sizeof(struct udphdr) + sizeof(struct ipv6hdr) + LL_RESERVED_SPACE(dev);
    int dh = max_t(int, head - (int)skb_headroom(skb), 0);
    int dt = max_t(int, AXIS_TAG_LEN - (int)skb_tailroom(skb), 0);
    if (skb_is_nonlinear(skb) && skb_linearize(skb)) return -ENOMEM;
    if ((dh || dt || skb_cloned(skb)) && pskb_expand_head(skb, ALIGN(dh, 32), dt + 32, GFP_ATOMIC)) return -ENOMEM;
    return 0;
}

static struct rtable *route(struct axis_kdev *ad, int pi, __be32 daddr, __be16 dport, __be32 *saddr) {
    struct rtable *rt = dst_cache_get_ip4(&ad->dst[pi], saddr);
    if (!rt) {
        struct flowi4 fl = { .daddr = daddr, .flowi4_proto = IPPROTO_UDP, .fl4_dport = dport,
                             .fl4_sport = htons(ad->port) };
        rt = ip_route_output_flow(sock_net(ad->sock->sk), &fl, ad->sock->sk);
        if (IS_ERR(rt)) {
            DEV_STATS_INC(ad->dev, tx_carrier_errors);
            return NULL;
        }
        *saddr = fl.saddr;
        const axis_kif_ep *ep = &ad->k.peer[pi].ep;
        read_seqlock_excl_bh(&ad->endpoints);
        if (ep->family == 4 && ep->port == dport && !memcmp(ep->addr, &daddr, 4))
            dst_cache_set_ip4(&ad->dst[pi], &rt->dst, *saddr);
        read_sequnlock_excl_bh(&ad->endpoints);
    }
    return rt;
}

static void udp_out(struct axis_kdev *ad, int pi, __be32 daddr, __be16 dport, struct sk_buff *skb, __be16 sport) {
    __be32 saddr = 0;
    struct rtable *rt = route(ad, pi, daddr, dport, &saddr);
    if (!rt) { kfree_skb(skb); return; }
    skb->ip_summed = CHECKSUM_NONE;
    skb->mark = 0;
    skb->dev = NULL; // counted in seal_send; iptunnel_xmit would count skb->dev again
    udp_tunnel_xmit_skb(rt, ad->sock->sk, skb, saddr, daddr, 0, ip4_dst_hoplimit(&rt->dst), 0, sport, dport,
                        false, false, 0);
}

// One UDP GSO packet of n sealed datagrams of w bytes (the last may be shorter): the stack
// below sees one packet instead of n, and segments it at the device (USO) or in software.
static void udp_out_gso(struct axis_kdev *ad, int pi, __be32 daddr, __be16 dport, struct sk_buff *skb, unsigned w,
                        unsigned n, __be16 sport) {
    __be32 saddr = 0;
    struct rtable *rt = route(ad, pi, daddr, dport, &saddr);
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

// IPv6 requires a UDP checksum. Prepare the pseudo-header for the NIC or
// software segmentation so each UDP segment gets its own checksum.
static int udp_out6(struct axis_kdev *ad, int pi, const axis_kif_ep *to, struct sk_buff *skb,
                    unsigned w, unsigned n, __be16 sport) {
#if IS_ENABLED(CONFIG_IPV6)
    struct sock *sk = ad->sock6 ? ad->sock6->sk : NULL;
    struct flowi6 fl = { .flowi6_proto = IPPROTO_UDP, .fl6_sport = sport, .fl6_dport = to->port };
    struct dst_entry *dst;
    struct udphdr *uh;
    struct ipv6hdr *ip;
    if (!sk) { kfree_skb(skb); return -EAFNOSUPPORT; }
    memcpy(&fl.daddr, to->addr, 16);
    dst = dst_cache_get_ip6(&ad->dst6[pi], &fl.saddr);
    if (!dst) {
        dst = ip6_dst_lookup_flow(sock_net(sk), sk, &fl, NULL);
        if (IS_ERR(dst)) { kfree_skb(skb); return PTR_ERR(dst); }
        // A queued packet for a previous endpoint must not seed the new cache.
        read_seqlock_excl_bh(&ad->endpoints);
        if (!memcmp(to, &ad->k.peer[pi].ep, sizeof *to))
            dst_cache_set_ip6(&ad->dst6[pi], dst, &fl.saddr);
        read_sequnlock_excl_bh(&ad->endpoints);
    }
    if (dst->dev == ad->dev || skb_cow_head(skb, LL_RESERVED_SPACE(dst->dev) + dst->header_len +
                                             sizeof(*ip) + sizeof(*uh))) {
        dst_release(dst);
        kfree_skb(skb);
        return -EHOSTUNREACH;
    }
    skb_dst_drop(skb);
    skb_dst_set(skb, dst);
    skb->dev = NULL;
    skb->mark = 0;
    uh = skb_push(skb, sizeof *uh);
    skb_reset_transport_header(skb);
    uh->source = sport, uh->dest = to->port, uh->len = htons(skb->len);
    uh->check = ~csum_ipv6_magic(&fl.saddr, &fl.daddr, skb->len, IPPROTO_UDP, 0);
    skb->ip_summed = CHECKSUM_PARTIAL;
    skb->csum_start = skb_transport_header(skb) - skb->head;
    skb->csum_offset = offsetof(struct udphdr, check);
    if (n > 1) {
        skb_shinfo(skb)->gso_size = w;
        skb_shinfo(skb)->gso_type = SKB_GSO_UDP_L4;
        skb_shinfo(skb)->gso_segs = n;
    }
    ip = skb_push(skb, sizeof *ip);
    skb_reset_network_header(skb);
    ip6_flow_hdr(ip, 0, 0);
    ip->nexthdr = IPPROTO_UDP;
    ip->hop_limit = ip6_dst_hoplimit(dst);
    ip->saddr = fl.saddr, ip->daddr = fl.daddr;
    skb->protocol = htons(ETH_P_IPV6);
    ip6tunnel_xmit(sk, skb, NULL, 0);
    return 0;
#else
    kfree_skb(skb);
    return -EAFNOSUPPORT;
#endif
}

// Handshakes and control frames run in process context.
int axis_kdev_send(struct axis_kdev *ad, const axis_kif_ep *to, const void *data, u32 len) {
    struct sockaddr_in v4 = { .sin_family = AF_INET, .sin_port = to->port };
    struct sockaddr_in6 v6 = { .sin6_family = AF_INET6, .sin6_port = to->port };
    struct socket *sock = to->family == 6 ? ad->sock6 : ad->sock;
    struct kvec vec = { .iov_base = (void *)data, .iov_len = len };
    struct msghdr msg = { .msg_flags = MSG_DONTWAIT };
    int ret;
    if (!sock) return -EAFNOSUPPORT;
    if (to->family == 6) {
        memcpy(&v6.sin6_addr, to->addr, 16);
        msg.msg_name = &v6, msg.msg_namelen = sizeof v6;
    } else {
        memcpy(&v4.sin_addr, to->addr, 4);
        msg.msg_name = &v4, msg.msg_namelen = sizeof v4;
    }
    ret = kernel_sendmsg(sock, &msg, &vec, 1, len);
    return ret < 0 ? ret : 0;
}

struct axis_txs { axis_buf b[AXIS_GSO_MAX]; };
static DEFINE_PER_CPU(struct axis_txs, axis_txs); // used with BH off: xmit and the lane workers

struct axis_cb { struct sk_buff *segs; u32 w, generation; u16 n; u16 peer; };
#define ACB(skb) ((struct axis_cb *)(skb)->cb)

static __be16 lane_port(struct axis_kdev *ad, unsigned lane) { // lanes >= 1 leave from their own port (spec 8.5, D007)
    return htons((u16)(ad->port + lane) ?: ad->port);
}

// Seals one queued item (n datagrams of w bytes, the last may be shorter; n = 1: one packet)
// on lane and sends it. BH off.
static void seal_send(struct axis_kdev *ad, struct sk_buff *skb, unsigned lane) {
    struct axis_txs *t = this_cpu_ptr(&axis_txs);
    struct axis_cb c = *ACB(skb);
    unsigned i, len = skb->len;
    axis_kif_ep to;
    __be32 daddr;
    __be16 dport;

    for (i = 0; i < c.n; i++) {
        unsigned seg = min(c.w, len - i * c.w);
        t->b[i].data = skb->data + i * c.w, t->b[i].len = seg - AXIS_OVERHEAD, t->b[i].cap = seg;
    }
    if (c.generation != READ_ONCE(ad->k.peer[c.peer].generation)) goto drop;
    if (kc_seal(&ad->k, smp_processor_id(), c.peer, lane, t->b, c.n, &to) < c.n) goto drop;
    dev_sw_netstats_tx_add(ad->dev, c.n, len);
    if (to.family == 6) {
        if (udp_out6(ad, c.peer, &to, skb, c.w, c.n, lane_port(ad, lane))) DEV_STATS_INC(ad->dev, tx_errors);
        goto done;
    }
    memcpy(&daddr, to.addr, 4);
    dport = to.port;
    if (c.n > 1) udp_out_gso(ad, c.peer, (__be32)daddr, (__be16)dport, skb, c.w, c.n, lane_port(ad, lane));
    else udp_out(ad, c.peer, (__be32)daddr, (__be16)dport, skb, lane_port(ad, lane));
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
    head = LL_RESERVED_SPACE(dev) + sizeof(struct ipv6hdr) + sizeof(struct udphdr) + 32;
    big = alloc_skb(head + total, GFP_ATOMIC);
    if (!big) return NULL;
    skb_reserve(big, head);
    skb_list_walk_safe(segs, s, next) {
        u8 *at = skb_put(big, s->len + AXIS_OVERHEAD);
        if (s->ip_summed == CHECKSUM_PARTIAL && skb_checksum_help(s)) { kfree_skb(big); return NULL; }
        if (skb_copy_bits(s, 0, at + AXIS_HDR_LEN, s->len)) { kfree_skb(big); return NULL; }
    }
    *n = i;
    return big;
}

// single packets (and runs that do not fit one UDP GSO packet): inline on this CPU unless the
// lane has queued work, which they must not overtake
static void xmit_list(struct axis_kdev *ad, int pi, struct axis_txq *q, unsigned lane, struct sk_buff *segs) {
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
        *ACB(s) = (struct axis_cb){ .generation = READ_ONCE(ad->k.peer[pi].generation), .w = s->len, .n = 1, .peer = pi };
        if (!skb_queue_empty(&q->q) && skb_queue_len(&q->q) < AXIS_TXQ_MAX) {
            skb_queue_tail(&q->q, s);
            lane_kick(q);
        } else seal_send(ad, s, lane);
    }
}

static netdev_tx_t axis_xmit(struct sk_buff *skb, struct net_device *dev) {
    struct axis_kdev *ad = netdev_priv(dev);
    struct sk_buff *segs;
    struct axis_txq *q;
    unsigned lane, w, n;
    int pi;

    if (!ad->sock || (skb->protocol != htons(ETH_P_IP) && skb->protocol != htons(ETH_P_IPV6)) ||
        !pskb_network_may_pull(skb, skb->protocol == htons(ETH_P_IP) ? 20 : 40))
        goto drop;
    pi = kc_peer_of(&ad->k, skb_network_header(skb), skb->protocol == htons(ETH_P_IP) ? 20 : 40);
    if (pi < 0 || !kc_peer_ready(&ad->k, pi)) goto drop; // no key: the service starts a handshake (D011)
    // one inner flow, one lane, on both ends: no reordering inside a flow, and the lanes'
    // outer ports spread flows over the receiver's queues (D007)
    // lanes 1..15: lane 0 is the service's, which seals its control frames there (D011)
    // TCP may change the cached skb hash on retransmission. Hash the flow itself (spec 9.1).
    lane = 1 + __skb_get_hash_symmetric(skb) % (AXIS_LANES - 1);
    q = &ad->txq[lane];

    if (!skb_is_gso(skb)) {
        skb_mark_not_on_list(skb);
        xmit_list(ad, pi, q, lane, skb);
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
            xmit_list(ad, pi, q, lane, run);
            continue;
        }
        *ACB(big) = (struct axis_cb){ .generation = READ_ONCE(ad->k.peer[pi].generation), .segs = run, .w = w, .n = n, .peer = pi };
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
    struct net_device *dev;
    kc_rx x;

    if (!ad) goto drop;
    dev = ad->dev;
    if (skb_linearize(skb) || skb->len < sizeof(struct udphdr) + 1) goto drop;
    x = (kc_rx){ .w = skb->data + sizeof(struct udphdr), .len = skb->len - sizeof(struct udphdr),
                 .from = { .family = sk->sk_family == AF_INET6 ? 6 : 4, .port = udp_hdr(skb)->source } };
    if (x.from.family == 6) memcpy(x.from.addr, &ipv6_hdr(skb)->saddr, 16);
    else memcpy(x.from.addr, &ip_hdr(skb)->saddr, 4);
    kc_open(&ad->k, smp_processor_id(), &x, 1); // events for the service go out from here (D011)
    if (x.verdict == KC_RX_TAKEN) { consume_skb(skb); return 0; }
    if (x.verdict == KC_RX_AUTH) DEV_STATS_INC(dev, rx_crc_errors);
    if (x.verdict != KC_RX_DELIVER) { DEV_STATS_INC(dev, rx_errors); goto drop; }
    __skb_pull(skb, sizeof(struct udphdr) + AXIS_HDR_LEN);
    skb_trim(skb, x.pl);
    skb_scrub_packet(skb, true);
    skb->dev = dev;
    skb->protocol = htons(skb->data[0] >> 4 == 6 ? ETH_P_IPV6 : ETH_P_IP);
    skb->pkt_type = PACKET_HOST;
    skb->ip_summed = CHECKSUM_UNNECESSARY; // authenticated end to end
    skb->csum_level = ~0;
    skb_reset_mac_header(skb);
    skb_reset_network_header(skb);
    skb_probe_transport_header(skb);
    dev_sw_netstats_rx_add(dev, skb->len);
    rx_deliver(ad, x.lane, skb, x.seq);
    return 0;
drop:
    kfree_skb(skb);
    return 0;
}

static void setup_socket(struct axis_kdev *ad, struct socket *sock) {
    struct udp_tunnel_sock_cfg tc = { .sk_user_data = ad, .encap_type = 1, .encap_rcv = axis_udp_recv };
    // the second parameter became struct sock * in later 7.0 builds: pick by the function's type
    setup_udp_tunnel_sock(dev_net(ad->dev),
                          _Generic(&setup_udp_tunnel_sock,
                                   void (*)(struct net *, struct socket *, struct udp_tunnel_sock_cfg *): sock,
                                   default: sock->sk),
                          &tc);
}

int axis_kdev_bind(struct axis_kdev *ad, u16 port) {
    struct udp_port_cfg pc = { .family = AF_INET, .local_udp_port = htons(port) };
    struct socket *sock, *sock6 = NULL;
    int err;
    if (ad->sock) return ad->port == port ? 0 : -EBUSY;
    err = udp_sock_create(dev_net(ad->dev), &pc, &sock);
    if (err) return err;
#if IS_ENABLED(CONFIG_IPV6)
    pc.family = AF_INET6;
    pc.ipv6_v6only = pc.use_udp6_tx_checksums = pc.use_udp6_rx_checksums = 1;
    err = udp_sock_create(dev_net(ad->dev), &pc, &sock6);
    if (err && err != -EAFNOSUPPORT) { sock_release(sock); return err; }
    if (!err) setup_socket(ad, sock6);
    else sock6 = NULL;
#endif
    setup_socket(ad, sock);
    ad->sock6 = sock6;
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
    kc_reset(&ad->k);
    for (int i = 0; i < KC_PEERS; i++) {
        dst_cache_destroy(&ad->dst[i]);
        dst_cache_destroy(&ad->dst6[i]);
    }
    gro_cells_destroy(&ad->gro);
}

static int axis_dev_init(struct net_device *dev) {
    struct axis_kdev *ad = netdev_priv(dev);
    ad->dev = dev;
    seqlock_init(&ad->endpoints);
    ad->rxl = kvzalloc(AXIS_LANES * sizeof(*ad->rxl), GFP_KERNEL);
    if (!ad->rxl) return -ENOMEM;
    for (int l = 0; l < AXIS_LANES; l++) {
        spin_lock_init(&ad->rxl[l].lock);
        ad->rxl[l].ad = ad;
        hrtimer_setup(&ad->rxl[l].timer, rx_gap, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);
    }
    for (int i = 0; i < KC_PEERS; i++)
        if (dst_cache_init(&ad->dst[i], GFP_KERNEL) || dst_cache_init(&ad->dst6[i], GFP_KERNEL)) goto fail;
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
    if (ad->sock6) udp_tunnel_sock_release(ad->sock6), ad->sock6 = NULL;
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
    dev->needed_headroom = AXIS_HDR_LEN + sizeof(struct udphdr) + sizeof(struct ipv6hdr) + 32;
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
    dev->max_mtu = 65535 - AXIS_OVERHEAD - sizeof(struct udphdr) - sizeof(struct ipv6hdr);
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
