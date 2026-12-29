# E029 · Who authorized this recovery request?

2026-12-18 · codex/unified-axis · c2ee76a with local E026 repairs

**Reject adoption.** Authenticating a request carried by the first
business packet can match D008 without probing. Origin alone cannot
establish freshness after restart or authenticate a new NAT mapping.
Even perfect clocks leave a first-copy race. This experiment changes
neither production v3 nor its existing unknown-index RESET behavior.

## Experiment

[Source](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/recovery.c) · [Timing and controls](data/E029-recovery.txt)

[E028](E028-feedback.md) tested sparse feedback. Here A does not know
which packet will first reach a restarted B, so every A payload carries
a separate request. A MAC covers the sealed DATA including its header
and an eight-byte little-endian timestamp. The first 16 bytes of
HMAC-SHA3-256 use a temporary key derived with the same primitive from
the existing pair secret, a separate lab label and ordered node IDs.
The key and MAC scratch buffers are wiped. No traffic key is restored.
The clear timestamp and ability to test recorded tags after pair-secret
disclosure are privacy costs, even if the contents stay secret.

B has one provisioned peer. For a missing index, reject bare DATA and
require the request gate before invoking D008 with its existing token,
rate cap and startup window. Known indices follow normal DATA validation
after stripping the lab trailer. Only the missing-index case verifies
the outer fields. Do not use them for path changes or key installation.
The fixture identifies envelopes by fixed length. This is incompatible
with v3 and leaves framing, multi-peer lookup, CPU exhaustion protection,
outer-field integrity on known indices and bidirectional integration
unresolved. A valid request still needs the old token at A and a fresh
confirmed handshake. It does not authenticate the original plaintext to B.

## Paired simulated delivery

A sends every 10 ms. B loses all session state as A's mapping changes.
An in-flight RESET to the old mapping cannot reach A. Simulated time,
real v3 cryptography, no CPU delay, symmetric 10 and 100 ms RTT, device
ticks every 100 ms. Sweep every ms for one second per continuous flow,
370 ms per burst cycle (130 ms active), and one cold start per RTT.
Count first fresh delivery from restart and require further delivery both
ways. Six policies including D008, 4742 trials each. No routine probes.

| Policy | One-way | Duplex | Burst | Cold | Total at least as fast as D008 |
|---|---:|---:|---:|---:|---:|
| MAC only | 2000 | 2000 | 740 | 2 | 4742 |
| Exact clocks, no margin | 2000 | 2000 | 740 | 2 | 4742 |
| 5 ms margin, sender 5 ms ahead | 2000 | 2000 | 740 | 2 | 4742 |
| 5 ms margin, aligned | 1000 | 1000 | 655 | 0 | 2655 |
| 5 ms margin, sender 5 ms behind | 0 | 0 | 570 | 0 | 570 |

A clock gate accepts stamps from boot plus margin through now plus
margin, strictly above the highest accepted request stamp in this boot.
The 5 ms sensitivity point is half the send interval, not an assumed
device guarantee. With aligned clocks the margin turns 35–44 ms into
40–49 ms at 10 ms RTT and 350–359 into 355–364 ms at 100 ms RTT for
either continuous flow. Losing a burst's last packet can cost the entire
quiet interval. No clock synchronization, disk I/O or hardware tests.

## What failed

* The gate rejected a wrong pair key, bare DATA and all 480 single-bit
  changes to a 60-byte request. The MAC-only gate accepted a recorded
  request twice. A clock gate rejected an already accepted duplicate
  during one boot. Clock rollback or a fast sender without a margin
  admitted pre-boot requests. A 5 ms margin rejected the tested old
  request from a sender 5 ms ahead. Time quantization, equal timestamps
  and reordering can suppress valid requests. There is no general replay
  guarantee. Compare [TLS 1.3 sections 8.2–8.3](https://www.rfc-editor.org/rfc/rfc8446.html#section-8.2)
  on startup overlap and the limits of freshness checks.
* With a fresh copy from a different address arriving first, the gate
  authorized that address and refused the original. The source address
  is outside the MAC. The sender cannot reliably bind an unknown NAT
  mapping. No session is installed by this test, but an observer can
  elicit a reply. Strict silence against copied requests therefore fails.
* A separate serial-number control modeled the last durably accepted
  value. It rejected a recorded duplicate. Falling one write behind
  admitted it. Even perfect storage cannot identify a previously unseen
  valid copy. This tests comparison logic, not a persistent store.
* The same authenticated bytes could be a legitimate first delivery
  from a changed mapping or a copied first arrival. Without independent
  information about that mapping, the gate sees identical inputs.
  A return-path challenge would itself send a packet before resolving
  the ambiguity. This is a limit of this design under strict silence.

## Evidence and cost

[Symbolic checks](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/recovery-model.sh) · [Results](data/E029-model.txt)

The extended v3 model exposes an abstract MAC and timestamp with the
confirmed A payload. Both payload secrets remained hidden after later
pair-secret disclosure. Deliberately retaining biscuit keys as well
broke both queries. A separate origin model proved correspondence with
a send but failed injective correspondence as expected. It models no
clock gate, source validation, response token, tag truncation or machine
erasure. A native check verified zeroed keypair and control AEAD storage
after wiping an unheld slot. This is not proof of crash-time erasure.
The separate pre-pair HELLO issue in E021 remains.

[CPU fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/recovery-cost.c) · [Measurements](data/E029-cost.txt)

24 extra bytes per payload, 2400 bytes/s at 100 sends/s. A 1232-byte
UDP limit leaves 1176 payload bytes instead of 1200. In three macOS
arm64 runs of 20000 operations per size, median wrap and single-peer
verification took 2.537 and 2.530 microseconds for four payload bytes,
3.718 and 3.728 for 1176. Process CPU time including key derivation,
excluding existing DATA encryption. No driver or throughput claim.
No Mesh, release, persistent session state or new core code.

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk recovery recovery-cost
sh formal/run.sh /path/to/proverif
sh lab/privacy/recovery-model.sh /path/to/proverif
```
