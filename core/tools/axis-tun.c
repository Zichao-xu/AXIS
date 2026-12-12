// axis-tun: AXIS tunnel (spec docs/spec/axis-v2.md) over the device layer: one identity, peers
// with allowed IPs, handshakes on demand, rekeys, cookies, keepalives.
//
// One data path on every platform (PRINCIPLES 9): lane l = TUN queue l -> source thread ->
// [seal: inline or by a free pool worker (D007)] -> ordered UDP send on socket l; receive:
// socket r -> source thread -> [open: inline or pool] -> ordered TUN write. Platform
// differences live only in the seven I/O functions of the "platform" section: Linux adds a
// multi-queue TUN with TSO/GRO offload (E011), UDP GSO/GRO, recvmmsg/sendmmsg and a
// reuseport group steered by lane; macOS has one utun queue, so one lane.
//
//   axis-tun genkey FILE      # new identity: private key to FILE (0600), prints the public key
//   axis-tun pubkey FILE      # prints the public key of FILE
//   axis-tun show IFACE       # live state of a running tunnel (like `wg show`)
//   axis-tun -f CONF          # configuration in wg-quick's format (see load_conf), or the flags:
//   axis-tun -k FILE -K PUB[@HOST:PORT[,HOST:PORT...]][=PREFIX[,PREFIX...]] [-K ...] [-s PSK_FILE]
//            [-l PORT] [-L] [-d] [-j LANES] [-c WORKERS] [-A SECONDS] -a LOCAL_IP -P PEER_IP
//     HOST may be [IPv6]; sockets are dual-stack. -L: always "under load" (forces cookies).
//     -j / -c: lanes / crypto workers (default from the core count). -A: persistent keepalive.
//     Each PREFIX other than a default route gets a route into the tunnel unless one exists
//     (the LAN we are on keeps its own). The first HOST is looked up again while handshakes
//     stall. Several HOST:PORT are paths to the peer (D008): probed, and traffic moves off one
//     that goes down; small packets also go on a second live path unless -d.
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#include "axis/allowedips.h"
#include "axis/dataplane.h"
#include "axis/device.h"
#include "axis/offload.h"
#include "pipe.h"
#include "prof.h"

// Every constant has a source (PRINCIPLES 10).
#define MTU 1420     // 1500 - 40 (IPv6) - 8 (UDP) - 32 (AXIS header + tag)
#define BUFSZ 2048   // one wire packet: >= MTU + 32
#define BURST 65536  // largest IP datagram = largest TSO read / UDP GRO burst
#define TXSEGS 256   // two BURST reads cut at the smallest MSS we accept (536): 2 x 123
#define GROSEGS 64   // the kernel merges at most 64 datagrams into one UDP GRO burst
#define RXJPKT 512   // packets per receive job ...
#define RJ (AXIS_REPLAY_BITS / RXJPKT / 2) // ... and jobs in flight per source: the pool may open
                                           // them out of order, so all must fit half a window
#define RXJGRO (RXJPKT / GROSEGS) // messages per receive while GRO merges (8 x 64 KB)
#define RXJMSG 64    // messages per receive otherwise (one packet each)
#define MAXL AXIS_LANES
#define THREADS_PER_LANE 4 // a lane at full rate keeps ~4 hardware threads busy: its send and
                           // receive sources and the kernel work of both (E012 R4, D007)

#define ADD(x, v) __atomic_fetch_add(&(x), (v), __ATOMIC_RELAXED) // stats shared by threads
#define ST_CONTROL 200 // a handshake / cookie message, consumed
#define ST_SPOOF 201   // authenticated, but the inner source belongs to another peer (spec 8.6)
#define DUP_MAX (256 + AXIS_OVERHEAD) // D008: packets up to this wire size also go on a second path

static volatile sig_atomic_t g_stop;
static volatile int g_pool_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }
static void die(const char *m) { perror(m); exit(1); }

typedef struct {
    axis_device dev;
    pthread_mutex_t smu; // guards dev
    axis_aip aip;        // allowed IPs (spec 8.6)
    int npeers, force_load, offload, gso, gro, dup;
    int L, C;            // lanes, crypto workers
    int tfq[MAXL], rs[MAXL], ss[MAXL]; // per lane: TUN queue, receiving socket, sending socket
    int us;              // handshakes, cookies, keepalives and lane 0 leave from here
    uint64_t load_t0, load_n, load_limit, last_tick;
    const char *host[16]; // per peer: HOST:PORT as given, re-resolved while handshakes stall
    uint64_t resolved_ns[16], switches[16];
    uint64_t tx_pk, tx_by, tx_drop, tx_rd, tx_nokey, tx_noroute, rx_pk, rx_by, rx_bad, rx_msg, rx_wr, hs_ok, hs_bad, hs_sent,
        ck_sent, ck_rx, rx_spoof, tx_dup, rx_dup, resets;
    uint64_t ptx[16], prx[16]; // per peer, wire bytes (UAPI tx_bytes / rx_bytes)
    char *aips[16];            // per peer, allowed IPs as configured (UAPI allowed_ip)
    int port;
    char ifn[64];
} tun_ctx;

typedef struct { axis_keypair *kp; axis_dpeer *dp; struct sockaddr_in6 to, dup; int has_dup; size_t off, n; } run_t;

// ---------------------------------------------------------------------------------------
// platform: TUN, interface, sockets, and the four I/O calls. Nothing else differs.
// ---------------------------------------------------------------------------------------
#if defined(__linux__)
#include <linux/filter.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#include <netinet/udp.h>
#ifndef UDP_SEGMENT
#define UDP_SEGMENT 103
#endif
#ifndef UDP_GRO
#define UDP_GRO 104
#endif
#ifndef SOL_UDP
#define SOL_UDP 17
#endif
#ifndef TUN_F_USO4
#define TUN_F_USO4 0x20
#define TUN_F_USO6 0x40
#endif
#ifndef SO_ATTACH_REUSEPORT_CBPF
#define SO_ATTACH_REUSEPORT_CBPF 51
#endif
#define TUN_QUEUES MAXL
typedef struct { // send scratch: GSO bursts
    struct mmsghdr mh[TXSEGS];
    struct iovec iv[TXSEGS];
    union { char buf[CMSG_SPACE(sizeof(uint16_t))]; struct cmsghdr a; } cm[TXSEGS];
} txio;
typedef struct { // receive scratch
    struct mmsghdr mh[RXJMSG];
    struct iovec iv[RXJMSG];
    union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr a; } cm[RXJMSG];
    axis_gro_group grp[RXJPKT];
    uint16_t next[RXJPKT];
    struct iovec wv[GROSEGS + 2];
} rxio;
#else
#include <net/if_utun.h>
#include <sys/kern_control.h>
#include <sys/sys_domain.h>
#define TUN_QUEUES 1 // utun: one queue, so one lane
typedef struct { char unused; } txio;
typedef struct { char unused; } rxio;
#endif

typedef struct {
    pjob h;
    tun_ctx *c;
    int lane;
    size_t nruns;
    run_t run[16];
    uint8_t mem[TXSEGS][BUFSZ];
    uint32_t lens[TXSEGS];
    int16_t peer[TXSEGS];
    axis_buf bufs[TXSEGS];
    txio io;
} txjob;

typedef struct {
    pjob h;
    tun_ctx *c;
    int r;
    size_t n, nruns;
    run_t run[64];
    uint8_t mem[RXJGRO * BURST];      // 8 x 64 KB while GRO merges, else 64 x 2 KB
    uint8_t *mbase[RXJMSG];           // received datagrams: start, length, GRO segment size
    uint32_t mlen[RXJMSG], mseg[RXJMSG];
    struct sockaddr_in6 from[RXJMSG];
    axis_buf bufs[RXJPKT];
    uint8_t st[RXJPKT], src[RXJPKT], q[RXJPKT];
    uint8_t *pk[RXJPKT];
    uint32_t pl[RXJPKT];
    rxio io;
} rxjob;

static int wait_in(int fd, int ms) {
    struct pollfd p = {.fd = fd, .events = POLLIN};
    int r = poll(&p, 1, ms);
    if (r < 0 && errno != EINTR) die("poll");
    return r > 0;
}

static int run(const char *cmd) {
    int rc = system(cmd);
    if (rc != 0) fprintf(stderr, "axis-tun: command failed (%d): %s\n", rc, cmd);
    return rc;
}

