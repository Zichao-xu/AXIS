# AXIS Platform

AXIS Platform integrates the AXIS tunnel with host operating systems and packages it for desktops, mobile devices, servers, and gateways.

## System integrations

AXIS Platform targets four kernels. Hosts that share a kernel can still require different network APIs, permissions, or packaging.

| Kernel | Target systems | Integration path |
| --- | --- | --- |
| Linux | Linux distributions, OpenWrt, Android | Use TUN on Linux and OpenWrt. Use `VpnService` for standard Android apps. Experimental kernel data path: [`linux/kmod`](linux/kmod/README.md) (D009). |
| NT | Windows | Run the userspace tunnel in a Windows service with Wintun. |
| XNU | macOS, iOS, iPadOS | Use `utun` for the reference tool and Network Extension for app deployments. |
| FreeBSD | FreeBSD hosts and gateways such as OPNsense | Deferred. A userspace node using [`tun(4)`](https://man.freebsd.org/cgi/man.cgi?query=tun&sektion=4) when a deployment needs it. |

Build for the host OS and CPU architecture. Each integration applies peer configuration and reports tunnel state through the same interface.

## Rules

- **One data path.** Protocol and data-plane logic come from the AXIS core unchanged. An integration only supplies I/O: the TUN or virtual interface, sockets, and offloads ([principle 9](../docs/PRINCIPLES.md)).
- **Kernel code needs evidence.** A kernel module would be a second implementation of the data path. Build one only after a measurement shows the userspace path limiting a real deployment. Today it does not: on BPI-R4, userspace AES-GCM reaches 22 Gb/s on four cores against a 2.5 Gb/s port, and on a 7945HX the userspace tunnel carries 26 Gb/s for one flow and 48-50 Gb/s for many.
- **Native acceleration everywhere.** Each target uses its CPU's AES instructions (AES-NI/VAES, ARMv8 Crypto). A software fallback is a measured exception, not a default.

[AXIS](..) defines the tunnel protocol. [AXIS Mesh](../docs/mesh.md) supplies peer configuration and path selection. [AXIS App](../docs/app.md) presents network and device state.

## Binary release targets

| Host | Architecture | Userspace binary |
| --- | --- | --- |
| Linux | `amd64`, `arm64` | `axis-tun` |
| OpenWrt x86/64 | `amd64` | `axis-tun` |
| OpenWrt BPI-R4 | `arm64` | `axis-tun` |
| Windows | `amd64`, `arm64` | Windows service `.exe` |
| macOS | `arm64` | `axis-tun` |

The AXIS core's `make op` builds the BPI-R4 executable today; macOS and Linux build natively.

## Deployment files

The `axis-tun` binary comes from the AXIS core (`make` on macOS and Linux, `make op` for BPI-R4).

| File | Installs as | Purpose |
| --- | --- | --- |
| [`openwrt/axis.init`](openwrt/axis.init) | `/etc/init.d/axis` | procd service, respawned on exit |
| [`openwrt/firewall.sh`](openwrt/firewall.sh) | run once | zone `axis`, forwarding to lan and wan, inbound UDP port |
| [`macos/axis-tun.plist`](macos/axis-tun.plist) | `/Library/LaunchDaemons/com.adams.axis-tun.plist` | launchd daemon, restarted on exit, log `/var/log/axis-tun.log` |
| [`axis.conf.example`](axis.conf.example) | `/etc/axis/axis0.conf` (0600) | configuration for `axis-tun -f`, in wg-quick's format |

## Interface to a host application

`axis-tun` follows WireGuard's split between the tunnel and whoever owns the host's network:

- **Configuration**: `axis-tun -f FILE` reads wg-quick's format (`[Interface]`, `[Peer]`). AXIS adds several `Endpoint`s per peer (paths) and `Lanes`, `Workers`, `Duplicate`. `DNS`, `MTU` and hooks are ignored: they belong to the caller.
- **Routes**: `Table = off` adds no routes, and without `Address` the interface gets no address, so an application that manages routes and DNS itself (as Xtrim does for WireGuard) keeps that role.
- **State**: a UNIX socket at `/var/run/axis/IFACE.sock` (root only) answers WireGuard's UAPI `get=1` with the same keys (no private key), `protocol_version=2`, and `path_endpoint` / `path_state` / `path_rtt_usec` per path. `axis-tun show IFACE` prints it like `wg show`. `set=1` answers `errno=95` until runtime peer changes exist.

## Order

Userspace first, on the owner's own devices, replacing existing WireGuard links one at a time: macOS and OpenWrt with `axis-tun` (configuration file, start at boot), then iOS with a Packet Tunnel Provider, then Windows with Wintun. Userspace stays the main implementation on every platform. [Mesh](../docs/mesh.md) and [App](../docs/app.md) follow.
