# E046–E049 · Passive metadata decision

2026-12-18 · codex/unified-axis · c2ee76a with prior local edits

**Close the comparison.** Retain E047 as an isolated candidate for
review of cross-session disclosure. Keep E048 and E049 as comparison
cases. No wire adoption. The experiments remove two direct sequences
and demonstrate variable-size initial messages. An observer can still
parse the public format and associate messages within a handshake.
No claim of protocol indistinguishability or full peer unlinkability.

## Decision by observation

| Question | Evidence | Decision |
| --- | --- | --- |
| Is a fixed first length required? | E049 delivered live loopback messages with different initial lengths | No. A length change alone gives no evidence of identity privacy |
| Must every field begin at a constant offset? | E048 moved the public key on retry. E049 also moved it across initial messages | No. With a public grammar its position is still recoverable |
| Does a first request reveal whether a cookie is cached? | E046 removed the empty-field signal. Under load the next flight still differed | Prefer E047 when minimizing this disclosure |
| Can neighboring exchanges expose device-wide issuance order? | Both the receipt and cookie carried successive values in two baselines. Neither tested signal persisted in E046 or E047 | Preserve internal replay state. Keep device counters out of public metadata |
| Does later disclosure of the pair secret preserve association privacy? | [E042](E042-metadata.md) and the new controls distinguish separate fields | No general guarantee. Separate payload secrecy from past pair association |

The observer sees ordinary native UDP exchanges, including lengths,
order and clear fields. Public node IDs may be known. Later disclosure
of a pair key or local receipt key is a separate experiment. No external
traffic was collected. Network addresses, timing and application behavior
remain outside the equivalence claims.

## E046 · Local counter privacy and cookie presence

[Base experiment](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/footprint-scalar.patch) ·
[Candidate delta](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/metadata-private.patch) ·
[Device fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/continuity.c) ·
[Native results](data/E046-continuity.txt)

The earlier [E042](E042-metadata.md) tracked only receipt numbering.
The device's COOKIE also starts a counter at a random value then advances
it across peers. Changing the starting point leaves the increment visible.
The inherited packet format and implementation agree on both public
fields. This trial uses a different version and construction.

