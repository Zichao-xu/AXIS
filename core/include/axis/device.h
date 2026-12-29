/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// AXIS device (D004, handshake per D005): one identity, many peers, symmetric handshakes,
// stateless responder (biscuits), cookie DoS defence.
// I/O-free and clock-free. The caller owns sockets, time, the "under load" signal and the
// mapping from inner packets to peers (no routing table here).
//
// Not thread-safe: serialise calls with one lock. A keypair returned by axis_device_tx /
// axis_device_rx holds a reference: it may be used without the lock and must be released
// with axis_keypair_put (no lock needed). A referenced slot is never recycled or wiped.
#pragma once
#include "axis/dataplane.h"
#include "axis/handshake.h"

#define AXIS_REKEY_AFTER_TIME_NS (120ULL * 1000000000ULL)
#define AXIS_REJECT_AFTER_TIME_NS (180ULL * 1000000000ULL)
#define AXIS_REKEY_TIMEOUT_NS (5ULL * 1000000000ULL)
#define AXIS_REKEY_ATTEMPT_TIME_NS (90ULL * 1000000000ULL)
#define AXIS_TAKEOVER_TIME_NS (AXIS_REJECT_AFTER_TIME_NS - 15ULL * 1000000000ULL) // either side rekeys
#define AXIS_COOKIE_SECRET_LIFE_NS (120ULL * 1000000000ULL)
#define AXIS_KEEPALIVE_NS (10ULL * 1000000000ULL) // passive keepalive; dead peer after this + REKEY_TIMEOUT
#define AXIS_PEER_SLOTS 6
#define AXIS_ENDPOINT_MAX 28
// path set (D008): constants are starting points, to be set from testbed measurements (PRINCIPLES 10)
#define AXIS_PATHS 4                              // per peer; RFC 10069: keep the number of paths small
#define AXIS_PROBE_NS (250ULL * 1000000ULL)       // probe interval on each path while a peer has >= 2
#define AXIS_PROBE_LOST 3                         // consecutive unanswered probes: path down
#define AXIS_PROBE_TIMEOUT_MIN_NS (100ULL * 1000000ULL) // a probe is lost after max(3 x SRTT, this) ...
#define AXIS_PROBE_TIMEOUT_NEW_NS (1000ULL * 1000000ULL) // ... or this before the path has an RTT
#define AXIS_PATH_FORGET 20                       // unanswered probes after which a learned path is dropped
#define AXIS_RESET_WINDOW_NS AXIS_REJECT_AFTER_TIME_NS // answer unknown indices with RESET only this long after start

typedef struct {
    uint8_t len;
    uint8_t b[AXIS_ENDPOINT_MAX];
} axis_endpoint; // opaque to the core (e.g. a sockaddr)

typedef struct axis_dpeer axis_dpeer;

enum { AXIS_PATH_NONE = 0, AXIS_PATH_CAND = 1, AXIS_PATH_UP = 2, AXIS_PATH_DOWN = 3 };
typedef struct {
    axis_endpoint ep;
    uint64_t probe_id, probe_ns, next_ns, srtt_ns, seen_ns; // probe_ns: outstanding probe sent at
    uint8_t state, lost, cfg;                               // cfg: configured, never dropped
} axis_path;

typedef struct {
    axis_keypair kp;  // first member: a keypair pointer is its slot
    axis_aead ctl;    // the device's own sealing context (confirmations, keepalives): the
                      // caller's threads use kp.tx (or copies), so never share one context
    _Atomic int refs; // keypairs handed out and not yet released
    axis_dpeer *peer;
    uint64_t born_ns;
    int in_use, we_initiated, have_token;
    uint64_t accepted_no;
    uint8_t peer_token[16]; // the peer's reset token for this session (D008)
    uint8_t key_tx[32], key_rx[32]; // the session keys, kept only when the device exports them (D011)
} axis_slot;

typedef struct { uint32_t rk[60]; int rounds; } axis_filter_key;
struct axis_dpeer {
    int removed; // vacant stable slot, never compact live peers
    uint64_t first_biscuit;
    uint8_t ingress[32], egress[32];
    axis_filter_key filter;
    axis_peer hs; // handshake config and the initiator's in-flight state
    axis_endpoint ep;
    int have_ep, ep_evicted; // a failed path was forgotten, unlike a new untracked address
    axis_slot *cur, *prev, *next;
    axis_slot slots[AXIS_PEER_SLOTS];
    uint64_t attempt_start_ns, last_sent_ns; // current initiation attempt
    int conf_pending;                        // msg3 sent, the responder has not confirmed yet
    uint8_t last_msg[AXIS_HS_MAX_LEN];       // our last msg1 or msg3: resent on retry / with mac2
    size_t last_len, last_mac1;
    uint8_t sent_mac1[16];                   // mac1 of last_msg (cookie AD)
    uint8_t cookie[16];
    uint64_t cookie_ns; // 0 = none
    uint64_t handshakes;
    // liveness (WireGuard semantics): last data we received / anything we sent, first data
    // sent since we last heard from the peer, optional persistent keepalive (0 = off)
    uint64_t last_rx_data_ns, last_tx_ns, unanswered_ns, keepalive_ns;
    axis_path path[AXIS_PATHS]; // D008: candidate and validated paths to this peer
    int token_due;              // a new current key: send our reset token under it
    uint64_t switches;          // times traffic moved off a path that went down
};

