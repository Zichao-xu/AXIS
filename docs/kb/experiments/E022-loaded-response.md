# E022 Where small packets wait under TCP load

2026-12-16, local `codex/dual-stack` after `afa500c`. Same four-vCPU Linux
ARM64 7.0 VM and two kernel peers as [E021](E021-linux-lanes.md). Both
endpoints and traffic generators share the scheduler. All traffic is internal
to the VM. Inner IPv4, MTU 1420, outer IPv4 or IPv6. Receiver pinned to CPU 1,
veth RPS on CPUs 2 and 3. Only one peer per endpoint.

## Where to measure

A single UDP 5-tuple can share a lane with a TCP flow throughout a run.
Rotate 64-byte probes over 64 source ports, one probe every 2 ms in total.
Count missed send slots separately. Allow 200 ms after sending for replies.
All times use the same monotonic clock. Percentiles include replies only.

First, timestamp entry into the TX queue decision, entry into sealing, entry
into receive resequencing and handoff to GRO on each leg. Temporary counters
on synthetic probes only. Three four-second windows per TCP case. For the
slowest 1% of replies under four TCP streams, time from handoff to the
application reading the packet accounted for 90% on IPv4 and 80% on IPv6.
Resequencing accounted for less than 1% in both. Sharing a bulk lane did
increase P99 time at the sender (1.11/1.42 ms vs about 0.001 ms off-lane),
but did not consistently predict end-to-end P99.

Next, record the inner IPv4 local-input hook before UDP delivery to split
that last interval. Two four-second windows per TCP case, same ports and
offered workload in both builds, order reversed between families. Test
the default high-priority TX workqueue against ordinary priority. These
are unpaced runs. Achieved rates and CPU placement vary.

| Outer | Streams | P99 high / normal (ms) | High priority, time after local input | High priority, TX queue | High priority, resequencing |
|---|---:|---:|---:|---:|---:|
| IPv4 | 1 | 3.118 / 1.193 | 52.4% | 0.01% | 0.02% |
| IPv4 | 4 | 4.811 / 10.473 | 66.6% | 5.58% | 0.27% |
| IPv6 | 1 | 1.544 / 1.542 | 79.9% | 0.01% | 0.02% |
| IPv6 | 4 | 4.905 / 7.873 | 79.1% | 5.67% | 0.02% |

Shares sum the two directions for each probe at or above its group's P99,
then divide stage time by total RTT in that same subset. The last interval
includes UDP delivery, socket queues, scheduler and Python overhead.
It cannot identify any one of these as the cause. Instrumentation also
affects timing. Under four streams with high priority, IPv4 missed 121 of
4,000 slots and 5 of 3,879 sends got no reply. IPv6 missed 133 slots and
10 of 3,867 sends got no reply. Normal priority missed 383/163 slots and
lost 2/3 probes respectively. Keep the production workqueue and gap timer
unchanged. No tracing hooks or experimental scheduling in the shipped path.

## Uninstrumented control

Use the [load test](../../../platform/linux/kmod/test/load.py) in separate
fresh namespaces per condition. Set `--echo-flows 64 --seconds 3` and
`--tcp-mbps` to 5000, 10000 or 0 (unpaced). The limit is divided among
streams. Use the same ports across conditions. At 5000 also run the three
UDP loads at 100,000 datagrams/s. Each background run lasts five seconds.
These are single observations, not capacity estimates.

| TCP target | IPv4 one / four P99 (ms) | IPv6 one / four P99 (ms) |
|---|---:|---:|
| 5 Gb/s | 0.733 / 3.366 | 0.199 / 0.450 |
| 10 Gb/s | 0.548 / 0.393 | 1.004 / 0.408 |
| Unpaced | 0.463 / 2.436 | 0.507 / 4.844 |

Both families reached both targets within 0.1%. Unpaced single/four
streams reached 12.01/18.65 Gb/s on IPv4 and 12.44/19.56 Gb/s on IPv6.
Under unpaced four-stream TCP, IPv4 missed five slots and received all
1,495 replies. IPv6 missed 28 and received 1,471 of 1,472. All six UDP
background cases had some background loss (0.011–0.419%). The largest
was the 256-byte IPv4 load. Separate lost echoes from background loss.

A separate test at 5 Gb/s changed only the iperf3 pacing timer setting
from 1,000 to 100 microseconds in the test command. IPv4 single/four P99
was 0.317/0.509 ms and IPv6 was 0.195/0.645 ms. The four-stream changes
went in opposite directions. With one sample and a new namespace per
case, this cannot establish a pacing benefit. A final one-port smoke test
also completed idle, single and four-stream cases. The test setup logged
an existing peer route warning. Route lookup confirmed the AXIS interface.
