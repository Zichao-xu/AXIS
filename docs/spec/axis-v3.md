# AXIS v3

Historical wire 3. See [E047](axis-e047.md) for the current transport.

Experimental. This is a breaking revision of [v2](axis-v2.md). It replaces the
construction, identities, handshake and security claims. Retain v2 sections
7–9 for cookie processing, state transitions, paths, reset and data handling
with the substitutions below. Use [v3 vectors](axis-v3-vectors.txt).

## Identities and trust

Generate a nonzero private 32-byte random node seed. The public node ID is
SHA3-256("AXIS v3 node" || seed). The local reset key uses the seed in the
v2 reset derivation. The public ID replaces the previous static public key
for peer lookup, mac1, cookie and reset inputs. A node ID alone conveys no
authority. Every unordered pair must have a unique, uniformly random or
cryptographically derived 32-byte secret P. Reject missing or zero P.
Never use a group-wide key or password. Provisioning binds both IDs to P.
Each endpoint must protect P and the local mapping to allowed addresses.

Standalone signed cards and pair records use context strings
"AXIS standalone card v2" and "AXIS standalone pair v2". Verify each card
fingerprint with its owner independently. Managed networks provision P
via an administrator-signed roster. A party that knows P and both public
IDs can impersonate either endpoint. Only enrollment uses ML-DSA-44.

## Encoding

All integers are little endian. Every message starts with type, **3**, 0, 0.
Reject every other version without negotiation. HELLO, RESP and CONF each
end with the existing mac1 and mac2 fields of 16 bytes each. mac1 covers
the preceding bytes using the responder ID as in v2. The tables give
offsets in bytes, including the header.

| Message | Bytes | Fields after header | mac1 / mac2 |
|---|---:|---|---|
| HELLO (1) | 1224 | 4 sidi, 8 ephemeral ML-KEM-768 public key (1184) | 1192 / 1208 |
| RESP (2) | 1188 | 4 sidr, 8 sidi, 12 ciphertext (1088), 1100 biscuit (56) | 1156 / 1172 |
| CONF (5) | 132 | 4 sidi, 8 sidr, 12 biscuit (56), 68 auth (32) | 100 / 116 |

COOKIE (3), DATA (4) and RESET (6) retain their v2 layouts with version
byte 3. The maximum UDP payload during handshake remains 1224 bytes.
Use matching drivers. Kernel control version 2 uses SET_DEV command 9,
since earlier drivers ignored the version field on command 1.

## Key schedule

Use the v2 SHA3-256, HMAC-SHA3-256, MIX, OKEY and AES-256-GCM definitions.
Strings are ASCII without a trailing zero. Slices are half-open. I and R
are the initiator and responder node IDs. Generate a fresh ML-KEM-768
keypair for each new HELLO. R encapsulates to its public key and I
decapsulates the RESP ciphertext to obtain the same secret Z.

```
C   = "AXIS v3 ML-KEM-768 PAIR AES-256-GCM SHA3-256"
ck0 = HASH(C || R)
ck1 = MIX(ck0, HELLO[0:1192])
ck2 = MIX(ck1, RESP[0:1100])
ck3 = MIX(ck2, Z)
bis = LE64(no) || AEAD(bkey, no, RESP[4:12], ck3)
ck4 = MIX(ck3, bis)
ck5 = MIX(ck4, CONF[0:12])
ck6 = HMAC(P, ck5 || I)
auth = OKEY(ck6, "auth")
Tir = OKEY(ck6, "i->r")
Tri = OKEY(ck6, "r->i")
```

R retains no per-HELLO state. Use the v2 biscuit rotation and monotonic
number. I echoes the biscuit exactly. R checks mac1, replay and cookie
gates, opens the biscuit with sidr || sidi as associated data and computes
ck5 once. Try each active configured pair with its initiator ID, comparing
the complete auth value in constant time per candidate. Drop on no match.
Only then commit the biscuit replay check, install the session and confirm
with authenticated DATA. I installs a pending receive key before sending
CONF and waits for key confirmation before sending application data.
Wipe the temporary secrets. No initiator ID is sent in CONF.

## Evidence and limitations

Run `formal/run.sh /path/to/proverif` against [the model](../../formal/axis_v3.pvm).
The model checks both data directions, secrecy after later disclosure of
P, and non-injective agreement for both roles on both IDs, both indices
and Tir, with a compromised third peer. Negative controls reproduce early
data exposure, loss of secrecy when P and retained biscuit keys leak, and
loss of secrecy when ML-KEM fails in both enrollment and transport.

The model assumes authentic provisioning and unique pair secrets. It does
not verify the enrollment implementation, side channels, timers, replay
window, kernel integration or C memory safety. The KEM failure case assumes
recorded provisioning envelopes and no independent additional secret.
There is no second key exchange to protect against that failure. A stolen
pair secret enables future forgery until reprovisioning. Previous sessions
require erasure of transient and biscuit keys for forward secrecy.
