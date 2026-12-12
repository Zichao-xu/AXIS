// axis-kctl: configures the AXIS kernel data path over generic netlink (D009 phase 1 test tool).
//   axis-kctl IFACE port PORT
//   axis-kctl IFACE peer SLOT [tx HEX rx HEX lidx N ridx N] [ep ADDR:PORT] [aip CIDR,...]
//   axis-kctl IFACE show SLOT
#include <arpa/inet.h>
#include <errno.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <net/if.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "axis_uapi.h"

struct msg { struct nlmsghdr n; struct genlmsghdr g; char buf[1024]; };

static void put(struct msg *m, int type, const void *d, int len) {
    struct nlattr *a = (struct nlattr *)((char *)m + NLMSG_ALIGN(m->n.nlmsg_len));
    a->nla_type = type, a->nla_len = NLA_HDRLEN + len;
    memcpy((char *)a + NLA_HDRLEN, d, len);
    m->n.nlmsg_len = NLMSG_ALIGN(m->n.nlmsg_len) + NLA_ALIGN(a->nla_len);
}
static void put32(struct msg *m, int t, uint32_t v) { put(m, t, &v, 4); }
static void put16(struct msg *m, int t, uint16_t v) { put(m, t, &v, 2); }

static int talk(int fd, struct msg *m, struct msg *r) {
    if (send(fd, m, m->n.nlmsg_len, 0) < 0) return -errno;
    int n = recv(fd, r, sizeof *r, 0);
    if (n < 0) return -errno;
    if (r->n.nlmsg_type == NLMSG_ERROR) return ((struct nlmsgerr *)NLMSG_DATA(&r->n))->error;
    return 0;
}

static void init(struct msg *m, int family, int cmd, int flags) {
    memset(m, 0, sizeof *m);
    m->n.nlmsg_len = NLMSG_LENGTH(GENL_HDRLEN), m->n.nlmsg_type = family;
    m->n.nlmsg_flags = NLM_F_REQUEST | flags, m->g.cmd = cmd, m->g.version = AXIS_GENL_VERSION;
}

static int family_id(int fd) {
    struct msg m, r;
    init(&m, GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 0);
    put(&m, CTRL_ATTR_FAMILY_NAME, AXIS_GENL_NAME, sizeof AXIS_GENL_NAME);
    if (talk(fd, &m, &r)) return -1;
    int len = r.n.nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN);
    for (struct nlattr *a = (struct nlattr *)r.buf; len >= NLA_HDRLEN && a->nla_len >= NLA_HDRLEN;
         len -= NLA_ALIGN(a->nla_len), a = (struct nlattr *)((char *)a + NLA_ALIGN(a->nla_len)))
        if (a->nla_type == CTRL_ATTR_FAMILY_ID) return *(uint16_t *)((char *)a + NLA_HDRLEN);
    return -1;
}

static int hex(const char *s, uint8_t *out, int n) {
    if ((int)strlen(s) != 2 * n) return -1;
    for (int i = 0; i < n; i++) if (sscanf(s + 2 * i, "%2hhx", &out[i]) != 1) return -1;
    return 0;
}

static void die(const char *w) { fprintf(stderr, "axis-kctl: %s\n", w); exit(1); }

