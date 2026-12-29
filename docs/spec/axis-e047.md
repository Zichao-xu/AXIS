# AXIS E047

Wire 247, experimental. This is the complete specification: an implementation that follows it and the [vectors](axis-e047-vectors.txt) interoperates with `core/`. Design reasons are in the [decisions](../kb/decisions/). [v3](axis-v3.md) and [v2](axis-v2.md) are historical.

## 1. Scope

Two nodes that share a pair secret establish an authenticated, forward-secret, post-quantum tunnel over UDP. The core covers the handshake, admission and cookies, data packets and replay protection, lanes, the device state machine (peers, rekeying, retransmission, keepalive, roaming, path set, recovery after state loss) and allowed addresses. Address assignment, candidate discovery, relays, configuration distribution and enrollment are outside the core. The core receives candidate endpoints and validates, selects and retires them (§7.7).

## 2. Notation and primitives

Integers are little endian. `LE32(x)` and `LE64(x)` are 4- and 8-byte encodings. `a || b` is concatenation. `x[i:j]` is bytes i to j−1. Strings are ASCII without a terminator. Offsets and lengths are in bytes. I and R are the initiator's and responder's node IDs.

| Name | Definition |
|---|---|
| `KEM` | ML-KEM-768 (FIPS 203): public key 1184, secret key 2400, ciphertext 1088, shared secret 32 |
| `HASH(x)` | SHA3-256 |
| `HMAC(k, x)` | HMAC (RFC 2104) with SHA3-256, block size 136 |
| `MIX(ck, x)` | `HMAC(HMAC(ck, x), 0x01)` |
| `OKEY(ck, label)` | `HMAC(ck, label)` |
| `AEAD(k, n, ad, p)` | AES-256-GCM, nonce `0^4 \|\| LE64(n)`, output ciphertext `\|\|` 16-byte tag |
| `BLOCK(k, x)` | AES-256 encryption of one 16-byte block |

## 3. Identities and trust

A node has a nonzero random 32-byte seed. Its public node ID is `HASH("AXIS v3 node" || seed)`. A node ID alone conveys no authority.

Every unordered pair has a unique, uniformly random or cryptographically derived 32-byte secret P. Reject a missing or zero P, a peer equal to the local ID, and a P already used by another peer. Never use a group-wide key or password. Provisioning binds both IDs to P. Each endpoint protects P and its mapping from peers to allowed addresses. A party that knows P and both IDs can impersonate either endpoint.

Enrollment is outside the wire protocol and is the only use of signatures (ML-DSA-44). Standalone cards and pair records use the context strings `"AXIS standalone card v2"` and `"AXIS standalone pair v2"`; verify each card fingerprint with its owner independently. Managed networks provision P through an administrator-signed roster with its own format version.

## 4. Messages

Every message starts with `type || 247 || 0 || 0`. Classify by type and exact length; drop anything else silently. Every message fits 1232 bytes of UDP payload, the IPv6 minimum MTU, so no path needs fragmentation.

| Type | Name | Bytes | Fields by offset |
|---|---|---:|---|
| 1 | HELLO | 1232 | 4 sidi, 8 ephemeral KEM public key, 1192 proof, 1208 cookie tail or padding, 1224 hint (8) |
| 2 | RESP | 1196 | 4 sidr, 8 sidi, 12 KEM ciphertext, 1100 receipt (64), 1164 proof, 1180 reserved (16 zero bytes) |
| 3 | COOKIE | 88 | 4 receiver index, 8 salt (32), 40 encrypted cookie (16), 56 tag (16), 72 proof |
| 4 | DATA | ≥ 32 | 4 receiver index, 8 counter (LE64), 16 ciphertext (n), 16+n tag |
| 5 | CONF | 140 | 4 sidi, 8 sidr, 12 echoed receipt (64), 76 auth (32), 108 proof, 124 cookie tail or padding |
| 6 | RESET | 24 | 4 receiver index of the triggering DATA, 8 reset token (16) |

Session indices are random, nonzero and unique within a node. Proofs and tails are 16 bytes.

