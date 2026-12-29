# E026 · NAT rebinding without a host event

2026-12-18 · codex/unified-axis at c2ee76a · P0-A after [E025](E025-mobility.md)

**Conditional recovery is feasible.** With a surviving session a single
authenticated lane-0 packet can repair the return address. After peer
state loss, a bounded check triggered by outgoing demand can shorten
recovery, at a cost in delay or unnecessary handshakes. No policy tested
here replaces D008 in all cases. No production changes.

## Distinguish rebinding from restart

The [UDP fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/rebind.c) forwards between
test-owned IPv4 loopback sockets. A keeps its socket. The forwarder
changes its outgoing source port without a host event. B processes the
same sealed bytes in two independent receive contexts. One follows the
single-packet [userspace rules](../../../core/tools/axis.c).
The other runs [kcore](../../../platform/kernel/kcore.c#L286) with a
[single-threaded OS adapter](../../../core/tests/host/kc_os.h).
The latter checks the internal endpoint, not a driver or service.
The userspace leg also verifies the return datagram's destination.

| Input at changed port, 10 trials each | Userspace moved | kcore moved |
|---|---:|---:|
| Valid lane-0 business packet | 10 | 10 |
| Empty authenticated lane-0 DATA | 10 | 10 |
| Valid lane 1 at an auxiliary port | 0 | 0 |
| TOKEN | 0 | 10 |
| PROBE | 0 | 10 |
| PROBE_ACK | 0 | 10 |
| Invalid tag | 0 | 0 |
| Previously accepted packet replayed | 0 | 0 |

In all ten lane-1 trials one subsequent 32-byte empty lane-0 DATA moved
both receive contexts and restored a userspace return payload. This
tests a possible action at demand, not detection of a mapping change.
A silent host with no traffic cannot advertise its new address.

**Discrepancy.** [Inherited §8.5](../../spec/axis-v2.md#85-地址漫游)
excludes control frames from roaming. kcore updates the endpoint before
classifying the frame. The [service](../../../core/tools/kmode_core.h#L137)
also passes its source to rx_ok. Thirty trials diverged. Do not rely on
control frames to move a peer. Review both implementations before any
change. The v3 wire vectors do not specify these endpoint transitions.

## Combined failure and traffic cost

The [timed fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/nat.c) changes A's external
endpoint while B loses state. A can still reach B. No Mesh, new packet
format, stored keys or external event. Candidates suppress unknown-index
RESETs. Pre-pair replies remain unchanged. A sends every 10 ms while
active. Simulated clock resolution is 1 ms, device ticks 100 ms.
The existing PROBE and ACK are 42 bytes each. The lab monitor is limited
to the original slot and one path. It never cancels a working key.

[Raw results](data/E026-nat.txt) contain 12 scenarios × 2 RTTs × 6
policies. Each cell gives first forward/reverse delivery in milliseconds,
additional A checks and monitor-triggered handshakes. Minus one means no
delivery observed, including intentionally idle directions. Counts exclude
the core's autonomous multipath traffic, examined separately below.

1. D008 is the normal reset baseline. Quiet suppresses RESET alone.
2. Fast checks after a 10 s idle gap or unanswered outgoing traffic.
   A missed historical RTT leads to a speculative handshake. Guarded
   instead requires two misses at the existing D008 path timeout.
   Both impose a 10 s cooldown. A cold fast check waits 1 s.
3. Rearm allows fresh business replies to end the cooldown. Limited
   uses a one-second cooldown gated by actual outbound demand. Both try
   once at the historical RTT, then wait the path timeout on retry.
   Cold checks use 100 ms then 1 s. The existing keepalive, minimum
   probe and cold-start timers are experimental comparison points.
   Their reuse for this policy is not an approved tuning decision.

| First forward delivery at 100 ms RTT | D008 | Quiet | Fast | Limited |
|---|---:|---:|---:|---:|
| Rebind only | 50 | 50 | 50 | 50 |
| Idle then restart | 350 | 15250 | 350 | 650 |
| Bidirectional stream then restart | 350 | 15350 | 8350 | 990 |
| One-way stream then restart | 350 | 13250 | 8350 | 650 |
| No historical RTT, restart | 350 | 15250 | 1250 | 1350 |
| Cookie required, restart | 450 | 15350 | 450 | 750 |

The historical RTT is injected. Single-path v3 may have no sample.
Across 100 restart offsets per traffic pattern in 10 ms steps, Limited
at 100 ms RTT delivered at 990 ms in the bidirectional fixture and
600–1590 ms in the one-way fixture. Both addresses stale yielded no
delivery in all 12 tests over 22 s. Fast initiated unnecessarily in
4/4 healthy controls with one lost ACK or 2 ms RTT growth. Limited
avoided those four false positives. Correlated loss was not tested.

At both RTTs Limited added zero checks without demand, one in a minute
of healthy bidirectional traffic including warm-up, and 60 in a minute
of continuous one-way sends without replies from the application.
At one successful check per second that costs 84 UDP payload bytes/s
per active pair before transport headers. A retry can add another check.
This is low recurring work during one-way demand, not zero overhead.

## Existing probes and a stale destination

Seven additional runs traced B's 42-byte probe sends before network
drops. RTT was 100 ms. After a first empty lane-0 packet from A's new
mapping there was no business demand for 60 s. The lab deferral only
postpones new checks after 10 s of idle, retaining timer maintenance
and key erasure. It resumes on demand. The 10 s interval borrows the
keepalive timer for comparison only.

| Previous path | Native probes | Deferred probes | First payload on unchanged path |
|---|---:|---:|---:|
| Learned | 87 | 43 | 50 ms both |
| Configured in path table | 260 | 43 | 50 ms both |

**Separate routing finding.** When A returned to its original configured
mapping at 30 s, native probing revalidated that path but evicted the
failed learned path. The stored destination still named the evicted
entry. [dest](../../../core/src/device.c#L96) only switches if it finds
a DOWN entry. Without duplication the fixture delivered nothing for 22 s
after demand returned. The duplicate-enabled lookup did include the
working secondary. This is not a claim about every small packet or host.
Selecting the remaining validated path just for the lab send delivered
at 50 ms, with no persisted endpoint change before authentication.
Idle deferral alone delivered at 950 ms in the reverted case.
Do not treat these two independent experiments as a combined fix.

## Reproduction

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk nat rebind
```

On macOS arm64 five repeats and an ASan/UBSan build matched. All six
native suites passed including the vector check. No actual router NAT,
driver, WAN, multi-peer load, long-duration power or release acceptance.
Review endpoint parity and the missing-entry selection case separately.
No wire changes, timer adoption, formal security claims or deployment.
