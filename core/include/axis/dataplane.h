// AXIS data plane: transport packets for one keypair. I/O-free: the caller owns sockets,
// TUN devices, threads and time. Batch-shaped API (E007: batching pays off only when it
// amortises locks/syscalls, so the replay window is committed once per batch).
//
// Wire format of a data packet (all little-endian):
//   0      1        4               8                16            16+len
//   | type | ver 0 0 | receiver idx | counter (u64)  | ciphertext  | tag (16) |
// The 16-byte header is the AEAD associated data; counter is the AEAD nonce.
#pragma once
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "axis/aead.h"

#define AXIS_PROTOCOL_VERSION 1 // byte 1 of every AXIS message (D004)
#define AXIS_MSG_DATA 4
#define AXIS_HDR_LEN 16
#define AXIS_OVERHEAD (AXIS_HDR_LEN + AXIS_TAG_LEN)

// WireGuard's limits (01-wireguard.md §2.4)
#define AXIS_REKEY_AFTER_MESSAGES (1ULL << 60)
#define AXIS_REJECT_AFTER_MESSAGES (UINT64_MAX - (1ULL << 13))

#ifndef AXIS_REPLAY_BITS
#define AXIS_REPLAY_BITS 8192 // overridable for E012 experiments
#endif
#define AXIS_REPLAY_WORDS (AXIS_REPLAY_BITS / 64)

typedef struct {
    uint64_t top; // highest counter accepted so far (+1 to distinguish "none")
    uint64_t bitmap[AXIS_REPLAY_WORDS];
} axis_replay;

typedef struct axis_keypair {
    axis_aead tx, rx;
    uint32_t local_index;  // we receive packets addressed to this index
    uint32_t remote_index; // we address packets to the peer with this index
    _Atomic uint64_t tx_next;
    atomic_flag replay_lock; // replay window is shared by all receive workers
    axis_replay replay;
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

int axis_keypair_init(axis_keypair *kp, const uint8_t tx_key[AXIS_KEY_LEN], const uint8_t rx_key[AXIS_KEY_LEN],
                      uint32_t local_index, uint32_t remote_index, uint64_t tx_first_counter);
void axis_keypair_wipe(axis_keypair *kp);

// Seals bufs[0..n) in place. Returns how many were sealed (fewer than n only when the
// keypair's counter space is exhausted; the caller must then rekey).
size_t axis_seal_batch(axis_keypair *kp, axis_buf *bufs, size_t n);

// Opens bufs[0..n) in place; status[i] is AXIS_OK or an error code. Returns the number of
// packets accepted. Replay state is updated only for authenticated packets.
size_t axis_open_batch(axis_keypair *kp, axis_buf *bufs, size_t n, uint8_t *status);

// Multi-core variants: each worker passes its own AEAD copy (axis_aead_copy of kp->tx /
// kp->rx); the counter is one atomic per batch and the replay window one lock per batch,
// so any number of workers may seal / open on the same keypair concurrently.
size_t axis_seal_batch_on(axis_keypair *kp, axis_aead *tx, axis_buf *bufs, size_t n);
size_t axis_open_batch_on(axis_keypair *kp, axis_aead *rx, axis_buf *bufs, size_t n, uint8_t *status);

// Demultiplexing helper: returns 0 and the receiver index if buf looks like a data packet.
int axis_peek_index(const uint8_t *data, size_t len, uint32_t *receiver_index);

// Replay window primitives (exposed for tests and for parallel pipelines).
int axis_replay_check(const axis_replay *r, uint64_t counter);  // 1 = acceptable
int axis_replay_commit(axis_replay *r, uint64_t counter);       // 1 = accepted and recorded
