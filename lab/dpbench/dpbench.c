// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// dpbench: AXIS data-plane pipeline micro-benchmark (experimental, disposable).
//
// Measures the cost structure of a WireGuard-like transport data path:
//   header(16B: type,idx,counter) || AEAD(payload) || tag(16B)
// over several AEADs, batch sizes and thread counts, so that the design of the
// pipeline (batching, nonce assignment, parallelism, replay window) is decided
// by measurement rather than preference.
//
// Modes:
//   seal    workers grab a nonce range with one atomic fetch_add per batch,
//           then encrypt the batch in place (WG-style: only nonce assignment is serial).
//   open    workers decrypt+verify a pre-sealed batch in place (re-seal not needed:
//           we decrypt into a scratch buffer so the ciphertext stays valid).
//   replay  cost of the RFC 6479-style sliding window: per-packet lock vs
//           one lock per batch, with T threads contending on one session.
//
// Build: see Makefile. Output: one CSV line per run.

#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <openssl/evp.h>
#include "aegis.h"
#include "aegis256.h"
#include "aegis256x2.h"
#include "aegis256x4.h"
#include "own_gcm.h"
#include "ilv_gcm.h"
#include "osslk_gcm.h"

#define HDR 16
#define TAG 16
#define MAXPKT 9216

enum alg { A_AESGCM, A_CHACHA, A_AEGIS256, A_AEGIS256X2, A_AEGIS256X4, A_OWNGCM, A_ILVGCM, A_OSSLK4, A_OSSLK8, N_ALGS };
static const char *alg_names[] = {"aes256gcm", "chacha20poly1305", "aegis256", "aegis256x2", "aegis256x4", "aes256gcm-own", "aes256gcm-ilv", "aes256gcm-osslk4", "aes256gcm-osslk8"};

static enum alg g_alg = A_AESGCM;
static int g_size = 1420, g_batch = 32, g_threads = 1;
static double g_secs = 2.0;
static const char *g_mode = "seal";
static uint8_t g_key[32];

static _Atomic uint64_t g_counter;
static _Atomic int g_stop;

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static void die(const char *m) { fprintf(stderr, "dpbench: %s\n", m); exit(1); }

// ---------- AEAD wrapper: key set once per context, per-packet nonce only ----------

typedef struct {
    EVP_CIPHER_CTX *ectx, *dctx;
#if defined(__aarch64__)
    own_gcm_key own;
    ilv_gcm_key ilv;
#endif
#if defined(__aarch64__) && (defined(__APPLE__) || defined(OSSLK_ASM))
    osslk_key ok;
#endif
} aead_ctx;

static void aead_init(aead_ctx *a) {
    if (g_alg == A_AESGCM || g_alg == A_CHACHA) {
        const EVP_CIPHER *c = g_alg == A_AESGCM ? EVP_aes_256_gcm() : EVP_chacha20_poly1305();
        a->ectx = EVP_CIPHER_CTX_new();
        a->dctx = EVP_CIPHER_CTX_new();
        if (!EVP_EncryptInit_ex(a->ectx, c, NULL, g_key, NULL)) die("enc init");
        if (!EVP_DecryptInit_ex(a->dctx, c, NULL, g_key, NULL)) die("dec init");
    }
#if defined(__aarch64__)
    if (g_alg == A_OWNGCM) own_gcm_init(&a->own, g_key);
    if (g_alg == A_ILVGCM) ilv_gcm_init(&a->ilv, g_key);
#endif
#if defined(__aarch64__) && (defined(__APPLE__) || defined(OSSLK_ASM))
    if (g_alg == A_OSSLK4 || g_alg == A_OSSLK8) osslk_init(&a->ok, g_key, g_alg == A_OSSLK8);
#else
    if (g_alg == A_OSSLK4 || g_alg == A_OSSLK8) die("osslk variants need AArch64 (macOS libcrypto.a or -DOSSLK_ASM)");
#endif
#if defined(__aarch64__)
#else
    if (g_alg == A_OWNGCM || g_alg == A_ILVGCM) die("aes256gcm-own/-ilv are AArch64-only");
#endif
}

static void nonce12(uint8_t n[12], uint64_t ctr) {
    memset(n, 0, 4);
    memcpy(n + 4, &ctr, 8); // little-endian like WireGuard
}

