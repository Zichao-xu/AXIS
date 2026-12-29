# E052 · E047 size and device acceptance

2026-12-18 · codex/unified-axis · c2ee76a plus local changes

## Scope and accounting

[Structure patch](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/e047-structure.patch) after E050.
One two-span HMAC truncation routine now clears the full digest for
inner tags, admission proofs, cookie checks and reset tokens. One error
exit wipes partially initialized peers. Preserve named cryptographic
steps and explicit checks. No changes to timers, packet layout or routes
in the product.

| Physical lines | Working v3 | E050 | E052 | E052 delta vs v3 |
| --- | ---: | ---: | ---: | ---: |
| Protocol | 1542 | 1697 | 1687 | +145 |
| Core directory lower bound | 5435 | 5590 | 5580 | +145 |

Count the C files and public headers for handshake, device, dataplane
and allowedips for the first row. The second includes the first and
counts core/src/*.c, core/include/axis/*.h and core/tools/*.[ch].
These are overlapping counts. Both exceed principle 11 before E047.
Do not remove checks, compress lines or move files for a lower count.
The subsequent budget decision below supersedes the initial size hold.

## Verification

Run the E047 review and compatibility scripts from [E050](E050-e047-review.md)
and [E051](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/e047-compat.sh). Both now include the
structure delta. The compatibility runner also applies the lab KIF patch
to its private copy. Native and ASan/UBSan passed. Both fixture hashes
matched and stock v3 vectors passed. See [results](data/E052-review.txt).

For kernel tests, apply the compatibility runner's E047 stack to a
disposable tree. Build axis-tun and the Linux module from that tree.
Use the guest-net topology with gate/axis-tun pointing at the matching
service, a single pass and no lookup instrumentation. Use a separate
stock build for the control. Each run starts with fresh signed pairs.

For the port-change control use two namespaces. Warm up the tunnel,
then translate the spoke's listening port to an unused port outside
the lane range on outbound UDP. Reverse that translation on ingress
and drop inbound traffic to the original port. Leave data lane source
ports alone. Count one ping per second per direction for 40 seconds.
This exercises a port change without an interface change in a Linux
arm64 VM. It does not reproduce an ISP or a physical NAT gateway.
The earlier 145-ping exploratory run used a port inside the lane range.
Keep it separate from the matched comparison.

The macOS kext resolved all 69 symbols against the host kernel. The
linker warned about the SDK deployment target. Windows had no local
WDK headers at the standard installation path. OpenWrt had no matching
kernel build directory. No installed driver was replaced. Linux guest
builds skipped BTF and reported the existing pq.c buffer warning.
The OpenWrt build reported a signedness warning in the socket macro.

## Results and decision

* macOS arm64 and OpenWrt arm64 ran full userspace tunnels with
  disposable signed pairs, single lanes, router load forced and
  test-only host routes. Before and after cleanup of the code each
  run delivered 3 warmups and 130 echoes each way across rekey.
  Each end installed keys three times. The router also counted four
  unmatched TUN packets per run. Their origin was not established.
* The revised Windows x64 and Mac UDP fixtures completed 24 setups
  and 192 application deliveries. The revised VM kernel with 16
  spokes passed 12,800/12,800 echoes.
* Both matched port-change runs lost the first 15 probes per direction
  and delivered probes 16–40. No difference observed in this pair of
  trials. A 15-second interruption is still visible. The earlier
  exploratory run delivered 129/145 in each direction.

Keep E047 isolated. These checks do not establish physical driver
acceptance, WAN behavior or sustained reliability. The installed v3
source and its release vectors remain unchanged by this experiment.


## Budget decision

The owner authorized a scoped increase after review. Retain the existing
v3 baseline and allow the measured E047 delta only. Use physical lines
including comments, declarations and blanks. The protocol count is a
subset of the core count. Run [the comparison](../../../core/tests/e047-size.sh)
with `make check` from the repository root.

| Connection implementation | Working v3 | E047 | Change |
| --- | ---: | ---: | ---: |
| Core sources, headers, crypto configuration, assembly wrapper and tools | 5,463 | 5,608 | +145 |
| Shared kernel core and interface | 513 | 513 | 0 |
| Platform adapters, control tools and deployment scripts | 3,337 | 3,337 | 0 |
| Total | 9,313 | 9,458 | +145 |
| Of which protocol | 1,542 | 1,687 | +145 |

The earlier lower bound omitted 28 lines of core configuration and
assembly glue plus 3,850 platform lines. Include authored C, headers,
assembly and scripts in core/src, core/include, core/tools and platform.
Exclude build outputs, tests, third-party and generated assembly. Mesh,
apps and packaging outside the connection implementation are separate
projects for this count.

The extra logic protects the cookie and receipt sequences, verifies
pair admission and handles random source failures and receipt exhaustion.
E050 checked the cryptographic computations. E052 consolidated duplicate
tag code and peer cleanup without changing fixture bytes. Dropping those
checks or carrying a second parser to vary public offsets would weaken
the review case. No platform-specific protocol copy is needed.
This allowance records reviewed scope. It makes no claim that the whole
implementation can be audited in one day. Physical driver and network
acceptance remain separate.
