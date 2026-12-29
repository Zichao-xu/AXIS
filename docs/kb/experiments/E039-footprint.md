# E039 · Cost of integrating pair admission and sealed confirmation

2026-12-18 · codex/unified-axis · c2ee76a with local routing repairs

**Research only.** The smallest measured build of E033 pair admission,
E034 C and E037 sealed slots adds 100 protocol lines. The parallel
variant adds 150. Both exceed principle 11. No evidence supports
recovering 200–300 lines through local deduplication. No production
edit, exception or protocol approval.

[Runner](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/footprint.sh) · [scalar diff](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/footprint-scalar.patch)
· [parallel increment](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/footprint-parallel.patch)
· [test](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/footprint.c) · [results](data/E039-footprint.txt)

## Measured sizes

Physical lines include comments and blank lines in all four C/header
pairs for handshake, device, data plane and allowed IPs. The broader
count covers core/src/*.c, core/include/axis/*.h and core/tools C and
headers. It is a lower bound for all first-party code. Neither count
includes the test fixture. All new admission code is inside the four
pairs. The lab patch changes a tool call site without growing it.

| macOS arm64 | Current tree | Scalar | Eight lanes |
|---|---:|---:|---:|
| Protocol lines | 1542 | 1642 | 1692 |
| Above 1300 | 242 | 342 | 392 |
| Broader lines | 5435 | 5535 | 5585 |
| axis-tun executable bytes | 324184 | 324216 | 324216 |
| Machine code bytes (__text) | 240768 | 241600 | 242592 |
| Bytes per peer at capacity | 79296 | 79616 | 79604 |

Parallel storage includes a 79360-byte peer plus a 244-byte AES key
schedule in a contiguous array. The device adds one eight-byte pointer.
This costs about 308 KiB extra at 1024 slots versus 320 KiB for scalar,
excluding allocator overhead. File alignment absorbs much of the code
growth here. File size is build specific.

The initial integrated scalar build had 1658 lines. Reusing the same
request send path for first send and retry, sharing the truncated MAC
helper and dropping the obsolete pre-authentication biscuit-number
accessor saved 16 lines net. Removing that accessor changes the lab API.
The existing path table and primary endpoint have different lifetimes
during eviction. Resequencing is used by Linux, Windows and macOS.
Neither was counted as removable. No comments or tests were dropped
to meet a target. A validated compile-time or audit budget is still
needed before adoption.

## Performance and checks

Both builds use lab byte 239, their own construction and admission
labels, and the same wire layout. E038 prediction is excluded. The
scalar build uses per-peer AES block calls. The second changes both
key layout and instruction scheduling. The measurements cannot
attribute the gain to either change alone.

Median µs per rejection over three native runs of 16384 device calls,
under load with the correct filter and altered body for the final peer.
The table excludes the separate runner repeat during sanitizer work.

| Pairs | Scalar | Eight lanes |
|---:|---:|---:|
| 1 | 2.254 | 2.261 |
| 16 | 2.398 | 2.303 |
| 64 | 2.844 | 2.366 |
| 512 | 7.244 | 3.234 |
| 1024 | 12.662 | 4.710 |

The parallel 16-peer sample reached 4.623 µs once. Small differences
there are inconclusive. Both scans remain linear. These times exclude
network and complete connection latency.

Each variant completed 1617 confirmed local handshakes per run and
rejected all 21056 single-bit changes across HELLO, COOKIE, RESP and
CONF in the 16-peer fixture. The first build missed the rejection
statistic when authentication moved earlier. Counting rejected HELLOs
restored the original device assertion. Core, adapted inner handshake
and unchanged device suites passed. ASan/UBSan and translated x86-64
passed device and fixture checks. Stock core tests and vectors passed.
The experimental builds have no approved vectors. Updating the generator
call signature alone does not validate a new protocol.

## Boundary

The compiled axis-tun is for sizing only. No production-ready driver
changes, cross-version compatibility, integrated symbolic proof, live
traffic, active privacy or fleet acceptance. The prior E037 targeted
kernel sync experiment is outside this count. Existing D008 and copied
request limits remain. This sizes two balanced prototypes only. It
cannot establish a final shipping cost or a full E038 integration cost.

Run `sh lab/privacy/footprint.sh` on an AES-capable Apple arm64 host
with the normal core test dependencies. Patches apply only in a
temporary directory. Use `make -C core test` for stock regression.