**DATA** is `hdr || AEAD(k, counter, hdr, inner)` with `hdr` its first 16 bytes, so type, version, index and counter are authenticated and the counter is the nonce. An empty payload is a keepalive or confirmation.

**Control frames** are DATA payloads whose first byte is 0 (inner IP packets start with 0x4 or 0x6): `0 || kind || body`. They are sent on lane 0, never delivered inward, exempt from the allowed-address check, and do not count as data for keepalive.

| Kind | Name | Body | Use |
|---|---|---|---|
| 1 | TOKEN | 16-byte token | the sender's reset token (§7.8) |
| 2 | PROBE | 8 random bytes | path probe (§7.7) |
| 3 | PROBE_ACK | echoed 8 bytes | answer, sent to the probe's source address |

## 5. Admission and cookies

Handshake messages carry a directional pair proof. For a message sent from S to D:

```
A(S,D) = HMAC(P, "AXIS E047 admission" || S || D)
proof  = HMAC(A(S,D), prefix || tail)[0:16]
filter = HMAC(A(I,R), "AXIS E047 filter")
hint   = BLOCK(filter, proof)[0:8]
inner  = HMAC(HASH("mac1----" || R), prefix)[0:16]
```

`prefix` is the message up to the proof. `tail` is the 16 bytes after the proof, empty for COOKIE. The HELLO hint is outside both. The handshake transcript and cookie calculations use the message with `inner` in place of the proof; the proof replaces it only on the wire. Compare proofs, hints and authenticators in constant time.

- **HELLO**: compute the hint for every active peer. Require exactly one match, then verify that peer's full proof before any cookie or KEM work.
- **RESP and COOKIE**: the receiver index selects the pending exchange and its peer; verify that peer's proof.
- **CONF**: the sealed slot in the receipt selects the peer (§6.3).

**Cookies.** Load detection is local. Reference: more handshake messages in one second than half of the responder computations this core can perform, measured at start. Under load, an admitted HELLO or authenticated CONF must carry a valid cookie tail; otherwise the responder does no further work and replies with COOKIE:

```
cookie = HMAC(secret, endpoint || LE32(sidi))[0:16]
key    = HMAC(A(R,I), "AXIS E047 cookie" || salt)
COOKIE = 3,247,0,0 || LE32(sidi) || salt || AEAD(key, 0, inner_of_request, cookie) || proof
tail   = HMAC(cookie, prefix || inner)[0:16]
```

The 32-byte secret rotates every 120 seconds. `endpoint` is the implementation's encoding of the source address (reference: a 28-byte `sockaddr_in6`), stable within one responder. `salt` is fresh and random for every COOKIE, so a challenge key never repeats with counter zero. The initiator accepts COOKIE only for its pending HELLO or a CONF awaiting confirmation, opens it with `A(R,I)` and its own last inner value, and immediately resends the same message with the tail. A cookie is valid for 120 seconds and discarded on a new attempt or confirmation. Without a valid cookie, HELLO and CONF carry independent random padding in the tail. Recompute the proof and hint after setting the tail. Fail closed when randomness fails.

## 6. Handshake

### 6.1 HELLO

I generates a fresh KEM keypair for each attempt, writes sidi and the public key, sets `ck1 = MIX(ck0, HELLO[0:1192])` with `ck0 = HASH("AXIS E047 ML-KEM-768 PAIR AES-256-GCM SHA3-256" || R)`, then adds the tail, proof and hint. I keeps sidi, ck1 and the KEM secret key.

### 6.2 RESP

R keeps no per-HELLO state. It encapsulates to the public key for Z and seals the chaining key and a local peer slot into the receipt:

```
ck2     = MIX(ck1, RESP[0:1100])
ck3     = MIX(ck2, Z)
prk     = HMAC(root, "AXIS E047 receipt")
enc     = HMAC(prk, 0x01)
number  = HMAC(prk, enc || 0x02)
box     = AEAD(enc, no, RESP[4:12], ck3 || LE64(slot))
receipt = (LE64(no) XOR HMAC(number, box)[0:8]) || box
```

