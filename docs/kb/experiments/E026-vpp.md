# E026 Four encrypted paths on a shared Linux host

2026-12-16, AXIS `c9b11f0` on `codex/dual-stack`. The [earlier comparison](E021-baseline.md) predates the [lane fix](E021-linux-lanes.md). These are new runs. The two series use different schedules and cannot isolate the effect of that fix.

## What the application received

Medians of three two-second iperf3 3.20 runs. UDP is unpaced. Its columns give **received thousands of packets/s and loss percent**, each taken as a separate median. The senders offered very different rates.

| Outer | Path | TCP 1 Gb/s | TCP 4 Gb/s | Slowest of 4 Gb/s | UDP 64 B kpps / loss % | UDP 1392 B kpps / loss % |
|---|---|---:|---:|---:|---:|---:|
| IPv4 | WG | 10.24 | 10.05 | 2.22 | 334 / 2.88 | 231 / 25.75 |
| IPv4 | WG-AES | 15.50 | 14.30 | 3.49 | 447 / 0.71 | 207 / 1.78 |
| IPv4 | AXIS | 9.60 | 15.78 | 2.21 | 432 / 0.15 | 353 / 0.06 |
| IPv4 | VPP ESP | 4.44 | 4.69 | 1.10 | 730 / 48.68 | 237 / 83.05 |
| IPv6 | WG | 10.48 | 10.74 | 2.07 | 339 / 4.28 | 220 / 19.56 |
| IPv6 | WG-AES | 14.91 | 18.39 | 3.73 | 270 / 0.62 | 264 / 2.52 |
| IPv6 | AXIS | 12.10 | 18.31 | 2.73 | 363 / 0.04 | 372 / 0.27 |
| IPv6 | VPP ESP | 4.53 | 4.52 | 0.95 | 803 / 47.43 | 515 / 59.19 |

Single-flow TCP remains the clearest gap. AXIS also has a weaker slowest flow in both families. Its IPv4 four-stream aggregate ranged from 11.14 to 17.87 Gb/s. Keep reporting individual flows.

## Equal offered load and small-packet response

IPv4 outer. Three rounds per mode. For each round, rotate 64-byte UDP echoes across 64 source ports every 2 ms for two seconds at idle, then during each four-second background transfer. Use four paced TCP streams at 500 Mb/s each, then one 64-byte UDP flow at 200 kpps with a 100 µs pacing timer. All TCP runs delivered 1.9994–2.0004 Gb/s. UDP offered 199,983–199,993 packets/s. Record missed send slots separately. Median of per-window P99 RTTs in milliseconds, replies only.

| Path | Idle | TCP 2 Gb/s | UDP 200 kpps | Background UDP loss | Unanswered echoes / missed slots across all loads |
|---|---:|---:|---:|---:|---:|
| WG | 1.637 | 1.432 | 0.463 | 0.094% | 0 / 6 |
| WG-AES | 1.485 | 1.658 | 0.647 | 0.085% | 0 / 16 |
| AXIS | 1.009 | 1.120 | 0.118 | 0.150% | 0 / 20 |
| VPP ESP | 0.368 | 1.577 | 0.854 | 0.320% | 47 / 6 |

Of 36,000 scheduled echoes, 48 missed their send slots and 35,905 returned. VPP missed 44 replies under TCP and three under UDP. AXIS had the lowest loaded P99 in both cases but missed 17 idle sends. These short windows include application scheduling. A low probe RTT does not imply low background loss.

## Setup and limitations

