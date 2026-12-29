# E037 · One candidate for final confirmation

2026-12-18 · codex/unified-axis · c2ee76a with prior local edits

**P0-B2 feasibility passed in isolation.** An authenticated HELLO lets
the responder seal an eight-byte local peer slot inside its existing
biscuit. Every valid CONF tested one pair. Failed opens tested none.
The Linux fixture also avoided the service-wide synchronization loop
and the kernel peer scan during old-key deletion on this path.
[E036](E036-private-identification.md) P0-B1 remains open.

## Scope and wire

The [specification](../../spec/axis-v3.md), v3 vectors and device loop
agree. Stock HELLO carries no pair proof and stock CONF tries all peers.
This experiment requires E034 C on HELLO. It uses an isolated version
byte 237 and construction label in a [temporary copy](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/biscuit.patch).
The byte is a lab marker only. No negotiation, v3 fallback or production
change. No additional network flight or durable recovery data.

| UDP payload | v3 | E037 |
|---|---:|---:|
| HELLO | 1224 | 1232 |
| RESP | 1188 | 1196 |
| CONF | 132 | 140 |
| COOKIE | 48 | 64 |

* After authenticating HELLO, seal ck3 and the selected LE64 slot
  together under the rotating biscuit key with the existing number
  and index AD. The number is public. The slot stays encrypted. Both
  sides mix the entire 64-byte biscuit into the chain. RESP uses the
  known pending peer. The initiator echoes the box without opening it.
* At CONF validate framing, open the box under at most two keys and
  validate the slot and its lifetime. Verify the pair tag including
  mac2 and the complete inner authenticator for that same slot before
  any cookie, duplicate response or installation. A local reconstructed
  v3-style MAC feeds the existing cookie code. It confers no authority.
  Wipe opened state and temporary keys on exit. No scan on a miss.
* Slots never move during their lifetime. On add, record the device's
  next biscuit number as the first eligible number. Reject older numbers
  even after reinstalling identical credentials. This needs serialized
  changes, a non-wrapping counter across rotations and fresh keys on
  restart. Stop issuing at exhaustion. The lab records the accepted
  number per session slot so only the matching live responder session
  can reconfirm. The two uint64 fields cost 56 bytes per configured
  peer with six slots, before alignment. No pending HELLO table.
* The Linux lab dispatches successful CONF to km_sync for the selected
  peer before SEND. Its DEL_KEY also requires the correct peer. The
  existing interface permits deletion by index alone. This semantic
  change would require driver compatibility review and versioning.
  Periodic maintenance and other packet types still have their own
  loops. The separate open-addressed session index can probe many
  entries. One peer check does not bound total execution time.

## Evidence

[Fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/biscuit.c) · [raw runs](data/E037-biscuit.txt)
· [symbolic checks](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/biscuit-model.sh)

macOS arm64, medians of three run means in µs. Same extended biscuit
and final candidate at the last position. The reference adds the C
hint, verifies it and scans all inner authenticators. Both versions
open once. This controlled comparison excludes key installation,
transport, HELLO and queueing. Repeated valid sample, 16384/N reference
iterations and 4096 direct iterations per run.

| N | C plus inner scan | Sealed slot |
|---:|---:|---:|
| 1 | 13.199 | 13.347 |
| 16 | 48.235 | 13.029 |
| 64 | 158.148 | 13.078 |
| 512 | 1197.844 | 13.084 |
| 1024 | 2398.250 | 13.312 |

Each run completed 1617 sequential pair trials with bidirectional
encrypted payloads and 1617 lost-confirmation retries without duplicate
installation. All 809 under-load cookie retries passed. All 1616
cross-pair substitutions and 5600 single-bit changes were rejected,
as were altered inner proofs with valid outer tags and damaged duplicate
tags. Reordering, removal, same-secret re-addition, replacement, one
rotation, expiry after two rotations, restart and counter exhaustion
matched expectations. Native ASan/UBSan passed. Stock core tests and
vectors passed. The isolated build reports unused static helpers from
the included fixtures and copied sources.

Linux arm64 VM, forced kernel DATA, 16 signed pairs in 17 namespaces.
The hub logged 20 successful CONF including four restarts of one leaf,
each with one visited peer and one final check. Four targeted old-key
deletions succeeded. Both directions delivered 12800/12800 paced echo
replies combined and 40/40 more after restarts. Cookie pressure was
tested in the local harness only. No physical or non-Linux driver test.

ProVerif reproduced both secrecy and agreement queries and secrecy
after pair disclosure under erasure. Early DATA, leaked biscuit keys
with later pair disclosure and broken KEM gave expected negative
controls. A separate two-box passive equivalence check passed. Exposing
the slot prevented that proof. The model represents immutable slots
by peer identity and omits the outer RESP gate. It does not establish
concrete side-channel resistance, dynamic slot safety or replay freedom.

## Decision boundary

Stop at feasibility. A copied valid packet can still trigger a reply.
Reconfirmation now depends on the biscuit still opening. Untrusted
CONF can incur AEAD work before the cookie gate. Before adoption,
measure invalid-input load and expiry behavior, review timing and
kernel command failures, prove binding across configuration changes,
and budget production lines, new vectors and all driver versions.
No exception to the principles is requested.

```sh
make -C core test
sh lab/privacy/biscuit.sh
CFLAGS='-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all' sh lab/privacy/biscuit.sh
sh lab/privacy/biscuit-model.sh /path/to/proverif
```

For Linux only, in a disposable arm64 VM source copy without Git
metadata or build artifacts, apply the lab patch with
`patch -p1 < lab/privacy/biscuit.patch`. Build core/build/axis-tun
and platform/linux/kmod, then run `bash lab/privacy/guest-build.sh`
and `sudo bash lab/privacy/guest-net.sh`. Discard the copy afterwards.
