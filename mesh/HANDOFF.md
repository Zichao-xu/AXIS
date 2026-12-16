# Mesh handoff

Current work is tracked in the [AXIS handoff](../docs/HANDOFF.md). The notes below describe the earlier standalone repository.

## AXIS v3 and Mesh format 4 · 2026-12-17 · codex/native-mesh

Build with managed AXIS a3c91a6. The previous preview is incompatible.
Upgrade members and hub together. Use fresh private homes, exchange
new signed cards and issue a new network. The CLI flow is unchanged.
SHA3-256 node IDs replace curve keys. ML-DSA-44 signs enrollment and
login. ML-KEM-768 protects provisioning and ephemeral handshake secrets.
A complete break of ML-KEM can compromise both layers. The offline
administrator can still impersonate members.

Both static Linux archives built and passed checksum verification
(194604 bytes arm64, 172841 bytes amd64). The package build used
AXIS_ASM_NOTICES pointing to the previous package's assembly notices
because the online license fetch failed. No assembly change.

Linux arm64 VM checks passed all 17 member envelopes plus hub, eight LAN
checks, and seven WAN cases across v3 builds (base, dual, v6, reverse,
remap, reflexive, roam). One initial remap run observed an unexpected
handshake timestamp change. Seven later runs passed with the same
assertion. The cause is unconfirmed. The final archive passed enrollment,
LAN, remap, reverse, and IPv6 underlay with both inner families and
restart. No native x86-64, physical network, router or public Internet
acceptance. No feed or deployment change.

The [previous checkout](https://github.com/Zichao-xu/AXIS-mesh/tree/2e8cfc9)
preserves Python history, reference code, guides and older lab evidence.

## Native-only runtime · codex/native-mesh

The local codex/archive-python branch points to 2e8cfc9. Build inputs and
runtime no longer include the Python client or unused reference trees.
The lab runs the supplied executable directly. Three unit checks, enrollment
with 17 members and hub, eight LAN checks and reverse relay passed in the
Linux arm64 VM with both the archive and the installed Debian build.
The checklist remains at 20/48. Field and router acceptance are pending.
