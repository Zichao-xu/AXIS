# E020 — Where the Windows driver's receive time goes

2026-12-12, branch `winkm` (D010). Windows 11 24H2, Ryzen 9 7945HX. Per-stage counters in the driver (`axis-ntctl prof`: KeQueryPerformanceCounter around each stage, per batch); iperf3 TCP, 8 s, one flow.

| ns per packet | LAN to the N150 (Realtek 2.5 GbE) | WSL2 over the Hyper-V switch |
|---|---|---|
| datagrams per WSK receive event | 15 | 1 |
| rx copy + open + queue + reseq + build | 161 + 195 + 44 + 4 + 82 | 233 + 388 + 63 + 12 + 138 |
| rx indicate (TCP/IP inside) | 1332 | 5939 |
| ACK send: WskSendMessages of one packet | 5546 per call, one per 15 packets | 9773 per call, one per 3 packets |
| total on the receive path | ~2.2 us (1781 Mb/s; the link and the peer limit) | ~7 us (1250 Mb/s) |

Findings:

1. On a physical NIC the receive path is not the limit: about 35 % of one CPU at 1.78 Gb/s; our own work is 0.5 us per packet, TCP/IP 1.3 us.
2. A WskSendMessages call costs 5.5-10 us whatever it carries (348 ns per packet at 77 packets per call). Batching sends is what makes them cheap; one ACK per call is the expensive case.
3. The Hyper-V switch hands one UDP flow to several CPUs, one datagram per event, interleaved: nothing batches, TCP sees reordering (fixed by resequencing, D010), and both tunnels are bound by the Windows receive window over a ~1 ms RTT (WireGuardNT 0.83 Gb/s on one flow).
4. Holding ACKs to batch them made it worse (1247 -> 819 Mb/s): under a window limit a later ACK is a longer RTT. Reverted.

Compared with WireGuardNT's design (source, `driver/socket.c`, `receive.c`): it keeps WSK's datagram buffers (returns STATUS_PENDING, releases them when NDIS returns the NBLs: no copy, no allocation per packet), decrypts on worker threads and delivers per peer in order from a work item, and does not coalesce (no RSC).

Microsoft's RSC rules that the current coalescing breaks: a coalesced segment must carry a recomputed TCP checksum or set TcpChecksumValueInvalid; it should carry the latest TCP timestamp and set RscTcpTimestampDelta; RSC may only be indicated while TCP/IP has it enabled (it disables it with forwarding or with WFP callouts that do not accept large packets).

Next, platform-wide rather than per-CPU: the resequencer into the core (`dataplane.c`) so every data path shares it; RSC made conformant; zero-copy receive at the WSK boundary; a measurement against WireGuardNT with a peer on real hardware faster than the N150.
