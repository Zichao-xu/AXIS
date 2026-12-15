# E023 Does bulk traffic delay probes outside its own tunnel?

2026-12-16. Local branch `codex/dual-stack` after `c5dbb2e`.
[E022](E022-loaded-response.md) located time between local IP input and an
application read. Earlier work can still cause that delay by competing for
resources. A time breakdown alone cannot assign responsibility.

## Control

Keep all three paths present. Change only the path of four TCP streams.
In the same window run independent 64-byte UDP echo probes through direct
veth, stock kernel WireGuard and kernel AXIS. A change on the direct
control cannot require those probe packets to traverse a tunnel.

Linux 7.0 ARM64 VM, four vCPUs, two namespaces, IPv4, route MTU 1420,
RPS on CPUs 2 and 3. Pin the TCP receiver to CPU 1. Target 5 Gb/s aggregate,
five seconds per load, three seconds of probes inside it. Each probe process
rotates 64 source ports at 500 packets/s total. Each uses its own echo server.
Use all six permutations of background paths. Within a round the paths
share port numbers and probe launch order. Change TCP ports across rounds.
Two idle windows provide context. Run [cross.sh](../../../platform/linux/kmod/test/cross.sh)
on a fresh test pair as described in the Linux README.

The table uses the median of window P99 application RTTs in milliseconds,
not a percentile pooled across packets. CPU is whole-VM busy time during
the probes, including traffic generators. Each sample includes scheduling.
Lost replies and missed send slots do not contribute to the percentiles.

| Bulk TCP path | Direct probe | WG probe | AXIS probe | Busy CPU |
|---|---:|---:|---:|---:|
| Idle | 0.287 | 1.242 | 0.315 | 10.4% |
| Direct | 0.236 | 1.252 | 0.265 | 21.8% |
| WG | 0.518 | 1.194 | 0.515 | 57.2% |
| AXIS | 0.379 | 1.092 | 0.405 | 34.0% |

All 18 loaded windows delivered 4.999–5.001 Gb/s. Of 90,000 scheduled
probes, 50 missed their slots and 89,947 of 89,950 sends got replies.
Three unanswered probes were on WG with WG bulk traffic. Of the missed
slots 49 occurred under WG traffic and one under AXIS traffic.

Switching bulk from direct to AXIS raised direct-probe P99 in all six
rounds (median within-round change +0.168 ms). AXIS-probe P99 rose in
all six too (+0.128 ms). The same change to WG raised both in all six.
The paths have different offloads, outer packet rates and processing costs
at equal application throughput. This experiment demonstrates interference
outside the bulk tunnel. It does not distinguish competition for CPU time
from veth queues, interrupts or virtualization. Do not subtract percentiles
to attribute a share to AXIS or extrapolate to two separate devices.

Next isolate shared resources while holding workload constant. Check the
direct control after separating endpoint CPU placement or physical hosts
before changing the reorder timer, cryptography or application scheduling.
