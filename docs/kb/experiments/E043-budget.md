# E043 · First-flight information budget

2026-12-18 · codex/unified-axis · c2ee76a plus local edits

**P0-C2 decision.** The present v3 parser accepts one HELLO length.
Retaining the paired lab fields, every byte is occupied in the cookie
case. No padding-only revision can give that layout multiple lengths
independent of cookie state. This result applies to these field sets,
not all possible protocols.

## What the bytes buy

| HELLO component | Bytes | Consequence of omission |
| --- | ---: | --- |
| Type, version, reserved | 4 | Changes dispatch and version checks. The reserved two are fixed by v3 |
| Initiator index | 4 | Pending response and cookie lookup lose their current key |
| ML-KEM-768 encapsulation key | 1184 | Mandatory fresh key exchange no longer fits its specified construction |
| mac1 or experimental pair proof | 16 | Loses the existing admission check |
| Cookie authenticator | 16 | Required for challenged requests. Conditional use in E038 |
| Experimental lookup aid | 8 | Absent in E033 scan. Removing it loses the tested filter cost profile |

The eight bytes are spent on lookup, not on the later E037 receipt.
Removing E037's encrypted slot from RESP and CONF frees **zero** HELLO
bytes. The receipt number from [E042](E042-metadata.md) is also absent
from HELLO. Spare space in different datagrams cannot be pooled without
changing when a dependency is available. The reserved bytes, unused
cookie state and E038 marker are not independently available allowances.

## Comparison

[Counter](https://github.com/Zichao-xu/AXIS/blob/61cbaf66292da3f7acc90a3e9a7fa64b37b61241/lab/privacy/budget.sh) · [output](data/E043-budget.txt).
UDP payload totals end at the first authenticated empty DATA confirmation.
Pressure adds one COOKIE and a second HELLO. Loss adds one repeated CONF.
Exclude business data and network headers. The two E041 rows are checked
against rerun measurements. The middle three are arithmetic projections
from [E033](E033-admission.md) and [E034](E034-private-lookup.md).

| Layout | HELLO | Unused | Normal | Pressure | CONF loss |
| --- | ---: | ---: | ---: | ---: | ---: |
| v3 | 1224 | 8 | 2576 | 3848 | 2708 |
| E033 scan | 1224 | 8 | 2576 | 3864 | 2708 |
| E033 index | 1232 | 0 | 2600 | 3904 | 2740 |
| E034 C | 1232 | 0 | 2592 | 3888 | 2732 |
| E041 paired | 1232 | 0 | 2600 | 3896 | 2740 |

For each layout enumerate every integer length from zero through 1232.
Assume hypothetical authenticated padding with zero framing cost. If the
whole 16-byte empty field could be omitted, the 1224 group permits 25
cold sizes but only 9 common sizes with a challenged request. The 1232
group permits 17 cold sizes but only one common size. Observing a shorter
packet there excludes the challenged case. Equal support alone would not
ensure equal probabilities. E038 occupies the field on its prediction
path and obtains no such omission credit.

This is a favorable upper bound. The current grammar grants no variable
padding. Length also cannot resolve field confidentiality or retry
equality. No privacy score or real network accuracy follows from counting
sizes. Run `sh lab/privacy/budget.sh` after E041. A changed HELLO size
in the test input was rejected as expected.

**Stopping rule.** Reopen when a justified new field budget or security
requirement changes the constraints. No trimming of authenticators,
weaker KEM, extra traffic, runtime negotiation or production changes.
