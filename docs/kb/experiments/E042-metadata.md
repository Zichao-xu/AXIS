# E042 · What survives a handshake or key change?

2026-12-18 · codex/unified-axis · c2ee76a plus local edits

**P0-C1 decision.** Keep long-lived identity out of HELLO. The current
v3 HELLO carries no explicit node ID. No claim of identity anonymity
follows. Protecting a new identity field solely with the long-term pair
key would give it weaker post-disclosure privacy than confirmed traffic.
Treat the public receipt number as a separate minimization question.

## Scope

Following [RFC 6973 §6.1](https://www.rfc-editor.org/rfc/rfc6973.html#section-6.1)
and [RFC 9614](https://www.rfc-editor.org/rfc/rfc9614.html), separate
the recipients of information, its lifetime and the effects of disclosure.
Compare [QUIC migration](https://www.rfc-editor.org/rfc/rfc9000.html#section-9.5)
and the early versus established key distinction in
[TLS 1.3 §2.3](https://www.rfc-editor.org/rfc/rfc8446.html#section-2.3).
Those examples do not prove properties of AXIS.

| Information | Needed by | Exposure in the examined formats |
| --- | --- | --- |
| Message type and version | Parser before authentication | Public format, no peer identity |
| Initiator and responder indices | Pending lookup, confirmation and DATA routing | Echoed across messages within one session |
| Fresh public KEM key and ciphertext | Key establishment | Public, fresh per new setup, same HELLO body on cookie retry |
| v3 mac1 | Public-ID admission check | No recipient secrecy guarantee to a party knowing that ID |
| Paired proof and optional lookup hint | Experimental early admission | Depends on long-term pair credentials. Fresh inputs matter |
| Cookie authenticator | Load handling | Empty versus present in E041. E038 uses the slot differently |
| Receipt number | Responder replay and nonce handling | Clear, shared sequence across pairs on one device |
| Receipt body including E037 slot | Responder stateless recovery | Encrypted locally, echoed verbatim by the initiator |
| CONF authenticator and DATA confirmation | Both peers | Bound to the exchange. No explicit initiator identity in CONF |

## Device evidence

[Fixture](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/metadata.c) and [results](data/E042-metadata.txt).
Two initiators with independent pairs share one responder. Each initiator
establishes once and rekeys twice, 125 simulated seconds apart using the
existing device test interval. There are 128 trials per build and load
condition. Both v3 and the paired E041 build completed all 3,072 setups,
including 1,536 cookie retries. All 6,144 application messages arrived at
the intended peers. Each setup checked index echoes through confirmation
and exact receipt echo. All 2,560 successive receipt numbers within trials
were adjacent across alternating peers, including 1,024 observed changes
of the responder's biscuit key timestamp. Native and ASan/UBSan summaries
matched. The original E041 results were reproduced.

This is a device-wide allocation order in a controlled run without
interleaving or failures. It does not identify the user, measure completed
sessions in general or prove that two remote paths share a device.
[Source](../../../core/src/handshake.c) advances the number before
encapsulation and retains it across biscuit key rotation. The baseline
[model](../../../formal/axis_v3.pvm) abstracts this as a fresh value
and cannot prove counter privacy. Rotation of encryption keys and the
lifetime of public metadata are distinct. Never reset this sequence as
a privacy fix. Nonce uniqueness and replay handling must both survive.

## Symbolic controls

[Passive two-view model](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/metadata-model.sh) with
independent public inputs and ideal primitives. The proof case compares
same versus different pair. The label cases compare same versus different
public labels inside independent sealed records. Disclosure happens after
both outputs. Each negative case requires an actual ProVerif trace.

| Abstract observation | Intact | Pair disclosed | Local sealing key disclosed |
| --- | --- | --- | --- |
| Pair proof | Equivalent | Distinguishable | Outside model |
| Hypothetical pair-sealed label | Equivalent | Distinguishable | Outside model |
| Local-key-sealed label alone | Equivalent | Equivalent | Distinguishable |

The independent local key result covers only the sealed field. A visible
pair proof in the same exchange can still carry association information.
The model excludes time, addresses, retries, structured encodings and
implementation side channels. It does not establish full-flow unlinkability.
All 39 earlier outcomes from v3, E037, E034 and E038 matched expectations,
including negative controls. Confirmed payload secrecy after later pair
disclosure still depends on erasure and the KEM assumptions in v3.

Reproduce using an absolute new OUT directory and absolute PV executable.

```sh
sh lab/privacy/visibility.sh "$OUT" metadata
sh lab/privacy/metadata-model.sh "$PV"
sh formal/run.sh "$PV"
for m in biscuit lookup predict; do sh "lab/privacy/$m-model.sh" "$PV"; done
```

No production changes. A future counter minimization review needs a
separate replay and nonce argument. See [E043](E043-budget.md) for
first-flight limits.
