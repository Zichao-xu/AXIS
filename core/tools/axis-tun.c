// axis-tun: AXIS tunnel over the device layer (D004): one identity, one or more peers,
// symmetric handshakes on demand (D005: three messages, stateless responder), rekeys,
// cookies when under load.
// Lab tool: inner packets are routed to a peer by exact IPv4 destination (or all to the only
// peer); the PSK, if any, is shared by all peers.
//
// I/O: one thread per direction. On Linux the TUN device runs with TSO/checksum offload
// (IFF_VNET_HDR): one read yields up to 64 KB that axis_gso_split cuts into wire packets,
// which leave in UDP GSO bursts (UDP_SEGMENT); the receive side takes UDP GRO bursts and
// writes coalesced TCP back with axis_gro (E011). Handshake and cookie messages are handled
// on the receive thread; the device is shared under one mutex (one lock per batch).
//
//   axis-tun genkey FILE      # new identity: private key to FILE (0600), prints the public key
//   axis-tun pubkey FILE      # prints the public key of FILE
//   axis-tun -k FILE -K PUB[@HOST:PORT][=PREFIX[,PREFIX...]] [-K ...] [-s PSK_FILE] [-l PORT] [-L] [-j LANES] [-c WORKERS]
//            [-A SECONDS] -a LOCAL_IP -P PEER_IP
//     HOST may be an IPv6 address in brackets; sockets are dual-stack (IPv4 as ::ffff:a.b.c.d)
//     -L: treat every handshake as "under load" (forces the cookie round trip; for testing)
//     -j / -c: lanes and crypto workers (Linux, D007); -A: persistent keepalive interval
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#include "axis/dataplane.h"
#include "axis/offload.h"
#include "axis/device.h"
#include "axis/allowedips.h"

#if defined(__APPLE__)
#include <net/if_utun.h>
#include <sys/kern_control.h>
#include <sys/sys_domain.h>
#define TUN_PI 4 // utun prepends a 4-byte address family
#else
#include <linux/if.h>
#include <linux/if_tun.h>
#include <netinet/udp.h>
#define TUN_PI 0
#ifndef UDP_SEGMENT
#define UDP_SEGMENT 103
#endif
#ifndef UDP_GRO
#define UDP_GRO 104
#endif
#ifndef SOL_UDP
#define SOL_UDP 17
#endif
#endif

#define BATCH 64
#define BUFSZ 2048
#define MTU 1420
#define SEGS 512     // send-side segment slots per flush
#define RXMSG 64     // receive-side buffers per recvmmsg (64 KB each: fits a UDP GRO burst)
#define RXBUF 65536
#define RXPKT (RXMSG * 64)

#define ADD(x, v) __atomic_fetch_add(&(x), (v), __ATOMIC_RELAXED) // stats shared by threads

static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }
static void die(const char *m) { perror(m); exit(1); }

typedef struct {
    int tf, us;
    axis_device dev;
    pthread_mutex_t smu; // guards dev
    int npeers;
    axis_aip aip;       // allowed IPs: inner prefixes of each peer (spec 8.6)
    int force_load;
    uint64_t load_t0, load_n, last_tick;
    int offload;  // Linux: 1 = vnet header only, 2 = vnet header + TSO/csum offload
    int gso, gro; // Linux: UDP_SEGMENT / UDP_GRO usable
    int L, C;                 // Linux: lanes (TUN queues = sending sockets = receiving sockets), crypto pool workers (D007)
    int tfq[8], rs[8], ss[8]; // per lane: TUN queue fd, listening-group socket, sending socket
    uint64_t tx_pk, tx_by, tx_drop, tx_rd, tx_nokey, tx_noroute, rx_pk, rx_by, rx_bad, rx_msg, rx_wr, hs_ok, hs_bad, hs_sent, ck_sent, ck_rx,
        rx_spoof;
} tun_ctx;

static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static int parse_hex(const char *h, uint8_t *out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int hi = hexval(h[2 * i]), lo = hi < 0 ? -1 : hexval(h[2 * i + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return 0;
}

static void load_hex(const char *path, uint8_t *out, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) die(path);
    char s[256] = {0};
    if (!fgets(s, sizeof s, f)) die("read key");
    fclose(f);
    if (parse_hex(s, out, n)) { fprintf(stderr, "%s must hold %zu hex chars\n", path, 2 * n); exit(1); }
    axis_wipe(s, sizeof s);
}

static void print_hex(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) printf("%02x", p[i]);
    printf("\n");
}

// new identity: the private key goes only to the file, the public key to stdout
static int genkey(const char *path) {
    axis_identity id;
    if (axis_identity_generate(&id)) die("randomness");
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) die(path);
    char h[66];
    for (int i = 0; i < 32; i++) snprintf(h + 2 * i, 3, "%02x", id.priv[i]);
    h[64] = '\n';
    if (write(fd, h, 65) != 65) die("write key");
    close(fd);
    axis_wipe(h, sizeof h);
    print_hex(id.pub, 32);
    axis_wipe(&id, sizeof id);
    return 0;
}

static int pubkey(const char *path) {
    uint8_t priv[32];
    axis_identity id;
    load_hex(path, priv, 32);
    if (axis_identity_init(&id, priv)) die("bad key");
    print_hex(id.pub, 32);
    axis_wipe(priv, 32), axis_wipe(&id, sizeof id);
    return 0;
}

