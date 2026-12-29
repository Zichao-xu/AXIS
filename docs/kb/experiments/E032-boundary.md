# E032 · P0-A decision boundary

2026-12-18 · codex/unified-axis · c2ee76a plus local E026 repairs

**Close this investigation under the present assumptions.** No candidate
qualifies for adoption. D008 remains the comparison baseline. Its
unknown-index RESET still conflicts with the strict silence target.
This conclusion neither approves an exception nor rules out all future
protocols. No production change.

## Scope

B loses session state and cannot initiate to a current address for A.
A's NAT mapping changes without a local signal. No third party reports
ownership. One-way application traffic need not cause feedback before the
deadline. Keep v3 confirmation before payload, with no handshake already
in flight. No early data or reuse of erased keys.

Distinguish three requirements. Principle 7 disallows replies to failed
authentication except the specified cookie case. P0-A additionally
requires zero response to a copied first arrival from a reassigned
address even if the original authenticator is valid. Avoiding unnecessary
handshakes on healthy connections is a separate cost objective. The
stronger requirements are explicit premises of the arguments below.

## One decision lemma

Take two executions with the same local state and observations through
a decision deadline. Couple the decision maker's random coins in both
executions. Every local step then has the same inputs, so by induction
every output before the deadline is identical. If an action is required
in one execution and forbidden in the other, no such local policy
guarantees both. For randomized policies let p be its probability of
acting by the deadline. The two conditional error probabilities are p
and 1−p. They sum to one on this pair. This is not a field error rate.

## A · Starting recovery

[Native witness](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/boundary.c) · [Results](data/E032-boundary.txt)

Fork from a common established session. At t=0 A sends through a single
working outbound route. B receives at 5 ms in the healthy run. In the
other run B restarted and silently discards the old DATA. Neither run
gives A an inbound message or local event through 10 ms. Outbound sends,
timers and the state at A are identical through the decision point.

Under D008 the 5 ms arrival produces a RESET at A at 10 ms. The next
four one-way flights are HELLO, RESP, CONF and confirmation. At 30 ms
A can send the next scheduled payload, delivered at 35 ms. With sends
every 10 ms an independent trigger at 10 ms ties this. At 11 ms it
delivers at 45 ms. The witness assumes receive before send at a tie.
The trace ends at 50 ms. A negative timestamp means no event by then.

The lemma applies to starting by 10 ms. A policy that always starts in
the restarted history must also start in its healthy twin. This proves
a trade-off with speculation, not an unconditional impossibility of
fast initiation. Even rare feedback is enough for some schedules.
A universal guarantee must cover this schedule too.

## B · Sending the first response

Consider a valid, unused first flight bound to address X. In one
execution its author still receives at X. In the other the same bytes
arrive first from X after X has been reassigned. B has identical
keys, replay history, clock readings, packet bytes and observed source.
The current recipient at X is hidden. The lemma now applies to B's
first response. An unused ticket, perfect duplicate log and exact
clock cannot distinguish those first arrivals. A challenge or a
handshake response already sends bytes. Proof in a subsequent flight
can protect session installation but cannot retract that first reply.
The argument also covers a finite sequence before the first response
if the same entire sequence can be copied before reassignment.

[E031](E031-path-proof.md) supplies the controlled witness. On rerun,
200 different-port copies were silent. All 50 previously unseen HELLOs
presented on replacement sockets at the original tuple elicited replies.
No copied HELLO installed a session. The separate symbolic model checks
authorization of the tuple and fails uniqueness as expected. Neither
the model nor the socket test estimates Internet prevalence.

## Decision and stopping rule

* No unconditional D008 replacement. Neither argument depends on
  compromising forward secrecy or changing erasure. Do not relax either.
* If a timely independent mapping event exists, E031 is the fastest
  tested trigger on that grid. It does not solve current ownership.
  Keep it experimental. No result establishes a globally optimal policy.
* A new proposal must identify which observation differs between the
  paired histories and when it becomes available, or explicitly state
  which target changes. For example, a trigger at A alone does not
  close B's gap. A changed target needs a deliberate design decision.
  More timing sweeps, larger duplicate caches and longer tags alone
  cannot change either identical observation. No follow-on trial is
  queued.

The C checker enumerates binary actions on the two observation classes.
A distinguishing bit is a positive control, not an implemented signal.
The general argument above is mathematical. The executable checks
exercise its premises and examples, not every possible protocol.

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk boundary path-udp
sh lab/privacy/path-model.sh /path/to/proverif
```

Ten native repeats and ASan/UBSan matched on macOS arm64. Seven core
suites passed. The E031 UDP and symbolic outputs matched their records.
No production, WAN, driver or physical device acceptance is claimed.
