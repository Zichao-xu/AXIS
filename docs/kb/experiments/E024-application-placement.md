# E024 Application CPU placement during live TCP transfers

2026-12-16, local `codex/dual-stack` after `04282b0`. [E023](E023-cross-path.md)
showed interference outside the tunnel. If competition between runnable
applications dominates the tail, separating the TCP and probe processes
should reduce both their scheduler wait and probe P99.

## Experiment

Use [placement mode](../../../platform/linux/kmod/README.md) on the E023
topology. Linux 7.0 ARM64 VM, four vCPUs. Four TCP streams, 5 Gb/s aggregate.
In each 13-second transfer keep the four connections open while moving all
iperf3 threads and the three simultaneous probe/echo pairs. One CPU for
clients, one for servers. Cross TCP on CPUs 0/1 or 2/3 with UDP probes on
0/1 or 2/3. RPS stays on 2/3. Kernel workers and virtualization remain shared.
These are application assignments, not isolated physical hosts.

Four orders cover all positions and all ordered transitions once per path.
Each phase has a two-second measurement window after a settling interval.
Use two corresponding one-second iperf3 receiver intervals. Probes start
in separate processes, so timing is approximate. Each probe uses 64 UDP
source ports, 64-byte payloads, 500 scheduled sends per second. Read
/proc/PID/schedstat before and after for each probe and echo process.
Cumulative runnable wait includes the drain period and does not measure
the wait of a particular packet. The reported P99 excludes missing replies.
Check missed sends and unanswered probes independently.

Compare shared and separate application CPUs at fixed bulk placement in
each round. Four rounds times two bulk placements give eight paired
comparisons per path combination. Both placements in a round share a TCP
history; the eight comparisons are not independent trials.

## Results

All 48 windows delivered 4.998–5.014 Gb/s. Each cell below is the median
of eight P99 RTTs in ms, shown as shared / separate.

| Bulk | Direct probes | WG probes | AXIS probes |
|---|---:|---:|---:|
| Direct | 0.414 / 0.449 | 1.406 / 1.280 | 0.515 / 0.545 |
| WG | 0.726 / 0.810 | 1.764 / 1.597 | 0.711 / 0.833 |
| AXIS | 0.471 / 0.635 | 1.863 / 1.520 | 0.573 / 0.686 |

With AXIS bulk and AXIS probes, median combined scheduler wait fell
from 178.7 to 87.6 ms per window. P99 improved in only three of eight
pairs. Shared placement missed nine sends and one reply. Separate placement
missed five sends and no replies. Across all paths, shared placement missed
54 send slots and four of 71,946 sends got no reply. Separate placement
missed 104 slots and four of 71,896 sends got no reply. The extra misses
were concentrated under WG bulk traffic.

Application separation reduced median cumulative wait in all nine cases.
It did not consistently reduce AXIS tail latency. A cumulative reduction
can leave individual slow probes unchanged. Moving applications also changes
their relationship to kernel workers and receive processing. Avoid a default
pinning policy. To isolate earlier causes, hold application placement fixed
and vary receive steering separately, recording per-packet runnable delay.
