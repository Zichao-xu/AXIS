// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E024. POSIX lab only. Fresh exec for B, real loopback UDP and v3 crypto.
// Only the synthetic endpoint record goes to an anonymous temporary file.
#include "axis/device.h"
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "E024 line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
enum { BODY = 6 + 4, SIZE = BODY + AXIS_HASH_LEN };
typedef struct {
    uint8_t seed[32], remote[32], pair[32], generation[16];
    axis_endpoint configured;
} profile;
typedef struct { uint8_t bytes[SIZE]; } hint;
static uint64_t now(void) {
    struct timespec ts;
    REQUIRE(!clock_gettime(CLOCK_MONOTONIC, &ts));
    return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}
static void tag(const profile *p, const hint *h, uint8_t out[32]) {
    static const char domain[] = "AXIS E024 local IPv4 hint";
    uint8_t ctx[sizeof domain + 32 + 16];
    memcpy(ctx, domain, sizeof domain);
    memcpy(ctx + sizeof domain, p->remote, 32);
    memcpy(ctx + sizeof domain + 32, p->generation, 16);
    axis_hmac(out, p->seed, 32, ctx, sizeof ctx, h->bytes, BODY);
}
static hint encode(const profile *p, const axis_endpoint *e, uint32_t stamp) {
    REQUIRE(e->len == 6);
    hint h;
    memcpy(h.bytes, e->b, 6);
    uint32_t t = htonl(stamp);
    memcpy(h.bytes + 6, &t, 4);
    tag(p, &h, h.bytes + BODY);
    return h;
}
static int load(const profile *p, const hint *h, size_t len, uint32_t t, axis_endpoint *dst) {
    uint8_t mac[32];
    uint32_t stamp;
    if (len != SIZE) return 0;
    tag(p, h, mac);
    if (axis_ct_compare(h->bytes + BODY, mac, 32)) return 0;
    memcpy(&stamp, h->bytes + 6, 4);
    stamp = ntohl(stamp);
    if (stamp > t || t - stamp >= AXIS_REJECT_AFTER_TIME_NS / 1000000000) return 0;
    dst->len = 6;
    memcpy(dst->b, h->bytes, 6);
    return 1;
}
static void controls(profile p, axis_endpoint e) {
    axis_endpoint dst = {0};
    hint h = encode(&p, &e, 1000);
    REQUIRE(load(&p, &h, SIZE, 1179, &dst));
    REQUIRE(!load(&p, &h, SIZE, 1180, &dst) && !load(&p, &h, SIZE, 999, &dst));
    for (int n = 0; n <= SIZE + 1; n++)
        if (n != SIZE) REQUIRE(!load(&p, &h, n, 1000, &dst));
    for (int i = 0; i < SIZE * 8; i++) {
        hint bad = h;
        bad.bytes[i/8] ^= 1 << (i%8);
        REQUIRE(!load(&p, &bad, SIZE, 1000, &dst));
    }
    uint8_t *context[] = {p.seed, p.remote, p.generation};
    for (int i = 0; i < 3; i++) {
        context[i][0] ^= 1;
        REQUIRE(!load(&p, &h, SIZE, 1000, &dst));
        context[i][0] ^= 1;
    }
    // Integrity alone cannot reject an older, still-valid file.
    e.b[5] ^= 1;
    hint newer = encode(&p, &e, 1010);
    REQUIRE(load(&p, &newer, SIZE, 1020, &dst));
    REQUIRE(load(&p, &h, SIZE, 1020, &dst) && memcmp(dst.b, e.b, 6));
    puts("336 bit changes, 43 wrong lengths, 3 context changes rejected; in-window rollback accepted");
    axis_wipe(&p, sizeof p);
}
static axis_endpoint endpoint(struct sockaddr_in a) {
    axis_endpoint e = {.len=6};
    memcpy(e.b, &a.sin_addr, 4);
    memcpy(e.b + 4, &a.sin_port, 2);
    return e;
}
static int bind_local(axis_endpoint *e) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = {.sin_family=AF_INET, .sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    if (e->len) memcpy(&a.sin_port, e->b + 4, 2);
    socklen_t n = sizeof a;
    REQUIRE(fd >= 0 && !bind(fd, (void *)&a, n) && !getsockname(fd, (void *)&a, &n));
    *e = endpoint(a);
    return fd;
}
static void put(int fd, axis_endpoint e, const uint8_t *buf, size_t n) {
    struct sockaddr_in a = {.sin_family=AF_INET, .sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    REQUIRE(e.len == 6 && !memcmp(e.b, &a.sin_addr, 4));
    memcpy(&a.sin_port, e.b + 4, 2);
    REQUIRE(sendto(fd, buf, n, 0, (void *)&a, sizeof a) == (ssize_t)n);
}
typedef struct { axis_device d; axis_dpeer *p; int fd; } node;
static void emit_token(void *arg, const axis_out *o) {
    node *n = arg;
    REQUIRE(o->len == AXIS_OVERHEAD + 18);
    put(n->fd, o->to, o->msg, o->len);
}
static void start(node *n, int fd, const profile *p, const axis_endpoint *ep) {
    n->fd = fd;
    REQUIRE(!axis_device_init(&n->d, p->seed, 1));
    n->p = axis_device_add_peer(&n->d, p->remote, p->pair, ep);
    REQUIRE(n->p && !n->p->cur && !n->p->next && !n->p->prev);
}
static void begin(node *n) {
    axis_out o;
    REQUIRE(!axis_device_tx(&n->d, n->p, now(), &o) && o.len == AXIS_HS1_LEN);
    put(n->fd, o.to, o.msg, o.len);
}
static void payload(node *n, uint8_t value, uint8_t *copy) {
    uint8_t data[AXIS_OVERHEAD+1] = {0};
    axis_out o;
    axis_keypair *k = axis_device_tx(&n->d, n->p, now(), &o);
    REQUIRE(k && !o.len);
    data[AXIS_HDR_LEN] = value;
    axis_buf b = {data, 1, sizeof data};
    REQUIRE(axis_seal_batch(k, &b, 1) == 1);
    axis_keypair_put(k);
    if (copy) memcpy(copy, data, sizeof data);
    put(n->fd, n->p->ep, data, sizeof data);
}
// expected: -1 = stale DATA, 0 = confirmation, positive = test payload
static void take(node *n, int type, int expected, uint8_t *ek) {
    struct pollfd f = {n->fd, POLLIN, 0};
    REQUIRE(poll(&f, 1, 3000) == 1);
    struct sockaddr_in src;
    socklen_t len = sizeof src;
    uint8_t buf[1500], st;
    ssize_t size = recvfrom(n->fd, buf, sizeof buf, 0, (void *)&src, &len);
    REQUIRE(size > 0 && axis_msg_type(buf, size) == type);
    axis_endpoint e = endpoint(src);
    if (type != AXIS_MSG_DATA) {
        axis_out o;
        int rc;
        if (ek) memcpy(ek, buf + 8, AXIS_MLKEM_PK_LEN);
        axis_device_control(&n->d, now(), 0, buf, size, &e, &o, &rc);
        REQUIRE(rc == AXIS_HS_OK && o.len);
        put(n->fd, o.to, o.msg, o.len);
        return;
    }
    uint32_t idx;
    axis_dpeer *p;
    REQUIRE(!axis_peek_index(buf, size, &idx));
    axis_keypair *k = axis_device_rx(&n->d, idx, now(), &p);
    if (expected == -2) { // D008 baseline only
        axis_out o;
        REQUIRE(!k);
        axis_device_unknown(&n->d, idx, &e, now(), &o);
        REQUIRE(o.len == AXIS_RESET_LEN);
        put(n->fd, o.to, o.msg, o.len);
        return;
    }
    if (expected == -1) { REQUIRE(!k); return; } // silent on unknown index
    REQUIRE(k && p == n->p);
    axis_buf b = {buf, (uint32_t)size, sizeof buf};
    REQUIRE(axis_open_batch(k, &b, 1, &st) == 1);
    if (expected == -3) {
        axis_out o;
        REQUIRE(b.len == 18);
        axis_device_rx_ok(&n->d, p, k, NULL, now(), 0);
        axis_device_frame(&n->d, p, k, buf + AXIS_HDR_LEN, b.len, &e, now(), &o);
        REQUIRE(!o.len && p->cur->have_token);
        axis_keypair_put(k);
        return;
    }
    REQUIRE(b.len == (expected != 0) && (!expected || buf[AXIS_HDR_LEN] == expected));
    axis_device_rx_ok(&n->d, p, k, &e, now(), b.len != 0);
    axis_keypair_put(k);
}
// An old, authentic address has been reassigned to a different local node.
static void reassigned(void) {
    axis_endpoint stale = {0}, source = {0}, dst;
    int fd = bind_local(&stale), sender = bind_local(&source);
    profile p = {0}, other = {0};
    REQUIRE(!axis_randombytes(p.seed, 32) && !axis_randombytes(p.remote, 32));
    REQUIRE(!axis_randombytes(p.pair, 32) && !axis_randombytes(other.seed, 32));
    hint h = encode(&p, &stale, 1000);
    REQUIRE(load(&p, &h, SIZE, 1001, &dst));
    node n;
    start(&n, sender, &p, &dst);
    begin(&n);
    axis_device outsider;
    REQUIRE(!axis_device_init(&outsider, other.seed, 0));
    struct pollfd f = {fd, POLLIN, 0};
    REQUIRE(poll(&f, 1, 3000) == 1);
    uint8_t buf[1500];
    REQUIRE(recv(fd, buf, sizeof buf, 0) == AXIS_HS1_LEN);
    axis_out o;
    int rc;
    axis_device_control(&outsider, now(), 0, buf, AXIS_HS1_LEN, &source, &o, &rc);
    REQUIRE(rc == AXIS_HS_EMAC1 && !o.len && !n.p->cur);
    REQUIRE(!axis_device_tx(&n.d, n.p, now(), &o) && !o.len);
    axis_device_free(&n.d);
    axis_device_free(&outsider);
    axis_wipe(&p, sizeof p);
    axis_wipe(&other, sizeof other);
    close(fd);
    close(sender);
    puts("reassigned endpoint: HELLO observed, no session or business payload");
}
static void child(int fd, int file, int flags) {
    int fresh = flags & 1, baseline = flags & 2;
    profile p;
    REQUIRE(read(0, &p, sizeof p) == sizeof p);
    axis_endpoint dest = p.configured;
    hint h;
    if (!fresh && !baseline && !dest.len) {
        struct stat s;
        REQUIRE(!fstat(file, &s) && s.st_size == SIZE && pread(file, &h, SIZE, 0) == SIZE);
        REQUIRE(load(&p, &h, SIZE, time(NULL), &dest));
    }
    node b;
    start(&b, fd, &p, dest.len ? &dest : NULL);
    if (fresh || baseline) {
        if (!fresh) take(&b, AXIS_MSG_DATA, -2, NULL);
        take(&b, AXIS_MSG_HELLO, 0, NULL);
        take(&b, AXIS_MSG_CONF, 0, NULL);
    } else {
        begin(&b);
        take(&b, AXIS_MSG_DATA, -1, NULL);
        take(&b, AXIS_MSG_RESP, 0, NULL);
        REQUIRE(!b.p->cur && b.p->next);
        REQUIRE(!memcmp(b.p->hs.kem_sk, (uint8_t[AXIS_MLKEM_SK_LEN]){0}, AXIS_MLKEM_SK_LEN));
        REQUIRE(!memcmp(b.p->hs.ck, (uint8_t[32]){0}, 32));
        take(&b, AXIS_MSG_DATA, 0, NULL);
        take(&b, AXIS_MSG_DATA, -1, NULL);
    }
    take(&b, AXIS_MSG_DATA, 1, NULL);
    if (fresh && !baseline && !p.configured.len) {
        h = encode(&p, &b.p->ep, time(NULL));
        REQUIRE(pwrite(file, &h, SIZE, 0) == SIZE && !fsync(file));
    }
    payload(&b, 2, NULL);
    axis_device_tick(&b.d, now(), emit_token, &b);
    if (fresh) _exit(0); // abrupt exit, deliberately skip AXIS teardown
    axis_device_free(&b.d);
    axis_wipe(&p, sizeof p);
}
static uint64_t run(const char *exe, int mode) {
    int baseline = mode == 2, configured = mode == 1;
    profile pa = {0}, pb = {0};
    REQUIRE(!axis_randombytes(pa.seed,32) && !axis_randombytes(pb.seed,32));
    REQUIRE(!axis_randombytes(pa.pair,32) && !axis_randombytes(pb.generation,16));
    memcpy(pb.pair,pa.pair,32);
    axis_node_id(pa.remote, pb.seed);
    axis_node_id(pb.remote, pa.seed);
    axis_endpoint ea = {0}, eb = {0};
    int a_fd = bind_local(&ea);
    if (configured) pb.configured = ea;
    FILE *file = tmpfile();
    REQUIRE(file);
    int record = fileno(file);
    node a;
    uint8_t old[AXIS_OVERHEAD+1], ek[2][AXIS_MLKEM_PK_LEN];
    uint64_t total = 0;
    for (int boot = 0; boot < 3; boot++) {
        int fd = bind_local(&eb);
        if (!boot) start(&a, a_fd, &pa, &eb);
        else payload(&a, 3, old); // queue old DATA before the new B can send
        int channel[2];
        REQUIRE(!pipe(channel));
        uint64_t t = now();
        pid_t pid = fork();
        REQUIRE(pid >= 0);
        if (!pid) {
            close(a_fd);
            close(channel[1]);
            if (dup2(channel[0], 0) < 0) _exit(2);
            close(channel[0]);
            char sock[24], rec[24];
            snprintf(sock, sizeof sock, "%d", dup(fd));
            snprintf(rec, sizeof rec, "%d", dup(record));
            execl(exe, exe, "child", sock, rec, baseline ? (boot ? "2" : "3") : (boot ? "0" : "1"), (char *)NULL);
            _exit(3);
        }
        close(fd);
        close(channel[0]);
        REQUIRE(write(channel[1], &pb, sizeof pb) == sizeof pb);
        close(channel[1]);
        if (!boot || baseline) {
            if (!boot) begin(&a);
            else take(&a, AXIS_MSG_RESET, 0, NULL);
            take(&a, AXIS_MSG_RESP, 0, NULL);
            take(&a, AXIS_MSG_DATA, 0, NULL);
        } else {
            take(&a, AXIS_MSG_HELLO, 0, ek[boot-1]);
            take(&a, AXIS_MSG_CONF, 0, NULL);
            put(a_fd, eb, old, sizeof old);
        }
        payload(&a, 1, NULL);
        take(&a, AXIS_MSG_DATA, 2, NULL);
        if (boot) total += now() - t;
        take(&a, AXIS_MSG_DATA, -3, NULL);
        int status;
        REQUIRE(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
        struct stat s;
        REQUIRE(!fstat(record, &s) && s.st_size == (mode ? 0 : SIZE));
    }
    if (!baseline) REQUIRE(memcmp(ek[0], ek[1], sizeof ek[0]) != 0);
    fclose(file);
    close(a_fd);
    axis_device_free(&a.d);
    axis_wipe(&pa, sizeof pa);
    axis_wipe(&pb, sizeof pb);
    return total;
}
int main(int argc, char **argv) {
    if (argc == 5 && !strcmp(argv[1],"child")) {
        child(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]));
        return 0;
    }
    REQUIRE(argc == 1);
    profile p = {0};
    REQUIRE(!axis_randombytes(p.seed,32));
    axis_endpoint e = {.len=6};
    controls(p, e);
    axis_wipe(&p, sizeof p);
    reassigned();
    const char *names[] = {"dynamic", "configured", "D008"};
    for (int fixed = 0; fixed <= 2; fixed++) {
        uint64_t ns = 0;
        for (int i = 0; i < 10; i++) ns += run(argv[0], fixed);
        printf("%s extra state=%d bytes, 20 restarts, mean fork through echo %.3f ms\n",
               names[fixed], fixed ? 0 : SIZE, ns / 20e6);
    }
    return 0;
}
