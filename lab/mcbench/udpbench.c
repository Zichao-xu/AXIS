// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// udpbench (E012): kernel + socket receive ceiling for P outer UDP 5-tuples, R reader
// threads per socket. Answers "how far can one 5-tuple go, whatever userspace does".
//
//   udpbench recv -l PORT [-P socks] [-R readers/sock] [-g] [-t secs]
//   udpbench send -d IP -l PORT [-P srcports] [-S threads] [-g] [-s size] [-t secs]
// recv: P sockets in one SO_REUSEPORT group, steered by cBPF on (UDP src port % P).
// send: S threads blast datagrams of `size` bytes from P source ports (base % P == 0),
//       thread i on source port i % P; -g uses UDP GSO (44 segments per message).
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <linux/filter.h>
#include <netinet/in.h>
#include <netinet/udp.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifndef UDP_SEGMENT
#define UDP_SEGMENT 103
#endif
#ifndef UDP_GRO
#define UDP_GRO 104
#endif

static int P = 1, R = 1, S = 1, gro = 0, secs = 10, size = 1452, port = 0;
static const char *dst;
static _Atomic uint64_t g_bytes, g_dgrams;
static volatile int g_stop;
static int socks[64];

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

// system-wide busy CPU (cores) between two samples: user+nice+sys+irq+softirq
static void cpu_sample(unsigned long long *busy, unsigned long long *total) {
    FILE *f = fopen("/proc/stat", "r");
    unsigned long long v[10] = {0};
    if (f && fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 8) {
        *busy = v[0] + v[1] + v[2] + v[5] + v[6] + v[7];
        *total = *busy + v[3] + v[4];
    }
    if (f) fclose(f);
}

static void *reader(void *arg) {
    int fd = socks[(long)arg / R];
    enum { M = 64 };
    size_t msz = gro ? 65536 : 2048;
    uint8_t *pool = malloc(M * msz);
    struct mmsghdr mh[M];
    struct iovec iv[M];
    union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr a; } cm[M];
    while (!g_stop) {
        for (int i = 0; i < M; i++) {
            iv[i] = (struct iovec){pool + i * msz, msz};
            mh[i] = (struct mmsghdr){.msg_hdr = {.msg_iov = &iv[i], .msg_iovlen = 1, .msg_control = cm[i].buf, .msg_controllen = sizeof cm[i].buf}};
        }
        struct timespec to = {0, 200000000};
        int r = recvmmsg(fd, mh, M, MSG_WAITFORONE, &to);
        if (r <= 0) continue;
        uint64_t b = 0, d = 0;
        for (int i = 0; i < r; i++) {
            size_t len = mh[i].msg_len, seg = len;
            for (struct cmsghdr *h = CMSG_FIRSTHDR(&mh[i].msg_hdr); h; h = CMSG_NXTHDR(&mh[i].msg_hdr, h))
                if (h->cmsg_level == SOL_UDP && h->cmsg_type == UDP_GRO) { int g; memcpy(&g, CMSG_DATA(h), sizeof g); if (g > 0) seg = (size_t)g; }
            b += len;
            d += seg ? (len + seg - 1) / seg : 1;
        }
        atomic_fetch_add_explicit(&g_bytes, b, memory_order_relaxed);
        atomic_fetch_add_explicit(&g_dgrams, d, memory_order_relaxed);
    }
    return NULL;
}

static void *sender(void *arg) {
    long id = (long)arg;
    int fd = socks[id % P];
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    inet_pton(AF_INET, dst, &to.sin_addr);
    enum { M = 16, SEG = 44 };
    int per = gro ? SEG : 1;
    uint8_t *buf = calloc(1, (size_t)size * SEG);
    struct mmsghdr mh[M];
    struct iovec iv[M];
    union { char buf[CMSG_SPACE(sizeof(uint16_t))]; struct cmsghdr a; } cm[M];
    for (int i = 0; i < M; i++) {
        iv[i] = (struct iovec){buf, (size_t)size * per};
        mh[i] = (struct mmsghdr){.msg_hdr = {.msg_name = &to, .msg_namelen = sizeof to, .msg_iov = &iv[i], .msg_iovlen = 1}};
        if (gro) {
            mh[i].msg_hdr.msg_control = cm[i].buf;
            mh[i].msg_hdr.msg_controllen = sizeof cm[i].buf;
            struct cmsghdr *h = CMSG_FIRSTHDR(&mh[i].msg_hdr);
            h->cmsg_level = SOL_UDP, h->cmsg_type = UDP_SEGMENT, h->cmsg_len = CMSG_LEN(sizeof(uint16_t));
            uint16_t s = (uint16_t)size;
            memcpy(CMSG_DATA(h), &s, 2);
        }
    }
    uint64_t sent = 0;
    while (!g_stop) {
        int w = sendmmsg(fd, mh, M, 0);
        if (w > 0) sent += (uint64_t)w * (uint64_t)per;
    }
    atomic_fetch_add(&g_dgrams, sent);
    return NULL;
}

