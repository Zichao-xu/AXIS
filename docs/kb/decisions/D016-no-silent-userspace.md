# D016 — No silent way out of the kernel path

Status: accepted by the owner (2026-12-20), with its size allowance ([D014](D014-size-budget.md)).

## Decision

- **Kernel gaps are defects.** With `DataPath = auto` a session may still run in userspace, but only through `leave_kernel` in `core/tools/conf.h`, with a reason from its single list `user_reason_name`. Every reason except `configured` is a kernel gap to close, not a fallback to keep.
- **Every userspace start says why.** The start line reads `userspace data path (<reason>)` on every platform. A controller names its reason in the profile (`DataPath = userspace REASON`); an unknown name stops the engine.
- **New reasons need the owner.** A change that adds a reason, or widens one, comes with evidence and a decision record first.
- **Checked by `make test`.** `core/tests/datapath.py` rejects any other code that sets `PATH_USER` and any Mesh reason missing from the list. `core/tests/test_path.c` keeps typical networks (two members, three members, site-to-site, one exit with two members) on the kernel path and pins each known gap to its reason. When a gap closes, that test fails until the gap is removed here and there. On the Linux kernel path, `platform/linux/kmod/test/midfail.sh` checks the line when the path stops mid-session.
- **Acceptance reads the start line.** A device result names the data path the session reported, not the one expected.

## Known gaps

| Reason | Where | Cause |
|---|---|---|
| `prefix-limit`, `peer-limit` | core, Mesh | Above `AXIS_KIF_AIPS` prefixes per peer or `AXIS_KIF_PEERS` members. |
| `no-driver` | core, Mesh | The kernel path did not open, or stopped mid-session after `kernel data path stopped: <cause>`. A missing or unsigned driver is a distribution gap. |

Closed: IPv6 prefixes and endpoints (`ipv6-prefix`, `ipv6-endpoint`, 2026-12-26). Kernel interface 248 carries both families through one endpoint form and one address lookup in `kcore` ([E057](../experiments/E057-kernel-ipv6.md)). An older driver rejects the new service, which then reports `no-driver`: install driver and engine from one build.

Closed: an exact duplicate prefix (`prefix-duplicate`, 2026-12-26). The service now gives the kernel each peer's prefixes from the userspace table, where the later configuration already wins, so the kernel never holds a duplicate.

Closed earlier: overlapping prefixes and an exit in a network of three or more (`prefix-overlap`, `exit-gateway`, 2026-12-20). `kcore` now checks an inner source by longest match across every peer, as spec §8 requires; a peer's own /32 needs no scan. Host cost per 64-byte packet with all traffic from the exit: 80 → 95 ns at 3 peers, 245 → 404 ns at 100; at 1,400 bytes 446 → 449 ns and 581 → 769 ns. Member traffic is unchanged (about 320 ns at 100 peers).
