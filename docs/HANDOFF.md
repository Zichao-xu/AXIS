# AXIS handoff

Current state only. Rewrite this page when the state changes; do not append.
Decisions go to [decisions](kb/decisions/), evidence to [experiments](kb/experiments/) and [mesh/AUDIT.md](../mesh/AUDIT.md), history to git.
The per-change log that used to live here ends at commit 107b7ee (`git show 107b7ee:docs/HANDOFF.md`).

Updated 2026-12-20 · `exp/cookie-gate` from `main` at ee23b7a · latest prerelease v20.

## Now

- **Wire:** E047 (wire and kernel interface 247), one version, no downgrade ([D013](kb/decisions/D013-one-wire-version.md)).
- **Data paths:** kernel first on every platform through the shared `kcore` ([D009](kb/decisions/D009-linux-kernel-data-path.md)–[D012](kb/decisions/D012-shared-kernel-core.md)); userspace `axis-tun` is reference and the only fallback, always with a stated reason ([D016](kb/decisions/D016-no-silent-userspace.md)); Wintun on Windows.
- **Clients:** one C client and one native Mesh client for Linux (including OpenWrt), macOS and Windows; six ZIPs and Linux packages per release ([D015](kb/decisions/D015-repository-boundaries.md)).
- **Mesh:** managed preview, format 7 for new networks, up to 101 members, member relays only. Status per item: [mesh/AUDIT.md](../mesh/AUDIT.md).
- **iOS:** provider and status transport in [platform/ios](../platform/ios/README.md); the app is built in Xtrim.
- **Size (principle 11):** prototype measures 1,687 protocol / 9,790 total / 611 iOS against limits 1,687 / 9,791 / 615 ([D014](kb/decisions/D014-size-budget.md)).

## Accepted on real devices

| Path | Result | Not yet |
|---|---|---|
| macOS kext ↔ OpenWrt | Kernel paths both ends on format 7, live hostnames | Reboot, long-duration use |
| OpenWrt kernel exit ↔ iPhone | Full-MTU probes, browsing through the exit | Cellular handover, sleep, sustained throughput |
| Windows x64 kernel ↔ public WAN | 270/270 across rekey ([E054](kb/experiments/E054-device-acceptance.md)) | Windows Mesh on the kernel path, ARM64 hardware |
| Field admission | Small samples on a few network pairs ([audit](../mesh/AUDIT.md)) | Any general traversal rate |

## Open, in order

1. **Kernel exit in networks of three or more ([D016](kb/decisions/D016-no-silent-userspace.md)):** `kcore` now owns sources by longest match across peers and Mesh keeps the kernel path; host tests pass, real-device traffic through the exit is not yet verified. Remaining kernel gaps: IPv6, duplicate prefixes, limits, missing driver.
2. **Cookie gate ([E056](kb/experiments/E056-cookie-gate.md), owner decision pending):** all services use one load rule on this branch. Linux kernel mode sent COOKIE after a simulated burst filled the measured window and carried traffic after retry. Unix shutdown wakes the status listener. Linux removal now prompts an immediate peer check over the existing channel. Twelve more Linux VM pairs confirmed failure faster from teardown entry in all twelve. Receive gaps fell in nine and rose in three. Rebuild and probe timing can offset the gain. No further production changes. Unverified under sustained load, on macOS and Windows drivers, Wintun and iPhone. Main still passes zero in kernel mode.
3. **iPhone daily use:** cellular handover, sleep and wake, browsing latency and sustained throughput on the current Xtrim build.
4. **Windows:** Mesh on the kernel driver, live edits, exit DNS, ARM64 on hardware.
5. **E054 one-sided WAN setup failure:** still unexplained.
6. **Mesh:** independent review of the admission protocol and the new address envelope and MQTT parser before stable promotion; more independent network pairs.
7. **Stable release:** promotion stays manual; none yet.

## Branches and worktrees

`exp/cookie-gate` is an isolated experiment. Keep it unmerged until owner review. Unmerged and stale: `codex/pq-auth` (18 commits, 2026-12-17), `codex/custhub-axis-pilot` (3), `bench` (1). Worktrees for `conf`, `kmod` and `winkm` hold no unmerged commits and can be removed.
