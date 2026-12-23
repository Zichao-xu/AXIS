# D015 — What lives in this repository

Status: accepted by the owner (2026-12-17 to 2026-12-19). Being replaced by [D020](D020-core-and-product.md); it holds for every part that has not moved yet.

## Decision

- **One checkout.** The terminal client ([app](../../../app/README.md)), [Mesh](../../../mesh/README.md) and [distribution](../../../packages/README.md) are developed here. Earlier histories stay on the local archive branches `codex/archive-mesh` and `codex/archive-packages`.
- **One C client.** The terminal, action menu, link flow and engine updater are C. Go was retired from the release pipeline.
- **Relays are members.** The optional DERP transport was removed. A member opts in to relay with `--share-relay`. No implicit third-party endpoint is used; an owner-run gateway or TURN service needs explicit local policy.
- **Xtrim owns the iOS app.** The Flutter app, host bridge, signing, export and iPhone CI live in Xtrim. AXIS keeps the packet tunnel provider and status transport in [platform/ios](../../../platform/ios/README.md) and does not build an IPA. Xtrim pins an AXIS revision.
- **Releases.** Code pushes to `main` publish numbered prereleases and signed package feeds. Documentation-only changes skip publication. Stable promotion is manual. Submit WinGet updates automatically after publication. macOS distribution requires `brew install axis` on a fresh Homebrew installation without prior tap setup.
- **Public documents are stable.** Entry documents describe what AXIS is and how to use it. Versions and compatibility live in the specification and release notes, progress in [mesh/AUDIT.md](../../../mesh/AUDIT.md) and the [handoff](../../HANDOFF.md), measurements in [experiments](../experiments/).
