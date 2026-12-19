## AXIS @TAG@ preview

**Managed Mesh preview** — [Create a network and send one private invitation](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/MANAGED.md). An existing member can opt in with `connect --redeem`. After `invite-offline` prints a ticket, the administrator can disconnect. Keep the designated member available and preserve its private state. One reservation can be outstanding at a time. Internet discovery is optional and off by default.

New format 7 networks use on-demand pairing and support up to 101 members. Upgrade all clients and drivers together. Existing networks keep their format. The 100-remote kernel test used isolated clients on Linux. Other platforms have no equivalent scale verification yet. Delegated admission remains experimental and has not had an independent security audit.

The iOS Network Extension adapter is in [`platform/ios`](https://github.com/Zichao-xu/AXIS/tree/@TAG@/platform/ios). [Xtrim for iPhone](https://github.com/Zichao-xu/Xtrim/tree/main/platforms/ios) builds it from a pinned AXIS revision and ships separately. Managed networks support optional signed IPv4 exits with system DNS. IPv6 stays local.

Linux, macOS and Windows share one native C Mesh client. All six ZIPs include signed enrollment, direct and LAN connections, member relays, exit selection and the terminal menu. Linux packages for OpenWrt use the same binaries with procd and gateway integration.

[Connect members](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md#connect-members) with `axis connect`. A consenting member can offer `--share-relay`. Use `--via-member MEMBER_IP` to select it. No public relay is selected automatically. Direct groups can reload a signed roster with `--watch` and SIGHUP or Windows Ctrl+Break.

Mesh prefers the matching kernel driver and falls back to userspace, using Wintun on Windows. Standalone profiles retain their 16-peer limit. Default exits stay on the kernel path in groups of any size. A cold handshake can cost the first packet. Existing signed formats 4 and 5 and E047 are unchanged.

AXIS brings the terminal client and Mesh together with fully post-quantum public-key cryptography. ML-DSA-44 signs identity cards and enrollment records. ML-KEM-768 protects pairing and establishes fresh session keys. A unique secret for each pair authenticates the handshake. AES-256-GCM encrypts traffic.

**Migration from earlier wire protocols** — Upgrade all peers, services and drivers together. Keep signed v3 profiles, cards and pair records. E047 uses wire and driver interface 247 with no downgrade. It hides receipt numbers and peer slots. Packet sizes, offsets and timing remain visible. Profiles from before AXIS v3 and Mesh groups from before format 4 are incompatible. Pairing and handshakes both depend on ML-KEM-768, with no classical fallback.

[Pair devices](https://github.com/Zichao-xu/AXIS/blob/@TAG@/app/README.md#manage-a-local-profile) · [Set up Mesh](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md) · [Protocol](https://github.com/Zichao-xu/AXIS/blob/@TAG@/docs/spec/axis-e047.md)

Download **`axis-<os>-<arch>.zip`** and extract the entire directory. Run `axis` (Windows: `axis.exe`) for the dashboard, press **m** for actions, or use `axis status` for a snapshot. Keep the companion `axis-tun` executable beside the client.

[Link a client to OpenWrt](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md#link-a-client-to-openwrt) with `axis link`, then run `axis connect` or opt into an IPv4 exit with `axis connect --exit-v4`. Upgrade the OpenWrt gateway first. The client uses the signed gateway for system DNS during exit sessions. This requires dnsmasq and a working router resolver. IPv6 stays local. Keep the entire extracted directory and run `axis mesh` for help. The smaller `axis-mesh-linux-<arch>.tar.gz` contains just the native Mesh client. Existing Mesh format 4 enrollment remains valid.

| Platform | ARM64 | AMD64 |
| --- | --- | --- |
| macOS | `axis-darwin-arm64.zip` | `axis-darwin-amd64.zip` |
| Linux | `axis-linux-arm64.zip` | `axis-linux-amd64.zip` |
| Windows | `axis-windows-arm64.zip` | `axis-windows-amd64.zip` |

The terminal client has been exercised on macOS ARM64 and in a Linux ARM64 VM. Other builds await interactive verification. Windows packages include the test-signed driver. The macOS kext remains separate.

### Linux packages

Debian, RPM, Arch, Alpine and OpenWrt packages include the terminal and Mesh. Run `axis` for the dashboard or `axis mesh` for enrollment. OpenWrt files start with `openwrt-`. Choose IPK for opkg or APK v3 for apk. The other APKs are for Alpine. These preview packages do not require Python.

Use the [signed AXIS preview repositories](https://zichao-xu.github.io/AXIS/) for APT, DNF/YUM, pacman, Alpine apk and OpenWrt opkg or apk. These track the latest preview. For this exact release, verify the unsigned downloads against `SHA256SUMS`. Remove any retired Python preview sources before switching.

### Tunnel components and compatibility downloads

Experimental wire protocol E047 (version 247). Not interoperable with WireGuard. Verify downloads with `SHA256SUMS`. The `.debug` and `.dSYM.zip` files hold debug symbols for crash reports; they are not needed to run.

| Component | Use |
| --- | --- |
| `axis-tun-linux-*` | Linux TUN engine. Build the matching optional kernel module from the @TAG@ source. |
| `axis-tun-darwin-*` | macOS utun engine. |
| `axis-kext-darwin-arm64.zip` | Experimental, ad-hoc signed Apple silicon kernel extension for isolated testing. |
| `axis-tun-windows-*.zip` | Windows service with Wintun fallback and an optional test-signed AXIS driver. |

The macOS engines passed the core suites on Apple silicon, including the Intel build under Rosetta. Native Intel hardware, Windows driver operation, physical routers and public-network conditions still need validation.
