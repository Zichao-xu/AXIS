# macOS kernel receive lengths

Baseline: v27, Apple silicon, macOS 27.2.1. The failure occurs between
authenticated delivery and IPv4 input. It affects Mesh and standalone
traffic through the same kext. No protocol or vector change.

## Evidence

- Isolated exit test: the kernel engine used a signed exit. The test
  suppressed system DNS changes and the two default routes. Only named
  test destinations used the exit. DNS probes and short HTTP responses
  worked. Larger HTTPS transfers stalled. One 464-byte IPv4 packet and
  four retransmissions had valid IP and TCP checksums at the interface,
  with five matching DLIL_NO_PROTO drops. Steering a narrow prefix
  containing the outer endpoint into the virtual interface did not
  reproduce a loss of AXIS path probes. This does not rule out a separate
  full-route or resolver problem.
- Two fresh local kernel interfaces, loopback transport, TTL 1. All
  1,393 UDP datagrams (IPv4 lengths 28 through 1,420) reached the receiving
  interface. The OS reported 288 protocol drops. Separate boundary probes
  dropped 285, 464 and 572 but passed 284, 573 and 1,420 at demux.
- The host reported MHLEN 288 and MINCLSIZE 576. Including the four
  bytes of address family, lengths 285–572 can get two empty mbufs.
  [XNU allocation](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/kern/uipc_mbuf.c)
  switches to a cluster if only one segment is allowed.
  [mbuf_copyback](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/kern/kpi_mbuf.c)
  only grows the final segment. The old first segment stayed empty, so
  ax_demux could not read the family. Request one segment per packet.
  No buffer thresholds are built into AXIS.
- An offline harness ran the original and fixed deliver and ax_demux
  functions against a model of these allocation and copy rules. The
  baseline dropped 288 of 1,393, the fix dropped zero. This is not a
  loaded-driver result.

## Loaded driver and isolated exit

After reboot the loaded UUID matched the fixed build. Running
`sudo sh platform/macos/kext/test/sizes.sh /path/to/axis-tun`
gave 1,393 arrivals and zero protocol drops. A distinct failure remained:
the signed exit entered waiting one second after full routing started.

[XNU route lookup](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/net/route.c)
uses a lookup of the zero address for the scoped fallback. With no mask,
[radix lookup](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/net/radix.c)
returns the longest match. The low IPv4 half shadows the physical default.
Reproduced without changing the default route or resolver: route a fresh
documentation destination through the tunnel and bind UDP to the physical
interface. With a test route covering only 0.0.0.0/30, sendto returned
ENETUNREACH and the scoped lookup failed. With a nonzero documentation
prefix instead, sendto succeeded and the scoped lookup found the uplink.
Use fresh destinations because cloned host routes can mask the defect.

On macOS only, split the lower half around reserved this-network space
(0/8). Keep the signed peer allowance and kernel engine unchanged.
`mesh/tests/exit-routes.sh` checks exact coverage without installing routes.
An isolated build printed the generated routes instead of installing them,
skipped system DNS and required kernel mode. Using individual host routes,
three sites answered DNS over UDP and TCP through the exit and returned
HTTPS 200 with verified certificates (577, 2,443 and 144,996 bytes).

## Full IPv4 cutover

A separate launchd job armed a local deadline before the switch. The
installed client selected the signed exit, the engine logged the kernel
path, the system listed the exit resolver first and the scoped route to
the outer endpoint stayed on the physical interface. Two rounds of four
HTTPS sites used normal resolution without proxy or address overrides.
All eight returned 200 with verified certificates and the tunnel source
address. Exit peer counters increased in both directions. The remote
kernel module could not be inspected during this run. IPv6 stayed local.
The job restored Mesh-only mode on completion. The saved settings matched
byte for byte, exit routes and temporary DNS disappeared and a direct
HTTPS request succeeded. The deadline was exercised separately in
Mesh-only mode. No daemon hang or physical network loss was induced.

## Reconnecting with an exit selected (Xtrim issue 17)

A previously saved exit made the next selection fail before the engine
started. Reproduced with an isolated signed roster and the installed app.
The CLI used exclusive creation for a mutable preference. Clearing the
choice removed the file and masked the defect. The same verified choice
can now be submitted repeatedly. Local records share the roster's atomic
replacement path. Exclusive key creation is unchanged. The offline
interop test failed before the change and passed after it, including
replacement by member ID, invalid selection preserving the prior value
and repeated clearing.

The Mac client also replaced cached command output with a direct query of
the kernel control used by the engine after a false driver warning. With
the exit already saved and no intervening clearing, two consecutive
connects on a trusted LAN with automation temporarily paused returned
six verified HTTPS 200 responses through the exit. Both endpoints used
kernel interfaces. The local watchdog restored the original disconnected
state, automation and resolver. The preferred exit remained unchanged.
Earlier heavy-load trials saw DNS and system VPN inspection timeouts.
This does not establish performance under saturation or during handover.
