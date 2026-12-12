// axis-tun kernel mode (D011), Linux: the device layer stays here (handshakes, rekeying, timers,
// keepalives, the path set, reset tokens, UAPI); the kernel module (platform/linux/kmod) seals and
// opens data. One thread: kernel events in, a 10 Hz tick that polls counters, runs the device
// timers and keeps the kernel's keys, send key and data endpoint in step with the device.
// Included by axis-tun.c; uses its tun_ctx, helpers and the core device layer.
unsigned int if_nametoindex(const char *ifname); // net/if.h clashes with linux/if.h (TUN)
#include <linux/genetlink.h>
#include <linux/netlink.h>

#include "axis_kif.h"
#include "axis_uapi.h"

typedef struct { struct nlmsghdr n; struct genlmsghdr g; char buf[4096]; } km_msg;
typedef struct {
    int cmd, ev, fam; // command socket, event socket, family id
    uint32_t ifi;
    uint32_t keys[16][3], tx[16];          // local indices installed per peer, and the send key
    uint8_t ep[16][sizeof(axis_kif_ep)];   // data endpoint last given per peer
    uint64_t rx_data[16], tx_pk[16], nokey[16];
} kmode;

static void km_put(km_msg *m, int type, const void *d, int len) {
    struct nlattr *a = (struct nlattr *)((char *)m + NLMSG_ALIGN(m->n.nlmsg_len));
    a->nla_type = (uint16_t)type, a->nla_len = (uint16_t)(NLA_HDRLEN + len);
    memcpy((char *)a + NLA_HDRLEN, d, (size_t)len);
    m->n.nlmsg_len = NLMSG_ALIGN(m->n.nlmsg_len) + NLA_ALIGN(a->nla_len);
}
static void km_init(km_msg *m, int fam, int cmd, int flags) {
    memset(m, 0, offsetof(km_msg, buf));
    m->n.nlmsg_len = NLMSG_LENGTH(GENL_HDRLEN), m->n.nlmsg_type = (uint16_t)fam;
    m->n.nlmsg_flags = (uint16_t)(NLM_F_REQUEST | flags), m->g.cmd = (uint8_t)cmd, m->g.version = AXIS_GENL_VERSION;
}
static void *km_attr(km_msg *r, int type, int *len) {
    int left = (int)r->n.nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN);
    for (struct nlattr *a = (struct nlattr *)r->buf; left >= NLA_HDRLEN && a->nla_len >= NLA_HDRLEN;
         left -= NLA_ALIGN(a->nla_len), a = (struct nlattr *)((char *)a + NLA_ALIGN(a->nla_len)))
        if (a->nla_type == type) { if (len) *len = a->nla_len - NLA_HDRLEN; return (char *)a + NLA_HDRLEN; }
    return NULL;
}
// a request and its answer (ack or reply) on socket fd; 0 or -errno
static int km_talk(int fd, km_msg *m, km_msg *r) {
    if (send(fd, m, m->n.nlmsg_len, 0) < 0) return -errno;
    for (;;) {
        ssize_t n = recv(fd, r, sizeof *r, 0);
        if (n < 0) return -errno;
        if (r->n.nlmsg_type == NLMSG_ERROR) return ((struct nlmsgerr *)NLMSG_DATA(&r->n))->error;
        if (r->n.nlmsg_seq == m->n.nlmsg_seq) return 0; // a reply
    }
}
static int km_cmd(kmode *k, int c, const void *body, int len, km_msg *reply) {
    km_msg m, r;
    km_init(&m, k->fam, c, reply ? 0 : NLM_F_ACK);
    km_put(&m, AXIS_A_IFINDEX, &k->ifi, 4), km_put(&m, AXIS_A_MSG, body, len);
    return km_talk(k->cmd, &m, reply ? reply : &r);
}

