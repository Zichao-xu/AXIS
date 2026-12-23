// axis-tun configuration file: wg-quick's format with AXIS additions (several Endpoints = paths,
// Lanes, Workers, Duplicate, DataPath; keys in hex or base64). Shared by axis-tun and the Windows
// service (D011), so both read the same file the same way.
#pragma once
#include "axis/allowedips.h"
#include "axis_kif.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <stdint.h>
#ifdef _WIN32
#define AXIS_CONF_NOMODE 1 // no POSIX modes: the file's ACL is the administrator's to set
#else
#define AXIS_CONF_NOMODE 0
#endif

// HOST:PORT or [V6]:PORT -> sockaddr_in6 (IPv4 as a mapped address)
static int resolve(const char *hostport, struct sockaddr_in6 *out, int flags) {
    char host[256];
    snprintf(host, sizeof host, "%s", hostport);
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
enum { USER_CONFIGURED, USER_V6_PREFIX, USER_PREFIX_LIMIT, USER_PREFIX_DUPLICATE, USER_V6_ENDPOINT, USER_PEER_LIMIT, USER_NO_DRIVER, USER_NREASONS };
static const char *const user_reason_name[USER_NREASONS] = {"configured", "ipv6-prefix", "prefix-limit", "prefix-duplicate", "ipv6-endpoint", "peer-limit", "no-driver"};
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

// The kernel owns prefixes by longest match across peers, as userspace does (spec §7.6); on an exact
// duplicate it keeps the first owner where userspace keeps the last.
static void select_path_mode(conf *cf) {
    if (cf->kernel != PATH_AUTO) return;
    axis_aip table = {0};
    for (int i = 0; i < cf->npeers; i++) {
        char ips[sizeof cf->peer[i].aips], *save;
        strcpy(ips, cf->peer[i].aips);
        size_t start = table.n;
        for (char *a = strtok_r(ips, ", ", &save); a; a = strtok_r(NULL, ", ", &save)) {
            size_t prev = table.n;
            if (strchr(a, ':')) leave_kernel(cf, USER_V6_PREFIX);
            else if (table.n - start >= AXIS_KIF_AIPS) leave_kernel(cf, USER_PREFIX_LIMIT);
            else if (axis_aip_add(&table, a, &cf->peer[i]) || prev == table.n) leave_kernel(cf, USER_PREFIX_DUPLICATE);
        }
    }
    axis_aip_free(&table);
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

static void append(char *dst, size_t cap, const char *v) {
    size_t n = strlen(dst);
    snprintf(dst + n, cap - n, "%s%s", n ? "," : "", v);
}

#include "pair.h"
typedef struct {
    pq_pair pair;
    uint8_t pin[32];
    int present, pub;
} pairing;
static int finish_peer(peer_cfg *pc, const pq_identity *id, pairing *rec) {
    if (!pc) return 0;
    uint8_t pub[32], secret[32];
    if (!rec->present || !rec->pub || pq_open(id, &rec->pair, rec->pin, pub, secret)) return -1;
    int bad = memcmp(pub, pc->pub, 32);
    if (pc->has_psk)
        axis_kdf(pc->psk, NULL, NULL, secret, pc->psk, 32);
    else
        memcpy(pc->psk, secret, 32);
    pc->has_psk = 1;
    axis_wipe(secret, 32);
    memset(rec, 0, sizeof *rec);
    return bad;
}

// wg-quick's format. [Interface] PQIdentity, ListenPort, Address (comma lists, repeatable),
// Table (off = add no routes); AXIS's own Lanes, Workers, Duplicate (off = no small-packet
// copies). [Peer] PublicKey, PresharedKey, Endpoint (several = paths, D008), AllowedIPs,
// PersistentKeepalive. DNS, MTU, Pre/Post hooks belong to whoever brings the interface up.
// A controller sends "-" on standard input, up to an empty line: PrivateKey (the node key alone)
// instead of PQIdentity, no peers, and optionally why it needs userspace (DataPath = userspace REASON).
static int load_conf(const char *path, conf *cf) {
    int input = !strcmp(path, "-");
    FILE *f = input ? stdin : fopen(path, "r");
    if (!f) { perror(path); return -1; }
    struct stat st;
    if (!fstat(fileno(f), &st) && (st.st_mode & 077) && !AXIS_CONF_NOMODE && !input) fprintf(stderr, "axis-tun: warning: %s is readable by others and holds a private key\n", path);
    char line[PQ_LINE];
    pq_identity id={0}; pairing rec={0};
    int sec = 0, ln = 0;
    peer_cfg *p = NULL;
    memset(cf, 0, sizeof *cf);
    cf->kernel = PATH_AUTO;
    cf->dup = 1, cf->workers = -1;
    while (fgets(line, sizeof line, f)) {
        ln++;
        if (!strchr(line, '\n') && !feof(f)) goto bad;
        if (strchr(line, '#')) *strchr(line, '#') = 0;
        char *t = trim(line), *eq, *k, *v, *sv;
        if (!*t && input) break;
        if (!*t) continue;
        if (!strcasecmp(t, "[Interface]")) {
            if (sec) goto bad;
            sec = 1;
            continue;
        }
        if (!strcasecmp(t, "[Peer]")) {
            if (!cf->has_priv || cf->controlled || cf->npeers == CONF_PEERS || finish_peer(p, &id, &rec)) goto bad;
            p = &cf->peer[cf->npeers++], sec = 2;
            continue;
        }
        if (!sec || !(eq = strchr(t, '='))) goto bad;
        *eq = 0, k = trim(t), v = trim(eq + 1);
        if (sec == 1 && !strcasecmp(k, "PQIdentity")) {
            if (cf->has_priv || pq_decode(v, &id, sizeof id)) goto bad;
            memcpy(cf->priv, id.node, 32);
            cf->has_priv = 1;
        } else if (sec == 1 && input && !strcasecmp(k, "PrivateKey")) {
            if (cf->has_priv || parse_key(v, cf->priv)) goto bad;
            cf->has_priv = cf->controlled = 1;
        } else if (sec == 2 && !strcasecmp(k, "PQPeer")) {
            if (rec.present || strlen(v) != 64 + 2 * sizeof rec.pair || parse_hex(v, rec.pin, 32) ||
                pq_decode(v + 64, &rec.pair, sizeof rec.pair))
                goto bad;
            rec.present = 1;
        } else if (sec == 1 && !strcasecmp(k, "ListenPort"))
            cf->port = atoi(v);
        else if (sec == 1 && !strcasecmp(k, "Address"))
            for (char *a = strtok_r(v, ", ", &sv); a; a = strtok_r(NULL, ", ", &sv)) { if (cf->naddr < 8) snprintf(cf->addr[cf->naddr++], 64, "%s", a); }
        else if (sec == 1 && !strcasecmp(k, "Table")) cf->table_off = !strcasecmp(v, "off");
        else if (sec == 1 && !strcasecmp(k, "Lanes")) cf->lanes = atoi(v);
        else if (sec == 1 && !strcasecmp(k, "Workers")) cf->workers = atoi(v);
        else if (sec == 1 && !strcasecmp(k, "Duplicate")) cf->dup = strcasecmp(v, "off") != 0;
        else if (sec == 1 && !strcasecmp(k, "DataPath")) {
            if ((eq = strchr(v, ' '))) *eq++ = 0;
            if ((cf->kernel = data_path(v)) < 0) goto bad;
            while (eq && strcmp(eq, user_reason_name[cf->why])) if (cf->kernel != PATH_USER || ++cf->why == USER_NREASONS) goto bad;
        }
        else if (sec == 1 && (!strcasecmp(k, "DNS") || !strcasecmp(k, "MTU") || !strncasecmp(k, "Pre", 3) || !strncasecmp(k, "Post", 4) || !strcasecmp(k, "SaveConfig")))
            fprintf(stderr, "axis-tun: %s:%d: %s is left to whoever brings the interface up\n", path, ln, k);
        else if (sec == 2 && !strcasecmp(k, "PublicKey")) { if (rec.pub++ || parse_key(v, p->pub)) goto bad; }
        else if (sec == 2 && !strcasecmp(k, "PresharedKey")) { if (p->has_psk || parse_key(v, p->psk)) goto bad; p->has_psk = 1; }
        else if (sec == 2 && !strcasecmp(k, "Endpoint")) append(p->eps, sizeof p->eps, v);
        else if (sec == 2 && !strcasecmp(k, "AllowedIPs")) append(p->aips, sizeof p->aips, v);
        else if (sec == 2 && !strcasecmp(k, "PersistentKeepalive")) p->keepalive = strcasecmp(v, "off") ? atoi(v) : 0;
        else goto bad;
    }
    if (ferror(f) || finish_peer(p, &id, &rec)) goto bad;
    axis_wipe(&id, sizeof id);
    axis_wipe(line, sizeof line);
    if (!input) fclose(f);
    if (cf->has_priv && (cf->npeers || cf->controlled)) return 0;
    fprintf(stderr, "%s: needs [Interface] PQIdentity and at least one [Peer]\n", path);
    return -1;
bad:
    axis_wipe(&id, sizeof id);
    axis_wipe(line, sizeof line);
    axis_wipe(cf, sizeof *cf);
    fprintf(stderr, "%s:%d: invalid configuration or PQ pairing. Use axis init and axis pair\n", path, ln);
    if (!input) fclose(f);
    return -1;
}

static int check_profile(const char *path) {
    conf config;
    int failed = load_conf(path, &config);
    axis_wipe(&config, sizeof config);
    return failed ? 2 : 0;
}
