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

- [core/](core/) provides the C connection engine and a controller-driven reference executable.
- [platform/](platform/) supplies drivers and host I/O. Xtrim owns enrollment, profiles, installation and updates.
- [Experiments](docs/kb/experiments/) preserve the evidence and link to the [archived lab](https://github.com/Zichao-xu/AXIS/tree/61cbaf6/lab).
- `make check` runs the documentation, size and data path checks. `make ci-check` also checks build dependencies, workflow coverage and gate rules with PyYAML.

## Integration

Embed the [device API](core/include/axis/device.h) or start `axis -f -` and use the [controller interface](platform/README.md#interface-to-a-host-application).
A trusted controller provisions each pair and supplies its secret. The engine checks peers and owns the session across paths.
For signed profiles, pairing and services use [Xtrim](https://github.com/Zichao-xu/Xtrim) with its own pinned engine. This source revision cannot replace that pin directly.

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

See [device test results](docs/HANDOFF.md#earlier-device-acceptance) for what has been tried on real hardware.

## Learn more

- **Design:** [principles](docs/PRINCIPLES.md), [protocol](docs/spec/axis-e047.md) and [test vectors](docs/spec/axis-e047-vectors.txt)
- **Integrate:** [platform](platform/README.md), [C headers](core/include/axis/)
- **Review:** [review guide](docs/REVIEW.md), [current status](docs/HANDOFF.md), [experiments](docs/kb/README.md)

## Third-party code

<details>
<summary>Components, upstream versions and licenses</summary>

| Directory | Source | Version | License | Contents |
|---|---|---|---|---|
| `mlkem-native/` | [pq-code-package/mlkem-native](https://github.com/pq-code-package/mlkem-native) | v2.1.0 `4d69d6b0358e678e3a694ea1bb8404a41770f68e` | Apache-2.0 / ISC / MIT | ML-KEM (FIPS 203), with x86 and AArch64 assembly. AXIS builds `mlkem/mlkem_native.c` as a single translation unit. |
| `mldsa-native/` | [pq-code-package/mldsa-native](https://github.com/pq-code-package/mldsa-native) | v2.1.0 `c9999d77599a9f0f0281ad745ad59a83f177b22c` | Apache-2.0 / ISC / MIT | ML-DSA (FIPS 204) reference code with x86 and AArch64 assembly. |

The [wolfGuard source note](docs/kb/reference-implementations.md#wolfguard) records the earlier reference copy and its license. Record the upstream version in the commit message when updating a third-party copy.

</details>

## License

AXIS-owned engine, shared interfaces, and macOS and Windows adapters
use `GPL-2.0-only OR Apache-2.0`. Linux-specific module code and its
dedicated build and test files use `GPL-2.0-only`. See the [file map and
commercial terms](LICENSING.md) and [full license texts](LICENSES/).

Apache 2.0 permits commercial use under its terms. Contact the maintainers
for a separate commercial license. Prior grants and third-party licenses
remain in force. The [current Linux binary module](platform/linux/kmod/README.md)
cannot be distributed with its present assembly.
