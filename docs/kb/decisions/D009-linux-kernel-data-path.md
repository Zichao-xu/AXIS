# D009 — Linux kernel data path

Status: accepted for exploration by the owner (2026-12-12). Linux first; other platforms later. Principle 11 exception requested below; nothing merges to main before the owner answers it.

Update (owner, 2026-12-14): no longer an exploration. The kernel data path is AXIS's main line on every platform; the userspace data path in `axis-tun` is the reference implementation and the fallback until the kernel path is accepted on real devices.

## Decision

The data plane moves into a Linux kernel module; the handshake stays in userspace.

| Where | What |
|---|---|
| kernel module `axis.ko` | seal and open, lanes and replay windows, allowed IPs, endpoint, GSO / GRO |
| userspace (`axis-tun`) | ML-KEM + X25519 handshake, cookies, RESET, path policy, configuration, UAPI |
| between them | generic netlink: userspace installs session keys and peer state |

The module compiles the same core sources (`dataplane.c`, `aead_*.c` and their assembly) through a small freestanding shim. Protocol logic still exists once (principle 9); only I/O differs.

## Why

- **Structure, not current numbers.** A tunnel's plaintext end is the kernel stack. A userspace data plane crosses the kernel boundary twice per packet (TUN and UDP socket); batching amortises system calls but not copies. A kernel data plane crosses it zero times and joins GRO / GSO, NAPI, per-CPU queues and policy routing. Userspace can match bulk throughput (Tailscale's wireguard-go with GSO / GRO), not packet rate, latency or efficiency on small cores, which are where AXIS has to lead.
- **Handshake in userspace is the better design, not a concession.** Handshakes are rare (one per peer per 2 min); ML-KEM and its successors change without touching the kernel; a fault ends a process, not the machine. IKE / ESP (XFRM), kTLS and the kernel QUIC patches split the same way. WireGuard keeps its handshake in the kernel because Noise IK is small.
- **Lanes fit the kernel.** Each CPU seals on its own lane (own counter, own replay window at the receiver), so encryption runs inline on the sending CPU with no shared counter and no per-peer reorder queue, which WireGuard needs.

## Evidence so far

The core is close to freestanding (audit 2026-12-12): `dataplane.c`, `handshake.c`, `offload.c`, `x25519.c` use only `string.h`; `device.c` needs `calloc` and C11 atomics; the AEAD files need CPU feature detection and SIMD sections (`kernel_neon_begin`, `kernel_fpu_begin`); `allowedips.c` parses strings (moves to the control side); `pq.c` stays in userspace.

## Phases

1. **Measurement prototype** (branch `kmod`). Module with one UDP socket, peers and session keys installed by a test tool, kernel ↔ kernel in network namespaces. Compare with kernel WireGuard and userspace AXIS on the same VM: 64 B packet rate, latency, TCP throughput, CPU. Interop: packets sealed by the module open with the userspace core. Continue only if the module leads WireGuard clearly.
2. **Control integration.** `axis-tun` keeps the handshake, timers and path set and drives the module over generic netlink: key install and rotation, endpoints (primary and duplicate path), control frames up and down, counters for UAPI.
3. **Hardware.** N150 (x86-64) and op (arm64 OpenWrt kmod) after phase 2, with the owner's go-ahead per device.

## Principle 11

