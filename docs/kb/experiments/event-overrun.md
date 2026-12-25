# Kernel event queue overrun ends the engine

2026-12-26. On Linux a full kernel event queue ended the engine. The kernel sends each event (handshake messages, frames, key confirmations, DATA under an index it does not hold) to the engine's generic netlink socket. When that socket's queue is full, Linux marks the socket with `ENOBUFS`; `poll` then reports POLLERR, and `kmode_run` (`core/tools/kmode.h`) leaves its loop on any POLLERR. The engine ended without a message and the interface went with it. The macOS kext (`ctl_enqueuedata`) and the Windows driver drop events when their queue is full and carry on.

Lost events are already tolerated: a lost handshake message is retried, and a lost key confirmation is covered by resending msg3 (`core/src/device.c`, "msg3 lost, or its confirmation lost").

## Change

`km_open` sets `NETLINK_NO_ENOBUFS` on the event socket. A full queue now drops events, counted in the socket's drops, as on the other two platforms. Lines unchanged.

## Real traffic

`platform/linux/kmod/test/reseq.sh` on a disposable arm64 VM (Linux 7.0), kernel path at both ends, one TCP flow at 200 Mbit/s across the 120 s rekey. Netlink drops read from `/proc/net/netlink` in each namespace.

| Build | Event queue | Runs | Engine ended at the rekey | Runs with dropped events |
|---|---|---:|---:|---:|
| before | default | 8 (earlier) | 4 | not read |
| this change | default | 4 | 0 | 1 (of the 4) |
| before | 4 KB (test build) | 2 | 2 | n/a |
| this change | 4 KB (test build) | 2 | 0 | 1 |

The 4 KB queue (`SO_RCVBUF`, test builds only) makes an overrun likely with ordinary traffic. The tunnel carried the flow across the rekey in every run of this change. Reordering after the rekey stayed at the level before it in 5 of 6; one default-size run saw 75 out-of-order segments per 10 s after it against 6 before (the reordering check of `reseq.sh` failed), not explained.

## Open

- The bursts that fill the queue at the default size probably come from DATA under indexes the kernel does not hold. With all six key slots in the kernel (the issue 20 change) none of 3 runs ended, without this change; 3 runs are too few to say the bursts are gone.
- Not run: x86-64, OpenWrt, real devices.
