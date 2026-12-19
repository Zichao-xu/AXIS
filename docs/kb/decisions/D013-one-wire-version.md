# D013 — One wire version; E047 is current

Status: accepted by the owner (2026-12-17 to 2026-12-19). E047 is integrated and released as prereleases; field acceptance continues (see the [handoff](../../HANDOFF.md)).

## Decision

- Run one wire version at a time. No backward interoperability, negotiation or automatic downgrade. Upgrade peers, services and drivers together. A mismatched kernel interface version is rejected at `SET_DEV` before bind (E051, [compatibility check](../../../lab/privacy/e047-compat.sh)).
- The current wire is **E047** (wire 247, kernel interface 247). It replaced v3 after the passive metadata comparison ([E046–E049](../experiments/E046-continuity.md)), review ([E050](../experiments/E050-e047-review.md)), device and size checks ([E052](../experiments/E052-e047-acceptance.md), [E053](../experiments/E053-openwrt-kernel.md), [E054](../experiments/E054-device-acceptance.md)).
- v3 (2026-12-17) revised principle 3: enrollment and transport both depend on ML-KEM-768. The accepted trade-off is stated in [principle 3](../../PRINCIPLES.md).
- Release numbers (v1, v2, …), AXIS Core SDK tags and Mesh enrollment formats are independent of the wire version.

## Specification

The current protocol is [E047](../../spec/axis-e047.md), which inherits identities and trust from [v3](../../spec/axis-v3.md) and sections 7–9 from [v2](../../spec/axis-v2.md) as amended by v3. Consolidating these into one document is open work.

## Not decided here

Fixed HELLO length and public offsets remain visible. Full-flow unlinkability is not claimed.
