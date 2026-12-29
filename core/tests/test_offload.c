// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Offload round trip: TSO packet -> split -> (interleave two flows) -> GRO -> split again
// must reproduce the first split byte for byte; every segment's checksums are checked with
// an independent RFC 1071 implementation.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "axis/offload.h"

static uint16_t ref_csum(const uint8_t *pre, size_t pn, const uint8_t *p, size_t n) {
    uint32_t s = 0;
    for (size_t i = 0; i + 1 < pn; i += 2) s += (uint32_t)(pre[i] << 8 | pre[i + 1]);
    for (size_t i = 0; i < n; i += 2) s += (uint32_t)(p[i] << 8 | (i + 1 < n ? p[i + 1] : 0));
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return (uint16_t)s;
}

static void check_seg(const uint8_t *o, uint32_t len) {
    int v4 = (o[0] >> 4) == 4;
    uint8_t proto = v4 ? o[9] : o[6];
    size_t iphl = v4 ? 20 : 40;
    uint8_t ph[40] = {0};
    size_t pn;
    uint32_t tl = len - (uint32_t)iphl;
    if (v4) {
        assert(ref_csum(NULL, 0, o, 20) == 0xffff);
        memcpy(ph, o + 12, 8), ph[9] = proto, ph[10] = (uint8_t)(tl >> 8), ph[11] = (uint8_t)tl, pn = 12;
    } else {
        memcpy(ph, o + 8, 32), ph[34] = (uint8_t)(tl >> 8), ph[35] = (uint8_t)tl, ph[39] = proto, pn = 40;
    }
    if (proto == 17) assert((uint32_t)(o[iphl + 4] << 8 | o[iphl + 5]) == tl && (o[iphl + 6] | o[iphl + 7]));
    assert(ref_csum(ph, pn, o + iphl, tl) == 0xffff);
}

static size_t make(uint8_t *p, int v4, size_t pay, uint8_t seed) {
    size_t iphl = v4 ? 20 : 40, thl = 32, len = iphl + thl + pay;
    memset(p, 0, iphl + thl);
    if (v4) {
        p[0] = 0x45, p[2] = (uint8_t)(len >> 8), p[3] = (uint8_t)len, p[4] = 0x12, p[6] = 0x40, p[8] = 64, p[9] = 6;
        memcpy(p + 12, "\x0a\x4f\x00\x02\x0a\x4f\x00\x01", 8);
    } else {
        p[0] = 0x60, p[4] = (uint8_t)((len - 40) >> 8), p[5] = (uint8_t)(len - 40), p[6] = 6, p[7] = 64;
        for (int i = 0; i < 32; i++) p[8 + i] = (uint8_t)(0xfd + i);
    }
    uint8_t *t = p + iphl;
    t[0] = 0x14, t[1] = 0x51, t[2] = 0xc3, t[3] = seed;            // ports
    t[4] = 0xff, t[5] = 0xff, t[6] = 0xf0, t[7] = 0x00;             // seq wraps mid-burst
    t[8] = 1, t[11] = 9, t[12] = (uint8_t)(thl / 4) << 4, t[13] = 0x18, t[14] = 0x08; // ack, doff, ACK|PSH, window
    t[20] = 1, t[21] = 1, t[22] = 8, t[23] = 10, t[27] = seed, t[31] = 7; // NOP NOP TS
    for (size_t i = 0; i < pay; i++) p[iphl + thl + i] = (uint8_t)(i * 7 + seed);
    return len;
}

#define MAXSEG 64
static uint8_t segmem[2][MAXSEG][2048];

static int split(const uint8_t *pkt, size_t len, uint16_t mss, int v4, uint8_t *const *out, uint32_t *ol) {
    axis_vnet_hdr h = {.flags = AXIS_VNET_F_NEEDS_CSUM, .gso_type = v4 ? AXIS_VNET_GSO_TCPV4 : AXIS_VNET_GSO_TCPV6,
                       .gso_size = mss, .csum_start = v4 ? 20 : 40, .csum_offset = 16};
    return axis_gso_split(&h, pkt, len, out, ol, MAXSEG, 2048);
}