// Linux: queues > 1 opens a multi-queue device (one fd per lane, the kernel spreads inner
// flows over them); returns the first fd, the others in more[]
static int tun_open(char *name, size_t nlen, int *offload, int queues, int *more) {
    *offload = 0;
    (void)queues, (void)more;
#if defined(__APPLE__)
    int fd = socket(PF_SYSTEM, SOCK_DGRAM, SYSPROTO_CONTROL);
    if (fd < 0) die("socket(utun)");
    struct ctl_info ci = {0};
    strlcpy(ci.ctl_name, UTUN_CONTROL_NAME, sizeof ci.ctl_name);
    if (ioctl(fd, CTLIOCGINFO, &ci) < 0) die("CTLIOCGINFO");
    struct sockaddr_ctl sc = {.sc_len = sizeof sc, .sc_family = AF_SYSTEM, .ss_sysaddr = AF_SYS_CONTROL, .sc_id = ci.ctl_id, .sc_unit = 0};
    if (connect(fd, (struct sockaddr *)&sc, sizeof sc) < 0) die("connect(utun)");
    socklen_t l = (socklen_t)nlen;
    if (getsockopt(fd, SYSPROTO_CONTROL, UTUN_OPT_IFNAME, name, &l) < 0) die("UTUN_OPT_IFNAME");
#else
    int fd = -1;
    struct ifreq ifr = {0};
    strncpy(ifr.ifr_name, "axis%d", IFNAMSIZ - 1);
    for (int q = 0; q < queues; q++) {
        int f = open("/dev/net/tun", O_RDWR);
        if (f < 0) die("/dev/net/tun");
        ifr.ifr_flags = IFF_TUN | IFF_NO_PI | IFF_VNET_HDR | (queues > 1 ? IFF_MULTI_QUEUE : 0);
        if (ioctl(f, TUNSETIFF, &ifr) < 0) die("TUNSETIFF"); // fills in the name for the next queues
        // every read/write now carries a vnet header; the offload itself may still be refused
        int off = ioctl(f, TUNSETOFFLOAD, TUN_F_CSUM | TUN_F_TSO4 | TUN_F_TSO6) == 0 ? 2 : 1;
        *offload = q ? (off < *offload ? off : *offload) : off;
        fcntl(f, F_SETFL, fcntl(f, F_GETFL) | O_NONBLOCK);
        more[q] = f;
        if (!q) fd = f;
    }
    snprintf(name, nlen, "%s", ifr.ifr_name);
    return fd;
#endif
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    return fd;
}

static int run(const char *cmd) {
    int rc = system(cmd);
    if (rc != 0) fprintf(stderr, "axis-tun: command failed (%d): %s\n", rc, cmd);
    return rc;
}

static void configure(const char *ifn, const char *addr, const char *peer) {
    char cmd[512];
#if defined(__APPLE__)
    snprintf(cmd, sizeof cmd, "ifconfig %s inet %s %s mtu %d up", ifn, addr, peer, MTU);
#else
    snprintf(cmd, sizeof cmd, "(ip addr add %s peer %s dev %s && ip link set %s mtu %d up) 2>/dev/null || ifconfig %s %s pointopoint %s mtu %d up",
             addr, peer, ifn, ifn, MTU, ifn, addr, peer, MTU);
#endif
    if (run(cmd)) exit(1);
}

static int wait_in(int fd) {
    struct pollfd p = {.fd = fd, .events = POLLIN};
    int r = poll(&p, 1, 500);
    if (r < 0 && errno != EINTR) die("poll");
    return r > 0;
}

static uint64_t now_ns(void) { // wall clock: TAI64N timestamps must grow across restarts
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (uint64_t)t.tv_sec * 1000000000ULL + (uint64_t)t.tv_nsec;
}

// one dual-stack socket family for everything: IPv4 peers appear as ::ffff:a.b.c.d, so an
// endpoint is always a sockaddr_in6 (28 bytes = AXIS_ENDPOINT_MAX)
static int udp6_socket(void) {
    int s = socket(AF_INET6, SOCK_DGRAM, 0), off = 0;
    if (s < 0) die("socket(AF_INET6)");
    setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
    return s;
}

static void ep_of(axis_endpoint *e, const struct sockaddr_in6 *sa) {
    memset(e, 0, sizeof *e);
    e->len = sizeof *sa;
    memcpy(e->b, sa, sizeof *sa);
}

static void send_to(tun_ctx *c, const void *m, size_t len, const struct sockaddr_in6 *to) {
    if (sendto(c->us, m, len, 0, (const struct sockaddr *)to, sizeof *to) < 0) ADD(c->tx_drop, 1);
}

static void send_out(tun_ctx *c, const axis_out *o) {
    if (!o->len) return;
    struct sockaddr_in6 to;
    memcpy(&to, o->to.b, sizeof to);
    send_to(c, o->msg, o->len, &to);
    if (o->len == AXIS_HS1_LEN) ADD(c->hs_sent, 1);
}

// inner destination -> peer index by longest prefix (-1: no route)
static int route(tun_ctx *c, const uint8_t *ip, uint32_t len) {
    axis_dpeer *p = axis_aip_lookup(&c->aip, ip, len, 0);
    return p ? (int)(p - c->dev.peers) : -1;
}

#define ST_SPOOF 201 // authenticated, but the inner source is not one of the peer's allowed IPs

// cryptokey routing on receive: every opened non-empty packet must come from an inner source
// address the authenticating peer owns
static size_t source_check(tun_ctx *c, axis_dpeer *p, axis_buf *b, uint8_t *st, size_t n) {
    size_t bad = 0;
    for (size_t i = 0; i < n; i++)
        if (st[i] == AXIS_OK && b[i].len && axis_aip_lookup(&c->aip, b[i].data + AXIS_HDR_LEN, b[i].len, 1) != p)
            st[i] = ST_SPOOF, bad++;
    if (bad) ADD(c->rx_spoof, bad);
    return bad;
}

// keypair and endpoint for sending to peer i; may start a handshake
static axis_keypair *peer_tx(tun_ctx *c, int i, struct sockaddr_in6 *to) {
    axis_out o;
    pthread_mutex_lock(&c->smu);
    axis_dpeer *p = &c->dev.peers[i];
    axis_keypair *kp = axis_device_tx(&c->dev, p, now_ns(), &o);
    int have = p->have_ep;
    if (have) memcpy(to, p->ep.b, sizeof *to);
    pthread_mutex_unlock(&c->smu);
    send_out(c, &o);
    if (kp && !have) axis_keypair_put(kp), kp = NULL;
    return kp; // the caller releases it (axis_keypair_put) after sending
}

// "under load": more than 100 handshake messages in the current second (or forced by -L)
static int under_load(tun_ctx *c, uint64_t now) {
    if (now - c->load_t0 >= 1000000000ULL) c->load_t0 = now, c->load_n = 0;
    return c->force_load || ++c->load_n > 100;
}

static void control_in(tun_ctx *c, const uint8_t *m, size_t len, const struct sockaddr_in6 *from, uint64_t now) {
    axis_endpoint e;
    ep_of(&e, from);
    axis_out o;
    int rc;
    pthread_mutex_lock(&c->smu);
    axis_device_control(&c->dev, now, under_load(c, now), m, len, &e, &o, &rc);
    pthread_mutex_unlock(&c->smu);
    if (m[0] == AXIS_MSG_COOKIE) ADD(c->ck_rx, rc == 0);
    else if (rc == AXIS_HS_ECOOKIE) ADD(c->ck_sent, 1);
    else if (rc == 0) ADD(c->hs_ok, 1);
    else ADD(c->hs_bad, 1);
    send_out(c, &o); // msg2, msg3, a cookie, or the responder's confirmation
}

