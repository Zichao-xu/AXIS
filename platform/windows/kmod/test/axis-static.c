// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// axis-static: a Linux AXIS peer with static session keys, for measuring the kernel data paths
// (D009, D010) without the handshake. Core dataplane.c and AEAD; TUN on one side, UDP on the
// other; a send thread and a two-stage receive (socket, then open and TUN), batched with recvmmsg / sendmmsg, TUN TSO / GRO through the core's
// offload.c as axis does (E011). Test tool, not for deployment.
//   axis-static -l PORT -t TXKEY -r RXKEY -i LOCAL_INDEX -j REMOTE_INDEX -e PEER_IP:PORT -a LOCAL_IP -p PEER_IP
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <fcntl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "axis/dataplane.h"
#include "axis/offload.h"

#define BATCH 64
#define SEGS 96 // segments per send batch: a 64 KB TSO read is 47 at MTU 1420
#include <sys/uio.h>
#define MTU 1420

static axis_keypair kp;
static int tun, sock;
static struct sockaddr_in peer;
static volatile unsigned long long txp, rxp, rxbad;

static int hex(const char *s, uint8_t *o) {
    if (strlen(s) != 64) return -1;
    for (int i = 0; i < 32; i++) if (sscanf(s + 2 * i, "%2hhx", &o[i]) != 1) return -1;
    return 0;
}

static void *tx_loop(void *arg) {
    (void)arg;
    static uint8_t big[65536 + AXIS_VNET_HDR_LEN], seg[SEGS][MTU + AXIS_OVERHEAD + 64];
    uint8_t *outs[SEGS];
    uint32_t lens[SEGS];
    axis_buf b[SEGS];
    struct mmsghdr m[SEGS];
    struct iovec iov[SEGS];
    axis_aead aead;
    axis_aead_copy(&aead, &kp.tx);
    for (int i = 0; i < SEGS; i++) outs[i] = seg[i] + AXIS_HDR_LEN;
    for (;;) {
        size_t n = 0;
        int first = 1;
        while (SEGS - n >= 48) { // room for one more 64 KB read
            if (!first) {
                struct pollfd pf = { .fd = tun, .events = POLLIN };
                if (poll(&pf, 1, 0) <= 0) break;
            }
            first = 0;
            ssize_t r = read(tun, big, sizeof big);
            if (r <= AXIS_VNET_HDR_LEN) break;
            axis_vnet_hdr vh;
            memcpy(&vh, big, sizeof vh);
            int k = axis_gso_split(&vh, big + AXIS_VNET_HDR_LEN, (size_t)r - AXIS_VNET_HDR_LEN, outs + n, lens + n, SEGS - n, MTU + 64);
            if (k > 0) n += (size_t)k;
        }
        // lanes follow the inner flow, as the AXIS peers do (Linux module, axis): group by lane,
        // keeping each flow's order, and seal each group on its lane
        size_t cnt[AXIS_LANES] = { 0 }, pos[AXIS_LANES], start[AXIS_LANES];
        uint8_t ln[SEGS];
        for (size_t i = 0; i < n; i++) {
            const uint8_t *ip = outs[i];
            uint32_t h = (uint32_t)(ip[12] | ip[13] << 8 | ip[14] << 16 | (uint32_t)ip[15] << 24) * 0x9E3779B1u ^
                         (uint32_t)(ip[16] | ip[17] << 8 | ip[18] << 16 | (uint32_t)ip[19] << 24) * 0x85EBCA77u ^ ip[9];
            size_t hl = (size_t)(ip[0] & 15) * 4;
            if ((ip[9] == 6 || ip[9] == 17) && lens[i] >= hl + 4)
                h ^= (uint32_t)(ip[hl] | ip[hl + 1] << 8 | ip[hl + 2] << 16 | (uint32_t)ip[hl + 3] << 24) * 0xC2B2AE3Du;
            h ^= h >> 15;
            ln[i] = (uint8_t)(h % AXIS_LANES), cnt[ln[i]]++;
        }
        for (size_t l = 0, a = 0; l < AXIS_LANES; l++) start[l] = pos[l] = a, a += cnt[l];
        for (size_t i = 0; i < n; i++) {
            size_t d = pos[ln[i]]++;
            b[d].data = seg[i], b[d].len = lens[i], b[d].cap = lens[i] + AXIS_OVERHEAD;
        }
        size_t s = 0;
        for (size_t l = 0; l < AXIS_LANES; l++)
            if (cnt[l]) s += axis_seal_batch_on(&kp, &aead, (unsigned)l, b + start[l], cnt[l]);
        for (size_t i = 0; i < s; i++) {
            iov[i].iov_base = b[i].data, iov[i].iov_len = b[i].len;
            memset(&m[i], 0, sizeof m[i]);
            m[i].msg_hdr.msg_iov = &iov[i], m[i].msg_hdr.msg_iovlen = 1;
            m[i].msg_hdr.msg_name = &peer, m[i].msg_hdr.msg_namelen = sizeof peer;
        }
        for (size_t done = 0; done < s;) {
            int k = sendmmsg(sock, m + done, (unsigned)(s - done), 0);
            if (k <= 0) break;
            done += (size_t)k;
        }
        txp += s;
    }
    return NULL;
}

