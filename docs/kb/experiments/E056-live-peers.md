# E056 — Live peers through one engine interface

2026-12-24. Compares the engine of [D020](../decisions/D020-core-and-product.md) with `3ddaac6`.

## What changed

`set=1` on the status socket adds, replaces and removes peers on both data paths. An edit stops the packet sources between two batches and waits for the queued jobs, so no thread holds a peer or a key while it changes. Mesh runs the ordinary engine as a separate program. Its own engine build, read-write lock and inline cryptography are gone. AEAD keys are copied per run and wiped, where the standalone engine kept copies in threads after the key had expired.

## Behavior

`core/tests/edit.py` covers refused requests, add, replace without a new handshake, remove, a new pair key in the same slot, edits beside a bulk TCP flow, and exit when standard input closes.

| System | Data path | Edits under load | Slowest edit | Result |
|---|---|---:|---:|---|
| Linux x86-64, 4 cores | userspace | 1,050 | 12.8 ms | pass |
| Linux ARM64 VM | userspace | 1,162 | 0.7 ms | pass |
| Linux ARM64 VM | kernel | 1,110 | 3.0 ms | pass |

`three.py --managed`, `--managed-v6`, `--managed-offline` and `--exit` pass on x86-64 userspace and on the ARM64 VM with the driver loaded; a repeat of `--managed` there showed both engines on the kernel path. `wan.py --invite-nat`, `--invite-remap` and `--invite-hints` pass on x86-64 userspace.

On macOS ARM64, userspace, Mesh ran beside the engine against Linux x86-64 on one LAN: create, invitation, join, bulk TCP both ways, and removal that stopped a running flow. When the controller was killed outright, the engine and its interface were gone within two seconds.

## Speed

Two namespaces on the x86-64 host, userspace, hand-paired profiles, old and new alternating each round, one second per run. Other services ran on the host, so single runs vary.

| Test | Rounds | Old median | New median | Paired mean difference |
|---|---:|---:|---:|---:|
| TCP, 1 stream | 12 | 6.69 Gbit/s | 6.83 Gbit/s | −0.3% ± 3.8 |
| TCP, 4 streams | 9 | 6.78 Gbit/s | 6.62 Gbit/s | −4.1% ± 1.7 |
| UDP, 64 bytes | 9 | 510 kpps | 528 kpps | +5.4% ± 8.9 |

The first version was 5–8% slower with one stream. Moving the job allocation back to just before the threads start, and the new fields to the end of the context, left no measurable difference with one stream; the exact mechanism was not isolated. **Open:** the four-stream loss.

## Not covered

The Windows engine and the macOS kernel path were built, not run with live peers. No OpenWrt or iPhone device was used. Speed on the kernel path was not compared; its packet code did not change.
