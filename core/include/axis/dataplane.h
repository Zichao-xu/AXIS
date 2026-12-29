/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// AXIS data plane: transport packets for one keypair. I/O-free: the caller owns sockets,
// TUN devices, threads and time. Batch-shaped API (E007: batching pays off only when it
// amortises locks/syscalls, so the replay window is committed once per batch).
//
// Wire format of a data packet (all little-endian):
//   0      1        4               8                16            16+len
//   | type | ver 0 0 | receiver idx | counter (u64)  | ciphertext  | tag (16) |
// The 16-byte header is the AEAD associated data; counter is the AEAD nonce.
// Lanes (D006): counter = lane (top 8 bits) || sequence (low 56 bits). Each lane has its own
// send counter and its own receive replay window, so parallel senders share no counter and
// parallel receivers share no window; nonces stay unique per key because the lane is part of
// the counter. A receiver accepts lanes 0 .. AXIS_LANES-1.
#pragma once
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "axis/aead.h"

static inline void axis_put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
static inline uint32_t axis_get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline void axis_put64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static inline uint64_t axis_get64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

#define AXIS_PROTOCOL_VERSION 247 // byte 1 of every message
#define AXIS_MSG_DATA 4
#define AXIS_HDR_LEN 16
#define AXIS_OVERHEAD (AXIS_HDR_LEN + AXIS_TAG_LEN)

#define AXIS_LANES 16
#define AXIS_LANE_SHIFT 56
#define AXIS_SEQ_MASK ((1ULL << AXIS_LANE_SHIFT) - 1)
// per-lane sequence limits (WireGuard's, scaled to 56 bits; the 120 s rekey comes first anyway)
#define AXIS_REKEY_AFTER_MESSAGES (1ULL << 52)
#define AXIS_REJECT_AFTER_MESSAGES ((1ULL << AXIS_LANE_SHIFT) - (1ULL << 13))

#ifndef AXIS_REPLAY_BITS
#define AXIS_REPLAY_BITS 4096 // per lane: covers a receive pipeline that opens up to 4 x 512 packets out of order (D007)
#endif
#define AXIS_REPLAY_WORDS (AXIS_REPLAY_BITS / 64)

typedef struct {
    uint64_t top; // highest sequence accepted so far (+1 to distinguish "none")
    uint64_t bitmap[AXIS_REPLAY_WORDS];
} axis_replay;

typedef struct {
    _Alignas(64) _Atomic uint64_t tx_next; // next sequence to send on this lane
    atomic_flag lock;                       // guards rx (receive workers of this lane)
    axis_replay rx;
} axis_lane;

typedef struct axis_keypair {
    axis_aead tx, rx;
    uint32_t local_index;  // we receive packets addressed to this index
    uint32_t remote_index; // we address packets to the peer with this index
    axis_lane lane[AXIS_LANES];
} axis_keypair;

// A packet buffer. For seal: payload at data + AXIS_HDR_LEN, len = payload length;
// cap >= len + AXIS_OVERHEAD. After seal, len = wire length.
// For open: data = wire packet, len = wire length. After a successful open the payload is
// at data + AXIS_HDR_LEN and len = payload length.
typedef struct {
    uint8_t *data;
    uint32_t len;
    uint32_t cap;
} axis_buf;

enum { AXIS_OK = 0, AXIS_EFORMAT = 1, AXIS_EINDEX = 2, AXIS_EREPLAY = 3, AXIS_EAUTH = 4, AXIS_EEXHAUSTED = 5 };

// tx_first_seq: first sequence on every lane (tests start near the limit)
int axis_keypair_init(axis_keypair *kp, const uint8_t tx_key[AXIS_KEY_LEN], const uint8_t rx_key[AXIS_KEY_LEN],
                      uint32_t local_index, uint32_t remote_index, uint64_t tx_first_seq);
void axis_keypair_wipe(axis_keypair *kp);

