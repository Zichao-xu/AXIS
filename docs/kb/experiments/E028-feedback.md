# E028 · Feedback during one-way traffic

2026-12-18 · codex/unified-axis · c2ee76a plus local E026 repairs

**Keep D008.** Sparse receipts reduced the cost of feedback. They left
blind intervals longer than the D008 recovery budget. Requiring evidence
before starting a handshake reduced false starts and missed more deadlines.

## Why the gap persists

Consider a reachable B that loses its session and has no current address
for A after a NAT change. A sees no local event. B ignores unknown DATA.
There is no Mesh, external notification or pending handshake. In the
healthy comparison, B has nothing to send until its next scheduled
receipt. Pick a restart just after a receipt leaves B. That receipt can
still reach A in both histories. Until a later response is due, A sees
the same inputs and cannot distinguish these histories.

In the 10 ms RTT grid, restart B just before A sends through its new
mapping. DATA reaches B at 5 ms. D008 returns RESET and A starts HELLO
at 10 ms. Fresh key confirmation takes another 20 ms before the next application send.
With 10 ms send spacing aligned to this exchange there is no slack.
To avoid a speculative start, A needs a distinguishing signal by the
time RESET would arrive. The new mapping can first appear on any
of the 100 sends per second. Feedback once per second cannot
cover those deadlines. Even per-packet feedback could itself be lost.
This counterexample applies to the current v3 exchange under these
assumptions. It does not rule out a reachable restart address as in
[E024](E024-minimal.md) or a different protocol.

## Isolated comparison

[Fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/feedback.c) · [Raw results](data/E028-feedback.txt)

Real v3 messages on a simulated symmetric FIFO, 100 ms device ticks,
10 ms application cadence, receive before send. A observes on sends.
B emits an authenticated lane-zero empty DATA only on successful payload
receipt when a reverse send is absent and the previous reverse cadence
permits it. Limit to once per second, or 250 ms for a cost comparison,
using the existing new-path timeout and multipath interval as lab values.
No new periodic wakeup. Both intervals require matching local policies.
No additional saved state, wire format, key lifetime or production change.
Unknown DATA yields zero RESETs in every candidate. The separate pre-pair
HELLO behavior from [E022](E022-silent-recovery.md) remains.

* Direct starts on missing first or regular reverse traffic as in
  [E027](E027-deadline.md). After a sparse receipt it verifies a miss.
* Verify always checks a miss. Use the initial HELLO to RESP time as
  an estimate. Send a second PROBE after half that estimate if still
  unanswered, retaining both random IDs. Either authenticated matching
  ACK, fresh reverse data or a subsequent empty can cancel the attempt.
  Wait a full estimate after the second check. All actions round up to
  the next business send. At most one speculative handshake per trial.
  Previous keys stay active during initiation.
* Legacy suppresses B's extra receipts while retaining v3 PROBE handling.
  This models a mixed deployment on a healthy connection.

Sweep every millisecond of a second starting at 2 s. Measure first fresh
payload from restart and require continued delivery both ways. Compare
each restart with D008 at the same phase. The burst test sweeps one
370 ms cycle with sends in its first 130 ms. Two RTTs, 4744 restart
cases and 30 healthy controls per policy, 19096 runs including D008.

| Flow | RTT ms | D008 ms | Direct 1 s | Verify 1 s | Verify 250 ms |
|---|---:|---:|---:|---:|---:|
| One-way | 10 | 35–44 | 50–1049 | 50–1049 | 50–299 |
| One-way | 100 | 350–359 | 450–1449 | 450–1449 | 450–699 |
| Duplex | 10 | 35–44 | 35–44 | 55–64 | 55–64 |
| Duplex | 100 | 350–359 | 340–349 | 490–499 | 490–499 |
| Burst | 10 | 35–284 | 40–1149 | 40–1149 | 40–409 |
| Burst | 100 | 350–669 | 740–1849 | 740–1849 | 740–1109 |

Direct matched or beat D008 on 2000/2000 duplex phases, 0/2000 one-way
and 5/740 burst phases. Verify matched 0/2000 duplex and 0/2000 one-way
at either interval. Direct matched both fixed-RTT cold starts. With a
100 to 50 ms drop it took 225 ms against 175 ms. A faster path can make
the historical estimate too conservative.

## Cost and false starts

Per minute of regular one-way traffic, each 1 s candidate added 60
empty packets and zero checks at both RTTs. That is 32 UDP payload
bytes/s versus 84 for E026's challenge plus response, excluding headers.
The 250 ms comparison sent 240 empties, 128 bytes/s. Idle added zero
in six seconds. Bursts caused extra checks. With legacy B, Verify 1 s
sent 60 or 110 checks per minute at 10 or 100 ms RTT respectively.

Direct started unnecessary handshakes in 7/30 controls. Both Verify
variants did so in 2/30, when one receipt and both check replies were
lost. No false starts with a 200 ms pause, a skipped application send,
one lost reverse packet, a 2 ms RTT increase, losing a receipt plus one
reply, or losing a receipt while RTT increased. These are deterministic
controls, not network rates. A false start can mask later failures under
the one-attempt cap. No general loss tolerance or security proof.

In the output, each policy lists delivery range in ms, paired successes,
total monitor starts, maximum added checks and maximum empty receipts.
Negative times mark controls. Check replies are extra. Counts exclude
normal maintenance. The legacy and long cases run 60 s, other controls
6 s. The simulator does not model queueing, CPU, kernel event delivery,
real NAT, repeated failures, concurrent rekey or device power.

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk feedback
```

Two native runs and an ASan/UBSan run matched on macOS arm64. The seven
core suites and all five earlier timed fixtures passed. E027 output
matched the saved grid byte for byte.
