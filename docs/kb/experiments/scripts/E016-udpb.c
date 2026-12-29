// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// udpb: inner UDP load for the USO A/B.
//   udpb send DST_IP PORT SIZE PPS SECONDS FLOWS   (SIZE = IP packet length; PPS 0 = unlimited)
//   udpb sink PORT SECONDS                          (prints received packets per second)
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

int main(int argc, char **argv) {
    if (argc >= 4 && !strcmp(argv[1], "sink")) {
        int port = atoi(argv[2]); double secs = atof(argv[3]);
        int s = socket(AF_INET, SOCK_DGRAM, 0), big = 16 << 20;
        setsockopt(s, SOL_SOCKET, SO_RCVBUFFORCE, &big, sizeof big);
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port)};
        if (bind(s, (void *)&a, sizeof a)) { perror("bind"); return 1; }
        struct timeval tv = {0, 200000}; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        static char buf[64][2048]; struct mmsghdr mh[64]; struct iovec iv[64];
        for (int i = 0; i < 64; i++) iv[i] = (struct iovec){buf[i], 2048}, mh[i] = (struct mmsghdr){.msg_hdr = {.msg_iov = &iv[i], .msg_iovlen = 1}};
        long tot = 0, first = -1; double t0 = 0, t1 = 0, end = now() + secs;
        while (now() < end) {
            int n = recvmmsg(s, mh, 64, 0, NULL);
            if (n <= 0) continue;
            if (first < 0) first = 0, t0 = now();
            tot += n, t1 = now();
        }
        printf("sink: %ld pkts in %.2f s = %.3f Mpps\n", tot, t1 - t0, t1 > t0 ? tot / (t1 - t0) / 1e6 : 0);
        return 0;
    }
    if (argc < 8 || strcmp(argv[1], "send")) { fprintf(stderr, "usage\n"); return 2; }
    int port = atoi(argv[3]), size = atoi(argv[4]), flows = atoi(argv[7]); double pps = atof(argv[5]), secs = atof(argv[6]);
    int s[16];
    struct sockaddr_in d = {.sin_family = AF_INET, .sin_port = htons(port)};
    inet_pton(AF_INET, argv[2], &d.sin_addr);
    for (int f = 0; f < flows; f++) { s[f] = socket(AF_INET, SOCK_DGRAM, 0); if (connect(s[f], (void *)&d, sizeof d)) { perror("connect"); return 1; } }
    static char buf[2048]; int pay = size - 28;
    struct mmsghdr mh[32]; struct iovec iv = {buf, pay};
    for (int i = 0; i < 32; i++) mh[i] = (struct mmsghdr){.msg_hdr = {.msg_iov = &iv, .msg_iovlen = 1}};
    static char gbuf[64 * 2048]; struct iovec giv = {gbuf, 0};
    if (getenv("GSO")) { // one sendmsg = 32 datagrams via UDP GSO (exercises TUN USO reads)
        int g = pay;
        for (int f = 0; f < flows; f++) if (setsockopt(s[f], 17, 103, &g, sizeof g)) { perror("UDP_SEGMENT"); return 1; }
        giv.iov_len = (size_t)pay * 32;
        for (int i = 0; i < 32; i++) mh[i].msg_hdr.msg_iov = &giv;
    }
    long per = getenv("GSO") ? 32 : 1;
    long sent = 0; double t0 = now(), end = t0 + secs;
    for (int f = 0;; f = (f + 1) % flows) {
        double t = now();
        if (t >= end) break;
        if (pps > 0 && sent >= (t - t0) * pps) continue;
        int n = sendmmsg(s[f], mh, 32, 0);
        if (n > 0) sent += n * per;
    }
    printf("send: %ld pkts in %.2f s = %.3f Mpps offered\n", sent, now() - t0, sent / (now() - t0) / 1e6);
    return 0;
}
