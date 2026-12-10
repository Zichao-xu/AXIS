// axis-mt (E012): multi-core AXIS tunnel for Linux with four independent knobs, to measure
// which structure scales. STATIC KEYS, lab only (same counter rule as axis-tun).
//
//   -P n  outer UDP flows per peer (sockets / ports; initiator binds base+i, base % P == 0,
//         responder steers its SO_REUSEPORT group by source port % P)
//   -Q n  TUN queues (IFF_MULTI_QUEUE); one send-side source thread per queue
//   -C n  crypto workers (0 = seal/open inline in the I/O thread: the lane model)
//   -W n  receive-side TUN writer threads (0 = the ordered stage writes directly)
// Send:    queue q reads TSO packets -> split -> [pool: seal] -> ordered per queue -> UDP
//          (port q when P == Q, else inner-flow hash % P)
// Receive: socket s recvmmsg (+GRO) -> [pool: open, replay under the lane lock (D006)] ->
//          ordered per socket -> TCP coalesce -> write (direct, or by inner-flow hash to W writers)
// Ordering: one inner flow uses one TUN queue, one outer port and one receive socket; each
// of those is a source with an ordered ring, so a flow is never reordered by the pool.
//
//   axis-mt -k KEY -r i -p HOST:PORT -a LOCAL -P PEER [-n P] [-q Q] [-c C] [-w W]
//   axis-mt -k KEY -r r -l PORT      -a LOCAL -P PEER [-n P] [-q Q] [-c C] [-w W]
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/filter.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/udp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/uio.h>

#include "axis/dataplane.h"
#include "axis/offload.h"
#include "pipe.h"

#ifndef UDP_SEGMENT
#define UDP_SEGMENT 103
#endif
#ifndef UDP_GRO
#define UDP_GRO 104
#endif
#ifndef SOL_UDP
#define SOL_UDP 17
#endif

#define MAXN 32
#define MTU 1420
#define BUFSZ 2048
#define SEGS 256   // send job: segment slots (two 64 KB TSO reads at MSS 1368 + slack)
#define RXMSG 16   // receive job: messages per recvmmsg
#define RXBUF 65536
#define RXPKT (RXMSG * 64)
#ifndef RJ
#define RJ 8 // jobs in flight per source (E012: working set = sources x RJ x job size)
#endif

static volatile sig_atomic_t g_stop;
static volatile int g_pool_stop, g_writer_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }
static void die(const char *m) { perror(m); exit(1); }

static struct {
    axis_keypair kp;
    int P, Q, C, W, ini, offload, gro;
    _Atomic int gso;
    int tq[MAXN], us[MAXN];
    pthread_mutex_t epmu[MAXN];
    struct sockaddr_in ep[MAXN];
    int have_ep[MAXN];
    ppool pool;
    pq wq[MAXN]; // writer queues
} G;

// ---------------- per-thread AEAD copies ----------------
static __thread axis_aead *t_tx, *t_rx;
static axis_aead *my_tx(void) {
    if (!t_tx) t_tx = aligned_alloc(64, (sizeof *t_tx + 63) / 64 * 64), axis_aead_copy(t_tx, &G.kp.tx);
    return t_tx;
}
static axis_aead *my_rx(void) {
    if (!t_rx) t_rx = aligned_alloc(64, (sizeof *t_rx + 63) / 64 * 64), axis_aead_copy(t_rx, &G.kp.rx);
    return t_rx;
}

static uint32_t flow_hash(const uint8_t *p, uint32_t len) {
    uint32_t h = 2166136261u;
    size_t a, n, l4 = 0;
    if (len >= 20 && p[0] >> 4 == 4) a = 12, n = 8, l4 = (p[0] & 15) * 4u, l4 = (p[9] == 6 || p[9] == 17) ? l4 : 0;
    else if (len >= 40 && p[0] >> 4 == 6) a = 8, n = 32, l4 = (p[6] == 6 || p[6] == 17) ? 40 : 0;
    else return 0;
    for (size_t i = a; i < a + n; i++) h = (h ^ p[i]) * 16777619u;
    if (l4 && l4 + 4 <= len)
        for (size_t i = l4; i < l4 + 4; i++) h = (h ^ p[i]) * 16777619u;
    return h ^ h >> 16;
}

