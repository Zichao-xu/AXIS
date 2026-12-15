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
