# E015 Per-stage cost of the data path (H-DP-09)

Question: at 64, 256 and 1420 B inner packets, what share of a tunnel endpoint's per-packet CPU goes to AEAD? H-DP-09 predicts under 20 % on a large x86 core; SN07 makes further short-packet AEAD work conditional on the answer.

## Design

**Workload.** One lane, no crypto workers (`-j 1 -c 0`), so every stage of a direction runs on one source thread and the stages add up. Inner traffic: `iperf3 -u -l (size - 28)`, 4 streams (all land on the one lane), 5 s, offered at 100, 200, 400 and 800 kpps and unlimited. The operating point is the highest rate with < 1 % loss: a first run at unlimited rate only (overload) showed the receiver's TUN write inflated by lock contention and wake-ups in the inner stack, so overload numbers describe the overload, not the path. Sizes are inner IP packet lengths: 64, 256, 1420 (the MTU).

**Instrumentation.** `make ... CFLAGS="-O2 -DAXIS_PROF"` (off by default; without it the macros compile to nothing). Each source thread runs a lap timer: at each stage boundary it reads `CLOCK_MONOTONIC` once and adds the interval to that stage, with the packet count of the batch. One clock read per stage per batch, not per packet. Stages:

| thread | stages |
|---|---|
| tx | wait (poll), tun read (incl. TSO split), route (allowed-IP lookup), key (keypair under the device lock), **seal**, send |
| rx | wait (poll), recv, demux (message types, receiver index, keypair), **open** (AEAD and replay commit), check (source check, liveness), write (queue choice, TUN write) |

Seal and open include their header and replay work, so their share is an upper bound on the AEAD share. Syscall stages include the kernel work done inside the call.

**Denominators.** (1) the thread's busy time per packet (all stages but wait); this is the cost that bounds a lane. (2) the whole machine's CPU per packet from `/proc/stat` during the run (both endpoints, iperf3, kernel); this is the Amdahl share for a box that carries the traffic end to end.

**Controls.** Report the clock's own cost (calibrated at start) and the packet rate with and without `AXIS_PROF`; a run where the two differ by more than 5 % is not reported. Report packets per batch: a stage share measured on batches of one is not the saturated cost. Check delivered packets against sent; no results from runs with authentication failures.

**Platforms.** x86: 7945HX (Zen 4), two network namespaces over veth, as in E012. Router (op, MT7988, 4 x Cortex-A73) and Mac (M3 Pro) each against a Linux peer N on the LAN (Intel N150, kernel 6.18), which is measured too; script [scripts/E015-lan.sh](scripts/E015-lan.sh).

## Results

7945HX (Zen 4), WSL2 kernel 5.15, 2026-12-12, main after `9c7de2d` plus this instrumentation. Raw output: [data/E015-x86-2026-12-12.txt](data/E015-x86-2026-12-12.txt). Script: [scripts/E015-run.sh](scripts/E015-run.sh).

**Controls.** At the operating points the plain and the instrumented build deliver the same rate (64 B: 0.100 / 0.100 and 0.200 / 0.199 Mpps; sender packet counts equal). A clock read costs 15–26 ns; about 6 per batch of ~100 packets, so ~1 ns per packet. Batches hold 95–120 packets on the sender and 97–340 on the receiver. Delivered = sent at the operating points; no authentication failures (after the fix below). The whole-machine denominator is not usable here: at 100 kpps six cores show busy, mostly iperf3 pacing loops and the hypervisor, so no conclusion uses it.

**Operating points** (loss < 1 %): 64 B at 200 kpps, 256 B and 1420 B at 100 kpps. The receiver limits: one lane delivers 0.10–0.20 Mpps of inner UDP.

