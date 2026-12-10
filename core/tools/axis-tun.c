// axis-tun: minimal point-to-point tunnel over the AXIS data plane, STATIC KEYS (no handshake).
// Lab tool for D001: proves the data plane end to end and measures it. NOT for real use:
// no handshake, no forward secrecy, no rekey.
//
// Counter safety without a handshake: the first counter of each run is the wall clock in
// nanoseconds, so a restarted sender never reuses a (key, counter) pair as long as the
// clock does not go backwards. The handshake replaces this.
//
// I/O: one thread per direction. On Linux the TUN device runs with TSO/checksum offload
// (IFF_VNET_HDR): one read yields up to 64 KB that axis_gso_split cuts into wire packets,
// which leave in UDP GSO bursts (UDP_SEGMENT); the receive side takes UDP GRO bursts and
// writes coalesced TCP back with axis_gro (E011: per-packet syscalls were the bottleneck).
//
//   axis-tun genkey > tun.key                       # 64 random bytes, hex
//   axis-tun -k tun.key -r i -p HOST:PORT -a 10.79.0.1 -P 10.79.0.2 [-l PORT]
//   axis-tun -k tun.key -r r -l PORT      -a 10.79.0.2 -P 10.79.0.1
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

static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }
static void die(const char *m) { perror(m); exit(1); }

typedef struct {
    int tf, us;
    axis_keypair kp;
    pthread_mutex_t mu; // guards pa / have_peer (roaming)
    struct sockaddr_in pa;
    int have_peer;
    int offload;  // Linux: 1 = vnet header only, 2 = vnet header + TSO/csum offload
    int gso, gro; // Linux: UDP_SEGMENT / UDP_GRO usable
    uint64_t tx_pk, tx_by, tx_drop, tx_rd, rx_pk, rx_by, rx_bad, rx_msg, rx_wr;
} tun_ctx;

static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static void load_key(const char *path, uint8_t k[64]) {
    FILE *f = fopen(path, "r");
    if (!f) die(path);
    char s[256] = {0};
    if (!fgets(s, sizeof s, f)) die("read key");
    fclose(f);
    for (int i = 0; i < 64; i++) {
        int h = hexval(s[2 * i]), l = hexval(s[2 * i + 1]);
        if (h < 0 || l < 0) { fprintf(stderr, "key file must hold 128 hex chars\n"); exit(1); }
        k[i] = (uint8_t)(h << 4 | l);
    }
}

static int genkey(void) {
    uint8_t k[64];
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0 || read(fd, k, 64) != 64) die("urandom");
    close(fd);
    for (int i = 0; i < 64; i++) printf("%02x", k[i]);
    printf("\n");
    return 0;
}

static int tun_open(char *name, size_t nlen, int *offload) {
    *offload = 0;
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
    int fd = open("/dev/net/tun", O_RDWR);
    if (fd < 0) die("/dev/net/tun");
    struct ifreq ifr = {0};
    ifr.ifr_flags = IFF_TUN | IFF_NO_PI | IFF_VNET_HDR;
    strncpy(ifr.ifr_name, "axis%d", IFNAMSIZ - 1);
    if (ioctl(fd, TUNSETIFF, &ifr) < 0) die("TUNSETIFF");
    snprintf(name, nlen, "%s", ifr.ifr_name);
    // every read/write now carries a vnet header; the offload itself may still be refused
    *offload = ioctl(fd, TUNSETOFFLOAD, TUN_F_CSUM | TUN_F_TSO4 | TUN_F_TSO6) == 0 ? 2 : 1;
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
    snprintf(cmd, sizeof cmd, "ifconfig %s %s pointopoint %s mtu %d up", ifn, addr, peer, MTU);
#endif
    if (run(cmd)) exit(1);
}

static int wait_in(int fd) {
    struct pollfd p = {.fd = fd, .events = POLLIN};
    int r = poll(&p, 1, 500);
    if (r < 0 && errno != EINTR) die("poll");
    return r > 0;
}

static int peer_get(tun_ctx *c, struct sockaddr_in *pa) {
    pthread_mutex_lock(&c->mu);
    int h = c->have_peer;
    *pa = c->pa;
    pthread_mutex_unlock(&c->mu);
    return h;
}

static void peer_set(tun_ctx *c, const struct sockaddr_in *pa) {
    pthread_mutex_lock(&c->mu);
    c->pa = *pa;
    c->have_peer = 1;
    pthread_mutex_unlock(&c->mu);
}

// ---------------- send direction: TUN -> seal -> UDP ----------------

