# E027 · Silent recovery against D008

2026-12-18 · codex/unified-axis · working tree based on c2ee76a

## Repairs verified before comparison

[E026](E026-nat.md) preserves the original observations. Its fixtures
now assert the corrected behavior. Authenticated control frames still
reach the service but cannot change the endpoint in either kcore or the
service. Only lane zero can roam. A failed learned destination remembered
after eviction now yields to an UP path. A newly configured endpoint
without a path record remains eligible. No timer or wire changes.

* All 80 UDP loopback trials agreed across receive paths. The reverted
  route went from no delivery in 22 s to delivery at 50 ms and a reply
  at 100 ms in simulated time.
* Linux arm64 guest, two namespaces, freshly built module. With duplication
  and keepalive off in userspace, temporarily rewrite the sender's source
  to an unreachable alias, restore the original route and wait 29 s.
  After eviction, 1000-byte ping payloads passed 5/5 each way.
* In mixed and kernel-only modes, rewrite only TOKEN traffic from B
  (UDP length 58). Verify the rewrite counter and unchanged endpoint
  at A. Both modes passed 5/5 each way with 1000-byte ping payloads.
  These tests cover source rewriting in a virtual network.

## Recovery experiment

[Code](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/deadline.c) · [Results](data/E027-deadline.txt)

A sends every 10 ms. B loses session state while A's external mapping
changes without notification. B remains reachable. No Mesh or saved
session secrets. The lab suppresses unknown-index replies except in
D008. Existing keys stay in place during speculative initiation. No
changes to the production key lifecycle. Silence here permits outgoing
checks on demand and normal authenticated protocol traffic.

Use the earlier HELLO to RESP interval as an RTT estimate. At first
demand, send one encrypted check. While continuously sending with no
return application traffic, space new checks by one second. With regular
return traffic, infer a missing reply after the larger of half the
estimate and the last observed arrival interval, with unanswered sends.
Allow one speculative initiation per trial. Fast evaluates every simulated
millisecond. Checked requires another challenge on suspicion. Tick100
samples fast every 100 ms like the service timer. On-send evaluates
fast only when A already sends application data.

Sweep each millisecond from 2000 through 2999 after traffic starts.
Measure time from restart to B receiving fresh payload. Require continued
delivery both ways. Compare each phase to D008 at the same RTT and phase.
The counts are paired comparisons, not probabilities on real networks.

| Traffic | RTT ms | D008 ms | On-send ms | On-send at least as fast | Tick100 at least as fast |
|---|---:|---:|---:|---:|---:|
| Duplex | 10 | 35–44 | 35–44 | 1000/1000 | 0/1000 |
| Duplex | 100 | 350–359 | 340–349 | 1000/1000 | 200/1000 |
| One-way | 10 | 35–44 | 30–1029 | 15/1000 | 0/1000 |
| One-way | 100 | 350–359 | 300–1299 | 60/1000 | 60/1000 |

After idle, one check at first demand matched 35 and 350 ms. When RTT
fell from 100 to 50 ms, the stale estimate cost 50 ms (225 vs 175).
On-send matched fast throughout this grid without a new polling timer.
Duplex needed one added check at startup. One-way needed up to four
including warm-up. Counts exclude ordinary D008 maintenance.

Both steady healthy controls avoided speculation. A 200 ms application
pause, a missing check reply and a 2 ms RTT increase each caused a false
handshake at both RTTs. Checked reduced six false starts to two but
missed all 2000 duplex deadlines. Its retry replaces the outstanding
probe ID, so late replies can lose their match. Healthy rows in the
raw file are controls. Read starts there, not delivery times.

## Decision

Keep on-send in the lab. During a one-way stream just after a successful
check, a healthy silent receiver and a restarted silent receiver can
produce identical observations until the next expected response.
Earlier action in one history also acts in the other. A universal D008
deadline would require more information or accepting speculative work
on healthy sessions. The one-attempt cap also leaves repeated failures
and rearming untested. Next test delayed replies with two independently
matched challenges, irregular application traffic and a bounded retry
budget. Kernel send visibility, concurrent rekeys, real NAT, WAN jitter
and device power remain open. No production P0-A policy was enabled.

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk nat rebind deadline
```
