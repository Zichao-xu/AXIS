/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
#pragma once
#include <stdarg.h>
#include <time.h>

static void fmt_ep(const struct sockaddr_in6 *sa, char *o, size_t n) { // IPv4 as a.b.c.d:port, IPv6 as [x]:port
    char a[INET6_ADDRSTRLEN];
    if (IN6_IS_ADDR_V4MAPPED(&sa->sin6_addr)) inet_ntop(AF_INET, (const uint8_t *)&sa->sin6_addr + 12, a, sizeof a), snprintf(o, n, "%s:%d", a, ntohs(sa->sin6_port));
    else inet_ntop(AF_INET6, &sa->sin6_addr, a, sizeof a), snprintf(o, n, "[%s]:%d", a, ntohs(sa->sin6_port));
}

// WireGuard's UAPI "get" (wireguard.com/xplatform): the same keys with the public key in place of
// the private one, protocol_version=247, and the paths (D008) as path_endpoint / _state / _rtt_usec.
enum { STATUS_CAP = 128 + TUN_PEERS * (1024 + AXIS_PATHS * 256), UAPI_OP = 1024 }; // UAPI_OP: one peer, 512 bytes of prefixes
typedef struct { char buf[STATUS_CAP]; size_t len; } status_reply;

static void emit(status_reply *o, const char *fmt, ...) {
    if (o->len >= sizeof o->buf) return;
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(o->buf + o->len, sizeof o->buf - o->len, fmt, args);
    va_end(args);
    o->len = n < 0 ? sizeof o->buf : o->len + (size_t)n;
}

static void status_get(status_reply *o, int port, axis_device *dev, int npeers, char **aips,
                       uint64_t *tx, uint64_t *rx, uint64_t epoch) {
    static const char *st[] = {"none", "new", "up", "down"};
    char ep[96], tmp[512], *sv;
    emit(o, "listen_port=%d\n", port);
    emit(o, "local_public_key=");
    for (int k = 0; k < 32; k++) emit(o, "%02x", dev->id.pub[k]);
    emit(o, "\n");
    for (int i = 0; i < npeers; i++) {
        if (dev->peers[i].removed) continue;
        axis_dpeer *p = &dev->peers[i];
        uint64_t hs = p->cur ? epoch + p->cur->born_ns : 0;
        emit(o, "public_key=");
        for (int k = 0; k < 32; k++) emit(o, "%02x", p->hs.pub[k]);
        emit(o, "\nprotocol_version=%d\n", AXIS_PROTOCOL_VERSION);
        if (p->have_ep) fmt_ep((const void *)p->ep.b, ep, sizeof ep), emit(o, "endpoint=%s\n", ep);
        emit(o, "last_handshake_time_sec=%llu\nlast_handshake_time_nsec=%llu\ntx_bytes=%llu\nrx_bytes=%llu\npersistent_keepalive_interval=%llu\n",
                (unsigned long long)(hs / 1000000000ULL), (unsigned long long)(hs % 1000000000ULL), (unsigned long long)__atomic_load_n(&tx[i], __ATOMIC_RELAXED),
                (unsigned long long)__atomic_load_n(&rx[i], __ATOMIC_RELAXED), (unsigned long long)(p->keepalive_ns / 1000000000ULL));
        snprintf(tmp, sizeof tmp, "%s", aips[i] ? aips[i] : "");
        for (char *a = strtok_r(tmp, ", ", &sv); a; a = strtok_r(NULL, ", ", &sv)) emit(o, "allowed_ip=%s\n", a);
        for (int k = 0; k < AXIS_PATHS; k++) {
            axis_path *q = &p->path[k];
            if (!q->state) continue;
            fmt_ep((const void *)q->ep.b, ep, sizeof ep);
            emit(o, "path_endpoint=%s\npath_state=%s\npath_rtt_usec=%llu\n", ep, st[q->state], (unsigned long long)(q->srtt_ns / 1000));
        }
    }
    emit(o, "errno=0\n\n");
}


// A request ends with an empty line. "set" edits one peer (edit.h).
static size_t uapi_end(const char *op, size_t n) { // length of the first whole request, 0: read on
    for (size_t i = 1; i < n; i++) if (op[i - 1] == '\n' && op[i] == '\n') return i + 1;
    return n == UAPI_OP ? n : 0;
}
enum { UAPI_GET, UAPI_SET, UAPI_BAD };
static int uapi_kind(char *op, size_t n) {
    if (n == 7 && !memcmp(op, "get=1\n\n", 7)) return UAPI_GET;
    if (n < 7 || n == UAPI_OP || memchr(op, 0, n) || memcmp(op, "set=1\n", 6)) return UAPI_BAD;
    op[n - 1] = 0;
    return UAPI_SET;
}

static void bytes(uint64_t b, char *o, size_t n) {
    const char *u[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double v = (double)b;
    int i = 0;
    while (v >= 1024 && i < 4) v /= 1024, i++;
    snprintf(o, n, i ? "%.2f %s" : "%.0f %s", v, u[i]);
}

static int status_print(const char *ifn, FILE *in) {
    char l[sizeof "allowed_ip=" + 512], b[32];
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
        else if (!strcmp(l, "last_handshake_time_sec") && strcmp(v, "0")) {
            uint64_t hs = strtoull(v, NULL, 10);
            unsigned long long age = now > hs ? now - hs : 0;
            printf("  latest handshake: %llu second%s ago\n", age, age == 1 ? "" : "s");
        } else if (!strcmp(l, "tx_bytes")) tx = strtoull(v, NULL, 10);
        else if (!strcmp(l, "rx_bytes")) { bytes(strtoull(v, NULL, 10), b, sizeof b); printf("  transfer: %s received, ", b); bytes(tx, b, sizeof b); printf("%s sent\n", b); }
        else if (!strcmp(l, "persistent_keepalive_interval") && strcmp(v, "0")) printf("  persistent keepalive: every %s seconds\n", v);
        else if (!strcmp(l, "path_endpoint")) printf("  path: %s", v);
        else if (!strcmp(l, "path_state")) printf(" %s", v);
        else if (!strcmp(l, "path_rtt_usec")) atof(v) > 0 ? printf(", rtt %.2f ms\n", atof(v) / 1000) : printf("\n");
    }
    fprintf(stderr, "axis: incomplete status reply for %s\n", ifn);
    return 1;
}
