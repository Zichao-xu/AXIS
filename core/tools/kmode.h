// axis-tun kernel mode (D011, D012): the device layer stays here (handshakes, rekeying, timers,
// keepalives, the path set, reset tokens, UAPI); the kernel data path (platform/linux/kmod,
// platform/macos/kext) seals and opens data. One thread: kernel events in, a 10 Hz tick that polls
// counters, runs the device timers and keeps the kernel's keys, send key and data endpoint in step
// with the device. Included by axis-tun.c; uses its tun_ctx, helpers and the core device layer.
// A platform gives the transport: km_tp, km_open (the interface and the event socket), km_cmd_fn,
// km_recv (one event), km_close.
#if defined(__linux__)
unsigned int if_nametoindex(const char *ifname); // net/if.h clashes with linux/if.h (TUN)
#include <linux/genetlink.h>
#include <linux/netlink.h>

#include "kmode_core.h"
#include "axis_uapi.h"

typedef struct { struct nlmsghdr n; struct genlmsghdr g; char buf[4096]; } km_msg;
typedef struct { int cmd, ev, fam; uint32_t ifi; } km_tp; // command socket, event socket, family id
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
    km_tp *t = k->tp;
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
static void km_close(km_tp *t) {
    char cmdline[96];
    (void)t;
    if (!km_ifn) return;
    snprintf(cmdline, sizeof cmdline, "ip link del %s 2>/dev/null", km_ifn);
    if (system(cmdline)) {}
    km_ifn = NULL;
}
static void km_atexit(void) { km_close(NULL); }

// A fixed name, as wg-quick (FILE.conf -> FILE; flags -> axis0): a device of that name left by an
// earlier run of ours goes first, so a restarted service takes over its port. The event socket
// registers itself: events come to the port that sent SET_DEV.
static int km_open(km_tp *t, const char *name, char *ifn, size_t ifnlen, uint16_t port) {
    char cmdline[200];
    t->cmd = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC), t->ev = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC);
    if (t->cmd < 0 || t->ev < 0) die("netlink socket");
    if ((t->fam = km_family(t->cmd)) < 0) die("kernel module axis not loaded (platform/linux/kmod)");
    snprintf(ifn, ifnlen, "%s", name && *name ? name : "axis0");
    snprintf(cmdline, sizeof cmdline, "ip link del %s 2>/dev/null; ip link add %s type axis", ifn, ifn);
    if (!system(cmdline)) t->ifi = if_nametoindex(ifn);
    km_ifn = ifn;
    atexit(km_atexit); // die() exits: the device does not outlive us
    if (!t->ifi) die("cannot create an axis interface");
    axis_kif_dev d = { .port = port, .version = AXIS_KIF_VERSION };
    km_msg m, r;
    km_init(&m, t->fam, AXIS_KIF_SET_DEV, NLM_F_ACK);
    km_put(&m, AXIS_A_IFINDEX, &t->ifi, 4), km_put(&m, AXIS_A_MSG, &d, sizeof d);
    return km_talk(t->ev, &m, &r);
}
static int km_fd(km_tp *t) { return t->ev; }
static axis_kif_event *km_recv(km_tp *t) {
    static km_msg ev;
    int len;
    if (recv(t->ev, &ev, sizeof ev, 0) <= 0 || ev.n.nlmsg_type != t->fam || ev.g.cmd != AXIS_CMD_EVENT) return NULL;
    axis_kif_event *e = km_attr(&ev, AXIS_A_MSG, &len);
    return e && len >= (int)offsetof(axis_kif_event, data) && e->len <= (uint32_t)(len - (int)offsetof(axis_kif_event, data)) ? e : NULL;
}
#define km_cmd_fn km_nl_cmd

#elif defined(__APPLE__)
// macOS: the kext's kernel control socket (D012); the interface lives as long as the connection,
// so it goes when we exit however we exit. Its name follows the unit the kernel gave us.
#include <sys/ioctl.h>
#include <sys/kern_control.h>
#include <sys/sys_domain.h>

#include "kmode_core.h"

