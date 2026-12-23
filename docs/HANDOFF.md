# AXIS handoff

Current state only. Rewrite this page when the state changes; do not append.
Decisions go to [decisions](kb/decisions/), evidence to [experiments](kb/experiments/) and [mesh/AUDIT.md](../mesh/AUDIT.md), history to git.
The per-change log that used to live here ends at commit 107b7ee (`git show 107b7ee:docs/HANDOFF.md`).

Updated 2026-12-24 · v28 carries the macOS exit fixes below. The peer alignment, Mesh scale and status wakeup fixes are merged after it. See [published previews](https://github.com/Zichao-xu/AXIS/releases).

## Now

- **Direction:** AXIS is the core and Xtrim the product, as WireGuard is to Tailscale ([D020](kb/decisions/D020-core-and-product.md)). Mesh, the client and packages still live here until they move. Moving code, pausing releases and changing the WinGet submission each wait for the owner.
- **Wire:** E047 (wire and kernel interface 247), one version, no downgrade ([D013](kb/decisions/D013-one-wire-version.md)).
- **Data paths:** kernel first on every platform through the shared `kcore` ([D009](kb/decisions/D009-linux-kernel-data-path.md)–[D012](kb/decisions/D012-shared-kernel-core.md)); userspace `axis-tun` is reference and the only fallback, always with a stated reason ([D016](kb/decisions/D016-no-silent-userspace.md)); Wintun on Windows.
- **Clients:** one C client and one native Mesh client for Linux (including OpenWrt), macOS and Windows; six ZIPs and Linux packages per release. [WinGet](../packages/README.md#windows) validates both archives and tests installation on x64 before submission. The [privacy notice](../PRIVACY.md) covers discovery. Catalog approval is separate ([D015](kb/decisions/D015-repository-boundaries.md)).
- **Mesh:** one format, managed format 7 ([D017](kb/decisions/D017-one-way-to-form-a-network.md)): up to 101 members, member relays, signed exits and gateway subnets. Status per item: [mesh/AUDIT.md](../mesh/AUDIT.md).
- **iOS:** provider and status transport in [platform/ios](../platform/ios/README.md); the app is built in Xtrim.
- **Size (principle 11):** within the [D014](kb/decisions/D014-size-budget.md) limits, checked by `make test`.

## Accepted on real devices

| Path | Result | Not yet |
|---|---|---|
| macOS kext ↔ OpenWrt | Kernel paths both ends on format 7, live hostnames (before the subnet field: recreate the network) | Reboot, long-duration use |
| OpenWrt kernel exit ↔ iPhone | Full-MTU probes, browsing through the exit | Cellular handover, sleep, sustained throughput |
| Windows x64 kernel ↔ public WAN | 270/270 across rekey ([E054](kb/experiments/E054-device-acceptance.md)) | Windows Mesh on the kernel path, ARM64 hardware |
| Field admission | Small samples on a few network pairs ([audit](../mesh/AUDIT.md)) | Any general traversal rate |

## Open, in order

0. **Live peers in the engine ([D020](kb/decisions/D020-core-and-product.md), branch `core-control-interface`, not merged):** Mesh drives the ordinary `axis-tun` as a separate program over `set=1`; both data paths pass on Linux ([E056](kb/experiments/E056-live-peers.md)). Before merging:
   - TCP with four streams is about 3–4% slower on the x86-64 host.
   - Windows and macOS were built only. Run live peers on both, then OpenWrt.
1. **Kernel exit in networks of three or more ([D016](kb/decisions/D016-no-silent-userspace.md)):** `kcore` owns sources by longest match across peers and Mesh keeps the kernel path. v27 and earlier on macOS dropped received packets of 285–572 bytes, lost their outer path once the exit's default routes were installed, and refused to select an exit again. v28 fixes all three, accepted on one Mac with an OpenWrt exit, kernel paths at both ends ([evidence](kb/experiments/macos-rx-sizes.md)). For that change `make test`, `interop.py`, the four `three.py` cases (Linux x86-64, userspace) and the macOS ARM64, Linux and Windows client builds and the kext build pass (macOS x86-64 not built). Still open: timeouts under heavy host load, handover with an exit, IPv6, duplicate prefixes, limits, missing driver.
2. **iPhone daily use:** cellular handover, sleep and wake, browsing latency and sustained throughput on the current Xtrim build.
3. **Windows:** Mesh on the kernel driver, live edits, exit DNS, ARM64 on hardware.
4. **E054 one-sided WAN setup failure:** still unexplained.
5. **Mesh:** [E055](kb/experiments/E055-format7-mesh-review.md) checked format 7 enrollment, signatures and route grants against the design (its one defect is fixed) and fuzzed the MQTT channel and STUN parser without findings. Still open before stable promotion: a review by another party, fuzzing of the authenticated parsers, more independent network pairs.
6. **Stable release:** promotion stays manual; none yet.
7. **One way to form a network ([D017](kb/decisions/D017-one-way-to-form-a-network.md)), device acceptance:** merged. `axis create`, `invite`, `join` enroll and install one boot service named `axis`; Linux host state goes through netlink (`core/include/axis/rtnl.h`, no iproute2/ip-full). Format 7 is the only format, with desktop exits, signed gateway subnets and outer sockets kept on the uplink; networks signed by earlier builds must be created again. An administrator edit after a delegated admission now clears the delegation (it is the checkpoint), covered in `three.py --managed-offline`. Lab host, userspace: `interop.py`, `three.py --managed/--managed-v6/--managed-offline/--exit`, `wan.py --invite-nat/--invite-remap/--invite-hints` 8 of 8; systemd containers without `ip`: create, invite, join, restart recovery, both ends on the kernel path. Not yet accepted: the kernel path with an exit (3 of 5 under heavy host load, when userspace also failed; repeat on an idle host), macOS and Windows on devices (services, exits, DNS), OpenWrt `axis gateway on` on hardware, signed subnets on iPhone, the package check scripts. Defaults are enough (D017, branch `auto-connect`): public discovery on (`internet off` opts out), on-link broadcast discovery, address exchange restarted while a member is unreachable; released without lab or device runs, port mapping still manual.
8. **Ported fixes, merged after v28:**
   - *Peer storage alignment* ([evidence](kb/experiments/peer-alignment.md)): one aligned allocation replaces two.
   - *Mesh at scale* ([evidence](../mesh/AUDIT.md#rerun-on-the-ported-branch)): bounded probe replies keep a relay path that the previous client lost after about 20 s, larger shared receive queues, WAN and 101-member labs on format 7. At 101 members every direction replied in all four runs, but two runs failed the zero-overflow check with 18 and 407 drops during setup on the creator's roster sync socket (24,859 in total before the port). Open: why the creator falls behind.
   - *Status thread wakeup* ([evidence](kb/experiments/status-wakeup.md)): leaving a data path no longer waits up to 500 ms.
   - Passed: `make test`; `interop.py` on macOS ARM64 and Linux x86-64; client builds for macOS ARM64, Linux and Windows (both CPUs), the kext, the Linux ARM64 driver and the iOS flow; the four three-member cases on Linux x86-64 userspace and ARM64 kernel paths; all 28 WAN cases on Linux x86-64 userspace. Not run: Windows, iPhone, OpenWrt and macOS tunnels on devices, macOS x86-64 build, WAN and scale cases on kernel paths.
9. **Stale test:** `core/tests/hybrid.sh` calls `axis pq-import`, which the C client no longer has. `core/tests/status.py` works when given `axis-tun`.

## Merging and releases

`gate` (`.github/gate.py`) sums up every check on a commit; merge only when it succeeds. Merging code to `main` publishes the next preview. A release job that never got a runner needs a rerun. Until WinGet accepts the [first listing](https://github.com/microsoft/winget-pkgs/pull/512185), the final `winget / submit` job fails by design and the release itself is complete.

## Branches and worktrees

D017 work is merged; `d017-one-way` and `d017-format7-only` can be deleted after the next item is settled. The shared checkout's local `d017-format7-only` carries unpushed commits that also live on `codex/e047-lane-requeue`. `codex/e047-peer-alignment` and `codex/format7-labs` are superseded by the merged `codex/port-measured-fixes`. The `codex/e047-lane-*` branches stay out: they regressed latency. From `exp/cookie-gate` only the status wakeup was taken; its cookie rule conflicts with the one on `main`. Unmerged and stale: `codex/pq-auth` (18 commits, 2026-12-17), `codex/custhub-axis-pilot` (3), `bench` (1). Worktrees for `conf`, `kmod` and `winkm` hold no unmerged commits and can be removed.
