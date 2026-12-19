# E056 · One cookie gate for AXIS services

2026-12-20 · `exp/cookie-gate` from `main` at `ee23b7a` · owner review pending

**Linux kernel mode sent an 88-byte COOKIE on the first admitted HELLO
above the simulated limit.** The initiator retried immediately, completed
the handshake and carried traffic in both directions. The unloaded
prototype answered with RESP. This tests the decision and the wire path.
Sustained overload and packet loss under a real flood remain unmeasured.

## What changed

[E047 §5](../../spec/axis-e047.md#5-admission-and-cookies) leaves load
detection local. The baseline passed zero from the shared kernel service.
Its three userspace counters also disagreed about malformed input.
[capacity.h](../../../core/tools/capacity.h) now supplies the only service
call to `axis_device_control`. Unix TUN, Wintun, iOS and the Linux, macOS
and Windows kernel services all use it. Drivers still forward raw control
messages to the service and send its replies. No driver, KIF, wire, vector
or device API change.

- Start with the existing best of five timings of the two responder steps.
  Two messages per handshake give a half-capacity threshold of
  `floor(1 second / combined time)`. Calibration uses a monotonic clock.
  The shared clock helper keeps Unix device timestamps on wall time and
  Windows and iOS on monotonic time. Windows uses the toolchain's
  `clock_gettime` in place of a local performance-counter conversion.
- Count correctly framed HELLO, RESP, CONF and COOKIE before admission.
  DATA, RESET and malformed frames do not count. The first message above
  the limit trips the gate. At one second the next handshake starts a new
  window. The device still checks admission before issuing a challenge.
  Unix `-L` selects a zero limit, including on the kernel path.
- [Mesh TCP control](../../../mesh/native/transport.c) also passed zero
  and treated a challenge as a connection failure. Its serialized poll
  loop now shares one window across streams and sends the challenge.
  The tunnel has its own window. Each stream retains its existing AXIS
  device and logical endpoint. Lab fixtures are outside the service set.

## Size

Run `sh lab/privacy/e047-size.sh` and `git diff --numstat ee23b7a`.
[D014](../decisions/D014-size-budget.md) on this base counts the protocol
inside the main budget and the iOS adapter separately.

| Physical lines | Base | Added | Removed | Net | Prototype | Limit |
|---|---:|---:|---:|---:|---:|---:|
| Protocol | 1,687 | 0 | 0 | 0 | 1,687 | 1,687 |
| Main budget | 9,791 | 55 | 57 | −2 | 9,789 | 9,791 |
| iOS | 615 | 8 | 12 | −4 | 611 | 615 |
| Main plus iOS | 10,406 | 63 | 69 | −6 | 10,400 | separate limits |

Mesh adds 5 and removes 5 lines. Production code across all three groups
adds 68 and removes 74. Outside the budget, the host regression adds 75 and removes 2 lines,
and the Linux switch test adds 2 and removes 1. No allowance changed.

## Host and build checks

- macOS arm64 `make test` passed. Documentation and path checks, all eight
  core executables including byte-for-byte vectors, client and updater
  checks, and four Mesh tests passed.
- [test_roam](../../../core/tests/test_roam.c) passed on macOS and Linux
  arm64. It submits raw kernel events, captures SEND and checks the peer
  address. With a one-message test limit, the first HELLO gets RESP.
  The second HELLO or authenticated CONF at one second minus one nanosecond
  gets COOKIE. A bad proof gets silence. A valid retry gets RESP or
  confirmation. The exact one-second boundary restores normal admission.
  Malformed input and RESET leave the counter untouched.
- Built the tunnel service and Mesh for macOS arm64, Linux arm64 and
  Windows x64 and ARM64. Built the iOS arm64 provider object. Only Linux
  ran a live driver test. No macOS kext, Windows driver, Wintun or iPhone
  traffic was tested.

## Linux wire check

Linux arm64 VM, 7.0.0-48-generic. Build the service and matching module
with `make -C core build/axis-tun` and `make -C platform/linux/kmod`.
Use the disposable pair and two isolated namespaces from
[hybrid.sh](../../../core/tests/hybrid.sh). Remove the endpoint from the
responder profile, capture UDP on its outer veth, start the responder
first, then start the prototype initiator. Require `-M kernel` and both
kernel startup messages for every kernel row. The module was identical
in all runs.

For the simulated burst only, a temporary guest build set
`k.load.start = now` and `k.load.count = k.load.limit` immediately before
`km_start` on the responder. The measured limit was 8,570. The incoming
HELLO supplied count 8,571 through the real driver. Neither the comparison
nor the reply was forced. The branch contains no simulation hook.

| Responder | Mode | COOKIE packets | Ping each way |
|---|---|---:|---:|
| Baseline | Kernel, normal | 0 | 5/5 |
| Baseline | Kernel, `-L` | 0 | 5/5 |
| Prototype | Kernel, normal | 0 | 5/5 |
| Prototype | Kernel, simulated full window | 1 | 5/5 |
| Prototype | Kernel, `-L` | 1 | 5/5 |
| Prototype | Userspace, `-L` | 1 | 5/5 |

All six captures matched expectations. The challenge and the retried
HELLO carried the original sender index. Wire order and UDP payload bytes
in the simulated run were `HELLO 1232 → COOKIE 88 → HELLO 1232 → RESP 1196
→ CONF 140 → DATA 32`. All 60 measured pings returned.

The separate [three-node lab](../../../mesh/lab/three.py) passed all 15
bidirectional checks on Linux. A temporary build with only the Mesh TCP
limit set to zero ran the member-seed relay case. The seed issued two
challenges, both members logged in and relayed traffic passed.

## Linux path switch

On the same Linux arm64 kernel, the original test exited at the
`reconnecting` check after removing one kernel interface. Mesh emits that
message. The standalone service reports `userspace data path (no-driver)`
under [D016](../decisions/D016-no-silent-userspace.md). The corrected
[hybrid.sh](../../../core/tests/hybrid.sh) checks this exact reason and
the new TUN interface. It also checks that the other kernel interface
remains present before testing traffic in both directions.

Run in an idle disposable VM with the service and module built above.

```sh
sudo bash core/tests/hybrid.sh core/build/axis-tun platform/linux/kmod/build/axis.ko
```

Three consecutive runs passed with the same service and module binaries.
Each cell counts five measured pings per run, excluding warm-up probes.

| Stage | A → B | B → A |
|---|---:|---:|
| Driver absent, both in userspace | 15/15 | 15/15 |
| Driver loaded, both in kernel mode | 15/15 | 15/15 |
| A switched to TUN, B stayed in kernel mode | 15/15 | 15/15 |

All 90 measured pings returned, including 30 after the switch. These
counts are separate from the COOKIE captures. Probes began after a
one-second wait and a reachability check, so the test establishes recovery
without measuring the interruption during the switch.
