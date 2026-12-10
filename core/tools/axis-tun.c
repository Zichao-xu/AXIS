// axis-tun: point-to-point AXIS tunnel. Keys come from the v1 handshake (D003): each side
// has a long-term identity; the initiator handshakes at start, every 2 minutes and on loss.
// Lab tool: one peer, only the initiator starts handshakes (session.h v1 limits).
//
// I/O: one thread per direction. On Linux the TUN device runs with TSO/checksum offload
// (IFF_VNET_HDR): one read yields up to 64 KB that axis_gso_split cuts into wire packets,
// which leave in UDP GSO bursts (UDP_SEGMENT); the receive side takes UDP GRO bursts and
// writes coalesced TCP back with axis_gro (E011). Handshake messages are handled on the
// receive thread; the session is shared under one mutex (one lock per batch).
//
//   axis-tun genkey FILE                 # new identity: private key to FILE (0600), prints public key
//   axis-tun pubkey FILE                 # prints the public key of FILE
//   axis-tun -k FILE -K PEER_PUBKEY [-s PSK_FILE] -r i -p HOST:PORT -a 10.79.0.1 -P 10.79.0.2
//   axis-tun -k FILE -K PEER_PUBKEY [-s PSK_FILE] -r r -l PORT      -a 10.79.0.2 -P 10.79.0.1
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
#include "axis/session.h"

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
    axis_identity id;
    axis_session sess;
    pthread_mutex_t smu; // guards sess
    pthread_mutex_t mu;  // guards pa / have_peer (roaming)
    struct sockaddr_in pa;
    int have_peer;
    int offload;  // Linux: 1 = vnet header only, 2 = vnet header + TSO/csum offload
    int gso, gro; // Linux: UDP_SEGMENT / UDP_GRO usable
    uint64_t tx_pk, tx_by, tx_drop, tx_rd, tx_nokey, rx_pk, rx_by, rx_bad, rx_msg, rx_wr, hs_ok, hs_bad, hs_sent;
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

static uint64_t now_ns(void) { // wall clock: TAI64N timestamps must grow across restarts
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (uint64_t)t.tv_sec * 1000000000ULL + (uint64_t)t.tv_nsec;
}

static axis_keypair *sess_tx(tun_ctx *c) {
    pthread_mutex_lock(&c->smu);
    axis_keypair *kp = axis_session_tx(&c->sess, now_ns());
    pthread_mutex_unlock(&c->smu);
    return kp;
}

static void send_to(tun_ctx *c, const void *m, size_t len, const struct sockaddr_in *to) {
    if (sendto(c->us, m, len, 0, (const struct sockaddr *)to, sizeof *to) < 0) c->tx_drop++;
}

// initiator: send an initiation when one is due (start, rekey, retry)
static void sess_poll(tun_ctx *c) {
    static uint8_t m[AXIS_HS_INIT_LEN];
    struct sockaddr_in pa;
    pthread_mutex_lock(&c->smu);
    size_t n = axis_session_poll(&c->sess, now_ns(), m);
    pthread_mutex_unlock(&c->smu);
    if (n && peer_get(c, &pa)) send_to(c, m, n, &pa), c->hs_sent++;
}

static void handshake_in(tun_ctx *c, const uint8_t *m, size_t len, const struct sockaddr_in *from, uint64_t now) {
    uint8_t out[AXIS_HS_RESP_LEN], ka[AXIS_OVERHEAD + 16];
    axis_keypair *kp = NULL;
    pthread_mutex_lock(&c->smu);
    int rc = axis_session_handshake(&c->sess, now, m, len, out);
    if (rc >= 0 && axis_session_take_keepalive(&c->sess)) kp = axis_session_tx(&c->sess, now);
    pthread_mutex_unlock(&c->smu);
    if (rc < 0) { c->hs_bad++; return; }
    c->hs_ok++;
    peer_set(c, from); // an authenticated, fresh handshake also proves the address
    if (rc > 0) send_to(c, out, (size_t)rc, from);
    if (kp) { // empty data packet: lets the responder confirm the new key at once
        axis_buf b = {ka, 0, sizeof ka};
        if (axis_seal_batch(kp, &b, 1)) send_to(c, ka, b.len, from);
    }
}

#define ST_HANDSHAKE 200 // status for a datagram consumed as a handshake message

