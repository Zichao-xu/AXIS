# AXIS handoff

Current state only. Rewrite this page when the state changes; do not append.
Decisions go to [decisions](kb/decisions/), evidence to [experiments](kb/experiments/), history to git.

Updated 2026-12-26 · the split is on `main` in both repositories.

## Now

- **Role:** AXIS is the core and Xtrim the product ([D020](kb/decisions/D020-core-and-product.md)). Mesh, the client, packages and the iOS adapter now live in Xtrim, which compiles the newest AXIS release into its one program, `xtrim`.
- **Wire:** E047 (wire and kernel interface 247), one version, no downgrade ([D013](kb/decisions/D013-one-wire-version.md)).
- **Engine:** `axis` (formerly `axis-tun`). A controller gives it an interface on standard input and edits peers live over `set=1`, the same on both data paths ([interface](../platform/README.md#interface-to-a-host-application), [E056](kb/experiments/E056-live-peers.md)).
- **Data paths:** kernel first through the shared `kcore` ([D009](kb/decisions/D009-linux-kernel-data-path.md)–[D012](kb/decisions/D012-shared-kernel-core.md)); userspace is the reference and the only fallback, always with a stated reason ([D016](kb/decisions/D016-no-silent-userspace.md)); Wintun on Windows.
- **Size (principle 11):** within the [D014](kb/decisions/D014-size-budget.md) limits, checked by `make test`.

## Accepted on real devices

| Path | Result | Not yet |
|---|---|---|
| macOS kext ↔ OpenWrt | Kernel paths at both ends | Reboot, long-duration use |
| OpenWrt kernel exit ↔ iPhone | Full-MTU probes, browsing through the exit | Cellular handover, sleep, sustained throughput |
| Windows x64 kernel ↔ public WAN | 270/270 across rekey ([E054](kb/experiments/E054-device-acceptance.md)) | Live peers, ARM64 hardware |
| macOS userspace ↔ Linux, live peers | Join, bulk traffic both ways, removal during a flow, engine ends with its controller | Kernel path |

## Open, in order

1. **Former client.** v29 is the last AXIS release with the client. Xtrim publishes the client and its own feeds since `cli-v1` (2026-12-24). The old AXIS feeds stay online at v29 and are no longer updated. The open WinGet submission still offers the v27 client as AXIS; withdrawing it is the owner's call.
2. **Windows:** live peers on a device, both data paths; ARM64 hardware.
3. **OpenWrt and the macOS kernel path:** live peers on devices.
4. **Kernel gaps ([D016](kb/decisions/D016-no-silent-userspace.md)):** IPv6, duplicate prefixes, limits, missing driver.
5. **Mixed builds:** the kernel now holds every keypair the service holds, six per peer (issue 20). A new service with an older driver fails mid-session instead of refusing at start. Interface version 247 is tied to the wire by [D013](kb/decisions/D013-one-wire-version.md); separating them is the owner's call.
6. **TCP with four streams** is about 3–4% slower than before live peers on the x86-64 host, userspace. Not explained.
7. **E054 one-sided WAN setup failure:** still unexplained.
8. **Independent review** of the protocol and the authenticated parsers before stable promotion.
9. `core/tests/hybrid.sh` takes the engine binary; not rerun since the client left.

## Merging and releases

`gate` (`.github/gate.py`) sums up every check on a commit; merge only when it succeeds. Merging code to `main` publishes the next preview: the engine and drivers only.
