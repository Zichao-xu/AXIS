# AXIS

AXIS is a secure connection core. **The connection is the invariant; the machine and the path are variables.** A session keeps its shape and guarantees whatever the hardware, the network path, or the next broken cryptographic assumption.

Before changing anything, read [the handoff](docs/HANDOFF.md) (where things stand), [the principles](docs/PRINCIPLES.md) (what must hold) and [the specification](docs/spec/axis-e047.md). Flag mismatches between specification, code and vectors before changing behavior.

- Hold the principles. Do not trade one away to ship a feature, widen platform support, or pass a benchmark. If a change needs an exception, bring the evidence and the principle it bends to the owner first.
- Explore alternatives in isolated experiments. Adopt a new mechanism, platform path or constant only with a measurement or proof that the current design falls short.
- The core owns session identity across paths: authentication, replay protection, denial-of-service defenses and endpoint changes. Membership, addressing, path discovery, relays and user interfaces live in Xtrim, the product built on this core ([D020](docs/kb/decisions/D020-core-and-product.md)). Ask of any addition: do two devices with known addresses still need it? If not, it belongs there.
- Kernel first, logic once: protocol logic once, the data path once per side (kernel `kcore`, userspace core), platform differences only at the I/O boundary. Stay within the size limits of principle 11. Moving or compressing code to hide complexity is not a reduction.
- Never leave the kernel path silently. A kernel gap is a defect, not a fallback: userspace only through `leave_kernel` with a listed reason, and a new reason needs an owner decision first ([D016](docs/kb/decisions/D016-no-silent-userspace.md)).
- Check `git status --short --branch` first. Use a separate branch and worktree for simultaneous edits.
- Run `make test`. For peer or path changes, also verify real traffic through the affected transitions.
- Keep experimental code out of other projects' production builds until the handoff records acceptance on real devices.
- When you finish or pass work on, **rewrite** the handoff to the current state instead of adding an entry. Record each owner decision in [decisions](docs/kb/decisions/) and put evidence in an experiment. `make test` checks the handoff size and document links.
- Follow [the licensing decision](docs/kb/decisions/D021-licensing.md) and [license scope](LICENSING.md). New AXIS software uses AGPL-3.0-only. Keep prior grants and third-party notices. Before editing a historical dual-license file, distinguish new work from the original grant in its header and any module metadata. Never ship the incompatible Linux binary module.
- The repository `Zichao-xu/AXIS` is public. No host names, addresses, ports or machine names of real deployments; use placeholders. Write public text in concise English.