int main(int argc, char **argv) {
    if (argc < 4) die("usage: IFACE port PORT | IFACE peer SLOT [tx HEX rx HEX lidx N ridx N] [ep A:P] [aip CIDR,...] | IFACE show SLOT");
    int fd = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC);
    if (fd < 0) die("netlink socket");
    int fam = family_id(fd);
    if (fam < 0) die("module axis not loaded");
    uint32_t ifi = if_nametoindex(argv[1]);
    if (!ifi) die("no such interface");
    struct msg m, r;
    int err;
    if (!strcmp(argv[2], "port")) {
        init(&m, fam, AXIS_CMD_SET_DEV, NLM_F_ACK);
        put32(&m, AXIS_A_IFINDEX, ifi), put16(&m, AXIS_A_PORT, (uint16_t)atoi(argv[3]));
        err = talk(fd, &m, &r);
    } else if (!strcmp(argv[2], "peer")) {
        init(&m, fam, AXIS_CMD_SET_PEER, NLM_F_ACK);
        put32(&m, AXIS_A_IFINDEX, ifi), put32(&m, AXIS_A_PEER, (uint32_t)atoi(argv[3]));
        uint8_t key[32];
        uint32_t aips[16];
        int na = 0;
        for (int i = 4; i + 1 < argc; i += 2) {
            const char *k = argv[i], *v = argv[i + 1];
            if (!strcmp(k, "tx") || !strcmp(k, "rx")) {
                if (hex(v, key, 32)) die("key: 64 hex digits");
                put(&m, k[0] == 't' ? AXIS_A_TXKEY : AXIS_A_RXKEY, key, 32);
            } else if (!strcmp(k, "lidx")) put32(&m, AXIS_A_LIDX, (uint32_t)strtoul(v, 0, 0));
            else if (!strcmp(k, "ridx")) put32(&m, AXIS_A_RIDX, (uint32_t)strtoul(v, 0, 0));
            else if (!strcmp(k, "ep")) {
                char a[64];
                snprintf(a, sizeof a, "%s", v);
                char *c = strrchr(a, ':');
                struct in_addr in;
                if (!c || (*c = 0, inet_pton(AF_INET, a, &in) != 1)) die("ep: ADDR:PORT");
                put32(&m, AXIS_A_EPADDR, in.s_addr), put16(&m, AXIS_A_EPPORT, htons((uint16_t)atoi(c + 1)));
            } else if (!strcmp(k, "aip")) {
                char a[512];
                snprintf(a, sizeof a, "%s", v);
                for (char *t = strtok(a, ","); t && na < 16; t = strtok(NULL, ",")) {
                    char *sl = strchr(t, '/');
                    struct in_addr in;
                    int cidr = sl ? (*sl = 0, atoi(sl + 1)) : 32;
                    if (inet_pton(AF_INET, t, &in) != 1) die("aip: A.B.C.D/N");
                    aips[na++] = in.s_addr, aips[na++] = htonl((uint32_t)cidr);
                }
                put(&m, AXIS_A_AIPS, aips, na * 4);
            } else die("unknown peer option");
        }
        err = talk(fd, &m, &r);
        memset(key, 0, sizeof key), memset(&m, 0, sizeof m);
    } else if (!strcmp(argv[2], "show")) {
        init(&m, fam, AXIS_CMD_GET_PEER, 0);
        put32(&m, AXIS_A_IFINDEX, ifi), put32(&m, AXIS_A_PEER, (uint32_t)atoi(argv[3]));
        err = talk(fd, &m, &r);
        if (!err) {
            int len = r.n.nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN);
            uint32_t ea = 0;
            uint16_t ep = 0;
            for (struct nlattr *a = (struct nlattr *)r.buf; len >= NLA_HDRLEN && a->nla_len >= NLA_HDRLEN;
                 len -= NLA_ALIGN(a->nla_len), a = (struct nlattr *)((char *)a + NLA_ALIGN(a->nla_len))) {
                void *d = (char *)a + NLA_HDRLEN;
                uint64_t v;
                switch (a->nla_type) {
                case AXIS_A_TXBYTES: memcpy(&v, d, 8), printf("tx_bytes=%llu\n", (unsigned long long)v); break;
                case AXIS_A_RXBYTES: memcpy(&v, d, 8), printf("rx_bytes=%llu\n", (unsigned long long)v); break;
                case AXIS_A_RXOTHER: memcpy(&v, d, 8), printf("rx_other=%llu\n", (unsigned long long)v); break;
                case AXIS_A_RXCTL: memcpy(&v, d, 8), printf("rx_control=%llu\n", (unsigned long long)v); break;
                case AXIS_A_EPADDR: memcpy(&ea, d, 4); break;
                case AXIS_A_EPPORT: memcpy(&ep, d, 2); break;
                }
            }
            char s[INET_ADDRSTRLEN];
            printf("endpoint=%s:%u\n", inet_ntop(AF_INET, &ea, s, sizeof s), ntohs(ep));
        }
    } else die("unknown command");
    if (err) { fprintf(stderr, "axis-kctl: %s\n", strerror(-err)); return 1; }
    return 0;
}
