# D017 — One way to form a network

Status: accepted by the owner (2026-12-20). Implemented on branch `d017-one-way`; accepted on Linux in lab containers, not yet on macOS, Windows or OpenWrt devices. The netlink change has a size allowance in [D014](D014-size-budget.md).

## Decision

- **Managed Mesh, format 7, is the only way to form a new network.** The target flow is `axis create` and `axis invite` on the creating device and `axis join` on each new device, the same on Linux (including OpenWrt), macOS and Windows; Xtrim on iPhone redeems the same ticket.
- **The other entry points stop forming new networks:** `axis link` (SSH to OpenWrt), direct maps signed by hand, LAN groups, and the `internet on|off` subcommand. Existing format 4 and 5 networks keep working for compatibility only; no new work goes into them.
- **Nothing in the core changes.** E047, its handshake, authentication, replay protection and denial-of-service defenses stay as they are. The flow lives in Mesh and the client.

- **No compatibility layers (owner, 2026-12-20).** AXIS has no deployments to protect: where old and new conflict, the old goes. Removed with this change: the `axis mesh up` and `axis mesh join` aliases (`axis join` now means enrollment) and the per-user Windows home. Formats 4, 5 and 6, the hub, LAN groups, direct maps and `link` go once format 7 carries what only they provide today: desktop exits and routes to a gateway's subnet.

## Why

There are about six ways to form a network today, each with its own steps and limits. The managed path already covers admission, one-use invitations, delegated redemption with the administrator offline and signed roster updates. Removing the alternatives makes the system smaller instead of adding a wrapper on top of all of them.

## Requirements for the flow

- Runs unattended: installed as a system service that starts at boot and returns the terminal. Logs go to the system log; live state is read on demand (`axis status`, the dashboard).
- Recovers on its own: path recovery stays in Mesh; the system supervisor restarts the process. No separate watchdog.
- Stays on the kernel path; any userspace start goes through [D016](D016-no-silent-userspace.md) with its reason.
- Adds no runtime dependency. The Linux `ip-full`/`iproute2` dependency comes from shelling out to `ip` (`ip link add … type axis` in `core/tools/kmode.h`, addresses and routes in `core/tools/axis-tun.c`, exit routes in `mesh/native/linux_exit.h`) and is removed: `core/tools/rtnl.h` sets them through netlink.
- Platform code is limited to registering the service and host network I/O, within the size limits of [D014](D014-size-budget.md).

## Open, for later owner decisions

- How consent to public discovery services (STUN, MQTT) is given once instead of per device, and whether members replace them as the default observers and rendezvous.
- When the retired entry points are removed from the code, and how existing format 4 and 5 networks migrate.
