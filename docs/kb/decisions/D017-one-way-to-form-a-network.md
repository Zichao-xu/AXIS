# D017 — One way to form a network

Status: accepted by the owner (2026-12-20) and merged. Accepted on Linux in lab containers; not yet on macOS, Windows or OpenWrt devices. The netlink change has a size allowance in [D014](D014-size-budget.md).

## Decision

- **Managed Mesh, format 7, is the only network format.** `axis create` and `axis invite` on the creating device and `axis join` on each new device, the same on Linux (including OpenWrt), macOS and Windows; Xtrim on iPhone redeems the same ticket.
- **No compatibility layers (owner, 2026-12-20).** AXIS has no deployments to protect: where old and new conflict, the old goes. Removed: formats 4, 5 and 6, the dedicated hub (`hub`, `hub-init`, hub cards), LAN groups and beacons (`--lan`), direct map signing (`init` cards, `sign`, `enroll`), `--seed`, `--assist`, `--via`, `--subnet`, `--exit-node`, `--watch`, `--relay-only`, `axis link` and `axis connect --exit-v4`, the OpenWrt `gateway card|group|enable`, the `axis mesh up/join` aliases and the per-user Windows home. Standalone core profiles (`axis up -f`, `init`, `pair`, `peer add`) stay: they are the core's host interface, not a Mesh entry point.
- **Format 7 carries what only the old paths had (2026-12-20):**
  - *Desktop exits.* The administrator signs the exit role (`axis mesh set-exit`). A device opts in with `axis exit MEMBER_IP|off`, kept in its private home; a roster cannot set it. The exit's two IPv4 halves join its allowed prefixes, so `kcore` and the userspace engine keep every other owner by longest match (spec §7.6, commit ee23b7a); the default routes and system DNS follow the exit pair's first DNS answer.
  - *Gateway subnets.* The administrator signs one private subnet per member (`axis mesh set-subnet`), a new roster field. Every member accepts that member as its source and routes it unless it overlaps an attached network. On OpenWrt, `axis gateway on` opens forwarding for the router's signed roles.
  - *Public discovery on by default (owner, 2026-12-20).* Cross-network discovery (public STUN, encrypted address exchange over public MQTT) needs no per-device step. `axis mesh internet off` remains as a local opt-out (a `no-internet` home file); basic use never needs it. The documentation states what the providers see; `AXIS_INVITE_STUN` and `AXIS_HINT_MQTT` replace or, when empty, disable each list.
  - *Defaults are enough, options stay (owner, 2026-12-20).* `create`, `invite` and `join` must connect on any network without further steps; advanced options remain as overrides. Added: an authenticated on-link broadcast (`AXL1`, same tag as `AXQ6`) when a member has no direct path, so members on one LAN find each other even offline; the encrypted address exchange restarts at most once a minute while a member is unreachable. A default relay for members with a public IPv4 source was withdrawn: a relaying member never uses another member's relay, so blocked direct paths between two such members had no fallback (release pipeline, `three.py --managed`). Released without new lab cases at the owner's request. Port mapping still needs `--mapping` or `allow-mapping` (no default gateway detection yet).
  - *Outer route protection, once in Mesh.* While an exit is chosen, Mesh keeps its own outer IPv4 sockets on the uplink found before the default routes, with one socket option per platform at the I/O boundary. This replaces the per-platform endpoint pins (`linux_exit.h`, `lan.c` on macOS, `win_control.h`), which could not follow automatic paths. ICE is off while an exit is chosen.
- **Nothing in the core changes.** E047, its handshake, authentication, replay protection and denial-of-service defenses stay as they are. The engine's edit rule (`core/tools/edit.h`) now lets only an exit's two halves contain other prefixes and keeps the table editable after the exit, because format 7 pairs arrive later.

## Why

There were about six ways to form a network, each with its own steps and limits. The managed path already covers admission, one-use invitations, delegated redemption with the administrator offline and signed roster updates. Removing the alternatives makes the system smaller instead of adding a wrapper on top of all of them.

## Consequences

- Rosters signed before the subnet field cannot be read: existing format 7 networks, including those on the acceptance devices, must be created again.
- The WAN and 101-member labs now use invitations, live roster sync and member relays. See the [audit](../../../mesh/AUDIT.md#format-7-lab) for coverage and differences from the retired hub tests.
- A change of uplink while an exit is chosen needs a restart.

## Requirements for the flow

- Runs unattended: installed as a system service that starts at boot and returns the terminal. Logs go to the system log; live state is read on demand (`axis status`, the dashboard).
- Recovers on its own: path recovery stays in Mesh; the system supervisor restarts the process. No separate watchdog.
- Stays on the kernel path; any userspace start goes through [D016](D016-no-silent-userspace.md) with its reason.
- Adds no runtime dependency. Linux host state goes through netlink (`core/include/axis/rtnl.h`), not iproute2.
- Platform code is limited to registering the service and host network I/O, within the size limits of [D014](D014-size-budget.md).

## Open, for later owner decisions

- Whether members replace the public STUN and MQTT services as the default observers and rendezvous.
- Signed subnets on iPhone (Xtrim routes members and the exit only).
