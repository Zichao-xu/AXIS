# E030 · One-use recovery credentials

2026-12-18 · codex/unified-axis · c2ee76a plus local E026 repairs

**Do not adopt.** Durable consumption can reject a repeat. A first copy
can still spend the credential and direct a reply to a different address.
Normal packets in flight can do the same to a stale address. No candidate
met strict silence, low write cost and D008 timing together.

## State boundary

[Timing fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/ticket.c) · [Output](data/E030-ticket.txt)

Assume one pair, one direction and lane zero. At session setup B assigns
a non-repeating generation to A via an assumed authenticated channel.
The lab starts with that grant already provisioned. The new generation
must be durably allocated before issue. Reissue, concurrent writers,
counter rollover, rekey overlap and multi-lane ordering are not solved.

A adds a 16-byte tag to each sealed business packet under the original
session. It derives a separate HMAC-SHA3-256 key from the configured
pair secret, a lab label, ordered IDs and the implicit generation. The
tag covers the complete DATA packet including its existing counter.
Temporary keys are wiped. No old traffic, ephemeral or biscuit key is
stored for recovery. No clock, Mesh, extra heartbeat or negotiation.
Disclosure of the pair secret may identify recorded traffic by tag.
The prototype assumes fixed-length test payloads. A real wire change
would need framing and version review. A 1232-byte UDP limit leaves
1184 payload bytes. At 100 sends/s the extra tags cost 1600 bytes/s.

B keeps one 64-bit word per direction and pair. The high 32 bits identify
the generation. The low 32 bits hold a spent flag or the next acceptable
counter. This is a logical record, excluding storage integrity, mapping,
rollback protection and atomicity. No proof of minimum byte count.
For a single fixed grant one bit can distinguish spent from unused, but
a reusable bit alone cannot distinguish generations. An ordered stream
with N+1 possible consumed prefixes needs at least ceil(log2(N+1)) bits
to distinguish them exactly, assuming no other source of state.

* Single spends the grant only on the first valid missing-index request.
  A recorded normal packet can redeem it after restart.
* Pinned adds the previously trusted endpoint to Single. The address is
  deliberately stale after the simulated NAT change. Count its storage
  separately unless already configured.
* Serial advances on every authenticated envelope before delivery or
  RESET, including normal traffic, with a zero-latency durable store.
  This rejects earlier counters even if reordered. The 32-bit test
  profile fails closed before overflow and cannot cover all v3 counters.
* Serial+1ms adds a fixed 1 ms delay before releasing the RESET only.
  This is a sensitivity test, not measured storage performance.
* Block16 commits an upper bound before the first of 16 counters is
  used. A volatile cursor tracks progress. On reboot skip all remaining
  counters in the reserved range. The sender has no signal to skip them.
  Sixteen is a test point, not a proposed constant.

## Paired timing

Same grid as [E029](E029-recovery.md), real v3 crypto, simulated delivery.
A sends every 10 ms. B loses session state while A's mapping changes.
At 10 and 100 ms RTT, sweep one second per continuous direction pattern,
one 370 ms burst cycle and one cold start. Measure first fresh payload
at B with subsequent traffic in both directions. There are 4742 paired
cases per policy and 28452 runs including D008. No injected copies in
this grid. Raw ranges exclude failures. Counts show paired successes,
no delivery within 1500 ms, and maximum simulated commits excluding issue.

| Policy | At least as fast as D008 | No delivery within 1500 ms |
|---|---:|---:|
| Single | 1507 | 3235 |
| Pinned | 0 | 4742 |
| Serial | 4742 | 0 |
| Serial+1ms | 340 | 0 |
| Block16 | 1237 | 0 |

At 100 ms RTT all 2000 continuous Single trials lost the only reply.
The earliest in-flight packet spent the grant on the old mapping.
Serial allowed a later packet to recover, but at 100 commits/s in steady
traffic. A 1 ms reply delay missed the next scheduled application send
in every continuous case. The 10 ms penalty is specific to this cadence.
Block16 reduced peak continuous commits from 310 to 20. At 10 ms RTT
its 35–189 ms range compares with 35–44 ms for D008. None of these
results imply a physical device deadline or permanent failure.

## Replay and first arrival

[Process tests](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/ticket-store.c) · [Results](data/E030-store.txt)

A child reopens an eight-byte temporary record, validates a request and
exits at a chosen step. The parent recreates B and reloads the record.
The response is a real 24-byte RESET written to a pipe. Single and
Serial each passed all four process-exit expectations.

| Exit point | Reply bytes | Same request usable after reload |
|---|---:|---|
| Before write | 0 | Yes |
| After write and fsync, before reply | 0 | No |
| After write, fsync and reply | 24 | No |
| Reply before write, negative control | 24 | Yes |

The second row prevents retry even though no reply left. Restoring
an earlier eight-byte image reopened both grants. A truncated record
failed closed. A valid-length corrupted record is not protected here.
These are single-writer process exits, not power cuts, torn-write tests
or a rollback-resistant store. All 416 individual bit changes per
variant failed validation. No production I/O was changed.

Both policies accepted an unseen valid copy from another address first
and rejected the matching original. Serial accepted the next number.
A current pin refused a different address but accepted identical source
metadata. Pinning the old address failed on real movement in the model.
Identical request bytes and observed source can arise from a genuine
first delivery or a forwarded copy. More consumption state cannot
distinguish these inputs. Independent return-path evidence is required.
A challenge to an unverified source already sends a packet, contrary to
the strict silence target here. Compare [TLS single-use tickets](https://www.rfc-editor.org/rfc/rfc8446.html#section-8.1)
and [QUIC path validation](https://www.rfc-editor.org/rfc/rfc9000.html#section-8.2).

## Symbolic scope

[Model](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/ticket.pv) · [Runner](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/ticket-model.sh) · [Results](data/E030-model.txt)

One ideal atomic redemption per generation gave injective correspondence
with issue. The wrong-path event remained reachable. Allowing repeated
redemption after rollback broke injectivity. The separate v3 extension
made the grant generation public and added an abstract MAC on confirmed
A data. Both payload queries survived later pair-key disclosure. Both
failed when biscuit keys were also retained. This does not verify the
full recovery protocol, physical erasure, tag truncation, device storage
or repeated grant issuance. Existing v3 RESET token handling, startup
limits and the separate HELLO behavior are unchanged.

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk ticket ticket-store
sh formal/run.sh /path/to/proverif
sh lab/privacy/ticket-model.sh /path/to/proverif
```