#if defined(__linux__)
// Sends sealed packets as UDP GSO bursts: a run of equal-size packets, optionally ended by
// one shorter packet, leaves in one message (the kernel walks the stack once per run).
static void udp_send(tun_ctx *c, const struct sockaddr_in *pa, axis_buf *b, size_t n) {
    static struct mmsghdr mh[SEGS];
    static struct iovec iv[SEGS];
    static union { char buf[CMSG_SPACE(sizeof(uint16_t))]; struct cmsghdr align; } cm[SEGS];
retry:;
    size_t m = 0;
    for (size_t i = 0; i < n;) {
        size_t j = i + 1, sz = b[i].len, tot = sz;
        if (c->gso) {
            while (j < n && j - i < 64 && b[j].len == sz && tot + sz <= 65000) tot += b[j++].len;
            if (j < n && j - i < 64 && b[j].len < sz && tot + b[j].len <= 65000) tot += b[j++].len;
        }
        for (size_t k = i; k < j; k++) iv[k] = (struct iovec){b[k].data, b[k].len};
        mh[m] = (struct mmsghdr){.msg_hdr = {.msg_name = (void *)pa, .msg_namelen = sizeof *pa, .msg_iov = &iv[i], .msg_iovlen = j - i}};
        if (j - i > 1) {
            struct msghdr *h = &mh[m].msg_hdr;
            h->msg_control = cm[m].buf;
            h->msg_controllen = sizeof cm[m].buf;
            struct cmsghdr *cmh = CMSG_FIRSTHDR(h);
            cmh->cmsg_level = SOL_UDP, cmh->cmsg_type = UDP_SEGMENT, cmh->cmsg_len = CMSG_LEN(sizeof(uint16_t));
            uint16_t s16 = (uint16_t)sz;
            memcpy(CMSG_DATA(cmh), &s16, sizeof s16);
        }
        m++;
        i = j;
    }
    for (size_t off = 0; off < m;) {
        int w = sendmmsg(c->us, mh + off, (unsigned)(m - off), 0);
        if (w < 0) {
            if (errno == EINTR) continue;
            if (c->gso && off == 0 && (errno == EIO || errno == EINVAL || errno == ENOPROTOOPT)) {
                c->gso = 0; // no UDP GSO on this path: one packet per message
                fprintf(stderr, "axis-tun: UDP GSO unavailable (%s), falling back\n", strerror(errno));
                goto retry;
            }
            c->tx_drop += m - off;
            break;
        }
        off += (size_t)w;
    }
}

static void *tx_loop(void *arg) {
    tun_ctx *c = arg;
    static uint8_t big[AXIS_VNET_HDR_LEN + 65536];
    static uint8_t mem[SEGS][BUFSZ];
    static uint8_t *outs[SEGS];
    static uint32_t lens[SEGS];
    static axis_buf bufs[SEGS];
    for (int i = 0; i < SEGS; i++) outs[i] = mem[i] + AXIS_HDR_LEN;
    while (!g_stop) {
        if (!wait_in(c->tf)) continue;
        size_t n = 0;
        while (SEGS - n >= 128) { // room for one 64 KB TSO packet at MSS >= 512
            ssize_t r = read(c->tf, big, sizeof big);
            if (r <= AXIS_VNET_HDR_LEN) break;
            c->tx_rd++;
            axis_vnet_hdr vh;
            memcpy(&vh, big, sizeof vh);
            int k = axis_gso_split(&vh, big + AXIS_VNET_HDR_LEN, (size_t)r - AXIS_VNET_HDR_LEN, outs + n, lens + n,
                                   SEGS - n, BUFSZ - AXIS_OVERHEAD);
            if (k < 0) { c->tx_drop++; continue; }
            n += (size_t)k;
        }
        struct sockaddr_in pa;
        if (!n || !peer_get(c, &pa)) continue;
        for (size_t i = 0; i < n; i++) bufs[i] = (axis_buf){mem[i], lens[i], BUFSZ};
        size_t s = axis_seal_batch(&c->kp, bufs, n);
        for (size_t i = 0; i < s; i++) c->tx_by += bufs[i].len;
        udp_send(c, &pa, bufs, s);
        c->tx_pk += s;
    }
    return NULL;
}
#else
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
        struct sockaddr_in pa;
        if (!n || !peer_get(c, &pa)) continue;
        size_t s = axis_seal_batch(&c->kp, bufs, n);
        for (size_t i = 0; i < s; i++) {
            if (sendto(c->us, bufs[i].data, bufs[i].len, 0, (struct sockaddr *)&pa, sizeof pa) < 0) c->tx_drop++;
            c->tx_by += bufs[i].len;
        }
        c->tx_pk += s;
    }
    return NULL;
}
#endif

// ---------------- receive direction: UDP -> open -> TUN ----------------

