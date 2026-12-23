# D020 — AXIS is the core, Xtrim is the product

Status: accepted by the owner (2026-12-23 and 2026-12-24). It replaces [D015](D015-repository-boundaries.md) step by step: until a part has moved, D015 describes where it lives.

## Decision

- **Roles.** AXIS is to Xtrim what WireGuard is to Tailscale. AXIS holds the protocol, the engine and the kernel and userspace data paths. Xtrim holds everything a person or a network needs around it: Mesh, the terminal client, apps, installation of services and drivers, packages and updates. Xtrim pins an AXIS revision and can update it separately.
- **Names.** Today's `axis` program (client and Mesh) becomes `xtrim`. The engine `axis-tun` becomes `axis`. The current Mac app becomes Xtrim Pro and receives serious fixes only.
- **One live interface.** A controller adds, replaces and removes peers through `set=1` on the status socket, as WireGuard's userspace interface does, with the same behavior on both data paths. The engine has no Mesh build flag. The controller is an ordinary client, and Mesh runs the released engine as a separate program.
- **Archive size.** Two programs each carry the shared core, so the Linux Mesh archive limit rises from 350 kB to 500 kB (owner, 2026-12-24). `mesh/package.sh` checks it.
- **Lifetime.** `axis-tun -f -` reads the interface from standard input and ends when that input closes. This one rule replaces a parent watcher per system.
- **No migration.** Existing devices form their network once more after the split. No compatibility code.
- **Data path on a Mac.** The ordinary Mac app uses userspace, because the kernel extension needs reduced system security. Xtrim Pro keeps the kernel driver. AXIS itself stays kernel first; Xtrim states the choice as `configured` ([D016](D016-no-silent-userspace.md)).

## Order

1. The engine interface and separate programs (this change).
2. Move Mesh, the client, packages and updates to Xtrim, then rename the programs.

Moving code, pausing automatic releases and changing the WinGet submission each need the owner's word first.
