"""Check the E026 and E027 result grids. Run from anywhere with Python 3."""
import csv
import gzip
import itertools
import json
from pathlib import Path
from statistics import median

data = Path(__file__).resolve().parents[1] / "data" / "E026"


def rows(name):
    with (data / (name + ".csv")).open() as f:
        return list(csv.DictReader(f))


def grid(records, keys, expected):
    actual = [tuple(r[k] for k in keys) for r in records]
    assert len(set(actual)) == len(actual) and set(actual) == set(expected)


def echo(r):
    assert int(r["sent"]) + int(r["missed"]) == 1000
    assert 0 <= int(r["lost"]) < int(r["sent"])
    assert 0 < float(r["p50_ms"]) <= float(r["p99_ms"])


modes = {"AXIS": "km", "WG": "wg", "WG-AES": "aes", "VPP": "vpp"}
controls = {"Clear": "vpclear", "Memif": "vpmem"}
cases = {"TCP1": 1, "TCP4": 4, "UDP64": 64, "UDP1392": 1392}
runs = rows("throughput")
grid(runs, ["outer", "round", "mode", "case"], itertools.chain(
    itertools.product(["IPv4", "IPv6"], "123", modes, cases),
    itertools.product(["IPv4"], "123", controls, cases)))
with gzip.open(data / "iperf.json.gz", "rt") as f:
    raw = json.load(f)
assert len(raw) == len(runs)
for r in runs:
    mode, case = r["mode"], r["case"]
    v = "clear" if mode == "Clear" else r["outer"][-1]
    n = cases[case]
    ident = f"{v}-{r['round']}-{(modes | controls)[mode]}-{n}"
    j = raw.pop(ident)
    assert set(j["start"]) == {"version", "test_start"}
    cfg = j["start"]["test_start"]
    assert cfg["protocol"] == case[:3] and cfg["duration"] == 2 and not cfg["target_bitrate"]
    rx, tx = (j["end"][k] for k in ("sum_received", "sum_sent"))
    assert rx["seconds"] == float(r["rx_s"]) > 1.95
    assert rx["bits_per_second"] / 1e9 == float(r["gbps"]) > 0
    if case.startswith("UDP"):
        assert cfg["blksize"] == n and rx["bytes"] <= tx["bytes"]
        assert abs(rx["bytes"] // n + rx["lost_packets"] - rx["packets"]) <= 1
        assert rx["bytes"] / n / rx["seconds"] / 1000 == float(r["kpps"])
        assert rx["lost_percent"] == float(r["loss_pct"])
    else:
        assert len(j["end"]["streams"]) == cfg["num_streams"] == n
        assert tx["retransmits"] == int(r["retransmits"])
        assert min(x["receiver"]["bits_per_second"]/1e9 for x in j["end"]["streams"]) == float(r["slowest_gbps"])
nodes = rows("nodes")
for r in runs:
    if r["mode"] not in ("VPP", "Memif"):
        continue
    names = {e["node"] for e in nodes if all(e[k] == r[k] for k in ("case", "mode", "round", "outer"))
             and int(e["packets"]) > 0}
    assert "esp4-encrypt-tun" in names and f"esp{r['outer'][-1]}-decrypt-tun" in names
paced = rows("paced")
grid(paced, ["mode", "round", "case"], itertools.product(modes, "123", ["idle", "tcp4", "udp64"]))
pairs = rows("paired")
grid(pairs, ["pair", "target", "vector"], itertools.product("012345", "05", "01"))
for r in paced + pairs:
    echo(r)
for r in pairs:
    assert int(r["items"]) >= int(r["groups"]) > 0
    assert int(r["position"]) == (int(r["pair"]) % 2 ^ int(r["vector"]))
print(f"Verified {len(runs)} iperf runs, {len(paced)} paced/idle windows and {len(pairs)} paired windows.")
for ip, case in itertools.product(["IPv4", "IPv6"], cases):
    metric = "gbps" if case.startswith("TCP") else "kpps"
    print(ip, case, metric, {m: round(median(float(r[metric]) for r in runs
                                            if (r["outer"], r["case"], r["mode"]) == (ip, case, m)), 3)
                             for m in modes})