// seal: p points to header; payload at p+HDR (len bytes), tag written after payload
static void seal(aead_ctx *a, uint8_t *p, size_t len, uint64_t ctr) {
    uint32_t type = 4, idx = 0x11223344;
    memcpy(p, &type, 4);
    memcpy(p + 4, &idx, 4);
    memcpy(p + 8, &ctr, 8);
    uint8_t *pl = p + HDR, *tag = p + HDR + len;
    int outl;
    switch (g_alg) {
    case A_AESGCM:
    case A_CHACHA: {
        uint8_t n[12];
        nonce12(n, ctr);
        EVP_EncryptInit_ex(a->ectx, NULL, NULL, NULL, n);
        EVP_EncryptUpdate(a->ectx, NULL, &outl, p, HDR); // header as AAD
        EVP_EncryptUpdate(a->ectx, pl, &outl, pl, (int)len);
        EVP_EncryptFinal_ex(a->ectx, pl + outl, &outl);
        EVP_CIPHER_CTX_ctrl(a->ectx, EVP_CTRL_AEAD_GET_TAG, TAG, tag);
        break;
    }
#if defined(__aarch64__)
    case A_OWNGCM: {
        uint8_t n[12];
        nonce12(n, ctr);
        own_gcm_seal(&a->own, n, p, HDR, pl, pl, len, tag);
        break;
    }
    case A_ILVGCM: {
        uint8_t n[12];
        nonce12(n, ctr);
        ilv_gcm_seal(&a->ilv, n, p, HDR, pl, pl, len, tag);
        break;
    }
#endif
#if defined(__aarch64__) && (defined(__APPLE__) || defined(OSSLK_ASM))
    case A_OSSLK4:
    case A_OSSLK8: {
        uint8_t n[12];
        nonce12(n, ctr);
        osslk_seal(&a->ok, n, p, pl, pl, len, tag);
        break;
    }
#endif
    case A_AEGIS256: {
        uint8_t n[32] = {0};
        memcpy(n, &ctr, 8);
        aegis256_encrypt_detached(pl, tag, TAG, pl, len, p, HDR, n, g_key);
        break;
    }
    case A_AEGIS256X2: {
        uint8_t n[32] = {0};
        memcpy(n, &ctr, 8);
        aegis256x2_encrypt_detached(pl, tag, TAG, pl, len, p, HDR, n, g_key);
        break;
    }
    case A_AEGIS256X4: {
        uint8_t n[32] = {0};
        memcpy(n, &ctr, 8);
        aegis256x4_encrypt_detached(pl, tag, TAG, pl, len, p, HDR, n, g_key);
        break;
    }
    default: break;
    }
}

// open: decrypt p (sealed) into out; returns 0 on success
static int open_pkt(aead_ctx *a, const uint8_t *p, size_t len, uint8_t *out) {
    uint64_t ctr;
    memcpy(&ctr, p + 8, 8);
    const uint8_t *pl = p + HDR, *tag = p + HDR + len;
    int outl;
    switch (g_alg) {
    case A_AESGCM:
    case A_CHACHA: {
        uint8_t n[12];
        nonce12(n, ctr);
        EVP_DecryptInit_ex(a->dctx, NULL, NULL, NULL, n);
        EVP_DecryptUpdate(a->dctx, NULL, &outl, p, HDR);
        EVP_DecryptUpdate(a->dctx, out, &outl, pl, (int)len);
        EVP_CIPHER_CTX_ctrl(a->dctx, EVP_CTRL_AEAD_SET_TAG, TAG, (void *)tag);
        return EVP_DecryptFinal_ex(a->dctx, out + outl, &outl) > 0 ? 0 : -1;
    }
#if defined(__aarch64__)
    case A_OWNGCM: {
        uint8_t n[12];
        nonce12(n, ctr);
        return own_gcm_open(&a->own, n, p, HDR, out, pl, len, tag);
    }
    case A_ILVGCM: {
        uint8_t n[12];
        nonce12(n, ctr);
        return ilv_gcm_open(&a->ilv, n, p, HDR, out, pl, len, tag);
    }
#endif
#if defined(__aarch64__) && (defined(__APPLE__) || defined(OSSLK_ASM))
    case A_OSSLK4:
    case A_OSSLK8: {
        uint8_t n[12];
        nonce12(n, ctr);
        return osslk_open(&a->ok, n, p, out, pl, len, tag);
    }
#endif
    case A_AEGIS256: {
        uint8_t n[32] = {0};
        memcpy(n, &ctr, 8);
        return aegis256_decrypt_detached(out, pl, len, tag, TAG, p, HDR, n, g_key);
    }
    case A_AEGIS256X2: {
        uint8_t n[32] = {0};
        memcpy(n, &ctr, 8);
        return aegis256x2_decrypt_detached(out, pl, len, tag, TAG, p, HDR, n, g_key);
    }
    case A_AEGIS256X4: {
        uint8_t n[32] = {0};
        memcpy(n, &ctr, 8);
        return aegis256x4_decrypt_detached(out, pl, len, tag, TAG, p, HDR, n, g_key);
    }
    default: break;
    }
    return -1;
}

