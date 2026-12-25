# D012 — One kernel core for every kernel data path; macOS kext; Windows ARM64

Status: accepted by the owner (2026-12-13: "why develop one by one"; "fill in every target first, accept together later"). Not yet accepted on hardware.

## Decision

The kernel-side logic that the Linux module and the Windows driver each wrote once is written once, in `platform/kernel/kcore.{h,c}`: the D011 commands (`kc_cmd`), the peer table (allowed IPs, data endpoint, every keypair the service holds for a peer, counters), sealing a peer's packets (`kc_seal`), opening received datagrams with the events for the service (`kc_open`), and the flow-to-lane hash. A driver keeps only its I/O: the interface, the UDP socket, the control channel, buffers, queues and timers. Each platform gives `kc_os.h`: allocation, the writers' lock, the deferred free of a keypair, vector sections, events, bind and send.

| Platform | Readers | Writers | Keypair freed | Control channel |
|---|---|---|---|---|
| Linux | RCU | RTNL (nl.c) | `call_rcu` | generic netlink |
| Windows | adapter lock shared | adapter lock exclusive | at once | IOCTL, events by pended reads |
| macOS | `lck_rw` shared | `lck_rw` exclusive | at once | kernel control socket `org.axis.kif` |

The AEAD copy a caller uses is a slot it passes (Linux and Windows: the CPU; macOS: the worker thread), so the core needs no way to pin a thread.

Behaviour changes, now the same everywhere: a peer's destination is the longest matching prefix (Linux took the first match); `SET_DEV` with a port forgets every peer on Linux too (Windows already did); a data packet with a lane byte above 15 is dropped (Linux reduced it modulo 16).

## macOS (Apple silicon)

`platform/macos/kext`: an ifnet `axisN` (N = control unit - 1; the interface lives as long as the service's connection), one UDP socket, 15 lane workers (lanes 1-15; lane 0 is the service's) that copy, seal a run of one peer and send, and one receiver thread that opens a batch, resequences per lane (`axis_reseq`, 1 ms gaps) and calls `ifnet_input`. `axis-tun` drives it with `DataPath = kernel` (`core/tools/kmode.h`: one loop, a netlink or kernel-control transport). Loading needs Reduced Security with user-managed kernel extensions and SIP off (no Apple Developer ID: owner's decision 2026-12-13). Every symbol the kext uses resolves against the running kernel (`make check`, macOS 27.2).

Open: the copies on both paths (mbuf to buffer and back), one socket for every lane (lanes >= 1 should leave from their own ports, spec 8.5), the vector registers in kernel threads (XNU's own `bcopy` uses them; confirm under load).

## Windows ARM64

The same driver source for `Platform=ARM64`; the AArch64 AEAD (`core/src/aead_aarch64.c`, now MSVC-compatible) with OpenSSL 3.5.10's win64-flavour assembly (`core/arch/aarch64/*-win64.S`, GNU syntax, COFF, assembled by LLVM clang in `axis.vcxproj`); SHA3 (8-way kernel) from `ExIsProcessorFeaturePresent`. No vector save on ARM64 (to confirm on hardware). The service: `make -C core win-arm64` (zig).

## Also

Intel Macs: `axis-tun` builds natively with the x86-64 tiers in Mach-O form (release job `darwin-amd64`).

## Verified so far

- Linux, VM (kernel 7.0 aarch64, two namespaces): kernel mode against userspace ping 5/5; kernel against kernel ping 5/5, iperf3 13.5 Gb/s (13.1 before D012).
- macOS: kext builds without warnings in our files and links against the running kernel; `axis-tun -M kernel` reports a missing kext. Not loaded yet.
- Windows ARM64: service builds (zig); the four assembly files assemble to COFF with all functions. The driver builds only in CI.
- macOS kext (2026-12-14): loads on macOS 27.2 after approval; against userspace axis-tun: ping 0-1392 B, 240 s across a rekey without loss, peer restart recovered in 1 s. `ifnet_attach_protocol_v2` is not exported to third-party kexts: v1 is used. Throughput not yet measured (outer path was another tunnel).
- Windows ARM64 in a Windows 11 ARM VM (2026-12-14): the CI driver loads (self-test passed) and the service completes a handshake with userspace axis-tun. Data, rekey, RESET and the service form are not yet checked (the VM's NIC kept dropping to Dormant, AXIS removed or not).

## Size

Linux and Windows drivers -593 lines; kernel core +437; macOS kext +531 (I/O only).
