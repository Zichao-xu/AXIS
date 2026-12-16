## AXIS v6 preview

AXIS brings the terminal client and Linux Mesh together with fully post-quantum public-key cryptography. ML-DSA-44 signs identity cards and enrollment records. ML-KEM-768 protects pairing and establishes fresh session keys. A unique secret for each pair authenticates the handshake. AES-256-GCM encrypts traffic.

**Breaking change** — Upgrade all peers, services and drivers together. Create fresh profiles and verify each device card independently. Earlier profiles and Mesh groups are incompatible. Pairing and handshakes both depend on ML-KEM-768, with no classical fallback.

[Pair devices](https://github.com/Zichao-xu/AXIS/blob/v6/app/README.md#manage-a-local-profile) · [Set up Mesh](https://github.com/Zichao-xu/AXIS/blob/v6/mesh/native/README.md) · [Protocol](https://github.com/Zichao-xu/AXIS/blob/v6/docs/spec/axis-v3.md)

Download **`axis-<os>-<arch>.zip`** and extract the entire directory. Run `axis` (Windows: `axis.exe`) for the dashboard, press **m** for actions, or use `axis status` for a snapshot. Keep the companion `axis-tun` executable beside the client.

Linux ZIPs include Mesh. Keep the lib directory and run `axis mesh` for help. The smaller `axis-mesh-linux-<arch>.tar.gz` contains just the native Mesh client. Use fresh enrollment for Mesh format 4.

| Platform | ARM64 | AMD64 |
| --- | --- | --- |
| macOS | `axis-darwin-arm64.zip` | `axis-darwin-amd64.zip` |
| Linux | `axis-linux-arm64.zip` | `axis-linux-amd64.zip` |
| Windows | `axis-windows-arm64.zip` | `axis-windows-amd64.zip` |

The terminal client has been exercised on macOS ARM64 and in a Linux ARM64 VM. Other builds await interactive verification. Windows packages include the test-signed driver. The macOS kext remains separate.

### Tunnel components and compatibility downloads

Experimental wire protocol v3. Not interoperable with WireGuard. Verify downloads with `SHA256SUMS`. The `.debug` and `.dSYM.zip` files hold debug symbols for crash reports; they are not needed to run.

| Component | Use |
| --- | --- |
| `axis-tun-linux-*` | Linux TUN engine. Build the matching optional kernel module from the v6 source. |
| `axis-tun-darwin-*` | macOS utun engine. |
| `axis-kext-darwin-arm64.zip` | Experimental, ad-hoc signed Apple silicon kernel extension for isolated testing. |
| `axis-tun-windows-*.zip` | Windows service with a test-signed driver. Windows requires the kernel driver. |

The macOS engines passed the core suites on Apple silicon, including the Intel build under Rosetta. Native Intel hardware, Windows driver operation, physical routers and public-network conditions still need validation.
