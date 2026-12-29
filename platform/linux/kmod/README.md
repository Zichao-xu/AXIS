# Linux kernel data path (experimental, D009 phase 1)

An `axis` network device that seals and opens AXIS data packets in the kernel with the core's own `dataplane.c` and AEAD assembly (compiled through `compat/`, a freestanding shim). The handshake stays in userspace; [D009](../../../docs/kb/decisions/D009-linux-kernel-data-path.md) gives the design, measurements and open work.

Phase 1 limits: arm64 (AES + PMULL) and x86-64 (AES-NI + PCLMULQDQ; core self-test at load), originally 16 peers, session keys installed by the test tool `axis-kctl` (no handshake, rekey or path set yet), messages other than data are dropped. Wire format as spec version 2.

The current E047 driver supports 100 remote slots per interface with a
matching controller. The separate test host provides disposable node identities.
See managed scale tests (Xtrim `mesh/lab/README.md`).

```sh
make                      # build/axis.ko and axis-kctl, against the running kernel
sudo ./test/netns.sh      # two namespaces, a device in each, static keys, ping
sudo ./test/wg-netns.sh   # kernel WireGuard in the same topology
sudo ./test/bench.sh axa axb      # latency, TCP, UDP; compare with wga wgb
python3 test/wirecheck.py x.pcap KEY   # open captured packets with an independent AES-GCM
make -C ../../../core build/fixture
sudo ./test/ipv6.sh ../../../core/build/fixture build/axis.ko    # both families inside and outside, both data paths, one session across them
sudo ./test/rekey.sh ../../../core/build/fixture build/axis.ko   # both peers rekey together, 10 ms flows, no loss (issue 20)
```

Not for deployment. Licensing: the OpenSSL-derived assembly is Apache-2.0; a binary module that links it with GPL-only kernel symbols is not to be distributed. Replace it with GPL-compatible code (CRYPTOGAMS dual-licensed originals or the kernel's own) before shipping binaries.
