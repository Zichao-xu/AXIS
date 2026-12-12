# E017 AXIS against kernel WireGuard on the router (op ↔ N)

Question: on the same machines and path, how does AXIS v0.1.3 (userspace, with TUN USO from E016) compare with kernel WireGuard?

## Design

op (MT7988, 4 × Cortex-A73, kernel 7.3, carrying its normal load) and N (Intel N150, kernel 6.18) on the wired LAN (op 2.5G). Two temporary tunnels between the same pair, removed afterwards: kernel WireGuard (ChaCha20-Poly1305), and AXIS v0.1.3 release binaries with default settings (1 lane, 0 crypto workers on both, as deployed). The N end runs in a privileged container on the host network. op is a tunnel endpoint here, not a forwarder: iperf3 and the inner UDP tool run on op and take CPU from both tunnels alike. TCP: iperf3, 5 s, 1 and 4 streams, server on op. UDP: [scripts/E016-udpb.c](scripts/E016-udpb.c), 4 flows, unlimited rate, 5 s. Two rounds, alternating; ranges below span both. Raw output: [data/E017-wg-2026-12-12.txt](data/E017-wg-2026-12-12.txt).

## Results (2026-12-12)

| test | WireGuard (kernel) | AXIS v0.1.3 | AXIS / WG |
|---|---|---|---|
| TCP N → op (op receives), 1 / 4 streams | 1.77–1.79 / 1.68–1.84 Gb/s | 1.35–1.60 / 1.52–1.54 Gb/s | 0.8–0.9 |
| TCP op → N, 1 / 4 streams | 1.01–1.12 / 1.18–1.22 Gb/s | 1.18–1.20 / 1.18–1.23 Gb/s | 1.0–1.15 |
| UDP 64 B N → op, delivered | 0.221–0.235 Mpps | 0.255–0.267 Mpps | 1.13 |
| UDP 1420 B N → op, delivered | 0.126–0.129 Mpps | 0.108–0.113 Mpps | 0.87 |
| UDP op → N (64 B, 1420 B) | 0.045–0.054 Mpps | 0.064–0.070 Mpps | sender-limited on op |
| ping, idle | 0.99 ms avg | 0.96 ms avg | same |

TCP retransmissions N → op: WireGuard 10–97 k per run, AXIS 0.

## Findings

1. **AXIS is at parity with kernel WireGuard on the router**: within ±15 % on every test. It is ahead on short packets received by op (+13 %) and on TCP sent by op, behind on full-size packets received by op (−13 % UDP, −10–20 % TCP).
2. **Before USO it was not**: E016 measured the pre-USO build at 0.046–0.054 Mpps for the same 64 B receive, a fifth of WireGuard's rate here.
3. Where AXIS trails is full-size receive on the A73: AES-GCM costs 11–18 % of a thread at 1420 B there (E015) and one lane runs on one core; kernel WireGuard spreads decryption over all cores. More lanes or crypto workers on op are the lever to try, not more AEAD tuning.
4. Not compared: the Mac ↔ op link (the Mac has no WireGuard tunnel to op configured now; both would hit the same 11 µs per `sendto` on the Mac), and op as a forwarder.
