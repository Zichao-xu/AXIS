# Decisions

Each record is kept as written, so older ones describe the system of their day. This page says which still hold.

## Where the current rule is

| Question | Authority | Reason and evidence |
|---|---|---|
| Wire version and format | [E047 specification](../../spec/axis-e047.md) | [D013](D013-one-wire-version.md) |
| When a session may leave the kernel | [D016](D016-no-silent-userspace.md), list in `core/tools/conf.h` | [E057](../experiments/E057-kernel-ipv6.md) |
| What AXIS publishes (source only) | [D020](D020-core-and-product.md) | — |
| What must hold | [Principles](../../PRINCIPLES.md) | — |
| Size limits | [D014](D014-size-budget.md), last entry per column | [E052](../experiments/E052-e047-acceptance.md) |
| What has run on real devices | [Handoff](../../HANDOFF.md#earlier-device-acceptance) | [Experiments](../experiments/README.md) |

## All decisions

**Current**: holds as written. **Partly replaced**: read the note first. **Replaced**: history only.

| Record | State | Note | Evidence |
|---|---|---|---|
| [D001](D001-aes256gcm-first-version.md) AES-256-GCM | Current | Hardware offload dropped by D002 | [E001](../experiments/E001-mac-m3pro-crypto-bench.md), [E002](../experiments/E002-op-mt7988-crypto-bench.md), [E004](../experiments/E003-E004-tunnel-throughput.md), [E005](../experiments/E005-aead-without-crypto-extensions.md) |
| [D002](D002-no-soc-crypto-engine-dependency.md) No SoC crypto engine | Current | | [E008](../experiments/E008-eip197-probe-op.md) |
| [D003](D003-handshake-v1.md) Handshake v1 | Replaced | Message flow by D005, X25519 and optional PSK by D013 | [E013](../experiments/E013-handshake-v1.md) |
| [D004](D004-core-protocol-structure.md) Core structure v1 | Partly replaced | The consistency rules remain. Messages, sizes, cookies and timers are in the E047 specification | [E014](../experiments/E014-handshake-d005.md) |
| [D005](D005-handshake-organization-proposal.md) Three messages, KEM first | Partly replaced | The flow and the stateless responder remain. Primitives, sizes and admission by D013 | [E014](../experiments/E014-handshake-d005.md) |
| [D006](D006-per-lane-counters.md) Counters per lane | Current | | [E012](../experiments/E012-multicore-structures.md) |
| [D007](D007-adaptive-data-plane.md) Adaptive data plane | Current | Userspace only; the kernel has its own (D009–D012) | [E012](../experiments/E012-multicore-structures.md) |
| [D008](D008-path-set-proposal.md) Path set and recovery | Current | Its open size question is settled in D014 | [E019](../experiments/E019-path-set.md), alternatives in [E021–E045](../experiments/README.md#recovery-and-privacy-studies) |
| [D009](D009-linux-kernel-data-path.md) Linux kernel path | Current | Now the main line; leaving it is governed by D016 | In the record, [E053](../experiments/E053-openwrt-kernel.md) |
| [D010](D010-windows-kernel-data-path.md) Windows kernel path | Current | As D009 | [E020](../experiments/E020-windows-receive-profile.md), [E054](../experiments/E054-device-acceptance.md) |
| [D011](D011-kernel-control-interface.md) Kernel control interface | Current | Interface number: E047 specification §9 | In the record |
| [D012](D012-shared-kernel-core.md) One kernel core | Current | Device results: handoff | In the record |
| [D013](D013-one-wire-version.md) One wire version | Current | | [E046–E049](../experiments/E046-continuity.md), [E050](../experiments/E050-e047-review.md), [E052](../experiments/E052-e047-acceptance.md)–[E054](../experiments/E054-device-acceptance.md) |
| [D014](D014-size-budget.md) Size budget | Current | | [E052](../experiments/E052-e047-acceptance.md) |
| [D015](D015-repository-boundaries.md) Repository boundaries | Replaced | By D020 | — |
| [D016](D016-no-silent-userspace.md) No silent userspace | Current | | [E057](../experiments/E057-kernel-ipv6.md) |
| [D017](D017-one-way-to-form-a-network.md) One way to form a network | Current | The code lives in Xtrim since D020 | [E055](../experiments/E055-format7-mesh-review.md) |
| D018 | Never adopted | A proposal for the first connection, not merged; the number stays unused | — |
| [D019](D019-brand-mark.md) Brand mark | Current | | — |
| [D020](D020-core-and-product.md) Core and product | Current | | [E056](../experiments/E056-live-peers.md) |
| [D021](D021-licensing.md) Earlier AGPL edition | Replaced | By D022 for this edition | [E058](../experiments/E058-license-packaging.md) |
| [D022](D022-license-scope.md) File licenses | Current | [Scope](../../../LICENSING.md) | [E059](../experiments/E059-license-layout.md) |
| [D023](D023-foundation.md) Connection engine | Current | Refines D020 | [Checks](../experiments/foundation.md) |