// one dual-stack socket family for everything: IPv4 peers appear as ::ffff:a.b.c.d, so an
// endpoint is always a sockaddr_in6 (28 bytes = AXIS_ENDPOINT_MAX)
static int udp6_socket(tun_ctx *c) {
    int s = socket(AF_INET6, SOCK_DGRAM, 0), off = 0, big = 8 << 20;
    if (s < 0) die("socket(AF_INET6)");
    setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
#if defined(__linux__)
    int one = 1;
    if (setsockopt(s, SOL_SOCKET, SO_RCVBUFFORCE, &big, sizeof big)) setsockopt(s, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    if (setsockopt(s, SOL_SOCKET, SO_SNDBUFFORCE, &big, sizeof big)) setsockopt(s, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    c->gro = setsockopt(s, SOL_UDP, UDP_GRO, &one, sizeof one) == 0;
#else
    (void)c;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, &big, sizeof big), setsockopt(s, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
#endif
    return s;
}

#if defined(__linux__)
// (1) TUN: one fd per lane on a multi-queue device; the kernel spreads inner flows over them
static void tun_open(tun_ctx *c, char *name, size_t nlen) {
    struct ifreq ifr = {0};
    strncpy(ifr.ifr_name, "axis%d", IFNAMSIZ - 1);
    for (int q = 0; q < c->L; q++) {
        int f = open("/dev/net/tun", O_RDWR);
        if (f < 0) die("/dev/net/tun");
        ifr.ifr_flags = IFF_TUN | IFF_NO_PI | IFF_VNET_HDR | (c->L > 1 ? IFF_MULTI_QUEUE : 0);
        if (ioctl(f, TUNSETIFF, &ifr) < 0) die("TUNSETIFF"); // fills in the name for the next queues
        unsigned tso = TUN_F_CSUM | TUN_F_TSO4 | TUN_F_TSO6; // + UDP segmentation offload on Linux 6.2+ (H-DP-11)
        int off = ioctl(f, TUNSETOFFLOAD, tso | TUN_F_USO4 | TUN_F_USO6) == 0 ? 3 : ioctl(f, TUNSETOFFLOAD, tso) == 0 ? 2 : 1;
        c->offload = q && c->offload < off ? c->offload : off;
        fcntl(f, F_SETFL, fcntl(f, F_GETFL) | O_NONBLOCK);
        c->tfq[q] = f;
    }
    snprintf(name, nlen, "%s", ifr.ifr_name);
}

// (2) interface
static void configure(const char *ifn, const char *addr, const char *peer) {
    char cmd[512];
    snprintf(cmd, sizeof cmd, "(ip addr add %s peer %s dev %s && ip link set %s mtu %d up) 2>/dev/null || ifconfig %s %s pointopoint %s mtu %d up",
             addr, peer, ifn, ifn, MTU, ifn, addr, peer, MTU);
    if (run(cmd)) exit(1);
}

// wg-quick's way: an address with its prefix on the interface, no peer address; then link up
static void configure_addr(const char *ifn, const char *a) {
    char cmd[256];
    snprintf(cmd, sizeof cmd, "ip address add %s dev %s", a, ifn);
    if (run(cmd)) exit(1);
}

static void link_up(const char *ifn) {
    char cmd[128];
    snprintf(cmd, sizeof cmd, "ip link set %s mtu %d up", ifn, MTU);
    if (run(cmd)) exit(1);
}

static void route_add(const char *ifn, const char *prefix) {
    char cmd[256];
    snprintf(cmd, sizeof cmd, "ip route add %s dev %s 2>/dev/null", prefix, ifn);
    if (system(cmd)) fprintf(stderr, "axis-tun: route %s not added (exists?)\n", prefix);
}

// (3) sockets: a SO_REUSEPORT group on the listening port, one socket per lane; a classic BPF
// program steers data packets by lane (the counter's top byte, D006) and everything else to
// socket 0. Lane 0 sends from the listening port, lanes >= 1 from their own ephemeral port,
// so every lane is its own outer 5-tuple (D007).
static int udp_open(tun_ctx *c, int lport) {
    int port = lport, one = 1;
    for (int r = 0; r < c->L; r++) {
        int s = udp6_socket(c);
        setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
        struct sockaddr_in6 la = {.sin6_family = AF_INET6, .sin6_port = htons((uint16_t)port), .sin6_addr = IN6ADDR_ANY_INIT};
        if (bind(s, (struct sockaddr *)&la, sizeof la) < 0) die("bind");
        socklen_t sl = sizeof la;
        getsockname(s, (struct sockaddr *)&la, &sl);
        port = ntohs(la.sin6_port); // an ephemeral port: the rest of the group joins it
        c->rs[r] = s;
    }
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AXIS_MSG_DATA, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, 0),
        BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 15),
        BPF_STMT(BPF_ALU | BPF_MOD | BPF_K, (uint32_t)c->L),
        BPF_STMT(BPF_RET | BPF_A, 0),
    };
    struct sock_fprog prog = {.len = sizeof code / sizeof code[0], .filter = code};
    if (c->L > 1 && setsockopt(c->rs[0], SOL_SOCKET, SO_ATTACH_REUSEPORT_CBPF, &prog, sizeof prog))
        fprintf(stderr, "axis-tun: reuseport BPF unavailable (%s): lanes spread by hash\n", strerror(errno));
    c->us = c->ss[0] = c->rs[0];
    for (int l = 1; l < c->L; l++) {
        int s = udp6_socket(c);
        struct sockaddr_in6 la = {.sin6_family = AF_INET6, .sin6_addr = IN6ADDR_ANY_INIT};
        if (bind(s, (struct sockaddr *)&la, sizeof la) < 0) die("bind");
        c->ss[l] = s;
    }
    c->gso = 1; // probed on first send
    return port;
}

// (4) read TUN queue l into the job: TSO/USO reads cut into wire-sized segments (E011)
static size_t tun_read(tun_ctx *c, int l, txjob *j, int *drained) {
    static uint8_t big[MAXL][AXIS_VNET_HDR_LEN + BURST];
    uint8_t *outs[TXSEGS];
    size_t n = 0;
    *drained = 0;
    for (int i = 0; i < TXSEGS; i++) outs[i] = j->mem[i] + AXIS_HDR_LEN;
    while (TXSEGS - n >= TXSEGS / 2) { // room for one more BURST read
        ssize_t rd = read(c->tfq[l], big[l], sizeof big[l]);
        if (rd <= AXIS_VNET_HDR_LEN) { *drained = 1; break; }
        ADD(c->tx_rd, 1);
        axis_vnet_hdr vh;
        memcpy(&vh, big[l], sizeof vh);
        int k = axis_gso_split(&vh, big[l] + AXIS_VNET_HDR_LEN, (size_t)rd - AXIS_VNET_HDR_LEN, outs + n, j->lens + n, TXSEGS - n,
                               BUFSZ - AXIS_OVERHEAD);
        if (k < 0) { ADD(c->tx_drop, 1); continue; }
        n += (size_t)k;
    }
    return n;
}

// (5) write opened packets to a TUN queue, coalescing TCP (E011) and, with USO, UDP flows
// (H-DP-11) back into large writes
static void tun_write(tun_ctx *c, int fd, rxjob *j, size_t m) {
    if (c->offload < 2) { // vnet header but no offload: one packet per write
        axis_vnet_hdr z = {0};
        for (size_t i = 0; i < m; i++) {
            struct iovec v[2] = {{&z, AXIS_VNET_HDR_LEN}, {j->pk[i], j->pl[i]}};
            if (writev(fd, v, 2) < 0 && errno != EAGAIN) perror("write tun");
        }
        return;
    }
    size_t ng = axis_gro(j->pk, j->pl, m, c->offload > 2, j->io.grp, j->io.next);
    ADD(c->rx_wr, ng);
    for (size_t k = 0; k < ng; k++) {
        int w = 0;
        axis_gro_group *g = &j->io.grp[k];
        j->io.wv[w++] = (struct iovec){&g->vh, AXIS_VNET_HDR_LEN};
        j->io.wv[w++] = (struct iovec){j->pk[g->head], j->pl[g->head]};
        for (uint16_t x = j->io.next[g->head]; x != AXIS_GRO_END; x = j->io.next[x])
            j->io.wv[w++] = (struct iovec){j->pk[x] + g->hdrlen, j->pl[x] - g->hdrlen};
        if (writev(fd, j->io.wv, w) < 0 && errno != EAGAIN) perror("write tun");
    }
}

// (6) receive a batch of datagrams (UDP GRO bursts while the kernel really merges them)
static int udp_recv(tun_ctx *c, int s, rxjob *j, int *coalescing) {
    size_t nmsg = *coalescing ? RXJGRO : RXJMSG, msz = *coalescing ? BURST : BUFSZ;
    for (size_t i = 0; i < nmsg; i++) {
        j->io.iv[i] = (struct iovec){j->mem + i * msz, msz};
        j->io.mh[i] = (struct mmsghdr){.msg_hdr = {.msg_name = &j->from[i], .msg_namelen = sizeof j->from[i], .msg_iov = &j->io.iv[i],
                                                   .msg_iovlen = 1, .msg_control = j->io.cm[i].buf, .msg_controllen = sizeof j->io.cm[i].buf}};
    }
    int got = recvmmsg(s, j->io.mh, (unsigned)nmsg, MSG_DONTWAIT, NULL), big = 0, cut = 0;
    for (int i = 0; i < got; i++) {
        j->mbase[i] = j->io.iv[i].iov_base, j->mlen[i] = j->io.mh[i].msg_len, j->mseg[i] = j->mlen[i];
        for (struct cmsghdr *h = CMSG_FIRSTHDR(&j->io.mh[i].msg_hdr); h; h = CMSG_NXTHDR(&j->io.mh[i].msg_hdr, h))
            if (h->cmsg_level == SOL_UDP && h->cmsg_type == UDP_GRO) {
                int g;
                memcpy(&g, CMSG_DATA(h), sizeof g);
                if (g > 0) j->mseg[i] = (uint32_t)g;
            }
        if (j->io.mh[i].msg_hdr.msg_flags & MSG_TRUNC) // a GRO burst cut by a one-packet buffer: keep the whole
            j->mlen[i] = j->mseg[i] < j->mlen[i] ? j->mlen[i] - j->mlen[i] % j->mseg[i] : 0, cut = 1; // segments (E015)
        big += j->mlen[i] > BUFSZ;
    }
    if (cut) *coalescing = 1;
    else if (c->gro && got == (int)nmsg) *coalescing = big > 0; // full batches tell whether GRO really merges (E011)
    return got;
}