The module is new own code: estimated 800–1200 lines for phase 1 (WireGuard's comparable netdev, socket, send, receive and netlink files are about 3,000–4,000). All own code is already 4193 against 3500 with the `conf` branch. Requested: count the Linux module as platform code with its own budget (proposed 1500 lines), reviewed when phase 2 ends.

## Phase 1 results (2026-12-12, VM: Ubuntu 26.04, kernel 7.0, 4 vCPU aarch64 on an M3 Pro; two namespaces over veth)

Wire format: 15/15 module packets open with an independent AES-GCM (`test/wirecheck.py`). Pinned bench (`test/bench.sh`: client CPU 0, server CPU 1, RPS of each veth on CPU 2 / 3; median of 3):

| | kernel AXIS (UDP GSO send) | kernel WireGuard | userspace AXIS v1 |
|---|---|---|---|
| ping avg | **25 µs** | 95 µs | 86 µs |
| TCP 1 flow | 12.4 Gb/s, CPU 43 % | 11.2 Gb/s, CPU 92 % | **18.5 Gb/s**, CPU 67 % |
| TCP 4 flows | 14.4 Gb/s, CPU 56 % | 11.6 Gb/s, CPU 94 % | **18.7 Gb/s**, CPU 67 % |
| UDP 64 B | 479 kpps, CPU 37 % | 433 kpps, CPU 76 % | **1922 kpps**, CPU 85 % |

Against WireGuard the module leads on every line at about half the CPU and a quarter of the latency. It trails userspace AXIS on throughput: everything for a flow runs inline on one CPU (seal, UDP, veth, and on the receiver open and GRO), while userspace pipelines TUN, crypto and socket threads across cores. Unpinned runs vary from 10 to 23 Gb/s on 4 flows depending on which CPU the outer flow hashes to. Next: UDP GRO on receive (accept GSO packets on the encap socket), and spreading one flow's sealing over lanes on several CPUs (lanes keep each CPU's packets in order). Real two-machine numbers are still needed.

## Where the lead over WireGuard comes from (2026-12-12, same VM)

Protocol and cipher suites unchanged; two independent methods.

1. **Crypto alone** (`test/cbench`: AXIS AES-256-GCM as the module calls it, against the kernel ChaCha20-Poly1305 library WireGuard uses, same kernel and SIMD context), seal + open per packet: 64 B 100 vs 456 ns, 1420 B 433 vs 2114 ns, 64 KB 14.6 vs 77 µs (AES-GCM about 5× faster).
2. **Accounting and profile** (`test/split.sh`): packets, bytes and CPU of a pinned load, crypto time from (1), cross-checked with the share of perf samples in crypto symbols.

| Load | | AXIS kmod | WireGuard |
|---|---|---|---|
| TCP 1 flow | rate | 14.1 Gb/s | 10.6 Gb/s |
| | CPU cores per GB/s | 1.22 (crypto 0.32–0.35) | 2.75 (crypto 1.54–1.72) |
| | crypto share, accounting / perf | 26 % / 29 % | 56 % / 63 % |
| UDP 64 B | CPU µs per packet | 3.2 (crypto 0.1) | 7.1 (crypto 0.5–0.7) |
| ping | RTT | 18–25 µs (crypto ≈ 0.2) | 95 µs (crypto ≈ 0.9) |

- **Bulk (per byte):** 80–90 % of the CPU saved comes from AES-GCM, 10–20 % from the data path. WireGuard is CPU-bound at 3.65 of 4 cores with most of it in ChaCha20; with AES-class crypto its own path would cost about 1.5 cores per GB/s, close to the module's 1.2. The bulk throughput lead is mostly the cipher.
- **Small packets (per packet):** 84–90 % of the saving is the data path (inline processing, no queue hops), 10–16 % the cipher.
- **Latency:** crypto explains about 1 µs of the 70 µs gap; the rest is WireGuard's queueing across CPUs.

The cipher choice (D001) is part of AXIS; the architecture's own share is large on short packets and latency, small on bulk.

## Send pipeline (2026-12-12)

- Lanes follow the inner flow (`skb_get_hash % 16`), lanes >= 1 leave from port + lane (spec 8.5, as userspace D007): a flow keeps one lane on both ends, flows spread over the receiver's queues.
- GSO packets are gathered, sealed and sent by a per-lane work item on another CPU (in order; the plaintext segments are freed after sending, so TCP small queues still see them in flight). Single packets stay inline unless their lane has queued work.
- Single flow 12.4 → 19.4 Gb/s (pinned bench). Four flows did not gain at first: (1) the bench put both directions' receive on 2 CPUs; (2) a bug sent most lanes' work to CPU 0 (`cpumask_next_wrap` past the last CPU wraps to the first); fixed: lane l on CPU l mod n, the next one if that is the sender's. With RPS over all 4 CPUs: 4 flows 12.8–23.3 Gb/s, 1 flow 11.9–23.0 Gb/s, bimodal. In the slow runs the lane worker shares its CPU with the receiving namespace's softirq (both ends live on 4 vCPUs), which two machines would not. Next: two VMs, each its own CPUs.