// endpoints: axis-tun keeps sockaddr_in6 (IPv4 mapped); the kernel takes family 4 in this phase
static int km_ep_of(axis_kif_ep *o, const axis_endpoint *e) {
    struct sockaddr_in6 sa;
    memset(o, 0, sizeof *o);
    if (e->len != sizeof sa) return -1;
    memcpy(&sa, e->b, sizeof sa);
    if (!IN6_IS_ADDR_V4MAPPED(&sa.sin6_addr)) return -1;
    o->family = 4, o->port = sa.sin6_port;
    memcpy(o->addr, sa.sin6_addr.s6_addr + 12, 4);
    return 0;
}
static void km_ep_from(axis_endpoint *e, const axis_kif_ep *o) {
    struct sockaddr_in6 sa = { .sin6_family = AF_INET6, .sin6_port = o->port };
    sa.sin6_addr.s6_addr[10] = sa.sin6_addr.s6_addr[11] = 0xff;
    memcpy(sa.sin6_addr.s6_addr + 12, o->addr, 4);
    ep_of(e, &sa);
}

typedef struct { kmode *k; tun_ctx *c; } km_emit_ctx;
static void km_send(kmode *k, const axis_out *o) { // a datagram the device built, as is, from the listening port
    static axis_kif_send s;
    if (!o->len || km_ep_of(&s.to, &o->to)) return;
    s.len = (uint32_t)o->len;
    memcpy(s.data, o->msg, o->len);
    km_cmd(k, AXIS_KIF_SEND, &s, (int)(offsetof(axis_kif_send, data) + o->len), NULL);
}
static void km_emit(void *ctx, const axis_out *o) { km_send(((km_emit_ctx *)ctx)->k, o); }

// keys, send key and data endpoint of peer i made equal to the device's view
static void km_sync(kmode *k, tun_ctx *c, int i, uint64_t now) {
    axis_dpeer *p = &c->dev.peers[i];
    axis_slot *want[3] = { p->cur, p->prev, p->next };
    for (int j = 0; j < 3; j++) { // keys the device dropped
        if (!k->keys[i][j]) continue;
        int keep = 0;
        for (int w = 0; w < 3; w++) keep |= want[w] && want[w]->in_use && want[w]->kp.local_index == k->keys[i][j];
        if (keep) continue;
        axis_kif_txkey d = { .peer = (uint32_t)i, .local_index = k->keys[i][j] };
        km_cmd(k, AXIS_KIF_DEL_KEY, &d, sizeof d, NULL);
        if (k->tx[i] == k->keys[i][j]) k->tx[i] = 0;
        k->keys[i][j] = 0;
    }
    for (int w = 0; w < 3; w++) { // keys the device has and the kernel not yet
        axis_slot *s = want[w];
        if (!s || !s->in_use) continue;
        int have = 0, free_at = -1;
        for (int j = 0; j < 3; j++) {
            have |= k->keys[i][j] == s->kp.local_index;
            if (!k->keys[i][j] && free_at < 0) free_at = j;
        }
        if (have || free_at < 0) continue;
        axis_kif_key a = { .peer = (uint32_t)i, .local_index = s->kp.local_index, .remote_index = s->kp.remote_index };
        memcpy(a.tx, s->key_tx, 32), memcpy(a.rx, s->key_rx, 32);
        if (!km_cmd(k, AXIS_KIF_ADD_KEY, &a, sizeof a, NULL)) k->keys[i][free_at] = s->kp.local_index;
        axis_wipe(&a, sizeof a);
    }
    // data goes under the current key while it lives (device.c axis_device_tx)
    uint32_t tx = p->cur && p->cur->in_use && now - p->cur->born_ns < AXIS_REJECT_AFTER_TIME_NS ? p->cur->kp.local_index : 0;
    if (tx != k->tx[i]) {
        axis_kif_txkey t = { .peer = (uint32_t)i, .local_index = tx };
        if (!km_cmd(k, AXIS_KIF_SET_TX, &t, sizeof t, NULL)) k->tx[i] = tx;
    }
    axis_endpoint pri, sec;
    axis_kif_peer pe = { .peer = (uint32_t)i };
    if (axis_device_paths(&c->dev, p, 0, &pri, &sec) && !km_ep_of(&pe.ep[0], &pri) && memcmp(k->ep[i], &pe.ep[0], sizeof pe.ep[0])) {
        char a[512], *sv;
        snprintf(a, sizeof a, "%s", c->aips[i] ? c->aips[i] : "");
        for (char *t = strtok_r(a, ", ", &sv); t && pe.naip < AXIS_KIF_AIPS; t = strtok_r(NULL, ", ", &sv)) {
            char *sl = strchr(t, '/');
            if (!strchr(t, '.')) continue; // IPv4 in this phase
            pe.aip[pe.naip].cidr = sl ? (*sl = 0, (uint32_t)atoi(sl + 1)) : 32;
            if (inet_pton(AF_INET, t, pe.aip[pe.naip].addr) == 1) pe.aip[pe.naip++].family = 4;
        }
        if (!km_cmd(k, AXIS_KIF_SET_PEER, &pe, sizeof pe, NULL)) memcpy(k->ep[i], &pe.ep[0], sizeof pe.ep[0]);
    }
}

