# E028 — Avoiding a TCP payload copy on Linux

## Question and scope

Can one less payload copy improve TCP without hurting short requests?
Test two independent changes in a disposable build of `bf46797`. Both
endpoints use the same instrumented module. Mode 0 keeps the original
algorithm. Modes 1 and 2 only select a new path on TCP GSO input.

* **1, page references.** Pass `NETIF_F_SG` to Linux segmentation. The
  [segmenter](https://github.com/torvalds/linux/blob/v7.0/net/core/skbuff.c)
  can carry page references into individual segments. AXIS still copies
  each segment into the final buffer and seals in place.
* **2, direct input.** Keep ordinary segmentation. When the entire run
  is linear, reserve space without copying plaintext. The existing AEAD
  reads from the segments held until send completion and writes ciphertext
  into the final buffer. The scratch descriptor carries a separate input
  pointer. Nonlinear runs keep the copy.

Both variants keep single packets, shape checks, checksums, fallback,
lane selection and packet format. They remove different copies. The direct
reader needs contiguous input, so these savings cannot be added. Neither
eliminates allocation, header work, checksum reads or ciphertext writes.

## Method

Linux 7.0.0-48 ARM64, four virtual CPUs, two kernel peers, veth, IPv4,
MTU 1420, RPS on CPUs 2–3, iperf3 3.20. Clients inherit CPU 0 and servers
run on CPU 1. Each ten-second TCP run rotates modes on the same sockets.
Use all six orders for each workload. Switch 0.35 s into each three-second
block. Take receiver intervals 1–3, 4–6 and 7–9 s. TCP state carries over.
The paced case requests 1.25 Gb/s per stream. Two controls use echoes
alone and echoes alongside 64-byte UDP at a requested 200 kpps. UDP
background flows use fresh ports, so placement can vary.

Each window schedules 1,000 64-byte UDP echoes across 64 ports in two
seconds. Missed slots never sent a packet. Loss counts sent echoes with
no reply by the end of a 200 ms drain. Percentiles include only replies.
Module counters cover both peers through drain. Interface counters cover
the client only. CPU covers the whole VM. Samples are software counters,
not memory bus measurements. No physical NIC or independent host here.

Discarded an exploratory run after finding an extra input selection on
receive in the generated patch. Rebuilt from clean sources, verified the
receive code was unchanged and restarted the entire matrix.

## Results

Page references survived to gather for 54.759 of 56.841 GB (96.34% of
gathered inner bytes including headers). Mode 0 retained none. Mode 2
skipped the gather copy for all 55.140 GB gathered. Fallback segments
outside these denominators numbered 1,383 / 1,551 / 1,850 in mode order.
The counters describe work entering gather, including possible later drops.

Median per-round change against mode 0 on the same sockets. Parentheses
count improvements in six rounds. P99 is echo round-trip latency.

| Load | Mode | Receiver throughput | Slowest flow | Echo P99 |
|---|---|---:|---:|---:|
| One TCP | Pages | +2.6% (5) | same | −3.4% (4) |
| One TCP | Direct | −2.8% (3) | same | +0.2% (3) |
| Four TCP | Pages | +2.2% (6) | +1.0% (3) | −3.4% (5) |
| Four TCP | Direct | +1.9% (5) | +3.0% (4) | −1.9% (4) |
| Four TCP at 5 Gb/s | Pages | within 0.1% | within 0.1% | +2.0% (2) |
| Four TCP at 5 Gb/s | Direct | within 0.1% | within 0.1% | −2.0% (3) |

Absolute medians and totals, always reference / pages / direct. A ratio
of medians can differ from the median of within-connection ratios.

| Load | Gb/s | Echo P99 ms | Missed slots | Lost replies |
|---|---|---|---|---|
| One TCP | 12.331 / 12.618 / 12.889 | 1.408 / 1.321 / 1.480 | 5 / 8 / 39 | 1 / 0 / 0 |
| Four TCP | 13.527 / 13.899 / 14.108 | 2.421 / 2.354 / 2.383 | 5 / 7 / 36 | 7 / 3 / 4 |
| Paced TCP | 5.000 / 5.000 / 5.000 | 0.837 / 0.734 / 0.707 | 1 / 0 / 6 | 0 / 0 / 0 |
| Echo only | — | 0.760 / 0.825 / 0.903 | 13 / 13 / 31 | 0 / 0 / 0 |
| UDP background | — | 0.185 / 0.143 / 0.131 | 4 / 3 / 4 | 0 / 0 / 0 |

All 36 UDP controls counted zero GSO inputs. All modes therefore used
the same packet path. Variation here illustrates scheduling and placement
noise. The background sender targeted 200 kpps. Server-reported losses
were 2,925/3,600,676, 2,909/3,600,660 and 1,966/3,600,517. The server
summary returned zero bytes despite nonzero packet counts, so the saved
records omit the invalid byte-derived rate. One client transmit drop
occurred in the direct-labelled UDP control.

All 90 windows completed. Of 90,000 scheduled echoes, 175 missed their
slot, 89,825 were sent and 89,810 returned. All 720 random payloads
matched byte for byte on TCP round trips. This covers both inner and
outer IP families, before and after peer restart, three modes, ordinary
writes and sendfile, and 15 sizes from one byte to 8 MiB plus one.
Write sizes do not guarantee TCP segment boundaries.

## Decision

Keep both changes experimental. Page references improved aggregate
throughput in 11 of 12 uncapped pairs, but the slowest of four streams
fell as much as 11.2%. At equal load, four of six paired P99s increased.
Direct input missed 81 send slots under TCP against 11 in the reference,
including two large stalls. These counts cannot localize the delay to
AXIS. The client interface also recorded one transmit drop in the reference
and two in direct mode during TCP. Retest the page flag alone on separate
hosts with an independent probe CPU and record queue residence and
per-flow CPU placement. No production code, protocol or defaults changed.

## Reproduction

Use a disposable four-CPU Linux guest with matching kernel headers, a
fresh checkout, the prerequisites of the kernel namespace tests, Python 3,
GNU patch, sudo, nftables and iperf3. Build the ordinary userspace service
first. The [runner](scripts/E028/lab.sh) rebuilds the module, applies the
[experiment](scripts/E028/lab.patch) **only to the module build directory**
and unloads it on exit. Its added module-load guard rejects CPU IDs outside
the four measured slots. Do not install this module or patch core sources.

```sh
make -C core build/axis-tun test
bash docs/kb/experiments/scripts/E028/lab.sh
```

To check the [saved measurements](data/E028) without privileges, run
`python3 docs/kb/experiments/scripts/E028/report.py`. Cases 0–4 follow
the table order. Each metric shows the median, median paired change and
number of increases. A latency increase is adverse. The checker verifies
completeness, order, probe accounting and the copy paths. It reports
regressions without treating noisy timings as fixed pass thresholds.
