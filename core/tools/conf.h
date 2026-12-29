/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// Engine parameters and controller input, shared by both data paths.
#pragma once
#include "axis/allowedips.h"
#include "axis_kif.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <stdint.h>
#include "axis/device.h"

// HOST:PORT or [V6]:PORT -> sockaddr_in6 (IPv4 as a mapped address)
static int resolve(const char *hostport, struct sockaddr_in6 *out, int flags) {
    char host[256];
    snprintf(host, sizeof host, "%s%s", flags && *hostport != '[' ? "::ffff:" : "", hostport); // Windows maps no IPv4 address under AI_NUMERICHOST
    char *colon = strrchr(host, ':'), *h = host;
    if (!colon) return -1;
    *colon = 0;
    if (*h == '[') {
        char *e = strchr(++h, ']');
        if (!e || e[1]) return -1;
        *e = 0;
    }
    struct addrinfo hints = {.ai_family = AF_INET6, .ai_socktype = SOCK_DGRAM, .ai_flags = AI_V4MAPPED | AI_ALL | flags}, *res;
    if (getaddrinfo(h, colon + 1, &hints, &res)) return -1;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 0;
}

enum { TUN_PEERS = AXIS_KIF_PEERS, CONF_PEERS = 16 }; // on an interface, in a profile
enum { PATH_USER, PATH_KERNEL, PATH_AUTO };
static int data_path(const char *s) {
    if (!strcasecmp(s, "auto")) return PATH_AUTO;
    if (!strcasecmp(s, "kernel")) return PATH_KERNEL;
    return !strcasecmp(s, "userspace") ? PATH_USER : -1;
}
// Why a session runs in userspace, the only list (D016). Every reason but "configured" is a
// kernel gap to close; leave_kernel is the only way out of the kernel path (core/tests/datapath.py).
enum { USER_CONFIGURED, USER_PREFIX_LIMIT, USER_PEER_LIMIT, USER_NO_DRIVER, USER_NREASONS };
static const char *const user_reason_name[USER_NREASONS] = {"configured", "prefix-limit", "peer-limit", "no-driver"};
typedef struct { uint8_t pub[32], psk[32]; int has_psk, keepalive; char eps[256], aips[512]; } peer_cfg;
typedef struct {
    uint8_t priv[32];
    int has_priv, controlled, port, table_off, lanes, workers, dup, naddr, npeers, kernel; // kernel: DataPath = kernel (D011)
    int why; // with kernel == PATH_USER: a USER_ reason
    char addr[8][64];
    peer_cfg peer[CONF_PEERS];
} conf;

// An automatic choice leaves the kernel path only here; an explicit DataPath is kept.
static void leave_kernel(conf *cf, int why) {
    if (cf->kernel == PATH_AUTO) cf->kernel = PATH_USER, cf->why = why;
}

// The table is ordered by descending prefix length.
static int prefix_overlap(const axis_aip_entry *a, const axis_aip_entry *b) {
    unsigned bytes = b->bits / 8, bits = b->bits % 8;
    return a->v6 == b->v6 && !memcmp(a->addr, b->addr, bytes) &&
           (!bits || !((a->addr[bytes] ^ b->addr[bytes]) >> (8 - bits)));
}

// The kernel gets each peer's prefixes from the userspace table (kmode_core.h km_sync), so both
// paths own them alike: longest match, and the later configuration on a duplicate (spec §7.6).
static void select_path_mode(conf *cf) {
    for (int i = 0; i < cf->npeers && cf->kernel == PATH_AUTO; i++) {
        char ips[sizeof cf->peer[i].aips], *save;
        strcpy(ips, cf->peer[i].aips);
        int n = 0;
        for (char *a = strtok_r(ips, ", ", &save); a; a = strtok_r(NULL, ", ", &save))
            if (++n > AXIS_KIF_AIPS) leave_kernel(cf, USER_PREFIX_LIMIT);
    }
}

