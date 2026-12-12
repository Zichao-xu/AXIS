// axis-tun kernel mode (D011), Linux: the device layer stays here (handshakes, rekeying, timers,
// keepalives, the path set, reset tokens, UAPI); the kernel module (platform/linux/kmod) seals and
// opens data. One thread: kernel events in, a 10 Hz tick that polls counters, runs the device
// timers and keeps the kernel's keys, send key and data endpoint in step with the device.
// Included by axis-tun.c; uses its tun_ctx, helpers and the core device layer.
unsigned int if_nametoindex(const char *ifname); // net/if.h clashes with linux/if.h (TUN)
#include <linux/genetlink.h>
#include <linux/netlink.h>

#include "kmode_core.h"
#include "axis_uapi.h"

typedef struct { struct nlmsghdr n; struct genlmsghdr g; char buf[4096]; } km_msg;
typedef struct { int cmd, ev, fam; uint32_t ifi; } km_nl; // command socket, event socket, family id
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
static int km_talk(int fd, km_msg *m, km_msg *r) {
    if (send(fd, m, m->n.nlmsg_len, 0) < 0) return -errno;
    for (;;) {
        ssize_t n = recv(fd, r, sizeof *r, 0);
        if (n < 0) return -errno;
        if (r->n.nlmsg_type == NLMSG_ERROR) return ((struct nlmsgerr *)NLMSG_DATA(&r->n))->error;
        if (r->n.nlmsg_seq == m->n.nlmsg_seq) return 0; // a reply
    }
}
// generic netlink transport of km->cmd
static int km_nl_cmd(km *k, int c, const void *body, int len, void *reply, int rlen) {
    km_nl *t = k->tp;
    km_msg m, r;
    km_init(&m, t->fam, c, reply ? 0 : NLM_F_ACK);
    km_put(&m, AXIS_A_IFINDEX, &t->ifi, 4), km_put(&m, AXIS_A_MSG, body, len);
    int err = km_talk(t->cmd, &m, &r), n;
    if (err || !reply) return err;
    void *a = km_attr(&r, AXIS_A_MSG, &n);
    if (!a || n < rlen) return -EPROTO;
    memcpy(reply, a, (size_t)rlen);
    return 0;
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
    km_nl t = { .cmd = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC), .ev = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC) };
    km k = { .cmd = km_nl_cmd, .tp = &t, .dev = &c->dev, .npeers = c->npeers, .aips = c->aips, .ptx = c->ptx, .prx = c->prx };
    if (t.cmd < 0 || t.ev < 0) die("netlink socket");
    if ((t.fam = km_family(t.cmd)) < 0) die("kernel module axis not loaded (platform/linux/kmod)");
    char cmdline[200], *ifn = c->ifn;
    // a fixed name, as wg-quick (FILE.conf -> FILE; flags -> axis0): a device of that name left by
    // an earlier run of ours goes first, so a restarted service takes over its port
    snprintf(ifn, sizeof c->ifn, "%s", name && *name ? name : "axis0");
    snprintf(cmdline, sizeof cmdline, "ip link del %s 2>/dev/null; ip link add %s type axis", ifn, ifn);
    if (!system(cmdline)) t.ifi = if_nametoindex(ifn);
    km_ifn = ifn;
    atexit(km_cleanup); // die() exits: the device does not outlive us
    struct sigaction sa = { .sa_handler = on_sig };
    sigaction(SIGINT, &sa, NULL), sigaction(SIGTERM, &sa, NULL); // the loop ends and removes the device
    if (!t.ifi) die("cannot create an axis interface");
    // the event socket registers itself: events come to the port that sent SET_DEV
    axis_kif_dev d = { .port = (uint16_t)(port ? port : 51820), .version = AXIS_KIF_VERSION };
    km_msg m, r;
    km_init(&m, t.fam, AXIS_KIF_SET_DEV, NLM_F_ACK);
    km_put(&m, AXIS_A_IFINDEX, &t.ifi, 4), km_put(&m, AXIS_A_MSG, &d, sizeof d);
    if (km_talk(t.ev, &m, &r)) die("SET_DEV (listening port in use?)");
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
    km_start(&k, now);
    pthread_mutex_unlock(&c->smu);
    static km_msg ev;
    while (!g_stop) {
        struct pollfd pf = { .fd = t.ev, .events = POLLIN };
        now = now_ns();
        int wait = next_tick > now ? (int)((next_tick - now) / 1000000) : 0;
        if (poll(&pf, 1, wait) > 0 && recv(t.ev, &ev, sizeof ev, 0) > 0 && ev.n.nlmsg_type == t.fam && ev.g.cmd == AXIS_CMD_EVENT) {
            int len;
            axis_kif_event *e = km_attr(&ev, AXIS_A_MSG, &len);
            if (e && len >= (int)offsetof(axis_kif_event, data) && e->len <= (uint32_t)(len - (int)offsetof(axis_kif_event, data))) {
                pthread_mutex_lock(&c->smu);
                km_event(&k, e, now_ns());
                pthread_mutex_unlock(&c->smu);
            }
        }
        if ((now = now_ns()) >= next_tick) {
            pthread_mutex_lock(&c->smu);
            km_tick(&k, now);
            pthread_mutex_unlock(&c->smu);
            next_tick = now + 100000000ULL;
        }
    }
    km_cleanup();
    return 0;
}