// once a second: handshake retries for every peer
static void ticks(tun_ctx *c) {
    uint64_t now = now_ns();
    if (now - c->last_tick < 1000000000ULL) return;
    c->last_tick = now;
    axis_out o[16];
    pthread_mutex_lock(&c->smu);
    axis_device_maintain(&c->dev, now); // key rotation and erasure even when idle
    for (int i = 0; i < c->npeers; i++) axis_device_tick(&c->dev, &c->dev.peers[i], now, &o[i]);
    pthread_mutex_unlock(&c->smu);
    for (int i = 0; i < c->npeers; i++) send_out(c, &o[i]);
}

#define ST_CONTROL 200 // status for a datagram consumed as a handshake / cookie message

#if !defined(__linux__)
// Opens a received batch: control messages go to the device; data packets are opened in
// runs of the same receiver index with the keypair that index names.
static void rx_open(tun_ctx *c, axis_buf *b, size_t n, uint8_t *st, const struct sockaddr_in6 *from, const uint8_t *src) {
    uint64_t now = now_ns();
    for (size_t i = 0; i < n;) {
        int t = axis_msg_type(b[i].data, b[i].len);
        uint32_t idx;
        if (t != AXIS_MSG_DATA || axis_peek_index(b[i].data, b[i].len, &idx)) {
            st[i] = AXIS_EFORMAT;
            if (t == AXIS_MSG_HELLO || t == AXIS_MSG_RESP || t == AXIS_MSG_CONF || t == AXIS_MSG_COOKIE) {
                control_in(c, b[i].data, b[i].len, &from[src ? src[i] : i], now);
                st[i] = ST_CONTROL;
            }
            i++;
            continue;
        }
        size_t j = i + 1;
        uint32_t x;
        while (j < n && axis_msg_type(b[j].data, b[j].len) == AXIS_MSG_DATA && !axis_peek_index(b[j].data, b[j].len, &x) && x == idx) j++;
        axis_dpeer *peer = NULL;
        pthread_mutex_lock(&c->smu);
        axis_keypair *kp = axis_device_rx(&c->dev, idx, now, &peer);
        pthread_mutex_unlock(&c->smu);
        if (!kp) {
            for (size_t k = i; k < j; k++) st[k] = AXIS_EINDEX;
        } else if (axis_open_batch(kp, &b[i], j - i, &st[i])) {
            source_check(c, peer, &b[i], &st[i], j - i);
            size_t last = i;
            int data = 0;
            for (size_t k = i; k < j; k++)
                if (st[k] == AXIS_OK) last = k, data |= b[k].len > 0;
            axis_endpoint e;
            ep_of(&e, &from[src ? src[last] : last]);
            int lane0 = b[last].data[15] == 0; // lanes >= 1 leave from ephemeral ports: not the peer's address (spec 8.5)
            pthread_mutex_lock(&c->smu);
            axis_device_rx_ok(&c->dev, peer, kp, lane0 ? &e : NULL, now, data); // roaming + key confirmation + liveness
            pthread_mutex_unlock(&c->smu);
        }
        if (kp) axis_keypair_put(kp);
        i = j;
    }
}

#endif

// ---------------- Linux data path (D007): lanes + ordered rings + adaptive crypto pool ----------------
//
// Send: lane l = TUN queue l -> source thread (read + TSO split + route + keypair lookup) ->
//       [seal on lane l: inline, or by a free pool worker] -> in-order UDP GSO send on socket l.
// Receive: socket r of the SO_REUSEPORT group (CBPF: data packets by lane % R) -> source thread
//       (recvmmsg + GRO split + control messages + keypair lookup) -> [open: inline or pool] ->
//       in-order key confirmation + GRO coalesce + TUN write.
#if defined(__linux__)
#include <linux/filter.h>
#include "pipe.h"
#ifndef SO_ATTACH_REUSEPORT_CBPF
#define SO_ATTACH_REUSEPORT_CBPF 51
#endif

#define MAXL 8
#define RJ 4        // jobs in flight per source (E012: fewer in flight = smaller working set)
#define TXSEGS 256  // send job: segment slots (two 64 KB TSO reads at MSS >= 512)
#define RXJMSG 64   // receive job: up to 64 messages per recvmmsg ...
#define RXJGRO 8    // ... but only 8 while UDP GRO coalesces (8 x 64 KB); RJ x RXJPKT must fit the replay window (D006)
#define RXJPKT 512
#define RUNS 64

static volatile int g_pool_stop;
static ppool g_pool;
static pload g_load;

// per-thread AEAD copies (EVP contexts are not shareable); keyed by keypair and its index, so
// a rotated keypair slot misses and is copied afresh
typedef struct { const axis_keypair *kp; uint32_t idx; int used; axis_aead a; } aead_slot;
static __thread aead_slot t_aead[2][8];
static __thread unsigned t_aead_rr[2];
static axis_aead *aead_for(int rx, axis_keypair *kp) {
    uint32_t idx = rx ? kp->local_index : kp->remote_index;
    aead_slot *s = t_aead[rx];
    for (int i = 0; i < 8; i++)
        if (s[i].used && s[i].kp == kp && s[i].idx == idx) return &s[i].a;
    aead_slot *e = &s[t_aead_rr[rx]++ % 8];
    if (e->used) axis_aead_wipe(&e->a);
    e->used = !axis_aead_copy(&e->a, rx ? &kp->rx : &kp->tx);
    e->kp = kp, e->idx = idx;
    return e->used ? &e->a : (rx ? &kp->rx : &kp->tx);
}

typedef struct { int peer; axis_keypair *kp; axis_dpeer *dp; struct sockaddr_in6 to; size_t off, n, last; } run_t;

typedef struct {
    pjob h;
    tun_ctx *c;
    int lane;
    size_t n, nruns;
    run_t run[16];
    uint8_t mem[TXSEGS][BUFSZ];
    uint32_t lens[TXSEGS];
    int16_t peer[TXSEGS];
    axis_buf bufs[TXSEGS];
    struct mmsghdr mh[TXSEGS];
    struct iovec iv[TXSEGS];
    union { char buf[CMSG_SPACE(sizeof(uint16_t))]; struct cmsghdr align; } cm[TXSEGS];
} txjob;

