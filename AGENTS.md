# AXIS

AXIS is a secure connection core. **The connection is the invariant; the machine and the path are variables.** A session keeps its shape and guarantees whatever the hardware, the network path, or the next broken cryptographic assumption. Read [the principles](docs/PRINCIPLES.md) and [the protocol specification](docs/spec/axis-v2.md) before changing anything.

- Hold the principles. Do not trade one away to ship a feature, widen platform support, or make a benchmark pass. If a change needs an exception, write the evidence and the principle it bends into the handoff and ask first.
- Decide by evidence. A new mechanism, platform path, or constant needs a measurement or proof that the current design fails without it.
- The core owns session identity across paths: authentication, replay protection, denial-of-service defenses, and endpoint changes. Membership, address assignment, path discovery, relays, and user interfaces live outside it ([Mesh](docs/mesh.md), [Platform](platform/README.md), [App](docs/app.md)).
- Kernel first, logic once. The data path runs in the kernel on every platform (D009-D012); the userspace data path in `axis-tun` is the reference and fallback. Protocol logic exists once, the data path once per side (kernel `kcore`, userspace core); platform differences stay at the I/O boundary (principle 9). Keep the code within the size budget (principle 11).
- Check `git status --short --branch` and read [the handoff](docs/HANDOFF.md) before changing code. Use separate branches and worktrees for simultaneous edits. Record the branch or commit, verification results, and remaining work in the handoff when you finish a milestone or pass it on.
- Run `make -C core test` for core changes. For peer or path changes, also verify actual traffic between nodes through the affected transitions.
- Keep experimental code out of production builds of other projects until the handoff records acceptance on real devices.
- Keep personal infrastructure out of the repository: no host names, public addresses, ports, or machine names of real deployments. Use placeholders.
- Develop in `Zichao-xu/AXIS`; the repository is public. Write public-facing text in concise English.
