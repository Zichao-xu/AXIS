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

| Asset | Data path | Status |
|---|---|---|
| `axis-tun-linux-amd64`, `axis-tun-linux-arm64` | userspace (TUN); kernel module from source (`platform/linux/kmod`, D009) with `DataPath = kernel` | userspace in use since v1; kernel module checked against userspace and kernel peers, x86-64 on hardware |
| `axis-tun-darwin-arm64` | userspace (utun) | in use since v1 |
| `axis-tun-darwin-amd64` | userspace (utun) | **new; builds and passes the core tests on an Intel runner; no tunnel run on an Intel Mac yet** |
| `axis-kext-darwin-arm64.zip` | kernel (kext, D012), driven by `axis-tun` with `DataPath = kernel` | **new, experimental; ad-hoc signed: needs Reduced Security and SIP off (see its README). Checked on macOS 27.2: load, handshake, ping, rekey, peer restart. Throughput not yet measured** |
| `axis-tun-windows-amd64.zip` | kernel (NDIS driver, D010) and the `axis-tun` service (D011) | test-signed: test-signing mode only, see its README. Checked on hardware: install, service, rekey, restart, uninstall |
| `axis-tun-windows-arm64.zip` | kernel (NDIS driver) and service | **new, experimental; test-signed. Checked in a VM: the driver loads and the service completes a handshake. Data, rekey, peer restart and the service form are not yet checked** |

New in v5: on macOS and Linux, `axis-tun` on the kernel data path (`DataPath = kernel`) serves the same UAPI socket (`/var/run/axis/IFACE.sock`, `get=1`) as the userspace path, so host applications and `axis-tun show` read handshakes, counters and paths on either path. macOS: checked on 27.2 with the kext (kernel instance against a userspace instance over loopback, handshake and `get=1` / `show` through the socket, socket and interface removed on exit). Linux: same code (`kmode.h`), built in CI, not yet run on hardware. The current Windows service exposes read-only status over a local named pipe. The pipe has been tested in a VM without the driver.

All kernel data paths share one kernel core (`platform/kernel/kcore.c`, D012) and one control interface (D011). Windows has no userspace data path yet.
