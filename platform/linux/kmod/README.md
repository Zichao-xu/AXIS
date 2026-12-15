# Linux kernel data path (experimental, D009, D011)

An `axis` network device that seals and opens AXIS data packets in the kernel with the core's own `dataplane.c` and AEAD assembly (compiled through `compat/`, a freestanding shim). The handshake stays in userspace; [D009](../../../docs/kb/decisions/D009-linux-kernel-data-path.md) gives the design, measurements and open work.

ARM64 and x86-64 support up to 16 peers. Use `axis-tun` with `DataPath = kernel` for handshakes and rekeying. The static-key test tool `axis-kctl` bypasses the handshake. Both carry IPv4 and IPv6 inside the tunnel over IPv4 UDP.

Build `axis-tun` and load the matching module in a disposable Linux VM with iperf3 and iproute2. Run `sudo bash test/dual-stack.sh`, then `sudo MODE_B=userspace bash test/dual-stack.sh`. The script checks prefix ownership, state, transfer and restart in temporary network namespaces.

```sh
make                      # build/axis.ko and axis-kctl, against the running kernel
sudo ./test/netns.sh      # two namespaces, a device in each, static keys, ping
sudo ./test/wg-netns.sh   # kernel WireGuard in the same topology
sudo ./test/bench.sh axa axb      # latency, TCP, UDP; compare with wga wgb
python3 test/wirecheck.py x.pcap KEY   # open captured packets with an independent AES-GCM
```

Not for deployment. Licensing: the OpenSSL-derived assembly is Apache-2.0; a binary module that links it with GPL-only kernel symbols is not to be distributed. Replace it with GPL-compatible code (CRYPTOGAMS dual-licensed originals or the kernel's own) before shipping binaries.
