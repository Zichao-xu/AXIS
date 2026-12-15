"""Check E029 signal paths and summarize queue residence across both endpoints."""

import itertools
import json
import statistics
import subprocess
import sys
from pathlib import Path

if not __debug__:
    raise SystemExit("Run without -O")
here = Path(__file__).resolve()
root = Path(sys.argv[1]) if len(sys.argv) > 1 else here.parents[2] / "data/E029"
fixed_only = "--fixed" in sys.argv
if not fixed_only:
    subprocess.run(
        [sys.executable, here.parents[1] / "E028/report.py", root, "--placement"], check=True
    )


def summarize(name, rounds):
    rows = [json.loads(line) for line in (root / name).read_text().splitlines()]
    keys = [(x["case"], x["mode"], x["pair"]) for x in rows]
    assert sorted(keys) == list(itertools.product(range(3), range(3), range(rounds)))
    if name == "fixed.jsonl":
        assert keys == [
            ((j + r) % 3, (r + (j + r) % 3 + i) % 3, r)
            for r in range(3)
            for j in range(3)
            for i in range(3)
        ]
    for x in rows:
        assert 0 < x["slowest"] <= x["gbps"] and x["retrans"] >= 0
        assert x["sent"] + x["missed"] == 1000 and 0 <= x["lost"] < x["sent"] <= 1000
        assert 0 < x["p50_ms"] <= x["p99_ms"] and x["echo_flows"] == 64
        assert x["groups"] > 0 and x["singles"] > 0
        for prefix, count in (("", "groups"), ("single_", "singles")):
            assert 0 <= x[prefix + "remote"] <= x[prefix + "queued"] <= x[count]
            assert (x[prefix + "wait_ns"] > 0) == (x[prefix + "queued"] > 0)
        if name == "fixed.jsonl":
            assert x["position"] == 0
            assert all(
                x[k] >= 0 for k in ("TCPOFOQueue", "TCPOFODrop", "TCPBacklogDrop", "TCPRcvQDrop")
            )
    print(name, len(rows), "windows checked")
    for c, m in itertools.product(range(3), repeat=2):
        v = [x for x in rows if (x["case"], x["mode"]) == (c, m)]
        totals = {k: sum(x[k] for x in v) for k in v[0]}
        print(
            c,
            m,
            *(
                f"{k}={statistics.median(x[k] for x in v):.3f}"
                for k in ("gbps", "slowest", "p99_ms", "busy")
            ),
            *(f"{k}={100 * totals[k] / totals['groups']:.2f}%" for k in ("remote", "queued")),
            f"queue_us_per_group={totals['wait_ns'] / totals['groups'] / 1000:.2f}",
            *(
                f"{k}={totals[k]}"
                for k in (
                    "retrans",
                    "missed",
                    "lost",
                    "TCPOFOQueue",
                    "TCPOFODrop",
                    "TCPBacklogDrop",
                    "TCPRcvQDrop",
                )
                if k in totals
            ),
        )


if not fixed_only:
    summarize("rows.jsonl", 6)
if fixed_only or len(sys.argv) == 1 or (root / "fixed.jsonl").exists():
    summarize("fixed.jsonl", 3)
