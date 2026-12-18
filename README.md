# AXIS

AXIS is an experimental IP tunnel with fully post-quantum public-key cryptography. The standalone client and Mesh use the same AXIS E047 protocol (wire 247).

- **Identity** — ML-DSA-44 signs device cards and enrollment records.
- **Pairing** — ML-KEM-768 protects the unique secret shared by each pair of devices.
- **Sessions** — Each handshake uses fresh ML-KEM-768 keys and authenticates the exchange with the pair secret. AES-256-GCM encrypts traffic.

[Pair two devices](app/README.md#manage-a-local-profile) or [create a Mesh network](mesh/native/README.md#create-a-group). Verify identity fingerprints independently. Pairing and handshakes both rely on ML-KEM-768. There is no classical fallback.

**The connection is the invariant. Machines and paths are variables.**

AXIS is a kernel-driven tunnel: on every platform the data path runs in the kernel (a Linux module, a Windows NDIS driver, a macOS kext), all built on one shared kernel core, while the handshake, rekeying and path selection stay in the userspace `axis-tun`. Protocol logic exists once. The userspace data path in `axis-tun` is the reference implementation and the fallback where a kernel path is not available yet. Platform-specific code handles only network interfaces, sockets and the control channel. See [platform integrations](platform/README.md).

AXIS E047 is experimental. Upgrade all peers and kernel drivers together. Existing v3 signed pairs retain their identities. Earlier wire versions are rejected. It is being developed as the transport core for Xtrim and CustHub. NAT traversal, relays, and configuration distribution are outside the scope of the core; the core keeps a set of paths per peer and recovers from a peer restart (D008).

## Run AXIS

[Download the current preview](https://github.com/Zichao-xu/AXIS/releases) or [add a signed package repository](https://zichao-xu.github.io/AXIS/).

The main package is `axis-<os>-<arch>.zip` for macOS (`darwin`), Linux and Windows. Use `arm64` or `amd64` to match the host. Keep the two executables together. The `axis` command opens the terminal interface and `axis-tun` runs the tunnel. Older releases may only include the tunnel program. See the [build instructions](app/README.md) for unreleased versions.

```sh
axis                  # Open the dashboard. Press m for actions.
axis status           # Print one snapshot.
axis up -f FILE       # Start a foreground tunnel.
```

[Linux and OpenWrt packages](packages/README.md) are built automatically on main code changes and release tags. Add the [signed preview repository](https://zichao-xu.github.io/AXIS/) once for APT, DNF/YUM, pacman, Alpine apk and OpenWrt opkg or apk.

On Linux and macOS, use [axis connect](mesh/native/README.md#connect-members) for Mesh. Keep the extracted
`lib` directory with the client. Run `axis mesh` for commands or press **m**
then **M** in the Linux dashboard. For a small Linux or OpenWrt installation,
the native Mesh archive also works without the terminal application.

## Build from one checkout

| Command | Output |
| --- | --- |
| `make` | Local terminal client and engine under `core/build`, including Mesh on Linux |
| `make test` | Core, terminal and Mesh unit checks |
| `make mesh` | Static Linux arm64 and amd64 archives in `mesh/native/build/pq/packages` |
| `make packages RELEASE_DIR=/input` | Twelve [Linux and OpenWrt packages](packages/README.md) on a Linux builder |

The [client](app/README.md), [Mesh](mesh/native/README.md#build) and
[distribution tools](packages/README.md) share this source tree. No sibling
checkout is needed. Mesh handles membership and discovery outside the core.

## Documentation

- [Terminal client](app/README.md) — local CLI and live terminal view
- [Protocol specification](docs/spec/axis-e047.md) and [test vectors](docs/spec/axis-e047-vectors.txt)
- [Design principles](docs/PRINCIPLES.md) and [review guide](docs/REVIEW.md)
- [Platform integrations and deployment files](platform/README.md), [Mesh implementation](mesh/README.md), [Mesh design](docs/mesh.md), [App plan](docs/app.md)
- [Research notes](docs/kb/README.md), including the [cryptography survey](docs/kb/03-cryptography.md), and [experiments](lab/)

## Third-party code

| Directory | Source | Version | License | Contents |
|---|---|---|---|---|
| `wolfguard/` | [wolfSSL/wolfGuard](https://github.com/wolfSSL/wolfGuard) | `ebf6933645bc92ad2bba9c42b6d96a4b7db32897` | GPL-2.0 | Reference implementation for Linux using AES-256-GCM, secp256r1, and SHA-256. Includes `wolfguard.ko` and `wg-fips`, depends on wolfSSL, and uses a distinct wire protocol. |
| `mlkem-native/` | [pq-code-package/mlkem-native](https://github.com/pq-code-package/mlkem-native) | v2.1.0 `4d69d6b0358e678e3a694ea1bb8404a41770f68e` | Apache-2.0 / ISC / MIT | ML-KEM (FIPS 203), with x86 and AArch64 assembly. AXIS builds `mlkem/mlkem_native.c` as a single translation unit. |
| `mldsa-native/` | [pq-code-package/mldsa-native](https://github.com/pq-code-package/mldsa-native) | v2.1.0 `c9999d77599a9f0f0281ad745ad59a83f177b22c` | Apache-2.0 / ISC / MIT | ML-DSA (FIPS 204) reference code with x86 and AArch64 assembly. |
| `libaegis/` | [aegis-aead/libaegis](https://github.com/aegis-aead/libaegis) | `9cbf48a77c32184b0695e7f87389add8c862adc0` | MIT | AEGIS implementations used for comparison with AES-256-GCM, with x86 and ARM acceleration. |
| `custhub-punch/` | CustHub | `d1e8b90` (CustHub 38) | GPL-3.0 | TCP and UDP hole punching, NAT detection, and UPnP code from CustHub. The sources depend on the rest of CustHub. Bundled KCP is MIT-licensed. |

The AXIS core is written in C. wolfGuard is included for reference. Record the upstream version in the commit message when updating a third-party copy.

## License

AXIS's own code is MIT-licensed ([LICENSE](LICENSE)). Third-party directories keep their own licenses, listed above.
