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

### Flow stability and latency under load

Use a dedicated Linux test VM with at least two CPUs, Python 3.11+, iperf3,
iproute2 and netem. Build the module and `make -C ../../../core build/axis-tun`
first. Run these tests separately on an idle kmode-netns pair. The lane test
blocks reverse traffic on the test veth for one second and checks TCP recovery
and the outgoing DATA lane. Other concurrent traffic invalidates the capture.

```sh
sudo MODE_B=kernel bash test/kmode-netns.sh
sudo ip netns exec kma python3 test/lane.py
sudo ip netns exec kma python3 test/load.py --seconds 5 --pps 100000
sudo bash test/kmode-netns.sh down
```

The load test emits JSON lines for idle, one and four TCP streams, then
64/128/256-byte UDP payloads. The receiver runs on CPU 1. Change `--port`
between immediate repeats to avoid TCP port reuse. A separate 64-byte UDP
echo samples RTT every 2 ms. Missed send slots and unanswered probes after
a 200 ms drain are reported separately. Percentiles include userspace
scheduling and only count replies. See [E021](../../../docs/kb/experiments/E021-linux-lanes.md).

For a matched-load check, rotate the same total probe rate over 64 UDP
source ports and set an aggregate TCP rate across all streams.

```sh
sudo ip netns exec kma python3 test/load.py --echo-flows 64 --tcp-mbps 5000 --tcp-only
```

Both namespaces share one monotonic clock. The echo stamps its reply so the
test can report forward and return percentiles separately. Directional
percentiles do not add up to the RTT percentile. Check actual throughput and
missed probes alongside P99. Leaving out `--tcp-mbps` runs TCP unpaced.
See [E022](../../../docs/kb/experiments/E022-loaded-response.md).

### Separate the bulk and probe paths

In the same disposable four-CPU VM, start a fresh kernel pair. Install
WireGuard tools first. The script adds a temporary kernel WireGuard pair
and a direct IPv4 route, and sets RPS on both veth interfaces to CPUs 2–3.
Run once per setup. Teardown removes all three paths.

```sh
sudo MODE_B=kernel bash test/kmode-netns.sh
sudo bash test/cross.sh 5000 >cross.jsonl
sudo bash test/kmode-netns.sh down
```

Each row carries the actual TCP rate, VM busy fraction and concurrent RTT
probes on all three paths. The argument is aggregate TCP Mbps. Compare
like-for-like receiver rates. The direct probe is a control for interference
shared across paths. It still uses the same VM, veth and traffic generators.
See [E023](../../../docs/kb/experiments/E023-cross-path.md).

### Application CPU placement

On a fresh four-vCPU pair as above, replace the cross-path command with
`sudo bash test/cross.sh placement >placement.jsonl`. Use a threaded iperf3
(one worker per stream) and Linux scheduler statistics. This mode tests all
four combinations of application CPU pairs during each live connection.
A value of 0 in `bulk` or `small` means CPUs 0 and 1, a value of 1 means
CPUs 2 and 3. The first CPU runs the client and the second the server.
The driver, interrupts and other kernel work can still use either pair.
Each JSON line includes a receiver rate and three concurrent probe results.
The wait fields are cumulative scheduler delays over a window, in ms.
See [E024](../../../docs/kb/experiments/E024-application-placement.md).

### Receive steering

On a fresh four-vCPU test pair, use `sudo bash test/cross.sh rps >rps.jsonl`
instead of placement mode. Run from the module directory and tear down the
pair afterwards. The clients stay on CPU 0 and servers on CPU 1. During
each live transfer, both underlay veth devices cycle through four RPS masks:
`0` (off), `3` (CPUs 0–1), `c` (CPUs 2–3) and `f` (all four).
The script checks each readback and restores the test setup mask `c`
on exit. This does not change the host or tunnel interfaces.

Rows include the mask, whole-VM busy fraction and per-CPU NET_RX softirq
counts. These counts include other activity and are not packet counts.
See [E025](../../../docs/kb/experiments/E025-receive-steering.md).

Not for deployment. Licensing: the OpenSSL-derived assembly is Apache-2.0; a binary module that links it with GPL-only kernel symbols is not to be distributed. Replace it with GPL-compatible code (CRYPTOGAMS dual-licensed originals or the kernel's own) before shipping binaries.