- One Linux 7.0 ARM64 VM, four vCPUs. Two namespaces connected by veth, inner IPv4 and MTU 1420. RPS mask `c` on the veth pair, iperf server pinned to CPU 1. Workload order TCP 1, TCP 4, UDP 64 B, UDP 1392 B. Order of modes per round was AES/AXIS/WG/VPP, WG/VPP/AES/AXIS, VPP/WG/AXIS/AES. Both outer families used the same order. Three rounds cannot balance four positions.
- Linux kernel AXIS on both ends. Stock WireGuard and the same [Linux 7 WG-AES port](E021-baseline.md) run separately. The WG-AES kernel log reported `gcm-aes-ce`. All four encrypted modes passed the full-MTU ping check. Namespace IP fragmentation counters stayed at zero.
- VPP 26.06, one process per end, main threads on CPUs 2 and 3, native AES-256-GCM available and selected for contiguous buffers. ESP tunnel SAs used separate per-direction keys, anti-replay enabled, static routes and neighbors. Applications enter VPP via TAP, and AF_PACKET v2 connects to veth. This costs two extra Linux-to-VPP crossings. There was no DPDK NIC or dedicated crypto accelerator. Throughput measures this entire path. It cannot rank intrinsic cipher speed, predict a physical router or establish a device limit.
- Pacing uses the echo method in [load.py](../../../platform/linux/kmod/test/load.py) with the peer namespace selected per mode. Whole-VM busy time in the unpaced data includes both endpoints, polling, iperf and setup/drain. Avoid interpreting it as per-tunnel CPU.
- Some UDP receiver intervals extended beyond two seconds. Rates use actual receiver durations. All 96 encrypted records were checked against bytes, datagram counts and loss, including the trials with substantial drops.

## Where VPP spends time

[ESP encryption](https://github.com/FDio/vpp/blob/v26.06/src/vnet/ipsec/esp_encrypt.c#L510-L567) prefetches future buffers, reuses SA state and [submits operations in groups](https://github.com/FDio/vpp/blob/v26.06/src/vnet/ipsec/esp_encrypt.c#L1094-L1100). [Decryption](https://github.com/FDio/vpp/blob/v26.06/src/vnet/ipsec/esp_decrypt.c#L884-L947) also separates preparation from crypto and subsequent checks. Group size counts available work at a processing stage. It need not determine how many packets hit a wire in a burst.

On the sending VPP instance the median 64-byte run processed 209 packets per ESP encryption call across both families. Median reported packet clocks were 1.18 in that node and 23.8 in host interface transmit. For single-stream TCP those figures were 6.12 and 32.9. Node accounting includes costs incurred while calling into Linux. The counters also reported transmit ring and TAP slot pressure. The timing alone cannot attribute end-to-end loss to a specific node.

### IPv4 controls

| Outer link | ESP | Single TCP Gb/s | Four TCP Gb/s | UDP 64 B kpps / loss % |
|---|---|---:|---:|---:|
| AF_PACKET v2 and veth | on | 4.44 | 4.69 | 730 / 48.68 |
| AF_PACKET v2 and veth | off | 7.01 | 5.64 | 1163 / 21.10 |
| Shared memory (memif) | on | 10.48 | 10.39 | 798 / 18.21 |

Changing the outer link with encryption still enabled produced a larger TCP difference than removing ESP. For single-stream TCP the median transmit node cost fell from 27.3 to 2.67 reported packet clocks. The encryption node stayed near 5.6–5.9. The 64-byte ESP send vectors fell from 181 to 4.58 packets per call on memif while more packets arrived. Large vectors can reflect backlog. Do not wait for batches to fill.

Each control has 12 runs. Memif connects the two VPP instances in one VM and changes the polling, queue and CPU placement costs together. It bypasses veth and RPS, so this is a diagnostic result only. The clear control also removed encapsulation overhead. All controls were run separately after the main series.

Discarded an earlier 12-run clear control. Both interfaces used the same local MAC at each end and some UDP receivers reported more bytes than the sender. Linux and VPP may both have delivered plaintext. The replacement used distinct Linux and VPP MACs. All replacement counts reconciled, including large-packet cases with high loss. This does not establish the precise cause of the original duplication.

## Transfer to AXIS

AXIS already batches encryption and uses UDP GSO. The Linux receive hook still passes one packet to `kc_open` at a time. [E027](E027-lane-batches.md) tests one narrower idea first, grouping queued work without increasing the wire burst or waiting for a batch. Any receive experiment should measure how many packets are ready together, keep replay and per-flow ordering intact, and include matched-load tail latency, loss and missed slots.

## Records

[Throughput](data/E026/throughput.csv) · [Sanitized iperf data](data/E026/iperf.json.gz) · [VPP node counters](data/E026/nodes.csv) · [Echo windows](data/E026/paced.csv) · [Consistency check](scripts/E026-check.py)

Compressed JSON keys use outer family, round, implementation and workload. The mode identifiers are `wg`, `aes`, `km`, `vpp`, `vpclear` and `vpmem`. Only the version and test parameters remain in the start block. Run `python3 docs/kb/experiments/scripts/E026-check.py` to verify the grids and recalculate rates.
