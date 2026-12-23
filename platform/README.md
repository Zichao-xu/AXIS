# AXIS Platform

AXIS Platform integrates the AXIS engine with host operating systems.

AXIS and [AXIS Core](../packages/axiscore/README.md) prefer the kernel and reconnect in userspace on detected driver failure. A Linux module, a Windows NDIS driver and a macOS kext share one kernel core ([`kernel/kcore.c`](kernel/kcore.c), D012) and one control interface (D011); the handshake stays in userspace, in `axis` (`DataPath = kernel`). The userspace data path in `axis` (TUN or utun) is the reference implementation and the fallback where the kernel path is not available yet.

Upgrade drivers with the engine. The engine rejects a driver with a different control version.

## System integrations

AXIS Platform targets four kernels. Hosts that share a kernel can still require different network APIs, permissions, or packaging.

| Kernel | Target systems | Integration path |
| --- | --- | --- |
| Linux | Linux distributions, OpenWrt, Android | Kernel module [`linux/kmod`](linux/kmod/README.md) (D009), driven by `axis`. Fallback: TUN. Standard Android apps use `VpnService`. |
| NT | Windows | NDIS driver [`windows/kmod`](windows/kmod) (D010) and the `axis` Windows service. Both packages use Wintun for fallback. |
| XNU | macOS, iOS, iPadOS | kext [`macos/kext`](macos/kext) (D012), driven by `axis`. Fallback: utun. Xtrim embeds the core in its Network Extension on iOS and iPadOS. |
| FreeBSD | FreeBSD hosts and gateways such as OPNsense | Deferred. A userspace node using [`tun(4)`](https://man.freebsd.org/cgi/man.cgi?query=tun&sektion=4) when a deployment needs it. |

Build for the host OS and CPU architecture. Each integration applies peer configuration and reports tunnel state through the same interface.

## Rules

- **Logic once.** Protocol logic exists once, in the AXIS core. The data path exists once in the kernel (`kcore`, shared by every driver) and once in userspace (the core's data plane, shared by every `axis` build). A driver or an `axis` port only supplies I/O: the interface, sockets, control channel, and offloads ([principle 9](../docs/PRINCIPLES.md)).
- **Kernel first.** Each platform's main line is its kernel data path. The userspace path stays as the reference and fallback; it is not the target of new platform work. Throughput measurements are in the [experiments](../docs/kb/README.md).
- **Native acceleration everywhere.** Each target uses its CPU's AES instructions (AES-NI/VAES, ARMv8 Crypto). A software fallback is a measured exception, not a default.

[AXIS](..) defines the tunnel protocol. Finding peers, configuring them and presenting their state belong to the program that runs the engine, such as Xtrim.

## Binary release targets

| Host | Architecture | Kernel data path | `axis` |
| --- | --- | --- | --- |
| Linux | `amd64`, `arm64` | module, built from source against the running kernel | handshake; userspace fallback |
| OpenWrt x86/64 | `amd64` | module, to be built against the OpenWrt kernel | handshake; userspace fallback |
| OpenWrt BPI-R4 | `arm64` | module, to be built against the OpenWrt kernel | handshake; userspace fallback |
| Windows | `amd64`, `arm64` | NDIS driver (in the release package) | Windows service with Wintun fallback |
| macOS | `arm64` | kext (`axis-kext-darwin-arm64.zip`) | handshake; userspace fallback |
| macOS | `amd64` | — | handshake; userspace fallback |

The AXIS core's `make op` builds the BPI-R4 executable; macOS and Linux build natively. Each asset's verification status is in the release notes.

## Deployment files

The `axis` binary comes from the AXIS core (`make` on macOS and Linux, `make op` for BPI-R4).

| File | Installs as | Purpose |
| --- | --- | --- |
| [`openwrt/axis.init`](openwrt/axis.init) | `/etc/init.d/axis` | procd service using `/etc/axis/axis0.conf` |
| [`openwrt/firewall.sh`](openwrt/firewall.sh) | run once | zone `axis`, forwarding to lan and wan, inbound UDP port |
| [`macos/axis.plist`](macos/axis.plist) | `/Library/LaunchDaemons/com.adams.axis.plist` | launchd daemon using `/usr/local/etc/axis/axis0.conf`, log `/var/log/axis.log` |
| [`axis.conf.example`](axis.conf.example) | `/etc/axis/axis0.conf` (0600) | paired profile for `axis -f` |

## Interface to a host application

`axis` follows WireGuard's split between the tunnel and whoever owns the host's network:

- **Peers of a running interface**: a controller starts `axis -f -` and writes one `[Interface]` section without peers on standard input, ended by an empty line: `PrivateKey` (accepted only here), `Address`, `ListenPort`, `Table` and, to choose userspace, `DataPath = userspace REASON`. It then sends one peer per request on the status socket: `set=1`, `public_key=`, and either `remove=true` or `preshared_key=`, `endpoint=` (a literal address), `replace_allowed_ips=true` and `allowed_ip=` lines, ended by an empty line. The reply is `errno=N`. Both data paths behave the same, and a session survives a change of its prefixes. The interface ends when standard input closes. Exit status 75 means the driver failed: start again and set the peers again.
- **Configuration**: `axis -f FILE` starts the engine, which validates [signed pairs](../README.md#connect-two-devices) in `[Interface]` and `[Peer]` sections. AXIS adds several `Endpoint`s per peer (paths) and `Lanes`, `Workers`, `Duplicate`, `DataPath`. `DNS`, `MTU` and hooks are ignored: they belong to the caller.
- **Data path** — The default `DataPath = auto` prefers a compatible kernel driver and reconnects in userspace on detected driver failure. Profiles with IPv6 allowed prefixes, the same prefix on two peers or too many prefixes for the driver use userspace, and the start line names the reason. Choose `kernel` or `userspace` to force a path. Handshakes and timers stay in the engine.
- **Routes**: `Table = off` adds no routes, and without `Address` the interface gets no address, so an application that manages routes and DNS itself (as Xtrim does for WireGuard) keeps that role.
- **State**. Run `axis show IFACE` as root on Linux or macOS. Both data paths listen on `/var/run/axis/IFACE.sock`. Run `axis show NAME` as an administrator on Windows, using the configuration filename without its directory or `.conf` suffix. The foreground process and service use the local named pipe `\\.\pipe\axis\NAME` (Administrators and SYSTEM).
- **Applications**. Send `get=1\n\n` with LF line endings. The reply includes public keys, endpoints, handshake times, byte counts, allowed IPs, `protocol_version=3` and each path's endpoint, state and RTT in microseconds. A successful reply ends in `errno=0\n\n`. Private and preshared keys stay local. `set=1` on an interface whose profile lists its peers returns `errno=95` (`EOPNOTSUPP`): those peers belong to the file. Open a fresh connection per poll. Windows releases an idle client after five 100 ms service ticks.

### Status checks

With the kernel driver loaded, run `sudo python3 core/tests/status.py core/build/axis` from the repository root on Linux or macOS. This creates two temporary tunnels without addresses or routes. The Linux [namespace test](linux/kmod/test/kmode-netns.sh) checks both ends under traffic.

Build the Windows binaries and driver-free tests with `make -C core win-status-test`. In an elevated Windows console, run `status-aarch64.exe axis.exe` or `status-x86_64.exe axis.exe` with the matching executable. These tests use synthetic peer state and the real pipe and CLI.

## Order

Each platform's kernel data path is accepted on real devices before it carries production links (D009-D012). Links move to AXIS one at a time; a link may start on the userspace fallback and switches to the kernel path once that platform's path is accepted.