// (7) send sealed packets: a run of equal sizes, optionally ended by one shorter packet,
// leaves as one UDP GSO burst
static void udp_send(tun_ctx *c, txjob *j, int s, const struct sockaddr_in6 *to, axis_buf *b, size_t n) {
retry:;
    size_t m = 0;
    int gso = c->gso;
    for (size_t i = 0; i < n;) {
        size_t e = i + 1, sz = b[i].len, tot = sz;
        if (gso) {
            while (e < n && e - i < GROSEGS && b[e].len == sz && tot + sz <= BURST - 536) tot += b[e++].len;
            if (e < n && e - i < GROSEGS && b[e].len < sz && tot + b[e].len <= BURST - 536) tot += b[e++].len;
        }
        for (size_t k = i; k < e; k++) j->io.iv[k] = (struct iovec){b[k].data, b[k].len};
        j->io.mh[m] = (struct mmsghdr){.msg_hdr = {.msg_name = (void *)to, .msg_namelen = sizeof *to, .msg_iov = &j->io.iv[i], .msg_iovlen = e - i}};
        if (e - i > 1) {
            struct msghdr *h = &j->io.mh[m].msg_hdr;
            h->msg_control = j->io.cm[m].buf, h->msg_controllen = sizeof j->io.cm[m].buf;
            struct cmsghdr *cmh = CMSG_FIRSTHDR(h);
            cmh->cmsg_level = SOL_UDP, cmh->cmsg_type = UDP_SEGMENT, cmh->cmsg_len = CMSG_LEN(sizeof(uint16_t));
            uint16_t s16 = (uint16_t)sz;
            memcpy(CMSG_DATA(cmh), &s16, sizeof s16);
        }
        m++, i = e;
    }
    for (size_t off = 0; off < m;) {
        int w = sendmmsg(s, j->io.mh + off, (unsigned)(m - off), 0);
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
#else // macOS
#define UTUN_AF 4 // utun prepends a 4-byte address family to every packet

static void tun_open(tun_ctx *c, char *name, size_t nlen) {
    int fd = socket(PF_SYSTEM, SOCK_DGRAM, SYSPROTO_CONTROL);
    if (fd < 0) die("socket(utun)");
    struct ctl_info ci = {0};
    strlcpy(ci.ctl_name, UTUN_CONTROL_NAME, sizeof ci.ctl_name);
    if (ioctl(fd, CTLIOCGINFO, &ci) < 0) die("CTLIOCGINFO");
    struct sockaddr_ctl sc = {.sc_len = sizeof sc, .sc_family = AF_SYSTEM, .ss_sysaddr = AF_SYS_CONTROL, .sc_id = ci.ctl_id, .sc_unit = 0};
    if (connect(fd, (struct sockaddr *)&sc, sizeof sc) < 0) die("connect(utun)");
    socklen_t l = (socklen_t)nlen;
    if (getsockopt(fd, SYSPROTO_CONTROL, UTUN_OPT_IFNAME, name, &l) < 0) die("UTUN_OPT_IFNAME");
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    c->tfq[0] = fd;
}

static void configure(const char *ifn, const char *addr, const char *peer) {
    char cmd[512];
    snprintf(cmd, sizeof cmd, "ifconfig %s inet %s %s mtu %d up", ifn, addr, peer, MTU);
    if (run(cmd)) exit(1);
}

// wg-quick's way on Darwin: inet A A alias (the address is its own destination); then link up
static void configure_addr(const char *ifn, const char *a) {
    char cmd[256], host[64];
    snprintf(host, sizeof host, "%s", a);
    if (strchr(host, '/')) *strchr(host, '/') = 0;
    if (strchr(a, ':')) snprintf(cmd, sizeof cmd, "ifconfig %s inet6 %s alias", ifn, a);
    else snprintf(cmd, sizeof cmd, "ifconfig %s inet %s %s alias", ifn, a, host);
    if (run(cmd)) exit(1);
}

static void link_up(const char *ifn) {
    char cmd[128];
    snprintf(cmd, sizeof cmd, "ifconfig %s mtu %d up", ifn, MTU);
    if (run(cmd)) exit(1);
}

static void route_add(const char *ifn, const char *prefix) {
    char cmd[256];
    snprintf(cmd, sizeof cmd, "route -q -n add %s %s -interface %s >/dev/null 2>&1", strchr(prefix, ':') ? "-inet6" : "-net", prefix, ifn);
    if (system(cmd)) fprintf(stderr, "axis-tun: route %s not added (exists?)\n", prefix);
}

static int udp_open(tun_ctx *c, int lport) {
    int s = udp6_socket(c);
    struct sockaddr_in6 la = {.sin6_family = AF_INET6, .sin6_port = htons((uint16_t)lport), .sin6_addr = IN6ADDR_ANY_INIT, .sin6_len = sizeof la};
    if (bind(s, (struct sockaddr *)&la, sizeof la) < 0) die("bind");
    socklen_t sl = sizeof la;
    getsockname(s, (struct sockaddr *)&la, &sl);
    c->us = c->rs[0] = c->ss[0] = s;
    return ntohs(la.sin6_port);
}

static size_t tun_read(tun_ctx *c, int l, txjob *j, int *drained) {
    size_t n = 0;
    *drained = 0;
    while (n < TXSEGS) { // read straight into place; the family word lands in the header gap
        ssize_t r = read(c->tfq[l], j->mem[n] + AXIS_HDR_LEN - UTUN_AF, BUFSZ - AXIS_OVERHEAD);
        if (r <= UTUN_AF) { *drained = 1; break; }
        ADD(c->tx_rd, 1);
        j->lens[n++] = (uint32_t)(r - UTUN_AF);
    }
    return n;
}

static void tun_write(tun_ctx *c, int fd, rxjob *j, size_t m) {
    for (size_t i = 0; i < m; i++) {
        uint32_t fam = htonl(j->pk[i][0] >> 4 == 6 ? AF_INET6 : AF_INET);
        struct iovec v[2] = {{&fam, UTUN_AF}, {j->pk[i], j->pl[i]}};
        if (writev(fd, v, 2) < 0 && errno != EAGAIN && errno != ENOBUFS) perror("write tun");
    }
    ADD(c->rx_wr, m);
}

static int udp_recv(tun_ctx *c, int s, rxjob *j, int *coalescing) {
    (void)c, (void)coalescing;
    int got = 0;
    for (; got < RXJMSG; got++) {
        socklen_t fl = sizeof j->from[got];
        j->mbase[got] = j->mem + (size_t)got * BUFSZ;
        ssize_t r = recvfrom(s, j->mbase[got], BUFSZ, MSG_DONTWAIT, (struct sockaddr *)&j->from[got], &fl);
        if (r <= 0) break;
        j->mlen[got] = j->mseg[got] = (uint32_t)r;
    }
    return got;
}

static void udp_send(tun_ctx *c, txjob *j, int s, const struct sockaddr_in6 *to, axis_buf *b, size_t n) {
    (void)j;
    for (size_t i = 0; i < n; i++)
        if (sendto(s, b[i].data, b[i].len, 0, (const struct sockaddr *)to, sizeof *to) < 0) ADD(c->tx_drop, 1);
}
#endif

// ---------------------------------------------------------------------------------------
// keys and control (shared)
// ---------------------------------------------------------------------------------------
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

static uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (uint64_t)t.tv_sec * 1000000000ULL + (uint64_t)t.tv_nsec;
}

static void ep_of(axis_endpoint *e, const struct sockaddr_in6 *sa) {
    memset(e, 0, sizeof *e);
    e->len = sizeof *sa;
    memcpy(e->b, sa, sizeof *sa);
}

// ---------------------------------------------------------------------------------------
// configuration file (wg-quick's format) and the status socket (WireGuard's UAPI "get")
// ---------------------------------------------------------------------------------------
#define UAPI_DIR "/var/run/axis" // wireguard-go: /var/run/wireguard/IFACE.sock
typedef struct { uint8_t pub[32], psk[32]; int has_psk, keepalive; char eps[256], aips[512]; } peer_cfg;
typedef struct {
    uint8_t priv[32];
    int has_priv, port, table_off, lanes, workers, dup, naddr, npeers, kernel; // kernel: DataPath = kernel (D011)
    char addr[8][64];
    peer_cfg peer[16];
} conf;

static int b64val(int ch) {
    return ch >= 'A' && ch <= 'Z' ? ch - 'A' : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26 : ch >= '0' && ch <= '9' ? ch - '0' + 52
         : ch == '+' ? 62 : ch == '/' ? 63 : -1;
}

// a 32-byte key: 64 hex digits (AXIS key files) or 44 base64 characters (WireGuard's form)
static int parse_key(const char *k, uint8_t out[32]) {
    size_t n = strlen(k), o = 0;
    if (n == 64) return parse_hex(k, out, 32);
    if (n != 44 || k[43] != '=') return -1;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < 43; i++) {
        int v = b64val(k[i]);
        if (v < 0) return -1;
        acc = acc << 6 | (uint32_t)v, bits += 6;
        if (bits >= 8 && o < 32) bits -= 8, out[o++] = (uint8_t)(acc >> bits);
    }
    return o == 32 ? 0 : -1;
}

