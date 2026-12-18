# AXIS E047

Experimental, wire 247. Use the [v3 identities and trust rules](axis-v3.md#identities-and-trust),
including the original node ID label, pair secret P and signed enrollment
formats. Keep [v2](axis-v2.md) sections 7–9 as amended by v3 except where
this document overrides them. Upgrade both endpoints and drivers together.
Kernel SET_DEV uses command 9 and interface version 247. Reject incompatible
versions without negotiation. Mesh enrollment has its own version.

## Encoding

Integers are little endian. Offsets and lengths are in bytes. Start every
packet with type, 247, 0, 0. Indices are four bytes. The maximum handshake
UDP payload is 1232 bytes. DATA (4) and RESET (6) retain their layouts.

| Message | Bytes | Fields by offset after header |
|---|---:|---|
| HELLO (1) | 1232 | 4 sidi, 8 ephemeral ML-KEM-768 public key, 1192 proof, 1208 cookie proof or padding, 1224 hint |
| RESP (2) | 1196 | 4 sidr, 8 sidi, 12 KEM ciphertext, 1100 receipt, 1164 proof, 1180 reserved (send zeros) |
| COOKIE (3) | 88 | 4 sidi, 8 salt, 40 encrypted cookie, 56 GCM tag, 72 proof |
| CONF (5) | 140 | 4 sidi, 8 sidr, 12 echoed receipt, 76 auth, 108 proof, 124 cookie proof or padding |

Use SHA3-256, HMAC-SHA3-256 and the v2 MIX, OKEY and AES-256-GCM
definitions. AEAD arguments are key, counter, associated data and plaintext.
Strings are ASCII without a terminator. Slices exclude the upper bound.
I and R are the initiator and responder node IDs.

## Admission and cookies

For a packet sent from S to D, derive the directional key and proof below.
Prefix ends immediately before the proof. Tail is the next 16 bytes after
the proof, empty for COOKIE. The HELLO hint is outside both slices.

```
A(S,D) = HMAC(P, "AXIS E047 admission" || S || D)
proof  = HMAC(A(S,D), prefix || tail)[0:16]
filter = HMAC(A(I,R), "AXIS E047 filter")
hint   = AES-256-EncryptBlock(filter, proof)[0:8]
inner  = HMAC(HASH("mac1----" || R), prefix)[0:16]
```

For HELLO, scan all active peer filters. Require exactly one hint match
and verify the full proof before challenge or encapsulation. For RESP and
COOKIE use the pending exchange to select the peer and verify its proof.
CONF uses the sealed slot below. Compare proofs in constant time. The
inner MAC replaces the proof only in local handshake and cookie processing.

Under load, challenge admitted requests without a valid cookie proof.
Rotate the 32-byte cookie secret every 120 seconds. Bind the cookie to
the observed endpoint encoding and the sender index of this attempt.
Use a fresh random 32-byte salt for every challenge.

```
cookie = HMAC(secret, endpoint || LE32(sidi))[0:16]
key    = HMAC(A(R,I), "AXIS E047 cookie" || salt)
body   = AEAD(key, 0, inner_of_request, cookie)
tail   = HMAC(cookie, prefix || inner)[0:16]
```

Use independent random 16-byte padding in HELLO and CONF when no valid
cookie is available. Recompute the proof and any hint after setting the
tail. Discard the cookie on a new attempt or confirmation. Never reuse
a challenge key with counter zero. Fail closed on randomness failure.

## Receipt and session keys

Generate a fresh ML-KEM-768 keypair for each new attempt. Encapsulation
and decapsulation yield Z. R keeps no per-HELLO state. Its receipt seals
the chaining key and a local peer slot. Separate keys protect the contents
and mask the monotonic counter. The mask covers the entire authenticated
box including its tag.

```
C       = "AXIS E047 ML-KEM-768 PAIR AES-256-GCM SHA3-256"
ck0     = HASH(C || R)
ck1     = MIX(ck0, HELLO[0:1192])
ck2     = MIX(ck1, RESP[0:1100])
ck3     = MIX(ck2, Z)
prk     = HMAC(root, "AXIS E047 receipt")
enc     = HMAC(prk, 0x01)
number  = HMAC(prk, enc || 0x02)
box     = AEAD(enc, no, RESP[4:12], ck3 || LE64(slot))
receipt = (LE64(no) XOR HMAC(number, box)[0:8]) || box
ck4     = MIX(ck3, receipt)
ck5     = MIX(ck4, CONF[0:12])
ck6     = HMAC(P, ck5 || I)
auth    = OKEY(ck6, "auth")
Tir     = OKEY(ck6, "i->r")
Tri     = OKEY(ck6, "r->i")
```

Rotate the random 32-byte root every 120 seconds, retaining only the
previous epoch alongside the current one. Erase expired roots and clear
both on rotation failure. Never issue a receipt at or above 2^56 − 2^13.
I echoes all 64 bytes. R unmasks and authenticates with the same epoch,
using LE32(sidr) || LE32(sidi) as associated data. Require an active slot,
a number issued since that slot was assigned, a valid directional proof
and the complete auth value. No peer scan is needed here.

Check replay, index availability and any required cookie before installing
a new session. Commit replay state only after successful installation.
A duplicate may repeat confirmation only for the matching live responder
session. I waits for authenticated DATA before sending application data.
Erase transient secrets and expired session keys.

## Verification and limits

[Vectors](axis-e047-vectors.txt) separate inner calculations (A) from
actual datagrams including a cookie retry and confirmation (B). Run
`make -C core test` to compare them. See the [internal review](../kb/experiments/E050-e047-review.md)
and the inherited [v3 limitations](axis-v3.md#evidence-and-limitations).
The v3 model alone does not establish E047 security.

The receipt number and slot are concealed. Packet types, lengths, offsets,
timing, addresses, repeated attempts and echoed receipts remain observable.
A copied valid HELLO can still elicit a response. Pair admission alone
does not prove return reachability or provide traffic unlinkability.
