# E019 Path set and fast recovery (D008) on a two-path testbed

Question: does D008 deliver what it set out against WireGuard: traffic off a broken path within about 1 s with no handshake, recovery from a peer restart in about one round trip plus a handshake, and small packets unaffected by loss on one path; with no loss of steady throughput?

## Design

One host (N150, kernel 6.18). Two privileged containers A and B, both attached to two Docker bridges, so B is reachable at two addresses (paths 1 and 2) and A has an address on each. Impairments with netem on the path's interface in both containers (cut = 100 % loss; loss = random loss each way; delay). A runs `axis-tun -K B@B1:P,B2:P` (both paths), B only knows A's key and learns A's addresses from authenticated packets. Inner traffic: ping from A to B's inner address every 10 ms; iperf3 TCP for throughput. Builds: branch `pathset` (`5f268c7`, wire version 2) and the v0.1.3 release as the single-path baseline. WireGuard has no path set and no loss recovery: on one path it behaves like the single-path baseline here (it keeps one endpoint until an authenticated packet arrives from elsewhere), so it was not run separately. Scripts: [scripts/E019-lab.sh](scripts/E019-lab.sh) and the run helpers next to it.

## Results (2026-12-12)

**Path 1 cut at 2 s** (800 pings, 10 ms apart):

| build | ping size | lost | outage |
|---|---|---|---|
| pathset, duplication off (`-d`) | 1000 B | 46, 48 | 460–480 ms, one path switch, no handshake |
| pathset, duplication off | 56 B | 48 | 480 ms |
| pathset, duplication on | 56 B | 0 | none: the copy on path 2 arrives |
| v0.1.3, single path | 1000 B | 672 | never recovered while the path was down (6.7 s) |

**B's process restarted at 2 s** (2500 pings, longest gap): pathset 160 ms (twice; includes the process restart, the RESET and a handshake); v0.1.3 9.5 s.

**5 % random loss each way on path 1** (2000 pings): pathset with duplication 0 %; v0.1.3 single path 9.75 % (the expected 1 − 0.95²); pathset with 1000 B pings (above the duplication limit) 10.65 %.

**Throughput** (iperf3 TCP A → B, 5 s): v0.1.3 single path 5.05–5.47 Gb/s (1 stream), 5.56–5.75 (4 streams); pathset with two paths 6.22 / 6.08; with path 2 delayed by 20 ms 5.80 / 6.23, 0 retransmissions on the single stream.

## Findings

1. **Broken path: about 0.5 s instead of never.** Three lost probes at 250 ms move traffic, with no handshake; both ends follow because each side's latest authenticated address moves with the traffic. WireGuard keeps sending to the dead endpoint.
2. **Peer restart: 160 ms instead of 9.5 s** (and 7 s measured on the deployed link, E016). The RESET carries a token the restarted side recomputes from its static key.
3. **Small packets ride through loss and cuts** with duplication: 0 % against 9.75 % on a 5 %-each-way path, 0 lost pings across a cut. Large packets are not duplicated and see the path's loss as before; avoiding a lossy but live path is not implemented (only failed paths are avoided).
4. **No throughput cost** measured; duplicated small packets (TCP ACKs) and 20 ms of delay difference did not cause retransmissions.
5. Side effect seen with duplication on only one end: a node's latest authenticated address follows whichever copy arrives first, so traffic drifts to the lower-loss, lower-delay path. With equal delays this can alternate between paths; not measured as a problem here.

Limits: one host, emulated paths with equal base delay except where stated; not yet on real devices (Wi-Fi + Ethernet, cellular). Local multi-homing (one socket per outgoing interface) is not implemented: the paths here differ by the peer's address.
