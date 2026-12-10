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
                      uint32_t local_index, uint32_t remote_index, uint64_t tx_first_counter) {
    memset(kp, 0, sizeof *kp);
    if (axis_aead_init(&kp->tx, tx_key) || axis_aead_init(&kp->rx, rx_key)) return -1;
    kp->local_index = local_index;
    kp->remote_index = remote_index;
    atomic_init(&kp->tx_next, tx_first_counter);
    atomic_flag_clear(&kp->replay_lock);
    return 0;
}

void axis_keypair_wipe(axis_keypair *kp) {
    axis_aead_wipe(&kp->tx);
    axis_aead_wipe(&kp->rx);
    memset(kp, 0, sizeof *kp);
}

size_t axis_seal_batch(axis_keypair *kp, axis_buf *bufs, size_t n) { return axis_seal_batch_on(kp, &kp->tx, bufs, n); }

size_t axis_seal_batch_on(axis_keypair *kp, axis_aead *tx, axis_buf *bufs, size_t n) {
    if (!n) return 0;
    // one atomic per batch: the only serial step of the send path (SN01, E007 F3)
    uint64_t base = atomic_fetch_add_explicit(&kp->tx_next, n, memory_order_relaxed);
    if (base >= AXIS_REJECT_AFTER_MESSAGES) return 0;
    if (base + n > AXIS_REJECT_AFTER_MESSAGES) n = (size_t)(AXIS_REJECT_AFTER_MESSAGES - base);
    for (size_t i = 0; i < n; i++) {
        axis_buf *b = &bufs[i];
        uint8_t *h = b->data;
        uint32_t len = b->len;
        uint64_t ctr = base + i;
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
// authenticated counter under one lock (H-DP-07). A duplicate, inside the batch or against
// another worker, is caught at commit; no unlocked pre-check, so no data race.
size_t axis_open_batch_on(axis_keypair *kp, axis_aead *rx, axis_buf *bufs, size_t n, uint8_t *status) {
    for (size_t i = 0; i < n; i++) {
        axis_buf *b = &bufs[i];
        uint32_t idx;
        if (axis_peek_index(b->data, b->len, &idx)) { status[i] = AXIS_EFORMAT; continue; }
        if (idx != kp->local_index) { status[i] = AXIS_EINDEX; continue; }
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
    while (atomic_flag_test_and_set_explicit(&kp->replay_lock, memory_order_acquire)) {}
    for (size_t i = 0; i < n; i++) {
        if (status[i] != AXIS_OK) continue;
        if (!axis_replay_commit(&kp->replay, get64(bufs[i].data + 8))) { status[i] = AXIS_EREPLAY; continue; }
        bufs[i].len -= AXIS_OVERHEAD;
        ok++;
    }
    atomic_flag_clear_explicit(&kp->replay_lock, memory_order_release);
    return ok;
}