static int ep_get(int s, struct sockaddr_in *a) {
    for (int k = 0; k < G.P; k++) { // own port first, then any known endpoint
        int i = (s + k) % G.P;
        pthread_mutex_lock(&G.epmu[i]);
        int h = G.have_ep[i];
        if (h) *a = G.ep[i];
        pthread_mutex_unlock(&G.epmu[i]);
        if (h) return 1;
    }
    return 0;
}

// ---------------- send side ----------------
typedef struct {
    pjob h;
    int q;
    size_t n;
    uint8_t port[SEGS];
    uint8_t mem[SEGS][BUFSZ];
    uint32_t lens[SEGS];
    axis_buf bufs[SEGS];
    struct mmsghdr mh[SEGS];
    struct iovec iv[SEGS];
    union { char buf[CMSG_SPACE(sizeof(uint16_t))]; struct cmsghdr a; } cm[SEGS];
    uint16_t order[SEGS];
} txjob;

typedef struct {
    pring r;
    pjob *slot[RJ];
    txjob *job[RJ];
    int q;
    uint64_t pk, by, drop, reads;
} txsrc;
static txsrc TX[MAXN];

static void tx_process(pjob *h) {
    txjob *j = (txjob *)h;
    for (size_t i = 0; i < j->n; i++) j->bufs[i] = (axis_buf){j->mem[i], j->lens[i], BUFSZ};
    j->n = axis_seal_batch_on(&G.kp, my_tx(), (unsigned)j->q % AXIS_LANES, j->bufs, j->n); // lane = TUN queue (D006)
}

// send b[idx[0..n)] on socket s as UDP GSO runs (equal sizes, optionally one short tail)
static void udp_send(txjob *j, int s, const uint16_t *idx, size_t n, txsrc *src) {
    struct sockaddr_in to;
    if (!ep_get(s, &to)) { src->drop += n; return; }
    int gso = atomic_load(&G.gso);
retry:;
    size_t m = 0, k = 0;
    for (size_t i = 0; i < n;) {
        size_t e = i + 1, sz = j->bufs[idx[i]].len, tot = sz;
        if (gso) {
            while (e < n && e - i < 64 && j->bufs[idx[e]].len == sz && tot + sz <= 65000) tot += j->bufs[idx[e++]].len;
            if (e < n && e - i < 64 && j->bufs[idx[e]].len < sz && tot + j->bufs[idx[e]].len <= 65000) tot += j->bufs[idx[e++]].len;
        }
        struct iovec *iv = &j->iv[k];
        for (size_t x = i; x < e; x++) j->iv[k++] = (struct iovec){j->bufs[idx[x]].data, j->bufs[idx[x]].len};
        j->mh[m] = (struct mmsghdr){.msg_hdr = {.msg_name = &to, .msg_namelen = sizeof to, .msg_iov = iv, .msg_iovlen = e - i}};
        if (e - i > 1) {
            struct msghdr *h = &j->mh[m].msg_hdr;
            h->msg_control = j->cm[m].buf, h->msg_controllen = sizeof j->cm[m].buf;
            struct cmsghdr *c = CMSG_FIRSTHDR(h);
            c->cmsg_level = SOL_UDP, c->cmsg_type = UDP_SEGMENT, c->cmsg_len = CMSG_LEN(sizeof(uint16_t));
            uint16_t s16 = (uint16_t)sz;
            memcpy(CMSG_DATA(c), &s16, 2);
        }
        m++, i = e;
    }
    for (size_t off = 0; off < m;) {
        int w = sendmmsg(G.us[s], j->mh + off, (unsigned)(m - off), 0);
        if (w < 0) {
            if (errno == EINTR) continue;
            if (gso && off == 0 && (errno == EIO || errno == EINVAL)) { atomic_store(&G.gso, 0), gso = 0; goto retry; }
            src->drop += m - off;
            break;
        }
        off += (size_t)w;
    }
}

