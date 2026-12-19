# AXIS handoff

## iOS single source · ios-single-source · 2026-12-19

The Flutter app existed twice, in AXIS `app/gui` and Xtrim
`platforms/ios`, and had started to drift. Xtrim now owns the app, host
bridge, signing, export and iPhone CI. AXIS keeps the provider
(`AxisTunnel.m`), status transport (`AxisStatus.h`) and their tests in
[`platform/ios`](../platform/ios/README.md). The AXIS release no longer
builds an IPA. Prerelease v19 (d3b2b8a) was the only one with Xtrim-Mesh-0.1.9.zip.

Principle 11: iOS 615, down from 761. The 146 lines that moved to Xtrim
are App code; the cap drops with them and nothing transfers. Protocol 1687
and base 9783 unchanged. No source changed except two test include paths.

Verified the status and provider tests from the new location, and a full
Xtrim analyze, nine widget tests, release build and export against this
tree staged as `vendor/axis`. The provider compiled from the AXIS path.
Xtrim pins this revision in `vendor/fetch-axis.sh`.
Not rerun: the Linux traffic harness (no adapter source changed) and
device installation.

## Automatic hostnames · codex/native-c-client · 2026-12-19

Removed the manual name command. Format 7 now negotiates live hostname
labels on authenticated Mesh heartbeats without changing AXIS framing,
identity or permissions. Existing signed labels remain the fallback.
No additional packets or iOS lines. Verified initial naming and live
rename with an isolated Linux UTS namespace, exit recovery, withdrawal
and revocation, nine Flutter tests and the size check.

Updated macOS and OpenWrt peers on their kernel paths and installed
Xtrim 0.1.9 build 10 on iPhone. Verified both outbound heartbeat names
and both live devices plus the exit footer on the phone. No production
host was renamed. Windows and legacy interoperability remain untested.

## Exit controls · codex/native-c-client · 2026-12-19

Xtrim 0.1.8 build 9 shares one beveled exit action across the network
and device sheets. No change to routing or reconnection. Flutter analysis,
nine widget tests and light/dark previews passed. Exported a single-IPA
ZIP. Device installation and on-device visual checks remain pending.

## Cellular exit · codex/native-c-client · 2026-12-19

The managed OpenWrt gateway now reconciles its own IPv4 UDP listener
rule at startup. Verified the live kernel path, TCP and UDP DNS, and
authenticated WAN traffic with iPhone 0.1.6 build 7. The user reported
slow connection and browsing. Observed a 13 s gap and a real download
burst. Removed temporary counters. No carrier usage measurement.

Format 7 now probes signed endpoints instead of blindly forwarding to
the static port. Count uploads at Mesh submission, not local enqueue.
0.1.7 build 8 also retries signed hints when a private link disappears,
rejects re-entering Mesh UDP packets and sizes the local queues for
one burst in each direction. iOS +7 lines to 761, base 9783, protocol
1687 unchanged. No new wire messages. The live router retains the
0.1.6-era gateway build.

In isolated Linux namespaces, removing a private link with the default
route through the exit reproduced feedback and a 26 s interruption.
The new run recovered in 2 s. Four outer packets reached the virtual
interface without amplification. Offline static-port sends fell from
33 to zero in the outage fixture. Verified paused upload accounting,
recovery, role withdrawal and revocation. Darwin duplex burst, status,
roster, gateway script, Flutter analysis and nine widget tests passed.
Exported the single-IPA ZIP. Pending physical 0.1.7 installation,
cellular handover, browsing latency and sustained throughput.

## OpenWrt kernel exit · codex/native-c-client · 2026-12-19

Replaced one legacy pair with a format 7 member on an arm64 OpenWrt
gateway. No parallel service. Verified the signed exit role, procd
startup configuration and scoped TCP/UDP DNS redirect in the existing
firewall zone. The existing resolver alone timed out for member queries.
Built the current driver against the matching firmware tree. Regenerated
the UDP tunnel export list from the same kernel sources in a separate
build directory for KBUILD_EXTRA_SYMBOLS. Omitted module BTF because
pahole rejected DW_TAG_atomic_type. No kernel configuration change.

Driver self-test, native interface type and D011 startup log confirmed
the kernel data path. Full-MTU probes passed 12/12 from macOS and 10/10
from OpenWrt to iPhone. The phone showed both peers online and selected
the router. Observed bidirectional forwarding and DNS traffic while the
user opened a page. One TX drop preceded the measured phone burst.
Removed test counters. No reboot, cellular or long-duration acceptance.
The locally installed module is kernel-specific and separate from the APK.

## Xtrim signed exits · codex/native-c-client · 2026-12-19

0.1.5 build 6, local. Reuse the AXIS exit selector, signed roster,
pairing, address lookup and status channel. Format 7 administrators can
update exit roles through the existing proposal and sync path. A live
endpoint change originally discarded the pair and tried to install the
same peer twice. Keep paired identities and refresh only the fallback.
No wire changes. The iOS increment is 39 physical lines, 715 to 754.
Mesh integration is outside that adapter count.

Verified in-place re-signing and installation on an iPhone, retained
membership, role propagation, manual selection, IPv4 NAT and DNS counters
during web browsing, then return to member-only mode. Full-MTU probes
passed 10/10 both during exit use and after restoration. Removed the
temporary gateway rules, restored the original peer role, fallback and
daemon. The restored installed CLI predates set-exit. Use the matching
workspace build for further tests. The isolated Linux harness tested
live withdrawal while selected. macOS roster checks passed with 101
members. Flutter analysis, nine widget tests, status and encoder checks
passed. The desktop automatic-path consumer still needs independent
outer routing. IPv6 stays local. No always-on protection during reconnect.

The existing release workflow now builds the iPhone ZIP from the same
revision. A separate clean local build verified the version override
and matching build numbers. No remote run or publication. Signed role
updates are live. Replacing native code requires a signed installation.

## Xtrim packet tunnel · codex/native-c-client · 2026-12-19

0.1.4 build 5 (local). Verified the re-signed install, host and extension
on a physical iPhone. The 0.1.3 transport restored the address, roster
and rates, but Objective-C boxed the online flag as a JSON number.
The actual provider encoder failed the regression before the fix and now
emits booleans for direct, authenticated and inactive peers. The dashboard
showed one direct online peer and both rates changed with traffic.
The updated macOS node and 0.1.4 phone returned 60/60 ordinary and
60/60 full-MTU tunnel probes, with 120/120 simultaneous LAN controls.
No interface errors accrued during those two bursts. Counters did rise
outside them, including unrelated multicast traffic. A separate earlier
test spanning a manual reconnect returned 31/34. Sleep, cellular handoff
and sustained lossy Wi-Fi remain open. No release.

0.1.3 build 4 (local). The 0.1.2 phone showed no address or roster
despite a running extension and successful traffic. The exact failure
inside system message delivery remains unknown. Replaced that status
transport with authenticated IPv4 loopback snapshots. No changes to the
AXIS wire protocol. The status channel has a fresh configuration key,
binds the query to its source port and checks a per-poll random challenge.
The iOS count is 715 (+112 from 603), protocol 1,687, base 9,783. Native
Mesh path changes add 18 net lines relative to 0.1.2.

The old path replaced an outstanding challenge every 350 ms. Keep the
three challenges that fit in the existing 1,050 ms deadline, reject
expired replies and consume matching and older challenges after
authentication. The isolated 500 ms one-way delay test went from
11/32 to 32/32 replies. Restart, process recovery and bidirectional MTU
checks passed (30/30 probes), then revocation blocked all three probes.
macOS roster, cross-process status transport (100/100 plus wrong-key,
tampered-frame, large snapshot and port-conflict cases), Dart analysis,
eight widget tests, arm64 release, export and ZIP verification passed.
The updated Mac node and 0.1.2 iPhone returned 120/120 LAN and 120/120
overlay replies after Wi-Fi recovered, including 60 full-MTU probes. Earlier LAN loss reached 45%. The 0.1.3 phone later returned 60/60 ordinary tunnel probes.

0.1.2 build 3: a physical iPhone running 0.1.1 displayed the waiting
label, no address and zero members while replying to both LAN pings.
The bridge previously collapsed missing provider reports into empty
membership. Reload the manager after a missing response, remember the
successful VPN startup and distinguish unavailable reports from inactive
peers. The precise IPC failure and device behavior of 0.1.2 remain open.
Eight widget tests, Dart analysis, iOS release build, export checks and
ZIP verification passed. The adapter now measures 603 lines.

Device installation of the re-signed 0.1.0 failed with MIInstallerErrorDomain
52 (MissingBundleNameString). The extension lacked CFBundleName. In 0.1.1
build 2 the extension uses PRODUCT_NAME. The export check rejected the
old extension and passed on the rebuilt host and provider. Verified the
single IPA in the versioned ZIP, both bundle versions and nested local
signatures. Confirmed installation of re-signed 0.1.1 build 2 on iPhone.
A fresh format 7 invitation was consumed. The macOS kernel tunnel installed
the signed peer route. The iPhone answered 5/5 standard and 5/5 full-MTU
(1,420 bytes, DF) ICMP probes on the LAN. The interface also recorded
outbound errors outside the probe bursts. Cause unknown. The user saw
the waiting state. The subsequent dashboard transition is unconfirmed.

AirDrop delivery uses a ZIP with one IPA at its root. The export script
passed nested signing checks. The initial 0.1.0 ZIP passed extraction and byte
comparison against its original IPA.


