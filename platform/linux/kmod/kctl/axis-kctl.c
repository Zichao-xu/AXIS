// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// axis-kctl: drives the AXIS Linux kernel data path over generic netlink (D011 interface; test tool,
// axis is the real service).
//   axis-kctl IFACE port PORT
//   axis-kctl IFACE peer SLOT [tx HEX rx HEX lidx N ridx N] [ep ADDR:PORT] [aip CIDR,...]
//   axis-kctl IFACE show SLOT
//   axis-kctl IFACE listen          # register for events and print them
#include <arpa/inet.h>
#include <errno.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <net/if.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "axis_uapi.h"
#include "axis_kif.h"

struct msg { struct nlmsghdr n; struct genlmsghdr g; char buf[4096]; };
static int fd, fam;

static void put(struct msg *m, int type, const void *d, int len) {
    struct nlattr *a = (struct nlattr *)((char *)m + NLMSG_ALIGN(m->n.nlmsg_len));
    a->nla_type = type, a->nla_len = NLA_HDRLEN + len;
    memcpy((char *)a + NLA_HDRLEN, d, len);
    m->n.nlmsg_len = NLMSG_ALIGN(m->n.nlmsg_len) + NLA_ALIGN(a->nla_len);
}
static void init(struct msg *m, int family, int cmd, int flags) {
    memset(m, 0, sizeof *m);
    m->n.nlmsg_len = NLMSG_LENGTH(GENL_HDRLEN), m->n.nlmsg_type = family;
    m->n.nlmsg_flags = NLM_F_REQUEST | flags, m->g.cmd = cmd, m->g.version = AXIS_GENL_VERSION;
}
static int talk(struct msg *m, struct msg *r) {
    if (send(fd, m, m->n.nlmsg_len, 0) < 0) return -errno;
    int n = recv(fd, r, sizeof *r, 0);
    if (n < 0) return -errno;
    if (r->n.nlmsg_type == NLMSG_ERROR) return ((struct nlmsgerr *)NLMSG_DATA(&r->n))->error;
    return 0;
}
static void *attr(struct msg *r, int type, int *len) {
    int left = r->n.nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN);
    for (struct nlattr *a = (struct nlattr *)r->buf; left >= NLA_HDRLEN && a->nla_len >= NLA_HDRLEN;
         left -= NLA_ALIGN(a->nla_len), a = (struct nlattr *)((char *)a + NLA_ALIGN(a->nla_len)))
        if (a->nla_type == type) { if (len) *len = a->nla_len - NLA_HDRLEN; return (char *)a + NLA_HDRLEN; }
    return NULL;
}
static int family_id(void) {
    struct msg m, r;
    init(&m, GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 0);
    put(&m, CTRL_ATTR_FAMILY_NAME, AXIS_GENL_NAME, sizeof AXIS_GENL_NAME);
    if (talk(&m, &r)) return -1;
    uint16_t *id = attr(&r, CTRL_ATTR_FAMILY_ID, NULL);
    return id ? *id : -1;
}
static int cmd(uint32_t ifi, int c, const void *body, int len, struct msg *r) {
    struct msg m;
    init(&m, fam, c, NLM_F_ACK);
    put(&m, AXIS_A_IFINDEX, &ifi, 4), put(&m, AXIS_A_MSG, body, len);
    return talk(&m, r);
}
static int hex(const char *s, uint8_t *out) {
    if (strlen(s) != 64) return -1;
    for (int i = 0; i < 32; i++) if (sscanf(s + 2 * i, "%2hhx", &out[i]) != 1) return -1;
    return 0;
}
static void die(const char *w) { fprintf(stderr, "axis-kctl: %s\n", w); exit(1); }
static void ep_str(const axis_kif_ep *e, char *s, size_t n) {
    char a[INET6_ADDRSTRLEN] = "-";
    int v4 = IN6_IS_ADDR_V4MAPPED((const struct in6_addr *)e->addr);
    if (e->port) inet_ntop(v4 ? AF_INET : AF_INET6, e->addr + (v4 ? 12 : 0), a, sizeof a);
    snprintf(s, n, v4 || !e->port ? "%s:%u" : "[%s]:%u", a, ntohs(e->port));
}

