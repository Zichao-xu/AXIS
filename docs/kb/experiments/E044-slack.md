# E044 · Recovery with a latency allowance

2026-12-18 · codex/unified-axis · c2ee76a with local edits

**Decision.** Allow recovery comparisons with extra round trips. Keep
D008 as a measured reference. Its unknown-index response remains an
open silence conflict. None of the tested policies resolves both missing
feedback and strict first-arrival silence. No production change.

[Runner](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/slack.sh) · [Fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/slack.c)
· [Results](data/E044-slack.txt)

Reuse [E028](E028-feedback.md), including a simultaneous restart and
unreported change of the sender address. Active one-way traffic gets at
most one sparse receipt per second. On missing feedback the sender
checks twice or makes one extra check only after both go unanswered.
The extra check waits one observed RTT, rounded to the next send.
All candidates suppress unknown-index RESET in the simulator. The
cookie columns set the restarted receiver under load. This exercises
an actual extra flight pair, without changing the ordinary grammar.

Run 4,744 restart schedules per policy per build, plus 30 original
healthy controls for each check count and two extended loss controls
per build. Total 47,564 trials across stock v3 and the E041 paired
build. All restart trials required first useful delivery and continued
traffic both ways. Per-schedule timing and control summaries matched
between builds. Counts below use each schedule once. Compare against
the ordinary D008 path with the same traffic. Allowances use initial
RTT, including the two controls where latency drops. They are sensitivity
points, not promised service levels.

| Policy | Within D008 + 1 RTT | + 2 RTTs | + 1 second |
| --- | ---: | ---: | ---: |
| Two checks | 241 | 2355 | 4465 |
| Three checks | 5 | 241 | 4355 |
| Two and cookie | 5 | 241 | 4355 |
| Three and cookie | 0 | 5 | 4245 |

Two checks met the two-RTT allowance on all 2,000 duplex schedules,
but only 125 of 2,000 steady one-way schedules. Waiting for sparse
feedback dominates there. A third check reduced false starts from
2/30 to 0/30, then both extended controls started unnecessarily when
the empty receipt and three replies were lost. Idle added zero traffic.
A steady minute with feedback used 60 empty receipts. Without peer
support, 60 or 110 checks per minute remained a cost. No adoption.

## What an extra exchange can establish

[DTLS 1.3 §5.1](https://www.rfc-editor.org/rfc/rfc9147.html#section-5.1)
uses a stateless cookie. [QUIC §8.2](https://www.rfc-editor.org/rfc/rfc9000.html#section-8.2)
tests path reachability. A challenge already constitutes a reply.
It cannot meet the stronger zero-byte requirement on a copied valid
first arrival from a reassigned address. The [E032](E032-boundary.md)
argument for that first decision survives a relaxed deadline. The
principle 7 cookie exception remains limited to its specified conditions.

Run `sh lab/privacy/slack.sh`. The runner checks paired timings against
stock before summarizing. Native and ASan/UBSan summaries matched.
The original E028 grid reproduced byte for byte. See [E045](E045-flights.md)
for loss costs. Simulated timing excludes CPU, queueing, physical NAT,
drivers and WAN effects. The single-attempt cap cannot model recurrent
outages. Case counts are not probabilities.
