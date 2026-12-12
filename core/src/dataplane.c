#include <string.h>

#include "axis/dataplane.h"

static inline void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
static inline uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline void put64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static inline uint64_t get64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

int axis_keypair_init(axis_keypair *kp, const uint8_t tx_key[AXIS_KEY_LEN], const uint8_t rx_key[AXIS_KEY_LEN],
                      uint32_t local_index, uint32_t remote_index, uint64_t tx_first_seq) {
    memset(kp, 0, sizeof *kp);
    if (axis_aead_init(&kp->tx, tx_key) || axis_aead_init(&kp->rx, rx_key)) return -1;
    kp->local_index = local_index;
    kp->remote_index = remote_index;
    for (int l = 0; l < AXIS_LANES; l++) {
        atomic_init(&kp->lane[l].tx_next, tx_first_seq);
        atomic_flag_clear(&kp->lane[l].lock);
    }
    return 0;
}

uint64_t axis_keypair_tx_used(const axis_keypair *kp) {
    uint64_t m = 0;
    for (int l = 0; l < AXIS_LANES; l++) {
        uint64_t v = atomic_load_explicit(&((axis_keypair *)kp)->lane[l].tx_next, memory_order_relaxed);
        if (v > m) m = v;
    }
    return m;
}

void axis_keypair_wipe(axis_keypair *kp) {
    axis_aead_wipe(&kp->tx);
    axis_aead_wipe(&kp->rx);
    memset(kp, 0, sizeof *kp);
}

size_t axis_seal_batch(axis_keypair *kp, axis_buf *bufs, size_t n) { return axis_seal_batch_on(kp, &kp->tx, 0, bufs, n); }

size_t axis_seal_batch_on(axis_keypair *kp, axis_aead *tx, unsigned lane, axis_buf *bufs, size_t n) {
    if (!n || lane >= AXIS_LANES) return 0;
    // one atomic per batch on this lane only (SN01, E007 F3, D006)
    uint64_t base = atomic_fetch_add_explicit(&kp->lane[lane].tx_next, n, memory_order_relaxed);
    if (base >= AXIS_REJECT_AFTER_MESSAGES) return 0;
    if (base + n > AXIS_REJECT_AFTER_MESSAGES) n = (size_t)(AXIS_REJECT_AFTER_MESSAGES - base);
    for (size_t i = 0; i < n; i++) {
        axis_buf *b = &bufs[i];
        uint8_t *h = b->data;
        uint32_t len = b->len;
        uint64_t ctr = (uint64_t)lane << AXIS_LANE_SHIFT | (base + i);
        h[0] = AXIS_MSG_DATA, h[1] = AXIS_PROTOCOL_VERSION, h[2] = h[3] = 0;
        put32(h + 4, kp->remote_index);
        put64(h + 8, ctr);
        axis_aead_seal(tx, ctr, h, AXIS_HDR_LEN, h + AXIS_HDR_LEN, h + AXIS_HDR_LEN, len,
                       h + AXIS_HDR_LEN + len);
        b->len = len + AXIS_OVERHEAD;
    }
    return n;
}

int axis_peek_index(const uint8_t *data, size_t len, uint32_t *receiver_index) {
    if (len < AXIS_OVERHEAD || data[0] != AXIS_MSG_DATA || data[1] != AXIS_PROTOCOL_VERSION || data[2] | data[3]) return -1;
    *receiver_index = get32(data + 4);
    return 0;
}

// ---- replay window (RFC 6479 style, as WireGuard's counter.c) ----
// top holds (highest accepted counter + 1); 0 means nothing accepted yet.

int axis_replay_check(const axis_replay *r, uint64_t c) {
    if (c >= AXIS_REJECT_AFTER_MESSAGES) return 0;
    if (r->top == 0 || c >= r->top) return 1; // newer than anything seen
    if (r->top - 1 - c >= AXIS_REPLAY_BITS - 64) return 0; // too old
    return !(r->bitmap[(c / 64) % AXIS_REPLAY_WORDS] >> (c % 64) & 1);
}

int axis_replay_commit(axis_replay *r, uint64_t c) {
    if (!axis_replay_check(r, c)) return 0;
    if (r->top == 0 || c >= r->top) {
        uint64_t cur = r->top ? (r->top - 1) / 64 : c / 64, idx = c / 64;
        if (r->top == 0) {
            memset(r->bitmap, 0, sizeof r->bitmap);
        } else {
            uint64_t diff = idx - cur;
            if (diff > AXIS_REPLAY_WORDS) diff = AXIS_REPLAY_WORDS;
            for (uint64_t i = 1; i <= diff; i++) r->bitmap[(cur + i) % AXIS_REPLAY_WORDS] = 0;
        }
        r->top = c + 1;
    }
    r->bitmap[(c / 64) % AXIS_REPLAY_WORDS] |= 1ULL << (c % 64);
    return 1;
}

