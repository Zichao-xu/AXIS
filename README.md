<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/brand/axis-light.png">
  <img src="docs/brand/axis-dark.png" width="128" height="128" alt="AXIS logo">
</picture>

# AXIS

**Secure connections that stay up as machines and networks change.**

AXIS is a secure connection between two devices: a small post-quantum core with an engine and kernel drivers for Linux (including OpenWrt), macOS and Windows. It works on its own, as WireGuard does. To connect many devices, find them across networks or install everything for you, use Xtrim, the product built on this core.

> **Experimental.** AXIS has not had an independent security review. Keep peers and drivers on compatible revisions.

**Source only.** Build from a pinned commit or get the [Xtrim packages](https://github.com/Zichao-xu/Xtrim). [Earlier binaries through v31](https://github.com/Zichao-xu/AXIS/releases) remain available for reproducibility.

## Connect two devices

Each device creates a private profile, and one device pairs them. Run these with the `axis` engine:

```sh
axis init site.conf                            # on each device; exchange the public site.conf.pub files
axis pair site.conf other.conf.pub link        # on one device; send link to the other
axis pq-import site.conf other.conf.pub link   # on each device: the peer's values
axis -f site.conf                              # on each device, as root
axis show axis0                                # live state
```

Check the other card's fingerprint through a trusted channel. `pq-import` prints the peer's public key, then a fingerprint and a record: put the first in `PublicKey` and the other two, joined, in `PQPeer`. The [example profile](platform/axis.conf.example) shows the rest. A program can run the engine and change its peers live through [one interface](platform/README.md#interface-to-a-host-application).

## What it does

- **Keeps sessions through network changes.** A tunnel can move between Wi-Fi, cellular, IPv4 and IPv6 without starting over.
- **Uses one cryptographic design.** ML-KEM-768 for key exchange, ML-DSA-44 for identities and AES-256-GCM for traffic, with no negotiation and no classical fallback. The [specification](docs/spec/axis-e047.md) is public.

## Platform support

AXIS moves traffic in the kernel where a driver is available and otherwise in userspace. All drivers share [one core](platform/README.md).

| System | Kernel driver | Without the driver |
| --- | --- | --- |
| Linux, OpenWrt | [Module](platform/linux/kmod/README.md), built for your kernel | Userspace |
| Windows | [NDIS driver](platform/windows/kmod/README.md) | Userspace through Wintun |
| macOS, Apple silicon | [Kernel extension](platform/macos/kext/README.md), requires reduced system security | Userspace |
| macOS, Intel | None | Userspace |

See [device test results](docs/HANDOFF.md#accepted-on-real-devices) for what has been tried on real hardware.

## Build

```sh
make         # the engine: core/build/axis
make test    # core checks
```

## Learn more

- **Design:** [principles](docs/PRINCIPLES.md), [protocol](docs/spec/axis-e047.md) and [test vectors](docs/spec/axis-e047-vectors.txt)
- **Integrate:** [platform](platform/README.md), [C library](packages/axiscore/README.md)
- **Review:** [review guide](docs/REVIEW.md), [current status](docs/HANDOFF.md), [experiments](docs/kb/README.md)

## Third-party code

| Directory | Source | Version | License | Contents |
|---|---|---|---|---|
| `wolfguard/` | [wolfSSL/wolfGuard](https://github.com/wolfSSL/wolfGuard) | `ebf6933645bc92ad2bba9c42b6d96a4b7db32897` | GPL-2.0 | Reference implementation for Linux using AES-256-GCM, secp256r1, and SHA-256. Includes `wolfguard.ko` and `wg-fips`, depends on wolfSSL, and uses a distinct wire protocol. |
| `mlkem-native/` | [pq-code-package/mlkem-native](https://github.com/pq-code-package/mlkem-native) | v2.1.0 `4d69d6b0358e678e3a694ea1bb8404a41770f68e` | Apache-2.0 / ISC / MIT | ML-KEM (FIPS 203), with x86 and AArch64 assembly. AXIS builds `mlkem/mlkem_native.c` as a single translation unit. |
| `mldsa-native/` | [pq-code-package/mldsa-native](https://github.com/pq-code-package/mldsa-native) | v2.1.0 `c9999d77599a9f0f0281ad745ad59a83f177b22c` | Apache-2.0 / ISC / MIT | ML-DSA (FIPS 204) reference code with x86 and AArch64 assembly. |
| `libaegis/` | [aegis-aead/libaegis](https://github.com/aegis-aead/libaegis) | `9cbf48a77c32184b0695e7f87389add8c862adc0` | MIT | AEGIS implementations used for comparison with AES-256-GCM, with x86 and ARM acceleration. |

The AXIS core is written in C. wolfGuard is included for reference. Record the upstream version in the commit message when updating a third-party copy.

## License

AXIS's own code is MIT-licensed ([LICENSE](LICENSE)). Third-party directories keep their own licenses, listed above.
