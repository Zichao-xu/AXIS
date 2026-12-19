# AXIS handoff

Current state only. Rewrite this page when the state changes; do not append.
Decisions go to [decisions](kb/decisions/), evidence to [experiments](kb/experiments/) and [mesh/AUDIT.md](../mesh/AUDIT.md), history to git.
The per-change log that used to live here ends at commit 107b7ee (`git show 107b7ee:docs/HANDOFF.md`).

Updated 2026-12-20 · `main` at ee23b7a · latest prerelease v20.

## Now

- **Wire:** E047 (wire and kernel interface 247), one version, no downgrade ([D013](kb/decisions/D013-one-wire-version.md)).
- **Data paths:** kernel first on every platform through the shared `kcore` ([D009](kb/decisions/D009-linux-kernel-data-path.md)–[D012](kb/decisions/D012-shared-kernel-core.md)); userspace `axis-tun` is reference and the only fallback, always with a stated reason ([D016](kb/decisions/D016-no-silent-userspace.md)); Wintun on Windows.
- **Clients:** one C client and one native Mesh client for Linux (including OpenWrt), macOS and Windows; six ZIPs and Linux packages per release ([D015](kb/decisions/D015-repository-boundaries.md)).
- **Mesh:** managed preview, format 7 for new networks, up to 101 members, member relays only. Status per item: [mesh/AUDIT.md](../mesh/AUDIT.md).
- **iOS:** provider and status transport in [platform/ios](../platform/ios/README.md); the app is built in Xtrim.
- **Size (principle 11):** measured 1,687 protocol / 9,860 total / 615 iOS against limits 1,687 / 9,860 / 615 ([D014](kb/decisions/D014-size-budget.md)).

## Accepted on real devices

| Path | Result | Not yet |
|---|---|---|
| macOS kext ↔ OpenWrt | Kernel paths both ends on format 7, live hostnames | Reboot, long-duration use |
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
8. **One way to form a network ([D017](kb/decisions/D017-one-way-to-form-a-network.md)):** on branch `d017-one-way`. `axis create`, `invite`, `join` enroll and install one boot service named `axis` (systemd, OpenWrt procd, launchd, Windows service via `sc.exe`); `accept` only enrolls. Linux host state goes through netlink (`core/tools/rtnl.h`), so no `ip` command or iproute2/ip-full package dependency remains; dependency-free packages are valid only for releases built from this branch. Discovery names that fail at boot resolve again on a thread. Windows homes move to `%ProgramData%\AXIS-Mesh` (SYSTEM and Administrators). Verified on a lab host in systemd containers without `ip`: create, invite, join, traffic, restart recovery, both ends on the kernel path, discovery retry. Mesh lab on the lab host: `interop.py`, `three.py --managed/--managed-v6`, `wan.py --invite-nat/--invite-remap/--invite-hints` pass. No compatibility layers (owner): `axis mesh up/join` aliases and the per-user Windows home are gone. Not yet run: macOS and Windows on devices, OpenWrt hardware, the package check scripts (no nfpm/apk tools here). Next: give format 7 desktop exits and gateway subnet routes, then remove formats 4–6, the hub, LAN groups, direct maps and `link`. Open in D017: public discovery consent.

## Branches and worktrees

`d017-one-way` holds D017 and the netlink change, not yet merged. Other feature work is merged to `main`. Unmerged and stale: `codex/pq-auth` (18 commits, 2026-12-17), `codex/custhub-axis-pilot` (3), `bench` (1). Worktrees for `conf`, `kmod` and `winkm` hold no unmerged commits and can be removed.