`no` increases monotonically within a process and is never issued at or above 2^56 − 2^13. The 32-byte root is random and rotates every 120 seconds regardless of traffic; R retains only the previous root alongside the current one, erases expired roots and clears both if rotation fails. A root therefore lives at most 240 seconds.

### 6.3 CONF

I matches RESP to its pending sidi, verifies the proof, decapsulates Z and derives:

```
ck4  = MIX(ck3, receipt)              ; echoed exactly, 64 bytes
ck5  = MIX(ck4, CONF[0:12])
ck6  = HMAC(P, ck5 || I)
auth = OKEY(ck6, "auth")
Tir  = OKEY(ck6, "i->r")
Tri  = OKEY(ck6, "r->i")
```

I installs the new keypair as unconfirmed and sends CONF. The initiator ID is never sent.

R processes CONF in this order and drops it silently at the first failure:

1. Unmask and open the receipt with the current, then the previous root, using `LE32(sidr) || LE32(sidi)` as associated data.
2. Require an active slot and a number issued since that slot was assigned.
3. Verify the slot's directional proof and the complete auth value.
4. If the number was already accepted: when it matches a live responder session for this peer with the same indices, resend the confirmation only. No new session.
5. Require that sidr is not in use, then apply the cookie rule under load.
6. Install the keypair (send Tri, receive Tir), record the number in a 4096-wide replay window, update the peer's address (§7.5) and send an empty DATA packet under the new key as confirmation.

Erase transient secrets once used.

## 7. Device

### 7.1 Indices and slots

An index refers to a pending initiation or a keypair. A peer keeps up to six keypair slots, at most three active: `cur` (sending), `prev` (the one before) and `next` (initiated, unconfirmed). A new keypair takes a free slot, else the oldest inactive slot. A peer receives under every slot it holds until REJECT_AFTER_TIME: after simultaneous initiations the other side may still send under a keypair that is no longer active here. A kernel data path holds the same slots; a driver before v31 holds only the active ones.

### 7.2 Timers and limits

| Name | Value | Effect |
|---|---|---|
| REKEY_AFTER_TIME | 120 s | the initiator of `cur` rekeys on its next send |
| TAKEOVER_TIME | 165 s | either side rekeys |
| REJECT_AFTER_TIME | 180 s | older keypairs neither send nor receive and are erased |
| REKEY_TIMEOUT | 5 s | resend HELLO or CONF |
| REKEY_ATTEMPT_TIME | 90 s | abandon an attempt until there is data again |
| KEEPALIVE | 10 s | passive keepalive; a peer is lost after KEEPALIVE + REKEY_TIMEOUT |
| Receipt root, cookie secret | 120 s | rotation, independent of traffic |
| Sequence per lane | rekey at 2^52, reject at 2^56 − 2^13 | time always comes first in practice |

### 7.3 Confirmation, retransmission and duplicates

I promotes `next` to `cur` (and `cur` to `prev`) on the first DATA, possibly empty, received under the new key. Until then it sends only under the old `cur`, or not at all, so a new session's first data waits two round trips. Data sent before confirmation would have weak forward secrecy (formal model, early-data control). If CONF or its confirmation is lost, I resends the same CONF every 5 seconds and R answers duplicates as in §6.3 step 4 without asymmetric work. Simultaneous initiations produce two keypairs; each side sends under the one the other confirmed and receives on both.

### 7.4 Keepalive and loss

- Passive: after non-empty data from the peer, if nothing was sent for 10 seconds, send a TOKEN frame. Empty packets and frames trigger nothing.
- Loss: if data was sent and nothing arrived for 15 seconds, start a handshake.
- Persistent (optional, per peer): every N seconds without sending, send a TOKEN frame; with no usable key, or a key due for rekey, start a handshake instead.

### 7.5 Address

A peer's address changes only on an authenticated CONF or an authenticated non-frame lane 0 DATA packet, to its source. Lanes ≥ 1 leave from ephemeral ports and frames travel every path, so neither moves the address. An initiator without a known address waits for the peer.

### 7.6 Allowed addresses