// an event from the kernel, under the device lock
static void km_event(kmode *k, tun_ctx *c, const axis_kif_event *e, uint64_t now) {
    axis_endpoint from;
    axis_out out = { .len = 0 };
    axis_dpeer *p = NULL;
    km_ep_from(&from, &e->from);
    if (e->kind == AXIS_KIF_EV_RAW) {
        if (e->len >= 8 && e->data[0] == AXIS_MSG_DATA) { // data under an index we do not hold: maybe a RESET
            uint32_t idx;
            memcpy(&idx, e->data + 4, 4);
            axis_device_unknown(&c->dev, idx, &from, now, &out);
        } else {
            int rc;
            axis_device_control(&c->dev, now, 0, e->data, e->len, &from, &out, &rc);
        }
    } else { // FRAME, KEY_USED: authenticated by the kernel under local_index
        axis_keypair *kp = axis_device_rx(&c->dev, e->local_index, now, &p);
        if (kp) {
            if (e->kind == AXIS_KIF_EV_FRAME && axis_is_frame(e->data, e->len))
                axis_device_frame(&c->dev, p, kp, e->data, e->len, &from, now, &out);
            // a frame comes on lane 0, from the peer's address; KEY_USED may come from a lane's own port
            axis_device_rx_ok(&c->dev, p, kp, e->kind == AXIS_KIF_EV_FRAME ? &from : NULL, now, 0);
            axis_keypair_put(kp);
        }
    }
    km_send(k, &out);
    for (int i = 0; i < c->npeers; i++) km_sync(k, c, i, now);
}

// 10 Hz: counters, device timers, sync
static void km_tick(kmode *k, tun_ctx *c, uint64_t now) {
    for (int i = 0; i < c->npeers; i++) {
        axis_dpeer *p = &c->dev.peers[i];
        axis_kif_txkey q = { .peer = (uint32_t)i };
        km_msg r;
        int len;
        axis_kif_stats *s;
        if (km_cmd(k, AXIS_KIF_GET_PEER, &q, sizeof q, &r) || !(s = km_attr(&r, AXIS_A_MSG, &len)) || len < (int)sizeof *s) continue;
        c->ptx[i] = s->tx_bytes, c->prx[i] = s->rx_bytes;
        if (s->rx_data > k->rx_data[i] && p->cur) axis_device_rx_ok(&c->dev, p, &p->cur->kp, NULL, now, 1); // liveness
        if (s->tx_packets > k->tx_pk[i] || s->tx_nokey > k->nokey[i]) { // data went out, or waited for a key
            axis_out out;
            axis_keypair *kp = axis_device_tx(&c->dev, p, now, &out);
            if (kp) axis_keypair_put(kp);
            km_send(k, &out);
        }
        k->rx_data[i] = s->rx_data, k->tx_pk[i] = s->tx_packets, k->nokey[i] = s->tx_nokey;
    }
    km_emit_ctx ctx = { k, c };
    axis_device_tick(&c->dev, now, km_emit, &ctx);
    for (int i = 0; i < c->npeers; i++) km_sync(k, c, i, now);
}

static int km_family(int fd) {
    km_msg m, r;
    km_init(&m, GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 0);
    km_put(&m, CTRL_ATTR_FAMILY_NAME, AXIS_GENL_NAME, sizeof AXIS_GENL_NAME);
    if (km_talk(fd, &m, &r)) return -1;
    uint16_t *id = km_attr(&r, CTRL_ATTR_FAMILY_ID, NULL);
    return id ? *id : -1;
}

