## AXIS @TAG@ preview

Kernel and userspace services now use the same load rule for cookie challenges. The [WinGet workflow](https://github.com/Zichao-xu/AXIS/blob/@TAG@/packages/README.md#windows) checks Windows packages before submission. Catalog availability depends on community review.

**Managed Mesh preview** — [Create a network and send one private invitation](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/MANAGED.md). An existing member can opt in with `connect --redeem`. After `invite-offline` prints a ticket, the administrator can disconnect. Keep the designated member available and preserve its private state. One reservation can be outstanding at a time. Internet discovery is on by default.

New format 7 networks use on-demand pairing and support up to 101 members. Upgrade all clients and drivers together. Recreate networks made before the signed subnet field was added. The 100-remote kernel test used isolated clients on Linux. Other platforms have no equivalent scale verification yet. Delegated admission remains experimental and has not had an independent security audit.

The iOS Network Extension adapter is in [`platform/ios`](https://github.com/Zichao-xu/AXIS/tree/@TAG@/platform/ios). [Xtrim for iPhone](https://github.com/Zichao-xu/Xtrim/tree/main/platforms/ios) builds it from a pinned AXIS revision and ships separately. Managed networks support optional signed IPv4 exits with system DNS. IPv6 stays local.

Linux, macOS and Windows share one native C Mesh client. All six ZIPs include signed enrollment, direct and LAN connections, member relays, exit selection and the terminal menu. Linux packages for OpenWrt use the same binaries with procd and gateway integration.

Basic use needs only `create`, `invite` and `join`: a member with a public IPv4 address relays by default, members on the same LAN find each other by an authenticated broadcast even offline, and an unreachable member restarts the encrypted address exchange every minute after a network change. `--share-relay` and `--via-member MEMBER_IP` remain. No public relay is selected automatically. Signed roster changes reach running members automatically.

Mesh prefers the matching kernel driver and falls back to userspace, using Wintun on Windows. Standalone profiles retain their 16-peer limit. Default exits stay on the kernel path in groups of any size. A cold handshake can cost the first packet. Only managed format 7 is supported. E047 stays at wire and driver version 247.

AXIS brings the terminal client and Mesh together with fully post-quantum public-key cryptography. ML-DSA-44 signs identity cards and enrollment records. ML-KEM-768 protects pairing and establishes fresh session keys. A unique secret for each pair authenticates the handshake. AES-256-GCM encrypts traffic.

**Migration from earlier wire protocols** — Upgrade all peers, services and drivers together. Keep signed v3 profiles, cards and pair records. E047 uses wire and driver interface 247 with no downgrade. It hides receipt numbers and peer slots. Packet sizes, offsets and timing remain visible. Profiles from before AXIS v3 and Mesh networks from earlier builds are incompatible. Pairing and handshakes both depend on ML-KEM-768, with no classical fallback.

[Pair devices](https://github.com/Zichao-xu/AXIS/blob/@TAG@/app/README.md#manage-a-local-profile) · [Set up Mesh](https://github.com/Zichao-xu/AXIS/blob/@TAG@/mesh/native/README.md) · [Protocol](https://github.com/Zichao-xu/AXIS/blob/@TAG@/docs/spec/axis-e047.md)

Download **`axis-<os>-<arch>.zip`** and extract the entire directory. Run `axis` (Windows: `axis.exe`) for the dashboard, press **m** for actions, or use `axis status` for a snapshot. Keep the companion `axis-tun` executable beside the client.

[Form a network](https://github.com/Zichao-xu/AXIS/blob/@TAG@/app/README.md#form-a-network) with `axis create`, `axis invite` and `axis join`; Mesh format 7 is the only network format and earlier Mesh networks must be created again. Choose a signed exit with `axis exit MEMBER_IP`; on an OpenWrt gateway run `axis gateway on`. The exit serves system DNS and needs dnsmasq on OpenWrt. IPv6 stays local. Keep the entire extracted directory and run `axis mesh` for help. The smaller `axis-mesh-linux-<arch>.tar.gz` contains just the native Mesh client.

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
