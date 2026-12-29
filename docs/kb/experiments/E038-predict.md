# E038 · Predicting a returning initiator

2026-12-18 · codex/unified-axis · c2ee76a with local edits

**Keep as a warm-path experiment.** A hit verifies one pair with
bounded local work. A miss verifies the same packet with [C](E034-private-lookup.md)
without asking the initiator to retry. First contact, loss of both
predictions and unrelated invalid HELLOs still cost O(N). Even a
fixed nonzero fraction of misses leaves linear expected work as N
grows. The [E036](E036-private-identification.md) cold question stays
closed pending new evidence. No adoption or production changes.

## What existing work contributed

* [O-TRAP §2](https://www.cs.fsu.edu/~burmeste/131.pdf#page=3)
  already uses an optimistic pseudonym table with exhaustive recovery
  on desynchronization. This is prior art for the basic strategy.
  [Linux Bluetooth](https://github.com/torvalds/linux/blob/master/net/bluetooth/hci_core.c#L1116-L1133)
  checks remembered addresses before resolving against identity keys.
  The Linux cache itself uses list walks. AXIS cannot depend on a path.
* [Rosenpass](https://rosenpass.eu/whitepaper.pdf#page=12) already seals
  peer identity in a biscuit. Its [implementation](https://github.com/rosenpass/rosenpass/blob/main/rosenpass/src/protocol/protocol.rs#L3718-L3723)
  decrypts the initiator ID before lookup and
  [reads it back](https://github.com/rosenpass/rosenpass/blob/main/rosenpass/src/protocol/protocol.rs#L3400-L3404)
  on confirmation. [WireGuard](https://www.wireguard.com/protocol/)
  encrypts the static identity using an ephemeral-to-static exchange.
  Neither supplies that first shared context within v3's eight spare bytes.
* [QUIC §8.1.3](https://www.rfc-editor.org/rfc/rfc9000.html#section-8.1.3)
  issues future-use tokens and warns against reuse. [Cloudflare quiche](https://github.com/cloudflare/quiche/blob/master/quiche/src/cid.rs#L558-L620)
  manages unused and retired connection IDs. These routing and address
  mechanisms cannot authorize an AXIS peer.
* [TLS 1.3 §4.6.1](https://www.rfc-editor.org/rfc/rfc9846.html#section-4.6.1)
  and [OpenSSL](https://github.com/openssl/openssl/blob/master/ssl/statem/statem_srvr.c#L4917-L5055)
  illustrate separate per-ticket derivation and stateful or sealed tickets.
  E038 never resumes a traffic key. It reuses the already transmitted
  [E037](E037-biscuit.md) receipt as input to an optional prediction.

## Isolated design

The [runner](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/biscuit.sh) uses a temporary E037 copy
with experimental version 238 and its own construction label. In v3
the no-cookie mac2 is zero. Only in this new experiment does that
16-byte HELLO field carry a fresh marker. A valid cookie uses the
normal mac2 instead and takes the C path. No mode bit or extra bytes.
HELLO stays 1232 bytes. RESP and CONF keep E037 sizes.

After fresh CONF acceptance and local key confirmation respectively,
receiver and sender independently derive the next marker for that
direction. Apply AES-256 to the final 16-byte AEAD tag of the previous
biscuit with a distinct HMAC-derived prediction key from the directional
admission secret. Never transmit the previous tag itself as a marker.
Consume the sender prediction once when building a fresh HELLO. With
no prediction draw 16 random bytes. Keep exact retry bytes together.
Do not restore a consumed prediction after rollback. No session key,
persistent cursor, clock, address binding or Mesh dependency.

The [receiver](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/predict.h) caches one prediction per
peer. Four entries per set and one set per peer are experimental sizing
choices. A full set skips insertion. A hit must still verify C's eight
bytes and the entire 16-byte pair MAC, including the marker. A failed
MAC after a matching filter cannot succeed with C, which rejects
ambiguous filters. Other misses run C unchanged. No unauthenticated
packet installs or evicts a marker. No fallback to public-ID admission.
The fixture stores 32 bytes of derived key, 20 for the prediction and
16 for set entries per receiver peer, plus a sender prediction. Expand
and wipe AES round keys on refresh. The static experiment caches the
receiver key at provisioning. It derives the sender key during setup.

## Measured scope

[Raw data](data/E038-predict.txt) · [C trials](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/predict.c)
· [passive model](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/predict-model.sh)

macOS arm64 median of three run means in µs. Each lookup column uses
16384 receiver calls cycling through N prepared HELLOs. Refresh is
separate receiver work per completed exchange. No sender, KEM, transport
or installation cost is included in lookup. The warm column includes
set overflow. B is the stable sorted locator control.

| Pairs | B | C | Warm | Refresh | Empty cache |
|---:|---:|---:|---:|---:|---:|
| 16 | 2.263 | 2.286 | 2.275 | 0.109 | 2.305 |
| 64 | 2.267 | 2.369 | 2.293 | 0.104 | 2.384 |
| 512 | 2.346 | 3.403 | 2.311 | 0.111 | 3.441 |
| 1024 | 2.426 | 4.910 | 2.447 | 0.116 | 4.886 |

At 1024, warm lookup ranged from 2.374 to 3.181 µs. Adding median
refresh gives 2.563 µs, about 6% above B. At 16 and 64 refresh erased
the advantage over C. A changed marker retaining a matching C filter
cost a median 4.953 µs, with a 10.484 µs outlier. A damaged body with
the cached marker cost 2.490 µs. No sustained saturation claim.

A separate run used the same 1024 provisioned pairs over five rounds
of fresh ML-KEM handshakes, each with confirmed bidirectional payloads.
The client device is rebuilt per trial with optional volatile prediction
held by the harness. The hub persists across rounds.

| Round | Fast | Scan | Failed |
|---|---:|---:|---:|
| Cold | 0 | 1024 | 0 |
| Warm | 1018 | 6 | 0 |
| Clear every fourth sender prediction | 748 | 276 | 0 |
| Empty receiver cache | 0 | 1024 | 0 |
| Warm again | 1022 | 2 | 0 |

All 9856 single-bit changes to a prepared warm HELLO failed admission.
An incorrect cached peer, receiver recreation, lost sender prediction,
under-load HELLO cookie challenge, lost flight and a new attempt passed
the local checks. Stock core tests, vectors, E037 regression and native
ASan/UBSan passed. The ProVerif abstraction reports equivalence for
same versus different pairs and predicted versus random markers in
two fresh passive transcripts. Deliberate reuse fails the proof control.

## Stop and limits

This is a one-direction static-roster prototype. Test dynamic removal,
simultaneous initiations, snapshot rollback, cached cookies, scheduling
of real retransmissions and erasure before integration. A warm hit does
not check whether another pair also matches the short filter. C rejects
that rare ambiguity on a miss. The full MAC remains mandatory. Resolve
this acceptance difference before a wire decision. The model omits
cache timing, post-compromise linking and active replay. Previous
copied-request limits remain. No kernel, fleet or long-run acceptance.
Do not extend this into a cold-path claim or alter the protocol budget.

```sh
sh lab/privacy/biscuit.sh predict
E038_ROLLING=1 sh lab/privacy/biscuit.sh predict
sh lab/privacy/predict-model.sh /path/to/proverif
sh lab/privacy/biscuit.sh
make -C core test
```
