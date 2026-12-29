# E045 · Message count, loss and early retries

2026-12-18 · codex/unified-axis · c2ee76a with local edits

**Decision.** Keep the short ordinary exchange. The existing cookie
round trip has a concrete load-control purpose. It increases the packet
count and leaves HELLO intact. Retain only the measured CONF retry as a
research candidate. No timer, wire or driver change.

[Fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/flights.c) · [Raw results](data/E045-flights.txt)

## More messages and privacy

With 10 or 100 ms symmetric RTT and no loss, four setup datagrams
including confirmation take two RTTs. Six with a cookie take three.
The paired variant rises from 2600 to 3896 UDP payload bytes and v3
from 2576 to 3848. The original HELLO is still present in both cases.

* A later message cannot change what was already disclosed by HELLO.
* Moving an input needed before the first reply to a later message
  changes the admission guarantee. A public version and parser remain
  necessary in the current design.
* Making one mandatory input span multiple datagrams would require
  assembly or a new construction. Storing partial messages per
  unauthenticated source conflicts with principle 6. The E041 paired
  lookup aid could be omitted only with a different lookup cost or
  evidence for an equivalent replacement. See [E043](E043-budget.md).
* A new grammar remains eligible if it can demonstrate a specific
  privacy improvement. This test compares the existing four and six
  datagram paths only. It cannot rule out every new protocol.

## Recovery cost under loss

One demand attempt, fresh pairs, 100 ms device ticks and 10 ms send
opportunities. Drop each setup datagram in turn at 10 and 100 ms RTT.
Include no-loss runs there and at 1000 and 1200 ms. Two more no-loss
cases per build move from 100 to 1200 ms after the first response,
with and without cookie. Compare the four policies on 60 matched
conditions across v3 and the E041 build, 240 trials in total.
After confirmation, deliver one application message each way.
Setup totals count all sender emissions until initiator confirmation,
including lost packets and intervening token traffic. They exclude
later replies still in flight. A 50-byte authenticated token can
confirm a key after a lost final empty packet.

Use [RFC 9002 §6.2.2](https://www.rfc-editor.org/rfc/rfc9002.html#section-6.2.2)
as a reference for testing one second. This is a sensitivity test,
not a transfer of QUIC congestion control. Allow at most one early
action per setup, one second after the last handshake send, aligned
to a tick. For a pending HELLO start fresh and cancel the earlier
attempt. For pending CONF resend the stored confirmation. The measured
policies require a first response before any timeout and three times
that sample at most one second. This experimental margin is unvalidated.
A sample is a timing observation only. It confers no authority.

| Early policy vs normal timer | Faster | Equal | Slower |
| --- | ---: | ---: | ---: |
| 1 · Unconditional | 32 | 22 | 6 |
| 2 · Sample required | 16 | 42 | 2 |
| 3 · Sample and pending CONF required | 8 | 52 | 0 |

Unconditional re-initiation discarded a valid slow exchange and added
one second. A prior sample still misled policy 2 when the path slowed
during cookie processing. Policy 3 saved four seconds in all eight
CONF-loss cases without a delivery delay elsewhere. In all four
shifted paths it sent an unnecessary 132 or 140 bytes before confirmation.
This repeats visible CONF content. It does not improve first HELLO loss
or provide a privacy benefit. In particular it does not justify
replacing the global five-second timer, also used outside setup.

Run `sh lab/privacy/slack.sh flights`. Policy 0 is the unchanged
baseline. All trials delivered both ways. Native and ASan/UBSan logs
matched. No claim about field loss rates, reordering, repeated failures,
unconfirmed concurrent rekeys, retransmission load or real devices.