size_t axis_open_batch(axis_keypair *kp, axis_buf *bufs, size_t n, uint8_t *status) {
    return axis_open_batch_on(kp, &kp->rx, bufs, n, status);
}

// Authenticate the whole batch without touching shared state, then commit every
// authenticated sequence into its lane's window, taking the lane lock once per run of
// same-lane packets (H-DP-07, D006). A duplicate, inside the batch or against another
// worker, is caught at commit; no unlocked pre-check, so no data race.
size_t axis_open_batch_on(axis_keypair *kp, axis_aead *rx, axis_buf *bufs, size_t n, uint8_t *status) {
    for (size_t i = 0; i < n; i++) {
        axis_buf *b = &bufs[i];
        uint32_t idx;
        if (axis_peek_index(b->data, b->len, &idx)) { status[i] = AXIS_EFORMAT; continue; }
        if (idx != kp->local_index) { status[i] = AXIS_EINDEX; continue; }
        if (get64(b->data + 8) >> AXIS_LANE_SHIFT >= AXIS_LANES) { status[i] = AXIS_EFORMAT; continue; }
        uint32_t len = b->len - AXIS_OVERHEAD;
        uint8_t *h = b->data;
        if (axis_aead_open(rx, get64(h + 8), h, AXIS_HDR_LEN, h + AXIS_HDR_LEN, h + AXIS_HDR_LEN, len,
                           h + AXIS_HDR_LEN + len)) {
            status[i] = AXIS_EAUTH;
            continue;
        }
        status[i] = AXIS_OK;
    }
    size_t ok = 0;
    axis_lane *held = NULL;
    for (size_t i = 0; i < n; i++) {
        if (status[i] != AXIS_OK) continue;
        uint64_t c = get64(bufs[i].data + 8);
        axis_lane *l = &kp->lane[c >> AXIS_LANE_SHIFT];
        if (l != held) {
            if (held) atomic_flag_clear_explicit(&held->lock, memory_order_release);
            while (atomic_flag_test_and_set_explicit(&l->lock, memory_order_acquire)) {}
            held = l;
        }
        if (!axis_replay_commit(&l->rx, c & AXIS_SEQ_MASK)) { status[i] = AXIS_EREPLAY; continue; }
        bufs[i].len -= AXIS_OVERHEAD;
        ok++;
    }
    if (held) atomic_flag_clear_explicit(&held->lock, memory_order_release);
    return ok;
}

// everything held, in sequence order; next moves past the last
static size_t reseq_release(axis_reseq *r, void **out) {
    size_t n = 0;
    for (unsigned k = 0; r->held && k < AXIS_RESEQ_WINDOW; k++, r->next++) {
        unsigned i = (unsigned)(r->next % AXIS_RESEQ_WINDOW);
        if (r->hold[i] && r->seq[i] == r->next) out[n++] = r->hold[i], r->hold[i] = NULL, r->held--;
    }
    return n;
}

size_t axis_reseq_flush(axis_reseq *r, uint64_t now, uint64_t wait, int force, void **out) {
    if (!r->held || (!force && now - r->since < wait)) return 0;
    return reseq_release(r, out);
}

size_t axis_reseq_push(axis_reseq *r, void *const *pkt, const uint64_t *seq, size_t n, uint64_t now, uint64_t wait,
                       void **out) {
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
        uint64_t s = seq[i];
        if (!r->init) r->next = s, r->init = 1;
        if (s < r->next) { out[m++] = pkt[i]; continue; } // behind a skipped gap
        if (s - r->next >= AXIS_RESEQ_WINDOW) m += reseq_release(r, out + m), r->next = s; // beyond the window
        unsigned k = (unsigned)(s % AXIS_RESEQ_WINDOW);
        if (s != r->next) {
            if (r->hold[k]) { out[m++] = pkt[i]; continue; } // cannot happen after the replay window; never lose it
            r->hold[k] = pkt[i], r->seq[k] = s;
            if (!r->held++) r->since = now;
            continue;
        }
        out[m++] = pkt[i], r->next++;
        for (k = (unsigned)(r->next % AXIS_RESEQ_WINDOW); r->held && r->hold[k] && r->seq[k] == r->next;
             k = (unsigned)(r->next % AXIS_RESEQ_WINDOW))
            out[m++] = r->hold[k], r->hold[k] = NULL, r->held--, r->next++;
        if (r->held) r->since = now; // the gap that remains is newer
    }
    return m + axis_reseq_flush(r, now, wait, 0, out + m);
}

