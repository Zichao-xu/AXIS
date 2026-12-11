# AXIS handoff

## Direction

AXIS is the connection core; products are built around it. The first use is replacing WireGuard on the owner's own devices with static peer configuration, as WireGuard is used today. Daily use on real devices is the acceptance AXIS still lacks, and it produces the roaming data the path set will be designed from.

The userspace implementation is the only implementation and stays the main line on every platform. A kernel data path is deferred until the protocol is frozen and a measurement shows userspace limiting a real deployment; if built, it is a second implementation of the frozen specification and interoperates with userspace. Mesh (discovery, traversal, relays) and App come after.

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

Running v0.1.2 release binaries since 2026-12-12 (op: 4-way AEAD, non-executable stack; Mac: 8-way EOR3). Previous op binary kept as `/usr/sbin/axis-tun.v011`.

Verified: handshake through the dynamic DNS name from inside the LAN; 150 s of ping across a rekey with no loss (RTT median 1.8 ms); op process killed, procd respawned it and the Mac recovered with no loss; launchd starts the Mac side. Not yet verified: away from home, sleep and wake, Wi-Fi changes, throughput against WireGuard.

Open on this link: when the Mac returns home with the tunnel route to the home LAN installed, LAN traffic keeps going through the tunnel. Route ownership on network change belongs to the client side, not the core; decide it before switching off WireGuard.

## Acceptance

Per link: a week of daily use with no manual restart; rekeying, sleep and wake, and network changes recover by themselves; throughput and latency within reach of the WireGuard link on the same path. Record interruptions and their causes here.

## Platform backlog

- **x86-64 AEAD by direct call: done** (merged to main 2026-12-12). Three tiers from OpenSSL 3.5.10 assembly, chosen from CPUID; x86 builds no longer link libcrypto. Stripped static Linux amd64 binary 4.3 MB -> about 0.5 MB (the AVX-512 GCM code is generated for 256-bit keys only). Every tier is faster than EVP at the same tier ([lab/x86aead](../lab/x86aead/README.md)). All ELF assembly now carries `.note.GNU-stack`: earlier Linux binaries, including the one on op, had an executable stack.

- **x86-64 VAES kernels from BoringSSL (decided by measurement, 7945HX).** Add BoringSSL's VAES-AVX2 GCM as a tier between AVX stitched and AVX-512: 1420 B 179 vs 295 ns, 8 KB 98 vs 51 Gb/s, about 5 KB of code. Pending the owner's call: replace OpenSSL's AVX-512 tier (255 KB, 49.5k lines) with BoringSSL's (5 KB, 1.3k lines); trade-off 64-128 B +27% (53 vs 41 ns), 1420 B +4%, 512 B -22%, 8 KB -7%. BoringSSL avoids zmm registers on Skylake-SP to Tiger Lake (downclocking); follow that list.

## Later

Runtime peer changes (add, update, revoke without disturbing other sessions), then the path set in the core: a session holds several authenticated paths and moves traffic between them without a new handshake. Mesh providers then only supply candidate paths.

For each handoff, update this page with the current branch or commit, the scenarios actually verified, and the next unfinished step.
