# E040 · What an observer sees during setup

2026-12-18 · codex/unified-axis · c2ee76a with prior local edits

[Constantin's comment](https://x.com/Pa3_14zh/status/2133571626805387552)
raises two separate questions. Does the listener reply before pair
authentication? Can an observer recognize an exchange between real
peers? [E021](E021-v3-privacy.md) reproduced early replies in v3.
[E033](E033-admission.md) checked pair membership before replying,
with copied valid requests still unresolved. Principle 7 rules out
adding decoy replies to strangers. This experiment covers the second
question for native UDP only.

## Findings

The earlier admission change leaves a repeatable exchange. Within
each of six groups, all 256 runs had the same lengths and directions
as the group's first run. Twenty byte positions in the initial HELLO
were constant within each group. This counts constant values only.
Fields can occupy fixed positions while their contents change.
All 512 retried confirmations matched the original byte for byte.

| UDP payload bytes in normal setup | HELLO | RESP | CONF | Receipt |
| --- | ---: | ---: | ---: | ---: |
| v3 | 1224 | 1188 | 132 | 32 |
| Paired lab build | 1232 | 1196 | 140 | 32 |

Across nDPI 4.2 and [6.0](https://github.com/ntop/nDPI/releases/tag/6.0),
with and without IP/port guessing, each pass reported the same 1,536
AXIS flows as Unknown. Each identified both WireGuard control flows.
The DTLS and QUIC files have mixed labels, recorded in the
[results](data/E040-visibility.txt). This checks the behavior of two
stock readers. A dedicated classifier could use different evidence.
See the separate evaluation of another protocol in
[OpenVPN is Open to VPN Fingerprinting](https://arxiv.org/abs/2403.03998).
Its accuracy estimates do not transfer to AXIS.

Of 629 [upstream captures](https://github.com/ntop/nDPI/tree/6.0/tests/cfgs/default/pcap),
336 contributed 39,721 eligible UDP packets in 3,894 flows, 292 had
none and one truncated file (fuzz-2021-10-13.pcap) was excluded.
No first observed payload measured 1224 bytes, though ten packets
did elsewhere. In 12 files, 42 flows started with 1232 observed bytes.
One QUIC interop file contributed 30. This rules out uniqueness of
1232 in this set. Zero matches cannot establish uniqueness of 1224.
The corpus is a regression suite with correlated examples. It gives
no deployment prevalence or full-sequence false positive estimate.

## Method and limits

Use fresh pairs in the device simulator for normal setup, cookie
pressure and first CONF loss at the receiver. Record sender output
including the lost packet. Assert key establishment and delivery of
one four-byte message each way. The last two lengths reflect that
fixed workload. Ethernet, IPv4, UDP and timestamps are synthetic.
The paired build uses the existing scalar patch combining E033,
candidate C and [E037](E037-biscuit.md), without E038. No live traffic.

Count complete unfragmented IPv4 UDP and direct IPv6 UDP packets.
Group bidirectional endpoint pairs per file without an idle timeout.
The first eligible packet can occur mid-session. The counter recovered
all 1,536 generated flows and 10,752 packets. The sanitized corpus
run reproduced the aggregate counts.

From the repo root, set OUT to a new absolute directory and PC to the
6.0 tests/cfgs/default/pcap directory. Repeat the reader step with
each ndpiReader executable. Results label 4.2 as old, 6.0 as new,
and guessing disabled as dpi.

```sh
sh lab/privacy/visibility.sh "$OUT"
sh lab/privacy/read-visibility.sh "$READER" "$OUT" "$PC"
cc -O2 -Wall -Wextra lab/privacy/lengths.c -lpcap -o "$OUT/count"
"$OUT/count" "$OUT"/*/*.pcap
"$OUT/count" "$PC"/*.pcap "$PC"/*.pcapng "$PC"/*.cap
```

Close the offline baseline here. Reopen the field accuracy question
only with independent, representative labeled traffic and a held-out
evaluation. No protocol change follows from these results.
