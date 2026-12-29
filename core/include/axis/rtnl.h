/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// Linux netlink without iproute2 (D017): message helpers shared with kmode.h, and the kernel path's
// link, addresses, link state and routes through rtnetlink. The includer supplies IFF_UP.
#ifndef AXIS_RTNL_H
#define AXIS_RTNL_H
#include <linux/if_link.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
unsigned int if_nametoindex(const char *ifname); // net/if.h clashes with linux/if.h (TUN)

typedef struct { struct nlmsghdr n; char buf[4096]; } nl_msg;
static inline void nl_put(struct nlmsghdr *n, int type, const void *d, int len) {
    struct nlattr *a = (struct nlattr *)((char *)n + NLMSG_ALIGN(n->nlmsg_len));
    a->nla_type = (uint16_t)type, a->nla_len = (uint16_t)(NLA_HDRLEN + len);
    memcpy((char *)a + NLA_HDRLEN, d, (size_t)len);
    n->nlmsg_len = NLMSG_ALIGN(n->nlmsg_len) + NLA_ALIGN(a->nla_len);
}
// an attribute after the family header of hlen bytes
static inline void *nl_attr(struct nlmsghdr *n, int hlen, int type, int *len) {
    int left = (int)n->nlmsg_len - NLMSG_LENGTH(hlen);
    for (struct nlattr *a = (struct nlattr *)((char *)NLMSG_DATA(n) + NLMSG_ALIGN(hlen)); left >= NLA_HDRLEN && a->nla_len >= NLA_HDRLEN;
         left -= NLA_ALIGN(a->nla_len), a = (struct nlattr *)((char *)a + NLA_ALIGN(a->nla_len)))
        if (a->nla_type == type) { if (len) *len = a->nla_len - NLA_HDRLEN; return (char *)a + NLA_HDRLEN; }
    return NULL;
}
static inline int nl_talk(int fd, struct nlmsghdr *m, struct nlmsghdr *r, size_t rlen) {
    if (send(fd, m, m->nlmsg_len, 0) < 0) return -errno;
    for (;;) {
        ssize_t n = recv(fd, r, rlen, 0);
        if (n < 0) return -errno;
        if (r->nlmsg_type == NLMSG_ERROR) return ((struct nlmsgerr *)NLMSG_DATA(r))->error;
        if (r->nlmsg_seq == m->nlmsg_seq) return 0; // a reply
    }
}

// one rtnetlink request with its family header; the reply, if any, lands in r
static inline void rt_init(nl_msg *m, int type, int flags, const void *hdr, int hlen) {
    memset(m, 0, sizeof *m);
    m->n.nlmsg_len = NLMSG_LENGTH(hlen), m->n.nlmsg_type = (uint16_t)type, m->n.nlmsg_flags = (uint16_t)(NLM_F_REQUEST | flags);
    memcpy(NLMSG_DATA(&m->n), hdr, (size_t)hlen);
}
static inline int rt_req(nl_msg *m, nl_msg *r) {
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE), err;
    if (fd < 0) return -errno;
    err = nl_talk(fd, &m->n, &r->n, sizeof *r);
    close(fd);
    return err;
}
// "address[/length]", IPv4 or IPv6: the family, or 0 if invalid
static inline int rt_prefix(const char *s, unsigned char a[16], int *plen) {
    char b[64], *l, *end = NULL;
    snprintf(b, sizeof b, "%s", s);
    if ((l = strchr(b, '/'))) *l++ = 0;
    int f = strchr(b, ':') ? AF_INET6 : AF_INET, max = f == AF_INET ? 32 : 128;
    long n = l ? strtol(l, &end, 10) : max;
    if (inet_pton(f, b, a) != 1 || (l && (end == l || *end)) || n < 0 || n > max) return 0;
    *plen = (int)n;
    return f;
}

// a new link of a kind (the kernel path's "axis")
static inline int rt_link_add(const char *ifn, const char *kind) {
    nl_msg m, r;
    struct ifinfomsg h = {.ifi_family = AF_UNSPEC};
    struct { struct nlattr a; char k[12]; } info = {{(uint16_t)(NLA_HDRLEN + strlen(kind) + 1), IFLA_INFO_KIND}, {0}};
    snprintf(info.k, sizeof info.k, "%s", kind);
    rt_init(&m, RTM_NEWLINK, NLM_F_ACK | NLM_F_CREATE | NLM_F_EXCL, &h, sizeof h);
    nl_put(&m.n, IFLA_IFNAME, ifn, (int)strlen(ifn) + 1), nl_put(&m.n, IFLA_LINKINFO, &info, NLA_ALIGN(info.a.nla_len));
    return rt_req(&m, &r);
}
// RTM_DELLINK, or RTM_NEWLINK: the link up with an MTU
static inline int rt_link_set(int type, unsigned ifi, unsigned mtu) {
    nl_msg m, r;
    struct ifinfomsg h = {.ifi_family = AF_UNSPEC, .ifi_index = (int)ifi, .ifi_flags = IFF_UP, .ifi_change = IFF_UP};
    rt_init(&m, type, NLM_F_ACK, &h, sizeof h);
    if (mtu) nl_put(&m.n, IFLA_MTU, &mtu, 4);
    return rt_req(&m, &r);
}
// RTM_NEWADDR or RTM_DELADDR: an address with its prefix on the link, no peer address (wg-quick's way);
// RTM_NEWROUTE or RTM_DELROUTE: a prefix through the link, and a gateway if given
static inline int rt_set(int type, unsigned ifi, const char *prefix, const unsigned char *gw) {
    nl_msg m, r;
    unsigned char a[16];
    int plen, f = rt_prefix(prefix, a, &plen), n = f == AF_INET ? 4 : 16, add = NLM_F_ACK | NLM_F_CREATE | NLM_F_EXCL;
    if (!f) return -EINVAL;
    if (type == RTM_NEWADDR || type == RTM_DELADDR) {
        struct ifaddrmsg h = {.ifa_family = (uint8_t)f, .ifa_prefixlen = (uint8_t)plen, .ifa_index = ifi};
        rt_init(&m, type, type == RTM_NEWADDR ? add : NLM_F_ACK, &h, sizeof h);
        nl_put(&m.n, IFA_LOCAL, a, n), nl_put(&m.n, IFA_ADDRESS, a, n);
    } else {
        struct rtmsg h = {.rtm_family = (uint8_t)f, .rtm_dst_len = (uint8_t)plen, .rtm_table = RT_TABLE_MAIN, .rtm_protocol = RTPROT_BOOT,
                          .rtm_scope = gw || f == AF_INET6 ? RT_SCOPE_UNIVERSE : RT_SCOPE_LINK, .rtm_type = RTN_UNICAST};
        rt_init(&m, type, type == RTM_NEWROUTE ? add : NLM_F_ACK, &h, sizeof h);
        nl_put(&m.n, RTA_DST, a, n), nl_put(&m.n, RTA_OIF, &ifi, 4);
        if (gw) nl_put(&m.n, RTA_GATEWAY, gw, n);
    }
    return rt_req(&m, &r);
}
#endif
