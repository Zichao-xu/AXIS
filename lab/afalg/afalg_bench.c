// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// afalg_bench: AES-256-GCM through the Linux kernel crypto API (AF_ALG), choosing the
// implementation by driver name, e.g. "safexcel-gcm-aes" (EIP-197 engine) vs
// "gcm-aes-ce" (ARMv8 Crypto Extensions in kernel). Experimental (E008).
//
// Reports wall throughput and process CPU time per operation, so that "offloaded"
// can be told apart from "just as busy, but in the kernel".
//
// usage: afalg_bench -n driver -s size [-t threads] [-d secs] [-k]   (-k: cross-check drivers)

#define _GNU_SOURCE
#include <linux/if_alg.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#ifndef SOL_ALG
#define SOL_ALG 279
#endif
#define AAD 16
#define TAG 16

static const char *g_drv = "gcm(aes)";
static int g_size = 1420, g_threads = 1;
static double g_secs = 2;
static _Atomic int g_stop;
static uint8_t g_key[32];

static void die(const char *m) { perror(m); exit(1); }
// system-wide busy jiffies (all CPUs): catches IRQ/softirq/kthread work done on our behalf
static double sys_busy(void) {
    FILE *f = fopen("/proc/stat", "r");
    unsigned long long v[10] = {0};
    if (!f || fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) != 8) return 0;
    fclose(f);
    return (double)(v[0] + v[1] + v[2] + v[5] + v[6] + v[7]) / sysconf(_SC_CLK_TCK);
}
static double now(int clk) {
    struct timespec t;
    clock_gettime(clk, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static int open_tfm(const char *drv) {
    int s = socket(AF_ALG, SOCK_SEQPACKET, 0);
    if (s < 0) die("socket(AF_ALG)");
    struct sockaddr_alg sa = {.salg_family = AF_ALG};
    strcpy((char *)sa.salg_type, "aead");
    strncpy((char *)sa.salg_name, drv, sizeof sa.salg_name - 1);
    if (bind(s, (struct sockaddr *)&sa, sizeof sa)) die(drv);
    if (setsockopt(s, SOL_ALG, ALG_SET_KEY, g_key, 32)) die("ALG_SET_KEY");
    if (setsockopt(s, SOL_ALG, ALG_SET_AEAD_AUTHSIZE, NULL, TAG)) die("ALG_SET_AEAD_AUTHSIZE");
    int op = accept(s, NULL, 0);
    if (op < 0) die("accept");
    return op;
}

// encrypt aad||pt -> aad||ct||tag
static int seal(int op, const uint8_t *in, size_t len, uint8_t *out, uint64_t ctr) {
    char cbuf[CMSG_SPACE(4) + CMSG_SPACE(sizeof(struct af_alg_iv) + 12) + CMSG_SPACE(4)] = {0};
    struct msghdr msg = {.msg_control = cbuf, .msg_controllen = sizeof cbuf};
    struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
    c->cmsg_level = SOL_ALG, c->cmsg_type = ALG_SET_OP, c->cmsg_len = CMSG_LEN(4);
    *(uint32_t *)CMSG_DATA(c) = ALG_OP_ENCRYPT;
    c = CMSG_NXTHDR(&msg, c);
    c->cmsg_level = SOL_ALG, c->cmsg_type = ALG_SET_IV, c->cmsg_len = CMSG_LEN(sizeof(struct af_alg_iv) + 12);
    struct af_alg_iv *iv = (void *)CMSG_DATA(c);
    iv->ivlen = 12;
    memset(iv->iv, 0, 4);
    memcpy(iv->iv + 4, &ctr, 8);
    c = CMSG_NXTHDR(&msg, c);
    c->cmsg_level = SOL_ALG, c->cmsg_type = ALG_SET_AEAD_ASSOCLEN, c->cmsg_len = CMSG_LEN(4);
    *(uint32_t *)CMSG_DATA(c) = AAD;
    struct iovec v = {.iov_base = (void *)in, .iov_len = AAD + len};
    msg.msg_iov = &v, msg.msg_iovlen = 1;
    if (sendmsg(op, &msg, 0) != (ssize_t)(AAD + len)) return -1;
    return read(op, out, AAD + len + TAG) == (ssize_t)(AAD + len + TAG) ? 0 : -1;
}

typedef struct { uint64_t ops, fails; } wres;

static void *worker(void *arg) {
    wres *r = arg;
    int op = open_tfm(g_drv);
    uint8_t *in = aligned_alloc(64, 70000), *out = aligned_alloc(64, 70000);
    memset(in, 0x5a, 70000);
    uint64_t ctr = (uint64_t)(uintptr_t)r << 20;
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        if (seal(op, in, g_size, out, ctr++)) r->fails++;
        r->ops++;
    }
    close(op);
    return NULL;
}

int main(int argc, char **argv) {
    int opt, check = 0;
    while ((opt = getopt(argc, argv, "n:s:t:d:k")) != -1) {
        if (opt == 'n') g_drv = optarg;
        else if (opt == 's') g_size = atoi(optarg);
        else if (opt == 't') g_threads = atoi(optarg);
        else if (opt == 'd') g_secs = atof(optarg);
        else if (opt == 'k') check = 1;
    }
    if (g_size < 0 || g_size > 65536 || g_threads < 1 || g_threads > 64) { fprintf(stderr, "bad args\n"); return 2; }
    for (int i = 0; i < 32; i++) g_key[i] = (uint8_t)(i * 7 + 1);

    if (check) { // same input through both drivers must give identical output
        static uint8_t in[70000], a[70000], b[70000];
        int x = open_tfm("safexcel-gcm-aes"), y = open_tfm("gcm-aes-ce");
        for (int len = 0; len <= 4096; len += (len < 64 ? 1 : 61)) {
            for (int i = 0; i < AAD + len; i++) in[i] = (uint8_t)(i * 13 + len);
            if (seal(x, in, len, a, len) || seal(y, in, len, b, len)) { fprintf(stderr, "op failed len %d\n", len); return 1; }
            if (memcmp(a, b, AAD + len + TAG)) { fprintf(stderr, "MISMATCH len %d\n", len); return 1; }
        }
        printf("cross-check: safexcel-gcm-aes == gcm-aes-ce for 0..4096 bytes\n");
        return 0;
    }

    pthread_t th[64];
    wres rs[64] = {0};
    double b0 = sys_busy(), t0 = now(CLOCK_MONOTONIC);
    for (int i = 0; i < g_threads; i++) pthread_create(&th[i], NULL, worker, &rs[i]);
    struct timespec ts = {(time_t)g_secs, (long)((g_secs - (time_t)g_secs) * 1e9)};
    nanosleep(&ts, NULL);
    atomic_store(&g_stop, 1);
    uint64_t ops = 0, fails = 0;
    for (int i = 0; i < g_threads; i++) pthread_join(th[i], NULL), ops += rs[i].ops, fails += rs[i].fails;
    double dt = now(CLOCK_MONOTONIC) - t0, sysb = sys_busy() - b0;
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    double cpu = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec * 1e-6 + ru.ru_stime.tv_sec + ru.ru_stime.tv_usec * 1e-6;
    // driver,size,threads,secs,kops,Gbps,us_per_op_wall,proc_cpu_us_per_op,proc_cores,sys_cores_busy,fails
    printf("%s,%d,%d,%.2f,%.1f,%.3f,%.2f,%.2f,%.2f,%.2f,%llu\n", g_drv, g_size, g_threads, dt, ops / dt / 1e3,
           ops * (double)g_size * 8 / dt / 1e9, dt * 1e6 * g_threads / ops, cpu * 1e6 / ops, cpu / dt, sysb / dt,
           (unsigned long long)fails);
    return 0;
}