#if defined(__linux__)
static void *rx_loop(void *arg) {
    tun_ctx *c = arg;
    static uint8_t pool[RXMSG][RXBUF];
    static struct mmsghdr mh[RXMSG];
    static struct iovec iv[RXMSG];
    static struct sockaddr_in from[RXMSG];
    static union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr align; } cm[RXMSG];
    static axis_buf bufs[RXPKT];
    static uint8_t st[RXPKT], src[RXPKT];
    static uint8_t *pk[RXPKT];
    static uint32_t pl[RXPKT];
    static axis_gro_group grp[RXPKT];
    static uint16_t next[RXPKT];
    static struct iovec wv[66];
    // UDP GRO can be on yet never coalesce (e.g. rx-gro-list on the ingress device makes the
    // kernel split fraglist bursts back up): the batch stays 64 messages either way
    size_t nmsg = RXMSG, msz = c->gro ? RXBUF : BUFSZ;
    uint8_t *base = &pool[0][0];
    while (!g_stop) {
        if (!wait_in(c->us)) continue;
        for (size_t i = 0; i < nmsg; i++) {
            iv[i] = (struct iovec){base + i * msz, msz};
            mh[i] = (struct mmsghdr){.msg_hdr = {.msg_name = &from[i], .msg_namelen = sizeof from[i], .msg_iov = &iv[i], .msg_iovlen = 1,
                                                 .msg_control = cm[i].buf, .msg_controllen = sizeof cm[i].buf}};
        }
        int r = recvmmsg(c->us, mh, (unsigned)nmsg, MSG_DONTWAIT, NULL);
        if (r <= 0) continue;
        c->rx_msg += (uint64_t)r;
        size_t n = 0;
        for (int i = 0; i < r; i++) {
            size_t len = mh[i].msg_len, seg = len;
            for (struct cmsghdr *h = CMSG_FIRSTHDR(&mh[i].msg_hdr); h; h = CMSG_NXTHDR(&mh[i].msg_hdr, h))
                if (h->cmsg_level == SOL_UDP && h->cmsg_type == UDP_GRO) {
                    int g;
                    memcpy(&g, CMSG_DATA(h), sizeof g);
                    if (g > 0) seg = (size_t)g;
                }
            c->rx_by += len;
            for (size_t off = 0; off < len && n < RXPKT; off += seg) {
                uint32_t l = (uint32_t)(len - off < seg ? len - off : seg);
                bufs[n] = (axis_buf){(uint8_t *)iv[i].iov_base + off, l, l};
                src[n++] = (uint8_t)i;
            }
        }
        axis_open_batch(&c->kp, bufs, n, st);
        size_t m = 0;
        int last = -1;
        for (size_t i = 0; i < n; i++) {
            if (st[i] != AXIS_OK) { c->rx_bad++; continue; }
            pk[m] = bufs[i].data + AXIS_HDR_LEN, pl[m++] = bufs[i].len;
            last = src[i];
        }
        if (last >= 0) peer_set(c, &from[last]); // roaming: latest authenticated source
        c->rx_pk += m;
        if (c->offload < 2) { // vnet header but no offload: one packet per write
            axis_vnet_hdr z = {0};
            for (size_t i = 0; i < m; i++) {
                struct iovec v[2] = {{&z, AXIS_VNET_HDR_LEN}, {pk[i], pl[i]}};
                if (writev(c->tf, v, 2) < 0 && errno != EAGAIN) perror("write tun");
            }
            continue;
        }
        size_t ng = axis_gro(pk, pl, m, grp, next);
        c->rx_wr += ng;
        for (size_t k = 0; k < ng; k++) {
            int w = 0;
            wv[w++] = (struct iovec){&grp[k].vh, AXIS_VNET_HDR_LEN};
            wv[w++] = (struct iovec){pk[grp[k].head], pl[grp[k].head]};
            for (uint16_t j = next[grp[k].head]; j != AXIS_GRO_END; j = next[j])
                wv[w++] = (struct iovec){pk[j] + grp[k].hdrlen, pl[j] - grp[k].hdrlen};
            if (writev(c->tf, wv, w) < 0 && errno != EAGAIN) perror("write tun");
        }
    }
    return NULL;
}
#else
static void *rx_loop(void *arg) {
    tun_ctx *c = arg;
    static uint8_t mem[BATCH][BUFSZ];
    struct sockaddr_in from[BATCH];
    axis_buf bufs[BATCH];
    uint8_t st[BATCH];
    while (!g_stop) {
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
        axis_open_batch(&c->kp, bufs, n, st);
        int last = -1;
        for (size_t i = 0; i < n; i++) {
            if (st[i] != AXIS_OK) { c->rx_bad++; continue; }
            last = (int)i;
            uint8_t *p = bufs[i].data + AXIS_HDR_LEN - TUN_PI;
            uint32_t fam = htonl((p[TUN_PI] >> 4) == 6 ? AF_INET6 : AF_INET);
            memcpy(p, &fam, 4);
            if (write(c->tf, p, bufs[i].len + TUN_PI) < 0 && errno != EAGAIN && errno != ENOBUFS) perror("write tun");
            c->rx_pk++;
        }
        if (last >= 0) peer_set(c, &from[last]);
    }
    return NULL;
}
#endif

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "genkey")) return genkey();
    const char *keyf = NULL, *role = NULL, *peer = NULL, *addr = NULL, *paddr = NULL;
    int lport = 0, opt;
    while ((opt = getopt(argc, argv, "k:r:p:l:a:P:")) != -1) {
        if (opt == 'k') keyf = optarg;
        else if (opt == 'r') role = optarg;
        else if (opt == 'p') peer = optarg;
        else if (opt == 'l') lport = atoi(optarg);
        else if (opt == 'a') addr = optarg;
        else if (opt == 'P') paddr = optarg;
    }
    if (!keyf || !role || !addr || !paddr || (role[0] != 'i' && role[0] != 'r') || (role[0] == 'i' && !peer) || (role[0] == 'r' && !lport)) {
        fprintf(stderr, "usage: axis-tun genkey | axis-tun -k KEY -r i|r [-p HOST:PORT] [-l PORT] -a LOCAL_IP -P PEER_IP\n");
        return 2;
    }
    static tun_ctx c;
    pthread_mutex_init(&c.mu, NULL);
    int ini = role[0] == 'i';
    uint8_t k[64];
    load_key(keyf, k);
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    uint64_t first = (uint64_t)now.tv_sec * 1000000000ULL + (uint64_t)now.tv_nsec;
    if (axis_keypair_init(&c.kp, ini ? k : k + 32, ini ? k + 32 : k, ini ? 1 : 2, ini ? 2 : 1, first)) die("keypair");
    memset(k, 0, sizeof k);

    c.us = socket(AF_INET, SOCK_DGRAM, 0);
    if (c.us < 0) die("socket");
    int big = 8 << 20;
