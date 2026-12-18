## AXIS @TAG@ preview

The CLI and interactive dashboard now use C on all six targets. The optional DERP client and its Go dependencies have been removed. Remove `--derp` from existing commands. For a [trusted member relay](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md#additional-paths), enable `--share-relay` on a consenting member and use `--via-member MEMBER_IP` on the other peers. No public relay is selected automatically. Pairing, signed memberships and E047 are unchanged.

[Mesh reachability](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md#additional-paths) adds opt-in gateway leases, idle checks, simultaneous TCP open, ICE interface failover, UDP TURN and a backup relay on a member’s tunnel address. Direct signed groups can reload membership with `--watch` and SIGHUP. Linux arm64 tests used isolated networks.

[Unified Mesh](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md#connect-members) brings direct connections, trusted LAN discovery and optional relays to `axis connect` on Linux and macOS. A signed member can volunteer with `--assist`. Peers can combine `--lan` and `--seed`, including backup seeds. Existing signed formats 4 and 5 and the legacy commands remain supported.

Members on separate seeds still need a shared contact or another reachable path. Exit routes require static endpoints. The first packet can time out during a cold start. Physical OpenWrt and public WAN validation remain open.

AXIS now prefers the kernel data path by default, including Mesh on Linux, OpenWrt and macOS. It can reconnect in userspace after a driver failure. Groups exceeding driver capacity and clients with overlapping peer routes use userspace. Windows includes Wintun for profile tunnels. Windows Mesh remains unavailable.

[Direct groups](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md#direct-groups-and-exit-selection) support 100 signed members, named exit candidates, macOS exit selection and OpenWrt group gateways. Format 4 remains supported. Use the complete Mac ZIP for the new Mesh client.

AXIS brings the terminal client and Mesh together with fully post-quantum public-key cryptography. ML-DSA-44 signs identity cards and enrollment records. ML-KEM-768 protects pairing and establishes fresh session keys. A unique secret for each pair authenticates the handshake. AES-256-GCM encrypts traffic.

**Migration from earlier wire protocols** — Upgrade all peers, services and drivers together. Keep signed v3 profiles, cards and pair records. E047 uses wire and driver interface 247 with no downgrade. It hides receipt numbers and peer slots. Packet sizes, offsets and timing remain visible. Profiles from before AXIS v3 and Mesh groups from before format 4 are incompatible. Pairing and handshakes both depend on ML-KEM-768, with no classical fallback.

[Pair devices](https://github.com/Zichao-xu/AXIS/blob/@TAG@/app/README.md#manage-a-local-profile) · [Set up Mesh](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md) · [Protocol](https://github.com/Zichao-xu/AXIS/blob/@TAG@/docs/spec/axis-e047.md)

Download **`axis-<os>-<arch>.zip`** and extract the entire directory. Run `axis` (Windows: `axis.exe`) for the dashboard, press **m** for actions, or use `axis status` for a snapshot. Keep the companion `axis-tun` executable beside the client.

macOS and Linux ZIPs include Mesh. [Link a Mac and OpenWrt](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md#link-a-mac-and-openwrt) with `axis link`, then run `axis connect` or opt into an IPv4 exit with `axis connect --exit-v4`. Upgrade the OpenWrt gateway first. The Mac uses the signed gateway for system DNS during exit sessions. This requires dnsmasq and a working router resolver. IPv6 stays local. Keep the lib directory and run `axis mesh` for help. The smaller `axis-mesh-linux-<arch>.tar.gz` contains just the native Mesh client. Existing Mesh format 4 enrollment remains valid.

| Platform | ARM64 | AMD64 |
| --- | --- | --- |
| macOS | `axis-darwin-arm64.zip` | `axis-darwin-amd64.zip` |
| Linux | `axis-linux-arm64.zip` | `axis-linux-amd64.zip` |
| Windows | `axis-windows-arm64.zip` | `axis-windows-amd64.zip` |

The terminal client has been exercised on macOS ARM64 and in a Linux ARM64 VM. Other builds await interactive verification. Windows packages include the test-signed driver. The macOS kext remains separate.

### Linux and OpenWrt packages

Debian, RPM, Arch and Alpine packages include the terminal and Mesh. Run `axis` for the dashboard or `axis mesh` for enrollment. OpenWrt files start with `openwrt-` and provide the lightweight `axis mesh` command without the terminal. Choose IPK for opkg or APK v3 for apk. The other APKs are for Alpine. These preview packages do not require Python.

Use the [signed AXIS preview repositories](https://zichao-xu.github.io/AXIS/) for APT, DNF/YUM, pacman, Alpine apk and OpenWrt opkg or apk. These track the latest preview. For this exact release, verify the unsigned downloads against `SHA256SUMS`. Remove any retired Python preview sources before switching.

### Tunnel components and compatibility downloads

Experimental wire protocol v3. Not interoperable with WireGuard. Verify downloads with `SHA256SUMS`. The `.debug` and `.dSYM.zip` files hold debug symbols for crash reports; they are not needed to run.

| Component | Use |
| --- | --- |
| `axis-tun-linux-*` | Linux TUN engine. Build the matching optional kernel module from the @TAG@ source. |
| `axis-tun-darwin-*` | macOS utun engine. |
| `axis-kext-darwin-arm64.zip` | Experimental, ad-hoc signed Apple silicon kernel extension for isolated testing. |
| `axis-tun-windows-*.zip` | Windows service with Wintun fallback and an optional test-signed AXIS driver. |

The macOS engines passed the core suites on Apple silicon, including the Intel build under Rosetta. Native Intel hardware, Windows driver operation, physical routers and public-network conditions still need validation.
