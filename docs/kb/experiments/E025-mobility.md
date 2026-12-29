# E025 · Restart with an obsolete endpoint

2026-12-18 · codex/unified-axis at c2ee76a · [E024 follow-up](E024-minimal.md)

**Result.** A configured alternate can carry a fresh handshake with no extra
persistent state. An independent local route-change event can also help the
surviving endpoint reconnect. Neither guarantees the D008 deadline when a
mapping changes invisibly. Keep D008 in production.

## Why startup needs a separate test

[dest](../../../core/src/device.c#L96) switches away from a down path only
when another path is up. Normal probes require a current key. A restarted
node has none. The [RESP handler](../../../core/src/device.c#L328) sends
CONF to the stored destination. Cookie resends also use that destination.
Duplicating only HELLO therefore leaves a broken return path.
Userspace [DNS refresh](../../../core/tools/axis.c) checks the
first host after 15 seconds of unanswered initiation and at least 30 seconds
since resolution. No DNS or OS callbacks were used here.

## Real IPv4 UDP, simulated device reset

[alternate.c](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/alternate.c) reuses E024's local socket
helpers. B destroys and initializes its device. A changes its UDP port.
The old port stays bound to a test sink. For two, three and four configured
addresses, test every non-primary position (1 + 2 + 3 = 6 per row).
The alternate routing policy sends one HELLO flight to the configured set
and directs the next handshake control packet to a matching configured
source. RESP and COOKIE grant no authority. The stored endpoint stays
unchanged until authenticated confirmation. Only the lab adapter makes
these routing choices.

| ID | Case | Result across six positions |
|---|---|---|
| 0 | Primary alone | 6 first flights missed |
| 1 | Duplicate only HELLO | 6 CONF packets sent to stale primary |
| 2 | Follow the configured return path | 6 recovered |
| 3 | Force cookie at responder | 6 recovered |
| 4 | Lose CONF, repeat on same viable path | 6 recovered |
| 5 | Response from outside configured set | 6 ignored before state change |
| 6 | Both ports change, alternate known | 6 recovered |
| 7 | Two live responders for the same peer | 6 recovered, late RESP ignored |
| 8 | First path disappears, retry pinned to it | 6 missed the retry |
| 9 | Same loss, retry on responding primary | 6 recovered |

Of 60 trials, 36 recovered with ten bidirectional payload exchanges each,
18 demonstrated missed flights and six rejected off-list replies. Missed
flights are bounded observations, not permanent failure claims. Tests 4,
8 and 9 advance the retry clock by the existing five seconds. Test 9
scripts the alternate using the observed second response. It does not
implement general path selection. A second response is not authenticated.
The exact source check can miss asymmetric or translated return paths.

At four addresses the initial fan-out costs 4896 bytes of UDP payload
versus 1224, including up to 3672 extra bytes per attempted peer. Identical
copies link the paths and expose HELLO to stale destinations. No periodic
checks or traffic keys on disk. Reject automatic fan-out to learned address
history. Only explicitly permitted destinations were tested.

## Timed study of address changes

[mobility.c](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/mobility.c) changes A's endpoint as B
restarts. A usually retains a working address for B. The candidate drops
unknown DATA silently and uses fresh v3 handshakes. A's change notification
is injected locally, never inferred from unknown DATA. The existing key
is retained while a new handshake is pending. This is an opportunity for
host-visible changes, not a detection mechanism for NAT remapping.

| First A→B delivery, ms | 10 ms RTT | 100 ms RTT |
|---|---:|---:|
| D008 baseline | 35 | 350 |
| No signal or change completed before restart | 15025 | 15250 |
| Immediate signal | 25 | 250 |
| Signal after one RTT | 35 | 350 |
| Signal after two RTTs | 45 | 450 |
| Both moved, only B knows A | 25 | 200 |
| Both moved, only A knows B | 25 | 250 |
| Both moved, neither knows a reachable destination | No delivery | No delivery |

Forced cookie adds one RTT to each success. All 32 successful runs of
the 36 baseline and candidate cases sustained more than 500 deliveries
per direction. Four cases without a route timed out at 22 simulated
seconds. Unknown DATA caused zero RESETs in all candidate runs.

**Extra work after recovery.** A startup HELLO to a stale address can
remain pending after a successful inbound handshake. At the five-second
retry it reaches the newly learned address and installs another key.
In 28 reachable candidate reruns, retiring the unanswered local HELLO
after new-session business delivery reduced two installations at B to
one each, preserving first delivery. Four disconnected controls remained
disconnected. The fixture uses single-peer delivery counters and slot
identity. Production would need explicit session attribution to avoid
cancelling a legitimate concurrent rekey.

## Verification and limits

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk mobility alternate
```

[Output](data/E025-mobility.txt) lists first forward/reverse ms and B key
installations. Minus one means timeout. On macOS arm64, ten repeats and
a separate ASan/UBSan build matched. Six core suites and E021–E024 passed.
No production changes. No real NAT, WAN, host notification, driver or
power-cycle acceptance. No new formal claims. Pre-pair replies remain
unchanged. If all destinations are stale, the first packet cannot reach
the peer without updated reachability information. No timer fixes that.
