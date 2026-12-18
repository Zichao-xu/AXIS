# E050 · E047 implementation review and LAN trials

2026-12-18 · codex/unified-axis · c2ee76a with local changes

**Hold integration.** Wire 247 remains lab-only. This is an internal
review with independent OpenSSL calculations. No external reviewer
signed off. See [measurements and input hashes](data/E050-review.txt).

## Findings and fixes

The prior stack ignored some random source errors in index selection,
secret rotation and probe generation. The final lab patch stops affected
operations, clears failed secret material and bounds previous receipt
key retention even when rotation runs late. A receipt could also be
issued at a number the receiving replay window rejects. Issuance now
stops at that same limit. These changes apply only in the lab copy.
The inherited random error handling merits a separate v3 maintenance fix.

OpenSSL 3.6.5 recomputed directional admission keys, tags, the AES
filter, endpoint cookie, receipt keys and number mask, and authenticated
both encrypted boxes over 128 generated exchanges. This checks the new
fields against a second computation using fixture inputs and internal
roots. The state machine is shared. Each of eight injected partial random
draw failures stopped the loaded setup before session installation.
Rotation failure cleared both receipt roots. A half-period delay preserved
the previous key only until its original two-period deadline. The last
usable number passed. The limit and UINT64_MAX stopped issuance.

The cookie uses a fixed GCM nonce under a salt-derived key. This depends
on fresh 32-byte salts under each directional key. Receipt numbers must
also remain unique under each receipt key, as required by
[RFC 5116 §3.1](https://www.rfc-editor.org/rfc/rfc5116.html#section-3.1).
The checks do not cover a cloned RNG or snapshot rollback.
[DTLS 1.3 §4.2.3](https://www.rfc-editor.org/rfc/rfc9147.html#section-4.2.3)
provides precedent for concealing record numbers. Its analysis does
not establish security of the E047 HMAC mask.

All 22 prior symbolic outcomes including negative controls matched
[E047](data/E047-model.txt). The model abstracts masking, randomness
failures and timers. Neither direct adjacent sequence appeared in 896
comparisons per field. HELLO remains 1232 bytes, offsets remain public,
and the confirmation repeats the receipt. A copied authenticated HELLO
can still elicit a challenge under load. Full unlinkability and silence
against replay remain outside the demonstrated guarantees.

## Reproduction

Run `sh lab/privacy/e047-review.sh` from the repository with OpenSSL 3
and assertions enabled. Repeat with
`CFLAGS='-O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -fno-sanitize-recover=all'`.
Both runs passed core, handshake, device, continuity and mutation checks.
The 21,248 single-bit checks ran at 16 pairs. Other sizes measured
rejection time only. Run `sh lab/privacy/continuity-model.sh /path/to/proverif`
separately. Stock `make -C core test` passed including v3 vectors.

An optional new absolute directory outside the repository exports the
native link fixture and Zig cross-builds for arm64 Linux and x64 Windows.
Run each binary with `ROLE LOCAL_IP LOCAL_PORT PEER_IP PEER_PORT [live]`
on a controlled IPv4 LAN, role 1 first, then role 0 with addresses
reversed. Supply the same fresh disposable 32-byte hex seed on stdin
to both ends over a private channel. Both peers derive all fixture
identities. Never use production credentials. Remove fixtures afterwards.

## Coverage

| LAN pair | Log label | Accelerated setups | Timed setups | Total app deliveries |
| --- | --- | ---: | ---: | ---: |
| macOS arm64 ↔ OpenWrt arm64 | router | 24 | 2 | 438 |
| macOS arm64 ↔ Windows x64 | win | 24 | 2 | 438 |
| OpenWrt arm64 ↔ Windows x64 | direct | 24 | 2 | 438 |

Each setup is counted once across both peers. Quick runs alternated
initiators over eight sessions with two simulated 125-second advances
each, forced load on half the setups and checked 1–1200 byte payloads
in both directions. Each live run lasted 123 seconds with one real
rekey and 123 deliveries per direction. All 1,314 expected deliveries
passed. Remote binaries were verified and removed. These are connected
UDP userspace fixtures. They do not run a full tunnel scheduler.

A separate Linux arm64 VM ran the candidate kernel module with matching
userspace and 16 paired spokes in network namespaces. The E047-only
adaptation of `lab/privacy/guest-net.sh` omitted the A/B/C gate counters.
Both directions passed 6,400/6,400 echoes each. Guest handshake tests
ran without OpenSSL headers. GCC warned about possible uninitialized
buf in pq.c. BTF generation was skipped. The module, namespaces and
temporary files were removed and the VM stopped.

## Adoption gates

* The candidate failed comparison to the unchanged v3 vectors as
  expected. Both builds still advertise KIF 2, while kcore checks
  wire 3 or 247 at compile time. Require explicit version agreement,
  candidate vectors and mixed driver/userspace rejection tests.
* Protocol sources measure 1,697 lines against 1,300. Even just
  src/*.c, include/axis/*.h and tools/*.[ch] in core total 5,590
  against 3,500. Reduce scope or obtain an explicit principle 11
  decision before adoption.
* Physical kernel paths, WAN/NAT transitions and sustained deployment
  remain unverified. The LAN runs cannot certify these environments.