static char *trim(char *t) {
    while (*t == ' ' || *t == '\t') t++;
    char *e = t + strlen(t);
    while (e > t && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
    return t;
}

static void append(char *dst, size_t cap, const char *v) {
    size_t n = strlen(dst);
    snprintf(dst + n, cap - n, "%s%s", n ? "," : "", v);
}

// wg-quick's format. [Interface] PrivateKey, ListenPort, Address (comma lists, repeatable),
// Table (off = add no routes); AXIS's own Lanes, Workers, Duplicate (off = no small-packet
// copies). [Peer] PublicKey, PresharedKey, Endpoint (several = paths, D008), AllowedIPs,
// PersistentKeepalive. DNS, MTU, Pre/Post hooks belong to whoever brings the interface up.
static int load_conf(const char *path, conf *cf) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return -1; }
    struct stat st;
    if (!fstat(fileno(f), &st) && (st.st_mode & 077)) fprintf(stderr, "axis-tun: warning: %s is readable by others and holds a private key\n", path);
    char line[1024];
    int sec = 0, ln = 0;
    peer_cfg *p = NULL;
    memset(cf, 0, sizeof *cf);
    cf->dup = 1, cf->workers = -1;
    while (fgets(line, sizeof line, f)) {
        ln++;
        if (strchr(line, '#')) *strchr(line, '#') = 0;
        char *t = trim(line), *eq, *k, *v, *sv;
        if (!*t) continue;
        if (!strcasecmp(t, "[Interface]")) { sec = 1; continue; }
        if (!strcasecmp(t, "[Peer]")) { if (cf->npeers == 16) goto bad; p = &cf->peer[cf->npeers++], sec = 2; continue; }
        if (!sec || !(eq = strchr(t, '='))) goto bad;
        *eq = 0, k = trim(t), v = trim(eq + 1);
        if (sec == 1 && !strcasecmp(k, "PrivateKey")) { if (parse_key(v, cf->priv)) goto bad; cf->has_priv = 1; }
        else if (sec == 1 && !strcasecmp(k, "ListenPort")) cf->port = atoi(v);
        else if (sec == 1 && !strcasecmp(k, "Address"))
            for (char *a = strtok_r(v, ", ", &sv); a; a = strtok_r(NULL, ", ", &sv)) { if (cf->naddr < 8) snprintf(cf->addr[cf->naddr++], 64, "%s", a); }
        else if (sec == 1 && !strcasecmp(k, "Table")) cf->table_off = !strcasecmp(v, "off");
        else if (sec == 1 && !strcasecmp(k, "Lanes")) cf->lanes = atoi(v);
        else if (sec == 1 && !strcasecmp(k, "Workers")) cf->workers = atoi(v);
        else if (sec == 1 && !strcasecmp(k, "Duplicate")) cf->dup = strcasecmp(v, "off") != 0;
        else if (sec == 1 && !strcasecmp(k, "DataPath")) cf->kernel = !strcasecmp(v, "kernel");
        else if (sec == 1 && (!strcasecmp(k, "DNS") || !strcasecmp(k, "MTU") || !strncasecmp(k, "Pre", 3) || !strncasecmp(k, "Post", 4) || !strcasecmp(k, "SaveConfig")))
            fprintf(stderr, "axis-tun: %s:%d: %s is left to whoever brings the interface up\n", path, ln, k);
        else if (sec == 2 && !strcasecmp(k, "PublicKey")) { if (parse_key(v, p->pub)) goto bad; }
        else if (sec == 2 && !strcasecmp(k, "PresharedKey")) { if (parse_key(v, p->psk)) goto bad; p->has_psk = 1; }
        else if (sec == 2 && !strcasecmp(k, "Endpoint")) append(p->eps, sizeof p->eps, v);
        else if (sec == 2 && !strcasecmp(k, "AllowedIPs")) append(p->aips, sizeof p->aips, v);
        else if (sec == 2 && !strcasecmp(k, "PersistentKeepalive")) p->keepalive = strcasecmp(v, "off") ? atoi(v) : 0;
        else goto bad;
    }
    fclose(f);
    if (cf->has_priv && cf->npeers) return 0;
    fprintf(stderr, "%s: needs [Interface] PrivateKey and at least one [Peer]\n", path);
    return -1;
bad:
    fprintf(stderr, "%s:%d: cannot parse\n", path, ln);
    fclose(f);
    return -1;
}

static void fmt_ep(const struct sockaddr_in6 *sa, char *o, size_t n) { // IPv4 as a.b.c.d:port, IPv6 as [x]:port
    char a[INET6_ADDRSTRLEN];
    if (IN6_IS_ADDR_V4MAPPED(&sa->sin6_addr)) inet_ntop(AF_INET, (const uint8_t *)&sa->sin6_addr + 12, a, sizeof a), snprintf(o, n, "%s:%d", a, ntohs(sa->sin6_port));
    else inet_ntop(AF_INET6, &sa->sin6_addr, a, sizeof a), snprintf(o, n, "[%s]:%d", a, ntohs(sa->sin6_port));
}

// WireGuard's UAPI "get" (wireguard.com/xplatform), read-only: the same keys without the
// private key, protocol_version=2, and the paths (D008) as path_endpoint / _state / _rtt_usec
static void uapi_get(tun_ctx *c, FILE *o) {
    static const char *st[] = {"none", "new", "up", "down"};
    char ep[96], tmp[512], *sv;
    fprintf(o, "listen_port=%d\n", c->port);
    pthread_mutex_lock(&c->smu);
    for (int i = 0; i < c->npeers; i++) {
        axis_dpeer *p = &c->dev.peers[i];
        uint64_t hs = p->cur ? p->cur->born_ns : 0; // CLOCK_REALTIME, as now_ns()
        fprintf(o, "public_key=");
        for (int k = 0; k < 32; k++) fprintf(o, "%02x", p->hs.pub[k]);
        fprintf(o, "\nprotocol_version=%d\n", AXIS_PROTOCOL_VERSION);
        if (p->have_ep) fmt_ep((const void *)p->ep.b, ep, sizeof ep), fprintf(o, "endpoint=%s\n", ep);
        fprintf(o, "last_handshake_time_sec=%llu\nlast_handshake_time_nsec=%llu\ntx_bytes=%llu\nrx_bytes=%llu\npersistent_keepalive_interval=%llu\n",
                (unsigned long long)(hs / 1000000000ULL), (unsigned long long)(hs % 1000000000ULL), (unsigned long long)c->ptx[i],
                (unsigned long long)c->prx[i], (unsigned long long)(p->keepalive_ns / 1000000000ULL));
        snprintf(tmp, sizeof tmp, "%s", c->aips[i] ? c->aips[i] : "");
        for (char *a = strtok_r(tmp, ", ", &sv); a; a = strtok_r(NULL, ", ", &sv)) fprintf(o, "allowed_ip=%s\n", a);
        for (int k = 0; k < AXIS_PATHS; k++) {
            axis_path *q = &p->path[k];
            if (!q->state) continue;
            fmt_ep((const void *)q->ep.b, ep, sizeof ep);
            fprintf(o, "path_endpoint=%s\npath_state=%s\npath_rtt_usec=%llu\n", ep, st[q->state], (unsigned long long)(q->srtt_ns / 1000));
        }
    }
    pthread_mutex_unlock(&c->smu);
}

static void uapi_path(const char *ifn, struct sockaddr_un *a) {
    memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    snprintf(a->sun_path, sizeof a->sun_path, UAPI_DIR "/%s.sock", ifn);
}

// as wireguard-go: the socket is created with umask 077 (root only); a stale one is replaced,
// a live one means the interface is already served
static int uapi_open(const char *ifn) {
    struct sockaddr_un a;
    uapi_path(ifn, &a);
    mkdir(UAPI_DIR, 0755);
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s >= 0 && !connect(s, (struct sockaddr *)&a, sizeof a)) { fprintf(stderr, "axis-tun: %s in use\n", a.sun_path); close(s); return -1; }
    if (s >= 0) close(s);
    unlink(a.sun_path);
    s = socket(AF_UNIX, SOCK_STREAM, 0);
    mode_t old = umask(077);
    int bad = s < 0 || bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4);
    umask(old);
    if (bad) { perror(a.sun_path); if (s >= 0) close(s); return -1; }
    return s;
}

