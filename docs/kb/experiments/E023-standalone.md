# E023 · Standalone restart recovery without unknown-index replies

2026-12-18 · codex/unified-axis at c2ee76a · [E022 follow-up](E022-silent-recovery.md)

**Keep D008 pending a better trade-off.** No Mesh, external event or stored
session key was needed to match v3 in selected cases. No candidate met the
no-regression goal across the matrix. Silence here means zero RESETs on
unknown DATA. The independent pre-pair HELLO behavior in E022 remains.
Locally initiated traffic is visible and never triggered by an unknown index.

## Experiment

Run from the repository root on a native test host:

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk research silence standalone
```

[Source](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/standalone.c) · [Timed FIFO](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/timed.h) ·
[Full output](data/E023-standalone.txt). Columns are RTT in ms, case, v3,
cache, watch, combined. Cells show first forward/reverse delivery in ms
and the count of speculative A handshakes after the colon. Minus one means
no delivery within 22 simulated seconds. A sends every 10 ms. Reverse
traffic starts after forward delivery. Each success requires repeated
delivery both ways. Timed encrypted probes and replies use the actual
device frame implementation. Fixed symmetric delays exclude CPU and disk
time. Ten repeated runs and a separate ASan/UBSan run matched on macOS
arm64. E021, E022 and all six native suites passed.

- **Cache.** B saves its peer endpoint learned through authenticated CONF
  to a temporary file. After device destruction and initialization, B
  tries a fresh handshake from this hint. No live key, nonce counter,
  replay state or token is restored. A missing record models loss of the
  cache while provisioning survives. This is a synthetic single-pair
  round trip, not durable storage or a power-cut test. A past address
  may be reassigned. A real cache needs profile and peer binding,
  integrity, access controls, invalidation on revocation and an explicit
  stale-address policy. Never treat the address as authentication.
- **Watch.** At demand, A checks the existing session via an encrypted
  PROBE. A missing ACK after one previously measured RTT triggers a new
  handshake without discarding the old key. With no sample use the
  existing one-second cold probe timeout. One RTT is a lab target derived
  from the D008 response turn, not an approved timer. Current v3 normally
  probes multiple paths only. This experiment adds single-path work.
- **Combined.** Run both policies. A stops watching when its active slot
  changes. Parallel initiations can still duplicate work.

## Results

Across 28 restart comparisons (14 cases × two RTTs), combined was faster
in 13, equal in five and slower in six. In two more it restored service
where v3 timed out after B moved. In two neither recovered after both
addresses changed. All candidates emitted zero RESETs. Six additional
healthy controls delivered data. Combined unnecessarily initiated a
handshake in four of them (2 ms added RTT or one lost ACK at each RTT).
No frequency or field reliability estimate follows.

| Case at 100 ms RTT | v3 | Cache | Watch | Combined |
|---|---:|---:|---:|---:|
| Reachable | 350 | 200 | 350 | 200 |
| Cache missing or A moved | 350 | 15250 | 350 | 350 |
| Both reboot, A retains configured B | 250 | 200 | 250 | 200 |
| Cache missing, no prior RTT sample | 350 | 15250 | 1250 | 1250 |
| Cache missing, RTT halved | 350 | 15250 | 450 | 450 |
| Cache missing, pre-reboot ACK in flight | 350 | 15250 | 400 | 400 |

At 10 ms RTT the same three combined failures cost 990, 10 and 10 ms.
The pre-reboot ACK can arrive after B has already lost state. Without a
reachable hint or an authenticated fresh signal, delay and loss can look
like restart. With both destinations stale and no alternative route,
neither peer has an address at which it can reach the other.

## Mid-stream reboot with no cache

A keeps sending one-way traffic. B restarts at each millisecond offset
within one RTT after three warm-up RTTs. Only B knows the restart time.
Compare first post-restart delivery to D008 with the same offset.

| Ordered, lossless link | One outstanding check | Check alongside every send |
|---|---|---|
| 10 ms RTT | 10 ties | 10 ties |
| 100 ms RTT | 10 ties, 90 slower by up to 90 ms | 100 ties |

Dense checks require up to ten concurrent IDs in this fixture. Current
per-path tracking has one. The lab queue assumes ordered ACKs. At 100
sends/s, 42-byte probes and 42-byte ACKs add 200 packets/s and 8400
bytes/s in UDP payload across both directions per active pair, before
IP and UDP headers. At 10 ms RTT the single outstanding policy already
runs at this rate. The dense result covers only stable, warmed-up,
lossless links. It cannot justify per-packet work on a kernel data path.

## Limits and decision

Reject unconditional one-RTT timeouts and per-send checks for production.
A bounded, authenticated-address cache is a candidate optimization only
where its privacy cost is acceptable. Preserve the existing key-erasure
rules. A production proposal must cover idle peers, stale hints, address
reuse, reorder, correlated loss, real reboot durability, kernel and user
paths, packet rate, power and code budget. No wire, core or driver change.