int main(int argc, char **argv) {
    if (argc < 3) die("usage: IFACE port PORT | IFACE peer SLOT [tx HEX rx HEX lidx N ridx N] [ep A:P|[A]:P] [aip CIDR,...] | IFACE show SLOT | IFACE listen");
    fd = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC);
    if (fd < 0) die("netlink socket");
    if ((fam = family_id()) < 0) die("module axis not loaded");
    uint32_t ifi = if_nametoindex(argv[1]);
    if (!ifi) die("no such interface");
    struct msg r;
    int err = 0;
    if (!strcmp(argv[2], "port") && argc == 4) {
        axis_kif_dev d = { .port = (uint16_t)atoi(argv[3]), .version = AXIS_KIF_VERSION };
        err = cmd(ifi, AXIS_KIF_SET_DEV, &d, sizeof d, &r);
    } else if (!strcmp(argv[2], "peer") && argc >= 4) {
        axis_kif_peer p = { .peer = (uint32_t)atoi(argv[3]) };
        axis_kif_key k = { .peer = p.peer };
        int keys = 0, peer = 0;
        for (int i = 4; i + 1 < argc; i += 2) {
            const char *o = argv[i], *v = argv[i + 1];
            if (!strcmp(o, "tx")) { if (hex(v, k.tx)) die("tx: 64 hex"); keys |= 1; }
            else if (!strcmp(o, "rx")) { if (hex(v, k.rx)) die("rx: 64 hex"); keys |= 2; }
            else if (!strcmp(o, "lidx")) k.local_index = (uint32_t)strtoul(v, 0, 0), keys |= 4;
            else if (!strcmp(o, "ridx")) k.remote_index = (uint32_t)strtoul(v, 0, 0), keys |= 8;
            else if (!strcmp(o, "ep")) {
                char a[64];
                snprintf(a, sizeof a, "%s", v);
                char *c = strrchr(a, ':'), *h = a;
                if (!c) die("ep: ADDR:PORT or [ADDR]:PORT");
                *c = 0;
                if (*h == '[' && c[-1] == ']') h++, c[-1] = 0;
                else memset(p.ep[0].addr + 10, 0xff, 2);
                if (inet_pton(h > a ? AF_INET6 : AF_INET, h, p.ep[0].addr + (h > a ? 0 : 12)) != 1) die("ep: ADDR:PORT or [ADDR]:PORT");
                p.ep[0].port = htons((uint16_t)atoi(c + 1)), peer = 1;
            } else if (!strcmp(o, "aip")) {
                char a[512];
                snprintf(a, sizeof a, "%s", v);
                for (char *t = strtok(a, ","); t && p.naip < AXIS_KIF_AIPS; t = strtok(NULL, ",")) {
                    char *sl = strchr(t, '/');
                    int v6 = !!strchr(t, ':');
                    p.aip[p.naip].cidr = sl ? (*sl = 0, (uint32_t)atoi(sl + 1)) : v6 ? 128 : 32;
                    if (inet_pton(v6 ? AF_INET6 : AF_INET, t, p.aip[p.naip].addr) != 1) die("aip: ADDR/N");
                    p.aip[p.naip++].family = v6 ? 6 : 4;
                }
                peer = 1;
            } else die("unknown peer option");
        }
        if (peer && (err = cmd(ifi, AXIS_KIF_SET_PEER, &p, sizeof p, &r))) goto out;
        if (keys == 15) {
            axis_kif_txkey t = { .peer = k.peer, .local_index = k.local_index };
            if (!(err = cmd(ifi, AXIS_KIF_ADD_KEY, &k, sizeof k, &r))) err = cmd(ifi, AXIS_KIF_SET_TX, &t, sizeof t, &r);
        } else if (keys) die("keys need tx, rx, lidx and ridx");
        memset(&k, 0, sizeof k);
    } else if (!strcmp(argv[2], "show") && argc == 4) {
        axis_kif_txkey t = { .peer = (uint32_t)atoi(argv[3]) };
        struct msg m;
        init(&m, fam, AXIS_KIF_GET_PEER, 0);
        put(&m, AXIS_A_IFINDEX, &ifi, 4), put(&m, AXIS_A_MSG, &t, sizeof t);
        if (!(err = talk(&m, &r))) {
            int len;
            axis_kif_stats *s = attr(&r, AXIS_A_MSG, &len);
            if (!s || len < (int)sizeof *s) die("short reply");
            char e[64];
            ep_str(&s->ep, e, sizeof e);
            printf("endpoint=%s\ntx_packets=%llu tx_bytes=%llu tx_nokey=%llu\nrx_packets=%llu rx_bytes=%llu rx_data=%llu\n", e,
                   (unsigned long long)s->tx_packets, (unsigned long long)s->tx_bytes, (unsigned long long)s->tx_nokey,
                   (unsigned long long)s->rx_packets, (unsigned long long)s->rx_bytes, (unsigned long long)s->rx_data);
        }
    } else if (!strcmp(argv[2], "listen")) {
        axis_kif_dev d = { .port = 0, .version = AXIS_KIF_VERSION };
        if ((err = cmd(ifi, AXIS_KIF_SET_DEV, &d, sizeof d, &r))) goto out;
        static const char *kind[] = { "?", "raw", "frame", "key_used" };
        for (;;) {
            if (recv(fd, &r, sizeof r, 0) < 0) die("recv");
            if (r.n.nlmsg_type != fam || r.g.cmd != AXIS_CMD_EVENT) continue;
            axis_kif_event *e = attr(&r, AXIS_A_MSG, NULL);
            char f[64];
            if (!e) continue;
            ep_str(&e->from, f, sizeof f);
            printf("%s lidx=%u from=%s len=%u type=%u\n", kind[e->kind < 4 ? e->kind : 0], e->local_index, f, e->len,
                   e->len ? e->data[0] : 0);
            fflush(stdout);
        }
    } else die("unknown command");
out:
    if (err) { fprintf(stderr, "axis-kctl: %s\n", strerror(-err)); return 1; }
    return 0;
}