// Receive is two stages, so one CPU is not the limit: rx_loop receives batches into slots, open_loop
// opens, coalesces and writes them to the TUN. Single producer, single consumer rings of slots.
#define SLOTS 32
typedef struct {
    uint8_t buf[BATCH][2048];
    uint32_t len[BATCH];
    struct sockaddr_in from[BATCH];
    int n;
} slot;
static slot slots[SLOTS];
static _Atomic unsigned full_head, full_tail, free_head, free_tail;
static int full_q[SLOTS], free_q[SLOTS];

static void *rx_loop(void *arg) {
    (void)arg;
    struct mmsghdr m[BATCH];
    struct iovec iov[BATCH];
    for (;;) {
        while (free_head == free_tail) sched_yield(); // wait for a free slot
        slot *sl = &slots[free_q[free_tail % SLOTS]];
        int id = free_q[free_tail % SLOTS];
        for (int i = 0; i < BATCH; i++) {
            iov[i].iov_base = sl->buf[i], iov[i].iov_len = sizeof sl->buf[i];
            memset(&m[i], 0, sizeof m[i]);
            m[i].msg_hdr.msg_iov = &iov[i], m[i].msg_hdr.msg_iovlen = 1;
            m[i].msg_hdr.msg_name = &sl->from[i], m[i].msg_hdr.msg_namelen = sizeof sl->from[i];
        }
        int n = recvmmsg(sock, m, BATCH, MSG_WAITFORONE, NULL);
        if (n <= 0) continue;
        for (int i = 0; i < n; i++) sl->len[i] = m[i].msg_len;
        sl->n = n;
        free_tail++;
        full_q[full_head % SLOTS] = id;
        full_head++;
    }
    return NULL;
}

static void *open_loop(void *arg) {
    (void)arg;
    axis_aead aead;
    axis_aead_copy(&aead, &kp.rx);
    for (;;) {
        while (full_head == full_tail) sched_yield();
        int id = full_q[full_tail % SLOTS];
        slot *sl = &slots[id];
        axis_buf b[BATCH];
        uint8_t st[BATCH];
        int k = 0, from_of[BATCH];
        for (int i = 0; i < sl->n; i++)
            if (sl->len[i] >= AXIS_OVERHEAD && sl->buf[i][0] == AXIS_MSG_DATA)
                b[k].data = sl->buf[i], b[k].len = sl->len[i], b[k].cap = sl->len[i], from_of[k++] = i;
        axis_open_batch_on(&kp, &aead, b, (size_t)k, st);
        uint8_t *pk[BATCH];
        uint32_t pl[BATCH];
        int np = 0;
        for (int i = 0; i < k; i++) {
            if (st[i] != AXIS_OK || b[i].len == 0) { rxbad += st[i] != AXIS_OK; continue; }
            if (b[i].data[15] == 0) peer.sin_addr = sl->from[from_of[i]].sin_addr, peer.sin_port = sl->from[from_of[i]].sin_port; // lane 0
            pk[np] = b[i].data + AXIS_HDR_LEN, pl[np++] = b[i].len;
        }
        axis_gro_group grp[BATCH];
        uint16_t next[BATCH];
        size_t ng = axis_gro(pk, pl, (size_t)np, 0, grp, next); // coalesced TCP: one TUN write per run
        for (size_t g = 0; g < ng; g++) {
            struct iovec wv[BATCH + 2];
            int w = 0;
            wv[w++] = (struct iovec){ &grp[g].vh, AXIS_VNET_HDR_LEN };
            wv[w++] = (struct iovec){ pk[grp[g].head], pl[grp[g].head] };
            for (uint16_t x = next[grp[g].head]; x != AXIS_GRO_END; x = next[x])
                wv[w++] = (struct iovec){ pk[x] + grp[g].hdrlen, pl[x] - grp[g].hdrlen };
            if (writev(tun, wv, w) > 0) rxp += grp[g].count;
        }
        full_tail++;
        free_q[free_head % SLOTS] = id;
        free_head++;
    }
    return NULL;
}

