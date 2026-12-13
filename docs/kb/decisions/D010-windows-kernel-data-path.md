# D010 — Windows kernel data path

Status: accepted for exploration by the owner (2026-12-12), after D009 (Linux). Test signing on the owner's Windows test machine approved.

Update (owner, 2026-12-14): no longer an exploration. The kernel data path is AXIS's main line on every platform; the userspace data path in `axis-tun` is the reference implementation and the fallback until the kernel path is accepted on real devices.

## Decision

Same split as D009, framework after WireGuardNT (`wireguard-nt`):

| Where | What | wireguard-nt counterpart |
|---|---|---|
| kernel driver `axis.sys` | NDIS 6 miniport, virtual IP adapter (`NdisMediumIP`, `IF_TYPE_PROP_VIRTUAL`); seal and open, lanes and replay windows, allowed IPs, endpoint; UDP through WSK (Winsock Kernel) with batched send and receive | `driver/device.c`, `send.c`, `receive.c`, `socket.c` |
| userspace service | handshake (ML-KEM + X25519), cookies, RESET, path set, `.conf`, UAPI; installs session keys over IOCTL | `wireguard.dll` + tunnel service, `driver/ioctl.c` |
| crypto | core `dataplane.c` and AES-GCM assembly in Win64 / COFF form, inside `KeSaveExtendedProcessorState` sections | `crypto-amd64.asm` |

Adapters are created by the service as software devices (`SwDeviceCreate`) with the `Axis` hardware ID, as wireguard-nt does.

## Steps

1. **Skeleton** (branch `winkm`): miniport registration, attributes, OIDs; the adapter comes up and drops packets. Built and test-signed in CI (`windows-driver` workflow, windows-2022, WDK).
2. **Data path**: WSK UDP socket, seal on send, open on receive, keys and peers by IOCTL from a test tool (as `axis-kctl` on Linux).
3. **Crypto assembly**: Win64 output of the same OpenSSL / BoringSSL generators (`core/arch/x86_64`), tier tests in CI.
4. **Service**: Windows port of the control side of `axis-tun` (device layer, handshake, timers, path set) driving the driver.
5. **Measure** against WireGuardNT on the test machine, then ARM64.

## Constraints

- Loading needs test-signing mode on the test machine (`bcdedit /set testsigning on`, Secure Boot off). Distribution needs an EV code-signing certificate and Microsoft attestation signing, as WireGuard does; not before the data path is measured.
- Licensing: the OpenSSL-derived assembly is Apache-2.0; the driver is MIT, so no GPL conflict on Windows.
- Principle 11: platform code with its own budget, as asked for D009.
