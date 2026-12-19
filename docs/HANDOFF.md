# AXIS handoff

Current state only. Rewrite this page when the state changes; do not append.
Decisions go to [decisions](kb/decisions/), evidence to [experiments](kb/experiments/) and [mesh/AUDIT.md](../mesh/AUDIT.md), history to git.
The per-change log that used to live here ends at commit 107b7ee (`git show 107b7ee:docs/HANDOFF.md`).

Updated 2026-12-20 · `main` at ee23b7a, `d017-one-way` open as a pull request · latest prerelease v20.

## Now

- **Wire:** E047 (wire and kernel interface 247), one version, no downgrade ([D013](kb/decisions/D013-one-wire-version.md)).
- **Data paths:** kernel first on every platform through the shared `kcore` ([D009](kb/decisions/D009-linux-kernel-data-path.md)–[D012](kb/decisions/D012-shared-kernel-core.md)); userspace `axis-tun` is reference and the only fallback, always with a stated reason ([D016](kb/decisions/D016-no-silent-userspace.md)); Wintun on Windows.
- **Clients:** one C client and one native Mesh client for Linux (including OpenWrt), macOS and Windows; six ZIPs and Linux packages per release ([D015](kb/decisions/D015-repository-boundaries.md)).
- **Mesh:** one format, managed format 7 ([D017](kb/decisions/D017-one-way-to-form-a-network.md)): up to 101 members, member relays, signed exits and gateway subnets. Status per item: [mesh/AUDIT.md](../mesh/AUDIT.md).
- **iOS:** provider and status transport in [platform/ios](../platform/ios/README.md); the app is built in Xtrim.
- **Size (principle 11):** measured 1,687 protocol / 9,860 total / 615 iOS against limits 1,687 / 9,860 / 615 ([D014](kb/decisions/D014-size-budget.md)).

## Accepted on real devices

| Path | Result | Not yet |
|---|---|---|
| macOS kext ↔ OpenWrt | Kernel paths both ends on format 7, live hostnames (before the subnet field: recreate the network) | Reboot, long-duration use |
| OpenWrt kernel exit ↔ iPhone | Full-MTU probes, browsing through the exit | Cellular handover, sleep, sustained throughput |
| Windows x64 kernel ↔ public WAN | 270/270 across rekey ([E054](kb/experiments/E054-device-acceptance.md)) | Windows Mesh on the kernel path, ARM64 hardware |
| Field admission | Small samples on a few network pairs ([audit](../mesh/AUDIT.md)) | Any general traversal rate |

## Open, in order

1. **Kernel exit in networks of three or more ([D016](kb/decisions/D016-no-silent-userspace.md)):** `kcore` now owns sources by longest match across peers and Mesh keeps the kernel path; host tests pass, real-device traffic through the exit is not yet verified. Remaining kernel gaps: IPv6, duplicate prefixes, limits, missing driver.
2. **Cookie gate on kernel paths (owner decision):** `kmode_core.h` passes `under_load = 0`, so services on the Linux, macOS and Windows kernel paths never send COOKIE (spec §5). The load rule is written three times (`axis-tun.c`, `wintun_io.h`, `platform/ios/flow.c`) and missing in kernel mode since D011. Proposed: one load function in the core used by every service.
3. **iPhone daily use:** cellular handover, sleep and wake, browsing latency and sustained throughput on the current Xtrim build.
4. **Windows:** Mesh on the kernel driver, live edits, exit DNS, ARM64 on hardware.
5. **E054 one-sided WAN setup failure:** still unexplained.
6. **Mesh:** independent review of the admission protocol and the new address envelope and MQTT parser before stable promotion; more independent network pairs.
7. **Stable release:** promotion stays manual; none yet.
8. **One way to form a network ([D017](kb/decisions/D017-one-way-to-form-a-network.md)):** tested here at `d017-format7-only` c2566af. `axis create`, `invite`, `join` enroll and install one boot service named `axis`; Linux host state goes through netlink (`core/tools/rtnl.h`). Format 7 is the only format: formats 4–6, the hub, LAN beacons, card signing, seeds, `link` and `--exit-v4` are deleted (Mesh C 7,317 → 6,472 lines). Desktop exits (`axis mesh set-exit`, `axis exit`), signed gateway subnets (`axis mesh set-subnet`, OpenWrt `axis gateway on`) and outer route protection (Mesh's outer sockets kept on the uplink, one rule for all platforms) replace the old paths. The roster gained a subnet field: networks signed by earlier builds must be created again. The [format 7 lab](../mesh/AUDIT.md#format-7-lab) passed 28 WAN cases at `92bb931` in privileged Linux containers (userspace). The shared socket fix passed interop, the three managed cases, exit and the default, reverse and idle WAN cases. Members now limit replies independently of their own NAT probe timing. Both restricted and extra-mapping cases kept the same TCP stream across rekey for 185 s. Shared UDP sockets now request a roster window per remote slot. In two matched 101-member runs at `2a18ac0`, setup took 254.48 and 240.85 s with 7.11 and 6.97 MiB per member after probing (PSS plus socket buffers). Both had zero UDP receive overflows and passed all 10,100 directions. Two directions needed a retry in the first run. One baseline run at `92bb931` is insufficient to establish a performance change. The exit case fails as expected without the uplink binding. Shared UDP buffer builds: Linux x86-64 and ARM64, macOS arm64, Windows x64 and ARM64. The earlier iOS flow build predates this fix. Not yet run: the kernel path with an exit, macOS and Windows exits on devices (socket options and DNS), OpenWrt `axis gateway on` on hardware, signed subnets on iPhone, the package check scripts. Open in D017: public discovery consent.

## Branches and worktrees

`codex/format7-labs` holds the Linux lab, member relay and shared UDP buffer changes on `d017-format7-only` (c2566af), separate from `main`. Unmerged and stale: `codex/pq-auth` (18 commits, 2026-12-17), `codex/custhub-axis-pilot` (3), `bench` (1). Worktrees for `conf`, `kmod` and `winkm` hold no unmerged commits and can be removed.