// Opens a received batch: handshake messages go to the session, data packets are opened
// in runs of the same receiver index with the keypair that index names.
static void rx_open(tun_ctx *c, axis_buf *b, size_t n, uint8_t *st, const struct sockaddr_in *from, const uint8_t *src) {
    uint64_t now = now_ns();
    for (size_t i = 0; i < n;) {
        int t = axis_msg_type(b[i].data, b[i].len);
        uint32_t idx;
        if (t != AXIS_MSG_DATA || axis_peek_index(b[i].data, b[i].len, &idx)) {
            st[i] = AXIS_EFORMAT;
            if (t == AXIS_MSG_INIT || t == AXIS_MSG_RESP) {
                handshake_in(c, b[i].data, b[i].len, &from[src ? src[i] : i], now);
                st[i] = ST_HANDSHAKE;
            }
            i++;
            continue;
        }
        size_t j = i + 1;
        uint32_t x;
        while (j < n && axis_msg_type(b[j].data, b[j].len) == AXIS_MSG_DATA && !axis_peek_index(b[j].data, b[j].len, &x) && x == idx) j++;
        pthread_mutex_lock(&c->smu);
        axis_keypair *kp = axis_session_rx(&c->sess, idx, now);
        pthread_mutex_unlock(&c->smu);
        if (!kp) {
            for (size_t k = i; k < j; k++) st[k] = AXIS_EINDEX;
        } else if (axis_open_batch(kp, &b[i], j - i, &st[i])) {
            pthread_mutex_lock(&c->smu);
            axis_session_confirmed(&c->sess, kp);
            pthread_mutex_unlock(&c->smu);
        }
        i = j;
    }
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
        axis_keypair *kp = sess_tx(c);
        if (!kp) { c->tx_nokey += n; continue; }
        for (size_t i = 0; i < n; i++) bufs[i] = (axis_buf){mem[i], lens[i], BUFSZ};
        size_t s = axis_seal_batch(kp, bufs, n);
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
        axis_keypair *kp = sess_tx(c);
        if (!kp) { c->tx_nokey += n; continue; }
        size_t s = axis_seal_batch(kp, bufs, n);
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
        sess_poll(c);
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
        rx_open(c, bufs, n, st, from, src);
        size_t m = 0;
        int last = -1;
        for (size_t i = 0; i < n; i++) {
            if (st[i] != AXIS_OK) { c->rx_bad += st[i] != ST_HANDSHAKE; continue; }
            last = src[i];
            if (!bufs[i].len) continue; // keepalive
            pk[m] = bufs[i].data + AXIS_HDR_LEN, pl[m++] = bufs[i].len;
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
        sess_poll(c);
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
        int last = -1;
        for (size_t i = 0; i < n; i++) {
            if (st[i] != AXIS_OK) { c->rx_bad += st[i] != ST_HANDSHAKE; continue; }
            last = (int)i;
            if (!bufs[i].len) continue; // keepalive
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
    if (argc == 3 && !strcmp(argv[1], "genkey")) return genkey(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "pubkey")) return pubkey(argv[2]);
    const char *keyf = NULL, *role = NULL, *peer = NULL, *addr = NULL, *paddr = NULL, *ppub = NULL, *pskf = NULL;
    int lport = 0, opt;
    while ((opt = getopt(argc, argv, "k:K:s:r:p:l:a:P:")) != -1) {
        if (opt == 'k') keyf = optarg;
        else if (opt == 'K') ppub = optarg;
        else if (opt == 's') pskf = optarg;
        else if (opt == 'r') role = optarg;
        else if (opt == 'p') peer = optarg;
        else if (opt == 'l') lport = atoi(optarg);
        else if (opt == 'a') addr = optarg;
        else if (opt == 'P') paddr = optarg;
    }
    if (!keyf || !ppub || !role || !addr || !paddr || (role[0] != 'i' && role[0] != 'r') || (role[0] == 'i' && !peer) || (role[0] == 'r' && !lport)) {
        fprintf(stderr, "usage: axis-tun genkey FILE | pubkey FILE | -k KEYFILE -K PEER_PUBKEY [-s PSKFILE] -r i|r [-p HOST:PORT] [-l PORT] -a LOCAL_IP -P PEER_IP\n");
        return 2;
    }
    static tun_ctx c;
    pthread_mutex_init(&c.mu, NULL);
    pthread_mutex_init(&c.smu, NULL);
    int ini = role[0] == 'i';
    uint8_t priv[32], pub[32], psk[32];
    load_hex(keyf, priv, 32);
    if (axis_identity_init(&c.id, priv)) { fprintf(stderr, "bad private key\n"); return 1; }
    axis_wipe(priv, 32);
    if (strlen(ppub) != 64 || parse_hex(ppub, pub, 32)) { fprintf(stderr, "peer public key must be 64 hex chars\n"); return 2; }
    if (pskf) load_hex(pskf, psk, 32);
    if (axis_session_init(&c.sess, &c.id, pub, pskf ? psk : NULL, ini)) { fprintf(stderr, "bad peer public key\n"); return 1; }
    axis_wipe(psk, 32);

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
    fprintf(stderr, "axis-tun: tx %llu pkts %llu B (dropped %llu, no key %llu, tun reads %llu), rx %llu pkts %llu B (rejected %llu, udp msgs %llu, tun writes %llu)\n",
            (unsigned long long)c.tx_pk, (unsigned long long)c.tx_by, (unsigned long long)c.tx_drop, (unsigned long long)c.tx_nokey,
            (unsigned long long)c.tx_rd, (unsigned long long)c.rx_pk, (unsigned long long)c.rx_by, (unsigned long long)c.rx_bad,
            (unsigned long long)c.rx_msg, (unsigned long long)c.rx_wr);
    fprintf(stderr, "axis-tun: handshakes ok %llu, rejected %llu, initiations sent %llu, keys installed %llu\n", (unsigned long long)c.hs_ok,
            (unsigned long long)c.hs_bad, (unsigned long long)c.hs_sent, (unsigned long long)c.sess.handshakes);
    axis_session_wipe(&c.sess);
    axis_wipe(&c.id, sizeof c.id);
    return 0;
}