typedef struct {
    pjob h;
    tun_ctx *c;
    int r;
    size_t n, nruns;
    run_t run[RUNS];
    uint8_t mem[RXJGRO * RXBUF]; // 8 x 64 KB with GRO, 64 x 2 KB without
    struct mmsghdr mh[RXJMSG];
    struct iovec iv[RXJMSG];
    struct sockaddr_in6 from[RXJMSG];
    union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr align; } cm[RXJMSG];
    axis_buf bufs[RXJPKT];
    uint8_t st[RXJPKT], src[RXJPKT];
    uint8_t *pk[RXJPKT];
    uint32_t pl[RXJPKT];
    axis_gro_group grp[RXJPKT];
    uint16_t next[RXJPKT];
    struct iovec wv[66];
} rxjob;

typedef struct { pring r; pjob *slot[RJ]; } src_ring;
static src_ring g_txr[MAXL], g_rxr[MAXL];

// UDP GSO bursts: a run of equal-size packets, optionally ended by one shorter packet, leaves
// in one message (the kernel walks the stack once per run)
static void udp_send(txjob *j, int s, const struct sockaddr_in6 *pa, axis_buf *b, size_t n) {
    tun_ctx *c = j->c;
retry:;
    size_t m = 0;
    int gso = c->gso;
    for (size_t i = 0; i < n;) {
        size_t e = i + 1, sz = b[i].len, tot = sz;
        if (gso) {
            while (e < n && e - i < 64 && b[e].len == sz && tot + sz <= 65000) tot += b[e++].len;
            if (e < n && e - i < 64 && b[e].len < sz && tot + b[e].len <= 65000) tot += b[e++].len;
        }
        for (size_t k = i; k < e; k++) j->iv[k] = (struct iovec){b[k].data, b[k].len};
        j->mh[m] = (struct mmsghdr){.msg_hdr = {.msg_name = (void *)pa, .msg_namelen = sizeof *pa, .msg_iov = &j->iv[i], .msg_iovlen = e - i}};
        if (e - i > 1) {
            struct msghdr *h = &j->mh[m].msg_hdr;
            h->msg_control = j->cm[m].buf;
            h->msg_controllen = sizeof j->cm[m].buf;
            struct cmsghdr *cmh = CMSG_FIRSTHDR(h);
            cmh->cmsg_level = SOL_UDP, cmh->cmsg_type = UDP_SEGMENT, cmh->cmsg_len = CMSG_LEN(sizeof(uint16_t));
            uint16_t s16 = (uint16_t)sz;
            memcpy(CMSG_DATA(cmh), &s16, sizeof s16);
        }
        m++;
        i = e;
    }
    for (size_t off = 0; off < m;) {
        int w = sendmmsg(s, j->mh + off, (unsigned)(m - off), 0);
        if (w < 0) {
            if (errno == EINTR) continue;
            if (gso && off == 0 && (errno == EIO || errno == EINVAL || errno == ENOPROTOOPT)) {
                c->gso = 0; // no UDP GSO on this path: one packet per message
                fprintf(stderr, "axis-tun: UDP GSO unavailable (%s), falling back\n", strerror(errno));
                goto retry;
            }
            ADD(c->tx_drop, m - off);
            break;
        }
        off += (size_t)w;
    }
}

static void tx_process(pjob *h) {
    txjob *j = (txjob *)h;
    for (size_t k = 0; k < j->nruns; k++) {
        run_t *u = &j->run[k];
        u->n = axis_seal_batch_on(u->kp, aead_for(0, u->kp), (unsigned)j->lane, j->bufs + u->off, u->n);
    }
}

static void tx_deliver(pjob *h) {
    txjob *j = (txjob *)h;
    tun_ctx *c = j->c;
    for (size_t k = 0; k < j->nruns; k++) {
        run_t *u = &j->run[k];
        uint64_t by = 0;
        for (size_t i = 0; i < u->n; i++) by += j->bufs[u->off + i].len;
        udp_send(j, c->ss[j->lane], &u->to, j->bufs + u->off, u->n);
        axis_keypair_put(u->kp);
        ADD(c->tx_pk, u->n), ADD(c->tx_by, by);
    }
    atomic_store_explicit(&h->state, PJ_FREE, memory_order_release);
}

static void *tx_source(void *arg) {
    tun_ctx *c = ((void **)arg)[0];
    int l = (int)(intptr_t)((void **)arg)[1];
    static uint8_t big[MAXL][AXIS_VNET_HDR_LEN + 65536];
    uint8_t *outs[TXSEGS];
    char nm[16];
    snprintf(nm, sizeof nm, "tx%d", l);
    pthread_setname_np(pthread_self(), nm);
    pring *r = &g_txr[l].r;
    int sat = 0;
    while (!g_stop) {
        if (!wait_in(c->tfq[l])) { pload_mark(&g_load, &sat, 0); continue; }
        txjob *j = (txjob *)pring_acquire(r);
        size_t n = 0;
        int drained = 0;
        for (int i = 0; i < TXSEGS; i++) outs[i] = j->mem[i] + AXIS_HDR_LEN;
        while (TXSEGS - n >= 128) {
            ssize_t rd = read(c->tfq[l], big[l], sizeof big[l]);
            if (rd <= AXIS_VNET_HDR_LEN) { drained = 1; break; }
            ADD(c->tx_rd, 1);
            axis_vnet_hdr vh;
            memcpy(&vh, big[l], sizeof vh);
            int k = axis_gso_split(&vh, big[l] + AXIS_VNET_HDR_LEN, (size_t)rd - AXIS_VNET_HDR_LEN, outs + n, j->lens + n,
                                   TXSEGS - n, BUFSZ - AXIS_OVERHEAD);
            if (k < 0) { ADD(c->tx_drop, 1); continue; }
            int pi = route(c, outs[n], j->lens[n]); // all segments of one read share a flow
            for (int x = 0; x < k; x++) j->peer[n + x] = (int16_t)pi;
            n += (size_t)k;
        }
        size_t bytes = 0;
        for (size_t i = 0; i < n; i++) bytes += j->lens[i];
        pload_mark(&g_load, &sat, !drained && bytes >= 65536); // a bulk flow, not a trickle of ACKs
        if (!n) continue; // the job stays free
        j->nruns = 0;
        size_t m = 0;
        for (int pi = 0; pi < c->npeers; pi++) {
            size_t off = m;
            for (size_t i = 0; i < n; i++)
                if (j->peer[i] == pi) j->bufs[m++] = (axis_buf){j->mem[i], j->lens[i], BUFSZ};
            if (m == off) continue;
            run_t *u = &j->run[j->nruns];
            u->kp = peer_tx(c, pi, &u->to);
            if (!u->kp) { ADD(c->tx_nokey, m - off); m = off; continue; }
            u->off = off, u->n = m - off, u->peer = pi;
            j->nruns++;
        }
        for (size_t i = 0; i < n; i++) c->tx_noroute += j->peer[i] < 0; // racy stat, tx thread only per lane
        if (!j->nruns) continue;
        j->n = m;
        pring_submit_auto(r, &j->h, &g_pool, &g_load);
    }
    return NULL;
}

