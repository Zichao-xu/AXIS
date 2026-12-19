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
adds 68 and removes 74. Outside the budget, the host regression adds 75
and removes 2 lines. The Linux switch test and its C helper add 148 and
remove 7. No allowance changed.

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
remains present after the switch.

Run in an idle disposable VM with the service and module built above.

```sh
sudo bash core/tests/hybrid.sh core/build/axis-tun platform/linux/kmod/build/axis.ko
```

### Continuous one-way delivery

The earlier ping check at `b8edf5c` returned 90/90 across three runs.
It waited for recovery before counting. The test now also runs
[switch.c](../../../core/tests/switch.c) throughout interface removal.
The VM needs a C compiler. The service and driver are unchanged.

- One process opens a UDP socket in each isolated namespace. It sends a
  sequence number in each direction independently, without waiting for a
  reply. Both sockets stay open across the switch.
- Each direction gets 1,800 attempts. At sequence 200 (zero-based), a
  child starts deleting A's kernel interface. The parent keeps probing.
  The target interval is 5 ms, or 20 samples per 100 ms kernel service
  tick. Missed scheduling slots do not generate catch-up bursts. The
  receiver drains for one second after the last send.
- Missing counts include local send errors and accepted sends that never
  arrived. The latter include any loss inside the tunnel. The test
  requires all of the first and last 200 probes in each direction,
  rejects duplicate or unexpected packets and retains the path and ping
  checks. It sets no acceptance limit on the interruption.
- Gap is the longest interval between consecutive application receives
  ending after the trigger, timed on one monotonic clock. The edges are
  relative to starting the deletion command. The gap includes a normal
  probe interval and scheduling delay. It measures silence visible to
  the receiver, with no claim of exact kernel downtime.

### Results across five consecutive switches

**The median receive gap was 159 ms in each direction.** Every switch
produced one contiguous run of missing sequence numbers in each stream.
In all ten streams the two packets bounding that run also bounded the
longest observed receive gap. A switched to TUN with reason `no-driver`
and B retained its kernel interface in all five runs.

| Run | Missing sequences, both directions | A → B missing | B → A missing | A → B gap (ms) | B → A gap (ms) | Max send step (ms) |
|---|---|---:|---:|---:|---:|---:|
| 1 | 201–232 | 32 | 32 | 170.3 | 170.4 | 17.1 |
| 2 | 201–227 | 27 | 27 | 140.2 | 139.0 | 15.7 |
| 3 | 202–236 | 35 | 35 | 179.5 | 179.5 | 13.8 |
| 4 | 201–231 | 31 | 31 | 158.9 | 159.0 | 30.1 |
| 5 | 201–216 | 16 | 16 | 92.0 | 92.0 | 27.4 |

| Direction | Attempts | Local send errors | Accepted but missing | Delivered |
|---|---:|---:|---:|---:|
| A → B | 9,000 | 140 | 1 | 8,859 |
| B → A | 9,000 | 0 | 141 | 8,859 |

A reported local send failures during interface replacement. B accepted
every send. The probe cannot locate where the accepted packets were lost.
All five runs passed the steady delivery checks and all 150 measured
pings returned, including 50 after fallback.

In a separate control run, substituting a no-op for deletion and checking
both kernel interfaces yielded 1,800/1,800 each way. The longest receive
gap was 25.9 ms each way and the maximum send step was 26.0 ms. VM
scheduling varied, so multiplying missing counts by 5 ms would give
misleading durations.

An earlier pilot using a relative sleep after each send cycle saw 85
missing probes each way and a 511 ms gap. The five runs above used the
final absolute schedule. The pilot used different pacing and is listed
separately. The cause of the longer gap remains unknown. These runs
establish recovery in this VM and give no upper bound on interruption.