static void tx_deliver(pjob *h) {
    txjob *j = (txjob *)h;
    txsrc *src = h->ring->user;
    for (size_t i = 0; i < j->n; i++) src->by += j->bufs[i].len;
    src->pk += j->n;
    if (G.P == 1) {
        for (size_t i = 0; i < j->n; i++) j->order[i] = (uint16_t)i;
        udp_send(j, 0, j->order, j->n, src);
    } else { // stable counting sort by port, then one send run per port
        size_t cnt[MAXN + 1] = {0};
        for (size_t i = 0; i < j->n; i++) cnt[j->port[i] + 1]++;
        for (int p = 0; p < G.P; p++) cnt[p + 1] += cnt[p];
        size_t at[MAXN];
        memcpy(at, cnt, sizeof at);
        for (size_t i = 0; i < j->n; i++) j->order[at[j->port[i]]++] = (uint16_t)i;
        for (int p = 0; p < G.P; p++)
            if (cnt[p + 1] > cnt[p]) udp_send(j, p, j->order + cnt[p], cnt[p + 1] - cnt[p], src);
    }
    atomic_store_explicit(&h->state, PJ_FREE, memory_order_release);
}

static void *tx_thread(void *arg) {
    txsrc *s = arg;
    char nm[16];
    snprintf(nm, sizeof nm, "tx%d", s->q);
    pthread_setname_np(pthread_self(), nm);
    int fd = G.tq[s->q];
    static __thread uint8_t big[AXIS_VNET_HDR_LEN + 65536];
    uint8_t *outs[SEGS];
    while (!g_stop) {
        struct pollfd pf = {.fd = fd, .events = POLLIN};
        if (poll(&pf, 1, 200) <= 0) continue;
        txjob *j = (txjob *)pring_acquire(&s->r);
        size_t n = 0;
        for (size_t i = 0; i < SEGS; i++) outs[i] = j->mem[i] + AXIS_HDR_LEN;
        while (SEGS - n >= 128) {
            ssize_t r = read(fd, big, sizeof big);
            if (r <= AXIS_VNET_HDR_LEN) break;
            s->reads++;
            axis_vnet_hdr vh;
            memcpy(&vh, big, sizeof vh);
            int k = axis_gso_split(&vh, big + AXIS_VNET_HDR_LEN, (size_t)r - AXIS_VNET_HDR_LEN, outs + n, j->lens + n, SEGS - n,
                                   BUFSZ - AXIS_OVERHEAD);
            if (k < 0) { s->drop++; continue; }
            uint8_t port = (uint8_t)(G.P == G.Q ? s->q : (int)(flow_hash(outs[n], j->lens[n]) % (uint32_t)G.P));
            for (int x = 0; x < k; x++) j->port[n + x] = port; // all segments of one read share a flow
            n += (size_t)k;
        }
        if (!n) continue; // slot stays FREE
        j->n = n;
        pring_submit(&s->r, &j->h, G.C ? &G.pool : NULL);
    }
    return NULL;
}

// ---------------- receive side ----------------
typedef struct rxjob rxjob;
typedef struct {
    rxjob *j;
    uint16_t g;
} witem;

struct rxjob {
    pjob h;
    int s;
    size_t n, m, ng;
    int last; // message index of the last authenticated packet, -1 if none
    uint8_t pool[RXMSG][RXBUF];
    struct sockaddr_in from[64];
    axis_buf bufs[RXPKT];
    uint8_t st[RXPKT], src[RXPKT];
    uint8_t *pk[RXPKT];
    uint32_t pl[RXPKT];
    axis_gro_group grp[RXPKT];
    uint16_t next[RXPKT];
    witem items[RXPKT];
};

typedef struct {
    pring r;
    pjob *slot[RJ];
    rxjob *job[RJ];
    int s;
    uint64_t pk, by, bad, msgs, writes;
} rxsrc;
static rxsrc RX[MAXN];