* Keep the monotonic number for AEAD and replay processing. Derive
  separate local AEAD and number-protection keys per receipt generation.
  Protect the transmitted number using a keyed function of the sealed
  body. Recover it with the corresponding key before checking the AEAD.
  Only the authenticated internal value drives replay and slot checks.
  Preserve current and previous generation handling. The design borrows
  the separation in [DTLS 1.3 §4.2.3](https://www.rfc-editor.org/rfc/rfc9147.html#section-4.2.3)
  and [QUIC §5.4](https://www.rfc-editor.org/rfc/rfc9001.html#section-5.4).
  This HMAC-based lab variant has no inherited proof from either standard.
* COOKIE replaces its public sequence with a fresh 32-byte salt and a
  domain-separated per-challenge key from the directional pair context.
  The reply grows from 64 to 88 bytes. Its fixed AEAD nonce is safe
  only under distinct keys. This depends on fresh randomness and key
  derivation, including after restart. See [RFC 5116 §3.1](https://www.rfc-editor.org/rfc/rfc5116.html#section-3.1).
  This experiment does not prove RNG reliability or snapshot safety.
* Keep the 16-byte authenticator slot. Fill an unused slot with fresh
  padding inside the pair proof. A valid cookie is still checked under
  load. The parser, public version and reserved bytes stay visible.
  This candidate does not include E038 prediction.

### Measurements

128 independent trials per build. Each has two clients, a shared
responder under load and four initiations per client. A one-second gap
tests quick reuse. A 125-second gap crosses the rotation boundary.
The next one-second gap repeats the warm condition. Call the two
post-gap classes cold and warm even when caching is disabled.

| Build | Constant byte positions in cold / warm / retry HELLO | Adjacent receipt numbers | Adjacent cookie values | Challenges per 1,024 setups |
| --- | --- | ---: | ---: | ---: |
| v3 | 20 / 4 / 4 | 896/896 | 384/384 | 512 |
| E039 paired | 20 / 4 / 4 | 896/896 | 384/384 | 512 |
| E046 | 4 / 4 / 4 | 0/896 | 0/384 | 512 |
| E047 | 4 / 4 / 4 | 0/896 | 0/896 | 1024 |

For a salt, compare only the first eight bytes to the former counter.
A lack of successors is a regression check. It cannot prove randomness.
All 4,096 setups delivered 8,192 application messages. All repeated
confirmations were rejected for new installation. Duplicate confirmation
responses remain possible. Observed 128 rotation transitions per build.
Checked both indices, verbatim receipt echo and the internal sequence.
The old empty-cookie marker distinguished all cold and warm inputs in
this balanced fixture. The four fixed header bytes remain in both trials.

The two candidate builds also passed device, inner handshake and core
tests, including accepting a receipt across one rotation and rejecting
it across two. The existing E039 harness exercised 1, 16, 64, 512 and
1,024 pairs, with 21,248 individual bit changes in the 16-pair case per
build across HELLO, COOKIE, RESP and CONF. All produced silent rejection.
No active privacy or general replay guarantee follows.

## E047 · Limit cookie reuse to one exchange

[Delta](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/metadata-scoped.patch) ·
[Model runner](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/continuity-model.sh) ·
[Symbolic results](data/E047-model.txt)

Bind the address cookie to the initiator's current 32-bit index and
clear its cached value on completion, cancellation paths and new starts.
The index is a transient label and can recur. It is not an identity,
a durable uniqueness guarantee or proof of current address ownership.

Under continuous pressure an immediate repeat now gets the same
challenge as a fresh start. In E046 it could skip the challenge.
This costs one RTT and 1,320 UDP payload bytes for a previously warm
start with the 1232-byte format. The ordinary unchallenged path retains
four setup datagrams. The test does not assume every server is busy.
The controlled benefit is limited to the cache-dependent branch.

Rechecked 12 E037-derived symbolic outcomes with the protected receipt
number abstracted as an ideal keyed reversible field. Both traffic
directions and agreement passed under the model assumptions. The
expected early-data, retained-state and broken-KEM controls reproduced.
Ten additional passive cases yielded four equivalences and six expected
distinguishing traces. In these projections a separately sealed number
survives pair disclosure, but local-key disclosure reveals it. Observable
empty slots, optional length tied to cache use, different follow-up
flights and later disclosure of the cookie itself defeat corresponding
controls. The scoped projection holds follow-up behavior constant.

The symbolic model does not implement XOR algebra, bit lengths, the C
parser, cookie issuance or a full stateful flow. The compact negative
control describes an omission tied to a cache hit. E048 instead scopes
cookies before omitting the field. Pair proofs still depend on long-lived
credentials. No proof of past metadata secrecy after general compromise.

## E048 and E049 · Layout trials on local UDP

[Loopback harness](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/layout-udp.c) ·
[Native](data/E048-layout.txt) · [Sanitized](data/E049-sanitized.txt)

Each build used 64 independent loopback socket pairs per load condition,
two exchanges per pair with application data in both directions. Versions
248 and 249 use an experimental canonical codec at the UDP test boundary.
The device sees the reconstructed internal message. Neither is integrated
into a platform driver or a production parser.

| Format | First HELLO | Key start, zero based | Challenged HELLO | Repeat challenge under load |
| --- | ---: | ---: | ---: | ---: |
| E046 | 1232 | 8 | 1232 | 0/64 |
| E047 | 1232 | 8 | 1232 | 64/64 |
| E048 | 1216 | 8 | 1232 | 64/64 |
| E049 observed | 1216 or 1220 | 8 or 12 | 1232 | 64/64 |

E048 omits an absent authenticator. A present one precedes the KEM
key, moving its start to 24 on retry. The absent encoding maps to a
zero slot internally. A full-size explicit zero is rejected. E049
also uses the minimal-width subset of [RFC 9000 §16](https://www.rfc-editor.org/rfc/rfc9000.html#section-16)
for the existing 32-bit index on the short branch. It does not borrow
QUIC's transport. The full branch stays bounded at 1232 bytes.

All four widths were exercised at integer boundaries. The 1213 and
1214 byte cases did not occur in the random run. Of 256 E049 initial
messages, 72 were 1216 bytes and 184 were 1220. The independent
sanitized run produced 63 and 193. The length is determined by a
publicly readable index width. Anyone who can parse the encoding can
locate the next field. Length alone now discloses the index width.
The first four bytes and the large mandatory key remain structured.
The smaller encoding saves just 12 to 16 bytes in the observed cases.

All 1,024 UDP setups delivered both application messages. No normal
setup received a cookie. For a cold request and retry per build the
fixture changed each bit individually and checked the receiving path.
It also checked truncation and zero-extension lengths through 1233,
nonminimal widths, overflow and omission. Some alternate lengths parse
as another grammar. The pair proof must reject these before a reply.
The codec relies on a unique canonical representation per inner message.
The all-zero valid authenticator edge is unrepresentable on the full
branch. The experiment does not resolve that edge. No E048/E049
symbolic proof is claimed.

## Reproduce and stop

Run from the repository root. Supply an absolute ProVerif path.

```sh
sh lab/privacy/continuity.sh
sh lab/privacy/continuity.sh udp
sh lab/privacy/continuity-model.sh "$PV"
make -C core test
```

Repeat the two C runs with CFLAGS set to
`-O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -fno-sanitize-recover=all`.
The matrix outputs matched. UDP widths depend on random indices.
Stock testing includes the unchanged v3 vectors.

Close the fixed-layout question at demonstrated feasibility. E047 has
the clearest measured metadata benefit. E049 adds parser complexity
without demonstrated confidentiality gains over E047. No exception
to the design principles is requested. Reopening adoption requires
independent review of the number and challenge constructions, entropy
failure behavior, cross-version vectors, resource budgets, driver and
real-device validation. Neither a public packet format nor network
addresses become secret. DATA exposes session indices and counters,
RESET retains its existing index and token behavior, and E032's copied
first-arrival problem remains outside this passive study.