static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static int parse_hex(const char *h, uint8_t *out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int hi = hexval(h[2 * i]), lo = hi < 0 ? -1 : hexval(h[2 * i + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return 0;
}

static int b64val(int ch) {
    return ch >= 'A' && ch <= 'Z' ? ch - 'A' : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26 : ch >= '0' && ch <= '9' ? ch - '0' + 52
         : ch == '+' ? 62 : ch == '/' ? 63 : -1;
}

// a 32-byte key: 64 hex digits (AXIS key files) or 44 base64 characters (WireGuard's form)
static int parse_key(const char *k, uint8_t out[32]) {
    size_t n = strlen(k), o = 0;
    if (n == 64) return parse_hex(k, out, 32);
    if (n != 44 || k[43] != '=') return -1;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < 43; i++) {
        int v = b64val(k[i]);
        if (v < 0) return -1;
        acc = acc << 6 | (uint32_t)v, bits += 6;
        if (bits >= 8 && o < 32) bits -= 8, out[o++] = (uint8_t)(acc >> bits);
    }
    return o == 32 ? 0 : -1;
}

static char *trim(char *t) {
    while (*t == ' ' || *t == '\t') t++;
    char *e = t + strlen(t);
    while (e > t && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
    return t;
}

static inline void append(char *dst, size_t cap, const char *v) {
    size_t n = strlen(dst);
    snprintf(dst + n, cap - n, "%s%s", n ? "," : "", v);
}

static void conf_init(conf *cf) {
    memset(cf, 0, sizeof *cf);
    cf->kernel = PATH_AUTO;
    cf->dup = 1;
    cf->workers = -1;
}

static int interface_field(conf *cf, const char *k, char *v) {
    char *eq, *sv;
    if (!strcasecmp(k, "ListenPort"))
        cf->port = atoi(v);
    else if (!strcasecmp(k, "Address"))
        for (char *a = strtok_r(v, ", ", &sv); a; a = strtok_r(NULL, ", ", &sv)) { if (cf->naddr < 8) snprintf(cf->addr[cf->naddr++], 64, "%s", a); }
    else if (!strcasecmp(k, "Table")) cf->table_off = !strcasecmp(v, "off");
    else if (!strcasecmp(k, "Lanes")) cf->lanes = atoi(v);
    else if (!strcasecmp(k, "Workers")) cf->workers = atoi(v);
    else if (!strcasecmp(k, "Duplicate")) cf->dup = strcasecmp(v, "off") != 0;
    else if (!strcasecmp(k, "DataPath")) {
        if ((eq = strchr(v, ' '))) *eq++ = 0;
        if ((cf->kernel = data_path(v)) < 0) return -1;
        while (eq && strcmp(eq, user_reason_name[cf->why])) if (cf->kernel != PATH_USER || ++cf->why == USER_NREASONS) return -1;
    } else return -1;
    return 0;
}

// Read only the interface. The controller supplies authenticated peers via set=1.
static inline int controller_conf(const char *path, conf *cf) {
    if (strcmp(path, "-")) { fputs("axis: use -f - with a controller\n", stderr); return -1; }
    char line[BUFSIZ];
    int section = 0, ln = 0;
    conf_init(cf);
    while (fgets(line, sizeof line, stdin)) {
        ln++;
        if (!strchr(line, '\n')) break;
        char *t = trim(line);
        if (!*t) {
            if (!cf->has_priv) break;
            cf->controlled = 1;
            axis_wipe(line, sizeof line);
            return 0;
        }
        if (!section && !strcasecmp(t, "[Interface]")) { section = 1; continue; }
        char *eq = strchr(t, '=');
        if (!section || !eq) break;
        *eq = 0;
        char *k = trim(t), *v = trim(eq + 1);
        if (!strcasecmp(k, "PrivateKey")) {
            if (cf->has_priv || parse_key(v, cf->priv)) break;
            cf->has_priv = 1;
        } else if (interface_field(cf, k, v)) break;
    }
    // The line may hold the key: name its number, never its text.
    fprintf(stderr, "axis: controller input, line %d: invalid or incomplete [Interface], ended by an empty line\n", ln);
    axis_wipe(line, sizeof line);
    axis_wipe(cf, sizeof *cf);
    return -1;
}
