# E033 · Pair authentication before the first reply

2026-12-18 · codex/unified-axis · c2ee76a with prior local edits

**P0-B working scope.** The earlier notes do not assign this label.
Use the separate admission and retransmission questions from
[E022](E022-silent-recovery.md). Can a node reject a sender with a
public node ID but no pair secret before RESP or COOKIE, and still
recover from lost confirmation? Keep the stronger copied-request
requirement separate as established in [E032](E032-boundary.md).

**Decision.** A pair proof before any handshake response is feasible
for an already provisioned pair. Prefer a direct check when there is
exactly one candidate. On a shared listener an indexed proof bounds
the expensive work but exposes a linkable value. Neither design meets
strict silence for copied valid messages. No v3 change or fallback.

## Baseline and design constraints

[E021](E021-v3-privacy.md) reproduced 1188 bytes of RESP or 48 bytes
of COOKIE without a configured pair, including after changing mac2.
v3 authenticates the initiator in CONF. Its public-ID mac1 does not
prove pair membership. An unchanged receiver cannot require a proof
missing from its first flight. Compare the purpose of the
[TLS 1.3 PSK binder](https://www.rfc-editor.org/rfc/rfc8446.html#section-4.2.11.2).
This experiment uses the existing AXIS per-pair secret and a distinct
lab derivation, with no TLS dependency or shared group key.

[Fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/admission.c) · [Results](data/E033-admission.txt)

* Derive admission keys from P, ordered node IDs and a provisioned
  generation. Authenticate the whole handshake body and mac2 with
  HMAC-SHA3-256 truncated to 16 bytes in the existing mac1 position.
  Append a tag to COOKIE. Verify before normal processing, including
  before the cookie gate and duplicate CONF path. Reconstruct the
  original mac1 internally so the v3 cookie and transcript code can
  run unchanged. No additional authentication round or per-HELLO
  allocation. The simulator's saved packets are test instrumentation.
* Scan checks every configured candidate and accepts only one match.
  A single preselected peer needs one MAC. A scan over an unbounded
  population moves linear CPU work before admission.
* Index appends a distinct 8-byte lookup value derived per direction
  and generation. Binary search a precomputed sorted array, reject
  collisions and verify the full MAC even on lookup hits. The ID
  enables correlation until the generation changes. No rotation or
  synchronization mechanism is assumed to exist. Generation mismatch
  and ambiguous entries fail closed. These are separate fixed profiles,
  never negotiated. The experiment does not hide lengths or timing.

| UDP payload bytes | HELLO | RESP | CONF | COOKIE |
|---|---:|---:|---:|---:|
| v3 | 1224 | 1188 | 132 | 48 |
| Scan | 1224 | 1188 | 132 | 64 |
| Index | 1232 | 1196 | 140 | 72 |

Both fit the 1232-byte handshake budget. Index leaves no HELLO room.
The isolated fixture reuses native message tags for testing only.
An adopted design needs a new version, construction and vectors.
Neither variant changes DATA, D008 RESET or its known silence issue.

## Results and stopping criteria

The pair, retry, scaling and replay tests below complete this comparison.
No additional parameter sweep can prove fresh possession from a copied
first flight. No candidate is approved for production.

1. Both gates rejected a mismatched pair at normal and forced load
   without emitting a cookie or allocating a biscuit number (4/4).
   In gate-only tests all 41984 individual bit flips across one sample
   per protected message per profile were rejected. Empty lookup,
   wrong direction, wrong key, duplicate entry and different generation
   were rejected. This does not cover dispatch of malformed packets to
   another native handler, particularly unknown DATA.
2. At simulated 10 ms RTT both profiles matched v3 confirmation timing
   in 26/26 paired cases with bidirectional delivery. Each profile uses
   six normal and seven forced-load cases including no loss, loss of
   HELLO, RESP, CONF, confirmation DATA, both confirmation and subsequent
   TOKEN, plus COOKIE loss under load. Without loss, confirmation took
   20 ms normally and 30 ms under load. Processing time is excluded.
3. Replaying an admitted HELLO still obtained a RESP or COOKIE. Replaying
   accepted CONF received a 32-byte confirmation without a new session.
   In the confirmation-only loss case a subsequent encrypted TOKEN
   confirmed at 105 ms. Losing both forced an identical CONF retry
   and recovery at 5110 ms. Suppressing that retry left all four
   controls unconfirmed at 5200 ms. Starting a fresh handshake instead
   recovered in 4/4 at 5120 ms, costing one RTT and two installs per
   endpoint overall. This is a lab control, not a recommendation to
   change the retry rule. It does not fix HELLO replay.
4. [CPU repeats](data/E033-cost.txt) on macOS arm64 used synthetic
   precomputed entries. With 1024 entries the median of five run means
   for a bad tag with a known lookup value was 2277 microseconds for
   Scan and 2.255 for Index. These are admission CPU costs only, before
   ML-KEM, scheduling or network I/O. The index fixture uses 40 bytes
   per entry excluding peer mapping, sorting and generation overlap.
   Benchmark counts per run were 8192/N scans or 10000 indexed checks.
   The full handshake fixture had one peer, not 1024.

The output uses modes −1/0/1 for v3/Scan/Index. Drop types 1–5 follow
v3. Type 7 drops both confirmation packets. Type 9 starts fresh when
the identical retry is disabled. A negative control runs separately.

## Model and integration limits

[Runner](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/admission-model.sh) · [Output](data/E033-model.txt)

In a separate ideal MAC model, a reply required an earlier legitimate
send. Unique correspondence failed. Substituting a public key for the
secret broke even ordinary correspondence. In the v3 secrecy model,
publishing both directional selectors and exposing an ideal tag oracle
preserved both payload secrecy queries after later disclosure of P.
Retaining biscuit keys too broke both. No proof of composite protocol
security, replay freshness, metadata privacy, truncated tags, physical
erasure or kernel behavior. The session key schedule is unchanged.

All three production call sites need review before any migration.
[Userspace](../../../core/tools/axis.c) measures load. The
[kernel service](../../../core/tools/kmode_core.h) passes zero for raw
handshakes. Native Mesh (Xtrim `mesh/native/transport.c`) also passes
zero and defers hub peer setup until CONF. A hub would need a prebuilt
admission table outside per-connection setup and consistent CONF bytes
for login binding. An actual multi-peer receiver must bind the selected
identity to the pending handshake and the final authenticated CONF,
including cross-pair substitution tests. The boolean lab filter alone
cannot enforce that. Removing the existing CONF search, pre-auth CPU
budgeting, code-size review, key revocation and driver tests remain open.
No production lines added.

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk research admission
sh formal/run.sh /path/to/proverif
sh lab/privacy/admission-model.sh /path/to/proverif
```

Five additional runs and ASan/UBSan matched except CPU measurements.
Seven core suites and the original symbolic controls passed. No live
network, production deployment or hardware acceptance.
