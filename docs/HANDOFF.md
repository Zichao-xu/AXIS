# AXIS handoff

## Direction

AXIS is the connection core; products are built around it. The first use is replacing WireGuard on the owner's own devices with static peer configuration, as WireGuard is used today. Daily use on real devices is the acceptance AXIS still lacks, and it produces the roaming data the path set will be designed from.

The userspace implementation stays the main line on every platform. On 2026-12-12 the owner decided to explore a Linux kernel data path now ([D009](kb/decisions/D009-linux-kernel-data-path.md)): data plane in a kernel module built from the same core sources, handshake in userspace. Linux first; other platforms later. Mesh (discovery, traversal, relays) and App come after.

## Current milestone

Run AXIS beside the existing WireGuard links, one link at a time, then switch:

1. **Mac and op.** `axis-tun` already runs on both. Add a configuration file, start at boot (launchd on macOS, procd on OpenWrt), and run it alongside WireGuard on separate addresses.
2. **iPhone and op.** Packet Tunnel Provider (Network Extension) around the core. First verify that the sideloading signer can grant the Network Extension entitlement, with a minimal test app.
3. **Windows and op.** Windows service with Wintun.

Platform code supplies I/O only: the tunnel interface, sockets, and offloads. Each target uses its CPU's AES instructions.

## Status

Mac and home router (op) link, deployed 2026-12-12 beside WireGuard (`axis-tun` with route installation and DNS re-resolution, branch `docs/principles-first`):

- op: `/usr/sbin/axis-tun`, key `/etc/axis/op.key`, procd service `/etc/init.d/axis`, the AXIS UDP port, interface `axis0` = 10.90.0.1. Firewall zone `axis` (device `axis+`) forwards to lan and wan; rule `Allow-AXIS-Inbound`. WireGuard, mihomo, and other zones are untouched. Remove with `/etc/init.d/axis disable; /etc/init.d/axis stop`, then delete `firewall.axis`, `firewall.axis_lan`, `firewall.lan_axis`, `firewall.axis_wan`, `firewall.allow_axis`.
- Mac: `/usr/local/sbin/axis-tun`, key `/usr/local/etc/axis/mac.key`, launchd `com.adams.axis-tun`, log `/var/log/axis-tun.log`, 10.90.0.2, peer at the home dynamic DNS name, persistent keepalive 25 s, routes 10.90.0.1 and the home LAN prefix (the latter only when the Mac is away from that LAN).

Running v1 release binaries since 2026-12-12 (wire version 2: path set, reset tokens; op: `tun offload tso+uso`). Both ends were upgraded together with no lost ping (150 pings at 0.2 s). Previous binaries kept as `/usr/sbin/axis-tun.v013` (also `.v012`, `.v011`) on op and `/usr/local/sbin/axis-tun.v013` on the Mac; v1 does not interoperate with them, so roll back both ends together. With v0.1.3, restarting op cost the Mac link about 7 s (the Mac waited to detect the loss); v1 answers with a RESET instead (E019: 160 ms on the testbed). Restarting the Mac side loses nothing (it initiates at start).

Verified: handshake through the dynamic DNS name from inside the LAN; 150 s of ping across a rekey with no loss (RTT median 1.8 ms); op process killed, procd respawned it and the Mac recovered with no loss; launchd starts the Mac side. Not yet verified: away from home, sleep and wake, Wi-Fi changes. Throughput against WireGuard: on op ↔ N (same machines and path) AXIS v0.1.3 is within ±15 % of kernel WireGuard on every test, ahead on short packets, behind on full-size receive at op ([E017](kb/experiments/E017-wireguard-op.md)); Mac ↔ op not compared. CPU at equal load ([E018](kb/experiments/E018-cpu-vs-wireguard.md)): the x86 end spends about 2.5× less CPU than WireGuard on TCP; the router 10–20 % less; with `-c 3` op reaches WireGuard's peak TCP rate but the pool then costs CPU at moderate load (adaptive rule to fix).

Open on this link: when the Mac returns home with the tunnel route to the home LAN installed, LAN traffic keeps going through the tunnel. Route ownership on network change belongs to the client side, not the core; decide it before switching off WireGuard.

