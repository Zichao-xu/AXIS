# Experiments

Records are evidence, not rules. Each keeps the conclusion of its day, including negative ones. For the current rule, start at [decisions](../decisions/README.md#where-the-current-rule-is).

**Outcome.** *Adopted*: a decision or the code took it up. *Not adopted*: tested and left out. *Measurement*: informs, changes nothing by itself.

**Where.** *Bench*: a program on one machine, no tunnel. *Lab*: virtual machines, containers, namespaces or loopback. *Devices*: separate physical machines. A device run is not acceptance; that is recorded only in the [handoff](../../HANDOFF.md#earlier-device-acceptance).

## Foundations

| Record | Outcome | Where |
|---|---|---|
| [E001](E001-mac-m3pro-crypto-bench.md) Cipher and KEM speed, Apple M3 Pro | Measurement for [D001](../decisions/D001-aes256gcm-first-version.md) | Bench |
| [E002](E002-op-mt7988-crypto-bench.md) The same on a router | Measurement for D001 | Bench |
| [E003, E004](E003-E004-tunnel-throughput.md) WireGuard and ESP throughput | Measurement for D001 | Lab |
| [E005](E005-aead-without-crypto-extensions.md) AES without hardware support | Measurement, known cost of D001 | Bench |
| [E006](E006-path-mtu-probe.md) Path MTU of one home line | Measurement, one sample | Devices |
| [E007](E007-dataplane-pipeline-bench.md) Cost per packet in a pipeline | Measurement | Bench |
| [E008](E008-eip197-probe-op.md) Router crypto engine | Not adopted ([D002](../decisions/D002-no-soc-crypto-engine-dependency.md)): no request completed | Bench |
| [E009](E009-direct-call-aes-gcm.md) AES-GCM called directly | Measurement | Bench |
| [E010](E010-x86-zen4-aesni-vaes.md) Cipher speed, Zen 4 | Measurement | Bench |
| [E011](E011-static-key-tunnel-mac-op.md) First tunnel and segmentation offload | Offload adopted; static keys were a test only | Devices |
| [E012](E012-multicore-structures.md) Multicore structures | Adopted in [D006](../decisions/D006-per-lane-counters.md), [D007](../decisions/D007-adaptive-data-plane.md) | Lab |
| [E013](E013-handshake-v1.md) Handshake v1 | Replaced by [D005](../decisions/D005-handshake-organization-proposal.md) | Devices |
| [E014](E014-handshake-d005.md) Three-message handshake | Adopted in D005; primitives since replaced ([D013](../decisions/D013-one-wire-version.md)) | Devices |
| [E015](E015-per-stage-cost.md) Cost per stage | Measurement | Lab, devices |
| [E016](E016-tun-uso.md) UDP segmentation offload | Adopted in the engine | Lab, devices |
| [E017](E017-wireguard-op.md) Speed against WireGuard on a router | Measurement of v0.1.3 | Devices |
| [E018](E018-cpu-vs-wireguard.md) CPU against WireGuard | Measurement of v0.1.3 | Devices |
| [E019](E019-path-set.md) Path set and fast recovery | Adopted in [D008](../decisions/D008-path-set-proposal.md) | Lab |
| [E020](E020-windows-receive-profile.md) Windows receive profile | Measurement; holding ACKs was reverted | Devices |

## Recovery and privacy studies

These compare alternatives with wire v3 and D008. D008 stayed. The parts that became E047 are marked.

| Record | Outcome | Where |
|---|---|---|
| [E021](E021-v3-privacy.md) What a v3 endpoint reveals | Measurement | Lab |
| [E022](E022-silent-recovery.md) Silent recovery | Not adopted | Lab |
| [E023](E023-standalone.md) Restart recovery without replies | Not adopted | Lab |
| [E024](E024-minimal.md) Restart from an address | Not adopted | Lab |
| [E025](E025-mobility.md) Restart with an obsolete endpoint | Not adopted | Lab |
| [E026](E026-nat.md) NAT rebinding | Not adopted; the endpoint defects it met were repaired | Lab |
| [E027](E027-deadline.md) Silent recovery against D008 | Not adopted; checks the E026 repairs | Lab |
| [E028](E028-feedback.md) Feedback during one-way traffic | Not adopted | Lab |
| [E029](E029-recovery.md) Authenticated recovery requests | Not adopted | Lab |
| [E030](E030-ticket.md) One-use recovery credentials | Not adopted | Lab |
| [E031](E031-path-proof.md) Return path proof in the first flight | Not adopted | Lab |
| [E032](E032-boundary.md) Boundary of the recovery search | Not adopted; investigation closed | Lab |
| [E033](E033-admission.md) Pair proof before the first reply | Adopted later, in E047 §5 | Lab |
| [E034](E034-private-lookup.md) Pair lookup without a fixed identifier | Variant C adopted later, in E047 §5 | Lab |
| [E035](E035-scale.md) Private lookup under load | Measurement: cost grows with the number of peers | Lab |
| [E036](E036-private-identification.md) Sublinear identification | Not adopted; literature survey | — |
| [E037](E037-biscuit.md) Peer slot sealed in the receipt | Adopted later, in E047 §6 | Lab |
| [E038](E038-predict.md) Predicting a returning initiator | Not adopted | Lab |
| [E039](E039-footprint.md) Size of E033, E034 and E037 together | Measurement; the limit was raised later in [D014](../decisions/D014-size-budget.md) | Lab |
| [E040](E040-visibility.md) What an observer sees during setup | Measurement | Lab |
| [E041](E041-fields.md) HELLO length and field positions | Not adopted | Lab |
| [E042](E042-metadata.md) What survives a key change | Not adopted: identity stays out of HELLO | Lab |
| [E043](E043-budget.md) First-flight information budget | Not adopted | Lab |
| [E044](E044-slack.md) Recovery with a latency allowance | Not adopted | Lab |
| [E045](E045-flights.md) Message count and early retries | Not adopted | Lab |

## E047 and after

E046 to E053 say "hold", "isolated" or "keep out of production". That was true when written; [D013](../decisions/D013-one-wire-version.md) adopted E047 afterwards.

| Record | Outcome | Where |
|---|---|---|
| [E046, E047, E048, E049](E046-continuity.md) Passive metadata candidates | E047 adopted in D013, with the E046 changes it builds on. E048 and E049 not adopted | Lab |
| [E050](E050-e047-review.md) E047 review | Internal review; no external reviewer | Lab, devices |
| [E051](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/e047-compat.sh) Version mismatch check | Adopted in D013; a script, no separate record | Lab |
| [E052](E052-e047-acceptance.md) E047 size and trials | Adopted in D013, D014 | Lab, devices |
| [E053](E053-openwrt-kernel.md) OpenWrt kernel | Adopted in D013 | Devices |
| [E054](E054-device-acceptance.md) Windows and public network | Adopted in D013. One-sided setup failure unexplained | Devices |
| [E055](E055-format7-mesh-review.md) Mesh format 7 review | Defect fixed. The code now lives in Xtrim | Lab |
| [E056](E056-live-peers.md) Live peers | Adopted in [D020](../decisions/D020-core-and-product.md) | Lab, devices |
| [E057](E057-kernel-ipv6.md) IPv6 in the kernel | Adopted ([D016](../decisions/D016-no-silent-userspace.md)). macOS and OpenWrt not covered | Lab, devices |
| [E058](E058-license-packaging.md) License checks and SDK notices | [D021](../decisions/D021-licensing.md) | Bench |
| [E059](E059-license-layout.md) File licenses | [D022](../decisions/D022-license-scope.md) | Bench |
| [Event queue overrun](event-overrun.md) | Fix adopted | Lab |
| [macOS receive lengths](macos-rx-sizes.md) | Fix adopted | Devices |
| [Peer storage alignment](peer-alignment.md) | Fix adopted | Lab |
| [Resequencing across a rekey](reseq-rekey.md) | Fix adopted | Lab |
| [Status thread wakeup](status-wakeup.md) | Fix adopted | Lab |
| [Engine boundary](foundation.md) | [D023](../decisions/D023-foundation.md) | Bench |
