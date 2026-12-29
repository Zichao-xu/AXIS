# D014 — Size budget under principle 11

Status: each row approved by the owner on the date shown. This ledger is the only place the limits of [principle 11](../../PRINCIPLES.md) are written: the current limit is the last entry in each column. The [size check](../../../core/tests/e047-size.sh) reads them from here.

## Counting

Count physical lines, comments and blank lines included. Run `make check`. Protocol is the four protocol C/header pairs. Total is core `src/*.c`, `include/axis/*.h` and tools C/headers, plus the shared Linux UDP adapter. The iOS adapter is counted separately. Mesh is counted separately. Keep authentication, failure handling and erasure explicit. Moving or compressing code to meet a limit is not a reduction.

## Ledger

| Date | Change | Protocol | Total | iOS |
|---|---|---:|---:|---:|
| 2026-12-11 | Original review targets | 1,300 | 3,500 | — |
| 2026-12-18 | Reviewed v3 baseline ([E052](../experiments/E052-e047-acceptance.md#budget-decision)), including the six-line Linux UDP adapter ([E053](../experiments/E053-openwrt-kernel.md)) | 1,542 | 9,319 | — |
| 2026-12-18 | E047 alone, up to +145 in each count | 1,687 | 9,464 | — |
| 2026-12-18 | AXIS Core hybrid release: SDK, driver failure handling, Windows user I/O (+322, total only) | 1,687 | 9,786 | — |
| 2026-12-20 | No silent userspace ([D016](D016-no-silent-userspace.md)): one exit from the kernel path with a reason (+11 measured; limit set to the measured total) | 1,687 | 9,794 | — |
| 2026-12-20 | Kernel source ownership across peers closes the exit gap; the userspace overlap scan goes (−3) | 1,687 | 9,791 | — |
| 2026-12-20 | Linux host state through netlink, no iproute2 ([D017](D017-one-way-to-form-a-network.md)): `rtnl.h` replaces every `ip` call and carries the netlink helpers `kmode.h` had (+69 measured) | 1,687 | 9,860 | — |
| 2026-12-20 | Cookie gate on every service and path (spec 5): one load rule in `capacity.h` replaces three copies and reaches kernel mode, which never sent COOKIE (+3 measured, owner approved) | 1,687 | 9,863 | — |
| 2026-12-24 | Live peers in the engine ([D020](D020-core-and-product.md)): one runtime interface for both data paths, moved from Mesh, which loses its own engine build (+138 measured; owner approved following WireGuard, limit set to the measured total) | 1,687 | 10,001 | — |
| 2026-12-26 | IPv6 on the kernel path of every platform ([E057](../experiments/E057-kernel-ipv6.md)): one endpoint form and one address lookup for both families, two reasons to leave the kernel path removed (+78 measured; owner approved, limit set to the measured total) | 1,687 | 10,079 | — |
| 2026-12-29 | SPDX notices only ([D022](D022-license-scope.md)). Two lines per first-party source, replacing existing headers where present. Measured +16 protocol, +120 total including those 16. No change to counting rules or iOS. | 1,703 | 10,199 | — |
| 2026-12-29 | Profiles, pairing, the SDK, the Windows service and installers leave for Xtrim ([D023](D023-foundation.md)): −591, limit lowered to the measured total. Most of this code moved and did not disappear. Includes +3 for controller input errors. | 1,703 | 9,608 | — |
| 2026-12-19 | iOS adapter, first increment (includes five-line entropy fallback in core) | — | — | 604 |
| 2026-12-19 | iOS status transport (+111) | — | — | 715 |
| 2026-12-19 | iOS exit routing, DNS and core identification (+39) | — | — | 754 |
| 2026-12-19 | iOS handover and packet queues (+7) | — | — | 761 |
| 2026-12-19 | iOS single source: host bridge and export moved to Xtrim (−146) | — | — | 615 |
| 2026-12-24 | iOS adapter moved to Xtrim ([D020](D020-core-and-product.md), −610); its entropy fallback stays in core | — | — | 5 |

Each allowance applies only to its own work. Unused allowance does not transfer. A removed allowance lowers the limit. A larger change requires a new review.

The two-hour and one-day reading goals of principle 11 remain unverified.