int main(int argc, char **argv) {
    uint8_t tk[32], rk[32];
    int port = 0, opt;
    unsigned li = 0, ri = 0;
    const char *ep = NULL, *la = NULL, *pa = NULL;
    while ((opt = getopt(argc, argv, "l:t:r:i:j:e:a:p:")) != -1) {
        if (opt == 'l') port = atoi(optarg);
        else if (opt == 't' && hex(optarg, tk)) return fprintf(stderr, "bad -t\n"), 2;
        else if (opt == 'r' && hex(optarg, rk)) return fprintf(stderr, "bad -r\n"), 2;
        else if (opt == 'i') li = (unsigned)strtoul(optarg, NULL, 0);
        else if (opt == 'j') ri = (unsigned)strtoul(optarg, NULL, 0);
        else if (opt == 'e') ep = optarg;
        else if (opt == 'a') la = optarg;
        else if (opt == 'p') pa = optarg;
    }
    if (!port || !ep || !la || !pa) return fprintf(stderr, "usage: -l PORT -t TX -r RX -i LIDX -j RIDX -e IP:PORT -a LOCAL -p PEER\n"), 2;
    if (axis_keypair_init(&kp, tk, rk, li, ri, 0)) return fprintf(stderr, "no AEAD on this CPU\n"), 1;
    memset(tk, 0, sizeof tk), memset(rk, 0, sizeof rk);
    char h[64];
    snprintf(h, sizeof h, "%s", ep);
    char *c = strrchr(h, ':');
    if (!c) return 2;
    *c = 0;
    peer.sin_family = AF_INET, peer.sin_port = htons((uint16_t)atoi(c + 1));
    inet_pton(AF_INET, h, &peer.sin_addr);
    struct ifreq ifr = { 0 };
    tun = open("/dev/net/tun", O_RDWR);
    ifr.ifr_flags = IFF_TUN | IFF_NO_PI | IFF_VNET_HDR;
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "axs0");
    if (tun < 0 || ioctl(tun, TUNSETIFF, &ifr) < 0) return perror("tun"), 1;
    if (ioctl(tun, TUNSETOFFLOAD, TUN_F_CSUM | TUN_F_TSO4 | TUN_F_TSO6) < 0) return perror("TUNSETOFFLOAD"), 1;
    char cmd[256];
    snprintf(cmd, sizeof cmd, "ip addr add %s peer %s dev axs0 && ip link set axs0 mtu %d up", la, pa, MTU);
    if (system(cmd)) return 1;
    sock = socket(AF_INET, SOCK_DGRAM, 0);
    int big = 8 << 20;
    setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    setsockopt(sock, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    if (bind(sock, (struct sockaddr *)&a, sizeof a)) return perror("bind"), 1;
    fprintf(stderr, "axis-static: aead %s, udp :%d, peer %s, tun axs0 %s -> %s\n", axis_aead_impl(), port, ep, la, pa);
    for (int i = 0; i < SLOTS; i++) free_q[i] = i;
    free_head = SLOTS;
    pthread_t t1, t2, t3;
    pthread_create(&t1, NULL, tx_loop, NULL);
    pthread_create(&t2, NULL, rx_loop, NULL);
    pthread_create(&t3, NULL, open_loop, NULL);
    for (;;) {
        sleep(10);
        fprintf(stderr, "axis-static: tx %llu rx %llu rx_bad %llu\n", txp, rxp, rxbad);
    }
}