static void rx_process(pjob *h) {
    rxjob *j = (rxjob *)h;
    axis_open_batch_on(&G.kp, my_rx(), j->bufs, j->n, j->st);
    j->m = 0, j->last = -1;
    for (size_t i = 0; i < j->n; i++) {
        if (j->st[i] != AXIS_OK) continue;
        j->pk[j->m] = j->bufs[i].data + AXIS_HDR_LEN, j->pl[j->m++] = j->bufs[i].len;
        j->last = j->src[i];
    }
}

static void tun_write_group(int fd, rxjob *j, size_t k) {
    struct iovec wv[66];
    int w = 0;
    axis_gro_group *g = &j->grp[k];
    wv[w++] = (struct iovec){&g->vh, AXIS_VNET_HDR_LEN};
    wv[w++] = (struct iovec){j->pk[g->head], j->pl[g->head]};
    for (uint16_t x = j->next[g->head]; x != AXIS_GRO_END; x = j->next[x]) wv[w++] = (struct iovec){j->pk[x] + g->hdrlen, j->pl[x] - g->hdrlen};
    if (writev(fd, wv, w) < 0 && errno != EAGAIN) perror("write tun");
}

static void rx_deliver(pjob *h) {
    rxjob *j = (rxjob *)h;
    rxsrc *src = h->ring->user;
    if (j->last >= 0) { // roaming: latest authenticated source per socket
        pthread_mutex_lock(&G.epmu[j->s]);
        G.ep[j->s] = j->from[j->last], G.have_ep[j->s] = 1;
        pthread_mutex_unlock(&G.epmu[j->s]);
    }
    src->pk += j->m, src->bad += j->n - j->m;
    if (G.offload < 2) {
        axis_vnet_hdr z = {0};
        for (size_t i = 0; i < j->m; i++) {
            struct iovec v[2] = {{&z, AXIS_VNET_HDR_LEN}, {j->pk[i], j->pl[i]}};
            if (writev(G.tq[j->s % G.Q], v, 2) < 0 && errno != EAGAIN) perror("write tun");
        }
        atomic_store_explicit(&h->state, PJ_FREE, memory_order_release);
        return;
    }
    j->ng = axis_gro(j->pk, j->pl, j->m, j->grp, j->next);
    src->writes += j->ng;
    if (!G.W) {
        for (size_t k = 0; k < j->ng; k++) tun_write_group(G.tq[j->s % G.Q], j, k);
        atomic_store_explicit(&h->state, PJ_FREE, memory_order_release);
        return;
    }
    // hand groups to writers by inner-flow hash: a flow always goes to the same writer
    atomic_store(&h->refs, (int)j->ng + 1);
    atomic_store_explicit(&h->state, PJ_HELD, memory_order_release);
    for (size_t k = 0; k < j->ng; k++) {
        uint16_t hd = j->grp[k].head;
        int w = (int)(flow_hash(j->pk[hd], j->pl[hd]) % (uint32_t)G.W);
        j->items[k] = (witem){j, (uint16_t)k};
        while (!pq_push(&G.wq[w], &j->items[k])) cpu_relax();
    }
    pjob_release(h);
}

static void *writer_thread(void *arg) {
    int w = (int)(intptr_t)arg, fd = G.tq[w % G.Q];
    char nm[16];
    snprintf(nm, sizeof nm, "wr%d", w);
    pthread_setname_np(pthread_self(), nm);
    while (!g_writer_stop) {
        witem *it = pq_pop_wait(&G.wq[w], &g_writer_stop, 200000);
        if (!it) continue;
        tun_write_group(fd, it->j, it->g);
        pjob_release(&it->j->h);
    }
    return NULL;
}

