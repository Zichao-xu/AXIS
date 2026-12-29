# E034 · Pair lookup without a fixed identifier

2026-12-18 · codex/unified-axis · c2ee76a with prior local edits

**Prefer C as the reference for shared listeners.** Its lookup value
changes with the authenticated transcript and needs no counter. It
retains A's tested passive property for two fresh handshakes. At 64
entries its rejection cost was within 5% of B. At 1024 it took about
twice as long as B. D came closer on valid traffic but adds durable
synchronization and a failure mode after loss. Keep A for a single
known peer. These are lab conclusions, not a wire decision.

## Alternatives

[Source](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/private-lookup.c) · [E033 baseline](E033-admission.md)

A tests a full HMAC for every candidate. B uses an eight-byte stable
lookup field and one full check. C and D reuse the same size budget
as B on HELLO and CONF, 1232 and 140 bytes. In this one-initiator
fixture RESP and COOKIE use A with a single pending peer, avoiding a
reverse identifier. There is no new flight or DATA overhead. No
automatic fallback or sender-selected mode. The full 16-byte pair
check is mandatory after candidate selection.

* **C, per-message filter.** Retain A's tag. Derive a separate AES-256
  key per direction from the configured admission key and a lab label.
  Send the first eight bytes of AES on the tag. For every configured
  key evaluate one block on the received tag. Reject zero or multiple
  matches. Check A's full HMAC on the selected entry. The filter is
  deterministic given the tag and key. Altering the filter cannot
  authorize another peer without its full tag. An exact retry repeats
  an already public tag and filter. No clock, cursor or rolling table.
  The native fixture evaluates eight peers in parallel using Arm AES
  instructions. It cross-checks all 1024 positions with the independent
  single-block assembly path. Cost still grows linearly. This is not
  constant-time peer selection or a portable implementation.
* **D, rolling window.** Derive eight-byte aliases from the admission
  key and a per-direction serial with domain-separated HMAC. Authenticate
  the alias in the full tag as in B. Precompute the next 16 per peer in
  a chained hash table. Reject ambiguous hits. Advance only after MAC
  verification. Discard skipped serials and refill. A retry uses a new
  serial. Sixteen is a loss sensitivity point, not a protocol constant.
  This is a single-writer model. The 32-bit test counter needs reissue
  before exhaustion. No crash-safe counter allocation is implemented.

Neither adds a secret shared across different pairs. Extra precomputed
key material must be wiped on removal. The test arrays are cleared at
exit. The production key schedule and session erasure are unchanged.

## Cost

[Seven runs](data/E034-cost.txt), macOS arm64. Medians of run means in
microseconds of receiver CPU time. Each invalid HELLO retains the correct
lookup bytes and tag but has a changed body, forcing full verification.
A used 16384/N iterations and the others 10000. This compares admission
only. It excludes provisioning, sender work, ML-KEM and I/O.

| Candidates | A | B | C | D |
|---:|---:|---:|---:|---:|
| 1 | 2.249 | 2.232 | 2.237 | 2.242 |
| 8 | 17.858 | 2.238 | 2.237 | 2.247 |
| 64 | 142.504 | 2.262 | 2.374 | 2.230 |
| 512 | 1136.969 | 2.241 | 3.210 | 2.233 |
| 1024 | 2258.125 | 2.263 | 4.657 | 2.217 |

For **valid** admission at 1024, each run visited each peer four times
in a permutation with 4096 prepared synthetic HELLO bodies. These inputs
exercise lookup and verification, not 4096 KEM exchanges.

| Method | Median µs | Run range µs |
|---|---:|---:|
| B | 2.277 | 2.216–2.370 |
| C | 4.656 | 4.601–4.792 |
| D including in-memory refill | 3.443 | 3.322–3.546 |

D's initial table took 18.382 ms to build. Each single refill alone
took 1.134 µs. Persistence is excluded. C adds 244 bytes of expanded
keys per peer on this target. D adds 448 bytes per peer for 16 slots,
links and buckets, plus a four-byte receive cursor. These are incremental
costs over the 40-byte E033 fixture entry, before peer mapping and any
durable store.

## Privacy and availability

[Checks](data/E034-lookup.txt) · [Symbolic runner](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/lookup-model.sh)
· [Results](data/E034-model.txt)

* 1024 fresh HELLOs per candidate had no repeated lookup values. This
  finite check does not prove unlinkability. Reusing the sender index
  with a fresh ephemeral key changed C's filter. Rolling D's serial back
  reused the alias even with a fresh key. Restoring the old receiver
  table admitted an earlier envelope again. These are in-memory state
  resets, not power-cut or disk tests.
* D accepted after 15 skipped serials and rejected after 16. A later
  serial invalidated a reordered earlier one. With no intervening
  accepted packet, advancing the sender alone cannot close that gap.
  C has no such dependency. Both rejected ambiguous lookups and all
  19712 individual bit changes across two HELLO samples at the gate.
* Both ran 11 simulated full exchanges with one real pair among 1024
  admission entries. The actual v3 device still had one peer. All 22
  matched the corresponding E033 v3 confirmation times and passed
  bidirectional payload delivery, including single-flight loss and
  forced cookies. This does not test a real 1024-peer CONF search.
* ProVerif compared two fresh public transcripts from the same pair
  against two from different pairs. Ideal opaque functions gave
  observational equivalence for A, C and synchronized D (cases 0, 2,
  3). It did not prove equivalence for stable B, D rollback or a
  repeated C input (1, 4, 5). Equality of repeated outputs supplies the
  direct distinguishing test in those controls. The comparison omits
  IP addresses, timing, active interaction, hardware side channels,
  compromise and finite output collisions. C is deterministic on
  identical inputs like A. No general privacy equivalence is claimed.
* In the separate v3 secrecy model, exposing ideal admission, filter
  and alias outputs preserved both payload queries after later pair
  secret disclosure. Retaining biscuit keys too broke both. This does
  not prove the concrete construction or conceal past relationships
  after compromise. E033's copied-request and multi-peer binding
  issues remain.

## Stopping point

C answers the fresh passive identifier question on this CPU. D is
conditional on reliable state. Neither demonstrates B's scaling with
A's lack of synchronization across arbitrary platforms. No wire
change, production lines, deployment or new exception. Adoption would
need independent cryptographic review, versioning, full peer binding,
other CPU measurements, real driver and load tests, and a size review.

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk admission private-lookup
sh lab/privacy/lookup-model.sh /path/to/proverif
```

On macOS arm64 the seven native runs and ASan/UBSan matched on all
non-timing outputs. E033 reproduced apart from CPU timing and all
seven core suites passed.
