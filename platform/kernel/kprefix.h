// Userspace only. Shared by the kernel-mode service and static-key test tools.
#pragma once
#include "axis_kif.h"

static int km_prefix(const char *text, axis_kif_prefix *x) {
    char buf[64], *end;
    if (strlen(text) >= sizeof buf) return -1;
    memcpy(buf, text, strlen(text) + 1);
    char *slash = strchr(buf, '/');
    if (slash) *slash++ = 0;
    int v6 = strchr(buf, ':') != NULL, max = v6 ? 128 : 32;
    long bits = slash ? strtol(slash, &end, 10) : max;
    if ((slash && (end == slash || *end)) || bits < 0 || bits > max ||
        inet_pton(v6 ? AF_INET6 : AF_INET, buf, x->addr) != 1) return -1;
    x->cidr = (uint32_t)bits, x->family = v6 ? 6 : 4;
    return 0;
}

// Static-key tools take numeric endpoints, with brackets around IPv6.
static inline int km_endpoint(char *host, axis_kif_ep *ep) {
    char *port = strrchr(host, ':'), *end;
    if (!port) return -1;
    *port++ = 0;
    unsigned long n = strtoul(port, &end, 10);
    if (!n || n > 65535 || *end) return -1;
    ep->port = htons((axis_u16)n);
    ep->family = *host == '[' ? 6 : 4;
    if (ep->family == 6) {
        char *close = strchr(++host, ']');
        if (!close || close[1]) return -1;
        *close = 0;
    }
    return inet_pton(ep->family == 6 ? AF_INET6 : AF_INET, host, ep->addr) == 1 ? 0 : -1;
}

static inline void km_ep_str(const axis_kif_ep *ep, char *s, size_t n) {
    char a[INET6_ADDRSTRLEN] = "-";
    if (ep->family) inet_ntop(ep->family == 6 ? AF_INET6 : AF_INET, ep->addr, a, sizeof a);
    snprintf(s, n, ep->family == 6 ? "[%s]:%u" : "%s:%u", a, (unsigned)ntohs(ep->port));
}