static void *rx_thread(void *arg) {
    rxsrc *s = arg;
    char nm[16];
    snprintf(nm, sizeof nm, "rx%d", s->s);
    pthread_setname_np(pthread_self(), nm);
    int fd = G.us[s->s];
    size_t nmsg = G.gro ? RXMSG : 64, msz = G.gro ? RXBUF : BUFSZ; // same 1 MB pool either way
    while (!g_stop) {
        struct pollfd pf = {.fd = fd, .events = POLLIN};
        if (poll(&pf, 1, 200) <= 0) continue;
        rxjob *j = (rxjob *)pring_acquire(&s->r);
        uint8_t *base = &j->pool[0][0];
        struct mmsghdr mh[64];
        struct iovec iv[64];
        union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr a; } cm[64];
        struct sockaddr_in from[64];
        for (size_t i = 0; i < nmsg; i++) {
            iv[i] = (struct iovec){base + i * msz, msz};
            mh[i] = (struct mmsghdr){.msg_hdr = {.msg_name = &from[i], .msg_namelen = sizeof from[i], .msg_iov = &iv[i], .msg_iovlen = 1,
                                                 .msg_control = cm[i].buf, .msg_controllen = sizeof cm[i].buf}};
        }
        int r = recvmmsg(fd, mh, (unsigned)nmsg, MSG_DONTWAIT, NULL);
        if (r <= 0) continue;
        s->msgs += (uint64_t)r;
        size_t n = 0;
        for (int i = 0; i < r; i++) {
            size_t len = mh[i].msg_len, seg = len;
            for (struct cmsghdr *c = CMSG_FIRSTHDR(&mh[i].msg_hdr); c; c = CMSG_NXTHDR(&mh[i].msg_hdr, c))
                if (c->cmsg_level == SOL_UDP && c->cmsg_type == UDP_GRO) { int g; memcpy(&g, CMSG_DATA(c), sizeof g); if (g > 0) seg = (size_t)g; }
            s->by += len;
            for (size_t off = 0; off < len && n < RXPKT; off += seg) {
                uint32_t l = (uint32_t)(len - off < seg ? len - off : seg);
                j->bufs[n] = (axis_buf){(uint8_t *)iv[i].iov_base + off, l, l};
                j->src[n++] = (uint8_t)i;
            }
            j->from[i] = from[i];
        }
        j->n = n;
        pring_submit(&s->r, &j->h, G.C ? &G.pool : NULL);
    }
    return NULL;
}

// ---------------- setup ----------------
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

static void tun_setup(const char *addr, const char *peer) {
    char name[IFNAMSIZ] = "axis%d";
    for (int q = 0; q < G.Q; q++) {
        int fd = open("/dev/net/tun", O_RDWR);
        if (fd < 0) die("/dev/net/tun");
        struct ifreq ifr = {0};
        ifr.ifr_flags = IFF_TUN | IFF_NO_PI | IFF_VNET_HDR | (G.Q > 1 ? IFF_MULTI_QUEUE : 0);
        memcpy(ifr.ifr_name, name, IFNAMSIZ);
        if (ioctl(fd, TUNSETIFF, &ifr) < 0) die("TUNSETIFF");
        memcpy(name, ifr.ifr_name, IFNAMSIZ);
        G.offload = ioctl(fd, TUNSETOFFLOAD, TUN_F_CSUM | TUN_F_TSO4 | TUN_F_TSO6) == 0 ? 2 : 1;
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        G.tq[q] = fd;
    }
    char cmd[256];
    snprintf(cmd, sizeof cmd, "ip addr add %s peer %s dev %s && ip link set %s mtu %d up", addr, peer, name, name, MTU);
    if (system(cmd)) { fprintf(stderr, "failed: %s\n", cmd); exit(1); }
    fprintf(stderr, "axis-mt: %s, %d queue(s), offload %s\n", name, G.Q, G.offload == 2 ? "tso" : "off");
}

static int udp_sock(int port, int reuse) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0), one = 1, big = 16 << 20;
    if (fd < 0) die("socket");
    if (reuse) setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
    if (setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &big, sizeof big)) setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    if (setsockopt(fd, SOL_SOCKET, SO_SNDBUFFORCE, &big, sizeof big)) setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    if (bind(fd, (struct sockaddr *)&a, sizeof a)) return -1;
    G.gro = setsockopt(fd, SOL_UDP, UDP_GRO, &one, sizeof one) == 0;
    return fd;
}

