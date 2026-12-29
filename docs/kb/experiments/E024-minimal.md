# E024 · Restart from an address, never from session keys

2026-12-18 · codex/unified-axis at c2ee76a · P0-A after [E023](E023-standalone.md)

**Prefer the configured endpoint when it is current and the link is
intended to be active.** This needs no extra persistent state. For a
passive peer without a configured return route, a short-lived endpoint
hint worked on loopback. Neither approach repairs an unreachable address.
Keep D008 in production pending real-path evidence.

## State boundary

B forgets the entire device at exit. A stays online. B receives normal
provisioning again through a pipe after exec. The lab parent supplies the
long-term seed, peer ID and pair secret, never an old traffic key. B
initiates a fresh v3 exchange from local startup policy. A queued stale
DATA packet is ignored, even if its source would provide a useful address.
No Mesh, extra heartbeat, data header change or per-packet storage write.

| Extra information for B | Bytes | Purpose |
|---|---:|---|
| Current configured endpoint | 0 | Already provisioned |
| Learned IPv4 address and port | 6 | Only a possible return route |
| Observation time, unsigned network-order seconds | 4 | Bound reuse by age |
| Full local HMAC-SHA3-256 | 32 | Detect edits and changes of context |

The dynamic record is 42 bytes per peer, excluding file metadata. The
fixture also provisions a 16-byte random enrollment generation to test
invalidation. If a deployment lacks equivalent independent profile
metadata, count **58 bytes** including this identifier. It must change on
re-enrollment. It is a fixture value, not a protocol constant. The file
contains no raw peer identifier. A real multi-peer store would also need
a mapping. The address is plaintext and may reveal relationships.
No minimum-size proof, IPv6 encoding or secure storage claim.

The lab tag covers a separate domain, remote ID, enrollment generation,
endpoint and time under the local node seed. It does not use the pair
secret or any session-derived value. This local key use needs independent
review before adoption. The age limit of 180 s reuses the maximum v3
key lifetime as a lab bound on recovery of a previous session. It does
not guarantee address ownership. Only the first successful session writes
the hint in this test. Long-running peers would need refresh on confirmed
rekey or authenticated movement, never on every packet. Idle records can
expire. No periodic writes or refresh cost were benchmarked.

## Reproduce

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk minimal
sh formal/run.sh /path/to/proverif
```

[POSIX C fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/minimal.c), macOS arm64. Real
IPv4 loopback UDP, ephemeral ports, separate processes. The parent binds
a fresh socket at B's old address and queues old DATA before fork. Each
child runs a fresh executable. First exit uses _exit without device
teardown, second exit calls axis_device_free. The last boot tests another
restart. An anonymous file survives through the parent and fsync precedes
the first exit. This does not test sudden power loss, filesystem recovery,
secure deletion, driver state or TUN traffic.

The D008 control receives its token before restart, replies to stale
DATA with RESET and lets A restart the handshake. In both candidates
B initiates first, discards old DATA before and after the exchange,
waits for key confirmation and exchanges a one-byte payload each way.
A checks for unexpected datagrams through the final token. Each pair
of candidate restarts used different ephemeral public keys. Checks also
found zeroed initiator KEM secret and chaining-key buffers after RESP.
These checks cover selected buffers in the new process only.

| Mode | Delivered echoes | Five means of 20 restarts each, ms |
|---|---:|---|
| D008 | 100/100 | 1.981, 1.974, 1.931, 1.986, 1.955 |
| Configured | 100/100 | 1.860, 1.854, 1.830, 1.856, 1.848 |
| Dynamic | 100/100 | 1.964, 1.913, 1.944, 1.891, 1.938 |

Timer spans fork through receipt of the first echo, including exec and
record read, excluding socket binding, prior storage write and cleanup.
Fixed run order, no WAN delay, no statistical superiority claim. An
additional 60 restarts passed with ASan/UBSan. All six native suites
passed. No production source or wire changes.

## Negative controls and security limits

- Rejected 336/336 single-bit changes, 43/43 wrong lengths tested,
  3/3 changes of local seed, peer or enrollment generation, a future
  date and the exact expiry boundary. Age 179 s passed.
- **An authentic older record inside the window was accepted.**
  Integrity and replay protection are separate properties, as illustrated
  by [RFC 4303](https://www.rfc-editor.org/rfc/rfc4303.html#section-3.4.3).
  The hint never authorizes data. A reassigned loopback destination
  saw the initial 1224-byte HELLO, rejected mac1 and received no business
  payload in the test. Further retries, clock rollback, repeated startup
  and unrelated destinations are privacy and load risks. A stronger
  rollback guarantee requires independent freshness evidence. Prefer
  no dynamic record where even a stale HELLO is unacceptable.
- Missing, invalid or expired hints must not authorize a startup send.
  The parser tests rejection. The positive loopback harness requires a
  valid record. [E023](E023-standalone.md) measured 15.25 s at 100 ms
  RTT for missing cache alone versus 350 ms with D008. No general
  recovery deadline follows from the loopback results.
- All 12 existing ProVerif outcomes across seven scenarios matched,
  including both forward-secrecy queries and the stolen-biscuit,
  early-data and broken-KEM controls. The existing model does **not**
  cover the cache, node-seed use, physical erasure or the restart policy.
  The record derives only from provisioning and routing metadata.
  Changing session secrets while holding those inputs fixed leaves
  its bytes unchanged. This is a data-flow observation, not a new
  cryptographic proof. No KEM private key, biscuit, traffic key,
  counter, replay window or reset token is serialized or reinstated.
- Silence applies only to unknown DATA. An independent local startup
  HELLO is visible. Pre-pair replies and duplicate CONF are unchanged.
  A single successful candidate exchange uses the existing three
  handshake flights and confirmation. Startup traffic scales with
  attempted peers. Do not initiate to every configured peer by default.
