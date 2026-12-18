# E054 · Physical Windows and WAN trials

2026-12-18 · codex/unified-axis · c2ee76a with local changes

The [driver-only branch](https://github.com/Zichao-xu/AXIS/commit/5bc88a0f935cc56184d701514e4302c79e2192ba)
contains only the experimental wire byte, KIF version and shared kernel
receive changes. Use the E052 stack for the matching service. Never
distribute the user binaries from the driver-only branch.

The [Windows workflow](https://github.com/Zichao-xu/AXIS/actions/runs/50185008016)
built x64 and ARM64 drivers. Physical Windows testing covers x64 only.
The Linux and macOS driver builds also passed. Two other jobs on this
partial branch failed as expected. The [x86 job](https://github.com/Zichao-xu/AXIS/actions/runs/50185008196)
compares against v3 vectors and the [client job](https://github.com/Zichao-xu/AXIS/actions/runs/50185008058)
requires a v3 core for Mesh packaging. Retain both checks. An integrated
revision needs matching vectors and packaging tests before release.

## Public network

One-sided initiation from the Mac to the remote Linux peer yielded no
received UDP messages and no session. The cause was not isolated.
With explicit endpoints on both sides, an arm64 OpenWrt router and a
remote x64 Linux node established a userspace tunnel across the public
network. The management channel carried setup and cleanup commands
only. The tunnel used direct UDP and disposable signed pairs. No
firewall changes were made.

All four warmup echoes and 135 one-second probes in each direction
with 1,000-byte payloads passed. Each peer reported three installed
keys and zero handshake rejects. The two TUN readers also recorded
four and six unmatched packets respectively. These were not attributed.
Both temporary endpoints were removed. This result covers bidirectional
initiation across this path only. It does not establish general NAT
reachability or long-duration reliability.

### Follow-up on a different field pair · 2026-12-19

Mac initiated IPv4-only admission toward Linux. No forwarding changes.
With no return channel, the two-observer control failed once and the
four-observer control failed twice. The Linux interface saw observer
responses and zero 99-byte admission probes in each capture. In the
paired four-observer trial, the Mac interface saw 14 outgoing probes
to the actual public tuple in the invitation. This places the failure
before application authentication. Observer agreement alone did not
prove that a fresh source could reach the mapped endpoint.

With the same discovery policy and encrypted address exchange enabled,
the Mac interface recorded 736 outbound 99-byte packets to the ticket
tuple and Linux recorded 731 inbound packets of that size. These counts
include roster block requests. Capture windows and filters differ.
Admission succeeded once. Do not infer packet loss from these counts.
The diagnostic did not test a tunnel payload. The [field pass](../../HANDOFF.md)
records separate application checks. The original failure lacks matching
captures. The filtering hop and historical root cause remain unknown.

## Windows x64

Verified the package and service file hashes before installation.
Test signing was already enabled. A fresh test adapter and the build
certificate were installed temporarily. The Windows kernel and Mac
reference exchanged three warmups and 135 one-second, 1,000-byte
probes each way with zero loss. The status reported a new handshake
after the 120-second threshold. The Mac reported three key installs
and no handshake rejects.

Removed the test tunnel service, device, driver package, temporary
files and the new signer from both certificate stores. Verified the
absence of the test adapter and package and restored the previous
disabled driver configuration.

## macOS arm64 and integration

The candidate passed signature verification and resolved all 69 kernel
symbols. Backed up the previous extension and replaced it on disk.
The operating system requires manual approval. Neither a loaded Mac
driver nor a post-reboot tunnel has been verified. After approval,
verify the loaded binary matches the staged candidate and repeat the
bidirectional rekey trial with the Mac kernel and a matched peer.
Keep the wire change isolated pending acceptance and integration
regressions. These short trials provide no long-duration assurance.
