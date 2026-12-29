# E041 · HELLO length, field positions and passive privacy

2026-12-18 · codex/unified-axis · c2ee76a with local edits

**Decision.** Keep the v3 encoding. A compatible change cannot alter its
length or layout. A future version could protect selected metadata while
keeping a simple fixed parser. No reviewed design establishes that both
HELLO length and observable structure can be hidden within the current
paired build's budget. This is a conditional result for these fields.

## Scope and evidence

Consider a passive observer of native UDP without pair secrets, including
one who knows the public node ID. Distinguish constant values, parseable
positions, equality within a retry, and recognition of an entire flow.
Exclude active input, carrier changes and claims of anonymity.

Targeted review of standards, deployed implementations and empirical
studies. Include mechanisms addressing first-flight confidentiality,
ordering or lengths. Check when secrets exist, what remains public and
whether the method fits one datagram. Exclude solutions requiring a
relay, extra cover traffic or replacing mandatory ML-KEM. This review
does not establish a universal lower bound.

| Evidence | Result and transfer to AXIS |
| --- | --- |
| [RFC 8546](https://www.rfc-editor.org/rfc/rfc8546.html) | A protocol exposes explicit and implicit information. Measure lengths and repetitions separately from field contents. |
| [TLS 1.3 §4.2](https://www.rfc-editor.org/rfc/rfc8446.html#section-4.2), [BoringSSL](https://boringssl.googlesource.com/boringssl/+/HEAD/include/openssl/ssl.h), [Chrome observations](https://www.fastly.com/blog/a-first-look-at-chromes-tls-clienthello-permutation-in-the-wild) | Extension order can vary where the grammar permits it. Extension types remain readable and PSK stays last. AXIS has no equivalent extension list. Reordering alone preserves total size and adds parsing obligations. |
| [ECH §§6,10](https://www.rfc-editor.org/rfc/rfc9849.html), [Firefox](https://support.mozilla.org/en-US/kb/faq-encrypted-client-hello), [Cloudflare](https://blog.cloudflare.com/announcing-encrypted-client-hello/) | Deployed separation of sensitive inner fields and public outer framing. ECH can share large key shares with the outer message. A literal copy requires additional key configuration and space. Keeping a large field outside protection leaves it observable. |
| [QUIC §5](https://www.rfc-editor.org/rfc/rfc9001.html#section-5), [Initial sizes](https://www.rfc-editor.org/rfc/rfc9000.html#section-14.1) | Header protection is selective. Initial secrets are publicly derivable. The 1200-byte minimum serves transport constraints and gives no privacy guarantee. A public AXIS node ID cannot provide confidentiality either. |
| [DTLS 1.3 §4](https://www.rfc-editor.org/rfc/rfc9147.html#section-4) | Record number protection uses established keys. The first HELLO precedes the fresh KEM secret. |
| [TLS §5.4](https://www.rfc-editor.org/rfc/rfc8446.html#section-5.4), [DNS padding policies](https://www.rfc-editor.org/rfc/rfc8467.html), [Bushart and Rossow](https://www.usenix.org/conference/foci20/presentation/bushart) | Padding can reduce disclosure of variable content lengths. DNS measurements show residual sequence and timing information. AXIS already has constant-length content. Varying length can introduce new state disclosure. |
| [Xue et al.](https://www.usenix.org/conference/usenixsecurity22/presentation/xue-diwen) | The OpenVPN study combined passive and active phases. Its results cannot estimate passive accuracy on AXIS. |

## Local checks

[Specification](../../spec/axis-v3.md), [vectors](../../spec/axis-v3-vectors.txt),
[parser](../../../core/src/handshake.c) and [cookie handling](../../../core/src/device.c)
agree on length, header and absent-cookie representation. All three HELLO
vectors have 1224 bytes. The cookie pair shares the first 1208 bytes.
The current parser requires the exact length, type, version and reserved
bytes. The key schedule commits to the encoded body. As previously
observed in E021, mac2 is checked under load, outside the body and mac1.
Do not treat that space as generally authenticated padding under principle 8.

Reran the [E040 fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/visibility.c) with assertions
for every position in the first and cookie-bearing HELLO. Each of the six
original summaries matched E040. All 1,536 simulated connections delivered
data in both directions. [Aggregate results](data/E041-fields.txt).

| Observation | v3 | Paired lab build |
| --- | ---: | ---: |
| Initial constant positions across fresh pairs per scenario | 20 | 20 |
| Constant positions across 256 cookie retries per build | 4 | 4 |
| Same body bytes checked within each request/retry pair | 1192 | 1192 |
| UDP payload bytes | 1224 | 1232 |

The four header bytes persist. The other sixteen were the empty cookie
authenticator. All 512 retries changed that field. The comparison of
1192 bytes is a checked prefix, not a maximal match. A varying byte can
still belong to a recognizable encoding. These measurements do not
test whether an observer can identify a peer or classify a flow.

## Feasibility bounds and decision

[FIPS 203 Table 3](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.203.pdf)
assigns 1184 bytes to the ML-KEM-768 encapsulation key. With that standard
encoding, principle 1 leaves 48 bytes. Header and index consume eight,
the two authenticators consume 32, and the paired lab lookup adds eight.
Holding all those fields fixed, even a future padding-only revision has
at most 1232 − 1224 + 1 = 9 lengths for the v3 field set and one for the
paired set. Current v3 accepts only one. Any extra framing reduces room.

Omitting the empty 16-byte field would allow shorter cold requests.
A request carrying the cookie would still need the full budget.
If length alone must disclose no cookie state, both states need the
same length distribution. Their common support in the paired build
contains only 1232. This rules out that shortcut under those assumptions.
Moving fields preserves the sum. Changing their order also leaves
the same retry contents observable unless separately protected.

**Research priority.** Evaluate confidentiality of sensitive metadata
as a separate goal from varying physical offsets. The existing pair
relationship is the only reviewed pre-handshake secret shared by the
two endpoints. Any reliance on it must account for cold lookup (E038),
later disclosure of that secret, and the distinction between past
metadata and past traffic keys. E037 protects a reference later in
the exchange and cannot supply a secret before HELLO.

Reopen a wire proposal only with a full byte ledger for both cookie
states, one unambiguous version, bounded unauthenticated work, silent
failure, full authentication of every encoding, erasure and formal
checks for both directions. Require independent traffic evidence before
claiming reduced recognition. No protocol, driver or deployment change.

Reproduce from the repository root with a fresh private output path
using `sh lab/privacy/visibility.sh "$OUT"`. Discard the generated captures
after checking the aggregate output.
