# E031 · Can the first flight validate a changed return path?

2026-12-18 · codex/unified-axis · c2ee76a with local E026 repairs

**No general solution under the tested constraints.** Binding a handshake
to a known external address stops copied messages from a different source.
It does not establish who can receive there now. A first arrival at a
reassigned tuple defeats even perfect duplicate tracking. Keep production
unchanged.

## Mechanism and assumptions

[Timed fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/path-proof.c) · [Results](data/E031-path-proof.txt)

B loses session state. A's NAT mapping simultaneously changes. B remains
reachable. On an independent mapping event A starts a fresh handshake
using its still configured peer, even without a peer restart signal.
Unknown DATA causes no reply. There is no challenge flight beyond the
existing exchange. The trigger may also rekey a healthy session.
A mapping change before B restarts need not produce another event.

The test oracle supplies the exact destination-specific external IPv4
address and port. No gateway discovery was implemented. The fixture
replaces the 16-byte mac1 slot on A's HELLO and CONF with a truncated
HMAC-SHA3-256 covering the prefix and mac2. Its temporary key derives
from the pair secret, separate label, ordered IDs and external tuple.
B uses the observed source, checks the proof before processing the
message and reconstructs the original mac1 for the v3 engine. This
also gates duplicate CONF handling. No new persistent record, timer,
payload tag or traffic-key retention. No packet grows. Temporary keys
are wiped. Only the A-initiated recovery leg is wrapped. This is a wire
experiment incompatible with ordinary v3. It assumes one peer. Pair
lookup, load protection, later traffic identification after disclosure
and symmetric coverage require review. No production adoption.

## Deadline

A sends every 10 ms except in bursts (130 ms active per 370 ms).
Sweep the same 4742 restart cases as [E030](E030-ticket.md). D008 uses
the same demand. Candidates first present a copy from a different port
to the verification gate for each protected control. No such copy passed.
Compare time from restart to first useful A payload at B and require
continued delivery both ways. Time is simulated with real v3 crypto,
100 ms ticks, symmetric delay and no CPU or gateway lookup cost.

| External mapping notification | At least as fast as D008 | One-way, 10 ms RTT | One-way, 100 ms RTT |
|---|---:|---:|---:|
| D008 baseline | 4742/4742 | 35–44 ms | 350–359 ms |
| Immediate | 4742/4742 | 25–34 ms | 250–259 ms |
| Half RTT | 4742/4742 | 30–39 ms | 300–309 ms |
| One RTT | 4742/4742 | 35–44 ms | 350–359 ms |
| One RTT plus 1 ms | 4324/4742 | 36–45 ms | 351–360 ms |

A timely event saves the wait for RESET. This does not show that a
gateway can actually deliver it. The main grid includes 23710 runs.
Another 32 phase-zero controls covered no event, a stale tuple and both
protocols under load. No event or stale information gave no payload
within 1500 ms in all 16 controls. With forced cookie processing both
protocols recovered in all eight pairs. The existing cookie can itself
add a round trip. No counter here measures real WAN timing.

## First arrival and address reuse

[UDP fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/path-udp.c) · [Results](data/E031-path-udp.txt)

Fifty runs used local IPv4 UDP sockets, changing the sender socket to
represent a new mapping after initial in-memory setup. The old and a
third port submitted copies before valid HELLO and CONF. All 200 were
silent. All 100 subsequent payloads arrived across both directions.
Then the sender socket closed. A replacement bound to exactly the same
address and port. Following separate receiver restarts it delivered
two saved HELLOs, one previously processed and one previously unseen.
Both classes elicited 50/50 real 1188-byte RESP replies. No copied
HELLO installed a session. The sender's secret was not needed to
submit the saved bytes. This is controlled socket reuse, not router
acceptance or a claim about field prevalence.

If the old owner sends a message and the address is reassigned before
delivery, B sees the same source and authenticated bytes as in a
legitimate first delivery. Its local history can be identical. An
algorithm accepting one history on that information also accepts the
other. An independent current ownership signal at B would change the
premise. A return-path challenge tests reachability by sending first,
which conflicts with strict silence when a copied request must elicit
zero bytes. See [RFC 9000 §8.2](https://www.rfc-editor.org/rfc/rfc9000.html#section-8.2).
Even a valid address tag does not detect reverse-path filtering.

## Security scope and reproduction

[Symbolic runner](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/path-model.sh) · [Output](data/E031-model.txt)

ProVerif confirmed that a reply's address matched one authorized by the
sender in the isolated ideal MAC model. Unique correspondence failed.
Removing the address check broke even ordinary correspondence. A
separate v3 extension exposes abstract proof tags on HELLO and CONF.
Both payload secrecy queries survived later pair-secret disclosure.
Retaining biscuit keys too broke both as expected. No proof of address
ownership, erasure on hardware, complete protocol composition, truncation,
timing, cookie processing or kernel integration. The core wipe and
confirmed-key rules are unchanged.

```sh
make -C core test
make -C core -f ../lab/privacy/experiment.mk path-proof path-udp
sh formal/run.sh /path/to/proverif
sh lab/privacy/path-model.sh /path/to/proverif
```
