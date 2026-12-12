# E016 UDP segmentation offload at the TUN boundary (H-DP-11)

Question: E015 found that inner UDP pays one TUN write per packet on receive (and one read per packet on send), and that this, not AEAD, sets a lane's packet rate. Does TUN UDP segmentation offload (Linux 6.2+, `TUN_F_USO4/6`) remove that cost the way TSO does for TCP?

## Change

Branch `uso`. `axis_gro` also coalesces UDP when the TUN accepts USO: consecutive datagrams of one flow with equal payload size (the last may be shorter), at most 64 per write, become one GSO write with `VIRTIO_NET_HDR_GSO_UDP_L4` and a partial checksum. `axis_gso_split` cuts USO reads (which arrive when an inner sender uses UDP GSO) into datagrams with full checksums. `tun_open` asks for TSO + USO and falls back to TSO alone on older kernels. +26 lines of own code; `test_offload` checks a UDP split / interleave / coalesce / split round trip for IPv4 and IPv6 byte for byte.

## Design

One host, Intel N150 (4 cores), kernel 6.18. Two privileged containers on one Docker bridge, each with its own network namespace; both tunnel ends, the inner sender and the inner sink share the 4 cores. One lane, no crypto workers (`-j 1 -c 0`), as in E015. Inner load: [scripts/E016-udpb.c](scripts/E016-udpb.c) (`sendmmsg` in bursts of 32 per flow, round-robin over flows; sink counts with `recvmmsg`). A/B: `main` (`ceef1e4`) against `uso`, the same build on both ends. Script: [scripts/E016-run.sh](scripts/E016-run.sh). 4 s per point, unlimited rate unless stated.

## Results (2026-12-12)

Delivered inner packet rate (Mpps):

| size | flows | main | uso | gain |
|---|---|---|---|---|
| 64 B | 1 | 0.303 | 0.513 | 1.7× |
| 64 B | 4 | 0.331 | 0.545 | 1.6× |
| 256 B | 1 | 0.359 | 0.568 | 1.6× |
| 256 B | 4 | 0.281 | 0.545 | 1.9× |
| 1420 B | 1 | 0.258 | 0.341 | 1.3× |
| 1420 B | 4 | 0.241 | 0.434 | 1.8× |

With `uso` the inner sender offers only 0.55–0.60 Mpps on this shared box, so the receiver is no longer the limit and these gains are lower bounds.

Receiver thread at a fixed 200 kpps, 64 B, 4 flows (`AXIS_PROF`): TUN write 2730 → 956 ns per packet, busy time 3410 → 1288 ns per packet (2.6× less); about 12.5 packets per TUN write.

Inner sender using UDP GSO (256 B, 1 flow): `uso` reads 32 datagrams per TUN read (219 k reads for 7.0 M packets) and delivers 0.982 Mpps against 0.332 for `main` (3.0×); the receiver is again the limit.

**Controls.** No rejected packets in any run. Checksums: a `uso` sender (USO reads split by AXIS) against a `main` receiver, which writes one packet at a time without `NEEDS_CSUM`, so the receiving kernel verifies every UDP checksum: `InCsumErrors` 0 over all runs. TCP through the tunnel (iperf3, 4 streams, default lanes): 6.38 Gb/s `main`, 6.41 Gb/s `uso`.

## Findings

1. **H-DP-11 supported.** USO removes most of the per-packet receive cost for inner UDP: the TUN write drops 2.9× per packet and a lane delivers 1.6–1.9× more on a box where the sender becomes the limit. With GSO-sending inner applications (QUIC stacks on Linux) the send side batches as well (3×).
2. **The send side stays per packet for ordinary UDP.** An inner application that sends one datagram per call still costs one TUN read per packet; the TUN has no batched read. Next levers there: more lanes (multi-queue TUN, already present) and, on a router, forwarded traffic arriving as GSO (`rx-udp-gro-forwarding` on the LAN interface), not measured.
3. Coalescing needs runs of one flow inside a receive batch. Many interleaved small flows at low rate each (games, VoIP from many hosts) gain little; that load is also far from a lane's limit.

Limits: one shared 4-core box, not two hosts. The router (A73, TUN write 14–15 µs in E015) is not measured; its kernel (7.3) has USO, so the same path applies there.