static void *uapi_serve(void *arg) {
    tun_ctx *c = ((void **)arg)[0];
    int ls = (int)(intptr_t)((void **)arg)[1];
    pipe_setname("uapi");
    while (!g_stop) {
        if (!wait_in(ls, 500)) continue;
        int fd = accept(ls, NULL, NULL), fd2 = fd >= 0 ? dup(fd) : -1;
        FILE *in = fd >= 0 ? fdopen(fd, "r") : NULL, *out = fd2 >= 0 ? fdopen(fd2, "w") : NULL;
        char op[16];
        while (in && out && fgets(op, sizeof op, in)) {
            int get = !strcmp(op, "get=1\n") && fgetc(in) == '\n';
            if (get) uapi_get(c, out);
            fprintf(out, "errno=%d\n\n", get ? 0 : !strcmp(op, "set=1\n") ? EOPNOTSUPP : EINVAL); // no runtime changes yet
            fflush(out);
            if (!get) break;
        }
        if (in) fclose(in); else if (fd >= 0) close(fd);
        if (out) fclose(out); else if (fd2 >= 0) close(fd2);
    }
    return NULL;
}

static void bytes(uint64_t b, char *o, size_t n) {
    const char *u[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double v = (double)b;
    int i = 0;
    while (v >= 1024 && i < 4) v /= 1024, i++;
    snprintf(o, n, i ? "%.2f %s" : "%.0f %s", v, u[i]);
}

// like `wg show IFACE`: one UAPI get, printed for people
static int show(const char *ifn) {
    struct sockaddr_un a;
    uapi_path(ifn, &a);
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof a) || write(s, "get=1\n\n", 7) != 7) { perror(a.sun_path); return 1; }
    FILE *in = fdopen(s, "r");
    char l[256], b[32];
    uint64_t now = (uint64_t)time(NULL), tx = 0;
    printf("interface: %s\n", ifn);
    while (fgets(l, sizeof l, in)) {
        l[strcspn(l, "\n")] = 0;
        char *v = strchr(l, '=');
        if (!v) break;
        *v++ = 0;
        if (!strcmp(l, "errno")) return atoi(v) != 0;
        if (!strcmp(l, "listen_port")) printf("  listening port: %s\n", v);
        else if (!strcmp(l, "public_key")) printf("\npeer: %s\n", v);
        else if (!strcmp(l, "endpoint")) printf("  endpoint: %s\n", v);
        else if (!strcmp(l, "allowed_ip")) printf("  allowed ip: %s\n", v);
        else if (!strcmp(l, "last_handshake_time_sec") && strcmp(v, "0")) printf("  latest handshake: %llu seconds ago\n", (unsigned long long)(now - strtoull(v, NULL, 10)));
        else if (!strcmp(l, "tx_bytes")) tx = strtoull(v, NULL, 10);
        else if (!strcmp(l, "rx_bytes")) { bytes(strtoull(v, NULL, 10), b, sizeof b); printf("  transfer: %s received, ", b); bytes(tx, b, sizeof b); printf("%s sent\n", b); }
        else if (!strcmp(l, "persistent_keepalive_interval") && strcmp(v, "0")) printf("  persistent keepalive: every %s seconds\n", v);
        else if (!strcmp(l, "path_endpoint")) printf("  path: %s", v);
        else if (!strcmp(l, "path_state")) printf(" %s", v);
        else if (!strcmp(l, "path_rtt_usec")) atof(v) > 0 ? printf(", rtt %.2f ms\n", atof(v) / 1000) : printf("\n");
    }
    return 1;
}

static void send_out(void *ctx, const axis_out *o) {
    tun_ctx *c = ctx;
    if (!o->len) return;
    if (sendto(c->us, o->msg, o->len, 0, (const struct sockaddr *)o->to.b, o->to.len) < 0) ADD(c->tx_drop, 1);
    if (o->len == AXIS_HS1_LEN) ADD(c->hs_sent, 1);
    if (o->len == AXIS_RESET_LEN) ADD(c->resets, 1);
}

// inner destination -> peer index by longest prefix (-1: no route)
static int route(tun_ctx *c, const uint8_t *ip, uint32_t len) {
    axis_dpeer *p = axis_aip_lookup(&c->aip, ip, len, 0);
    return p ? (int)(p - c->dev.peers) : -1;
}

// cryptokey routing on receive: every opened non-empty packet must come from an inner source
// the authenticating peer owns
static void source_check(tun_ctx *c, axis_dpeer *p, axis_buf *b, uint8_t *st, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (st[i] == AXIS_OK && b[i].len && !axis_is_frame(b[i].data + AXIS_HDR_LEN, b[i].len) &&
            axis_aip_lookup(&c->aip, b[i].data + AXIS_HDR_LEN, b[i].len, 1) != p)
            st[i] = ST_SPOOF, ADD(c->rx_spoof, 1);
}

// keypair (holding a reference) and paths for sending to peer i; may start a handshake
static axis_keypair *peer_tx(tun_ctx *c, int i, run_t *u) {
    axis_out o;
    axis_endpoint pri, sec;
    pthread_mutex_lock(&c->smu);
    axis_dpeer *p = &c->dev.peers[i];
    axis_keypair *kp = axis_device_tx(&c->dev, p, now_ns(), &o);
    int have = axis_device_paths(&c->dev, p, c->dup, &pri, &sec);
    pthread_mutex_unlock(&c->smu);
    if (have) memcpy(&u->to, pri.b, sizeof u->to);
    if ((u->has_dup = have == 2)) memcpy(&u->dup, sec.b, sizeof u->dup);
    send_out(c, &o);
    if (kp && !have) axis_keypair_put(kp), kp = NULL;
    return kp;
}

// "under load": handshake messages arrive faster than half of what this core can answer
// (measured at start), or forced with -L
static int under_load(tun_ctx *c, uint64_t now) {
    if (now - c->load_t0 >= 1000000000ULL) c->load_t0 = now, c->load_n = 0;
    return c->force_load || ++c->load_n > c->load_limit;
}

// handshake messages per second this core can answer: time the responder's two steps
static uint64_t handshake_capacity(void) {
    axis_identity a, b;
    axis_peer pa, pb;
    axis_biscuits bis = {0};
    uint8_t m1[AXIS_HS1_LEN], m2[AXIS_HS2_LEN], m3[AXIS_HS3_LEN];
    axis_session_keys k;
    if (axis_identity_generate(&a) || axis_identity_generate(&b)) die("randomness");
    axis_peer_init(&pa, &a, b.pub, NULL), axis_peer_init(&pb, &b, a.pub, NULL);
    axis_biscuits_rotate(&bis, 1);
    uint64_t best = UINT64_MAX;
    for (int i = 0; i < 5; i++) {
        axis_hs3 h;
        axis_hs1_create(&pa, (uint32_t)i + 1, m1);
        uint64_t t0 = pipe_ns();
        axis_hs2_create(&b, &bis, 7, m1, sizeof m1, m2);
        uint64_t t1 = pipe_ns();
        axis_hs2_consume(&a, &pa, m2, sizeof m2, m3, &k);
        uint64_t t2 = pipe_ns();
        if (!axis_hs3_open(&b, &bis, m3, sizeof m3, &h)) axis_hs3_finish(&b, &pb, &h, &k);
        uint64_t t = (t1 - t0) + (pipe_ns() - t2);
        if (t < best) best = t;
    }
    axis_wipe(&a, sizeof a), axis_wipe(&b, sizeof b), axis_wipe(&k, sizeof k), axis_wipe(&bis, sizeof bis);
    axis_peer_wipe(&pa), axis_peer_wipe(&pb);
    return 2 * 1000000000ULL / (best ? best : 1); // two messages (hello, conf) per handshake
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
    send_out(c, &o);
}

static int resolve(const char *hostport, struct sockaddr_in6 *out);

// A name's address can change (dynamic DNS). While an initiation has gone unanswered for 15 s,
// look the name up again, at most every 30 s. Blocking is acceptable: no key, no traffic.
static void reresolve(tun_ctx *c, uint64_t now) {
    for (int i = 0; i < c->npeers; i++) {
        axis_dpeer *p = &c->dev.peers[i];
        if (!c->host[i] || !p->attempt_start_ns || now - p->attempt_start_ns < 15000000000ULL ||
            now - c->resolved_ns[i] < 30000000000ULL)
            continue;
        c->resolved_ns[i] = now;
        struct sockaddr_in6 sa;
        if (resolve(c->host[i], &sa)) continue;
        axis_endpoint e;
        ep_of(&e, &sa);
        pthread_mutex_lock(&c->smu);
        if (!p->have_ep || p->ep.len != e.len || memcmp(p->ep.b, e.b, e.len)) {
            p->ep = e, p->have_ep = 1;
            fprintf(stderr, "axis-tun: peer %d: %s re-resolved\n", i, c->host[i]);
        }
        pthread_mutex_unlock(&c->smu);
    }
}