static const uint16_t kat_len[] = { 0, 1, 15, 16, 17, 64, 95, 96, 255, 256, 288, 511, 1420, 4096 };
static const uint8_t kat_tag[][16] = {
    { 0x74, 0x6e, 0xc1, 0x79, 0x35, 0x4c, 0x8d, 0x9f, 0xcf, 0x34, 0x63, 0x8c, 0x7c, 0x29, 0x94, 0x68 },
    { 0xf7, 0xdb, 0x8e, 0x67, 0xaa, 0x0b, 0x78, 0x14, 0x2b, 0x90, 0x06, 0xe2, 0x6d, 0xf2, 0x0b, 0xf3 },
    { 0xa5, 0x36, 0xf8, 0x7f, 0xfb, 0x36, 0x72, 0xbe, 0x21, 0x23, 0xfb, 0x14, 0xda, 0xb7, 0x92, 0x80 },
    { 0x4f, 0xda, 0xec, 0x91, 0x7a, 0x8b, 0x6b, 0xee, 0x89, 0x79, 0x20, 0xa4, 0xa8, 0x9b, 0xfa, 0x7d },
    { 0xab, 0x27, 0xb0, 0xee, 0xe9, 0x84, 0x42, 0x2c, 0x2d, 0x13, 0x08, 0x19, 0xf4, 0x22, 0xc3, 0x36 },
    { 0xfb, 0x70, 0x0d, 0x05, 0xa5, 0x85, 0xed, 0xd2, 0xb6, 0xf9, 0x9e, 0x96, 0xb3, 0xe8, 0xd1, 0x1c },
    { 0x6b, 0x76, 0x65, 0x95, 0xd7, 0x80, 0xad, 0x9f, 0x36, 0x29, 0x53, 0xde, 0x48, 0xa4, 0x3c, 0xd7 },
    { 0x10, 0xab, 0x0c, 0x6e, 0x66, 0xf8, 0xec, 0x33, 0x84, 0xaf, 0xed, 0xbe, 0x1a, 0xf5, 0xe0, 0xe3 },
    { 0xd7, 0x89, 0xc6, 0xba, 0x52, 0x47, 0x8f, 0xc6, 0xf2, 0x51, 0x75, 0x8b, 0x01, 0xe6, 0xbb, 0x46 },
    { 0x48, 0x98, 0x01, 0x6c, 0xe6, 0xe6, 0x5a, 0x6f, 0xad, 0xc0, 0x07, 0x8f, 0xca, 0x97, 0x2e, 0x50 },
    { 0x4a, 0x28, 0xec, 0x61, 0x17, 0xc8, 0x9c, 0x15, 0x26, 0xbf, 0x2c, 0x84, 0x61, 0xf3, 0xf3, 0xb5 },
    { 0x7e, 0xa6, 0x1f, 0xf9, 0x29, 0x7c, 0x1d, 0x74, 0xdb, 0xb5, 0xb7, 0x72, 0x0b, 0x11, 0x9a, 0x85 },
    { 0x18, 0xcd, 0xea, 0xa7, 0xb7, 0x51, 0xea, 0xcc, 0x9a, 0x63, 0xb5, 0xd1, 0x1c, 0x8f, 0x71, 0x9a },
    { 0x9a, 0x28, 0x81, 0xc8, 0x47, 0xc5, 0x8b, 0x2f, 0xa2, 0xe7, 0x36, 0x57, 0x4f, 0xa5, 0xe1, 0xd5 },
};

int axis_aead_selftest(uint8_t *scratch) {
    axis_aead *a = (axis_aead *)(void *)scratch;
    uint8_t *buf = scratch + sizeof(axis_aead), key[32], ad[16], tag[16];
    int bad = 0;
    for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
    for (int i = 0; i < 16; i++) ad[i] = (uint8_t)(0xa0 + i);
    if (axis_aead_init(a, key)) return -1;
    for (size_t t = 0; t < sizeof kat_len / sizeof kat_len[0] && !bad; t++) {
        size_t n = kat_len[t];
        for (size_t i = 0; i < n; i++) buf[i] = (uint8_t)(i * 7);
        axis_aead_seal(a, 7, ad, 16, buf, buf, n, tag);
        bad |= memcmp(tag, kat_tag[t], 16) != 0 || axis_aead_open(a, 7, ad, 16, buf, buf, n, tag) != 0;
        for (size_t i = 0; i < n && !bad; i++) bad |= buf[i] != (uint8_t)(i * 7);
    }
    axis_aead_wipe(a);
    return bad ? -1 : 0;
}
