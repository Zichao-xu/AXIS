"""Check the complete E028 matrix and report within-round comparisons."""

import itertools
import json
import statistics as st
import sys
from pathlib import Path

if not __debug__:
    raise SystemExit("Run without -O")
root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / "data/E028"
placement = "--placement" in sys.argv[2:]
rows = {}
for filename, cases in (("rows.jsonl", range(3)), ("small.jsonl", range(3, 5))):
    for line in (root / filename).read_text().splitlines():
        x = json.loads(line)
        c, m, r = x["case"], x["mode"], x["pair"]
        assert c in cases and (c, m, r) not in rows
        assert x["echo_flows"] == 64 and x["sent"] + x["missed"] == 1000
        assert 0 <= x["lost"] < x["sent"] <= 1000 and 0 < x["p50_ms"] <= x["p99_ms"]
        if c < 3:
            assert list(itertools.permutations(range(3)))[(r + 2 * c) % 6][x["position"]] == m
            assert 0 < x["slowest"] <= x["gbps"]
            if not placement:
                assert x["gso"] > 0 and x["gathered"] > 0
                assert 0 <= x["retained"] <= x["gathered"] and (x["retained"] > 0) == (m == 1)
                assert x["direct"] == (x["gathered"] if m == 2 else 0)
        else:
            assert x["groups" if placement else "gso"] == 0
        if c == 4:
            assert 0 <= x["udp_loss"] < x["udp_total"]
        rows[c, m, r] = x
assert set(rows) == set(itertools.product(range(5), range(3), range(6)))
for c in range(5):
    for m in range(3):
        v = [rows[c, m, r] for r in range(6)]

        def stats(key, c=c, v=v):
            gains = [(x[key] / rows[c, 0, r][key] - 1) * 100 for r, x in enumerate(v)]
            return f"{key} {st.median(x[key] for x in v):.3f} {st.median(gains):+.1f}% {sum(d > 0 for d in gains)}/6"

        print(
            c,
            m,
            *(stats(k) for k in ("gbps", "slowest", "p99_ms", "p50_ms", "busy") if k in v[0]),
            *(
                f"{k}={sum(x[k] for x in v)}"
                for k in (
                    "missed",
                    "lost",
                    "txdrop",
                    "rxdrop",
                    "txerr",
                    "rxerr",
                    "retrans",
                    "gso",
                    "udp_loss",
                    "udp_total",
                )
                if k in v[0]
            ),
        )
if not placement:
    for m in range(3):
        values = [x for x in rows.values() if x["case"] < 3 and x["mode"] == m]
        print(
            m,
            *(
                f"{k}={sum(x[k] for x in values)}"
                for k in ("gathered", "retained", "direct", "fallback")
            ),
        )
print("90 windows checked")
for outer in (4, 6):
    file = root / f"verify{outer}.txt"
    if not file.exists():
        file = root / f"verify{outer}.log"
    expected = [
        f"pass IPv{inner} {mode} {method} 15"
        for inner in (4, 6)
        for mode in range(3)
        for method in ("sendall", "sendfile")
    ]
    actual = [
        line.replace("10.77.0.2", "IPv4").replace("fd00:77::2", "IPv6")
        for line in file.read_text().splitlines()
        if line.startswith("pass ")
    ]
    assert actual == expected * 2
print("720 byte comparisons recorded")