static void rx_process(pjob *h) {
    rxjob *j = (rxjob *)h;
    for (size_t k = 0; k < j->nruns; k++) {
        run_t *u = &j->run[k];
        axis_open_batch_on(u->kp, aead_for(1, u->kp), j->bufs + u->off, u->n, j->st + u->off);
    }
}

// TUN queue for an inner packet: symmetric flow hash, so both directions of a flow use the
// same queue. The kernel steers a flow's outgoing packets to the queue its incoming packets
// were written on, so this pins every inner flow to one lane on both ends (no reordering).
static int inner_q(const uint8_t *ip, uint32_t len, int L) {
    uint32_t h = 0;
    if (len >= 20 && ip[0] >> 4 == 4) {
        uint32_t s, d;
        memcpy(&s, ip + 12, 4), memcpy(&d, ip + 16, 4);
        h = s ^ d ^ ip[9];
        size_t ihl = (size_t)(ip[0] & 15) * 4;
        if ((ip[9] == 6 || ip[9] == 17) && len >= ihl + 4) h ^= (uint32_t)(ip[ihl] << 8 | ip[ihl + 1]) ^ (uint32_t)(ip[ihl + 2] << 8 | ip[ihl + 3]);
    } else if (len >= 40 && ip[0] >> 4 == 6) {
        for (int i = 0; i < 16; i += 4) {
            uint32_t a, b;
            memcpy(&a, ip + 8 + i, 4), memcpy(&b, ip + 24 + i, 4);
            h ^= a ^ b;
        }
        h ^= ip[6];
        if ((ip[6] == 6 || ip[6] == 17) && len >= 44) h ^= (uint32_t)(ip[40] << 8 | ip[41]) ^ (uint32_t)(ip[42] << 8 | ip[43]);
    }
    h ^= h >> 16, h *= 0x45d9f3b, h ^= h >> 16;
    return (int)(h % (uint32_t)L);
}

static void rx_deliver(pjob *h) {
    rxjob *j = (rxjob *)h;
    tun_ctx *c = j->c;
    for (size_t k = 0; k < j->nruns; k++) { // key confirmation + roaming, in arrival order
        run_t *u = &j->run[k];
        source_check(c, u->dp, j->bufs + u->off, j->st + u->off, u->n);
        size_t last = SIZE_MAX;
        for (size_t i = u->off; i < u->off + u->n; i++)
            if (j->st[i] == AXIS_OK) last = i;
        if (last == SIZE_MAX) { axis_keypair_put(u->kp); continue; }
        int data = 0;
        for (size_t i = u->off; i < u->off + u->n; i++) data |= j->st[i] == AXIS_OK && j->bufs[i].len;
        axis_endpoint e;
        ep_of(&e, &j->from[j->src[last]]);
        int lane0 = j->bufs[last].data[15] == 0; // lanes >= 1 come from ephemeral ports (D007)
        pthread_mutex_lock(&c->smu);
        axis_device_rx_ok(&c->dev, u->dp, u->kp, lane0 ? &e : NULL, now_ns(), data);
        pthread_mutex_unlock(&c->smu);
        axis_keypair_put(u->kp);
    }
    size_t m = 0, bad = 0;
    for (size_t i = 0; i < j->n; i++) {
        if (j->st[i] != AXIS_OK) { bad += j->st[i] != ST_CONTROL && j->st[i] != ST_SPOOF; continue; }
        if (!j->bufs[i].len) continue; // keepalive / confirmation
        j->pk[m] = j->bufs[i].data + AXIS_HDR_LEN, j->pl[m++] = j->bufs[i].len;
    }
    ADD(c->rx_pk, m), ADD(c->rx_bad, bad);
    if (c->offload < 2) { // vnet header but no offload: one packet per write
        axis_vnet_hdr z = {0};
        for (size_t i = 0; i < m; i++) {
            struct iovec v[2] = {{&z, AXIS_VNET_HDR_LEN}, {j->pk[i], j->pl[i]}};
            if (writev(c->tfq[inner_q(j->pk[i], j->pl[i], c->L)], v, 2) < 0 && errno != EAGAIN) perror("write tun");
        }
    } else {
        size_t ng = axis_gro(j->pk, j->pl, m, j->grp, j->next);
        ADD(c->rx_wr, ng);
        for (size_t k = 0; k < ng; k++) {
            int w = 0;
            j->wv[w++] = (struct iovec){&j->grp[k].vh, AXIS_VNET_HDR_LEN};
            j->wv[w++] = (struct iovec){j->pk[j->grp[k].head], j->pl[j->grp[k].head]};
            for (uint16_t x = j->next[j->grp[k].head]; x != AXIS_GRO_END; x = j->next[x])
                j->wv[w++] = (struct iovec){j->pk[x] + j->grp[k].hdrlen, j->pl[x] - j->grp[k].hdrlen};
            int q = inner_q(j->pk[j->grp[k].head], j->pl[j->grp[k].head], c->L);
            if (writev(c->tfq[q], j->wv, w) < 0 && errno != EAGAIN) perror("write tun");
        }
    }
    atomic_store_explicit(&h->state, PJ_FREE, memory_order_release);
}

