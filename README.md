<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/brand/axis-light.png">
  <img src="docs/brand/axis-dark.png" width="128" height="128" alt="AXIS logo">
</picture>

# AXIS

**Secure connections that stay up as machines and networks change.**

AXIS connects your devices over encrypted IP tunnels, one to one or as a mesh. It uses post-quantum key exchange and runs on Linux, macOS and Windows, including OpenWrt routers.

> **Experimental.** Every release is a preview, and AXIS has not had an independent security review. Keep all devices on the same version.

## Connect two devices

[Download a release](https://github.com/Zichao-xu/AXIS/releases) or add the [signed Linux package repository](https://zichao-xu.github.io/AXIS/). Extract the whole ZIP, keep its files together, then run these as root or administrator:

```sh
axis create    # first device: create the network
axis invite    # first device: print a single-use ticket
axis join      # new device: paste the ticket
```

Send the ticket privately. `create` and `join` install a background service that starts at boot. Run `axis` for the dashboard or `axis status` for a snapshot. The [client guide](app/README.md) covers the rest, including [pairing two devices by hand](app/README.md#manage-a-local-profile) without Mesh.

By default, Mesh uses public STUN and MQTT services to find devices across networks. They carry no tunnel traffic. See the [privacy notice](PRIVACY.md) for what they can see and how to turn them off.

## What it does

- **Keeps sessions through network changes.** A tunnel can move between Wi-Fi, cellular, IPv4 and IPv6 without starting over.
- **Finds a path.** Mesh tries direct connections first. A third device can relay if you [allow it to](mesh/native/MANAGED.md).
- **Routes through your devices.** Send IPv4 and DNS through a chosen [exit](mesh/native/README.md#exits-and-gateway-subnets), or reach the private network behind a gateway.
- **Uses one cryptographic design.** ML-KEM-768 for key exchange, ML-DSA-44 for identities and AES-256-GCM for traffic, with no negotiation and no classical fallback. The [specification](docs/spec/axis-e047.md) is public.

Not every network pair can connect directly. Two devices behind strict routers may need a relay.

## Platform support

AXIS moves traffic in the kernel where a driver is available and otherwise in userspace. All drivers share [one core](platform/README.md).

| System | Kernel driver | Without the driver |
| --- | --- | --- |
| Linux, OpenWrt | [Module](platform/linux/kmod/README.md), built for your kernel | Userspace |
| Windows | [NDIS driver](platform/windows/kmod/README.md); Mesh on it is not yet accepted | Userspace through Wintun |
| macOS, Apple silicon | [Kernel extension](platform/macos/kext/README.md), requires reduced system security | Userspace |
| macOS, Intel | None | Userspace |

AXIS is also the transport core for the Xtrim app, including on [iPhone](platform/ios/README.md). See [device test results](docs/HANDOFF.md#accepted-on-real-devices) for what has been tried on real hardware.

## Build

```sh
make                                  # client and engine in core/build
make test                             # core, client and Mesh checks
make mesh                             # static Linux Mesh archives
make packages RELEASE_DIR=/input      # Linux packages, including OpenWrt
```

## Learn more

- **Use:** [client](app/README.md), [Mesh](mesh/native/README.md), [packages and WinGet](packages/README.md)
- **Design:** [principles](docs/PRINCIPLES.md), [protocol](docs/spec/axis-e047.md) and [test vectors](docs/spec/axis-e047-vectors.txt), [Mesh design](docs/mesh.md), [app plan](docs/app.md)
- **Review:** [review guide](docs/REVIEW.md), [current status](docs/HANDOFF.md), [Mesh audit](mesh/AUDIT.md), [experiments](docs/kb/README.md)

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
