# AXIS handoff

## Product direction

Build a mesh VPN with the onboarding and connectivity expected of Tailscale, using AXIS for encrypted transport. A device joins, receives a stable private address, and can reach authorized peers. The node client will establish direct paths where available and use relays when needed.

## Current milestone

Support adding, updating, and revoking peers at runtime. Keep sessions for unaffected peers alive. Start at the boundary between `axis-tun` and the device API. Define how allowed prefixes move when a peer changes or is removed, then use that boundary to apply a peer map from the coordination service.

At baseline `6c9d1c0`, `axis-tun` configures peers at startup, and the public device API exposes `axis_device_add_peer` without update or removal operations. The milestone is ready for implementation. Discovery and relay work follow it.

## Acceptance

With three nodes, maintain traffic between two established peers while adding a third. Change the third node's allowed prefixes and verify the new routes take effect. Revoke that peer and verify its traffic and routes are removed while the established pair keeps passing traffic.

For each handoff, update this page with the current branch or commit, the scenarios actually verified, and the next unfinished step.
