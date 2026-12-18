# E036 · Sublinear private identification

2026-12-18 · codex/unified-axis · c2ee76a with prior local edits

**Decision.** Sublinear online identification exists under additional
assumptions. None of the surveyed methods demonstrated A's fresh-message
privacy and sublinear cold HELLO processing under all P0-B constraints.
This is a bounded literature finding. A universal lower bound remains
open. A separate opportunity exists for CONF after authenticated HELLO.

## Question and evidence

Let N count active pairs on one listener. Count online work for a fresh
valid HELLO and an invalid input separately. Include a reboot with only
the provisioned credentials. Report offline work, maintenance and memory
separately. Look for o(N) candidate work, including misses. A constant
factor improvement or a bounded product limit cannot establish scaling.

[Principles](../../PRINCIPLES.md) and [v3](../../spec/axis-v3.md)
require independent pair authentication, fresh ML-KEM-768, no group
key, at most 1232 UDP bytes, erased transient keys, authenticated fields,
no negotiation and no state accumulated from unauthenticated traffic.
A provisioned lookup table is compatible with the last requirement.
[E033](E033-admission.md) additionally requires pair proof before RESP
or COOKIE. For this study also require no cross-pair routing secret,
no durable synchronization beyond provisioning, no extra flight, and
no stable hint between fresh handshakes including same-time retries
with fresh keys. Identical retransmissions, traffic analysis, privacy
after credential compromise and [copied valid requests](E032-boundary.md)
are separate questions. No stronger privacy proof is assumed for A.

Search covered RFID private identification, key-lookup bounds, group
and tree schemes, time-memory trade-offs, timestamp identifiers, TLS PSK
privacy and tickets, and encrypted client identity. Primary papers and
standards below were screened for the information available before the
first reply. This is a targeted review, without exhaustive coverage or
independent reproduction of published proofs.

## Evidence by mechanism

