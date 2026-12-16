# AXIS

**[AXIS v6 preview](https://github.com/Zichao-xu/AXIS/tree/v6)** brings the terminal client and Linux Mesh together with fully post-quantum public-key cryptography. ML-DSA-44 signs identity cards, ML-KEM-768 protects pairing and establishes session keys, and AES-256-GCM encrypts tunnel traffic. Each pair of devices authenticates its handshake with a unique shared secret.

[Downloads](https://github.com/Zichao-xu/AXIS/releases/tag/v6) · [Pair devices](https://github.com/Zichao-xu/AXIS/blob/v6/app/README.md#manage-a-local-profile) · [Set up Mesh](https://github.com/Zichao-xu/AXIS/blob/v6/mesh/native/README.md) · [Protocol v3](https://github.com/Zichao-xu/AXIS/blob/v6/docs/spec/axis-v3.md)

Upgrade all peers, services and drivers together and re-enroll every device. Pairing and handshakes both rely on ML-KEM-768. There is no classical fallback.

## Earlier implementation on this branch

The source and instructions below describe the earlier hybrid protocol. Use the [v6 source](https://github.com/Zichao-xu/AXIS/tree/v6) for the post-quantum preview.

Configure each peer with the other’s public key and allowed IP ranges. Give the initiating peer an endpoint, then send packets through the tunnel interface. AXIS handles handshakes, key rotation, and endpoint roaming.

**The connection is the invariant. Machines and paths are variables.**

AXIS is a kernel-driven tunnel: on every platform the data path runs in the kernel (a Linux module, a Windows NDIS driver, a macOS kext), all built on one shared kernel core, while the handshake, rekeying and path selection stay in the userspace `axis-tun`. Protocol logic exists once. The userspace data path in `axis-tun` is the reference implementation and the fallback where a kernel path is not available yet. Platform-specific code handles only network interfaces, sockets and the control channel. See [platform integrations](platform/README.md).

AXIS v2 is experimental. It is being developed as the transport core for Xtrim and CustHub. NAT traversal, relays, and configuration distribution are outside the scope of the core; the core keeps a set of paths per peer and recovers from a peer restart (D008).

## Documentation

- [Protocol specification](docs/spec/axis-v2.md) and [test vectors](docs/spec/axis-v2-vectors.txt)
- [Design principles](docs/PRINCIPLES.md) and [review guide](docs/REVIEW.md)
- [Platform integrations and deployment files](platform/README.md), [Mesh plan](docs/mesh.md), [App plan](docs/app.md)
- [Research notes](docs/kb/README.md), including the [cryptography survey](docs/kb/03-cryptography.md), and [experiments](lab/)

## Third-party code

| Directory | Source | Version | License | Contents |
|---|---|---|---|---|
| `wolfguard/` | [wolfSSL/wolfGuard](https://github.com/wolfSSL/wolfGuard) | `ebf6933645bc92ad2bba9c42b6d96a4b7db32897` | GPL-2.0 | Reference implementation for Linux using AES-256-GCM, secp256r1, and SHA-256. Includes `wolfguard.ko` and `wg-fips`, depends on wolfSSL, and uses a distinct wire protocol. |
| `mlkem-native/` | [pq-code-package/mlkem-native](https://github.com/pq-code-package/mlkem-native) | v2.1.0 `4d69d6b0358e678e3a694ea1bb8404a41770f68e` | Apache-2.0 / ISC / MIT | ML-KEM (FIPS 203), with x86 and AArch64 assembly. AXIS builds `mlkem/mlkem_native.c` as a single translation unit. |
| `mldsa-native/` | [pq-code-package/mldsa-native](https://github.com/pq-code-package/mldsa-native) | v2.1.0 `c9999d77599a9f0f0281ad745ad59a83f177b22c` | Apache-2.0 / ISC / MIT | ML-DSA (FIPS 204) reference code with x86 and AArch64 assembly. |
| `fiat/` | [mit-plv/fiat-crypto](https://github.com/mit-plv/fiat-crypto), via ring | ring 0.17.14 | Apache-2.0 / MIT / BSD-1 | Generated Curve25519 field arithmetic used by the AXIS X25519 implementation in `core/src/x25519.c`. |
| `libaegis/` | [aegis-aead/libaegis](https://github.com/aegis-aead/libaegis) | `9cbf48a77c32184b0695e7f87389add8c862adc0` | MIT | AEGIS implementations used for comparison with AES-256-GCM, with x86 and ARM acceleration. |
| `custhub-punch/` | CustHub | `d1e8b90` (CustHub 38) | GPL-3.0 | TCP and UDP hole punching, NAT detection, and UPnP code from CustHub. The sources depend on the rest of CustHub. Bundled KCP is MIT-licensed. |

The AXIS core is written in C. wolfGuard is included for reference. Record the upstream version in the commit message when updating a third-party copy.

## License

AXIS's own code is MIT-licensed ([LICENSE](LICENSE)). Third-party directories keep their own licenses, listed above.
