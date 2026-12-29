# E053 · OpenWrt kernel acceptance

2026-12-18 · codex/unified-axis · c2ee76a plus local changes

## Linux adapter

The physical target uses a custom arm64 Linux 7.3.1 build. Its
udp_tunnel_sock_release takes a struct sock pointer. The previous
driver passed a struct socket pointer on both rebind and teardown.
Both sites failed the target kernel build. The setup helper already
handles an independent signature change.

Select the release argument by the declared function type at compile
time. Unknown signatures fail compilation. Keep the existing release
order and synchronization. The shared adapter adds six Linux lines
to both builds. It adds no protocol or packet processing steps.
The [E052 comparison](E052-e047-acceptance.md) therefore moves from
9,313/9,458 to 9,319/9,464 while preserving the 145-line allowance.
Both stock and experimental modules built against the same target.
Stock v3 core tests and vectors passed.

## Reproduction notes

Use the original firmware build tree, cross compiler and matching
kernel configuration. Compare the installed kernel package ABI hash
to the build tree's .vermagic before testing. Use the firmware host
tools and the target toolchain. The saved Module.symvers lacked four
UDP tunnel exports. Generate their symbol table from the same kernel's
udp_tunnel_core and udp_tunnel_nic sources as a separate external module
and use KBUILD_EXTRA_SYMBOLS. Keep the running UDP module in place.
The local BTF encoder rejected atomic type information, so the external
build omitted optional module BTF. Do not force module loading.

Build the isolated [E052 stack](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/e047-compat.sh)
including the KIF patch. Use the same tree for the service and driver.
Use disposable signed peers, a free interface name, test host routes,
separate UDP ports and the normal service on each side. Force the
Mac challenge path and select the kernel path on the router. Check the
module and service hashes before use. Remove test interfaces before
unloading the module. Keep existing tunnels running.

## Observations

[Sanitized results](data/E053-review.txt). OpenWrt arm64 ran the
physical kernel module and macOS arm64 used the userspace reference.
The first run delivered 135 of 135 one-second probes per direction
with 1,000-byte payloads. The reported handshake age went from 97
seconds to 8 seconds after crossing the rekey interval. The Mac
reported three key installations, two cookies sent and no rejects.
In a second run the Mac service restarted with a different source
port. The unchanged router service reported the new endpoint and
delivered 15 of 15 subsequent probes per direction. This measures
post-restart delivery. Probes did not span the process outage.

The existing router tunnel remained present. Both temporary interfaces
and router module were removed after each run. A matching Linux 7.0
arm64 VM build delivered 12,800 of 12,800 echoes with 16 paired spokes.
The VM was stopped and temporary build trees removed.

## Remaining acceptance

The macOS candidate resolves all 69 kernel symbols but differs from the
installed extension and was not loaded. Windows lacks the local WDK and
the installed driver is stopped. No installed driver was replaced and
no branch was published. A physical WAN path and sustained use remain
unverified. Keep wire 247 out of production.
