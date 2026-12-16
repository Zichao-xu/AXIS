# AXIS handoff

## AXIS wire v3 (2026-12-17, codex/pq-auth)

The owner approved revising principle 3 after reviewing loss of the independent classical fallback. Read [the v3 specification](spec/axis-v3.md) first. This supersedes the v2 assumptions below. Pairing and transport both depend on ML-KEM-768. With recorded envelopes and traffic, breaking that KEM can defeat both. The v3 model reproduces that failure. No new out-of-band secret is required. Use a distinct pair key for each peer and re-enroll all endpoints. Replace kernel drivers with the matching version. Old SET_DEV ignored the version field so command 9 now replaces command 1. The two AXIS branches share identical handshake source, model and vectors.

The three messages are 1224/1188/132 bytes. The final tag binds both IDs and the ephemeral exchange. The responder tries the configured pairs after checking the sealed state. Work scales with configured peers. The core rejects missing, zero and locally reused pair keys. The old curve implementation and its field arithmetic have been removed. The previous model and specification remain historical. All 12 ProVerif checks across seven scenarios gave expected results including attacks in the negative controls. These are symbolic checks of the handshake only.

Seven core suites passed. Native Mesh uses format 4 and peer=2 provisioning. The managed static engine requires a separate PresharedKey per peer. The single-peer flag path requires -s. Linux arm64 VM tests passed dual-stack traffic, restart, ownership checks, three-member LAN and seven WAN scenarios. One initial mapping run observed another handshake. Retests passed without relaxing the assertion. Cause remains unconfirmed. See Mesh HANDOFF.md. Independent review, physical networks and hardware testing remain open. No deployment or release.

## Managed PQ authentication experiment (2026-12-17, codex/pq-auth)

The Mesh build sets AXIS_MANAGED_PQ on the core and tunnel tool. Every
device peer requires a nonzero 32-byte PSK, including static entries.
The root-only local control socket accepts peer=2 in this build, with
a colon and 64 hex digits after the IPv4 prefix on add. Remove and
re-add for rekeying. The standard build remains AXIS v2 with optional
PSK. Both use the same v2 handshake and kernel interface. Mesh supplies
credentials and owns distribution. No kernel or standalone CLI migration.

The optional auth.c adapter uses vendored ML-DSA-44 in pure mode. A
2,420-byte signature cannot fit a 1,232-byte UDP payload. Mesh signs
the policy and TCP login instead. The existing PSK input binds each
pair's independently provisioned secret on every handshake. See the
Mesh handoff for the trust placed in the offline issuer.

Seven macOS core suites passed, including missing and zero PSK rejection,
ML-DSA cross-verification with test-only OpenSSL 3.6.5, context and
signature tampering, and the original vectors. Local sign + verify
averaged 142 us over 100 iterations. Both existing ProVerif authentication
queries passed with DH_BROKEN and PSK. This assumes a secret PSK.
Distribution, signature binding and the composition remain unproved.
The pre-existing source line overrun in PRINCIPLES remains open.
Keep this experimental profile out of production until reviewed.

## Mesh Linux package (2026-12-16, `codex/live-membership`)

Both musl targets failed to compile the managed socket timeout because
`struct timeval` was incomplete. Include its header explicitly. No
protocol change. Six macOS core suites passed. Both static Linux binaries
built with Zig and passed the Mesh CLI lab (eight bidirectional checks
each). ARM64 ran in a Linux VM. The x86-64 tunnel ran under QEMU user
emulation. Native x86-64 and field acceptance remain open. The existing
signedness warning in CMSG_NXTHDR remains.

## Linux live membership (2026-12-16, `codex/live-membership`)

The previous service rejected writes and allocated only startup peers.
The kernel rejected replacement of an occupied prefix set. The owner
approved a principle 11 exception for the necessary peer management
code only. The existing 1,300/3,500 line limits remain exceeded. No
wire, cipher, nonce or replay rule changed.

