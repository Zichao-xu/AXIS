# E021 · What does a v3 endpoint reveal?

2026-12-18 · codex/unified-axis at c2ee76a · offline study for
[Q-CN-05](../open-questions.md). No wire change or new exception.

**Decision recommendation.** Keep v3 as the native baseline. Test recovery
initiated locally by a restarted peer with a trusted destination. Keep
silence on invalid input. Do not add decoy replies. There is no evidence
here that v3 resists classification or that another carrier would do so.

## Three separate questions

1. A passive observer sees lengths, direction, timing and exposed fields.
   All 11 wire samples across six message types in the [vectors](../../spec/axis-v3-vectors.txt)
   have the specified type, version and reserved bytes. Five types have
   fixed sizes. DATA varies. The two 51-byte DATA examples carry equal
   length payloads on different lanes. These are deterministic fixtures,
   not independent traffic samples. No classifier accuracy follows.
2. An unrelated sender without the node ID cannot normally generate a
   fresh valid mac1. A recorded HELLO can be replayed without knowing the
   ID. The [v3 spec](../../spec/axis-v3.md) defines the ID as public.
   A valid first flight does not prove possession of the pair secret.
3. After restart, an unknown DATA index can elicit a 24-byte RESET without
   proof of identity. [D008](../decisions/D008-path-set-proposal.md)
   records the trade-off. The token protects **acceptance** of a RESET.
   It does not authorize **sending** one. The window runs from the first
   tick or unknown-index handling, nominally 180 seconds, capped at 100
   replies per second. This conflicts with a literal reading of principle 7.

## Reproduction and results

On macOS arm64, run from the repository root:

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk research
```

All six native suites passed, including byte-for-byte vector comparison.
The [lab](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/restart.c) reuses the C device simulator,
FIFO and cryptography. It has no sockets. Twenty repeat runs passed all
six admission and five recovery cases. Repeats vary keys, not the network.

With no pair configured at the receiver, the same local first flight
produced these reply lengths. No session was confirmed.

| Input | Normal | Load flag set |
|---|---:|---:|
| Original HELLO | 1188 | 48 |
| Invalid mac1 | 0 | 0 |
| Changed last byte of mac2 | 1188 | 48 |

The load flag is a test [input. Userspace](../../../core/tools/axis.c)
measures load. The [shared kernel service](../../../core/tools/kmode_core.h#L119)
passes zero to control processing for raw handshakes. The [kernel](../../../platform/kernel/kcore.c#L253)
forwards them. Verify overload handling on each driver before claiming parity.
Both paths call the same [unknown-index handler](../../../core/src/device.c#L599).

The second experiment restarts B after token exchange. A attempts one
payload per simulated second beginning at t=0. The silent variant skips
the unknown-index handler in the fixture. It does not disable normal HELLO
processing. Local demand at B uses the existing transmit path before A's
first attempt. Time is measured to first delivered A-to-B payload, followed
by a checked reverse payload, with zero propagation time.

| Scenario | First delivery | RESET replies |
|---|---:|---:|
| v3 baseline | 1 s | 1 |
| Silent, only A sends | 15 s | 0 |
| Silent, B has A's address and local demand | 0 s | 0 |
| Same, first HELLO lost | 5 s | 0 |
| Silent, B has demand but no address | 15 s | 0 |

Zero means the first send opportunity. Baseline rekeys in the first
exchange but loses that payload. Five seconds is the existing retry timer.
Fifteen is the 10 s keepalive plus 5 s retry. These are simulation results,
not latency measurements. A startup policy for idle peers was not tested.

## What fits the principles?

| Candidate | Evidence and cost | Disposition |
|---|---|---|
| Start the existing handshake locally when B needs a known peer | No new fields, pre-auth state or negotiation. Needs a current address. Initiating for every configured peer could create a startup burst and disclose idle relationships. | Best recovery candidate for active peers. Keep destinations under existing configuration or Mesh authority. |
| Stay silent when no trusted address exists | Without retained state or verified input, B cannot tell a stale session from unrelated traffic. A can recover on its own timer. | Feasible with the measured delay. No blanket removal of RESET without accepting the regression and updating D008. |
| Require proof of pair membership before any first reply | A stronger goal than mac1. The initial flight currently carries no pair proof. Trying all peers before the load gate would shift linear work to unauthenticated input. A stable clear identifier would increase linkability. A previously valid proof alone cannot establish freshness. | Future version research only. Require bounded work, replay analysis, formal authentication and secrecy checks, and new vectors. No group secret. |
| Protect selected header fields | [QUIC §5.4](https://www.rfc-editor.org/rfc/rfc9001.html#section-5.4) protects selected fields. Lengths and timing remain visible. AXIS needs key lookup and lane dispatch before decryption on both data paths. | No drop-in change. Identify the specific metadata to protect before spending kernel or code budget. |
| Add padding or an encrypted outer carrier | [TLS §E.3](https://www.rfc-editor.org/rfc/rfc8446.html#appendix-E.3) discusses residual traffic analysis. An outer connection can allocate state before AXIS authentication. A stream also changes loss behavior. | No general solution under the current constraints. Reject automatic fallback, fake service replies and unauthenticated padding. |

### Byte budget

With IPv6 minimum MTU and no extension headers, 1280 − 40 − 8 = 1232.
HELLO, RESP and CONF leave 8, 44 and 1100 bytes respectively. Even a
16-byte additional tag alone exceeds the HELLO budget by 8. Padding
all three to 1224 increases their combined payload from 2544 to 3672
bytes (+44.3%) and leaves a fixed sequence. Padding an unauthenticated
reply can also worsen amplification. See [RFC 8085 §3.2](https://www.rfc-editor.org/rfc/rfc8085.html#section-3.2).

The [reference tunnel](../../../core/tools/axis.c) sets inner
MTU 1420. At full size, 1420 + 32 = 1452 bytes of UDP payload, leaving
zero room on a 1500-byte IPv6 path. This exceeds the literal principle 1
limit by 220 bytes **before** any new layer. At 1280 outer MTU the inner
budget is 1200, too small for an unfragmented 1280-byte inner IPv6 packet.
Clarify control versus DATA scope and supported path MTUs before adoption.
No fragmentation was measured.

## Discrepancies and acceptance gates

- Principle 7 lists the cookie exception but omits D008. Clarify whether
  silence covers invalid packets, anyone without a pair, or replays too.
  [QUIC §10.3](https://www.rfc-editor.org/rfc/rfc9000.html#section-10.3)
  also separates lost-state recovery from normal authenticated closure.
- Principle 8's universal drop rule is stronger than the current cookie
  gate. The optional mac2 is ignored at normal load. Changing it need not
  affect the handshake. This observation does not imply a payload forgery.
- The vector generator still labels the RESET key input as clamped.
  [v3 identity initialization](../../../core/src/handshake.c#L69) copies
  the seed unchanged. The generated bytes match. Correct the label and
  fixture together in a separate review.
- Compare real bidirectional delivery, loss and first useful payload on
  restart with fresh, missing and stale endpoints, simultaneous restart,
  NAT changes and load, in userspace, mixed and kernel modes. Include idle
  peer fan-out and small-packet throughput. Check path MTUs 1280 and 1500.
- For passive privacy, use consented captures with independent networks
  and applications held out. Report false positives, misses and overhead
  separately. [RFC 6973 pp. 22–23](https://www.rfc-editor.org/rfc/rfc6973.html#page-22)
  describes traffic analysis. No live probing or public-network claim.
- No production lines added. Any later adoption must account for principle
  11's existing budget pressure. The current symbolic model does not prove
  traffic privacy, RESET safety or timer behavior.
