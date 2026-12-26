# D020 — AXIS is the core, Xtrim is the product

Status: accepted by the owner (2026-12-23 and 2026-12-24), amended 2026-12-25: one program. It replaces [D015](D015-repository-boundaries.md).

## Decision

- **Roles.** AXIS is to Xtrim what WireGuard is to Tailscale. AXIS holds the protocol, the engine and the kernel and userspace data paths. Xtrim holds everything a person or a network needs around it: Mesh, the terminal client, apps, installation of services and drivers, packages and updates. Xtrim compiles a pinned AXIS commit into its one program, `xtrim`, and updates it as a whole.
- **Source distribution (owner, 2026-12-26).** AXIS builds and tests source in CI. Preserve existing releases, assets and tags through v31. Xtrim builds the Windows drivers and the optional Mac extension for Pro from the same commit as its engine. Neither product needs an AXIS release.
- **Loss repair (owner, 2026-12-26).** The experimental loss repair ([issue 19](https://github.com/Zichao-xu/AXIS/issues/19)) lives in Xtrim as a patch on the pinned commit, off by default, because it exceeds the core's size limits. An end uses it for a peer only after that peer has shown it has it too. [Results](https://github.com/Zichao-xu/Xtrim/blob/main/patches/README.md).
- **Names.** The `axis` client program becomes `xtrim`. The engine `axis-tun` is now `axis`; older records use its former name. The current Mac app becomes Xtrim Pro and receives serious fixes only.
- **One live interface.** A controller adds, replaces and removes peers through `set=1` on the status socket, as WireGuard's userspace interface does, with the same behavior on both data paths. The engine has no Mesh build flag. The controller is an ordinary client. Mesh runs the engine as a process of its own, `xtrim axis`, from the same file.
- **One program.** Client, Mesh and engine share one file and one copy of the core. Every app on a computer uses the installed `xtrim`; none carries its own. The Linux archive limit stays at 500 kB (`mesh/package.sh`).
- **Lifetime.** `axis -f -` reads the interface from standard input and ends when that input closes. This one rule replaces a parent watcher per system.
- **No migration.** Existing devices form their network once more after the split. No compatibility code.
- **Data path on a Mac.** The ordinary Mac app uses userspace, because the kernel extension needs reduced system security. Xtrim Pro keeps the kernel driver. AXIS itself stays kernel first; Xtrim states the choice as `configured` ([D016](D016-no-silent-userspace.md)).

## Order

1. The engine interface and separate programs: done.
2. Mesh, the client, packages, updates and the iOS adapter moved to Xtrim with their history: done. The hand-pairing commands of the client went with it, because the engine has its own.
3. The owner chose to switch both `main` branches at once (2026-12-24), before Xtrim publishes the client and package feeds. Xtrim published both the same day with new signing keys. The AXIS feeds stay at v29.
