# Linux tunnel baseline before E021

Measured on 2026-12-16 at AXIS `e5c08fa`, before the [TCP lane fix](E021-linux-lanes.md).
[Chart](data/E021-baseline/index.html) · [All runs](data/E021-baseline/runs.csv) · [Sanitized iperf3 records](data/E021-baseline/iperf.json.gz)

Two namespaces shared one four-vCPU ARM64 Linux 7.0 VM and a veth pair.
The outer family varied. Inner traffic used IPv4 with MTU 1420.
iperf3 3.20 ran for two seconds per test with the server pinned to CPU 1.
Each round rotated the order of the three implementations. All 72 runs completed.

WG used the stock kernel module. WG-AES used a local Linux 7.0 port of the
[Ulak AES data path](https://github.com/UlakCommunications/wireguard-aes/tree/27a46bfdc46ef27bc4082cfe133d882627b00f30/wireguard-5.15-aes).
The initial port faulted under load. The recorded runs used separate request
buffers per work item and reported `gcm-aes-ce` at both ends. AXIS and the
port used AES-256-GCM through different implementations.

## Median receive rates

| Outer | Workload | Unit | WG | WG-AES | AXIS | AXIS vs WG-AES |
|---|---|---|---:|---:|---:|---:|
| IPv4 | TCP 1 stream | Gbps | 9.40 | 13.38 | 11.46 | -14.4% |
| IPv4 | TCP 4 streams | Gbps | 9.58 | 15.30 | 16.07 | +5.0% |
| IPv4 | UDP 64 B | kpps | 241.29 | 218.30 | 448.55 | +105.5% |
| IPv4 | UDP 1392 B | kpps | 230.36 | 219.96 | 266.30 | +21.1% |
| IPv6 | TCP 1 stream | Gbps | 10.26 | 14.12 | 12.19 | -13.7% |
| IPv6 | TCP 4 streams | Gbps | 10.55 | 16.04 | 11.77 | -26.6% |
| IPv6 | UDP 64 B | kpps | 406.24 | 453.49 | 473.52 | +4.4% |
| IPv6 | UDP 1392 B | kpps | 225.82 | 233.03 | 390.72 | +67.7% |

AXIS trailed WG-AES in three TCP cases. IPv6 four-stream TCP ranged from
9.16 to 17.60 Gbps on AXIS and from 16.03 to 16.54 Gbps on WG-AES.
UDP was unpaced. Higher receive rates alone cannot establish lower loss
at matched load, latency under contention or sustained hardware performance.

The compressed JSON retains intervals and per-stream results. Keys encode
outer IP version, round, stream count or UDP payload bytes, and implementation
(`km` for AXIS, `aes` for WG-AES, `wg` for stock WireGuard). Only the iperf
version and test parameters remain in the start block. TCP rates use received
bits per second divided by 1e9. UDP kpps use received bytes divided by payload
bytes, elapsed receive seconds and 1000.
