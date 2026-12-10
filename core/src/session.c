#include <string.h>

#include "axis/session.h"

static int alive(const axis_kp_slot *k, uint64_t now) { return k && now - k->born_ns < AXIS_REJECT_AFTER_TIME_NS; }

// a free pool slot: not cur/prev/next; the oldest one, so recently used keypairs stay valid
static axis_kp_slot *slot_alloc(axis_session *s) {
    axis_kp_slot *best = NULL;
    for (int i = 0; i < AXIS_SESSION_POOL; i++) {
        axis_kp_slot *k = &s->pool[i];
        if (k == s->cur || k == s->prev || k == s->next) continue;
        if (!best || !k->in_use || (best->in_use && k->born_ns < best->born_ns)) best = k;
        if (!k->in_use) break;
    }
    return best;
}

static uint32_t new_index(axis_session *s) {
    for (;;) {
        uint32_t x;
        axis_randombytes((uint8_t *)&x, sizeof x);
        int clash = 0;
        for (int i = 0; i < AXIS_SESSION_POOL; i++) clash |= s->pool[i].in_use && s->pool[i].kp.local_index == x;
        if (!clash && x != s->peer.local_index) return x;
    }
}

static axis_kp_slot *install(axis_session *s, const axis_session_keys *k, uint64_t now) {
    axis_kp_slot *slot = slot_alloc(s);
    axis_keypair_wipe(&slot->kp);
    if (axis_keypair_init(&slot->kp, k->tx, k->rx, k->local_index, k->remote_index, 0)) return NULL;
    slot->born_ns = now, slot->in_use = 1;
    s->handshakes++;
    return slot;
}

int axis_session_init(axis_session *s, const axis_identity *self, const uint8_t peer_pub[32], const uint8_t psk[32], int initiator) {
    memset(s, 0, sizeof *s);
    s->self = self, s->initiator = initiator;
    return axis_peer_init(&s->peer, self, peer_pub, psk);
}

void axis_session_wipe(axis_session *s) {
    for (int i = 0; i < AXIS_SESSION_POOL; i++) axis_keypair_wipe(&s->pool[i].kp);
    axis_peer_wipe(&s->peer);
    memset(s, 0, sizeof *s);
}

size_t axis_session_poll(axis_session *s, uint64_t now, uint8_t out[AXIS_HS_INIT_LEN]) {
    if (!s->initiator) return 0;
    if (s->last_init_ns && now - s->last_init_ns < AXIS_REKEY_TIMEOUT_NS) return 0; // waiting for the answer
    int due = !alive(s->cur, now) || now - s->cur->born_ns >= AXIS_REKEY_AFTER_TIME_NS ||
              atomic_load_explicit(&s->cur->kp.tx_next, memory_order_relaxed) >= AXIS_REKEY_AFTER_MESSAGES;
    if (!due) return 0;
    uint8_t ts[AXIS_TAI64N_LEN];
    axis_tai64n(ts, now);
    if (axis_hs_create_init(s->self, &s->peer, new_index(s), ts, out)) return 0;
    s->last_init_ns = now ? now : 1;
    return AXIS_HS_INIT_LEN;
}

int axis_session_handshake(axis_session *s, uint64_t now, const uint8_t *msg, size_t len, uint8_t out[AXIS_HS_RESP_LEN]) {
    axis_session_keys k;
    int t = axis_msg_type(msg, len);
    if (t == AXIS_MSG_INIT && !s->initiator) {
        axis_hs_init r;
        int rc = axis_hs_consume_init(s->self, msg, len, &r);
        if (rc) return rc;
        if (memcmp(r.peer_pub, s->peer.pub, 32)) { axis_wipe(&r, sizeof r); return AXIS_HS_EAUTH; } // not our peer
        if ((rc = axis_hs_accept_ts(&s->peer, &r))) { axis_wipe(&r, sizeof r); return rc; }
        if ((rc = axis_hs_create_resp(s->self, &s->peer, &r, new_index(s), out, &k))) return rc;
        axis_kp_slot *slot = install(s, &k, now);
        axis_wipe(&k, sizeof k);
        if (!slot) return AXIS_HS_ECRYPTO;
        s->next = slot; // used for sending only after the initiator proves it has it
        return AXIS_HS_RESP_LEN;
    }
    if (t == AXIS_MSG_RESP && s->initiator) {
        int rc = axis_hs_consume_resp(s->self, &s->peer, msg, len, &k);
        if (rc) return rc;
        axis_kp_slot *slot = install(s, &k, now);
        axis_wipe(&k, sizeof k);
        if (!slot) return AXIS_HS_ECRYPTO;
        s->prev = s->cur, s->cur = slot;
        s->last_init_ns = 0;
        s->need_keepalive = 1;
        return 0;
    }
    return AXIS_HS_EFORMAT;
}

axis_keypair *axis_session_tx(axis_session *s, uint64_t now) { return alive(s->cur, now) ? &s->cur->kp : NULL; }

axis_keypair *axis_session_rx(axis_session *s, uint32_t idx, uint64_t now) {
    axis_kp_slot *c[3] = {s->cur, s->next, s->prev};
    for (int i = 0; i < 3; i++)
        if (alive(c[i], now) && c[i]->kp.local_index == idx) return &c[i]->kp;
    return NULL;
}

void axis_session_confirmed(axis_session *s, axis_keypair *kp) {
    if (s->next && &s->next->kp == kp) s->prev = s->cur, s->cur = s->next, s->next = NULL;
}

int axis_session_take_keepalive(axis_session *s) {
    int k = s->need_keepalive;
    s->need_keepalive = 0;
    return k;
}