static int mksock(int bindport, int reuse) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0), one = 1, big = 64 << 20;
    if (reuse) setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
    if (setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &big, sizeof big)) setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    if (setsockopt(fd, SOL_SOCKET, SO_SNDBUFFORCE, &big, sizeof big)) setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)bindport)};
    if (bind(fd, (struct sockaddr *)&a, sizeof a)) { perror("bind"); exit(1); }
    return fd;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    int send = !strcmp(argv[1], "send"), opt;
    optind = 2;
    while ((opt = getopt(argc, argv, "l:P:R:S:gs:t:d:")) != -1) {
        if (opt == 'l') port = atoi(optarg);
        else if (opt == 'P') P = atoi(optarg);
        else if (opt == 'R') R = atoi(optarg);
        else if (opt == 'S') S = atoi(optarg);
        else if (opt == 'g') gro = 1;
        else if (opt == 's') size = atoi(optarg);
        else if (opt == 't') secs = atoi(optarg);
        else if (opt == 'd') dst = optarg;
    }
    int nthr = send ? S : P * R;
    pthread_t th[256];
    if (send) {
        int base = 0;
        for (int tries = 0; tries < 100 && !base; tries++) {
            int b = (20000 + rand() % 30000) / P * P, ok = 1;
            for (int i = 0; i < P && ok; i++) {
                int fd = socket(AF_INET, SOCK_DGRAM, 0);
                struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)(b + i))};
                if (bind(fd, (struct sockaddr *)&a, sizeof a)) ok = 0;
                close(fd);
            }
            if (ok) base = b;
        }
        for (int i = 0; i < P; i++) socks[i] = mksock(base + i, 0);
        for (long i = 0; i < S; i++) pthread_create(&th[i], NULL, sender, (void *)i);
        sleep((unsigned)secs);
        g_stop = 1;
        for (int i = 0; i < S; i++) pthread_join(th[i], NULL);
        printf("send P=%d S=%d gso=%d size=%d: %.2f Mdgram/s offered\n", P, S, gro, size, g_dgrams / 1e6 / secs);
        return 0;
    }
    for (int i = 0; i < P; i++) {
        socks[i] = mksock(port, 1);
        int one = 1;
        if (gro) setsockopt(socks[i], SOL_UDP, UDP_GRO, &one, sizeof one);
    }
    if (P > 1) {
        struct sock_filter code[] = {
            {BPF_LD | BPF_H | BPF_ABS, 0, 0, (uint32_t)(SKF_NET_OFF + 20)}, // UDP source port (IPv4, IHL 5)
            {BPF_ALU | BPF_MOD | BPF_K, 0, 0, (uint32_t)P},
            {BPF_RET | BPF_A, 0, 0, 0},
        };
        struct sock_fprog prog = {3, code};
        if (setsockopt(socks[0], SOL_SOCKET, SO_ATTACH_REUSEPORT_CBPF, &prog, sizeof prog)) perror("SO_ATTACH_REUSEPORT_CBPF");
    }
    for (long i = 0; i < nthr; i++) pthread_create(&th[i], NULL, reader, (void *)i);
    // wait for traffic, skip 1 s of warm-up, then measure
    while (!atomic_load(&g_bytes)) usleep(10000);
    sleep(1);
    unsigned long long b0, t0, b1, t1;
    uint64_t by0 = atomic_load(&g_bytes), d0 = atomic_load(&g_dgrams);
    cpu_sample(&b0, &t0);
    double s0 = now();
    sleep((unsigned)(secs - 2 > 1 ? secs - 2 : 1));
    double s1 = now();
    uint64_t by1 = atomic_load(&g_bytes), d1 = atomic_load(&g_dgrams);
    cpu_sample(&b1, &t1);
    long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    double dt = s1 - s0, gbps = (by1 - by0) * 8 / dt / 1e9, mpps = (d1 - d0) / dt / 1e6;
    double cores = t1 > t0 ? (double)(b1 - b0) / (t1 - t0) * ncpu : 0;
    printf("recv P=%d R=%d gro=%d: %.2f Gb/s %.3f Mdgram/s, system busy %.2f cores\n", P, R, gro, gbps, mpps, cores);
    fflush(stdout);
    g_stop = 1;
    _exit(0);
}
