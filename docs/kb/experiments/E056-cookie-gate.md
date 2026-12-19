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
messages to the service and send its replies. The gate itself leaves the driver,
KIF, wire, vectors and device API unchanged. The separate
[Linux removal experiment](#linux-interface-removal-notification) adds
a local driver event.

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
| Main budget | 9,791 | 78 | 79 | −1 | 9,790 | 9,791 |
| iOS | 615 | 8 | 12 | −4 | 611 | 615 |
| Main plus iOS | 10,406 | 86 | 91 | −5 | 10,401 | separate limits |

Mesh adds 5 and removes 5 lines. Production code across all three groups
adds 91 and removes 96. Outside the budget, the host regression adds 75
and removes 2 lines. The Linux switch test, probe and optional tracing add 241 and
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

The following measurements through `c848742` used the original shutdown
sequence. The [wake-up experiment](#active-wakeup-on-exit) below compares
it with the revised service.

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
separately. The pilot lost sequences 201–285 in both directions. A
rejected 85 sends locally. B accepted all 85 but none arrived. The
longest send step was 33.810 ms, so a single 511 ms freeze of the
probe cannot explain the gap. The pilot and the five runs above lack
thread traces. Their exact time breakdown cannot be recovered.

### Where the interruption goes

**AXIS waits for its status listener before it can rebuild the tunnel.**
This accounted for 489 and 496 ms of two half-second interruptions.
Waking that listener during shutdown shortened both interruptions.
The original 159 ms median and 511 ms pilot are consistent with this
mechanism. Other delays can also produce a half-second gap.

1. [kmode_run](../../../core/tools/kmode.h) checks peers every 100 ms.
   After removal, [km_tick](../../../core/tools/kmode_core.h) sees a failed
   GET_PEER on its next check. The query itself can block in Linux.
2. Before closing the kernel path, the main thread calls
   [uapi_stop](../../../core/tools/axis-tun.c). At `c848742` it set a flag
   and joined the status thread. The listener checked that flag only
   between polls with a 500 ms timeout. Detection and polling overlapped.
   Only the remaining poll time delayed the restart.
3. The service then closes the old path, reloads the profile, binds UDP,
   creates and configures TUN and initiates a new handshake.

The first five traced switches used the original absolute schedule with
no status requests. Gaps were 129.9–145.2 ms each way (median 139.5 ms
A → B). Detection took 12.5–41.2 ms including 0.012–0.031 ms in Netlink.
The last two checks were 100.0–104.1 ms apart. Joining took 83.7–100.7 ms.
Handshake traffic took 0.42–1.28 ms. Two later unmodified runs under
higher probe jitter saw 337 and 474 ms gaps with 203 and 326 ms joins.

Elapsed milliseconds for individual runs, using the deletion trigger as
zero. Each row ends at the stated event. The deletion command ran in
parallel and exited at +12.45, +15.88 and +22.74 ms respectively.

| Stage | initial | phase1 | phase2 |
|---|---:|---:|---:|
| Trigger to failed peer query reply | 35.296 | 27.434 | 22.297 |
| Enter join | 0.002 | 0.002 | 0.002 |
| Wait for status thread | 90.348 | 489.230 | 496.390 |
| Close and restart up to profile open | 3.781 | 3.587 | 5.851 |
| Reload and initialize through UDP bind | 1.904 | 1.956 | 2.388 |
| Create TUN through TUNSETIFF | 0.267 | 0.295 | 0.711 |
| Configure interface and route through HELLO | 5.709 | 6.757 | 11.703 |
| HELLO through confirmation | 0.457 | 0.562 | 3.219 |
| Confirmation to first A → B receive | 2.088 | 4.867 | 3.016 |
| **Trigger to first A → B receive** | **139.852** | **534.690** | **545.577** |
| Last good A → B receive relative to trigger | +0.329 | +0.415 | +0.224 |
| **A → B receive gap** | **139.523** | **534.275** | **545.353** |
| **B → A receive gap** | **139.554** | **534.299** | **545.428** |

### Changing only the timing of status reads

One read during warm-up shifted the listener's poll cycle. In phase1
and phase2 the last poll started 15.6 and 16.2 ms after the trigger,
just before the failure was detected. In the interleaved controls a
second read reached the same listener while the main thread was
waiting. The poll returned ready and shutdown proceeded immediately.
This is a diagnostic intervention. A client can lose its reply on exit.

| Run | Detection (ms) | Poll return | Join (ms) | A → B gap (ms) | B → A gap (ms) | Missing each way |
|---|---:|---|---:|---:|---:|---:|
| phase1 | 27.4 | Timeout | 489.2 | 534.3 | 534.3 | 106 |
| wake1 | 39.1 | Ready | 115.9 | 169.1 | 169.1 | 33 |
| phase2 | 22.3 | Timeout | 496.4 | 545.4 | 545.4 | 108 |
| wake2 | 89.5 | Ready | 46.7 | 159.7 | 159.7 | 30 |

**Guest scheduling.** In phase1 and phase2 the status thread was asleep
for 489.105 and 496.149 ms after join began. From its wakeup to join
completion took 0.125 and 0.241 ms. The probe ran at intervals no
longer than 5.9 and 7.5 ms during those waits. Across the first five
runs and both phase runs, accumulated runnable delay through recovery
was at most 0.106 ms for the main thread and 0.032 ms for the listener.
A single VM pause cannot account for these waits. Guest tracing cannot
separate host vCPU descheduling from all other elapsed time. There
was no bare-metal comparison.

**Mixed delays.** With no reads, shifted3 still saw a 537.5 ms A → B gap
and a 484.7 ms join. In shifted2 a similar 504.2 ms gap had a different
breakdown. Traffic continued to +193.1 ms. The query took 186.8 ms
including 185.1 ms blocked in the kernel during send and 1.7 ms runnable.
Deletion exited at +385.1 ms and detection completed at +387.4 ms.
[Linux KIF](../../../platform/linux/kmod/nl.c) takes the RTNL lock.
The overlap is consistent with lock contention, but no stack was recorded.
The join took 176.3 ms and profile open to bind took another 104.6 ms
of wall time. Delivery resumed at +697.3 ms. Assigning all of that
delay to the listener or to VM scheduling would overstate the evidence.

Two guest-only replays with relative deadlines yielded 110.9 and 569.8 ms
A → B gaps with 2.6 and 359.2 ms joins. Relative pacing alone does not
predict a long outage. A final untraced absolute run lost 31 each way
with gaps of 160.1 and 160.3 ms. All 19 traced runs and this final run
recovered both ways, passed 600/600 measured pings in total and logged
zero cookies on the restarted path. No service or module changes were
made for timing. These measurements set no upper bound.

### Reproducing the trace

For the original runs use `c848742` in an idle Linux arm64 guest with tracefs. The optional
[trace wrapper](../../../core/tests/switch-trace.sh) uses a private
instance. Keep raw traces private. Save the test output with each trace.

```sh
sudo env AXIS_SWITCH_TRACE=/tmp/switch.trace \
  bash core/tests/hybrid.sh core/build/axis-tun platform/linux/kmod/build/axis.ko
```

[All 19 runs](data/E056-switch.csv) use milliseconds and the guest
monotonic clock. Times are offsets from `cut_ns` just before fork.
`check_interval`, `netlink` and fields ending in `_ms` are durations.
`ip_exit` is command exit, not the instant the interface disappeared.
`a` denotes A → B and `b` denotes B → A.

- Match the last 40-byte Netlink request and 60-byte error reply before
  the main futex wait. Check that the original listener exits inside
  that wait. Measure the final poll, profile open, bind and TUN ioctl.
  Match outer veth enqueue events by direction and frame lengths
  1274 → 1238 → 182 → 74 for HELLO, RESP, CONF and confirmation.
- Queue times sum wakeup or runnable preemption to resumption for each
  thread through the later recovery. They overlap the stage timings.
  Probe pauses are the longest intervals between probe switch-ins,
  clipped to the join or reload stage. Max send step covers the whole run.
- For phase and wake set `AXIS_SWITCH_READ=.010`. For wake also set
  `AXIS_SWITCH_WAKE=1.150`. These delays in seconds start with the probe,
  about one second before deletion. In early and repeat a second read at
  1.100 arrived before the join. Late used a single read at .485.
  Shifted runs delayed probe launch with `AXIS_SWITCH_DELAY=.130`
  (first two) or `.470` (third). Natural and plain used defaults.
  Relative replays used each send time plus 5 ms as the next deadline.
- In early the longest gaps occurred 5.7 and 8.5 seconds after deletion,
  between consecutive sequence numbers. Its loss edges and queue totals
  are unavailable and left blank. The probe now prints `first_loss`
  separately so a later stall cannot hide the gap around the first loss.

## Active wakeup on exit

The Unix service now polls the read end of a pipe alongside the existing
status sockets. Closing the write end replaces setting the stop flag.
The hangup stays visible even if shutdown starts just before the next
poll. The thread leaves before processing more clients. The caller joins
it and closes the read end. Both the 500 ms poll timeout and the 100 ms
peer check remain unchanged. No new thread, timer or wire message.

A listening Unix socket alone did not suffice on macOS. In a local test
`shutdown` returned ENOTCONN and the poll timed out. The pipe uses two
descriptors per active listener. Pipe creation failure is fatal, as is
thread creation failure. Standalone and Mesh now share the seven-byte
minimum request check. Longer Mesh operations still wait for completion.

| D014 physical lines | Before (`c848742`) | After | Limit |
|---|---:|---:|---:|
| Protocol | 1,687 | 1,687 | 1,687 |
| Main | 9,789 | 9,791 | 9,791 |
| iOS | 611 | 611 | 615 |

At `646c0d5` only `core/tools/axis-tun.c` changed in production
(+12/−10). That step filled the main budget and left the driver,
load gate and exit reason unchanged.

### Paired Linux measurements

Rebuild the two services with the same compiler and use one matching
module on the same arm64 guest. Run before then after for each pair.
Use the trace command above for normal pairs. Add `AXIS_SWITCH_READ=.010`
for phase pairs to move the listener's poll cycle. No second read in
either group. Use the ordinary command without tracing for the plain
pair. Each direction has 1,800 attempts per run. Measure the receive
gap around the first loss. Do not substitute the longest gap elsewhere.

The trace now records close calls. `status_stop_ms` spans the failed
Netlink reply through entry to the first kernel control socket close.
It includes waking and joining the listener, removing its socket and
closing its descriptors. `join_ms` measures just the futex wait inside
that stage. `close_ms` now starts at the control socket close and ends
at profile open. The remaining columns use the earlier clock and stage
definitions. Rejected sends are included in missing totals.

The wrapper checks the last poll result on runs without a late reader.
It must report one ready descriptor. For the before runs collect the
trace without this final assertion. Replay the assertion on both sets
afterwards. This tests wakeup without imposing a timing threshold.

**In the eight traced pairs, every old listener timed out and every
revised listener woke on an event.** Every traced pair reduced loss and interruption in each
direction. The five normal pairs lost 120 → 49 packets per direction
out of 9,000 attempts per version (59% fewer). The three phase pairs
lost 325 → 22 A → B and 325 → 21 B → A out of 5,400 each.

| Median per switch | Normal before | Normal after | Phase before | Phase after |
|---|---:|---:|---:|---:|
| Missing A → B | 23 | 8 | 105 | 7 |
| Missing B → A | 23 | 8 | 105 | 6 |
| **Gap A → B (ms)** | **128.435** | **44.308** | **529.578** | **40.331** |
| **Gap B → A (ms)** | **128.457** | **44.312** | **529.625** | **36.126** |
| Detect failure (ms) | 21.942 | 30.675 | 29.793 | 18.100 |
| Stop status service (ms) | 86.162 | 0.231 | 488.489 | 0.188 |
| ↳ Of which waiting in join (ms) | 86.106 | 0.133 | 488.367 | 0.112 |
| Close kernel path (ms) | 4.063 | 3.802 | 4.525 | 5.062 |
| Reload through bind (ms) | 1.420 | 1.474 | 1.191 | 2.068 |
| Create TUN (ms) | 0.340 | 0.280 | 0.467 | 0.470 |
| Configure through HELLO (ms) | 6.080 | 4.888 | 5.450 | 7.234 |
| Handshake (ms) | 0.566 | 0.965 | 0.684 | 0.783 |
| Confirmation to A → B receive (ms) | 0.971 | 3.021 | 4.026 | 4.400 |

Medians are independent. The baseline for this comparison is the new
paired sample, distinct from the historical 159 ms median. In the
slowest revised normal run, detection took 78.4 ms of a 96.0 ms gap.
The status stop took 0.206 ms. The 671 ms old phase run included
520 ms stopping the listener and another 96 ms closing and reloading.
Guest timing varies. This change removes the wait for a poll timeout
and leaves detection, kernel delays and tunnel rebuild costs in place.

The untraced pair also improved in both directions. A → B went from
184.889 to 94.097 ms and B → A from 184.894 to 94.110 ms. Each direction
lost 36 then 18 probes. [All nine pairs](data/E056-wakeup.csv) passed
the steady traffic and path checks and returned 540/540 measured pings.
Blank stage fields indicate tracing was off. One extra after-only run
with the final assertion enabled passed with 30/30 pings, 11 missing
each way, gaps of 58.488 and 58.621 ms and a 0.106 ms join. It is
excluded from the paired statistics.

Linux [status tests](../../../core/tests/status.py) passed for kernel and
userspace listeners, including idle clients at exit. On macOS arm64 both
the standalone and Mesh engines built. A temporary local socket harness
exercised each listener 100 times each at immediate shutdown, idle poll
and partial request. All 600 woke without a timeout and released the
listener and both pipe descriptors. No macOS driver switch or live Mesh
transition was tested. Windows and iOS use separate status code.

## Linux interface removal notification

The [driver](../../../platform/linux/kmod/main.c) now sends
`AXIS_KIF_EV_REMOVED` from `axis_uninit` after releasing UDP. It uses
the existing [unicast event socket](../../../platform/linux/kmod/nl.c)
registered by SET_DEV. This adds one local KIF event kind with zero
index and no payload. KIF 247 layouts and existing values stay intact.
No new socket, thread, network message or polling interval.

The [Unix service](../../../core/tools/kmode.h) treats the event as a
hint. It brings the next tick forward to verify the interface with
GET_PEER. The existing failure path still controls the switch and
reports `no-driver`. A missed notification leaves the 100 ms tick in
place. Event handling and a due tick now share a single lock acquisition.
The wakeup pipe and 500 ms status timeout are identical in both builds.

| D014 physical lines | Before (`646c0d5`) | After | Limit |
|---|---:|---:|---:|
| Protocol | 1,687 | 1,687 | 1,687 |
| Main | 9,791 | 9,790 | 9,791 |
| iOS | 611 | 611 | 615 |

Production changes total +11/−12 including the event name in
`axis-kctl`. No budget exception.

### Timing method

Build the service and matching module for each revision. Use the same
current test scripts for both in the Linux arm64 guest. Alternate which
revision runs first across five normal pairs. Delay probe launch by
half a tick (`AXIS_SWITCH_DELAY=.050`) for two offset pairs. Also run
one pair without tracing and cross the two service and module versions.
Keep both UDP streams running through deletion. Use the same probe
interval, loss accounting and recovery checks as the wakeup experiment.

```sh
sudo env AXIS_SWITCH_TRACE=/tmp/switch.trace AXIS_SWITCH_EVENTS=1 \
  bash core/tests/hybrid.sh core/build/axis-tun platform/linux/kmod/build/axis.ko
```

The guest needs function tracing for `axis_uninit` and `axis_nl_event`.
Use `AXIS_SWITCH_EVENTS=check` with the new driver to require the
notification call. A periodic check may already be in flight when it
fires. The trace distinguishes emission, receipt and confirmed failure.

- `uninit` marks entry to device teardown and `notify` the call to
  `axis_nl_event` from that function. `event_rx` is the 56-byte receive
  on the event socket. The next 40-byte GET_PEER starts at `query`.
  Its 60-byte error reply marks `detected`. A query can block behind
  teardown. Only attribute a query to the event if receipt preceded it
  and the regular tick was still in the future.
- These times are offsets in milliseconds from the deletion trigger.
  `check_interval_ms` measures spacing from the preceding query. Blank
  fields mean the event was absent, unobserved or tracing was off.
  The gap runs from the last good receive to the first after loss.

### Five normal pairs

**Notification shortened detection, with little change in the median
receive gap.** The two streams each lost 50 → 33 out of 9,000 probes
per version (34% fewer). Most of that difference came from the first
pair. Median loss stayed at four each way. The baseline is a fresh
run of `646c0d5`. Its earlier 44 ms median came from a different sample.

| Median per normal switch (ms) | Before | After |
|---|---:|---:|
| Trigger to driver teardown | 2.041 | 4.043 |
| Teardown entry to confirmed failure | 13.361 | 3.387 |
| **Trigger to confirmed failure** | **14.879** | **8.148** |
| Of which GET_PEER | 0.023 | 0.277 |
| Stop status service | 0.247 | 0.162 |
| Close kernel path | 2.945 | 4.550 |
| Reload through UDP bind | 1.346 | 1.433 |
| Create TUN | 0.287 | 0.271 |
| Configure through HELLO | 4.473 | 6.102 |
| Handshake | 0.479 | 1.006 |
| Confirmation to A → B receive | 1.601 | 4.106 |
| **A → B gap** | **24.295** | **24.528** |
| **B → A gap** | **24.307** | **24.554** |

These independent medians do not add up. All five revised runs received
the notification before starting the failed query. Median notification
to receipt was 0.066 ms and receipt to query was 0.004 ms. The last
two queries were 15.2–99.0 ms apart. Regular checks remain 100 ms apart.

- In pair 1 the old service waited almost a full tick. Detection went
  from 100.451 to 11.038 ms and the A → B gap from 114.519 to 28.735 ms.
  In pair 2 the old tick was already due within 6 ms. It lost two
  probes each way and the new service lost three.
- In pair 3 detection from teardown entry improved from 55.396 to
  20.895 ms. The revised query alone took 12.794 ms. Closing the old
  path, configuring TUN and handshaking then took 18.098, 28.067 and
  12.649 ms respectively. The A → B gap grew from 95.406 to 100.512 ms.
  The trace measures elapsed time. It cannot assign all variation to
  the host scheduler or the change.

### Other timings and compatibility

The offset pairs also received the event before the failed check.
Pair 1 lost three each way on both builds with gaps near 19 ms.
The baseline query started before teardown entry and spent 6.779 ms
in Netlink. Pair 2 went from three missing to two each way and from
19 to 14 ms. A half-tick launch delay does not fix the tick phase.

With tracing off, the gaps fell from 109.144 / 109.177 ms to
19.528 / 19.600 ms and each stream lost 21 → 3 probes. Across all
eight pairs the median gaps were 24.27 → 19.43 ms A → B and
24.27 → 19.54 ms B → A. Each stream lost 77 → 41 out of 14,400
attempts per version. Five pairs had shorter gaps and three longer.
Four lost fewer packets, three tied and one lost more. The first normal
pair and the untraced pair account for 35 of the 36 fewer losses per
stream. This sample supports faster response early in a tick cycle.
It does not establish a consistent reduction in typical downtime.

- New service with the previous driver received no removal event. The
  next periodic query confirmed failure at +51.777 ms. Each direction
  lost 11 with a 59.1 ms gap.
- Previous service with the new driver read the event at +7.625 ms
  and issued the query 57.169 ms later. Each direction lost 14 with a
  74.1 ms gap. Both mixed pairs recovered. Only the matched new builds
  took advantage of the hint.
- In a separate namespace, `axis-kctl` received no removal event on
  down/up or deletion of another interface. Deleting the subscribed
  interface yielded exactly one `removed` event. Linux status tests
  passed for kernel and userspace paths. macOS arm64 standalone and
  Mesh builds passed. No macOS switch, live Mesh switch or physical
  Linux device was tested. Only Linux emits this event.

The final run with the emission assertion enabled lost two each way
and showed 14.064 / 14.076 ms gaps. [All 19 runs](data/E056-events.csv)
recovered both directions and passed 570/570 measured pings. The two
mixed builds and the final assertion run are excluded from paired
statistics. Host `make test` and Linux arm64 `test_roam` passed.

## Why three receive gaps grew

The earlier results used different starting points. The deletion trigger
precedes driver teardown, and traffic can continue after the trigger.
To account for the actual silence, start at the last good receive and
split at the failed GET_PEER reply, HELLO and confirmation. The last
interval includes waiting for the next probe. Rebuild here includes
stopping status, closing the old path, loading the profile and bringing
up TUN through HELLO.

### Replaying the six original traces

Changes in milliseconds, event version minus previous version. Negative
values shorten the gap. The four stage changes sum to the A → B change
within rounding. B → A follows the same pattern.

| Original pair | Last receive to failure | Rebuild | Handshake | Confirmation to receive | A → B gap | B → A gap | Missing each way |
|---|---:|---:|---:|---:|---:|---:|---:|
| normal2 | +0.010 | +4.068 | +0.008 | +0.338 | +4.424 | +4.428 | 2 → 3 |
| normal3 | −27.503 | +19.440 | +10.738 | +2.431 | +5.106 | +5.364 | 18 → 18 |
| normal4 | −6.994 | +2.854 | +0.853 | +3.577 | +0.291 | +0.313 | 4 → 4 |

- **Pair 2.** Detection from the trigger improved by only 0.081 ms.
  The last good packet also arrived 0.091 ms earlier. Most extra time
  went to looking up the deleted interface (+1.254 ms) and configuring
  its replacement through HELLO (+2.627 ms).
- **Pair 3.** Teardown began 48.443 ms later. Detection from teardown
  entry improved by 34.501 ms, so detection from the trigger actually
  took 13.942 ms longer. Traffic continued until +50.972 ms. The gain
  measured from that last receive was 27.503 ms. The old interface
  lookup grew by 10.378 ms and configuration by 8.165 ms. The three
  handshake intervals grew from 0.344 / 1.383 / 0.184 to
  4.258 / 7.780 / 0.611 ms between outer packet enqueues. This includes
  scheduling and I/O. It does not measure cryptographic CPU time.
- **Pair 4.** Rebuild and handshake used 3.707 ms of the 6.994 ms saved.
  The next A → B probe hit the outer queue 4.318 ms after confirmation
  instead of 0.740 ms. Queue to receive stayed at 0.033 versus 0.034 ms.
  That sampling difference accounts for the small reversal. No extra
  probes were lost.

The old traces show the main thread blocked for 16.859 of the 17.127 ms
interface lookup in the revised third run. Across all six runs, total
runnable wait through recovery never exceeded 0.481 ms for the main
thread or 1.134 ms for the probe. Those queues cannot explain the
larger waits alone. The old traces lack driver return times, helper
scheduling and host vCPU traces. The new measurements below test the
mechanisms without assigning new timings to old runs.

### Additional paired runs

Rebuilt `646c0d5` and `c4d1284` with matching modules. The service binaries
matched the previous experiment byte for byte. No production source
changed. The new guest used the same arm64 kernel release and four
vCPUs. Run the same continuous test with `AXIS_SWITCH_EVENTS=stages`
and `AXIS_SWITCH_TRACE` set. This needs function graph and lock tracing.
The wrapper checks for dropped trace entries.

Run three blocks of four pairs, delaying launch by 0, 25, 50 and 75 ms
to sample different parts of a 100 ms tick. Reverse order on alternate
pairs and reverse the starting order in the middle block. Each version
runs first six times. No status reads. Each direction sends 21,600
probes per version. The added tracing and guest workload can affect
timings. Keep these runs separate from the original eight pairs.

[Stage measurements](data/E056-stages.csv) use the original monotonic
clock. `normal2–4` are the six old traces, `p01–12` the new pairs and
`p13–14` separate diagnostics. Empty cells mean unavailable or inapplicable.
Times without an `_ms` suffix are offsets from the trigger. Missing,
rejected, contention flags and helper and timer counts are unitless.

- `unregister` spans entry to return of `unregister_netdevice_many_notify`.
  It includes `axis_uninit` (driver), UDP release and network synchronization.
  The GET_PEER query can wait for the RTNL lock at the same time. Measure
  `rtnl_lock` inside the query and check contention events. Deferred
  cleanup in `netdev_run_todo` can continue after the lock is released.
  `post_overlap` is the portion of rebuild overlapping that cleanup.
  None of these overlapping durations should be added to the receive gap.
- `index_lookup` is SIOCGIFINDEX in [km_close](../../../core/tools/kmode.h).
  The service checks that a name still belongs to its own interface
  before deleting it. Address, link and route each span clone through
  wait completion for one command. Handshake segments h1–h3 are the
  three intervals from HELLO through confirmation. Each tail splits at
  the first 106-byte outer probe enqueue in that direction.
- `ready` is guest runnable time waiting for CPU after wakeup or
  preemption. Service, listener and probe totals cover trigger through
  later recovery. Deletion covers trigger through unregister return.
  Helper totals sum observed waits of the three shells and their
  `ip` children during setup. Some initial dispatches before exec
  are unobserved. `blocked` counts sleeping or uninterruptible intervals
  until wakeup. Neither measure is extra time to add to the stage.

### Twelve new pairs

**All twelve confirmed failure sooner from driver teardown entry.
Nine had shorter receive gaps and three had longer ones in both
directions.** Loss fell in eight, tied in three and rose in one.
Each direction lost 141 → 52 probes. The median loss was 10 → 4.
Unlike the first five normal pairs, these pairs sampled several
launch delays. The different baseline medians show how much the
result depends on timing.

| Independent medians (ms) | Periodic | Event |
|---|---:|---:|
| **A → B receive gap** | **54.60** | **23.71** |
| **B → A receive gap** | **54.61** | **23.74** |
| Last good A → B receive to failure | 39.55 | 7.59 |
| Kernel unregister | 6.23 | 6.13 |
| Driver teardown within unregister | 5.87 | 5.50 |
| UDP release within driver teardown | 5.70 | 5.42 |
| RTNL acquisition inside GET_PEER | 0.001 | 0.594 |
| Unregister return to confirmed failure | 34.08 | 0.04 |
| Rebuild through HELLO | 11.26 | 12.65 |
| Old interface lookup within rebuild | 3.24 | 3.59 |
| Profile reload and bind | 1.28 | 1.23 |
| TUN creation | 0.28 | 0.34 |
| Configuration through HELLO | 4.94 | 6.92 |
| Handshake | 0.70 | 0.98 |
| Confirmation to A → B receive | 2.99 | 2.90 |
| Service runnable wait | 0.050 | 0.061 |
| Probe runnable wait | 0.057 | 0.059 |
| Deletion process runnable wait | 0.039 | 0.040 |
| Observed configuration helper runnable wait | 0.064 | 0.119 |

Notification arrived ahead of the query in 11 runs. In p04 the
periodic query had already started. The new service met RTNL contention
12/12 times versus 0/12 previously. It waited up to 5.893 ms for
the lock but confirmed failure within 0.153 ms of unregister return
in every run. Most driver teardown elapsed inside UDP release.
Deferred cleanup overlapped rebuild by a median 6.42 ms versus zero.
Rebuild was longer in eight pairs. Overlap alone cannot show how much
it increased rebuild time.

The three new reversals also differed. In p05 and p10 the A → B gap
grew by 0.219 and 0.522 ms without additional loss. The final wait
for a probe grew by 2.017 and 0.847 ms. In p06 the gap grew 15.889 ms
and loss rose from four to seven. Rebuild alone grew 15.193 ms.
The interface lookup took 8.533 ms, including 8.399 ms blocked.
Configuration helpers spent 1.171 ms runnable and the service 0.069 ms.
Those waits cannot account for the whole increase.

### Why checking a missing name can take milliseconds

Two separate diagnostic pairs used 0 and 50 ms launch delays. Extend
the function filter with `dev_load`, `__request_module` and
`call_usermodehelper_exec`, plus the service's `module_request`
tracepoint. In the same runs, a temporary C sampler pinned one thread
to each of four guest CPUs. Each used common absolute monotonic deadlines
every 1 ms (five per probe interval). From trigger through recovery
record the worst lateness of any thread and the worst lateness of the
first thread at each deadline. These extra wakeups can affect the test.
Exclude both pairs from the twelve above.

**All four lookups triggered two synchronous module requests.** Linux
tried the network device alias and then the missing name. These helper
calls occupied more than 98% of lookup time in both versions. This explains
a recurring cost in the unchanged cleanup path. The old traces prove
blocking at that call but cannot identify the exact wait inside it.

| Run | Lookup (ms) | Two module helpers (ms) | Worst single CPU lateness (ms) | Worst first response (ms) |
|---|---:|---:|---:|---:|
| p13 before | 3.555 | 3.485 | 1.109 | 0.307 |
| p13 after | 8.123 | 8.077 | 3.522 | 0.565 |
| p14 before | 2.333 | 2.316 | 2.039 | 0.243 |
| p14 after | 2.801 | 2.779 | 1.234 | 0.142 |

The sampler saw guest progress during the delays. Its lateness includes
timer delivery, guest scheduling and possible host pauses. It does not
measure host descheduling separately. Neither the sampling nor the
observed run queues support attributing the entire delay to a VM freeze.
There is no physical Linux comparison.

All 28 new switches restored bidirectional traffic, reported
`no-driver` on A and kept B on the kernel path. All 840 measured pings
returned. The service and driver remain at their respective tested
revisions. No further timing fix or production change was made.
