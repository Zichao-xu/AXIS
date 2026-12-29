# AXIS handoff

Current state only. Rewrite this page when the state changes; do not append.
Decisions go to [decisions](kb/decisions/), evidence to [experiments](kb/experiments/), history to git.

Updated 2026-12-29 · AXIS distributes source under [GPL-2.0-only OR Apache-2.0 with Linux-specific GPL-2.0-only files](../LICENSING.md) per [D022](kb/decisions/D022-license-scope.md). Earlier grants remain in effect. The Linux binary module cannot be distributed with its current assembly. Xtrim owns product releases. [D023](kb/decisions/D023-foundation.md) limits the repository to the engine, drivers and verification.

## Now

- **Role:** Xtrim owns signed profiles, pairing, services and deployment. The reference engine accepts controller input only. The network test host is built separately. See [the boundary checks](kb/experiments/foundation.md).
- **Wire:** E047 (wire 247, kernel interface 248), one version, no downgrade ([D013](kb/decisions/D013-one-wire-version.md)).
- **Engine:** `axis` (formerly `axis-tun`). A controller gives it an interface on standard input and edits peers live over `set=1`, the same on both data paths ([interface](../platform/README.md#interface-to-a-host-application), [E056](kb/experiments/E056-live-peers.md)).
- **Data paths:** kernel first through the shared `kcore` ([D009](kb/decisions/D009-linux-kernel-data-path.md)–[D012](kb/decisions/D012-shared-kernel-core.md)); userspace is the reference and the only fallback, always with a stated reason ([D016](kb/decisions/D016-no-silent-userspace.md)); Wintun on Windows.
- **Loss repair:** outside the core. Xtrim carries it as a patch, off by default ([D020](kb/decisions/D020-core-and-product.md)). It ran on the macOS and OpenWrt kernel drivers with simulated loss; natural loss, phones and the Windows kernel driver are open. Verify the matching Xtrim pin, patch and drivers together before rollout.
- **Size (principle 11):** within the [D014](kb/decisions/D014-size-budget.md) limits, checked by `make test`.

**Integration pending.** Existing products stay on their pinned commits. This revision removes the signed profile CLI and installation assets. Do not switch a consumer without its own profile loader and packaging checks.

## Earlier device acceptance

| Path | Result | Not yet |
|---|---|---|
| macOS kext ↔ OpenWrt | Kernel paths at both ends | Reboot, long-duration use |
| OpenWrt kernel exit ↔ iPhone | Full-MTU probes, browsing through the exit | Cellular handover, sleep, sustained throughput |
| Windows x64 kernel ↔ public WAN | 270/270 across rekey ([E054](kb/experiments/E054-device-acceptance.md)) | Live peers, ARM64 hardware |
| macOS userspace ↔ Linux, live peers | Join, bulk traffic both ways, removal during a flow, engine ends with its controller | Kernel path |

## Open, in order

1. **Former client.** v29 is the last AXIS release with the client. Xtrim publishes the client and its own feeds since `cli-v1` (2026-12-24). The old AXIS feeds stay online at v29 and are no longer updated. The open WinGet submission still offers the v27 client as AXIS; withdrawing it is the owner's call.
2. **Windows:** engines from 2026-12-24 until this fix refused every live peer with an IPv4 endpoint; Xtrim v62 carries that. Fixed and checked on an x86-64 device in userspace. Open: live peers on the kernel path; ARM64 hardware.
3. **OpenWrt and the macOS kernel path:** live peers on devices.
4. **IPv6 on the kernel path ([E057](kb/experiments/E057-kernel-ipv6.md), issue 23):** passes on Linux (ARM64 VM, x86-64 in CI) and on one Windows x86-64 device. The macOS kext builds but has carried no IPv6: loading it needs a restart of the Mac. OpenWrt is untested. Xtrim must take engine and drivers from one build and port its loss-repair patch to the new `kcore` calls. Remaining kernel gaps ([D016](kb/decisions/D016-no-silent-userspace.md)): limits, missing driver.
5. **Older drivers:** a driver before v31 holds three keys per peer, so both ends rekeying together can still lose a few packets (issue 20). The engine reads the driver's key count from `GET_PEER` and gives it no more; update the driver for the full fix.
6. **TCP with four streams** is about 3–4% slower than before live peers on the x86-64 host, userspace. Not explained.
7. **E054 one-sided WAN setup failure:** still unexplained.
8. **Independent review** of the protocol and the authenticated parsers before stable promotion.

## Merging and releases

`gate` (`.github/gate.py`) sums up every check on a commit; merge only when it succeeds. It does not cover Apple silicon: run `make mac` on such a Mac first and record the result in the pull request. CI builds the engine and drivers without publishing them. Source tags are optional. Preserve historical tags and release assets.
