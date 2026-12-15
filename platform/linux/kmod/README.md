# Linux kernel data path (experimental, D009, D011)

An `axis` network device that seals and opens AXIS data packets in the kernel with the core's own `dataplane.c` and AEAD assembly (compiled through `compat/`, a freestanding shim). The handshake stays in userspace; [D009](../../../docs/kb/decisions/D009-linux-kernel-data-path.md) gives the design, measurements and open work.

ARM64 and x86-64 support up to 16 peers. Use `axis-tun` with `DataPath = kernel` for handshakes and rekeying. The static-key test tool `axis-kctl` bypasses the handshake. Both carry IPv4 and IPv6 inside the tunnel over either IPv4 or IPv6 UDP.

Build `axis-tun` and load the matching module in a disposable Linux VM with iperf3, iproute2, nftables and Python 3. Run from this directory. The test uses temporary namespaces and keys. It checks both inner address families, prefix ownership, state, TCP transfer and peer restart.

```sh
for family in 4 6; do
    sudo OUTER=$family bash test/dual-stack.sh
    sudo OUTER=$family MODE_B=userspace bash test/dual-stack.sh
done
sudo OUTER=both bash test/dual-stack.sh   # cut IPv4, then IPv6, and check session continuity
sudo OUTER=both MODE_B=userspace bash test/dual-stack.sh
sudo OUTER=6 LONG=1 bash test/dual-stack.sh  # cross a rekey
sudo OUTER=6 UDP=1 BENCH=1 bash test/dual-stack.sh
```

`BENCH=1` compares one and four TCP flows over fixed ports on a four-CPU VM. `UDP=1` measures delivered 64-byte datagrams per second in thousands. Keep the CPU count and network layout fixed when comparing builds.

```sh
make                      # build/axis.ko and axis-kctl, against the running kernel
sudo ./test/netns.sh      # two namespaces, a device in each, static keys, ping
sudo ./test/wg-netns.sh   # kernel WireGuard in the same topology
sudo ./test/bench.sh axa axb      # latency, TCP, UDP; compare with wga wgb
python3 test/wirecheck.py x.pcap KEY   # open captured packets with an independent AES-GCM
```

Not for deployment. Licensing: the OpenSSL-derived assembly is Apache-2.0; a binary module that links it with GPL-only kernel symbols is not to be distributed. Replace it with GPL-compatible code (CRYPTOGAMS dual-licensed originals or the kernel's own) before shipping binaries.