// UDP (USO): a GSO datagram -> split -> interleaved with a second UDP flow (other port)
// and a TCP-like stray -> GRO with udp set -> split again reproduces the first split
static int udp_round_trip(int v4) {
    static uint8_t a[70000], big[70000], copy[MAXSEG * 2][2048];
    size_t iphl = v4 ? 20 : 40, seg = 36, nseg = 40, last = 20, pay = seg * (nseg - 1) + last, len = iphl + 8 + pay;
    memset(a, 0, iphl + 8);
    if (v4) {
        a[0] = 0x45, a[2] = (uint8_t)(len >> 8), a[3] = (uint8_t)len, a[4] = 0x34, a[6] = 0x40, a[8] = 64, a[9] = 17;
        memcpy(a + 12, "\x0a\x4f\x00\x02\x0a\x4f\x00\x01", 8);
    } else {
        a[0] = 0x60, a[4] = (uint8_t)((len - 40) >> 8), a[5] = (uint8_t)(len - 40), a[6] = 17, a[7] = 64;
        for (int i = 0; i < 32; i++) a[8 + i] = (uint8_t)(0xfd + i);
    }
    uint8_t *u = a + iphl;
    u[0] = 0x14, u[1] = 0x51, u[2] = 0xc3, u[3] = 0x50, u[4] = (uint8_t)((8 + pay) >> 8), u[5] = (uint8_t)(8 + pay);
    for (size_t i = 0; i < pay; i++) a[iphl + 8 + i] = (uint8_t)(i * 13 + 1);
    axis_vnet_hdr h = {.flags = AXIS_VNET_F_NEEDS_CSUM, .gso_type = AXIS_VNET_GSO_UDP_L4, .gso_size = (uint16_t)seg,
                       .csum_start = (uint16_t)iphl, .csum_offset = 6};
    uint8_t *o[MAXSEG];
    uint32_t ol[MAXSEG];
    for (int i = 0; i < MAXSEG; i++) o[i] = segmem[0][i];
    int ns = axis_gso_split(&h, a, len, o, ol, MAXSEG, 2048);
    assert(ns == (int)nseg && ol[ns - 1] == iphl + 8 + last);
    for (int i = 0; i < ns; i++) check_seg(o[i], ol[i]);
    // batch: flow A segments, with a datagram of flow B (other source port) after each 10th
    uint8_t *pk[MAXSEG * 2];
    uint32_t pl[MAXSEG * 2];
    size_t n = 0, nb = 0;
    for (int i = 0; i < ns; i++) {
        memcpy(copy[n], o[i], ol[i]), pk[n] = copy[n], pl[n] = ol[i], n++;
        if (i % 10 == 9) {
            memcpy(copy[n], o[0], ol[0]), copy[n][iphl + 1] = 0x52, pk[n] = copy[n], pl[n] = ol[0], n++, nb++;
        }
    }
    axis_gro_group g[MAXSEG * 2];
    uint16_t next[MAXSEG * 2];
    assert(axis_gro(pk, pl, n, 0, g, next) == n); // UDP stays single without USO
    size_t ng = axis_gro(pk, pl, n, 1, g, next);
    assert(ng == 2 && g[0].count == ns && g[1].count == nb && g[0].vh.gso_type == AXIS_VNET_GSO_UDP_L4);
    size_t bl = 0;
    for (uint16_t j = g[0].head; j != AXIS_GRO_END; j = next[j]) {
        size_t off = j == g[0].head ? 0 : g[0].hdrlen;
        memcpy(big + bl, pk[j] + off, pl[j] - off), bl += pl[j] - off;
    }
    assert(bl == len);
    uint8_t *o2[MAXSEG];
    uint32_t l2[MAXSEG];
    for (int i = 0; i < MAXSEG; i++) o2[i] = segmem[1][i];
    assert(axis_gso_split(&g[0].vh, big, bl, o2, l2, MAXSEG, 2048) == ns);
    for (int i = 0; i < ns; i++) assert(l2[i] == ol[i] && !memcmp(o2[i], o[i], ol[i]));
    return ns;
}

int main(void) {
    static uint8_t a[70000], b[70000], big[70000];
    size_t la = make(a, 1, 60000, 3), lb = make(b, 0, 20000, 5);
    uint8_t *oa[MAXSEG], *ob[MAXSEG];
    uint32_t la_[MAXSEG], lb_[MAXSEG];
    for (int i = 0; i < MAXSEG; i++) oa[i] = segmem[0][i], ob[i] = segmem[1][i];
    int na = split(a, la, 1368, 1, oa, la_), nb = split(b, lb, 1348, 0, ob, lb_);
    assert(na == 44 && nb == 15);
    for (int i = 0; i < na; i++) check_seg(oa[i], la_[i]);
    for (int i = 0; i < nb; i++) check_seg(ob[i], lb_[i]);
    assert(!(oa[0][33] & 0x08) && (oa[na - 1][33] & 0x08)); // PSH only on the last segment

    // interleave the two flows plus one non-TCP packet, as a receive batch would
    static uint8_t copy[MAXSEG * 2 + 1][2048];
    uint8_t *pk[MAXSEG * 2 + 1];
    uint32_t pl[MAXSEG * 2 + 1];
    size_t n = 0;
    for (int i = 0; i < na || i < nb; i++) {
        if (i < na) memcpy(copy[n], oa[i], la_[i]), pl[n] = la_[i], pk[n] = copy[n], n++;
        if (i < nb) memcpy(copy[n], ob[i], lb_[i]), pl[n] = lb_[i], pk[n] = copy[n], n++;
        if (i == 3) memset(copy[n], 0x45, 60), pl[n] = 60, pk[n] = copy[n], n++;
    }
    axis_gro_group g[MAXSEG * 2 + 1];
    uint16_t next[MAXSEG * 2 + 1];
    size_t ng = axis_gro(pk, pl, n, 0, g, next);
    assert(ng == 3);
    int seen = 0;
    for (size_t k = 0; k < ng; k++) {
        if (g[k].count == 1) { assert(pl[g[k].head] == 60); continue; }
        size_t len = 0;
        for (uint16_t j = g[k].head; j != AXIS_GRO_END; j = next[j]) {
            size_t off = j == g[k].head ? 0 : g[k].hdrlen;
            memcpy(big + len, pk[j] + off, pl[j] - off);
            len += pl[j] - off;
        }
        int v4 = (big[0] >> 4) == 4;
        uint8_t *const *ref = v4 ? oa : ob;
        uint32_t *rl = v4 ? la_ : lb_;
        uint8_t *o2[MAXSEG];
        uint32_t l2[MAXSEG];
        static uint8_t m2[MAXSEG][2048];
        for (int i = 0; i < MAXSEG; i++) o2[i] = m2[i];
        int c = axis_gso_split(&g[k].vh, big, len, o2, l2, MAXSEG, 2048);
        assert(c == (v4 ? na : nb) && c == g[k].count);
        for (int i = 0; i < c; i++) assert(l2[i] == rl[i] && !memcmp(o2[i], ref[i], l2[i]));
        seen |= v4 ? 1 : 2;
    }
    assert(seen == 3);
    int nu = udp_round_trip(1) + udp_round_trip(0);
    printf("offload: all passed (TCP: v4 %d segs, v6 %d segs, %zu groups; UDP: %d segs)\n", na, nb, ng, nu);
    return 0;
}