static void ticks(tun_ctx *c) { // 10 Hz: rotation, erasure, retries, keepalives, path probes (D008)
    uint64_t now = now_ns();
    if (now - c->last_tick < 100000000ULL) return;
    c->last_tick = now;
    pthread_mutex_lock(&c->smu);
    axis_device_tick(&c->dev, now, send_out, c);
    for (int i = 0; i < c->npeers; i++) {
        axis_dpeer *p = &c->dev.peers[i];
        if (p->switches == c->switches[i]) continue;
        c->switches[i] = p->switches;
        char a[INET6_ADDRSTRLEN] = "?";
        const struct sockaddr_in6 *sa = (const void *)p->ep.b;
        inet_ntop(AF_INET6, &sa->sin6_addr, a, sizeof a);
        fprintf(stderr, "axis-tun: peer %d: path to %s port %d down, traffic moved (%llu switches)\n", i, a, ntohs(sa->sin6_port),
                (unsigned long long)p->switches);
    }
    pthread_mutex_unlock(&c->smu);
    reresolve(c, now);
}

// ---------------------------------------------------------------------------------------
// the data path (shared): sources, ordered rings, the adaptive crypto pool (D007)
// ---------------------------------------------------------------------------------------
static ppool g_pool;
static pload g_load;
typedef struct { pring r; pjob *slot[RJ]; } src_ring;
static src_ring g_txr[MAXL], g_rxr[MAXL];

// per-thread AEAD copies (a context is not shareable); keyed by keypair and its index, so a
// recycled slot misses and is copied afresh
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

// TUN queue for an inner packet: a symmetric flow hash, so both directions of a flow use the
// same queue; the kernel steers a flow's outgoing packets to the queue its incoming packets
// were written on, which pins every inner flow to one lane on both ends (no reordering)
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

static void tx_process(pjob *h) {
    txjob *j = (txjob *)h;
    size_t n = 0;
    for (size_t k = 0; k < j->nruns; k++) {
        run_t *u = &j->run[k];
        n += u->n = axis_seal_batch_on(u->kp, aead_for(0, u->kp), (unsigned)j->lane, j->bufs + u->off, u->n);
    }
    PROF_LAP(PS_SEAL, n);
}

static void tx_deliver(pjob *h) {
    txjob *j = (txjob *)h;
    tun_ctx *c = j->c;
    for (size_t k = 0; k < j->nruns; k++) {
        run_t *u = &j->run[k];
        uint64_t by = 0;
        for (size_t i = 0; i < u->n; i++) by += j->bufs[u->off + i].len;
        udp_send(c, j, c->ss[j->lane], &u->to, j->bufs + u->off, u->n);
        ADD(c->ptx[u->dp - c->dev.peers], by);
        if (u->has_dup) { // small packets once more on a second live path; the receiver's replay window drops the later copy
            axis_buf small[TXSEGS];
            size_t k = 0;
            for (size_t i = 0; i < u->n; i++)
                if (j->bufs[u->off + i].len <= DUP_MAX) small[k++] = j->bufs[u->off + i];
            if (k) udp_send(c, j, c->ss[j->lane], &u->dup, small, k), ADD(c->tx_dup, k);
        }
        axis_keypair_put(u->kp);
        ADD(c->tx_pk, u->n), ADD(c->tx_by, by);
    }
    PROF_LAP(PS_SEND, 0);
    atomic_store_explicit(&h->state, PJ_FREE, memory_order_release);
}

static void *tx_source(void *arg) {
    tun_ctx *c = ((void **)arg)[0];
    int l = (int)(intptr_t)((void **)arg)[1], sat = 0;
    char nm[16];
    snprintf(nm, sizeof nm, "tx%d", l);
    pipe_setname(nm);
    pring *r = &g_txr[l].r;
    PROF_START();
    while (!g_stop) {
        int ready = wait_in(c->tfq[l], 500);
        PROF_LAP(PS_WAIT, 0);
        if (!ready) { pload_mark(&g_load, &sat, 0); continue; }
        txjob *j = (txjob *)pring_acquire(r);
        int drained;
        size_t n = tun_read(c, l, j, &drained), bytes = 0, m = 0;
        if (n) PROF_BATCH();
        PROF_LAP(PS_TUNRD, n);
        for (size_t i = 0; i < n; i++) {
            bytes += j->lens[i];
            j->peer[i] = (int16_t)route(c, j->mem[i] + AXIS_HDR_LEN, j->lens[i]);
            if (j->peer[i] < 0) ADD(c->tx_noroute, 1);
        }
        pload_mark(&g_load, &sat, !drained && bytes >= BURST); // saturated: bulk data, not a trickle of ACKs
        PROF_LAP(PS_ROUTE, n);
        j->nruns = 0;
        for (int pi = 0; pi < c->npeers && n; pi++) { // one run per peer, each with its keypair
            size_t off = m;
            for (size_t i = 0; i < n; i++)
                if (j->peer[i] == pi) j->bufs[m++] = (axis_buf){j->mem[i], j->lens[i], BUFSZ};
            if (m == off) continue;
            run_t *u = &j->run[j->nruns];
            u->kp = peer_tx(c, pi, u);
            u->dp = &c->dev.peers[pi];
            if (!u->kp) { ADD(c->tx_nokey, m - off); m = off; continue; }
            u->off = off, u->n = m - off;
            j->nruns++;
        }
        PROF_LAP(PS_KEY, n);
        if (j->nruns) pring_submit_auto(r, &j->h, &g_pool, &g_load); // else the job stays free
    }
    PROF_DUMP(nm, PS_SEAL);
    return NULL;
}

static void rx_process(pjob *h) {
    rxjob *j = (rxjob *)h;
    size_t n = 0;
    for (size_t k = 0; k < j->nruns; k++) {
        run_t *u = &j->run[k];
        axis_open_batch_on(u->kp, aead_for(1, u->kp), j->bufs + u->off, u->n, j->st + u->off);
        n += u->n;
    }
    PROF_LAP(PS_OPEN, n);
}

static void rx_deliver(pjob *h) {
    rxjob *j = (rxjob *)h;
    tun_ctx *c = j->c;
    for (size_t k = 0; k < j->nruns; k++) { // allowed IPs, key confirmation, roaming, liveness
        run_t *u = &j->run[k];
        source_check(c, u->dp, j->bufs + u->off, j->st + u->off, u->n);
        size_t last = SIZE_MAX, any = 0;
        int data = 0;
        axis_out fo[8];
        size_t nf = 0;
        uint64_t now = now_ns();
        for (size_t i = u->off; i < u->off + u->n; i++) {
            if (j->st[i] == AXIS_EREPLAY) j->st[i] = ST_CONTROL, ADD(c->rx_dup, 1); // the later copy of a duplicate (or a replay)
            if (j->st[i] != AXIS_OK) continue;
            any = 1;
            if (axis_is_frame(j->bufs[i].data + AXIS_HDR_LEN, j->bufs[i].len)) { // tokens, probes (D008)
                axis_endpoint f;
                ep_of(&f, &j->from[j->src[i]]);
                pthread_mutex_lock(&c->smu);
                axis_device_frame(&c->dev, u->dp, u->kp, j->bufs[i].data + AXIS_HDR_LEN, j->bufs[i].len, &f, now, &fo[nf]);
                pthread_mutex_unlock(&c->smu);
                if (fo[nf].len && nf < 7) nf++;
                j->st[i] = ST_CONTROL;
                continue;
            }
            last = i, data |= j->bufs[i].len > 0;
            ADD(c->prx[u->dp - c->dev.peers], j->bufs[i].len + AXIS_OVERHEAD);
        }
        if (any) {
            axis_endpoint e;
            int lane0 = last != SIZE_MAX && j->bufs[last].data[15] == 0; // lanes >= 1 come from ephemeral ports (spec 8.5)
            if (lane0) ep_of(&e, &j->from[j->src[last]]);
            pthread_mutex_lock(&c->smu);
            axis_device_rx_ok(&c->dev, u->dp, u->kp, lane0 ? &e : NULL, now, data);
            pthread_mutex_unlock(&c->smu);
        }
        for (size_t f = 0; f < nf; f++) send_out(c, &fo[f]);
        axis_keypair_put(u->kp);
    }
    PROF_LAP(PS_CHECK, 0);
    size_t bad = 0, total = 0;
    for (size_t i = 0; i < j->n; i++) {
        if (j->st[i] != AXIS_OK) bad += j->st[i] != ST_CONTROL && j->st[i] != ST_SPOOF;
        else if (j->bufs[i].len) j->q[i] = (uint8_t)(c->L > 1 ? inner_q(j->bufs[i].data + AXIS_HDR_LEN, j->bufs[i].len, c->L) : 0), total++;
    }
    ADD(c->rx_pk, total), ADD(c->rx_bad, bad);
    for (int q = 0; q < c->L && total; q++) { // one ordered write batch per TUN queue
        size_t m = 0;
        for (size_t i = 0; i < j->n; i++)
            if (j->st[i] == AXIS_OK && j->bufs[i].len && j->q[i] == q) j->pk[m] = j->bufs[i].data + AXIS_HDR_LEN, j->pl[m++] = j->bufs[i].len;
        if (m) tun_write(c, c->tfq[q], j, m);
    }
    PROF_LAP(PS_WRITE, 0);
    atomic_store_explicit(&h->state, PJ_FREE, memory_order_release);
}