Each peer has IPv4 and IPv6 prefixes. Send by longest prefix match on the inner destination; drop without a match. After authentication, the inner source must match the peer that opened the packet; empty packets are exempt. A prefix belongs to one peer; the later configuration wins. Reference: a single peer without prefixes gets `0.0.0.0/0` and `::/0`; with several peers a peer without prefixes carries no inner traffic.

### 7.7 Path set

- Up to 4 paths per peer, each one peer address. Configured addresses start as candidates and are never removed. Sources of authenticated lane 0 packets and frames are live paths. A full table evicts the least recently heard learned path that is not up.
- With two or more paths and a current key, probe every path every 250 ms. A PROBE_ACK records RTT (smoothed 7/8) and marks the path up. A probe is lost after max(3 × SRTT, 100 ms), or 1 s before any RTT. Three consecutive losses take an up path down; only a PROBE_ACK revives it. A learned path is forgotten after 20 losses. A single path is not probed.
- Send to the peer address unless its path is down; then use the up path with the lowest SRTT. The device's own messages follow the same rule.
- Optional duplication (reference default on): packets of at most 288 bytes on the wire are also sent, as the same ciphertext, on another up path. Replay protection drops the later copy.
- The constants are measured starting points (principle 10).

### 7.8 Recovery after state loss

- `reset_key = HMAC(seed, "AXIS reset token")`, `token(i) = HMAC(reset_key, LE32(i))[0:16]`. Both survive a restart without stored state.
- When a keypair becomes current, each side sends a TOKEN frame with the token of its own index; keepalives carry it too. The receiver stores it with the keypair.
- DATA for an unknown index within 180 seconds of start is answered with RESET to its source, at most 100 per second. After that, unknown indices get silence.
- A RESET whose index is a keypair's remote index and whose token matches the stored one invalidates all of that peer's keys and starts a handshake. Otherwise drop it.

## 8. Data plane

- `counter = LE64(lane << 56 | seq)`, `lane < 16`. Each lane has its own send sequence from 0 and its own 4096-wide receive window. A lane byte of 16 or more is malformed.
- Authenticate first, then record the sequence; old or repeated packets are dropped and failed packets consume nothing.
- `(lane, seq)` is unique under a key, so nonces are unique. The lane is in both nonce and associated data.
- Lane assignment is local (principle 2); one inner flow stays on one lane. The reference multicore structure is in [D007](../kb/decisions/D007-adaptive-data-plane.md).

## 9. Versions

One wire version, no negotiation or downgrade ([D013](../kb/decisions/D013-one-wire-version.md)). Any change to a format or calculation changes the version byte and the construction string. Kernel drivers implement only DATA (§8) and pass every other message to the service; `SET_DEV` uses command 9 with interface version 248 and rejects other versions. The interface version belongs to one build of service and driver, not to the wire: 247 carried IPv4 only.

## 10. Verification and limits

The [vectors](axis-e047-vectors.txt) list every random input in draw order. Part A covers the inner handshake, DATA and RESET; part B covers the datagrams on the wire including a cookie retry and confirmation. `make -C core test` compares them byte for byte.

The [model](../../formal/axis_v3.pvm) (`formal/run.sh`), in its v3 and E047 variants, checks secrecy of both data directions, secrecy after later disclosure of P, and agreement on both IDs, both indices and Tir with a compromised third peer. Negative controls reproduce early data exposure, loss of secrecy when P and a retained root leak, and loss of secrecy when ML-KEM fails in both enrollment and transport. The E047 variant adds pair admission and the sealed receipt with its masked number. [Separate views](../../formal/e047_views.pvm) check what a passive observer can link. The masking is abstract ([internal review](../kb/experiments/E050-e047-review.md)). The model does not cover the cookie exchange, enrollment, side channels, timers, replay windows, kernel integration or memory safety.

Limitations: there is no second key exchange if ML-KEM fails. A stolen P enables forgery until reprovisioning. Forward secrecy for past sessions needs erasure of transient keys and roots. The receipt number and slot are concealed, but packet types, lengths, offsets, timing, addresses, repeated attempts and echoed receipts remain observable. A copied valid HELLO still elicits a response. Pair admission does not prove return reachability or provide traffic unlinkability.
