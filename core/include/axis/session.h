// AXIS session v1 (C5, minimal): one peer, handshake-driven keypairs, WireGuard's timers.
// I/O-free and clock-free (now_ns from the caller). Not thread-safe: callers serialise all
// calls; a keypair pointer returned by tx/rx stays valid for at least two rekey intervals
// (keypairs come from a small pool and the oldest unused one is recycled).
//
// v1 limits: only the initiator role starts handshakes (the responder answers); no cookie
// reply; no passive keepalive timer (the initiator sends one keepalive to confirm a key).
#pragma once
#include "axis/dataplane.h"
#include "axis/handshake.h"

#define AXIS_REKEY_AFTER_TIME_NS (120ULL * 1000000000ULL)
#define AXIS_REJECT_AFTER_TIME_NS (180ULL * 1000000000ULL)
#define AXIS_REKEY_TIMEOUT_NS (5ULL * 1000000000ULL)
#define AXIS_SESSION_POOL 6

typedef struct {
    axis_keypair kp;
    uint64_t born_ns;
    int in_use;
} axis_kp_slot;

typedef struct {
    const axis_identity *self;
    axis_peer peer;
    int initiator;
    axis_kp_slot *cur, *prev, *next; // next: responder side, waiting for the initiator's first data packet
    uint64_t last_init_ns;           // initiator: when the pending initiation was sent (0 = none pending)
    int need_keepalive;              // initiator: send one data packet to confirm the new key
    uint64_t handshakes;
    axis_kp_slot pool[AXIS_SESSION_POOL];
} axis_session;

int axis_session_init(axis_session *s, const axis_identity *self, const uint8_t peer_pub[32], const uint8_t psk[32], int initiator);
void axis_session_wipe(axis_session *s);

// Initiator: returns AXIS_HS_INIT_LEN with an initiation in out when one is due, else 0.
size_t axis_session_poll(axis_session *s, uint64_t now_ns, uint8_t out[AXIS_HS_INIT_LEN]);
// A received handshake message. Responder: returns AXIS_HS_RESP_LEN with the response in out.
// Initiator: returns 0 and installs the new keypair. Negative AXIS_HS_* on rejection.
int axis_session_handshake(axis_session *s, uint64_t now_ns, const uint8_t *msg, size_t len, uint8_t out[AXIS_HS_RESP_LEN]);
// Keypair to send with now (NULL: none usable yet).
axis_keypair *axis_session_tx(axis_session *s, uint64_t now_ns);
// Keypair for a received data packet addressed to receiver_index (NULL: unknown / expired).
axis_keypair *axis_session_rx(axis_session *s, uint32_t receiver_index, uint64_t now_ns);
// After authenticating data under kp: confirms a responder's pending key.
void axis_session_confirmed(axis_session *s, axis_keypair *kp);
// Initiator: 1 once after a new key, meaning "send a keepalive now".
int axis_session_take_keepalive(axis_session *s);