static const char *km_ifn;
static void km_cleanup(void) {
    char cmdline[96];
    if (!km_ifn) return;
    snprintf(cmdline, sizeof cmdline, "ip link del %s 2>/dev/null", km_ifn);
    if (system(cmdline)) {}
    km_ifn = NULL;
}

// Runs axis-tun on the kernel data path. The device and its peers are set up already.
static int kmode_run(tun_ctx *c, const char *name, int port, const char *addr, const char *paddr, int naddr, char (*addrs)[64], char **routes, int nr) {
    kmode k = { .cmd = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC), .ev = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC) };
    if (k.cmd < 0 || k.ev < 0) die("netlink socket");
    if ((k.fam = km_family(k.cmd)) < 0) die("kernel module axis not loaded (platform/linux/kmod)");
    char cmdline[200], *ifn = c->ifn;
    // a fixed name, as wg-quick (FILE.conf -> FILE; flags -> axis0): a device of that name left by
    // an earlier run of ours goes first, so a restarted service takes over its port
    snprintf(ifn, sizeof c->ifn, "%s", name && *name ? name : "axis0");
    snprintf(cmdline, sizeof cmdline, "ip link del %s 2>/dev/null; ip link add %s type axis", ifn, ifn);
    if (!system(cmdline)) k.ifi = if_nametoindex(ifn);
    km_ifn = ifn;
    atexit(km_cleanup); // die() exits: the device does not outlive us
    struct sigaction sa = { .sa_handler = on_sig };
    sigaction(SIGINT, &sa, NULL), sigaction(SIGTERM, &sa, NULL); // the loop ends and removes the device
    if (!k.ifi) die("cannot create an axis interface");
    // the event socket registers itself: events come to the port that sent SET_DEV
    axis_kif_dev d = { .port = (uint16_t)(port ? port : 51820), .version = AXIS_KIF_VERSION };
    km_msg m, r;
    km_init(&m, k.fam, AXIS_KIF_SET_DEV, NLM_F_ACK);
    km_put(&m, AXIS_A_IFINDEX, &k.ifi, 4), km_put(&m, AXIS_A_MSG, &d, sizeof d);
    if (km_talk(k.ev, &m, &r)) die("SET_DEV (listening port in use?)");
    c->port = d.port;
    if (paddr) configure(ifn, addr, paddr);
    else {
        for (int i = 0; i < naddr; i++) configure_addr(ifn, addrs[i]);
        link_up(ifn);
    }
    for (int i = 0; i < nr; i++) route_add(ifn, routes[i]);
    fprintf(stderr, "axis-tun: %s on the kernel data path (D011), %d peer(s), udp :%d\n", ifn, c->npeers, d.port);
    uint64_t now = now_ns(), next_tick = now;
    pthread_mutex_lock(&c->smu);
    for (int i = 0; i < c->npeers; i++) { // handshake at start with every peer we can reach
        axis_out out;
        axis_keypair *kp = axis_device_tx(&c->dev, &c->dev.peers[i], now, &out);
        if (kp) axis_keypair_put(kp);
        km_send(&k, &out);
        km_sync(&k, c, i, now);
    }
    pthread_mutex_unlock(&c->smu);
    static km_msg ev;
    while (!g_stop) {
        struct pollfd pf = { .fd = k.ev, .events = POLLIN };
        now = now_ns();
        int wait = next_tick > now ? (int)((next_tick - now) / 1000000) : 0;
        if (poll(&pf, 1, wait) > 0 && recv(k.ev, &ev, sizeof ev, 0) > 0 && ev.n.nlmsg_type == k.fam && ev.g.cmd == AXIS_CMD_EVENT) {
            int len;
            axis_kif_event *e = km_attr(&ev, AXIS_A_MSG, &len);
            if (e && len >= (int)offsetof(axis_kif_event, data) && e->len <= (uint32_t)(len - (int)offsetof(axis_kif_event, data))) {
                pthread_mutex_lock(&c->smu);
                km_event(&k, c, e, now_ns());
                pthread_mutex_unlock(&c->smu);
            }
        }
        if ((now = now_ns()) >= next_tick) {
            pthread_mutex_lock(&c->smu);
            km_tick(&k, c, now);
            pthread_mutex_unlock(&c->smu);
            next_tick = now + 100000000ULL;
        }
    }
    km_cleanup();
    return 0;
}