| Family and primary evidence | How work is reduced | AXIS decision |
|---|---|---|
| [TLS external PSKs, RFC 9257 §7](https://www.rfc-editor.org/rfc/rfc9257.html#section-7) | A clear identity enables a sorted O(log N) lookup as in B. | Repetition links fresh connections. Hashing a fixed identity preserves that property. |
| [Molnar–Wagner tree](https://people.eecs.berkeley.edu/~daw/papers/librfid-ccs04.pdf#page=7) and [group authentication](https://www.hit.bme.hu/~buttyan/publications/AvoineBHV07tspuc.pdf) | A binary tree permits O(log N) branch decisions. Groups of size g can reduce scans to roughly N/g + g. | Upper keys span pairs. A separate final pair MAC does not restore privacy of shared branches after one member is compromised. |
| [Alomair et al., constant-time identification](https://labs.ece.uw.edu/nsl/papers/tdsc.pdf#page=5) | Precompute pseudonym and counter combinations for direct lookup. Storage O(NC) for counter range C. | Requires evolving secrets or counter discipline. [E034 D](E034-private-lookup.md) illustrates rollback and skip costs in a related window design. It is not a replication of the paper. |
| [Avoine et al., §6](https://sites.uclouvain.be/security/download/papers/AvoineDO-2005-sac.pdf#page=11) | Precomputation trades memory for search over bounded hash-chain positions. | A chain cursor and covered range are required. The search domain includes chain positions. A bound in that domain is not automatically a bound in peers alone. |
| [YA-TRAP](https://ics.uci.edu/~gtsudik/paps/t-2006.pdf) and [Eddystone-EID](https://github.com/google/eddystone/blob/master/eddystone-eid/eid-computation.md) | Predict the next time-dependent identifiers. A local dictionary can serve expected O(1) queries. | YA-TRAP limits timestamp reuse. EID rotates periodically. An AXIS label derived only from pair and slot repeats for two fresh HELLOs in that slot. |
| [TLS tickets, RFC 9846](https://www.rfc-editor.org/rfc/rfc9846.html) and [RFC 9149](https://www.rfc-editor.org/rfc/rfc9149.html) | A server can issue distinct opaque handles ahead of time. A dictionary or locally sealed locator avoids a scan. | A finite pool needs issuance, loss handling and non-reuse across resets. Volatile tickets only cover warm starts. Reusing a handle links attempts. |
| [TLS ECH, RFC 9849](https://www.rfc-editor.org/rfc/rfc9849.html) and [FIPS 203, Table 3](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.203.pdf#page=48) | A receiver public key can hide a client locator. One decryption followed by local lookup is independent of a scan. | A node ID in v3 is a digest. Adding a separate ML-KEM-768 ciphertext alone gives 1224 + 1088 = 2312 bytes. Replacing the ephemeral exchange needs a new forward-secrecy argument. ECH is an analogy only. |

### What the literature does and does not bound

[Robust, Anonymous RFID Authentication, §4](https://www.cs.fsu.edu/~burmeste/409.pdf#page=6)
argues for a trapdoor under its particular split between obfuscator and
pseudorandom authenticator and a constant lookup budget. It does not
exclude every sublinear budget or every packet design. [Wide Strong
Private RFID Identification](https://eprint.iacr.org/2012/389.pdf#page=3)
also explains why adversary and corruption models matter.

A narrower counting argument applies to a pure independent-key scan.
Assume a uniform sender, a fresh input outside any precomputed table,
no routing information, and an ideal check that only reports whether
the tested key matches. Until a hit all untested keys are exchangeable.
After q distinct checks the probability of having verified the sender
is q/N. Even stopping at the first match takes (N+1)/2 checks on
average. Exact rejection of a miss needs N in this model. At N = 1024,
64 checks cover only 6.25% of uniform senders. This counts candidate
checks, not elapsed time. It excludes structured hints, secret routing
indexes, preprocessing hits and nonuniform traffic by assumption.
[E035](E035-scale.md) found C at 48% of B throughput in the 1024-pair
native repeat. That measurement alone implies no impossibility theorem.

### A conditional cold-start option

A time table with N pairs, W accepted time slots and S labels per pair
per slot uses NWS entries and refreshes NS labels per slot. Expected
hash lookup can be constant if collisions are bounded and ambiguous
matches fail closed. For N = 1024, W = 3 and S = 16 this means 49152
entries and 16384 new labels per tick. These are sensitivity examples.
Choosing among 16 labels independently repeats with probability 1/16
on the second attempt. Distinct allocation needs a non-repeating slot
source or remembered consumption even after restart. A clock rollback,
a burst in one slot and exhaustion during loss must all be resolved.
A scan on a miss restores linear worst-case cost. No adoption.

## Separate next experiment for CONF

The [current loop](../../../core/src/device.c#L363) matches the v3
specification. No pair has been selected by v3 HELLO. In a future
E033-style experiment that authenticates HELLO first, the responder
already knows the pair. It could seal a fixed-size opaque reference
to that exact pair generation alongside ck3 in the existing biscuit.
The initiator echoes the ciphertext. After opening it the responder
could use a sorted local index and verify the full CONF for that pair.
A 32-byte reference would put RESP at 1220 and CONF at 164 bytes
before any separate hints. Even another eight bytes on CONF fits.
This is sizing only. The existing v3 layout and vectors would change.

Require fresh authenticated sealing, binding to the same ordered peers,
generation and transcript, and no stale slot reuse. Never treat a
locator as proof. Account for all pre-open gates including COOKIE and
duplicate CONF. An independent C scan before opening would still cost
O(N). No early reply, replay commit or key install on a failed proof.
Check loss, reordering, deletion, reprovisioning, rotation, third-peer
compromise, erasure, vectors and code size before consideration.
This may remove the second scan. HELLO remains the limiting step.

**Stop rule.** Reopen cold lookup only for a candidate that explains how
the receiver narrows the set on a fresh unsynchronized first packet,
including invalid misses, without violating the above constraints.
No protocol change, deployment or new security claim. Documentation
and arithmetic only. No new benchmarks or formal verification.