typedef struct { int fd; } km_tp;
static int km_ctl_cmd(km *k, int c, const void *body, int len, void *reply, int rlen) {
    km_tp *t = k->tp;
    if (c == AXIS_KIF_GET_PEER) {
        socklen_t l = (socklen_t)rlen;
        return getsockopt(t->fd, SYSPROTO_CONTROL, AXIS_KIF_GETOPT(c, ((const axis_kif_txkey *)body)->peer), reply, &l) ? -errno : 0;
    }
    return setsockopt(t->fd, SYSPROTO_CONTROL, c, body, (socklen_t)len) ? -errno : 0;
}
static int km_open(km_tp *t, const char *name, char *ifn, size_t ifnlen, uint16_t port) {
    struct ctl_info ci = { 0 };
    struct sockaddr_ctl sc = { .sc_len = sizeof sc, .sc_family = AF_SYSTEM, .ss_sysaddr = AF_SYS_CONTROL };
    socklen_t sl = sizeof sc;
    (void)name;
    if ((t->fd = socket(PF_SYSTEM, SOCK_DGRAM, SYSPROTO_CONTROL)) < 0) die("control socket");
    snprintf(ci.ctl_name, sizeof ci.ctl_name, "%s", AXIS_KIF_KCTL);
    if (ioctl(t->fd, CTLIOCGINFO, &ci)) die("kext org.axis.kext not loaded (platform/macos/kext)");
    sc.sc_id = ci.ctl_id;
    if (connect(t->fd, (struct sockaddr *)&sc, sizeof sc) || getpeername(t->fd, (struct sockaddr *)&sc, &sl))
        die("cannot connect to the kext (root?)");
    snprintf(ifn, ifnlen, "axis%u", sc.sc_unit - 1);
    int rcv = 1 << 20;
    setsockopt(t->fd, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof rcv);
    axis_kif_dev d = { .port = port, .version = AXIS_KIF_VERSION };
    return setsockopt(t->fd, SYSPROTO_CONTROL, AXIS_KIF_SET_DEV, &d, sizeof d) ? -errno : 0;
}
static void km_close(km_tp *t) { if (t->fd >= 0) close(t->fd), t->fd = -1; }
static int km_fd(km_tp *t) { return t->fd; }
static axis_kif_event *km_recv(km_tp *t) {
    static axis_kif_event ev;
    ssize_t n = recv(t->fd, &ev, sizeof ev, 0);
    return n >= (ssize_t)offsetof(axis_kif_event, data) && ev.len <= (uint32_t)(n - (ssize_t)offsetof(axis_kif_event, data)) ? &ev : NULL;
}
#define km_cmd_fn km_ctl_cmd
#endif

// Runs axis-tun on the kernel data path. The device and its peers are set up already.
static int kmode_run(tun_ctx *c, const char *name, int port, const char *addr, const char *paddr, int naddr, char (*addrs)[64], char **routes, int nr) {
    km_tp t;
    km k = { .cmd = km_cmd_fn, .tp = &t, .dev = &c->dev, .npeers = c->npeers, .aips = c->aips, .ptx = c->ptx, .prx = c->prx };
    char *ifn = c->ifn;
    uint16_t lport = (uint16_t)(port ? port : 51820);
    struct sigaction sa = { .sa_handler = on_sig };
    sigaction(SIGINT, &sa, NULL), sigaction(SIGTERM, &sa, NULL); // the loop ends and removes the device
    int open_err = km_open(&t, name, ifn, sizeof c->ifn, lport);
    if (open_err) {
        errno = -open_err;
        die("Cannot start tunnel. Check the AXIS v3 driver and listening port");
    }
    if (km_configure(&k)) { km_close(&t); fprintf(stderr, "axis-tun: cannot install kernel peer prefixes\n"); return 1; }
    c->port = lport;
    if (paddr) configure(ifn, addr, paddr);
    else {
        for (int i = 0; i < naddr; i++) configure_addr(ifn, addrs[i]);
        link_up(ifn);
    }
    for (int i = 0; i < nr; i++) route_add(ifn, routes[i]);
    // the same UAPI socket as the userspace path, open before the line below (callers wait for it):
    // the device layer, counters and path set live here, so get=1 answers the same keys
    c->manager = &k;
    int uapi = uapi_open(ifn);
    static void *uargs[2];
    pthread_t uth;
    uargs[0] = c, uargs[1] = (void *)(intptr_t)uapi;
    int userve = uapi >= 0 && !pthread_create(&uth, NULL, uapi_serve, uargs);
    if (c->managed && !userve) { km_close(&t); return 1; }
    fprintf(stderr, "axis-tun: %s on the kernel data path (D011), %d peer(s), udp :%d\n", ifn, c->npeers, lport);
    uint64_t now = now_ns(), next_tick = now;
    pthread_mutex_lock(&c->smu);
    km_start(&k, now);
    pthread_mutex_unlock(&c->smu);
    while (!g_stop) {
        struct pollfd pf = { .fd = km_fd(&t), .events = POLLIN };
        axis_kif_event *e;
        now = now_ns();
        int wait = next_tick > now ? (int)((next_tick - now) / 1000000) : 0;
        if (poll(&pf, 1, wait) > 0 && (e = km_recv(&t))) {
            pthread_mutex_lock(&c->smu);
            km_event(&k, e, now_ns());
            pthread_mutex_unlock(&c->smu);
        }
        if ((now = now_ns()) >= next_tick) {
            pthread_mutex_lock(&c->smu);
            km_tick(&k, now);
            pthread_mutex_unlock(&c->smu);
            next_tick = now + 100000000ULL;
        }
    }
    if (userve) pthread_join(uth, NULL);
    km_close(&t);
    if (uapi >= 0) {
        struct sockaddr_un ua;
        uapi_path(ifn, &ua);
        unlink(ua.sun_path), close(uapi);
    }
    return 0;
}
