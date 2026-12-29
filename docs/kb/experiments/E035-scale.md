# E035 · Private lookup under sustained load

2026-12-18 · codex/unified-axis · c2ee76a with prior local edits

Keep [E034](E034-private-lookup.md) C as a small-listener research
candidate. Close the claim of B-like throughput at every size. C visits
every pair for every HELLO. B searches a sorted stable identifier.
No wire decision, deployment, production edits or principle exception.

## Results

[Measurements](data/E035-scale.txt) on one Apple M3 Pro. The Linux
arm64 VM had four vCPUs. Rosetta exercised the x86-64 AES implementation
under translation. These are three execution environments on one CPU.
The 60 s runs overlapped. Compare B and C within rows only.

| 1024 pairs, B / C | Valid lookup µs | Pair trial median ms | Pair trial p99 ms | Requests/s | Valid service p99 µs |
|---|---:|---:|---:|---:|---:|
| macOS arm64 | 2.23 / 4.63 | 2.74 / 2.83 | 3.00 / 5.08 | 369330 / 179202 | 4.0 / 14.0 |
| macOS translated x86-64 | 3.65 / 6.89 | 3.13 / 3.22 | 3.47 / 6.06 | 258020 / 130977 | 5.0 / 21.0 |
| Linux arm64 VM | 4.01 / 12.65 | 3.86 / 4.11 | 4.25 / 8.72 | 225486 / 69731 | 8.6 / 36.6 |

Valid lookup uses E034's separate CPU benchmark. The remaining columns
use [scale.c](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/scale.c) and monotonic wall time.

* One hub held 1024 independent identities and pair secrets provisioned
  through the core API. Each variant used the same pairs within a run.
  Sequential trials included client setup, v3 handshake, confirmation,
  both directions of encrypted payload and a negative control. All 6144
  trials passed. All 6144 CONF substitutions using the next pair's
  admission key were rejected before session installation. The wrapper
  checks CONF against the selected peer and wipes temporary keys. The
  original core then repeats verification across all peers. This shared
  cost masks lookup differences. The trials exclude transport and CLI
  pairing. They do not measure simultaneous network connections.
* After setup a single busy worker cycled through recorded HELLOs for
  60 seconds per variant. One in ten was valid. The rest retained the
  lookup and tag with a changed body, requiring full verification.
  C returned the expected decision on all 22794662 calls. This measures
  admission only, excluding queues, handshake execution and network I/O.
  Valid p99 uses the lower edge of a 0.1 µs bin. A separate native 10 s
  repeat yielded 97%, 93% and 48% of B throughput at 16, 64 and 1024.
  Pair p99 differences varied on repeat. No production latency bound
  or crossover threshold follows from these samples.

## Linux driver

A disposable Linux 7.0.0-48-generic guest ran the existing axis.ko with
17 isolated namespaces and forced kernel mode. One hub and 16 leaves
used signed CLI profiles. A lab copy of the userspace handshake service
handled admission. The module handled encrypted DATA. The current
service has 16 peer slots. Each mode delivered 6400/6400 echo replies
in each direction with 1000-byte payloads after warmup. Hub HELLO gate
medians were 73.92, 8.03 and 8.34 µs for A, B and C across 16 samples
each. These startup samples and paced pings do not establish driver
saturation performance. The first fixture placed its send hook before
the packet copy and failed warmup. Moving it after the copy and rerunning
all modes produced the recorded results.

## Privacy and limits

All three E034 regressions matched the saved non-timing output. Each
set of 1024 fresh C handshakes had zero repeated hints. Exact retries
repeat the same hint. A fixed zero-key and zero-tag OpenSSL HMAC-SHA3-256
and AES-256 vector checked scalar and parallel paths on all three.
ProVerif reproduced E034's passive two-transcript and erasure controls.
No stable identifier goes on the wire in C. No new durable counter,
round trip or session secret is required. The key expansion uses 244
bytes per cached direction per pair. The lab holds static peers only.

These checks leave active correlation, copied requests, timing leakage,
key compromise linkage and dynamic removal unproven. The lab service
retains existing RESET behavior and does not exercise cookie mode.
It cannot certify general silence or forward secrecy for a new wire
version. Native x86 hardware, physical routers, long-duration concurrent
handshakes and larger kernel tables remain untested. Stop here unless
a new candidate changes the per-pair scan or new hardware is available.

## Reproduction

Run on AES-capable hosts. Use a separate output directory and
UNAME_M=x86_64 with CC='clang -arch x86_64 -maes' for Rosetta.
The seven core suites passed. Native ASan/UBSan passed at 64 pairs.

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk private-lookup build/e035
core/build/e035 1024 60
for n in 16 64 1024; do core/build/e035 "$n" 10; done
sh lab/privacy/lookup-model.sh /path/to/proverif
```

In a disposable arm64 Linux source copy without Git metadata, build
core/build/axis-tun and platform/linux/kmod/build/axis.ko first. Use
-march=armv8-a+crypto for the standalone lab programs. Run
`bash lab/privacy/guest-build.sh` then `sudo bash lab/privacy/guest-net.sh`.
The script needs an unused module and no existing namespaces. It removes
test profiles and namespaces on exit. Discard the guest copy after use.