static void *rx_source(void *arg) {
    tun_ctx *c = ((void **)arg)[0];
    int r = (int)(intptr_t)((void **)arg)[1];
    char nm[16];
    snprintf(nm, sizeof nm, "rx%d", r);
    pthread_setname_np(pthread_self(), nm);
    pring *ring = &g_rxr[r].r;
    int sat = 0, coalescing = c->gro; // GRO may be on yet never coalesce (rx-gro-list on op, E011)
    while (!g_stop) {
        if (r == 0) ticks(c);
        if (!wait_in(c->rs[r])) { pload_mark(&g_load, &sat, 0); continue; }
        rxjob *j = (rxjob *)pring_acquire(ring);
        size_t nmsg = coalescing ? RXJGRO : RXJMSG, msz = coalescing ? RXBUF : BUFSZ;
        for (size_t i = 0; i < nmsg; i++) {
            j->iv[i] = (struct iovec){j->mem + i * msz, msz};
            j->mh[i] = (struct mmsghdr){.msg_hdr = {.msg_name = &j->from[i], .msg_namelen = sizeof j->from[i], .msg_iov = &j->iv[i], .msg_iovlen = 1,
                                                    .msg_control = j->cm[i].buf, .msg_controllen = sizeof j->cm[i].buf}};
        }
        int got = recvmmsg(c->rs[r], j->mh, (unsigned)nmsg, MSG_DONTWAIT, NULL);
        size_t bytes = 0, big = 0;
        for (int i = 0; i < got; i++) bytes += j->mh[i].msg_len, big += j->mh[i].msg_len > BUFSZ;
        pload_mark(&g_load, &sat, got == (int)nmsg && bytes >= 65536); // a bulk flow, not a trickle of ACKs
        if (c->gro && got == (int)nmsg) coalescing = big > 0; // full batches tell whether GRO is really merging
        if (got <= 0) continue;
        ADD(c->rx_msg, (uint64_t)got);
        size_t n = 0;
        for (int i = 0; i < got; i++) {
            size_t len = j->mh[i].msg_len, seg = len;
            for (struct cmsghdr *h = CMSG_FIRSTHDR(&j->mh[i].msg_hdr); h; h = CMSG_NXTHDR(&j->mh[i].msg_hdr, h))
                if (h->cmsg_level == SOL_UDP && h->cmsg_type == UDP_GRO) {
                    int g;
                    memcpy(&g, CMSG_DATA(h), sizeof g);
                    if (g > 0) seg = (size_t)g;
                }
            ADD(c->rx_by, len);
            for (size_t off = 0; off < len && n < RXJPKT; off += seg) {
                uint32_t l = (uint32_t)(len - off < seg ? len - off : seg);
                j->bufs[n] = (axis_buf){(uint8_t *)j->iv[i].iov_base + off, l, l};
                j->src[n++] = (uint8_t)i;
            }
        }
        // control messages now; data in runs of one receiver index, each with its keypair
        uint64_t now = now_ns();
        j->n = n, j->nruns = 0;
        for (size_t i = 0; i < n;) {
            int t = axis_msg_type(j->bufs[i].data, j->bufs[i].len);
            uint32_t idx, x;
            if (t != AXIS_MSG_DATA || axis_peek_index(j->bufs[i].data, j->bufs[i].len, &idx)) {
                j->st[i] = AXIS_EFORMAT;
                if (t == AXIS_MSG_HELLO || t == AXIS_MSG_RESP || t == AXIS_MSG_CONF || t == AXIS_MSG_COOKIE) {
                    control_in(c, j->bufs[i].data, j->bufs[i].len, &j->from[j->src[i]], now);
                    j->st[i] = ST_CONTROL;
                }
                i++;
                continue;
            }
            size_t e = i + 1;
            while (e < n && axis_msg_type(j->bufs[e].data, j->bufs[e].len) == AXIS_MSG_DATA && !axis_peek_index(j->bufs[e].data, j->bufs[e].len, &x) && x == idx) e++;
            axis_dpeer *dp = NULL;
            pthread_mutex_lock(&c->smu);
            axis_keypair *kp = axis_device_rx(&c->dev, idx, now, &dp);
            pthread_mutex_unlock(&c->smu);
            if (!kp || j->nruns == RUNS) {
                if (kp) axis_keypair_put(kp);
                for (size_t k = i; k < e; k++) j->st[k] = AXIS_EINDEX;
            } else {
                j->run[j->nruns++] = (run_t){.kp = kp, .dp = dp, .off = i, .n = e - i};
            }
            i = e;
        }
        pring_submit_auto(ring, &j->h, &g_pool, &g_load);
    }
    return NULL;
}

// listening group: R sockets on one port with SO_REUSEPORT; a classic BPF program sends data
// packets to socket (lane % R) and everything else to socket 0
static void udp_tune(tun_ctx *c, int s) {
    int big = 8 << 20, one = 1;
    if (setsockopt(s, SOL_SOCKET, SO_RCVBUFFORCE, &big, sizeof big)) setsockopt(s, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    if (setsockopt(s, SOL_SOCKET, SO_SNDBUFFORCE, &big, sizeof big)) setsockopt(s, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    c->gro = setsockopt(s, SOL_UDP, UDP_GRO, &one, sizeof one) == 0;
}

static int udp_open(tun_ctx *c, int lport) {
    int port = lport;
    for (int r = 0; r < c->L; r++) {
        int s = udp6_socket(), one = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
        udp_tune(c, s);
        struct sockaddr_in6 la = {.sin6_family = AF_INET6, .sin6_port = htons((uint16_t)port), .sin6_addr = IN6ADDR_ANY_INIT};
        if (bind(s, (struct sockaddr *)&la, sizeof la) < 0) die("bind");
        if (r == 0) { // an ephemeral listening port: the rest of the group joins the same one
            socklen_t sl = sizeof la;
            getsockname(s, (struct sockaddr *)&la, &sl);
            port = ntohs(la.sin6_port);
        }
        c->rs[r] = s;
    }
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AXIS_MSG_DATA, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, 0),
        BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 15), // counter's top byte = lane (D006)
        BPF_STMT(BPF_ALU | BPF_MOD | BPF_K, (uint32_t)c->L),
        BPF_STMT(BPF_RET | BPF_A, 0),
    };
    struct sock_fprog prog = {.len = sizeof code / sizeof code[0], .filter = code};
    if (c->L > 1 && setsockopt(c->rs[0], SOL_SOCKET, SO_ATTACH_REUSEPORT_CBPF, &prog, sizeof prog))
        fprintf(stderr, "axis-tun: reuseport BPF unavailable (%s): lanes spread by hash\n", strerror(errno));
    c->us = c->ss[0] = c->rs[0]; // lane 0 and every handshake message leave from the listening port
    for (int l = 1; l < c->L; l++) { // lanes >= 1: own ephemeral source port = own outer 5-tuple
        int s = udp6_socket();
        udp_tune(c, s);
        struct sockaddr_in6 la = {.sin6_family = AF_INET6, .sin6_addr = IN6ADDR_ANY_INIT};
        if (bind(s, (struct sockaddr *)&la, sizeof la) < 0) die("bind");
        c->ss[l] = s;
    }
    c->gso = 1; // probed on first send
    return port;
}

