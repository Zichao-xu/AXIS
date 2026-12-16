// axis-tun configuration file: wg-quick's format with AXIS additions (several Endpoints = paths,
// Lanes, Workers, Duplicate, DataPath; keys in hex or base64). Shared by axis-tun and the Windows
// service (D011), so both read the same file the same way.
#pragma once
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

typedef struct { uint8_t pub[32], psk[32]; int has_psk, keepalive; char eps[256], aips[512]; } peer_cfg;
typedef struct {
    uint8_t priv[32];
    int has_priv, port, table_off, lanes, workers, dup, naddr, npeers, kernel; // kernel: DataPath = kernel (D011)
    char addr[8][64];
    peer_cfg peer[16];
} conf;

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

static int append(char *dst, size_t cap, const char *v) {
    size_t n = strlen(dst);
    if (n + (n != 0) + strlen(v) >= cap) return -1;
    snprintf(dst + n, cap - n, "%s%s", n ? "," : "", v);
    return 0;
}

// wg-quick's format. [Interface] PrivateKey, ListenPort, Address (comma lists, repeatable),
// Table (off = add no routes); AXIS's own Lanes, Workers, Duplicate (off = no small-packet
// copies). [Peer] PublicKey, PresharedKey, Endpoint (several = paths, D008), AllowedIPs,
// PersistentKeepalive. DNS, MTU, Pre/Post hooks belong to whoever brings the interface up.
static int load_conf_mode(const char *path, conf *cf, int managed) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return -1; }
    struct stat st;
    if (!fstat(fileno(f), &st) && (st.st_mode & 077) && !AXIS_CONF_NOMODE) fprintf(stderr, "axis-tun: warning: %s is readable by others and holds a private key\n", path);
    char line[1024];
    int sec = 0, ln = 0;
    peer_cfg *p = NULL;
    memset(cf, 0, sizeof *cf);
    cf->dup = 1, cf->workers = -1;
    while (fgets(line, sizeof line, f)) {
        ln++;
        if (strchr(line, '#')) *strchr(line, '#') = 0;
        char *t = trim(line), *eq, *k, *v, *sv;
        if (!*t) continue;
        if (!strcasecmp(t, "[Interface]")) { sec = 1; continue; }
        if (!strcasecmp(t, "[Peer]")) { if (cf->npeers == 16) goto bad; p = &cf->peer[cf->npeers++], sec = 2; continue; }
        if (!sec || !(eq = strchr(t, '='))) goto bad;
        *eq = 0, k = trim(t), v = trim(eq + 1);
        if (sec == 1 && !strcasecmp(k, "PrivateKey")) { if (parse_key(v, cf->priv)) goto bad; cf->has_priv = 1; }
        else if (sec == 1 && !strcasecmp(k, "ListenPort")) cf->port = atoi(v);
        else if (sec == 1 && !strcasecmp(k, "Address"))
            for (char *a = strtok_r(v, ", ", &sv); a; a = strtok_r(NULL, ", ", &sv)) { if (cf->naddr < 8) snprintf(cf->addr[cf->naddr++], 64, "%s", a); }
        else if (sec == 1 && !strcasecmp(k, "Table")) cf->table_off = !strcasecmp(v, "off");
        else if (sec == 1 && !strcasecmp(k, "Lanes")) cf->lanes = atoi(v);
        else if (sec == 1 && !strcasecmp(k, "Workers")) cf->workers = atoi(v);
        else if (sec == 1 && !strcasecmp(k, "Duplicate")) cf->dup = strcasecmp(v, "off") != 0;
        else if (sec == 1 && !strcasecmp(k, "DataPath")) cf->kernel = !strcasecmp(v, "kernel");
        else if (sec == 1 && (!strcasecmp(k, "DNS") || !strcasecmp(k, "MTU") || !strncasecmp(k, "Pre", 3) || !strncasecmp(k, "Post", 4) || !strcasecmp(k, "SaveConfig")))
            fprintf(stderr, "axis-tun: %s:%d: %s is left to whoever brings the interface up\n", path, ln, k);
        else if (sec == 2 && !strcasecmp(k, "PublicKey")) { if (parse_key(v, p->pub)) goto bad; }
        else if (sec == 2 && !strcasecmp(k, "PresharedKey")) { if (p->has_psk || parse_key(v, p->psk)) goto bad; p->has_psk = 1; }
        else if (sec == 2 && !strcasecmp(k, "Endpoint")) { if (append(p->eps, sizeof p->eps, v)) goto bad; }
        else if (sec == 2 && !strcasecmp(k, "AllowedIPs")) { if (append(p->aips, sizeof p->aips, v)) goto bad; }
        else if (sec == 2 && !strcasecmp(k, "PersistentKeepalive")) p->keepalive = strcasecmp(v, "off") ? atoi(v) : 0;
        else goto bad;
    }
    fclose(f);
    for (int i = 0; i < cf->npeers; i++) {
        if (!cf->peer[i].has_psk) {
            fprintf(stderr, "%s: each peer needs its own nonzero PresharedKey\n", path);
            return -1;
        }
    }
    if (cf->has_priv && (managed ? !cf->npeers : cf->npeers)) return 0;
    if (managed) { fprintf(stderr, "%s: managed mode needs a private key and no static peers\n", path); return -1; }
    fprintf(stderr, "%s: needs [Interface] PrivateKey and at least one [Peer]\n", path);
    return -1;
bad:
    fprintf(stderr, "%s:%d: cannot parse\n", path, ln);
    fclose(f);
    return -1;
}

static inline int load_conf(const char *path, conf *cf) { return load_conf_mode(path, cf, 0); }

// HOST:PORT or [V6]:PORT. Both socket APIs accept IPv4-mapped addresses.
static int resolve(const char *hostport, struct sockaddr_in6 *out) {
    char buf[256], *h = buf;
    if (strlen(hostport) >= sizeof buf) return -1;
    memcpy(buf, hostport, strlen(hostport) + 1);
    char *c = strrchr(h, ':');
    if (!c || c == h || !c[1]) return -1;
    *c++ = 0;
    if (*h != '[' && strchr(h, ':')) return -1;
    if (*h == '[') {
        char *end = strchr(++h, ']');
        if (!end || end == h || end[1]) return -1;
        *end = 0;
    }
    struct addrinfo hint = { .ai_family = AF_INET6, .ai_socktype = SOCK_DGRAM, .ai_flags = AI_V4MAPPED | AI_ALL }, *r;
    if (getaddrinfo(h, c, &hint, &r)) return -1;
    memcpy(out, r->ai_addr, sizeof *out);
    freeaddrinfo(r);
    return 0;
}