// ---------- replay window (RFC 6479 style, as in WireGuard's counter.c) ----------

#define WIN_BITS 8192
#define WORD_BITS 64
#define WIN_WORDS (WIN_BITS / WORD_BITS)

typedef struct {
    uint64_t top;
    uint64_t bitmap[WIN_WORDS];
    pthread_mutex_t mu;
} replay_win;

static int replay_check(replay_win *w, uint64_t c) {
    if (c + (WIN_BITS - WORD_BITS) < w->top) return 0; // too old
    uint64_t idx = c / WORD_BITS;
    if (c > w->top) {
        uint64_t cur = w->top / WORD_BITS, diff = idx - cur;
        if (diff > WIN_WORDS) diff = WIN_WORDS;
        for (uint64_t i = 1; i <= diff; i++) w->bitmap[(cur + i) % WIN_WORDS] = 0;
        w->top = c;
    }
    uint64_t bit = 1ULL << (c % WORD_BITS), *word = &w->bitmap[idx % WIN_WORDS];
    if (*word & bit) return 0;
    *word |= bit;
    return 1;
}

static replay_win g_win;

// ---------- workers ----------

typedef struct {
    int id;
    uint64_t pkts, bytes, fails;
} worker;

static uint8_t *alloc_slab(size_t n) {
    void *p;
    if (posix_memalign(&p, 64, n)) die("oom");
    memset(p, 0xa5, n);
    return p;
}

static void *run_seal(void *arg) {
    worker *w = arg;
    aead_ctx a = {0};
    aead_init(&a);
    size_t stride = (HDR + g_size + TAG + 63) & ~(size_t)63;
    uint8_t *slab = alloc_slab(stride * g_batch);
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        uint64_t base = atomic_fetch_add_explicit(&g_counter, g_batch, memory_order_relaxed);
        for (int i = 0; i < g_batch; i++) seal(&a, slab + i * stride, g_size, base + i);
        w->pkts += g_batch;
    }
    w->bytes = w->pkts * g_size;
    free(slab);
    return NULL;
}

static void *run_open(void *arg) {
    worker *w = arg;
    aead_ctx a = {0};
    aead_init(&a);
    size_t stride = (HDR + g_size + TAG + 63) & ~(size_t)63;
    uint8_t *slab = alloc_slab(stride * g_batch);
    uint8_t *out = alloc_slab(MAXPKT);
    for (int i = 0; i < g_batch; i++) seal(&a, slab + i * stride, g_size, (uint64_t)w->id << 40 | i);
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        for (int i = 0; i < g_batch; i++)
            if (open_pkt(&a, slab + i * stride, g_size, out)) w->fails++;
        w->pkts += g_batch;
    }
    w->bytes = w->pkts * g_size;
    free(slab);
    free(out);
    return NULL;
}

// replay: each thread takes counters from the shared atomic (like packets arriving
// already decrypted, possibly out of order across threads) and checks them against
// the single per-session window. lock granularity = per packet (batch=1) or per batch.
static void *run_replay(void *arg) {
    worker *w = arg;
    while (!atomic_load_explicit(&g_stop, memory_order_relaxed)) {
        uint64_t base = atomic_fetch_add_explicit(&g_counter, g_batch, memory_order_relaxed);
        pthread_mutex_lock(&g_win.mu);
        for (int i = 0; i < g_batch; i++)
            if (!replay_check(&g_win, base + i)) w->fails++;
        pthread_mutex_unlock(&g_win.mu);
        w->pkts += g_batch;
    }
    return NULL;
}