static void start_data_path(tun_ctx *c, pthread_t *th, int *nth) {
    ppool_start(&g_pool, c->C, &g_pool_stop);
    static void *args[2 * MAXL][2];
    for (int l = 0; l < c->L; l++) {
        for (int k = 0; k < RJ; k++) {
            g_txr[l].slot[k] = calloc(1, sizeof(txjob));
            g_rxr[l].slot[k] = calloc(1, sizeof(rxjob));
            if (!g_txr[l].slot[k] || !g_rxr[l].slot[k]) die("calloc");
            ((txjob *)g_txr[l].slot[k])->c = c, ((txjob *)g_txr[l].slot[k])->lane = l;
            ((rxjob *)g_rxr[l].slot[k])->c = c, ((rxjob *)g_rxr[l].slot[k])->r = l;
        }
        pring_init(&g_txr[l].r, RJ, g_txr[l].slot), g_txr[l].r.process = tx_process, g_txr[l].r.deliver = tx_deliver;
        pring_init(&g_rxr[l].r, RJ, g_rxr[l].slot), g_rxr[l].r.process = rx_process, g_rxr[l].r.deliver = rx_deliver;
        args[l][0] = c, args[l][1] = (void *)(intptr_t)l;
        args[MAXL + l][0] = c, args[MAXL + l][1] = (void *)(intptr_t)l;
        if (pthread_create(&th[(*nth)++], NULL, tx_source, args[l])) die("pthread_create");
        if (pthread_create(&th[(*nth)++], NULL, rx_source, args[MAXL + l])) die("pthread_create");
    }
}

static void stop_data_path(void) {
    g_pool_stop = 1;
    for (int i = 0; i < g_pool.n; i++) pthread_join(g_pool.th[i], NULL);
}
#else

// ---------------- macOS: one thread per direction ----------------
static void *tx_loop(void *arg) {
    tun_ctx *c = arg;
    static uint8_t mem[BATCH][BUFSZ];
    axis_buf bufs[BATCH];
    while (!g_stop) {
        if (!wait_in(c->tf)) continue;
        size_t n = 0;
        while (n < BATCH) {
            uint8_t *p = mem[n];
            ssize_t r = read(c->tf, p + AXIS_HDR_LEN - TUN_PI, BUFSZ - AXIS_OVERHEAD);
            if (r <= TUN_PI) break;
            bufs[n++] = (axis_buf){p, (uint32_t)(r - TUN_PI), BUFSZ};
        }
        for (int pi = 0; pi < c->npeers && n; pi++) {
            axis_buf sub[BATCH];
            size_t m = 0;
            for (size_t i = 0; i < n; i++) {
                int r = route(c, bufs[i].data + AXIS_HDR_LEN, bufs[i].len);
                if (r == pi) sub[m++] = bufs[i];
                else if (r < 0 && pi == 0) c->tx_noroute++;
            }
            if (!m) continue;
            struct sockaddr_in6 to;
            axis_keypair *kp = peer_tx(c, pi, &to);
            if (!kp) { c->tx_nokey += m; continue; }
            size_t s = axis_seal_batch(kp, sub, m);
            axis_keypair_put(kp);
            for (size_t i = 0; i < s; i++) {
                send_to(c, sub[i].data, sub[i].len, &to);
                c->tx_by += sub[i].len;
            }
            c->tx_pk += s;
        }
    }
    return NULL;
}

static void *rx_loop(void *arg) {
    tun_ctx *c = arg;
    static uint8_t mem[BATCH][BUFSZ];
    struct sockaddr_in6 from[BATCH];
    axis_buf bufs[BATCH];
    uint8_t st[BATCH];
    while (!g_stop) {
        ticks(c);
        if (!wait_in(c->us)) continue;
        size_t n = 0;
        while (n < BATCH) {
            socklen_t fl = sizeof from[n];
            ssize_t r = recvfrom(c->us, mem[n], BUFSZ, MSG_DONTWAIT, (struct sockaddr *)&from[n], &fl);
            if (r <= 0) break;
            bufs[n] = (axis_buf){mem[n], (uint32_t)r, BUFSZ};
            c->rx_by += (uint64_t)r;
            n++;
        }
        if (!n) continue;
        rx_open(c, bufs, n, st, from, NULL);
        for (size_t i = 0; i < n; i++) {
            if (st[i] != AXIS_OK) { c->rx_bad += st[i] != ST_CONTROL && st[i] != ST_SPOOF; continue; }
            if (!bufs[i].len) continue; // keepalive
            uint8_t *p = bufs[i].data + AXIS_HDR_LEN - TUN_PI;
            uint32_t fam = htonl((p[TUN_PI] >> 4) == 6 ? AF_INET6 : AF_INET);
            memcpy(p, &fam, 4);
            if (write(c->tf, p, bufs[i].len + TUN_PI) < 0 && errno != EAGAIN && errno != ENOBUFS) perror("write tun");
            c->rx_pk++;
        }
    }
    return NULL;
}
#endif

