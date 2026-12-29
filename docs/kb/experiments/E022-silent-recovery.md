# E022 · Can a restarted peer remain silent without slower recovery?

2026-12-18 · codex/unified-axis at c2ee76a · P0 follow-up to
[E021](E021-v3-privacy.md). Isolated lab only.

**No unconditional replacement for D008 passed.** A local handshake at
restart improves recovery with a reachable destination. The same policy
loses up to 14,990 ms here without one. Keep production unchanged.

## Two acceptance conditions

1. An unknown DATA index must cause no outbound packet. A local start
   must be independent of inbound traffic, including its source address.
   Compare first useful A→B delivery with v3 under identical application
   demand. Verify subsequent delivery in both directions.
2. Stronger than the public-ID test in principle 7, require silence before
   pair membership is established. Evaluate duplicate authenticated
   messages separately. Neither a valid public-ID mac1 nor a cookie
   establishes membership. Silence for unknown DATA alone cannot pass
   this second test.

## Reproduce

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk research silence
```

The [fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/silence.c) includes the production
device source once to access its internal initiation function, without
changing the library. Real v3 cryptography, simulated time and FIFO,
no sockets. Columns are first forward/reverse delivery in ms followed
by RESET count in brackets. The reverse sender starts after first
forward delivery. Twenty repetitions on macOS arm64 gave identical
results. A separate ASan/UBSan build matched. E021 and all six native
suites passed, including the v3 vector comparison.

A sends a four-byte payload every 10 ms from B's restart. Both devices
tick every 10 ms. Receive precedes tick and send. Fixed symmetric delay
and zero processing time isolate protocol turns. Baseline uses D008.
The candidate suppresses unknown-index replies and starts one handshake
at B from local configuration, even without B application traffic.
Only the late test defers the start. Stale destinations discard sends.
The loss tests drop the first named message in either initiation
direction. Load forces the device cookie flag on both ends. No-token
restarts B before the first token tick. All other tests start after
token exchange. A retains B's reachable address throughout.

| Scenario | 10 ms RTT, v3 → candidate (ms) | 100 ms RTT, v3 → candidate (ms) |
|---|---:|---:|
| Reachable | 35 → 25 | 350 → 200 |
| Missing destination | 35 → 15025 | 350 → 15250 |
| Stale destination | 35 → 15025 | 350 → 15250 |
| HELLO lost | 5035 → 5025 | 5350 → 5200 |
| RESP lost | 5035 → 5025 | 5350 → 5200 |
| CONF lost | 5035 → 5025 | 5350 → 5200 |
| Cookie required | 45 → 35 | 450 → 300 |
| Both restart | 25 → 25 | 250 → 200 |
| Start delayed by 500 ms | 35 → 525 | 350 → 700 |
| No token yet | 15025 → 25 | 15250 → 200 |

All 20 candidate runs emitted zero RESETs. First delivery improved in 13,
tied in one and regressed in six. These scenarios have no prevalence
weights. With no token the baseline emitted 1502 and 1520 RESETs,
respectively, without recovering early. These were counted at the
simulator's send boundary. No inference about real packet rates follows.

## Missing information and a conditional solution

After a state-losing restart, B has no trusted target in the missing
case. If unknown DATA yields no response and no independent event
arrives, A sees identical silence whether B restarted or the path is
delayed. With the same traffic and unchanged timers, A has no reason to
start earlier in just the restart case. The first normal trigger here is
the 10 s keepalive plus 5 s retry threshold. A speculative handshake on
healthy paths would change steady-state costs. This argument assumes
no retained authenticated session state or new on-wire proof.

We injected one ideal, trusted restart event at A. It invokes the
existing initiation path while retaining the current key until normal
confirmation. B never uses the unknown packet as a destination.
There is **no implemented notification channel** in this experiment.

| RTT | Baseline | Event at restart | After 1 RTT | After 2 RTT |
|---|---:|---:|---:|---:|
| 10 ms | 35 | 25 | 35 | 45 |
| 100 ms | 350 | 250 | 350 | 450 |

Both missing and stale cases produced these times (12 comparisons).
D008 spends one round trip delivering old DATA and returning RESET.
An equally prompt independent signal can replace that turn in this
fixture. This is a relative deadline from first attempted send under
these conditions, not a universal latency guarantee. A Mesh notification
would need authenticated origin, freshness across restart, deduplication,
bounded fan-out and a path independent of the failed session. A standalone
peer cannot assume such a service. Never trust an unauthenticated hint
or discard a working key in response to it.

## Admission is a separate blocker

With mismatched pair secrets no session was confirmed. Repeating the
initial HELLO still returned 1188 bytes normally or 48 under forced
load. In [v3](../../spec/axis-v3.md) the pair secret first affects the
initiator's proof in CONF. Dropping every HELLO lacking that proof
would also prevent legitimate first contact. Requiring prior membership
proof needs separate protocol design and formal checks before adoption.

A duplicate accepted CONF elicited 32 bytes without a new handshake,
as required by [inherited §8.3](../../spec/axis-v2.md#83-确认重传与重复).
A retry after a lost confirmation can be byte-identical to a replay.
Strict silence for every repeat conflicts with that recovery rule.
The load test does not resolve the kernel adapter discrepancy in E021.

## Decision

Reject unconditional RESET removal and automatic startup for every
configured peer. The tested benefit is conditional on timely, trusted
reachability. No core, wire, timer, production line count or deployment
change. Real drivers, NAT changes, idle-peer costs, asymmetric loss,
long-term simultaneous rekey stability and an independent signal source
remain unverified. Require real bidirectional transition tests and
a formal review of any new authentication claim before adoption.