## Acceptance

Per link: a week of daily use with no manual restart; rekeying, sleep and wake, and network changes recover by themselves; throughput and latency within reach of the WireGuard link on the same path. Record interruptions and their causes here.

## Platform backlog

- **x86-64 AEAD by direct call: done** (merged to main 2026-12-12). Three tiers from OpenSSL 3.5.10 assembly, chosen from CPUID; x86 builds no longer link libcrypto. Stripped static Linux amd64 binary 4.3 MB -> about 0.5 MB (the AVX-512 GCM code is generated for 256-bit keys only). Every tier is faster than EVP at the same tier ([lab/x86aead](../lab/x86aead/README.md)). All ELF assembly now carries `.note.GNU-stack`: earlier Linux binaries, including the one on op, had an executable stack.

- **AEAD baseline (2026-12-12, merged from branch whole-packet).** Short packets: one whole-packet pass (`core/src/gcm_small.h`); bulk: BoringSSL VAES kernels on x86 (tiers 3-4), OpenSSL kernels elsewhere. All tiers match OpenSSL byte for byte. Reasoning and sources: [SN07](kb/source-notes/SN07-short-packet-aead.md).
- **Per-stage cost, x86 (E015, H-DP-09 supported).** Build with `CFLAGS="-O2 -DAXIS_PROF"` and run `-c 0` to get ns per packet by stage at exit (`core/tools/prof.h`). On the 7945HX AEAD is 6–17 % of the sender thread and 1–3 % of the receiver; the cost is the TUN boundary (one read / one write per inner UDP packet). One lane delivers only 0.1–0.2 Mpps of inner UDP.
- **Fixed: GRO bursts truncated in one-packet receive mode** (E015 finding 3): the receiver could stick in 2 KB buffers and lose the tail of every merged burst. Residual: the mode still flips back on full batches of small datagrams, costing up to one batch's tails per flip (21–111 truncations in 5 s); a hysteresis would remove it if it ever shows in loss.
- **Per-stage cost, router / Mac / N150 (E015, LAN).** AEAD is ≤ 7.5 % of a thread at 64–256 B on every platform (router 4.5 % / 2.5 % at 64 B) and 11–18 % at 1420 B on the small cores; the cost is one system call per packet at the TUN and socket boundaries (router TUN write 14–15 µs, Mac `sendto` 11–35 µs). H-DP-10 (batch AEAD on the router) is shelved: its premise failed.
- **TUN UDP segmentation offload (E016, H-DP-11 supported; v0.1.3, deployed on op and Mac).** Inner UDP flows are coalesced into one GSO write per run (TUN write 2.73 → 0.96 µs per packet on the N150) and USO reads from GSO senders are split (32 packets per read). One lane delivers 1.6–1.9× more inner UDP on the N150 (the sender is now the limit) and 4–6× more at 64–256 B on op receiving (2.6–2.9× at 1420 B). TCP unchanged, no checksum errors. +26 lines. Falls back to TSO only on kernels before 6.2; op runs 7.3.
- **Host interface for applications (branch `conf`, after v1):** modelled on WireGuard. `axis-tun -f FILE` in wg-quick's format (AXIS adds several `Endpoint`s, `Lanes`, `Workers`, `Duplicate`; keys hex or base64); `Table = off` and an absent `Address` leave routes and addresses to the caller (wg-quick semantics); UAPI `get=1` on `/var/run/axis/IFACE.sock` (root only, wireguard-go's layout) and `axis-tun show IFACE`. Verified: Mac from a config file against an N150 peer started with flags (wg-quick-style address, route from AllowedIPs, ping, `show`, raw UAPI); Linux with `Table = off` (no route; the caller's route makes it work both ways). The deployed op and Mac still use flags; both forms stay. Xtrim is not touched (decision 2026-12-12).
- **Next:** Send side for ordinary UDP is still one TUN read per packet (no batched TUN read); levers there are lanes and GSO-forwarded traffic. macOS (H-DP-12): a bare `sendto` loop on loopback costs 4.3 µs per packet on the M3 Pro, against 11–35 µs in the tunnel over the USB 2.5G adapter (Tailscale's network extension is also active); measure on the built-in interface before designing batched calls.

## Linux kernel data path (D009, released in v2 as an experimental prototype)

`platform/linux/kmod`: `axis.ko` (arm64) with static session keys from `axis-kctl`; no handshake integration yet. VM results (Ubuntu 26.04, kernel 7.0, 4 vCPU, two namespaces): wire format checked with an independent AES-GCM; against kernel WireGuard lower latency (18–25 vs 95 µs), about half the CPU, single flow up to 19–23 Gb/s against 11. Split of the lead (D009): bulk per byte 80–90 % from AES-GCM, short packets and latency mostly the data path. Open: throughput is bimodal in one VM (sender's lane worker and receiver's softirq share CPUs), measure on two VMs or two machines; receive-side GRO; phase 2 (axis-tun drives the module: handshake, rekey, frames, path set); x86-64; replace the Apache-2.0 assembly before any binary is distributed. Principle 11: module about 700 lines plus test tool, outside the 3500-line budget pending the owner's decision on a separate platform budget.

## Windows kernel data path (D010, branch `winkm`)

Step 1 done: NDIS 6 miniport skeleton after wireguard-nt (`platform/windows/kmod`: virtual IP adapter, attributes, OIDs; drops packets), built and test-signed in CI (`windows-driver` workflow; artifact axis.sys + INF + catalog; INF checked with the x64 infverif because the WDK's MSBuild step cannot load its x86 DLL on the runner). Loaded on the owner's Windows test machine (Windows 11 IoT Enterprise LTSC 24H2, x64, Ryzen 9 7945HX; Secure Boot and HVCI already off, BitLocker off) on 2026-12-12: test signing on, CI test certificate trusted, package imported, one root-enumerated `Axis` device created (SetupAPI, as devcon install). Adapter "AXIS Tunnel" up (100 Gbps, MTU 1420, medium IP), service running, disable / enable cycles cleanly, no bugcheck. Step 2 done (2026-12-12): WSK UDP socket, seal / open with the core's `dataplane.c` (interim kernel CNG AES-GCM backend), receive indications with pause handling, OID_GEN_STATISTICS, control device `\\.\AxisCtl` (administrators) with port / peer / stats IOCTLs, `axis-ntctl` test tool. End to end on the test machine against an independent Python implementation of the data packet format (`test/responder.py` on another LAN host, static keys): ping through the tunnel 4/5 (the first sent while the address was being set), < 1 ms, counters agree, no authentication failure, lanes follow the sending CPU. Limits: one peer, IPv4 only (other traffic counted as tx drops), one IRP per send, socket swap during sends is unsafe. Step 3 done: the core's AES-GCM (`aead_x86_64.c` + Win64 NASM assembly, VAES-AVX512 tier on the 7945HX) replaces CNG; a known-answer test of 14 lengths runs at load; ping through the tunnel at 0-1372 B against the independent implementation, all answered, no authentication failure. Batched sends and receives, receive checksum offload, RSC indications (core `axis_gro`, MDL chains), per-processor AEAD copies, lanes by inner flow with ordered per-lane submission, per-lane receive queues drained by a DPC bound to one processor, and resequencing after authentication (gap wait 1 ms, precise time, high-resolution timer).

Bugs found on the way: (1) the control device was registered in DriverEntry, so the driver never unloaded and every reinstall since the IOCTL step kept the old image in memory: measurements taken before 2026-12-12 evening are void (fixed: the device lives with the adapters; `reinstall-axis.ps1` refuses to install over a loaded image). (2) Several CPUs sealed with one `axis_aead` at once: the peer rejected 6487 packets under 4 flows (fixed: per-processor copies).

Measurements (2026-12-12, median of 3 x 10 s iperf3, Windows CPU % of 32 threads):

Over the LAN to the N150 (2.5 GbE, raw 2.37 Gb/s; AXIS peer `test/axis-static`, WireGuard peer wireguard-go; the N150's 4 cores are the limit on its side):

| | AXIS driver | WireGuardNT |
|---|---|---|
| send 1 / 4 flows | 1966 / 1963 Mb/s, CPU 1.9 / 1.7 % | 2253 / 2262, CPU 3.3 / 3.6 % |
| receive 1 / 4 flows | 1921 / 1800, CPU 3.0 / 3.2 % | 2002 / 1550, CPU 6.8 / 8.9 % |

To WSL2 on the same machine (Hyper-V switch; AXIS peer axis-static with lanes by flow, WireGuard peer the Linux kernel's):

| | AXIS driver | WireGuardNT |
|---|---|---|
| send 1 / 4 flows | **7889 / 9366** Mb/s, CPU 13.8 / 18.1 % | 1589 / 1583, CPU 17.4 / 16.4 % |
| receive 1 / 4 flows | **1332** / 1036, CPU 14.6 / 16.3 % | 829 / **1521**, CPU 17.9 / 25.2 % |

Receive through the Hyper-V switch: one UDP flow arrives on 8 CPUs interleaved; without resequencing every TCP retransmission was a DSACKed duplicate (reord_seen 99252 in 8 s); with it 6143 (WireGuardNT 3804); both tunnels are then bound by the Windows receive window (Windows iperf3 cannot set one). Resequencer moved into the core (`axis_reseq`, tested; the driver uses it). RSC now follows Microsoft's rules: TcpChecksumValueInvalid on coalesced segments, latest timestamp (identical options only, delta 0), RSC on and off as TCP/IP says (OID_TCP_OFFLOAD_PARAMETERS), OID_TCP_RSC_STATISTICS. Reporting the offload configuration from inside that OID made TCP/IP fail to bind (event 4207), so it is left out until done from a work item. On the test machine TCP/IP disables RSC on every adapter (`WFPCompatibility`: a WFP callout that does not accept large packets), so the driver no longer coalesces there (receive 1 flow 1.1-1.27 Gb/s on the WSL path). Receive profile: [E020](kb/experiments/E020-windows-receive-profile.md) (on a physical NIC ~2.2 us per packet, not the limit; the Hyper-V path delivers one datagram per event over several CPUs; a WskSendMessages call costs 5.5-10 us whatever it carries; holding ACKs made it worse and was reverted). Opening now runs on the receiving CPUs (parallel open, serial delivery per lane): no change on this path (receive 1 / 4 flows 1317 / 1064 Mb/s), so the lane processor's time is the indication into TCP/IP, not decryption. Lane DPCs on the upper half of the processors were worse (the 7945HX's other CCD) and were reverted. Open: receive with several flows is bound by the lane processors also carrying switch DPCs and the receiving application (CPUs 1-2 at 95-100 %); per-packet allocations (lookaside buffers, MDLs inside them) and larger RSC runs are the next levers; a peer on real hardware faster than the N150 for a decisive receive comparison. Test state: N150 containers `axis-static`, `wg-peer` (host network: axs0, wgs0); WSL2 units `axs`, `iperf-axs`, `iperf-wg`, interface wg0; Windows: WireGuard tunnel service `wgtest`.

## Later

Path set and fast recovery ([D008](kb/decisions/D008-path-set-proposal.md), literature [SN08](kb/source-notes/SN08-path-set-literature.md)): merged, released as **v1** and deployed on op and Mac (release numbers v1, v2, … from here on; v1 carries wire version 2, spec [axis-v2.md](spec/axis-v2.md)). Testbed ([E019](kb/experiments/E019-path-set.md)): a cut path costs about 0.5 s with no handshake (v0.1.3: down until the path returns); a peer restart 160 ms (v0.1.3: 9.5 s); small packets lose 0 % on a 5 %-each-way path (single path: 9.75 %); throughput unchanged. `make test` passes on the Mac and on x86 (tiers 1–3). Open: (1) principle 11: protocol core 1433 lines against 1300 (all own code 3914 against 3500), accepted by the user for now ("good enough"); (2) the reset token is not yet in the ProVerif model; (3) wire version 2 does not interoperate with v0.1.x; (4) not done: one socket per local interface (multi-homed client), avoiding a lossy but live path. Runtime peer changes (add, update, revoke without disturbing other sessions), then the path set in the core: a session holds several authenticated paths and moves traffic between them without a new handshake. Mesh providers then only supply candidate paths.

For each handoff, update this page with the current branch or commit, the scenarios actually verified, and the next unfinished step.
