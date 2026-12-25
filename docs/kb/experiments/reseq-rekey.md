# Resequencing across a rekey

2026-12-26. The kernel resequencer (`axis_reseq`, shared by the Linux, macOS and Windows drivers) kept one position per lane. A new key restarts every lane at sequence 0, below that position, so every packet of the new key went up at once as "behind a skipped gap" until its sequences passed the old position. With steady traffic that is most of each key's life: reordering protection was off from the first rekey on.

## Change

`core/src/dataplane.c`: only a packet less than a window (256) behind the next sequence is a late packet. One further back starts the lane over, as a jump forward beyond the window already did. One line changed, size unchanged. `core/tests/test_core.c` covers a restart at 0; the old code fails it.

## Real traffic

`platform/linux/kmod/test/reseq.sh` on a disposable arm64 VM (Linux 7.0): two namespaces, kernel path at both ends, 10 ms each way, 200 µs netem jitter on the data direction (reordering inside the 1 ms gap wait), one TCP flow capped at 200 Mbit/s across the 120 s rekey. Out-of-order segments queued by the receiving TCP per 10 s:

| Build | Before the rekey | After |
|---|---:|---:|
| `origin/main` | 0–10 | 5,379–6,523 |
| this change | 0–15 | 0–38 |

## Seen in passing: the engine ends at a rekey

In 4 of 8 runs, old and new builds alike, the engine at the receiving end ended at the rekey without a message, and the tunnel stopped. A build with diagnostics showed why: its kernel event socket reported `ENOBUFS` (`revents` POLLIN|POLLERR, `failed=0`), and `kmode_run` (`core/tools/kmode.h`) leaves its loop on any POLLERR. The kernel raises one event per DATA packet under an index it does not hold (`platform/kernel/kcore.c`, `open_one`), so packets under the new key that arrive before its receive key is installed can fill the socket at this rate. Not yet fixed: dropping events instead must not lose a key confirmation.

## Open

- The resequencer is per device and lane, not per peer. Peers sharing a lane still disturb each other's ordering, before and after this change.
- Not run: macOS kext, Windows driver, x86-64.