ns per packet on the source thread at the operating point (share of the thread's busy time):

| size | tx: tun read | route + key | **seal** | send | busy | rx: recv + demux | **open** | check | tun write | busy |
|---|---|---|---|---|---|---|---|---|---|---|
| 64 B @ 100k | 565 | 12 | **50 (6.3 %)** | 168 | 795 | 35 | **60 (2.2 %)** | 11 | 2638 | 2744 |
| 64 B @ 200k | 816 | 17 | **86 (8.1 %)** | 151 | 1070 | 33 | **63 (1.3 %)** | 10 | 4719 | 4825 |
| 256 B @ 100k | 602 | 12 | **68 (8.0 %)** | 176 | 858 | 39 | **71 (2.3 %)** | 11 | 2987 | 3107 |
| 1420 B @ 100k | 701 | 12 | **171 (15.2 %)** | 243 | 1127 | 88 | **172 (2.8 %)** | 11 | 5879 | 6148 |

Under overload (unlimited) the sender thread saturates at 1.0–1.4 Mpps with seal at 7.0 % (64 B), 9.0 % (256 B) and 17.2 % (1420 B) of its time; the receiver's TUN write grows to 8.4–9.2 µs per packet.

Seal and open cost what the AEAD microbenchmarks predict (64 B: 50–60 ns in the tunnel against 43 ns alone; 1420 B: 171 ns against 161 ns), so the batch adds little around the cipher.

## Findings

1. **H-DP-09 holds on x86.** AEAD is 6–9 % of the sender's time for 64–256 B and 15–17 % at 1420 B; 1–3 % of the receiver's. Counting both endpoints of one packet, 3 % at 64 B and 5 % at 1420 B. Making short-packet AEAD free would not move the packet rate measurably here (SN07).
2. **The TUN boundary is the cost.** One read per packet on send (0.6–1.1 µs; UDP has no TSO to batch it) and one write per packet on receive (2.6–6 µs at the operating point, nearly all kernel: a perf sample of the receive thread at 64 B is led by `tun_get_user`, `try_to_wake_up`, UDP enqueue and route lookup, with no AXIS symbol in the top 25). TCP avoids both through TSO reads and coalesced writes (E011); inner UDP gets neither, which is why one lane delivers only 0.1–0.2 Mpps of it. Linux 6.2 added UDP segmentation offload to TUN (`TUN_F_USO4/6`); that is the candidate lever (H-DP-11); this 5.15 kernel lacks it.
3. **Bug found and fixed: GRO bursts truncated in one-packet receive mode.** The receiver switches between 64 KB buffers (while the kernel merges datagrams) and 2 KB buffers (while it does not), and decided by the received length. A merged burst read into a 2 KB buffer is truncated, its reported length never exceeds 2 KB, so the switch back never happened: the tail of every burst was lost and the cut segment failed authentication (first run: 30 517 truncated datagrams, 15 830 authentication failures, equal to the rejected count; no replays). Now a truncated datagram (`MSG_TRUNC`) keeps its whole segments and switches to 64 KB buffers at once; rerun: 21–111 truncations in 5 s, 0 authentication failures.

Limits: WSL2 under Hyper-V with the SRSO mitigation makes syscalls dearer than bare metal, which would raise the AEAD share somewhat; the conclusion has a factor of 3 or more of margin at short packets. The receiver's write includes delivery to a local iperf3; a router forwards instead. 

## Results: router, Mac and N150 (LAN)

2026-12-12, same build plus the truncation fix. Wired LAN (router 2.5G, Mac 2.5G, N 5G). The router was carrying its normal load (load average 2–3). Raw output and the parsed table: [data/E015-lan-2026-12-12.txt](data/E015-lan-2026-12-12.txt).

**Controls.** In the forward direction iperf3's JSON summary is the sender's count without the receiver's loss, on both the router and the Mac (the router's sender showed 0.95 M packets "delivered" while both tunnel ends counted 0.51 M and rejected none; the rest were dropped at the TUN queue before the tunnel). Forward rates below are therefore the tunnel's own packet counts. Where iperf3 does report delivery (reverse), the plain and the instrumented build agree (0.050 / 0.050 and 0.100 / 0.100 Mpps). A clock read costs 52 ns on the router, 16 ns on the Mac and 22–93 ns on the N150; at the smallest batches (2–3 packets) that is 0.1–0.3 µs per packet, under 2 % of the per-packet cost on these machines.

AEAD (seal on the sender, open on the receiver) as a share of the source thread's busy time, near a lane's saturation, and the dominant stage:

| platform | lane saturates at | 64 B tx / rx | 256 B tx / rx | 1420 B tx / rx | dominant stage (µs per packet) |
|---|---|---|---|---|---|
| router, A73 | tx 0.10, rx 0.06–0.07 Mpps (64 B) | 4.5 % / 2.5 % | 7 % / 4 % | 13–17 % / 11 % | UDP send 4.5–10, TUN read 5–7.6, TUN write 14–15 |
| N150 | tx 0.36, rx ≥ 0.11 Mpps (64 B) | 2–5 % / 2 % | 5 % / 3.4 % | 13–18 % / 11 % | TUN write 4.7–6.9, UDP send 2–3, TUN read 1.1–1.5 |
| Mac, M3 Pro | tx 0.03–0.05, rx 0.10–0.14 Mpps | 0.4 % / 0.6 % | 0.8 % / 1.5 % | 1.7 % / 3–4 % | `sendto` 11–35, `recvfrom` 5–9 |

AEAD per packet: router 0.4 µs (64 B), 0.65–0.8 µs (256 B), 2.1–3.0 µs (1420 B); N150 0.1 / 0.2 / 0.6–0.9 µs; Mac 0.04–0.14 / 0.1–0.26 / 0.24–0.6 µs.

## Findings across platforms

4. **H-DP-09 holds on every platform measured.** At 64–256 B AEAD is at most 7.5 % of a thread on the router and less elsewhere; the largest share anywhere is 13–18 % at 1420 B on the two small cores (24 % on the N150 sender under overload). Even a free cipher would raise a lane's packet rate by at most ~5 % at short packets and ~20 % at full-size packets.
5. **H-DP-10 is not worth building now.** Its premise was that the router spends a large share on AEAD at short packets; it spends 2.5–4.6 %. Interleaving packets inside a batch could at best recover part of that.
6. **The cost is the system-call boundary, per packet, on every platform.** Linux: one TUN read and one TUN write per inner UDP packet (the router pays 14–15 µs per TUN write), and the UDP send. macOS: one `sendto` / `recvfrom` per packet (11–35 µs per send on the Mac, which caps a lane at 30–50 kpps sending, the slowest of all four machines). The levers are batching at those boundaries: TUN UDP segmentation offload on Linux 6.2+ (H-DP-11; the N150 runs 6.18) and batched socket calls on macOS (H-DP-12). Why a Mac `sendto` costs 11–35 µs on CPU is not established (a content filter or another network extension in the path is a candidate); measure a bare `sendto` loop before designing around it.
