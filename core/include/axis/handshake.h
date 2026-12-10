// AXIS handshake v1 (docs/kb/decisions/D003-handshake-v1.md): two messages, Noise IKpsk2
// plus an ephemeral ML-KEM-768 (hybrid forward secrecy), version in the transcript.
// I/O-free and clock-free: the caller supplies timestamps, sends and receives the bytes,
// looks up peers by static key and keeps the per-peer "latest timestamp".
#pragma once
#include <stdint.h>

#include "axis/crypto.h"
#include "axis/dataplane.h"

#define AXIS_HS_VERSION AXIS_PROTOCOL_VERSION
#define AXIS_MSG_INIT 1
#define AXIS_MSG_RESP 2
#define AXIS_MSG_COOKIE 3
#define AXIS_COOKIE_LEN 48
#define AXIS_HS_INIT_MAC1 1300 // mac1 / mac2 offsets (each 16 bytes)
#define AXIS_HS_INIT_MAC2 1316
#define AXIS_HS_RESP_MAC1 1148
#define AXIS_HS_RESP_MAC2 1164
#define AXIS_HS_INIT_LEN 1332
#define AXIS_HS_RESP_LEN 1180
#define AXIS_TAI64N_LEN 12

// Our long-term identity.
typedef struct {
    uint8_t priv[32], pub[32];
    uint8_t mac1_key[32]; // HASH("mac1----" || pub): verifies mac1 on messages sent to us
    uint8_t h0[32];       // initial transcript hash for handshakes where we respond
} axis_identity;

// One configured peer, plus the initiator's in-flight state.
typedef struct {
    uint8_t pub[32];      // peer static key
    uint8_t psk[32];      // zero if none
    uint8_t mac1_key[32]; // HASH("mac1----" || peer pub): mac1 on messages we send
    uint8_t h0[32];       // initial transcript hash when we initiate to this peer
    uint8_t ss[32];       // DH(our static, peer static), precomputed
    uint8_t last_ts[AXIS_TAI64N_LEN]; // greatest accepted initiation timestamp (responder side)
    // initiator state between create_init and consume_resp
    int pending;
    uint32_t local_index;
    uint8_t ck[32], h[32], e_priv[32];
    uint8_t kem_sk[AXIS_MLKEM_SK_LEN];
} axis_peer;

// Result of a completed handshake: feed into axis_keypair_init (counters start at 0).
typedef struct {
    uint8_t tx[32], rx[32];
    uint32_t local_index, remote_index;
} axis_session_keys;

// A validated initiation, before the responder decides to answer it.
typedef struct {
    uint8_t peer_pub[32];          // authenticated initiator identity
    uint8_t ts[AXIS_TAI64N_LEN];   // its timestamp (caller checks freshness via axis_hs_accept_ts)
    uint32_t remote_index;
    uint8_t ck[32], h[32], e_pub[32];
    const uint8_t *kem_pk;         // points into the message buffer
} axis_hs_init;

enum { AXIS_HS_OK = 0, AXIS_HS_EFORMAT = -1, AXIS_HS_EMAC1 = -2, AXIS_HS_EAUTH = -3, AXIS_HS_ESTATE = -4, AXIS_HS_ECRYPTO = -5, AXIS_HS_EREPLAY = -6, AXIS_HS_ECOOKIE = -7 };

int axis_identity_init(axis_identity *id, const uint8_t priv[32]);
int axis_identity_generate(axis_identity *id);
int axis_peer_init(axis_peer *p, const axis_identity *self, const uint8_t peer_pub[32], const uint8_t psk[32] /* NULL = none */);
void axis_peer_wipe(axis_peer *p);
void axis_tai64n(uint8_t out[AXIS_TAI64N_LEN], uint64_t unix_ns);

// Initiator: message 1 to the peer. Keeps the state in the peer until consume_resp.
int axis_hs_create_init(const axis_identity *self, axis_peer *p, uint32_t local_index, const uint8_t ts[AXIS_TAI64N_LEN],
                        uint8_t out[AXIS_HS_INIT_LEN]);
// Responder: checks mac1, authenticates the initiator. Cheap check first (mac1), then DH.
int axis_hs_consume_init(const axis_identity *self, const uint8_t *msg, size_t len, axis_hs_init *r);
// Responder: replay check on the peer found by r->peer_pub; records the timestamp if fresh.
int axis_hs_accept_ts(axis_peer *p, const axis_hs_init *r);
// Responder: message 2 and the session keys.
int axis_hs_create_resp(const axis_identity *self, const axis_peer *p, axis_hs_init *r, uint32_t local_index,
                        uint8_t out[AXIS_HS_RESP_LEN], axis_session_keys *keys);
// Initiator: consumes message 2; on success returns the session keys and clears the state.
int axis_hs_consume_resp(const axis_identity *self, axis_peer *p, const uint8_t *msg, size_t len, axis_session_keys *keys);

// Message type of a received datagram (data, init, resp) or -1.
int axis_msg_type(const uint8_t *msg, size_t len);