typedef struct {
    uint32_t idx;
    uint8_t kind; // 0 empty, 1 pending initiation (peer), 2 keypair slot, 3 tombstone
    void *ptr;
} axis_index_entry;

typedef struct {
    axis_identity id;
    axis_dpeer *peers;
    size_t npeers, maxpeers;
    axis_index_entry *index;
    size_t index_cap; // power of two
    uint8_t cookie_secret[32];
    uint64_t cookie_secret_ns;
    axis_biscuits biscuits;
    axis_replay biscuit_seen; // replay window over biscuit numbers of accepted msg3
    uint64_t stat_cookies_sent, stat_rejected;
    uint8_t reset_key[32];          // MAC key of our reset tokens, derived from the private key
    uint64_t start_ns, reset_ns, reset_n; // first clock seen; RESET rate limit
    int export_keys; // kernel mode (D011): slots keep their session keys for the kernel data path
} axis_device;

// A message the core wants sent.
typedef struct {
    axis_dpeer *peer;
    axis_endpoint to;
    size_t len; // 0 = nothing
    uint8_t msg[AXIS_HS_MAX_LEN];
} axis_out;

int axis_device_init(axis_device *d, const uint8_t priv[32], size_t max_peers);
void axis_device_free(axis_device *d);
// Caller serializes device access and drains jobs first. Fails if a key is still held.
// npeers is the high-water mark. A later add can reuse the vacant slot.
int axis_device_remove_peer(axis_device *d, size_t index);
// Use a distinct, nonzero secret for every pair. Public node IDs are not credentials.
axis_dpeer *axis_device_configure(axis_device *, const uint8_t[32], const uint8_t[32], const axis_endpoint *, int update);
axis_dpeer *axis_device_add_peer(axis_device *d, const uint8_t pub[32], const uint8_t psk[32], const axis_endpoint *ep);

// A received handshake or cookie message (types 1, 2, 3, 5). May fill *out with a reply
// (msg2, msg3, a cookie, or the responder's confirmation packet). Returns the peer only when
// the message authenticated it (a completed msg3); *rc gets AXIS_HS_* (0 = ok).
axis_dpeer *axis_device_control(axis_device *d, uint64_t now_ns, int under_load, const uint8_t *msg, size_t len,
                                const axis_endpoint *from, axis_out *out, int *rc);

// Release a keypair returned by axis_device_tx / axis_device_rx.
void axis_keypair_put(axis_keypair *kp);
// Receive data: keypair (and peer) for a receiver index, NULL if unknown or expired.
axis_keypair *axis_device_rx(axis_device *d, uint32_t receiver_index, uint64_t now_ns, axis_dpeer **peer);
// After authenticating data under kp from `from` (NULL: no roaming update): endpoint update,
// key confirmation, liveness. `data`: the run held a non-empty packet (keepalives do not
// call for a keepalive back).
void axis_device_rx_ok(axis_device *d, axis_dpeer *p, axis_keypair *kp, const axis_endpoint *from, uint64_t now_ns, int data);

// Send data to p: the keypair to use (NULL: none yet; else release it after sealing). May fill
// *out with an initiation.
// A new key is used only after the responder confirmed it (its first packet under that key).
axis_keypair *axis_device_tx(axis_device *d, axis_dpeer *p, uint64_t now_ns, axis_out *out);
// Once a second, independent of traffic. Device: rotates biscuit keys and the cookie secret on
// schedule (an idle node still forgets them: forward secrecy after <= 2 x 120 s) and wipes
// keypairs past REJECT_AFTER_TIME that nobody holds. Every peer: handshake retries / give-up,
// dead-peer detection (new handshake after 15 s of unanswered data), passive and persistent
// keepalives (a persistent keepalive with no usable key starts a handshake, like data would).
// Each message to send is passed to emit (called with the device lock held).
// Paths to probe are probed here too (D008): call it often enough for AXIS_PROBE_NS (10 Hz).
typedef void (*axis_emit)(void *ctx, const axis_out *o);
void axis_device_tick(axis_device *d, uint64_t now_ns, axis_emit emit, void *ctx);

// ---- path set and reset (D008) ----
// A configured address of p (validated by probes before data uses it).
int axis_device_add_path(axis_device *d, axis_dpeer *p, const axis_endpoint *ep);
// Where data to p goes: the peer's latest authenticated address unless probes found that path
// down, then the best live path. With dup set, *sec gets a second live path for small packets.
// Returns 0 (nowhere yet), 1, or 2 (*sec filled).
int axis_device_paths(axis_device *d, axis_dpeer *p, int dup, axis_endpoint *pri, axis_endpoint *sec);
// A control frame: an authenticated data payload whose first byte is 0 (an IP packet starts
// with 4 or 6). Handles tokens, probes and probe answers; may fill *out with an answer.
static inline int axis_is_frame(const uint8_t *payload, size_t len) { return len >= 2 && payload[0] == 0; }
void axis_device_frame(axis_device *d, axis_dpeer *p, axis_keypair *kp, const uint8_t *f, size_t len, const axis_endpoint *from,
                       uint64_t now_ns, axis_out *out);
// A data packet for an index we do not know: after a restart the peer still uses its old
// session; answer with a RESET it can verify, for AXIS_RESET_WINDOW_NS after start, rate-limited.
void axis_device_unknown(axis_device *d, uint32_t receiver_index, const axis_endpoint *from, uint64_t now_ns, axis_out *out);
