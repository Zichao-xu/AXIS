# E057 — IPv6 on the kernel data path

2026-12-26. Issue 23. Compares `1d29fc2` with `7d28ca0`. Wire 247 is unchanged; the kernel interface moves from 247 to 248.

## What changed

`kcore` holds one endpoint form (IPv4 as a mapped address), one inner-address lookup and one flow hash for both families. Each driver binds one dual-stack UDP socket. The reasons `ipv6-prefix` and `ipv6-endpoint` are gone. An older driver refuses the new service instead of ignoring IPv6. A sender that meets an endpoint change in progress drops its packet; it never waits.

`e047-compat.sh` passes. With the version field put back to 247, its output has the old hash, so the bytes on the wire did not change.

## Traffic, Linux ARM64 VM (kernel 7.0)

`platform/linux/kmod/test/ipv6.sh`, network namespaces on one VM.

| Test | Result |
|---|---|
| Kernel–kernel, userspace–userspace, kernel–userspace, each over IPv4 and IPv6 outside | 72 of 72 checks pass |
| Checked in each | both families inside at full MTU, exit forwarding to a host behind the peer, TCP both ways, foreign source dropped |
| Kernel, live flow while the outer path goes IPv4 → IPv6 → IPv4 | same session, nothing delivered twice, 109 of 1,200 packets lost in each family, longest gap 1.1 s |
| Userspace, same move | same session, nothing delivered twice, none of 1,200 lost in either family |

The kernel path loses packets until probes move the flow, because it does not duplicate small packets as userspace does. This is presumably the existing behavior; the old driver was not measured.

`core/tests/edit.py` now gives every engine both families and reaches the third over IPv6. It passes on both data paths. `hybrid.sh`, `duplicate.sh`, `midfail.sh`, `reseq.sh` and `rekey.sh` pass with the driver.

## Traffic, Linux x86-64

`linux-kmod.yml` now loads the module on GitHub's disposable runner and runs `ipv6.sh`, `hybrid.sh`, `duplicate.sh`, `midfail.sh` and `edit.py` there. All pass. The address change shows the same kernel gap: 104 of 1,200 packets lost in each family, longest gap 1.05 s.

## Traffic, Windows 11 x86-64 device

Kernel driver on Windows against the userspace engine on a Mac, one LAN, the Mac on Wi-Fi. The service still refused an IPv6 `Address` and skipped IPv6 routes; both work with the change recorded here.

| Outside | Full-MTU ping, both families inside | TCP inside IPv4, out / in | TCP inside IPv6, out / in |
|---|---|---:|---:|
| IPv4 | none of 10 lost | 0.31 / 0.51 Gbit/s | 0.28 / 0.53 Gbit/s |
| IPv6 | none of 10 lost | 0.29 / 0.52 Gbit/s | 0.25 / 0.49 Gbit/s |

A 20 s flow of 50 packets a second in each family crossed the loss of IPv4 for 5 s and then of IPv6 for 4 s. The driver's side moved to the other path each time in the same session; none of 1,000 packets was lost in either family. IPv4 was cut from the Mac to Windows only, so this does not measure the outage of a path that dies both ways. The driver also learned and used a link-local path. Wi-Fi sets the speeds here.

## Speed

Two namespaces on the same VM, kernel path, TCP with four streams, 3 s per run, old and new alternating. Single runs of both versions drop to 6–9 Gbit/s now and then, so this VM cannot resolve a small difference.

| Driver | Outside and inside | Runs | Median | Range |
|---|---|---:|---:|---:|
| Old | IPv4 | 12 | 16.8 Gbit/s | 5.6–18.6 |
| New | IPv4 | 12 | 16.2 Gbit/s | 8.8–19.2 |
| New | IPv6 | 4 | 16.5 Gbit/s | 8.8–18.8 |

An earlier series was discarded: a CPU limiter on the host paused the VM, which held both versions near 0.1 Gbit/s.

Finding the peer of a packet, `kcore` alone on an Apple silicon Mac, best of 7 runs of 2 million:

| Table | Old | New, IPv4 only | New, both families |
|---|---:|---:|---:|
| 3 peers | 4.4 ns | 5.2 ns | 8.6 ns |
| 100 peers | 160.8 ns | 116.3 ns | 192.0 ns |

## Builds

The Linux module, the macOS kext and the Windows driver (x64 and ARM64) build in GitHub Actions at `1d29fc2`.

## Not covered

- macOS: no IPv6 traffic through the kext.
- Windows ARM64 and OpenWrt: the driver was not loaded.
- Windows as an exit, two Windows peers, and speed near the hardware limit.
- The internet, and systems with IPv6 disabled.