static void *rx_source(void *arg) {
    tun_ctx *c = ((void **)arg)[0];
    int r = (int)(intptr_t)((void **)arg)[1], sat = 0, coalescing = c->gro;
    char nm[16];
    snprintf(nm, sizeof nm, "rx%d", r);
    pipe_setname(nm);
    pring *ring = &g_rxr[r].r;
    PROF_START();
    while (!g_stop) {
        if (r == 0) ticks(c);
        int ready = wait_in(c->rs[r], r ? 500 : 100); // source 0 also runs the device ticks
        PROF_LAP(PS_WAIT, 0);
        if (!ready) { pload_mark(&g_load, &sat, 0); continue; }
        rxjob *j = (rxjob *)pring_acquire(ring);
        int want = coalescing ? RXJGRO : RXJMSG, got = udp_recv(c, c->rs[r], j, &coalescing);
        PROF_LAP(PS_RECV, 0);
        size_t bytes = 0, n = 0;
        for (int i = 0; i < got; i++) bytes += j->mlen[i];
        pload_mark(&g_load, &sat, got == want && bytes >= BURST);
        if (got <= 0) continue;
        PROF_BATCH();
        ADD(c->rx_msg, (uint64_t)got), ADD(c->rx_by, bytes);
        for (int i = 0; i < got; i++) // datagrams -> packets (a GRO burst holds several)
            for (uint32_t off = 0; off < j->mlen[i] && n < RXJPKT; off += j->mseg[i]) {
                uint32_t l = j->mlen[i] - off < j->mseg[i] ? j->mlen[i] - off : j->mseg[i];
                j->bufs[n] = (axis_buf){j->mbase[i] + off, l, l};
                j->src[n++] = (uint8_t)i;
            }
        // control messages now; data in runs of one receiver index, each with its keypair
        uint64_t now = now_ns();
        j->n = n, j->nruns = 0;
        for (size_t i = 0; i < n;) {
            int t = axis_msg_type(j->bufs[i].data, j->bufs[i].len);
            uint32_t idx, x;
            if (t != AXIS_MSG_DATA || axis_peek_index(j->bufs[i].data, j->bufs[i].len, &idx)) {
                j->st[i] = AXIS_EFORMAT;
                if (t == AXIS_MSG_HELLO || t == AXIS_MSG_RESP || t == AXIS_MSG_CONF || t == AXIS_MSG_COOKIE || t == AXIS_MSG_RESET)
                    control_in(c, j->bufs[i].data, j->bufs[i].len, &j->from[j->src[i]], now), j->st[i] = ST_CONTROL;
                i++;
                continue;
            }
            size_t e = i + 1;
            while (e < n && axis_msg_type(j->bufs[e].data, j->bufs[e].len) == AXIS_MSG_DATA && !axis_peek_index(j->bufs[e].data, j->bufs[e].len, &x) && x == idx) e++;
            axis_dpeer *dp = NULL;
            pthread_mutex_lock(&c->smu);
            axis_keypair *kp = axis_device_rx(&c->dev, idx, now, &dp);
            pthread_mutex_unlock(&c->smu);
            if (kp && j->nruns < sizeof j->run / sizeof j->run[0]) {
                j->run[j->nruns++] = (run_t){.kp = kp, .dp = dp, .off = i, .n = e - i};
            } else {
                if (kp) axis_keypair_put(kp);
                else { // a session we do not know: maybe ours before a restart (D008)
                    axis_endpoint f;
                    axis_out o;
                    ep_of(&f, &j->from[j->src[i]]);
                    pthread_mutex_lock(&c->smu);
                    axis_device_unknown(&c->dev, idx, &f, now, &o);
                    pthread_mutex_unlock(&c->smu);
                    send_out(c, &o);
                }
                for (size_t k = i; k < e; k++) j->st[k] = AXIS_EINDEX;
            }
            i = e;
        }
        PROF_LAP(PS_DEMUX, n);
        pring_submit_auto(ring, &j->h, &g_pool, &g_load);
    }
    PROF_DUMP(nm, PS_OPEN);
    return NULL;
}

// ---------------------------------------------------------------------------------------
// setup
// ---------------------------------------------------------------------------------------
// HOST:PORT or [V6]:PORT -> sockaddr_in6 (IPv4 as a mapped address)
static int resolve(const char *hostport, struct sockaddr_in6 *out) {
    char host[128];
    snprintf(host, sizeof host, "%s", hostport);
    char *colon = strrchr(host, ':'), *h = host;
    if (!colon) return -1;
    *colon = 0;
    if (*h == '[') {
        char *e = strchr(++h, ']');
        if (!e) return -1;
        *e = 0;
    }
    struct addrinfo hints = {.ai_family = AF_INET6, .ai_socktype = SOCK_DGRAM, .ai_flags = AI_V4MAPPED | AI_ALL}, *res;
    if (getaddrinfo(h, colon + 1, &hints, &res)) return -1;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

#if defined(__linux__)
#include "kmode.h" // kernel data path (D011)
#endif

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "genkey")) return genkey(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "pubkey")) return pubkey(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "show")) return show(argv[2]);
    static tun_ctx c;
    static conf cf;
    const char *keyf = NULL, *addr = NULL, *paddr = NULL, *pskf = NULL, *conff = NULL, *peers[16];
    char *routes[64];
    int nr = 0, opt, np = 0, keepalive = 0, dup = 1;
    int kernel_mode = 0;
    while ((opt = getopt(argc, argv, "f:k:K:s:l:a:P:Ldj:c:A:M:")) != -1) {
        if (opt == 'M') { kernel_mode = !strcmp(optarg, "kernel"); continue; }
        if (opt == 'f') conff = optarg;
        else if (opt == 'k') keyf = optarg;
        else if (opt == 'K' && np < 16) peers[np++] = optarg;
        else if (opt == 's') pskf = optarg;
        else if (opt == 'l') cf.port = atoi(optarg);
        else if (opt == 'a') addr = optarg;
        else if (opt == 'P') paddr = optarg;
        else if (opt == 'L') c.force_load = 1;
        else if (opt == 'd') dup = 0;
        else if (opt == 'j') cf.lanes = atoi(optarg);
        else if (opt == 'c') cf.workers = atoi(optarg) + 1; // + 1: 0 means "not given" until below
        else if (opt == 'A') keepalive = atoi(optarg);
    }
    if (conff) {
        if (load_conf(conff, &cf)) return 2;
    } else if (keyf && np && addr && paddr) { // the flags, turned into the same configuration
        cf.workers--, cf.dup = dup, cf.npeers = np;
        load_hex(keyf, cf.priv, 32);
        uint8_t psk[32];
        if (pskf) load_hex(pskf, psk, 32);
        for (int i = 0; i < np; i++) { // PUB[@HOST:PORT[,HOST:PORT...]][=PREFIX,...]
            peer_cfg *pc = &cf.peer[i];
            char spec[256];
            snprintf(spec, sizeof spec, "%s", peers[i]);
            char *eq = strchr(spec, '='), *at = strchr(spec, '@');
            if (eq) *eq++ = 0;
            if (at) *at++ = 0;
            if (strlen(spec) != 64 || parse_hex(spec, pc->pub, 32)) { fprintf(stderr, "peer %d: public key must be 64 hex chars\n", i); return 2; }
            if (pskf) memcpy(pc->psk, psk, 32), pc->has_psk = 1;
            snprintf(pc->eps, sizeof pc->eps, "%s", at ? at : "");
            snprintf(pc->aips, sizeof pc->aips, "%s", eq ? eq : np == 1 ? "0.0.0.0/0,::/0" : ""); // the only peer: everything
            pc->keepalive = keepalive;
        }
        axis_wipe(psk, 32);
    } else {
        fprintf(stderr, "usage: axis-tun genkey FILE | pubkey FILE | show IFACE | -f CONF |\n"
                        "       -k KEYFILE -K PUB[@HOST:PORT[,HOST:PORT...]][=PREFIX[,PREFIX...]] [-K ...] [-s PSKFILE] [-l PORT]\n"
                        "       [-L] [-d] [-j LANES] [-c WORKERS] [-A SECONDS] -a LOCAL_IP -P PEER_IP\n");
        return 2;
    }
    pthread_mutex_init(&c.smu, NULL);
    np = cf.npeers, c.dup = cf.dup;
    cf.kernel |= kernel_mode;
    if (axis_device_init(&c.dev, cf.priv, (size_t)np)) { fprintf(stderr, "bad private key\n"); return 1; }
    c.dev.export_keys = cf.kernel; // the kernel data path gets the session keys (D011)
    axis_wipe(cf.priv, 32);
    for (int i = 0; i < np; i++) {
        peer_cfg *pc = &cf.peer[i];
        char eps[256], aips[512], *sv;
        snprintf(eps, sizeof eps, "%s", pc->eps), snprintf(aips, sizeof aips, "%s", pc->aips);
        axis_dpeer *dp = axis_device_add_peer(&c.dev, pc->pub, pc->has_psk ? pc->psk : NULL, NULL);
        axis_wipe(pc->psk, 32);
        if (!dp) { fprintf(stderr, "peer %d: rejected (bad or duplicate key)\n", i); return 1; }
        int first = 1;
        for (char *h = strtok_r(eps, ", ", &sv); h; h = strtok_r(NULL, ", ", &sv), first = 0) { // every endpoint is a path (D008)
            struct sockaddr_in6 sa;
            axis_endpoint e;
            if (resolve(h, &sa)) { fprintf(stderr, "peer %d: cannot resolve %s\n", i, h); return 2; }
            ep_of(&e, &sa);
            if (first) dp->ep = e, dp->have_ep = 1, c.host[i] = strdup(h), c.resolved_ns[i] = now_ns();
            if (strchr(pc->eps, ',') && axis_device_add_path(&c.dev, dp, &e)) { fprintf(stderr, "peer %d: too many paths\n", i); return 2; }
        }
        dp->keepalive_ns = (uint64_t)pc->keepalive * 1000000000ULL;
        c.aips[i] = strdup(pc->aips);
        for (char *tok = strtok_r(aips, ", ", &sv); tok; tok = strtok_r(NULL, ", ", &sv)) {
            if (axis_aip_add(&c.aip, tok, dp)) { fprintf(stderr, "peer %d: bad allowed prefix %s\n", i, tok); return 2; }
            if (!cf.table_off && nr < 64 && strcmp(tok, "0.0.0.0/0") && strcmp(tok, "::/0")) routes[nr++] = strdup(tok); // never take the default route
        }
        if (!*pc->aips) fprintf(stderr, "axis-tun: peer %d has no allowed IPs (nothing routed to or accepted from it)\n", i);
    }
    c.npeers = np;