// HOST:PORT or [V6]:PORT -> sockaddr_in6 (IPv4 as a mapped address)
static int resolve(const char *hostport, struct sockaddr_in6 *out) {
    char host[128];
    snprintf(host, sizeof host, "%s", hostport);
    char *colon = strrchr(host, ':'), *h = host;
    if (!colon) return -1;
    *colon = 0;
    if (*h == '[') {
        h++;
        char *e = strchr(h, ']');
        if (!e) return -1;
        *e = 0;
    }
    struct addrinfo hints = {.ai_family = AF_INET6, .ai_socktype = SOCK_DGRAM, .ai_flags = AI_V4MAPPED | AI_ALL}, *res;
    if (getaddrinfo(h, colon + 1, &hints, &res)) return -1;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "genkey")) return genkey(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "pubkey")) return pubkey(argv[2]);
    static tun_ctx c;
    const char *keyf = NULL, *addr = NULL, *paddr = NULL, *pskf = NULL, *peers[16];
    int lport = 0, opt, np = 0, lanes = 0, pool = -1, keepalive = 0;
    while ((opt = getopt(argc, argv, "k:K:s:l:a:P:Lj:c:A:")) != -1) {
        if (opt == 'k') keyf = optarg;
        else if (opt == 'K' && np < 16) peers[np++] = optarg;
        else if (opt == 's') pskf = optarg;
        else if (opt == 'l') lport = atoi(optarg);
        else if (opt == 'a') addr = optarg;
        else if (opt == 'P') paddr = optarg;
        else if (opt == 'L') c.force_load = 1;
        else if (opt == 'j') lanes = atoi(optarg);
        else if (opt == 'c') pool = atoi(optarg);
        else if (opt == 'A') keepalive = atoi(optarg);
    }
    if (!keyf || !np || !addr || !paddr) {
        fprintf(stderr, "usage: axis-tun genkey FILE | pubkey FILE |\n"
                        "       -k KEYFILE -K PUB[@HOST:PORT][=PREFIX[,PREFIX...]] [-K ...] [-s PSKFILE] [-l PORT] [-L] [-j LANES] [-c WORKERS] [-A SECONDS] -a LOCAL_IP -P PEER_IP\n"
                        "       HOST may be [IPv6]; -A: persistent keepalive for every peer (behind NAT)\n");
        return 2;
    }
    pthread_mutex_init(&c.smu, NULL);
    uint8_t priv[32], psk[32];
    load_hex(keyf, priv, 32);
    if (pskf) load_hex(pskf, psk, 32);
    if (axis_device_init(&c.dev, priv, (size_t)np)) { fprintf(stderr, "bad private key\n"); return 1; }
    axis_wipe(priv, 32);
    for (int i = 0; i < np; i++) { // PUB[@HOST:PORT][=INNER_IP]
        char spec[256];
        snprintf(spec, sizeof spec, "%s", peers[i]);
        char *eq = strchr(spec, '='), *at = strchr(spec, '@');
        if (eq) *eq++ = 0;
        if (at) *at++ = 0;
        uint8_t pub[32];
        struct sockaddr_in6 sa;
        axis_endpoint e;
        if (strlen(spec) != 64 || parse_hex(spec, pub, 32)) { fprintf(stderr, "peer %d: public key must be 64 hex chars\n", i); return 2; }
        if (at && resolve(at, &sa)) { fprintf(stderr, "peer %d: cannot resolve %s\n", i, at); return 2; }
        if (at) ep_of(&e, &sa);

        axis_dpeer *dp = axis_device_add_peer(&c.dev, pub, pskf ? psk : NULL, at ? &e : NULL);
        if (!dp) { fprintf(stderr, "peer %d: rejected (bad or duplicate key)\n", i); return 1; }
        dp->keepalive_ns = (uint64_t)keepalive * 1000000000ULL;
        char all[] = "0.0.0.0/0,::/0"; // writable: strtok cuts it
        if (!eq && np == 1) eq = all;   // the only peer: everything (as before)
        for (char *tok = eq ? strtok(eq, ",") : NULL; tok; tok = strtok(NULL, ","))
            if (axis_aip_add(&c.aip, tok, dp)) { fprintf(stderr, "peer %d: bad allowed prefix %s\n", i, tok); return 2; }
        if (!eq) fprintf(stderr, "axis-tun: peer %d has no allowed IPs (nothing routed to or accepted from it)\n", i);
    }
    c.npeers = np;
    axis_wipe(psk, 32);

#if defined(__linux__)
    long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    c.L = lanes > 0 ? lanes : (int)(ncpu / 8);
    c.L = c.L < 1 ? 1 : c.L > MAXL ? MAXL : c.L;
    c.C = pool >= 0 ? pool : ncpu >= 8 ? c.L : 0; // on 4 cores one worker only adds hand-offs (op: 146 vs 423 Mb/s)
    int port = udp_open(&c, lport);
    char ifn[64] = {0};
    c.tf = tun_open(ifn, sizeof ifn, &c.offload, c.L, c.tfq);
    configure(ifn, addr, paddr);
    fprintf(stderr, "axis-tun: %s, %d peer(s), aead %s, udp :%d, %d lane(s), %d crypto worker(s), tun offload %s, udp gro %s%s\n", ifn, np,
            axis_aead_impl(), port, c.L, c.C, c.offload == 2 ? "tso" : "off", c.gro ? "on" : "off", c.force_load ? ", forced under-load" : "");
#else
    (void)lanes, (void)pool;
    c.us = udp6_socket();
    int big = 8 << 20;
    setsockopt(c.us, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    setsockopt(c.us, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    struct sockaddr_in6 la = {.sin6_family = AF_INET6, .sin6_port = htons((uint16_t)lport), .sin6_addr = IN6ADDR_ANY_INIT, .sin6_len = sizeof la};
    if (bind(c.us, (struct sockaddr *)&la, sizeof la) < 0) die("bind");
    char ifn[64] = {0};
    c.tf = tun_open(ifn, sizeof ifn, &c.offload, 1, NULL);
    configure(ifn, addr, paddr);
    fprintf(stderr, "axis-tun: %s, %d peer(s), aead %s, udp :%d%s\n", ifn, np, axis_aead_impl(), lport, c.force_load ? ", forced under-load" : "");
#endif
    for (int i = 0; i < np; i++) { // handshake at start with every peer we can reach
        struct sockaddr_in6 to;
        axis_keypair *kp = peer_tx(&c, i, &to);
        if (kp) axis_keypair_put(kp);
    }
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

#if defined(__linux__)
    pthread_t th[2 * MAXL];
    int nth = 0;
    start_data_path(&c, th, &nth);
    for (int i = 0; i < nth; i++) pthread_join(th[i], NULL);
    stop_data_path();
#else
    pthread_t tt, rt;
    if (pthread_create(&tt, NULL, tx_loop, &c)) die("pthread_create");
    if (pthread_create(&rt, NULL, rx_loop, &c)) die("pthread_create");
    pthread_join(tt, NULL);
    pthread_join(rt, NULL);
#endif
    fprintf(stderr, "axis-tun: tx %llu pkts %llu B (dropped %llu, no key %llu, tun reads %llu), rx %llu pkts %llu B (rejected %llu, udp msgs %llu, tun writes %llu)\n",
            (unsigned long long)c.tx_pk, (unsigned long long)c.tx_by, (unsigned long long)c.tx_drop, (unsigned long long)c.tx_nokey,
            (unsigned long long)c.tx_rd, (unsigned long long)c.rx_pk, (unsigned long long)c.rx_by, (unsigned long long)c.rx_bad,
            (unsigned long long)c.rx_msg, (unsigned long long)c.rx_wr);
    uint64_t keys = 0;
    for (int i = 0; i < np; i++) keys += c.dev.peers[i].handshakes;
    fprintf(stderr, "axis-tun: handshake msgs ok %llu, rejected %llu, initiations sent %llu, keys installed %llu, cookies sent %llu / received %llu, no route %llu, spoofed source %llu\n",
            (unsigned long long)c.hs_ok, (unsigned long long)c.hs_bad, (unsigned long long)c.hs_sent, (unsigned long long)keys,
            (unsigned long long)c.ck_sent, (unsigned long long)c.ck_rx, (unsigned long long)c.tx_noroute, (unsigned long long)c.rx_spoof);
    axis_aip_free(&c.aip);
    axis_device_free(&c.dev);
    return 0;
}