static void udp_setup(int lport, const char *peer) {
    if (!G.ini) { // responder: one SO_REUSEPORT group, steered by source port % P
        for (int i = 0; i < G.P; i++)
            if ((G.us[i] = udp_sock(lport, 1)) < 0) die("bind");
        if (G.P > 1) {
            struct sock_filter code[] = {
                {BPF_LD | BPF_H | BPF_ABS, 0, 0, (uint32_t)(SKF_NET_OFF + 20)}, // UDP source port (IPv4, IHL 5)
                {BPF_ALU | BPF_MOD | BPF_K, 0, 0, (uint32_t)G.P},
                {BPF_RET | BPF_A, 0, 0, 0},
            };
            struct sock_fprog prog = {3, code};
            if (setsockopt(G.us[0], SOL_SOCKET, SO_ATTACH_REUSEPORT_CBPF, &prog, sizeof prog)) die("SO_ATTACH_REUSEPORT_CBPF");
        }
        return;
    }
    char host[128];
    snprintf(host, sizeof host, "%s", peer);
    char *colon = strrchr(host, ':');
    if (!colon) { fprintf(stderr, "peer must be HOST:PORT\n"); exit(2); }
    *colon = 0;
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM}, *res;
    if (getaddrinfo(host, colon + 1, &hints, &res)) { fprintf(stderr, "cannot resolve %s\n", peer); exit(1); }
    for (int i = 0; i < G.P; i++) memcpy(&G.ep[i], res->ai_addr, sizeof G.ep[i]), G.have_ep[i] = 1;
    freeaddrinfo(res);
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    srand((unsigned)t.tv_nsec);
    for (int tries = 0; tries < 200; tries++) { // P consecutive source ports, base % P == 0
        int base = (20000 + rand() % 40000) / G.P * G.P, i;
        for (i = 0; i < G.P; i++)
            if ((G.us[i] = udp_sock(base + i, 0)) < 0) break;
        if (i == G.P) return;
        while (i--) close(G.us[i]);
    }
    die("bind source ports");
}