#if defined(SO_RCVBUFFORCE)
    if (setsockopt(c.us, SOL_SOCKET, SO_RCVBUFFORCE, &big, sizeof big)) setsockopt(c.us, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    if (setsockopt(c.us, SOL_SOCKET, SO_SNDBUFFORCE, &big, sizeof big)) setsockopt(c.us, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
#else
    setsockopt(c.us, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    setsockopt(c.us, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
#endif
    struct sockaddr_in la = {.sin_family = AF_INET, .sin_port = htons((uint16_t)lport)};
#if defined(__APPLE__)
    la.sin_len = sizeof la;
#endif
    if (bind(c.us, (struct sockaddr *)&la, sizeof la) < 0) die("bind");
#if defined(__linux__)
    int one = 1;
    c.gro = setsockopt(c.us, SOL_UDP, UDP_GRO, &one, sizeof one) == 0;
    c.gso = 1; // probed on first send
#endif
    if (peer) {
        char host[128];
        snprintf(host, sizeof host, "%s", peer);
        char *colon = strrchr(host, ':');
        if (!colon) { fprintf(stderr, "peer must be HOST:PORT\n"); return 2; }
        *colon = 0;
        struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM}, *res;
        if (getaddrinfo(host, colon + 1, &hints, &res)) { fprintf(stderr, "cannot resolve %s\n", peer); return 1; }
        memcpy(&c.pa, res->ai_addr, sizeof c.pa);
        freeaddrinfo(res);
        c.have_peer = 1;
    }

    char ifn[64] = {0};
    c.tf = tun_open(ifn, sizeof ifn, &c.offload);
    configure(ifn, addr, paddr);
    fprintf(stderr, "axis-tun: %s %s, aead %s, udp :%d%s%s, tun offload %s, udp gro %s\n", ifn, ini ? "initiator" : "responder",
            axis_aead_impl(), ntohs(la.sin_port), peer ? " -> " : "", peer ? peer : "", c.offload == 2 ? "tso" : "off",
            c.gro ? "on" : "off");
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    pthread_t tt, rt;
    if (pthread_create(&tt, NULL, tx_loop, &c)) die("pthread_create");
    if (pthread_create(&rt, NULL, rx_loop, &c)) die("pthread_create");
    pthread_join(tt, NULL);
    pthread_join(rt, NULL);
    fprintf(stderr, "axis-tun: tx %llu pkts %llu B (dropped %llu, tun reads %llu), rx %llu pkts %llu B (rejected %llu, udp msgs %llu, tun writes %llu)\n",
            (unsigned long long)c.tx_pk, (unsigned long long)c.tx_by, (unsigned long long)c.tx_drop, (unsigned long long)c.tx_rd,
            (unsigned long long)c.rx_pk, (unsigned long long)c.rx_by, (unsigned long long)c.rx_bad, (unsigned long long)c.rx_msg,
            (unsigned long long)c.rx_wr);
    axis_keypair_wipe(&c.kp);
    return 0;
}
