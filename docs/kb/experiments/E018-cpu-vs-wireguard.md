# E018 CPU per unit of traffic: AXIS against kernel WireGuard (op ↔ N)

Question: at equal offered load on the same machines and path, how much CPU do AXIS v0.1.3 and kernel WireGuard spend? E017 compared peak rates only.

## Design

Same pair and temporary tunnels as [E017](E017-wireguard-op.md) (op: MT7988, 4 × A73, kernel 7.3, normal load; N: N150, kernel 6.18; wired LAN). AXIS default (1 lane, 0 crypto workers) and AXIS with `-c 3` on op. Fixed loads: TCP paced at 800 Mb/s (iperf3 `-b`, 1 stream) both directions; UDP 1420 B at 60 kpps and 64 B at 150 kpps (N → op, 4 flows); then TCP unpaced, 4 streams. CPU: whole-machine busy time from `/proc/stat` over each run, in cores (both boxes have 4), including the load generators and op's own load. Two rounds. Raw output: [data/E018-cpu-2026-12-12.txt](data/E018-cpu-2026-12-12.txt).

**Noise.** The idle baseline moved between 0.3 and 1.0 cores across blocks (op's normal load, N's other services), so only differences well above ~0.3 cores count.

## Results (2026-12-12)

Busy cores, range over two rounds:

| load | WG op | AXIS op | WG N | AXIS N |
|---|---|---|---|---|
| idle | 0.69–0.78 | 0.65–0.71 | 0.53–0.66 | 0.59–0.79 |
| TCP 800 Mb/s N → op | 1.76–1.88 | 1.55–1.69 | 0.97–0.98 | 0.83–0.93 |
| TCP 800 Mb/s op → N | 2.07–2.22 | 1.75–1.87 | **1.87–1.92** | **1.11–1.12** |
| UDP 1420 B 60 kpps N → op | 1.01–1.48 | 1.26–1.27 | 1.65–1.72 | 1.28–1.43 |
| UDP 64 B 150 kpps N → op | 1.46–1.52 | 1.24–1.68 | 1.69–1.79 | 1.51–1.63 |

Unpaced TCP N → op, 4 streams:

| | Gb/s | op cores | N cores |
|---|---|---|---|
| WireGuard | 1.70–1.72 | 3.32–3.45 | 2.22–2.97 |
| AXIS default | 1.43–1.53 | 2.37–2.52 | 1.06–1.30 |
| AXIS `-c 3` on op | 1.65–1.70 | 3.45–3.49 | 1.12–1.21 |

## Findings

1. **On the x86 end AXIS spends far less CPU for the same TCP traffic.** Receiving 800 Mb/s, N spends 1.11 cores with AXIS against 1.9 with WireGuard; above the idle baseline that is about 0.5 against 1.3 cores, **about 2.5× less**. At peak, N runs WireGuard's 1.7 Gb/s with 2.2–3.0 cores and AXIS's with 1.1–1.2. The difference is batching: AXIS hands the kernel coalesced TCP writes and UDP GSO bursts; kernel WireGuard pushes every packet through the stack.
2. **On the router the saving is small**: 0.2–0.35 cores less at 800 Mb/s (10–20 %), close to the noise. UDP loads differ within the noise.
3. **With crypto workers on op AXIS reaches WireGuard's peak TCP rate (1.65–1.70 Gb/s) while N uses half the CPU.** But `-c 3` costs op 0.6–0.8 more cores at 800 Mb/s than the default: the pool takes work it does not need. The adaptive rule (D007) should leave the pool idle until one core is saturated.
4. Efficiency is a real lead only where the batching applies (TCP, and inner UDP through USO). It is not yet a wide lead on the router.

Limits: whole-machine CPU includes load generators and other services; per-process accounting would be cleaner. op is an endpoint here, not a forwarder.