int main(int argc, char **argv) {
    int opt;
    while ((opt = getopt(argc, argv, "a:s:b:t:d:m:")) != -1) {
        switch (opt) {
        case 'a': {
            int ok = 0;
            for (int i = 0; i < N_ALGS; i++)
                if (!strcmp(optarg, alg_names[i])) g_alg = i, ok = 1;
            if (!ok) die("unknown alg");
            break;
        }
        case 's': g_size = atoi(optarg); break;
        case 'b': g_batch = atoi(optarg); break;
        case 't': g_threads = atoi(optarg); break;
        case 'd': g_secs = atof(optarg); break;
        case 'm': g_mode = optarg; break;
        default: die("usage: -a alg -s size -b batch -t threads -d secs -m seal|open|replay");
        }
    }
    if (g_size < 0 || g_size > MAXPKT - HDR - TAG || g_batch <= 0 || g_threads <= 0) die("bad args");
    if (aegis_init() != 0) die("aegis_init");
    for (int i = 0; i < 32; i++) g_key[i] = (uint8_t)(i * 7 + 1);
    pthread_mutex_init(&g_win.mu, NULL);

    // self-check: seal then open must round-trip, and a flipped bit must fail
    {
        aead_ctx a = {0};
        aead_init(&a);
        uint8_t pkt[HDR + 64 + TAG], out[64];
        memset(pkt + HDR, 0x42, 64);
        seal(&a, pkt, 64, 7);
        if (open_pkt(&a, pkt, 64, out) || out[0] != 0x42) die("self-check: roundtrip failed");
        pkt[HDR + 3] ^= 1;
        if (!open_pkt(&a, pkt, 64, out)) die("self-check: forgery accepted");
    }
    // cross-check: aes256gcm-own must be byte-identical to OpenSSL AES-256-GCM
    if (g_alg == A_OWNGCM || g_alg == A_ILVGCM || g_alg == A_OSSLK4 || g_alg == A_OSSLK8) {
        enum alg save = g_alg, mine = g_alg;
        aead_ctx ao = {0}, ae = {0};
        g_alg = mine; aead_init(&ao);
        g_alg = A_AESGCM; aead_init(&ae);
        static uint8_t p1[HDR + 9100 + TAG], p2[HDR + 9100 + TAG], o[9100];
        for (int len = 0; len <= 9100; len += (len < 300 ? 1 : 37)) {
            for (int i = 0; i < len; i++) p1[HDR + i] = p2[HDR + i] = (uint8_t)(i * 31 + len);
            g_alg = mine; seal(&ao, p1, len, 1000 + len);
            g_alg = A_AESGCM; seal(&ae, p2, len, 1000 + len);
            if (memcmp(p1, p2, HDR + len + TAG)) { fprintf(stderr, "len %d\n", len); die("own gcm != openssl"); }
            g_alg = mine;
            if (open_pkt(&ao, p1, len, o)) die("own gcm open failed");
            p1[HDR + len] ^= 0x80;
            if (!open_pkt(&ao, p1, len, o)) die("own gcm accepted bad tag");
        }
        g_alg = save;
        fprintf(stderr, "self-check: %s matches OpenSSL for 0..9100 bytes (seal, open, tamper)\n", alg_names[mine]);
    }

    void *(*fn)(void *) = !strcmp(g_mode, "seal") ? run_seal : !strcmp(g_mode, "open") ? run_open
                        : !strcmp(g_mode, "replay")                    ? run_replay
                                                                       : NULL;
    if (!fn) die("unknown mode");

    pthread_t th[256];
    worker ws[256] = {0};
    if (g_threads > 256) die("too many threads");
    double t0 = now();
    for (int i = 0; i < g_threads; i++) {
        ws[i].id = i;
        pthread_create(&th[i], NULL, fn, &ws[i]);
    }
    struct timespec ts = {(time_t)g_secs, (long)((g_secs - (time_t)g_secs) * 1e9)};
    nanosleep(&ts, NULL);
    atomic_store(&g_stop, 1);
    uint64_t pkts = 0, bytes = 0, fails = 0;
    for (int i = 0; i < g_threads; i++) {
        pthread_join(th[i], NULL);
        pkts += ws[i].pkts, bytes += ws[i].bytes, fails += ws[i].fails;
    }
    double dt = now() - t0;
    // mode,alg,size,batch,threads,secs,Mpps,Gbps(payload),ns_per_pkt_per_thread,fails
    printf("%s,%s,%d,%d,%d,%.2f,%.3f,%.3f,%.1f,%llu\n", g_mode, alg_names[g_alg], g_size, g_batch,
           g_threads, dt, pkts / dt / 1e6, bytes * 8 / dt / 1e9, dt * 1e9 * g_threads / (double)pkts,
           (unsigned long long)fails);
    return 0;
}