// Seals bufs[0..n) in place on lane 0. Returns how many were sealed (fewer than n only when
// the lane's sequence space is exhausted; the caller must then rekey).
size_t axis_seal_batch(axis_keypair *kp, axis_buf *bufs, size_t n);

// Opens bufs[0..n) in place; status[i] is AXIS_OK or an error code. Returns the number of
// packets accepted. Replay state is updated only for authenticated packets.
size_t axis_open_batch(axis_keypair *kp, axis_buf *bufs, size_t n, uint8_t *status);

// Multi-core variants: each worker passes its own AEAD copy (axis_aead_copy of kp->tx /
// kp->rx). Sealing takes one atomic on the chosen lane per batch; opening takes each
// packet's lane lock once per run of same-lane packets. Senders on different lanes and
// receivers of different lanes touch no shared state.
size_t axis_seal_batch_on(axis_keypair *kp, axis_aead *tx, unsigned lane, axis_buf *bufs, size_t n);
size_t axis_open_batch_on(axis_keypair *kp, axis_aead *rx, axis_buf *bufs, size_t n, uint8_t *status);

// Demultiplexing helper: returns 0 and the receiver index if buf looks like a data packet.
int axis_peek_index(const uint8_t *data, size_t len, uint32_t *receiver_index);

// Highest sequence used on any lane (for the message-count rekey trigger).
uint64_t axis_keypair_tx_used(const axis_keypair *kp);

// Replay window primitives over one lane's sequences (exposed for tests and pipelines).
int axis_replay_check(const axis_replay *r, uint64_t seq);  // 1 = acceptable
int axis_replay_commit(axis_replay *r, uint64_t seq);       // 1 = accepted and recorded

// Resequencing (D010, E020): one lane's opened packets delivered in sequence order. Paths that
// hand one flow to several CPUs at once (virtual switches, RSS spreading, parallel receive
// workers) deliver it interleaved, and TCP takes reordering for loss. Use after authentication:
// only authenticated sequences may steer it. A gap waits until `wait` has passed (caller's
// clock, any unit) or until it spans the window, then is skipped as lost; a packet less than a
// window behind goes up at once, one further back starts over (a new key restarts each lane at
// 0). Packets are opaque pointers; no I/O, no clock. Not thread-safe: one drainer per lane.
#define AXIS_RESEQ_WINDOW 256
typedef struct {
    uint64_t next;   // next sequence to deliver
    uint64_t since;  // when the oldest gap opened
    uint32_t held;
    int init;
    void *hold[AXIS_RESEQ_WINDOW];
    uint64_t seq[AXIS_RESEQ_WINDOW];
} axis_reseq;

// Takes n packets (pkt[i] with sequence seq[i], in arrival order) and appends those now in order
// to out (room for n + AXIS_RESEQ_WINDOW); also releases a gap that has waited `wait` by `now`.
// Returns how many it appended.
size_t axis_reseq_push(axis_reseq *r, void *const *pkt, const uint64_t *seq, size_t n, uint64_t now, uint64_t wait,
                       void **out);
// Releases what a gap holds once it has waited `wait` (all of it if force), in order.
size_t axis_reseq_flush(axis_reseq *r, uint64_t now, uint64_t wait, int force, void **out);

// Known-answer test of the AEAD this build uses (D009, D010: kernel drivers run it at load and
// refuse to start on a mismatch; tests run it too). AES-256-GCM, key 00..1f, nonce 0^32 ||
// LE64(7), AAD a0..af, plaintext (7 i) mod 256, 14 lengths 0..4096; tags from an independent
// implementation. scratch: AXIS_SELFTEST_SCRATCH bytes, 16-byte aligned. In a kernel, call it
// inside a SIMD section. Returns 0 if every tag matches and every open round-trips.
#define AXIS_SELFTEST_SCRATCH (sizeof(axis_aead) + 4096)
int axis_aead_selftest(uint8_t *scratch);
