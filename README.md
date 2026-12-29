<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/brand/axis-light.png">
    <img src="docs/brand/axis-dark.png" width="112" height="112" alt="AXIS">
  </picture>
</p>

<h1 align="center">AXIS</h1>

Connect two devices over an encrypted tunnel that stays up as network paths change.

**Source only** · [Build](#build) · [Platform support](#platform-support) · [Protocol](docs/spec/axis-e047.md)

> **Experimental.** AXIS has not had an independent security review. Keep peers and drivers on compatible revisions.

## Build

Choose a pinned commit and build the engine locally. For ready-to-install packages, device discovery and multi-device networks, use [Xtrim](https://github.com/Zichao-xu/Xtrim).

```sh
make         # Build core/build/axis
make test    # Run the core checks
```

## Source layout

- [core/](core/) builds the engine and exposes the C API. [platform/](platform/) supplies driver and host integration. The Windows engine and the [standalone SDK](packages/axiscore/) both use the core build's Wintun dependency.
- [packages/axiscore/](packages/axiscore/) assembles a local SDK from that source. Product apps, installers, Mesh and package feeds live in Xtrim.
- [lab/](lab/) contains experiments. Engine and SDK builds, tests and CI use no lab code. Only lab benchmarks use libaegis.
- `make check` runs the documentation, size and data path checks. `make ci-check` also checks build dependencies, workflow coverage and gate rules with PyYAML.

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

## Learn more

- **Design:** [principles](docs/PRINCIPLES.md), [protocol](docs/spec/axis-e047.md) and [test vectors](docs/spec/axis-e047-vectors.txt)
- **Integrate:** [platform](platform/README.md), [C library](packages/axiscore/README.md)
- **Review:** [review guide](docs/REVIEW.md), [current status](docs/HANDOFF.md), [experiments](docs/kb/README.md)

## Third-party code

<details>
<summary>Components, upstream versions and licenses</summary>

| Directory | Source | Version | License | Contents |
|---|---|---|---|---|
| `mlkem-native/` | [pq-code-package/mlkem-native](https://github.com/pq-code-package/mlkem-native) | v2.1.0 `4d69d6b0358e678e3a694ea1bb8404a41770f68e` | Apache-2.0 / ISC / MIT | ML-KEM (FIPS 203), with x86 and AArch64 assembly. AXIS builds `mlkem/mlkem_native.c` as a single translation unit. |
| `mldsa-native/` | [pq-code-package/mldsa-native](https://github.com/pq-code-package/mldsa-native) | v2.1.0 `c9999d77599a9f0f0281ad745ad59a83f177b22c` | Apache-2.0 / ISC / MIT | ML-DSA (FIPS 204) reference code with x86 and AArch64 assembly. |
| `libaegis/` | [aegis-aead/libaegis](https://github.com/aegis-aead/libaegis) | `9cbf48a77c32184b0695e7f87389add8c862adc0` | MIT | AEGIS implementations used for comparison with AES-256-GCM, with x86 and ARM acceleration. |

The [wolfGuard source note](docs/kb/reference-implementations.md#wolfguard) records the earlier reference copy and its license. Record the upstream version in the commit message when updating a third-party copy.

</details>

## License

AXIS uses [GNU AGPL version 3 only](LICENSE) (`AGPL-3.0-only`) for its own software in this edition. Commercial use and sale are allowed. If you modify the program and your version supports remote network interaction, prominently offer all remote users its Corresponding Source at no charge under section 13.

See [licensing and exceptions](LICENSING.md) for the [historical MIT grant](LICENSE-MIT), the historical Linux kernel GPLv2 option and third-party terms. The current Linux binary module remains unsuitable for distribution under the [existing licensing restriction](platform/linux/kmod/README.md).