[Build and device procedure](https://github.com/Zichao-xu/Xtrim/blob/main/platforms/ios/README.md). Local changes on
765d37c, no release. Replaced the Flutter fixtures with provider state.
The extension embeds AXIS and native Mesh. It accepts a private invitation,
persists one verified format 7 membership and routes only signed IPv4
member addresses. The portal distinguishes VPN startup from receipt of
authenticated peer traffic. Public discovery remains off by default.

Principle 11 measured 1,687 protocol, 9,783 base and 604 separate iOS
lines (311 C, headers and build script, 254 host and provider lines,
34 export lines and five entropy lines). Native Mesh integration changed
+114/-7 outside that count. No protocol or vector changes.

Core tests and E047 vectors passed. Linux arm64 and macOS arm64 CLI builds
passed. In isolated Linux namespaces the provider harness rejected malformed
input, joined a CLI network, and delivered 30/30 pings across initial join,
same-process restart and process replacement. All three probes after
administrator revocation failed. This verifies the administrator blocking
the peer, not delivery of a withdrawal to a detached member.

Dart analysis and seven widget tests passed with a mocked platform channel.
Inspected first launch, invite, peer list and details in Flutter renders.
The iOS arm64 release built. The exported IPA passed ZIP, nested local
signature and dual entitlement checks before device signing.
RunnerTests, background operation, network handoff and WAN paths remain
unverified.

## Interactive signing · codex/native-c-client · 2026-12-19

The Linux menu test reproduced the release timeout after 12 bytes.
Captured output hid the signing prompt. Signing now uses the interactive
terminal and prompts only after disabling echo. Linux arm64 guest menu
tests passed twice including creation, wrong password rejection, unlock
and signed roster verification. Native interop and local app tests passed.
macOS arm64 and Windows amd64 CLI builds passed without device retests.

## Phase two native integration · codex/native-c-client · 2026-12-19

[Design](mesh-phase-two.md) · [operation](../mesh/native/MANAGED.md) ·
[reproduction](../mesh/lab/README.md#offline-admission-experiments).
Preview candidate. New managed homes use format 7. Existing formats
keep their encodings. No new library or E047 wire change. Compared with
the phase-two starting tree, native Mesh production C and headers gained
752 lines and removed 78 (net 674). Core tools and kernel gained 18 and
removed nine. E047 size check measured 1,687 protocol and 9,783 overall.
The arm64 macOS binary targeting 14.0 measured 526,104 bytes.

### Admission and traffic

* A Linux creator issued one private ticket after an OpenWrt member
  acknowledged the reservation. The creator stopped before a Windows
  device accepted. A macOS member learned the fourth entry, recovered
  the locked administrator from a separate backup and revoked it. The
  remaining members communicated after withdrawal. No firewall changes
  or manual path hints. The management link carried setup material,
  the ticket and the separate recovery backup. Public services supplied
  address observations and short-lived encrypted hints only.
* First dual-stack admission used IPv6. The two directions received 85
  and 99 of 100 distinct 1,024-byte datagrams. A separate IPv4-only
  admission and two direct traffic runs delivered 100/100 and 100/100,
  then 97/100 and 100/100. After withdrawal both directions received
  zero of 100. A management disconnect terminated one remote test
  process during setup. Restart restored synchronization. These are
  individual samples. No sustained reliability or traversal rate claim.
* Cross-platform traffic used fallback adapters, including Wintun on
  Windows. This preceded the final tunnel bind ordering fix. Linux x86-64
  ran the final client scale test. Windows, macOS and OpenWrt have no
  100-slot kernel acceptance here. No driver policy change or reboot.

### Capacity and regression

The raw kernel test passed all 100 simultaneous slots in two namespaces
on arm64 Linux in a guest and physical x86-64 Linux. The signed directory
test enrolled 101 clients and rejected 102. The full star ran 101 native
clients in namespaces on each of those two Linux hosts. It checked both
directions and all 100 receive counters on the center. The directory was
provisioned as a fixture. This does not exercise 100 simultaneous joins,
101 separate machines or a fully connected graph.

An initial physical run lost one startup with a bind collision. The
tunnel now binds before per-peer ephemeral sockets. A second run paired
100 but missed a return ping with a 1.5 CPU quota and isolated bridge
broadcasts. The passing physical run used 2.5 CPUs maximum and leaf
routes limited to the center. These two changes were not isolated.
The guest passed with the original isolated bridge. Both module tests
were temporary. Physical cleanup verified module and test namespaces
absent, unchanged kernel taint and removal of all four staging directories.

Core tests and vectors, native interop, roster boundaries, pair-scale,
symbolic checks and the negative control passed. Builds covered macOS
arm64, Windows amd64 and arm64, Linux x86-64 and arm64. Guest tests cover
offline redemption with a wrong seed, restarts, tampering, replay, creator
return and withdrawal, IPv4 and IPv6 path switching, two filtering NATs,
member relay on endpoint-dependent mapping and encrypted discovery.
The helper test now waits for a fresh notice after restart. The harness
allows a confirmation lease plus a new notice and the full reservation
acknowledgement window. Earlier 15-second timeouts could expire first.

Open limits include one reservation at a time, a trusted persistent
redeemer, partition-delayed revocation, fixed padded sync transfers and
linear driver lookup. At 16, 17 and 100 slots the host fixture measured
126, 128 and 354 ns per lookup, seal and open. A restored or cloned
ledger is outside the single-use guarantee. The symbolic model covers
only the stated abstraction. The native admission protocol needs independent review
before stable promotion.

### Preview preflight

The final bind ordering passed a fresh IPv4-only four-platform run.
After restarting a Mac process lost with its management connection,
the Linux issuer disconnected before Windows joined via OpenWrt.
The two directions delivered 96/100 and 100/100, then 100/100 each.
Mac vault recovery and withdrawal reached the remaining peer. Core
tests, legacy pairing, the historical checklist and size checks passed.
A local review covered grant scope, signatures, durable spend ordering
and pair confirmation. This is not an independent audit.

The ARM64 standalone archive reached 402,168 bytes against a 350,000
byte limit. Include a source revision link in place of the incomplete
duplicate source subset. Keep all notices and ship the managed guide.
Both release archives passed local size and checksum checks.

## Phase one field pass · codex/native-c-client · 2026-12-19

See [internet consent](../mesh/native/MANAGED.md#optional-internet-discovery-experimental),
[coverage](../mesh/native/MANAGED.md#coverage) and
[reproduction](../mesh/lab/README.md#managed-invitation-tests).
This supersedes earlier broker, recovery and device limitations where tested.
No Core or wire changes. No new library. Increment from the preceding
working tree, production C and headers only.

| Step | Added | Removed | Net | Increment ceiling |
| --- | ---: | ---: | ---: | ---: |
| 2. Opt-in discovery, parallel brokers and signed neighbors | 214 | 93 | 121 | 300 |
| 6. Recovery from the online member's verified roster | 5 | 1 | 4 | 30 |
| Total | 219 | 94 | 125 | |

Steps 1, 3, 4 and 5 have no additional production lines in this increment.
macOS arm64 measured 507432 bytes at deployment target 14.0. Linux and
Windows built for arm64 and amd64. The macOS native 100-member roster
and interop tests passed. Isolated managed IPv4 and dual-stack tests,
assisted filtering NAT, endpoint-dependent remapping and encrypted hints
passed. Tests include expired tickets, online recovery and fresh admission
after withdrawal, split egress, first broker unavailable and traffic after
service shutdown. The relay transitions were forced only in the lab.

### Field sample

Counts are completed admissions over delivered fresh invitations. Grouped
by observed egress and device pair, with repeated sites and revisions.
No aggregate traversal target. NAT behavior can vary by destination.
The management channel delivered tickets and a separate locked recovery
backup. No firewall changes, manual endpoint hints or data forwarding.

| Inviter to recipient | Two observers with signaling | Four observers with signaling |
| --- | ---: | ---: |
| Split egress Linux to split egress Mac | 0/2 | 2/2 |
| Split egress Linux to upstream NAT router | 0/1 | 2/2 |
| Upstream NAT router to restricted Windows | 1/1 | untested |
| Upstream NAT router to split egress Mac | 0/1 | untested |
| Recovered Mac to restricted Windows | untested | 2/2 |
| Split egress Linux to restricted Windows | untested | 1/1 |

These include two four-device sequences and one DNS trial with the
four-observer preset. The final sequence and DNS trial used the opposite
member in even rings. See [separate IPv4-only diagnostics](kb/experiments/E054-device-acceptance.md).
Admission does not certify application traffic. The previous Windows
and Android failures below remain in the record.

- Linux and Mac passed three inner pings each way on direct IPv4.
  A single OpenWrt to Mac TCP stream passed 440 matching 1024-byte
  echoes through Linux creator shutdown, failed password, online vault
  recovery, Windows admission and withdrawal. Both remaining online
  members applied revision five. Windows retained revision four,
  lost verified paths and received zero of three ping replies.
  Before withdrawal the router and Windows selected IPv6 then IPv4.
  The router received 100/100 unique datagrams and Windows 98/100.
  The loss is unexplained. This mixed trial cannot certify IPv4-only
  traversal. See the separate IPv4-only results below.
- Windows x64 Wintun to Linux x64 used direct IPv4. An isolated harness
  ran the product exit DNS routine on the temporary adapter. Linux
  saw both the root NS probe and a fresh test A query. Windows
  getaddrinfo returned the fixture address without specifying a server.
  DNS and default/split routes matched before and after removal. This
  checks system resolution without changing the whole IPv4 exit.
  It does not establish exclusive resolver use. All four devices had
  temporary processes and homes removed. No new driver or trust changes.
- Open work includes precise historical E054 attribution, additional
  independent sites and full field coverage of the runtime matrix.
  No conclusion on a general success rate or mobile handoff. The
  phase two trust change remains a proposal.

## Additional IPv4 field pair · codex/native-c-client · 2026-12-19

A fourth Windows device on a different observed public IPv4 exit used
a fresh invitation with the same OpenWrt peer. Both clients ran with
IPv6 excluded from managed discovery and transport. Two STUN observers
agreed at each end. Encrypted signaling assisted setup. Both endpoints
reported direct IPv4 before and after traffic. After the signaling
window and warmup, OpenWrt received 100/100 unique 1024-byte datagrams
and Windows received 98/100. The two missing payloads remain unexplained.
One run, no retransmission or reliability claim. Windows used Wintun.
Both test homes and sessions were removed. No production code change.

## IPv4-first admission and direct paths · codex/native-c-client · 2026-12-19

See [configuration and disclosure](../mesh/native/MANAGED.md#optional-internet-discovery-experimental)
and [isolated reproduction](../mesh/lab/README.md#managed-invitation-tests).
This increment adds about 373 net Mesh C/header lines to the previous
working tree. No Core changes or new linked libraries. macOS arm64
measured 507032 bytes. No fixed public provider. Review the new
address envelope and MQTT parser before shipping. Neither has a proof.

- Five authorized devices obtained ten usable responses from two STUN
  observers. The observations agreed per device and all five external
  ports differed from the bound port. STUN-only IPv4 admission succeeded
  in two of three initial attempts. No application traffic was credited.
- Three fresh Windows to OpenWrt pairs at **one site pair** used IPv4
  only. No firewall, gateway, prior roster, volunteer or data relay.
  The management channel delivered only the private ticket for enrollment.
  Two interchangeable public MQTT test brokers were used across runs.
  Initial direct application checks passed on two pairs. One older
  Windows device completed admission but received zero payloads in both
  directions. The other two each received 100/100 distinct 1024-byte
  UDP payloads per direction after warmup. A separate Android recipient
  completed IPv4 admission but lacked tunnel privileges.
- A 16-second stagger in isolated double NAT reproduced the first
  window timeout. Allow one lease for startup and one for the exchange,
  closing early after proof. Both the staggered lab and the failed
  field pair then passed. The latter received 100/100 each direction
  after the exchange window using the same broker. Its retry admitted
  before a broker hint was logged. The transport did use encrypted
  hints. NAT state may have persisted across attempts. The field cause
  is unconfirmed. Only the failed pair reran on this timing change.
- Fresh pair challenges avoid a clock dependency for transport hints.
  An older device with about 35 seconds of skew rejected a short ticket.
  A longer ticket worked without changing system time or expiry checks.
  Dual-stack field runs previously selected IPv6. Two early receive
  windows ended at 83/100 one way. Longer receive tails passed both ways.
  Report these separately from IPv4-only trials.
- Linux lab checked conflicting observations, one missing observer,
  corrupt messages, a STUN-only negative control and 100 TCP echoes
  after both services stopped. Managed IPv4 and dual-stack suites
  passed, including live TCP across IPv4 loss, IPv6 and return. Both
  volunteer NAT cases and the macOS 100-member roster test passed.
  Built macOS arm64, Linux and Windows arm64/amd64. Field Windows used
  Wintun. Temporary device homes were removed. No kernel acceptance,
  broad traversal rate, endpoint-dependent direct success or automatic
  broker failover is claimed.

## UDP first contact · codex/native-c-client · 2026-12-19

[Enrollment behavior](../mesh/native/MANAGED.md#authority-and-exposure)
and [isolated tests](../mesh/lab/README.md#managed-invitation-tests).
This increment adds 296 and removes 36 production C/header lines
(net +260 against 300 planned). No new dependency or Core wire change.
The macOS arm64 client is 489752 bytes at deployment target 14.0.

- Direct invitations now try authenticated UDP alongside TCP on both
  families. A return cookie precedes reassembly. One application and
  the existing encrypted roster use authenticated, bounded datagrams.
  The receiver retries missing blocks. Both transports use one signing
  and commit path. Assisted admission still uses the volunteer stream.
  These additions have no independent proof or security audit.
- Field build on five authorized devices, fresh recipient homes and
  only the private invitation exchanged. No port mapping, firewall
  exception, public service or preinstalled roster. Six attempts across
  one Windows/OpenWrt network pair (three devices, both directions)
  received no authenticated UDP challenge and failed TCP admission.
  Every ticket carried a global IPv6 hint. The cause of non-delivery
  remains unknown. Two additional attempts involving an Android shell
  also failed. One had no eligible candidate and the reverse never
  authenticated. The shell cannot create a tunnel. Do not infer a
  traversal rate or a specific filtering device from these samples.
- Separate Windows 7 to Windows 11 LAN control admitted via UDP IPv4.
  Bidirectional application datagrams validated 100/100 and 98/100
  1024-byte payloads. ICMP replies were 0/4 and 4/4 respectively.
  Wintun and router test sessions ended. All five temporary homes were
  removed. Later stream handling and fallback fixes ran in the lab only.
- The managed IPv4 test exposed a stalled standby TCP candidate after
  a simulated direct outage. With a live member relay, retire redundant
  standby TCP after UDP verification and expire silent TCP after two
  managed notice intervals. Both IPv4 and IPv6 managed runs then passed
  UDP admission under loss, invalid probe silence, TCP fallback, live
  roster edits, relay and direct transitions, shutdown and recovery.
  Both IPv4 NAT tests passed with a consenting member and at least
  100 TCP echoes each. Both unassisted cold controls stayed unreachable.
- Built macOS, Windows and Linux on arm64 and amd64. Both Mac roster
  suites, native interop, Core tests and E047 vectors passed. Physical
  Linux and cross-network UDP admission remain open. A single invitation
  cannot convey the recipient's address back when every inbound path is
  blocked. Detect first packet delivery separately from authorization
  and tunnel traffic in the next field run.

## Automatic traversal and enrollment · codex/native-c-client · 2026-12-19

This entry supersedes the direct-only admission and provider limits
below. See [the runtime matrix](../mesh/native/MANAGED.md#coverage)
and [reproduction](../mesh/lab/README.md#managed-invitation-tests).
The historical 47 include 35 runtime items, four project milestones,
four allocation experiments and four defensive reviews. Runtime wiring
and field acceptance have different status.

- Increment since the managed preview is +538/-78 production C and
  header lines, net +460 against the additional 500-line ceiling.
  The macOS arm64 client measured 489592 bytes with deployment target
  14.0. No new dependencies or Core changes.
- AXI6 direct tickets remain supported. Assisted AXI7 tickets add a
  consenting member's address hints. Registration is admin-signed and
  tunnel-bound. The volunteer forwards an encrypted application and
  response, then closes the temporary listener. It sees both endpoints
  and can interrupt progress. The admission exchange, new path probes
  and volunteer handling require independent security review.
- Managed groups now race address families, rotate additional creator
  hints, challenge unknown NAT sources, run member Binding checks and
  coordinate observed UDP, TCP and eligible ICE paths through a volunteer.
  Private local policy can authorize a gateway or owner-run TURN service.
  Neither was enabled in the field. No implicit third-party endpoint.
- Tested two isolated Linux arm64 userspace WAN topologies with no
  internet access. Both fresh two-device controls failed without a
  reachable contact. Both assisted cases rejected the altered bearer,
  admitted the new member using only the ticket and exchanged at least
  100 matching 1024-byte TCP echoes per case. Direct traffic survived
  volunteer shutdown in the first. Endpoint-dependent UDP mapping plus
  randomized TCP mapping required relay in the second. No successful
  direct path was logged between the two NATed peers in that case.
  The helper was a reachable existing member. The inviter already
  belonged to the group and restored the admin vault before inviting.
- Field cold starts with the earlier build yielded 0/4 successful
  admissions on one pair of networks. Three Windows inviters to OpenWrt
  and one reverse attempt. No preloaded recipient roster, no firewall
  change, no forwarded ports, and no reachable invitation volunteer.
  Four temporary device homes and test processes were removed. Android
  was excluded due to the previous tunnel permission failure. Later
  observation, policy and cleanup changes were retested in the lab only.
- Built macOS, Windows and Linux on arm64 and amd64. Both macOS roster
  tests passed with 100 legacy members. Native interop, rejection of malformed local
  policy files, Core vectors and tests, managed transitions and
  live roster regressions passed. The first translated macOS build
  required an explicit x86_64 compiler target.
- Open work includes real assisted cold starts, independent NAT samples,
  full live interface refresh and second-IP filtering, managed mapping
  and TURN success and release with real services, mobile handoff, and
  E054 diagnosis. Without a reachable address, an existing consenting
  helper or a return channel, bootstrap remains blocked. Do not count
  historical roster distribution or laboratory echoes as field success.

## Managed Mesh preview · codex/native-c-client · 2026-12-19

See [operations and limitations](../mesh/native/MANAGED.md) and the
[phase two proposal](mesh-phase-two.md). Mesh format 6 adds enrollment
and synchronization. Core and E047 vectors are unchanged. This preview
supersedes the dependency and format notes below for managed groups.

| Production C and headers | Added | Removed | Net | Planned ceiling |
| --- | ---: | ---: | ---: | ---: |
| Windows address readiness | 21 | 1 | 20 | — |
| 1. Argon2id vault and automatic addressing | 129 | 3 | 126 | 500 |
| 2. Signed hints, probes and relay discovery | 189 | 29 | 160 | 600 |
| 3. One-use invitation and shared command routing | 178 | 6 | 172 | 300 |
| 4. Acceptance | 49 | 0 | 49 | 500 |
| 5. Managed roster, live sync and withdrawal | 291 | 29 | 262 | 700 |
| 6. Administrator recovery | 23 | 0 | 23 | 250 |
| Total | 880 | 68 | 812 | — |

Shared helpers counted once. Excludes tests, build files and third-party
code. Pinned Argon2 C 20190702 added about 17.8 KiB in isolation.
The macOS arm64 client grew from 434360 to 472184 bytes across builds
with different deployment targets. Review administrator exposure before
release. The seed and recorded rosters allow reconstruction of earlier
pair secrets. Rewrapping costs quadratic work. Old plaintext keys remain
sensitive. Offline groups can miss withdrawals and concurrent writers
can fork. No independent review of the new exchanges.

### Evidence

- Core tests and vectors passed. Built clients for macOS, Windows and
  Linux on arm64 and amd64. macOS native and translated legacy format 5
  tests passed with 100 members. Native interop and vault checks passed.
- Linux arm64 VM passed live membership regression and the managed
  three-member namespace lab without an external route. TCP survived
  admission, forced direct loss, volunteer relay, direct recovery and
  creator shutdown. A remaining member recovered management with the
  vault and current roster and withdrew the third member.
- Separate Windows x64 hardware passed kernel traffic with macOS,
  live add, LAN discovery and Wintun fallback after disabling the adapter
  (five lost probes, then four replies). Address readiness took about
  3.3 seconds. Explicit exit DNS queries passed and missing resolver
  configuration was rejected. System-wide resolver preference remains
  unverified. Routes, DNS, temporary trust and driver were cleaned up.
  The original E054 one-way WAN failure remains unexplained.
- Field sample covered one pair of networks. Three Windows machines
  behind one restricted IPv4 exit reached one OpenWrt arm64 router
  behind carrier NAT via authenticated IPv6. Android enrollment worked
  but the shell lacked tunnel access. No firewall changes or external
  path service. Management tooling distributed initial signed rosters
  and collected results. Interactive invitations were tested on LAN.
  All five test directories were removed.
- Initial ICMP replies covered 5 of 12 directions. Bidirectional 1024-byte
  UDP over the tunnels covered all six cross-site directions (295/300).
  A later pair saw 36/50 each way. Startup probe backoff was shortened
  for signed hints while retaining authenticated path validation. Two
  Windows peers and the router then received 189/200 cold and 197/200
  warm. These are packet counts. One network pair cannot establish a
  traversal rate. A withdrawal supplied only to the router propagated
  to both remaining Windows peers. The withdrawn peer using stale state
  received 0/4 replies after restart. Final recovery and initialization
  edits were checked locally and in the VM without a further field run.

### Open acceptance

Repeat cold cross-site invitation without manual roster distribution.
Admission still needs TCP reachability to the inviter. Test isolated
IPv4 double NAT, real relay transitions and Linux hardware. Integrate
remaining runtime paths and measure independent network pairs by type.
Keep relay consent explicit. Never assume a reachable outside service.

## One C Mesh client · codex/native-c-client

Linux (including OpenWrt), macOS and Windows build the same Mesh sources.
Windows passes edits on the engine thread to the shared live membership
code. No additional membership format, wire version, relay or cryptographic
dependency. Shared endpoint resolution reduces the counted core from
9,784 to 9,774 lines. Protocol remains at 1,687. OpenWrt packages add
procd, persistent state and firewall integration to the Linux binaries.
Their managed zone redirects DNS addressed to the signed exit itself
to the existing listener. Upgrade the gateway before using exit mode.

Local verification on preview builds:

- Six ZIPs and twelve Linux packages passed checks. Both OpenWrt package
  formats on both architectures matched the Linux client, engine and Mesh
  binaries. Temporary offline directories on OpenWrt arm64, an x64 OpenWrt
  derivative and general Linux x64 passed enrollment, tamper rejection
  and standalone profile checks. No live router service was replaced.
- Windows 11 x64 (Wintun fallback) to macOS arm64 (kernel) passed direct,
  member seed and relay-only traffic, five replies per path after warmup.
  A cold direct handshake lost the first ping. Checked signed enrollment,
  tamper rejection, status including addresses and standalone profiles.
  Windows arm64 was cross-built only. The test used existing driver
  packaging assets and did not install a Windows driver.
- Linux arm64 VM passed three-node traffic, signed live edits with TCP
  continuity, member forwarding after hub loss, exit DNS rejection, route
  installation and teardown. The exit test substitutes the host resolver
  setter and uses a local DNS fixture. Linux and macOS arm64 passed the
  packaged console checks and 48 pairing cases each. Both Mac builds
  passed 100-member enrollment, x64 under Rosetta. Core tests, E047
  vectors, sanitizer and signed updater checks passed.
- Outstanding device tests include Windows kernel operation, runtime
  driver loss, Windows live edits, LAN and exit DNS, actual router upgrade,
  link over SSH, host resolver selection and full WAN traversal on each OS.
  Windows reload uses Ctrl+Break. Use the bundled CLI for driver retry.

## Native C client · codex/native-c-client

The terminal, action menu, Mac link flow and optional macOS engine
updater now use C. The updater preserves the signed manifest and cache
formats. Embedders must switch to the [C API](../app/engineupdate).
The release pipeline compiles C for all six client targets without Go.
There is no E047, membership, KIF or driver change. The size gate remains
1,687 protocol lines and 9,784 total.

Removed the optional DERP transport and retired historical check 45.
The [active checklist](../mesh/README.md) counts the existing consenting
member relay once (47/47). A member opts in with `--share-relay`. Other
members use `--via-member MEMBER_IP`. These paths require connectivity to
the volunteer. No automatic third-party relay or new relay protocol.

Verification used local test ZIPs with the new client and Mesh and
available platform artifacts. All six archives passed integrity checks.
Core tests, vectors, client sanitizer checks, checklist and signed updater
fixtures passed. macOS arm64 passed both live kernel handshakes, PTY
restoration, menu, pairing and signed roster checks. Linux arm64 passed
the bundled client suite, namespace traffic, three-node LAN, menu and
service tests. With direct UDP blocked the original TCP connection
survived hub shutdown via the existing member relay. Linux x64 and
macOS x64 under Rosetta passed offline pairing and signed enrollment.
Windows x64 passed CLI profile creation, pairing, peer changes and status
invocation. Windows arm64 was cross-built only. Windows live tunnels,
Mac to physical gateway provisioning and live feed installation were
not tested in this change. Release automation publishes the preview.

## Carrier and handoff acceptance · codex/mesh-field-evidence

[Checklist](../mesh/README.md) 48/48 including four milestones, four
defensive reviews and the lab-only measurements. This count does not
establish a traversal success rate. [Field evidence](../mesh/research/README.md#native-measurements)
closes 31 and 40. Across two access networks the predictor added no
matches. The native userspace tunnel delivered 200/200 echoes across
four physical path changes. The single-initiator run verified no new
handshake during either transition. The test selected both paths
explicitly. Automatic path selection and kernel handoff on those devices
remain unverified. No runtime or protocol changes in this follow-up. `make test` passed,
including carrier replay and checklist consistency.

## Mesh field checks · codex/mesh-field-evidence

[Checklist](../mesh/README.md) 46/48. Two independent public routers
passed native STUN and two-way E047 on the same UDP sockets (04, 05).
The [allocation experiments](../mesh/research/README.md#native-measurements)
measure 28–30 in a closed loopback fixture. No predicted destinations
are probed in production. A read-only helper review found assignments on
two of four gateways. Item 33 remains a defensive review only.

For 45 the bundled CLI uses the upstream DERP client with an ephemeral
transport key. The native candidate exchange authenticates relay routes.
No change to E047, enrollment or default paths. The Linux arm64 WAN lab
kept an inner TCP stream and handshake timestamps across relay shutdown,
restart and subsequent hub loss with UDP blocked. TCP simultaneous open,
gateway roaming and alternate-interface ICE also passed. The latter saw
a 1,160.86 ms maximum gap. This was an isolated interface change.

Items 31 and 40 were open at this checkpoint. See the follow-up above.
The standalone Mesh archive has no CLI relay helper. macOS Mesh built
but did not run the relay test. CLI builds passed for Linux, macOS and
Windows on amd64 and arm64. Windows has no Mesh runtime. Core tests,
vectors, Go tests, race tests, vet and checklist checks passed.
E047 size stayed at 1,687 protocol and 9,784 total lines.

## Mesh reachability · codex/mesh-reachability

[Checklist](../mesh/README.md) 40/48. Items 02, 03, 08–14, 20, 22,
24, 25, 36, 44, 46 and 48 passed isolated Linux arm64 checks. The
ordinary release workflow publishes a numbered preview from main.
No E047 packet, policy encoding, KIF version or AXIS Core version change.
The size check counted 1,687 protocol and 9,784 total lines. Device teardown
wipes the complete inline peer allocation once, including slot keys.

A new signed map rotates every pair secret. Previously a prefix edit
required removing the peer or retaining obsolete admission keys.
The managed tunnel now replaces future handshake credentials and
resynchronizes kernel prefixes while keeping established traffic keys.
Linux flushed peer routes when the last local address was removed.
Install the replacement address first. The signed live test covers
admission, renumbering, removal, rollback, tampering and readmission
without changing either A–B handshake timestamp or reopening TCP.
Live edits use static format 5 host routes within engine capacity.

Path checks share the existing Mesh bridge, signed membership and
seed login. The seed passes pair-encrypted TCP and ICE offers. UPnP
uses miniupnpc. ICE and UDP TURN use libjuice. Both libraries are
pinned and linked into the executable. The TURN adapter sends a
zero-lifetime refresh before libjuice closes its socket. The server
confirmed both releases in the fixture. Late ICE offers sometimes
label an already observed tuple peer-reflexive. Accept the exact
authenticated tuple only. Connection tracking can outlive deleted
DNAT rules, so the recovery test clears both.

Initial WAN stress runs saw early key changes. A tick timestamp
taken before the session lock could predate a concurrent send and
underflow elapsed time. Sample under the lock. The complete rerun
passed, but the specific cause of each prior rekey was not traced.

Validation included core tests and vectors, CLI race tests, Mesh
checklist and enrollment tests, the macOS arm64 build and 100-member
roster, both Linux archive checksums and license staging. The Linux
arm64 VM passed 15 LAN traffic checks, 70 hybrid ping replies, both
live roster data paths and the [WAN matrix](../mesh/lab/README.md).
Physical routers, carrier NAT, public IPv4, Wi-Fi/cellular handover,
macOS live routing and Linux amd64 live traffic remain unverified.
Windows Mesh remains unavailable. No field success rate is inferred.

## Agent guidance · codex/unified-axis

Read [E047](spec/axis-e047.md) for current protocol requirements. It
supersedes conflicting v3 and v2 assumptions in older entries. Release numbers
are independent of wire versions. Check the current branch before
applying historical status or exceptions.

The guidance now distinguishes isolated experiments from adoption. All
six guidance links resolved. Three paired runs of ten simulated tasks
retained the architecture and device acceptance gates. Effects on real
engineering tasks remain unmeasured. No runtime changes.

## Mesh IPv4 observations · codex/mesh-observations

Items 18, 19 and 21 bring native Mesh to 23/48, including milestones
and defensive reviews. The previous UDP observation could advertise a
working address but could not distinguish a missing outbound packet
from an unconfirmed reply. Optional --check-udp reports the previous
round on the existing authenticated stream. With --filter-ip a listener
sends two source-specific, token-bound controls after return confirmation.
Results are diagnostic only. No new connection mode, route authority,
membership format or E047 change. Native C and headers grew by 129 lines
outside the core budget. The count remains 1687 protocol and 9785 total.

Linux ARM64 VM runs of mesh/lab/wan.py --diagnostics kept a live TCP
flow and both handshake timestamps through five checkpoints. The fixture
separately blocked outbound and return traffic and varied the two source
filters. In --hairpin both translated forwarding directions carried
traffic after hub shutdown. NAT chain counters only count binding setup,
so the test reads forwarding counters. Both tests passed again from the
packaged binary. Default WAN, reverse and IPv6 regression runs passed.
All 15 three-node checks passed, including UDP confirmation through a
volunteer member with no dedicated hub.
Mac ARM64 and Linux ARM64 enrollment and rejection checks, make test,
the Mac build and both Linux package builds passed. Field behavior,
physical routers, Mac diagnostic traffic and native AMD64 remain open.

## Unified Mesh · codex/mesh-unified · based on fc74729

The old client selected a separate blocking loop for each entry point.
It also installed pair and group routes independently and required a
separately signed hub to introduce members across networks. One connect
parser, route installer and event loop now serve both signed formats on
Linux and macOS. Keep up and join as input aliases. Add discovery sources
to this loop. Keep tunnel authentication and data processing in the core.

An ordinary member can opt in with --assist. Other members can pin
one or more --seed addresses to roster identities. This reuses the
authenticated TCP stream, UDP observations and encrypted relay. Member
control uses a domain-separated pair key because both ends also run a
tunnel with the same identities. Dedicated hubs keep the original wire
and key schedule. LAN discovery stays scoped to a trusted interface.
The introduction and forwarding scope is one shared contact at a time.
There is no automatic propagation between separate seed groups. Format 4
and 5 and the LAN beacon capacity stay unchanged. Exit and subnet routes
still need stable outer endpoints. See mesh/native/README.md.

Linux ARM64 VM with a matching kernel module passed 70/70 probes in
mesh/tests/hybrid.sh. A packet trace showed why a direct peer could
handshake yet lose traffic when a seed failed. Data lanes use additional
UDP ports. Both bridge directions now share the lane check. A three-node
trial timed out during concurrent tests. The root cause was inconclusive.
LAN-only peers now install on verified discovery, avoiding an empty path
and a remove/add cycle. Two final runs passed 15/15 each, including a
volunteer relay, backup seed, relay loss and offline LAN bootstrap. A
mixed run with fc74729 passed 9/9. All seven isolated WAN lab scenarios
passed with the legacy hub. Native enrollment and negative tests,
core suites, Go race tests and Linux and Mac terminal actions passed.

On Mac ARM64 and Linux ARM64 VM the direct pair passed 10/10. With
member introduction, one initial probe timed out before the next 10/10
passed on kernel paths. This is not lossless cold start. No physical
OpenWrt, Intel Mac, public WAN or large simultaneous group acceptance.
No Windows Mesh client. C sources and headers grew by 79 net lines.
The E047 count remains 1687 protocol and 9785 total. No budget change.

## Hybrid AXIS and Mesh · codex/mesh-hybrid

AXIS v13 managed tunnels bypassed the kernel. Mesh now uses the Core
auto policy and synchronizes live peers under the device lock. On detected
driver loss the supervisor restores exit settings and reopens the signed
network once in userspace. Reconnection can interrupt traffic. KIF 247
has 16 peer slots and per-peer source checks. Larger direct groups and
clients selecting an exit across overlapping routes retain the full
userspace table. Regular Windows profiles can use Wintun. Windows has
no Mesh client. No change to E047, KIF or membership formats.

Hub tests exposed two existing failures. E047 needs the signed peer list
at HELLO, before CONF. The loopback bridge must also receive authenticated
data lanes from ports other than the control port. Both paths were fixed.

Core tests, Go race tests, Mac client and roster checks passed. In a Linux
ARM64 VM mesh/tests/hybrid.sh passed 60/60 probes across missing driver,
direct and LAN before and after live interface removal, and two active
nodes in a 100-member signed group with a loaded driver. Mac ARM64 and
Linux ARM64 VM both used kernel tunnels and passed 10/10 probes. Native
interop, three-node restart and all seven WAN lab modes passed. Windows
AMD64 and ARM64 cross-built. Physical OpenWrt, Windows runtime, native
Intel Mac, Mac driver loss, exit DNS through a failure and concurrent
100-node traffic remain open. Keep this a preview. Principle 11 measured
1687 protocol and 9785 total, one below the existing total limit.

## AXIS Core · codex/axiscore-release · axiscore-v0.1.0

The public SDK has its own tag sequence and defaults to auto. Application
release numbering, managed Mesh defaults, E047 and KIF 247 are unchanged.
The old forced path could exit on an absent driver or ignore failed counter
reads indefinitely. Auto now tries userspace once with fresh sessions.
Windows requires a virtual interface independent of AXIS NDIS. Wintun
provides that I/O. The SDK exposes direct C primitives and a blocking
launcher for the hybrid executable. See packages/axiscore.

Approved principle 11 extension only for this work. The original totals
were 1687/9464. The measured 1687/9786 includes 322 net new lines for the
SDK, reconnect handling and Windows I/O. No protocol allowance was added.
Core tests and vectors, Mesh Darwin build, both Windows service builds,
eight target SDK builds and sixteen consumer links passed. Linux ARM64 VM
network namespaces passed 30/30 probes each with glibc and musl executables
(no driver, kernel pair, then one live interface removed). Mac ARM64 kernel
to Linux ARM64 userspace passed 10/10 directly and 10/10 via the library
launchers. Mac Intel library smoke ran in translation. Windows runtime,
physical OpenWrt, x86 hardware, Mac driver loss and sustained load remain
open. Test-signed or experimental drivers are separate. Keep this a preview.

## Signed direct groups · codex/direct-roster

Format 5 binds endpoints, names, exit authorization and individual
encrypted rows under one signature. Format 4 keeps its exact transcript.
Direct membership needs 99 other slots at 100 devices. Install host routes
first and freeze edits when the last peer claims the default. The 24 KB
observed status exceeds Darwin's 8 KB socket default. The bounded output
and send buffer now cover the larger roster. Wire and KIF unchanged.
Core tests, vectors, size check (1687/9464), both static builds, Go race
and vet, 17-member hub regression and 100 enrollments with 50 exits passed.
On one Mac and two Linux VMs, three sessions reported all 99 peers.
With only documentation prefixes and a test DNS suffix substituted in
a lab build, selecting A then B returned the matching DNS and forwarded
HTTP responses from separate network namespaces. Other member routes
remained usable. Full physical deployment and simultaneous load from
100 devices are unverified. See the direct group guide for limits.

## Exit DNS · codex/exit-dns

The Mac binds a DNS check to the tunnel and temporarily prefers the signed
exit's resolver. Managed OpenWrt gateways reuse dnsmasq on the tunnel.
No core, wire, membership or device-name changes. Mac to Linux VM traffic
passed both directions, UDP and TCP queries returned a fixture specific
to the gateway, and the system resolver returned it and restored its prior
configuration on exit. Without a listener, the real exit command failed
before installing default routes. Pair tests, Go tests, gateway mocks,
package hook checks and OpenWrt dnsmasq syntax passed. [v12](https://github.com/Zichao-xu/AXIS/actions/runs/50214564685)
published at fd368d9. Both ARM64 downloads matched checksums. The signed
OpenWrt package and index verified with an existing gateway trust key.
An isolated apk upgrade from v11 retained fixture state and refreshed
the mock init service. Two independent signed pairs resolved distinct
fixtures and passed HTTPS over routes narrowed to test prefixes in a
lab build. The released Mac client rejected an exit without DNS.
Physical upgrade and off-site browsing remain unverified. See [selection beyond a pair](exit-selection.md)
for scale and migration requirements. Existing GUI bundles need their own
Mesh client refresh.

## Two-member gateway preview · codex/mesh-mvp

The macOS CLI and OpenWrt launcher use signed Mesh format 4 and the
existing managed userspace engine. No wire, driver or core changes.
The Linux discovery and hub commands remain available. Mac-to-Linux VM
tests passed both directions (six replies) and a routed loopback (two).
Core tests and vectors, Go race tests, vet, dual Linux builds, enrollment,
conflict rejection and a mock gateway enable/repeat/off passed.
[v10](https://github.com/Zichao-xu/AXIS/actions/runs/50203240046)
published all six feeds. A Mac linked to a physical OpenWrt router after
the signed apk upgrade. Both directions passed (five replies), as did
a routed LAN host (three replies) and HTTPS over the IPv4 exit with an
observed tunnel SYN. Both split routes disappeared after exit. A separate
virtual network passed bidirectional forwarded traffic. Boot enabled,
reboot untested. The public address test originated on the same LAN.
Off-site ingress remains unverified. The v10 client rejected the managed
local identity field in status replies. The follow-up reader passed
live handshake, route and byte counter checks and malformed reply tests.
[v11](https://github.com/Zichao-xu/AXIS/actions/runs/50204075822)
published at 42bda0d. The verified macOS ZIP and signed OpenWrt upgrade
retained the same roster. Five more bidirectional probes passed and the
released client showed handshake and traffic. The router executable and
three launch scripts were byte-identical across this upgrade. The router
service stayed enabled and running. The Mac returned to its original routes.
See the [gateway guide](../mesh/native/README.md#link-a-mac-and-openwrt)
for scope and limitations.

## macOS engine feed · codex/macos-engine-updates

The Pages publisher checks the Apple silicon engine against the release
checksums and signs its tag, digest and tagged wire/driver versions.
The app update client stages verified engines and retains the previous
compatible engine until startup succeeds. No protocol or driver changes.
Go race tests and vet passed. A temporary RSA key signed v8 metadata
accepted by the client. Altered bytes failed publication. Xtrim v8 tests
passed local macOS userspace and kernel-to-userspace traffic. [Manual v8 sync](https://github.com/Zichao-xu/AXIS/actions/runs/50195493987)
and [automatic v9 publication](https://github.com/Zichao-xu/AXIS/actions/runs/50195023728)
both passed at 94e61a7. [Xtrim v51](https://github.com/Zichao-xu/Xtrim/releases/tag/v51)
shipped at 87dbdaa. Its native view and API in an isolated harness
verified the live v9 update from the v8 baseline. A separate live download
activated v9 on the kernel path and exchanged traffic with a v8 userspace
peer on the same Mac. Both reported protocol 247. No driver replacement
or cross-device deployment was tested.

## E055 · E047 integration · codex/unified-axis · c2ee76a + local edits

After reboot the loaded physical Mac driver UUID matched the installed
extension and the executable hash matched the E054 build. Kernel mode
to the OpenWrt userspace reference passed a forced challenge and 135/135
echoes each way across rekey. Both Mac status paths passed. Temporary
peers were removed. The matching Mac extension and previous backup remain.

Integrated wire and kernel interface 247 locally. Upgrade services, drivers
and peers together. Retain signed v3 enrollment. No downgrade path.
The [vectors](spec/axis-e047-vectors.txt) cover inner and on-wire exchanges.
Mac and all four x86 tiers matched. Same-version fixtures passed and both
mixed directions stayed silent. Core tests, internal E047 review, Windows
x64 and ARM64 client builds, Go race tests and vet passed. Reviewed counts
are 1,687 protocol and 9,464 total lines, both at the E052/E053 ceilings.

Mesh built for Linux amd64 and arm64. Separate stale wire and interface
fixtures each failed packaging as required. The arm64 guest passed signed
enrollment with 17 nodes plus hub, tampering and revocation checks, eight
three-node traffic checks and client traffic. Three Mesh unit tests passed.

No release or downstream rollout. Previous single-sided WAN failure
remains unexplained. No extended soak or physical Windows ARM64 test.
Fixed packet sizes and offsets remain visible. See E054 below for the
earlier device results. Its pending Mac and integration steps are closed.

## E054 · Windows and public WAN · codex/unified-axis · c2ee76a + local edits

[E054 observations and outstanding checks](kb/experiments/E054-device-acceptance.md).
Driver-only branch codex/e047-driver at 5bc88a0. Windows x64 physical
kernel and bidirectional public WAN trials passed 270/270 each across
rekey. One-sided WAN setup failed. Windows test package and trust
changes were removed. macOS extension backed up and replaced on disk.
Manual approval, reboot and physical Mac kernel verification remain.
Use the E052 service stack, never the partial driver branch as a
release. Retain vector and Mesh checks during integration.

## OpenWrt kernel acceptance · E053 · codex/unified-axis · c2ee76a + local edits

[E053](kb/experiments/E053-openwrt-kernel.md) fixes both Linux UDP
release calls for the target kernel signature. Six shared platform
lines bring totals to 9,319 and 9,464. The E047 delta remains 145.
Stock core and vectors passed. Linux 7.0 VM echoes passed 12,800/12,800.
OpenWrt 7.3.1 physical kernel to Mac userspace passed 270/270 across
rekey and 30/30 after restarting the Mac test service on a new port.
Test module and interfaces removed. No production integration.
Mac and Windows kernel trials, physical WAN and sustained use remain.

## E047 size decision · codex/unified-axis · c2ee76a + local edits

The owner authorized an increase subject to review. [Principle 11](PRINCIPLES.md)
now permits the measured E047 increment only. The [size comparison](../lab/privacy/e047-size.sh)
passed at 1,542 → 1,687 protocol and 9,313 → 9,458 total physical lines.
This supersedes the E052 size hold. No change to runtime or to device
acceptance. Physical driver tests, WAN and sustained use remain open.

## E047 device and size checks · E052 · codex/unified-axis · c2ee76a + local edits

[E052](kb/experiments/E052-e047-acceptance.md) shares tag truncation
and peer failure cleanup. Protocol 1,687 vs 1,542 lines. Core lower
bound 5,580 vs 5,435. Net +145 in each overlapping count. Preserve
readability. Neither original principle 11 limit is met.
Mac/OpenWrt userspace tunnels passed both timed runs. The revised
Windows fixture and Linux VM kernel passed. In a matched simulated
port change both v3 and E047 lost 15 probes per direction before
recovery. Physical kernel drivers, WAN and sustained use remain open.
No production integration or installed driver changes.

## Latest version only · E051 · codex/unified-axis · c2ee76a + local edits

Upgrade peers, service and driver together. Maintain one wire version.
No backward interoperability, negotiation or automatic downgrade.
The active version remains v3 until a replacement passes acceptance.

[E051](../lab/privacy/e047-compat.sh) applies a distinct lab KIF value
in a temporary E047 copy. The existing SET_DEV check suffices. Both
matching builds completed a challenged handshake and opened DATA.
Both mixed combinations rejected setup before bind. Seven synthetic
frames in each direction covering all six types were silent in the
userspace parser and host-compiled kcore. Native and ASan/UBSan runs
matched the [fixture hashes](../lab/privacy/e047-vectors.sha256).
These are regression fingerprints of a test control record and framed
datagrams on little-endian hosts. Physical drivers were not exercised.
Stock core tests and v3 vectors passed.

The UDP layout rerun delivered 2,048/2,048 messages in 1,024 setups.
E049 moved the initial key but revealed its position through the
public width encoding (67 short and 189 long). Close that variant.
E047 retains a fixed HELLO and public offsets. No production changes.
E050 size and device acceptance issues remain open.

## E047 review · codex/unified-axis · c2ee76a + local edits

[E050](kb/experiments/E050-e047-review.md) keeps wire 247 isolated.
The lab patch handles random failures, late rotation and receipt
exhaustion. Internal OpenSSL checks passed 128 exchanges. Native,
sanitizer and stock v3 suites passed. Three physical LAN pairs passed
78 setups and 1,314 app deliveries including timed rekeys. Linux arm64
VM kernel echoes passed 12,800/12,800. No external sign-off. Hold for
wire and driver compatibility, principle 11, physical driver trials,
WAN transitions and sustained use. Fixed HELLO and public offsets remain.

## Passive metadata decision · codex/unified-axis · c2ee76a + local edits

[E046–E049](kb/experiments/E046-continuity.md) closes the comparison
of fixed lengths, public offsets and cross-session disclosure. Prefer
E047 for independent review. It removes the two direct sequence signals
and avoids cache-dependent challenges at the cost of a fresh challenge
on warm starts under load. E049 varied initial lengths and offsets
while keeping the layout publicly parseable. No production change.

4,096 device simulations and 1,024 loopback UDP setups delivered data
both ways. Native and sanitizer runs passed, as did the unchanged v3
core and vectors. All 22 symbolic outcomes matched expectations within
the stated abstractions. Partial observations do not establish full-flow
unlinkability. Keep the lab patches isolated pending cryptographic
review, entropy failure tests, compatibility and device acceptance.

## Recovery and handshake trade-offs · codex/unified-axis · c2ee76a + local edits

[E044](kb/experiments/E044-slack.md) compared 47,564 simulated trials.
Relaxing the deadline helped duplex schedules. Sparse one-way feedback
and first-response ambiguity remain. [E045](kb/experiments/E045-flights.md)
ran four policies on 60 conditions. A measured CONF-only retry saved
four seconds in eight cases, with extra bytes on four latency shifts.
Keep it experimental. Core tests and vectors passed. E028 matched and
both new experiments matched under ASan/UBSan. Real paths, repeated
loss, rekey concurrency and driver behavior remain unverified.
Clarified evaluation criteria in the principles. No wire, timer or
deployment change. Fixed HELLO and visible receipt sequencing remain.

## P0-C metadata and lengths · codex/unified-axis · c2ee76a + local edits

[E042](kb/experiments/E042-metadata.md) checked 3072 simulated setups,
6144 data deliveries and 46 symbolic outcomes including controls.
The visible receipt number spans pairs and key rotations. Long-term
pair protection alone does not guarantee past metadata privacy.
[E043](kb/experiments/E043-budget.md) compared five layouts. The
paired build has one possible size common to both cookie states.
No wire change. Full-flow privacy and real paths remain unverified.


## P0 HELLO fields · codex/unified-axis · c2ee76a + local edits

[E041](kb/experiments/E041-fields.md) reviewed deployed mechanisms and
reran E040. All six summaries matched. Across 512 cookie retries only
four positions stayed constant within each build. Each retry retained
its original 1192-byte body. The paired field set leaves zero padding
room under the 1232-byte limit. Variable ordering does not guarantee
confidentiality. No wire change. Metadata secrecy and real-network
recognition remain unproved.


## P0 traffic visibility · codex/unified-axis · c2ee76a + local edits

[E040](kb/experiments/E040-visibility.md) reproduced stable handshake
lengths and directions in all six offline groups. Both nDPI versions
reported all 1,536 flows as Unknown and identified both WireGuard
controls. A public corpus shows first-length overlap for the paired
variant. Keep peer admission and passive visibility separate. Real
network classification and other transports remain unmeasured.
Lab only. No change to v3 or the silence rule.

## P0-B footprint · codex/unified-axis · c2ee76a + local edits

[E039](kb/experiments/E039-footprint.md) measured E033 + C + E037
without E038 in disposable copies. Scalar added 100 lines, parallel
150. Protocol totals 1642 and 1692 both exceed 1300. At 1024 peers
median rejection cost fell from 12.662 to 4.710 µs with the parallel
variant. Native device, handshake, core and mutation checks passed,
as did device and fixture checks under sanitizers and translated x86.
Stock vectors passed. No experimental wire approval, target driver
integration, production change or new size exception.

## P0-B1 predicted HELLO · codex/unified-axis · c2ee76a + local edits

[E038](kb/experiments/E038-predict.md) reused C and E037 with a
volatile next-HELLO marker. At 1024 peers warm admission plus refresh
estimated 2.563 µs versus B 2.426 and C 4.910. All 5120 local fresh
exchanges passed. Cache loss still needs a linear scan on the same
packet. Passive symbolic controls, sanitizers, E037 and stock core
tests passed. No production change. Filter ambiguity, dynamic roster,
active privacy and real network load remain open. Stop at warm-path
feasibility. No general sublinear cold identification result.

## P0-B2 sealed slot · codex/unified-axis · c2ee76a + local edits

[E037](kb/experiments/E037-biscuit.md) removed the CONF peer scan
in an isolated wire and Linux driver experiment. One candidate at
1–1024 pairs. At 1024 the median verification cost fell from 2398
to 13.3 µs. Three native runs, sanitizers, symbolic controls, stock
tests and vectors passed. Linux VM delivered 12840/12840 echo replies
including four leaf restarts. Guest copy removed and VM stopped.
No production edits. HELLO still scales linearly. Copied requests,
expiry, invalid load, size and cross-driver compatibility remain open.

## P0-B literature review · codex/unified-axis · c2ee76a + local edits

[E036](kb/experiments/E036-private-identification.md) screened seven
families against cold HELLO admission. None demonstrated all P0-B
conditions. The linear counting bound applies only to independent
candidate tests without a routing signal. Keep C as a reference.
After authenticated HELLO, a sealed pair reference in the biscuit
could avoid a second scan in CONF. Sizing and local links checked.
No wire change, new implementation, security proof or benchmark.

## P0-B scale · codex/unified-axis · c2ee76a + local edits

[E035](kb/experiments/E035-scale.md) closes the general throughput
claim. Native arm64 C delivered 97%, 93% and 48% of B at 16, 64 and
1024 peers in a repeat. All 6144 local pair trials and negative controls
passed across native arm64, translated x86-64 and Linux arm64 VM runs.
Linux kernel DATA with userspace admission delivered 38400/38400 echo
replies across A/B/C at 16 peers. E034 privacy regressions, symbolic
controls, 64-peer sanitizers and core tests passed as expected.
No production changes. Retain C for small-listener research only.
Native x86, physical devices, active privacy and concurrent handshake
load remain open. The disposable guest copy was removed and VM stopped.

## P0-B private lookup · codex/unified-axis · c2ee76a + local edits

[E034](kb/experiments/E034-private-lookup.md) compared two candidates
without a fixed lookup ID. For 1024 configured entries, valid lookup
and authentication took 2.277 µs for B, 4.656 for C and 3.443 for D
including in-memory refill. Prefer C as a research reference for shared
listeners. D reused IDs after rollback and stalled after 16 skips.
All 22 exchanges matched v3 simulation timing. Seven native runs,
ASan/UBSan, E033 regression, seven core suites and symbolic controls
passed as expected. Passive two-transcript scope only. No production
change. Multi-peer binding, other CPUs, hardware and real load remain
unverified. Prior replay limitations still apply.

## P0-B first-flight admission · codex/unified-axis · c2ee76a + local edits

[E033](kb/experiments/E033-admission.md) uses E022's admission and
retry questions as the working P0-B scope. Two pair gates stayed silent
on wrong secrets and matched v3 in 26/26 timing comparisons. Indexing
bounded MAC work at the cost of linkability. Valid copies still drew
replies. A fresh exchange restored delivery after duplicate suppression
at one extra RTT. No production changes or protocol approval.

Five repeats, ASan/UBSan, seven core suites and symbolic controls passed.
Open issues include binding the lookup to the final pair, versioning,
Mesh preconfiguration, overload parity, real paths and driver acceptance.

## P0-A boundary · codex/unified-axis · c2ee76a + local edits

[E032](kb/experiments/E032-boundary.md) closes this investigation
under its stated assumptions. Timely initiation without a signal
requires the same speculation in a healthy twin. First-flight address
authorization cannot establish current ownership after reassignment.
No candidate adopted. D008 remains a baseline with an open silence
conflict. Revisit only with a distinguishing observation or an explicit
change of target. No production changes.

Ten native repeats and ASan/UBSan matched. Seven core suites passed.
E031 loopback and symbolic controls reproduced. No hardware claims.

## P0-A return path · codex/unified-axis · c2ee76a + local edits

[E031](kb/experiments/E031-path-proof.md) matched or beat D008 in all
4742 phases given an exact external mapping event within one RTT.
Blind and stale controls failed. All 200 other-port UDP copies were
silent. Reassigning the same port elicited 50 replay and 50 unseen
HELLO replies. No copy installed a session. Address binding alone
cannot prove current ownership. No production change.

Two native and one ASan/UBSan run matched for the grid and UDP tests.
Seven core suites, eight earlier timed fixtures and both symbolic
runners passed their expected checks. E027–E030 outputs matched.
Independent mapping evidence, router NAT and drivers remain unverified.

## P0-A single-use credentials · codex/unified-axis · c2ee76a + local edits

[E030](kb/experiments/E030-ticket.md) ran 28452 simulated trials.
Single-use grants missed delivery within 1500 ms in 3235/4742 cases.
Per-packet serials tied D008 only across the full grid with ideal
zero-delay commits. A first copy still authorized a wrong-path reply.
Eight logical bytes per pair and direction exclude rollback protection.
No production change. Independent return-path evidence remains open.

Two native grids and ASan/UBSan agreed on macOS arm64. Process-exit
controls matched under sanitizers. Seven core suites and both symbolic
runners met expectations, including the wrong-path counterexample.
No physical power cut, real NAT, multi-lane or driver acceptance.

## P0-A authenticated requests · codex/unified-axis · c2ee76a + local edits

[E029](kb/experiments/E029-recovery.md) tested 28452 simulated cases.
Perfect clocks tied D008 in all 4742 comparisons. A 5 ms margin with
aligned clocks tied 2655. A copied request arriving first from a new
source still authorized a reply. Do not adopt. Added cost is 24 bytes
per business packet. No production or wire change this round.

The symbolic extension retained both forward secrecy queries under
later pair-secret disclosure. MAC-only uniqueness failed as expected.
Seven core suites, six earlier timed fixtures and the v3 model passed.
Two runs and ASan/UBSan matched on macOS arm64. No real NAT, driver,
clock or crash-persistence acceptance. Further work needs independent
evidence of the return address or a local restart trigger.

## P0-A one-way feedback · codex/unified-axis · c2ee76a + local edits

[E028](kb/experiments/E028-feedback.md) ran 19096 simulated trials.
One empty receipt per active second cost 32 UDP payload bytes/s on
steady one-way traffic. Checking before initiation reduced false starts
from 7/30 to 2/30 controls. No candidate matched D008 in any of the
2000 regular one-way phases. Only direct initiation matched all duplex
phases. Sparse feedback leaves indistinguishable healthy and failed
histories before the deadline. Keep D008. No production edits this round.
Two native runs and ASan/UBSan agreed. Seven core suites and five prior
timed fixtures passed. Real NAT, kernel timing, repeated interruptions
and concurrent rekeys remain open.

## P0-A after routing repairs · codex/unified-axis · c2ee76a + local edits

[E027](kb/experiments/E027-deadline.md) closes both E026 findings.
Control frames no longer roam in kernel mode. Eviction of a failed
learned destination preserves failover. Seven suites passed on macOS
and Linux arm64, including vectors. macOS sanitizers passed. All 80
loopback comparisons agreed and 30/30 post-transition large pings
passed in Linux namespaces. Physical NAT and other drivers remain open.

The isolated timing grid matched on repeat and under ASan/UBSan.
On-send matched or beat D008 in 2000/2000 duplex and 75/2000 one-way
phases. Six false starts in six disturbed controls block adoption.
Production still uses D008. No deployment.

Principle 11 remains over budget. Counting physical lines in the four
protocol C/header pairs gives 1542 (+6) against 1300. Core src/*.c,
include/axis/*.h and tools C/headers alone total 5435 against 3500.
Review duplicate endpoint management for reduction before adding any
monitor. No budget increase assumed.

## P0-A silent NAT rebinding · codex/unified-axis · c2ee76a

[E026](kb/experiments/E026-nat.md) ran 80 loopback trials and 351
simulations. A lane-0 empty packet restored the return route in all ten
auxiliary-lane cases. Demand-gated checks shortened recovery after
concurrent restart but missed the universal D008 deadline. Review the
control-frame roaming mismatch and stale destination after path eviction
before adoption. Five repeats, sanitizers and six core suites passed.
No production change. Real NAT and driver acceptance remain open.

## P0-A stale destinations · codex/unified-axis · c2ee76a

[E025](kb/experiments/E025-mobility.md) tested 60 UDP loopback cases
and 68 timed scenarios. Following configured alternate paths through
confirmation restored traffic. A local event within one RTT matched
or beat D008 in the tested grid. With no reachable address, neither
endpoint recovered. Ten repeats and sanitizers matched. Six native
suites and E021–E024 passed. No production change. Open items include
silent NAT remapping, OS events, real paths and concurrent rekey safety.

## P0-A minimal state · codex/unified-axis · c2ee76a

[E024](kb/experiments/E024-minimal.md) used fresh processes and IPv4
loopback UDP. Configured, cached and D008 modes each passed 100 restarts.
The first two use fresh handshakes and ignore unknown DATA. Configured
needs zero additional bytes. The 42-byte hint assumes a separate
enrollment generation. Valid in-window rollback still works. Six native
suites, 60 sanitizer restarts and all 12 existing model outcomes passed.
The model excludes the cache. No production change. Real power cuts,
stale routes, kernel paths and privacy of local metadata remain open.

## P0-A standalone recovery · codex/unified-axis · c2ee76a

[E023](kb/experiments/E023-standalone.md) combined an endpoint hint with
sender-side checks. Of 28 reboot pairs, 13 improved, five tied, six
regressed, two recovered only with the candidate and two timed out on
both sides. Four of six healthy controls triggered extra handshakes.
Per-send checks tied all 110 steady-link timing trials at high overhead.
Ten repeats and ASan/UBSan matched on macOS arm64. E021, E022 and six
native suites passed. Keep D008. No Mesh or production changes. Actual
power loss, kernel traffic, address reuse and pre-pair silence remain open.

## P0 silent recovery · codex/unified-axis · c2ee76a

[E022](kb/experiments/E022-silent-recovery.md) suppressed unknown-index
replies and initiated locally on restart. Of 20 simulated comparisons,
13 improved, one tied and six regressed. Twelve ideal notification tests
matched or beat D008 only at delays up to one RTT in the tested grid.
No real notification service was assumed. Pre-pair replies remain in v3.
Twenty repeats, ASan/UBSan, E021 and six native suites passed on macOS
arm64. No production change. Keep D008 pending evidence on real paths
and separate review of first-flight authentication and retransmission.

## V3 traffic privacy study · codex/unified-axis · c2ee76a

[E021](kb/experiments/E021-v3-privacy.md) covers the fixed wire layout,
pre-authentication replies and D008 recovery. Six native suites passed
on macOS arm64. Twenty offline runs passed six admission and five restart
cases each. Silent recovery took 15 simulated seconds without a known
destination. Local demand with a reachable peer recovered on the first
send opportunity. Review principles 1, 7 and 8, the RESET vector label
and kernel load handling before adoption. Real paths, driver behavior
and classification remain untested. No production changes.

## Automatic previews · main · bd326af and fde3d7b

The unified source is now on main. The [first push](https://github.com/Zichao-xu/AXIS/actions/runs/49865586580)
built all nine platform jobs, created v7 at bd326af and published a
prerelease. All 31 asset digests matched SHA256SUMS. The separate Linux
module and x86 tier runs passed. The nested feed job received no signing
keys. A standalone refresh restored publication. Commit fde3d7b moved
signing directly into the release workflow with the github-pages environment.
The [sync-only run](https://github.com/Zichao-xu/AXIS/actions/runs/49867867725)
skipped builds and publication, passed client checks and deployed all six
feeds. All 53 public files matched the manifest, with two 7.0.0 packages
per feed. A repeat plan for v7 skipped publication. Actionlint and 23
routing checks passed.

Main code pushes publish previews. Documentation and release orchestration
edits skip publication. Stable promotion remains manual. For a feed-only
retry select release on main with sync_only enabled. Confirm the combined
automatic path on the next code push. No device rollout or hardware
acceptance was performed. Some Actions still warn about Node 20.

## All native repositories · codex/unified-axis · 8cc397b

The [six-feed deployment](https://github.com/Zichao-xu/AXIS/actions/runs/49863883379)
extended v6 to DNF/YUM, pacman and Alpine apk. All 53 public files matched
the site manifest. Both architectures passed package and metadata checks.
The publisher uses existing package signing keys and separate APK v2 and
v3 indexes. It never rebuilds the twelve release assets. The
[package job](https://github.com/Zichao-xu/AXIS/actions/runs/49864292339)
now checks every native filename against the publisher before release.
Local checks rejected 36 checksum errors and an extra package type.

[Publisher checks](https://github.com/Zichao-xu/AXIS/actions/runs/49864601689) passed DNF repository discovery and isolated
RPM, pacman and Alpine installs on amd64. These tests skip or simulate
iproute dependencies. Alpine arm64 installed and ran v6 from a copy of
the public repository in a VM. Full distribution upgrades, physical
routers, a separate yum client and the next release tag remain untested.
GitHub reports a Node 20 deprecation warning for Pages actions running on Node 24.
Use the [setup and upgrade instructions](../packages/README.md).

## Signed preview repositories · codex/unified-axis · 7a668a9

Tag a descendant of this commit. The release workflow calls the feed
publisher after creating the release. main still lacks that integration.
The first [deployment](https://github.com/Zichao-xu/AXIS/actions/runs/49862586129)
published six existing v6 assets to [Pages](https://zichao-xu.github.io/AXIS/).
Three dedicated keys are scoped to the github-pages environment. Legacy
repositories and offline signing keys were left alone. The separate
[package checks](https://github.com/Zichao-xu/AXIS/actions/runs/49862585837)
also passed. Both manifest formats passed and 18 missing, duplicate or
incorrect checksum cases failed closed. Actionlint and 16 routing cases passed.

All 28 public files matched the manifest. Verified repository signatures
for both architectures. The VM timed out reaching Pages directly, so a
local mirror served the downloaded files for setup, install and removal
on Ubuntu arm64 and OpenWrt 24.10.5 and 25.12.6 chroots. Both generated Mesh
cards. The generic ARM roots explicitly enabled aarch64_cortex-a53 for
testing. All three upgraded with disposable keys and a local 6.0.1 fixture
using v6 binaries. No new release was made. Physical router tests, x86_64
OpenWrt installation and the first end-to-end tag run remain open.

## Build and CI reuse · codex/unified-axis

Workflow changes in 1d5b6a6 scope branch checks to their inputs. The
release workflow owns both driver builds and runs the shared terminal
checks against its Mac engine and extracted Linux ZIP. Keep separate
Linux module and x86 tier checks. Only superseded branch or PR checks
are cancelled. Run `python3 lab/ci-triggers.py` with PyYAML after changing
triggers. All 14 routing cases and actionlint 1.7.12 passed. Packaging
the v6 fixture took 25 seconds in run 49855897725 versus 66 seconds in
49854237742. Both tested all 12 packages. Runner times vary.

Native tests and the local engine reuse core objects. Keep the vector RNG
in a distinct object. Three alternating cold builds on macOS arm64 with
four jobs and release debug flags gave median CPU time of 11.97 seconds
before and 5.89 after. Median elapsed time went from 4.98 to 2.78 seconds.
A repeated build compiled nothing and a flag change rebuilt the objects.
The stripped test engine grew by 32 bytes. Six native suites, dSYM,
production RNG symbol exclusion and 46 pairing checks passed. In the
Linux arm64 VM, vectors, device, offload, pairing and bidirectional
traffic (6/6) passed. No wire changes or deployment. Check the next
real tag for the integrated release run.


## Linux packages on release tags · codex/unified-axis

The release job builds 12 packages from the verified Linux ZIPs and Mesh
archives before creating a prerelease. Use a numeric tag on this branch
or a descendant. The older main branch does not include this workflow.
Package check run 49854237742 passed with published v6 inputs, including
amd64 Debian install, 46 pairing checks and removal. A separate arm64 VM
passed installation, 46 pairing checks, standalone traffic, eight LAN
checks and removal. The v6 release predates automation. Its 12 checked
packages and SHA256SUMS-linux were appended without replacing any prior
assets. GitHub digests matched. Subsequent tags use one SHA256SUMS.

The new tag upload path awaits the next real release. Signed feed promotion,
full target OS installs and router acceptance remain open. No signing keys
were installed or transferred.


## Unified checkout (2026-12-17, codex/unified-axis)

Develop the [terminal](../app/README.md), [Mesh](../mesh/README.md) and
[distribution scripts](../packages/README.md) in AXIS. The original
histories are retained separately on local codex/archive-mesh (7d823fc)
and codex/archive-packages (6dfd2cc). The integrated snapshot omits the
legacy feed, bundled binaries and installers. No public repository was
archived or changed. No release, feed update or deployment.

The Linux ZIP includes a private Mesh executable and its own engine link.
The standalone and Mesh builds share axis-tun.c and the v3 core. The
AXIS_MESH_ENGINE build receives a seed and IPv4 address through a private
pipe, uses inline crypto and accepts root-only peer changes. Standalone
profiles still require signed pairing. The managed userspace edits were
adapted from a3c91a6. The separate experimental kernel changes were not
imported. Mesh remains Linux-only and the checklist stays at 20/48.

A clean source export built the local Mac client and both static Mesh
archives. Six core suites, Go tests, race checks, vet and three Mesh tests
passed. Six ZIPs passed integrity checks with rebuilt engines and existing
Windows driver fixtures. All twelve unsigned native packages matched the
input binaries. OpenWrt APK installs used disposable roots and a dependency
stub. In the Linux arm64 VM the extracted ZIP passed 46 pairing checks,
interactive menu tests including three-member signing and verification,
bidirectional standalone traffic, 17-member enrollment plus hub, eight LAN
checks and seven WAN scenarios (base, dual, v6, reverse, remap, roam,
reflexive). No residual namespaces or sockets.

Open work includes hosted CI, independent signing and feed validation,
hardware and public-network tests, and runtime acceptance on other targets.
The Linux CMSG_NXTHDR signedness warning persists. The private Mesh build
also reports unused standalone entry points. The earlier remap timestamp
anomaly remains unexplained.


## AXIS wire v3 (2026-12-17, codex/axis-cli)

The owner approved revising principle 3 after reviewing loss of the independent classical fallback. Read [the v3 specification](spec/axis-v3.md) first. This supersedes the v2 assumptions below. Pairing and transport both depend on ML-KEM-768. With recorded envelopes and traffic, breaking that KEM can defeat both. The v3 model reproduces that failure. No new out-of-band secret is required. Use a distinct pair key for each peer and re-enroll all endpoints. Replace kernel drivers with the matching version. Old SET_DEV ignored the version field so command 9 now replaces command 1. The two AXIS branches share identical handshake source, model and vectors.

The three messages are 1224/1188/132 bytes. The final tag binds both IDs and the ephemeral exchange. The responder tries the configured pairs after checking the sealed state. Work scales with configured peers. The core rejects missing, zero and locally reused pair keys. The old curve implementation and its field arithmetic have been removed. The previous model and specification remain historical. All 12 ProVerif checks across seven scenarios gave expected results including attacks in the negative controls. These are symbolic checks of the handshake only.

All six CLI and engine builds passed. Six core suites also passed under ASan/UBSan. Go race tests, vet, 46 pairing checks per OS, actual rejection of old cards and profiles, PTY actions and macOS arm64 utun handshakes passed. Linux arm64 VM tests passed bidirectional CLI traffic (6/6), TUN/TUN (2/2), mixed (5/5), kernel/kernel (5/5) and both mismatched driver directions. The kernel could receive confirmation before installing the RX key. Publishing keys before sending CONF was followed by eight consecutive successful mixed status runs. Remaining work includes independent protocol review, Windows drivers, Intel Mac, native Linux x86-64, physical routers and real networks. The existing Linux CMSG_NXTHDR warning remains. No deployment or release.

## Direction

AXIS is the connection core; products are built around it. The first use is replacing WireGuard on the owner's own devices with static peer configuration, as WireGuard is used today. Daily use on real devices is the acceptance AXIS still lacks, and it produces the roaming data the path set will be designed from.

AXIS is kernel-driven: the kernel data path is the main line on every platform. The owner decided on 2026-12-12 to build kernel data paths now rather than after the protocol freeze ([D009](kb/decisions/D009-linux-kernel-data-path.md) Linux, [D010](kb/decisions/D010-windows-kernel-data-path.md) Windows, [D012](kb/decisions/D012-shared-kernel-core.md) one kernel core and the macOS kext); the handshake stays in userspace (`axis-tun`, [D011](kb/decisions/D011-kernel-control-interface.md)). The userspace data path is the reference implementation and the fallback until each platform's kernel path is accepted on real devices (wording settled by the owner, 2026-12-14). Mesh (discovery, traversal, relays) and App come after.

## Standalone PQ pairing (2026-12-17, codex/axis-cli)

CLI and TUI use a matching sibling engine. This branch reuses the ML-DSA-44 glue from codex/pq-auth. Standalone devices pin each other's public cards through independent fingerprint comparison. One party signs both identities and two independent ML-KEM-768 envelopes for a fresh root. The engine verifies the pin and signature, decrypts its own envelope and binds the signed record to the v2 PSK with the existing KDF. Optional extra PSKs mix in afterwards. The v2 packet layout and kernel interface are unchanged. See [pairing and migration](../app/README.md#manage-a-local-profile). Upgrade installed service binaries too. The general-purpose library and reference vectors retain their original modes.

Local checks passed on macOS arm64 and Linux arm64 VM. Six core suites including ML-DSA interop, Go race tests and vet, 45 offline checks per OS, cross-OS pair import, live PTY menu tests, macOS utun handshake, Linux temporary systemd service, bidirectional TUN traffic (6/6), namespace tests (userspace 2/2, mixed 5/5, kernel 5/5) and both status paths passed. ProVerif returned true for both v2 authentication queries with DH_BROKEN and PSK. This assumes a private PSK and does not model enrollment. The offline checks run in terminal CI.

All six desktop CLI and engine targets built. Windows on both architectures, Intel macOS, Linux x86-64 and physical routers still need runtime acceptance. OpenWrt and launchd templates were syntax checked only. Linux builds retain a signedness warning in CMSG_NXTHDR. No production deployment or published release. Review the enrollment construction before production use.

## AXIS packaging (2026-12-16, codex/axis-cli)

Use AXIS for product display, `axis` for the user command and `axis-tun` for the existing engine and service. Tagged builds inject the release tag into `axis version`. The six primary ZIPs include both programs. Compatibility downloads and service identifiers stay unchanged.

Local packaging rehearsal: six archives passed integrity and SHA-256 checks using local engine builds and the v5 Windows driver packages. Both extracted macOS clients reported the test version (amd64 under translation). The ARM64 client passed the menu and two-tunnel tests. The macOS kext display name changed, signature verification passed and all 69 symbols resolved without loading. The SDK warned that libkmod targets a newer OS than the deployment target. No release published. Hosted packaging and Windows runtime checks remain open.

## Terminal application (2026-12-16, codex/axis-cli)

The `m` menu exposes 25 actions through the same CLI executable. It follows CustHub's prompt, confirmation, pager and terminal handoff model. The editor opens the actual configuration. Peer changes apply at next start. No service or profile is inferred from the interface name.

Local checks on codex/axis-cli: all six client builds, Go race tests and vet passed. Linux ARM64 VM PTY tests exercised all 25 actions including a temporary systemd service, the editor and foreground tunnel. Two namespaces exchanged six pings without loss. macOS ARM64 passed the portable menu flow and three repeated live two-tunnel PTY runs including a post-exit canonical line read. No Windows console, OpenWrt, macOS launchd or hosted CI acceptance yet.

Bare `axis` opens the TUI when both standard input and output are terminals. Otherwise it prints one status snapshot. Explicit status and JSON requests remain noninteractive. macOS pseudo-terminal checks passed for both entry points, terminal restoration and redirection. All six builds passed after switching terminal calls to the actual OS handles. Windows runtime verification remains open.

The optional Go client in [app](../app/README.md) is built separately from the C tunnel. It consumes the existing read-only status channel. Selection, scrolling, ANSI rendering and interactive testing adapt the CustHub terminal design to tunnel peers. No protocol, data path, driver, release or deployed service changes.

All six OS/architecture combinations built locally. Native Go race tests, vet and five core test groups passed. Two temporary macOS ARM64 userspace tunnels completed handshakes with a shared key and passed interactive pseudo-terminal tests. Two Linux ARM64 VM namespaces exchanged six pings without loss and reported nonzero counters. A temporary systemd unit passed start, status, restart, log and stop checks. Linux also logged two unrouted TUN reads per node outside the six delivered packets. Their source remains unverified.

Remaining: hosted CI, Windows runtime and console, macOS service management, OpenWrt, kernel-mode and physical-device acceptance. No live configuration writes over the status channel. NAT and membership remain Mesh work.

## Current milestone

Run AXIS beside the existing WireGuard links, one link at a time, then switch:

1. **Mac and op.** `axis-tun` already runs on both, on the userspace fallback. Add a configuration file, start at boot (launchd on macOS, procd on OpenWrt), and run it alongside WireGuard on separate addresses. Then move both ends to their kernel paths (`DataPath = kernel`): the Mac kext is built and checked; op needs the module built against its OpenWrt arm64 kernel. Xtrim v49 runs `axis-tun` as its AXIS exit, on the userspace fallback for now; its kernel mode follows the kext's acceptance.
2. **iPhone and op.** Packet Tunnel Provider (Network Extension) around the core. First verify that the sideloading signer can grant the Network Extension entitlement, with a minimal test app.
3. **Windows and op.** Done differently from the backlog note: a kernel NDIS driver (not Wintun) plus the axis-tun service, released in v3 (see the Windows kernel data path section).
4. **macOS kernel-side path.** Built, not loaded yet ([D012](kb/decisions/D012-shared-kernel-core.md), branch `mackm`): a kext on the shared kernel core, ad-hoc signed (no paid Apple account: owner's decision 2026-12-13), so it needs Reduced Security and SIP off on the test Mac.

**Working rule (owner, 2026-12-13):** fill in every target first (shared code, per-platform I/O, all building in CI); benchmarks and device acceptance run together in one batch afterwards. Changed 2026-12-14 (owner): release what builds, with each asset's verification status in the release notes (`.github/release-notes.md`); the acceptance batch still follows.

**Released v4 (2026-12-14, prerelease, `main` = `mackm` at 423ce3a):** every target that builds, each asset's verification status in `.github/release-notes.md`: axis-tun for Linux x64/ARM64, macOS ARM and Intel (new), the macOS kext (new), Windows x64 and ARM64 packages (ARM64 new). The release workflow's publish job now runs on every dispatch (packages and checksums checked, nothing published without a tag): dry-run it with `gh workflow run release.yml --ref BRANCH` before tagging. Downloads verified against SHA256SUMS.

**Local status (2026-12-16, `codex/windows-status`, unreleased).** The v5 Windows service had no status transport. The owner approved a principle 11 exception for the Windows status channel only. No protocol core changes. Administrators can use `axis-tun show NAME` with the service or foreground tunnel. The local overlapped pipe and Unix sockets share one read-only encoder and CLI renderer. Windows converts the device clock to Unix handshake time. The service checks its stop event before driver and pipe events.

On macOS a partial request blocked the next query beyond three seconds. Unix now polls separate clients and sends replies outside the device lock. The Linux namespace test isolates each status directory because both interfaces can be named `axis0`. See [status checks](../platform/README.md#status-checks) for reproduction.

- Five native core test groups passed, including the v2 vectors. All six tunnel binaries built. macOS ARM64 and translated x64 passed the two-path socket tests against the loaded ARM64 kext. Linux ARM64 passed with both native and static musl builds. QEMU x64 userspace and CLI passed against the native ARM64 kernel peer. QEMU could not open generic netlink for the x64 kernel path.
- Linux ARM64 VM, separate network namespaces. Kernel to userspace and kernel to kernel each passed 5/5 pings with handshakes visible on both ends. The final kernel pair passed 1300/1300 pings over 136 s across rekey. All 67 queries per end returned handshake ages and byte counts.
- Windows 11 ARM VM. Native ARM64 and emulated x64 passed the driver-free named pipe tests including the real CLI, partial requests, duplicate listeners, counters, timestamp conversion, paths and cancellation. The adapter was absent. Test the foreground tunnel and installed service with a driver, real traffic, restart and non-admin denial on both Windows architectures. Native x64 Linux kernel and Intel Mac hardware acceptance remain open.

**v5 (2026-12-14): UAPI on the kernel data path.** `axis-tun` with `DataPath = kernel` now opens the same `/var/run/axis/IFACE.sock` as the userspace path (before its ready line), so `get=1` and `axis-tun show` work on either path; Xtrim needs it to drive the kext (its AXIS exit gets a userspace/kernel switch). Checked on the M3 Pro with the kext: kernel instance against a userspace instance over loopback, handshake visible through the socket, socket and interface gone on exit. `make -C core test` passes. Linux kernel mode shares the code (`kmode.h`), built in CI, not run on hardware. Windows did not expose status in v5.

**Kernel core (D012, branch `mackm`):** `platform/kernel/kcore.c` holds what the Linux and Windows drivers each wrote: D011 commands, peer table, keypairs, seal, open, events. New targets: macOS kext (`platform/macos/kext`), Windows ARM64 driver and service, Intel Mac `axis-tun`. Verified: Linux VM kernel <-> userspace and kernel <-> kernel ping 5/5, iperf3 13.5 Gb/s; kext links against the running kernel; Windows ARM64 service and assembly build. Windows x64 and ARM64 drivers build in CI (2026-12-14, after putting the kmod directory on the include path for `kc_os.h`). Windows ARM64 in a Parallels Windows 11 ARM VM (build 26200, test signing, Secure Boot off): the CI driver installs and loads (so the AEAD self-test passed), the ARM64 `axis-tun.exe` drives it and completes a handshake with userspace `axis-tun` on the Mac (initiation, response, confirmation sent). Not verified there: ping, rekey, RESET, service install: the VM's VirtIO NIC drops to Dormant about 15 s after every link-up, with the AXIS driver removed too, on Shared and Host-Only networks alike; to finish on an ARM device or another VM (UTM). macOS kext on the M3 Pro (2026-12-14, Reduced Security, SIP off, approved in Privacy & Security): loads; `axis-tun` with `DataPath = kernel` drives `axis0` against userspace axis-tun on the N150, the outer path through another tunnel (owner away from home), so no throughput numbers: ping 0-1392 B through; 480/480 pings over 240 s across a rekey; peer restart (RESET) under 5 pings/s: 1 s gap. Fixed on the way: the running kernel exports no `ifnet_attach_protocol_v2` to third-party kexts (the v1 call is used); `make check` now fails on any undefined symbol the kernel does not resolve (before, it only listed the ones that do). Waiting for the batch: kext throughput on a LAN, the rest of Windows ARM64, rekey across 180 s and RESET on every kernel path, throughput against WireGuard on each.

Platform code supplies I/O only: the tunnel interface, sockets, and offloads. Each target uses its CPU's AES instructions.

## Status

Mac and home router (op) link, deployed 2026-12-12 beside WireGuard (`axis-tun` with route installation and DNS re-resolution, branch `docs/principles-first`):

- op: `/usr/sbin/axis-tun`, key `/etc/axis/op.key`, procd service `/etc/init.d/axis`, the AXIS UDP port, interface `axis0` = 10.90.0.1. Firewall zone `axis` (device `axis+`) forwards to lan and wan; rule `Allow-AXIS-Inbound`. WireGuard, mihomo, and other zones are untouched. Remove with `/etc/init.d/axis disable; /etc/init.d/axis stop`, then delete `firewall.axis`, `firewall.axis_lan`, `firewall.lan_axis`, `firewall.axis_wan`, `firewall.allow_axis`.
- Mac: `/usr/local/sbin/axis-tun`, key `/usr/local/etc/axis/mac.key`, launchd `com.adams.axis-tun`, log `/var/log/axis-tun.log`, 10.90.0.2, peer at the home dynamic DNS name, persistent keepalive 25 s, routes 10.90.0.1 and the home LAN prefix (the latter only when the Mac is away from that LAN).

Running v1 release binaries since 2026-12-12 (wire version 2: path set, reset tokens; op: `tun offload tso+uso`). Both ends were upgraded together with no lost ping (150 pings at 0.2 s). Previous binaries kept as `/usr/sbin/axis-tun.v013` (also `.v012`, `.v011`) on op and `/usr/local/sbin/axis-tun.v013` on the Mac; v1 does not interoperate with them, so roll back both ends together. With v0.1.3, restarting op cost the Mac link about 7 s (the Mac waited to detect the loss); v1 answers with a RESET instead (E019: 160 ms on the testbed). Restarting the Mac side loses nothing (it initiates at start).

Verified: handshake through the dynamic DNS name from inside the LAN; 150 s of ping across a rekey with no loss (RTT median 1.8 ms); op process killed, procd respawned it and the Mac recovered with no loss; launchd starts the Mac side. Not yet verified: away from home, sleep and wake, Wi-Fi changes. Throughput against WireGuard: on op ↔ N (same machines and path) AXIS v0.1.3 is within ±15 % of kernel WireGuard on every test, ahead on short packets, behind on full-size receive at op ([E017](kb/experiments/E017-wireguard-op.md)); Mac ↔ op not compared. CPU at equal load ([E018](kb/experiments/E018-cpu-vs-wireguard.md)): the x86 end spends about 2.5× less CPU than WireGuard on TCP; the router 10–20 % less; with `-c 3` op reaches WireGuard's peak TCP rate but the pool then costs CPU at moderate load (adaptive rule to fix).

Open on this link: when the Mac returns home with the tunnel route to the home LAN installed, LAN traffic keeps going through the tunnel. Route ownership on network change belongs to the client side, not the core; decide it before switching off WireGuard.

## Acceptance

Per link: a week of daily use with no manual restart; rekeying, sleep and wake, and network changes recover by themselves; throughput and latency within reach of the WireGuard link on the same path. Record interruptions and their causes here.

## Platform backlog

- **x86-64 AEAD by direct call: done** (merged to main 2026-12-12). Three tiers from OpenSSL 3.5.10 assembly, chosen from CPUID; x86 builds no longer link libcrypto. Stripped static Linux amd64 binary 4.3 MB -> about 0.5 MB (the AVX-512 GCM code is generated for 256-bit keys only). Every tier is faster than EVP at the same tier ([lab/x86aead](../lab/x86aead/README.md)). All ELF assembly now carries `.note.GNU-stack`: earlier Linux binaries, including the one on op, had an executable stack.

- **AEAD baseline (2026-12-12, merged from branch whole-packet).** Short packets: one whole-packet pass (`core/src/gcm_small.h`); bulk: BoringSSL VAES kernels on x86 (tiers 3-4), OpenSSL kernels elsewhere. All tiers match OpenSSL byte for byte. Reasoning and sources: [SN07](kb/source-notes/SN07-short-packet-aead.md).
- **Per-stage cost, x86 (E015, H-DP-09 supported).** Build with `CFLAGS="-O2 -DAXIS_PROF"` and run `-c 0` to get ns per packet by stage at exit (`core/tools/prof.h`). On the 7945HX AEAD is 6–17 % of the sender thread and 1–3 % of the receiver; the cost is the TUN boundary (one read / one write per inner UDP packet). One lane delivers only 0.1–0.2 Mpps of inner UDP.
- **Fixed: GRO bursts truncated in one-packet receive mode** (E015 finding 3): the receiver could stick in 2 KB buffers and lose the tail of every merged burst. Residual: the mode still flips back on full batches of small datagrams, costing up to one batch's tails per flip (21–111 truncations in 5 s); a hysteresis would remove it if it ever shows in loss.
- **Per-stage cost, router / Mac / N150 (E015, LAN).** AEAD is ≤ 7.5 % of a thread at 64–256 B on every platform (router 4.5 % / 2.5 % at 64 B) and 11–18 % at 1420 B on the small cores; the cost is one system call per packet at the TUN and socket boundaries (router TUN write 14–15 µs, Mac `sendto` 11–35 µs). H-DP-10 (batch AEAD on the router) is shelved: its premise failed.
- **TUN UDP segmentation offload (E016, H-DP-11 supported; v0.1.3, deployed on op and Mac).** Inner UDP flows are coalesced into one GSO write per run (TUN write 2.73 → 0.96 µs per packet on the N150) and USO reads from GSO senders are split (32 packets per read). One lane delivers 1.6–1.9× more inner UDP on the N150 (the sender is now the limit) and 4–6× more at 64–256 B on op receiving (2.6–2.9× at 1420 B). TCP unchanged, no checksum errors. +26 lines. Falls back to TSO only on kernels before 6.2; op runs 7.3.
- **Host interface for applications (branch `conf`, after v1):** modelled on WireGuard. `axis-tun -f FILE` in wg-quick's format (AXIS adds several `Endpoint`s, `Lanes`, `Workers`, `Duplicate`; keys hex or base64); `Table = off` and an absent `Address` leave routes and addresses to the caller (wg-quick semantics); UAPI `get=1` on `/var/run/axis/IFACE.sock` (root only, wireguard-go's layout) and `axis-tun show IFACE`. Verified: Mac from a config file against an N150 peer started with flags (wg-quick-style address, route from AllowedIPs, ping, `show`, raw UAPI); Linux with `Table = off` (no route; the caller's route makes it work both ways). The deployed op and Mac still use flags; both forms stay. Xtrim is not touched (decision 2026-12-12).
- **Next:** Send side for ordinary UDP is still one TUN read per packet (no batched TUN read); levers there are lanes and GSO-forwarded traffic. macOS (H-DP-12): a bare `sendto` loop on loopback costs 4.3 µs per packet on the M3 Pro, against 11–35 µs in the tunnel over the USB 2.5G adapter (Tailscale's network extension is also active); measure on the built-in interface before designing batched calls.

## Linux kernel data path (D009, released in v2 as an experimental prototype)

`platform/linux/kmod`: `axis.ko` (arm64) with static session keys from `axis-kctl`; no handshake integration yet. VM results (Ubuntu 26.04, kernel 7.0, 4 vCPU, two namespaces): wire format checked with an independent AES-GCM; against kernel WireGuard lower latency (18–25 vs 95 µs), about half the CPU, single flow up to 19–23 Gb/s against 11. Split of the lead (D009): bulk per byte 80–90 % from AES-GCM, short packets and latency mostly the data path. Open: throughput is bimodal in one VM (sender's lane worker and receiver's softirq share CPUs), measure on two VMs or two machines; receive-side GRO; phase 2 (axis-tun drives the module: handshake, rekey, frames, path set); x86-64; replace the Apache-2.0 assembly before any binary is distributed. Principle 11: module about 700 lines plus test tool, outside the 3500-line budget pending the owner's decision on a separate platform budget.

## Linux and Windows kernel paths together (2026-12-13)

Parity work: the AEAD known-answer test is in the core (`axis_aead_selftest`, both drivers refuse to load on a mismatch); the Linux module builds for x86-64 (CI `linux-kmod`, the copied assembly gets the kernel's ANNOTATE_INTRA_FUNCTION_CALL and RET; remaining objtool warnings are stack-frame notes in functions we do not call); x86 AEAD dispatches by direct calls (IBT); the Linux module resequences per lane with the core `axis_reseq`.

First run on real hardware, owner's go-ahead (night): the module on the N150 (fnOS kernel 6.18.18, built in a Debian 12 container with the kernel's GCC 12.2), self-test passed (VAES-AVX2), against the Windows driver over the LAN (N150 5 GbE, Windows 2.5 GbE): kernel to kernel AXIS interoperates. Fixed on the way: GSO bursts of 64 datagrams from the 5G side overran the switch toward the 2.5G port (most of 85570 retransmissions were real losses): runs of at most 16 now; Windows receive queues 512 -> 2048 per lane (22172 -> 297 drops). Result, median of 3: N150 -> Windows 1 flow 450 -> 2019 Mb/s, 4 flows 1106 -> 1515; Windows -> N150 1 flow 1774-1921 over 5 runs, 4 flows 1794. The out-of-order TCP segments the N150 still sees (6000-8000 per 6 s, also with the synchronous Windows driver) come from Windows TCP handing one flow to the driver from two CPUs at once: they get tunnel sequences in that order, so resequencing cannot fix them. The module was unloaded afterwards; nothing of it stays on the N150.

## Windows kernel data path (D010, branch `winkm`)

Step 1 done: NDIS 6 miniport skeleton after wireguard-nt (`platform/windows/kmod`: virtual IP adapter, attributes, OIDs; drops packets), built and test-signed in CI (`windows-driver` workflow; artifact axis.sys + INF + catalog; INF checked with the x64 infverif because the WDK's MSBuild step cannot load its x86 DLL on the runner). Loaded on the owner's Windows test machine (Windows 11 IoT Enterprise LTSC 24H2, x64, Ryzen 9 7945HX; Secure Boot and HVCI already off, BitLocker off) on 2026-12-12: test signing on, CI test certificate trusted, package imported, one root-enumerated `Axis` device created (SetupAPI, as devcon install). Adapter "AXIS Tunnel" up (100 Gbps, MTU 1420, medium IP), service running, disable / enable cycles cleanly, no bugcheck. Step 2 done (2026-12-12): WSK UDP socket, seal / open with the core's `dataplane.c` (interim kernel CNG AES-GCM backend), receive indications with pause handling, OID_GEN_STATISTICS, control device `\\.\AxisCtl` (administrators) with port / peer / stats IOCTLs, `axis-ntctl` test tool. End to end on the test machine against an independent Python implementation of the data packet format (`test/responder.py` on another LAN host, static keys): ping through the tunnel 4/5 (the first sent while the address was being set), < 1 ms, counters agree, no authentication failure, lanes follow the sending CPU. Limits: one peer, IPv4 only (other traffic counted as tx drops), one IRP per send, socket swap during sends is unsafe. Step 3 done: the core's AES-GCM (`aead_x86_64.c` + Win64 NASM assembly, VAES-AVX512 tier on the 7945HX) replaces CNG; a known-answer test of 14 lengths runs at load; ping through the tunnel at 0-1372 B against the independent implementation, all answered, no authentication failure. Batched sends and receives, receive checksum offload, RSC indications (core `axis_gro`, MDL chains), per-processor AEAD copies, lanes by inner flow with ordered per-lane submission, per-lane receive queues drained by a DPC bound to one processor, and resequencing after authentication (gap wait 1 ms, precise time, high-resolution timer).

Bugs found on the way: (1) the control device was registered in DriverEntry, so the driver never unloaded and every reinstall since the IOCTL step kept the old image in memory: measurements taken before 2026-12-12 evening are void (fixed: the device lives with the adapters; `reinstall-axis.ps1` refuses to install over a loaded image). (2) Several CPUs sealed with one `axis_aead` at once: the peer rejected 6487 packets under 4 flows (fixed: per-processor copies).

Measurements (2026-12-12, median of 3 x 10 s iperf3, Windows CPU % of 32 threads):

Over the LAN to the N150 (2.5 GbE, raw 2.37 Gb/s; AXIS peer `test/axis-static`, WireGuard peer wireguard-go; the N150's 4 cores are the limit on its side):

| | AXIS driver | WireGuardNT |
|---|---|---|
| send 1 / 4 flows | 1966 / 1963 Mb/s, CPU 1.9 / 1.7 % | 2253 / 2262, CPU 3.3 / 3.6 % |
| receive 1 / 4 flows | 1921 / 1800, CPU 3.0 / 3.2 % | 2002 / 1550, CPU 6.8 / 8.9 % |

To WSL2 on the same machine (Hyper-V switch; AXIS peer axis-static with lanes by flow, WireGuard peer the Linux kernel's):

| | AXIS driver | WireGuardNT |
|---|---|---|
| send 1 / 4 flows | **7889 / 9366** Mb/s, CPU 13.8 / 18.1 % | 1589 / 1583, CPU 17.4 / 16.4 % |
| receive 1 / 4 flows | **1332** / 1036, CPU 14.6 / 16.3 % | 829 / **1521**, CPU 17.9 / 25.2 % |

Receive through the Hyper-V switch: one UDP flow arrives on 8 CPUs interleaved; without resequencing every TCP retransmission was a DSACKed duplicate (reord_seen 99252 in 8 s); with it 6143 (WireGuardNT 3804); both tunnels are then bound by the Windows receive window (Windows iperf3 cannot set one). Resequencer moved into the core (`axis_reseq`, tested; the driver uses it). RSC now follows Microsoft's rules: TcpChecksumValueInvalid on coalesced segments, latest timestamp (identical options only, delta 0), RSC on and off as TCP/IP says (OID_TCP_OFFLOAD_PARAMETERS), OID_TCP_RSC_STATISTICS. Reporting the offload configuration from inside that OID made TCP/IP fail to bind (event 4207), so it is left out until done from a work item. On the test machine TCP/IP disables RSC on every adapter (`WFPCompatibility`: a WFP callout that does not accept large packets), so the driver no longer coalesces there (receive 1 flow 1.1-1.27 Gb/s on the WSL path). Sends (2026-12-13): per-lane send rings (`AXIS_TXR`): a call bringing >= 8 packets for a lane drains it on its CPU at once; single sends go to the lane's DPC (bound to one processor) and the call returns, so a small-packet flood batches there instead of holding the sender ~10 us per WskSendMessages. Same peer (axis-static4, lanes by flow), LAN, against the pre-async driver: CPU 1.83 vs 2.26 cores per Gb/s sending at 1 Gb/s, 1.77 vs 1.91 receiving; 64 B packets 171 vs 135 kpps delivered, 292 vs 138 kpps leaving Windows (WireGuardNT 133; the N150 drops the rest: UdpRcvbufErrors); TCP throughput within run-to-run spread (+-10 %). Rejected after measuring: all sends async (split NDIS batches, 1.6 packets per send), an IRQL rule (TCP/IP sends application UDP at DISPATCH too), a 5 us flood rule (synchronous sends are themselves 5-7 us apart). Lesson: compare builds only with the same peer binary; `winkm-base` holds the pre-async build for that. Receive profile: [E020](kb/experiments/E020-windows-receive-profile.md) (on a physical NIC ~2.2 us per packet, not the limit; the Hyper-V path delivers one datagram per event over several CPUs; a WskSendMessages call costs 5.5-10 us whatever it carries; holding ACKs made it worse and was reverted). Opening now runs on the receiving CPUs (parallel open, serial delivery per lane): no change on this path (receive 1 / 4 flows 1317 / 1064 Mb/s), so the lane processor's time is the indication into TCP/IP, not decryption. Lane DPCs on the upper half of the processors were worse (the 7945HX's other CCD) and were reverted. Open: receive with several flows is bound by the lane processors also carrying switch DPCs and the receiving application (CPUs 1-2 at 95-100 %); per-packet allocations (lookaside buffers, MDLs inside them) and larger RSC runs are the next levers; a peer on real hardware faster than the N150 for a decisive receive comparison. Test state: N150 containers `axis-static`, `wg-peer` (host network: axs0, wgs0); WSL2 units `axs`, `iperf-axs`, `iperf-wg`, interface wg0; Windows: WireGuard tunnel service `wgtest`.

D011 on Windows (2026-12-13, branch `winkm`): the driver speaks the shared control interface (IOCTL, events by inverted call, 16 peers x 3 keys, lanes 1-15) and `core/tools/axis-tun-win.c` is the service (same configuration file, shared `kmode_core.h`). Against userspace axis-tun in WSL2: handshake, 230/230 pings across a rekey, Windows-side restart without loss, peer restart ~0.7 s; same-peer throughput equal or better than the driver before D011. Results and limits in [D011](kb/decisions/D011-kernel-control-interface.md). Windows service form done (`axis-tun /installtunnelservice CONF`, `AxisTunnel$NAME`; survives session end, process kill and reboot; uninstall cleans up).

Released in v3 (2026-12-13): `axis-tun-windows-amd64.zip` added to the v3 assets (the release workflow takes `-f tag=v3` to add the Windows package to an existing release and keep its other checksums; it calls the `windows-driver` workflow for one driver build). The zip holds `axis-tun.exe`, the test-signed driver (`axis.sys`/`.inf`/`.cat`), `install.ps1` (refuses without test-signing mode), `uninstall.ps1` (also removes the trusted test certificate) and a README. Validated on the test machine end to end: fresh install -> tunnel service -> ping 5/5 against userspace axis-tun in WSL2 -> full uninstall leaving no service, adapter or driver. Test-signing mode only: not for ordinary machines. For sign-free distribution the path is OSSign (Microsoft attestation signing, free for open source; apply at ossign.org under the owner's identity). Next: show / UAPI, several peers, IPv6. Test state: WSL2 unit `axs` (axis-static) running again, `axl` (axis-tun with /root/wsl.conf) stopped; Windows files in C:\axis\svc.

## Later

Path set and fast recovery ([D008](kb/decisions/D008-path-set-proposal.md), literature [SN08](kb/source-notes/SN08-path-set-literature.md)): merged, released as **v1** and deployed on op and Mac (release numbers v1, v2, … from here on; v1 carries wire version 2, spec [axis-v2.md](spec/axis-v2.md)). Testbed ([E019](kb/experiments/E019-path-set.md)): a cut path costs about 0.5 s with no handshake (v0.1.3: down until the path returns); a peer restart 160 ms (v0.1.3: 9.5 s); small packets lose 0 % on a 5 %-each-way path (single path: 9.75 %); throughput unchanged. `make test` passes on the Mac and on x86 (tiers 1–3). Open: (1) principle 11: protocol core 1433 lines against 1300 (all own code 3914 against 3500), accepted by the user for now ("good enough"); (2) the reset token is not yet in the ProVerif model; (3) wire version 2 does not interoperate with v0.1.x; (4) not done: one socket per local interface (multi-homed client), avoiding a lossy but live path. Runtime peer changes (add, update, revoke without disturbing other sessions), then the path set in the core: a session holds several authenticated paths and moves traffic between them without a new handshake. Mesh providers then only supply candidate paths.

For each handoff, update this page with the current branch or commit, the scenarios actually verified, and the next unfinished step.
