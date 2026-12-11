# AXIS

AXIS is the encrypted transport for a post-quantum AES mesh VPN. Keep the protocol core small enough for one person to read end to end. See [design principles](docs/PRINCIPLES.md) and the [protocol specification](docs/spec/axis-v1.md).

- Keep identity, enrollment, authorization, and address assignment in the coordination service. The node client applies peer configuration and chooses paths. Relays forward ciphertext. Keep these concerns outside the protocol core.
- Check `git status --short --branch` and read [the handoff](docs/HANDOFF.md) before changing code. Use separate branches and worktrees for simultaneous edits. Record the branch or commit, verification results, and remaining work in the handoff when you finish a milestone or pass it on.
- Run `make -C core test` for core changes. For peer or path changes, also verify actual traffic between nodes through the affected transitions.
- Develop in `Zichao-xu/AXIS`. Treat `Zichao-xu/AXIS-core` as a separately reviewed public source snapshot. Write public-facing text in concise English.
