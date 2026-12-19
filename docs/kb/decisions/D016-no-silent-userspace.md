# D016 — No silent way out of the kernel path

Status: rule accepted by the owner (2026-12-20). The size allowance for it is pending ([D014](D014-size-budget.md)).

## Decision

- **Kernel gaps are defects.** With `DataPath = auto` a session may still run in userspace, but only through `leave_kernel` in `core/tools/conf.h`, with a reason from its single list `user_reason_name`. Every reason except `configured` is a kernel gap to close, not a fallback to keep.
- **Every userspace start says why.** The start line reads `userspace data path (<reason>)` on every platform. The Mesh passes its reason by name in `AXIS_MESH_USER`; an unknown name stops the engine.
- **New reasons need the owner.** A change that adds a reason, or widens one, comes with evidence and a decision record first.
- **Checked by `make test`.** `core/tests/datapath.py` rejects any other code that sets `PATH_USER` and any Mesh reason missing from the list. `core/tests/test_path.c` keeps typical networks (two members, three members, site-to-site, one exit with two members) on the kernel path and pins each known gap to its reason. When a gap closes, that test fails until the gap is removed here and there.
- **Acceptance reads the start line.** A device result names the data path the session reported, not the one expected.

## Known gaps

| Reason | Where | Cause |
|---|---|---|
| `prefix-overlap` | core | KIF 247 checks a packet's source against its own peer only. Overlapping prefixes across peers need longest-prefix ownership. |
| `exit-gateway` | Mesh | An exit in a network of three or more members: the same overlap. |
| `ipv6-prefix`, `ipv6-endpoint` | core | KIF 247 carries IPv4 only. |
| `prefix-limit`, `peer-limit` | core, Mesh | Above `AXIS_KIF_AIPS` prefixes per peer or `AXIS_KIF_PEERS` members. |
| `no-driver` | core, Mesh | The kernel path did not open. A missing or unsigned driver is a distribution gap. |