[Managed Linux interfaces](mesh.md#linux-peer-management) start empty.
The service applies one root request at a time. Removal drains userspace
jobs, retires keys and releases a stable slot. Kernel edits close prefix
admission and invalidate queued packets from the previous generation.
Mesh owns policy, persistence and OS routes.

Core suites passed on macOS and Linux ARM64. The Mesh three-node lab
on Linux exercised add, dual-stack reassignment, revocation, retry and
readmission on one interface with a continuous A–B stream in kernel and
userspace modes. See AXIS-mesh branch `codex/mesh-membership` for the
fixture. Still open are simultaneous initiation, queue saturation during
edits, non-Linux management and field testing. No production rollout.

Static-mode regression on `8cdee17` with Mesh fixture `f7a647e` in the
same VM passed five of six initial combinations (kernel or userspace
peer with IPv4, IPv6 or both). In the kernel pair the second endpoint
did not match IPv6 at the two-second check during concurrent testing.
Isolated dual-stack reruns passed twice on this build and twice on
`ac40857`. Cause unresolved. Keep the failure visible when testing
simultaneous initiation and path convergence under load.

## Performance closeout (2026-12-16, `codex/dual-stack`, after `9d75c58`)

[E030](kb/experiments/E030-balance.md) retains a one-condition scheduling
candidate for lab use. Paired TCP rates held and paced CPU fell, but probe
misses and single-stream tail latency varied. Keep the shipping default
and move to Mesh. All 117 windows accounted for, 720 byte checks passed,
14 uninstrumented transfers completed, six core groups passed on macOS
and Linux ARM64. No physical endpoint acceptance or deployment.

## Same-CPU TX (2026-12-16, `codex/dual-stack`, after `2a4544a`)

[E029](kb/experiments/E029-same-cpu.md) compares the existing worker,
local scheduling and opportunistic inline sealing. At 5 Gb/s, local
scheduling cut remote groups from 85.90% to 0.08% and VM busy time from
30.0% to 20.0%. Missed slots doubled and uncapped single-stream throughput
fell in five of six pairs. Inline missed 224 probe slots under TCP against
18 in the reference. No new default or production change. The next test
should isolate the probe CPU and trace actual producer and worker CPUs
per lane, including backlog, on independent endpoints. Preserve per-lane
counter uniqueness, replay checks and ordering.
All 117 windows accounted for, 720 byte comparisons passed, and all six
core groups passed on Linux and macOS ARM64. Guest restored. No deployment.

## TCP segmentation copies (2026-12-16, `codex/dual-stack`, after `bf46797`)

[E028](kb/experiments/E028-tcp-copies.md) tests two alternatives in a
disposable kernel build. Page references covered 96.34% of gathered bytes.
Paired receiver throughput rose 2.6% on one stream and 2.2% on four.
At 5 Gb/s echo P99 rose in four of six pairs. Direct AEAD input skipped
the gather copy but missed 81 echo slots under TCP against 11 for the
reference. Neither clears the small-packet requirement. Keep production
unchanged. Repeat the page flag alone on independent hosts with isolated
probes and queue timing before reconsidering it. All 90 windows were
accounted for, 720 round trips matched across IPv4/IPv6 and peer restart,
and six core groups passed on both macOS and Linux ARM64. No deployment.

## Tunnel comparison and lane queues (2026-12-16, `codex/dual-stack`, after `c9b11f0`)

[E026](kb/experiments/E026-vpp.md) records 96 encrypted runs, 24 link controls
and 36 echo windows. IPv4 single-stream AXIS reached 9.60 Gb/s against
15.50 on WG-AES. Moving VPP ESP from AF_PACKET to memif increased its
single-stream median from 4.44 to 10.48 Gb/s in the same VM. The first
cleartext control failed byte accounting and was replaced.
[E027](kb/experiments/E027-lane-batches.md) tested 24 windows with one
change in a scratch module. Grouping lane dequeues reduced lock acquisitions
but had mixed throughput and worse matched-load P99 in four of six pairs.
Keep production unchanged. Next measure per-window queue residence, drops
and slowest-flow throughput on independent endpoints. The [record check](kb/experiments/scripts/E026-check.py)
passed. All six core groups passed on macOS and Linux ARM64. No deployment.

Archived the [pre-E021 comparison](kb/experiments/E021-baseline.md) on
`codex/dual-stack` after `e791af0`. All 72 rows match the original iperf3
records. The measurements cover `e5c08fa`. Repeat on separate endpoints
with the lane fix before comparing current performance.

## Receive steering (2026-12-16, local branch `codex/dual-stack`, after `21d0001`)

[E025](kb/experiments/E025-receive-steering.md) adds RPS controls to the
Linux placement harness. All 48 windows completed, 47 within 1% of target.
143,812/143,816 replies, 184 missed send slots. Six core groups passed.
With AXIS bulk, all-core steering improved reply P99 but missed more slots.
Disabling RPS used less VM CPU. No driver, host or deployment changes.
Repeat on independent endpoints before selecting a policy.

## Application placement (2026-12-16, local branch `codex/dual-stack`, after `04282b0`)

[E024](kb/experiments/E024-application-placement.md) crossed application CPU
pairs on live connections. All 48 windows were within 1% of 5 Gb/s.
143,834 of 143,842 probes got replies, 158 missed their send slots.
Six core test groups passed. Separating applications cut scheduler wait
but did not consistently improve AXIS P99. No production changes or
deployment. Next vary RPS at fixed application placement and verify on
independent endpoints.

## Shared-load controls (2026-12-16, local branch `codex/dual-stack`, after `c5dbb2e`)

[E023](kb/experiments/E023-cross-path.md) separates the probe path from
the bulk path. In six paired rounds at 5 Gb/s, moving TCP from direct veth
to AXIS increased P99 even for direct UDP probes. All 20 windows completed,
including two idle controls. 89,947/89,950 replies, 50 missed slots. Six
core test groups passed. Test tools only. No driver or deployment changes.
Next isolate CPU placement and repeat on separate endpoints. The shared VM
cannot establish the cause or device-level latency.

## Linux loaded response (2026-12-16, local branch `codex/dual-stack`, after `afa500c`)

[E022](kb/experiments/E022-loaded-response.md) adds multi-flow probes,
directional percentiles and a shared TCP rate limit to the namespace load
test. The production driver is unchanged. All 15 data lanes were sampled.
Across the 34 instrumented windows, 63,553 of 63,578 probes returned.
Under unpaced four-stream TCP, the slowest 1% spent 67–79% of total time
between local IP input and application reads. Resequencing took under 1%.
Lower worker priority worsened four-stream P99 in both families.

All 24 uninstrumented load cases completed, 35,890/35,891 probes returned
and 109 send slots were missed. Six core test groups passed. Results apply
only to the shared Linux ARM64 VM. Next separate socket backlog from wakeup
and application costs, repeat at matched rates with independent endpoints
and check UDP loss before changing the data path. No deployment.

## Linux TCP lane stability (2026-12-16, local branch `codex/dual-stack`, after `e5c08fa`)

Unreleased. Linux now derives the lane from the symmetric flow hash. A cached
skb hash could change during retransmission, violating spec 9.1. No new
protocol state or production tuning knobs. Keep cross-CPU bulk sealing.
[Experiment E021](kb/experiments/E021-linux-lanes.md) covers the controls,
per-flow observations and loaded UDP measurements.

- The old selection changed lanes on 4/32 TCP flows in bulk tests and 6/6
  reverse-loss trials. The new selection changed lanes on 0/32 and 0/6.
  Repeated on the uninstrumented module with TCP retransmission checks,
  all six loss trials passed.
- Six native core test groups passed. Linux ARM64 VM passed all six
  underlay/peer combinations, including both cutovers with the same session.
  196/196 sampled pings including test setup. This excludes recovery attempts.
- 24 load cases completed. The stable lane fixes an ordering prerequisite.
  Throughput still varies. Retest single-stream loaded tail latency and probe
  loss at equal offered rates on separate machines before any rollout.
  No running client, host driver, or deployment changed.

## Outer IPv6 (2026-12-16, local branch `codex/dual-stack`, after `ec23fa2`)

Unreleased. Kernel endpoints, handshake events, authenticated roaming and data now carry IPv4 or IPv6. The service owns endpoint changes (D011). Linux uses separate UDP sockets and route caches, macOS and Windows use mapped dual-stack sockets. Explicitly configure both endpoints for failover. Scoped IPv6 endpoints remain unsupported. No host driver or client policy changed.

- Linux ARM64 VM (four CPUs, kernel 7.0). Ran `platform/linux/kmod/test/dual-stack.sh` for IPv4-only, IPv6-only and dual-stack underlays, each against a kernel peer and a userspace peer. All six passed, including inner IPv4/IPv6, source ownership, status, TCP and peer restart. The dual-stack cases cut IPv4 and then IPv6. Both retained the same handshake timestamp and transferred in both directions after each switch. The final matrix and long run delivered 404/404 sampled pings. During the long run, 191/191 IPv6 pings arrived across automatic rekey (handshake age 77 seconds after 190 seconds). Pings sample the recovered paths, not loss during the cut.
- Final kernel-to-kernel medians, three fixed-port samples each. IPv4/IPv6 underlays carried 364/370 thousand 64-byte UDP datagrams per second, 12.09/10.79 Gb/s single-stream TCP and 12.62/16.46 Gb/s four-stream TCP. Same inner IPv4 workload, one VM, no physical NIC. The IPv6 route cache raised UDP from 336 to 369 kpps in the isolated comparison. An experiment deferring checksums and keeping GSO fragments reduced IPv6 four-stream TCP from 16.40 to 14.39 Gb/s and was reverted. TCP results vary substantially with CPU placement. A separate single-peer IPv4 four-stream retest ranged from 10.58 to 19.38 Gb/s across six runs (median 18.41 Gb/s).
- Six native test groups passed. Linux ARM64 module built and exercised. Linux x64 and OpenWrt ARM64 services cross-built. macOS ARM64 kext linked with all 69 symbols resolved, no load. Windows x64 and ARM64 service and control tools cross-compiled. WDK driver builds and device tests remain open.
- Next steps include comparing against WireGuard on separate devices, running WDK builds and checking both address families on hardware before changing the client guard. Keep the running client untouched. Do not publish the local parent handoff with deployment details.

## Previous inner IPv6 milestone (`ec23fa2`)

Based on local main `2c81403`. Unreleased. The kernel paths now carry IPv4 and IPv6 inside the tunnel over IPv4 UDP. Update the service and driver together. Both directions use the same longest-prefix lookup (spec 8.6). Install all prefixes before the first handshake, including those of offline peers. Prefix changes require a service restart.

- Linux ARM64 VM, kernel 7.0, two namespaces. `platform/linux/kmod/test/dual-stack.sh` passed against kernel and userspace peers. Across both runs, 54/54 steady-state and post-restart pings succeeded, including 1372-byte IPv6 payloads. Recovery retries are separate. Source ownership, passive peer, UAPI, IPv6 TCP (11.7 and 21.7 Gb/s in one 3 s run each), and peer restart checked.
- Core tests and v2 vectors passed. macOS kext built and all 69 symbols resolved without loading. Windows services and control tools cross-compiled for both architectures. OpenWrt ARM64 service built. Windows drivers still need WDK builds.
- Performance: scan only configured slots and avoid repeating the first-use atomic exchange. Isolated IPv4 destination lookup on ARM64, 5 million calls per run, median of three, one /32 per peer, rotating hits, Clang -O2 with separate translation units. At 1/4/16 peers the old and new costs were 7.47/3.20, 12.28/7.21 and 24.55/18.44 ns. Linux VM IPv4 TCP single flow 11.46 to 11.42 Gb/s. Four flows varied widely. Six fixed-port runs per build in A/B/B/A order gave medians 17.74 to 16.88 Gb/s. No end-to-end speedup established.
- Next: outer IPv6 sockets and endpoint storage, Windows driver builds, hardware acceptance and profiling on separate machines. No running client, router or host driver was changed. Keep the client IPv6 guard until real-device verification.

## Previous handoff (2026-12-16)

`main` = v5 (prerelease, every target released; see `.github/release-notes.md` for what each asset was checked on). Read [AGENTS.md](../AGENTS.md) first; the wording is settled: AXIS is kernel-driven, the userspace path is the reference and fallback.

**First daily use of a kernel path (2026-12-14).** Xtrim (the owner's macOS client) now has an AXIS exit that runs `axis-tun` from a pinned release (Xtrim `platforms/macos/vendor/fetch-axis.sh`, version + SHA256) with a userspace/kernel switch. On the owner's M3 Pro, through Xtrim: the kext (`DataPath = kernel`) carries the full tunnel to the home router: handshake, `get=1` state, routes on `axis0`, DNS, outbound guard dormant. The userspace path was checked the same way, including recovery from `kill -9` of `axis-tun` (about 4 s). After every AXIS release that changes `axis-tun`, Xtrim needs a re-pin.

**Open items, in order:**

1. **kext: no IPv6 on `axisN`.** Adding an IPv6 address fails (`SIOCAIFADDR`: no such interface): only the IPv4 protocol is attached. Xtrim works around it (IPv4 only, public IPv6 blocked). Attach IPv6 in the kext for parity with utun.
2. **Windows: no UAPI.** `axis-tun-win.c` has no state interface on any path; add the equivalent of `/var/run/axis/IFACE.sock` (WireGuard uses a named pipe).
3. **Linux kernel mode: UAPI not run on hardware** (same `kmode.h` as macOS; built in CI). Run it on the N150.
4. **Home router still on the userspace fallback** (flag-style command line, built before v4). Build the module against its OpenWrt arm64 kernel and move it to `DataPath = kernel`; per D009 this needs the owner's go-ahead for the device.
5. **Single-path RTT clarified.** `probe_paths` returns for fewer than two paths by design (spec 8.7). The platform guide documents zero as no sample.
6. **DNS for point-to-point peers on OpenWrt.** dnsmasq with `localservice` ignores queries from a peer on a `/32` point-to-point link (the tunnel peer is "not local"). The owner's router works around it with an nft include that source-NATs DNS arriving on `axis*` to the router's tunnel address. Consider shipping the same in `platform/openwrt/firewall.sh`, or using a subnet address on the interface.
7. The acceptance batch listed under "Kernel core" below (kext LAN throughput, rekey across 180 s and RESET on every kernel path, Windows ARM64 data).
8. The Status section names real deployments (machine names, tunnel addresses), which AGENTS.md rules out for this public repository; the owner has not decided yet whether to scrub it.

**Working with the owner's machines:** ask before running anything kernel-side on the owner's Mac (the kext is experimental and can panic it), and never touch the owner's running Xtrim (its service, exit or app) while testing: test with your own instances, throwaway keys and loopback, as done for v5.

## Direction

AXIS is the connection core; products are built around it. The first use is replacing WireGuard on the owner's own devices with static peer configuration, as WireGuard is used today. Daily use on real devices is the acceptance AXIS still lacks, and it produces the roaming data the path set will be designed from.

AXIS is kernel-driven: the kernel data path is the main line on every platform. The owner decided on 2026-12-12 to build kernel data paths now rather than after the protocol freeze ([D009](kb/decisions/D009-linux-kernel-data-path.md) Linux, [D010](kb/decisions/D010-windows-kernel-data-path.md) Windows, [D012](kb/decisions/D012-shared-kernel-core.md) one kernel core and the macOS kext); the handshake stays in userspace (`axis-tun`, [D011](kb/decisions/D011-kernel-control-interface.md)). The userspace data path is the reference implementation and the fallback until each platform's kernel path is accepted on real devices (wording settled by the owner, 2026-12-14). Mesh (discovery, traversal, relays) and App come after.

## Current milestone

Run AXIS beside the existing WireGuard links, one link at a time, then switch:

1. **Mac and op.** `axis-tun` already runs on both, on the userspace fallback. Add a configuration file, start at boot (launchd on macOS, procd on OpenWrt), and run it alongside WireGuard on separate addresses. Then move both ends to their kernel paths (`DataPath = kernel`): the Mac kext is built and checked; op needs the module built against its OpenWrt arm64 kernel. Xtrim v49 runs `axis-tun` as its AXIS exit, on the userspace fallback for now; its kernel mode follows the kext's acceptance.
2. **iPhone and op.** Packet Tunnel Provider (Network Extension) around the core. First verify that the sideloading signer can grant the Network Extension entitlement, with a minimal test app.
3. **Windows and op.** Done differently from the backlog note: a kernel NDIS driver (not Wintun) plus the axis-tun service, released in v3 (see the Windows kernel data path section).
4. **macOS kernel-side path.** Built, not loaded yet ([D012](kb/decisions/D012-shared-kernel-core.md), branch `mackm`): a kext on the shared kernel core, ad-hoc signed (no paid Apple account: owner's decision 2026-12-13), so it needs Reduced Security and SIP off on the test Mac.

**Working rule (owner, 2026-12-13):** fill in every target first (shared code, per-platform I/O, all building in CI); benchmarks and device acceptance run together in one batch afterwards. Changed 2026-12-14 (owner): release what builds, with each asset's verification status in the release notes (`.github/release-notes.md`); the acceptance batch still follows.

**Released v4 (2026-12-14, prerelease, `main` = `mackm` at 423ce3a):** every target that builds, each asset's verification status in `.github/release-notes.md`: axis-tun for Linux x64/ARM64, macOS ARM and Intel (new), the macOS kext (new), Windows x64 and ARM64 packages (ARM64 new). The release workflow's publish job now runs on every dispatch (packages and checksums checked, nothing published without a tag): dry-run it with `gh workflow run release.yml --ref BRANCH` before tagging. Downloads verified against SHA256SUMS.

**v5 (2026-12-14): UAPI on the kernel data path.** `axis-tun` with `DataPath = kernel` now opens the same `/var/run/axis/IFACE.sock` as the userspace path (before its ready line), so `get=1` and `axis-tun show` work on either path; Xtrim needs it to drive the kext (its AXIS exit gets a userspace/kernel switch). Checked on the M3 Pro with the kext: kernel instance against a userspace instance over loopback, handshake visible through the socket, socket and interface gone on exit. `make -C core test` passes. Linux kernel mode shares the code (`kmode.h`), built in CI, not run on hardware. **Gap:** the Windows service (`axis-tun-win.c`) has no UAPI interface at all; add the equivalent there (WireGuard uses a named pipe) for cross-platform parity.

**Kernel core (D012, branch `mackm`):** `platform/kernel/kcore.c` holds what the Linux and Windows drivers each wrote: D011 commands, peer table, keypairs, seal, open, events. New targets: macOS kext (`platform/macos/kext`), Windows ARM64 driver and service, Intel Mac `axis-tun`. Verified: Linux VM kernel <-> userspace and kernel <-> kernel ping 5/5, iperf3 13.5 Gb/s; kext links against the running kernel; Windows ARM64 service and assembly build. Windows x64 and ARM64 drivers build in CI (2026-12-14, after putting the kmod directory on the include path for `kc_os.h`). Windows ARM64 in a Parallels Windows 11 ARM VM (build 26200, test signing, Secure Boot off): the CI driver installs and loads (so the AEAD self-test passed), the ARM64 `axis-tun.exe` drives it and completes a handshake with userspace `axis-tun` on the Mac (initiation, response, confirmation sent). Not verified there: ping, rekey, RESET, service install: the VM's VirtIO NIC drops to Dormant about 15 s after every link-up, with the AXIS driver removed too, on Shared and Host-Only networks alike; to finish on an ARM device or another VM (UTM). macOS kext on the M3 Pro (2026-12-14, Reduced Security, SIP off, approved in Privacy & Security): loads; `axis-tun` with `DataPath = kernel` drives `axis0` against userspace axis-tun on the N150, the outer path through another tunnel (owner away from home), so no throughput numbers: ping 0-1392 B through; 480/480 pings over 240 s across a rekey; peer restart (RESET) under 5 pings/s: 1 s gap. Fixed on the way: the running kernel exports no `ifnet_attach_protocol_v2` to third-party kexts (the v1 call is used); `make check` now fails on any undefined symbol the kernel does not resolve (before, it only listed the ones that do). Waiting for the batch: kext throughput on a LAN, the rest of Windows ARM64, rekey across 180 s and RESET on every kernel path, throughput against WireGuard on each.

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

## Linux and Windows kernel paths together (2026-12-13)

Parity work: the AEAD known-answer test is in the core (`axis_aead_selftest`, both drivers refuse to load on a mismatch); the Linux module builds for x86-64 (CI `linux-kmod`, the copied assembly gets the kernel's ANNOTATE_INTRA_FUNCTION_CALL and RET; remaining objtool warnings are stack-frame notes in functions we do not call); x86 AEAD dispatches by direct calls (IBT); the Linux module resequences per lane with the core `axis_reseq`.

First run on real hardware, owner's go-ahead (night): the module on the N150 (fnOS kernel 6.18.18, built in a Debian 12 container with the kernel's GCC 12.2), self-test passed (VAES-AVX2), against the Windows driver over the LAN (N150 5 GbE, Windows 2.5 GbE): kernel to kernel AXIS interoperates. Fixed on the way: GSO bursts of 64 datagrams from the 5G side overran the switch toward the 2.5G port (most of 85570 retransmissions were real losses): runs of at most 16 now; Windows receive queues 512 -> 2048 per lane (22172 -> 297 drops). Result, median of 3: N150 -> Windows 1 flow 450 -> 2019 Mb/s, 4 flows 1106 -> 1515; Windows -> N150 1 flow 1774-1921 over 5 runs, 4 flows 1794. The out-of-order TCP segments the N150 still sees (6000-8000 per 6 s, also with the synchronous Windows driver) come from Windows TCP handing one flow to the driver from two CPUs at once: they get tunnel sequences in that order, so resequencing cannot fix them. The module was unloaded afterwards; nothing of it stays on the N150.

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

Receive through the Hyper-V switch: one UDP flow arrives on 8 CPUs interleaved; without resequencing every TCP retransmission was a DSACKed duplicate (reord_seen 99252 in 8 s); with it 6143 (WireGuardNT 3804); both tunnels are then bound by the Windows receive window (Windows iperf3 cannot set one). Resequencer moved into the core (`axis_reseq`, tested; the driver uses it). RSC now follows Microsoft's rules: TcpChecksumValueInvalid on coalesced segments, latest timestamp (identical options only, delta 0), RSC on and off as TCP/IP says (OID_TCP_OFFLOAD_PARAMETERS), OID_TCP_RSC_STATISTICS. Reporting the offload configuration from inside that OID made TCP/IP fail to bind (event 4207), so it is left out until done from a work item. On the test machine TCP/IP disables RSC on every adapter (`WFPCompatibility`: a WFP callout that does not accept large packets), so the driver no longer coalesces there (receive 1 flow 1.1-1.27 Gb/s on the WSL path). Sends (2026-12-13): per-lane send rings (`AXIS_TXR`): a call bringing >= 8 packets for a lane drains it on its CPU at once; single sends go to the lane's DPC (bound to one processor) and the call returns, so a small-packet flood batches there instead of holding the sender ~10 us per WskSendMessages. Same peer (axis-static4, lanes by flow), LAN, against the pre-async driver: CPU 1.83 vs 2.26 cores per Gb/s sending at 1 Gb/s, 1.77 vs 1.91 receiving; 64 B packets 171 vs 135 kpps delivered, 292 vs 138 kpps leaving Windows (WireGuardNT 133; the N150 drops the rest: UdpRcvbufErrors); TCP throughput within run-to-run spread (+-10 %). Rejected after measuring: all sends async (split NDIS batches, 1.6 packets per send), an IRQL rule (TCP/IP sends application UDP at DISPATCH too), a 5 us flood rule (synchronous sends are themselves 5-7 us apart). Lesson: compare builds only with the same peer binary; `winkm-base` holds the pre-async build for that. Receive profile: [E020](kb/experiments/E020-windows-receive-profile.md) (on a physical NIC ~2.2 us per packet, not the limit; the Hyper-V path delivers one datagram per event over several CPUs; a WskSendMessages call costs 5.5-10 us whatever it carries; holding ACKs made it worse and was reverted). Opening now runs on the receiving CPUs (parallel open, serial delivery per lane): no change on this path (receive 1 / 4 flows 1317 / 1064 Mb/s), so the lane processor's time is the indication into TCP/IP, not decryption. Lane DPCs on the upper half of the processors were worse (the 7945HX's other CCD) and were reverted. Open: receive with several flows is bound by the lane processors also carrying switch DPCs and the receiving application (CPUs 1-2 at 95-100 %); per-packet allocations (lookaside buffers, MDLs inside them) and larger RSC runs are the next levers; a peer on real hardware faster than the N150 for a decisive receive comparison. Test state: N150 containers `axis-static`, `wg-peer` (host network: axs0, wgs0); WSL2 units `axs`, `iperf-axs`, `iperf-wg`, interface wg0; Windows: WireGuard tunnel service `wgtest`.

D011 on Windows (2026-12-13, branch `winkm`): the driver speaks the shared control interface (IOCTL, events by inverted call, 16 peers x 3 keys, lanes 1-15) and `core/tools/axis-tun-win.c` is the service (same configuration file, shared `kmode_core.h`). Against userspace axis-tun in WSL2: handshake, 230/230 pings across a rekey, Windows-side restart without loss, peer restart ~0.7 s; same-peer throughput equal or better than the driver before D011. Results and limits in [D011](kb/decisions/D011-kernel-control-interface.md). Windows service form done (`axis-tun /installtunnelservice CONF`, `AxisTunnel$NAME`; survives session end, process kill and reboot; uninstall cleans up).

Released in v3 (2026-12-13): `axis-tun-windows-amd64.zip` added to the v3 assets (the release workflow takes `-f tag=v3` to add the Windows package to an existing release and keep its other checksums; it calls the `windows-driver` workflow for one driver build). The zip holds `axis-tun.exe`, the test-signed driver (`axis.sys`/`.inf`/`.cat`), `install.ps1` (refuses without test-signing mode), `uninstall.ps1` (also removes the trusted test certificate) and a README. Validated on the test machine end to end: fresh install -> tunnel service -> ping 5/5 against userspace axis-tun in WSL2 -> full uninstall leaving no service, adapter or driver. Test-signing mode only: not for ordinary machines. For sign-free distribution the path is OSSign (Microsoft attestation signing, free for open source; apply at ossign.org under the owner's identity). Next: show / UAPI, several peers, IPv6. Test state: WSL2 unit `axs` (axis-static) running again, `axl` (axis-tun with /root/wsl.conf) stopped; Windows files in C:\axis\svc.

## Later

Path set and fast recovery ([D008](kb/decisions/D008-path-set-proposal.md), literature [SN08](kb/source-notes/SN08-path-set-literature.md)): merged, released as **v1** and deployed on op and Mac (release numbers v1, v2, … from here on; v1 carries wire version 2, spec [axis-v2.md](spec/axis-v2.md)). Testbed ([E019](kb/experiments/E019-path-set.md)): a cut path costs about 0.5 s with no handshake (v0.1.3: down until the path returns); a peer restart 160 ms (v0.1.3: 9.5 s); small packets lose 0 % on a 5 %-each-way path (single path: 9.75 %); throughput unchanged. `make test` passes on the Mac and on x86 (tiers 1–3). Open: (1) principle 11: protocol core 1433 lines against 1300 (all own code 3914 against 3500), accepted by the user for now ("good enough"); (2) the reset token is not yet in the ProVerif model; (3) wire version 2 does not interoperate with v0.1.x; (4) not done: one socket per local interface (multi-homed client), avoiding a lossy but live path. Runtime peer changes (add, update, revoke without disturbing other sessions), then the path set in the core: a session holds several authenticated paths and moves traffic between them without a new handshake. Mesh providers then only supply candidate paths.

For each handoff, update this page with the current branch or commit, the scenarios actually verified, and the next unfinished step.