#if defined(__linux__)
    if (cf.kernel) { // D011; the interface is named after the configuration file, as wg-quick
        char name[16] = "";
        if (conff) {
            const char *b = strrchr(conff, '/');
            snprintf(name, sizeof name, "%s", b ? b + 1 : conff);
            char *dot = strrchr(name, '.');
            if (dot) *dot = 0;
        }
        return kmode_run(&c, name, cf.port, addr, paddr, cf.naddr, cf.addr, routes, nr);
    }
#else
    if (cf.kernel) { fprintf(stderr, "axis-tun: the kernel data path is Linux-only so far\n"); return 2; }
#endif

    // the one derived quantity: how many lanes this machine can drive at full rate
    long hw = sysconf(_SC_NPROCESSORS_ONLN), u = hw / THREADS_PER_LANE;
    c.L = cf.lanes > 0 ? cf.lanes : (int)u;
    c.L = c.L < 1 ? 1 : c.L > TUN_QUEUES ? TUN_QUEUES : c.L;
    c.C = cf.workers >= 0 ? cf.workers : u >= 2 ? (int)u : 0; // a hand-off needs >= 2 workers per saturated source (D007)
    if (c.C > 64) c.C = 64;
    c.load_limit = handshake_capacity() / 2;
    int port = c.port = udp_open(&c, cf.port);
    char *ifn = c.ifn;
    tun_open(&c, ifn, sizeof c.ifn);
    if (paddr) configure(ifn, addr, paddr); // the flags: a point-to-point address pair
    else {                                  // wg-quick: each Address on the interface, then up
        for (int i = 0; i < cf.naddr; i++) configure_addr(ifn, cf.addr[i]);
        link_up(ifn);
    }
    for (int i = 0; i < nr; i++) route_add(ifn, routes[i]); // a prefix that already has a route (say, the LAN we are on) keeps it
    int uapi = uapi_open(ifn);
    fprintf(stderr, "axis-tun: %s, %d peer(s), aead %s, udp :%d, %d lane(s), %d crypto worker(s), tun offload %s, udp gro %s, "
                    "under load above %llu handshake msgs/s%s\n",
            ifn, np, axis_aead_impl(), port, c.L, c.C, c.offload == 3 ? "tso+uso" : c.offload == 2 ? "tso" : "off", c.gro ? "on" : "off",
            (unsigned long long)c.load_limit, c.force_load ? " (forced)" : "");
    for (int i = 0; i < np; i++) { // handshake at start with every peer we can reach
        run_t u;
        axis_keypair *kp = peer_tx(&c, i, &u);
        if (kp) axis_keypair_put(kp);
    }
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, NULL), sigaction(SIGTERM, &sa, NULL);

#ifdef AXIS_PROF
    if (c.C) fprintf(stderr, "axis-tun: AXIS_PROF needs -c 0 (seal/open on pool workers are not timed)\n");
#endif
    ppool_start(&g_pool, c.C, &g_pool_stop);
    static void *args[2 * MAXL][2];
    pthread_t th[2 * MAXL + 1]; // + the UAPI server
    int nth = 0;
    for (int l = 0; l < c.L; l++) {
        for (int k = 0; k < RJ; k++) {
            txjob *t = calloc(1, sizeof *t);
            rxjob *x = calloc(1, sizeof *x);
            if (!t || !x) die("calloc");
            t->c = x->c = &c, t->lane = x->r = l;
            g_txr[l].slot[k] = &t->h, g_rxr[l].slot[k] = &x->h;
        }
        pring_init(&g_txr[l].r, RJ, g_txr[l].slot), g_txr[l].r.process = tx_process, g_txr[l].r.deliver = tx_deliver;
        pring_init(&g_rxr[l].r, RJ, g_rxr[l].slot), g_rxr[l].r.process = rx_process, g_rxr[l].r.deliver = rx_deliver;
        args[l][0] = args[MAXL + l][0] = &c;
        args[l][1] = args[MAXL + l][1] = (void *)(intptr_t)l;
        if (pthread_create(&th[nth++], NULL, tx_source, args[l]) || pthread_create(&th[nth++], NULL, rx_source, args[MAXL + l])) die("pthread_create");
    }
    static void *uargs[2];
    uargs[0] = &c, uargs[1] = (void *)(intptr_t)uapi;
    if (uapi >= 0 && pthread_create(&th[nth++], NULL, uapi_serve, uargs)) die("pthread_create");
    for (int i = 0; i < nth; i++) pthread_join(th[i], NULL);
    if (uapi >= 0) {
        struct sockaddr_un ua;
        uapi_path(ifn, &ua);
        unlink(ua.sun_path), close(uapi);
    }
    g_pool_stop = 1;
    for (int i = 0; i < g_pool.n; i++) pthread_join(g_pool.th[i], NULL);

    fprintf(stderr, "axis-tun: tx %llu pkts %llu B (dropped %llu, no key %llu, tun reads %llu), rx %llu pkts %llu B (rejected %llu, udp msgs %llu, tun writes %llu)\n",
            (unsigned long long)c.tx_pk, (unsigned long long)c.tx_by, (unsigned long long)c.tx_drop, (unsigned long long)c.tx_nokey,
            (unsigned long long)c.tx_rd, (unsigned long long)c.rx_pk, (unsigned long long)c.rx_by, (unsigned long long)c.rx_bad,
            (unsigned long long)c.rx_msg, (unsigned long long)c.rx_wr);
    uint64_t keys = 0;
    for (int i = 0; i < np; i++) keys += c.dev.peers[i].handshakes;
    fprintf(stderr, "axis-tun: handshake msgs ok %llu, rejected %llu, initiations sent %llu, keys installed %llu, cookies sent %llu / received %llu, no route %llu, spoofed source %llu\n",
            (unsigned long long)c.hs_ok, (unsigned long long)c.hs_bad, (unsigned long long)c.hs_sent, (unsigned long long)keys,
            (unsigned long long)c.ck_sent, (unsigned long long)c.ck_rx, (unsigned long long)c.tx_noroute, (unsigned long long)c.rx_spoof);
    fprintf(stderr, "axis-tun: paths: duplicates sent %llu, duplicates dropped %llu, resets sent %llu", (unsigned long long)c.tx_dup,
            (unsigned long long)c.rx_dup, (unsigned long long)c.resets);
    for (int i = 0; i < np; i++)
        for (int k = 0; k < AXIS_PATHS; k++) {
            axis_path *q = &c.dev.peers[i].path[k];
            char a[INET6_ADDRSTRLEN] = "?";
            if (!q->state) continue;
            inet_ntop(AF_INET6, &((const struct sockaddr_in6 *)(const void *)q->ep.b)->sin6_addr, a, sizeof a);
            fprintf(stderr, "; peer %d %s %s rtt %.2f ms", i, a, q->state == AXIS_PATH_UP ? "up" : q->state == AXIS_PATH_DOWN ? "down" : "new",
                    q->srtt_ns / 1e6);
        }
    fprintf(stderr, "\n");
    axis_aip_free(&c.aip);
    axis_device_free(&c.dev);
    return 0;
}