int main(int argc, char **argv) {
    const char *keyf = NULL, *role = NULL, *peer = NULL, *addr = NULL, *paddr = NULL;
    int lport = 0, opt;
    G.P = G.Q = 1;
    while ((opt = getopt(argc, argv, "k:r:p:l:a:P:n:q:c:w:")) != -1) {
        if (opt == 'k') keyf = optarg;
        else if (opt == 'r') role = optarg;
        else if (opt == 'p') peer = optarg;
        else if (opt == 'l') lport = atoi(optarg);
        else if (opt == 'a') addr = optarg;
        else if (opt == 'P') paddr = optarg;
        else if (opt == 'n') G.P = atoi(optarg);
        else if (opt == 'q') G.Q = atoi(optarg);
        else if (opt == 'c') G.C = atoi(optarg);
        else if (opt == 'w') G.W = atoi(optarg);
    }
    if (!keyf || !role || !addr || !paddr || (role[0] == 'i' && !peer) || (role[0] == 'r' && !lport) || G.P < 1 || G.P > MAXN ||
        G.Q < 1 || G.Q > MAXN || G.C < 0 || G.C > 64 || G.W < 0 || G.W > MAXN) {
        fprintf(stderr, "usage: axis-mt -k KEY -r i|r [-p HOST:PORT] [-l PORT] -a LOCAL -P PEER [-n P] [-q Q] [-c C] [-w W]\n");
        return 2;
    }
    G.ini = role[0] == 'i';
    uint8_t k[64];
    load_key(keyf, k);
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    uint64_t first = (uint64_t)now.tv_sec * 1000000000ULL + (uint64_t)now.tv_nsec;
    if (axis_keypair_init(&G.kp, G.ini ? k : k + 32, G.ini ? k + 32 : k, G.ini ? 1 : 2, G.ini ? 2 : 1, first)) die("keypair");
    memset(k, 0, sizeof k);
    atomic_init(&G.gso, 1);
    for (int i = 0; i < MAXN; i++) pthread_mutex_init(&G.epmu[i], NULL);
    udp_setup(lport, peer);
    tun_setup(addr, paddr);
    fprintf(stderr, "axis-mt: %s P=%d Q=%d C=%d W=%d, aead %s, udp gro %s\n", G.ini ? "initiator" : "responder", G.P, G.Q, G.C, G.W,
            axis_aead_impl(), G.gro ? "on" : "off");
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    for (int q = 0; q < G.Q; q++) {
        TX[q].q = q;
        for (int i = 0; i < RJ; i++) TX[q].job[i] = aligned_alloc(64, (sizeof(txjob) + 63) / 64 * 64), TX[q].slot[i] = &TX[q].job[i]->h;
        pring_init(&TX[q].r, RJ, TX[q].slot);
        TX[q].r.process = tx_process, TX[q].r.deliver = tx_deliver, TX[q].r.user = &TX[q];
    }
    for (int s = 0; s < G.P; s++) {
        RX[s].s = s;
        for (int i = 0; i < RJ; i++) {
            RX[s].job[i] = aligned_alloc(64, (sizeof(rxjob) + 63) / 64 * 64), RX[s].slot[i] = &RX[s].job[i]->h;
            RX[s].job[i]->s = s;
        }
        pring_init(&RX[s].r, RJ, RX[s].slot);
        RX[s].r.process = rx_process, RX[s].r.deliver = rx_deliver, RX[s].r.user = &RX[s];
    }
    if (G.C) ppool_start(&G.pool, G.C, &g_pool_stop);
    pthread_t wt[MAXN], tt[MAXN], rt[MAXN];
    for (int w = 0; w < G.W; w++) pq_init(&G.wq[w], 8192), pthread_create(&wt[w], NULL, writer_thread, (void *)(intptr_t)w);
    for (int q = 0; q < G.Q; q++) pthread_create(&tt[q], NULL, tx_thread, &TX[q]);
    for (int s = 0; s < G.P; s++) pthread_create(&rt[s], NULL, rx_thread, &RX[s]);
    for (int q = 0; q < G.Q; q++) pthread_join(tt[q], NULL);
    for (int s = 0; s < G.P; s++) pthread_join(rt[s], NULL);
    g_pool_stop = 1;
    for (int i = 0; i < G.C; i++) pthread_join(G.pool.th[i], NULL);
    g_writer_stop = 1;
    for (int w = 0; w < G.W; w++) pthread_join(wt[w], NULL);
    uint64_t tpk = 0, tby = 0, tdr = 0, trd = 0, rpk = 0, rby = 0, rbad = 0, rmsg = 0, rwr = 0, st = 0;
    for (int q = 0; q < G.Q; q++) tpk += TX[q].pk, tby += TX[q].by, tdr += TX[q].drop, trd += TX[q].reads, st += TX[q].r.stall;
    for (int s = 0; s < G.P; s++) rpk += RX[s].pk, rby += RX[s].by, rbad += RX[s].bad, rmsg += RX[s].msgs, rwr += RX[s].writes, st += RX[s].r.stall;
    fprintf(stderr, "axis-mt: tx %llu pkts %llu B (drop %llu, tun reads %llu) | rx %llu pkts %llu B (rejected %llu, udp msgs %llu, tun writes %llu) | ring stalls %llu\n",
            (unsigned long long)tpk, (unsigned long long)tby, (unsigned long long)tdr, (unsigned long long)trd, (unsigned long long)rpk,
            (unsigned long long)rby, (unsigned long long)rbad, (unsigned long long)rmsg, (unsigned long long)rwr, (unsigned long long)st);
    for (int s = 0; s < G.P; s++) fprintf(stderr, "  socket %d: rx %llu pkts\n", s, (unsigned long long)RX[s].pk);
    axis_keypair_wipe(&G.kp);
    return 0;
}
